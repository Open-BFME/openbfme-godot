// OpenBFME unit tests. GPL-3.0.
// BFME1's own multiplayer screens (docs/BFME1.md, Multiplayer) without game data: its movies differ from RotWK's in the names of the commands they send and
// of the functions the engine calls, have no Ready column and no Kick button. The movies here are in-memory ones with those names, the file system holds
// BFME1's mark alone, the LAN is two LANAPI on 127.0.0.1. With the game's own movies: tools/net/bfme1_multiplayer.sh.

#include "doctest.h"

#include "AptPlayerTestUtil.h"
#include "IniTestUtil.h"

#include "GameClient/GUI/AptGadgetLayer.h"
#include "GameClient/GUI/AptMessageBox.h"
#include "GameClient/GUI/AptScreens/AptLanLobby.h"
#include "GameClient/GUI/AptScreens/AptScreenFactories.h"
#include "GameClient/GUI/Gadgets.h"
#include "GameClient/GUI/Shell/Shell.h"
#include "GameClient/GUI/ShellEnvironment.h"
#include "GameClient/GUI/ShellServices.h"
#include "GameClient/GUI/Skirmish/SkirmishGameSetup.h"
#include "GameClient/GUI/WindowManager.h"
#include "GameNetwork/LANAPI.h"
#include "GameNetwork/Transport.h"

#include <algorithm>
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace
{
using namespace apttest;
using Strings = std::vector<std::string>;

// the movie's function: its name and arguments go to the trace
void traced(Asm &a, const std::string &name, const Strings &parameters = {})
{
	a.defineFunction(name, parameters, [&](Asm &b) {
		b.pushString(name);
		for (const std::string &p : parameters)
		{
			b.pushString(" ").op(APT_OP_ADD2).getStringVar(p).op(APT_OP_ADD2);
		}
		b.op(APT_OP_TRACE);
	});
}

struct Labels : GameTextSource
{
	bool fetch(const std::string &key, std::u16string &out) const override
	{
		out = key == "GUI:PlayerNoMap" ? u"%ls does not have the map %ls." : asciiToU16(key);
		return true;
	}
};

struct Setup : SkirmishSetupSource
{
	std::vector<SkirmishFaction> sides;
	std::vector<SkirmishColor> palette;
	std::vector<MapCacheEntry> levels;
	std::vector<int> cash{ 1000 };
	Setup()
	{
		for (const char *side : { "Gondor", "Mordor" })
		{
			SkirmishFaction f;
			f.templateName = std::string("Faction") + side;
			f.side = side;
			f.displayLabel = "INI:" + f.templateName;
			f.playableSide = true;
			sides.push_back(f);
		}
		palette.push_back({ "ColorBlue", "Color:Blue", 0x0000FFu, true });
		palette.push_back({ "ColorRed", "Color:Red", 0xFF0000u, true });
		MapCacheEntry m;
		m.name = "maps/known/known.map";
		m.displayName = u"Known Valley";
		m.isMultiplayer = m.isOfficial = true;
		m.numPlayers = 2;
		levels.push_back(m);
	}
	const std::vector<SkirmishFaction> &factions() const override { return sides; }
	const std::vector<SkirmishColor> &colors() const override { return palette; }
	const std::vector<MapCacheEntry> &maps() const override { return levels; }
	int defaultStartingCash() const override { return 1000; }
	const std::vector<int> &startingCashChoices() const override { return cash; }
	int mapContentsMask(const MapCacheEntry &) const override { return 1; }
	bool fileExists(const std::string &) const override { return false; }
	bool hasFileSystem() const override { return false; }
};

// one screen of BFME1's shell on an in-memory movie
struct Bfme1Shell
{
	initest::Fixture data{ { { "Data\\INI\\Default\\SubsystemLegend.ini", "; BFME1's legend\r\n" } } };
	MemorySource source;
	RecordingShellServices services;
	GadgetSkinData skins;
	Labels text;
	Setup setup;
	RecordingNewGameSink sink;
	MemorySkirmishProfiles profiles;
	ShellEnvironment environment;
	AptScreenFactoryTable factories;
	std::unique_ptr<WindowManager> wm;
	std::unique_ptr<AptGadgetLayer> layer;
	std::unique_ptr<Shell> shell;

	Bfme1Shell()
	{
		TestMovie level0, guiFX;
		level0.setRootFrames({ {} });
		source.add("AptLevel0", level0);
		guiFX.setRootFrames({ { guiFX.addActionItem(program(guiFX, [](Asm &a) {
			traced(a, "ShowMessageBox", { "kind", "large" });
			traced(a, "HideMessageBox", { "instant" });
		})) } });
		source.add("GuiFX", guiFX);
		environment.fileSystem = &data.fsys;
		environment.gameText = &text;
		environment.skirmish = &setup;
		environment.newGame = &sink;
		environment.profiles = &profiles;
		environment.services = &services;
	}
	void start()
	{
		wm = std::make_unique<WindowManager>(source, services);
		layer = std::make_unique<AptGadgetLayer>(*wm, source, skins);
		for (const char *kind : { "List", "Combo", "Entry" })
		{
			wm->registerComponent(kind, [this, kind](AptComponentRequest &r) { return gadget(kind, r); });
		}
		registerAptScreenFactories(factories);
		shell = std::make_unique<Shell>(*wm, factories, services, environment);
		wm->setShell(shell.get());
		wm->init();
	}
	std::shared_ptr<GameWindow> gadget(const std::string &kind, const AptComponentRequest &r)
	{
		AptScreen *top = shell->top();
		GameWindow *parent = top ? top->ownerWindow() : nullptr, *g = nullptr;
		WinInstanceData inst;
		GameWindowManager &gadgets = layer->gadgets();
		const int x = (int)r.x0, y = (int)r.y0;
		if (kind == "List")
		{
			inst.m_style = GWS_SCROLL_LISTBOX;
			ListboxData d;
			d.listLength = 64;
			d.columns = 1;
			g = gadgets.gogoGadgetListBox(parent, WIN_STATUS_ENABLED, x, y, 220, 30, &inst, &d, nullptr, false);
		}
		else if (kind == "Combo")
		{
			inst.m_style = GWS_COMBO_BOX;
			ComboBoxData d;
			d.maxChars = 32;
			d.maxDisplay = 5;
			d.listboxTemplate.listLength = 16;
			d.listboxTemplate.columns = 1;
			g = gadgets.gogoGadgetComboBox(parent, WIN_STATUS_ENABLED, x, y, 220, 30, &inst, &d, nullptr, false);
		}
		else
		{
			inst.m_style = GWS_ENTRY_FIELD;
			EntryData d;
			d.maxTextLen = 32;
			g = gadgets.gogoGadgetTextEntry(parent, WIN_STATUS_ENABLED, x, y, 220, 30, &inst, &d, nullptr, false);
		}
		return { g, [this](GameWindow *w) { if (w) layer->gadgets().winDestroy(w); } };
	}
	void tick(int n = 1)
	{
		for (int i = 0; i < n; ++i)
		{
			wm->update(33);
		}
	}
	int called(const std::string &call) const { return (int)std::count(wm->traces().begin(), wm->traces().end(), call); }
	bool noted(const std::string &kind, const std::string &detail = {}) const
	{
		return std::any_of(wm->notes().begin(), wm->notes().end(), [&](const WindowManagerNote &n) { return n.kind == kind && n.detail.find(detail) != std::string::npos; });
	}
};

// LanLobby.apt with the functions BFME1's has and the lobby's gadgets, those of the setup page's second slot among them
TestMovie lanLobbyMovie(Bfme1Shell &fx)
{
	TestMovie library, lobby;
	library.addCharacter(0);
	lobby.addCharacter(0);
	const Strings kinds = { "List", "Combo", "Entry" };
	for (std::size_t i = 0; i < kinds.size(); ++i)
	{
		TestMovie::Place shape;
		shape.characterId = library.addCharacter(library.addShape(0, 0, 220, 30, 1));
		library.addExport(kinds[i], library.addCharacter(library.addSprite({ { library.addPlaceItem(shape) } })));
		lobby.addCharacter(0);
		lobby.addImport("Gadgets", kinds[i], (int)i + 1);
	}
	std::vector<std::uint32_t> frame;
	frame.push_back(lobby.addActionItem(program(lobby, [](Asm &a) {
		for (const char *name : { "StartLobby", "HostGame", "JoinGame", "CancelGame", "EnablePlayGame", "EnableCreateGame", "EnableJoinGame", "DisableJoinGame" })
		{
			traced(a, name);
		}
		fscmd(a, "AptLanLobby::OnInitialized");
	})));
	struct Gadget
	{
		const char *name;
		const char *ref;
		int kind;
	};
	const Gadget gadgets[] = {
		{ "LanLobby::CustomGamesList", "AptLanLobby::InitGadgets", 1 },
		{ "LanLobby::NameEntry", "AptLanLobby::InitGadgets", 3 },
		{ "LanLobby::Chat", "AptLanLobby::InitGadgets", 1 },
		{ "LanLobby::ChatEntry", "AptLanLobby::InitGadgets", 3 },
		{ "LanLobby::CustomPlayerList", "AptLanLobby::InitGadgets", 1 },
		{ "1~Player", "MpGameSetup::GadgetInit", 2 },
	};
	int depth = 0;
	for (const Gadget &g : gadgets)
	{
		TestMovie::Place p;
		p.characterId = g.kind;
		p.depth = ++depth;
		p.flags |= APT_PLACE_HASNAME | APT_PLACE_HASCLIPACTION | APT_PLACE_HASMATRIX;
		p.name = "Gadget" + std::to_string(depth);
		p.translation[0] = 10;
		p.translation[1] = 40.0f * (float)depth;
		p.events.push_back({ APT_CLIP_CONSTRUCT, 0, program(lobby, [&](Asm &a) {
			a.pushString("_type").setStringVar(g.kind == 1 ? "ListBox" : g.kind == 2 ? "ComboBox" : "TextEntry");
			a.pushString("_Init").setStringVar(g.ref);
			a.pushString("_WindowId").setStringVar(g.name);
		}) });
		frame.push_back(lobby.addPlaceItem(p));
	}
	lobby.setRootFrames({ frame });
	fx.source.add("Gadgets", library);
	return lobby;
}

std::unique_ptr<LANAPI> localLan(const std::u16string &name)
{
#ifdef _WIN32
	const int pid = 2468;
#else
	const int pid = (int)getpid();
#endif
	LANAPI::Options o;
	o.playerTemplateCount = 2;
	o.colorCount = 2;
	o.lobbyPortBase = (std::uint16_t)(28000 + (pid % 1000) * 4);
	o.lobbyPorts = 4;
	o.broadcast = false;
	o.extraTargets = { 0x7F000001u };
	o.resendMs = 100;
	auto lan = std::make_unique<LANAPI>(ProfileIdentity::compute({}, RandomAlgorithm::ZH_CarryChain, {}), name, o);
	std::string error;
	REQUIRE_MESSAGE(lan->open(&error), error);
	return lan;
}

// this player's lobby screen, and another player's LAN on the same machine
struct LanFx : Bfme1Shell
{
	std::unique_ptr<LANAPI> own = localLan(u"Elrond"), other;
	AptLanLobby *screen = nullptr;
	LanFx(const std::u16string &otherName = u"Gimli") : other(localLan(otherName))
	{
		TestMovie lobby = lanLobbyMovie(*this);
		source.add("LanLobby", lobby);
		environment.lan = own.get();
		start();
		shell->push("LanLobby.apt");
		screen = dynamic_cast<AptLanLobby *>(shell->top());
		REQUIRE(screen);
		REQUIRE(until([&] { return screen->state() == 1 && screen->gamesList(); }));
	}
	bool until(const std::function<bool()> &done, int ms = 5000)
	{
		for (const std::uint64_t end = NetMilliseconds() + (std::uint64_t)ms; NetMilliseconds() < end;)
		{
			own->update(NetMilliseconds());
			other->update(NetMilliseconds());
			tick();
			if (done())
			{
				return true;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
		return false;
	}
	void press(const std::string &command) { REQUIRE(wm->invokeCallback(command, "")); }
	bool heard(const std::string &line) const
	{
		const Strings &chat = screen->chatLines();
		return std::any_of(chat.begin(), chat.end(), [&](const std::string &l) { return l.find(line) != std::string::npos; });
	}
	// Create Game, and the other player joins by what the lobby announced
	void hostWithTheOther()
	{
		press("AptLanLobby::CreateGame");
		REQUIRE(until([&] { return own->amIHost() && screen->state() == 4; }));
		REQUIRE(until([&] { return !other->games().empty(); }));
		other->requestGameJoin(0);
		REQUIRE(until([&] { return other->currentGame() && own->currentGame()->info.slots[1].isHuman(); }));
	}
};
} // namespace

TEST_CASE("bfme1 multiplayer: the message box is GuiFX.apt's root's, with its own records and commands, and waits for the clip before it")
{
	Bfme1Shell fx;
	fx.start();
	AptMessageBox box(*fx.wm, *fx.shell);
	REQUIRE(box.level() >= 0); // tolerance: any free level (the refusal is -1)
	std::vector<int> answers;
	box.show(AptMessageBox::TYPE_YES_NO, u"Title", u"Text", [&](int b) {
		answers.push_back(b);
		box.show(AptMessageBox::TYPE_OK, u"Second", std::u16string(300, u'x'));
	});
	REQUIRE(fx.wm->aptText("APT:MessageBoxGenericTitle"));
	CHECK(*fx.wm->aptText("APT:MessageBoxGenericTitle") == "Title");
	CHECK(*fx.wm->aptText("APT:MessageBoxGenericText") == "Text");
	CHECK(box.calls().empty());
	fx.tick();
	box.update();
	CHECK(fx.called("ShowMessageBox YesNo false") == 1);
	// the answer comes from the closing clip's last frame: a box it opens is shown by the next update, and the old clip's Hidden does not end it
	REQUIRE(fx.wm->invokeCallback("AptGuiFX::MessageBoxNo", ""));
	REQUIRE(fx.wm->invokeCallback("AptGuiFX::MessageBoxHidden", ""));
	CHECK(answers == std::vector<int>{ AptMessageBox::BUTTON_NO });
	CHECK(box.type() == AptMessageBox::TYPE_OK);
	CHECK(fx.called("ShowMessageBox Ok true") == 0);
	box.update();
	CHECK(fx.called("ShowMessageBox Ok true") == 1);
	CHECK(box.buttonCommand("Ok") == "AptGuiFX::MessageBoxOk");
	REQUIRE(fx.wm->invokeCallback(box.buttonCommand("Ok"), ""));
	CHECK(box.type() == AptMessageBox::TYPE_NONE);
	box.show(AptMessageBox::TYPE_NON_INTERACTIVE, u"", u"wait");
	box.update();
	box.hide(true);
	box.update();
	CHECK(fx.called("HideMessageBox true") == 1);
	CHECK(fx.wm->noteCount("invoke-failed") == 0);
}

TEST_CASE("bfme1 multiplayer: the main menu's Multiplayer button opens the movie's own page")
{
	Bfme1Shell fx;
	TestMovie menu;
	menu.setRootFrames({ { menu.addActionItem(program(menu, [](Asm &a) { traced(a, "StartMultiplayerNav"); })) } });
	fx.source.add("MainMenu", menu);
	fx.start();
	fx.shell->push("MainMenu.apt");
	fx.tick(2);
	REQUIRE(fx.wm->invokeCallback("AptMainMenu::MultiplayerButtonPressed", ""));
	CHECK(fx.called("StartMultiplayerNav") == 1);
}

TEST_CASE("bfme1 multiplayer: the LAN lobby answers BFME1's commands, and its list has the host, the map and the players")
{
	LanFx f;
	for (const char *name : { "Cancel", "Exit", "StartGame", "CreateGame", "JoinGameButtonPressed", "Options", "Chat::OnBttnEnterText", "SkipComponentRender", "CustomGamesDefault",
			 "CustomGamesPlayersList" })
	{
		CHECK_MESSAGE(f.wm->hasCommand(std::string("AptLanLobby::") + name), name);
	}
	CHECK_FALSE(f.wm->hasCommand("AptLanLobby::OnCreateGameBttn"));
	CHECK(f.called("StartLobby") == 1);

	// the other player's game: joined through the list. There is no Ready box: having the map is enough, and again after the host changed the game
	SkirmishGameInfo game;
	game.mapName = "maps/known/known.map";
	game.slots[0].state = SLOT_PLAYER;
	game.slots[1].state = SLOT_OPEN;
	f.other->requestGameCreate(game);
	REQUIRE(f.until([&] { return GadgetListBoxGetNumEntries(f.screen->gamesList()) == 1; }));
	CHECK(GadgetListBoxGetNumColumns(f.screen->gamesList()) == 3);
	CHECK(GadgetListBoxGetText(f.screen->gamesList(), 0, 0) == u"Gimli");
	CHECK(GadgetListBoxGetText(f.screen->gamesList(), 0, 1) == u"Known Valley");
	CHECK(GadgetListBoxGetText(f.screen->gamesList(), 0, 2) == u"1/2");
	GadgetListBoxSetSelected(f.screen->gamesList(), 0);
	f.press("AptLanLobby::JoinGameButtonPressed");
	REQUIRE(f.until([&] { return f.own->currentGame() != nullptr; }));
	CHECK(f.called("JoinGame") == 1);
	CHECK(f.called("HostGame") == 0);
	REQUIRE(f.until([&] { return f.other->currentGame()->accepted[1]; }));
	SkirmishGameInfo changed = f.other->currentGame()->info;
	changed.startingCash = 2000;
	REQUIRE(f.other->hostSetOptions(changed));
	CHECK_FALSE(f.other->currentGame()->accepted[1]);
	CHECK(f.until([&] { return f.other->currentGame()->accepted[1]; }));
	// a map this player does not have: no accept
	changed = f.other->currentGame()->info;
	changed.mapName = "maps/missing/missing.map";
	REQUIRE(f.other->hostSetOptions(changed));
	CHECK_FALSE(f.until([&] { return f.other->currentGame()->accepted[1]; }, 400));
	// the host leaves: this player hears it in a box, back in the lobby
	f.other->requestGameLeave();
	REQUIRE(f.until([&] { return f.own->currentGame() == nullptr && f.called("ShowMessageBox Ok false") == 1; }));
	CHECK(f.screen->messageBox()->text() == u"GUI:HostLeft");
	CHECK(f.screen->state() == 1);
}

TEST_CASE("bfme1 multiplayer: a LAN host who presses Play Game hears which player lacks the map, and starts once everybody has it")
{
	LanFx f;
	f.hostWithTheOther();
	CHECK(f.called("HostGame") == 1);
	f.press("AptLanLobby::StartGame"); // the other player gives no accept: as one without the map
	REQUIRE(f.until([&] { return f.called("EnablePlayGame") == 1; }));
	CHECK(f.screen->state() == 4);
	CHECK(f.until([&] { return f.heard("Gimli does not have the map Known Valley."); }));
	f.other->requestAccept(true);
	REQUIRE(f.until([&] { return f.own->currentGame()->accepted[1]; }));
	f.press("AptLanLobby::StartGame");
	CHECK(f.until([&] { return f.screen->state() == 6; }));
	CHECK(f.noted("lan-start-refused", "Gimli does not have the map"));
}

TEST_CASE("bfme1 multiplayer: the line about the missing map takes a player's name as it is")
{
	LanFx f(u"%ls");
	f.hostWithTheOther();
	f.press("AptLanLobby::StartGame");
	CHECK(f.until([&] { return f.heard("%ls does not have the map Known Valley."); }));
}

TEST_CASE("bfme1 multiplayer: a LAN countdown goes on over an accept that comes again, and stops when it stays away")
{
	LanFx f;
	f.hostWithTheOther();
	f.other->requestAccept(true);
	REQUIRE(f.until([&] { return f.own->currentGame()->accepted[1]; }));
	f.press("AptLanLobby::StartGame");
	REQUIRE(f.until([&] { return f.screen->state() == 6; }));
	const int enabled = f.called("EnablePlayGame");
	SkirmishGameInfo changed = f.own->currentGame()->info;
	changed.startingCash = 2000;
	REQUIRE(f.own->hostSetOptions(changed));
	REQUIRE_FALSE(f.own->currentGame()->accepted[1]);
	f.other->requestAccept(true);
	CHECK_FALSE(f.until([&] { return f.screen->state() != 6; }, 1500));
	CHECK(f.own->currentGame()->accepted[1]);
	// a change the other player gives no accept for: as one without the new map
	changed.startingCash = 3000;
	REQUIRE(f.own->hostSetOptions(changed));
	REQUIRE(f.until([&] { return f.screen->state() == 4; }, 3000));
	CHECK(f.called("EnablePlayGame") == enabled + 1);
	CHECK(f.until([&] { return f.heard("Gimli does not have the map Known Valley."); }));
	CHECK_FALSE(f.own->started());
	// the next start waits its own second for the accept
	f.press("AptLanLobby::StartGame");
	f.other->requestAccept(true);
	CHECK(f.until([&] { return f.screen->state() == 6; }));
}

TEST_CASE("bfme1 multiplayer: a LAN host removes a player by giving the slot another state")
{
	LanFx f;
	f.hostWithTheOther();
	GameWindow *combo = f.screen->slotGadget(1, "Player");
	REQUIRE(combo);
	REQUIRE(f.until([&] { return GadgetComboBoxGetText(combo) == u"Gimli" && GadgetComboBoxGetLength(combo) == 6; }));
	CHECK((combo->winGetStatus() & WIN_STATUS_ENABLED) == WIN_STATUS_ENABLED);
	GadgetComboBoxSetSelectedPos(combo, 1); // Closed
	REQUIRE(f.until([&] { return f.other->currentGame() == nullptr; }));
	CHECK(f.own->currentGame()->info.slots[1].state == SLOT_CLOSED);
	CHECK(GadgetComboBoxGetText(combo) == u"GUI:Closed");
}
