// Synthetic, no-game tests for TacticalView::rayToTerrain and InGameHud's RadiusPickCache. GPL-3.0.
#include "doctest.h"
#include "AptPlayerTestUtil.h"
#include "IniTestUtil.h"
#include "MapTestUtil.h"

#include "Common/Player.h"
#include "Common/SpecialPower.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameClient/ControlBarCommands.h"
#include "GameClient/GUI/AptScreen.h"
#include "GameClient/GUI/AptScreens/AptPalantir.h"
#include "GameClient/GUI/Shell/Shell.h"
#include "GameClient/GUI/WindowManager.h"
#include "GameClient/InGameHud.h"
#include "GameClient/LiveGame.h"
#include "GameClient/MessageStream/MetaEvent.h"
#include "GameClient/TacticalView.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/RetailObjectWorld.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace
{
using namespace maptest;
using namespace apttest;

const char kGameData[] = R"(
GameData
 ForceModelsToFollowTimeOfDay = No
 ForceModelsToFollowWeather = No
 UnitDamagedThreshold = 0.5
 UnitReallyDamagedThreshold = 0.25
 DefaultStartingCash = 100
 TerrainResourceCellSize = 10
 GoodCommandPoints = 10 100
 EvilCommandPoints = 10 100
 GoodCommandPointsAI = 10 100
 EvilCommandPointsAI = 10 100
 GoodCommandPointsBonus = 0
 EvilCommandPointsBonus = 0
 GoodCommandPointLimit = 100
 EvilCommandPointLimit = 100
 PowerLimit = 100
 ResourceBonusMultiplier = 1
 ResourceMultiplierLimit = 1
 MultiPlayMoneyMult = MP1:1.0
 GoodCommandPointsMP2 = 10 100
 GoodCommandPointsMP3 = 10 100
 GoodCommandPointsMP4 = 10 100
 GoodCommandPointsMP5 = 10 100
 GoodCommandPointsMP6 = 10 100
 GoodCommandPointsMP7 = 10 100
 GoodCommandPointsMP8 = 10 100
 EvilCommandPointsMP2 = 10 100
 EvilCommandPointsMP3 = 10 100
 EvilCommandPointsMP4 = 10 100
 EvilCommandPointsMP5 = 10 100
 EvilCommandPointsMP6 = 10 100
 EvilCommandPointsMP7 = 10 100
 EvilCommandPointsMP8 = 10 100
 PartitionCellSize = 10
 UnlookPersistDuration = 1000
 ShroudColor = R:0 G:0 B:0
 FogAlpha = 100
 ShroudAlpha = 200
 StealthFriendlyOpacity = 50%
 MaxPathfindCellsPerFrame = 100
 MaxCellsAdjustDestination = 100
 MaxCellsAdjustHordeMeleeDestination = 100
 MaxCellsPatchPath = 100
 MaxCellsFindPathLimit = 100
 MaxCellsFindAttackPath = 100
 MaxCellsAdjustToMeleeDestination = 100
 MaxCellsFindMeleeEngagementLocation = 100
 MaxCellsAdjustToPossibleDestination = 100
 MaxCellsAdjustToNearestValidCell = 100
 MaxCellsToExamineTowardsGoal = 100
 MovementPenaltyDamageState = DAMAGED
End
)";

const char kAIData[] = R"(
AIData
 EnableRepulsors = No
 RepulsedDistance = 1
 WadeWaterDepth = 1
 DeepWaterDepth = 2
 HordesWaitForHordes = No
 MeleeApproachTolerance = 1
 MeleeApproachDist = 1
 CastleSiegeStandBackDistance = 1
 AttackUsesLineOfSight = No
End
)";

const char kMultiplayer[] = R"(
MultiplayerSettings
 InitialCreditsVeryLow = 100
 InitialCreditsLow = 100
 InitialCreditsMedium = 100
 InitialCreditsHigh = 100
 InitialCreditsVeryHigh = 100
 UseShroud = No
End
)";

const char kInGameUI[] = R"(
InGameUI
 SelectNearestBuilderCycleTimeOut = 1000
 RadiusCursorTemplate TestCursor
  Texture = TestCursorTex
  Style = SHADOW_ALPHA_DECAL
  OpacityMin = 50%
  OpacityMax = 50%
  Color = R:255 G:255 B:255
 End
End
)";

const char kSpecialPower[] = R"(
SpecialPower TestPowerA
 Enum = SPECIAL_ROUSING_SPEECH
 ReloadTime = 0
 PublicTimer = No
 Flags = LIMIT_DISTANCE
 MaxCastRange = 50
 RadiusCursorRadius = 20
End
SpecialPower TestPowerB
 Enum = SPECIAL_ROUSING_SPEECH
 ReloadTime = 0
 PublicTimer = No
 Flags = LIMIT_DISTANCE
 MaxCastRange = 50
 RadiusCursorRadius = 20
End
SpecialPower TestUnportedPower
 Enum = SPECIAL_TOGGLE_MOUNTED
 ReloadTime = 0
 PublicTimer = No
 RadiusCursorRadius = 20
End
)";

const char kTestCaster[] = R"(
Object TestCaster
 Side = Neutral
 KindOf = SELECTABLE
 Behavior = OCLSpecialPower ModuleTag_A
  SpecialPowerTemplate = TestPowerA
  StartsPaused = No
 End
 Behavior = OCLSpecialPower ModuleTag_B
  SpecialPowerTemplate = TestPowerB
  StartsPaused = No
 End
 Behavior = OCLSpecialPower ModuleTag_U
  SpecialPowerTemplate = TestUnportedPower
  StartsPaused = No
 End
End
)";

const char kLegend[] = R"(
LoadSubsystem TheSpecialPowerStore
 InitFile = Data\INI\SpecialPower.ini
 Loader = INI
End
LoadSubsystem TheThingFactory
 InitFile = Data\INI\Object\TestCaster.ini
 Loader = INI
End
)";

std::string flatMap64()
{
	Toc t;
	W h;
	h.i32(64).i32(64).i32(0).i32(1).i32(64).i32(64).i32(4096);
	for (int i = 0; i < 4096; ++i) h.u16(0);
	D side0(t);
	side0.s("playerName", "PlyrTest").b("playerIsHuman", true).s("playerFaction", "FactionNeutral");
	W sl;
	sl.u8(1).i32(1).raw(side0.bytes()).i32(0);
	D team0(t);
	team0.s("teamName", "teamPlyrTest").s("teamOwner", "PlyrTest").b("teamIsSingleton", true);
	W tm;
	tm.i32(1).raw(team0.bytes());
	const Bytes chunks = cat(cat(chunk(t, "HeightMapData", 5, h.b), chunk(t, "WorldInfo", 1, D(t).i("weather", 0).bytes())),
		cat(chunk(t, "SidesList", 6, sl.b), chunk(t, "Teams", 1, tm.b)));
	const Bytes map = file(t, chunks);
	return std::string(map.begin(), map.end());
}

class CountingView : public TacticalView
{
public:
	Coord3D origin{ 320.0f, 320.0f, 200.0f };
	Coord3D direction{ 0.0f, 0.0f, -1.0f };
	mutable int rayCalls = 0;

	ICoord2D size() const override { return { 800, 600 }; }
	bool worldToScreen(const Coord3D &, ICoord2D &screen) const override
	{
		screen = { 400, 300 };
		return true;
	}
	bool screenToRay(const ICoord2D &, Coord3D &outOrigin, Coord3D &outDir) const override
	{
		++rayCalls;
		outOrigin = origin;
		outDir = direction;
		return true;
	}
	Coord3D position() const override { return { origin.x, origin.y, 0.0f }; }
	void lookAt(const Coord3D &world) override
	{
		origin.x = world.x;
		origin.y = world.y;
	}
};

struct RadiusCacheFx
{
	initest::Fixture files;
	RetailObjectWorld world;
	ArchiveW3DFileSource w3dSource;
	WW3DAssetManager assets;
	MapObjectOptions mapOptions;
	LiveGame game;
	CountingView view;
	MetaMap meta;
	MemorySource movies;
	RecordingShellServices services;
	ShellEnvironment environment;
	AptScreenFactoryTable factories;
	WindowManager windows;
	Shell shell;
	std::unique_ptr<InGameHud> hud;
	std::string error;

	RadiusCacheFx()
		: world(files.fsys), w3dSource(files.fsys), assets(w3dSource), game(world, files.fsys, assets, mapOptions),
		  windows(movies, services), shell(windows, factories, services, environment)
	{
		files.mount({
			{ "Data\\INI\\Default\\SoundEffects.ini", "AudioEvent DefaultSoundEffect\n Volume = 100\n Type = ui everyone\n Type = +DEFAULT\nEnd\n" },
			{ "Maps\\synthetic\\synthetic.map", flatMap64() },
			{ "Data\\INI\\GameData.ini", kGameData },
			{ "Data\\INI\\Default\\AIData.ini", kAIData },
			{ "Data\\INI\\Multiplayer.ini", kMultiplayer },
			{ "Data\\INI\\InGameUI.ini", kInGameUI },
			{ "Data\\INI\\Default\\SubsystemLegend.ini", kLegend },
			{ "Data\\INI\\SpecialPower.ini", kSpecialPower },
			{ "Data\\INI\\Object\\TestCaster.ini", kTestCaster },
			{ "Data\\Scripts\\Scripts.lua", "-- Synthetic map.\n" },
			{ "Data\\Scripts\\ScriptEvents.xml", "<SageLuaScriptSection>\n</SageLuaScriptSection>\n" },
		});
		if (!world.load(&error)) return;
		LiveGame::Options opts;
		opts.mapName = "synthetic";
		opts.mapScripts = 0;
		if (!game.load(opts, &error)) return;
		TestMovie level0;
		level0.setRootFrames({ {} });
		movies.add("AptLevel0", level0);
		TestMovie pal;
		const auto first = program(pal, [](Asm &a) { fscmd(a, "AptPalantir::OnInitialized"); });
		pal.setRootFrames({ { pal.addActionItem(first) } });
		movies.add("Palantir", pal);
		factories.registerFactory("Palantir.apt", [](AptScreenContext &c) {
			return std::make_unique<AptPalantir>(c.windows, c.shell);
		});
		windows.init();
		shell.push("Palantir.apt");
		windows.setMinimumFrameTime(false);
		windows.update(0);
		hud = std::make_unique<InGameHud>(InGameHud::Config{ game, world, files.fsys, services, view, MouseSettings{}, meta, nullptr, &windows, &shell });
	}
};

CommandButton makePowerButton(const char *powerName)
{
	CommandButton btn;
	btn.m_command = GUI_COMMAND_SPECIAL_POWER;
	btn.m_options = COMMAND_OPTION_NEED_TARGET_POS;
	btn.m_specialPowerName = powerName;
	btn.m_radiusCursor = "TestCursor";
	return btn;
}

int countCursorStops(const InGameHud &hud, const std::string &needle)
{
	int count = 0;
	for (const std::string &s : hud.stops())
	{
		if (s.find(needle) != std::string::npos)
		{
			++count;
		}
	}
	return count;
}
} // namespace

TEST_CASE("radius_cursor_cache: TacticalView::rayToTerrain matches screenToTerrain with one ray query")
{
	RadiusCacheFx fx;
	REQUIRE_MESSAGE(fx.hud != nullptr, fx.error);
	REQUIRE_MESSAGE(fx.hud->boot(&fx.error), fx.error);
	auto ctx = fx.hud->enterContext();

	Coord3D fromScreen{};
	fx.view.rayCalls = 0;
	REQUIRE(fx.view.screenToTerrain({ 400, 300 }, fx.game.logic(), fromScreen));
	CHECK(fx.view.rayCalls == 1);

	Coord3D origin{}, dir{}, fromRay{};
	fx.view.rayCalls = 0;
	REQUIRE(fx.view.screenToRay({ 400, 300 }, origin, dir));
	REQUIRE(TacticalView::rayToTerrain(origin, dir, fx.game.logic(), fromRay));
	CHECK(fx.view.rayCalls == 1);
	CHECK(fromRay.x == fromScreen.x);
	CHECK(fromRay.y == fromScreen.y);
	CHECK(fromRay.z == fromScreen.z);
}

TEST_CASE("radius_cursor_cache: stationary frame hits cache and keys invalidate immediately")
{
	RadiusCacheFx fx;
	REQUIRE_MESSAGE(fx.hud != nullptr, fx.error);
	REQUIRE_MESSAGE(fx.hud->boot(&fx.error), fx.error);
	auto ctx = fx.hud->enterContext();

	Player *local = fx.game.players().getLocalPlayer();
	REQUIRE(local != nullptr);
	const Coord3D inRange{ 320.0f, 320.0f, 0.0f };
	const Coord3D outOfRange{ 450.0f, 320.0f, 0.0f };
	Object *casterA = fx.game.createObject("TestCaster", local->getPlayerIndex(), inRange, 0.0f, &fx.error);
	Object *casterB = fx.game.createObject("TestCaster", local->getPlayerIndex(), inRange, 0.0f, &fx.error);
	REQUIRE_MESSAGE(casterA != nullptr, fx.error);
	REQUIRE_MESSAGE(casterB != nullptr, fx.error);
	casterA->setPosition(&inRange);
	casterB->setPosition(&inRange);

	CommandButton btnA = makePowerButton("TestPowerA");
	CommandButton btnB = makePowerButton("TestPowerB");
	CommandButton btnUnported = makePowerButton("TestUnportedPower");
	fx.hud->input().ui().mirrorSelection({ casterA->getID() });
	fx.hud->input().ui().setGUICommand(&btnA);
	fx.hud->mouseMove(400, 300, 0);
	fx.hud->update(0.0);
	REQUIRE(fx.hud->radiusCursor().active());
	CHECK(fx.hud->radiusCursor().decal().valid);

	// Cache hit: moving casterA out of range within the same frame keeps the cached valid verdict.
	casterA->setPosition(&outOfRange);
	fx.hud->update(0.0);
	CHECK(fx.hud->radiusCursor().decal().valid);

	// Pointer move invalidates cache.
	fx.hud->mouseMove(401, 300, 0);
	fx.hud->update(0.0);
	CHECK_FALSE(fx.hud->radiusCursor().decal().valid);

	// Re-prime cache as valid, then verify ray origin invalidates.
	casterA->setPosition(&inRange);
	fx.hud->mouseMove(400, 300, 0);
	fx.hud->update(0.0);
	CHECK(fx.hud->radiusCursor().decal().valid);
	casterA->setPosition(&outOfRange);
	fx.hud->update(0.0);
	CHECK(fx.hud->radiusCursor().decal().valid); // hit
	fx.view.origin.x = 321.0f;
	fx.hud->update(0.0);
	CHECK_FALSE(fx.hud->radiusCursor().decal().valid); // miss on ray origin

	// Re-prime cache as valid, then verify ray direction invalidates.
	casterA->setPosition(&inRange);
	fx.view.origin.x = 320.0f;
	fx.hud->update(0.0);
	CHECK(fx.hud->radiusCursor().decal().valid);
	casterA->setPosition(&outOfRange);
	fx.hud->update(0.0);
	CHECK(fx.hud->radiusCursor().decal().valid); // hit
	fx.view.direction = { 0.01f, 0.0f, -1.0f };
	fx.hud->update(0.0);
	CHECK_FALSE(fx.hud->radiusCursor().decal().valid); // miss on ray dir

	// Re-prime cache as valid, then verify logic frame advance invalidates.
	casterA->setPosition(&inRange);
	fx.view.direction = { 0.0f, 0.0f, -1.0f };
	fx.hud->update(0.0);
	CHECK(fx.hud->radiusCursor().decal().valid);
	casterA->setPosition(&outOfRange);
	fx.hud->update(0.0);
	CHECK(fx.hud->radiusCursor().decal().valid); // hit
	fx.game.advance(0.2);
	fx.hud->update(0.0);
	CHECK_FALSE(fx.hud->radiusCursor().decal().valid); // miss on frame

	// Re-prime cache as valid, then verify source switch invalidates.
	casterA->setPosition(&inRange);
	fx.game.advance(0.2);
	fx.hud->update(0.0);
	CHECK(fx.hud->radiusCursor().decal().valid);
	casterB->setPosition(&outOfRange);
	fx.hud->input().ui().mirrorSelection({ casterB->getID() });
	fx.hud->update(0.0);
	CHECK_FALSE(fx.hud->radiusCursor().decal().valid); // miss on source

	// Re-prime cache as valid, then verify power switch invalidates.
	casterB->setPosition(&inRange);
	fx.game.advance(0.2);
	fx.hud->update(0.0);
	CHECK(fx.hud->radiusCursor().decal().valid);
	casterB->setPosition(&outOfRange);
	fx.hud->update(0.0);
	CHECK(fx.hud->radiusCursor().decal().valid); // hit
	fx.hud->input().ui().setGUICommand(&btnB);
	fx.hud->update(0.0);
	CHECK_FALSE(fx.hud->radiusCursor().decal().valid); // miss on power

	// Re-prime cache as valid, then verify setRadiusCursorNone() invalidates.
	casterB->setPosition(&inRange);
	fx.game.advance(0.2);
	fx.hud->update(0.0);
	CHECK(fx.hud->radiusCursor().decal().valid);
	casterB->setPosition(&outOfRange);
	fx.hud->update(0.0);
	CHECK(fx.hud->radiusCursor().decal().valid); // hit
	fx.hud->input().ui().setInputEnabled(false);
	fx.hud->input().ui().setInputEnabled(true);
	fx.hud->update(0.0);
	CHECK_FALSE(fx.hud->radiusCursor().decal().valid); // miss after disable edge cleared radius cursor

	// UNPORTED stop reporting stays recorded once for an unported power even across repeated updates.
	fx.hud->input().ui().setGUICommand(&btnUnported);
	fx.hud->update(0.0);
	fx.hud->update(0.0);
	CHECK(countCursorStops(*fx.hud, "[S-4641] the location test of TestUnportedPower") == 1);
}
