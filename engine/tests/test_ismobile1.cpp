// OpenBFME. ISMOBILE-1 tests: every RotWK caller of Object::isMobile (RW 0x690E97 = GarrisonRules::isMobile: KindOf IMMOBILE, any DISABLED type but
// TEMPORARILY_BUSY alone, the STONED model condition, a DEPLOYED SIEGE_TOWER) uses the whole body: the team path orders (RW 0x66BB9D / 0x66BC68), the move to an
// object (RW 0x66B636), the follow path (RW 0x66BAC1), the move-away (RW 0x66DA5F), AIGroup::getCenter (RW 0x76EDA7) and the pathfinder's footprint test
// (RW 0x936B7D). Synthetic data, no retail files: every expected value follows from the cited RotWK rule.
#include "doctest.h"

#include "CombatTestUtil.h"

#include "GameLogic/AI/AIGarrisonStates.h"
#include "GameLogic/AI/AIGroup.h"
#include "GameLogic/AI/AIStateMachine.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/SimMath.h"

#include <functional>
#include <string>
#include <vector>

using namespace combattest;

namespace
{
// a siege tower (KindOf SIEGE_TOWER) that walks like the Dummy
const char kIsmObjects[] =
	"Object IsmTower\n"
	"  KindOf = SIEGE_TOWER VEHICLE SELECTABLE SCORE\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 8\n"
	"  GeometryMinorRadius = 8\n"
	"  GeometryHeight = 20\n"
	"  ArmorSet\n"
	"    Conditions = None\n"
	"    Armor = PlainArmor\n"
	"  End\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"  End\n"
	"  Behavior = PhysicsBehavior ModuleTag_Physics\n"
	"  End\n"
	"  Behavior = DestroyDie ModuleTag_Destroy\n"
	"  End\n"
	"  LocomotorSet\n"
	"    Locomotor = WalkerLoco\n"
	"    Condition = SET_NORMAL\n"
	"    Speed = 55\n"
	"  End\n"
	"End\n";

int stonedBit() { return CombatNames::modelCondition("STONED"); }
unsigned deployedBit() { return (unsigned)CombatNames::status("DEPLOYED"); }

// the conditions RW 0x690E97 tests, each set on a fresh unit and cleared again
struct Condition
{
	const char *name;
	const char *templ;
	std::function<void(Object &, UnsignedInt)> set;
	std::function<void(Object &)> clear;
};

std::vector<Condition> conditions()
{
	return {
		{ "stoned", "Dummy", [](Object &o, UnsignedInt) { o.setModelConditionState(stonedBit(), true); }, [](Object &o) { o.setModelConditionState(stonedBit(), false); } },
		{ "deployed siege tower", "IsmTower", [](Object &o, UnsignedInt) { o.setStatus(deployedBit(), true); }, [](Object &o) { o.setStatus(deployedBit(), false); } },
		{ "held", "Dummy", [](Object &o, UnsignedInt f) { o.setDisabled(DISABLED_HELD, f); }, [](Object &o) { o.clearDisabled(DISABLED_HELD); } },
		{ "script disabled", "Dummy", [](Object &o, UnsignedInt f) { o.setDisabled(DISABLED_SCRIPT_DISABLED, f); }, [](Object &o) { o.clearDisabled(DISABLED_SCRIPT_DISABLED); } },
	};
}

// one order each RotWK caller of RW 0x690E97 refuses for an immobile unit
struct Order
{
	const char *name;
	AIStateType state;
	std::function<void(AIUpdateInterface &, Object *other)> give;
};

std::vector<Order> orders()
{
	const std::vector<Coord3D> path{ Coord3D{ 600.0f, 300.0f, 0.0f } };
	return {
		{ "aiFollowPathAsTeam (RW 0x66BB9D)", AI_FOLLOW_PATH_AS_TEAM, [path](AIUpdateInterface &ai, Object *) { ai.aiFollowPathAsTeam(path, nullptr, 0.0f, CMD_FROM_SCRIPT); } },
		{ "aiFollowPathAsTeamAttack (RW 0x66BC68)", AI_FOLLOW_PATH_AS_TEAM_ATTACK, [path](AIUpdateInterface &ai, Object *) { ai.aiFollowPathAsTeamAttack(path, nullptr, 0.0f, CMD_FROM_SCRIPT); } },
		{ "aiMoveToObject (RW 0x66B636)", AI_MOVE_TO, [](AIUpdateInterface &ai, Object *other) { ai.aiMoveToObject(other, CMD_FROM_SCRIPT); } },
		{ "aiFollowPath (RW 0x66BAC1)", AI_FOLLOW_PATH, [path](AIUpdateInterface &ai, Object *) { ai.aiFollowPath(path, nullptr, CMD_FROM_SCRIPT, false); } },
	};
}
} // namespace

TEST_CASE("ismobile1 orders: an immobile unit (RW 0x690E97) refuses the team path, attack path, move-to-object and follow-path orders and stays put once freed")
{
	for (const Condition &c : conditions())
	{
		for (const Order &order : orders())
		{
			CAPTURE(c.name);
			CAPTURE(order.name);
			CombatWorld w(kIsmObjects);
			Object *u = w.unit(c.templ, 'A', 300, 300);
			Object *other = w.unit("Dummy", 'A', 600, 300);
			REQUIRE(u != nullptr);
			REQUIRE(other != nullptr);
			AIUpdateInterface *ai = u->getAIUpdateInterface();
			REQUIRE(ai != nullptr);
			REQUIRE(GarrisonRules::isMobile(*u));
			c.set(*u, w.logic->getFrame() + 100000u);
			REQUIRE_FALSE(GarrisonRules::isMobile(*u));
			const unsigned before = ai->stateMachine().currentStateId();
			order.give(*ai, other);
			CHECK(ai->stateMachine().currentStateId() == before); // nothing of the order lands: the machine is not even cleared
			c.clear(*u);
			REQUIRE(GarrisonRules::isMobile(*u));
			const Coord3D start = *u->getPosition();
			w.frames(60);
			CHECK(u->getPosition()->x == start.x);
			CHECK(u->getPosition()->y == start.y);
		}
	}
}

TEST_CASE("ismobile1 orders: a mobile unit, and one only TEMPORARILY_BUSY (RW 0x690EB4 .. 0x690ED0), takes each order")
{
	for (int busy = 0; busy < 2; ++busy)
	{
		for (const Order &order : orders())
		{
			CAPTURE(busy);
			CAPTURE(order.name);
			CombatWorld w(kIsmObjects);
			Object *u = w.unit("Dummy", 'A', 300, 300);
			Object *other = w.unit("Dummy", 'A', 600, 300);
			AIUpdateInterface *ai = u->getAIUpdateInterface();
			REQUIRE(ai != nullptr);
			if (busy)
			{
				u->setDisabled(DISABLED_TEMPORARILY_BUSY, w.logic->getFrame() + 100000u);
			}
			REQUIRE(GarrisonRules::isMobile(*u));
			order.give(*ai, other);
			CHECK(ai->stateMachine().currentStateId() == (unsigned)order.state);
		}
	}
}

TEST_CASE("ismobile1 move away: a stoned unit or a deployed siege tower asked to step aside (RW 0x66DA5F) does not take the request")
{
	for (const Condition &c : conditions())
	{
		CAPTURE(c.name);
		CombatWorld w(kIsmObjects);
		Object *u = w.unit(c.templ, 'A', 300, 300);
		Object *requester = w.unit("Dummy", 'A', 280, 300);
		AIUpdateInterface *ai = u->getAIUpdateInterface();
		REQUIRE(ai != nullptr);
		c.set(*u, w.logic->getFrame() + 100000u);
		const unsigned before = ai->stateMachine().currentStateId();
		ai->aiMoveAwayFromUnit(requester, *requester->getPosition(), CMD_FROM_AI);
		CHECK(ai->lastMoveAwayRequester() == INVALID_ID);
		CHECK(ai->stateMachine().currentStateId() == before);
	}
	// control: a mobile unit records the requester
	CombatWorld w(kIsmObjects);
	Object *u = w.unit("Dummy", 'A', 300, 300);
	Object *requester = w.unit("Dummy", 'A', 280, 300);
	u->getAIUpdateInterface()->aiMoveAwayFromUnit(requester, *requester->getPosition(), CMD_FROM_AI);
	CHECK(u->getAIUpdateInterface()->lastMoveAwayRequester() == requester->getID());
}

TEST_CASE("ismobile1 group centre: RW 0x76EDA7 leaves out a stoned, held or deployed member and scales the sums by 1.0f / count")
{
	CombatWorld w(kIsmObjects);
	Object *a = w.unit("Dummy", 'A', 100, 400);
	Object *b = w.unit("Dummy", 'A', 200, 400);
	Object *c = w.unit("Dummy", 'A', 301, 400);
	Object *stoned = w.unit("Dummy", 'A', 900, 900);
	Object *held = w.unit("Dummy", 'A', 950, 900);
	Object *tower = w.unit("IsmTower", 'A', 1000, 900);
	stoned->setModelConditionState(stonedBit(), true);
	held->setDisabled(DISABLED_HELD, w.logic->getFrame() + 100000u);
	tower->setStatus(deployedBit(), true);
	const std::vector<Object *> members{ a, stoned, b, held, c, tower };
	Coord3D center;
	REQUIRE(AIGroup::centerOf(members, center));
	const float sum = SimMath::addf32(SimMath::addf32(a->getPosition()->x, b->getPosition()->x), c->getPosition()->x);
	REQUIRE(sum == 601.0f);
	const float scale = SimMath::divf32(1.0f, 3.0f);
	CHECK(center.x == SimMath::mulf32(scale, sum)); // RW 0x76EE7B .. 0x76EE93: the reciprocal, then a multiply
	CHECK(center.x != SimMath::divf32(sum, 3.0f));  // (a plain divide rounds the other way here)
	CHECK(center.y == SimMath::mulf32(scale, SimMath::addf32(SimMath::addf32(a->getPosition()->y, b->getPosition()->y), c->getPosition()->y)));

	// none mobile: every member that is not held counts (the stoned one and the tower)
	const std::vector<Object *> still{ stoned, held, tower };
	REQUIRE(AIGroup::centerOf(still, center));
	CHECK(center.x == SimMath::mulf32(SimMath::divf32(1.0f, 2.0f), SimMath::addf32(stoned->getPosition()->x, tower->getPosition()->x)));

	// only held members: no member counts, 1 / 0 makes a NaN centre and the answer is false
	const std::vector<Object *> heldOnly{ held };
	CHECK_FALSE(AIGroup::centerOf(heldOnly, center));
	CHECK(center.x != center.x);
}

TEST_CASE("ismobile1 footprint: the pathfinder's mobile test (RW 0x936B7D at 0x936C3E) is the whole RW 0x690E97")
{
	CombatWorld w(kIsmObjects);
	Object *u = w.unit("Dummy", 'A', 300, 300);
	ObjectPathfindAdapter adapter(*w.logic->aiWorld(), *u);
	CHECK(adapter.isMobile());
	u->setDisabled(DISABLED_SCRIPT_DISABLED, w.logic->getFrame() + 100000u);
	CHECK_FALSE(adapter.isMobile());
	u->clearDisabled(DISABLED_SCRIPT_DISABLED);
	u->setModelConditionState(stonedBit(), true);
	CHECK_FALSE(adapter.isMobile());
}
