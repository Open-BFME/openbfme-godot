// OpenBFME. GPL-3.0.
// See GameLogic/AI/AICommands.h.

#include "GameLogic/AI/AICommands.h"
#include "GameLogic/AI/BattleLine.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/RetailObjectWorld.h"
#include "GameLogic/SimMath.h"

#include "Common/PlayerList.h"
#include "Common/Player.h"
#include "GameLogic/AI/AIGroup.h"
#include "GameLogic/AI/AIGuard.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Combat/CombatEditionRules.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/Object/Object.h"

#include <algorithm>
#include <cmath>

namespace
{
const char *const kLane = "MOVE-1";

const GameMessageArgument *arg(const GameMessage &m, size_t i, GameMessageArgumentDataType type)
{
	const GameMessageArgument *a = m.getArgument(i);
	return a && a->type == type ? a : nullptr;
}

bool finiteLocation(const Coord3D &p)
{
	return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}
}

void AICommands::registerHandlers(GameLogicDispatch &d)
{
	for (int t : { (int)MSG_DO_MOVETO, (int)MSG_DO_FORCEMOVETO, (int)MSG_DO_ATTACKMOVETO, (int)MSG_ADD_WAYPOINT })
	{
		d.registerHandler(t, kLane, [this](GameLogic &l, const GameMessage &m) { return move(l, m); });
	}
	for (int t : { (int)MSG_DO_ATTACK_OBJECT, (int)MSG_DO_FORCE_ATTACK_OBJECT })
	{
		d.registerHandler(t, "COMBAT-1", [this](GameLogic &l, const GameMessage &m) { return attackObject(l, m); });
	}
	d.registerHandler(MSG_DO_FORCE_ATTACK_GROUND, "PLAY-2", [this](GameLogic &l, const GameMessage &m) { return forceAttackGround(l, m); });
	d.registerHandler(MSG_DO_STOP, kLane, [this](GameLogic &l, const GameMessage &m) { return stop(l, m); });
	d.registerHandler(MSG_DO_SCATTER, kLane, [this](GameLogic &logic, const GameMessage &m) {
		// RW 0x77B42B / BFME2 0x7799C3: scatter the player's current group, with no target arguments.
		if (!validPlayer(logic, m) || m.getArgumentCount() != 0)
		{
			++m_stats.rejected;
			return false;
		}
		AIGroup group(logic, selection(logic, m.getPlayerIndex()));
		group.groupScatter(CMD_FROM_PLAYER);
		return true;
	});
	d.registerHandler(MSG_DO_GUARD_POSITION, "PLAY-4", [this](GameLogic &l, const GameMessage &m) { return guardPosition(l, m); });
	d.registerHandler(MSG_DO_GUARD_OBJECT, "PLAY-4", [this](GameLogic &l, const GameMessage &m) { return guardObject(l, m); });
	d.registerHandler(MSG_DO_ROTATE_FIRINGARC, kLane, [this](GameLogic &logic, const GameMessage &m) {
		const auto *target=arg(m,0,ARGUMENTDATATYPE_LOCATION);
		// PR #88 review fix 5: a non-finite target from a malformed peer message is rejected (a NaN facing breaks the locomotor goal)
		if(!target || !validPlayer(logic,m) || !finiteLocation(target->location)) {++m_stats.rejected;return false;}
		for(auto id:selection(logic,m.getPlayerIndex()))if(auto *object=logic.findObjectByID(id)) {
			const float dx=SimMath::subf32(target->location.x,object->getPosition()->x),dy=SimMath::subf32(target->location.y,object->getPosition()->y);
			if(SimMath::addf32(SimMath::mulf32(dx,dx),SimMath::mulf32(dy,dy))<1)continue;
			if(auto *ai=object->getAIUpdateInterface())ai->setLocomotorGoalOrientation(SimMath::fstpDword(SimMath::atan2d(dy,dx)));
		}
		return true;
	});
	d.registerHandler(MSG_DO_MOVETO_FORMATION, kLane, [this](GameLogic &l, const GameMessage &m) { return formationMove(l, m); });
	d.registerHandler(MSG_DO_MOVE_AND_ORIENTATE_OBJECTTO, kLane, [this](GameLogic &l, const GameMessage &m) { return moveAndOrientate(l, m); });
}

// RW 0x6AAB85 / 0x76ED16: the player's selection as a group, the objects the player does not control removed (and the ones that are gone)
std::vector<ObjectID> AICommands::selection(GameLogic &logic, int playerIndex)
{
	std::vector<ObjectID> out;
	Player *player = logic.players().getNthPlayer(playerIndex);
	if (!player)
	{
		return out;
	}
	for (ObjectID id : player->selection())
	{
		const Object *o = logic.findObjectByID(id);
		if (o && !o->isDestroyed() && o->getControllingPlayer() == player)
		{
			out.push_back(id);
		}
	}
	return out;
}

bool AICommands::validPlayer(GameLogic &logic, const GameMessage &m)
{
	return logic.players().getNthPlayer(m.getPlayerIndex()) != nullptr;
}

bool AICommands::move(GameLogic &logic, const GameMessage &m)
{
	const GameMessageArgument *dest = arg(m, 0, ARGUMENTDATATYPE_LOCATION);
	if (!dest || !validPlayer(logic, m))
	{
		++m_stats.rejected;
		return false;
	}
	AIGroup group(logic, selection(logic, m.getPlayerIndex()));
	const int type = m.getType();
	if (type == MSG_ADD_WAYPOINT)
	{
		++m_stats.waypoints;
		group.groupMoveToPosition(dest->location, true, CMD_FROM_PLAYER);
	}
	else
	{
		(type == MSG_DO_FORCEMOVETO ? m_stats.forceMoves : type == MSG_DO_ATTACKMOVETO ? m_stats.attackMoves : m_stats.moves) += 1;
		if (type != MSG_DO_FORCEMOVETO && logic.aiWorld() && logic.aiWorld()->config().pathfind.planningModeEnabled)
		{
			// lane MOVE-3: RW 0x77BAAA (MSG_DO_MOVETO) and RW 0x77AA7A (MSG_DO_ATTACKMOVETO) hand the group to the group manager's move order (RW 0x75748C) while
			// GameData + 0x11CA (PlanningModeEnabled) is set, which retail always is; MSG_DO_FORCEMOVETO (RW 0x77AAF8) takes the generic group command (RW 0x774897)
			group.planningMoveToPosition(dest->location, type == MSG_DO_ATTACKMOVETO, CMD_FROM_PLAYER);
			if (type == MSG_DO_ATTACKMOVETO)
			{
				if (CombatEditionRules::ordersMatchAndFreeGroupSpeeds(logic.edition()))
				{
					group.cohereMoveSpeed(false); // RW 0x77AAEB .. 0x77AAEE, after either move order; BFME2 1.06 has no such step (BFME2 0x778584)
				}
			}
			else
			{
				group.clearTemporarySpeedCaps(); // MSG_DO_MOVETO: RW 0x77BB14 -> 0x77B00A -> 0x77A342 -> RW 0x76FD04
			}
			return true;
		}
		if (type == MSG_DO_ATTACKMOVETO)
		{
			// lane PORT-13: RW 0x77AAE6 -> AIGroup::groupAttackMoveToPosition (RW 0x774E2F) when PlanningModeEnabled (+ 0x11CA) is false
			group.groupAttackMoveToPosition(dest->location, 0x7FFFFFFF, CMD_FROM_PLAYER);
			if (CombatEditionRules::ordersMatchAndFreeGroupSpeeds(logic.edition()))
			{
				group.cohereMoveSpeed(false); // RW 0x77AAEE, the group's speed matching without a leader; not in BFME2 1.06 (BFME2 0x778596)
			}
		}
		else
		{
			group.groupMoveToPosition(dest->location, false, CMD_FROM_PLAYER);
			// MSG_DO_MOVETO (RW 0x77BB53 -> 0x77AB5C) and MSG_DO_FORCEMOVETO (RW 0x77AAF8) end at RW 0x77AB65 -> 0x77B00A -> 0x77A342: the
			// group's temporary speed caps go (RW 0x76FD04), so an attack-move's speed matching does not outlast the next move order
			group.clearTemporarySpeedCaps();
		}
	}
	return true;
}

// ZH AIGroup::groupAttackObject (MSG_DO_ATTACK_OBJECT RW 0x77B6B3 area): every unit of the selection that can attack the victim is ordered; a horde attacks the victim's horde
bool AICommands::attackObject(GameLogic &logic, const GameMessage &m)
{
	const GameMessageArgument *who = arg(m, 0, ARGUMENTDATATYPE_OBJECTID);
	if (!who || !validPlayer(logic, m))
	{
		++m_stats.rejected;
		return false;
	}
	const bool force = m.getType() == MSG_DO_FORCE_ATTACK_OBJECT;
	(force ? m_stats.forceAttacks : m_stats.attacks) += 1;
	Object *victim = logic.findObjectByID(who->objectID);
	if (!victim || victim->isDestroyed())
	{
		return true; // the target is already gone: nothing happens
	}
	AIGroup group(logic, selection(logic, m.getPlayerIndex()));
	if (force)
	{
		group.releaseWeaponLockForGroup(LOCKED_TEMPORARILY); // RW 0x77AF7C (lane PLAY-2)
	}
	for (Object *o : group.members())
	{
		AIUpdateInterface *ai = o->getAIUpdateInterface();
		if (!ai)
		{
			continue;
		}
		Object *target = victim;
		if (o->isKindOf((unsigned)CombatNames::kinds().horde) && victim->getContainedBy() && victim->getContainedBy()->getContain() &&
			victim->getContainedBy()->getContain()->getHordeContainInterface())
		{
			target = victim->getContainedBy(); // a horde fights the horde of the member that was clicked
		}
		const bool ok = force ? ai->aiForceAttackObject(target, CMD_FROM_PLAYER) : ai->aiAttackObject(target, CMD_FROM_PLAYER);
		m_stats.attackOrdersAccepted += ok ? 1u : 0u;
	}
	// RW 0x76FD04 through RW 0x77B00A: the force attack (RW 0x77AF8E -> 0x77A3BF, lane PLAY-2) and the plain one (RW 0x77C254 / 0x77C260 -> 0x77A3BE)
	group.clearTemporarySpeedCaps();
	return true;
}

// lane PLAY-2: MSG_DO_FORCE_ATTACK_GROUND, RW 0x77AF93 (see AICommands.h)
bool AICommands::forceAttackGround(GameLogic &logic, const GameMessage &m)
{
	const GameMessageArgument *where = arg(m, 0, ARGUMENTDATATYPE_LOCATION);
	if (!where || !validPlayer(logic, m))
	{
		++m_stats.rejected;
		return false;
	}
	++m_stats.forceAttackGrounds;
	const int kNoMaxShotsLimit = 0x7FFFFFFF; // RW 0x77AFD9 / 0x77AFFA
	AIGroup group(logic, selection(logic, m.getPlayerIndex()));
	if (!group.isIdle())
	{
		// RW 0x77AFD2 .. 0x77AFF2 (ZH: "forceAttackRequiresPrimaryWeapon"): a busy group fires its PRIMARY weapon
		group.setWeaponLockForGroup(PRIMARY_WEAPON, LOCKED_TEMPORARILY);
		group.groupAttackPosition(where->location, kNoMaxShotsLimit, CMD_FROM_PLAYER);
		group.releaseWeaponLockForGroup(LOCKED_TEMPORARILY);
	}
	else
	{
		// RW 0x77AFF4 .. 0x77B005
		group.releaseWeaponLockForGroup(LOCKED_TEMPORARILY);
		group.groupAttackPosition(where->location, kNoMaxShotsLimit, CMD_FROM_PLAYER);
	}
	group.clearTemporarySpeedCaps(); // RW 0x77B00A -> 0x77A342 -> RW 0x76FD04
	return true;
}

bool AICommands::stop(GameLogic &logic, const GameMessage &m)
{
	if (!validPlayer(logic, m))
	{
		++m_stats.rejected;
		return false;
	}
	std::vector<Object *> group; // RW 0x77ABF7: also the buildings without an AI that AIGroup's members leave out
	for (ObjectID id : selection(logic, m.getPlayerIndex()))
	{
		Object *o = logic.findObjectByID(id);
		if (!o || !AIGroup::canJoin(*o))
		{
			continue;
		}
		ObjectWeapons::releaseObjectWeaponLock(*o, LOCKED_TEMPORARILY); // RW 0x77AC14 -> 0x76FB64(1)
		group.push_back(o);
	}
	AIGroup::idleObjects(logic, group, CMD_FROM_PLAYER); // RW 0x77AC1C
	++m_stats.stops;
	return true;
}

// RW 0x0077AB6A / BFME2 0x0077860D (ZH GameLogicDispatch.cpp:834): MSG_DO_GUARD_POSITION (location, GuardMode);
// client emits via GUICommandTranslator.cpp:128. Neither guard handler clears temporary speed caps in retail
// (both jump directly to the dispatcher epilogue at RW 0x0077CFE6 / BFME2 0x0077AB42).
bool AICommands::guardPosition(GameLogic &logic, const GameMessage &m)
{
	const GameMessageArgument *where = arg(m, 0, ARGUMENTDATATYPE_LOCATION);
	const GameMessageArgument *mode = arg(m, 1, ARGUMENTDATATYPE_INTEGER);
	if (!where || !mode || !validPlayer(logic, m) || !finiteLocation(where->location) ||
		mode->integer < GUARDMODE_NORMAL || mode->integer > GUARDMODE_GUARD_FLYING_UNITS_ONLY)
	{
		++m_stats.rejected;
		return false;
	}
	AIGroup group(logic, selection(logic, m.getPlayerIndex()));
	group.groupGuardPosition(where->location, mode->integer, CMD_FROM_PLAYER);
	++m_stats.guardPositions;
	return true;
}

// RW 0x0077ABB5 / BFME2 0x00778658 (ZH GameLogicDispatch.cpp:847): MSG_DO_GUARD_OBJECT (objectID, GuardMode);
// client emits via GUICommandTranslator.cpp:109 (client pick promotes horde members; retail logic passes the
// resolved object directly to AIGroup::groupGuardObject).
bool AICommands::guardObject(GameLogic &logic, const GameMessage &m)
{
	const GameMessageArgument *who = arg(m, 0, ARGUMENTDATATYPE_OBJECTID);
	const GameMessageArgument *mode = arg(m, 1, ARGUMENTDATATYPE_INTEGER);
	if (!who || !mode || !validPlayer(logic, m) ||
		mode->integer < GUARDMODE_NORMAL || mode->integer > GUARDMODE_GUARD_FLYING_UNITS_ONLY)
	{
		++m_stats.rejected;
		return false;
	}
	Object *target = logic.findObjectByID(who->objectID);
	if (!target || target->isDestroyed())
	{
		return true; // RW 0x0077ABCC / BFME2 0x0077866F: missing/destroyed target is a no-op
	}
	AIGroup group(logic, selection(logic, m.getPlayerIndex()));
	group.groupGuardObject(*target, mode->integer, CMD_FROM_PLAYER);
	++m_stats.guardObjects;
	return true;
}

bool AICommands::formationMove(GameLogic &logic, const GameMessage &m)
{
	const GameMessageArgument *dest = arg(m, 0, ARGUMENTDATATYPE_LOCATION);
	const GameMessageArgument *angle = arg(m, 1, ARGUMENTDATATYPE_REAL);
	if (!dest || !angle || !validPlayer(logic, m))
	{
		++m_stats.rejected;
		return false;
	}
	const auto *type=arg(m,2,ARGUMENTDATATYPE_INTEGER);
	const auto *attack=arg(m,3,ARGUMENTDATATYPE_BOOLEAN);
	const auto *world=RetailObjectWorld::currentContext();
	// PR #88 review fix 5: a NaN / infinite angle or location from a malformed peer message is rejected; it reached the per-slot moves and
	// crashed (or, on the old whole-group path, hung) the simulation. The angle must also lie in [-2 pi, 2 pi] (the client sends an atan2
	// result): a huge finite facing (1e20) never leaves the final-turn wrap loop (AIMove, RW 0x748E46), whose 2 pi steps vanish at that magnitude
	const float twoPi = 6.2831855f;
	if (!type || !attack || (!world && !m_formations) || !finiteLocation(dest->location) || !(angle->real >= -twoPi && angle->real <= twoPi)) { ++m_stats.rejected; return false; }
	const auto ids=selection(logic,m.getPlayerIndex());
	// An assistant set explicitly (setFormationAssistant: the unit tests' synthetic worlds) wins over the registered world's, so a retail
	// world left registered by another test cannot replace it; the game sets none and uses the world's FormationAssistant.ini
	const auto &assistant = m_formations ? *m_formations : world->formations();
	if (m.getArgumentCount() > 4)
	{
		return battleLineMove(logic, m, assistant);
	}
	auto slots = assistant.layout(logic, ids, type->integer, dest->location);
	if (slots.empty())
	{
		++m_stats.rejected;
		return false;
	}
	// MoveToFormationGroupOrder::rva00547CB6 (RW 0x94E585 / BFME2 0x947CB6): build -> rotate (RW 0x831CB0 / BFME2 0x82245F)
	// -> optimizeUnits (RW 0x834CA4 / BFME2 0x82550E) -> per-unit oriented move (RotWK 2.01 adds speed matching at RW 0x77AAEB).
	FormationAssistant::rotateSlots(slots, angle->real);
	FormationAssistant::optimizeUnits(logic, slots, dest->location);
	const float facingCos = SimMath::cosDet(angle->real), facingSin = SimMath::sinDet(angle->real);
	std::vector<AIGroup::FormationSlotGoal> goals;
	goals.reserve(slots.size());
	for (const auto &slot : slots)
	{
		Coord3D position{ SimMath::addf32(dest->location.x, slot.offset.x), SimMath::addf32(dest->location.y, slot.offset.y), 0 };
		// The preview centres occupied ranks; the horde object origin need not.
		if (const auto *object = logic.findObjectByID(slot.object))
		{
			const auto center = FormationAssistant::rankCenter(*object);
			position.x = SimMath::subf32(position.x, SimMath::subf32(SimMath::mulf32(center.x, facingCos), SimMath::mulf32(center.y, facingSin)));
			position.y = SimMath::subf32(position.y, SimMath::addf32(SimMath::mulf32(center.x, facingSin), SimMath::mulf32(center.y, facingCos)));
		}
		position.z = logic.getGroundHeight(position.x, position.y);
		goals.push_back(AIGroup::FormationSlotGoal{ slot.object, position });
	}
	// MSG_DO_MOVETO_FORMATION (RW 0x77BB58 / BFME2 0x778CD8): releases stale goal reservations across the whole formation
	// before pathfinding, moves each member to its optimized slot, then matches group speeds without a leader in RotWK 2.01
	// only (RW 0x77BBED -> 0x77AAEB -> 0x77005F(0); BFME2 1.06 jumps straight from 0x778D6D to 0x77A142 without speed matching).
	AIGroup group(logic, ids);
	group.groupMoveToFormationSlots(goals, CMD_FROM_PLAYER, angle->real, attack->boolean);
	if (AIGroup::formationMoveCoheresSpeed(logic.edition()))
	{
		group.cohereMoveSpeed(false);
	}
	++m_stats.formationMoves;
	return true;
}

// Enhanced-only: battle lines (docs/BATTLE-LINES.md). MSG_DO_MOVETO_FORMATION with the width of the front the player drew as a fifth argument; the third is a BattleLine::Shape. The
// original game sends four arguments, and a game that is not Enhanced refuses the fifth. formationMove checked the first four.
bool AICommands::battleLineMove(GameLogic &logic, const GameMessage &m, const FormationAssistant &data)
{
	const GameMessageArgument *width = arg(m, 4, ARGUMENTDATATYPE_REAL);
	if (!logic.uber() || m.getArgumentCount() != 5 || !width || !BattleLine::validWidth(width->real) || !BattleLine::validShape(m.getArgument(2)->integer))
	{
		++m_stats.rejected;
		return false;
	}
	const std::vector<ObjectID> ids = selection(logic, m.getPlayerIndex());
	const float angle = m.getArgument(1)->real;
	const std::vector<BattleLine::Place> places = BattleLine::arrange(logic, data, ids, m.getArgument(0)->location, angle, width->real, m.getArgument(2)->integer);
	if (places.empty())
	{
		++m_stats.rejected;
		return false;
	}
	std::vector<AIGroup::FormationSlotGoal> goals;
	goals.reserve(places.size());
	for (const BattleLine::Place &p : places)
	{
		if (p.files > 0)
		{
			dynamic_cast<HordeContain &>(*logic.findObjectByID(p.object)->getContain()).standInFiles(p.files);
		}
		goals.push_back(AIGroup::FormationSlotGoal{ p.object, p.position, p.files > 0 });
	}
	// the battalions reserve their places first, the others find theirs around them
	std::stable_partition(goals.begin(), goals.end(), [](const AIGroup::FormationSlotGoal &g) { return g.exact; });
	AIGroup group(logic, ids);
	group.groupMoveToFormationSlots(goals, CMD_FROM_PLAYER, angle, m.getArgument(3)->boolean);
	group.cohereMoveSpeed(false);
	++m_stats.formationMoves;
	return true;
}

bool AICommands::moveAndOrientate(GameLogic &logic, const GameMessage &m)
{
	const GameMessageArgument *who = arg(m, 0, ARGUMENTDATATYPE_OBJECTID);
	const GameMessageArgument *dest = arg(m, 1, ARGUMENTDATATYPE_LOCATION);
	const GameMessageArgument *angle = arg(m, 2, ARGUMENTDATATYPE_REAL);
	if (!who || !dest || !angle)
	{
		++m_stats.rejected;
		return false;
	}
	Object *o = logic.findObjectByID(who->objectID);
	if (!o || !o->getAIUpdateInterface())
	{
		return true; // RW 0x77BDB3: no such object or no AI: nothing happens
	}
	o->getAIUpdateInterface()->aiMoveToPositionAndOrientate(dest->location, angle->real, CMD_FROM_PLAYER);
	++m_stats.orientMoves;
	return true;
}
