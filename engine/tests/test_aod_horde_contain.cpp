// OpenBFME unit tests. GPL-3.0.
// AODHordeContain (RW 0x64b80a / 0x64b845 / 0xc5ce50; BFME2 0x0047A2E1 / 0x0047A3CB / 0x0047B2AA / 0x0047B2FB):
// INI parsing of all 18 AOD fields + inherited HordeContain fields, payload creation and member level grant,
// AISpecialPowerUpdate::decideAssistBattle (RW 0xA0260A) with an AOD horde in range, tracked large unit refresh,
// crc sensitivity, v2 xfer round-trip, and v1 pre-port UnportedUpdateModule save-migration load.

#include "doctest.h"

#include "CombatTestUtil.h"

#include "Common/Player.h"
#include "Common/SpecialPower.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameClient/ControlBarCommands.h"
#include "GameLogic/ExperienceLevels.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AISpecialPowerUpdate.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/Object/Contain/AODHordeContain.h"
#include "GameLogic/Object/ExperienceTracker.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SkirmishAI/AITacticalAI.h"
#include "GameLogic/SkirmishAI/SkirmishAIData.h"
#include "GameLogic/SkirmishAI/SkirmishAIManager.h"
#include "GameLogic/SnapshotXfer.h"

#include <cstdint>
#include <string>
#include <vector>

namespace
{
const char kAODHordeINI[] =
	"ExperienceLevel TestOathLevel1\n"
	"  TargetNames = TestOathbreaker\n"
	"  RequiredExperience = 1\n"
	"  Rank = 1\n"
	"End\n"
	"ExperienceLevel TestOathLevel2\n"
	"  TargetNames = TestOathbreaker\n"
	"  RequiredExperience = 50\n"
	"  Rank = 2\n"
	"End\n"
	"SpecialPower SpecialAbilityAssistBuff\n"
	"  Enum = SPECIAL_SPELL_BOOK_HEAL\n"
	"  ReloadTime = 1000\n"
	"End\n"
	"CommandButton Command_TestAssistBuff\n"
	"  Command = SPECIAL_POWER\n"
	"  SpecialPower = SpecialAbilityAssistBuff\n"
	"End\n"
	"Object TestOathbreaker\n"
	"  KindOf = INFANTRY CAN_ATTACK SELECTABLE\n"
	"  IsTrainable = Yes\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 200\n"
	"  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"  End\n"
	"End\n"
	"Object TestOathbreakerHorde\n"
	"  KindOf = HORDE MELEE_HORDE CAN_ATTACK SELECTABLE\n"
	"  Body = ImmortalBody ModuleTag_Body\n"
	"    MaxHealth = 1\n"
	"  End\n"
	"  Behavior = HordeAIUpdate ModuleTag_AI\n"
	"  End\n"
	"  Behavior = AODHordeContain ModuleTag_HordeContain\n"
	"    Slots = 4\n"
	"    InitialPayload = TestOathbreaker 4\n"
	"    RankInfo = RankNumber:1 UnitType:TestOathbreaker Position:X:10 Y:10 Position:X:10 Y:-10 Position:X:-10 Y:10 Position:X:-10 Y:-10\n"
	"    FrequencyScale = 0.35\n"
	"    FrequencyRandomness = 0.15\n"
	"    AmplitudeScale = 12.5\n"
	"    AmplitudeRandomness = 3.25\n"
	"    StillAmplitude = 1.5\n"
	"    FrequencyScaleZ = 0.25\n"
	"    FrequencyRandomnessZ = 0.1\n"
	"    AmplitudeScaleZ = 6.0\n"
	"    AmplitudeRandomnessZ = 2.0\n"
	"    StillAmplitudeZ = 0.75\n"
	"    OathFulfilledZFactor = 1.8\n"
	"    LargeUnitHeightFactor = 0.6\n"
	"    LargeUnitMinHeight = 5.0\n"
	"    LargeUnitMaxHeight = 80.0\n"
	"    LargeUnitTimeout = 2000\n"
	"    LargeUnitTailOff = 1.5\n"
	"    ScatterSpeedFactor = 0.45\n"
	"    ScatterRandomness = 0.55\n"
	"  End\n"
	"End\n"
	"Object TestOathbreakerHordeDefaults\n"
	"  KindOf = HORDE MELEE_HORDE CAN_ATTACK SELECTABLE\n"
	"  Body = ImmortalBody ModuleTag_Body\n"
	"    MaxHealth = 1\n"
	"  End\n"
	"  Behavior = AODHordeContain ModuleTag_HordeContain\n"
	"    Slots = 2\n"
	"    InitialPayload = TestOathbreaker 2\n"
	"    RankInfo = RankNumber:1 UnitType:TestOathbreaker Position:X:10 Y:0 Position:X:-10 Y:0\n"
	"  End\n"
	"End\n"
	"Object TestLargeUnit\n"
	"  KindOf = MONSTER CAN_ATTACK SELECTABLE\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 20.0\n"
	"  GeometryHeight = 42.0\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 1000\n"
	"  End\n"
	"End\n"
	"Object TestAssistCaster\n"
	"  KindOf = STRUCTURE SELECTABLE\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 500\n"
	"  End\n"
	"  Behavior = SpecialPowerModule ModuleTag_AssistPower\n"
	"    SpecialPowerTemplate = SpecialAbilityAssistBuff\n"
	"  End\n"
	"  Behavior = AISpecialPowerUpdate ModuleTag_AssistAI\n"
	"    CommandButtonName = Command_TestAssistBuff\n"
	"    SpecialPowerAIType = AI_SPELLBOOK_ASSIST_BATTLE_BUFF\n"
	"  End\n"
	"End\n"
	"Object TestFighter\n"
	"  KindOf = INFANTRY CAN_ATTACK SELECTABLE\n"
	"  WeaponSet\n"
	"    Conditions = None\n"
	"    Weapon = PRIMARY BoneBow\n"
	"  End\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 200\n"
	"  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"  End\n"
	"End\n";

struct AODHordeWorld : combattest::CombatWorld
{
	SpecialPowerStore powers;
	SpecialPowerStore *savedPowers = TheSpecialPowerStore;
	CommandStore commands;
	CommandStore *savedCommands = TheCommandStore;
	ExperienceLevelSystem levels;
	ExperienceLevelSystem *savedLevels = TheExperienceLevelSystem;

	AODHordeWorld()
	{
		TheSpecialPowerStore = &powers;
		TheCommandStore = &commands;
		TheExperienceLevelSystem = &levels;
		w.fx.env.blocks.registerBlock("SpecialPower", [](INI *ini) { SpecialPowerStore::parseSpecialPowerDefinitionGlobal(ini); });
		w.fx.env.blocks.registerBlock("CommandButton", [](INI *ini) { CommandStore::parseCommandButtonDefinitionGlobal(ini); });
		levels.registerBlocks(w.fx.env.blocks);
		const std::string err = w.load(kAODHordeINI);
		REQUIRE_MESSAGE(err.empty(), err);
	}
	~AODHordeWorld()
	{
		TheSpecialPowerStore = savedPowers;
		TheCommandStore = savedCommands;
		TheExperienceLevelSystem = savedLevels;
	}
};
} // namespace

TEST_CASE("AODHordeContain: parses all 18 AOD fields and defaults, creates payload, and grants next level on containing")
{
	AODHordeWorld world;
	Object *horde = world.unit("TestOathbreakerHorde", 'A', 100.0f, 100.0f);
	REQUIRE(horde != nullptr);

	auto *aod = dynamic_cast<AODHordeContain *>(horde->getContain());
	REQUIRE(aod != nullptr);
	CHECK(horde->getContain()->getHordeContainInterface() != nullptr);

	// All 18 parsed fields (RotWK table 0xc5ce50).
	const AODHordeContainModuleData &d = aod->aodData();
	CHECK(d.m_frequencyScale == 0.35f);
	CHECK(d.m_frequencyRandomness == 0.15f);
	CHECK(d.m_amplitudeScale == 12.5f);
	CHECK(d.m_amplitudeRandomness == 3.25f);
	CHECK(d.m_stillAmplitude == 1.5f);
	CHECK(d.m_frequencyScaleZ == 0.25f);
	CHECK(d.m_frequencyRandomnessZ == 0.1f);
	CHECK(d.m_amplitudeScaleZ == 6.0f);
	CHECK(d.m_amplitudeRandomnessZ == 2.0f);
	CHECK(d.m_stillAmplitudeZ == 0.75f);
	CHECK(d.m_oathFulfilledZFactor == 1.8f);
	CHECK(d.m_largeUnitHeightFactor == 0.6f);
	CHECK(d.m_largeUnitMinHeight == 5.0f);
	CHECK(d.m_largeUnitMaxHeight == 80.0f);
	CHECK(d.m_largeUnitTimeout == 10u); // 2000ms at 5 logic frames/sec
	CHECK(d.m_largeUnitTailOff == 1.5f);
	CHECK(d.m_scatterSpeedFactor == 0.45f);
	CHECK(d.m_scatterRandomness == 0.55f);

	// Defaults (BFME2 0x0047A2E1).
	Object *defHorde = world.unit("TestOathbreakerHordeDefaults", 'A', 200.0f, 100.0f);
	REQUIRE(defHorde != nullptr);
	auto *defAod = dynamic_cast<AODHordeContain *>(defHorde->getContain());
	REQUIRE(defAod != nullptr);
	CHECK(defAod->aodData().m_oathFulfilledZFactor == 1.0f);
	CHECK(defAod->aodData().m_largeUnitHeightFactor == 0.45f);
	CHECK(defAod->aodData().m_largeUnitMinHeight == 0.0f);
	CHECK(defAod->aodData().m_largeUnitMaxHeight == 999999.0f);
	CHECK(defAod->aodData().m_largeUnitTimeout == 2u);
	CHECK(defAod->aodData().m_largeUnitTailOff == 1.0f);
	CHECK(defAod->aodData().m_scatterSpeedFactor == 0.3f);
	CHECK(defAod->aodData().m_scatterRandomness == 0.4f);

	// Payload created and each member granted next level via onContaining (BFME2 0x0047A3CB).
	REQUIRE(aod->getContainCount() == 4u);
	CHECK(aod->averageMemberHealthRatio() == 1.0f);
	for (const Object *member : *aod->getContainedItemsList())
	{
		REQUIRE(member != nullptr);
		CHECK(member->getContainedBy() == horde);
		REQUIRE(member->getExperienceTracker() != nullptr);
		CHECK(member->getExperienceTracker()->getRank() == 2);
	}
}

TEST_CASE("AODHordeContain: AISpecialPowerUpdate decideAssistBattle (RW 0xA0260A) succeeds with AOD horde in range")
{
	AODHordeWorld world;
	// Initialize skirmish AI records so AITacticalAI::recordOf populates the army list for side B (computer player).
	SkirmishAIStore aiStore{ world.w.keys };
	INIEnvironment aiEnv;
	aiStore.registerBlocks(aiEnv.blocks);
	{
		INI ini(aiEnv);
		const std::string text = "SkirmishAIData\nEnd\n";
		ini.loadMemory("skirmishaidata.ini", std::vector<std::uint8_t>(text.begin(), text.end()), INI_LOAD_OVERWRITE);
	}
	world.logic->skirmishAI().setStore(&aiStore);
	REQUIRE(world.logic->skirmishAI().newGame(true) == 1);
	// Side B (computer): caster + a wounded allied fighter attacking the enemy AOD horde.
	Object *caster = world.unit("TestAssistCaster", 'B', 100.0f, 100.0f);
	Object *ally = world.unit("TestFighter", 'B', 150.0f, 100.0f);
	// Side A (playable): Army of the Dead horde within 350 range of the fighting ally.
	Object *aodHorde = world.unit("TestOathbreakerHorde", 'A', 200.0f, 100.0f);
	REQUIRE(caster != nullptr);
	REQUIRE(ally != nullptr);
	REQUIRE(aodHorde != nullptr);
	REQUIRE(dynamic_cast<const HordeContain *>(aodHorde->getContain()) != nullptr);

	// Locate the AISpecialPowerUpdate on the caster and initialize before running logic frames.
	AISpecialPowerUpdate *assistAI = nullptr;
	for (const std::unique_ptr<BehaviorModule> &m : caster->modules())
	{
		if (auto *u = dynamic_cast<AISpecialPowerUpdate *>(m.get()))
		{
			assistAI = u;
			break;
		}
	}
	REQUIRE(assistAI != nullptr);
	assistAI->initAsIfInCommandSetForTest();
	REQUIRE(assistAI->decision() != nullptr);

	// Wound the ally so battleStats otherRatio < 0.99 and order it to attack the AOD horde so it is a busy army unit.
	auto *allyBody = dynamic_cast<ActiveBody *>(ally->getBodyModule());
	REQUIRE(allyBody != nullptr);
	allyBody->internalChangeHealth(-100.0f);
	REQUIRE(ally->getAIUpdateInterface() != nullptr);
	REQUIRE(ally->getAIUpdateInterface()->aiAttackObject(aodHorde, CMD_FROM_AI));
	world.logic->runLogicFrame();
	const std::vector<ObjectID> &aiArmy = AITacticalAI::recordOf(*world.logic, caster->getControllingPlayer()->getPlayerIndex()).army();
	REQUIRE(std::find(aiArmy.begin(), aiArmy.end(), ally->getID()) != aiArmy.end());

	// Before AODHordeContain was ported, battleStats threw std::logic_error("AISpecialPowerUpdate RW 0xA0260A: a horde without a horde contain").
	// Setting assistUnit / assistTarget proves battleStats scanned the AODHordeContain horde and evaluated averageMemberHealthRatio().
	CHECK_NOTHROW(assistAI->decideNow());
	CHECK(assistAI->decision()->assistUnit == ally->getID());
	CHECK(assistAI->decision()->assistTarget == ally->getID());
	world.logic->skirmishAI().reset();
}

TEST_CASE("AODHordeContain: refreshTrackedLargeUnit, crc sensitivity, xfer round-trip, and v1 legacy load")
{
	AODHordeWorld world;
	Object *horde = world.unit("TestOathbreakerHorde", 'A', 100.0f, 100.0f);
	Object *giant = world.unit("TestLargeUnit", 'B', 140.0f, 160.0f);
	REQUIRE(horde != nullptr);
	REQUIRE(giant != nullptr);

	auto *aod = dynamic_cast<AODHordeContain *>(horde->getContain());
	REQUIRE(aod != nullptr);

	StateHasher hBefore;
	aod->crc(hBefore);

	aod->setTrackedLargeUnit(giant->getID(), 45u, 0.75f);
	CHECK(aod->trackedLargeUnit() == giant->getID());
	CHECK(aod->largeUnitTimeoutFrame() == 45u);
	CHECK(aod->largeUnitBlend() == 0.75f);
	CHECK(aod->largeUnitRadius() == 17.0f);
	CHECK(aod->largeUnitHeight() == 42.0f);
	CHECK(aod->largeUnitPos().x == 140.0f);
	CHECK(aod->largeUnitPos().y == 160.0f);

	StateHasher hAfter;
	aod->crc(hAfter);
	CHECK(hBefore.value() != hAfter.value());

	// Save / load round-trip.
	XferSave saver;
	aod->xfer(saver);

	aod->setTrackedLargeUnit(INVALID_ID, 0u, 0.0f);
	CHECK(aod->trackedLargeUnit() == INVALID_ID);
	CHECK(aod->largeUnitRadius() == 0.0f);

	XferLoad loader(saver.data());
	aod->xfer(loader);
	CHECK(loader.atEnd());
	CHECK(aod->trackedLargeUnit() == giant->getID());
	CHECK(aod->largeUnitTimeoutFrame() == 45u);
	CHECK(aod->largeUnitBlend() == 0.75f);
	CHECK(aod->largeUnitRadius() == 17.0f);
	CHECK(aod->largeUnitHeight() == 42.0f);
	CHECK(aod->largeUnitPos().x == 140.0f);
	CHECK(aod->largeUnitPos().y == 160.0f);

	// Missing tracked unit clears ID on refresh.
	world.logic->destroyObject(giant);
	world.logic->runLogicFrame();
	aod->refreshTrackedLargeUnit();
	CHECK(aod->trackedLargeUnit() == INVALID_ID);
	CHECK(aod->largeUnitRadius() == 17.0f); // the last values stay (BFME2 0x0047B2AA) ...
	CHECK(aod->largeUnitHeight() == 42.0f);
	StateHasher hGone;
	aod->crc(hGone);
	XferSave gone;
	aod->xfer(gone);
	aod->setTrackedLargeUnit(INVALID_ID, 0u, 0.0f);
	XferLoad goneLoader(gone.data());
	aod->xfer(goneLoader);
	CHECK(goneLoader.atEnd());
	StateHasher hLoaded;
	aod->crc(hLoaded);
	CHECK(hLoaded.value() == hGone.value()); // ... and a save keeps them

	// S-7775 is named once, when the members joined
	int stops = 0;
	for (const std::string &line : world.logic->report().stops)
	{
		stops += line == "[S-7775] AODHordeContain: the Army of the Dead's members stand on HordeContain's formation slots; its own wave and scatter offsets (BFME2 "
						 "0x0047A77E, 0x0047AC8F, 0x0047B690: the fields FrequencyScale .. ScatterRandomness, and the height over a large unit) are not ported"
			? 1 : 0;
	}
	CHECK(stops == 1);

	// Version 1 pre-port UnportedUpdateModule shell load compatibility.
	XferSave legacy;
	UnportedUpdateModule legacyShell(horde, nullptr, 95);
	legacyShell.xfer(legacy);

	XferLoad legacyLoader(legacy.data());
	CHECK_NOTHROW(aod->xfer(legacyLoader));
	CHECK(legacyLoader.atEnd());
	CHECK(aod->trackedLargeUnit() == INVALID_ID);
	CHECK(aod->largeUnitBlend() == 0.0f);
}
