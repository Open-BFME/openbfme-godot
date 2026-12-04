// OpenBFME unit tests. GPL-3.0.
// ReplenishUnitsBehavior (RW 0x887616 / 0x887569, BFME2 0x88438A / 0x8842DD): every ReplenishDelay the closest own object with the ReplenishStatii gets the
// FX and, for RIDERLESS, its rider back. Synthetic data (combattest::CombatWorld), no retail files.

#include "doctest.h"

#include "CombatTestUtil.h"

#include "Common/StateHash.h"
#include "Common/Xfer.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameClient/FXList.h"
#include "GameLogic/Damage.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/Module/DetachableRiderUpdate.h"
#include "GameLogic/Module/ReplenishUnitsBehavior.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"

#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

using namespace combattest;

namespace
{
const unsigned kRiderless = 39;  // RW 0xD8AFF0[39]
const unsigned kFleeOffMap = 50; // RW 0xD8AFF0[50]
const unsigned kStealthed = 15;  // RW 0xD8AFF0[15]

const char kLists[] = "FXList FX_TestReplenish\nEnd\n";

const char kKnight[] =
	"Object Knight\n"
	"  KindOf = CAVALRY SELECTABLE\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 8\n"
	"  GeometryMinorRadius = 8\n"
	"  GeometryHeight = 20\n"
	"  ArmorSet\n"
	"    Conditions = None\n"
	"    Armor = NoArmor\n"
	"  End\n"
	"  Body = DetachableRiderBody BodyTag\n"
	"    MaxHealth = 200\n"
	"    StartsActive = Yes\n"
	"    HealthPercentageWhenRiderDies = 50%\n"
	"    RiderlessDeathChance = 0%\n"
	"  End\n"
	"  Behavior = AIUpdateInterface AITag\n"
	"  End\n"
	"  Behavior = DetachableRiderUpdate RiderTag\n"
	"    DeathEntry = AnimState:DYING AnimTime:200 RiderOCL:None\n"
	"    RiderlessHordeFlees = No\n"
	"    RemoveRiderlessFromHorde = No\n"
	"  End\n"
	"End\n";

std::string well(const std::string &name, const std::string &fields)
{
	return "Object " + name +
		"\n"
		"  KindOf = STRUCTURE SELECTABLE IMMOBILE\n"
		"  Geometry = BOX\n"
		"  GeometryMajorRadius = 10\n"
		"  GeometryMinorRadius = 10\n"
		"  GeometryHeight = 20\n"
		"  Body = ActiveBody ModuleTag_Body\n"
		"    MaxHealth = 1000\n"
		"  End\n"
		"  Behavior = ReplenishUnitsBehavior ModuleTag_Replenish\n" +
		fields + "  End\nEnd\n";
}

const char kActive[] =
	"    StartsActive = Yes\n"
	"    ReplenishDelay = 1000\n" // 5 frames
	"    ReplenishRadius = 150\n"
	"    ReplenishStatii = RIDERLESS\n"
	"    ReplenishFXList = FX_TestReplenish\n";

const char kKnightHorde[] =
	"Object KnightHorde\n"
	"  KindOf = HORDE LARGE_RECTANGLE_PATHFIND SELECTABLE\n"
	"  Geometry = BOX\n"
	"  GeometryMajorRadius = 30\n"
	"  GeometryMinorRadius = 45\n"
	"  GeometryHeight = 20\n"
	"  Body = ImmortalBody ModuleTag_Body\n"
	"    MaxHealth = 1\n"
	"  End\n"
	"  Behavior = HordeAIUpdate ModuleTag_AI\n"
	"  End\n"
	"  Behavior = HordeContain ModuleTag_Contain\n"
	"    RankInfo = RankNumber:1 UnitType:Knight Position:X:20 Y:0 Position:X:20 Y:20 Position:X:20 Y:-20\n"
	"    InitialPayload = Knight 3\n"
	"  End\n"
	"  Behavior = ReplenishUnitsBehavior ModuleTag_Replenish\n"
	"    StartsActive = Yes\n"
	"    ReplenishDelay = 1000\n"
	"    ReplenishRadius = 150\n"
	"    ReplenishStatii = RIDERLESS\n"
	"    ReplenishHordeMembersOnly = Yes\n"
	"  End\n"
	"  LocomotorSet\n"
	"    Locomotor = HordeLoco\n"
	"    Condition = SET_NORMAL\n"
	"    Speed = 50\n"
	"  End\n"
	"End\n";

struct FXInstall
{
	FXListStore store;
	FXListStore *saved = TheFXListStore;
	FXInstall() { TheFXListStore = &store; }
	~FXInstall() { TheFXListStore = saved; }
};

struct ReplenishWorld : FXInstall, CombatWorld
{
	ReplenishWorld()
	{
		combat().setAutoAcquireEnabled(false);
		logic->partition().setRegion(0.0f, 0.0f, 1000.0f, 1000.0f); // the terrain's extent (RW 0x62FCCD)
		w.fx.env.blocks.registerBlock("FXList", [](INI *ini) { ParseFXListDefinitionGlobal(ini); });
		std::string err = w.load(kLists, INI_LOAD_OVERWRITE, "replenishfx.ini");
		REQUIRE_MESSAGE(err.empty(), err);
		err = w.load(std::string(kKnight) + well("Well", kActive) + well("PlainWell", "") +
				well("GuardedWell", std::string(kActive) + "    NoReplenishIfEnemyWithinRadius = 300\n") +
				well("SleepyWell", "    ReplenishDelay = 1000\n    ReplenishStatii = RIDERLESS\n") +
				well("AnyWell", "    StartsActive = Yes\n    ReplenishDelay = 1000\n") +
				well("LateWell", "    ReplenishDelay = 1000\n    ReplenishRadius = 150\n    ReplenishStatii = RIDERLESS\n    ReplenishFXList = FX_TestReplenish\n") +
				well("MembersOnlyWell", std::string(kActive) + "    ReplenishHordeMembersOnly = Yes\n") + kKnightHorde,
			INI_LOAD_OVERWRITE, "replenish.ini");
		REQUIRE_MESSAGE(err.empty(), err);
	}
	~ReplenishWorld() { logic->reset(); }
	static ReplenishUnitsBehavior *moduleOf(Object *o)
	{
		ReplenishUnitsBehavior *m = dynamic_cast<ReplenishUnitsBehavior *>(o->findModule("ReplenishUnitsBehavior"));
		REQUIRE(m); // without the registration the object holds the unported shell
		return m;
	}
	static DetachableRiderUpdate *riderOf(Object *o)
	{
		DetachableRiderUpdate *r = dynamic_cast<DetachableRiderUpdate *>(o->findModule("DetachableRiderUpdate"));
		REQUIRE(r);
		return r;
	}
	// the knight's rider dies (DetachableRiderUpdate::killRider) and, once its update ran, the knight is RIDERLESS
	void unhorse(Object *knight) { unhorse({ knight }); }
	void unhorse(std::initializer_list<Object *> knights)
	{
		for (Object *k : knights)
		{
			riderOf(k)->killRider();
		}
		frames(2);
		for (Object *k : knights)
		{
			REQUIRE(k->testStatus(kRiderless));
		}
	}
	unsigned long long fxOn(const Object *o)
	{
		unsigned long long n = 0;
		for (const FXEvent &e : logic->fxEvents().frameEvents())
		{
			n += (e.primary == o->getID() && *e.fxList == "FX_TestReplenish") ? 1 : 0;
		}
		return n;
	}
	// the stop is pinned whole: a changed or shortened explanation fails here, a second S-7640 line too
	bool stopNoted()
	{
		static const char kExpected[] = "[S-7640] ReplenishUnitsBehavior (RW 0x887616) searches for an enemy near; the visibility filter RW 0x660D71 is "
										"EmotionModules::visibleToScans (S-1022's reading of RW 0x694CCC) and the Object + 0x458 bit 3 filter RW 0xC0F374 is left out (never set)";
		int lines = 0;
		bool exact = false;
		for (const std::string &line : logic->report().stops)
		{
			if (line.rfind("[S-7640]", 0) == 0)
			{
				++lines;
				exact = exact || line == kExpected;
			}
		}
		CHECK(lines == (exact ? 1 : 0));
		return exact;
	}
};
} // namespace

TEST_CASE("ReplenishUnitsBehavior: the module data's defaults (RW 0x887458) and fields (RW 0xC60940, then the upgrade table RW 0xC76AD8)")
{
	ReplenishWorld r;
	const ReplenishUnitsBehaviorModuleData *d = r.moduleOf(r.unit("PlainWell", 'A', 300, 300))->data();
	CHECK(d->m_replenishRadius == 100.0f);
	CHECK(d->m_enemyCheckRadius == 0.0f);
	CHECK(d->m_replenishFX.empty());
	CHECK(d->m_replenishStatii == ObjectStatusMaskType{});
	CHECK(d->m_replenishDelay == 5u);
	CHECK_FALSE(d->m_startsActive);
	CHECK_FALSE(d->m_hordeMembersOnly);
	CHECK_FALSE(d->m_permanent);
	const ReplenishUnitsBehaviorModuleData *t = r.moduleOf(r.unit("GuardedWell", 'A', 600, 300))->data();
	CHECK(t->m_replenishRadius == 150.0f);
	CHECK(t->m_enemyCheckRadius == 300.0f);
	CHECK(t->m_replenishFX == "FX_TestReplenish");
	CHECK(t->m_replenishStatii == ObjectStatusMaskType{ 0u, 1u << (kRiderless - 32), 0u, 0u });
	CHECK(t->m_replenishDelay == 5u);
	CHECK(t->m_startsActive);
	CHECK_FALSE(t->m_hordeMembersOnly);
	CHECK(r.moduleOf(r.unit("MembersOnlyWell", 'A', 900, 300))->data()->m_hordeMembersOnly);
}

TEST_CASE("ReplenishUnitsBehavior: every ReplenishDelay the closest riderless knight of the player gets the FX and its rider back (RW 0x887616 / 0x887569)")
{
	for (GameEdition edition : { GameEdition::RotWK201, GameEdition::BFME2_106 })
	{
		CAPTURE(gameEditionName(edition));
		ReplenishWorld r;
		r.logic->setEdition(edition);
		Object *wellObj = r.unit("LateWell", 'A', 300, 300); // asleep until its upgrade (below), so the knights' falls do not race its first update
		ReplenishUnitsBehavior *m = r.moduleOf(wellObj);
		Object *nearK = r.unit("Knight", 'A', 350, 300);   // 50 away
		Object *farK = r.unit("Knight", 'A', 300, 400);    // 100 away
		Object *outK = r.unit("Knight", 'A', 460, 300);    // 160 away: beyond ReplenishRadius 150
		Object *enemyK = r.unit("Knight", 'B', 320, 300);  // the closest, Bob's
		Object *fleeK = r.unit("Knight", 'A', 310, 300);   // the closest of Alice's, FLEE_OFF_MAP
		r.unhorse({ nearK, farK, outK, enemyK, fleeK });
		fleeK->setStatus(kFleeOffMap, true);
		CHECK(m->replenished() == 0u);
		m->giveSelfUpgrade(); // RW 0x855388; the implementation wakes the update next frame (RW 0x8554D6)
		r.logic->fxEvents().beginFrame();
		r.frames(1);
		// the closest allowed knight: not Bob's (RW 0xC10E14), not the fleeing one (status 0x32, RW 0x661317)
		REQUIRE(m->replenished() == 1u);
		CHECK(r.fxOn(nearK) == 1u); // RW 0x4B1B5A(fx, target, 0)
		CHECK_FALSE(r.riderOf(nearK)->isRiderDead()); // restoreRider RW 0x8B29B8
		CHECK(r.riderOf(farK)->isRiderDead());
		r.frames(1); // the rider's update (woken next frame) clears RIDERLESS
		CHECK_FALSE(nearK->testStatus(kRiderless));
		// ReplenishDelay later the next one: the far knight (the near one is no longer RIDERLESS)
		r.frames(3);
		CHECK(m->replenished() == 1u);
		r.logic->fxEvents().beginFrame();
		r.frames(1);
		CHECK(m->replenished() == 2u);
		CHECK(r.fxOn(farK) == 1u);
		CHECK_FALSE(r.riderOf(farK)->isRiderDead());
		// then nothing is left in reach: the sleeps go on, nobody else is helped
		r.frames(20);
		CHECK(m->replenished() == 2u);
		CHECK(r.riderOf(outK)->isRiderDead());
		CHECK(r.riderOf(enemyK)->isRiderDead());
		CHECK(r.riderOf(fleeK)->isRiderDead());
		CHECK_FALSE(r.stopNoted()); // NoReplenishIfEnemyWithinRadius 0: no enemy search
	}
}

TEST_CASE("ReplenishUnitsBehavior: empty ReplenishStatii take any own object every ReplenishDelay and give no rider back (RW 0x88758F)")
{
	ReplenishWorld r;
	Object *wellObj = r.unit("AnyWell", 'A', 300, 300);
	ReplenishUnitsBehavior *m = r.moduleOf(wellObj);
	Object *k = r.unit("Knight", 'A', 330, 300);
	r.unhorse(k);
	r.runUntil([&] { return m->replenished() == 2u; }, 20);
	CHECK(m->replenished() == 2u);
	CHECK(r.riderOf(k)->isRiderDead()); // no RIDERLESS in the statii: RW 0x88758F
	CHECK(k->testStatus(kRiderless));
}

TEST_CASE("ReplenishUnitsBehavior: a visible enemy within NoReplenishIfEnemyWithinRadius stops the replenish (RW 0x887681 .. 0x887726, stop S-7640)")
{
	ReplenishWorld r;
	Object *wellObj = r.unit("GuardedWell", 'A', 300, 300);
	ReplenishUnitsBehavior *m = r.moduleOf(wellObj);
	Object *k = r.unit("Knight", 'A', 340, 300);
	Object *enemy = r.unit("Swordsman", 'B', 300, 550); // 250 away
	r.unhorse(k);
	r.frames(20);
	CHECK(m->replenished() == 0u);
	CHECK(r.riderOf(k)->isRiderDead());
	CHECK(r.stopNoted());
	// a stealthed enemy is not visible (RW 0x660D71): it does not count
	enemy->setStatus(kStealthed, true);
	r.runUntil([&] { return m->replenished() == 1u; }, 10);
	CHECK(m->replenished() == 1u);
	CHECK_FALSE(r.riderOf(k)->isRiderDead());
	// an ally or an own unit near does not count either
	enemy->setStatus(kStealthed, false);
	r.unhorse(k);
	r.frames(10);
	CHECK(m->replenished() == 1u);
	const Coord3D away{ 300.0f, 620.0f, 0.0f }; // 320 away: beyond the radius
	enemy->setPosition(&away);
	r.runUntil([&] { return m->replenished() == 2u; }, 10);
	CHECK(m->replenished() == 2u);
	CHECK_FALSE(r.riderOf(k)->isRiderDead());
}

TEST_CASE("ReplenishUnitsBehavior: without StartsActive the module sleeps until its upgrade, which wakes it next frame (RW 0x88752D, mux slot 10 RW 0x8554D6)")
{
	ReplenishWorld r;
	Object *wellObj = r.unit("SleepyWell", 'A', 300, 300);
	ReplenishUnitsBehavior *m = r.moduleOf(wellObj);
	Object *k = r.unit("Knight", 'A', 340, 300);
	r.unhorse(k);
	r.frames(30);
	CHECK_FALSE(m->isAlreadyUpgraded());
	CHECK(m->replenished() == 0u);
	m->giveSelfUpgrade(); // RW 0x855388
	CHECK(m->isAlreadyUpgraded());
	r.frames(1);
	CHECK(m->replenished() == 1u);
	CHECK_FALSE(r.riderOf(k)->isRiderDead());
	// the removal (mux slot 8, RW 0x8B88A8) clears the upgrade; the update then sleeps for good (RW 0x887643)
	m->removeUpgrade();
	CHECK_FALSE(m->isAlreadyUpgraded());
	r.unhorse(k);
	r.frames(20);
	CHECK(m->replenished() == 1u);
}

TEST_CASE("ReplenishUnitsBehavior: ReplenishHordeMembersOnly helps only the horde's own members and needs a horde (RW 0x887656 .. 0x88767B, RW 0x660C4B)")
{
	ReplenishWorld r;
	Object *horde = r.unit("KnightHorde", 'A', 300, 300);
	r.frames(2);
	ReplenishUnitsBehavior *m = r.moduleOf(horde);
	REQUIRE(horde->getContain());
	const ContainModuleInterface::ContainedItemsList *members = horde->getContain()->getContainedItemsList();
	REQUIRE(members);
	REQUIRE(members->size() == 3u);
	Object *member = members->front();
	Object *loose = r.unit("Knight", 'A', 300, 300); // on the horde's own spot: closer than any member
	r.unhorse(loose);
	r.unhorse(member);
	r.runUntil([&] { return m->replenished() == 1u; }, 10);
	CHECK(m->replenished() == 1u);
	CHECK_FALSE(r.riderOf(member)->isRiderDead());
	CHECK(r.riderOf(loose)->isRiderDead()); // not the horde's member
	// the same module on an object without a horde sleeps for good
	Object *wellObj = r.unit("MembersOnlyWell", 'A', 600, 600);
	ReplenishUnitsBehavior *w = r.moduleOf(wellObj);
	Object *k = r.unit("Knight", 'A', 620, 600);
	r.unhorse(k);
	r.frames(20);
	CHECK(w->replenished() == 0u);
	CHECK(r.riderOf(k)->isRiderDead());
}

TEST_CASE("ReplenishUnitsBehavior: the snapshot (S-4190) carries the mux and the count, the hash takes them; a dead object's module sleeps for good")
{
	ReplenishWorld r;
	Object *wellObj = r.unit("Well", 'A', 300, 300);
	ReplenishUnitsBehavior *m = r.moduleOf(wellObj);
	Object *k = r.unit("Knight", 'A', 340, 300);
	r.unhorse(k);
	r.runUntil([&] { return m->replenished() == 1u; }, 10);
	REQUIRE(m->replenished() == 1u);
	StateHasher h1;
	m->crc(h1);
	XferSave saved;
	m->xfer(saved);
	CHECK(saved.data().front() == 2);
	m->removeUpgrade();
	StateHasher h2;
	m->crc(h2);
	CHECK(h1.value() != h2.value());
	XferLoad load(saved.data());
	m->xfer(load);
	CHECK(load.atEnd());
	CHECK(m->isAlreadyUpgraded());
	CHECK(m->replenished() == 1u);
	StateHasher h3;
	m->crc(h3);
	CHECK(h1.value() == h3.value());
	std::vector<std::uint8_t> truncated = saved.data();
	truncated.pop_back();
	XferLoad shortLoad(truncated);
	CHECK_THROWS_AS(m->xfer(shortLoad), XferException);
	// dead (Object + 0x458 bit 0): asleep for good, nothing replenished
	r.unhorse(k);
	DamageInfo kill;
	kill.m_input.m_amount = 1.0e6f;
	kill.m_input.m_damageType = DAMAGE_UNRESISTABLE;
	wellObj->attemptDamage(kill);
	REQUIRE(wellObj->isEffectivelyDead());
	r.frames(20);
	CHECK(m->replenished() == 1u);
}

TEST_CASE("ReplenishUnitsBehavior: a save from before the port (the unported shell's version 1 block) still loads, not upgraded; a version 3 is refused")
{
	ReplenishWorld r;
	Object *wellObj = r.unit("Well", 'A', 300, 300);
	ReplenishUnitsBehavior *m = r.moduleOf(wellObj);
	REQUIRE(m->isAlreadyUpgraded());
	// the block UnportedUpdateModule::xfer wrote for this module: version 1, the UpdateModule block (asleep for good), the call count
	UnportedUpdateModule shell(wellObj, m->getModuleData(), 0);
	XferSave old;
	shell.xfer(old);
	REQUIRE(old.data().front() == 1);
	XferLoad load(old.data());
	m->xfer(load);
	CHECK(load.atEnd());
	CHECK_FALSE(m->isAlreadyUpgraded());
	CHECK(m->replenished() == 0u);
	XferSave now;
	m->xfer(now);
	CHECK(now.data().front() == 2);
	std::vector<std::uint8_t> future = now.data();
	future.front() = 3;
	XferLoad bad(future);
	CHECK_THROWS_AS(m->xfer(bad), XferException);
}
