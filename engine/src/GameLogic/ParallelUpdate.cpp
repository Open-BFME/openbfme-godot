// OpenBFME. GPL-3.0.
//
// ParallelUpdate (lane UBER-MT): see ParallelUpdate.h.

#include "GameLogic/ParallelUpdate.h"

#include "Common/JobSystem.h"
#include "Common/Prefetch.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/UpdateModule.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"

#include <algorithm>
#include <functional>

namespace
{
constexpr std::size_t kObjectsPerJob = 1024;
constexpr std::size_t kModulesPerScan = 4096;
constexpr std::size_t kModulesPerDueScan = 512;
constexpr std::size_t kModulesPerPrepare = 4; // a horde's update prepares a dozen soldiers: a long chunk kept the whole pool waiting for its thread
constexpr std::size_t kModulesPerHash = 4096;
constexpr std::size_t kPrefetchAhead = 6; // modules
constexpr std::size_t kPartsAhead = 3;    // modules: their own parts, once the module has come

// asks the cache for the first `lines` lines of an object: a hint, the address is never read here
inline void prefetchLines(const void *p, int lines)
{
	for (int i = 0; i < lines; ++i)
	{
		OPENBFME_PREFETCH(static_cast<const char *>(p) + 64 * i);
	}
}
// `flag` is set while the scope lives
struct PassScope
{
	explicit PassScope(bool &flag)
		: m_flag(flag)
	{
		m_flag = true;
	}
	~PassScope() { m_flag = false; }
	PassScope(const PassScope &) = delete;
	PassScope &operator=(const PassScope &) = delete;

private:
	bool &m_flag;
};
} // namespace

// ---------------------------------------------------------------------------------------------------------------------------------
// the stop lines of a chunk
// ---------------------------------------------------------------------------------------------------------------------------------
ParallelUpdate::StopScope::StopScope(std::vector<std::string> &into)
	: m_outer(GameLogic::t_deferredStops)
{
	GameLogic::t_deferredStops = &into;
}

ParallelUpdate::StopScope::~StopScope()
{
	GameLogic::t_deferredStops = m_outer;
}

// ---------------------------------------------------------------------------------------------------------------------------------
// the object list as an array
// ---------------------------------------------------------------------------------------------------------------------------------
const std::vector<Object *> &ParallelUpdate::objects()
{
	// (never made again under a pass, which holds places in it: every object that enters or leaves keeps it current)
	if (m_current && (m_inPass || m_holes * 8 <= m_objects.size()))
	{
		return m_objects;
	}
	m_objects.clear();
	m_slotOfId.assign(m_logic.getNextObjectID(), kNoSlot);
	for (Object *o = m_logic.getFirstObject(); o; o = o->getNextObject())
	{
		append(*o);
	}
	m_holes = 0;
	m_current = true;
	++m_stats.arrayBuilds;
	return m_objects;
}

void ParallelUpdate::append(Object &obj)
{
	const ObjectID id = obj.getID();
	if (!isTreeObjectID(id)) // the tree stand-ins' fixed ids are far above the others: slotOf looks for them
	{
		if (id >= m_slotOfId.size())
		{
			m_slotOfId.resize((std::size_t)id + 1, kNoSlot);
		}
		m_slotOfId[id] = (std::uint32_t)m_objects.size();
	}
	m_objects.push_back(&obj);
}

void ParallelUpdate::objectLinked(Object &obj)
{
	if (m_current)
	{
		append(obj);
	}
}

std::uint32_t ParallelUpdate::slotOf(const Object &obj) const
{
	const ObjectID id = obj.getID();
	if (isTreeObjectID(id))
	{
		const auto it = std::find(m_objects.begin(), m_objects.end(), &obj);
		return it != m_objects.end() ? (std::uint32_t)(it - m_objects.begin()) : kNoSlot;
	}
	const std::uint32_t slot = id < m_slotOfId.size() ? m_slotOfId[id] : kNoSlot;
	return slot < m_objects.size() && m_objects[slot] == &obj ? slot : kNoSlot;
}

void ParallelUpdate::objectUnlinked(Object &obj)
{
	const std::uint32_t slot = m_current ? slotOf(obj) : kNoSlot;
	if (slot == kNoSlot)
	{
		return; // the array is not made yet
	}
	m_objects[slot] = nullptr;
	if (!isTreeObjectID(obj.getID()))
	{
		m_slotOfId[obj.getID()] = kNoSlot;
	}
	++m_holes;
}

void ParallelUpdate::reset()
{
	m_objects.clear();
	m_slotOfId.clear();
	m_holes = 0;
	m_current = false;
	m_passVector = -1;
	m_stats = Stats();
}

// ---------------------------------------------------------------------------------------------------------------------------------
// the module lists
// ---------------------------------------------------------------------------------------------------------------------------------
void ParallelUpdate::prepareModules(int vectorIndex, std::size_t begin, std::size_t end)
{
	const std::vector<UpdateModule *> &list = m_logic.m_updates[vectorIndex];
	end = std::min(end, list.size());
	m_due.clear();
	m_lateDue.clear();
	m_nextDue = 0;
	m_passVector = vectorIndex;
	m_passEnd = end;
	if (begin >= end)
	{
		return;
	}
	const std::size_t count = end - begin;
	const std::size_t scans = JobSystem::chunkCount(count, kModulesPerDueScan);
	if (m_chunkDue.size() < scans)
	{
		m_chunkDue.resize(scans);
	}
	const UnsignedInt frame = m_logic.getFrame();
	JobSystem::logic().parallelFor(count, kModulesPerDueScan, [&](std::size_t chunk, std::size_t from, std::size_t to) {
		std::vector<Due> &due = m_chunkDue[chunk];
		due.clear();
		for (std::size_t i = from; i < to; ++i)
		{
			UpdateModule *u = list[begin + i];
			if (!u || u->friend_getNextCallFrame() > frame)
			{
				continue;
			}
			const Object *obj = u->getObject();
			bool prepares = u->preparesUpdate();
			if (prepares)
			{
				// the pass's own tests (GameLogic::runModules)
				const DisabledMaskType disabled = obj->getDisabledMask();
				prepares = (disabled == DISABLEDMASK_NONE || (disabled & u->getDisabledTypesToProcess()) != 0) && !obj->testStatus(OBJECT_STATUS_DESTROYED);
			}
			due.push_back(Due{ (std::uint32_t)(begin + i), u, obj, prepares });
		}
	});
	m_preparing.clear();
	for (std::size_t c = 0; c < scans; ++c)
	{
		for (const Due &d : m_chunkDue[c])
		{
			m_due.push_back(d);
			if (d.prepares)
			{
				m_preparing.push_back(list[d.index]);
			}
		}
	}
	const std::size_t chunks = JobSystem::chunkCount(m_preparing.size(), kModulesPerPrepare);
	if (chunks == 0)
	{
		return;
	}
	if (m_chunkStops.size() < chunks)
	{
		m_chunkStops.resize(chunks);
	}
	const PartitionManager &partition = m_logic.partition();
	partition.prepareParallelQueries();
	JobSystem::logic().parallelFor(m_preparing.size(), kModulesPerPrepare, [&](std::size_t chunk, std::size_t from, std::size_t to) {
		const StopScope stops(m_chunkStops[chunk]);
		const PartitionManager::ThreadQueries queries(partition);
		for (std::size_t i = from; i < to; ++i)
		{
			m_preparing[i]->prepareUpdate();
		}
	});
	for (std::size_t c = 0; c < chunks; ++c)
	{
		for (const std::string &s : m_chunkStops[c])
		{
			m_logic.noteStop(s);
		}
		m_chunkStops[c].clear();
	}
	m_stats.prepared += m_preparing.size();
}

void ParallelUpdate::beginVisits(std::size_t chunks)
{
	if (m_chunkDue.size() < chunks)
	{
		m_chunkDue.resize(chunks);
	}
	for (std::vector<Due> &due : m_chunkDue)
	{
		due.clear();
	}
	m_passVector = -1;
}

void ParallelUpdate::visit(std::size_t chunk, std::size_t index, const UpdateModule *module)
{
	m_chunkDue[chunk].push_back(Due{ (std::uint32_t)index, module, module->getObject(), false });
}

void ParallelUpdate::startVisits(int vectorIndex, std::size_t end)
{
	m_due.clear();
	m_lateDue.clear();
	m_nextDue = 0;
	for (const std::vector<Due> &due : m_chunkDue)
	{
		m_due.insert(m_due.end(), due.begin(), due.end());
	}
	m_passVector = vectorIndex;
	m_passEnd = end;
}

std::size_t ParallelUpdate::nextDue(std::size_t index)
{
	if (m_passVector < 0 || index >= m_passEnd)
	{
		return index;
	}
	while (m_nextDue < m_due.size() && m_due[m_nextDue].index < index)
	{
		++m_nextDue;
	}
	if (m_nextDue + kPrefetchAhead < m_due.size())
	{
		const Due &soon = m_due[m_nextDue + kPrefetchAhead];
		prefetchLines(soon.module, 3);
		prefetchLines(soon.object, 4);
	}
	if (m_nextDue + kPartsAhead < m_due.size())
	{
		// a module that is still in its place is alive (removing one ends the pass's short cut: moduleRemoved)
		const Due &near = m_due[m_nextDue + kPartsAhead];
		const std::vector<UpdateModule *> &list = m_logic.m_updates[m_passVector];
		if (near.index < list.size() && list[near.index] == near.module)
		{
			near.module->prefetchUpdate();
		}
	}
	while (!m_lateDue.empty() && m_lateDue.front() < index)
	{
		std::pop_heap(m_lateDue.begin(), m_lateDue.end(), std::greater<std::uint32_t>());
		m_lateDue.pop_back();
	}
	std::size_t next = m_passEnd;
	if (m_nextDue < m_due.size())
	{
		next = m_due[m_nextDue].index;
	}
	if (!m_lateDue.empty() && m_lateDue.front() < next)
	{
		next = m_lateDue.front();
	}
	return next;
}

void ParallelUpdate::moduleWoken(int vectorIndex, int index, UnsignedInt when)
{
	if (vectorIndex >= 0 && vectorIndex == m_passVector && index >= 0 && (std::size_t)index < m_passEnd && when <= m_logic.getFrame())
	{
		m_lateDue.push_back((std::uint32_t)index);
		std::push_heap(m_lateDue.begin(), m_lateDue.end(), std::greater<std::uint32_t>());
	}
}

void ParallelUpdate::moduleRemoved(int vectorIndex)
{
	if (vectorIndex == m_passVector)
	{
		m_passVector = -1;
	}
}

// GameLogic::migrateForeverModules with its search on the pool. That pass goes from the list's end to its start and fills a taken module's place with the
// list's last one, which it has already passed (and kept), so the modules it takes are the ones that sleep forever at its start, from the last to the first
void ParallelUpdate::migrateForeverModules(int vectorIndex)
{
	std::vector<UpdateModule *> &list = m_logic.m_updates[vectorIndex];
	const std::size_t chunks = JobSystem::chunkCount(list.size(), kModulesPerScan);
	if (m_chunkIndices.size() < chunks)
	{
		m_chunkIndices.resize(chunks);
	}
	JobSystem::logic().parallelFor(list.size(), kModulesPerScan, [&](std::size_t chunk, std::size_t from, std::size_t to) {
		std::vector<std::uint32_t> &out = m_chunkIndices[chunk];
		out.clear();
		for (std::size_t i = from; i < to; ++i)
		{
			if (list[i] && list[i]->friend_getNextCallFrame() >= (UnsignedInt)UPDATE_SLEEP_FOREVER)
			{
				out.push_back((std::uint32_t)i);
			}
		}
	});
	for (std::size_t c = chunks; c-- > 0;)
	{
		for (std::size_t k = m_chunkIndices[c].size(); k-- > 0;)
		{
			const std::size_t j = m_chunkIndices[c][k];
			UpdateModule *u = list[j];
			if (j < list.size() - 1)
			{
				list[j] = list.back();
				list[j]->friend_setIndexInLogic((int)j, vectorIndex);
			}
			list.pop_back();
			u->friend_setIndexInLogic((int)m_logic.m_sleeping.size()); // phase -1
			m_logic.m_sleeping.push_back(u);
		}
	}
}

// ---------------------------------------------------------------------------------------------------------------------------------
// the object passes
// ---------------------------------------------------------------------------------------------------------------------------------
void ParallelUpdate::nearObjects(DistanceCalculationType type, const Coord3D &center, float radius, std::vector<Object *> &out)
{
	const std::vector<Object *> &list = objects();
	m_logic.partition().selectNear(type, center, radius, out);
	std::vector<std::uint32_t> slots;
	slots.reserve(out.size());
	for (const Object *o : out)
	{
		const std::uint32_t slot = slotOf(*o);
		if (slot != kNoSlot)
		{
			slots.push_back(slot);
		}
	}
	std::sort(slots.begin(), slots.end());
	out.clear();
	for (const std::uint32_t slot : slots)
	{
		out.push_back(list[slot]);
	}
}

void ParallelUpdate::recordTransforms()
{
	const std::vector<Object *> &list = objects();
	const UnsignedInt frame = m_logic.getFrame();
	JobSystem::logic().parallelFor(list.size(), kObjectsPerJob, [&](std::size_t, std::size_t from, std::size_t to) {
		for (std::size_t i = from; i < to; ++i)
		{
			if (list[i] && list[i]->getRecordedFrame() != frame)
			{
				list[i]->recordTransform(frame);
			}
		}
	});
}

// the objects with something to expire are found on the pool. A check that disables another object gives it an expiry after this frame, so an object that was
// passed over has nothing to do in the serial pass either
void ParallelUpdate::endOfFrameObjectChecks()
{
	const std::vector<Object *> &list = objects();
	const std::size_t chunks = JobSystem::chunkCount(list.size(), kObjectsPerJob);
	if (m_chunkIndices.size() < chunks)
	{
		m_chunkIndices.resize(chunks);
	}
	JobSystem::logic().parallelFor(list.size(), kObjectsPerJob, [&](std::size_t chunk, std::size_t from, std::size_t to) {
		std::vector<std::uint32_t> &out = m_chunkIndices[chunk];
		out.clear();
		for (std::size_t i = from; i < to; ++i)
		{
			const Object *o = list[i];
			if (o && (o->getDisabledMask() != DISABLEDMASK_NONE || o->testStatus(OBJECT_STATUS_IGNORE_AI_COMMAND) || o->testStatus(OBJECT_STATUS_NO_COLLISIONS)))
			{
				out.push_back((std::uint32_t)i);
			}
		}
	});
	const PassScope pass(m_inPass);
	for (std::size_t c = 0; c < chunks; ++c)
	{
		for (std::uint32_t i : m_chunkIndices[c])
		{
			if (Object *o = m_objects[i])
			{
				m_logic.endOfFrameObjectCheck(*o);
			}
		}
	}
}

void ParallelUpdate::pendingDamageAdded(Object &obj)
{
	if (m_inDamagePass)
	{
		const std::uint32_t slot = slotOf(obj);
		if (slot != kNoSlot)
		{
			m_lateDamage.push_back(slot);
			std::push_heap(m_lateDamage.begin(), m_lateDamage.end(), std::greater<std::uint32_t>());
		}
	}
}

// the objects with queued hits are found on the pool and served in list order; one that gets its first hit during the pass is met when the pass comes to its
// place (or, already behind it, next frame), as the walk of the whole list does
void ParallelUpdate::updatePendingDamage()
{
	const std::vector<Object *> &list = objects();
	const std::size_t chunks = JobSystem::chunkCount(list.size(), kObjectsPerJob);
	if (m_chunkIndices.size() < chunks)
	{
		m_chunkIndices.resize(chunks);
	}
	JobSystem::logic().parallelFor(list.size(), kObjectsPerJob, [&](std::size_t chunk, std::size_t from, std::size_t to) {
		std::vector<std::uint32_t> &out = m_chunkIndices[chunk];
		out.clear();
		for (std::size_t i = from; i < to; ++i)
		{
			if (list[i] && list[i]->pendingDamageCount() != 0)
			{
				out.push_back((std::uint32_t)i);
			}
		}
	});
	std::vector<std::uint32_t> waiting;
	for (std::size_t c = 0; c < chunks; ++c)
	{
		waiting.insert(waiting.end(), m_chunkIndices[c].begin(), m_chunkIndices[c].end());
	}
	const PassScope pass(m_inPass);
	const PassScope damagePass(m_inDamagePass);
	m_lateDamage.clear();
	std::size_t next = 0;
	std::int64_t last = -1;
	while (next < waiting.size() || !m_lateDamage.empty())
	{
		std::uint32_t slot;
		if (!m_lateDamage.empty() && (next >= waiting.size() || m_lateDamage.front() < waiting[next]))
		{
			std::pop_heap(m_lateDamage.begin(), m_lateDamage.end(), std::greater<std::uint32_t>());
			slot = m_lateDamage.back();
			m_lateDamage.pop_back();
		}
		else
		{
			slot = waiting[next++];
		}
		if ((std::int64_t)slot <= last)
		{
			continue; // served, or behind the pass
		}
		last = slot;
		Object *o = m_objects[slot];
		if (o && o->pendingDamageCount() != 0)
		{
			o->updatePendingDamage();
		}
	}
}

// ---------------------------------------------------------------------------------------------------------------------------------
// the state hash
// ---------------------------------------------------------------------------------------------------------------------------------
std::size_t ParallelUpdate::beginHashRuns() const
{
	m_hashParts.clear();
	const auto add = [this](const std::vector<UpdateModule *> &list) {
		for (std::size_t i = 0; i < list.size(); i += kModulesPerHash)
		{
			m_hashParts.push_back(HashRun{ &list, i, std::min(list.size(), i + kModulesPerHash) });
		}
	};
	for (const std::vector<UpdateModule *> &list : m_logic.m_updates)
	{
		add(list);
	}
	add(m_logic.m_sleeping);
	return m_hashRuns.begin(m_hashParts.size() + 1);
}

void ParallelUpdate::hashRun(std::size_t run) const
{
	StateHasher h;
	if (run < m_hashParts.size())
	{
		const HashRun &part = m_hashParts[run];
		const std::vector<UpdateModule *> &list = *part.list;
		for (std::size_t i = part.begin; i < part.end; ++i)
		{
			if (i + 16 < part.end)
			{
				prefetchLines(list[i + 16], 1);
				prefetchLines(list[i + 8]->getObject(), 1);
			}
			h.addU32(list[i]->getObject()->getID());
			h.addU32(list[i]->friend_getNextCallFrame());
		}
	}
	else
	{
		for (const std::vector<UpdateModule *> &list : m_logic.m_updates)
		{
			h.addU32((std::uint32_t)list.size());
		}
		h.addU32((std::uint32_t)m_logic.m_sleeping.size());
		h.addU32((std::uint32_t)m_logic.m_objectsToDestroy.size());
		for (const Object *o : m_logic.m_objectsToDestroy)
		{
			h.addU32(o->getID());
		}
	}
	m_hashRuns.set(run, h);
}
