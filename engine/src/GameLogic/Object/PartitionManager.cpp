// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
//
// PartitionManager (lane MODULES-2): see PartitionManager.h for the target facts and the stop S-1020. Every float operation below is the retail instruction's
// counterpart through SimMath (x87 under PC24: pc24* and the wide carriers; the CRT floor / sqrt), in the retail operand order.

#include "GameLogic/Object/PartitionManager.h"

#include "Common/BuildAssistant.h"

#include "Common/JobSystem.h"
#include "Common/Player.h"
#include "Common/StateHash.h"
#include "Common/Team.h"
#include "Common/Xfer.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/NotifyCrushModules.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/ObjectGeometry.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SimMath.h"

#include <algorithm>
#include <cfloat>
#include <map>
#include <stdexcept>
#include <utility>

// the 0x30 byte entry of RW 0xA394F0 (Object + 0x4E8)
// Enhanced only. Soldiers in one formation search overlapping tiles.
// Keep a tile's candidates together, including the stored node bounds.
// Positions are deliberately live: earlier soldiers may already have moved.
struct PartitionManager::FormationBin
{
	struct Candidate
	{
		Entry *entry;
		Object *object;
		std::uint8_t x0, y0, x1, y1;
	};
	std::vector<Candidate> items;
};

struct PartitionManager::Entry
{
	Object *object = nullptr;
	ObjectID id = INVALID_ID;
	// + 0x08 / + 0x0C: the manager's entry list (newest first)
	Entry **allPrev = nullptr;
	Entry *allNext = nullptr;
	// + 0x10 / + 0x14: the node list (the slot that points at this entry, the next entry)
	Entry **nodePrev = nullptr;
	Entry *nodeNext = nullptr;
	// + 0x18 / + 0x1C: the dirty list
	Entry **dirtyPrev = nullptr;
	Entry *dirtyNext = nullptr;
	int layerPlus1 = 0;     ///< + 0x20
	std::uint32_t mask = 0; ///< + 0x24
	std::uint32_t x = 0;    ///< + 0x28
	std::uint32_t y = 0;    ///< + 0x2C
	// the port's cache of geometryOf(object) (performance): valid while the final override of the object's geometry source is geomKey
	mutable const ThingTemplate *geomKey = nullptr;
	mutable const Geometry *geom = nullptr;
	// lane MODCOMPAT-MOD1: an object with its own shape flags (Object::geometryShapes): its own values, valid for ownVersion (Object::geometryVersion)
	mutable bool ownValid = false;
	mutable std::uint32_t ownVersion = 0;
	mutable Geometry own;

	// Enhanced only. Live positions choose the candidate list, stored
	// quadtree nodes still determine membership and ITER_FASTEST order.
	// None of this is authoritative or saved.
	struct FormationLink
	{
		size_t index = 0;
		int bin = -1;
		std::uint32_t node = 0;
		std::uint64_t order = 0;
		std::uint8_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;
		bool leader = false;
		void unlink(std::vector<FormationBin> &bins)
		{
			if (bin < 0) return;
			auto &items = bins[bin].items;
			// Tile order is immaterial. Ordered queries still use node/order.
			if (index != items.size() - 1)
			{
				items[index] = items.back();
				items[index].entry->formation.index = index;
			}
			items.pop_back();
			bin = -1;
		}
	} formation;

	// A power-of-two grid wraps instead of clamping at the map boundary.
	// Aliases only add candidates. Leaders make wider queries than models.
	static constexpr int gridSize = 128;
	static constexpr int gridArea = gridSize * gridSize;
	static constexpr int overflowBin = gridArea * 2;
	static bool regular(const Coord3D &p)
	{
		constexpr float limit = 1048576.0f;
		return p.x >= -limit && p.x <= limit && p.y >= -limit && p.y <= limit;
	}
	static int tile(float v, bool leader)
	{
		// One tile spans 256 units for leaders, 32 for models.
		return SimMath::truncToInt32(SimMath::mulf32(v, leader ? 0x1p-8f : 0x1p-5f));
	}
	static int bucket(int x, int y, bool leader)
	{
		return (leader ? gridArea : 0) + (int)((unsigned)x & (gridSize - 1)) * gridSize + (int)((unsigned)y & (gridSize - 1));
	}

	void moveInGrid(std::vector<FormationBin> &bins)
	{
		const Coord3D &p = *object->getPosition();
		const bool leader = formation.leader;
		const int bin = regular(p) ? bucket(tile(p.x, leader), tile(p.y, leader), leader) : overflowBin;
		if (formation.bin == bin) return;
		formation.unlink(bins);
		auto &items = bins[bin].items;
		formation.bin = bin;
		formation.index = items.size();
		items.push_back({this, object, formation.x0, formation.y0, formation.x1, formation.y1});
	}

	void linkFormation(std::vector<FormationBin> &bins, std::uint32_t node, std::uint64_t order)
	{
		static const int horde = ObjectTemplateInfoBuilder::kindOfIndex("HORDE");
		formation.leader = object->isKindOf((unsigned)horde);
		formation.node = (std::uint32_t)layerPlus1 * kNodes + node;
		formation.order = order;
		// The highest differing cell bit is where insert stopped descending.
		// Every lower bit belongs to that node's rectangle too.
		static_assert(kDepth <= 8);
		unsigned low = mask;
		low |= low >> 1;
		low |= low >> 2;
		low |= low >> 4;
		formation.x0 = (std::uint8_t)(x & ~low);
		formation.y0 = (std::uint8_t)(y & ~low);
		formation.x1 = (std::uint8_t)(x | low);
		formation.y1 = (std::uint8_t)(y | low);
		moveInGrid(bins);
	}
};

namespace
{
const char *const kStopPartition =
	"[S-1020] partition: ThePartitionManager is RotWK's 21 loose quadtrees (RW 0xA3BD20 .. 0xA3C7D0, ported: registration, dirty update, range / region / "
	"closest queries, the STLport introsort of the hits; the geometry is the object's own GeometryInfo, its template's until a shape flag changes, lane "
	"MODCOMPAT-MOD1, and RW 0x68B244 marks the change); inference: "
	"the undetected defector bit (Object + 0x458 bit 1) is never set (no defection, S-141), distance type 4 (RW 0xA3C7D0 -> RW 0xAD2CE0) tests the object's shapes, "
	"a game without a map keeps the constructor's empty region (every object in cell 0, 0; getClosestObject's range clamps to 0: only a coincident or overlapping candidate can still be returned)";
} // namespace

PartitionManager::PartitionManager(GameLogic &logic)
	: m_logic(logic)
	, m_trees((size_t)kLayerCount, std::vector<Node>((size_t)kNodes))
{
	m_mineBit = ObjectTemplateInfoBuilder::kindOfIndex("MINE");
	// RW 0xA3BD20: the constructor sets the empty region (scale 1 / 0 under x87: +infinity)
	m_scale = SimMath::pc24DivD(1.0, 0.0);
}

PartitionManager::~PartitionManager() = default;

void PartitionManager::reset()
{
	for (Entry *e = m_entries; e; e = e->allNext)
	{
		e->geomKey = nullptr;
		e->geom = nullptr;
	}
	m_geometry.clear();
	m_ownGeometry.clear();
}

PartitionHits::~PartitionHits()
{
	if (m_owner)
	{
		m_owner->recycle(*m_pool, std::move(m_hits));
	}
}

std::vector<PartitionHit> PartitionManager::takeBuffer(PartitionHits::Pool &pool) const
{
	if (pool.empty())
	{
		return {};
	}
	std::vector<PartitionHit> v = std::move(pool.back());
	pool.pop_back();
	return v;
}

void PartitionManager::recycle(PartitionHits::Pool &pool, std::vector<PartitionHit> &&hits) const
{
	hits.clear();
	if (pool.size() < 16 && hits.capacity() != 0)
	{
		pool.push_back(std::move(hits));
	}
}

// ---- lane UBER-U2A: queries from job pool chunks (PartitionManager.h) -------------------------------------------------------------------------------------

namespace
{
thread_local PartitionManager::ThreadQueries *t_queries = nullptr; // the innermost scope this thread has open (any manager)
} // namespace

PartitionManager::ThreadQueries::ThreadQueries(const PartitionManager &manager)
	: m_manager(manager)
	, m_outer(t_queries)
{
	t_queries = this;
}

PartitionManager::ThreadQueries::~ThreadQueries()
{
	t_queries = m_outer;
}

PartitionManager::ThreadQueries *PartitionManager::threadScope() const
{
	for (ThreadQueries *q = t_queries; q; q = q->m_outer)
	{
		if (&q->m_manager == this)
		{
			return q;
		}
	}
	return nullptr;
}

PartitionHits::Pool &PartitionManager::hitPool() const
{
	ThreadQueries *q = threadScope();
	return q ? q->m_hitPool : m_hitPool;
}

void PartitionManager::prepareParallelQueries() const
{
	for (const Entry *e = m_entries; e; e = e->allNext)
	{
		if (e->object && !entryGeometryCurrent(*e))
		{
			entryGeometry(*e);
		}
	}
}

namespace
{
// GeometryInfo + 0x10 / + 0x14 / + 0x20 of a geometry (RW 0xAD2860)
PartitionManager::Geometry geometryFrom(const PathfindGeometry &pg)
{
	PartitionManager::Geometry g;
	g.circle = pg.boundingCircleRadius();          // GeometryInfo + 0x10 (RW 0xAD2860)
	g.sphere = pg.boundingSphereRadius();          // + 0x14
	// RW 0xAD2040 (the z extent of the active shapes, starting at 0 .. 0) and RW 0xAD2860: + 0x20 = (lo.z + hi.z) * 0.5
	float zlo = 0.0f, zhi = 0.0f;
	for (size_t i = 0; i < pg.shapeCount(); ++i)
	{
		const PathfindShape s = pg.shape(i);
		if (!s.active)
		{
			continue;
		}
		float lo, hi;
		if (s.type == PATHFIND_GEOMETRY_SPHERE)
		{
			lo = SimMath::pc24Sub(s.offsetZ, s.majorRadius);
			hi = SimMath::pc24Add(s.offsetZ, s.majorRadius);
		}
		else
		{
			lo = s.offsetZ;
			hi = SimMath::pc24Add(s.height, s.offsetZ);
		}
		if (lo <= zlo)
		{
			zlo = lo;
		}
		if (zhi <= hi)
		{
			zhi = hi;
		}
	}
	g.centerZ = SimMath::pc24Mul(SimMath::pc24Add(zlo, zhi), 0.5f);
	return g;
}
// the final override of the template whose GeometryInfo the object carries (Object::geometryTemplate; null for an object without a template)
const ThingTemplate *geometrySourceOf(const Object &obj)
{
	return obj.getTemplate() ? obj.geometryTemplate().getFinalOverride() : nullptr;
}
} // namespace

bool PartitionManager::entryGeometryCurrent(const Entry &e) const
{
	if (!e.object->geometryActive().empty())
	{
		return e.ownValid && e.ownVersion == e.object->geometryVersion();
	}
	return e.geom && e.geomKey == geometrySourceOf(*e.object);
}

const PartitionManager::Geometry &PartitionManager::entryGeometry(const Entry &e) const
{
	const bool current = entryGeometryCurrent(e);
	if (!current && threadScope())
	{
		// lane UBER-U2A: the fill below writes the entry and the shared template map; on a chunk's thread that is a race with the other chunks
		throw std::logic_error("partition: a query in a ThreadQueries scope needs object " + std::to_string(e.id) +
		                       "'s geometry, which is not current: call prepareParallelQueries before the parallel phase, and change no geometry in it");
	}
	if (!e.object->geometryActive().empty())
	{
		// lane MODCOMPAT-MOD1: RW reads the object's own GeometryInfo (Object + 0xB8 / + 0xBC / + 0xC8); a change marks the entry dirty (RW 0x68B244 -> 0xA39570)
		if (!current)
		{
			PathfindGeometry pg;
			ObjectGeometry::fillPathfindGeometry(e.object->geometryShapes(), pg);
			e.own = geometryFrom(pg);
			e.ownVersion = e.object->geometryVersion();
			e.ownValid = true;
		}
		return e.own;
	}
	// Sol review of MODCOMPAT-MOD1: the geometry's source (Object::geometryTemplate): a rebuild hole that took an unchanged building's GeometryInfo (RW
	// 0x699349, no flags of its own) carries the building's shapes, not its own template's
	if (!current)
	{
		const ThingTemplate *key = geometrySourceOf(*e.object);
		e.geom = &templateGeometryOf(key);
		e.geomKey = key;
	}
	return *e.geom;
}

std::vector<std::string> PartitionManager::stopLines()
{
	return { kStopPartition };
}

// ---- cells ---------------------------------------------------------------------------------------------------------------------------------------------------

namespace
{
// RW 0xA3AD30 / 0xA3ADA0: fld v; fsub lo; fmul scale; fild cells; fmulp; fstp qword; floor; fstp dword; fistp; clamp 0 .. cells - 1 (unsigned compare)
std::uint32_t cellIndex(float v, float lo, float scale)
{
	// On the fast path the PC24 subtraction and both nonzero
	// products stay normal in binary32. A positive result truncates to
	// the same cell as floor then fistp. Negative cells clamp to zero.
	// Retain the wide path for unusual scales, tiny deltas and overflow.
	static_assert(PartitionManager::kCells <= 256); // 2^20 * 256 fits int32
	const float delta = SimMath::subf32(v, lo);
	if (delta <= 0x1p20f && delta >= -0x1p20f && scale >= 0x1p-50f && scale <= 1.0f)
	{
		if (delta <= 0.0f) return 0;
		if (delta >= 0x1p-50f)
		{
			const float t = SimMath::mulf32(SimMath::mulf32(delta, scale), (float)PartitionManager::kCells);
			return t >= (float)PartitionManager::kCells ? (std::uint32_t)PartitionManager::kCells - 1 : (std::uint32_t)SimMath::truncToInt32(t);
		}
	}
	double t = SimMath::pc24SubW((double)v, (double)lo);
	t = SimMath::pc24MulW(t, (double)scale);
	t = SimMath::pc24MulW(t, (double)PartitionManager::kCells);
	const std::int32_t c = SimMath::fistp32((double)SimMath::fstpDword(SimMath::floorD(t)));
	if (c < 0)
	{
		return 0;
	}
	if ((std::uint32_t)c >= (std::uint32_t)PartitionManager::kCells)
	{
		return (std::uint32_t)PartitionManager::kCells - 1;
	}
	return (std::uint32_t)c;
}
} // namespace

std::uint32_t PartitionManager::cellX(float x) const
{
	return cellIndex(x, m_loX, m_scale);
}

std::uint32_t PartitionManager::cellY(float y) const
{
	return cellIndex(y, m_loY, m_scale);
}

const PartitionManager::Geometry &PartitionManager::geometryOf(const Object &obj) const
{
	if (!obj.geometryActive().empty())
	{
		// lane MODCOMPAT-MOD1: the object's own GeometryInfo (Object::geometryShapes)
		const ObjectID id = obj.getID();
		if (id < m_byId.size() && m_byId[id] && m_byId[id]->object == &obj)
		{
			return entryGeometry(*m_byId[id]);
		}
		if (threadScope())
		{
			// lane UBER-U2A: the cache below is a map shared by the threads; read only, and refused when it would have to be filled
			const auto it = m_ownGeometry.find(id);
			if (it == m_ownGeometry.end() || it->second.object != &obj || it->second.version != obj.geometryVersion())
			{
				throw std::logic_error("partition: a query in a ThreadQueries scope needs the geometry of object " + std::to_string(id) +
				                       ", which is out of the partition and not cached: ask for it before the parallel phase");
			}
			return it->second.g;
		}
		OwnGeometry &o = m_ownGeometry[id]; // an object out of the partition (looked up only, never iterated)
		if (o.object != &obj || o.version != obj.geometryVersion())
		{
			PathfindGeometry pg;
			ObjectGeometry::fillPathfindGeometry(obj.geometryShapes(), pg);
			o.g = geometryFrom(pg);
			o.object = &obj;
			o.version = obj.geometryVersion();
		}
		return o.g;
	}
	return templateGeometryOf(geometrySourceOf(obj)); // the geometry's source (entryGeometry)
}

const PartitionManager::Geometry &PartitionManager::templateGeometryOf(const ThingTemplate *key) const
{
	auto it = m_geometry.find(key);
	if (it != m_geometry.end())
	{
		return it->second;
	}
	if (threadScope())
	{
		// lane UBER-U2A: the map is shared by the threads (PartitionManager.h)
		throw std::logic_error(std::string("partition: a query in a ThreadQueries scope needs the geometry of template ") +
		                       (key ? key->getName().c_str() : "(none)") + ", which is not cached: ask for it before the parallel phase");
	}
	Geometry g;
	if (key)
	{
		PathfindGeometry pg;
		ObjectGeometry::fillPathfindGeometry(*key, pg); // throws on a row retail rejects
		g = geometryFrom(pg);
	}
	return m_geometry.emplace(key, g).first->second;
}

// RW 0xA3AF50
void PartitionManager::computeCells(const Entry &e, std::uint32_t &x, std::uint32_t &y, std::uint32_t &mask) const
{
	const float r = entryGeometry(e).circle;
	const Coord3D *pos = e.object->getPosition();
	x = cellX(SimMath::pc24Sub(pos->x, r));
	y = cellY(SimMath::pc24Sub(pos->y, r));
	const std::uint32_t x1 = cellX(SimMath::pc24Add(r, pos->x));
	const std::uint32_t y1 = cellY(SimMath::pc24Add(r, pos->y));
	mask = (x1 ^ x) | (y1 ^ y);
	if (mask != 0)
	{
		// the index of the highest set bit (the binary search of RW 0xA3AF7C .. 0xA3AFEA)
		std::uint32_t v = mask;
		unsigned bit = 0;
		if (v & 0xFFFF0000u)
		{
			v >>= 16;
			bit = 16;
		}
		if (v & 0xFF00u)
		{
			v >>= 8;
			bit |= 8;
		}
		if (v & 0xF0u)
		{
			v >>= 4;
			bit |= 4;
		}
		if (v & 0xCu)
		{
			v >>= 2;
			bit |= 2;
		}
		if (v & 2u)
		{
			bit |= 1;
		}
		x &= ~(1u << bit);
		y &= ~(1u << bit);
	}
}

int PartitionManager::layerOf(const Object &obj) const
{
	// RW 0x68EE53 (the undetected defector bit Object + 0x458 bit 1 is never set here: S-1020)
	const Player *player = obj.getControllingPlayer();
	if (!player)
	{
		return -1;
	}
	if (m_mineBit >= 0 && obj.isKindOf((unsigned)m_mineBit))
	{
		return -1;
	}
	const Team *team = obj.getTeam();
	if (!team || team->hasRelationshipOverrides())
	{
		return -1;
	}
	const int index = player->getPlayerIndex();
	// RW 0xA3B220: an index outside -1 .. 19 is -1
	if (index < -1 || index > kLayerCount - 2)
	{
		return -1;
	}
	return index;
}

// ---- links ---------------------------------------------------------------------------------------------------------------------------------------------------

// RW 0xA3B220
void PartitionManager::insert(Entry &e)
{
	computeCells(e, e.x, e.y, e.mask);
	const int layer = layerOf(*e.object);
	std::vector<Node> &tree = m_trees[(size_t)(layer + 1)];
	size_t node = 0;
	std::uint32_t stride = (std::uint32_t)kNodes;
	std::uint32_t bit = (std::uint32_t)kCells;
	for (;;)
	{
		stride >>= 2;
		if (stride == 0)
		{
			break;
		}
		bit >>= 1;
		if ((e.mask & bit) != 0)
		{
			break;
		}
		++tree[node].below;
		const std::uint32_t child = ((e.x & bit) != 0 ? 1u : 0u) + ((e.y & bit) != 0 ? 2u : 0u);
		node += (size_t)child * stride + 1;
	}
	Node &n = tree[node];
	e.nodePrev = &n.head;
	e.nodeNext = n.head;
	if (n.head)
	{
		n.head->nodePrev = &e.nodeNext;
	}
	n.head = &e;
	e.layerPlus1 = layer + 1;
	if (!m_formationBins.empty())
	{
		// An insertion always prepends, even when the object changed layer.
		const auto order = e.nodeNext ? e.nodeNext->formation.order + 1 : 0;
		e.linkFormation(m_formationBins, (std::uint32_t)node, order);
	}
}

// RW 0xA3B2E0: unlink, then the counts of the path the entry's stored cells give
void PartitionManager::remove(Entry &e)
{
	if (!m_formationBins.empty()) e.formation.unlink(m_formationBins);
	if (e.nodeNext)
	{
		e.nodeNext->nodePrev = e.nodePrev;
	}
	if (e.nodePrev)
	{
		*e.nodePrev = e.nodeNext;
	}
	e.nodePrev = nullptr;
	e.nodeNext = nullptr;
	std::vector<Node> &tree = m_trees[(size_t)e.layerPlus1];
	size_t node = 0;
	std::uint32_t stride = (std::uint32_t)kNodes;
	std::uint32_t bit = (std::uint32_t)kCells;
	for (;;)
	{
		stride >>= 2;
		if (stride == 0)
		{
			break;
		}
		bit >>= 1;
		if ((e.mask & bit) != 0)
		{
			break;
		}
		--tree[node].below;
		const std::uint32_t child = ((e.x & bit) != 0 ? 1u : 0u) + ((e.y & bit) != 0 ? 2u : 0u);
		node += (size_t)child * stride + 1;
	}
}

// RW 0xA3B370: every node list emptied (each entry's slot zeroed), every count 0
void PartitionManager::clearTrees()
{
	for (Entry *e = m_entries; e; e = e->allNext)
	{
		if (!m_formationBins.empty()) e->formation = {};
		if (e->nodePrev)
		{
			*e->nodePrev = nullptr;
		}
		e->nodePrev = nullptr;
		e->nodeNext = nullptr;
	}
	m_formationBins.clear();
	for (std::vector<Node> &tree : m_trees)
	{
		for (Node &n : tree)
		{
			n.below = 0;
			n.head = nullptr;
		}
	}
}

void PartitionManager::setRegion(float loX, float loY, float hiX, float hiY)
{
	// RW 0xA3B450
	clearTrees();
	m_loX = loX;
	m_loY = loY;
	m_hiX = hiX;
	m_hiY = hiY;
	const double w = SimMath::pc24SubW((double)hiX, (double)loX);
	const float h = SimMath::pc24Sub(hiY, loY);
	const double m = (w > (double)h) ? w : (double)h;
	m_scale = SimMath::pc24DivD(1.0, m);
	m_regionSet = true;
	for (Entry *e = m_entries; e; e = e->allNext)
	{
		insert(*e);
	}
}

void PartitionManager::registerObject(Object &obj)
{
	// RW 0xA3B580: an object that already has an entry is left alone
	const ObjectID id = obj.getID();
	if (id >= m_byId.size())
	{
		m_byId.resize((size_t)id + 1);
	}
	if (m_byId[id])
	{
		return;
	}
	try
	{
		(void)geometryOf(obj);
	}
	catch (const std::exception &e)
	{
		// a geometry row that does not parse (retail rejects it at the INI load): the object stays out of the partition and the error is reported, no default cells
		m_logic.reportError(std::string("partition: ") + e.what() + " (the object is not registered)");
		return;
	}
	std::unique_ptr<Entry> owned = std::make_unique<Entry>();
	Entry &e = *owned;
	e.object = &obj;
	e.id = id;
	// RW 0xA394F0: the head of the manager's entry list
	e.allPrev = &m_entries;
	e.allNext = m_entries;
	if (m_entries)
	{
		m_entries->allPrev = &e.allNext;
	}
	m_entries = &e;
	m_byId[id] = std::move(owned);
	++m_entryCount;
	insert(e);
}

void PartitionManager::unRegisterObject(Object &obj)
{
	// RW 0xA3B610
	const ObjectID id = obj.getID();
	if (id >= m_byId.size() || !m_byId[id] || m_byId[id]->object != &obj)
	{
		return;
	}
	Entry &e = *m_byId[id];
	remove(e);
	// RW 0xA39530: off the dirty list, then off the entry list
	if (e.dirtyPrev)
	{
		if (e.dirtyNext)
		{
			e.dirtyNext->dirtyPrev = e.dirtyPrev;
		}
		*e.dirtyPrev = e.dirtyNext;
	}
	if (e.allNext)
	{
		e.allNext->allPrev = e.allPrev;
	}
	*e.allPrev = e.allNext;
	m_byId[id].reset();
	--m_entryCount;
}

bool PartitionManager::isRegistered(const Object &obj) const
{
	const ObjectID id = obj.getID();
	return id < m_byId.size() && m_byId[id] && m_byId[id]->object == &obj;
}

void PartitionManager::markDirty(Object &obj)
{
	// RW 0xA39570
	const ObjectID id = obj.getID();
	if (id >= m_byId.size() || !m_byId[id] || m_byId[id]->object != &obj)
	{
		return;
	}
	Entry &e = *m_byId[id];
	// A second move in this frame may have crossed another tile even
	// though the entry is already queued for the next tree update.
	if (!m_formationBins.empty()) e.moveInGrid(m_formationBins);
	if (e.dirtyPrev)
	{
		return;
	}
	e.dirtyPrev = &m_dirty;
	e.dirtyNext = m_dirty;
	if (m_dirty)
	{
		m_dirty->dirtyPrev = &e.dirtyNext;
	}
	m_dirty = &e;
}

void PartitionManager::update()
{
	// RW 0xA3B4E0: from the head until the list is empty. Performance (every profile, the same result): whether each entry moved (its layer, else its cells)
	// is a pure function of the entry and its object (re-linking marks nothing dirty), so the job pool tests the dirty entries first; the entries then leave
	// the list and are re-linked on this thread in the list's order, as before. entryGeometry fills caches on first use (the shared template geometry map,
	// ObjectGeometry's shapes, the entry's own copy): an entry whose geometry is not current is resolved here, so the jobs only read
	m_dirtyScan.clear();
	for (Entry *e = m_dirty; e; e = e->dirtyNext)
	{
		if (!entryGeometryCurrent(*e))
		{
			entryGeometry(*e);
		}
		m_dirtyScan.push_back(e);
	}
	m_dirtyMoved.resize(m_dirtyScan.size());
	constexpr size_t kEntriesPerJob = 256;
	JobSystem::logic().parallelFor(m_dirtyScan.size(), kEntriesPerJob, [this](size_t, size_t begin, size_t end) {
		for (size_t i = begin; i < end; ++i)
		{
			const Entry &e = *m_dirtyScan[i];
			bool moved = (e.layerPlus1 != layerOf(*e.object) + 1);
			if (!moved)
			{
				std::uint32_t x, y, mask;
				computeCells(e, x, y, mask);
				moved = (x != e.x || y != e.y || mask != e.mask);
			}
			m_dirtyMoved[i] = moved ? 1 : 0;
		}
	});
	for (size_t i = 0; i < m_dirtyScan.size(); ++i)
	{
		Entry *e = m_dirtyScan[i];
		if (e->dirtyNext)
		{
			e->dirtyNext->dirtyPrev = e->dirtyPrev;
		}
		*e->dirtyPrev = e->dirtyNext;
		e->dirtyPrev = nullptr;
		e->dirtyNext = nullptr;
		if (m_dirtyMoved[i])
		{
			remove(*e);
			insert(*e);
		}
	}
}

size_t PartitionManager::dirtyCount() const
{
	size_t n = 0;
	for (const Entry *e = m_dirty; e; e = e->dirtyNext)
	{
		++n;
	}
	return n;
}

bool PartitionManager::entryCells(const Object &obj, int &layer, std::uint32_t &x, std::uint32_t &y, std::uint32_t &mask) const
{
	const ObjectID id = obj.getID();
	if (id >= m_byId.size() || !m_byId[id] || m_byId[id]->object != &obj)
	{
		return false;
	}
	const Entry &e = *m_byId[id];
	layer = e.layerPlus1 - 1;
	x = e.x;
	y = e.y;
	mask = e.mask;
	return true;
}

// ---- queries -------------------------------------------------------------------------------------------------------------------------------------------------

std::uint32_t PartitionManager::layerMask(const PartitionFilterList &filters) const
{
	// RW 0xA3C51C .. 0xA3C537: no filter: every layer (-1); else (AND of the masks) * 2 + 1
	if (filters.empty())
	{
		return 0xFFFFFFFFu;
	}
	std::uint32_t m = 0xFFFFFFFFu; // RW 0xA39490
	for (const PartitionFilter *f : filters)
	{
		m &= f->playerLayerMask();
	}
	return m * 2u + 1u;
}

bool PartitionManager::allowed(Object &obj, const PartitionFilterList &filters) const
{
	for (PartitionFilter *f : filters)
	{
		if (!f->allow(obj))
		{
			return false;
		}
	}
	return true;
}

// the distance functions of RW table 0xDBDAF8: the x87 register value (24-bit significand, the wide exponent of the carrier)
// RW 0xA3A7A0: dy, dx; dx^2 + dy^2
static double centerDistance2D(const Coord3D &c, const Coord3D &p)
{
	const double dy = SimMath::pc24SubW((double)p.y, (double)c.y);
	const double dx = SimMath::pc24SubW((double)p.x, (double)c.x);
	return SimMath::pc24AddW(SimMath::pc24MulW(dx, dx), SimMath::pc24MulW(dy, dy));
}

double PartitionManager::distance(DistanceCalculationType type, const Coord3D &c, const Entry &e, float radiusSqr) const
{
	return distanceTo(type, c, *e.object, entryGeometry(e), radiusSqr);
}

// lane PORT-37 (issue fork issue 122): the same test for a caller that holds the object itself — radius damage walks the object list (S-321) and needs the shape of
// RW 0xA39340's query without a query (the object's entry may not exist: an INERT object is outside the partition). One distance implementation for both.
double PartitionManager::distanceTo(DistanceCalculationType type, const Coord3D &c, const Object &object, const Geometry &geometry, float radiusSqr) const
{
	const Coord3D *p = object.getPosition();
	switch (type)
	{
		case FROM_CENTER_3D:
		{
			// RW 0xA3A7D0: dz, dy, dx; (dx^2 + dy^2) + dz^2
			const double dz = SimMath::pc24SubW((double)p->z, (double)c.z);
			const double dy = SimMath::pc24SubW((double)p->y, (double)c.y);
			const double dx = SimMath::pc24SubW((double)p->x, (double)c.x);
			const double s = SimMath::pc24AddW(SimMath::pc24MulW(dx, dx), SimMath::pc24MulW(dy, dy));
			return SimMath::pc24AddW(s, SimMath::pc24MulW(dz, dz));
		}
		case FROM_BOUNDINGSPHERE_2D:
		{
			// RW 0xA3AE50: the sum stored as a float, fsqrt, minus the bounding circle radius, squared, negated when negative
			const double dy = SimMath::pc24SubW((double)p->y, (double)c.y);
			const double dx = SimMath::pc24SubW((double)p->x, (double)c.x);
			const float s = SimMath::fstpDword(SimMath::pc24AddW(SimMath::pc24MulW(dx, dx), SimMath::pc24MulW(dy, dy)));
			const double d = SimMath::pc24SubW(SimMath::sqrtPC24((double)s), (double)geometry.circle);
			const double sq = SimMath::pc24MulW(d, d);
			return (d < 0.0) ? -sq : sq;
		}
		case FROM_BOUNDINGSPHERE_3D:
		{
			// RW 0xA3AEB0: dx, dy, dz stored as floats, dz += the geometry's centre height (stored), ((dy^2 + dx^2) + dz^2), fsqrt, minus the bounding sphere radius
			const Geometry &g = geometry;
			const float dx = SimMath::pc24Sub(p->x, c.x);
			const float dy = SimMath::pc24Sub(p->y, c.y);
			float dz = SimMath::pc24Sub(p->z, c.z);
			dz = SimMath::pc24Add(g.centerZ, dz);
			double s = SimMath::pc24AddW(SimMath::pc24MulW((double)dy, (double)dy), SimMath::pc24MulW((double)dx, (double)dx));
			s = SimMath::pc24AddW(s, SimMath::pc24MulW((double)dz, (double)dz));
			const double d = SimMath::pc24SubW(SimMath::sqrtPC24(s), (double)g.sphere);
			const double sq = SimMath::pc24MulW(d, d);
			return (d < 0.0) ? -sq : sq;
		}
		case FROM_GEOMETRY_OVERLAP:
		{
			// RW 0xA3C7D0: a static GeometryInfo (RW 0xDEF920, built once by RW 0x450429(SPHERE, small, 2, 2, 2)) whose first shape's major radius
			// (+ 0x08) becomes fsqrt(radiusSqr) (the float argument, fstp dword; RW 0xAD2860 then only refreshes its bounds); the entry's own
			// geometry (proxy vslot 0) CollidesWith (RW 0xAD2CE0) at the object's position (vslot 1) and angle (vslot 2) against that sphere at the
			// centre with angle 0: 0.0 (RW 0xC1B594) on a hit, else FLT_MAX (RW 0xBD1910)
			ObjectGeometry::Shape sphere;
			sphere.type = ObjectGeometry::SHAPE_SPHERE;
			sphere.height = 2.0f;
			sphere.majorRadius = SimMath::fstpDword(SimMath::sqrtPC24((double)radiusSqr));
			sphere.minorRadius = 2.0f;
			const std::vector<ObjectGeometry::Shape> query = { sphere };
			if (!object.getTemplate())
			{
				throw std::logic_error("partition: distance type 4 (RW 0xA3C7D0) on an object without a template");
			}
			const bool hit = NotifyCrushModules::geometriesOverlap(object.geometryShapes(), *p, object.getOrientation(), query, c, 0.0f);
			return hit ? 0.0 : (double)FLT_MAX;
		}
		case FROM_CENTER_2D:
		default:
			return centerDistance2D(c, *p);
	}
}

// lane PORT-37: RW 0xA3C4E0's test for one object (the walk's own arithmetic above), for callers that hold the object and not its entry
bool PartitionManager::withinRange(DistanceCalculationType type, const Coord3D &center, const Object &obj, float radius) const
{
	const float radiusSqr = SimMath::pc24Mul(radius, radius); // RW 0xA3C4E0
	const double d = distanceTo(type, center, obj, geometryOf(obj), radiusSqr);
	return !(d > (double)radiusSqr); // RW 0xA3A8AB: fcomp; test ah, 0x41; je — only "greater" rejects, a NaN passes
}

// Not retail (performance): a bound in binary64 (SSE, deterministic) of the distance() value of a bounding type. The exact value carries at most a few
// 2^-24 relative roundings (the PC24 differences, squares, sums, the float store of type 2, the PC24 root and radius subtraction), so a candidate whose
// bound exceeds radiusSqr by the relative margin 1e-5, after an absolute margin of 1e-5 of the magnitudes involved, is rejected by the exact test as
// well. A NaN compares false and goes to the exact test; so does every candidate near the boundary. The bound never decides anything itself, it only
// skips an exact test that would reject. Its arithmetic is SimMath's (one SSE2 rounding each, tools/sim/sim_audit.py); the centre types are not bounded:
// their exact test (no square root) costs no more than the bound would.
inline bool PartitionManager::surelyBeyond(DistanceCalculationType type, const Coord3D &c, const Entry &e, double radiusSqr) const
{
	if (type != FROM_BOUNDINGSPHERE_2D && type != FROM_BOUNDINGSPHERE_3D)
	{
		return false;
	}
	using SimMath::addD;
	using SimMath::mulD;
	using SimMath::subD;
	const Coord3D *p = e.object->getPosition();
	const double limit = mulD(radiusSqr, 1.00001);
	const double dx = subD((double)p->x, (double)c.x);
	const double dy = subD((double)p->y, (double)c.y);
	const double s2 = addD(mulD(dx, dx), mulD(dy, dy));
	if (type == FROM_BOUNDINGSPHERE_2D)
	{
		const double r = (double)entryGeometry(e).circle;
		const double q = SimMath::sqrtd(s2);
		const double err = addD(mulD(addD(q, SimMath::absD(r)), 1.0e-5), 1.0e-20);
		const double lo = subD(subD(q, r), err);
		return lo > 0.0 && mulD(lo, lo) > limit;
	}
	const Geometry &g = entryGeometry(e);
	const double dz0 = subD((double)p->z, (double)c.z);
	const double dz = addD(dz0, (double)g.centerZ);
	const double q = SimMath::sqrtd(addD(s2, mulD(dz, dz)));
	const double mag = addD(addD(q, SimMath::absD((double)g.sphere)), addD(SimMath::absD((double)g.centerZ), SimMath::absD(dz0)));
	const double err = addD(mulD(mag, 1.0e-5), 1.0e-20);
	const double lo = subD(subD(q, (double)g.sphere), err);
	return lo > 0.0 && mulD(lo, lo) > limit;
}

// RW 0xA3A860 (the recursion kept as written: the node's list, then the children 0, 1 (y low), 2, 3 (y high) that overlap the cell rectangle)
void PartitionManager::walk(const Node *node, std::uint32_t childNodes, int x0, int y0, int x1, int y1, int nodeX, int nodeY, int size, const Coord3D *center,
                            const PartitionRegion *region, double radiusSqr, DistanceCalculationType type, const PartitionFilterList &filters,
                            const WalkOptions &options, std::vector<PartitionHit> &out) const
{
	for (;;)
	{
		for (const Entry *e = node->head; e; e = e->nodeNext)
		{
			float stored;
			if (!center)
			{
				// RW 0xA3A8C3: the position inside [lo, hi] (a NaN passes), the distance from the rectangle's centre
				const Coord3D *p = e->object->getPosition();
				if (p->x < region->loX || p->x > region->hiX || p->y < region->loY || p->y > region->hiY)
				{
					continue;
				}
				const double cx = SimMath::pc24MulW(SimMath::pc24AddW((double)region->loX, (double)region->hiX), 0.5);
				const double cy = SimMath::pc24MulW(SimMath::pc24AddW((double)region->loY, (double)region->hiY), 0.5);
				const double dy = SimMath::pc24SubW((double)p->y, cy);
				const double dx = SimMath::pc24SubW((double)p->x, cx);
				stored = SimMath::fstpDword(SimMath::pc24AddW(SimMath::pc24MulW(dx, dx), SimMath::pc24MulW(dy, dy)));
			}
			else
			{
				if (options.preFilter && !options.preFilter->allow(*e->object))
				{
					continue; // lane UBER-3W: the chain's first filter refuses it (a pure one; asked before the distance's square root)
				}
				if (options.preReject && surelyBeyond(type, *center, *e, radiusSqr))
				{
					continue; // the exact test below would reject it (performance)
				}
				const double d = distance(type, *center, *e, (float)radiusSqr);
				stored = SimMath::fstpDword(d); // RW 0xA3A8AB fst dword
				if (d > radiusSqr)              // fcomp; test ah, 0x41; je: only "greater" rejects (a NaN passes)
				{
					continue;
				}
			}
			Object *obj = e->object; // RW proxy slot 3 (never null for a live entry)
			if (!filters.empty() && !allowed(*obj, filters))
			{
				continue;
			}
			out.push_back(PartitionHit{ obj, stored });
		}
		if (node->below == 0)
		{
			return;
		}
		size = size / 2;
		const int midY = nodeY + size;
		const int midX = nodeX + size;
		const Node *first = node + 1;
		if (y0 < midY)
		{
			if (x0 < midX)
			{
				walk(first, childNodes >> 2, x0, y0, x1, y1, nodeX, nodeY, size, center, region, radiusSqr, type, filters, options, out);
			}
			if (midX <= x1)
			{
				walk(first + childNodes, childNodes >> 2, x0, y0, x1, y1, midX, nodeY, size, center, region, radiusSqr, type, filters, options, out);
			}
		}
		if (y1 < midY)
		{
			return;
		}
		if (x0 < midX)
		{
			walk(first + 2 * (size_t)childNodes, childNodes >> 2, x0, y0, x1, y1, nodeX, midY, size, center, region, radiusSqr, type, filters, options, out);
		}
		if (x1 < midX)
		{
			return;
		}
		node = first + 3 * (size_t)childNodes;
		childNodes >>= 2;
		nodeX = midX;
		nodeY = midY;
	}
}

PartitionHits PartitionManager::iterateObjectsInRange(const Coord3D &center, float radius, DistanceCalculationType type, PartitionFilterList filters,
                                                      IterOrderType order) const
{
	// RW 0xA3C4E0
	if ((int)type < 0 || (int)type > 4)
	{
		type = FROM_CENTER_2D;
	}
	std::uint32_t layers = layerMask(filters);
	const int x0 = (int)cellX(SimMath::pc24Sub(center.x, radius));
	const int x1 = (int)cellX(SimMath::pc24Add(radius, center.x));
	const int y0 = (int)cellY(SimMath::pc24Sub(center.y, radius));
	const int y1 = (int)cellY(SimMath::pc24Add(radius, center.y));
	const float radiusSqr = SimMath::pc24Mul(radius, radius);
	WalkOptions options;
	options.preReject = m_preReject && !(x0 == 0 && y0 == 0 && x1 == kCells - 1 && y1 == kCells - 1);
	options.preFilter = (filters.begin() != filters.end() && (*filters.begin())->beforeDistance()) ? *filters.begin() : nullptr;
	PartitionHits::Pool &pool = hitPool();
	std::vector<PartitionHit> out = takeBuffer(pool);
	for (int i = 0; i < kLayerCount; ++i)
	{
		if ((layers & 1u) != 0)
		{
			walk(m_trees[(size_t)i].data(), (std::uint32_t)kNodes >> 2, x0, y0, x1, y1, 0, 0, kCells, &center, nullptr, (double)radiusSqr, type, filters,
			     options, out);
		}
		layers >>= 1;
	}
	sortHits(out, order);
	return PartitionHits(*this, pool, std::move(out));
}

PartitionHits PartitionManager::iterateObjectsInRegion(const PartitionRegion &region, PartitionFilterList filters, IterOrderType order) const
{
	// RW 0xA3C4E0 with no center: the cell rectangle of the region's corners
	std::uint32_t layers = layerMask(filters);
	const int x0 = (int)cellX(region.loX);
	const int x1 = (int)cellX(region.hiX);
	const int y0 = (int)cellY(region.loY);
	const int y1 = (int)cellY(region.hiY);
	PartitionHits::Pool &pool = hitPool();
	std::vector<PartitionHit> out = takeBuffer(pool);
	const WalkOptions options; // a region walk asks no pre-filter and no pre-reject (both are range tests)
	for (int i = 0; i < kLayerCount; ++i)
	{
		if ((layers & 1u) != 0)
		{
			walk(m_trees[(size_t)i].data(), (std::uint32_t)kNodes >> 2, x0, y0, x1, y1, 0, 0, kCells, nullptr, &region, 0.0, FROM_CENTER_2D, filters, options,
			     out);
		}
		layers >>= 1;
	}
	sortHits(out, order);
	return PartitionHits(*this, pool, std::move(out));
}

PartitionHits PartitionManager::iterateAllObjects(PartitionFilterList filters) const
{
	// RW 0xA3C6F0: the entry list from its head (+ 0x114); an entry's object (its vslot) that exists and passes the filter chain is appended
	PartitionHits::Pool &pool = hitPool();
	std::vector<PartitionHit> out = takeBuffer(pool);
	for (const Entry *e = m_entries; e; e = e->allNext)
	{
		if (e->object && allowed(*e->object, filters))
		{
			out.push_back(PartitionHit{ e->object, 0.0f });
		}
	}
	return PartitionHits(*this, pool, std::move(out));
}

// ---- RW 0xA3A6B0 / 0xA3A700: STLport sort of (object, distance) pairs ------------------------------------------------------------------------------------------

namespace
{
template <class Less>
struct HitSort
{
	Less less;
	typedef PartitionHit T;

	// RW 0xA397B0 __push_heap
	void pushHeap(T *first, int hole, int top, T value)
	{
		int parent = (hole - 1) / 2;
		while (hole > top && less(first[parent], value))
		{
			first[hole] = first[parent];
			hole = parent;
			parent = (hole - 1) / 2;
		}
		first[hole] = value;
	}
	// RW 0xA399E0 __adjust_heap
	void adjustHeap(T *first, int hole, int len, T value)
	{
		const int top = hole;
		int second = 2 * hole + 2;
		while (second < len)
		{
			if (less(first[second], first[second - 1]))
			{
				--second;
			}
			first[hole] = first[second];
			hole = second;
			second = 2 * (second + 1);
		}
		if (second == len)
		{
			first[hole] = first[second - 1];
			hole = second - 1;
		}
		pushHeap(first, hole, top, value);
	}
	// RW 0xA39C60 make_heap, RW 0xA3A2A0 partial_sort (middle == last), RW 0xA3A0D0 sort_heap
	void partialSort(T *first, T *middle, T *last)
	{
		const int len = (int)(middle - first);
		if (len >= 2)
		{
			int parent = (len - 2) / 2;
			for (;;)
			{
				adjustHeap(first, parent, len, first[parent]);
				if (parent == 0)
				{
					break;
				}
				--parent;
			}
		}
		for (T *i = middle; i < last; ++i)
		{
			if (less(*i, *first))
			{
				T v = *i;
				*i = *first;
				adjustHeap(first, 0, len, v);
			}
		}
		while (middle - first > 1)
		{
			--middle;
			T v = *middle;
			*middle = *first;
			adjustHeap(first, 0, (int)(middle - first), v);
		}
	}
	// RW 0xA3A580 __median
	const T &median(const T &a, const T &b, const T &c)
	{
		if (less(a, b))
		{
			if (less(b, c))
			{
				return b;
			}
			if (less(a, c))
			{
				return c;
			}
			return a;
		}
		if (less(a, c))
		{
			return a;
		}
		if (less(b, c))
		{
			return c;
		}
		return b;
	}
	// RW 0xA39AE0 __unguarded_partition
	T *partition(T *first, T *last, T pivot)
	{
		for (;;)
		{
			while (less(*first, pivot))
			{
				++first;
			}
			--last;
			while (less(pivot, *last))
			{
				--last;
			}
			if (!(first < last))
			{
				return first;
			}
			std::swap(*first, *last);
			++first;
		}
	}
	// RW 0xA3A4F0 __introsort_loop (threshold 16 elements)
	void introsortLoop(T *first, T *last, int depth)
	{
		while (last - first > 16)
		{
			if (depth == 0)
			{
				partialSort(first, last, last);
				return;
			}
			--depth;
			const T pivot = median(*first, *(first + (last - first) / 2), *(last - 1));
			T *cut = partition(first, last, pivot);
			introsortLoop(cut, last, depth);
			last = cut;
		}
	}
	// RW 0xA39730 __unguarded_linear_insert
	void unguardedLinearInsert(T *last, T value)
	{
		T *next = last - 1;
		while (less(value, *next))
		{
			*last = *next;
			last = next;
			--next;
		}
		*last = value;
	}
	// RW 0xA39FD0 __linear_insert, RW 0xA3A220 __insertion_sort
	void insertionSort(T *first, T *last)
	{
		if (first == last)
		{
			return;
		}
		for (T *i = first + 1; i != last; ++i)
		{
			T value = *i;
			if (less(value, *first))
			{
				for (T *p = i; p != first; --p)
				{
					*p = *(p - 1);
				}
				*first = value;
			}
			else
			{
				unguardedLinearInsert(i, value);
			}
		}
	}
	// RW 0xA3A410 __final_insertion_sort, RW 0xA39920 __unguarded_insertion_sort
	void finalInsertionSort(T *first, T *last)
	{
		if (last - first > 16)
		{
			insertionSort(first, first + 16);
			for (T *i = first + 16; i != last; ++i)
			{
				unguardedLinearInsert(i, *i);
			}
		}
		else
		{
			insertionSort(first, last);
		}
	}
	void sort(T *first, T *last)
	{
		if (first == last)
		{
			return;
		}
		int lg = 0; // RW 0xA3A6B0: __lg(n) * 2
		for (std::ptrdiff_t n = last - first; n != 1; n >>= 1)
		{
			++lg;
		}
		introsortLoop(first, last, lg * 2);
		finalInsertionSort(first, last);
	}
};

struct NearToFar
{
	bool operator()(const PartitionHit &a, const PartitionHit &b) const { return a.distSqr < b.distSqr; }
};
struct FarToNear
{
	bool operator()(const PartitionHit &a, const PartitionHit &b) const { return b.distSqr < a.distSqr; }
};
struct CheapToExpensive
{
	// RW 0x950624 (SimpleObjectIterator::sort RW 0x952EE1 case 3): unsigned 16-bit ThingTemplate + 0x5EA (BuildCost)
	bool operator()(const PartitionHit &a, const PartitionHit &b) const
	{
		const unsigned ca = (a.object && a.object->getTemplate()) ? BuildAssistant::buildCost(*a.object->getTemplate()) : 0u;
		const unsigned cb = (b.object && b.object->getTemplate()) ? BuildAssistant::buildCost(*b.object->getTemplate()) : 0u;
		return ca < cb;
	}
};
struct ExpensiveToCheap
{
	// RW 0x95064B (SimpleObjectIterator::sort RW 0x952EE1 case 4): unsigned 16-bit ThingTemplate + 0x5EA (BuildCost)
	bool operator()(const PartitionHit &a, const PartitionHit &b) const
	{
		const unsigned ca = (a.object && a.object->getTemplate()) ? BuildAssistant::buildCost(*a.object->getTemplate()) : 0u;
		const unsigned cb = (b.object && b.object->getTemplate()) ? BuildAssistant::buildCost(*b.object->getTemplate()) : 0u;
		return cb < ca;
	}
};
} // namespace

// RW 0x952EE1 (SimpleObjectIterator::sort)
void PartitionManager::sortHits(std::vector<PartitionHit> &hits, IterOrderType order)
{
	if (hits.empty())
	{
		return;
	}
	if (order == ITER_SORTED_NEAR_TO_FAR)
	{
		HitSort<NearToFar>{}.sort(hits.data(), hits.data() + hits.size());
	}
	else if (order == ITER_SORTED_FAR_TO_NEAR)
	{
		HitSort<FarToNear>{}.sort(hits.data(), hits.data() + hits.size());
	}
	else if (order == ITER_SORTED_CHEAP_TO_EXPENSIVE)
	{
		HitSort<CheapToExpensive>{}.sort(hits.data(), hits.data() + hits.size());
	}
	else if (order == ITER_SORTED_EXPENSIVE_TO_CHEAP)
	{
		HitSort<ExpensiveToCheap>{}.sort(hits.data(), hits.data() + hits.size());
	}
}

// ---- RW 0xA3BDB0: the closest object -------------------------------------------------------------------------------------------------------------------------

// a node of the search (24 bytes in RW: key, node, child node count, x, y, size)
struct PartitionManager::SearchNode
{
	std::int32_t key = 0;
	const void *node = nullptr;
	std::uint32_t childNodes = 0;
	std::int32_t x = 0, y = 0, size = 0;
};

namespace
{
using SearchNode = PartitionManager::SearchNode;

// RW 0xA3B0A0 __push_heap (a max-heap on the key: `parent.key < value.key` moves the parent down)
void searchPushHeap(SearchNode *first, int hole, int top, SearchNode value)
{
	while (top < hole)
	{
		const int parent = (hole - 1) / 2;
		if (value.key <= first[parent].key)
		{
			break;
		}
		first[hole] = first[parent];
		hole = parent;
	}
	first[hole] = value;
}

// RW 0xA3B140 __adjust_heap
void searchAdjustHeap(SearchNode *first, int hole, int len, SearchNode value)
{
	const int top = hole;
	int second = 2 * hole + 2;
	while (second < len)
	{
		if (first[second].key < first[second - 1].key)
		{
			--second;
		}
		first[hole] = first[second];
		hole = second;
		second = 2 * second + 2;
	}
	if (second == len)
	{
		first[hole] = first[second - 1];
		hole = second - 1;
	}
	searchPushHeap(first, hole, top, value);
}

// RW 0xA3C1A0 .. 0xA3C24A: ((p -+ r) - lo) * cells * scale, floored and clamped (the order differs from RW 0xA3AD30)
std::uint32_t boundCell(double edge, float lo, float scale)
{
	double t = SimMath::pc24SubW(edge, (double)lo);
	t = SimMath::pc24MulW(t, (double)PartitionManager::kCells);
	t = SimMath::pc24MulW(t, (double)scale);
	const std::int32_t c = SimMath::fistp32((double)SimMath::fstpDword(SimMath::floorD(t)));
	if (c < 0)
	{
		return 0;
	}
	if ((std::uint32_t)c >= (std::uint32_t)PartitionManager::kCells)
	{
		return (std::uint32_t)PartitionManager::kCells - 1;
	}
	return (std::uint32_t)c;
}
} // namespace

Object *PartitionManager::getClosestObject(const Coord3D &center, float maxDist, DistanceCalculationType type, PartitionFilterList filters,
                                           const PartitionRegion *within, float *distSqrOut) const
{
	// RW 0xA3BDC9: a type outside 0 .. 3 is 0
	if ((int)type < 0 || (int)type > 3)
	{
		type = FROM_CENTER_2D;
	}
	std::uint32_t layers = layerMask(filters);
	// lane UBER-2A (performance): the heap's storage is kept between calls (no allocation per scan); a nested query (a filter that scans) finds it taken and
	// makes its own
	// lane UBER-U2A: in a ThreadQueries scope, the scope's storage (PartitionManager.h)
	ThreadQueries *scope = threadScope();
	std::vector<SearchNode> &kept = scope ? scope->m_searchHeap : m_searchHeap;
	std::vector<SearchNode> heap;
	heap.swap(kept);
	heap.clear();
	struct GiveBack
	{
		std::vector<SearchNode> &heap, &keep;
		~GiveBack()
		{
			if (keep.capacity() < heap.capacity())
			{
				heap.clear();
				keep.swap(heap);
			}
		}
	} giveBack{ heap, kept };
	// RW 0xA3BE70: one root per walked layer, appended (all keys 0)
	for (int i = 0; i < kLayerCount; ++i)
	{
		if ((layers & 1u) != 0)
		{
			SearchNode n;
			n.node = m_trees[(size_t)i].data();
			n.childNodes = (std::uint32_t)kNodes >> 2;
			n.size = kCells;
			heap.push_back(n);
		}
		layers >>= 1;
	}
	// RW 0xA3BF21: a distance below 1e-5 finds nothing (a NaN goes on)
	if (maxDist < 9.99999975e-06f)
	{
		return nullptr;
	}
	// RW 0xA3BF3C: the distance in cells is kept below 32766
	const double perCell = SimMath::pc24MulW((double)kCells, (double)m_scale);
	if (SimMath::pc24MulW((double)maxDist, perCell) > 32766.0)
	{
		maxDist = SimMath::pc24DivD(32766.0, perCell);
	}
	float best = SimMath::pc24Mul(maxDist, maxDist);
	const std::int32_t cellsRadius = SimMath::fistp32((double)SimMath::fstpDword(SimMath::ceilD(SimMath::pc24MulW(perCell, (double)maxDist))));
	std::int32_t bound = (std::int32_t)((std::uint32_t)(cellsRadius + 1) * (std::uint32_t)(cellsRadius + 1));
	const std::int32_t qx = (std::int32_t)cellX(center.x);
	const std::int32_t qy = (std::int32_t)cellY(center.y);
	std::int32_t rx0 = 0, rx1 = 0, ry0 = 0, ry1 = 0;
	if (within)
	{
		rx0 = (std::int32_t)cellX(within->loX);
		rx1 = (std::int32_t)cellX(within->hiX);
		ry0 = (std::int32_t)cellY(within->loY);
		ry1 = (std::int32_t)cellY(within->hiY);
	}
	Object *winner = nullptr;
	float winnerDist = best;
	while (!heap.empty())
	{
		if (heap.front().key > bound)
		{
			break;
		}
		// RW 0xA3B780 pop_heap: the last element is re-seated from the root
		const SearchNode value = heap.back();
		heap.back() = heap.front();
		searchAdjustHeap(heap.data(), 0, (int)heap.size() - 1, value);
		const SearchNode cur = heap.back();
		heap.pop_back();
		const Node *node = static_cast<const Node *>(cur.node);
		for (const Entry *e = node->head; e; e = e->nodeNext)
		{
			if (m_preReject && surelyBeyond(type, center, *e, (double)best))
			{
				continue; // lane UBER-2A (performance): the exact test below would reject it (d > best), the same decision
			}
			const double d = distance(type, center, *e, 0.0f);
			const float cand = SimMath::fstpDword(d);
			if (d > (double)best)
			{
				continue;
			}
			const Coord3D *p = e->object->getPosition();
			if (within && (p->x < within->loX || p->y < within->loY || p->x > within->hiX || p->y > within->hiY))
			{
				continue;
			}
			Object *obj = e->object;
			if (!filters.empty() && !allowed(*obj, filters))
			{
				continue;
			}
			best = cand;
			winner = obj;
			winnerDist = cand;
			// RW 0xA3C175 .. 0xA3C2AA: the new bound from the winner's cell extent (unsigned differences to the query cell, the larger as unsigned)
			const float r = entryGeometry(*e).circle;
			const std::uint32_t ex0 = boundCell(SimMath::pc24SubW((double)p->x, (double)r), m_loX, m_scale);
			const std::uint32_t ex1 = boundCell(SimMath::pc24AddW((double)r, (double)p->x), m_loX, m_scale);
			std::uint32_t dx = ex0 - (std::uint32_t)qx;
			const std::uint32_t dx1 = ex1 - (std::uint32_t)qx;
			const std::uint32_t ey0 = cellY(SimMath::pc24Sub(p->y, r));
			const std::uint32_t ey1 = cellY(SimMath::pc24Add(r, p->y));
			std::uint32_t dy = ey0 - (std::uint32_t)qy;
			const std::uint32_t dy1 = ey1 - (std::uint32_t)qy;
			if (dx1 > dx)
			{
				dx = dx1;
			}
			if (dy1 > dy)
			{
				dy = dy1;
			}
			bound = (std::int32_t)(dy * dy + dx * dx);
		}
		if (node->below == 0)
		{
			continue;
		}
		// RW 0xA3C2CB: the four children (0, 1, 2, 3), each pushed when it holds entries, lies within the bound and (with a rectangle) overlaps it
		const std::int32_t half = cur.size / 2;
		const Node *child = node + 1;
		for (std::uint32_t c = 0; c < 4; ++c, child += cur.childNodes)
		{
			if (!child->head && child->below == 0)
			{
				continue;
			}
			const std::int32_t cx = ((c & 1u) ? half : 0) + cur.x;
			const std::int32_t cy = ((c & 2u) ? half : 0) + cur.y;
			std::int32_t kx, ky;
			if (qx < cx)
			{
				kx = (cx - qx - 1) * (cx - qx - 1);
			}
			else if (qx < cx + half)
			{
				kx = 0;
			}
			else
			{
				kx = (qx - cx - half) * (qx - cx - half);
			}
			if (qy < cy)
			{
				ky = (cy - qy - 1) * (cy - qy - 1);
			}
			else if (qy < cy + half)
			{
				ky = 0;
			}
			else
			{
				ky = (qy - cy - half) * (qy - cy - half);
			}
			const std::int32_t key = ky + kx;
			if (key > bound)
			{
				continue;
			}
			if (within && (cx > rx1 || cy > ry1 || cx + half < rx0 || cy + half < ry0))
			{
				continue;
			}
			SearchNode n;
			n.key = key;
			n.node = child;
			n.childNodes = cur.childNodes >> 2;
			n.x = cx;
			n.y = cy;
			n.size = half;
			heap.push_back(n);
			searchPushHeap(heap.data(), (int)heap.size() - 1, 0, heap.back());
		}
	}
	if (distSqrOut)
	{
		*distSqrOut = winnerDist;
	}
	return winner;
}

// ---- state hash ----------------------------------------------------------------------------------------------------------------------------------------------

void PartitionManager::crc(StateHasher &h) const
{
	h.addU32((std::uint32_t)m_entryCount);
	h.addFloat(m_loX);
	h.addFloat(m_loY);
	h.addFloat(m_scale);
	// the entry list (newest first) with each entry's links and cells
	for (const Entry *e = m_entries; e; e = e->allNext)
	{
		h.addU32(e->id);
		h.addI32(e->layerPlus1);
		h.addU32(e->x);
		h.addU32(e->y);
		h.addU32(e->mask);
	}
	for (const Entry *e = m_dirty; e; e = e->dirtyNext)
	{
		h.addU32(e->id);
	}
	// every node that holds or leads to entries, in tree order (pre-order, children 0 .. 3), with its list in order
	struct Walk
	{
		static void node(StateHasher &h, const Node *n, std::uint32_t index, std::uint32_t childNodes)
		{
			if (n->below == 0 && !n->head)
			{
				return;
			}
			h.addU32(index);
			h.addI32(n->below);
			for (const Entry *e = n->head; e; e = e->nodeNext)
			{
				h.addU32(e->id);
			}
			if (n->below == 0 || childNodes == 0)
			{
				return;
			}
			for (std::uint32_t c = 0; c < 4; ++c)
			{
				const std::uint32_t offset = 1 + c * childNodes;
				node(h, n + offset, index + offset, childNodes >> 2);
			}
		}
	};
	for (size_t t = 0; t < m_trees.size(); ++t)
	{
		Walk::node(h, m_trees[t].data(), (std::uint32_t)(t * (size_t)kNodes), (std::uint32_t)kNodes >> 2);
	}
}

// ---- the snapshot (lane SAVE-4c) ----------------------------------------------------------------------------------------------------------------------
//
// The obfme:Partition block (lane SAVE-4c, docs/SAVES.md section 8): ThePartitionManager's state. OpenBFME native layout (stop S-4220): retail registers
// CHUNK_Partition in its lists 0 and 1 (GameState::init RW 0x6DF73E); its xfer RW 0xA39260 transfers a version (1, 1) and calls the implementation's
// RW 0xA3B040, which transfers a version (1, 1) and nothing else: retail rebuilds the trees from the objects (review r2). ZH's PartitionManager::xfer (donor) saves the cell size and the per-player shroud of its cell grid;
// RotWK keeps the shroud outside the partition (ShroudManager, obfme:Shroud) and its partition is 21 loose quadtrees (PartitionManager.h) whose link order
// decides the order of every range query's hits. So everything the trees hold is saved in order: the region, the entry list (newest first, RW + 0x114), the
// dirty list (RW + 0x120) and every node's count (+ 0) and list (+ 4) as they are, never re-inserted (re-inserting would reverse equal-cell orders).
// Pointers: an entry is saved as its object's id and linked again in the post-process (the retail scheme, ZH GameState::addPostProcessSnapshot). The
// template geometry cache (m_geometry, the entries' geomKey / geom) and the hit buffer pool are caches, rebuilt on use.




void PartitionManager::xfer(Xfer &x)
{
	XferVersion v{ 1, 1 };
	x.xferVersion(v);
	if (!x.isLoading())
	{
		x.xferReal(&m_loX);
		x.xferReal(&m_loY);
		x.xferReal(&m_hiX);
		x.xferReal(&m_hiY);
		x.xferReal(&m_scale);
		x.xferBool(&m_regionSet);
		std::uint32_t n = (std::uint32_t)m_entryCount;
		x.xferCount(&n, 20, sizeof(PendingLoad::SavedEntry));
		for (Entry *e = m_entries; e; e = e->allNext)
		{
			x.xferObjectID(&e->id);
			x.xferInt(&e->layerPlus1);
			x.xferUnsignedInt(&e->x);
			x.xferUnsignedInt(&e->y);
			x.xferUnsignedInt(&e->mask);
		}
		std::uint32_t d = 0;
		for (const Entry *e = m_dirty; e; e = e->dirtyNext)
		{
			++d;
		}
		x.xferCount(&d, 4, sizeof(ObjectID));
		for (Entry *e = m_dirty; e; e = e->dirtyNext)
		{
			x.xferObjectID(&e->id);
		}
		std::uint32_t nodes = 0;
		for (const std::vector<Node> &tree : m_trees)
		{
			for (const Node &node : tree)
			{
				nodes += (node.below != 0 || node.head) ? 1u : 0u;
			}
		}
		x.xferCount(&nodes, 12, sizeof(PendingLoad::SavedNode));
		for (size_t t = 0; t < m_trees.size(); ++t)
		{
			for (size_t i = 0; i < m_trees[t].size(); ++i)
			{
				Node &node = m_trees[t][i];
				if (node.below == 0 && !node.head)
				{
					continue;
				}
				std::uint32_t index = (std::uint32_t)(t * (size_t)kNodes + i);
				x.xferUnsignedInt(&index);
				x.xferInt(&node.below);
				std::uint32_t count = 0;
				for (const Entry *e = node.head; e; e = e->nodeNext)
				{
					++count;
				}
				x.xferCount(&count, 4, sizeof(ObjectID));
				for (Entry *e = node.head; e; e = e->nodeNext)
				{
					x.xferObjectID(&e->id);
				}
			}
		}
		return;
	}
	std::unique_ptr<PendingLoad> p = std::make_unique<PendingLoad>();
	x.xferReal(&p->loX);
	x.xferReal(&p->loY);
	x.xferReal(&p->hiX);
	x.xferReal(&p->hiY);
	x.xferReal(&p->scale);
	x.xferBool(&p->regionSet);
	x.xferVectorSize(p->entries, 20);
	for (PendingLoad::SavedEntry &e : p->entries)
	{
		x.xferObjectID(&e.id);
		x.xferInt(&e.layerPlus1);
		x.xferUnsignedInt(&e.x);
		x.xferUnsignedInt(&e.y);
		x.xferUnsignedInt(&e.mask);
		if (e.layerPlus1 < 0 || e.layerPlus1 >= kLayerCount)
		{
			throw XferException("partition: the entry of object " + std::to_string(e.id) + " has the layer " + std::to_string(e.layerPlus1 - 1));
		}
		if (e.x >= (std::uint32_t)kCells || e.y >= (std::uint32_t)kCells || e.mask >= (std::uint32_t)kCells)
		{
			throw XferException("partition: the entry of object " + std::to_string(e.id) + " has the cell " + std::to_string(e.x) + ", " + std::to_string(e.y) +
				" / mask " + std::to_string(e.mask) + " outside the " + std::to_string(kCells) + " cells");
		}
	}
	x.xferVectorSize(p->dirty, 4);
	for (ObjectID &id : p->dirty)
	{
		x.xferObjectID(&id);
	}
	x.xferVectorSize(p->nodes, 12);
	std::uint32_t last = 0;
	for (size_t i = 0; i < p->nodes.size(); ++i)
	{
		PendingLoad::SavedNode &node = p->nodes[i];
		x.xferUnsignedInt(&node.index);
		if (node.index >= (std::uint32_t)(kLayerCount * kNodes) || (i != 0 && node.index <= last))
		{
			throw XferException("partition: a node index " + std::to_string(node.index) + " out of order or beyond the trees");
		}
		last = node.index;
		x.xferInt(&node.below);
		x.xferVectorSize(node.list, 4);
		for (ObjectID &id : node.list)
		{
			x.xferObjectID(&id);
		}
	}
	m_pendingLoad = std::move(p);
}

// RW 0xA3B220's descent without the counts: the node (index in its tree) an entry with these cells is linked in, and each node passed on the way
static std::uint32_t partitionNodeOf(std::uint32_t ex, std::uint32_t ey, std::uint32_t emask, std::vector<std::uint32_t> *passed)
{
	std::uint32_t node = 0;
	std::uint32_t stride = (std::uint32_t)PartitionManager::kNodes;
	std::uint32_t bit = (std::uint32_t)PartitionManager::kCells;
	for (;;)
	{
		stride >>= 2;
		if (stride == 0)
		{
			break;
		}
		bit >>= 1;
		if ((emask & bit) != 0)
		{
			break;
		}
		if (passed)
		{
			passed->push_back(node);
		}
		const std::uint32_t child = ((ex & bit) != 0 ? 1u : 0u) + ((ey & bit) != 0 ? 2u : 0u);
		node += child * stride + 1;
	}
	return node;
}

static bool withinStep(const Coord3D &center, const Coord3D &p, float limitSqr)
{
	const float dx = SimMath::subf32(p.x, center.x), dy = SimMath::subf32(p.y, center.y);
	return !(SimMath::sumSquares2(dx, dy) > limitSqr);
}

// Enhanced only. A soldier makes this query for nearly every step. Large
// objects straddling a quadrant can otherwise put hundreds of distant
// models on the same list as the one soldier in front of it.
PartitionHits PartitionManager::formationNeighbors(const Coord3D &center, float radius, FormationKind kind,
	const Object *skip, float stepLimitSqr)
{
	const bool leaders = kind == FormationKind::Leaders;
	// Workers have read-only access to the partition.
	// The shared front spans 600 units. At the leader tile size of 256
	// this still visits at most six tiles per axis, well below gridSize.
	if (!m_logic.uber() || threadScope() || !Entry::regular(center) || !(radius >= 0 && radius <= (leaders ? 600.0f : 512.0f)))
	{
		static const int horde = ObjectTemplateInfoBuilder::kindOfIndex("HORDE");
		PartitionFilterFn select([&](Object &o) {
			return &o != skip && o.isKindOf((unsigned)horde) == leaders &&
				(stepLimitSqr == FLT_MAX || withinStep(center, *o.getPosition(), stepLimitSqr));
		});
		return iterateObjectsInRange(center, radius, FROM_CENTER_2D, {&select}, ITER_FASTEST);
	}

	if (m_formationBins.empty())
	{
		// Also reached after a map change or restore. Use the saved lists,
		// including dirty objects whose current centre is in a different tile.
		m_formationBins.resize(Entry::overflowBin + 1);
		for (Entry *e = m_entries; e; e = e->allNext)
		{
			const auto node = partitionNodeOf(e->x, e->y, e->mask, nullptr);
			if (m_trees[(size_t)e->layerPlus1][node].head != e) continue;
			std::uint64_t order = m_entryCount;
			for (Entry *p = e; p; p = p->nodeNext) p->linkFormation(m_formationBins, node, order--);
		}
	}

	// Match the rectangle and the distance comparison of the ordinary walk.
	const auto x0 = cellX(SimMath::pc24Sub(center.x, radius)), x1 = cellX(SimMath::pc24Add(radius, center.x));
	const auto y0 = cellY(SimMath::pc24Sub(center.y, radius)), y1 = cellY(SimMath::pc24Add(radius, center.y));
	const float radiusSqr = SimMath::pc24Mul(radius, radius);
	PartitionHits::Pool &pool = hitPool();
	std::vector<PartitionHit> out = takeBuffer(pool);
	// At |position| <= 2^20 a unit of padding exceeds rounding at both
	// edges of the search. No supported radius covers a full grid period.
	const float reach = stepLimitSqr >= 0.0f && stepLimitSqr < radiusSqr ? (float)SimMath::sqrtd((double)stepLimitSqr) : radius;
	const float extent = SimMath::addf32(reach, 1.0f);
	const float minX = SimMath::subf32(center.x, extent), maxX = SimMath::addf32(center.x, extent);
	const float minY = SimMath::subf32(center.y, extent), maxY = SimMath::addf32(center.y, extent);
	const int left = Entry::tile(minX, leaders), right = Entry::tile(maxX, leaders);
	const int bottom = Entry::tile(minY, leaders), top = Entry::tile(maxY, leaders);
	const auto scan = [&](int bin) {
		for (const auto &item : m_formationBins[bin].items)
		{
			if (item.x0 > x1 || item.y0 > y1 || item.x1 < x0 || item.y1 < y0 || item.object == skip) continue;
			const Coord3D &p = *item.object->getPosition();
			// Unbounded coordinates still take the full extended-exponent path.
			if (bin == Entry::overflowBin)
			{
				if (item.entry->formation.leader != leaders) continue;
				if (stepLimitSqr != FLT_MAX && !withinStep(center, p, stepLimitSqr)) continue;
				const double d = centerDistance2D(center, p);
				if (!(d > radiusSqr)) out.push_back({item.object, SimMath::fstpDword(d)});
				continue;
			}
			if (p.x < minX || p.x > maxX || p.y < minY || p.y > maxY) continue;
			const float dx = SimMath::subf32(p.x, center.x), dy = SimMath::subf32(p.y, center.y);
			const float step = SimMath::sumSquares2(dx, dy);
			if (stepLimitSqr != FLT_MAX && step > stepLimitSqr) continue;
			// centerDistance2D uses PC24 with a wider exponent. For regular
			// coordinates |delta| <= 2^21. When each nonzero |delta| is at
			// least 2^-50, the squares and sum are normal binary32 and the
			// same 24-bit operations already gave us the exact distance.
			const bool exact = (dx == 0 || dx <= -0x1p-50f || dx >= 0x1p-50f) &&
				(dy == 0 || dy <= -0x1p-50f || dy >= 0x1p-50f);
			if (exact)
			{
				if (step <= radiusSqr) out.push_back({item.object, step});
				continue;
			}
			const double d = centerDistance2D(center, p);
			if (d > radiusSqr) continue;
			out.push_back({item.object, SimMath::fstpDword(d)});
		}
	};
	for (int x = left; x <= right; ++x)
		for (int y = bottom; y <= top; ++y)
			scan(Entry::bucket(x, y, leaders));
	scan(Entry::overflowBin);

	if (kind == FormationKind::StrideModels) return PartitionHits(*this, pool, std::move(out));

	// Node indices are in walk order. A later insertion comes first
	// within one node, regardless of the order in which models moved.
	std::sort(out.begin(), out.end(), [&](const PartitionHit &a, const PartitionHit &b) {
		const auto &x = m_byId[a.object->getID()]->formation;
		const auto &y = m_byId[b.object->getID()]->formation;
		return x.node != y.node ? x.node < y.node : x.order > y.order;
	});
	return PartitionHits(*this, pool, std::move(out));
}

// rule 4 (validate before linking): every check runs on the pending record first (each entry's object exists and is listed once; every list names
// entries, each once; every entry sits in the node its cells give, of its layer's tree; every node's count is the number of entries below it); only
// then are the trees replaced. A refused load leaves the partition as it was
void PartitionManager::loadPostProcess()
{
	if (!m_pendingLoad)
	{
		return;
	}
	std::unique_ptr<PendingLoad> p = std::move(m_pendingLoad);
	std::map<ObjectID, size_t> entryIndex; // looked up only
	std::vector<Object *> objects;
	for (size_t i = 0; i < p->entries.size(); ++i)
	{
		const PendingLoad::SavedEntry &s = p->entries[i];
		Object *obj = m_logic.findObjectByID(s.id);
		if (!obj)
		{
			throw XferException("partition: the entry of object " + std::to_string(s.id) + " has no object in the loaded game");
		}
		if (!entryIndex.emplace(s.id, i).second)
		{
			throw XferException("partition: object " + std::to_string(s.id) + " has two entries");
		}
		objects.push_back(obj);
	}
	auto entryOf = [&](ObjectID id, const char *list) -> size_t {
		auto it = entryIndex.find(id);
		if (it == entryIndex.end())
		{
			throw XferException(std::string("partition: the ") + list + " names object " + std::to_string(id) + ", which has no entry");
		}
		return it->second;
	};
	std::vector<char> dirty(p->entries.size(), 0), linked(p->entries.size(), 0);
	for (ObjectID id : p->dirty)
	{
		const size_t e = entryOf(id, "dirty list");
		if (dirty[e]++)
		{
			throw XferException("partition: object " + std::to_string(id) + " is twice on the dirty list");
		}
	}
	std::map<std::uint32_t, std::int32_t> below; // node index -> entries below it, from the entries' cells
	for (const PendingLoad::SavedEntry &s : p->entries)
	{
		std::vector<std::uint32_t> passed;
		partitionNodeOf(s.x, s.y, s.mask, &passed);
		for (std::uint32_t n : passed)
		{
			++below[(std::uint32_t)s.layerPlus1 * (std::uint32_t)kNodes + n];
		}
	}
	for (const PendingLoad::SavedNode &s : p->nodes)
	{
		const std::uint32_t t = s.index / (std::uint32_t)kNodes, n = s.index % (std::uint32_t)kNodes;
		for (ObjectID id : s.list)
		{
			const size_t e = entryOf(id, "node list");
			const PendingLoad::SavedEntry &se = p->entries[e];
			if (linked[e]++)
			{
				throw XferException("partition: object " + std::to_string(id) + " is in two node lists");
			}
			if ((std::uint32_t)se.layerPlus1 != t || partitionNodeOf(se.x, se.y, se.mask, nullptr) != n)
			{
				throw XferException("partition: object " + std::to_string(id) + " is in node " + std::to_string(n) + " of the tree of layer " +
					std::to_string((int)t - 1) + ", not the one its layer and cells give");
			}
		}
		auto it = below.find(s.index);
		if (s.below != (it == below.end() ? 0 : it->second))
		{
			throw XferException("partition: node " + std::to_string(n) + " of the tree of layer " + std::to_string((int)t - 1) + " counts " +
				std::to_string(s.below) + " entries below it, its entries give " + std::to_string(it == below.end() ? 0 : it->second));
		}
		if (it != below.end())
		{
			below.erase(it);
		}
	}
	if (!below.empty())
	{
		throw XferException("partition: node " + std::to_string(below.begin()->first % (std::uint32_t)kNodes) + " has entries below it and is not saved");
	}
	for (size_t e = 0; e < p->entries.size(); ++e)
	{
		if (!linked[e])
		{
			throw XferException("partition: object " + std::to_string(p->entries[e].id) + " is in no node list");
		}
	}
	// valid: the current trees go and the saved ones are made in their order
	clearTrees();
	m_entries = nullptr;
	m_dirty = nullptr;
	m_entryCount = 0;
	m_byId.clear();
	m_loX = p->loX;
	m_loY = p->loY;
	m_hiX = p->hiX;
	m_hiY = p->hiY;
	m_scale = p->scale;
	m_regionSet = p->regionSet;
	Entry **tail = &m_entries;
	for (size_t i = 0; i < p->entries.size(); ++i)
	{
		const PendingLoad::SavedEntry &s = p->entries[i];
		if (s.id >= m_byId.size())
		{
			m_byId.resize((size_t)s.id + 1);
		}
		std::unique_ptr<Entry> owned = std::make_unique<Entry>();
		Entry &e = *owned;
		e.object = objects[i];
		e.id = s.id;
		e.layerPlus1 = s.layerPlus1;
		e.x = s.x;
		e.y = s.y;
		e.mask = s.mask;
		e.allPrev = tail;
		*tail = &e;
		tail = &e.allNext;
		m_byId[s.id] = std::move(owned);
		++m_entryCount;
	}
	Entry **dirtyTail = &m_dirty;
	for (ObjectID id : p->dirty)
	{
		Entry &e = *m_byId[id];
		e.dirtyPrev = dirtyTail;
		*dirtyTail = &e;
		dirtyTail = &e.dirtyNext;
	}
	for (const PendingLoad::SavedNode &s : p->nodes)
	{
		Node &node = m_trees[s.index / (std::uint32_t)kNodes][s.index % (std::uint32_t)kNodes];
		node.below = s.below;
		Entry **slot = &node.head;
		for (ObjectID id : s.list)
		{
			Entry &e = *m_byId[id];
			e.nodePrev = slot;
			*slot = &e;
			slot = &e.nodeNext;
		}
	}
}
