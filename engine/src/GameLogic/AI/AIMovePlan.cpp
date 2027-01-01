// OpenBFME. GPL-3.0.
//
// Lane UBER-MT (Enhanced only, docs/UBER.md): which search a waiting unit's path request will ask the pathfinder for (AIPathfindParallel.h). It follows
// AIMover::doPathfind and AIMover::computePath (AIMove.cpp) up to their first search and changes nothing. A plan that turns out wrong costs only its time: the
// request is served by those functions, which take a solved search only for exactly the arguments they ask with.

#include "GameLogic/AI/AIMove.h"
#include "GameLogic/AI/AIPathfindParallel.h"
#include "GameLogic/SimMath.h"

namespace
{
// Pathfinder::m_ignoreObstacleID as doPathfind sets it, for the time of the plan's tests
class IgnoreObstacleScope
{
public:
	IgnoreObstacleScope(Pathfinder &pf, PathfindObjectID id)
		: m_pf(pf)
		, m_before(pf.ignoreObstacleID())
	{
		pf.setIgnoreObstacleID(id);
	}
	~IgnoreObstacleScope() { m_pf.setIgnoreObstacleID(m_before); }
	IgnoreObstacleScope(const IgnoreObstacleScope &) = delete;
	IgnoreObstacleScope &operator=(const IgnoreObstacleScope &) = delete;

private:
	Pathfinder &m_pf;
	PathfindObjectID m_before;
};
} // namespace

bool AIMover::planSearch(PathfindSearchPlan &plan) const
{
	// the safe path and the attack path (whose search asks the unit's weapon) stay where they are asked for
	if (!m_waitingForPath || m_safeRequest || m_attackRequest)
	{
		return false;
	}
	PathfindObject &obj = m_host.pathfindObject();
	const PathfindLocomotorInfo info = m_host.locomotorInfo();
	const bool ground = isDoingGroundMovement();
	const Coord3D pos = obj.getPosition();
	plan = PathfindSearchPlan();
	plan.obj = &obj;
	plan.loco = info;
	plan.from = pos;
	plan.ignoreObstacle = m_ignoreObstacleId;
	if (m_meleeApproachRequest && ground)
	{
		plan.kind = PathfindSearchPlan::CLOSEST_PATH;
		plan.to = m_attackPos;
		plan.blocked = m_blockedFrames > 0;
		plan.costMultiplier = 0.0500000007f;
		return true;
	}
	// computePath
	const Coord3D dest = m_requestedDest;
	if ((m_path && pointAheadIsPortal()) || ((info.validSurfaces & LOCOMOTORSURFACE_AIR) && !ground))
	{
		return false;
	}
	ICoord2D lo, hi;
	m_pf.getLogicalExtent(lo, hi);
	const float x0 = SimMath::mulf32((float)lo.x, 10.0f), y0 = SimMath::mulf32((float)lo.y, 10.0f);
	const float x1 = SimMath::mulf32((float)(hi.x + 1), 10.0f), y1 = SimMath::mulf32((float)(hi.y + 1), 10.0f);
	const bool destIn = dest.x > x0 && dest.x < x1 && dest.y > y0 && dest.y < y1;
	const bool posIn = pos.x > x0 && pos.x < x1 && pos.y > y0 && pos.y < y1;
	if ((!destIn && !posIn) || (m_host.stateId() == 7 && obj.canPathThroughUnits()))
	{
		return false;
	}
	plan.to = dest;
	const bool specialLayer = (int)obj.getLayer() >= 2 && (int)obj.getLayer() <= 15;
	plan.unlessLinePassable = !m_isFinalGoal && !specialLayer;
	const IgnoreObstacleScope ignore(m_pf, m_ignoreObstacleId);
	if (!m_pf.validMovementPosition(&obj, info, m_pf.getLayerAt(obj, dest), &dest))
	{
		plan.kind = PathfindSearchPlan::CLOSEST_PATH;
		plan.blocked = m_blockedFrames > 0;
		plan.costMultiplier = 0.0f;
		return m_blockedFrames <= 0 || m_path == nullptr; // a blocked unit keeps its path
	}
	plan.kind = PathfindSearchPlan::PATH;
	return m_blockedFrames <= 0; // a blocked unit patches its path
}

bool AIMoveWorld::planPathfind(PathfindObjectID id, PathfindSearchPlan &plan)
{
	const AIMover *m = find(id);
	return m && m->planSearch(plan);
}
