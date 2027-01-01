// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
//
// The AI update module family's state in the obfme:AIWorld block (lane SAVE-4c, docs/SAVES.md section 8). OpenBFME native layout (stop S-4220). Retail:
// AIUpdateInterface::xfer RW 0x667416 (window (1, 6), tier B) saves the module inside Object::xfer's module list (RW 0x697F28) after UpdateModule::xfer, with
// the locomotor set (LocomotorSet::xferSelfAndCurLocoPtr RW 0x5E68A4), the turret (TurretAI::xfer RW 0x8DC2C3) and the state machine
// (AIStateMachine::xfer RW 0x755174); HordeAIUpdate / DozerAIUpdate RW 0x88C966 ((1, 2)) add their own after it (docs/SAVES-RETAIL.md section 6). This
// port's module is built differently (PATH-1's AIMover holds the path and movement fields, the locomotor set is the template's slot), so its fields are
// saved in crc's order with the parts' own versions. The update module's own state (its next call frame and phase) is the scheduler's (obfme:UpdateScheduler,
// SAVE-4b); the module itself is made with its object (obfme:Objects, SAVE-4b): this block fills it.
// Not saved: the module data's settings (the combat settings, the turret data, the movement info: from the template), the audio loop flag
// (m_moveLoopPosted: the audio side's bookkeeping, which no logic reads), the destructor flag. The pending position's frame stamp IS saved (review r2: the
// crush logic reads it through pendingPositionOfFrame).

#include "GameLogic/Module/AIUpdate.h"

#include "Common/Xfer.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/AI/AIXfer.h"
#include "Common/PlayerList.h"
#include "Common/Team.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/AI/TurretAI.h"
#include "GameLogic/Module/DozerAIUpdate.h"
#include "GameLogic/Module/GiantBirdAIUpdate.h"
#include "GameLogic/Module/HordeAIUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ScriptEngine/ScriptEngine.h"

#include <limits>

// lane SAVE-4e: the AI update family in Object::xfer's module loop (obfme:Objects): each class its own version (SAVES.md section 8), then the base's; the
// update module's next call frame. The AI state is xferAIState's (obfme:AIWorld, after obfme:Objects in the list)
void AIUpdateInterface::xfer(Xfer &x)
{
	XferVersion v{ 1, 1 };
	x.xferVersion(v);
	xferUpdateModule(x);
}

void HordeAIUpdate::xfer(Xfer &x)
{
	XferVersion v{ 1, 1 };
	x.xferVersion(v);
	AIUpdateInterface::xfer(x);
}

void DozerAIUpdate::xfer(Xfer &x)
{
	XferVersion v{ 1, 1 };
	x.xferVersion(v);
	AIUpdateInterface::xfer(x);
}

void GiantBirdAIUpdate::xfer(Xfer &x)
{
	XferVersion v{ 1, 1 };
	x.xferVersion(v);
	AIUpdateInterface::xfer(x);
}

void AIUpdateInterface::xferAIState(Xfer &x)
{
	AIXfer::IssuedIdScope ids(getObject()->logic().getNextObjectID()); // the object ids the module names: ids the game has issued
	AIXfer::transaction(x, [this](Xfer &t) { xferAIStateBody(t); });
}

void AIUpdateInterface::xferAIStateBody(Xfer &x)
{
	// version 2 (lane TARGET-1 + lane ATTACKPATH-1 + lane FLANK-1, merged in q23 before any shipped): the mood scan's random-offset flag (AI + 0x3BC) and
	// ordered melee target (AI + 0x1A4); lane BACKLOG-8's formation slot and march fields (hashed but not saved before, found by save2 retail T1), last
	// version 3 (lane BFME2CAMP1): the area to guard (AI + 0x6C, its trigger index) and a script's / the team's attack priority set (AI + 0x70, by name),
	// written only by an AI that has either, so every other snapshot is version 2's
	// version 4 (lane BFME2CAMP1, M4): the team to guard (AI + 0x68), written only by an AI that has one
	// version 5 (lane MODCOMPAT-MOD1): the machine kept while a temporary machine runs (RW AI + 0x34, beginTemporaryStateMachine), last, written only
	// by an AI that keeps one
	// version 6 (lane APPROACHGIVEUP-1): the auto-acquired victim flag (RW AI + 0x3C7, saved by RW 0x667416), last, written only by an AI that has it set
	// version 7 (lane ATTACKMOVE-2): the attack-move's retry count and retry sleep frame; retired (written 0), AIAttackMoveToState saves its own
	// version 8 (reserved for LOCAL-187, PR #522): m_engagedExpireFrame (RW AI + 0x234, uint32_t)
	// version 9 (reserved for AIRampageState, PR #501): the script lock (AI + 0x3C6, bool)
	// version 10 (TEAM_GUARD_OBJECT): the guarded object (AI + 0x64, privateGuardObject), after the v8 and v9 slots, last, written only by an AI that
	// has one
	// version 11 (TEAM_REACHED_WAYPOINTS_END): the completed waypoint (RW AI + 0x13C, saved by RW 0x66767D .. 0x6676BB as the waypoint's id, 0x7FFFFFFF
	// for none), after the v8 .. v10 slots, last, written only by an AI that has one (set until its next AI update)
	// version 12: the allowed to chase flag (RW AI + 0x3C1, saved by RW 0x667A2E), last, written only by an AI that has it set (an assault transport's member)
	XferVersion v{ 1, (std::uint8_t)(x.isLoading() || m_allowedToChase ? 12 : m_completedWaypoint >= 0 ? 11 : m_guardObject != INVALID_ID ? 10 : m_victimAutoAcquired ? 6 : (m_temporaryKeptMachine ? 5 : (m_guardTeam != 0 ? 4 : (m_areaToGuard != -1 || m_attackInfoOverride ? 3 : 2)))) };
	x.xferVersion(v);
	const bool loading = x.isLoading();
	for (std::uint32_t &w : m_luaConditionSnapshot)
	{
		x.xferUnsignedInt(&w);
	}
	AIXfer::enumIn(x, m_lastCommandSource, CMD_FROM_PLAYER, CMD_FROM_AI, "ai: the last command's source");
	if (loading)
	{
		AIXfer::inRange(m_lastCommandSource, CMD_FROM_PLAYER, CMD_FROM_AI, "ai: the last command's source");
	}
	AIXfer::objectId(x, m_currentVictim, "ai: the object id currentVictim");
	AIXfer::objectId(x, m_orderedVictim, "ai: the object id orderedVictim"); // an older save has the battalion an attack order named here: no squad holds it, so it is never picked
	AIXfer::objectId(x, m_moveAwayRequesters[0], "ai: the object id moveAwayRequesters[0]");
	AIXfer::objectId(x, m_moveAwayRequesters[1], "ai: the object id moveAwayRequesters[1]");
	x.xferBool(&m_canPathThroughUnits);
	x.xferBool(&m_olderAttackMove); // the attack-move is a state of the machine now (AIAttackMoveToState): set only between the load of an older save and the next update
	x.xferInt(&m_attitude);
	if (loading)
	{
		AIXfer::inRange(m_attitude, -3, 2, "ai: the attitude"); // RW AI + 0x218: -3 .. 2 (setAttitude)
	}
	x.xferBool(&m_preventPlayerCommands);
	x.xferBool(&m_fastCower);
	AIXfer::uns(x, m_minCowerTime);
	AIXfer::uns(x, m_maxCowerTime);
	AIXfer::coord(x, m_olderAttackMoveGoal);
	if (!m_olderAttackMove)
	{
		m_olderAttackMoveGoal = Coord3D{ 0.0f, 0.0f, 0.0f };
	}
	AIXfer::uns(x, m_nextMoodCheck);
	if (v.current >= 2)
	{
		x.xferBool(&m_randomlyOffsetMoodCheck);
		AIXfer::objectId(x, m_orderedMeleeTarget, "ai: the object id orderedMeleeTarget");
	}
	else if (loading)
	{
		m_randomlyOffsetMoodCheck = false; // a version 1 snapshot predates the fields: the constructor's values
		m_orderedMeleeTarget = INVALID_ID;
	}
	x.xferBool(&m_isInUpdate);
	x.xferInt(&m_guardMode); // lane PLAY-4's guard (RW AI + 0x4C / + 0x54 / + 0x58 / + 0x1A0)
	x.xferInt(&m_guardTargetType);
	AIXfer::coord(x, m_guardLocation);
	x.xferReal(&m_guardAngle);
	if (loading)
	{
		AIXfer::inRange(m_guardMode, 0, 2, "ai: the guard mode");          // GuardMode
		AIXfer::inRange(m_guardTargetType, 0, 3, "ai: the guard target type"); // GuardTargetType
	}
	if (v.current >= 3)
	{
		x.xferInt(&m_areaToGuard);
		if (loading)
		{
			const std::int32_t count = (std::int32_t)getObject()->logic().scriptEngine().triggerAreaCount();
			AIXfer::inRange(m_areaToGuard, -1, count - 1, "ai: the area to guard");
		}
		x.xferBool(&m_attackInfoOverride);
		x.xferAsciiString(&m_attackInfoName);
		if (loading && !m_attackInfoOverride && !m_attackInfoName.empty())
		{
			throw XferException("ai: an attack priority set name without the override");
		}
	}
	else if (loading)
	{
		m_areaToGuard = -1; // a version 2 snapshot predates the fields
		m_attackInfoOverride = false;
		m_attackInfoName.clear();
	}
	if (v.current >= 4)
	{
		x.xferUnsignedInt(&m_guardTeam);
		// a team id the game issued (the teams load before the objects); the team itself may be gone, as retail's id stays after it
		if (loading && m_guardTeam >= getObject()->logic().players().teams().nextTeamID())
		{
			throw XferException("ai: the team to guard " + std::to_string(m_guardTeam) + " is not a team id the game has issued");
		}
	}
	else if (loading)
	{
		m_guardTeam = 0; // a version 2 or 3 snapshot predates it
	}
	if (loading)
	{
		m_attackInfoGeneration = 0xFFFFFFFFu; // looked up again (the table may be the snapshot's)
	}
	x.xferBool(&m_pendingValid);
	AIXfer::coord(x, m_pendingPosition);
	// the frame stamp of the pending position: the crush test reads it through pendingPositionOfFrame (review r2: not client-only), so it is state
	x.xferUnsignedInt(&m_pendingFrame);
	// the turret: made by the constructor from the module data (RW 0x66ECFE); the snapshot's must be there
	bool turret = m_turret != nullptr;
	x.xferBool(&turret);
	if (turret != (m_turret != nullptr))
	{
		throw XferException(std::string("ai: the snapshot's AI ") + (turret ? "has" : "has no") + " turret, this one " + (m_turret ? "has one" : "has none"));
	}
	if (m_turret)
	{
		m_turret->xfer(x);
	}
	m_mover->xfer(x);
	PathfindLayerEnum layer = m_adapter->getLayer();
	AIXfer::enumIn(x, layer, LAYER_INVALID, LAYER_LAST, "ai: the pathfinder layer");
	if (loading)
	{
		AIXfer::inRange(layer, LAYER_INVALID, LAYER_LAST, "ai: the pathfinder layer");
	}
	m_adapter->setLayer(layer);
	// the locomotor set (chooseLocomotorSet's instances made again from the template's slot, without the choice of the current one: it is saved)
	std::int32_t set = loading ? 0 : m_curLocomotorSet;
	x.xferInt(&set);
	std::uint32_t count = (std::uint32_t)m_locomotors.size();
	x.xferCount(&count, 2, sizeof(Locomotor)); // a locomotor is at least its version and an empty name
	std::int32_t current = -1;
	for (size_t i = 0; i < m_locomotors.size(); ++i)
	{
		current = m_locomotors[i].get() == m_curLocomotor ? (std::int32_t)i : current;
	}
	x.xferInt(&current);
	if (loading)
	{
		// the set's instances made complete (from the template's slot) and loaded before they replace the current ones
		std::vector<std::unique_ptr<Locomotor>> made;
		if (set != -1)
		{
			const LocomotorSetTemplate::Slot *slot = m_info->locomotorSets.find(set);
			if (!slot)
			{
				throw XferException("ai: the snapshot's locomotor set " + std::to_string(set) + " is not in the template");
			}
			for (const LocomotorTemplate *lt : slot->locomotors)
			{
				if (lt)
				{
					made.push_back(std::make_unique<Locomotor>(lt));
				}
			}
		}
		if (made.size() != count || current < -1 || current >= (std::int32_t)count)
		{
			throw XferException("ai: the snapshot's locomotor set " + std::to_string(set) + " has " + std::to_string(count) + " locomotors (current " +
				std::to_string(current) + "), the template's " + std::to_string(made.size()));
		}
		for (std::unique_ptr<Locomotor> &l : made)
		{
			l->xfer(x);
		}
		m_locomotors = std::move(made);
		m_curLocomotorSet = set;
		m_curLocomotor = current < 0 ? nullptr : m_locomotors[(size_t)current].get();
	}
	else
	{
		for (std::unique_ptr<Locomotor> &l : m_locomotors)
		{
			l->xfer(x);
		}
	}
	x.xferReal(&m_locomotorSetSpeed);
	x.xferBool(&m_upgradedLocomotors);
	// the state machine (made at onObjectCreated, B1 AIUpdate.cpp:2006; a load into a module without one makes it, without entering the default state)
	bool machine = m_machine != nullptr;
	x.xferBool(&machine);
	x.xferBool(&m_stateMachineMade);
	if (loading)
	{
		AIStateMachine::LoadGuard guard;
		if (machine && !m_machine)
		{
			m_machine = makeStateMachine();
		}
		else if (!machine)
		{
			m_machine.reset();
		}
	}
	if (m_machine)
	{
		AIStateMachine::LoadGuard guard; // states the load replaces (an attack's sub machine, a move) go without their exits
		m_machine->xfer(x);
	}
	// the machine kept across a temporary defection (RW AI + 0x38, lane BACKLOG4: beginDefectedStateMachine; hashed): saved whole like the live one, made
	// and loaded complete before it replaces the kept one (review r7: the merge of the archive 593e83cd added it)
	bool defected = m_defectedMachine != nullptr;
	x.xferBool(&defected);
	if (loading)
	{
		AIStateMachine::LoadGuard guard;
		std::unique_ptr<AIStateMachine> kept;
		if (defected)
		{
			kept = makeStateMachine();
			kept->xfer(x);
		}
		m_defectedMachine = std::move(kept); // the replaced one drops its states without their exits (the guard)
	}
	else if (m_defectedMachine)
	{
		m_defectedMachine->xfer(x);
	}
	// the report's bookkeeping
	AIXfer::map(x, m_unportedCommands, 5, [&](std::string &k, unsigned &n) {
		AIXfer::reportString(x, k);
		AIXfer::uns(x, n);
	});
	AIXfer::reportStrings(x, m_locomotorNotes);
	AIXfer::u64(x, m_memberUpdates);
	// lane BACKLOG-8's formation id and offset (RW Object + 0x42C / + 0x430 / + 0x434) and the march's angle and path index (AI + 0x1A0 / + 0x194)
	if (v.current >= 2)
	{
		x.xferInt(&m_formationId);
		x.xferReal(&m_formationOffset.x);
		x.xferReal(&m_formationOffset.y);
		x.xferReal(&m_teamPathAngle);
		x.xferInt(&m_currentGoalPathIndex);
		if (loading)
		{
			AIXfer::inRange(m_formationId, 0, std::numeric_limits<int>::max(), "ai: the formation id m_formationId");       // 0: none (AIGroup::createFormation's ids start at 1)
			AIXfer::inRange(m_currentGoalPathIndex, -1, std::numeric_limits<int>::max(), "ai: the march's path index"); // -1: none
		}
	}
	else if (loading)
	{
		m_formationId = 0;
		m_formationOffset = Coord2D{ 0.0f, 0.0f };
		m_teamPathAngle = 0.0f;
		m_currentGoalPathIndex = -1;
	}
	// lane MODCOMPAT-MOD1: the machine kept while a temporary machine runs (RW AI + 0x34; hashed), saved whole like the defected one above
	bool temporary = m_temporaryKeptMachine != nullptr;
	if (v.current >= 5)
	{
		x.xferBool(&temporary);
	}
	else if (loading)
	{
		temporary = false; // a version 2 .. 4 snapshot predates the slot: nothing kept
	}
	if (loading)
	{
		AIStateMachine::LoadGuard guard;
		std::unique_ptr<AIStateMachine> kept;
		if (temporary)
		{
			kept = makeStateMachine();
			kept->xfer(x);
		}
		m_temporaryKeptMachine = std::move(kept); // the replaced one drops its states without their exits (the guard)
	}
	else if (m_temporaryKeptMachine)
	{
		m_temporaryKeptMachine->xfer(x);
	}
	if (v.current >= 6)
	{
		x.xferBool(&m_victimAutoAcquired);
	}
	else if (loading)
	{
		m_victimAutoAcquired = false; // a version 2 .. 5 snapshot predates the flag (or was written with it clear)
	}
	if (v.current >= 7)
	{
		std::int32_t retiredRetries = 0;
		std::uint32_t retiredSleepUntil = 0u;
		x.xferInt(&retiredRetries);
		x.xferUnsignedInt(&retiredSleepUntil);
	}
	if (v.current >= 8)
	{
		std::uint32_t engagedExpireFrame = 0u; // v8 slot reserved for LOCAL-187 (RW AI + 0x234)
		x.xferUnsignedInt(&engagedExpireFrame);
	}
	if (v.current >= 9)
	{
		bool scriptLock = false; // v9 slot reserved for AIRampageState (AI + 0x3C6)
		x.xferBool(&scriptLock);
	}
	if (v.current >= 10)
	{
		AIXfer::objectId(x, m_guardObject, "ai: the object to guard"); // an id the game issued; the object itself may be gone, as retail's id stays
	}
	else if (loading)
	{
		m_guardObject = INVALID_ID; // a version 2 .. 9 snapshot predates it (or was written without one)
	}
	if (v.current >= 11)
	{
		x.xferInt(&m_completedWaypoint);
		if (loading)
		{
			AIXfer::inRange(m_completedWaypoint, -1, std::numeric_limits<int>::max(), "ai: the completed waypoint"); // -1: none
		}
	}
	else if (loading)
	{
		m_completedWaypoint = -1; // a version 2 .. 10 snapshot predates the field (or was written with none)
	}
	if (v.current >= 12)
	{
		x.xferBool(&m_allowedToChase);
	}
	else if (loading)
	{
		m_allowedToChase = false; // a version 2 .. 11 snapshot predates the field (or was written without it)
	}
}

void HordeAIUpdate::xferAIStateBody(Xfer &x)
{
	AIUpdateInterface::xferAIStateBody(x);
	// version 2: the stored rally point (BFME2 1.06 buildings, StructureEditionRules.h), last, written only by a horde that has one
	XferVersion v{ 1, (std::uint8_t)(x.isLoading() || m_hasStoredRally ? 2 : 1) };
	x.xferVersion(v);
	AIXfer::objectId(x, m_engagedTarget, "horde ai: the object id engagedTarget");
	AIXfer::objectId(x, m_cacheTarget, "horde ai: the object id cacheTarget");
	AIXfer::uns(x, m_cacheExpiry);
	x.xferVectorSize(m_records, 59);
	for (MemberRecord &r : m_records)
	{
		AIXfer::objectId(x, r.id, "horde ai: the object id r.id");
		AIXfer::coord(x, r.dest);
		x.xferBool(&r.hasDest);
		x.xferInt(&r.historyCount);
		for (int i = 0; i < 4; ++i)
		{
			x.xferInt(&r.history[i][0]);
			x.xferInt(&r.history[i][1]);
		}
		AIXfer::uns(x, r.timer);
		x.xferBool(&r.idle);
		x.xferBool(&r.dirty);
		if (x.isLoading())
		{
			AIXfer::inRange(r.historyCount, 0, 4, "horde ai: a member record's history count");
		}
	}
	AIXfer::u64(x, m_stats.orders);
	AIXfer::u64(x, m_stats.steps);
	AIXfer::u64(x, m_stats.idleCycles);
	AIXfer::u64(x, m_contactRefreshes);
	x.xferBool(&m_newTarget);
	AIXfer::u64(x, m_swarmTicks);
	if (v.current >= 2)
	{
		x.xferBool(&m_hasStoredRally);
		x.xferBool(&m_rallyAfterWalk);
		AIXfer::coord(x, m_storedRally);
	}
	else if (x.isLoading())
	{
		m_hasStoredRally = false;
	}
}

void DozerAIUpdate::xferAIStateBody(Xfer &x)
{
	AIUpdateInterface::xferAIStateBody(x);
	XferVersion v{ 1, 3 }; // lane LUMBER1: version 2 ends with the supply half (WorkerAIUpdate; nothing for a dozer); lane BFME2CAMP1: version 3 the rebuild flag
	x.xferVersion(v);
	for (int t = 0; t < DOZER_NUM_TASKS; ++t)
	{
		AIXfer::objectId(x, m_task[t].target, "dozer ai: the object id task[t].target");
		x.xferUnsignedInt(&m_task[t].orderFrame);
		for (DockPoint &d : m_dockPoint[t])
		{
			x.xferBool(&d.valid);
			AIXfer::coord(x, d.location);
		}
	}
	x.xferInt(&m_currentTask);
	x.xferInt(&m_buildSubTask);
	AIXfer::objectId(x, m_unplacedStructure, "dozer ai: the object id unplacedStructure");
	if (v.current >= 3)
	{
		x.xferBool(&m_isRebuild); // + 0x4D0
	}
	else
	{
		m_isRebuild = false;
	}
	x.xferInt(&m_primaryState);
	if (x.isLoading())
	{
		AIXfer::inRange(m_currentTask, DOZER_TASK_INVALID, DOZER_NUM_TASKS - 1, "dozer ai: the current task");
		AIXfer::inRange(m_buildSubTask, DOZER_SELECT_BUILD_DOCK_LOCATION, DOZER_DO_BUILD_AT_DOCK, "dozer ai: the build sub task");
		AIXfer::inRange(m_primaryState, -1, PRIMARY_FORTIFY, "dozer ai: the primary state"); // -1 until the machine is made (RW 0x88C1C1)
	}
	x.xferUnsignedInt(&m_idleTimestamp);
	x.xferInt(&m_idlePlayer);
	x.xferBool(&m_markedIdle);
	x.xferInt(&m_transitionDepth);
	if (x.isLoading()) // lane SAVE-4e (closed sets): the idle list's player (-1: none); the transition guard is 0 between frames (it counts nested calls, < 20)
	{
		AIXfer::inRange(m_idlePlayer, -1, getObject()->logic().players().getPlayerCount() - 1, "dozer ai: the idle list's player");
		AIXfer::inRange(m_transitionDepth, 0, 0, "dozer ai: the transition depth between frames");
	}
	for (ActionMachine &a : m_action)
	{
		x.xferInt(&a.state);
		AIXfer::objectId(x, a.goalObject, "dozer ai: the object id a.goalObject");
		AIXfer::coord(x, a.goalPosition);
		x.xferUnsignedInt(&a.doActionEnterFrame);
		if (x.isLoading())
		{
			AIXfer::inRange(a.state, ACTION_NONE, ACTION_DO_ACTION, "dozer ai: an action machine's state");
		}
	}
	x.xferUnsignedInt(&m_taskWorkFrames);
	x.xferBool(&m_working);
	AIXfer::objectId(x, m_buildingSoundHolder, "dozer ai: the object id buildingSoundHolder");
	if (v.current >= 2)
	{
		xferSupplyBody(x);
	}
}
