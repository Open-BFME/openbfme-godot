// OpenBFME unit tests. GPL-3.0.
// The player's stop order, MSG_DO_STOP (RW 0x77ABF7): the group's temporary weapon locks go (RW 0x77AC14 -> 0x76FB64(1)), then AIGroup::groupIdle
// (RW 0x771F49, BFME2 0x76FC23: the same code; decomp AIGroup.cpp, tier A). Per member: its AI idles and, after a player's order, a unit that can stealth but
// is not hidden waits a draw of 0 .. LOGICFRAMES_PER_SECOND plus its StealthDelay before it looks for a target (RW 0x771FA8 .. 0x772036); a member without an
// AI idles what it contains (RW 0x772040 .. 0x772057); its spawner's slaves idle (RW 0x77205D .. 0x77206F). Synthetic data, no retail files.

#include "doctest.h"
#include "CombatTestUtil.h"
#include "PeImage.h"
#include "RetailTestMount.h"

#include "GameLogic/AI/AIGroup.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/Module/InvisibilityModules.h"
#include "GameLogic/Module/SpawnBehavior.h"

#include <string>
#include <vector>

namespace
{
std::string archer(const char *name, const char *acquire, const char *extra)
{
	return std::string("Object ") + name + "\n"
		"  KindOf = INFANTRY SELECTABLE CAN_ATTACK\n"
		"  TransportSlotCount = 1\n"
		"  VisionRange = 250\n"
		"  Geometry = CYLINDER\n  GeometryMajorRadius = 8\n  GeometryMinorRadius = 8\n  GeometryHeight = 20\n"
		"  WeaponSet\n    Conditions = None\n    Weapon = PRIMARY BowWeapon\n    Weapon = SECONDARY SwordWeapon\n  End\n"
		"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 60\n  End\n"
		"  Behavior = AIUpdateInterface ModuleTag_AI\n    AutoAcquireEnemiesWhenIdle = " + acquire + "\n    MoodAttackCheckRate = 400\n  End\n"
		"  Behavior = PhysicsBehavior ModuleTag_Physics\n  End\n" + extra +
		"  LocomotorSet\n    Locomotor = WalkerLoco\n    Condition = SET_NORMAL\n    Speed = 55\n  End\n"
		"End\n";
}

// StealthDelay 4000 ms = 20 frames
const char kStealth[] = "  Behavior = StealthUpdate ModuleTag_Stealth\n    StealthDelay = 4000\n  End\n";

const std::string kObjects = archer("StopRanger", "Yes", kStealth) + archer("StopHunter", "Yes STEALTHED", kStealth) + archer("StopGuard", "No", "") +
	"Object StopHouse\n"
	"  KindOf = STRUCTURE IMMOBILE SELECTABLE\n"
	"  Geometry = CYLINDER\n  GeometryMajorRadius = 25\n  GeometryMinorRadius = 25\n  GeometryHeight = 30\n"
	"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 500\n  End\n"
	"  Behavior = GarrisonContain ModuleTag_Contain\n    ContainMax = 2\n  End\n"
	"End\n"
	"Object StopLair\n"
	"  KindOf = STRUCTURE IMMOBILE SELECTABLE\n"
	"  Geometry = CYLINDER\n  GeometryMajorRadius = 25\n  GeometryMinorRadius = 25\n  GeometryHeight = 40\n"
	"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 1000\n  End\n"
	"  Behavior = SpawnBehavior ModuleTag_Spawn\n    SpawnNumber = 2\n    SpawnReplaceDelay = 100000\n    SpawnTemplateName = StopGuard\n  End\n"
	"  Behavior = QueueProductionExitUpdate ModuleTag_Exit\n    UnitCreatePoint = X:20.0 Y:0.0 Z:0.0\n    NaturalRallyPoint = X:40.0 Y:0.0 Z:0.0\n  End\n"
	"End\n";

struct StopWorld : combattest::CombatWorld
{
	StopWorld()
		: combattest::CombatWorld("")
	{
		InvisibilityModules::registerAll(w.modules); // StealthUpdate is not one of CombatWorld's families
		const std::string err = w.load(kObjects);
		REQUIRE_MESSAGE(err.empty(), err);
		logic->random().enableCallLog(true);
	}

	Object *at(const char *name, char owner, float x, float y)
	{
		Object *o = unit(name, owner, x, y);
		REQUIRE(o != nullptr);
		return o;
	}

	void stop(Object *o)
	{
		const int alice = playerIndex("Alice");
		select(alice, { o });
		logic->random().clearCallLog();
		send(GameMessage(MSG_DO_STOP, alice));
		logic->runLogicFrame();
		REQUIRE(aiCommands.stats().stops == ++m_stops);
	}

	std::vector<GameLogicRandom::Call> stopDraws() const
	{
		std::vector<GameLogicRandom::Call> out;
		for (const GameLogicRandom::Call &c : logic->random().callLog())
		{
			if (c.line == 0x9F6)
			{
				out.push_back(c);
			}
		}
		return out;
	}

	static unsigned state(const Object &o) { return o.getAIUpdateInterface()->currentStateId(); }

private:
	unsigned long long m_stops = 0;
};

// frames until `o` attacks (at most 60), from the frame of the stop order on
int framesUntilAttack(StopWorld &w, const Object &o)
{
	for (int f = 1; f <= 60; ++f)
	{
		w.logic->runLogicFrame();
		if (o.getAIUpdateInterface()->currentVictim())
		{
			return f;
		}
	}
	return -1;
}
} // namespace

TEST_CASE("player stop: the binary's groupIdle (RW 0x771F49) and its caller")
{
	const retailtest::PeImage *pe = retailtest::PeImage::fromEnvironment();
	if (!pe)
	{
		retailtest::printSkip("player stop binary facts (RW_GAME_DAT unset)");
		return;
	}
	const auto call = [pe](unsigned va) { return va + 5u + pe->u32At(va + 1u); };
	CHECK(pe->hex(0x77AC10, 2) == "6a01"); // push 1: LOCKED_TEMPORARILY
	CHECK(call(0x77AC14) == 0x76FB64u);    // releaseWeaponLockForGroup
	CHECK(call(0x77AC1C) == 0x771F49u);    // groupIdle
	CHECK(call(0x771F88) == 0x5E821Au);    // aiIdle
	CHECK(pe->hex(0x771FA8, 2) == "6a12"); // CAN_STEALTH
	CHECK(call(0x771FC8) == 0x68FC2Fu);    // invisible
	CHECK(pe->hex(0x771FD5, 2) == "6a0f"); // STEALTHED
	CHECK(pe->hex(0x771FE2, 2) == "6a11"); // DETECTED
	CHECK(call(0x771FFD) == 0x68FBD3u);    // the StealthUpdate
	CHECK(pe->hex(0x77200C, 5) == "68f6090000"); // the draw's line
	CHECK(call(0x77201E) == 0x6D328Eu);    // GetGameLogicRandomValue
	CHECK(call(0x772036) == 0x662E01u);    // setNextMoodCheckTime
	CHECK(pe->hex(0x772052, 5) == "68281f7700"); // the passengers' callback
	CHECK(call(0x77205F) == 0x68C3A3u);    // the spawn interface
}

TEST_CASE("player stop: a unit that can stealth hides before it looks for a target again (RW 0x771FA8)")
{
	StopWorld w;
	Object *ranger = w.at("StopRanger", 'A', 400.0f, 400.0f);
	const unsigned canStealth = (unsigned)CombatNames::status("CAN_STEALTH");
	ranger->setStatus(canStealth, true);
	AIUpdateInterface *ai = ranger->getAIUpdateInterface();
	w.at("StopGuard", 'B', 500.0f, 400.0f); // in reach; it does not fight of its own accord

	SUBCASE("the stop order draws once and delays the scan")
	{
		w.stop(ranger);
		const unsigned frame = w.logic->getFrame(); // the order's frame
		const std::vector<GameLogicRandom::Call> draws = w.stopDraws();
		REQUIRE(draws.size() == 1);
		CHECK(draws[0].lo == 0);
		CHECK(draws[0].hi == 5);
		const unsigned until = ai->nextMoodCheckTime();
		CHECK(until - (unsigned)draws[0].result - 20u == frame);
		CHECK(ai->currentVictim() == nullptr);
		// what the delay is for: the unit is hidden before its next scan, and a hidden unit without AutoAcquireEnemiesWhenIdle STEALTHED looks for nothing
		CHECK(framesUntilAttack(w, *ranger) == -1);
		CHECK(ranger->testStatus((unsigned)CombatNames::status("STEALTHED")));
	}
	SUBCASE("the control: without the order the same unit attacks at once")
	{
		CHECK(framesUntilAttack(w, *ranger) == 2);
	}
	SUBCASE("a unit that cannot stealth, a stealthed and a detected one are not delayed")
	{
		ranger->setStatus(canStealth, false);
		w.stop(ranger);
		CHECK(w.stopDraws().empty());
		ranger->setStatus(canStealth, true);
		for (const char *name : { "STEALTHED", "DETECTED" })
		{
			INFO(name);
			ranger->setStatus((unsigned)CombatNames::status(name), true);
			AIGroup::idleObjects(*w.logic, { ranger }, CMD_FROM_PLAYER);
			CHECK(w.stopDraws().empty());
			ranger->setStatus((unsigned)CombatNames::status(name), false);
		}
	}
	SUBCASE("only a player's order delays, and not a unit that also acquires while stealthed")
	{
		AIGroup::idleObjects(*w.logic, { ranger }, CMD_FROM_SCRIPT);
		AIGroup::idleObjects(*w.logic, { ranger }, CMD_FROM_AI);
		CHECK(w.stopDraws().empty());
		Object *hunter = w.at("StopHunter", 'A', 300.0f, 400.0f);
		hunter->setStatus(canStealth, true);
		w.stop(hunter);
		CHECK(w.stopDraws().empty());
	}
}

TEST_CASE("player stop: the group's temporary weapon lock goes, a permanent one stays (RW 0x77AC14 -> 0x76FB64(1))")
{
	StopWorld w;
	w.combat().setAutoAcquireEnabled(false);
	Object *guard = w.at("StopGuard", 'A', 400.0f, 400.0f);
	REQUIRE(guard->getWeapons()->setWeaponLock(1, LOCKED_TEMPORARILY));
	w.stop(guard);
	CHECK_FALSE(guard->getWeapons()->isCurWeaponLocked());
	REQUIRE(guard->getWeapons()->setWeaponLock(1, LOCKED_PERMANENTLY));
	w.stop(guard);
	CHECK(guard->getWeapons()->isCurWeaponLocked());
}

TEST_CASE("player stop: a building without an AI idles its passengers and its spawner's slaves (RW 0x772040, RW 0x77205D)")
{
	StopWorld w;
	w.combat().setAutoAcquireEnabled(false);
	SUBCASE("passengers")
	{
		Object *house = w.at("StopHouse", 'A', 400.0f, 400.0f);
		REQUIRE(house->getAIUpdateInterface() == nullptr);
		Object *inside = w.at("StopGuard", 'A', 400.0f, 400.0f);
		Object *outside = w.at("StopGuard", 'A', 300.0f, 400.0f);
		house->getContain()->addToContain(inside);
		REQUIRE(inside->getContainedBy() == house);
		Object *target = w.at("StopGuard", 'B', 480.0f, 400.0f);
		inside->getAIUpdateInterface()->aiAttackObject(target, CMD_FROM_PLAYER);
		outside->getAIUpdateInterface()->aiAttackObject(target, CMD_FROM_PLAYER);
		REQUIRE(StopWorld::state(*inside) != (unsigned)AI_IDLE);
		w.stop(house);
		CHECK(StopWorld::state(*inside) == (unsigned)AI_IDLE);
		CHECK(StopWorld::state(*outside) != (unsigned)AI_IDLE); // the control: not in the building, not stopped
	}
	SUBCASE("slaves")
	{
		Object *lair = w.at("StopLair", 'A', 400.0f, 400.0f);
		SpawnBehavior *spawner = dynamic_cast<SpawnBehavior *>(lair->findModule("SpawnBehavior"));
		REQUIRE(spawner != nullptr);
		w.frames(100); // both guards are out and idle
		REQUIRE(spawner->spawns().size() == 2);
		std::vector<Object *> guards;
		for (ObjectID id : spawner->spawns())
		{
			guards.push_back(w.logic->findObjectByID(id));
			guards.back()->getAIUpdateInterface()->aiMoveToPosition(Coord3D{ 700.0f, 400.0f, 0.0f }, CMD_FROM_PLAYER);
			REQUIRE(StopWorld::state(*guards.back()) != (unsigned)AI_IDLE);
		}
		w.stop(lair);
		for (const Object *g : guards)
		{
			CHECK(StopWorld::state(*g) == (unsigned)AI_IDLE);
		}
	}
}
