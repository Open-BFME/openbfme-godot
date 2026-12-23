// OpenBFME. GPL-3.0.
//
// Enhanced only (docs/UBER.md, AVOID): which units a moving unit goes around, and what it does when it cannot. See AIPathfindAvoid.cpp.

#include "GameLogic/AI/AIMove.h"

#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/SimMath.h"

namespace
{
const unsigned kDetourFrames = 3; // a unit looks for a way around every third frame at most
// logic frames, 5 a second
const int kPatienceFrames = 5;          // a unit waits 1 s for one that crosses its way
const int kSettleFrames = 10;           // a unit held for 2 s close to its goal stops where it is
const int kBackFrames = 8;              // a held large unit changes between forward and back this often
const int kWaitFrames = 75;             // a unit held for 15 s anywhere else ...
const unsigned kPushThroughFrames = 10; // ... goes through the others for 2 s, so a narrow place never stays jammed
const float kSettleDistance = 100.0f;
const float kSameWay = 0.5f, kOncoming = -0.7f; // the cosine of the angle between two headings: within 60 degrees, and beyond 135
} // namespace

bool AIMover::leavesBuilding() const
{
	// AI_FOLLOW_EXITPRODUCTION_PATH before its last point, the rally point: a recruit keeps to the door's line, as in the original
	return m_host.stateId() == 7 && !m_isFinalGoal;
}

bool AIMover::avoidsUnits()
{
	return !leavesBuilding() && m_pf.uberLimits() && m_pf.isMapReady() && isDoingGroundMovement() && !m_host.isContained() && !m_host.canPathThroughUnits() && m_ignoreUntil <= m_host.frame() &&
		m_host.attackTargetOf(m_host.pathfindObject()) == PATHFIND_INVALID_ID && !m_host.isDeployedSiegeTower();
}

bool AIMover::avoidsUnit(const PathfindObject &o)
{
	PathfindObject &obj = m_host.pathfindObject();
	const PathfindObjectID entering = m_host.enterTargetOf(obj);
	if (o.getContainer() == &obj || o.getID() == entering || o.getID() == m_ignoreObstacleId || (o.getContainer() && o.getContainer()->getID() == entering))
	{
		return false;
	}
	// an enemy is retail's: it blocks (RW 0x66D16E) or is crushed
	return obj.getRelationship(o) != PATHFIND_ENEMIES && !o.canPathThroughUnits() && m_host.enterTargetOf(o) != obj.getID();
}

bool AIMover::sharesGround()
{
	const PathfindObject &obj = m_host.pathfindObject();
	return m_pf.avoidedCells(obj, obj.getPosition(), obj.getOrientation(), [&](const PathfindObject &o) { return avoidsUnit(o); }) > 0;
}

bool AIMover::movesWithin(const PathfindObject &o, float cosine)
{
	const AIMover *other = m_host.moverOf(o.getContainer() ? o.getContainer()->getID() : o.getID());
	if (!other || !other->isMoving())
	{
		return false;
	}
	const Coord2D a = m_host.unitDirectionOf(m_host.pathfindObject()), b = m_host.unitDirectionOf(o);
	return SimMath::addf32(SimMath::mulf32(a.x, b.x), SimMath::mulf32(a.y, b.y)) > cosine;
}

bool AIMover::placeIsTaken(Coord3D &other)
{
	PathfindObject &obj = m_host.pathfindObject();
	if (!m_pf.uberLimits() || !m_pf.isMapReady() || leavesBuilding() || !isDoingGroundMovement() || m_host.isContained() || m_host.canPathThroughUnits())
	{
		return false;
	}
	// a sixth of a hull: units that stop side by side may share a cell or two at the edge
	const Coord3D pos = obj.getPosition();
	const float angle = obj.getOrientation();
	const int all = m_pf.avoidedCells(obj, pos, angle, [&](const PathfindObject &o) { return avoidsUnit(o) && !movesWithin(o, -2.0f); });
	if (obj.isKindOf(PK_DOZER) || obj.isKindOf(PK_HARVESTER) || all * 6 <= m_pf.footprintCellCount(obj, pos, angle))
	{
		return false;
	}
	other = pos;
	const bool large = obj.isKindOf(PK_LARGE_RECTANGLE_PATHFIND);
	if (!(large ? m_pf.adjustDestinationFacing(obj, m_host.locomotorInfo(), &other, &pos, angle) : m_pf.adjustDestination(obj, m_host.locomotorInfo(), &other, &pos)))
	{
		return false;
	}
	return SimMath::length2d(SimMath::subf32(other.x, pos.x), SimMath::subf32(other.y, pos.y)) > 15.0f;
}

void AIMover::goAroundUnits(float &speed)
{
	if (!avoidsUnits())
	{
		return;
	}
	if (m_ignoreUntil == m_host.frame() && sharesGround())
	{
		++m_ignoreUntil; // a unit goes through another until it is clear of it
		return;
	}
	PathfindObject &obj = m_host.pathfindObject();
	const unsigned frame = m_host.frame();
	const auto avoids = [&](const PathfindObject &o) { return avoidsUnit(o); };
	// further ahead: what will still be there, a unit that stands or comes the other way. One that moves on is waited for, unless the wait gets long; one that
	// goes the same way is followed
	const float passing = m_blockedFrames > kPatienceFrames ? kSameWay : kOncoming;
	const auto avoidsFar = [&](const PathfindObject &o) { return avoidsUnit(o) && !movesWithin(o, passing); };
	const float maxSpeed = m_host.locomotor()->getMaxSpeedForCondition(m_host.locomotorHost());
	if (m_blockedFrames > 0)
	{
		// doLocomotor stops a blocked unit for a frame, as retail does for an enemy; a unit held by its own side tries again at once
		const Coord3D pos = obj.getPosition(), next = m_path->computePointAhead(SimMath::mulf32(maxSpeed, 1.5f)).position;
		const float angle = (float)SimMath::atan2d(SimMath::subf32(next.y, pos.y), SimMath::subf32(next.x, pos.x));
		if (m_pf.avoidedCells(obj, next, angle, [&](const PathfindObject &o) { return obj.getRelationship(o) == PATHFIND_ENEMIES; }) == 0)
		{
			speed = m_desiredSpeed < maxSpeed ? m_desiredSpeed : maxSpeed;
		}
	}
	PathfindObjectID blocker = PATHFIND_INVALID_ID;
	bool parked = false;
	const bool mayDetour = (frame + obj.getID()) % kDetourFrames == 0;
	if (m_pf.goAround(obj, m_host.locomotorInfo(), m_desiredSpeed < maxSpeed ? m_desiredSpeed : maxSpeed, *m_path, mayDetour, avoids, avoidsFar) == Pathfinder::AVOID_WAIT)
	{
		blocker = m_pf.avoidBlocker();
		const AIMover *other = m_host.moverOf(blocker);
		parked = !other || !other->isMoving();
		const float along = other && movesWithin(other->m_host.pathfindObject(), kSameWay) ? m_host.speedOf(other->m_host.pathfindObject()) : 0.0f;
		speed = along < speed ? along : speed;
		m_isBlocked = m_isBlocked || !(along > 0.0f); // counted by the next frame's m_blockedFrames
	}
	if (m_blockedFrames <= kSettleFrames)
	{
		return;
	}
	const Coord3D pos = obj.getPosition();
	const float reach = SimMath::mulf32(obj.getGeometry().majorRadius, 1.5f);
	// a builder or a gatherer has work at its goal: it does not settle for a place close by
	const bool works = obj.isKindOf(PK_DOZER) || obj.isKindOf(PK_HARVESTER);
	if (const PathNode *last = m_path->getLastNode(); last && parked && !works && !sharesGround())
	{
		const Coord3D *end = last->getPosition();
		if (SimMath::length2d(SimMath::subf32(end->x, pos.x), SimMath::subf32(end->y, pos.y)) < (reach > kSettleDistance ? reach : kSettleDistance))
		{
			// the goal cannot be reached: the unit's own place becomes the goal
			computeQuickPath(pos);
			m_pf.updateGoal(obj, &pos, obj.getLayer());
			return;
		}
	}
	if (m_blockedFrames > kWaitFrames)
	{
		m_isBlocked = false;
		m_blockedFrames = 0;
		m_ignoreUntil = frame + kPushThroughFrames;
	}
	else if (m_blockedFrames % kSettleFrames == 1 && blocker != PATHFIND_INVALID_ID)
	{
		m_host.askToStepAside(blocker);
	}
}

void AIMover::moveBesideUnits(const std::function<void(const Coord3D *straight)> &move)
{
	if (!avoidsUnits())
	{
		move(nullptr);
		return;
	}
	PathfindObject &obj = m_host.pathfindObject();
	LocomotorHost &lh = m_host.locomotorHost();
	const auto avoids = [&](const PathfindObject &o) { return avoidsUnit(o); };
	const auto shared = [&] { return m_pf.avoidedCells(obj, obj.getPosition(), obj.getOrientation(), avoids); };
	const int before = shared();
	const LocomotorMatrix was = lh.getTransform();
	const float speed = m_host.locomotor()->speed();
	move(nullptr);
	if (shared() <= before)
	{
		return;
	}
	// the step or the turn would put the unit into another: undone, then the same step straight on. A large unit held for longer goes back and forth by turns,
	// which makes the room to turn
	lh.setTransform(was);
	const bool back = obj.isKindOf(PK_LARGE_RECTANGLE_PATHFIND) && (m_blockedFrames / kBackFrames) % 2 == 1;
	const Coord3D pos = obj.getPosition();
	const Coord2D dir = m_host.unitDirectionOf(obj);
	const float reach = back ? -20.0f : 20.0f;
	const Coord3D ahead{ SimMath::addf32(pos.x, SimMath::mulf32(dir.x, reach)), SimMath::addf32(pos.y, SimMath::mulf32(dir.y, reach)), pos.z };
	if (!m_pf.isLineBlocked(&obj, m_host.locomotorInfo().validSurfaces, obj.getLayer(), pos, ahead))
	{
		if (back)
		{
			const float step = SimMath::mulf32(m_host.locomotor()->getMaxSpeedForCondition(m_host.locomotorHost()), 0.5f);
			m_host.setPosition({ SimMath::subf32(pos.x, SimMath::mulf32(dir.x, step)), SimMath::subf32(pos.y, SimMath::mulf32(dir.y, step)), pos.z });
		}
		else
		{
			m_host.locomotor()->setSpeed(speed);
			move(&ahead);
		}
		if (shared() <= before)
		{
			m_isBlocked = m_isBlocked || back; // the count goes on
			return;
		}
		lh.setTransform(was);
	}
	m_host.locomotor()->setSpeed(0.0f);
	m_isBlocked = true;
}
