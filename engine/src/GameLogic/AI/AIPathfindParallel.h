// OpenBFME. GPL-3.0.
//
// Path searches on the logic job pool (lane UBER-MT, docs/UBER.md). Enhanced (SimulationProfile::Uber) only: RotWK serves its path requests one after
// another on its one thread (RW 0x6F2364), and an Original game keeps doing so.
//
// THE RULE. The Enhanced request queue takes its requests in batches, as many as the frame's cell allowance pays for. For a batch, in this order:
//   1. every waiting unit says which search its request will ask for (AIMover::planSearch: nothing changes);
//   2. the searches run on the job pool, each on the pathfinder's state at the start of the batch: the grid, the reservations, the units;
//   3. the requests are served one by one in the queue's order by the unchanged code (AIMover::doPathfind). A search it asks for that was solved in step 2,
//      with exactly the same arguments, is answered from there; any other search runs then and there, as before.
// Because the batches, the plans, every search's input and the order of step 3 depend on the game's state alone, the result is the same with any number
// of threads (one thread runs step 2 inline).
//
// enhanced-only: a search of a batch does not see the reservations the requests before it in the same batch made. When one of those took the cell a solved
// path ends on, the solved path is thrown away and the search runs again in step 3.
//
// A search writes into the cells it visits, so each thread searches in a pathfinder of its own (a worker): its grid copies a cell from the game's pathfinder
// when the search first asks for it (Pathfinder::fetchCell; the occupant lists stay the game's, read only), and every search starts from a clean worker, so its
// answer does not depend on what the worker did before.

#pragma once

#include "GameLogic/AI/AIPathfind.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

// one search call: the function and its arguments
struct PathfindSearchPlan
{
	enum Kind
	{
		PATH,        ///< Pathfinder::findPath
		CLOSEST_PATH ///< Pathfinder::findClosestPath
	};
	Kind kind = PATH;
	PathfindObject *obj = nullptr;
	PathfindLocomotorInfo loco;
	Coord3D from{ 0.0f, 0.0f, 0.0f };
	Coord3D to{ 0.0f, 0.0f, 0.0f };
	bool blocked = false;         ///< CLOSEST_PATH
	float costMultiplier = 0.0f;  ///< CLOSEST_PATH
	bool moveAllies = false;      ///< CLOSEST_PATH
	PathfindObjectID ignoreObstacle = PATHFIND_INVALID_ID; ///< Pathfinder::setIgnoreObstacleID at the call
	bool unlessLinePassable = false; ///< the caller asks only when the straight line is blocked (AIMover::computePath's quick path); not an argument

	bool sameCall(const PathfindSearchPlan &o) const; ///< bit for bit
};

class PathfindParallel
{
public:
	PathfindParallel();
	~PathfindParallel();
	PathfindParallel(const PathfindParallel &) = delete;
	PathfindParallel &operator=(const PathfindParallel &) = delete;

	enum
	{
		kBatch = 32,   ///< the most requests a batch takes from the queue: a rule of the simulation, not of the machine
		kMinSearches = 2 ///< fewer planned searches than this run where they are asked for
	};

	// step 2: every plan solved on the logic job pool against `master` as it is now; `searchCap` is each search's cell cap (Pathfinder::m_uberSearchCap)
	void solve(Pathfinder &master, const std::vector<PathfindSearchPlan> &plans, int searchCap);
	bool waiting() const { return m_waiting != 0; }
	// step 3: the answer of a solved search with this call's arguments, once; its cells count for `master` as if it had searched. False: search now
	bool take(Pathfinder &master, const PathfindSearchPlan &call, bool *partial, Path *&path);
	// the answers nobody took go (the queue's budget ran out, or the request asked for something else)
	void drop();

	struct Stats
	{
		std::uint64_t batches = 0, solved = 0; ///< solve calls and their searches
		std::uint64_t taken = 0;               ///< solved searches that answered a request
		std::uint64_t dropped = 0;             ///< solved for nothing
		std::uint64_t endTaken = 0;            ///< of the dropped: another request of the batch took the path's end
	};
	const Stats &stats() const { return m_stats; }

private:
	struct Answer
	{
		PathfindSearchPlan plan;
		std::unique_ptr<Path> path;
		bool partial = false;
		bool open = false;    ///< solved and not yet taken
		int cells = 0;        ///< what the search added to m_cumulativeCellsAllocated
		int allocs = 0;       ///< and to m_uberSearchAllocs
		int endGoals = 0;     ///< the other units' goal reservations on the path's last cell when it was solved
		std::vector<std::string> stops;
	};
	struct Worker
	{
		std::unique_ptr<Pathfinder> pf;
		std::uint64_t batch = 0;        ///< the batch its scalars were copied for
		std::uint32_t structVersion = 0; ///< the master's m_structVersion of its zones, walls and raised layers
	};
	class WorkerLease;

	static int goalsOfOthers(const Pathfinder &master, const Path &path, const PathfindObject *obj);
	void sync(const Pathfinder &master, Worker &w) const;
	void search(const Pathfinder &master, Worker &w, Answer &a, int searchCap) const;

	std::vector<Answer> m_answers;
	std::size_t m_waiting = 0;
	std::uint64_t m_batch = 0;
	std::mutex m_mutex; ///< the free workers
	std::vector<std::unique_ptr<Worker>> m_workers;
	std::vector<Worker *> m_free;
	Stats m_stats;
};
