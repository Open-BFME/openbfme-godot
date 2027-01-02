// OpenBFME unit tests. GPL-3.0.
// The attack machines, the attack-move state 0x21, the ability approach state 0x3F and the rules they ask, as RotWK 2.01 runs them (`RW` virtual addresses). The
// BFME2 1.06 functions have the same code with other field offsets (`BFME2` virtual addresses), except for the group-speed step, which has an edition test:
//   * the attack machines RW 0x7486FD / 0x7452CE (BFME2 0x746D17 / 0x7438C7): an attack starts by aiming;
//   * AIAttackState::update RW 0x7510EC (BFME2 0x74F758): RW 0x75110F .. 0x7511D7 is RotWK's alone;
//   * AIAttackMoveToState RW 0x75060F / 0x755798 / 0x74B9FC (BFME2 0x74EC7B / 0x753C8B / 0x74A011);
//   * the ability approach RW 0x74E259 / 0x749344 / 0x74943C (BFME2 0x74C8C5 / 0x747959 / 0x747A51);
//   * can an object attack another: RW 0x68D6A6 / 0x6C9147 / 0x6C8652 (BFME2 0x68D051 / 0x6C83FC / 0x6C7907);
//   * the range of a BOX: RW 0x6CC07C with RW 0x68F430, the minimum range with RW 0x66352C;
//   * AIFollowPathState RW 0x74F88C / 0x74FA18; AIIdleState::update RW 0x7553AB.
// Synthetic data (combattest::CombatWorld), no retail files.
#include "doctest.h"
#include "CombatTestUtil.h"

#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/AI/AIAbilityApproach.h"
#include "GameLogic/AI/AIAttack.h"
#include "GameLogic/AI/AIAttackApproach.h"
#include "GameLogic/AI/AIAttackMove.h"
#include "GameLogic/AI/AIHunt.h"
#include "GameLogic/AI/AIMove.h"
#include "GameLogic/AI/AIStateMachine.h"
#include "GameLogic/AI/AIXfer.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Combat/CombatQueries.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/WeaponState.h"

#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace combattest;

namespace
{
std::string attacker(const char *name, const char *kinds, const char *weapon, const char *extra = "")
{
	return std::string("Object ") + name + "\n  KindOf = " + kinds +
		"\n"
		"  VisionRange = 300\n"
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
		"    Weapon = PRIMARY " +
		weapon +
		"\n  End\n"
		"  Body = ActiveBody ModuleTag_Body\n"
		"    MaxHealth = 1000\n"
		"  End\n"
		"  Behavior = AIUpdateInterface ModuleTag_AI\n"
		"  End\n"
		"  LocomotorSet\n"
		"    Locomotor = WalkerLoco\n"
		"    Condition = SET_NORMAL\n"
		"    Speed = 55\n"
		"  End\n" +
		extra + "End\n";
}

// a bow without pre-attack or clip: it shoots every two frames; an arrow takes 8 of a PlainArmor target (PIERCE 80%)
const char kParityWeapons[] =
	"Weapon ParityBow\n"
	"  AttackRange = 200\n"
	"  DelayBetweenShots = 400\n"
	"  DamageNugget\n"
	"    Damage = 10\n"
	"    Radius = 0.0\n"
	"    DelayTime = 0\n"
	"    DamageType = PIERCE\n"
	"    DeathType = NORMAL\n"
	"  End\n"
	"End\n"
	"Weapon ParityLongBow\n"
	"  AttackRange = 200\n"
	"  MinimumAttackRange = 60\n"
	"  DelayBetweenShots = 400\n"
	"  DamageNugget\n"
	"    Damage = 10\n"
	"    Radius = 0.0\n"
	"    DelayTime = 0\n"
	"    DamageType = PIERCE\n"
	"    DeathType = NORMAL\n"
	"  End\n"
	"End\n";

const char kParityTargets[] =
	"Object ParityPost\n" // stands for good, does not die
	"  KindOf = INFANTRY SELECTABLE SCORE\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 8\n"
	"  GeometryMinorRadius = 8\n"
	"  GeometryHeight = 20\n"
	"  ArmorSet\n"
	"    Conditions = None\n"
	"    Armor = PlainArmor\n"
	"  End\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100000\n"
	"  End\n"
	"End\n"
	"Object ParityHall\n" // a long BOX: 60 x 10 around its middle, bounding circle 60.8
	"  KindOf = STRUCTURE IMMOBILE SELECTABLE\n"
	"  Geometry = BOX\n"
	"  GeometryMajorRadius = 60\n"
	"  GeometryMinorRadius = 10\n"
	"  GeometryHeight = 20\n"
	"  ArmorSet\n"
	"    Conditions = None\n"
	"    Armor = PlainArmor\n"
	"  End\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100000\n"
	"  End\n"
	"End\n";

const std::string &parityObjects()
{
	static const std::string s = std::string(kParityWeapons) + attacker("ParityArcher", "INFANTRY SELECTABLE CAN_ATTACK SCORE", "ParityBow") +
		attacker("ParityLongArcher", "INFANTRY SELECTABLE CAN_ATTACK SCORE", "ParityLongBow") +
		attacker("ParityTower", "STRUCTURE IMMOBILE SELECTABLE CAN_ATTACK", "ParityBow") +
		attacker("ParityTent", "INFANTRY SELECTABLE CAN_ATTACK PORTABLE_STRUCTURE", "ParityBow") + kParityTargets;
	return s;
}

struct ParityWorld : CombatWorld
{
	ParityWorld()
		: CombatWorld(parityObjects().c_str())
	{
		combat().setAutoAcquireEnabled(false);
	}
};

// the attack state of the unit's own machine and the id of its sub machine's state (0 without one)
const AIAttackState *attackOf(const Object *o) { return dynamic_cast<const AIAttackState *>(o->getAIUpdateInterface()->stateMachine().currentState()); }
unsigned innerId(const Object *o)
{
	const AIAttackState *att = attackOf(o);
	const AIStateMachine *m = att ? att->attackMachine() : nullptr;
	return m && m->currentState() ? m->currentState()->id() : 0u;
}

// a cliff ring around the 40 x 40 island x 180 .. 220, y 480 .. 520: nothing outside it can be reached from inside
void cliffRing(CombatWorld &w)
{
	for (int x = 17; x <= 22; ++x)
	{
		for (int y = 47; y <= 52; ++y)
		{
			if (x == 17 || x == 22 || y == 47 || y == 52)
			{
				w.terrain.cliff.insert({ x, y });
			}
		}
	}
	w.buildMap();
}
} // namespace

// ---- the attack machine ------------------------------------------------------------------------------------------------------------------

TEST_CASE("attack approach: an attack starts by aiming; a target in reach is never approached, one out of reach sends the aim to the approach")
{
	for (const bool inReach : { true, false })
	{
		CAPTURE(inReach);
		ParityWorld w;
		Object *a = w.unit("ParityArcher", 'A', 205, 505);
		Object *v = w.unit("ParityPost", 'B', inReach ? 305.0f : 705.0f, 505);
		w.frames(2);
		const Coord3D start = *a->getPosition();
		REQUIRE(a->getAIUpdateInterface()->aiAttackObject(v, CMD_FROM_PLAYER));
		CHECK(a->getAIUpdateInterface()->currentStateId() == (unsigned)AI_ATTACK_OBJECT); // the weapon choice (state 10) has gone on to 50 at once
		// the machine's first state is Aim: in reach it aims, out of reach its first condition sends it on in the same frame (Aim -> Pursue -> Approach)
		CHECK(innerId(a) == (inReach ? ATTACK_AIM : ATTACK_APPROACH));
		std::vector<unsigned> seen;
		const float full = w.health(v);
		for (int f = 0; f < 200 && w.health(v) == full; ++f)
		{
			w.frames(1);
			const unsigned id = innerId(a);
			if (seen.empty() || seen.back() != id)
			{
				seen.push_back(id);
			}
		}
		CHECK(w.health(v) == full - 8.0f); // one arrow
		REQUIRE_FALSE(seen.empty());
		if (inReach)
		{
			for (unsigned id : seen)
			{
				CHECK((id == ATTACK_AIM || id == ATTACK_FIRE || id == ATTACK_WAIT));
			}
			CHECK(a->getPosition()->x == start.x);
			CHECK(a->getPosition()->y == start.y);
		}
		else
		{
			CHECK(seen.front() == ATTACK_APPROACH); // Pursue passes on at once: no turret
			CHECK(seen.back() != ATTACK_APPROACH);
			CHECK(a->getPosition()->x > start.x + 250.0f); // tolerance: 500 away with a reach of 200 and the two radii; the stop's place is the path's
		}
	}
}

TEST_CASE("attack approach: an attacker that cannot move fails its attack at once when the target is out of reach; a portable structure waits for it")
{
	{
		ParityWorld w;
		Object *tower = w.unit("ParityTower", 'A', 305, 505);
		Object *v = w.unit("ParityPost", 'B', 705, 505);
		w.frames(2);
		AIUpdateInterface *ai = tower->getAIUpdateInterface();
		ai->aiAttackObject(v, CMD_FROM_PLAYER);
		w.frames(1);
		CHECK(ai->currentStateId() == (unsigned)AI_IDLE); // RW 0x8DB845: its state 0x64 fails on entry
		CHECK_FALSE(ai->isAttacking());
	}
	{
		ParityWorld w;
		Object *tent = w.unit("ParityTent", 'A', 305, 505);
		Object *v = w.unit("ParityPost", 'B', 705, 505);
		w.frames(2);
		const Coord3D start = *tent->getPosition();
		AIUpdateInterface *ai = tent->getAIUpdateInterface();
		REQUIRE(ai->aiAttackObject(v, CMD_FROM_PLAYER));
		w.frames(60);
		CHECK(ai->currentStateId() == (unsigned)AI_ATTACK_OBJECT);
		CHECK(innerId(tent) == ATTACK_PURSUE); // RW 0x8DB860: it waits where it stands
		CHECK(tent->getPosition()->x == start.x);
		const float full = w.health(v);
		const Coord3D near{ 405.0f, 505.0f, 0.0f };
		v->setPosition(&near);
		w.frames(3);
		CHECK(w.health(v) == full - 8.0f); // RW 0x7458EC: within reach -> Aim, and the first arrow
	}
}

TEST_CASE("attack approach: RotWK frees a human player's unit from its group's speed near its target (RW 0x75110F), BFME2 1.06 does not")
{
	CHECK(AIAttackState::leavesGroupSpeedNearTarget(GameEdition::RotWK201));
	CHECK_FALSE(AIAttackState::leavesGroupSpeedNearTarget(GameEdition::BFME2_106));
	for (const GameEdition edition : { GameEdition::RotWK201, GameEdition::BFME2_106 })
	{
		for (const float distance : { 590.0f, 620.0f }) // either side of 600 (RW 0xBF24F8); the unit sees 300
		{
			CAPTURE((int)edition);
			CAPTURE(distance);
			ParityWorld w;
			w.logic->setEdition(edition);
			Object *a = w.unit("ParityArcher", 'A', 205, 505);
			Object *v = w.unit("ParityPost", 'B', 205.0f + distance, 505);
			w.frames(2);
			AIUpdateInterface *ai = a->getAIUpdateInterface();
			REQUIRE(ai->aiAttackObject(v, CMD_FROM_PLAYER));
			ai->curLocomotor()->setTemporarySpeedCap(2.0f);
			w.frames(1);
			const bool freed = edition == GameEdition::RotWK201 && distance == 590.0f;
			CHECK(ai->curLocomotor()->temporarySpeedCap() == (freed ? -1.0f : 2.0f));
		}
	}
}

TEST_CASE("attack approach: a machine whose object goal is set takes the object's position as its goal position too (RW 0x8DB7E9)")
{
	ParityWorld w;
	Object *a = w.unit("ParityArcher", 'A', 205, 505);
	Object *v = w.unit("ParityPost", 'B', 705, 605);
	w.frames(2);
	AIStateMachine &m = a->getAIUpdateInterface()->stateMachine();
	m.setGoalObject(v->getID());
	CHECK(m.goalPosition().x == v->getPosition()->x);
	CHECK(m.goalPosition().y == v->getPosition()->y);
	m.setGoalObject(INVALID_ID);
	CHECK(m.goalPosition().x == v->getPosition()->x); // no object: the position stays
}

// ---- the attack-move ---------------------------------------------------------------------------------------------------------------------

TEST_CASE("attack move: one state 0x21 marches, fights with a machine of its own and marches on; the order's command source comes back after the fight")
{
	ParityWorld w;
	w.combat().setAutoAcquireEnabled(true);
	Object *a = w.unit("Slasher", 'A', 105, 305);
	Object *v = w.unit("Dummy", 'B', 305, 325);
	w.frames(2);
	const ObjectID vid = v->getID();
	AIUpdateInterface *ai = a->getAIUpdateInterface();
	const Coord3D goal{ 605.0f, 305.0f, 0.0f };
	REQUIRE(ai->aiAttackMoveToPosition(goal, CMD_FROM_PLAYER));
	REQUIRE(ai->currentStateId() == AI_ATTACK_MOVE_TO);
	CHECK_FALSE(ai->isAttacking());
	bool fought = false;
	for (int f = 0; f < 400 && w.byId(vid); ++f)
	{
		w.frames(1);
		if (!w.byId(vid))
		{
			break;
		}
		CHECK(ai->currentStateId() == AI_ATTACK_MOVE_TO); // the fight is inside the state: the unit's own machine never leaves it
		if (ai->isAttacking())
		{
			fought = true;
			REQUIRE(ai->attackMoveState()->attackMachine());
			CHECK(ai->attackMoveState()->attackMachine()->currentStateId() == (unsigned)AI_ATTACK_OBJECT);
			CHECK(ai->attackMoveState()->attackMachine()->goalObjectID() == vid);
			CHECK(ai->lastCommandSource() == CMD_FROM_AI);
			CHECK(ai->victimAutoAcquired()); // AI + 0x3C7
			CHECK(ai->stateMachine().goalObjectID() == INVALID_ID);
		}
	}
	CHECK(fought);
	REQUIRE(w.byId(vid) == nullptr);
	w.runUntil([&] { return !ai->isAttacking(); }, 60);
	CHECK(ai->currentStateId() == AI_ATTACK_MOVE_TO);
	CHECK(ai->lastCommandSource() == CMD_FROM_PLAYER); // + 0x50
	CHECK(ai->stateMachine().goalPosition().x == goal.x);
	w.runUntil([&] { return !ai->attackMoveActive(); }, 400);
	CHECK(ai->currentStateId() == (unsigned)AI_IDLE);
	CHECK(movetest::dist2d(*a->getPosition(), goal) < 15.0f); // tolerance: the walker's arrival distance (test_combat_ai.cpp)
}

TEST_CASE("attack: a unit that attacks a structure of its own accord turns on a unit near it (RW 0x668D8E, BFME2 0x6697FC); one ordered by its player does not")
{
	for (const CommandSourceType source : { CMD_FROM_AI, CMD_FROM_SCRIPT, CMD_FROM_PLAYER })
	{
		CAPTURE((int)source);
		ParityWorld w;
		w.combat().setAutoAcquireEnabled(true);
		w.playerOf('A')->setPlayerType(PLAYER_COMPUTER, false);
		Object *a = w.unit("ParityArcher", 'A', 105, 305);
		Object *hall = w.unit("ParityHall", 'B', 255, 305);
		w.frames(2);
		AIUpdateInterface *ai = a->getAIUpdateInterface();
		REQUIRE(ai->aiAttackObject(hall, source));
		w.frames(30);
		REQUIRE(ai->stateMachine().goalObjectID() == hall->getID()); // no unit near: it stays at the structure
		const Object *post = w.unit("ParityPost", 'B', 145, 355); // nearer than the hall
		// it looks when the frame and its id agree modulo two seconds, then the mood check's own clock must be due
		w.runUntil([&] { return ai->stateMachine().goalObjectID() == post->getID(); }, 100);
		const bool turned = ai->stateMachine().goalObjectID() == post->getID();
		CHECK(turned == (source == CMD_FROM_AI));
		CHECK(ai->isAttacking());
		if (turned)
		{
			w.runUntil([&] { return post->getBodyModule()->getHealth() < 100000.0f; }, 60);
			CHECK(post->getBodyModule()->getHealth() == 99992.0f); // the first arrow: 8 of PIERCE 80%
		}
	}
}

TEST_CASE("attack move: a march that fights a structure turns on a unit near it, whoever gave the order (RW 0x668DFB: state 0x21)")
{
	ParityWorld w;
	w.combat().setAutoAcquireEnabled(true);
	w.playerOf('A')->setPlayerType(PLAYER_COMPUTER, false);
	Object *a = w.unit("ParityArcher", 'A', 105, 305);
	Object *hall = w.unit("ParityHall", 'B', 255, 305);
	w.frames(2);
	AIUpdateInterface *ai = a->getAIUpdateInterface();
	REQUIRE(ai->aiAttackMoveToPosition(Coord3D{ 805.0f, 305.0f, 0.0f }, CMD_FROM_PLAYER));
	const auto fights = [&](const Object *o) {
		const AIAttackMoveToState *march = ai->attackMoveState();
		return march && march->attackMachine() && ai->isAttacking() && march->attackMachine()->goalObjectID() == o->getID();
	};
	w.runUntil([&] { return fights(hall); }, 100);
	REQUIRE(fights(hall));
	const Object *post = w.unit("ParityPost", 'B', 145, 355); // nearer than the hall
	w.runUntil([&] { return fights(post); }, 100);
	CHECK(fights(post));
	CHECK(ai->currentStateId() == AI_ATTACK_MOVE_TO);
}

TEST_CASE("attack move: a goal moved more than 5 away is put back (RW 0x7558E4 .. 0x755969); a nearer one stays")
{
	for (const float moved : { 4.0f, 40.0f })
	{
		CAPTURE(moved);
		ParityWorld w;
		Object *a = w.unit("ParityArcher", 'A', 105, 305);
		w.frames(2);
		AIUpdateInterface *ai = a->getAIUpdateInterface();
		const Coord3D goal{ 805.0f, 305.0f, 0.0f };
		REQUIRE(ai->aiAttackMoveToPosition(goal, CMD_FROM_PLAYER));
		w.frames(3);
		ai->stateMachine().setGoalPosition(Coord3D{ goal.x, goal.y + moved, 0.0f });
		w.frames(1);
		const float expected = moved == 40.0f ? goal.y : goal.y + moved;
		CHECK(ai->stateMachine().goalPosition().y == expected);
		CHECK(ai->attackMoveActive());
	}
}

TEST_CASE("attack move: the order with a final angle (AI command 0x51) ends facing it")
{
	ParityWorld w;
	Object *a = w.unit("ParityArcher", 'A', 105, 305);
	w.frames(2);
	AIUpdateInterface *ai = a->getAIUpdateInterface();
	REQUIRE(ai->aiAttackMoveToPositionAndFaceDirection(Coord3D{ 305.0f, 305.0f, 0.0f }, 1.5f, CMD_FROM_PLAYER));
	CHECK(ai->currentStateId() == AI_ATTACK_MOVE_TO);
	CHECK(ai->stateMachine().haveGoalAngle());
	w.runUntil([&] { return !ai->attackMoveActive(); }, 300);
	REQUIRE(ai->currentStateId() == (unsigned)AI_IDLE);
	CHECK(std::fabs(a->getOrientation() - 1.5f) < 0.02f); // tolerance: the turn ends within the locomotor's own rate
}

TEST_CASE("attack move: a fight inside the attack-move survives a save and a load, and every later frame hashes the same")
{
	std::vector<std::uint8_t> bytes;
	std::vector<std::uint32_t> continuous;
	std::uint32_t saved = 0;
	ObjectID id = INVALID_ID;
	{
		ParityWorld w;
		w.combat().setAutoAcquireEnabled(true);
		Object *a = w.unit("Slasher", 'A', 105, 305);
		w.unit("Dummy", 'B', 305, 325);
		w.frames(2);
		id = a->getID();
		AIUpdateInterface *ai = a->getAIUpdateInterface();
		REQUIRE(ai->aiAttackMoveToPosition(Coord3D{ 605.0f, 305.0f, 0.0f }, CMD_FROM_PLAYER));
		w.runUntil([&] { return ai->isAttacking(); }, 200);
		REQUIRE(ai->isAttacking());
		w.frames(4);
		REQUIRE(ai->isAttacking());
		std::string error;
		REQUIRE_MESSAGE(w.logic->saveSnapshot(bytes, &error), error);
		saved = w.hash();
		for (int f = 0; f < 150; ++f)
		{
			w.frames(1);
			continuous.push_back(w.hash());
		}
	}
	ParityWorld w;
	w.frames(1);
	std::string error;
	REQUIRE_MESSAGE(w.logic->loadSnapshot(bytes, &error), error);
	CHECK(w.hash() == saved);
	AIUpdateInterface *ai = w.byId(id)->getAIUpdateInterface();
	REQUIRE(ai->attackMoveState());
	CHECK(ai->isAttacking());
	for (size_t f = 0; f < continuous.size(); ++f)
	{
		w.frames(1);
		CAPTURE(f);
		REQUIRE(w.hash() == continuous[f]);
	}
}

TEST_CASE("attack move: a march that ends 80 or more from its goal sleeps 15 frames and starts again, five times (RW 0x7559CD .. 0x755A18); the sleep is saved")
{
	std::vector<std::uint8_t> bytes;
	std::vector<std::uint32_t> continuous;
	std::uint32_t saved = 0;
	ObjectID id = INVALID_ID;
	{
		ParityWorld w;
		cliffRing(w);
		Object *a = w.unit("ParityArcher", 'A', 200, 500);
		id = a->getID();
		w.frames(4);
		AIUpdateInterface *ai = a->getAIUpdateInterface();
		REQUIRE(ai->aiAttackMoveToPosition(Coord3D{ 705.0f, 505.0f, 0.0f }, CMD_FROM_PLAYER)); // outside the ring
		std::vector<std::pair<int, unsigned>> sleeps; // the retries left, and how long each sleep is
		for (int f = 0; f < 200 && ai->attackMoveActive(); ++f)
		{
			const AIAttackMoveToState *march = ai->attackMoveState();
			if (sleeps.empty() ? march->retries() < AIAttackMoveToState::kRetries : march->retries() < sleeps.back().first)
			{
				sleeps.emplace_back(march->retries(), march->sleepUntil() - w.logic->getFrame());
				if (march->retries() == 3)
				{
					std::string error;
					REQUIRE_MESSAGE(w.logic->saveSnapshot(bytes, &error), error);
					saved = w.hash();
				}
			}
			w.frames(1);
			if (!bytes.empty())
			{
				continuous.push_back(w.hash());
			}
		}
		CHECK(sleeps == std::vector<std::pair<int, unsigned>>{ { 4, 15u }, { 3, 15u }, { 2, 15u }, { 1, 15u }, { 0, 15u } });
		CHECK(ai->currentStateId() == (unsigned)AI_IDLE);
	}
	REQUIRE_FALSE(bytes.empty());
	ParityWorld w;
	cliffRing(w);
	w.frames(1);
	std::string error;
	REQUIRE_MESSAGE(w.logic->loadSnapshot(bytes, &error), error);
	CHECK(w.hash() == saved);
	REQUIRE(w.byId(id)->getAIUpdateInterface()->attackMoveState());
	CHECK(w.byId(id)->getAIUpdateInterface()->attackMoveState()->retries() == 3);
	for (size_t f = 0; f < continuous.size(); ++f)
	{
		w.frames(1);
		CAPTURE(f);
		REQUIRE(w.hash() == continuous[f]);
	}
}

TEST_CASE("attack move: a computer player's ALERT unit turns a plain move into an attack-move (RW 0x755572, the mood's move adjustment bit 4)")
{
	for (const bool computer : { true, false })
	{
		CAPTURE(computer);
		ParityWorld w;
		w.playerOf('A')->setPlayerType(computer ? PLAYER_COMPUTER : PLAYER_HUMAN, false);
		Object *a = w.unit("ParityArcher", 'A', 105, 305);
		w.frames(2);
		AIUpdateInterface *ai = a->getAIUpdateInterface();
		ai->setAttitude(1); // ALERT
		ai->aiMoveToPosition(Coord3D{ 805.0f, 305.0f, 0.0f }, CMD_FROM_SCRIPT);
		REQUIRE(ai->currentStateId() == (unsigned)AI_MOVE_TO);
		w.frames(1);
		CHECK(ai->currentStateId() == (computer ? AI_ATTACK_MOVE_TO : (unsigned)AI_MOVE_TO));
		if (computer)
		{
			CHECK(ai->lastCommandSource() == CMD_FROM_AI);
		}
	}
}

// ---- the ability approach ----------------------------------------------------------------------------------------------------------------

TEST_CASE("ability approach: AI commands 0x47 and 0x48 run the state 0x3F to a target that can be reached")
{
	for (const bool object : { false, true })
	{
		CAPTURE(object);
		ParityWorld w;
		Object *a = w.unit("ParityArcher", 'A', 205, 505);
		Object *v = w.unit("ParityPost", 'B', 505, 505);
		w.frames(2);
		AIUpdateInterface *ai = a->getAIUpdateInterface();
		if (object)
		{
			ai->aiApproachObject(v, CMD_FROM_AI);
		}
		else
		{
			ai->aiApproachPosition(Coord3D{ 405.0f, 605.0f, 0.0f }, CMD_FROM_AI);
		}
		REQUIRE(ai->currentStateId() == AI_ABILITY_APPROACH);
		w.runUntil([&] { return ai->currentStateId() == (unsigned)AI_IDLE; }, 300);
		CHECK(ai->currentStateId() == (unsigned)AI_IDLE);
		const float left = movetest::dist2d(*a->getPosition(), object ? *v->getPosition() : Coord3D{ 405.0f, 605.0f, 0.0f });
		CHECK(left < (object ? 40.0f : 15.0f)); // tolerance: the walker's arrival distance, and for the object the cells it stands on
	}
}

TEST_CASE("ability approach: a target without a way to it holds the unit ten seconds, then the order fails (RW 0x749344 / 0x74943C)")
{
	ParityWorld w;
	cliffRing(w);
	Object *a = w.unit("ParityArcher", 'A', 200, 500);
	w.frames(4);
	const Coord3D start = *a->getPosition();
	AIUpdateInterface *ai = a->getAIUpdateInterface();
	ai->aiApproachPosition(Coord3D{ 705.0f, 505.0f, 0.0f }, CMD_FROM_AI);
	REQUIRE(ai->currentStateId() == AI_ABILITY_APPROACH);
	const UnsignedInt asked = w.logic->getFrame();
	const auto *state = dynamic_cast<const AIAbilityApproachState *>(ai->stateMachine().currentState());
	REQUIRE(state);
	w.runUntil([&] { return state->unreachable(); }, 5);
	REQUIRE(state->unreachable());
	const UnsignedInt giveUp = state->giveUpFrame();
	CHECK(giveUp == asked + 50u); // 10 x LOGICFRAMES_PER_SECOND
	int frames = 0;
	while (ai->currentStateId() == AI_ABILITY_APPROACH && frames < 80)
	{
		CHECK_FALSE(a->testModelCondition(AIUpdateInterface::modelConditionBit("MOVING")));
		w.frames(1);
		++frames;
	}
	CHECK(ai->currentStateId() == (unsigned)AI_IDLE);
	CHECK(w.logic->getFrame() == giveUp + 1u); // the first update past the give-up frame fails (RW 0x74943C: later than, not at)
	CHECK(a->getPosition()->x == start.x);
	CHECK(a->getPosition()->y == start.y);
}

TEST_CASE("ability approach: the give-up frame and the unreachable flag survive a save and a load")
{
	std::vector<std::uint8_t> bytes;
	std::vector<std::uint32_t> continuous;
	std::uint32_t saved = 0;
	ObjectID id = INVALID_ID;
	{
		ParityWorld w;
		cliffRing(w);
		Object *a = w.unit("ParityArcher", 'A', 200, 500);
		id = a->getID();
		w.frames(4);
		a->getAIUpdateInterface()->aiApproachPosition(Coord3D{ 705.0f, 505.0f, 0.0f }, CMD_FROM_AI);
		w.frames(10);
		REQUIRE(a->getAIUpdateInterface()->currentStateId() == AI_ABILITY_APPROACH);
		std::string error;
		REQUIRE_MESSAGE(w.logic->saveSnapshot(bytes, &error), error);
		saved = w.hash();
		for (int f = 0; f < 60; ++f)
		{
			w.frames(1);
			continuous.push_back(w.hash());
		}
	}
	ParityWorld w;
	cliffRing(w);
	w.frames(1);
	std::string error;
	REQUIRE_MESSAGE(w.logic->loadSnapshot(bytes, &error), error);
	CHECK(w.hash() == saved);
	const auto *state = dynamic_cast<const AIAbilityApproachState *>(w.byId(id)->getAIUpdateInterface()->stateMachine().currentState());
	REQUIRE(state);
	CHECK(state->unreachable());
	for (size_t f = 0; f < continuous.size(); ++f)
	{
		w.frames(1);
		CAPTURE(f);
		REQUIRE(w.hash() == continuous[f]);
	}
}

// ---- can it attack ------------------------------------------------------------------------------------------------------------------------

TEST_CASE("attack ability: the four answers of RW 0x68D6A6")
{
	ParityWorld w;
	Object *archer = w.unit("ParityArcher", 'A', 205, 505);
	Object *tower = w.unit("ParityTower", 'A', 205, 605);
	Object *near = w.unit("ParityPost", 'B', 305, 505);
	Object *far = w.unit("ParityPost", 'B', 805, 505);
	Object *friendly = w.unit("ParityPost", 'A', 205, 405);
	Object *unarmed = w.unit("Dummy", 'A', 105, 505);
	w.frames(2);
	const auto ask = [](const Object *self, const Object *target, unsigned type, CommandSourceType source) { return (int)ObjectWeapons::ableToAttackObject(*self, type, target, source); };
	CHECK(ask(archer, nullptr, ATTACK_NEW_TARGET, CMD_FROM_PLAYER) == (int)ATTACKRESULT_NOT_POSSIBLE);
	CHECK(ask(archer, archer, ATTACK_NEW_TARGET, CMD_FROM_PLAYER) == (int)ATTACKRESULT_NOT_POSSIBLE);
	CHECK(ask(archer, near, ATTACK_NEW_TARGET, CMD_FROM_PLAYER) == (int)ATTACKRESULT_POSSIBLE);
	CHECK(ask(archer, far, ATTACK_NEW_TARGET, CMD_FROM_PLAYER) == (int)ATTACKRESULT_POSSIBLE_AFTER_MOVING);
	CHECK(ask(tower, near, ATTACK_NEW_TARGET, CMD_FROM_PLAYER) == (int)ATTACKRESULT_POSSIBLE);
	CHECK(ask(tower, far, ATTACK_NEW_TARGET, CMD_FROM_PLAYER) == (int)ATTACKRESULT_INVALID_SHOT); // it cannot come nearer (RW 0x6C8880)
	CHECK(ask(unarmed, near, ATTACK_NEW_TARGET, CMD_FROM_PLAYER) == (int)ATTACKRESULT_NOT_POSSIBLE); // no weapon set at all
	// a friend: a player's plain order is refused, a forced one and the AI's own question are not (RW 0x6C937B)
	CHECK(ask(archer, friendly, ATTACK_NEW_TARGET, CMD_FROM_PLAYER) == (int)ATTACKRESULT_NOT_POSSIBLE);
	CHECK(ask(archer, friendly, ATTACK_FORCED, CMD_FROM_PLAYER) == (int)ATTACKRESULT_POSSIBLE);
	CHECK(ask(archer, friendly, ATTACK_NEW_TARGET, CMD_FROM_AI) == (int)ATTACKRESULT_POSSIBLE);
	// UNATTACKABLE, and NO_ATTACK_FROM_AI for the AI alone
	near->setStatus((unsigned)CombatNames::statuses().noAttackFromAI, true);
	CHECK(ask(archer, near, ATTACK_NEW_TARGET, CMD_FROM_AI) == (int)ATTACKRESULT_NOT_POSSIBLE);
	CHECK(ask(archer, near, ATTACK_NEW_TARGET, CMD_FROM_PLAYER) == (int)ATTACKRESULT_POSSIBLE);
	near->setStatus((unsigned)CombatNames::statuses().unattackable, true);
	CHECK(ask(archer, near, ATTACK_FORCED, CMD_FROM_PLAYER) == (int)ATTACKRESULT_NOT_POSSIBLE);
}

TEST_CASE("attack ability: a battalion answers through its first member, the horde object's own weapon only when asked for (RW 0x68D719)")
{
	ParityWorld w;
	Object *horde = w.unit("ArcherHorde", 'A', 305, 505);
	w.frames(4);
	const std::vector<Object *> men = w.membersOf(horde);
	REQUIRE(men.size() == 6);
	Object *v = w.unit("ParityPost", 'B', 605, 505);
	w.frames(1);
	// the bow reaches 200, the battalion's own range finder 150; the target stands between the two reaches of the battalion's middle and of its front man
	const Coord3D place{ men.front()->getPosition()->x + 190.0f, men.front()->getPosition()->y, 0.0f };
	v->setPosition(&place);
	CHECK((int)ObjectWeapons::ableToAttackObject(*men.front(), ATTACK_NEW_TARGET, v, CMD_FROM_PLAYER) == (int)ATTACKRESULT_POSSIBLE);
	CHECK((int)ObjectWeapons::ableToAttackObject(*horde, ATTACK_NEW_TARGET, v, CMD_FROM_PLAYER) == (int)ATTACKRESULT_POSSIBLE);
	CHECK((int)ObjectWeapons::ableToAttackObject(*horde, ATTACK_BY_THE_HORDE_ITSELF, v, CMD_FROM_PLAYER) == (int)ATTACKRESULT_POSSIBLE_AFTER_MOVING);
}

// ---- the weapon's range ------------------------------------------------------------------------------------------------------------------

TEST_CASE("weapon range: a BOX is as far as its side, not its bounding circle (RW 0x6CC193 -> 0x68F430); too close is a matter of the circles (RW 0x66352C)")
{
	ParityWorld w;
	// the hall lies along x: 60 to each end, 10 to each side, bounding circle sqrt(60^2 + 10^2) = 60.83
	Object *hall = w.unit("ParityHall", 'B', 505, 505);
	Object *archer = w.unit("ParityArcher", 'A', 505, 205);
	Object *longArcher = w.unit("ParityLongArcher", 'A', 505, 205);
	w.frames(2);
	const Coord3D middle = *hall->getPosition();
	const auto inRange = [&](Object *o, float below) {
		const Coord3D at{ middle.x, middle.y - below, 0.0f };
		o->setPosition(&at);
		return o->getWeapons()->isWithinAttackRange(*hall);
	};
	// from below: the reach 200 - 2.5 (RW 0x6C9F5B), the archer's radius 8 and the half width 10 make 215.5
	CHECK(inRange(archer, 215.0f));
	CHECK_FALSE(inRange(archer, 216.0f));
	CHECK_FALSE(inRange(archer, 260.0f)); // the bounding circles would be 191.2 apart
	// the same query's minimum takes the side too: 60 - 2.5 + 8 + 10 = 75.5
	CHECK_FALSE(inRange(longArcher, 75.0f));
	CHECK(inRange(longArcher, 76.0f));
	// "too close" (RW 0x6CA83B) asks the circles: 60 - 2.5 + 8 + 60.83 = 126.33 between the centres
	const auto tooClose = [&](float below) {
		const Coord3D at{ middle.x, middle.y - below, 0.0f };
		longArcher->setPosition(&at);
		return longArcher->getWeapons()->isTooClose(*hall);
	};
	CHECK(tooClose(126.0f));
	CHECK_FALSE(tooClose(127.0f));
	// the point form asks the same from another place than the object's own
	CHECK(CombatQueries::boxDistanceSquared2D(*hall, middle, *archer, Coord3D{ middle.x, middle.y - 118.0f, 0.0f }) == 10000.0f);
}

TEST_CASE("firing tracker: the battalion shot at is given once (RW 0x8E2E0A)")
{
	ParityWorld w;
	Object *archer = w.unit("ParityArcher", 'A', 205, 505);
	Object *horde = w.unit("SwordHorde", 'B', 405, 505);
	w.frames(4);
	Object *man = w.membersOf(horde).front();
	FiringTracker &t = archer->getWeapons()->firingTracker();
	CHECK(t.takeAuxiliaryID() == 0u);
	const Coord3D near{ man->getPosition()->x - 100.0f, man->getPosition()->y, 0.0f };
	archer->setPosition(&near);
	REQUIRE(archer->getAIUpdateInterface()->aiForceAttackObject(man, CMD_FROM_PLAYER));
	w.runUntil([&] { return t.auxiliaryID() != 0u; }, 20);
	CHECK(t.takeAuxiliaryID() == horde->getID());
	CHECK(t.takeAuxiliaryID() == 0u);
}

// ---- following a path --------------------------------------------------------------------------------------------------------------------

TEST_CASE("follow path: nodes less than 10 from the unit are passed at an arrival (RW 0x74FA7F)")
{
	ParityWorld w;
	Object *a = w.unit("ParityArcher", 'A', 105, 305);
	w.frames(2);
	AIUpdateInterface *ai = a->getAIUpdateInterface();
	// the walk (11 a frame) arrives at the first node from x = 193: the second is 8 away and the third 5, so the march goes straight on to the fourth
	const std::vector<Coord3D> path{ { 205.0f, 305.0f, 0.0f }, { 201.0f, 305.0f, 0.0f }, { 198.0f, 305.0f, 0.0f }, { 405.0f, 305.0f, 0.0f } };
	ai->aiFollowPath(path, nullptr, CMD_FROM_PLAYER, false);
	REQUIRE(ai->currentStateId() == (unsigned)AI_FOLLOW_PATH);
	std::vector<int> nodes{ ai->currentGoalPathIndex() };
	for (int f = 0; f < 200 && ai->currentStateId() == (unsigned)AI_FOLLOW_PATH; ++f)
	{
		w.frames(1);
		if (ai->currentGoalPathIndex() != nodes.back())
		{
			nodes.push_back(ai->currentGoalPathIndex());
		}
	}
	std::string order;
	for (int n : nodes)
	{
		order += std::to_string(n) + " ";
	}
	CHECK(order == "0 3 -1 ");
	CHECK(movetest::dist2d(*a->getPosition(), path.back()) < 15.0f); // tolerance: the walker's arrival distance
}

TEST_CASE("battalion: a man cut off from his place by a cliff keeps the one path around it until he is past it (RW 0x66CC8C .. 0x66CCD0)")
{
	ParityWorld w;
	Object *horde = w.unit("SwordHorde", 'A', 505, 505);
	w.frames(8);
	const std::vector<Object *> men = w.membersOf(horde);
	REQUIRE(men.size() == 6);
	Object *man = men.front();
	const Coord3D place = *man->getPosition();
	// a cliff of one cell in x and 140 in y, 40 west of his place; he is put 40 west of it, level with its middle
	const int wallX = (int)(place.x / 10.0f) - 4, wallY = (int)(place.y / 10.0f);
	for (int y = wallY - 7; y <= wallY + 6; ++y)
	{
		w.terrain.cliff.insert({ wallX, y });
	}
	w.buildMap();
	const Coord3D cut{ place.x - 80.0f, place.y, 0.0f };
	man->setPosition(&cut);
	const AIMover &mover = man->getAIUpdateInterface()->mover();
	// the refused straight step replaces the path alone: the goal stays EXPLICIT_WITH_PATH (type 4), so the battalion's next order (RW 0x662934) leaves the path in place.
	// A goal cleared with the path had him look for a new one in every frame
	const Path *kept = nullptr;
	int paths = 0, framesOnPath = 0, frames = 0;
	while (frames < 200 && movetest::dist2d(*man->getPosition(), place) > 2.3f) // tolerance: the snap threshold of a member's place
	{
		w.frames(1);
		++frames;
		if (mover.path())
		{
			CHECK(mover.goalType() == AIGOAL_EXPLICIT_WITH_PATH);
			paths += mover.path() != kept;
			kept = mover.path();
			++framesOnPath;
		}
	}
	CHECK(paths == 1);
	CHECK(framesOnPath == 16);
	CHECK(frames == 23);
}

TEST_CASE("follow path: the retries and the destination flag are saved; a version 1 state loads with the constructor's ten and true")
{
	ParityWorld w;
	Object *a = w.unit("ParityArcher", 'A', 105, 305);
	w.frames(2);
	AIUpdateInterface *ai = a->getAIUpdateInterface();
	ai->aiFollowPath({ { 205.0f, 305.0f, 0.0f }, { 405.0f, 305.0f, 0.0f } }, nullptr, CMD_FROM_PLAYER, false);
	w.frames(2);
	AIState *state = ai->stateMachine().currentState();
	REQUIRE(state->id() == (unsigned)AI_FOLLOW_PATH);
	XferSave saved;
	state->xfer(saved);
	// version 2's tail: ten retries, no destination adjustment in the middle of a path
	const std::vector<std::uint8_t> tail(saved.data().end() - 5, saved.data().end());
	CHECK(tail == std::vector<std::uint8_t>{ 10, 0, 0, 0, 0 });
	std::vector<std::uint8_t> older = saved.data();
	older.resize(older.size() - 5);
	REQUIRE(older[0] == 2); // xferVersion's byte
	older[0] = 1;
	XferLoad load(older);
	state->xfer(load);
	XferSave again;
	state->xfer(again);
	CHECK(std::vector<std::uint8_t>(again.data().end() - 5, again.data().end()) == std::vector<std::uint8_t>{ 10, 0, 0, 0, 1 });
}

// ---- standing idle -----------------------------------------------------------------------------------------------------------------------

TEST_CASE("idle: HUNT_WHEN_IDLE sends the unit hunting (RW 0x755463); a battalion's melee fighter waits frame by frame (RW 0x755481)")
{
	{
		ParityWorld w;
		w.combat().setAutoAcquireEnabled(true);
		Object *a = w.unit("ParityArcher", 'A', 205, 505);
		w.frames(2);
		a->setStatus((unsigned)CombatNames::status("HUNT_WHEN_IDLE"), true);
		w.frames(25); // longer than the longest idle sleep (10 + 10 frames)
		CHECK(a->getAIUpdateInterface()->currentStateId() == (unsigned)AI_HUNT);
	}
	{
		// the same swordsman next to an enemy: on its own it attacks, as a HORDE_MEMBER it leaves that to its battalion
		for (const bool member : { false, true })
		{
			CAPTURE(member);
			ParityWorld w;
			w.combat().setAutoAcquireEnabled(true);
			Object *a = w.unit("Swordsman", 'A', 205, 505);
			a->setStatus((unsigned)CombatNames::statuses().hordeMember, member);
			w.unit("ParityPost", 'B', 265, 505);
			bool attacked = false;
			for (int f = 0; f < 40; ++f)
			{
				w.frames(1);
				attacked = attacked || a->getAIUpdateInterface()->isAttacking();
			}
			CHECK(attacked == !member);
		}
	}
	{
		// without an enemy the lone one sleeps between its looks around, the member is called in every frame
		for (const bool member : { false, true })
		{
			CAPTURE(member);
			ParityWorld w;
			w.combat().setAutoAcquireEnabled(true);
			Object *a = w.unit("Swordsman", 'A', 205, 505);
			a->setStatus((unsigned)CombatNames::statuses().hordeMember, member);
			w.frames(25); // past the first sleep
			int sleeps = 0;
			for (int f = 0; f < 40; ++f)
			{
				w.frames(1);
				sleeps += a->getAIUpdateInterface()->friend_getNextCallFrame() > w.logic->getFrame() + 1u;
			}
			CHECK(sleeps == (member ? 0 : 20));
		}
	}
}

// ---- saves of older builds ---------------------------------------------------------------------------------------------------------------

TEST_CASE("older saves: an attack saved with the machine that started at Pursue loads, and the attack starts again")
{
	// AIAttackState version 2 as the builds before this one wrote it: its fields, then a generic machine of the five states 0x64 .. 0x68 with 0x64 as its default
	ParityWorld w;
	Object *a = w.unit("ParityArcher", 'A', 205, 505);
	Object *v = w.unit("ParityPost", 'B', 305, 505);
	w.frames(2);
	AIUpdateInterface *ai = a->getAIUpdateInterface();
	REQUIRE(ai->aiAttackObject(v, CMD_FROM_PLAYER));
	w.frames(3);
	AIAttackState *att = dynamic_cast<AIAttackState *>(ai->stateMachine().currentState());
	REQUIRE(att);
	struct NoFields : AIState
	{
		explicit NoFields(AIStateMachine &m) : AIState(m, "AIAttackPursueTargetState") {}
		StateReturnType update() override { return STATE_SUCCESS; }
		void xfer(Xfer &x) override { xferNoFields(x); }
	};
	AIStateMachine older(*ai, "AIAttackMachine");
	older.defineState(ATTACK_PURSUE, std::make_unique<NoFields>(older), ATTACK_APPROACH, ATTACK_APPROACH);
	older.defineState(ATTACK_APPROACH, std::make_unique<AIAttackApproachState>(older, att, true), ATTACK_AIM, MACHINE_DONE_FAILURE);
	older.defineState(ATTACK_AIM, std::make_unique<AIAttackAimState>(older, att), ATTACK_FIRE, MACHINE_DONE_FAILURE);
	older.defineState(ATTACK_FIRE, std::make_unique<AIAttackFireState>(older, att), ATTACK_WAIT, ATTACK_APPROACH);
	older.defineState(ATTACK_WAIT, std::make_unique<AIWaitUntilFinishedFiringState>(older), ATTACK_AIM, MACHINE_DONE_FAILURE);
	older.setGoalObject(v->getID());
	XferSave saved;
	XferVersion version{ 1, 2 };
	saved.xferVersion(version);
	Coord3D where = *v->getPosition();
	AIXfer::coord(saved, where);
	unsigned team = v->getTeam()->getID();
	saved.xferUnsignedInt(&team);
	int locked = -1;
	saved.xferInt(&locked);
	unsigned shots = 3;
	saved.xferUnsignedInt(&shots);
	bool melee = false, enemy = true;
	saved.xferBool(&melee);
	saved.xferBool(&enemy);
	std::int32_t made = AIAttackState::MADE_GENERIC;
	saved.xferInt(&made);
	older.xfer(saved);

	XferLoad load(saved.data());
	att->xfer(load);
	CHECK(load.atEnd()); // every byte was read
	CHECK(att->shotsFired() == 3u);
	REQUIRE(att->attackMachine());
	CHECK(att->attackMachine()->currentState() == nullptr);
	CHECK(att->attackMachine()->goalObjectID() == v->getID());
	const float before = w.health(v);
	w.frames(6);
	CHECK(attackOf(a) == att);
	CHECK(w.health(v) == before - 16.0f); // it aims and shoots again: two arrows in six frames
}

TEST_CASE("older saves: an attack-move saved as a flag and a goal of the AI module is given again at the unit's next update, unless an order comes first")
{
	for (const bool ordered : { false, true })
	{
		CAPTURE(ordered);
		ParityWorld w;
		Object *a = w.unit("ParityArcher", 'A', 105, 305);
		w.frames(2);
		AIUpdateInterface *ai = a->getAIUpdateInterface();
		ai->aiMoveToPosition(Coord3D{ 805.0f, 305.0f, 0.0f }, CMD_FROM_PLAYER); // an older build's march was the plain move state
		w.frames(2);
		ai->setCanPathThroughUnits(true);
		XferSave plain;
		ai->xferAIState(plain);
		ai->setCanPathThroughUnits(false);
		// the block's head: the version byte, 19 condition words, the command source, 4 object ids, path-through-units, the older flag, the attitude, two
		// bools, two cower times, the older goal. A new save has the flag and the goal empty
		static constexpr size_t kThroughUnits = 1 + 19 * 4 + 4 + 4 * 4, kFlag = kThroughUnits + 1, kGoal = kFlag + 1 + 4 + 2 + 2 * 4;
		std::vector<std::uint8_t> bytes = plain.data();
		REQUIRE(bytes[kThroughUnits] == 1);
		REQUIRE(bytes[kFlag] == 0);
		REQUIRE(std::vector<std::uint8_t>(bytes.begin() + kGoal, bytes.begin() + kGoal + 12) == std::vector<std::uint8_t>(12, 0));
		bytes[kThroughUnits] = 0;
		bytes[kFlag] = 1;
		const float goal[3] = { 805.0f, 405.0f, 0.0f };
		std::memcpy(&bytes[kGoal], goal, sizeof goal);
		XferLoad load(bytes);
		ai->xferAIState(load);
		CHECK(ai->currentStateId() == (unsigned)AI_MOVE_TO);
		if (ordered)
		{
			ai->aiMoveToPosition(Coord3D{ 105.0f, 505.0f, 0.0f }, CMD_FROM_PLAYER);
		}
		w.frames(1);
		CHECK(ai->attackMoveActive() == !ordered);
		CHECK(ai->stateMachine().goalPosition().y == (ordered ? 505.0f : 405.0f));
	}
}

TEST_CASE("attack approach snapshot: LOCOMOTOR_FLAG_PRECISE_Z_POS survives Locomotor::xfer round-trip (RW 0x74E701 / 0x74A37F)")
{
	ParityWorld w;
	Object *a = w.unit("ParityArcher", 'A', 105, 305);
	w.frames(2);
	AIUpdateInterface *ai = a->getAIUpdateInterface();
	Locomotor *loco = ai->curLocomotor();
	REQUIRE(loco != nullptr);
	const unsigned before = loco->flags();
	const unsigned withPreciseZ = before | (unsigned)LOCOMOTOR_FLAG_PRECISE_Z_POS;
	loco->setFlags(withPreciseZ);
	XferSave saved;
	loco->xfer(saved);
	loco->setFlags(before);
	XferLoad loaded(saved.data());
	CHECK_NOTHROW(loco->xfer(loaded));
	CHECK(loaded.atEnd());
	CHECK(loco->flags() == withPreciseZ);
}

TEST_CASE("attack ability bits: ATTACK_CONTINUED (2) keeps contesting check while ATTACK_SKIP_CONTESTING_CHECK (8) skips it (RW 0x6C86AB / 0x741798 / 0x8DD243)")
{
	CHECK((unsigned)ATTACK_CONTINUED == 2u);
	CHECK((unsigned)ATTACK_SKIP_CONTESTING_CHECK == 8u);
	ParityWorld w;
	Object *a = w.unit("ParityArcher", 'A', 205, 505);
	Object *v = w.unit("ParityArcher", 'B', 305, 505);
	w.frames(2);
	a->setStatus((unsigned)CombatNames::status("CONTESTING_BUILDING"), true);
	CHECK(a->getWeapons()->ableToUseWeaponAgainst(ATTACK_CONTINUED, v, nullptr, CMD_FROM_PLAYER) == ATTACKRESULT_INVALID_SHOT);
	CHECK(a->getWeapons()->ableToUseWeaponAgainst(ATTACK_CONTINUED | ATTACK_FORCED, v, nullptr, CMD_FROM_PLAYER) == ATTACKRESULT_INVALID_SHOT);
	CHECK(a->getWeapons()->ableToUseWeaponAgainst(ATTACK_SKIP_CONTESTING_CHECK, v, nullptr, CMD_FROM_PLAYER) == ATTACKRESULT_POSSIBLE);
}
