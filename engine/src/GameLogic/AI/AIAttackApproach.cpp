// OpenBFME. GPL-3.0.
// See GameLogic/AI/AIAttackApproach.h for the target facts and the donors.

#include "GameLogic/AI/AIAttackApproach.h"

#include "Common/GameCommon.h"
#include "Common/Player.h"
#include "Common/StateHash.h"
#include "Common/Team.h"
#include "GameLogic/AI/AIAttackMelee.h"
#include "GameLogic/AI/AIClosestEnemy.h"
#include "GameLogic/AI/AIGarrisonStates.h"
#include "GameLogic/AI/AIGuard.h"
#include "GameLogic/AI/AIHunt.h"
#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/AI/AIWaypointPath.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/AI/AIXfer.h"
#include "GameLogic/AI/TurretAI.h"
#include "GameLogic/Combat/CombatLineOfSight.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Combat/CombatQueries.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/PhysicsBehavior.h"
#include "GameLogic/Module/SquishCollide.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/ObjectGeometry.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SnapshotXfer.h"
#include "GameLogic/System/InvisibilityManager.h"
#include "GameLogic/Weapon.h"

namespace
{
const float kSlowestLocomotor = 0.1f; // RW 0xBD83D4
const float kFarMoveSquared = 100.0f; // RW 0xBD88D8
const float kSnapSquared = 12.5f;     // RW 0xC2A058
const float kLeadFrames = 4.0f;       // RW 0xBD88C0

struct Kinds
{
	int immobile, projectile, structure, horde, needsLineOfSight, shootsOverWalls, spawnsAreTheWeapons, dontAutoCrushInfantry;
	Kinds()
	{
		immobile = CombatNames::kindOf("IMMOBILE");                                // template + 0x108 bit 2
		projectile = CombatNames::kindOf("PROJECTILE");                            // + 0x10B bit 1
		structure = CombatNames::kindOf("STRUCTURE");                              // + 0x108 bit 7
		horde = CombatNames::kindOf("HORDE");                                      // + 0x115 bit 5
		needsLineOfSight = CombatNames::kindOf("ATTACK_NEEDS_LINE_OF_SIGHT");      // + 0x10F bit 3
		shootsOverWalls = CombatNames::kindOf("CAN_SHOOT_OVER_WALLS");             // + 0x122 bit 6
		spawnsAreTheWeapons = CombatNames::kindOf("SPAWNS_ARE_THE_WEAPONS");       // + 0x112 bit 4
		dontAutoCrushInfantry = CombatNames::kindOf("DONT_AUTO_CRUSH_INFANTRY");   // + 0x113 bit 4
	}
};
const Kinds &kinds()
{
	static const Kinds k;
	return k;
}

const Weapon *currentWeapon(const Object &o)
{
	const ObjectWeapons *w = o.getWeapons();
	return w ? w->currentWeapon() : nullptr; // RW 0x68B58C(0)
}

bool isMelee(const Weapon *w)
{
	return w && w->getTemplate() && w->getTemplate()->m_meleeWeapon; // RW 0x441B59
}

// RW 0x6CA32D: a weapon that strikes along its leech range for the moment reaches everything
bool leechRangeActive(const Weapon &w, unsigned frame)
{
	return frame < w.leechRangeDeadline();
}

bool isHordeMember(const Object &o)
{
	return o.testStatus((unsigned)CombatNames::statuses().hordeMember);
}

// RW 0x8DBDFF: a goal that is gone or dead; no goal at all is not a destroyed one
bool goalDestroyed(const AIStateMachine &m)
{
	if (m.goalObjectID() == INVALID_ID)
	{
		return false;
	}
	const Object *g = m.goalObject();
	return !g || g->isEffectivelyDead();
}

bool isAboveTerrain(AIUpdateInterface &a, Object &victim)
{
	return a.world().adapterFor(victim).isSignificantlyAboveTerrain(); // RW 0x70C55D
}

bool computerCrushes(const Object &source)
{
	const Player *p = source.getControllingPlayer();
	return source.logic().settings().aiCrushesInfantry && p && p->getPlayerType() == PLAYER_COMPUTER;
}

float speedOf(AIUpdateInterface &a, Object &o)
{
	return a.speedOf(a.world().adapterFor(o)); // RW 0x68B34C
}

// RW 0x746058: a turreted attacker drives after its target while it shoots: the target has physics, the attacker is not carried by its horde, and the target
// is slower than the attacker, faster than a tenth of its speed, not too close, and does not come nearer. The computer player's crushers run down whatever they can
bool canPursue(Object &source, Object &victim, const Weapon &weapon)
{
	(void)weapon;
	if (!PhysicsBehavior::find(victim) || (isHordeMember(source) && source.getContainedBy()))
	{
		return false;
	}
	AIUpdateInterface *a = source.getAIUpdateInterface();
	if (!a || !a->turretForCurWeapon())
	{
		return false;
	}
	if (computerCrushes(source) && AttackCrushPolicy(source, victim)) // RW 0x69519A(victim, 2)
	{
		return true;
	}
	if (source.getWeapons()->isTooClose(victim)) // RW 0x6CA83B
	{
		return false;
	}
	const float mine = a->curLocomotorSpeed(); // RW 0x6624C9
	const float his = speedOf(*a, victim);
	if (his >= mine || SimMath::mulf32(mine, kSlowestLocomotor) > his)
	{
		return false;
	}
	const float dx = SimMath::subf32(victim.getPosition()->x, source.getPosition()->x), dy = SimMath::subf32(victim.getPosition()->y, source.getPosition()->y);
	const Coord2D dir = victim.getUnitDirectionVector2D();
	return !(0.0f > SimMath::addf32(SimMath::mulf32(dir.y, dy), SimMath::mulf32(dir.x, dx)));
}

// RW 0x741450: the target moved more than a tenth of its distance from the unit
bool victimMoved(const Coord3D &self, const Coord3D &now, const Coord3D &stored)
{
	const float mx = SimMath::subf32(now.x, stored.x), my = SimMath::subf32(now.y, stored.y);
	const float ox = SimMath::subf32(now.x, self.x), oy = SimMath::subf32(now.y, self.y);
	return SimMath::addf32(SimMath::mulf32(my, my), SimMath::mulf32(mx, mx)) > SimMath::mulf32(SimMath::addf32(SimMath::mulf32(oy, oy), SimMath::mulf32(ox, ox)), 0.01f);
}

bool movedFar(const Coord3D &a, const Coord3D &b)
{
	const float x = SimMath::subf32(a.x, b.x), y = SimMath::subf32(a.y, b.y), z = SimMath::subf32(a.z, b.z);
	return SimMath::addf32(SimMath::addf32(SimMath::mulf32(z, z), SimMath::mulf32(y, y)), SimMath::mulf32(x, x)) > kFarMoveSquared;
}

// AI module data + 0x24 (StandGround), the owner's layer (RW 0x68BBE0) a raised one (above 0x10: the wall layers), and no quick path to the victim
// (AIUpdateInterface::isQuickPathAvailable RW 0x66403D -> Pathfinder::quickDoesPathExist RW 0x6F5BB0 from the owner's position with its own set). RW 0x66403D's
// other branch (an object with a contain that is a SHIP and GARRISON: the path test with a DTransportShipLocomotor) cannot meet a wall layer and is not ported
bool raisedStandGroundWithoutPath(Object &source, Object &victim)
{
	AIUpdateInterface *a = source.getAIUpdateInterface();
	if (!a || !a->combatSettings().standGround || !((int)AIWorld::objectLayer(source) > 0x10))
	{
		return false;
	}
	return !a->world().pathfinder().quickDoesPathExist(a->adapter(), source.getPosition(), victim.getPosition(), nullptr);
}

// team prototype + 0x216 (AttackCommonTarget), as AIHunt.cpp / AIGuard.cpp read it
bool teamAttacksCommonTarget(const Team *t)
{
	return t && t->getPrototype() && t->getPrototype()->getDict().getBool("teamAttackCommonTarget");
}

// RW 0x741745 without its negation
bool positionWithinReach(const AIState &state)
{
	const ObjectWeapons *w = state.owner().getWeapons();
	return !w || !w->currentWeapon() || w->isWithinAttackRange(state.machine().goalPosition());
}

// status 0x33 of the target, or hidden from the attacker's player (RW 0x694C0D)
bool cannotBeSeen(const Object &source, const Object &victim)
{
	static const int kNotInWorld = CombatNames::status("NOT_IN_WORLD");
	return victim.testStatus((unsigned)kNotInWorld) || InvisibilityManager::isStealthedAndUndetected(victim, source.getControllingPlayer());
}

// Locomotor + 0x44 bit 3: a projectile keeps its exact height while it closes in (RW 0x74E701 / 0x74A37F)
void setPreciseHeight(AIUpdateInterface &a, const Object &self, bool on)
{
	if (Locomotor *loco = self.isKindOf((unsigned)kinds().projectile) ? a.curLocomotor() : nullptr)
	{
		loco->setFlags(on ? loco->flags() | LOCOMOTOR_FLAG_PRECISE_Z_POS : loco->flags() & ~(unsigned)LOCOMOTOR_FLAG_PRECISE_Z_POS);
	}
}
} // namespace

bool AttackSeesTarget(const Object &source, const Object &victim, const WeaponTemplate *weapon)
{
	if (!weapon || weapon->m_meleeWeapon)
	{
		return true;
	}
	if (!source.isKindOf((unsigned)kinds().needsLineOfSight) && !source.isKindOf((unsigned)kinds().shootsOverWalls))
	{
		return true;
	}
	return CombatLineOfSight::filterAllows(source, victim);
}

bool AttackTargetInsideContainer(const Object &victim)
{
	const Object *v = &victim;
	const Object *in = victim.getContainedBy();
	if (in && (isHordeMember(victim) || in->isKindOf((unsigned)kinds().horde))) // RW 0x6939DF -> 0x693A1A(0)
	{
		v = in;
	}
	return v->getContainedBy() != nullptr;
}

bool AttackTargetFlung(Object &victim)
{
	static const int kFlailing = CombatNames::modelCondition("STUNNED_FLAILING"), kFreefall = CombatNames::modelCondition("FREEFALL");
	return PhysicsBehavior::find(victim) && (victim.testModelCondition(kFlailing) || victim.testModelCondition(kFreefall));
}

bool AttackStepBackToReachable(Pathfinder &pf, PathfindObject &obj, const PathfindLocomotorInfo &loco, Coord3D *dest)
{
	if ((int)obj.getLayer() > (int)LAYER_GROUND) // RW 0x68BBE0
	{
		return true;
	}
	// RW 0x4054F5: the length on the x87, (z * z + y * y) + x * x with a z of 0
	const auto lengthW = [](float x, float y) {
		return SimMath::sqrtPC24(SimMath::pc24AddW(SimMath::pc24MulW(y, y), SimMath::pc24MulW(x, x)));
	};
	const Coord3D pos = obj.getPosition();
	float dx = SimMath::subf32(dest->x, pos.x), dy = SimMath::subf32(dest->y, pos.y);
	const float d0 = SimMath::fstpDword(lengthW(dx, dy));
	// RW 0x745D27 .. 0x745D3D: the root of the SSE sum left in the register, fmul -0.05 (RW 0xC29938), _ftol2; steps = -1 - that
	const int steps = -1 - (int)SimMath::ftol2Low32(SimMath::pc24MulW(SimMath::sqrtPC24((double)SimMath::sumSquares3(dx, dy, 0.0f)), (double)-0.05f));
	if (steps <= 0)
	{
		return false; // no step is tried (RW 0x745D7E)
	}
	float inv = SimMath::divf32(1.0f, d0); // RW 0x405553
	dx = SimMath::mulf32(SimMath::mulf32(dx, inv), 20.0f); // RW 0xBDBC6C
	dy = SimMath::mulf32(SimMath::mulf32(dy, inv), 20.0f);
	Coord3D p = *dest;
	int i = 0;
	for (; i < steps; ++i)
	{
		p.x = SimMath::subf32(p.x, dx);
		p.y = SimMath::subf32(p.y, dy);
		if (pf.quickDoesPathExist(obj, &pos, &p, nullptr)) // RW 0x745DD1: no locomotor set, its AI's
		{
			break;
		}
	}
	if (i == steps)
	{
		return false;
	}
	const float margin = SimMath::addf32(pf.config().castleSiegeStandBackDistance, obj.getGeometry().boundingCircleRadius()); // AIData + 0xD4, Object + 0xB8
	const float len = SimMath::fstpDword(SimMath::sqrtPC24((double)SimMath::sumSquares3(dx, dy, 0.0f)));                 // RW 0x403175
	if (len != 0.0f)
	{
		inv = SimMath::divf32(1.0f, len);
		dx = SimMath::mulf32(dx, inv);
		dy = SimMath::mulf32(dy, inv);
	}
	p.x = SimMath::subf32(p.x, SimMath::mulf32(dx, margin));
	p.y = SimMath::subf32(p.y, SimMath::mulf32(dy, margin));
	const double left = lengthW(SimMath::subf32(dest->x, p.x), SimMath::subf32(dest->y, p.y));
	if (SimMath::pc24AddW(left, 20.0) > (double)d0) // RW 0x745E96 .. 0x745EA5
	{
		return false;
	}
	pf.adjustToPossibleDestination(obj, loco, &p);
	pf.adjustDestination(obj, loco, &p, nullptr);
	*dest = p;
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------------------
// the conditions
// ---------------------------------------------------------------------------------------------------------------------------------
bool attackTargetOutOfReach(const AIState &state, std::uintptr_t)
{
	Object &source = state.owner();
	Object *victim = state.machine().goalObject();
	const Weapon *weapon = currentWeapon(source);
	if (!victim)
	{
		return true;
	}
	if (!weapon || leechRangeActive(*weapon, source.logic().getFrame()))
	{
		return false;
	}
	// what stands in the way counts for an attacker on the ground: also for one that cannot move, whose spawns are its weapons, or that shoots out of a building
	// or of a container that does not fly (Object + 0x94 bit 6)
	AIUpdateInterface *a = source.getAIUpdateInterface();
	const Object *in = source.getContainedBy();
	static const int kAirborne = CombatNames::status("AIRBORNE_TARGET");
	const bool looks = !a || a->isDoingGroundMovement() || source.isKindOf((unsigned)kinds().immobile) || source.isKindOf((unsigned)kinds().spawnsAreTheWeapons) ||
		(in && (in->isKindOf((unsigned)kinds().structure) || !in->testStatus((unsigned)kAirborne)));
	if (looks && !isMelee(weapon) && a && !isAboveTerrain(*a, *victim) && !AttackSeesTarget(source, *victim, weapon->getTemplate()))
	{
		return true;
	}
	return !source.getWeapons()->isWithinAttackRange(*victim); // RW 0x6CC653(source, victim, 0, 1)
}

bool attackTargetWithinReach(const AIState &state, std::uintptr_t userData)
{
	return !attackTargetOutOfReach(state, userData);
}

bool attackPositionOutOfReach(const AIState &state, std::uintptr_t)
{
	return !positionWithinReach(state);
}

bool attackPositionWithinReach(const AIState &state, std::uintptr_t)
{
	return positionWithinReach(state);
}

bool attackWantsToCrushTarget(const AIState &state, std::uintptr_t)
{
	Object &source = state.owner();
	Object *victim = state.machine().goalObject();
	AIUpdateInterface *a = source.getAIUpdateInterface();
	if (!victim || !CrushTemplateInfo::of(*source.getTemplate()).useCrushAttack || victim->getContainedBy() || !a || !a->turretForCurWeapon())
	{
		return false; // template + 0x60D, Object + 0x27C, RW 0x66243F
	}
	return computerCrushes(source) && AttackCrushPolicy(source, *victim) && !source.isKindOf((unsigned)kinds().dontAutoCrushInfantry);
}

// ---------------------------------------------------------------------------------------------------------------------------------
// the common base
// ---------------------------------------------------------------------------------------------------------------------------------
AIAttackMoveState::AIAttackMoveState(AIStateMachine &m, const char *name, AIAttackState *parent)
	: AIState(m, name)
	, m_att(parent)
{
}

AIMoveToState &AIAttackMoveState::move()
{
	if (!m_move)
	{
		m_move = std::make_unique<AIMoveToState>(ai().mover(), Coord3D{ 0.0f, 0.0f, 0.0f }, true);
		m_move->setPathMaker(this);
	}
	return *m_move;
}

void AIAttackMoveState::onTemporaryStateEnded()
{
	move().clearWaitingForPath();
}

StateReturnType AIAttackMoveState::enterMove(bool adjustsAfter)
{
	move().setAdjustsDestination(false);
	const StateReturnType ret = move().onEnter(); // RW 0x74DADA
	if (adjustsAfter)
	{
		move().setAdjustsDestination(true);
	}
	return ret;
}

bool AIAttackMoveState::pathRequestDue(bool &first)
{
	AIMover &mv = ai().mover();
	first = !mv.path() && !mv.isWaitingForPath();
	if (!first && ai().frame() - m_pathFrame < (unsigned)LOGICFRAMES_PER_SECOND)
	{
		return false;
	}
	m_pathFrame = ai().frame();
	return true;
}

void AIAttackMoveState::turretTargetWhileMoving()
{
	AIUpdateInterface &a = ai();
	TurretAI *turret = m_initialApproach ? a.turretForCurWeapon() : nullptr;
	if (!turret)
	{
		return;
	}
	if (Object *target = a.getNextMoodTarget(true, false)) // RW 0x66844A(1, 0)
	{
		turret->setTurretTargetObject(target, m_att->isForceAttacking());
		a.setVictimAutoAcquired();
	}
}

void AIAttackMoveState::crcMove(StateHasher &h) const
{
	h.addBool(m_move != nullptr);
	if (m_move)
	{
		m_move->crc(h);
	}
	h.addFloat(m_prevVictimPos.x);
	h.addFloat(m_prevVictimPos.y);
	h.addFloat(m_prevVictimPos.z);
	h.addU32(m_pathFrame);
	h.addBool(m_initialApproach);
}

// the internal move, the target's position at the last path request and that request's frame
void AIAttackMoveState::xferCommon(Xfer &x)
{
	xferMove(x, ai().mover(), m_move);
	if (m_move)
	{
		m_move->setPathMaker(this);
	}
	AIXfer::coord(x, m_prevVictimPos);
	x.xferUnsignedInt(&m_pathFrame);
}

// ---------------------------------------------------------------------------------------------------------------------------------
// Pursue
// ---------------------------------------------------------------------------------------------------------------------------------
AIAttackPursueState::AIAttackPursueState(AIStateMachine &m, AIAttackState *parent)
	: AIAttackMoveState(m, "AIAttackPursueTargetState", parent)
{
}

StateReturnType AIAttackPursueState::onEnter()
{
	Object &source = owner();
	AIUpdateInterface &a = ai();
	if (source.isKindOf((unsigned)kinds().projectile) || goalDestroyed(machine()) || !m_att->isAttackingObject())
	{
		return STATE_SUCCESS;
	}
	Object *victim = machine().goalObject();
	static const int kStandGround = CombatNames::status("STAND_GROUND");
	if (source.testStatus((unsigned)kStandGround)) // RW 0x74EE0F
	{
		if (victim && AI::canAttackFromHere(source, *victim))
		{
			return STATE_SUCCESS;
		}
		machine().setGoalObject((ObjectID)INVALID_ID);
		return STATE_FAILURE;
	}
	move().setAdjustsDestination(false);
	const Player *p = source.getControllingPlayer();
	if (p && p->getPlayerType() == PLAYER_HUMAN && a.lastCommandSource() == CMD_FROM_AI) // and not charge ordered (Object + 0x251)
	{
		return STATE_SUCCESS;
	}
	m_prevVictimPos = Coord3D{ 0.0f, 0.0f, 0.0f };
	m_pathFrame = 0u - (unsigned)LOGICFRAMES_PER_SECOND;
	if (!victim)
	{
		return STATE_SUCCESS;
	}
	const Weapon *weapon = currentWeapon(source);
	if (!weapon)
	{
		return STATE_FAILURE;
	}
	TurretAI *turret = a.turretForCurWeapon();
	if (!canPursue(source, *victim, *weapon) || !turret)
	{
		return STATE_SUCCESS;
	}
	turret->setTurretTargetObject(victim, m_att->isForceAttacking());
	return computePath() ? enterMove(false) : STATE_SUCCESS;
}

// RW 0x746C69 / BFME2 0x745246
bool AIAttackPursueState::computePath()
{
	Object &source = owner();
	AIMover &mv = ai().mover();
	if (!GarrisonRules::isMobile(source) || mv.blockedFrames() > 0)
	{
		return false;
	}
	bool first = false;
	if (move().waitingForPath() || !pathRequestDue(first))
	{
		return true;
	}
	Object *victim = machine().goalObject();
	if (!victim)
	{
		return false;
	}
	if (!first && !victimMoved(*source.getPosition(), *victim->getPosition(), m_prevVictimPos))
	{
		return true;
	}
	const Weapon *weapon = currentWeapon(source);
	if (!weapon || !canPursue(source, *victim, *weapon))
	{
		return false;
	}
	m_prevVictimPos = *victim->getPosition();
	move().setGoal(m_prevVictimPos);
	move().setAdjustsDestination(true);
	mv.requestPath(m_prevVictimPos, false); // RW 0x667ED1(goal, 0)
	move().setWaitingForPath(mv.isWaitingForPath());
	return true;
}

// RW 0x74AD8E
StateReturnType AIAttackPursueState::updateInternal()
{
	Object &source = owner();
	AIUpdateInterface &a = ai();
	if (goalDestroyed(machine()))
	{
		a.notifyVictimIsDead();
		a.setCurrentVictim(nullptr);
		return STATE_FAILURE;
	}
	Object *victim = machine().goalObject();
	if (!victim || cannotBeSeen(source, *victim))
	{
		return STATE_FAILURE;
	}
	a.setCurrentVictim(victim);
	if (!computePath())
	{
		return STATE_FAILURE;
	}
	if (move().update() != STATE_CONTINUE)
	{
		return STATE_SUCCESS;
	}
	const Weapon *weapon = currentWeapon(source);
	if (!weapon)
	{
		return STATE_FAILURE;
	}
	TurretAI *turret = a.turretForCurWeapon();
	if (!turret)
	{
		return STATE_SUCCESS;
	}
	Pathfinder &pf = a.world().pathfinder();
	const bool blocked = a.isDoingGroundMovement() && !isAboveTerrain(a, *victim) &&
		pf.isAttackViewBlockedByObstacle(a.adapter(), *source.getPosition(), &a.world().adapterFor(*victim), *victim->getPosition()); // RW 0x6F4557
	if (blocked || !PhysicsBehavior::find(*victim) || !source.getWeapons()->isWithinAttackRange(*victim))
	{
		a.mover().setDesiredSpeed(AI_FAST_SPEED);
		return STATE_CONTINUE;
	}
	turret->setTurretTargetObject(victim, m_att->isForceAttacking());
	m_initialApproach = false;
	// within reach: a little slower than the target; the computer player's crushers drive on
	float speed = SimMath::mulf32(speedOf(a, *victim), 0.95f); // RW 0xBDAD74; the reach asked again (RW 0x6CC07C) has the same answer
	if (AttackCrushPolicy(source, *victim))
	{
		speed = AI_FAST_SPEED;
	}
	a.mover().setDesiredSpeed(speed);
	const Locomotor *loco = a.curLocomotor();
	return loco && loco->speed() == 0.0f ? STATE_SUCCESS : STATE_CONTINUE;
}

StateReturnType AIAttackPursueState::update()
{
	const StateReturnType code = updateInternal();
	turretTargetWhileMoving();
	return code;
}

void AIAttackPursueState::onExit(StateExitType)
{
	if (!ai().isDestroying())
	{
		move().onExit(); // RW 0x748D8A
	}
	m_initialApproach = false;
}

void AIAttackPursueState::crc(StateHasher &h) const
{
	crcMove(h);
}

void AIAttackPursueState::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		return; // version 1: the state that passed straight on to Approach kept nothing
	}
	xferCommon(x);
	x.xferBool(&m_initialApproach);
}

// ---------------------------------------------------------------------------------------------------------------------------------
// Approach
// ---------------------------------------------------------------------------------------------------------------------------------
AIAttackApproachState::AIAttackApproachState(AIStateMachine &m, AIAttackState *parent, bool follow)
	: AIAttackMoveState(m, "AIAttackApproachTargetState", parent)
	, m_follow(follow)
{
}

bool AIAttackApproachState::canApproachVictim(const Coord3D &pos)
{
	AIUpdateInterface &a = ai();
	const ObjectWeapons *w = owner().getWeapons();
	const Weapon *weapon = currentWeapon(owner());
	const float range = weapon ? w->currentAttackRange() : 0.0f; // RW 0x6CA8BD (RW 0x6FB754 takes max(150, it))
	return a.world().pathfinder().canApproachToTarget(a.adapter(), a.locomotorInfo(), pos, range, isMelee(weapon), false);
}

bool AIAttackApproachState::chaseLimitExceeded(Object &source, Object &victim)
{
	// RW 0x749FB2 .. 0x74A0DF (in BFME2 0x748356, same shape): no limit inside the guard (state 0x10), the hunt (0x11)
	// or the attack-follow waypoint path as a team (0x23) (RW 0x660AC1: the AI machine's current state), for a victim no mood scan chose (AI + 0x3C7 clear),
	// or for a team member whose prototype attacks a common target while the team has one (RW 0x7A3E36, asked whatever the tests before it said)
	AIUpdateInterface &a = ai();
	const unsigned state = a.currentStateId();
	bool check = state != (unsigned)AI_HUNT && state != (unsigned)AI_GUARD && state != (unsigned)AI_ATTACK_FOLLOW_WAYPOINT_PATH_AS_TEAM;
	if (!a.victimAutoAcquired())
	{
		check = false;
	}
	Team *team = source.getTeam();
	if (teamAttacksCommonTarget(team) && AIHuntState::teamTarget(*team, source.logic()))
	{
		check = false;
	}
	// only a fleeing victim (RW 0x7468D5)
	if (!check || !AttackTargetFleeing(source, victim))
	{
		return false;
	}
	float range = a.combatSettings().stopChaseDistance; // module data + 0x20
	if (!(0.0f < range))
	{
		return false;
	}
	const Coord3D &v = *victim.getPosition();
	const Coord3D &o = *source.getPosition();
	const float dist = (float)SimMath::length3d(SimMath::subf32(v.x, o.x), SimMath::subf32(v.y, o.y), SimMath::subf32(v.z, o.z)); // Coord3D::length RW 0x403111
	const unsigned mood = a.moodMatrixValue(); // RW 0x664D7E
	if (!(mood & 1u))
	{
		// a player that is not human: Sleep gives up at once, Alert / Aggressive scale the limit (AIData + 0x4C / + 0x50)
		switch (mood & 0x1F00u)
		{
		case 0x100u: range = 0.0f; break;
		case 0x800u: range = SimMath::mulf32(source.logic().settings().alertRangeModifier, range); break;
		case 0x1000u: range = SimMath::mulf32(source.logic().settings().aggressiveRangeModifier, range); break;
		default: break;
		}
	}
	return range < dist;
}

StateReturnType AIAttackApproachState::waitForTarget(unsigned seconds)
{
	m_waiting = true;
	m_waitFrame = ai().frame() + seconds * (unsigned)LOGICFRAMES_PER_SECOND;
	return STATE_CONTINUE;
}

StateReturnType AIAttackApproachState::onEnter()
{
	Object &source = owner();
	AIUpdateInterface &a = ai();
	setPreciseHeight(a, source, true);
	m_ownerPosition = *source.getPosition();
	if (goalDestroyed(machine()))
	{
		return STATE_FAILURE;
	}
	m_waiting = false;
	const Weapon *weapon = currentWeapon(source);
	Object *victim = machine().goalObject();
	static const int kStandGround = CombatNames::status("STAND_GROUND");
	if (m_att->isAttackingObject() && source.testStatus((unsigned)kStandGround)) // RW 0x74E99B
	{
		if (weapon && victim && AI::canAttackFromHere(source, *victim) && AttackSeesTarget(source, *victim, weapon->getTemplate()))
		{
			return STATE_SUCCESS;
		}
		machine().setGoalObject((ObjectID)INVALID_ID);
		return STATE_FAILURE;
	}
	m_prevVictimPos = Coord3D{ 0.0f, 0.0f, 0.0f };
	m_pathFrame = 0u - (unsigned)LOGICFRAMES_PER_SECOND;
	if (!weapon)
	{
		return STATE_FAILURE;
	}
	if (victim)
	{
		if (AttackTargetInsideContainer(*victim))
		{
			return STATE_FAILURE;
		}
		if (source.getWeapons()->isWithinAttackRange(*victim) &&
			(!a.isDoingGroundMovement() || isAboveTerrain(a, *victim) || AttackSeesTarget(source, *victim, weapon->getTemplate())))
		{
			return STATE_SUCCESS;
		}
		if (!AIAttackSquadState::canChase(source)) // RW 0x7459B7
		{
			return STATE_FAILURE;
		}
		if (canPursue(source, *victim, *weapon))
		{
			return STATE_SUCCESS;
		}
		if (raisedStandGroundWithoutPath(source, *victim))
		{
			return waitForTarget(2);
		}
	}
	else
	{
		if (m_att->isAttackingObject() && !weapon->getTemplate()->m_noVictimNeeded) // template + 0x16B
		{
			return STATE_FAILURE;
		}
		if (source.getWeapons()->isWithinAttackRange(machine().goalPosition()))
		{
			return STATE_SUCCESS;
		}
		if (!AIAttackSquadState::canChase(source))
		{
			return STATE_FAILURE;
		}
	}
	if (isHordeMember(source) && source.getContainedBy())
	{
		return STATE_FAILURE; // its horde walks
	}
	if (!GarrisonRules::isMobile(source) || a.curLocomotorSpeed() < kSlowestLocomotor)
	{
		return waitForTarget(2); // an owner that cannot move (such as a fortress catapult) waits two seconds for the target to come
	}
	if (TurretAI *turret = a.turretForCurWeapon())
	{
		if (m_att->isAttackingObject())
		{
			turret->setTurretTargetObject(victim, m_att->isForceAttacking());
		}
		else
		{
			const Coord3D pos = machine().goalPosition();
			turret->setTurretTargetPosition(&pos);
		}
	}
	if (!computePath())
	{
		return STATE_FAILURE;
	}
	return m_waiting ? STATE_CONTINUE : enterMove(true);
}

// RW 0x749A3E (a position: RW 0x741EF3)
bool AIAttackApproachState::computePath()
{
	Object &source = owner();
	AIUpdateInterface &a = ai();
	AIMover &mv = a.mover();
	if (!GarrisonRules::isMobile(source))
	{
		return false;
	}
	bool first = false;
	if (move().waitingForPath() || !pathRequestDue(first))
	{
		return true;
	}
	Object *victim = machine().goalObject();
	if (!victim)
	{
		const Coord3D goal = machine().goalPosition();
		move().setGoal(goal);
		move().setAdjustsDestination(true);
		m_stopIfInRange = false;
		if (first)
		{
			mv.requestAttackPath(PATHFIND_INVALID_ID, goal); // RW 0x663802(0, goal)
			move().setWaitingForPath(mv.isWaitingForPath());
		}
		return true;
	}
	if (!first && !victimMoved(*source.getPosition(), *victim->getPosition(), m_prevVictimPos))
	{
		return true;
	}
	const Weapon *weapon = currentWeapon(source);
	if (!weapon)
	{
		return false;
	}
	m_prevVictimPos = *victim->getPosition();
	move().setAdjustsDestination(true);
	move().setGoal(m_prevVictimPos);
	const bool reachable = !source.isKindOf((unsigned)kinds().needsLineOfSight) || canApproachVictim(m_prevVictimPos);
	if (canPursue(source, *victim, *weapon) && reachable)
	{
		return false;
	}
	const bool onPath = mv.goalType() == AIGOAL_ON_PATH || mv.goalType() == AIGOAL_EXPLICIT_WITH_PATH;
	if (onPath && mv.path() && mv.path()->hasWaypointNodes()) // RW 0x6628CD: it climbs a ladder or a wall right now
	{
		return true;
	}
	Coord3D goal = ObjectGeometry::worldspaceCentre(*victim); // RW 0x68C9AC
	const bool fleeing = AttackTargetFleeing(source, *victim);
	if (reachable)
	{
		if (fleeing)
		{
			mv.requestPath(goal, false);
		}
		else
		{
			mv.requestAttackPath(victim->getID(), goal);
		}
	}
	else
	{
		Pathfinder &pf = a.world().pathfinder();
		if (!AttackStepBackToReachable(pf, a.adapter(), a.locomotorInfo(), &goal)) // RW 0x74616C
		{
			waitForTarget(10);
			return true;
		}
		pf.updateGoal(a.adapter(), &goal, pf.getLayerAt(a.adapter(), goal)); // RW 0x68B3AB
		mv.requestPath(goal, true);
	}
	m_stopIfInRange = false;
	move().setWaitingForPath(mv.isWaitingForPath());
	return true;
}

// RW 0x749D46 (a position: RW 0x74A3E2)
StateReturnType AIAttackApproachState::updateInternal()
{
	Object &source = owner();
	AIUpdateInterface &a = ai();
	if (goalDestroyed(machine()))
	{
		a.notifyVictimIsDead();
		a.setCurrentVictim(nullptr);
		return STATE_FAILURE;
	}
	const Weapon *weapon = currentWeapon(source);
	m_stopIfInRange = (m_waiting || !a.mover().attackRequestPending()) && !isMelee(weapon);
	Object *victim = machine().goalObject();
	const ObjectWeapons *w = source.getWeapons();
	if (!victim)
	{
		// RW 0x74A267 .. 0x74A27E also asks RW 0x6F4557 for an object attack that has lost its victim; without a victim that answers "not blocked"
		if (m_stopIfInRange && weapon && w->isWithinAttackRange(move().goal()))
		{
			return STATE_SUCCESS;
		}
		return computePath() ? move().update() : STATE_FAILURE;
	}
	if (cannotBeSeen(source, *victim))
	{
		return STATE_FAILURE;
	}
	a.setCurrentVictim(victim);
	const Coord3D &v = *victim->getPosition();
	bool inRange = false;
	if (weapon)
	{
		if (AttackTargetFleeing(source, *victim))
		{
			// RW 0x749E27 .. 0x749ECA: where the target will be in four frames
			const float lead = SimMath::mulf32(speedOf(a, *victim), kLeadFrames);
			const Coord2D dir = victim->getUnitDirectionVector2D();
			const Coord3D there{ SimMath::addf32(SimMath::mulf32(lead, dir.x), v.x), SimMath::addf32(SimMath::mulf32(dir.y, lead), v.y), v.z };
			inRange = w->isWithinAttackRangeFromTo(*source.getPosition(), *victim, there, 0.0f, true); // RW 0x6CC07C
		}
		else
		{
			inRange = w->isWithinAttackRange(*victim);
		}
	}
	const bool blocked = !AttackSeesTarget(source, *victim, weapon ? weapon->getTemplate() : nullptr);
	if (m_stopIfInRange && inRange && !(a.isDoingGroundMovement() && !isAboveTerrain(a, *victim) && blocked))
	{
		return STATE_SUCCESS;
	}
	if (m_waiting)
	{
		return a.frame() > m_waitFrame ? STATE_FAILURE : STATE_CONTINUE;
	}
	if (!inRange && raisedStandGroundWithoutPath(source, *victim))
	{
		return waitForTarget(10); // RW 0x749F93
	}
	if (chaseLimitExceeded(source, *victim))
	{
		return STATE_FAILURE;
	}
	if (!computePath())
	{
		return STATE_SUCCESS;
	}
	if (m_waiting || move().update() == STATE_CONTINUE)
	{
		return STATE_CONTINUE;
	}
	// RW 0x74A12C .. 0x74A1FC: the walk is over; not within reach after all, with neither the target nor the unit gone far and no way to the target: wait
	if ((inRange && !blocked) || movedFar(v, m_prevVictimPos) || movedFar(m_ownerPosition, *source.getPosition()) || canApproachVictim(v))
	{
		return STATE_SUCCESS;
	}
	return waitForTarget(10);
}

// RW 0x0074A29F..0x0074A33B / BFME2 0x007488AF..0x0074894B (verbatim from ZH AIStates.cpp:2751-2785):
// when m_follow && m_isAttackingObject && victim && owner->isMobile() && !victim->isKindOf(IMMOBILE), retail forces
// STATE_CONTINUE (RW 0x0074A2F9 / BFME2 0x00748909) and clears m_initialApproach once updateInternal finishes, matching
// AttackStateMachine's NULL condition list on ATTACK_APPROACH (RW 0x00748940).
StateReturnType AIAttackApproachState::update()
{
	StateReturnType code = updateInternal();
	Object *victim = machine().goalObject();
	if (m_follow && m_att->isAttackingObject() && victim && GarrisonRules::isMobile(owner()) && !victim->isKindOf((unsigned)kinds().immobile))
	{
		if (code != STATE_CONTINUE)
		{
			m_initialApproach = false;
		}
		code = STATE_CONTINUE; // keep following
	}
	turretTargetWhileMoving();
	return code;
}

void AIAttackApproachState::onExit(StateExitType)
{
	AIUpdateInterface &a = ai();
	m_initialApproach = false;
	if (a.isDestroying())
	{
		return;
	}
	Object &source = owner();
	move().onExit(); // RW 0x748D8A
	a.mover().ignoreObstacle(PATHFIND_INVALID_ID);
	setPreciseHeight(a, source, false);
	if (a.isDoingGroundMovement())
	{
		const Coord3D goal = move().goal();
		const float dy = SimMath::subf32(goal.y, source.getPosition()->y), dx = SimMath::subf32(goal.x, source.getPosition()->x);
		if (kSnapSquared > SimMath::addf32(SimMath::mulf32(dy, dy), SimMath::mulf32(dx, dx)))
		{
			source.setPosition(&goal); // RW 0x70C201
		}
	}
	a.setLocomotorGoalNone(); // AI vslot 0x220
}

void AIAttackApproachState::crc(StateHasher &h) const
{
	crcMove(h);
	h.addBool(m_stopIfInRange);
	h.addBool(m_waiting);
	h.addU32(m_waitFrame);
	h.addFloat(m_ownerPosition.x); // lane APPROACHGIVEUP-1
	h.addFloat(m_ownerPosition.y);
	h.addFloat(m_ownerPosition.z);
}

void AIAttackApproachState::xfer(Xfer &x)
{
	// 2: the wait of an owner that cannot move; 3 (lane APPROACHGIVEUP-1): the owner's position at the approach's start (RW + 0x58); 4: stop when within reach
	// (+ 0x6E), the first approach (+ 0x6F)
	XferVersion v{ 1, 4 };
	x.xferVersion(v);
	xferCommon(x);
	if (v.current >= 2)
	{
		x.xferBool(&m_waiting);
		x.xferUnsignedInt(&m_waitFrame);
	}
	if (v.current >= 3)
	{
		AIXfer::coord(x, m_ownerPosition);
	}
	else if (x.isLoading())
	{
		// INFERENCE: a version 2 save predates the field; the owner's current position (the AI states load in obfme:AIWorld, after obfme:Objects) stands in for it
		m_ownerPosition = *owner().getPosition();
	}
	if (v.current >= 4)
	{
		x.xferBool(&m_stopIfInRange);
		x.xferBool(&m_initialApproach);
	}
}
