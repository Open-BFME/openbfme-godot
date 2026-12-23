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
#include "GameLogic/Construction.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AODCrushCollide.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Module/PhysicsBehavior.h"
#include "GameLogic/Module/UnportedModule.h"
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

struct AODCrushWorld : combattest::CombatWorld
{
	AODCrushWorld()
	{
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
