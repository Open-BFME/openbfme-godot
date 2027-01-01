// OpenBFME. GPL-3.0.
//
// Path searches on the logic job pool (lane UBER-MT): see AIPathfindParallel.h for the rule.

#include "GameLogic/AI/AIPathfindParallel.h"

#include "Common/JobSystem.h"

#include <algorithm>
#include <cstring>

namespace
{
bool sameBits(float a, float b)
{
	return std::memcmp(&a, &b, sizeof(float)) == 0;
}

bool sameBits(const Coord3D &a, const Coord3D &b)
{
	return sameBits(a.x, b.x) && sameBits(a.y, b.y) && sameBits(a.z, b.z);
}

bool sameLocomotor(const PathfindLocomotorInfo &a, const PathfindLocomotorInfo &b)
{
	return a.validSurfaces == b.validSurfaces && a.downhillOnly == b.downhillOnly && a.crusher == b.crusher && a.present == b.present &&
		sameBits(a.fastTurnRadius, b.fastTurnRadius) && sameBits(a.slowTurnRadius, b.slowTurnRadius) &&
		a.fasterThanQuarterSpeed == b.fasterThanQuarterSpeed && a.canReverse == b.canReverse && sameBits(a.maxTurnWithoutReform, b.maxTurnWithoutReform) &&
		sameBits(a.turnThresholdHS, b.turnThresholdHS) && a.floatingZ == b.floatingZ;
}

const int kWorkerPoolRecords = 8192; // a worker's first block of cell records; it grows as a search needs (PathfindCellInfoPool::setGrowthLimit)
const int kWorkerPoolMax = 1 << 28;
} // namespace

bool PathfindSearchPlan::sameCall(const PathfindSearchPlan &o) const
{
	return kind == o.kind && obj == o.obj && blocked == o.blocked && moveAllies == o.moveAllies && ignoreObstacle == o.ignoreObstacle &&
		sameBits(costMultiplier, o.costMultiplier) && sameBits(from, o.from) && sameBits(to, o.to) && sameLocomotor(loco, o.loco);
}

// ---------------------------------------------------------------------------------------------------------
// a worker's pathfinder
// ---------------------------------------------------------------------------------------------------------
void Pathfinder::fetchCell(size_t k, int x, int y)
{
	m_blockOfMapCells[k].copyForSearch(m_master->m_blockOfMapCells[k], m_pool, ICoord2D{ x, y });
	m_fetchStamp[k] = m_fetchGen;
}

void Pathfinder::fetchRaisedCell(RaisedLayer &l, size_t layer, size_t k, int x, int y)
{
	l.cells[k].copyForSearch(m_master->m_raised[layer].cells[k], m_pool, ICoord2D{ x, y });
	l.fetchStamp[k] = m_fetchGen;
}

void Pathfinder::beginWorkerSearch(const Pathfinder &master, PathfindObjectID ignoreObstacle, int searchCap)
{
	m_master = &master;
	m_pool.reclaimIssued(); // the last search's records; the cells that name them are all stale below
	if (++m_fetchGen == 0)
	{
		std::fill(m_fetchStamp.begin(), m_fetchStamp.end(), 0u);
		for (RaisedLayer &l : m_raised)
		{
			std::fill(l.fetchStamp.begin(), l.fetchStamp.end(), 0u);
		}
		m_fetchGen = 1;
	}
	m_open.clear();
	m_closedList = nullptr;
	m_isTunneling = false;
	m_ignoreObstacleID = ignoreObstacle;
	m_cumulativeCellsAllocated = 0;
	m_shortcutCounter = 0;
	m_uberSearchCap = searchCap;
	m_uberSearchAllocs = 0;
	for (int b : m_hierBlocks)
	{
		m_hierIndex[(size_t)b] = -1;
	}
	m_hierBlocks.clear();
	m_hierLast = -1;
	m_portalHops.clear();
	m_zoneManager.setAllPassable();
	m_stops.clear();
}

void PathfindParallel::sync(const Pathfinder &master, Worker &w) const
{
	if (!w.pf)
	{
		PathfindConfig config = master.m_config;
		config.cellInfoPoolSize = kWorkerPoolRecords;
		w.pf = std::make_unique<Pathfinder>(config, master.m_world);
		w.pf->m_pool.setGrowthLimit(kWorkerPoolMax);
		w.pf->m_pool.keepIssueLog(true);
	}
	if (w.batch == m_batch)
	{
		return;
	}
	Pathfinder &pf = *w.pf;
	w.batch = m_batch;
	pf.m_world = master.m_world;
	pf.m_terrain = master.m_terrain;
	pf.m_extent = master.m_extent;
	pf.m_logicalExtent = master.m_logicalExtent;
	pf.m_stride = master.m_stride;
	pf.m_isMapReady = master.m_isMapReady;
	pf.m_uberLimits = master.m_uberLimits;
	pf.m_searchShortcuts = master.m_searchShortcuts;
	if (pf.m_blockOfMapCells.size() != master.m_blockOfMapCells.size())
	{
		pf.m_pool.reclaimIssued();
		pf.m_blockOfMapCells.assign(master.m_blockOfMapCells.size(), PathfindCell());
		pf.m_fetchStamp.assign(master.m_blockOfMapCells.size(), 0u);
		pf.m_fetchGen = 0;
		for (Pathfinder::RaisedLayer &l : pf.m_raised)
		{
			std::fill(l.fetchStamp.begin(), l.fetchStamp.end(), 0u);
		}
	}
	// the waypoints change through pointers (Pathfinder::findWaypoint), so they are copied for every batch; a map has a handful, most have none
	if (!master.m_waypointSlots.empty() || !pf.m_waypointSlots.empty())
	{
		pf.m_waypointSlots = master.m_waypointSlots;
		pf.m_waypointIds = master.m_waypointIds;
	}
	if (w.structVersion == master.m_structVersion)
	{
		return;
	}
	w.structVersion = master.m_structVersion;
	pf.m_config = master.m_config;
	pf.m_config.cellInfoPoolSize = kWorkerPoolRecords;
	pf.m_zoneManager = master.m_zoneManager;
	pf.m_wallHeights = master.m_wallHeights;
	pf.m_wallPieces = master.m_wallPieces;
	pf.m_anyRaised = master.m_anyRaised;
	pf.m_raised = master.m_raised;
	for (Pathfinder::RaisedLayer &l : pf.m_raised)
	{
		// the classes and zones stay as they are until the next version; the records are the game's and come with a fetch
		for (PathfindCell &c : l.cells)
		{
			const PathfindCell theirs = c;
			c.copyForSearch(theirs, pf.m_pool, ICoord2D{ 0, 0 });
		}
		l.fetchStamp.assign(l.cells.size(), 0u);
	}
}

void PathfindParallel::search(const Pathfinder &master, Worker &w, Answer &a, int searchCap) const
{
	Pathfinder &pf = *w.pf;
	pf.beginWorkerSearch(master, a.plan.ignoreObstacle, searchCap);
	const PathfindSearchPlan &p = a.plan;
	Path *path = nullptr;
	a.partial = false;
	if (p.unlessLinePassable && pf.isLinePassable(p.obj, p.loco.validSurfaces, p.obj->getLayer(), p.from, p.to, false, true))
	{
		a.open = false; // no search will be asked for
		return;
	}
	if (p.kind == PathfindSearchPlan::PATH)
	{
		path = pf.findPath(p.obj, p.loco, &p.from, &p.to, &a.partial);
	}
	else
	{
		path = pf.findClosestPath(p.obj, p.loco, &p.from, &p.to, p.blocked, p.costMultiplier, p.moveAllies);
	}
	if (path)
	{
		if (path->waypointSource())
		{
			path->setWaypointSource(&master);
		}
		a.endGoals = goalsOfOthers(master, *path, p.obj);
	}
	a.path.reset(path);
	a.cells = pf.m_cumulativeCellsAllocated;
	a.allocs = pf.m_uberSearchAllocs;
	a.stops = std::move(pf.m_stops);
	pf.m_stops.clear();
	a.open = true;
}

// ---------------------------------------------------------------------------------------------------------
// the batches
// ---------------------------------------------------------------------------------------------------------
PathfindParallel::PathfindParallel() = default;
PathfindParallel::~PathfindParallel() = default;

// a worker for the time one chunk needs one: as many exist as chunks ever ran at once
class PathfindParallel::WorkerLease
{
public:
	explicit WorkerLease(PathfindParallel &owner)
		: m_owner(owner)
	{
		std::lock_guard<std::mutex> lock(owner.m_mutex);
		if (owner.m_free.empty())
		{
			owner.m_workers.push_back(std::make_unique<Worker>());
			owner.m_free.push_back(owner.m_workers.back().get());
		}
		m_worker = owner.m_free.back();
		owner.m_free.pop_back();
	}
	~WorkerLease()
	{
		std::lock_guard<std::mutex> lock(m_owner.m_mutex);
		m_owner.m_free.push_back(m_worker);
	}
	WorkerLease(const WorkerLease &) = delete;
	WorkerLease &operator=(const WorkerLease &) = delete;
	Worker &worker() { return *m_worker; }

private:
	PathfindParallel &m_owner;
	Worker *m_worker;
};

int PathfindParallel::goalsOfOthers(const Pathfinder &master, const Path &path, const PathfindObject *obj)
{
	const PathNode *end = path.getLastNode();
	if (!end)
	{
		return 0;
	}
	const ICoord2D at = Pathfinder::worldToCellUnclamped(end->getPosition(), true);
	const PathfindCell *cell = isRaisedLayer(end->getLayer()) ? master.raisedCellAt(end->getLayer(), at.x, at.y) : nullptr;
	if (!cell)
	{
		cell = master.cellAt(at.x, at.y);
	}
	int n = 0;
	for (const PathfindOccupant *o = cell ? cell->occupants(OCC_GROUND_GOAL) : nullptr; o; o = o->next)
	{
		n += (obj && o->owner == obj->getID()) ? 0 : 1;
	}
	return n;
}

void PathfindParallel::solve(Pathfinder &master, const std::vector<PathfindSearchPlan> &plans, int searchCap)
{
	drop();
	if (plans.empty())
	{
		return;
	}
	++m_batch;
	++m_stats.batches;
	if (master.m_world)
	{
		master.m_world->prepareParallelSearches();
	}
	m_answers.resize(plans.size());
	for (std::size_t i = 0; i < plans.size(); ++i)
	{
		m_answers[i].plan = plans[i];
		if (plans[i].obj)
		{
			plans[i].obj->getGeometry(); // an object's own shape is made on first use
		}
	}
	JobSystem::logic().parallelFor(plans.size(), 1, [this, &master, searchCap](std::size_t, std::size_t begin, std::size_t end) {
		WorkerLease lease(*this);
		sync(master, lease.worker());
		for (std::size_t i = begin; i < end; ++i)
		{
			search(master, lease.worker(), m_answers[i], searchCap);
		}
	});
	m_waiting = 0;
	for (const Answer &a : m_answers)
	{
		m_waiting += a.open ? 1 : 0;
	}
	m_stats.solved += m_waiting;
}

bool PathfindParallel::take(Pathfinder &master, const PathfindSearchPlan &call, bool *partial, Path *&path)
{
	for (Answer &a : m_answers)
	{
		if (!a.open || !a.plan.sameCall(call))
		{
			continue;
		}
		a.open = false;
		--m_waiting;
		if (a.path && goalsOfOthers(master, *a.path, a.plan.obj) > a.endGoals)
		{
			++m_stats.endTaken;
			++m_stats.dropped;
			a.path.reset();
			return false;
		}
		++m_stats.taken;
		for (const std::string &s : a.stops)
		{
			master.note(s.c_str());
		}
		master.m_cumulativeCellsAllocated += a.cells;
		master.m_uberSearchAllocs += a.allocs;
		if (partial)
		{
			*partial = a.partial;
		}
		path = a.path.release();
		return true;
	}
	return false;
}

void PathfindParallel::drop()
{
	for (Answer &a : m_answers)
	{
		if (a.open)
		{
			++m_stats.dropped;
			a.open = false;
		}
		a.path.reset();
	}
	m_waiting = 0;
}

void Pathfinder::solveSearchesForTest(const std::vector<PathfindSearchPlan> &plans)
{
	if (!m_parallel)
	{
		m_parallel = std::make_unique<PathfindParallel>();
	}
	m_parallel->solve(*this, plans, m_uberSearchCap);
}

// Enhanced only: the second pass of processPathfindQueue. The requests leave the queue in its order. The frame's allowance (AIPathfind.h kUberCallsPerFrame)
// is spent in batches: as many requests as it pays for at kUberSearchFloor cells each, about what a search of a battle costs, so a batch is served whole and
// no search is made for nothing; a batch may overdraw the allowance, as retail's last search of a call does
void Pathfinder::processRequestsInBatches(PathfindRequestHandler &handler, int budget)
{
	const unsigned frame = m_world ? m_world->getFrame() : 0u;
	if (frame != m_uberFrame || m_uberFrameCalls >= (int)kUberCallsPerFrame)
	{
		m_uberFrame = frame;
		m_uberFrameCalls = 0;
		m_uberFrameCells = 0;
	}
	++m_uberFrameCalls;
	const long long allowance = (long long)budget * (int)kUberCallsPerFrame - m_uberFrameCells;
	std::vector<PathfindSearchPlan> plans;
	while (!m_queue1.empty() && m_cumulativeCellsAllocated < allowance)
	{
		const long long left = allowance - m_cumulativeCellsAllocated;
		const size_t affordable = (size_t)std::min<long long>((left + (int)kUberSearchFloor - 1) / (int)kUberSearchFloor, (long long)PathfindParallel::kBatch);
		const size_t n = std::min(affordable, m_queue1.size());
		const int searchCap = (int)std::max<long long>((int)kUberSearchFloor, std::min<long long>(budget, left));
		plans.clear();
		for (size_t i = 0; n >= (size_t)PathfindParallel::kMinSearches && i < n; ++i)
		{
			const PathfindObjectID id = m_queue1.at(i);
			PathfindSearchPlan plan;
			if (m_world && m_world->findObjectByID(id) && handler.planPathfind(id, plan))
			{
				plans.push_back(plan);
			}
		}
		if (plans.size() >= (size_t)PathfindParallel::kMinSearches)
		{
			if (!m_parallel)
			{
				m_parallel = std::make_unique<PathfindParallel>();
			}
			m_parallel->solve(*this, plans, searchCap);
		}
		for (size_t i = 0; i < n && !m_queue1.empty(); ++i)
		{
			const PathfindObjectID id = m_queue1.pop();
			if (m_world && m_world->findObjectByID(id))
			{
				m_uberSearchCap = searchCap;
				m_uberSearchAllocs = 0;
				handler.doPathfind(id);
			}
		}
		if (m_parallel)
		{
			m_parallel->drop();
		}
	}
	m_uberFrameCells += m_cumulativeCellsAllocated;
}
