// OpenBFME unit tests: what the menus, the in-game Apt screens and multiplayer do differently in BFME2 1.06 and RotWK 2.01
// (GameClient/GUI/AptEditionRules.h, GameNetwork/NetworkEditionRules.h, docs/EDITIONS.md).
//
// Read in both game.dat files; the addresses stand at the rules. Each test runs the same scene under both editions. BFME1 data keeps RotWK's rules
// (docs/BFME1.md, S-5017): its edition is RotWK201, which the last tests pin. The map, terrain and math code of the two games does the same thing in every
// function compared (docs/EDITIONS.md), so there is no rule of theirs to test here.
// No game files are needed: the screens run on synthetic movies. The key command of MSG_ADD_TO_TEAMn has its own file (test_bfme2_add_to_team_parity.cpp): the
// input code and the gadgets name their key constants alike, so one file cannot include both.

#include "doctest.h"
#include "AptPlayerTestUtil.h"
#include "IniTestUtil.h"
#include "LogicTestUtil.h"
#include "StartShellFx.h"

#include "Common/GameEdition.h"
#include "Common/Player.h"
#include "Common/PlayerTemplate.h"
#include "Common/Upgrade.h"
#include "GameClient/ControlBarCommands.h"
#include "GameClient/CreateAHeroHeroList.h"
#include "GameClient/EndGame.h"
#include "GameClient/GUI/AptEditionRules.h"
#include "GameClient/GUI/AptGadgetLayer.h"
#include "GameClient/GUI/AptScreens/AptBannerUI.h"
#include "GameClient/GUI/AptScreens/AptCreateAHero.h"
#include "GameClient/GUI/AptScreens/AptLanLobby.h"
#include "GameClient/GUI/AptScreens/AptMainMenu.h"
#include "GameClient/GUI/AptScreens/AptQuitMenu.h"
#include "GameClient/GUI/AptScreens/AptScreenFactories.h"
#include "GameClient/GUI/AptScreens/AptSkirmish.h"
#include "GameClient/GUI/AptScreens/AptSpellStore.h"
#include "GameClient/GUI/AptScreens/AptStats.h"
#include "GameClient/GUI/AptScreens/AptStrategicHUD.h"
#include "GameClient/GUI/AptScreens/AptTimeLine.h"
#include "GameClient/GUI/CreateAHero/AptMyHero.h"
#include "GameClient/GUI/Gadgets.h"
#include "GameClient/GUI/GameWindow.h"
#include "GameClient/GUI/Shell/Shell.h"
#include "GameClient/GUI/ShellEnvironment.h"
#include "GameClient/GUI/ShellServices.h"
#include "GameClient/GUI/Skirmish/LivingWorldShellInfo.h"
#include "GameClient/GUI/Skirmish/SkirmishGameSetup.h"
#include "GameClient/GUI/Skirmish/SkirmishSetup.h"
#include "GameClient/GUI/WindowManager.h"
#include "GameLogic/CreateAHeroSystem.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/GameLogicDispatch.h"
#include "GameLogic/PlayerCommands.h"
#include "GameNetwork/LANAPI.h"
#include "GameNetwork/NetworkEditionRules.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace
{
using namespace apttest;
using starttest::MapGameText;

constexpr GameEdition kRotwk = GameEdition::RotWK201;
constexpr GameEdition kBfme2 = GameEdition::BFME2_106;

bool has(const std::vector<std::string> &names, const std::string &name)
{
	return std::find(names.begin(), names.end(), name) != names.end();
}

// one two player and one six player map, two factions
class TwoMaps : public SkirmishSetupSource
{
public:
	std::vector<SkirmishFaction> fac;
	std::vector<SkirmishColor> col;
	std::vector<MapCacheEntry> map;
	std::vector<int> cash{ 1000 };
	const std::vector<SkirmishFaction> &factions() const override { return fac; }
	const std::vector<SkirmishColor> &colors() const override { return col; }
	const std::vector<MapCacheEntry> &maps() const override { return map; }
	int defaultStartingCash() const override { return 1000; }
	const std::vector<int> &startingCashChoices() const override { return cash; }
	int mapContentsMask(const MapCacheEntry &) const override { return 1; }
	bool fileExists(const std::string &) const override { return false; }
	bool hasFileSystem() const override { return true; }
	TwoMaps()
	{
		for (const char *side : { "Men", "Mordor" })
		{
			SkirmishFaction f;
			f.templateName = std::string("Faction") + side;
			f.side = side;
			f.displayLabel = "INI:" + f.templateName;
			f.playableSide = true;
			fac.push_back(f);
		}
		for (int players : { 2, 6 })
		{
			MapCacheEntry m;
			m.name = m.rawName = "maps/synthetic " + std::to_string(players) + "/synthetic " + std::to_string(players) + ".map";
			m.numPlayers = players;
			m.isMultiplayer = true;
			map.push_back(m);
		}
	}
};

struct GadgetSpec
{
	const char *type; // "TestList" or "TestEntry"
	const char *init; // the screen's reference
	const char *id;   // the gadget's name in it
};

// A shell over synthetic movies, for one edition. `gadgets` of a movie are made by the real gadget layer and handed to the screen as the retail placeholders are
struct MenuFx
{
	MemorySource source;
	RecordingShellServices services;
	MapGameText text;
	TwoMaps setup;
	RecordingNewGameSink sink;
	MemorySkirmishProfiles profiles;
	ShellEnvironment env;
	AptScreenFactoryTable factories;
	GadgetSkinData skins;
	std::unique_ptr<WindowManager> wm;
	std::unique_ptr<AptGadgetLayer> layer;
	std::unique_ptr<Shell> shell;

	explicit MenuFx(GameEdition edition)
	{
		for (const char *name : { "AptLevel0", "GuiFX", "Background" })
		{
			movie(name);
		}
		env.edition = edition;
		env.gameText = &text;
		env.services = &services;
		wm = std::make_unique<WindowManager>(source, services);
		layer = std::make_unique<AptGadgetLayer>(*wm, source, skins);
		wm->setGadgetLayer(layer.get());
		wm->registerComponent("TestList", [this](AptComponentRequest &) {
			WinInstanceData instance;
			instance.m_style = GWS_SCROLL_LISTBOX;
			ListboxData data;
			data.columns = 5;
			data.columnWidthPercentage = { 20, 20, 20, 20, 20 };
			data.listLength = 64;
			return owned(layer->gadgets().gogoGadgetListBox(nullptr, WIN_STATUS_ENABLED, 0, 0, 500, 120, &instance, &data, nullptr, false));
		});
		wm->registerComponent("TestEntry", [this](AptComponentRequest &) {
			WinInstanceData instance;
			instance.m_style = GWS_ENTRY_FIELD;
			EntryData data;
			data.maxTextLen = 110;
			return owned(layer->gadgets().gogoGadgetTextEntry(nullptr, WIN_STATUS_ENABLED, 0, 0, 220, 30, &instance, &data, nullptr, false));
		});
		registerAptScreenFactories(factories);
		shell = std::make_unique<Shell>(*wm, factories, services, env);
		wm->setShell(shell.get());
		wm->init();
	}
	std::shared_ptr<GameWindow> owned(GameWindow *w)
	{
		return std::shared_ptr<GameWindow>(w, [this](GameWindow *g) { layer->gadgets().winDestroy(g); });
	}
	void lobbySources()
	{
		starttest::lobbyLabels(text);
		env.skirmish = &setup;
		env.newGame = &sink;
		env.profiles = &profiles;
	}
	void movie(const std::string &name, const std::vector<GadgetSpec> &gadgets = {}, const std::vector<std::string> &commands = {})
	{
		TestMovie m;
		std::vector<std::uint32_t> items;
		int depth = 1;
		for (const GadgetSpec &g : gadgets)
		{
			const auto shape = m.addCharacter(m.addShape(0, 0, 300, 120, 0));
			const auto sprite = m.addCharacter(m.addSprite({ { m.addPlaceItem(placeChar(shape, 1, "bounds")) } }));
			m.addExport(g.type, sprite);
			auto place = placeChar(sprite, depth, "gadget" + std::to_string(depth));
			++depth;
			place.flags |= APT_PLACE_HASCLIPACTION;
			place.events.push_back({ APT_CLIP_CONSTRUCT, 0, program(m, [&](Asm &a) {
				a.pushString("_type").setStringVar(g.type);
				a.pushString("_Init").setStringVar(g.init);
				a.pushString("_WindowId").setStringVar(g.id);
			}) });
			items.push_back(m.addPlaceItem(place));
		}
		if (!commands.empty())
		{
			items.push_back(m.addActionItem(program(m, [&](Asm &a) {
				for (const std::string &c : commands)
				{
					fscmd(a, c);
				}
				a.op(APT_OP_STOP);
			})));
		}
		m.setRootFrames({ items });
		source.add(name, m);
	}
	void tick(int n = 4)
	{
		for (int i = 0; i < n; ++i)
		{
			wm->update(33);
		}
	}
	template <class T> T &push(const char *file)
	{
		shell->push(file);
		T *screen = dynamic_cast<T *>(shell->top());
		REQUIRE(screen != nullptr);
		tick();
		REQUIRE(wm->isAptWindowLoaded(screen->level()));
		return *screen;
	}
	std::string value(const std::string &provider)
	{
		std::string v;
		const AptExternResult r = wm->getExtern(provider, v);
		REQUIRE((r == AptExternResult::Value || r == AptExternResult::Number));
		return v;
	}
};
} // namespace

// ==== the menus and the in-game screens (GameClient/GUI/AptEditionRules.h) =============================================================================

TEST_CASE("bfme2 ui parity: Profile Stats' faction colours: seven in RotWK (Angmar's the seventh, RW 0x9EFFDE), six in BFME2 (BFME2 0x9DCFCE), white beyond")
{
	const char *const shared[6] = { "0x0E75D6", "0x12AC7F", "0xC0B60A", "0x646464", "0xD00303", "0xF5772A" };
	for (const GameEdition edition : { kRotwk, kBfme2 })
	{
		const std::string editionName = gameEditionName(edition);
		CAPTURE(editionName);
		MenuFx fx(edition);
		AptStats stats(*fx.wm, fx.env, AptStats::Host::Skirmish, nullptr, true);
		for (int i = 0; i < 6; ++i)
		{
			CHECK(fx.value("FactionColor" + std::to_string(i)) == shared[i]);
		}
		CHECK(fx.value("FactionColor6") == (edition == kRotwk ? "0x80B4FF" : "0xFFFFFFFF"));
		CHECK(std::string(AptEditionRules::statsFactionColor(edition, 7)) == "0xFFFFFFFF");
		CHECK(std::string(AptEditionRules::statsFactionColor(edition, -1)) == "0xFFFFFFFF");
	}
}

TEST_CASE("bfme2 ui parity: the quit menu of a network game leaves Restart to a defeated player in BFME2 (BFME2 0x91B5B5), not in RotWK (RW 0x921DEE)")
{
	for (const GameEdition edition : { kRotwk, kBfme2 })
	{
		const std::string editionName = gameEditionName(edition);
		CAPTURE(editionName);
		MenuFx fx(edition);
		fx.movie("QuitMenu");
		QuitMenuContext game;
		game.inGame = true;
		game.gameMode = 1;
		game.gameKind = 1;
		fx.env.quitMenu = &game;
		AptQuitMenu menu(*fx.wm, *fx.shell, fx.env);
		menu.onInitialized(); // alive: both games let the player restart (forfeit)
		CHECK(menu.disabledButtons() == std::vector<std::string>{ "Save", "Load" });
		game.localPlayerDefeated = true;
		menu.onInitialized();
		CHECK(menu.disabledButtons() == (edition == kRotwk ? std::vector<std::string>{ "Restart", "Save", "Load" } : std::vector<std::string>{ "Save", "Load" }));
		// what both games test: the game's kind 3, and the War of the Ring map
		game.gameKind = 3;
		menu.onInitialized();
		CHECK(menu.disabledButtons() == std::vector<std::string>{ "Restart", "Save", "Load" });
		game.gameKind = 1;
		game.localPlayerDefeated = false;
		game.strategicMap = true;
		menu.onInitialized();
		CHECK(menu.disabledButtons() == std::vector<std::string>{ "Restart", "Load" });
	}
}

TEST_CASE("bfme2 ui parity: the main menu: BFME2 has no Angmar campaign, no epilogue and no lock of it (RW 0x91CB02 / 0x91CB5C / 0x91D253, BFME2 0x91636A / 0x9163C4)")
{
	for (const GameEdition edition : { kRotwk, kBfme2 })
	{
		const std::string editionName = gameEditionName(edition);
		CAPTURE(editionName);
		MenuFx fx(edition);
		fx.movie("MainMenu");
		fx.env.bonusCampaignUnlocked = true;
		fx.push<AptMainMenu>("MainMenu.apt");
		const bool rotwk = edition == kRotwk;
		const std::vector<std::string> commands = fx.wm->commandNames(), providers = fx.wm->providerNames();
		CHECK(has(commands, "AptMainMenu::GoodCampaign"));
		CHECK(has(commands, "AptMainMenu::EvilCampaign"));
		CHECK(has(commands, "AptMainMenu::LoadCampaign"));
		CHECK(has(commands, "AptMainMenu::Expansion1Campaign") == rotwk);
		CHECK(has(commands, "AptMainMenu::BonusCampaign") == rotwk);
		CHECK(has(providers, "MainMenuUnlockBonusCampaign") == rotwk);
		CHECK(has(providers, "MainMenuContinueCampaign"));
		if (rotwk)
		{
			CHECK(fx.value("MainMenuUnlockBonusCampaign") == "1");
		}
		CHECK(fx.wm->invokeCallback("AptMainMenu::Expansion1Campaign", "0") == rotwk);
		const auto asked = std::count_if(fx.services.requests.begin(), fx.services.requests.end(), [](const ShellRequest &r) { return r.action == ShellAction::Expansion1Campaign; });
		CHECK(asked == (rotwk ? 1 : 0));
	}
}

TEST_CASE("bfme2 ui parity: the War of the Ring battle has four reinforcement banners in RotWK (RW 0x616AF0), two in BFME2 (BFME2 0x616DBC)")
{
	for (const GameEdition edition : { kRotwk, kBfme2 })
	{
		const std::string editionName = gameEditionName(edition);
		CAPTURE(editionName);
		MenuFx fx(edition);
		fx.movie("BannerUI");
		std::vector<AptBannerUI::Banner> armies(5);
		for (int i = 0; i < 5; ++i)
		{
			armies[(size_t)i].armyId = 10 + i;
		}
		AptBannerUI banners(*fx.wm, *fx.shell, armies, edition);
		REQUIRE(banners.banners().size() == (edition == kRotwk ? 4u : 2u));
		for (size_t i = 0; i < banners.banners().size(); ++i)
		{
			CHECK(banners.banners()[i].armyId == 10 + (int)i); // the first armies, in order
		}
	}
}

TEST_CASE("bfme2 ui parity: the War of the Ring map's statistics: the treasury's income is RotWK's line alone (RW 0x984070, BFME2 0x979E82)")
{
	for (const GameEdition edition : { kRotwk, kBfme2 })
	{
		const std::string editionName = gameEditionName(edition);
		CAPTURE(editionName);
		MenuFx fx(edition);
		fx.movie("StrategicHUD");
		fx.text.set("STRATEGICHUD:StatsTreasury", "Treasury: %d");
		fx.text.set("STRATEGICHUD:StatsTreasuryIncome", "Income: %d");
		fx.text.set("STRATEGICHUD:StatsPowerPoints", "Power: %d");
		AptStrategicHUD hud(*fx.wm, *fx.shell, fx.env);
		REQUIRE(hud.level() != -1); // -1: no window
		const std::string level = "_level" + std::to_string(hud.level());
		REQUIRE(fx.wm->invokeCallback(level + "_OnStatsDisplayLoaded", level + ".main.stats"));
		StrategicHudStats stats;
		stats.treasury = 3000;
		stats.income = 450;
		stats.powerPoints = 7;
		hud.setStats(stats);
		const auto &records = hud.statRecords();
		CHECK(records.at("APT:" + level + ".main.stats.0_Text") == "Treasury: 3000");
		CHECK(records.at("APT:" + level + ".main.stats.5_Text") == "Power: 7");
		CHECK(records.size() == (edition == kRotwk ? 7u : 6u));
		const auto income = records.find("APT:" + level + ".main.stats.6_Text");
		REQUIRE((income != records.end()) == (edition == kRotwk));
		if (edition == kRotwk)
		{
			CHECK(income->second == "Income: 450");
		}
	}
}

TEST_CASE("bfme2 ui parity: the score screen's best value is green in BFME2, the others white (BFME2 0x9DD89D / 0x9DD88A); white and a dull blue in RotWK (RW 0x9F082F)")
{
	for (const GameEdition edition : { kRotwk, kBfme2 })
	{
		const std::string editionName = gameEditionName(edition);
		CAPTURE(editionName);
		MenuFx fx(edition);
		fx.movie("TimeLine", { { "TestList", "AptTimeLine::InitGadgets", "AptTimeLine::StatsList" } }, { "AptTimeLine::OnInitialized" });
		ScoreScreenData score;
		score.valid = true;
		score.entries.resize(2);
		score.entries[0].unitsBuilt = 41;
		score.entries[1].unitsBuilt = 17;
		fx.env.scoreScreen = &score;
		AptTimeLine &screen = fx.push<AptTimeLine>("TimeLine.apt");
		GameWindow *list = screen.statsList();
		REQUIRE(list != nullptr);
		REQUIRE(fx.wm->invokeCallback("AptTimeLine::SetPlayerFocus", "1")); // the first player beside the other one, as the movie asks
		int bestSeen = 0, otherSeen = 0;
		for (int row = 0; row < GadgetListBoxGetNumEntries(list); ++row)
		{
			for (int column = 1; column < 4; ++column)
			{
				Color color = 0;
				const UnicodeString text = GadgetListBoxGetTextAndColor(list, &color, row, column);
				if (text == u"41")
				{
					++bestSeen;
					CHECK(color == (edition == kRotwk ? 0xFFFFFFFFu : 0xFF64FF64u));
				}
				else if (text == u"17")
				{
					++otherSeen;
					CHECK(color == (edition == kRotwk ? 0xFF7FAABBu : 0xFFFFFFFFu));
				}
			}
			Color label = 0;
			GadgetListBoxGetTextAndColor(list, &label, row, 0);
			CHECK(label == 0xFFFFFFFFu); // the row's name: white in both
		}
		CHECK(bestSeen == 1);
		CHECK(otherSeen == 1);
	}
}

TEST_CASE("bfme2 ui parity: the spell store of a campaign game: Angmar's own page in RotWK (RW 0x822E15), every evil player's in BFME2 (BFME2 0x83C933)")
{
	struct Case
	{
		const char *faction;
		bool multiplayer;
		int rotwk, bfme2;
	};
	for (const Case &c : { Case{ "FactionAngmar", false, 3, 1 }, Case{ "FactionMordor", false, 1, 1 }, Case{ "FactionMen", false, 0, 0 }, Case{ "FactionAngmar", true, 2, 2 } })
	{
		for (const GameEdition edition : { kRotwk, kBfme2 })
		{
			const std::string faction = c.faction;
			CAPTURE(faction);
			CAPTURE(c.multiplayer);
			const std::string editionName = gameEditionName(edition);
			CAPTURE(editionName);
			logictest::LogicWorld world(RandomAlgorithm::ZH_CarryChain,
				"PlayerTemplate FactionAngmar\n  Side = Angmar\n  Evil = Yes\n  PurchaseScienceCommandSet = StoreSet\n  PurchaseScienceCommandSetMP = StoreSet\nEnd\n"
				"PlayerTemplate FactionMordor\n  Side = Mordor\n  Evil = Yes\n  PurchaseScienceCommandSet = StoreSet\n  PurchaseScienceCommandSetMP = StoreSet\nEnd\n"
				"PlayerTemplate FactionMen\n  Side = Men\n  PurchaseScienceCommandSet = StoreSet\n  PurchaseScienceCommandSetMP = StoreSet\nEnd\n");
			REQUIRE_MESSAGE(world.loadError.empty(), world.loadError);
			world.logic->setEdition(edition);
			CommandStore commands;
			CommandStore *saved = TheCommandStore;
			TheCommandStore = &commands;
			world.w.fx.env.blocks.registerBlock("CommandSet", [](INI *p) { CommandStore::parseCommandSetDefinitionGlobal(p); });
			const std::string loaded = world.w.load("CommandSet StoreSet\nEnd\n", INI_LOAD_OVERWRITE, "commandset.ini");
			TheCommandStore = saved;
			REQUIRE_MESSAGE(loaded.empty(), loaded);
			Player *player = world.players.findPlayerWithName("Alice");
			player->init(world.templates.findPlayerTemplate(c.faction), 1000);
			player->science().bind(player->getPlayerTemplate(), SpellGameMode{ c.multiplayer, false }, &player->getScoreKeeper());

			MenuFx fx(edition);
			fx.movie("SpellStore", {}, { "AptSpellStore::OnInitialized" });
			AptSpellStore store(*fx.wm, *fx.shell);
			fx.tick();
			REQUIRE(store.initialized());
			std::string error;
			REQUIRE_MESSAGE(store.bind(commands, *world.logic, *player, nullptr, &error), error);
			store.update();
			CHECK(store.layout() == (edition == kRotwk ? c.rotwk : c.bfme2));
		}
	}
}

TEST_CASE("bfme2 ui parity: a skirmish lobby's promo page and its chat entry: RotWK has the promo (RW 0x929D18) and always empties the entry (RW 0x9BEE1B); BFME2 neither (BFME2 0x9B007F)")
{
	for (const GameEdition edition : { kRotwk, kBfme2 })
	{
		const std::string editionName = gameEditionName(edition);
		CAPTURE(editionName);
		MenuFx fx(edition);
		fx.lobbySources();
		fx.movie("Skirmish", { { "TestEntry", "AptMpChat::InitGadgets", "ChatEntry" } });
		AptSkirmish &lobby = fx.push<AptSkirmish>("Skirmish.apt");
		CHECK(has(fx.wm->providerNames(), "AptSkirmish::SuppressStrategicPromo") == (edition == kRotwk));
		GameWindow *entry = lobby.chatEntryWindow();
		REQUIRE(entry != nullptr);
		// a skirmish lobby has no one to send to: the line does not go out
		GadgetTextEntrySetText(entry, u"well met");
		REQUIRE(fx.wm->invokeCallback("AptMpChat::Send", ""));
		CHECK(GadgetTextEntryGetText(entry) == (edition == kRotwk ? u"" : u"well met"));
		GadgetTextEntrySetText(entry, u"   ");
		REQUIRE(fx.wm->invokeCallback("AptMpChat::Send", ""));
		CHECK(GadgetTextEntryGetText(entry) == (edition == kRotwk ? u"" : u"   "));
	}
}

TEST_CASE("bfme2 ui parity: the War of the Ring setup's scenario text: RotWK adds the victory type and its goals (RW 0x97606B), BFME2 shows the description alone (BFME2 0x97C99E)")
{
	for (const GameEdition edition : { kRotwk, kBfme2 })
	{
		const std::string editionName = gameEditionName(edition);
		CAPTURE(editionName);
		MenuFx fx(edition);
		fx.lobbySources();
		fx.text.set("LW:Describe", "The war of the ring begins.");
		fx.text.set("RULE:VictoryType", "Victory");
		fx.text.set("LW:Type", "Domination");
		fx.text.set("LW:Goal", "Hold every land.");
		LivingWorldShellInfo war;
		war.strategicRequested = true;
		LivingWorldScenarioEntry scenario;
		scenario.name = "SyntheticWar";
		scenario.descriptionLabel = "LW:Describe";
		scenario.victoryTypes.push_back({ "LW:Type", "LW:Goal" });
		war.scenarios.push_back(scenario);
		fx.env.livingWorld = &war;
		fx.movie("Skirmish", { { "TestList", "AptMapPreview::MapGadgetInit", "StrategicScenarioDescription" } });
		AptSkirmish &lobby = fx.push<AptSkirmish>("Skirmish.apt");
		GameWindow *description = lobby.scenarioDescriptionWindow();
		REQUIRE(description != nullptr);
		REQUIRE(GadgetListBoxGetNumEntries(description) >= 1); // tolerance: the gadget may wrap the text into several rows; the joined text is exact below
		std::u16string shown;
		for (int row = 0; row < GadgetListBoxGetNumEntries(description); ++row)
		{
			shown += GadgetListBoxGetText(description, row, 0);
		}
		CHECK(shown == (edition == kRotwk ? u"The war of the ring begins.\n\nVictory: Domination\nHold every land." : u"The war of the ring begins."));
	}
}

// ==== Create-a-Hero ====================================================================================================================================

namespace
{
// one class with one type and one power button, in memory
struct HeroFx
{
	struct SavedGlobals
	{
		UpgradeCenter *upgrades = TheUpgradeCenter;
		CommandStore *commands = TheCommandStore;
		~SavedGlobals()
		{
			TheUpgradeCenter = upgrades;
			TheCommandStore = commands;
		}
	} saved;
	initest::Fixture ini;
	UpgradeCenter upgrades;
	CommandStore commands;
	CreateAHeroSystem system;
	CreateAHeroHeroList heroes;
	CreateAHeroScreenContext context;
	MenuFx fx;

	explicit HeroFx(GameEdition edition)
		: fx(edition)
	{
		TheUpgradeCenter = &upgrades;
		TheCommandStore = &commands;
		upgrades.init();
		upgrades.registerBlock(ini.env.blocks);
		ini.env.blocks.registerBlock("CommandButton", [](INI *p) { CommandStore::parseCommandButtonDefinitionGlobal(p); });
		REQUIRE(initest::loadError(ini.env, "upgrades.ini", "Upgrade Upgrade_CahClass\nEnd\nUpgrade Upgrade_CahType\nEnd\n") == "");
		REQUIRE(initest::loadError(ini.env, "buttons.ini",
					"CommandButton Command_SpecialAbilityNoPowerDummy\n  ButtonImage = SyntheticNoPower\nEnd\n"
					"CommandButton Command_CahStrike\n  CreateAHeroUIAllowableUpgrades = Upgrade_CahClass\n  CreateAHeroUIMinimumLevel = 1\nEnd\n") == "");
		CreateAHeroClass cls;
		cls.upgradeName = "Upgrade_CahClass";
		CreateAHeroSubClass type;
		type.upgradeName = "Upgrade_CahType";
		cls.subClasses.push_back(type);
		system.addClass(cls, nullptr);
		context.system = &system;
		context.heroes = &heroes;
		context.random = [](int low, int) { return low; };
		fx.env.createAHero = &context;
		fx.movie("CreateAHero", {}, { "AptCreateAHero::OnInitialized" });
	}
};
} // namespace

TEST_CASE("bfme2 ui parity: Create-a-Hero in BFME2 has no promo page, no price and no 'no power' choice (RW 0x91AA84 / 0x9C0527 / 0x9C34D4; BFME2 0x9B12C5 / 0x9B414F)")
{
	for (const GameEdition edition : { kRotwk, kBfme2 })
	{
		const std::string editionName = gameEditionName(edition);
		CAPTURE(editionName);
		const bool rotwk = edition == kRotwk;
		HeroFx h(edition);
		AptCreateAHero &screen = h.fx.push<AptCreateAHero>("CreateAHero.apt");
		const std::vector<std::string> providers = h.fx.wm->providerNames(), commands = h.fx.wm->commandNames();
		CHECK(has(providers, "AptCreateAHero::SuppressCAHPromo") == rotwk);
		CHECK(has(providers, "MyHero::HeroBuildCost") == rotwk);
		CHECK(has(providers, "MyHero::MaxAwards"));
		CHECK(has(commands, "AptCreateAHero::OnNoPowerSelect") == rotwk);
		CHECK(has(commands, "AptCreateAHero::OnPowerSelect"));
		// the price's text is never written
		CHECK((h.fx.wm->aptText("APT:MyHeroCost") != nullptr) == rotwk);
		CHECK(h.fx.wm->aptText("APT:MyHeroName") != nullptr);

		screen.setClassAndType(0, 0);
		screen.showPage('P');
		h.fx.tick();
		const std::string *noPower = h.fx.wm->aptImage("CAHNoPower");
		REQUIRE((noPower != nullptr) == rotwk);
		if (rotwk)
		{
			CHECK(*noPower == "SyntheticNoPower");
		}
		screen.chooseNoPower();
		h.fx.tick();
		CHECK(screen.powers().chosenCount() == (rotwk ? 1 : 0));
		REQUIRE(screen.choosePower(0, 0)); // a real power: both games
		h.fx.tick();
		CHECK(screen.powers().chosenCount() == (rotwk ? 2 : 1));
		CHECK(screen.myHero()->hero().powers[rotwk ? 1 : 0].commandButton == "Command_CahStrike");
	}
}

TEST_CASE("bfme2 ui parity: the Create-a-Hero model answers a price in RotWK only, and its power matrix refuses the empty choice in BFME2 (BFME2 0x9B3676)")
{
	HeroFx h(kRotwk);
	std::vector<std::string> rotwkNames = AptMyHero::providerNames(kRotwk);
	const std::vector<std::string> bfme2Names = AptMyHero::providerNames(kBfme2);
	REQUIRE(rotwkNames.back() == "MyHero::HeroBuildCost");
	rotwkNames.pop_back();
	CHECK(rotwkNames == bfme2Names); // the one name that differs
	AptMyHero rotwkHero(h.system, nullptr, nullptr, kRotwk), bfme2Hero(h.system, nullptr, nullptr, kBfme2);
	std::string value;
	CHECK(rotwkHero.provide("MyHero::HeroBuildCost", value));
	CHECK_FALSE(bfme2Hero.provide("MyHero::HeroBuildCost", value));
	CHECK(bfme2Hero.provide("MyHero::MaxAwards", value));
	for (const GameEdition edition : { kRotwk, kBfme2 })
	{
		const std::string editionName = gameEditionName(edition);
		CAPTURE(editionName);
		CreateAHeroHero hero;
		hero.classIndex = 0;
		hero.subClassIndex = 0;
		CahPowers powers;
		powers.build(hero, h.system, edition);
		CHECK((powers.noPower().button != nullptr) == (edition == kRotwk));
		CHECK(powers.select(nullptr, hero) == (edition == kRotwk));
		CHECK(powers.chosenCount() == (edition == kRotwk ? 1 : 0));
		REQUIRE(powers.cell(0, 0) != nullptr);
		CHECK(powers.select(powers.cell(0, 0), hero));
	}
}

// ==== multiplayer (GameNetwork/NetworkEditionRules.h) ==================================================================================================

TEST_CASE("bfme2 net parity: Quit on the disconnect screen says the game's own text in RotWK (RW 0x91962C), fixed English words in BFME2 (BFME2 0x91330A)")
{
	using NetworkEditionRules::quitChatLine;
	CHECK(quitChatLine(kRotwk, u"%ls hat das Spiel verlassen.", u"Gimli") == u"Gimli hat das Spiel verlassen.");
	CHECK(quitChatLine(kRotwk, u"%s left", u"Gimli") == u"Gimli left");
	CHECK(quitChatLine(kRotwk, u"", u"Gimli") == u""); // no such text: nothing is said
	CHECK(quitChatLine(kBfme2, u"%ls hat das Spiel verlassen.", u"Gimli") == u"Gimli has left the game.");
	CHECK(quitChatLine(kBfme2, u"", u"Gimli") == u"Gimli has left the game.");
	// a name that looks like a format is a name
	CHECK(quitChatLine(kRotwk, u"%ls left", u"%ls%s") == u"%ls%s left");
	CHECK(quitChatLine(kBfme2, u"", u"%ls") == u"%ls has left the game.");
}

TEST_CASE("bfme2 net parity: the host's start check asks for a scenario's MinPlayers in RotWK (RW 0x84326D / 0x843575), never in BFME2 (BFME2 0x840BDF)")
{
	TwoMaps source;
	MapGameText text;
	starttest::lobbyLabels(text);
	text.set("LAN:TooFewPlayers", "At least %d players");
	for (const GameEdition edition : { kRotwk, kBfme2 })
	{
		const std::string editionName = gameEditionName(edition);
		CAPTURE(editionName);
		SkirmishGameSetup setup(source, &text);
		setup.setEdition(edition);
		std::string error;
		REQUIRE_MESSAGE(setup.init(u"Gimli", 7, std::string(), &error), error); // the player and one AI
		setup.setStrategicMode(true);
		setup.setStrategicScenario({ 6, 3, {} });
		SkirmishGameSetup::StartCheck check = setup.checkStart(0, false);
		CHECK_FALSE(check.ok);
		if (edition == kRotwk)
		{
			CHECK(check.refusalLabel == "LAN:TooFewPlayers");
			CHECK(check.refusal == u"At least 3 players");
		}
		else
		{
			CHECK(check.refusalLabel == "GUI:NeedStartSpots"); // the next test both games have: nobody chose a region
		}
		// enough players: the same answer in both
		setup.setStrategicScenario({ 6, 2, {} });
		CHECK(setup.checkStart(0, false).refusalLabel == "GUI:NeedStartSpots");
		// a maximum below the minimum: RotWK starts nothing and says nothing
		setup.setStrategicScenario({ 2, 3, {} });
		CHECK(setup.checkStart(0, false).refusalLabel == (edition == kRotwk ? "" : "GUI:NeedStartSpots"));
		// both games: too many players
		setup.setStrategicScenario({ 1, 1, {} });
		CHECK(setup.checkStart(0, false).refusalLabel == "LAN:TooManyPlayers");
	}
}

TEST_CASE("bfme2 net parity: a MSG_ADD_TO_TEAMn that reaches the logic changes nothing in BFME2; on BFME1 data it works as in RotWK (S-5017)")
{
	struct Case
	{
		bool bfme1Data;
		GameEdition edition;
		bool works;
	};
	for (const Case &c : { Case{ false, kRotwk, true }, Case{ false, kBfme2, false }, Case{ true, kRotwk, true } })
	{
		CAPTURE(c.bfme1Data);
		const std::string editionName = gameEditionName(c.edition);
		CAPTURE(editionName);
		logictest::LogicWorld world(RandomAlgorithm::ZH_CarryChain, nullptr, c.bfme1Data);
		REQUIRE_MESSAGE(world.loadError.empty(), world.loadError);
		REQUIRE(world.w.load("Object GroupFighter\n KindOf = SELECTABLE INFANTRY\nEnd\n") == "");
		world.logic->setEdition(c.edition);
		GameLogicDispatch dispatch(*world.logic);
		PlayerCommands commands;
		commands.registerHandlers(dispatch);
		Player *alice = world.players.findPlayerWithName("Alice");
		Object *fighter = world.make("GroupFighter", world.teamOf("Alice"));
		GameMessage add(MSG_ADD_TO_TEAM3, alice->getPlayerIndex());
		add.appendObjectIDArgument(fighter->getID());
		dispatch.dispatch(add);
		CHECK(alice->hotkeySquad(3) == (c.works ? std::vector<ObjectID>{ fighter->getID() } : std::vector<ObjectID>{}));
		GameMessage create(MSG_CREATE_TEAM3, alice->getPlayerIndex()); // the message every edition has
		create.appendObjectIDArgument(fighter->getID());
		dispatch.dispatch(create);
		CHECK(alice->hotkeySquad(3) == std::vector<ObjectID>{ fighter->getID() });
	}
}

TEST_CASE("bfme2 net parity: the LAN list names a War of the Ring game's scenario in RotWK (RW 0x8485AF), leaves the cell empty in BFME2 (BFME2 0x845981); a sent chat line empties the entry in both")
{
	MountedArchive archive;
	archive.install = "synthetic";
	archive.canonicalPath = "test.big";
	archive.size = 1;
	archive.md5 = "0123456789abcdef0123456789abcdef";
	const ProfileIdentity profile = ProfileIdentity::compute({ archive }, RandomAlgorithm::ZH_CarryChain, {}, SimulationProfile::Faithful);
#ifdef _WIN32
	const int pid = 1234;
#else
	const int pid = (int)getpid();
#endif
	LANAPI::Options options;
	options.playerTemplateCount = 7;
	options.colorCount = 10;
	options.lobbyPortBase = (std::uint16_t)(28000 + (pid % 1000) * 16);
	options.lobbyPorts = 8;
	options.broadcast = false;
	options.extraTargets = { 0x7F000001u };
	options.resendMs = 300;
	options.actionTimeoutMs = 2000;
	for (const GameEdition edition : { kRotwk, kBfme2 })
	{
		const std::string editionName = gameEditionName(edition);
		CAPTURE(editionName);
		std::string error;
		LANAPI host(profile, u"Host", options), joiner(profile, u"Joiner", options);
		REQUIRE_MESSAGE(host.open(&error), error);
		REQUIRE_MESSAGE(joiner.open(&error), error);
		MenuFx fx(edition);
		fx.lobbySources();
		fx.env.lan = &joiner;
		fx.env.warOfTheRingOffered = true;
		LivingWorldShellInfo war;
		LivingWorldScenarioEntry scenario;
		scenario.name = "SyntheticWar";
		war.scenarios.push_back(scenario);
		fx.env.livingWorld = &war;
		fx.movie("LanLobby", { { "TestList", "AptLanLobby::InitGadgets", "LanLobby::CustomGamesList" }, { "TestEntry", "AptMpChat::InitGadgets", "ChatEntry" } },
			{ "AptLanLobby::OnInitialized" });
		AptLanLobby &lobby = fx.push<AptLanLobby>("LanLobby.apt");
		auto pump = [&](const std::function<bool()> &done) {
			for (int i = 0; i < 400; ++i)
			{
				host.update(NetMilliseconds());
				fx.wm->update(16);
				NetSleepMilliseconds(2);
				if (done())
				{
					return true;
				}
			}
			return false;
		};
		REQUIRE(pump([&] { return lobby.state() == 1 && lobby.gamesList() != nullptr; }));
		REQUIRE(fx.wm->invokeCallback("AptLanLobby::OnLoadScreen", "LanStrategic"));
		SkirmishGameInfo game;
		game.gameMode = 1;
		game.scenario = "SyntheticWar";
		game.mapName = fx.setup.map[0].name;
		game.slots[1].state = SLOT_OPEN;
		host.requestGameCreate(game);
		REQUIRE(pump([&] { return lobby.gameRows().size() == 1; }));
		CHECK(GadgetListBoxGetText(lobby.gamesList(), 0, 1) == u"Host");
		CHECK(lobby.gameRows()[0] == (edition == kRotwk ? "Host|1/2|SyntheticWar|" : "Host|1/2||"));
		CHECK(GadgetListBoxGetText(lobby.gamesList(), 0, 2) == (edition == kRotwk ? u"SyntheticWar" : u" ")); // the gadget keeps an empty text as one blank
		CHECK(GadgetListBoxGetText(lobby.gamesList(), 0, 3) == u"1/2");

		GameWindow *entry = lobby.chatEntryWindow();
		REQUIRE(entry != nullptr);
		GadgetTextEntrySetText(entry, u"well met");
		REQUIRE(fx.wm->invokeCallback("AptMpChat::Send", ""));
		CHECK(GadgetTextEntryGetText(entry) == u""); // the line went out
		GadgetTextEntrySetText(entry, u"  ");
		REQUIRE(fx.wm->invokeCallback("AptMpChat::Send", ""));
		CHECK(GadgetTextEntryGetText(entry) == (edition == kRotwk ? u"" : u"  ")); // nothing went out
	}
}

// ==== BFME1 and the stops ==============================================================================================================================

TEST_CASE("bfme2 ui/net parity: BFME1 data keeps RotWK's rules: its edition is RotWK201 (S-5017), and RotWK's are the defaults")
{
	initest::Fixture bfme1, bfme2, rotwk;
	bfme1.mount({ { "data/ini/default/subsystemlegend.ini", "" } });
	bfme2.mount({ { "data/ini/default/subsystemlegend.ini", "" }, { "data/ini/awardsystem.ini", "" } });
	rotwk.mount({ { "data/ini/default/subsystemlegend.ini", "" }, { "data/ini/default/subsystemlegendexpansion1.ini", "" }, { "data/ini/awardsystem.ini", "" } });
	REQUIRE(isBfme1Data(bfme1.fsys));
	CHECK_FALSE(isBfme2Data(bfme1.fsys)); // the shell's and the battles' test: BFME1 runs as RotWK201
	CHECK(isBfme2Data(bfme2.fsys));
	CHECK_FALSE(isBfme2Data(rotwk.fsys));
	CHECK(ShellEnvironment().edition == kRotwk);

	// every row of the two headers, RotWK's (and so BFME1's) answer and BFME2's
	using namespace AptEditionRules;
	CHECK((spellStoreHasAngmarLayout(kRotwk) && !spellStoreHasAngmarLayout(kBfme2)));
	CHECK((quitMenuDisablesRestartForDefeated(kRotwk) && !quitMenuDisablesRestartForDefeated(kBfme2)));
	CHECK((chatEntryAlwaysClears(kRotwk) && !chatEntryAlwaysClears(kBfme2)));
	CHECK((mainMenuHasExpansionCampaigns(kRotwk) && !mainMenuHasExpansionCampaigns(kBfme2)));
	CHECK((createAHeroHasPromoPage(kRotwk) && !createAHeroHasPromoPage(kBfme2)));
	CHECK((createAHeroShowsBuildCost(kRotwk) && !createAHeroShowsBuildCost(kBfme2)));
	CHECK((createAHeroHasNoPowerChoice(kRotwk) && !createAHeroHasNoPowerChoice(kBfme2)));
	CHECK((skirmishHasStrategicPromo(kRotwk) && !skirmishHasStrategicPromo(kBfme2)));
	CHECK((scenarioTextShowsVictoryType(kRotwk) && !scenarioTextShowsVictoryType(kBfme2)));
	CHECK((strategicHudShowsIncome(kRotwk) && !strategicHudShowsIncome(kBfme2)));
	CHECK((NetworkEditionRules::addToTeamMessages(kRotwk) && !NetworkEditionRules::addToTeamMessages(kBfme2)));
	CHECK((NetworkEditionRules::hostStartNeedsMinPlayers(kRotwk) && !NetworkEditionRules::hostStartNeedsMinPlayers(kBfme2)));
	CHECK((NetworkEditionRules::lanListShowsScenario(kRotwk) && !NetworkEditionRules::lanListShowsScenario(kBfme2)));
	CHECK(bannerSlots(kRotwk) == 4);
	CHECK(bannerSlots(kBfme2) == 2);
	CHECK(timeLineValueColor(kRotwk, true) == 0xFFFFFFFFu);
	CHECK(timeLineValueColor(kRotwk, false) == 0xFF7FAABBu);
	CHECK(timeLineValueColor(kBfme2, true) == 0xFF64FF64u);
	CHECK(timeLineValueColor(kBfme2, false) == 0xFFFFFFFFu);
}

TEST_CASE("bfme2 ui/net parity: what the port does in neither edition is a named stop (S-7950, S-7951)")
{
	const std::vector<std::string> lines = AptEditionRules::stopLines();
	REQUIRE(lines.size() == 2);
	CHECK(lines[0].rfind("[S-7950] ", 0) == 0);
	CHECK(lines[1].rfind("[S-7951] ", 0) == 0);
}
