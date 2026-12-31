// OpenBFME. GPL-3.0.
// See GameLogic/Object/CollisionManager.h for the target facts and what is inference.

#include "GameLogic/Object/CollisionManager.h"

#include "Common/StateHash.h"
#include "Common/Xfer.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/CollideModule.h"
#include "GameLogic/Module/NotifyCrushModules.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/ObjectGeometry.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/SimMath.h"

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <utility>

struct CollisionManager::Record
{
	Object *object = nullptr;    ///< + 4: null once the object left during an update
	ObjectID id = INVALID_ID;    ///< + 0x9C
	std::uint32_t group = 0;     ///< + 0xA0
	Record *next = nullptr;      ///< + 0xC
	Record **prev = nullptr;     ///< + 8
	Record *dirtyNext = nullptr; ///< + 0x14
	Record **dirtyPrev = nullptr; ///< + 0x10: not null while on the dirty list
	Record *openNext = nullptr;  ///< + 0x1C: the records open at the walk's position (not state)
	Record **openPrev = nullptr; ///< + 0x18
	PairLink *pairs = nullptr;   ///< + 0x20
	End upper[kAxes];            ///< + 0x24, + 0x4C
	End lower[kAxes];            ///< + 0x38, + 0x60
	bool placed = false;         ///< its ends are in the axis lists
	std::uint32_t index = 0;     ///< its place in the record list while saving
};

struct CollisionManager::Pair
{
	Record *low = nullptr, *high = nullptr;
	std::uint32_t lowId = 0, highId = 0;
	int count = 0; ///< the axes on which the two overlap
	PairLink lowLink, highLink;
	Pair *next = nullptr; ///< in its table bucket
};

struct CollisionManager::Contact
{
	Record *low = nullptr, *high = nullptr;
	std::uint32_t lowId = 0, highId = 0;
	int state = 0; ///< 0 untested, 1 touching, 2 apart
	Contact *next = nullptr;
	Contact **prev = nullptr;
};

// a load's state until its post-process links it (indexes into `records`, the record list's order)
struct CollisionManager::Pending
{
	struct SavedRecord
	{
		std::uint32_t id = 0, group = 0;
		bool gone = false, placed = false;
		float bounds[kAxes * 2] = {}; ///< upper, lower per axis
	};
	struct SavedPair
	{
		std::uint32_t low = 0, high = 0;
		std::int32_t count = 0;
	};
	std::vector<SavedRecord> records;
	std::vector<std::uint32_t> dirty;
	std::vector<std::uint32_t> axis[kAxes]; ///< index * 2 + 1 for an upper end
	std::vector<SavedPair> pairs;
	std::vector<SavedPair> contacts; ///< `count` is the state
	bool rebuild = true;
};

namespace
{
constexpr size_t kFirstPairTable = 1024;

std::uint32_t contactBucket(std::uint32_t lo, std::uint32_t hi)
{
	return ((lo << 16) + hi) % CollisionManager::kBuckets; // RW 0xB6D616 .. 0xB6D628
}

size_t pairHash(std::uint32_t lo, std::uint32_t hi)
{
	std::uint64_t k = ((std::uint64_t)lo << 32) | hi;
	k *= 0x9E3779B97F4A7C15ull;
	return (size_t)(k >> 32);
}

int kindIndex(const char *name)
{
	return ObjectTemplateInfoBuilder::kindOfIndex(name);
}
} // namespace

CollisionManager::CollisionManager(GameLogic &logic)
	: m_logic(logic)
	, m_inert(kindIndex("INERT"))
	, m_noCollide(kindIndex("NO_COLLIDE"))
	, m_horde(kindIndex("HORDE"))
	, m_immobile(kindIndex("IMMOBILE"))
	, m_pairTable(kFirstPairTable, nullptr)
{
}

CollisionManager::~CollisionManager() = default;

void CollisionManager::reset()
{
	clearAll();
	m_pending.reset();
	m_touching = 0;
	m_rebuilds = 0;
}

void CollisionManager::clearAll()
{
	m_records = nullptr;
	m_dirty = nullptr;
	m_count = 0;
	m_byId.clear();
	std::fill(std::begin(m_axis), std::end(m_axis), nullptr);
	std::fill(m_pairTable.begin(), m_pairTable.end(), nullptr);
	m_pairCount = 0;
	m_contacts.fill(nullptr);
	m_contactCount = 0;
	m_freeRecords.clear();
	m_freePairs.clear();
	m_freeContacts.clear();
	m_recordPool.clear();
	m_pairPool.clear();
	m_contactPool.clear();
	m_rebuild = true;
	m_updating = false;
}

// ---- the records ----------------------------------------------------------------------------------------------------------------------------------

CollisionManager::Record *CollisionManager::recordOf(const Object &obj) const
{
	const size_t id = obj.getID();
	return id < m_byId.size() && m_byId[id] && m_byId[id]->object == &obj ? m_byId[id] : nullptr;
}

std::uint32_t CollisionManager::groupOf(const Object &obj) const
{
	if (m_immobile >= 0 && obj.isKindOf((unsigned)m_immobile))
	{
		return kImmobileGroup;
	}
	const Object *container = obj.getContainedBy();
	return container ? container->getID() : obj.getID();
}

CollisionManager::Record *CollisionManager::newRecord(Object *obj, ObjectID id)
{
	Record *r;
	if (m_freeRecords.empty())
	{
		m_recordPool.emplace_back();
		r = &m_recordPool.back();
	}
	else
	{
		r = m_freeRecords.back();
		m_freeRecords.pop_back();
		*r = Record();
	}
	r->object = obj;
	r->id = id;
	for (int a = 0; a < kAxes; ++a)
	{
		r->upper[a].record = r->lower[a].record = r;
		r->upper[a].upper = true;
	}
	r->prev = &m_records;
	r->next = m_records;
	if (m_records)
	{
		m_records->prev = &r->next;
	}
	m_records = r;
	++m_count;
	return r;
}

void CollisionManager::registerObject(Object &obj)
{
	const auto kind = [&](int bit) { return bit >= 0 && obj.isKindOf((unsigned)bit); };
	if (kind(m_inert) || kind(m_noCollide) || (kind(m_horde) && !m_logic.settings().hordesWaitForHordes) || recordOf(obj))
	{
		return;
	}
	try
	{
		(void)m_logic.partition().geometryOf(obj);
	}
	catch (const std::exception &e)
	{
		// as PartitionManager::registerObject: a geometry row that does not parse is reported, the object has no record
		m_logic.reportError(std::string("collision manager: ") + e.what() + " (the object is not registered)");
		return;
	}
	const ObjectID id = obj.getID();
	if (id >= m_byId.size())
	{
		m_byId.resize((size_t)id + 1, nullptr);
	}
	Record *r = newRecord(&obj, id);
	m_byId[id] = r;
	pushDirty(*r);
	r->group = groupOf(obj);
}

void CollisionManager::unRegisterObject(Object &obj)
{
	Record *r = recordOf(obj);
	if (!r)
	{
		return;
	}
	m_byId[r->id] = nullptr;
	if (m_updating)
	{
		pushDirty(*r);
		r->object = nullptr;
		return;
	}
	dropPairs(*r);
	deleteRecord(r);
}

void CollisionManager::unlinkEnds(Record &r)
{
	if (!r.placed)
	{
		return;
	}
	for (int a = 0; a < kAxes; ++a)
	{
		for (End *e : { &r.upper[a], &r.lower[a] })
		{
			(e->prev ? e->prev->next : m_axis[a]) = e->next;
			if (e->next)
			{
				e->next->prev = e->prev;
			}
			e->prev = e->next = nullptr;
		}
	}
	r.placed = false;
}

void CollisionManager::deleteRecord(Record *r)
{
	unlinkEnds(*r);
	popDirty(*r);
	if (r->next)
	{
		r->next->prev = r->prev;
	}
	*r->prev = r->next;
	--m_count;
	m_freeRecords.push_back(r);
}

void CollisionManager::markDirty(Object &obj)
{
	if (Record *r = recordOf(obj))
	{
		pushDirty(*r);
	}
}

void CollisionManager::pushDirty(Record &r)
{
	if (r.dirtyPrev)
	{
		return;
	}
	r.dirtyPrev = &m_dirty;
	r.dirtyNext = m_dirty;
	if (m_dirty)
	{
		m_dirty->dirtyPrev = &r.dirtyNext;
	}
	m_dirty = &r;
}

void CollisionManager::popDirty(Record &r)
{
	if (!r.dirtyPrev)
	{
		return;
	}
	if (r.dirtyNext)
	{
		r.dirtyNext->dirtyPrev = r.dirtyPrev;
	}
	*r.dirtyPrev = r.dirtyNext;
	r.dirtyPrev = nullptr;
	r.dirtyNext = nullptr;
}

// ---- pairs and contacts ----------------------------------------------------------------------------------------------------------------------------

CollisionManager::Pair *CollisionManager::findPair(std::uint32_t lo, std::uint32_t hi) const
{
	Pair *p = m_pairTable[pairHash(lo, hi) & (m_pairTable.size() - 1)];
	while (p && (p->lowId != lo || p->highId != hi))
	{
		p = p->next;
	}
	return p;
}

void CollisionManager::growPairTable()
{
	std::vector<Pair *> bigger(m_pairTable.size() * 2, nullptr);
	for (Pair *p : m_pairTable)
	{
		while (p)
		{
			Pair *next = p->next;
			Pair *&head = bigger[pairHash(p->lowId, p->highId) & (bigger.size() - 1)];
			p->next = head;
			head = p;
			p = next;
		}
	}
	m_pairTable.swap(bigger);
}

void CollisionManager::linkPair(Record *lo, Record *hi, std::uint32_t loId, std::uint32_t hiId, int count)
{
	if (m_pairCount >= m_pairTable.size())
	{
		growPairTable();
	}
	Pair *p;
	if (m_freePairs.empty())
	{
		m_pairPool.emplace_back();
		p = &m_pairPool.back();
	}
	else
	{
		p = m_freePairs.back();
		m_freePairs.pop_back();
	}
	p->low = lo;
	p->high = hi;
	p->lowId = loId;
	p->highId = hiId;
	p->count = count;
	Pair *&head = m_pairTable[pairHash(loId, hiId) & (m_pairTable.size() - 1)];
	p->next = head;
	head = p;
	const auto link = [p](PairLink &l, Record &r) {
		l.pair = p;
		l.prev = &r.pairs;
		l.next = r.pairs;
		if (r.pairs)
		{
			r.pairs->prev = &l.next;
		}
		r.pairs = &l;
	};
	link(p->lowLink, *lo);
	link(p->highLink, *hi);
	++m_pairCount;
}

void CollisionManager::releasePair(Pair *p)
{
	for (PairLink *l : { &p->lowLink, &p->highLink })
	{
		if (l->next)
		{
			l->next->prev = l->prev;
		}
		*l->prev = l->next;
	}
	Pair **at = &m_pairTable[pairHash(p->lowId, p->highId) & (m_pairTable.size() - 1)];
	while (*at != p)
	{
		at = &(*at)->next;
	}
	*at = p->next;
	--m_pairCount;
	m_freePairs.push_back(p);
}

void CollisionManager::addPair(Record *a, Record *b)
{
	if (a->group != 0 && a->group == b->group)
	{
		return;
	}
	if (a->id > b->id)
	{
		std::swap(a, b);
	}
	Pair *p = findPair(a->id, b->id);
	if (!p)
	{
		linkPair(a, b, a->id, b->id, 1);
		return;
	}
	if (++p->count == kAxes)
	{
		addContact(a, b, a->id, b->id, 0);
	}
}

void CollisionManager::removePair(Record *a, Record *b)
{
	if (a->group != 0 && a->group == b->group)
	{
		return;
	}
	if (a->id > b->id)
	{
		std::swap(a, b);
	}
	Pair *p = findPair(a->id, b->id);
	if (!p)
	{
		return;
	}
	if (p->count == kAxes)
	{
		removeContact(p->lowId, p->highId);
	}
	if (--p->count == 0)
	{
		releasePair(p);
	}
}

void CollisionManager::dropPairs(Record &r)
{
	while (r.pairs)
	{
		Pair *p = r.pairs->pair;
		removeContact(p->lowId, p->highId);
		releasePair(p);
	}
}

void CollisionManager::addContact(Record *lo, Record *hi, std::uint32_t loId, std::uint32_t hiId, int state)
{
	Contact *c;
	if (m_freeContacts.empty())
	{
		m_contactPool.emplace_back();
		c = &m_contactPool.back();
	}
	else
	{
		c = m_freeContacts.back();
		m_freeContacts.pop_back();
	}
	c->low = lo;
	c->high = hi;
	c->lowId = loId;
	c->highId = hiId;
	c->state = state;
	Contact *&head = m_contacts[contactBucket(loId, hiId)];
	c->prev = &head;
	c->next = head;
	if (head)
	{
		head->prev = &c->next;
	}
	head = c;
	++m_contactCount;
}

void CollisionManager::unlinkContact(Contact *c)
{
	if (c->next)
	{
		c->next->prev = c->prev;
	}
	*c->prev = c->next;
	--m_contactCount;
	m_freeContacts.push_back(c);
}

void CollisionManager::removeContact(std::uint32_t lo, std::uint32_t hi)
{
	for (Contact *c = m_contacts[contactBucket(lo, hi)]; c; c = c->next)
	{
		if (c->lowId == lo && c->highId == hi)
		{
			unlinkContact(c);
			return;
		}
	}
}

std::vector<std::array<std::uint32_t, 3>> CollisionManager::contacts() const
{
	std::vector<std::array<std::uint32_t, 3>> out;
	for (const Contact *head : m_contacts)
	{
		for (const Contact *c = head; c; c = c->next)
		{
			out.push_back({ c->lowId, c->highId, (std::uint32_t)c->state });
		}
	}
	return out;
}

// ---- the update -------------------------------------------------------------------------------------------------------------------------------------

void CollisionManager::update()
{
	m_touching = 0;
	if (!m_records)
	{
		return;
	}
	m_updating = true;
	touchContacts();
	sortUpdate();
	callContacts();
	m_updating = false;
}

void CollisionManager::touchContacts()
{
	for (Contact *head : m_contacts)
	{
		for (Contact *c = head; c;)
		{
			Contact *next = c->next;
			if (c->low->dirtyPrev || c->high->dirtyPrev)
			{
				if (c->low->object && c->high->object)
				{
					c->state = 0;
				}
				else
				{
					unlinkContact(c);
				}
			}
			c = next;
		}
	}
}

std::uint32_t CollisionManager::takeBounds(Record &r, bool onlyIfNew)
{
	if (!r.object)
	{
		return 1;
	}
	const std::uint32_t group = groupOf(*r.object);
	if (group != r.group)
	{
		r.group = group;
	}
	else if (r.placed && onlyIfNew)
	{
		return 0;
	}
	using namespace SimMath;
	const Coord3D &pos = *r.object->getPosition();
	const float radius = m_logic.partition().geometryOf(*r.object).circle;
	const std::vector<ObjectGeometry::Shape> &shapes = r.object->geometryShapes();
	float below = 0.0f; // RW 0xAD1A00
	for (const ObjectGeometry::Shape &s : shapes)
	{
		if (s.active && s.type == ObjectGeometry::SHAPE_SPHERE && s.majorRadius > below)
		{
			below = s.majorRadius;
		}
	}
	const float lo[2] = { sseSub(pos.x, radius), sseSub(pos.y, radius) };
	float hi[2] = { sseAdd(radius, pos.x), sseAdd(radius, pos.y) };
	const float loZ = pc24Sub(pos.z, below), hiZ = pc24Add(ObjectGeometry::maxHeightAbovePosition(shapes), pos.z);
	if (lo[0] >= hi[0] || lo[1] >= hi[1] || loZ >= hiZ)
	{
		hi[0] = pc24Add(lo[0], 1.0f);
		hi[1] = pc24Add(lo[1], 1.0f);
	}
	const float dx = (float)absD((double)pc24Sub(r.upper[0].value, hi[0])), dy = (float)absD((double)pc24Sub(r.upper[1].value, hi[1]));
	const float moved = dx > dy ? dx : dy;
	std::uint32_t weight = 1;
	if (moved > 50.0f)
	{
		weight = 11u - (std::uint32_t)ftol2Low32((double)pc24Mul(pc24Sub(moved, 50.0f), -0.01f));
		weight = weight > 10000u ? 10000u : weight;
	}
	for (int a = 0; a < kAxes; ++a)
	{
		r.upper[a].value = hi[a];
		r.lower[a].value = lo[a];
	}
	return weight;
}

namespace
{
// the records open at a position of an axis walk, the last opened first
template <class R>
void openPush(R *&head, R *r)
{
	r->openPrev = &head;
	r->openNext = head;
	if (head)
	{
		head->openPrev = &r->openNext;
	}
	head = r;
}
template <class R>
void openRemove(R *r)
{
	if (!r->openPrev)
	{
		return; // its upper end comes first: from a coordinate of 2^24 on, lower + 1 can be lower itself. The target writes through the null link here
	}
	if (r->openNext)
	{
		r->openNext->openPrev = r->openPrev;
	}
	*r->openPrev = r->openNext;
	r->openPrev = nullptr;
}
} // namespace

void CollisionManager::placeRecord(Record &r)
{
	for (int a = 0; a < kAxes; ++a)
	{
		End *&head = m_axis[a];
		End &lower = r.lower[a], &upper = r.upper[a];
		const auto putAfter = [&head](End &e, End *prev, End *next) {
			e.prev = prev;
			e.next = next;
			(prev ? prev->next : head) = &e;
			if (next)
			{
				next->prev = &e;
			}
		};
		if (m_rebuild)
		{
			putAfter(upper, nullptr, head);
			putAfter(lower, nullptr, head);
			continue;
		}
		Record *open = nullptr;
		End *last = nullptr, *at = head;
		while (at && !(at->value > lower.value))
		{
			if (at->upper)
			{
				openRemove(at->record);
			}
			else
			{
				openPush(open, at->record);
			}
			last = at;
			at = at->next;
		}
		putAfter(lower, last, at);
		while (open)
		{
			Record *o = open;
			addPair(o, &r);
			openRemove(o);
		}
		last = &lower;
		while (at && at->value < upper.value)
		{
			if (!at->upper)
			{
				addPair(at->record, &r);
			}
			last = at;
			at = at->next;
		}
		putAfter(upper, last, at);
	}
	r.placed = true;
}

void CollisionManager::sortUpdate()
{
	std::uint32_t weights = 0;
	for (Record *r = m_dirty; r;)
	{
		const std::uint32_t w = takeBounds(*r, true);
		if (w == 0)
		{
			r = r->dirtyNext;
			continue;
		}
		weights += w;
		dropPairs(*r);
		Record *next = r->dirtyNext;
		if (!r->object)
		{
			deleteRecord(r);
		}
		else
		{
			unlinkEnds(*r);
			placeRecord(*r);
			popDirty(*r);
		}
		r = next;
	}
	while (m_dirty)
	{
		weights += takeBounds(*m_dirty, false);
		popDirty(*m_dirty);
	}
	if (!m_records)
	{
		return;
	}
	if (weights * 100u > (std::uint32_t)m_count * 100u || m_rebuild)
	{
		rebuild();
		return;
	}
	for (int a = 0; a < kAxes; ++a)
	{
		insertionSort(a);
	}
}

void CollisionManager::insertionSort(int axis)
{
	End *&head = m_axis[axis];
	for (End *cur = head ? head->next : nullptr; cur;)
	{
		End *const next = cur->next;
		if (cur->prev->value > cur->value)
		{
			End *before = cur;
			while (before->prev && before->prev->value > cur->value)
			{
				End *passed = before->prev;
				if (passed->upper && !cur->upper)
				{
					addPair(passed->record, cur->record);
				}
				else if (!passed->upper && cur->upper)
				{
					removePair(passed->record, cur->record);
				}
				before = passed;
			}
			cur->prev->next = next;
			if (next)
			{
				next->prev = cur->prev;
			}
			cur->prev = before->prev;
			cur->next = before;
			before->prev = cur;
			(cur->prev ? cur->prev->next : head) = cur;
		}
		cur = next;
	}
}

void CollisionManager::rebuild()
{
	++m_rebuilds;
	m_rebuild = false;
	for (Pair *&head : m_pairTable)
	{
		for (Pair *p = head; p; p = p->next)
		{
			m_freePairs.push_back(p);
		}
		head = nullptr;
	}
	m_pairCount = 0;
	for (Contact *&head : m_contacts)
	{
		for (Contact *c = head; c; c = c->next)
		{
			m_freeContacts.push_back(c);
		}
		head = nullptr;
	}
	m_contactCount = 0;
	for (Record *r = m_records; r; r = r->next)
	{
		r->pairs = nullptr;
	}
	for (int a = 0; a < kAxes; ++a)
	{
		mergeSort(a);
	}
	for (End *head : m_axis)
	{
		Record *open = nullptr;
		for (End *e = head; e; e = e->next)
		{
			if (e->upper)
			{
				openRemove(e->record);
				continue;
			}
			for (Record *o = open; o; o = o->openNext)
			{
				addPair(o, e->record);
			}
			openPush(open, e->record);
		}
		while (open)
		{
			openRemove(open); // see openRemove: a record whose upper end came first
		}
	}
}

// the ends go alternately to the FRONT of two lists, which are merged in runs of 1, 2, 4 ... into two others and back. The order of equal values follows from
// exactly this, so it is not std::stable_sort
void CollisionManager::mergeSort(int axis)
{
	std::vector<End *>(&l)[4] = m_sortBuffer;
	for (std::vector<End *> &b : l)
	{
		b.clear();
	}
	size_t n = 0;
	for (End *e = m_axis[axis]; e; e = e->next)
	{
		l[n++ & 1].push_back(e);
	}
	if (n == 0)
	{
		return;
	}
	std::reverse(l[0].begin(), l[0].end());
	std::reverse(l[1].begin(), l[1].end());
	int from = 0;
	for (size_t run = 1; !l[from + 1].empty(); run *= 2)
	{
		const std::vector<End *> &a = l[from], &b = l[from + 1];
		const int to = from ^ 2;
		l[to].clear();
		l[to + 1].clear();
		size_t i = 0, j = 0;
		for (int side = 0; i < a.size(); side ^= 1)
		{
			std::vector<End *> &out = l[to + side];
			const size_t endA = std::min(a.size(), i + run), endB = std::min(b.size(), j + run);
			while (i < endA && j < endB)
			{
				out.push_back(a[i]->value > b[j]->value ? b[j++] : a[i++]);
			}
			out.insert(out.end(), a.begin() + (std::ptrdiff_t)i, a.begin() + (std::ptrdiff_t)endA);
			out.insert(out.end(), b.begin() + (std::ptrdiff_t)j, b.begin() + (std::ptrdiff_t)endB);
			i = endA;
			j = endB;
		}
		from = to;
	}
	End *prev = nullptr;
	for (End *e : l[from])
	{
		e->prev = prev;
		(prev ? prev->next : m_axis[axis]) = e;
		prev = e;
	}
	prev->next = nullptr;
}

void CollisionManager::callContacts()
{
	for (size_t b = 0; b < m_contacts.size(); ++b)
	{
		// the contacts do not change here: an object that comes or goes in a callback waits on the dirty list
		for (Contact *c = m_contacts[b]; c; c = c->next)
		{
			Object *low = c->low->object, *high = c->high->object;
			if (!low || !high)
			{
				continue;
			}
			if (c->state == 0)
			{
				c->state = NotifyCrushModules::geometriesOverlap(low->geometryShapes(), *low->getPosition(), low->getOrientation(), high->geometryShapes(),
				                                                 *high->getPosition(), high->getOrientation())
					? 1
					: 2;
			}
			if (c->state == 2)
			{
				continue;
			}
			++m_touching;
			onCollide(*low, *high);
			if (c->low->object && c->high->object)
			{
				onCollide(*high, *low);
			}
		}
	}
}

void CollisionManager::onCollide(Object &self, Object &other)
{
	if (self.ignoredCollider() == other.getID() || other.ignoredCollider() != INVALID_ID) // RW 0x68EECA .. 0x68EEE2
	{
		return;
	}
	static const unsigned kNoCollisions = (unsigned)CombatNames::statuses().noCollisions;
	const std::vector<CollideModuleInterface *> &modules = self.contactModules();
	for (size_t i = 0; i < modules.size() && !self.testStatus(kNoCollisions); ++i)
	{
		modules[i]->onCollide(&other, nullptr, nullptr);
	}
}

// ---- state --------------------------------------------------------------------------------------------------------------------------------------------

void CollisionManager::crc(StateHasher &h) const
{
	if (m_rebuild)
	{
		return; // no update has had records yet
	}
	h.addU32((std::uint32_t)m_count);
	for (const Record *r = m_records; r; r = r->next)
	{
		h.addU32(r->id);
		h.addU32(r->group);
		h.addBool(r->object != nullptr);
		h.addBool(r->placed);
	}
	for (const Record *r = m_dirty; r; r = r->dirtyNext)
	{
		h.addU32(r->id);
	}
	for (const End *head : m_axis)
	{
		for (const End *e = head; e; e = e->next)
		{
			h.addU32(e->record->id);
			h.addBool(e->upper);
			h.addFloat(e->value);
		}
	}
	// the table has no order of its own: the pairs are summed
	std::uint64_t sum = 0;
	for (const Pair *head : m_pairTable)
	{
		for (const Pair *p = head; p; p = p->next)
		{
			std::uint64_t k = (((std::uint64_t)p->lowId << 32) | p->highId) * 0x9E3779B97F4A7C15ull + (std::uint64_t)p->count;
			k = (k ^ (k >> 32)) * 0xD6E8FEB86659FD93ull;
			sum += k ^ (k >> 32);
		}
	}
	h.addU64((std::uint64_t)m_pairCount);
	h.addU64(sum);
	for (const Contact *head : m_contacts)
	{
		for (const Contact *c = head; c; c = c->next)
		{
			h.addU32(c->lowId);
			h.addU32(c->highId);
			h.addI32(c->state);
		}
	}
}

// OpenBFME's own layout: the target rebuilds the records from the loaded objects, which would change who is told first after a load
void CollisionManager::xfer(Xfer &x)
{
	XferVersion v{ 1, 1 };
	x.xferVersion(v);
	Pending p;
	if (!x.isLoading())
	{
		std::uint32_t n = 0;
		for (Record *r = m_records; r; r = r->next)
		{
			r->index = n++;
			Pending::SavedRecord s;
			s.id = r->id;
			s.group = r->group;
			s.gone = !r->object;
			s.placed = r->placed;
			for (int a = 0; a < kAxes; ++a)
			{
				s.bounds[a * 2] = r->upper[a].value;
				s.bounds[a * 2 + 1] = r->lower[a].value;
			}
			p.records.push_back(s);
		}
		for (const Record *r = m_dirty; r; r = r->dirtyNext)
		{
			p.dirty.push_back(r->index);
		}
		for (int a = 0; a < kAxes; ++a)
		{
			for (const End *e = m_axis[a]; e; e = e->next)
			{
				p.axis[a].push_back(e->record->index * 2 + (e->upper ? 1u : 0u));
			}
		}
		for (const Pair *head : m_pairTable)
		{
			for (const Pair *q = head; q; q = q->next)
			{
				p.pairs.push_back({ q->low->index, q->high->index, q->count });
			}
		}
		std::sort(p.pairs.begin(), p.pairs.end(),
		          [](const Pending::SavedPair &a, const Pending::SavedPair &b) { return a.low != b.low ? a.low < b.low : a.high < b.high; });
		for (const Contact *head : m_contacts)
		{
			for (const Contact *c = head; c; c = c->next)
			{
				p.contacts.push_back({ c->low->index, c->high->index, c->state });
			}
		}
		p.rebuild = m_rebuild;
	}
	x.xferBool(&p.rebuild);
	x.xferVectorSize(p.records, 10 + 4 * kAxes * 2);
	for (Pending::SavedRecord &s : p.records)
	{
		x.xferObjectID(&s.id);
		x.xferUnsignedInt(&s.group);
		x.xferBool(&s.gone);
		x.xferBool(&s.placed);
		for (float &f : s.bounds)
		{
			x.xferReal(&f);
		}
	}
	const auto indexes = [&x](std::vector<std::uint32_t> &list) {
		x.xferVectorSize(list, 4);
		for (std::uint32_t &i : list)
		{
			x.xferUnsignedInt(&i);
		}
	};
	indexes(p.dirty);
	for (std::vector<std::uint32_t> &axis : p.axis)
	{
		indexes(axis);
	}
	for (std::vector<Pending::SavedPair> *list : { &p.pairs, &p.contacts })
	{
		x.xferVectorSize(*list, 12);
		for (Pending::SavedPair &s : *list)
		{
			x.xferUnsignedInt(&s.low);
			x.xferUnsignedInt(&s.high);
			x.xferInt(&s.count);
		}
	}
	if (x.isLoading())
	{
		m_pending = std::make_unique<Pending>(std::move(p));
	}
}

void CollisionManager::loadWithoutState()
{
	m_pending.reset(); // an earlier load that was refused before its post-process may have left one
}

// everything is checked first: a refused load leaves the manager as it was
void CollisionManager::loadPostProcess()
{
	if (!m_pending)
	{
		clearAll();
		for (Object *o = m_logic.getFirstObject(); o; o = o->getNextObject())
		{
			if (o->isInWorld() && !o->isOutOfCollisionManager())
			{
				registerObject(*o);
			}
		}
		return;
	}
	const std::unique_ptr<Pending> p = std::move(m_pending);
	const auto fail = [](const std::string &what) { throw XferException("collision manager: " + what); };
	const size_t n = p->records.size();
	std::vector<Object *> objects(n, nullptr);
	std::map<ObjectID, size_t> live; // looked up only
	size_t placed = 0;
	for (size_t i = 0; i < n; ++i)
	{
		const Pending::SavedRecord &s = p->records[i];
		placed += s.placed ? 1 : 0;
		if (s.gone)
		{
			continue;
		}
		objects[i] = m_logic.findObjectByID(s.id);
		if (!objects[i])
		{
			fail("the record of object " + std::to_string(s.id) + " has no object in the loaded game");
		}
		if (!live.emplace(s.id, i).second)
		{
			fail("object " + std::to_string(s.id) + " has two records");
		}
	}
	std::vector<char> seen(n, 0);
	for (std::uint32_t i : p->dirty)
	{
		if (i >= n || seen[i]++)
		{
			fail("the dirty list names record " + std::to_string(i) + " twice or beyond the records");
		}
	}
	for (size_t i = 0; i < n; ++i)
	{
		if (!seen[i] && (p->records[i].gone || !p->records[i].placed))
		{
			fail("the record of object " + std::to_string(p->records[i].id) + " is gone or not placed, but not on the dirty list");
		}
	}
	for (const std::vector<std::uint32_t> &axis : p->axis)
	{
		std::vector<char> ends(n * 2, 0);
		for (std::uint32_t e : axis)
		{
			if (e >= n * 2 || ends[e]++ || !p->records[e / 2].placed)
			{
				fail("an axis list names end " + std::to_string(e) + " twice or without a placed record");
			}
		}
		if (axis.size() != placed * 2)
		{
			fail("an axis list has " + std::to_string(axis.size()) + " ends for " + std::to_string(placed) + " placed records");
		}
	}
	std::map<std::pair<std::uint32_t, std::uint32_t>, int> counts; // id pair -> axes; looked up only
	size_t onEveryAxis = 0;
	for (const Pending::SavedPair &s : p->pairs)
	{
		if (s.low >= n || s.high >= n || p->records[s.low].id >= p->records[s.high].id || s.count < 1 || s.count > kAxes ||
			!counts.emplace(std::make_pair(p->records[s.low].id, p->records[s.high].id), s.count).second)
		{
			fail("a pair is out of range or listed twice");
		}
		onEveryAxis += s.count == kAxes ? 1 : 0;
	}
	std::set<std::pair<std::uint32_t, std::uint32_t>> met; // looked up only
	for (const Pending::SavedPair &s : p->contacts)
	{
		if (s.low >= n || s.high >= n || s.count < 0 || s.count > 2 ||
			!met.emplace(p->records[s.low].id, p->records[s.high].id).second)
		{
			fail("a contact is out of range or listed twice");
		}
		const auto pair = counts.find({ p->records[s.low].id, p->records[s.high].id });
		if (pair == counts.end() || pair->second != kAxes)
		{
			fail("the contact of objects " + std::to_string(p->records[s.low].id) + " and " + std::to_string(p->records[s.high].id) + " has no pair on both axes");
		}
	}
	if (p->contacts.size() != onEveryAxis)
	{
		fail(std::to_string(p->contacts.size()) + " contacts for " + std::to_string(onEveryAxis) + " pairs on both axes");
	}
	clearAll();
	m_rebuild = p->rebuild;
	std::vector<Record *> records(n);
	for (size_t i = n; i-- > 0;) // the list is linked at its head
	{
		const Pending::SavedRecord &s = p->records[i];
		Record *r = records[i] = newRecord(objects[i], s.id);
		r->group = s.group;
		r->placed = s.placed;
		for (int a = 0; a < kAxes; ++a)
		{
			r->upper[a].value = s.bounds[a * 2];
			r->lower[a].value = s.bounds[a * 2 + 1];
		}
		if (objects[i])
		{
			if (s.id >= m_byId.size())
			{
				m_byId.resize((size_t)s.id + 1, nullptr);
			}
			m_byId[s.id] = r;
		}
	}
	for (size_t i = p->dirty.size(); i-- > 0;)
	{
		pushDirty(*records[p->dirty[i]]);
	}
	for (int a = 0; a < kAxes; ++a)
	{
		End *prev = nullptr;
		for (std::uint32_t i : p->axis[a])
		{
			End *e = (i & 1) ? &records[i / 2]->upper[a] : &records[i / 2]->lower[a];
			e->prev = prev;
			(prev ? prev->next : m_axis[a]) = e;
			prev = e;
		}
	}
	for (const Pending::SavedPair &s : p->pairs)
	{
		linkPair(records[s.low], records[s.high], records[s.low]->id, records[s.high]->id, s.count);
	}
	for (size_t i = p->contacts.size(); i-- > 0;)
	{
		const Pending::SavedPair &s = p->contacts[i];
		addContact(records[s.low], records[s.high], records[s.low]->id, records[s.high]->id, s.count);
	}
}
