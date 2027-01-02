// OpenBFME. GPL-3.0.
//
// ParallelUpdate (lane UBER-MT, docs/UBER.md): the parts of an Enhanced (SimulationProfile::Uber) logic frame that run on the logic job pool. NOT A PORT: RotWK
// runs its whole frame on one thread, and an Original game keeps the serial code (GameLogic asks this class only when uber() is set).
//
// Every piece is "compute on the pool, apply in order": a chunk reads the world as it is when the pool starts and writes only what belongs to its own items;
// whatever touches anything else happens afterwards, on the logic thread, in the serial code's order. Chunks are cut by item count alone (JobSystem.h) and the
// pool part runs with one thread too, so the simulation is the same with any number of threads.
//
//   * prepareModules: before a list's pass, every module that is due does the read-only part of its update (UpdateModule::prepareUpdate: a range scan, a target
//     search) and keeps the answer; its update(), in the pass, takes it.
//     enhanced-only: such an answer is of the start of the pass (each list half: phases 3 and 4), not of the moment the module's turn comes, so it misses what the
//     modules before it changed in the same pass. A module checks that the object it found is still alive (and what else its rule needs) and searches again if not.
//   * recordTransforms, endOfFrameObjectChecks, updatePendingDamage, migrateForeverModules: the serial passes over every object / module, the same results.

#pragma once

#include "Common/StateHashRuns.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ObjectTypes.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

class GameLogic;
class Object;
class UpdateModule;

class ParallelUpdate : public StateHashRuns
{
public:
	explicit ParallelUpdate(GameLogic &logic)
		: m_logic(logic)
	{
	}
	ParallelUpdate(const ParallelUpdate &) = delete;
	ParallelUpdate &operator=(const ParallelUpdate &) = delete;

	// ---- the object list as an array ----
	// the world's objects in list order; null: an object that left (the array is made again once an eighth are). Valid until the next
	// call; an object that enters is added at its end
	const std::vector<Object *> &objects();
	void objectLinked(Object &obj);   ///< GameLogic::linkObject: appended at the list's tail
	void objectUnlinked(Object &obj); ///< GameLogic::unlinkObject
	void reset();                     ///< a new game

	// ---- the passes ----
	// the pass over a module list (GameLogic::runModules): prepareModules looks through [begin, end) of it on the pool, for the modules that are due and for the
	// ones that prepare; nextDue then takes the pass from one due module to the next (most modules sleep: the walk past them was a cache miss each)
	void prepareModules(int vectorIndex, std::size_t begin, std::size_t end);
	std::size_t nextDue(std::size_t index); ///< the first index from `index` on that has to be looked at
	void endPass() { m_passVector = -1; }
	// the same for a list another pre-pass looks through (GameLogic::prepareWeaponStatusWork): its chunks name the modules the pass has to come to
	void beginVisits(std::size_t chunks);
	void visit(std::size_t chunk, std::size_t index, const UpdateModule *module);
	void startVisits(int vectorIndex, std::size_t end);
	void moduleWoken(int vectorIndex, int index, UnsignedInt when); ///< friend_awakenUpdateModule: due now, it is met when the pass comes to its place
	void moduleRemoved(int vectorIndex);                            ///< the list closed a gap: the rest of the pass looks at every module
	void migrateForeverModules(int vectorIndex);
	// the objects PartitionManager::selectNear answers, in the order of the object list (an area hit meets them in it)
	void nearObjects(DistanceCalculationType type, const Coord3D &center, float radius, std::vector<Object *> &out);
	void recordTransforms();
	void endOfFrameObjectChecks();
	void updatePendingDamage();
	void pendingDamageAdded(Object &obj); ///< Object::attemptDamage queued a hit (one queued during updatePendingDamage is still met by that pass)

	// ---- the state hash's scheduler section (GameLogic::hashState) ----
	// enhanced-only: every run of a module list is hashed on its own; a Faithful game's section walks all lists in one chain
	std::size_t beginHashRuns() const override;
	void hashRun(std::size_t run) const override;
	void crcScheduler(StateHasher &hasher) const { m_hashRuns.chain(hasher, *this); }

	struct Stats
	{
		std::uint64_t prepared = 0;   ///< modules whose update was prepared
		std::uint64_t arrayBuilds = 0; ///< objects() walked the list
	};
	const Stats &stats() const { return m_stats; }

	// a chunk's stop lines (GameLogic::noteStop is the logic thread's): kept by the chunk and noted after the pool, in chunk order
	class StopScope
	{
	public:
		explicit StopScope(std::vector<std::string> &into);
		~StopScope();
		StopScope(const StopScope &) = delete;
		StopScope &operator=(const StopScope &) = delete;

	private:
		std::vector<std::string> *m_outer;
	};

private:
	static constexpr std::uint32_t kNoSlot = 0xFFFFFFFFu;
	void append(Object &obj);
	std::uint32_t slotOf(const Object &obj) const; ///< its index in m_objects, or kNoSlot

	GameLogic &m_logic;
	std::vector<Object *> m_objects;
	std::vector<std::uint32_t> m_slotOfId; ///< index = object id
	std::size_t m_holes = 0;
	bool m_current = false; ///< m_objects is the list
	bool m_inPass = false;  ///< updatePendingDamage or endOfFrameObjectChecks is serving the places it found in m_objects
	bool m_inDamagePass = false;
	int m_passVector = -1;                    ///< the list of the running pass (GameLogic::m_updates), -1: none
	std::size_t m_passEnd = 0;                ///< prepareModules looked at the modules before this index
	std::size_t m_nextDue = 0;                ///< into m_due
	struct Due
	{
		std::uint32_t index;
		const UpdateModule *module; ///< the module and its object when the pass started: for the cache alone (never followed)
		const Object *object;
		bool prepares; ///< prepareModules: it is to do the reading half of its update
	};
	std::vector<Due> m_due;                   ///< the due modules, in list order
	std::vector<UpdateModule *> m_preparing;  ///< scratch: those of them that prepare, in list order
	std::vector<std::vector<Due>> m_chunkDue; ///< scratch: what each chunk found
	std::vector<std::uint32_t> m_lateDue;     ///< those woken since (a heap, lowest first)
	std::vector<std::uint32_t> m_lateDamage;                 ///< the slots that got a hit during the damage pass (a heap, lowest first)
	std::vector<std::vector<std::uint32_t>> m_chunkIndices;  ///< scratch: what each chunk found
	std::vector<std::vector<std::string>> m_chunkStops;
	struct HashRun
	{
		const std::vector<UpdateModule *> *list;
		std::size_t begin, end;
	};
	mutable std::vector<HashRun> m_hashParts;
	mutable StateHashRunValues m_hashRuns;
	Stats m_stats;
};
