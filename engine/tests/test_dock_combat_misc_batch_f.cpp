// OpenBFME unit tests: Wave 3 Batch F behavior modules. GPL-3.0.

#include "doctest.h"
#include "CombatTestUtil.h"
#include "ObjectTestUtil.h"
#include "PeImage.h"
#include "RetailTestMount.h"

#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameClient/MapHordeSpawn.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DDrawModules.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Module/DemoTrapUpdate.h"
#include "GameLogic/Module/BattlePlanUpdate.h"
#include "GameLogic/Module/HijackerUpdate.h"
#include "GameLogic/Module/LogicModules.h"
#include "GameLogic/Module/MonsterDockUpdate.h"
#include "GameLogic/Module/MissileUpdate.h"
#include "GameLogic/Module/OpenContainBehaviorModule.h"
#include "GameLogic/Module/PropagandaTowerBehavior.h"
#include "GameLogic/Module/RadarUpdate.h"
#include "GameLogic/Module/RepairDockUpdate.h"

#include <cstdlib>
#include <cstdint>
#include <initializer_list>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace
{
template <class T>
std::string parseBlock(T &data, const std::string &name, const std::string &body, int *code = nullptr)
{
	initest::Fixture fixture;
	fixture.env.blocks.registerBlock(name, [&data](INI *ini) {
		MultiIniFieldParse fields;
		T::buildFieldParse(fields);
		ini->initFromINIMulti(&data, fields);
	});
	return initest::loadError(fixture.env, "batch-f.ini", name + "\n" + body + "\nEnd\n", INI_LOAD_OVERWRITE, code);
}

struct BatchFWorld : objtest::World
{
	BatchFWorld()
	{
		W3DDrawModules::registerTypedDrawModuleData(modules);
		MapHordeSpawn::bindHordeContainData(modules);
		LogicModules::registerAll(modules);
	}
};

void requirePorted(ModuleFactory &modules, const char *name)
{
	const ModuleFactory::ModuleTemplate *module = modules.findModuleTemplate(name, MODULETYPE_BEHAVIOR);
	REQUIRE(module);
	CHECK(module->typed);
	CHECK(module->portedModule);
}

void requireBinaryFieldTable(const retailtest::PeImage &image, std::uint32_t address, std::initializer_list<const char *> expected)
{
	std::vector<std::string> actual;
	for (std::uint32_t row = 0; row < 128; ++row)
	{
		const std::uint32_t nameAddress = image.u32At(address + row * 16);
		if (nameAddress == 0)
		{
			break;
		}
		actual.push_back(image.cstring(nameAddress));
	}
	std::vector<std::string> wanted;
	for (const char *name : expected) wanted.emplace_back(name);
	std::ostringstream details;
	for (size_t i = 0; i < actual.size(); ++i) details << (i ? ", " : "") << actual[i];
	CHECK_MESSAGE(actual == wanted, "FieldParse table 0x" << std::hex << address << " has " << actual.size() << " rows: " << details.str());
}
} // namespace

TEST_CASE("batch F: every module-specific FieldParse table matches both retail binaries")
{
	const char *rotwkPath = std::getenv("RW_GAME_DAT");
	const char *bfme2Path = std::getenv("BFME2_GAME_DAT");
	if (!rotwkPath || !*rotwkPath || !bfme2Path || !*bfme2Path)
	{
		retailtest::printSkip("batch F FieldParse binary tables (set RW_GAME_DAT and BFME2_GAME_DAT)");
		return;
	}
	const retailtest::PeImage rotwk(rotwkPath);
	const retailtest::PeImage bfme2(bfme2Path);
	const auto check = [&](std::uint32_t rw, std::uint32_t b2, std::initializer_list<const char *> names) {
		requireBinaryFieldTable(rotwk, rw, names);
		requireBinaryFieldTable(bfme2, b2, names);
	};
	check(0xC66600, 0xC4FF58, { "SpecialPowerTemplate", "BombardmentPlanAnimationTime", "HoldTheLinePlanAnimationTime", "SearchAndDestroyPlanAnimationTime",
		"TransitionIdleTime", "BombardmentPlanUnpackSoundName", "BombardmentPlanPackSoundName", "BombardmentMessageLabel", "BombardmentAnnouncementName",
		"SearchAndDestroyPlanUnpackSoundName", "SearchAndDestroyPlanIdleLoopSoundName", "SearchAndDestroyPlanPackSoundName", "SearchAndDestroyMessageLabel",
		"SearchAndDestroyAnnouncementName", "HoldTheLinePlanUnpackSoundName", "HoldTheLinePlanPackSoundName", "HoldTheLineMessageLabel", "HoldTheLineAnnouncementName",
		"ValidMemberKindOf", "InvalidMemberKindOf", "BattlePlanChangeParalyzeTime", "HoldTheLinePlanArmorDamageScalar", "SearchAndDestroyPlanSightRangeScalar",
		"StrategyCenterSearchAndDestroySightRangeScalar", "StrategyCenterSearchAndDestroyDetectsStealth", "StrategyCenterHoldTheLineMaxHealthScalar",
		"StrategyCenterHoldTheLineMaxHealthChangeType", "VisionObjectName" });
	check(0xC65580, 0xC4EEC8, { "DefaultProximityMode", "DetonationWeaponSlot", "ProximityModeWeaponSlot", "ManualModeWeaponSlot", "TriggerDetonationRange",
		"IgnoreTargetTypes", "ScanRate", "AutoDetonationWithFriendsInvolved", "DetonationWeapon", "DetonateWhenKilled" });
	check(0xC08628, 0xBF2318, { "AttachToTargetBone", "ParachuteName" });
	check(0xC69EC0, 0xC53470, { "FuelLifetime", "IgnitionDelay", "DistanceToTravelBeforeTurning", "DistanceToTargetBeforeDiving", "IgnitionFX", "DetonateOnNoFuel", "ExhaustTemplate",
		"GarrisonHitKillRequiredKindOf", "GarrisonHitKillForbiddenKindOf", "GarrisonHitKillCount", "GarrisonHitKillFX" });
	check(0xC87674, 0xC702CC, { "NumberApproachPositions", "AllowsPassthrough" });
	check(0xC686DC, 0xC51CE4, { "DockableObjectFilter", "DockedAnimationTime" });
	check(0xC68608, 0xBEEAF8, { "TimeForFullHeal" });
	check(0xC08208, 0xBF1EF8, { "RadarExtendTime" });
	check(0xC59F30, 0xC438B0, { "ContainMax", "EnterSound", "ExitSound", "DamagePercentToUnits", "PassengerFilter", "ManualPickUpFilter",
		"PassengersTestCollisionHeight", "PassengersInTurret", "NumberOfExitPaths", "DoorOpenTime", "AllowOwnPlayerInsideOverride", "AllowAlliesInside",
		"AllowEnemiesInside", "AllowNeutralInside", "ShowPips", "CollidePickup", "PassengerBonePrefix", "BoneSpecificConditionState", "EjectPassengersOnDeath",
		"KillPassengersOnDeath", "Enabled", "ObjectStatusOfContained", "ModifierToGiveOnExit", "ModifierRequiredTime" });
	check(0xC76BD8, 0xC5FFA0, { "DeathTypes", "ExemptStatus", "RequiredStatus", "DamageAmountRequired", "MinKillerAngle", "MaxKillerAngle" });
	check(0xC5FB38, 0xC49368, { "Radius", "DelayBetweenUpdates", "HealPercentEachSecond", "UpgradedHealPercentEachSecond", "PulseFX", "UpgradeRequired", "UpgradedPulseFX" });
}

TEST_CASE("batch F: all registered behavior classes have concrete typed factory bindings")
{
	BatchFWorld world;
	for (const char *name : { "BattlePlanUpdate", "DemoTrapUpdate", "HijackerUpdate", "MissileUpdate", "MonsterDockUpdate", "OpenContain",
		 "PropagandaTowerBehavior", "RadarUpdate", "RepairDockUpdate" })
	{
		requirePorted(world.modules, name);
	}
}

TEST_CASE("batch F: module data field tables parse exact retail field names and values")
{
	BattlePlanUpdateModuleData battlePlan;
	REQUIRE(parseBlock(battlePlan, "Behavior", "SpecialPowerTemplate = TestPower\nBombardmentPlanAnimationTime = 1100\nHoldTheLinePlanAnimationTime = 1200\nSearchAndDestroyPlanAnimationTime = 1400\nTransitionIdleTime = 500\nBombardmentPlanUnpackSoundName = NoSound\nBombardmentPlanPackSoundName = NoSound\nBombardmentMessageLabel = Message_Bombard\nBombardmentAnnouncementName = NoSound\nSearchAndDestroyPlanUnpackSoundName = NoSound\nSearchAndDestroyPlanIdleLoopSoundName = NoSound\nSearchAndDestroyPlanPackSoundName = NoSound\nSearchAndDestroyMessageLabel = Message_Search\nSearchAndDestroyAnnouncementName = NoSound\nHoldTheLinePlanUnpackSoundName = NoSound\nHoldTheLinePlanPackSoundName = NoSound\nHoldTheLineMessageLabel = Message_Hold\nHoldTheLineAnnouncementName = NoSound\nValidMemberKindOf = INFANTRY\nInvalidMemberKindOf = STRUCTURE\nBattlePlanChangeParalyzeTime = 2000\nHoldTheLinePlanArmorDamageScalar = 0.7\nSearchAndDestroyPlanSightRangeScalar = 1.2\nStrategyCenterSearchAndDestroySightRangeScalar = 1.3\nStrategyCenterSearchAndDestroyDetectsStealth = Yes\nStrategyCenterHoldTheLineMaxHealthScalar = 1.5\nStrategyCenterHoldTheLineMaxHealthChangeType = PRESERVE_RATIO\nVisionObjectName = PlanVision").empty());
	CHECK(battlePlan.m_specialPowerTemplateName == "TestPower");
	CHECK(battlePlan.m_bombardmentSounds[0].empty());
	CHECK(battlePlan.m_bombardmentSounds[1].empty());
	CHECK(battlePlan.m_bombardmentSounds[2].empty());
	CHECK(battlePlan.m_searchAndDestroySounds[0].empty());
	CHECK(battlePlan.m_searchAndDestroySounds[1].empty());
	CHECK(battlePlan.m_searchAndDestroySounds[2].empty());
	CHECK(battlePlan.m_searchAndDestroySounds[3].empty());
	CHECK(battlePlan.m_holdTheLineSounds[0].empty());
	CHECK(battlePlan.m_holdTheLineSounds[1].empty());
	CHECK(battlePlan.m_holdTheLineSounds[2].empty());
	CHECK(battlePlan.m_bombardmentPlanAnimationFrames == 6u);
	CHECK(battlePlan.m_holdTheLinePlanAnimationFrames == 6u);
	CHECK(battlePlan.m_searchAndDestroyPlanAnimationFrames == 7u);
	CHECK(battlePlan.m_transitionIdleFrames == 3u);
	CHECK(battlePlan.m_bombardmentMessageLabel == "Message_Bombard");
	CHECK(battlePlan.m_searchAndDestroyMessageLabel == "Message_Search");
	CHECK(battlePlan.m_holdTheLineMessageLabel == "Message_Hold");
	CHECK(battlePlan.m_battlePlanParalyzeFrames == 10u);
	CHECK(battlePlan.m_holdTheLineArmorDamageScalar == 0.7f);
	CHECK(battlePlan.m_searchAndDestroySightRangeScalar == 1.2f);
	CHECK(battlePlan.m_strategyCenterSearchAndDestroySightRangeScalar == 1.3f);
	CHECK(battlePlan.m_strategyCenterSearchAndDestroyDetectsStealth == true);
	CHECK(battlePlan.m_strategyCenterHoldTheLineMaxHealthScalar == 1.5f);
	CHECK(battlePlan.m_strategyCenterHoldTheLineMaxHealthChangeType == 1);
	CHECK(battlePlan.m_visionObjectName == "PlanVision");
	BattlePlanUpdateModuleData battlePlanTail;
	REQUIRE(parseBlock(battlePlanTail, "Behavior", "StrategyCenterHoldTheLineMaxHealthChangeType = HEALTH").empty());
	CHECK(battlePlanTail.m_strategyCenterHoldTheLineMaxHealthChangeType == 17);
	REQUIRE(parseBlock(battlePlanTail, "Behavior", "StrategyCenterHoldTheLineMaxHealthChangeType = INVULNERABLE").empty());
	CHECK(battlePlanTail.m_strategyCenterHoldTheLineMaxHealthChangeType == 30);
	CHECK(BattlePlanUpdate::stopLine().rfind("[S-7793]", 0) == 0);
	CHECK(HijackerUpdate::stopLine().rfind("[S-7792]", 0) == 0);
	CHECK(MissileUpdate::stopLine().rfind("[S-7791]", 0) == 0);
	CHECK(MissileUpdate::bridgeStopLine().rfind("[S-7795]", 0) == 0);
	CHECK(RadarUpdate::stopLine().rfind("[S-7794]", 0) == 0);
	CHECK(MonsterDockUpdate::stopLine().rfind("[S-7790]", 0) == 0);

	DemoTrapUpdateModuleData demo;
	REQUIRE(parseBlock(demo, "Behavior", "DefaultProximityMode = Yes\nDetonationWeaponSlot = SECONDARY\nTriggerDetonationRange = 125\nScanRate = 500\nDetonationWeapon = None\nDetonateWhenKilled = Yes").empty());
	CHECK(demo.m_defaultProximityMode == true);
	CHECK(demo.m_detonationWeaponSlot == 1);
	CHECK(demo.m_triggerDetonationRange == 125.0f);
	CHECK(demo.m_scanRate == 3u);
	CHECK(demo.m_detonationWeapon == nullptr);
	CHECK(demo.m_detonateWhenKilled == true);
	REQUIRE(parseBlock(demo, "Behavior", "DetonationWeapon = UnknownDemoTrapWeapon").empty());
	CHECK(demo.m_detonationWeapon == nullptr);

	HijackerUpdateModuleData hijacker;
	REQUIRE(parseBlock(hijacker, "Behavior", "AttachToTargetBone = ROOT\nParachuteName = TestParachute").empty());
	CHECK(hijacker.m_attachToBone == "ROOT");
	CHECK(hijacker.m_parachuteName == "TestParachute");

	PropagandaTowerBehaviorModuleData propaganda;
	REQUIRE(parseBlock(propaganda, "Behavior", "Radius = 240\nDelayBetweenUpdates = 1100\nHealPercentEachSecond = 2%\nUpgradedHealPercentEachSecond = 4%\nPulseFX = None\nUpgradeRequired = Upgrade_Test\nUpgradedPulseFX = None").empty());
	CHECK(propaganda.m_radius == 240.0f);
	CHECK(propaganda.m_delayBetweenUpdates == 6u);
	CHECK(propaganda.m_healPercentEachSecond == 0.02f);
	CHECK(propaganda.m_upgradedHealPercentEachSecond == 0.04f);
	CHECK(propaganda.m_upgradeRequired == "Upgrade_Test");
	CHECK(propaganda.m_pulseFX.empty());
	CHECK(propaganda.m_upgradedPulseFX.empty());

	RadarUpdateModuleData radar;
	REQUIRE(parseBlock(radar, "Behavior", "RadarExtendTime = 1100").empty());
	CHECK(radar.m_radarExtendTime == 5.5f);

	MissileUpdateModuleData missile;
	REQUIRE(parseBlock(missile, "Behavior", "FuelLifetime = 3100\nIgnitionDelay = 500\nDistanceToTravelBeforeTurning = 150\nDistanceToTargetBeforeDiving = 75\nIgnitionFX = None\nDetonateOnNoFuel = Yes\nExhaustTemplate = MissileExhaust\nGarrisonHitKillCount = 3").empty());
	CHECK(missile.m_fuelLifetime == 16u);
	CHECK(missile.m_ignitionDelay == 3u);
	CHECK(missile.m_distanceToTravelBeforeTurning == 150.0f);
	CHECK(missile.m_distanceToTargetBeforeDiving == 75.0f);
	CHECK(missile.m_ignitionFX.empty());
	CHECK(missile.m_detonateOnNoFuel == true);
	CHECK(missile.m_exhaustTemplate == "MissileExhaust");
	CHECK(missile.m_garrisonHitKillCount == 3u);

	RepairDockUpdateModuleData repair;
	REQUIRE(parseBlock(repair, "Behavior", "NumberApproachPositions = -1\nAllowsPassthrough = No\nTimeForFullHeal = 2100").empty());
	CHECK(repair.m_numberApproachPositions == -1);
	CHECK(repair.m_isAllowPassthrough == false);
	CHECK(repair.m_framesForFullHeal == 10.5f);

	MonsterDockUpdateModuleData monster;
	REQUIRE(parseBlock(monster, "Behavior", "NumberApproachPositions = -1\nDockedAnimationTime = 1500").empty());
	CHECK(monster.m_numberApproachPositions == -1);
	CHECK(monster.m_dockedAnimationTime == 8u);

	OpenContainBehaviorModuleData contain;
	REQUIRE(parseBlock(contain, "Behavior", "ContainMax = 4\nAllowAlliesInside = Yes\nDamagePercentToUnits = 0%\nDoorOpenTime = 1100").empty());
	CHECK(contain.m_open.m_containMax == 4);
	CHECK(contain.m_open.m_allowAlliesInside == true);
	CHECK(contain.m_open.m_damagePercentToUnits == 0.0f);
	CHECK(contain.m_open.m_doorOpenTime == 6u);
}

TEST_CASE("batch F: PropagandaTowerBehavior xfer preserves object order and RepairDockUpdate matches retail m_lastRepair")
{
	combattest::CombatWorld world("");
	REQUIRE(world.w.load(
		"Object BatchFPropTower\n"
		"  KindOf = STRUCTURE\n"
		"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n"
		"  Behavior = PropagandaTowerBehavior ModuleTag_Prop\n"
		"    Radius = 200\n    DelayBetweenUpdates = 200\n    HealPercentEachSecond = 5%\n  End\n"
		"End\n"
		"Object BatchFRepairDock\n"
		"  KindOf = STRUCTURE\n"
		"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n"
		"  Behavior = RepairDockUpdate ModuleTag_Dock\n"
		"    TimeForFullHeal = 1000\n"
		"  End\n"
		"End\n"
		"Object BatchFUnit\n"
		"  KindOf = INFANTRY SELECTABLE SCORE\n"
		"  Geometry = CYLINDER\n  GeometryMajorRadius = 8\n  GeometryHeight = 16\n"
		"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n"
		"End\n",
		INI_LOAD_OVERWRITE, "batch_f_runtime.ini").empty());

	Object *tower = world.unit("BatchFPropTower", 'A', 100.0f, 100.0f);
	Object *u1 = world.unit("BatchFUnit", 'A', 120.0f, 100.0f);
	Object *u2 = world.unit("BatchFUnit", 'A', 130.0f, 100.0f);
	REQUIRE(tower != nullptr);
	REQUIRE(u1 != nullptr);
	REQUIRE(u2 != nullptr);
	world.frames(3);
	auto *prop = dynamic_cast<PropagandaTowerBehavior *>(tower->findModule("PropagandaTowerBehavior"));
	REQUIRE(prop != nullptr);
	REQUIRE(prop->insideObjects().size() == 2u);
	const std::list<ObjectID> beforeList = prop->insideObjects();

	auto crcOf = [](const BehaviorModule &m) {
		StateHasher h;
		m.crc(h);
		return h.value();
	};
	const std::uint32_t beforeCrc = crcOf(*prop);
	XferSave save1;
	prop->xfer(save1);
	const std::vector<std::uint8_t> bytes1 = save1.data();
	XferLoad load1(bytes1);
	prop->xfer(load1);
	CHECK(load1.atEnd());
	CHECK(prop->insideObjects() == beforeList);
	CHECK(crcOf(*prop) == beforeCrc);
	XferSave save2;
	prop->xfer(save2);
	CHECK(save2.data() == bytes1);

	// Capture to neutral clears influence and sleeps forever; recapture to player A wakes and rescans (BFME2 RVA 0x00481A6E).
	Player *neutral = world.logic->players().getNeutralPlayer();
	Player *playerA = tower->getControllingPlayer();
	REQUIRE(neutral != nullptr);
	REQUIRE(playerA != nullptr);
	prop->onCapture(playerA, neutral);
	CHECK(prop->insideObjects().empty());
	CHECK(prop->friend_getNextCallFrame() == (UnsignedInt)UPDATE_SLEEP_FOREVER);
	prop->onCapture(neutral, playerA);
	CHECK(prop->friend_getNextCallFrame() != (UnsignedInt)UPDATE_SLEEP_FOREVER);
	world.frames(3);
	CHECK(prop->insideObjects().size() == 2u);

	Object *dockObj = world.unit("BatchFRepairDock", 'A', 300.0f, 100.0f);
	Object *hurt1 = world.unit("BatchFUnit", 'A', 310.0f, 100.0f);
	Object *hurt2 = world.unit("BatchFUnit", 'A', 320.0f, 100.0f);
	auto *dock = dynamic_cast<RepairDockUpdate *>(dockObj->findModule("RepairDockUpdate"));
	REQUIRE(dock != nullptr);
	hurt1->getBodyModule()->setInitialHealth(50); // missing 50 / 5 frames = +10/frame
	hurt2->getBodyModule()->setInitialHealth(80); // missing 20 / 5 frames = +4/frame
	CHECK(dock->action(*hurt1, nullptr));
	CHECK(hurt1->getBodyModule()->getHealth() == 60.0f);
	// Retail RW 0x008A4978 / BFME2 RVA 0x004A12CD checks only m_lastRepair == INVALID_ID until full health clears it.
	CHECK(dock->action(*hurt2, nullptr));
	CHECK(hurt2->getBodyModule()->getHealth() == 90.0f);
	CHECK(dock->action(*hurt2, nullptr));
	CHECK(hurt2->getBodyModule()->getHealth() == 100.0f);
	CHECK_FALSE(dock->action(*hurt2, nullptr)); // clears m_lastRepair
	hurt1->getBodyModule()->setInitialHealth(75); // missing 25 / 5 frames = +5/frame
	CHECK(dock->action(*hurt1, nullptr));
	CHECK(hurt1->getBodyModule()->getHealth() == 80.0f);
}
