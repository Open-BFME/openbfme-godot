// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
//
// The movers' part of the obfme:AIWorld block (lane SAVE-4c, docs/SAVES.md section 8). OpenBFME native layout (stop S-4220): the AIMover is PATH-1's
// component of the fields retail keeps in AIUpdateInterface (AIUpdateInterface::xfer RW 0x667416, (1, 6), saves them with the module) and the internal move
// is AIInternalMoveToState (its base xfer RW 0x741923, (1, 3): the goal, the layer, a bool, the path goal, two frames, a bool, the final angle). The fields
// are this port's (every one crc covers, the requests' flags and the collider cache), with the path through Path::xfer (AIPathfindSnapshot.cpp).

#include "GameLogic/AI/AIMove.h"

#include "GameLogic/AI/AIXfer.h"

void AIMover::xfer(Xfer &x)
{
	// Enhanced-only: v3 adds the hold counter and nearest distance. Original
	// still writes v2, but must consume v3 saves made before the profile split.
	const bool enhanced = m_pf.uberLimits();
	XferVersion v{ 1, (std::uint8_t)(x.isLoading() || enhanced ? 3 : 2) };
	x.xferVersion(v);
	bool hasPath = m_path != nullptr;
	x.xferBool(&hasPath);
	if (x.isLoading())
	{
		// the path is made and loaded complete before it replaces the mover's
		std::unique_ptr<Path> loaded;
		if (hasPath)
		{
			loaded = std::make_unique<Path>(m_pf.uberLimits()); // lane UBER-PATH: the snapshot's profile set the pathfinder's limits before the movers load
			loaded->xfer(x);
			loaded->setWaypointSource(&m_pf); // lane WALL-2: its portal nodes name the pathfinder's waypoints (the source a search gives a path)
		}
		destroyPath();
		m_path = loaded.release();
	}
	else if (m_path)
	{
		m_path->xfer(x);
	}
	AIXfer::enumIn(x, m_goalType, AIGOAL_NONE, AIGOAL_EXPLICIT_WITH_PATH, "ai mover: the goal type");
	if (x.isLoading())
	{
		AIXfer::inRange(m_goalType, AIGOAL_NONE, AIGOAL_EXPLICIT_WITH_PATH, "ai mover: the goal type");
	}
	AIXfer::coord(x, m_goal);
	x.xferReal(&m_goalAngle);
	x.xferReal(&m_desiredSpeed);
	x.xferReal(&m_pathExtra);
	x.xferUnsignedInt(&m_pathTimestamp);
	x.xferUnsignedInt(&m_queueForPathFrame);
	x.xferInt(&m_blockedFrames);
	x.xferReal(&m_curMaxBlockedSpeed);
	x.xferReal(&m_bumpSpeedLimit);
	x.xferUnsignedInt(&m_ignoreUntil);
	AIXfer::objectId(x, m_blockerId, "ai mover: the object id blockerId");
	AIXfer::objectId(x, m_ignoreObstacleId, "ai mover: the object id ignoreObstacleId");
	AIXfer::coord(x, m_requestedDest);
	AIXfer::coord(x, m_finalPosition);
	x.xferBool(&m_doFinalPosition);
	x.xferBool(&m_waitingForPath);
	x.xferBool(&m_attackRequest);
	x.xferBool(&m_meleeApproachRequest);
	x.xferBool(&m_safeRequest);
	AIXfer::objectId(x, m_repulsors[0], "ai mover: the object id repulsors[0]");
	AIXfer::objectId(x, m_repulsors[1], "ai mover: the object id repulsors[1]");
	AIXfer::objectId(x, m_attackVictim, "ai mover: the object id attackVictim");
	AIXfer::coord(x, m_attackPos);
	x.xferBool(&m_isFinalGoal);
	x.xferBool(&m_isMoving);
	x.xferBool(&m_isBlocked);
	x.xferBool(&m_movementComplete);
	x.xferBool(&m_retryPath);
	x.xferBool(&m_isAiDead);
	for (int i = 0; i < 4; ++i)
	{
		AIXfer::objectId(x, m_colliderIds[i], "ai mover: the object id colliderIds[i]");
		x.xferUnsignedInt(&m_colliderFrames[i]);
	}
	x.xferInt(&m_colliderCount);
	if (x.isLoading())
	{
		AIXfer::inRange(m_colliderCount, 0, 4, "ai mover: the collider count");
	}
	AIXfer::reportStrings(x, m_stops);
	if (v.current >= 2)
	{
		x.xferBool(&m_onPortal); // lane WALL-2: RW AI + 0x3BB, the walk through a portal (doLocomotor's portal branch)
	}
	else if (x.isLoading())
	{
		m_onPortal = false;
	}
	if (v.current >= 3)
	{
		x.xferInt(&m_heldFrames);
		x.xferReal(&m_nearest);
	}
	if (x.isLoading() && (v.current < 3 || !enhanced))
	{
		// Loading into a live mover must give the same state as a fresh one.
		m_heldFrames = 0;
		m_nearest = -1.0f;
	}
}

void AIMoveToState::xfer(Xfer &x, int *budget)
{
	XferVersion v{ 1, 1 };
	x.xferVersion(v);
	AIXfer::coord(x, m_goal);
	AIXfer::coord(x, m_pathGoal);
	x.xferReal(&m_finalAngle);
	x.xferBool(&m_haveFinalAngle);
	x.xferUnsignedInt(&m_pathTimestamp);
	x.xferBool(&m_adjustsDestination);
	x.xferBool(&m_waitingForPath);
	x.xferBool(&m_tryOneMoreRepath);
	x.xferBool(&m_turningToFinalAngle);
	x.xferInt(&m_pathRequests);
	x.xferBool(&m_attack);
	x.xferBool(&m_meleeApproach);
	x.xferBool(&m_meleeBypass);
	x.xferBool(&m_external);
	AIXfer::objectId(x, m_attackVictim, "ai mover: the object id attackVictim");
	bool hasBudget = m_pathBudget != nullptr;
	x.xferBool(&hasBudget);
	if (x.isLoading())
	{
		if (hasBudget && !budget)
		{
			throw XferException("ai move: a path budget saved for a state that has none");
		}
		m_pathBudget = hasBudget ? budget : nullptr;
	}
	else if (hasBudget && m_pathBudget != budget)
	{
		throw XferException("ai move: the path budget is not its state's");
	}
}

void xferMove(Xfer &x, AIMover &ai, std::unique_ptr<AIMoveToState> &move, int *budget)
{
	bool has = move != nullptr;
	x.xferBool(&has);
	if (!x.isLoading())
	{
		if (move)
		{
			move->xfer(x, budget);
		}
		return;
	}
	// made and loaded complete, then attached
	std::unique_ptr<AIMoveToState> loaded;
	if (has)
	{
		loaded = std::make_unique<AIMoveToState>(ai, Coord3D{ 0.0f, 0.0f, 0.0f }, true);
		loaded->xfer(x, budget);
	}
	move = std::move(loaded);
}

// Locomotor::xfer RW: the instance is part of LocomotorSet::DoXfer RW 0x5E7F12 ((1, 2)) in retail; OpenBFME layout (S-4220): crc's fields in its order
void Locomotor::xfer(Xfer &x)
{
	// 2: lane SHIP-1's attack height state (+ 0x9C), written only while calcPreferredHeight (RW 0x5E5D9A) holds one (SAVES.md BFME2CAMP1: every other
	// locomotor keeps version 1's bytes)
	XferVersion v{ 1, (std::uint8_t)(x.isLoading() || m_attackHeightState != 0 ? 2 : 1) };
	x.xferVersion(v);
	std::string name = m_template->m_name;
	x.xferAsciiString(&name);
	if (name != m_template->m_name)
	{
		throw XferException("locomotor: the snapshot's locomotor '" + name + "' where the set has '" + m_template->m_name + "'");
	}
	x.xferReal(&m_lookAheadMult);
	x.xferReal(&m_maxSpeedCap);
	x.xferReal(&m_temporarySpeedCap);
	x.xferReal(&m_accelerationCap);
	x.xferReal(&m_brakingCap);
	x.xferReal(&m_turnRateCap);
	x.xferReal(&m_closeEnoughDist);
	x.xferReal(&m_speed);
	x.xferUnsignedInt(&m_flags);
	x.xferReal(&m_desiredSpeedCap);
	x.xferUnsignedInt(&m_desiredSpeedCapUntilFrame);
	for (int r = 0; r < 3; ++r)
	{
		for (int c = 0; c < 4; ++c)
		{
			x.xferReal(&m_matrix.m[r][c]);
		}
	}
	x.xferBool(&m_byte98);
	x.xferBool(&m_nearPathEnd);
	x.xferBool(&m_byte9a);
	x.xferInt(&m_turnDirection);
	if (x.isLoading())
	{
		AIXfer::inRange(m_turnDirection, -1, 1, "locomotor: the turn direction");
		if (m_flags & ~(unsigned)(LOCOMOTOR_FLAG_BRAKING | LOCOMOTOR_FLAG_ALLOW_INVALID_POSITION | LOCOMOTOR_FLAG_BIT2 | LOCOMOTOR_FLAG_NO_BRAKE | LOCOMOTOR_FLAG_OVER_WATER | LOCOMOTOR_FLAG_BACKING_UP | LOCOMOTOR_FLAG_CLOSE_ENOUGH_DIST_3D))
		{
			throw XferException("locomotor: the flags " + std::to_string(m_flags) + " hold bits no mover sets");
		}
		// bit 10 is the template's CloseEnoughDist3D, written only by the constructor (RW 0x5E3E6A, lane LOCODIST-1): a load takes it from the template
		// (snapshots written before the bit was ported lack it)
		m_flags = (m_flags & ~(unsigned)LOCOMOTOR_FLAG_CLOSE_ENOUGH_DIST_3D) | (m_template->m_closeEnoughDist3D ? (unsigned)LOCOMOTOR_FLAG_CLOSE_ENOUGH_DIST_3D : 0u);
	}
	AIXfer::coord(x, m_preferredPoint);
	AIXfer::coord(x, m_maintainPosition);
	// version 2, in the crc's order: the attack height state (+ 0x9C: 0 none, 1 descending to attack, 2 climbing back). The crc hashes it for the
	// SURFACE_RELATIVE_HEIGHT and ABSOLUTE_HEIGHT locomotors, so one saved during an attack run loaded with another state hash (the crc / xfer audit).
	// A version 1 snapshot was written before it was saved, or holds none: its locomotors load with the constructor's 0 (RW 0x5E3DBD)
	if (v.current >= 2)
	{
		x.xferInt(&m_attackHeightState);
		if (x.isLoading())
		{
			AIXfer::inRange(m_attackHeightState, 0, 2, "locomotor: the attack height state");
		}
	}
	else if (x.isLoading())
	{
		m_attackHeightState = 0;
	}
	// lane FLY-1's flight fields (review r3: a bird saved mid-flight needs them): + 0x48 the preferred height, + 0x24 the lift cap, + 0xA0 / + 0xA4 the
	// hover's lift and yaw
	x.xferReal(&m_preferredHeight);
	x.xferReal(&m_liftCap);
	x.xferReal(&m_hoverLift);
	x.xferReal(&m_hoverYaw);
	AIXfer::reportStrings(x, m_unverified);
}
