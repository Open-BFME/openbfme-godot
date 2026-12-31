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
const int kBackFrames = 20;             // a held large unit changes between forward and back this often
const int kWaitFrames = 75;             // a unit held for 15 s anywhere else ...
const unsigned kPushThroughFrames = 10; // ... goes through the others for 2 s, so a narrow place never stays jammed
const float kSettleDistance = 100.0f;
const float kGain = 10.0f;              // a long hull gets on when it comes this much closer to its goal
const float kStraight = 0.98f;          // the cosine of 11 degrees: a ship whose way leads further aside has to turn
const int kEdge = 6;                    // hulls side by side may share a sixth of their cells
const float kDrift = 0.25f;              // a long hull that does not turn drifts sideways by this part of its way at most
const unsigned kRiderLevel = 3;         // the CrushableLevel of cavalry in the game data: only a mumak crushes above it
const float kSameWay = 0.5f, kOncoming = -0.7f; // the cosine of the angle between two headings: within 60 degrees, and beyond 135
} // namespace

bool AIMover::leavesBuilding() const
{
	// AI_FOLLOW_EXITPRODUCTION_PATH before its last point, the rally point: a recruit keeps to the door's line, as in the original
	return m_host.stateId() == 7 && !m_isFinalGoal;
}

bool AIMover::avoidsUnits()
{
	return !m_host.pathfindObject().isKindOf(PK_HORDE) && !leavesBuilding() && m_pf.uberLimits() && m_pf.isMapReady() && isDoingGroundMovement() && !m_host.isContained() && !m_host.canPathThroughUnits() && m_ignoreUntil <= m_host.frame() &&
		m_host.attackTargetOf(m_host.pathfindObject()) == PATHFIND_INVALID_ID && !m_host.isDeployedSiegeTower();
}

bool AIMover::stepsOver(const PathfindObject &big, const PathfindObject &small)
{
	return big.isKindOf(PK_PATH_THROUGH_INFANTRY) && big.getCrusherLevel() > kRiderLevel && (small.isKindOf(PK_INFANTRY) || small.isKindOf(PK_CAVALRY)) && !small.isKindOf(PK_TROLL);
}

bool AIMover::avoidsUnit(const PathfindObject &o)
{
	PathfindObject &obj = m_host.pathfindObject();
	const PathfindObjectID entering = m_host.enterTargetOf(obj);
	if (o.getContainer() == &obj || o.getID() == entering || o.getID() == m_ignoreObstacleId || (o.getContainer() && o.getContainer()->getID() == entering))
	{
		return false;
	}
	for (const PathfindObject *c = o.getContainer(); c; c = c->getContainer())
	{
		if (!c->isKindOf(PK_HORDE))
		{
			return false; // carried, also as a horde (the archers on a mumak): only the carrier stands on the ground
		}
	}
	if (stepsOver(obj, o) || stepsOver(o, obj))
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

bool AIMover::placeIsTaken(Coord3D &other, const float *finalAngle, const Coord3D *arrival)
{
	PathfindObject &obj = m_host.pathfindObject();
	if (!m_pf.uberLimits() || !m_pf.isMapReady() || leavesBuilding() || !isDoingGroundMovement() || m_host.isContained() || m_host.canPathThroughUnits())
	{
		return false;
	}
	// a sixth of a hull: units that stop side by side may share a cell or two at the edge
	const Coord3D pos = arrival ? *arrival : obj.getPosition();
	// Enhanced only. A battalion approaching at an angle can overlap
	// its neighbour until the final turn. Test the footprint it will
	// actually occupy before sending the entire battalion elsewhere.
	const float angle = finalAngle && obj.isKindOf(PK_HORDE) ? *finalAngle : obj.getOrientation();
	const int all = m_pf.avoidedCells(obj, pos, angle, [&](const PathfindObject &o) { return avoidsUnit(o) && !movesWithin(o, -2.0f); });
	if (obj.isKindOf(PK_DOZER) || obj.isKindOf(PK_HARVESTER) || all * kEdge <= m_pf.footprintCellCount(obj, pos, angle))
	{
		return false;
	}
	other = pos;
	const bool large = obj.isKindOf(PK_LARGE_RECTANGLE_PATHFIND);
	if (!m_pf.adjustDestinationForOrder(obj, m_host.locomotorInfo(), &other, &pos, large ? &angle : nullptr))
	{
		return false;
	}
	return SimMath::length2d(SimMath::subf32(other.x, pos.x), SimMath::subf32(other.y, pos.y)) > 15.0f;
}

bool AIMover::hasToTurn()
{
	if (!m_path)
	{
		return false;
	}
	const PathfindObject &obj = m_host.pathfindObject();
	const Coord3D pos = obj.getPosition(), way = m_path->computePointAhead(obj.getGeometry().majorRadius).position;
	const Coord2D bow = m_host.unitDirectionOf(obj);
	const float x = SimMath::subf32(way.x, pos.x), y = SimMath::subf32(way.y, pos.y);
	return SimMath::addf32(SimMath::mulf32(x, bow.x), SimMath::mulf32(y, bow.y)) < SimMath::mulf32(SimMath::length2d(x, y), kStraight);
}

int AIMover::mayShareCells(bool turning)
{
	// ships that all wait for each other's room to turn never get on: one that turns, or has not got clear of the others again
	// after it, may lie in them with half of its hull
	const PathfindObject &obj = m_host.pathfindObject();
	if (!turning || !obj.isKindOf(PK_SHIP) || !obj.isKindOf(PK_LARGE_RECTANGLE_PATHFIND))
	{
		return 0;
	}
	return m_pf.footprintCellCount(obj, obj.getPosition(), obj.getOrientation()) / 2;
}

int AIMover::countHeldFrames()
{
	// a hull that goes back and forth in front of the same obstacle gets on and is held by turns: only coming closer to its goal counts as getting on
	const PathNode *last = m_path ? m_path->getLastNode() : nullptr;
	if (!last || !m_host.pathfindObject().isKindOf(PK_LARGE_RECTANGLE_PATHFIND))
	{
		return 0;
	}
	const Coord3D pos = m_host.pathfindObject().getPosition(), end = *last->getPosition();
	const float left = SimMath::length2d(SimMath::subf32(end.x, pos.x), SimMath::subf32(end.y, pos.y));
	if (m_nearest < 0.0f || left < SimMath::subf32(m_nearest, kGain))
	{
		m_nearest = left;
		m_heldFrames = 0;
	}
	else if (m_blockedFrames > 0)
	{
		++m_heldFrames;
	}
	return m_heldFrames;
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
	const int noGain = countHeldFrames(), held = noGain > m_blockedFrames ? noGain : m_blockedFrames;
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
	if (m_pf.goAround(obj, m_host.locomotorInfo(), m_desiredSpeed < maxSpeed ? m_desiredSpeed : maxSpeed, *m_path, mayDetour, avoids, avoidsFar, mayShareCells(hasToTurn() || sharesGround())) == Pathfinder::AVOID_WAIT)
	{
		blocker = m_pf.avoidBlocker();
		const AIMover *other = m_host.moverOf(blocker);
		parked = !other || !other->isMoving();
		const float along = other && movesWithin(other->m_host.pathfindObject(), kSameWay) ? m_host.speedOf(other->m_host.pathfindObject()) : 0.0f;
		speed = along < speed ? along : speed;
		m_isBlocked = m_isBlocked || !(along > 0.0f); // counted by the next frame's m_blockedFrames
	}
	const bool large = obj.isKindOf(PK_LARGE_RECTANGLE_PATHFIND);
	const bool aside = large && m_host.isSteppingAside(); // a hull that only makes room stops as soon as it is held up itself
	if (m_blockedFrames == 0 || held <= (aside ? kPatienceFrames : kSettleFrames))
	{
		return;
	}
	const Coord3D pos = obj.getPosition();
	// a long hull takes a place further from its goal the longer it is held up, three times its radius at most
	const float hulls = large ? SimMath::addf32(1.5f, SimMath::divf32((float)held, 40.0f)) : 1.5f;
	const float reach = SimMath::mulf32(obj.getGeometry().majorRadius, hulls < 3.0f ? hulls : 3.0f);
	// a builder or a gatherer has work at its goal: it does not settle for a place close by
	const bool works = obj.isKindOf(PK_DOZER) || obj.isKindOf(PK_HARVESTER);
	const int cells = large ? m_pf.footprintCellCount(obj, pos, obj.getOrientation()) / kEdge : 0;
	if (const PathNode *last = m_path->getLastNode();
		last && (parked || large) && !works && m_pf.avoidedCells(obj, pos, obj.getOrientation(), avoids) <= cells)
	{
		const Coord3D *end = last->getPosition();
		if (aside || noGain > 2 * kWaitFrames || SimMath::length2d(SimMath::subf32(end->x, pos.x), SimMath::subf32(end->y, pos.y)) < (reach > kSettleDistance ? reach : kSettleDistance))
		{
			// the goal cannot be reached: the unit's own place becomes the goal
			computeQuickPath(pos);
			m_pf.updateGoal(obj, &pos, obj.getLayer());
			return;
		}
	}
	if (m_blockedFrames > kWaitFrames || noGain == kWaitFrames)
	{
		m_isBlocked = false;
		m_blockedFrames = 0;
		m_ignoreUntil = frame + kPushThroughFrames;
	}
	else if (m_blockedFrames % kSettleFrames == 1 && blocker != PATHFIND_INVALID_ID && !aside)
	{
		m_host.askToStepAside(blocker);
	}
}

bool AIMover::keepsCountingHeld()
{
	if (m_blockedFrames <= 0 || !m_pf.uberLimits() || m_goalType != AIGOAL_ON_PATH || !m_host.locomotor() || !m_host.pathfindObject().isKindOf(PK_LARGE_RECTANGLE_PATHFIND) || !avoidsUnits())
	{
		return false;
	}
	// at half its speed it is under way again
	return m_host.locomotor()->speed() < SimMath::mulf32(m_host.locomotor()->getMaxSpeedForCondition(m_host.locomotorHost()), 0.5f);
}

void AIMover::moveAlongHull(const std::function<void()> &move)
{
	// the locomotor puts a unit on its path (RW 0x5E5882), wherever it stands and whatever its heading. A long hull that made room for another stands beside its
	// path: in Enhanced it comes back to it at its own speed, and while it does not turn it goes where its bow points, with a small drift, never sideways
	PathfindObject &obj = m_host.pathfindObject();
	const Coord3D from = obj.getPosition();
	const float heading = obj.getOrientation();
	move();
	// a horde is a long rectangle too, but no hull: it shifts sideways as in the original, or its members do not get at the enemy
	if (!m_pf.uberLimits() || !m_pf.isMapReady() || !obj.isKindOf(PK_LARGE_RECTANGLE_PATHFIND) || obj.isKindOf(PK_HORDE) || !isDoingGroundMovement() || leavesBuilding() || m_host.isContained())
	{
		return;
	}
	const Coord3D to = obj.getPosition();
	const float signedSpeed = m_host.locomotor()->speed(), speed = signedSpeed < 0.0f ? -signedSpeed : signedSpeed; // below zero while the hull backs up
	float x = SimMath::subf32(to.x, from.x), y = SimMath::subf32(to.y, from.y);
	const float length = SimMath::length2d(x, y);
	const bool snaps = length > SimMath::addf32(speed, 1.0f);
	const bool slides = obj.getOrientation() == heading;
	if (!snaps && !slides)
	{
		return;
	}
	if (snaps)
	{
		const float part = SimMath::divf32(speed, length);
		x = SimMath::mulf32(x, part);
		y = SimMath::mulf32(y, part);
	}
	if (slides)
	{
		const Coord2D dir = m_host.unitDirectionOf(obj);
		float ahead = SimMath::addf32(SimMath::mulf32(x, dir.x), SimMath::mulf32(y, dir.y));
		float side = SimMath::subf32(SimMath::mulf32(y, dir.x), SimMath::mulf32(x, dir.y));
		if (ahead < 0.0f && !m_host.movingBackwards())
		{
			ahead = 0.0f; // its way lies behind it: it turns first
		}
		const float most = SimMath::mulf32(ahead < 0.0f ? -ahead : ahead, kDrift);
		side = side > most ? most : side < -most ? -most : side;
		x = SimMath::subf32(SimMath::mulf32(dir.x, ahead), SimMath::mulf32(dir.y, side));
		y = SimMath::addf32(SimMath::mulf32(dir.y, ahead), SimMath::mulf32(dir.x, side));
	}
	const Coord3D along{ SimMath::addf32(from.x, x), SimMath::addf32(from.y, y), to.z };
	if (!m_pf.isLineBlocked(&obj, m_host.locomotorInfo().validSurfaces, obj.getLayer(), from, along))
	{
		m_host.setPosition(along);
		if (m_path)
		{
			m_path->updateClosestSegment(along);
		}
	}
}

void AIMover::moveBesideUnits(float straightSpeed, const std::function<void()> &move)
{
	if (!avoidsUnits())
	{
		moveAlongHull(move);
		return;
	}
	PathfindObject &obj = m_host.pathfindObject();
	LocomotorHost &lh = m_host.locomotorHost();
	const auto avoids = [&](const PathfindObject &o) { return avoidsUnit(o); };
	const auto shared = [&] { return m_pf.avoidedCells(obj, obj.getPosition(), obj.getOrientation(), avoids); };
	const int before = shared(), mayShare = mayShareCells(before > 0 || hasToTurn()), allowed = before > mayShare ? before : mayShare;
	const LocomotorMatrix was = lh.getTransform();
	const float speedBefore = m_host.locomotor()->speed();
	const bool large = obj.isKindOf(PK_LARGE_RECTANGLE_PATHFIND);
	// a large unit that backs up (its speed is below zero) goes on until the stroke ends: it does not try its path every frame, which would shake it
	bool back = large && speedBefore < 0.0f && m_blockedFrames % kBackFrames != 0;
	if (!back)
	{
		if (speedBefore < 0.0f)
		{
			m_host.locomotor()->setSpeed(0.0f);
		}
		moveAlongHull(move);
		if (shared() <= allowed)
		{
			return;
		}
		const PathfindObjectID blocker = m_pf.avoidBlocker();
		// the step or the turn would put the unit into another: undone, then a step along its heading. A large unit held for longer goes back and forth by
		// turns, which makes the room to turn
		lh.setTransform(was);
		if (large && m_path)
		{
			// first the way along the hull that leads toward its path; with the path abeam, of two that hold each other one goes forward while the other backs up
			const Coord3D at = obj.getPosition(), way = m_path->computePointAhead(obj.getGeometry().majorRadius).position;
			const Coord2D bow = m_host.unitDirectionOf(obj);
			const float x = SimMath::subf32(way.x, at.x), y = SimMath::subf32(way.y, at.y);
			const float along = SimMath::addf32(SimMath::mulf32(x, bow.x), SimMath::mulf32(y, bow.y)), abeam = SimMath::mulf32(SimMath::length2d(x, y), 0.3f);
			back = along > abeam ? false : along < -abeam ? true : obj.getID() < blocker;
		}
		back = back != (large && (m_blockedFrames / kBackFrames) % 2 == 1);
		if (large && m_blockedFrames % kBackFrames == kSettleFrames + 1 && !m_host.isSteppingAside()) // two parked hulls would push each other around for ever
		{
			m_host.askToStepAside(blocker); // a parked unit beside it leaves it no room to turn
		}
	}
	const float maxSpeed = m_host.locomotor()->getMaxSpeedForCondition(m_host.locomotorHost());
	float step = straightSpeed < maxSpeed ? straightSpeed : maxSpeed;
	if (large)
	{
		// it waits first, then gathers way and loses it again before it turns back
		const int stroke = m_blockedFrames % kBackFrames, left = kBackFrames - stroke;
		const float gain = SimMath::divf32(maxSpeed, 10.0f), most = SimMath::mulf32(gain, (float)(left < 5 ? left : 5));
		step = SimMath::addf32(stroke == 0 || (speedBefore < 0.0f) != back ? 0.0f : back ? -speedBefore : speedBefore, gain);
		step = m_blockedFrames < kSettleFrames ? 0.0f : step < most ? step : most;
	}
	const Coord3D pos = obj.getPosition();
	const Coord2D dir = m_host.unitDirectionOf(obj);
	const float way = back ? -step : step;
	const Coord3D to{ SimMath::addf32(pos.x, SimMath::mulf32(dir.x, way)), SimMath::addf32(pos.y, SimMath::mulf32(dir.y, way)), pos.z };
	if (step != 0.0f && !m_pf.isLineBlocked(&obj, m_host.locomotorInfo().validSurfaces, obj.getLayer(), pos, to))
	{
		m_host.setPosition(to);
		if (shared() <= allowed)
		{
			if (large)
			{
				m_host.locomotor()->setSpeed(way);
			}
			m_isBlocked = m_isBlocked || large; // the count goes on
			return;
		}
		lh.setTransform(was);
	}
	m_host.locomotor()->setSpeed(0.0f);
	m_isBlocked = true;
}
