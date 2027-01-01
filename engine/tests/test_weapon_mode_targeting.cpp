// OpenBFME. GPL-3.0. Enhanced-only targeting for melee/bow toggles, both editions.
#include "doctest.h"
#include "CombatTestUtil.h"
#include "StartTestUtil.h"
#include "Common/Thing/ThingFactory.h"
#include "GameLogic/SkirmishAI/AIThreatFinder.h"
#include "GameLogic/AI/AIClosestEnemy.h"
#include "GameLogic/ScriptEngine/AttackPriority.h"
#include "GameLogic/ScriptEngine/ScriptEngine.h"
#include "GameLogic/SkirmishAI/SkirmishAIData.h"
#include "GameLogic/SkirmishAI/SkirmishAIManager.h"
#include "GameLogic/WeaponSetToggle.h"

namespace
{
constexpr char objects[] = R"(
Object DualHero
  KindOf = HERO ARCHER INFANTRY CAN_ATTACK SELECTABLE
  VisionRange = 250
  Geometry = CYLINDER
  GeometryMajorRadius = 8
  GeometryMinorRadius = 8
  GeometryHeight = 20
  WeaponSet
    Conditions = None
    Weapon = PRIMARY BowWeapon
  End
  WeaponSet
    Conditions = WEAPONSET_TOGGLE_1
    Weapon = PRIMARY SwordWeapon
  End
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 100
  End
  Behavior = AIUpdateInterface ModuleTag_AI
    AutoAcquireEnemiesWhenIdle = Yes ATTACK_BUILDINGS
  End
  LocomotorSet
    Locomotor = WalkerLoco
    Condition = SET_NORMAL
    Speed = 55
  End
End
Object DualRangefinder
  KindOf = ARCHER INFANTRY CAN_ATTACK SELECTABLE
  ThreatBreakdown
    AIKindOf = ARCHER
  End
  WeaponSet
    Conditions = None
    Weapon = PRIMARY SwordWeapon
  End
  WeaponSet
    Conditions = WEAPONSET_TOGGLE_1
    Weapon = PRIMARY HordeRangefinder
  End
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 100
  End
  Behavior = AIUpdateInterface ModuleTag_AI
  End
End
Object DualRider
  KindOf = CAVALRY ARCHER CAN_ATTACK SELECTABLE
  WeaponSet
    Conditions = None
    Weapon = PRIMARY SwordWeapon
  End
  WeaponSet
    Conditions = WEAPONSET_TOGGLE_1
    Weapon = SECONDARY BowWeapon
  End
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 100
  End
  Behavior = AIUpdateInterface ModuleTag_AI
  End
End
Object TestStructure
  KindOf = STRUCTURE SELECTABLE
  Geometry = BOX
  GeometryMajorRadius = 8
  GeometryMinorRadius = 8
  GeometryHeight = 20
  ArmorSet
    Conditions = None
    Armor = PlainArmor
  End
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 100
  End
End
)";

struct ModeWorld : combattest::CombatWorld
{
	SkirmishAIStore store{ w.keys };
	ModeWorld() : CombatWorld(objects)
	{
		combat().setAutoAcquireEnabled(false);
		logic->setSimulationProfile(SimulationProfile::Uber);
		auto &archer = store.data().combatChains[1];
		archer.targetTypes[0] = 6; // STRUCTURE
		archer.targetPriorityModifiers[0] = -1.0f;
		logic->skirmishAI().setStore(&store);
	}
	~ModeWorld() { logic->skirmishAI().setStore(nullptr); }
};
} // namespace

TEST_CASE("weapon mode targeting: automatic bow acquisition follows the archer chain, explicit attacks remain legal")
{
	ModeWorld w;
	Object *hero = w.unit("DualHero", 'A', 300, 300);
	Object *building = w.unit("TestStructure", 'B', 360, 300);
	w.frames(2);
	auto *ai = hero->getAIUpdateInterface();
	REQUIRE(ai);
	const auto *info = ai->attackInfo();
	REQUIRE(info);
	auto scan = [&]() {
		return AI::findClosestEnemy(*hero, 200.0f, AI::CAN_ATTACK | AI::ATTACK_BUILDINGS | AI::AUTO_ACQUIRE, info, nullptr, 0);
	};
	CHECK(scan() == nullptr);
	CHECK(info->getPriority(*hero, *building, false) == 35.0f);
	WeaponSetToggle::setObjectWeaponSetFlag(*hero, WeaponSetToggle::WEAPONSET_TOGGLE_1, true);
	auto &infantry = w.store.data().combatChains[0];
	infantry.targetTypes[0] = 6;
	infantry.targetPriorityModifiers[0] = 40.0f;
	CHECK(info->getPriority(*hero, *building, true) == 35.5f);
	CHECK(scan() == building);
	WeaponSetToggle::setObjectWeaponSetFlag(*hero, WeaponSetToggle::WEAPONSET_TOGGLE_1, false);
	Object *soldier = w.unit("Dummy", 'B', 420, 300);
	w.frames(2);
	CHECK(scan() == soldier);
	const int player = w.playerIndex("Alice");
	w.select(player, { hero });
	w.attackMessage(player, building);
	w.frames(1);
	CHECK(ai->currentVictimId() == building->getID());
}

TEST_CASE("weapon mode targeting: profile, script overrides and mod combat chain values are respected")
{
	ModeWorld w;
	Object *hero = w.unit("DualHero", 'A', 300, 300);
	Object *building = w.unit("TestStructure", 'B', 360, 300);
	auto *ai = hero->getAIUpdateInterface();
	REQUIRE(ai);
	const auto *info = ai->attackInfo();
	REQUIRE(info);
	w.logic->setSimulationProfile(SimulationProfile::Faithful);
	CHECK(info->getPriority(*hero, *building, true) == 35.0f);
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.store.data().combatChains[1].targetPriorityModifiers[0] = 40.0f;
	CHECK(info->getPriority(*hero, *building, true) == 35.5f);
	ai->setAttackInfo(info);
	CHECK(info->getPriority(*hero, *building, true) == 35.0f);
}

TEST_CASE("weapon mode targeting: sword-first archer uses the melee chain and toggles to a non-projectile rangefinder")
{
	ModeWorld w;
	Object *unit = w.unit("DualRangefinder", 'A', 300, 300);
	Object *building = w.unit("TestStructure", 'B', 360, 300);
	auto *info = w.logic->scriptEngine().attackPriorities().getAttackInfo("DefaultAttackPriority");
	REQUIRE(info);
	w.store.data().combatChains[0].targetTypes[0] = 6;
	w.store.data().combatChains[0].targetPriorityModifiers[0] = 80.0f;
	CHECK(info->getPriority(*unit, *building, true) == 36.0f);
	WeaponSetToggle::setObjectWeaponSetFlag(*unit, WeaponSetToggle::WEAPONSET_TOGGLE_1, true);
	CHECK(info->getPriority(*unit, *building, true) == 0.0f);
}

TEST_CASE("weapon mode targeting: a secondary-only bow switches back to an unclassified rider's cavalry chain")
{
	ModeWorld w;
	auto &cavalry = w.store.data().combatChains[3];
	cavalry.targetTypes[0] = 6;
	cavalry.targetPriorityModifiers[0] = 80.0f;
	Object *rider = w.unit("DualRider", 'A', 300, 300);
	Object *building = w.unit("TestStructure", 'B', 360, 300);
	auto *ai = rider->getAIUpdateInterface();
	REQUIRE(ai);
	const auto *info = ai->attackInfo();
	REQUIRE(info);
	CHECK(info->getPriority(*rider, *building, true) == 36.0f);
	WeaponSetToggle::setObjectWeaponSetFlag(*rider, WeaponSetToggle::WEAPONSET_TOGGLE_1, true);
	CHECK(info->getPriority(*rider, *building, true) == 0.0f);
	WeaponSetToggle::setObjectWeaponSetFlag(*rider, WeaponSetToggle::WEAPONSET_TOGGLE_1, false);
	CHECK(info->getPriority(*rider, *building, true) == 36.0f);
}

TEST_CASE("weapon mode targeting: RotWK archer priorities name structures missing a threat classification")
{
	OPENBFME_REQUIRE_START(s);
	const auto &archer = s->world->skirmishAI().data().combatChains[1];
	CHECK(archer.targetTypes[0] == 6);
	CHECK(archer.targetPriorityModifiers[0] == -1.0f);
	for (const char *name : { "GondorFarm", "MordorOrcPit" })
	{
		const auto *building = s->world->things().findTemplate(name);
		REQUIRE(building);
		CHECK(AIThreatFinder::threatCategory(*building) == -1);
	}
}
