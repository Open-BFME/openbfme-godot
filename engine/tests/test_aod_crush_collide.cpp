// OpenBFME unit tests. GPL-3.0.
// AODCrushCollide (RW 0x650dbc / 0x650df4 / 0xc710a8; BFME2 0x004BBF03 / 0x004BBF89 / 0x004BC0B8 / 0x004BC2E6):
// INI parsing of all 16 fields, normal vs SpecialObject crush damage + SelfDamage, guards (ally, no physics,
// stunned, OATH_FULLFILLED), DeadCollideSize FX selection, FIRING_A timer clearance in update(), crc,
// v2 xfer round-trip, and v1 pre-port UnportedUpdateModule save-migration load.

#include "doctest.h"

#include "CombatTestUtil.h"

#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameClient/FXList.h"
#include "GameLogic/Construction.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AODCrushCollide.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Module/PhysicsBehavior.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/Object/Contain/AODHordeContain.h"
#include "GameLogic/Object/Object.h"

#include <string>

namespace
{
const char kAODCrushINI[] =
	"Object TestOathCrusher\n"
	"  KindOf = INFANTRY SELECTABLE CAN_ATTACK\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 500\n"
	"  End\n"
	"  Behavior = PhysicsBehavior ModuleTag_Phys\n"
	"  End\n"
	"  Behavior = AODCrushCollide ModuleTag_Crush\n"
	"    SmallFXList = FX_SmallCrush\n"
	"    MediumFXList = FX_MediumCrush\n"
	"    LargeFXList = FX_LargeCrush\n"
	"    Damage = 75.0\n"
	"    DamageType = CRUSH\n"
	"    DeathType = CRUSHED\n"
	"    SpecialDamage = 150.0\n"
	"    SpecialDamageType = MAGIC\n"
	"    SpecialDeathType = SUPERNATURAL\n"
	"    SelfDamage = 40.0\n"
	"    SelfDamageType = UNRESISTABLE\n"
	"    SelfDeathType = NORMAL\n"
	"    SpecialObject = ANY +MONSTER\n"
	"  End\n"
	"End\n"
	"Object TestInfantryTarget\n"
	"  KindOf = INFANTRY SELECTABLE CAN_ATTACK\n"
	"  DeadCollideSize = SMALL\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 300\n"
	"  End\n"
	"  Behavior = PhysicsBehavior ModuleTag_Phys\n"
	"  End\n"
	"End\n"
	"Object TestMonsterTarget\n"
	"  KindOf = MONSTER SELECTABLE CAN_ATTACK\n"
	"  DeadCollideSize = LARGE\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 400\n"
	"  End\n"
	"  Behavior = PhysicsBehavior ModuleTag_Phys\n"
	"  End\n"
	"End\n"
	"Object TestNoPhysicsTarget\n"
	"  KindOf = STRUCTURE SELECTABLE\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 400\n"
	"  End\n"
	"End\n";

const char kCrushFX[] = "FXList FX_SmallCrush\nEnd\nFXList FX_MediumCrush\nEnd\nFXList FX_LargeCrush\nEnd\n";

struct AODCrushWorld : combattest::CombatWorld
{
	FXListStore fxLists;
	FXListStore *savedFx = TheFXListStore;
	~AODCrushWorld() { TheFXListStore = savedFx; }
	AODCrushWorld()
	{
		TheFXListStore = &fxLists;
		w.fx.env.blocks.registerBlock("FXList", [](INI *ini) { ParseFXListDefinitionGlobal(ini); });
		const std::string fxErr = w.load(kCrushFX);
		REQUIRE_MESSAGE(fxErr.empty(), fxErr);
		const std::string err = w.load(kAODCrushINI);
		REQUIRE_MESSAGE(err.empty(), err);
	}
};

AODCrushCollide *findCrushModule(Object &o)
{
	for (const std::unique_ptr<BehaviorModule> &m : o.modules())
	{
		if (auto *c = dynamic_cast<AODCrushCollide *>(m.get()))
		{
			return c;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("AODCrushCollide: parses fields, applies normal vs SpecialObject damage + SelfDamage, emits size-matched FX, and clears FIRING_A after timeout")
{
	AODCrushWorld world;
	Object *crusher = world.unit("TestOathCrusher", 'A', 100.0f, 100.0f);
	Object *infantry = world.unit("TestInfantryTarget", 'B', 110.0f, 100.0f);
	Object *monster = world.unit("TestMonsterTarget", 'B', 120.0f, 100.0f);
	Object *ally = world.unit("TestInfantryTarget", 'A', 90.0f, 100.0f);
	Object *noPhys = world.unit("TestNoPhysicsTarget", 'B', 130.0f, 100.0f);
	REQUIRE(crusher != nullptr);
	REQUIRE(infantry != nullptr);
	REQUIRE(monster != nullptr);
	REQUIRE(ally != nullptr);
	REQUIRE(noPhys != nullptr);

	AODCrushCollide *crush = findCrushModule(*crusher);
	REQUIRE(crush != nullptr);
	CHECK(crush->crushData()->m_damage == 75.0f);
	CHECK(crush->crushData()->m_damageType == DAMAGE_CRUSH);
	CHECK(crush->crushData()->m_deathType == DEATH_CRUSHED);
	CHECK(crush->crushData()->m_specialDamage == 150.0f);
	CHECK(crush->crushData()->m_specialDamageType == DAMAGE_MAGIC);
	CHECK(crush->crushData()->m_specialDeathType == DEATH_SUPERNATURAL);
	CHECK(crush->crushData()->m_selfDamage == 40.0f);
	CHECK(crush->crushData()->m_selfDamageType == DAMAGE_UNRESISTABLE);

	const int firingBit = Construction::modelConditionIndex("FIRING_A");
	const int oathBit = Construction::modelConditionIndex("OATH_FULLFILLED");
	REQUIRE(firingBit == 41);
	REQUIRE(oathBit == 215);

	// Guard: ally and target without PhysicsBehavior take no damage.
	crush->onCollide(ally, nullptr, nullptr);
	CHECK(ally->getBodyModule()->getHealth() == 300.0f);
	CHECK(crush->isCrushing() == false);

	crush->onCollide(noPhys, nullptr, nullptr);
	CHECK(noPhys->getBodyModule()->getHealth() == 400.0f);
	CHECK(crush->isCrushing() == false);

	// Normal enemy infantry (DeadCollideSize = SMALL): takes Damage (75), crusher takes no SelfDamage, FIRING_A set, FX_SmallCrush emitted.
	const size_t fxBefore = world.logic->fxEvents().frameEvents().size();
	crush->onCollide(infantry, nullptr, nullptr);
	CHECK(infantry->getBodyModule()->getHealth() == 225.0f);
	CHECK(crusher->getBodyModule()->getHealth() == 500.0f);
	CHECK(crush->isCrushing() == true);
	CHECK(crush->lastVictim() == infantry->getID());
	CHECK(crusher->testModelCondition((unsigned)firingBit) == true);
	REQUIRE(world.logic->fxEvents().frameEvents().size() == fxBefore + 1u);
	REQUIRE(world.logic->fxEvents().frameEvents().back().fxList != nullptr);
	CHECK(*world.logic->fxEvents().frameEvents().back().fxList == "FX_SmallCrush");

	// SpecialObject enemy monster (DeadCollideSize = LARGE): takes SpecialDamage (150), crusher takes SelfDamage (40), FX_LargeCrush emitted.
	crush->onCollide(monster, nullptr, nullptr);
	CHECK(monster->getBodyModule()->getHealth() == 250.0f);
	CHECK(crusher->getBodyModule()->getHealth() == 460.0f);
	CHECK(crush->lastVictim() == monster->getID());
	REQUIRE(world.logic->fxEvents().frameEvents().size() == fxBefore + 2u);
	REQUIRE(world.logic->fxEvents().frameEvents().back().fxList != nullptr);
	CHECK(*world.logic->fxEvents().frameEvents().back().fxList == "FX_LargeCrush");

	// Guard: OATH_FULLFILLED prevents further crush damage.
	crusher->setModelConditionState(oathBit, true);
	crush->onCollide(infantry, nullptr, nullptr);
	CHECK(infantry->getBodyModule()->getHealth() == 225.0f);
	crusher->setModelConditionState(oathBit, false);

	// Advance past LOGICFRAMES_PER_SECOND * 2 (10 frames) so update() clears FIRING_A and m_crushing.
	for (int i = 0; i < 12; ++i)
	{
		world.logic->runLogicFrame();
	}
	CHECK(crush->isCrushing() == false);
	CHECK(crusher->testModelCondition((unsigned)firingBit) == false);
}

TEST_CASE("AODCrushCollide: crc sensitivity, v2 xfer round-trip, and v1 legacy UnportedUpdateModule load")
{
	AODCrushWorld world;
	Object *crusher = world.unit("TestOathCrusher", 'A', 100.0f, 100.0f);
	Object *infantry = world.unit("TestInfantryTarget", 'B', 110.0f, 100.0f);
	REQUIRE(crusher != nullptr);
	REQUIRE(infantry != nullptr);

	AODCrushCollide *crush = findCrushModule(*crusher);
	REQUIRE(crush != nullptr);

	StateHasher hBefore;
	crush->crc(hBefore);

	crush->onCollide(infantry, nullptr, nullptr);
	CHECK(crush->isCrushing() == true);
	const UnsignedInt savedEndFrame = crush->crushEndFrame();

	StateHasher hAfter;
	crush->crc(hAfter);
	CHECK(hBefore.value() != hAfter.value());

	// Save v2, advance past timeout to clear state, then load v2 back.
	XferSave saver;
	crush->xfer(saver);

	for (int i = 0; i < 12; ++i)
	{
		world.logic->runLogicFrame();
	}
	CHECK(crush->isCrushing() == false);

	XferLoad loader(saver.data());
	crush->xfer(loader);
	CHECK(loader.atEnd());
	CHECK(crush->isCrushing() == true);
	CHECK(crush->crushEndFrame() == savedEndFrame);
	CHECK(crush->lastVictim() == infantry->getID());

	// Version 1 pre-port UnportedUpdateModule shell load compatibility.
	XferSave legacy;
	UnportedUpdateModule legacyShell(crusher, nullptr, 17);
	legacyShell.xfer(legacy);

	XferLoad legacyLoader(legacy.data());
	CHECK_NOTHROW(crush->xfer(legacyLoader));
	CHECK(legacyLoader.atEnd());
	CHECK(crush->isCrushing() == false);
	CHECK(crush->crushEndFrame() == 0u);
	CHECK(crush->lastVictim() == INVALID_ID);
}

TEST_CASE("AODCrushCollide: an FXList name the store does not know fails the load (RW 0x73A302), None stores none")
{
	AODCrushWorld world;
	const auto objectWith = [](const std::string &name, const std::string &fx) {
		return "Object " + name + "\n  KindOf = INFANTRY\n  Behavior = AODCrushCollide ModuleTag_Crush\n    MediumFXList = " + fx + "\n  End\nEnd\n";
	};
	const std::string err = world.w.load(objectWith("TestBadFX", "FX_Misspelled"));
	CHECK_MESSAGE(err.find("FX_Misspelled") != std::string::npos, err);
	const std::string none = world.w.load(objectWith("TestNoFX", "NONE"));
	CHECK_MESSAGE(none.empty(), none);
}

TEST_CASE("AODCrushCollide: the victim's DeadCollideSize is read from the template's final override (a map.ini)")
{
	AODCrushWorld world;
	Object *crusher = world.unit("TestOathCrusher", 'A', 100.0f, 100.0f);
	Object *infantry = world.unit("TestInfantryTarget", 'B', 110.0f, 100.0f);
	REQUIRE(crusher != nullptr);
	REQUIRE(infantry != nullptr);
	AODCrushCollide *crush = findCrushModule(*crusher);
	REQUIRE(crush != nullptr);
	const std::string err = world.w.load("Object TestInfantryTarget\n  DeadCollideSize = MEDIUM\nEnd\n", INI_LOAD_CREATE_OVERRIDES);
	REQUIRE_MESSAGE(err.empty(), err);
	REQUIRE(infantry->getTemplate() != infantry->getTemplate()->getFinalOverride());
	crush->onCollide(infantry, nullptr, nullptr);
	REQUIRE(world.logic->fxEvents().frameEvents().size() == 1u);
	REQUIRE(world.logic->fxEvents().frameEvents().back().fxList != nullptr);
	CHECK(*world.logic->fxEvents().frameEvents().back().fxList == "FX_MediumCrush");
}

TEST_CASE("AODCrushCollide: a member's collision with a LARGE enemy reaches its Army of the Dead horde (slot 0x130, RW 0x87E894), others do not")
{
	AODCrushWorld world;
	const std::string err = world.w.load(
		"Object TestOathCrusherHorde\n"
		"  KindOf = HORDE MELEE_HORDE CAN_ATTACK SELECTABLE\n"
		"  Body = ImmortalBody ModuleTag_Body\n"
		"    MaxHealth = 1\n"
		"  End\n"
		"  Behavior = AODHordeContain ModuleTag_HordeContain\n"
		"    Slots = 2\n"
		"    InitialPayload = TestOathCrusher 2\n"
		"    RankInfo = RankNumber:1 UnitType:TestOathCrusher Position:X:10 Y:0 Position:X:-10 Y:0\n"
		"  End\n"
		"End\n"
		"Object TestPlainTarget\n" // no DeadCollideSize: SMALL (RW 0x73FFAF)
		"  KindOf = INFANTRY SELECTABLE CAN_ATTACK\n"
		"  Body = ActiveBody ModuleTag_Body\n"
		"    MaxHealth = 300\n"
		"  End\n"
		"  Behavior = PhysicsBehavior ModuleTag_Phys\n"
		"  End\n"
		"End\n");
	REQUIRE_MESSAGE(err.empty(), err);
	Object *horde = world.unit("TestOathCrusherHorde", 'A', 100.0f, 100.0f);
	Object *plain = world.unit("TestPlainTarget", 'B', 300.0f, 100.0f);
	Object *monster = world.unit("TestMonsterTarget", 'B', 340.0f, 100.0f);
	Object *friendly = world.unit("TestMonsterTarget", 'A', 380.0f, 100.0f);
	REQUIRE(horde != nullptr);
	auto *aod = dynamic_cast<AODHordeContain *>(horde->getContain());
	REQUIRE(aod != nullptr);
	REQUIRE(aod->getContainCount() == 2u);
	Object *member = aod->getContainedItemsList()->front();
	AODCrushCollide *crush = findCrushModule(*member);
	REQUIRE(crush != nullptr);
	for (int i = 0; i < 3; ++i)
	{
		world.logic->runLogicFrame();
	}

	crush->onCollide(friendly, nullptr, nullptr);
	CHECK(aod->trackedLargeUnit() == INVALID_ID);
	crush->onCollide(plain, nullptr, nullptr);
	CHECK(aod->trackedLargeUnit() == INVALID_ID);
	REQUIRE(!world.logic->fxEvents().frameEvents().empty());
	CHECK(*world.logic->fxEvents().frameEvents().back().fxList == "FX_SmallCrush");

	const UnsignedInt first = world.logic->getFrame();
	crush->onCollide(monster, nullptr, nullptr);
	CHECK(aod->trackedLargeUnit() == monster->getID());
	CHECK(aod->largeUnitTimeoutFrame() == first);
	CHECK(aod->largeUnitPos().x == monster->getPosition()->x);
	CHECK(aod->largeUnitRadius() == 17.0f);
	world.logic->runLogicFrame();
	crush->onCollide(monster, nullptr, nullptr); // the tracked one again keeps its frame
	CHECK(aod->largeUnitTimeoutFrame() == first);
}

TEST_CASE("AODCrushCollide: a DeadCollideSize that is no size fails the load (RW 0x42E976)")
{
	AODCrushWorld world;
	const std::string err = world.w.load("Object TestBadSize\n  KindOf = INFANTRY\n  DeadCollideSize = HUGE\nEnd\n");
	CHECK_MESSAGE(err.find("DeadCollideSize") != std::string::npos, err);
}
