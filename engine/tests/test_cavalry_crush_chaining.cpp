// OpenBFME. GPL-3.0.
// End-to-end tests for retail AIAttackState::update() dead/fleeing victim delegation
// (RW 0x00751438..0x00751459, 0x007515C8..0x007515DC / BFME2 0x0074F758 RVA 0x0034F758 tier A)
// and inner-state StateMachine::isGoalObjectDestroyed() (RW 0x008DBDFF) checks:
//   - Cavalry crush chaining through a full AIStateMachine (aiAttackObject -> AIAttackState -> HordeSquishState)
//   - ARMY_OF_DEAD early STATE_SUCCESS return on dead victim
//   - Non-crushing melee/ranged units cleanly exiting AI_ATTACK_OBJECT when an out-of-range victim dies

#include "doctest.h"

#include "CombatTestUtil.h"
#include "Horde2TestUtil.h"

#include "GameLogic/AI/AIAttack.h"
#include "GameLogic/AI/AIAttackMelee.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/SquishCollide.h"
#include "GameLogic/Object/Object.h"

#include <string>

namespace
{
const char kArmyOfDeadObject[] =
	"Object DeadRider\n"
	"  KindOf = CAVALRY SELECTABLE CAN_ATTACK SCORE ARMY_OF_DEAD\n"
	"  VisionRange = 150\n"
	"  CrusherLevel = 1\n"
	"  CrushableLevel = 3\n"
	"  CrushWeapon = TrampleWeapon\n"
	"  MinCrushVelocityPercent = 40%\n"
	"  CrushDecelerationPercent = 20%\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 8\n"
	"  GeometryMinorRadius = 8\n"
	"  GeometryHeight = 20\n"
	"  ArmorSet\n"
	"    Conditions = None\n"
	"    Armor = PlainArmor\n"
	"  End\n"
	"  WeaponSet\n"
	"    Conditions = None\n"
	"    Weapon = PRIMARY SwordWeapon\n"
	"  End\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 300\n"
	"  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"  End\n"
	"  Behavior = SquishCollide ModuleTag_Squish\n"
	"  End\n"
	"  Behavior = DestroyDie ModuleTag_Destroy\n"
	"  End\n"
	"  LocomotorSet\n"
	"    Locomotor = WalkerLoco\n"
	"    Condition = SET_NORMAL\n"
	"    Speed = 80\n"
	"  End\n"
	"End\n";
} // namespace

TEST_CASE("Cavalry crush chaining: AIAttackState keeps driving HordeSquishState when the outer victim dies and chains onto the next enemy (RW 0x00751438 / BFME2 0x0074F758)")
{
	combattest::CombatWorld w(horde2test::kCrushObjects);
	REQUIRE(w.w.load(horde2test::kCrushWeapons, INI_LOAD_OVERWRITE, "weapon2.ini").empty());
	w.combat().setAutoAcquireEnabled(false);

	Object *rider = w.unit("Rider", 'A', 200.0f, 300.0f);
	Object *first = w.unit("Footman", 'B', 325.0f, 292.0f);
	// Placed off the rider->first overshoot line (within meleeApproachDist = 48 of rider once x > 305)
	// at a gentle angle so `rider` keeps crush speed while steering onto `next` only if HordeSquishState re-acquires it.
	Object *next = w.unit("Footman", 'B', 342.0f, 316.0f);
	w.frames(1);

	AIUpdateInterface *ai = rider->getAIUpdateInterface();
	REQUIRE(ai != nullptr);

	// Accelerate to crush speed before ordering the attack so the melee attack machine enters MELEE_SQUISH (0xE9).
	ai->aiMoveToPosition(Coord3D{ 600.0f, 300.0f, 0.0f }, CMD_FROM_PLAYER);
	w.runUntil([&] { return ObjectCrush::canCrush(*rider) && rider->getPosition()->x > 305.0f; }, 60);
	REQUIRE(ObjectCrush::canCrush(*rider));

	REQUIRE(ai->aiAttackObject(first, CMD_FROM_PLAYER));
	REQUIRE(ai->currentStateId() == (unsigned)AI_ATTACK_OBJECT);
	const AIAttackState *att = dynamic_cast<const AIAttackState *>(ai->stateMachine().currentState());
	REQUIRE(att != nullptr);
	REQUIRE(att->attackMachine() != nullptr);
	REQUIRE(att->attackMachine()->currentStateId() == (unsigned)MELEE_SQUISH);
	REQUIRE(att->attackMachine()->goalObjectID() == first->getID());

	// Kill the first victim mid-charge; outer AIAttackState must delegate to m_attackMachine instead of exiting,
	// letting HordeSquishState re-acquire `next` within MeleeApproachDist and continue the trample run.
	first->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	REQUIRE(first->isEffectivelyDead());
	w.frames(1);

	CHECK(ai->currentStateId() == (unsigned)AI_ATTACK_OBJECT);
	att = dynamic_cast<const AIAttackState *>(ai->stateMachine().currentState());
	REQUIRE(att != nullptr);
	REQUIRE(att->attackMachine() != nullptr);
	CHECK(att->attackMachine()->currentStateId() == (unsigned)MELEE_SQUISH);
	CHECK(att->attackMachine()->goalObjectID() == next->getID());

	// Let the chained trample run steer onto and crush `next` (TrampleWeapon 60 + SwordWeapon 10 -> 30 HP, 1 crush).
	const float nextHpBefore = w.health(next);
	REQUIRE(nextHpBefore == 100.0f);
	w.runUntil([&] { return w.combat().counters().crushes > 0; }, 40);
	CHECK(w.combat().counters().crushes == 1);
	CHECK(w.combat().counters().crushWeaponShots == 1);
	CHECK(w.health(next) == 30.0f);
}

TEST_CASE("Cavalry crush chaining: ARMY_OF_DEAD returns STATE_SUCCESS immediately on dead victim without driving inner squish re-acquire (RW 0x00751449 / BFME2 0x0074F758)")
{
	const std::string defs = std::string(horde2test::kCrushObjects) + kArmyOfDeadObject;
	combattest::CombatWorld w(defs.c_str());
	REQUIRE(w.w.load(horde2test::kCrushWeapons, INI_LOAD_OVERWRITE, "weapon2.ini").empty());
	w.combat().setAutoAcquireEnabled(false);

	Object *rider = w.unit("DeadRider", 'A', 200.0f, 300.0f);
	Object *first = w.unit("Footman", 'B', 320.0f, 330.0f);
	w.unit("Footman", 'B', 330.0f, 340.0f);
	w.frames(1);

	AIUpdateInterface *ai = rider->getAIUpdateInterface();
	REQUIRE(ai != nullptr);
	ai->aiMoveToPosition(Coord3D{ 600.0f, 300.0f, 0.0f }, CMD_FROM_PLAYER);
	w.runUntil([&] { return ObjectCrush::canCrush(*rider) && rider->getPosition()->x > 295.0f; }, 60);
	REQUIRE(ObjectCrush::canCrush(*rider));

	REQUIRE(ai->aiAttackObject(first, CMD_FROM_PLAYER));
	REQUIRE(ai->currentStateId() == (unsigned)AI_ATTACK_OBJECT);
	first->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	w.frames(1);

	CHECK(ai->currentStateId() == (unsigned)AI_IDLE);
}

TEST_CASE("Cavalry crush chaining: non-crushing melee and ranged attackers leave AI_ATTACK_OBJECT cleanly when an approached victim dies (RW 0x0074B01E / 0x0074E711)")
{
	combattest::CombatWorld w;
	w.combat().setAutoAcquireEnabled(false);

	Object *swordsman = w.unit("Swordsman", 'A', 100.0f, 100.0f);
	Object *archer = w.unit("Archer", 'A', 100.0f, 200.0f);
	Object *farEnemy = w.unit("Swordsman", 'B', 350.0f, 150.0f);
	w.frames(1);

	AIUpdateInterface *meleeAi = swordsman->getAIUpdateInterface();
	AIUpdateInterface *rangedAi = archer->getAIUpdateInterface();
	REQUIRE(meleeAi != nullptr);
	REQUIRE(rangedAi != nullptr);

	REQUIRE(meleeAi->aiAttackObject(farEnemy, CMD_FROM_PLAYER));
	REQUIRE(rangedAi->aiAttackObject(farEnemy, CMD_FROM_PLAYER));
	w.frames(2);
	REQUIRE(meleeAi->currentStateId() == (unsigned)AI_ATTACK_OBJECT);
	REQUIRE(rangedAi->currentStateId() == (unsigned)AI_ATTACK_OBJECT);

	farEnemy->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	w.frames(1);

	CHECK(meleeAi->currentStateId() == (unsigned)AI_IDLE);
	CHECK(rangedAi->currentStateId() == (unsigned)AI_IDLE);
}

TEST_CASE("Cavalry crush chaining: alive FLEE_OFF_MAP victim ends melee and ranged attacks cleanly without transition loops (RW 0x0074F667 / 0x00751285)")
{
	combattest::CombatWorld w;
	w.combat().setAutoAcquireEnabled(false);

	// Place attacker in melee reach (edge distance 4 < SwordWeapon AttackRange 11.5) without overlapping
	// so MELEE_AIM/MELEE_ENGAGE/MELEE_APPROACH would cycle if FLEE_OFF_MAP were unchecked.
	Object *swordsman = w.unit("Swordsman", 'A', 100.0f, 100.0f);
	Object *archer = w.unit("Archer", 'A', 100.0f, 160.0f);
	Object *victim = w.unit("Swordsman", 'B', 120.0f, 100.0f);
	w.frames(1);

	AIUpdateInterface *meleeAi = swordsman->getAIUpdateInterface();
	AIUpdateInterface *rangedAi = archer->getAIUpdateInterface();
	REQUIRE(meleeAi != nullptr);
	REQUIRE(rangedAi != nullptr);

	REQUIRE(meleeAi->aiAttackObject(victim, CMD_FROM_PLAYER));
	REQUIRE(rangedAi->aiAttackObject(victim, CMD_FROM_PLAYER));
	REQUIRE(meleeAi->currentStateId() == (unsigned)AI_ATTACK_OBJECT);
	REQUIRE(rangedAi->currentStateId() == (unsigned)AI_ATTACK_OBJECT);

	victim->setStatus((unsigned)CombatNames::status("FLEE_OFF_MAP"), true);
	w.frames(3);

	CHECK(meleeAi->currentStateId() == (unsigned)AI_IDLE);
	CHECK(rangedAi->currentStateId() == (unsigned)AI_IDLE);
}

TEST_CASE("Cavalry crush chaining: AIMeleeReAcquireState syncs outer AIStateMachine goalObject on melee re-acquisition (RW 0x0074D524 -> 0x006627F0)")
{
	combattest::CombatWorld w;
	w.combat().setAutoAcquireEnabled(false);

	Object *attacker = w.unit("Swordsman", 'A', 100.0f, 100.0f);
	// Outside SwordWeapon reach so MELEE_ENGAGE stays active while closing in; second is within 2 * meleeApproachDist (96).
	Object *first = w.unit("Swordsman", 'B', 150.0f, 100.0f);
	Object *second = w.unit("Swordsman", 'B', 160.0f, 120.0f);
	w.frames(1);

	AIUpdateInterface *ai = attacker->getAIUpdateInterface();
	REQUIRE(ai != nullptr);
	REQUIRE(ai->aiAttackObject(first, CMD_FROM_PLAYER));
	REQUIRE(ai->currentStateId() == (unsigned)AI_ATTACK_OBJECT);

	// Enter MELEE_ENGAGE, verify it stays in MELEE_ENGAGE, then kill first; AIMeleeReAcquireState must pick second
	// and sync both inner m_attackMachine and outer ai->stateMachine().goalObjectID().
	const AIAttackState *att = dynamic_cast<const AIAttackState *>(ai->stateMachine().currentState());
	REQUIRE(att != nullptr);
	REQUIRE(att->attackMachine() != nullptr);
	att->attackMachine()->setState(MELEE_ENGAGE);
	REQUIRE(att->attackMachine()->currentStateId() == (unsigned)MELEE_ENGAGE);
	first->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	w.frames(1);

	CHECK(ai->currentStateId() == (unsigned)AI_ATTACK_OBJECT);
	CHECK(ai->stateMachine().goalObjectID() == second->getID());
	att = dynamic_cast<const AIAttackState *>(ai->stateMachine().currentState());
	REQUIRE(att != nullptr);
	REQUIRE(att->attackMachine() != nullptr);
	CHECK(att->attackMachine()->goalObjectID() == second->getID());
}
