// OpenBFME unit tests. GPL-3.0.
// Lane MP-2: LanLobby.apt through the real shell (GameClient/GUI/AptScreens/AptLanLobby.h) on two LAN lobbies (GameNetwork/LANAPI.h, localhost sockets):
// the host's Create Game puts its game in the joiner's game list, the joiner's Join (a selected row) seats it in MpGameSetup, the joiner's faction combo
// reaches the host and the host's slot is not the joiner's to change, chat, the host's Kick sends the joiner back to the list and it joins again, Play Game
// is refused until the joiner accepted, then both screens hand the start to the host program (ShellAction::LanGameStart). SKIP loudly without the retail
// installs.

#include "doctest.h"
#include "AptPlayerTestUtil.h"

#include "GameClient/GUI/AptGadgetLayer.h"
#include "GameClient/GUI/AptMessageBox.h"
#include "GameClient/GUI/WindowManager.h"
#include "GameClient/GUI/MenuNavigator.h"
#include "GameClient/GUI/Shell/Shell.h"
#include "GameClient/GUI/ShellEnvironment.h"
#include "Libraries/Source/Apt/Apt.h"
#include "Libraries/Source/Apt/AptCharacterInst.h"
#include "Libraries/Source/Apt/AptRenderList.h"

#include "StartShellFx.h"

#include "GameClient/GUI/AptScreens/AptLanLobby.h"
#include "GameClient/GUI/AptScreens/AptSimpleScreens.h"
#include "GameClient/GUI/Gadgets.h"
#include "GameClient/GUI/GameWindow.h"
#include "GameClient/GUI/ProfileSwitch.h"
#include "Common/GameEdition.h"
#include "GameNetwork/LANAPI.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace
{
std::uint16_t lobbyTestPortBase()
{
#ifdef _WIN32
	const int pid = 4321;
#else
	const int pid = (int)getpid();
#endif
	return (std::uint16_t)(44000 + (pid % 1000) * 16);
}

std::unique_ptr<LANAPI> testLan(const ProfileIdentity &profile, const std::u16string &name, int factions, int colors)
{
	LANAPI::Options o;
	o.playerTemplateCount = factions; // lane MP-2 (review): the ranges the host checks requests against
	o.colorCount = colors;
	o.lobbyPortBase = lobbyTestPortBase();
	o.lobbyPorts = 8;
	o.broadcast = false;
	o.extraTargets = { 0x7F000001u };
	o.resendMs = 300;
	o.actionTimeoutMs = 2000;
	auto lan = std::make_unique<LANAPI>(profile, name, o);
	std::string error;
	REQUIRE_MESSAGE(lan->open(&error), error);
	return lan;
}

bool hasRequest(const RecordingShellServices &s, ShellAction a)
{
	return std::any_of(s.requests.begin(), s.requests.end(), [a](const ShellRequest &r) { return r.action == a; });
}

bool hasNote(WindowManager &wm, const std::string &kind)
{
	return std::any_of(wm.notes().begin(), wm.notes().end(), [&](const WindowManagerNote &n) { return n.kind == kind; });
}
} // namespace


namespace
{
// lane UI-1: the setup page's CHAT tab (TabButtons.ChatTab, shown while AptMpGameRules::ShowChat is "1") pressed through its own DoButtonCallBack
AptCharacterInst *findClip(AptCharacterInst *c, const std::string &parent, const std::string &name)
{
	if (!c)
	{
		return nullptr;
	}
	AptSpriteInst *sp = c->asSprite();
	if (!sp)
	{
		return nullptr;
	}
	for (AptCharacterInst *child : sp->children())
	{
		if (child && child->instName() == name && c->instName() == parent)
		{
			return child;
		}
		if (AptCharacterInst *found = findClip(child, parent, name))
		{
			return found;
		}
	}
	return nullptr;
}
bool pressChatTab(WindowManager &wm, int level)
{
	AptCharacterInst *tab = findClip(wm.apt().level(level), "TabButtons", "ChatTab");
	std::string error;
	return tab && wm.apt().invoke(tab, "DoButtonCallBack", {}, nullptr, &error);
}
} // namespace

TEST_CASE("shellfb1: the LAN browser is not a host and retains preview controls while host setup has the map picker")
{
	OPENBFME_REQUIRE_START(s);
	const ProfileIdentity profile = ProfileIdentity::compute({}, RandomAlgorithm::ZH_CarryChain, {});
	auto lan = testLan(profile, u"Host", s->world->playerTemplates().getPlayerTemplateCount(), (int)s->settings.multiplayerColors.size());
	starttest::ShellFx fx(*s, 11);
	fx.environment.lan = lan.get();
	fx.shell->push("LanLobby.apt");
	REQUIRE(fx.shell->errors().empty());
	auto *screen = dynamic_cast<AptLanLobby *>(fx.shell->top());
	REQUIRE(screen);
	auto run = [&](int state) {
		for (int i = 0; i < 300; ++i)
		{
			fx.tick(1);
			if (screen->state() == state)
			{
				fx.tick(60);
				return true;
			}
		}
		return false;
	};
	auto hostMode = [&] {
		std::string value;
		CHECK(fx.wm->getExtern("MpGameSetup::HostMode", value) == AptExternResult::Value);
		return value;
	};
	REQUIRE(run(1));
	CHECK(hostMode() == "0");
	CHECK(fx.wm->setExtern("MpGameSetup::HostMode", "1"));
	CHECK(hostMode() == "0");
	REQUIRE(screen->mapListWindow());
	CHECK(screen->mapListWindow()->winIsHidden());
	CHECK(screen->mapInfoWindow() != nullptr);
	REQUIRE(fx.wm->invokeCallback("AptLanLobby::OnCreateGameBttn", ""));
	REQUIRE(run(4));
	CHECK(hostMode() == "1");
	CHECK(fx.wm->setExtern("MpGameSetup::HostMode", "false"));
	CHECK(hostMode() == "1");
	REQUIRE(screen->mapListWindow());
	CHECK_FALSE(screen->mapListWindow()->winIsHidden());
	CHECK(*fx.wm->aptText("APT:CurrentMapName") != "");
	lan->requestSlotOptions(LANAPI::kKeep, LANAPI::kKeep, LANAPI::kKeep, 1, LANAPI::kKeep);
	fx.tick(5);
	REQUIRE(screen->setup()->info().slots[0].startPos == 1);
	SkirmishGameInfo resumed = lan->currentGame()->info; // a saved war staged in this room
	resumed.gameMode = 1;
	resumed.resumeSave = "0123456789abcdef0123456789abcdef";
	resumed.resumeHash = 1234;
	REQUIRE(lan->hostSetOptions(resumed));
	fx.tick(5);
	REQUIRE(screen->setup()->info().resumed());
	REQUIRE(fx.wm->invokeCallback("AptLanLobby::OnCancelBttn", ""));
	REQUIRE(run(1));
	CHECK(hostMode() == "0");
	REQUIRE(screen->mapListWindow());
	CHECK(screen->mapListWindow()->winIsHidden());
	CHECK(screen->mapInfoWindow() != nullptr);
	// issue #762: the map of the game made before is not left in the lobby
	REQUIRE(fx.wm->aptText("APT:CurrentMapName"));
	CHECK(*fx.wm->aptText("APT:CurrentMapName") == "");
	// another game: the host's start of the one before is gone with it (a new LANGameInfo), the seat is random again
	REQUIRE(fx.wm->invokeCallback("AptLanLobby::OnCreateGameBttn", ""));
	REQUIRE(run(4));
	REQUIRE(lan->currentGame());
	CHECK(lan->currentGame()->info.slots[0].startPos == -1);
	CHECK_FALSE(lan->currentGame()->info.resumed());
	CHECK(lan->currentGame()->info.resumeHash == 0);
}

TEST_CASE("edition1 retail: a join refused because the host plays the other game edition says so in the join box; another refusal keeps the game's text")
{
	OPENBFME_REQUIRE_START(s);
	const std::string sim = "0123456789abcdef0123456789abcdef", otherSim = "ffffffffffffffffffffffffffffffff";
	auto identity = [](const std::string &simData, GameEdition e) {
		return ProfileIdentity::compute({}, RandomAlgorithm::ZH_CarryChain, {}, SimulationProfile::Faithful, {}, simData, {}, e);
	};
	const int templates = s->world->playerTemplates().getPlayerTemplateCount(), colors = (int)s->settings.multiplayerColors.size();
	for (const bool otherEdition : { true, false })
	{
		CAPTURE(otherEdition);
		std::unique_ptr<LANAPI> hostLan = testLan(identity(otherSim, otherEdition ? GameEdition::BFME2_106 : GameEdition::RotWK201), u"Host", templates, colors);
		std::unique_ptr<LANAPI> joinLan = testLan(identity(sim, GameEdition::RotWK201), u"Joiner", templates, colors);
		starttest::ShellFx host(*s, 23);
		starttest::ShellFx join(*s, 24);
		host.environment.lan = hostLan.get();
		host.environment.services = &host.services;
		join.environment.lan = joinLan.get();
		join.environment.services = &join.services;
		host.shell->push("LanLobby.apt");
		join.shell->push("LanLobby.apt");
		AptLanLobby *hs = dynamic_cast<AptLanLobby *>(host.shell->top());
		AptLanLobby *js = dynamic_cast<AptLanLobby *>(join.shell->top());
		REQUIRE(hs);
		REQUIRE(js);
		auto run = [&](const std::function<bool()> &done, int limit = 300) {
			for (int i = 0; i < limit; ++i)
			{
				host.tick(1);
				join.tick(1);
				NetSleepMilliseconds(2);
				if (done())
				{
					return true;
				}
			}
			return false;
		};
		REQUIRE(run([&] { return hs->state() == 1 && js->state() == 1; }));
		CHECK(host.wm->invokeCallback("AptLanLobby::OnCreateGameBttn", ""));
		REQUIRE(run([&] { return hs->state() == 4 && js->gameRows().size() == 1; }));
		GadgetListBoxSetSelected(js->gamesList(), 0);
		CHECK(join.wm->invokeCallback("AptLanLobby::OnJoinGameBttn", ""));
		const auto denied = [&] {
			const std::vector<std::string> &log = joinLan->log();
			return std::any_of(log.begin(), log.end(), [](const std::string &l) { return l.find("join denied") != std::string::npos; });
		};
		REQUIRE(run(denied));
		run([] { return false; }, 5); // the screen takes the event at its next update
		CHECK(js->state() == 1);
		CHECK_FALSE(joinLan->currentGame());
		const std::vector<std::string> named{ "edition|The host plays BFME2 1.06; this game runs RotWK 2.01." };
		CHECK(js->boxesShown() == (otherEdition ? named : std::vector<std::string>()));
	}
}

TEST_CASE("mp2 retail: LanLobby.apt hosts and joins a LAN game: the list, Join, a player's own options through the host, chat, Kick and rejoin, Accept, "
		  "Play Game hands every player the start")
{
	OPENBFME_REQUIRE_START(s);
	MountedArchive a;
	a.install = "rotwk";
	a.canonicalPath = "test.big";
	a.size = 1;
	a.md5 = "0123456789abcdef0123456789abcdef";
	const ProfileIdentity profile = ProfileIdentity::compute({ a }, RandomAlgorithm::ZH_CarryChain, {});
	std::unique_ptr<LANAPI> hostLan = testLan(profile, u"Host", s->world->playerTemplates().getPlayerTemplateCount(), (int)s->settings.multiplayerColors.size());
	std::unique_ptr<LANAPI> joinLan = testLan(profile, u"Joiner", s->world->playerTemplates().getPlayerTemplateCount(), (int)s->settings.multiplayerColors.size());
	starttest::ShellFx host(*s, 11);
	starttest::ShellFx join(*s, 12);
	// The game keeps GuiFX loaded for tooltips even after the lobby releases its message box.
	AptGuiFXScreen guiFX(*host.wm, *host.shell);
	host.environment.lan = hostLan.get();
	host.environment.services = &host.services;
	join.environment.lan = joinLan.get();
	join.environment.services = &join.services;
	host.shell->push("LanLobby.apt");
	join.shell->push("LanLobby.apt");
	REQUIRE(host.shell->errors().empty());
	REQUIRE(join.shell->errors().empty());
	AptLanLobby *hs = dynamic_cast<AptLanLobby *>(host.shell->top());
	AptLanLobby *js = dynamic_cast<AptLanLobby *>(join.shell->top());
	REQUIRE(hs);
	REQUIRE(js);
	// both screens tick (the screens pump their lobbies, RW 0x8490FB) until `done`
	auto run = [&](const std::function<bool()> &done, int limit = 300) {
		for (int i = 0; i < limit; ++i)
		{
			host.tick(1);
			join.tick(1);
			NetSleepMilliseconds(2);
			if (done())
			{
				return true;
			}
		}
		return false;
	};
	// the movies are ready: StartLobby, state 1 (the game list)
	REQUIRE(run([&] { return hs->state() == 1 && js->state() == 1; }));
	// issue #762: the lobby has its Chat tab (RW 0x845AE2 query 3) with the players in it, and no game selected shows no map
	std::string showChat;
	CHECK(join.wm->getExtern("AptMpGameRules::ShowChat", showChat) == AptExternResult::Value);
	CHECK(showChat == "1");
	auto shownMap = [&] {
		const std::string *t = join.wm->aptText("APT:CurrentMapName");
		return t ? *t : std::string("(not set)");
	};
	REQUIRE(js->mapInfoWindow());
	CHECK(shownMap() == "");
	CHECK(GadgetListBoxGetNumEntries(js->mapInfoWindow()) == 0);
	// the movie opens on that tab by itself, as in retail
	REQUIRE(run([&] { return js->chatEntryWindow() && js->chatPlayersWindow() && hs->chatListWindow(); }));
	CHECK_FALSE(js->chatEntryWindow()->winIsHidden());
	REQUIRE(run([&] { return GadgetListBoxGetNumEntries(js->chatPlayersWindow()) == 2; }));
	// a new name is in this player's own list at once: nothing comes back from the network for it
	auto listed = [&](const std::u16string &name) {
		for (int i = 0; i < GadgetListBoxGetNumEntries(js->chatPlayersWindow()); ++i)
		{
			if (GadgetListBoxGetText(js->chatPlayersWindow(), i, 0) == name)
			{
				return true;
			}
		}
		return false;
	};
	CHECK(listed(u"Joiner"));
	REQUIRE(js->nameEntryWindow());
	for (const char16_t *name : { u"Renamed", u"Joiner" })
	{
		GadgetTextEntrySetText(js->nameEntryWindow(), name);
		js->nameEntryWindow()->manager().winSendSystemMsg(js->ownerWindow(), GEM_EDIT_DONE, reinterpret_cast<WindowMsgData>(js->nameEntryWindow()), 0);
		CHECK(listed(name));
	}
	GadgetTextEntrySetText(js->chatEntryWindow(), u"lobby line");
	CHECK(join.wm->invokeCallback("AptMpChat::Send", ""));
	REQUIRE(run([&] { return !hs->chatLines().empty(); }));
	CHECK(hs->chatLines().back() == "[Joiner] lobby line");
	// Create Game (RW 0x847B85): the host's game; the setup movie is up (state 4)
	CHECK(host.wm->invokeCallback("AptLanLobby::OnCreateGameBttn", ""));
	REQUIRE(run([&] { return hs->state() == 4; }));
	CHECK(hostLan->amIHost());
	host.tick(60);
	// issue #763: the new game has as many open slots as its map has starts (GameInfo::adjustSlotsForMap, RW 0x80171A), and another map changes them
	const auto usable = [&] {
		int n = 0;
		for (const SkirmishGameSlot &slot : hostLan->currentGame()->info.slots)
		{
			n += slot.state != SLOT_CLOSED ? 1 : 0;
		}
		return n;
	};
	const std::string firstMap = hostLan->currentGame()->info.mapName;
	REQUIRE(hs->setup()->findMap(firstMap));
	CHECK(usable() == hs->setup()->findMap(firstMap)->numPlayers);
	REQUIRE(hs->mapListWindow());
	const auto chooseMap = [&](const std::function<bool(const MapCacheEntry &)> &wanted) {
		const std::vector<std::string> keys = hs->mapListKeys();
		for (size_t row = 0; row < keys.size(); ++row)
		{
			const MapCacheEntry *m = hs->setup()->findMap(keys[row]);
			if (m && wanted(*m))
			{
				GadgetListBoxSetSelected(hs->mapListWindow(), (int)row);
				return true;
			}
		}
		return false;
	};
	for (const int players : { 2, 8, 2, 4 })
	{
		CAPTURE(players);
		REQUIRE(chooseMap([&](const MapCacheEntry &m) { return m.numPlayers == players; }));
		CHECK(usable() == players);
		CHECK(hs->setup()->info().slots[1].state == SLOT_OPEN);
	}
	REQUIRE(chooseMap([&](const MapCacheEntry &m) { return m.name == firstMap; }));
	host.tick(10);
	MenuNavigator controller(*host.wm);
	controller.setMenu(hs->level(), hs);
	REQUIRE(controller.supportsControllerSections());
	controller.setControllerSections(true);
	for (int section : { 2, 0, 1 })
	{
		controller.switchControllerSection(1);
		INFO("controller section ", section);
		CHECK(controller.controllerSection() == section);
		REQUIRE_FALSE(controller.targets().empty());
		bool representative = false;
		for (const auto &target : controller.targets())
			representative |= target.id.find(section == 2 ? ".MapList" : section == 0 ? ".PlayGame." : ".PlayerList.") != std::string::npos;
		CHECK(representative);
	}
	// RB cycles Map -> Rules -> Chat -> Map; LB wraps back through Chat.
	const char *activeTabs[] = { "RulesTab", "ChatTab", "MapTab", "ChatTab", "RulesTab", "MapTab" };
	int tabStep = 0;
	for (MenuNavKey key : { MenuNavKey::PageNext, MenuNavKey::PageNext, MenuNavKey::PageNext,
		MenuNavKey::PagePrevious, MenuNavKey::PagePrevious, MenuNavKey::PagePrevious })
	{
		REQUIRE(controller.key(key));
		host.tick(60);
		CHECK(controller.controllerSection() == 2);
		for (const char *name : { "MapTab", "RulesTab", "ChatTab" })
		{
			bool available = false;
			for (const auto &target : controller.targets()) available |= target.id.find(std::string(".TabButtons.") + name + ".") != std::string::npos;
			CHECK(available == (std::string(name) != activeTabs[tabStep]));
		}
		++tabStep;
		if (std::string(activeTabs[tabStep - 1]) == "ChatTab")
		{
			REQUIRE(hs->chatEntryWindow());
			bool chatInSection = false;
			for (const auto &target : controller.targets()) chatInSection |= target.window == hs->chatEntryWindow();
			CHECK(chatInSection);
		}
	}
	controller.setControllerSections(false);

	// the host takes another map than the one both screens began with
	const std::string openingMap = *host.wm->aptText("APT:CurrentMapName"), openingKey = hs->setup()->info().mapName;
	REQUIRE(hs->mapListWindow());
	for (size_t row = 0; row < hs->mapListKeys().size(); ++row)
	{
		const MapCacheEntry *m = hs->setup()->findMap(hs->mapListKeys()[row]);
		if (m && m->name != openingKey && m->numPlayers == hs->setup()->findMap(openingKey)->numPlayers)
		{
			GadgetListBoxSetSelected(hs->mapListWindow(), (int)row);
			break;
		}
	}
	REQUIRE(hs->setup()->info().mapName != openingKey);

	// the joiner's list shows it (columns GameName, Players, Map, Ping, Status)
	REQUIRE(run([&] { return js->gameRows().size() == 1; }));
	CHECK(js->gameRows()[0].rfind("Host|1/" + std::to_string(usable()) + "|", 0) == 0);
	// Join of the selected row seats the joiner
	REQUIRE(js->gamesList());
	join.tick(40);
	REQUIRE_FALSE(join.wm->componentInputBlocked());
	starttest::wheelAndClickRow(join, js->gamesList(), 0);
	int clickedRow = -1;
	GadgetListBoxGetSelected(js->gamesList(), &clickedRow);
	REQUIRE(clickedRow == 0);
	// the selected game's map; with the selection gone, none (RW 0x8474D9)
	const std::string hostedMap = *host.wm->aptText("APT:CurrentMapName");
	CHECK(!hostedMap.empty());
	CHECK(hostedMap != openingMap);
	// the host's new map reaches the lobby with its next announcement (resendMs, 300 ms here): the wait is longer than that
	CHECK(run([&] { return shownMap() == hostedMap; }));
	GadgetListBoxSetSelected(js->gamesList(), -1);
	CHECK(run([&] { return shownMap().empty(); }, 10));
	GadgetListBoxSetSelected(js->gamesList(), 0);
	CHECK(run([&] { return shownMap() == hostedMap; }, 10));
	AptValue joinEnabled;
	REQUIRE(join.wm->apt().level(js->level())->getMember("vJoinGameEnabled", joinEnabled));
	CHECK(joinEnabled.toBoolean(7));
	CHECK(join.wm->invokeCallback("AptLanLobby::OnJoinGameBttn", ""));
	REQUIRE(run([&] { return js->state() == 4 && hostLan->currentGame()->info.slots[1].isHuman(); }));
	CHECK(joinLan->localSlot() == 1);
	REQUIRE(run([&] { return hs->setup()->info().slots[1].name == u"Joiner"; }));
	CHECK(js->setup()->info().slots[0].name == u"Host");
	join.tick(60);
	MenuNavigator guestController(*join.wm);
	guestController.setMenu(js->level(), js);
	CHECK(guestController.supportsControllerSections());

	// the joiner's own faction through its combo: a request the host applies and re-broadcasts
	// (DoJoinGame plays the lobby out and the setup in: its gadgets come up a few frames later)
	REQUIRE(run([&] {
		GameWindow *f = js->slotGadget(1, "PlayerTemplate");
		return f && GadgetComboBoxGetLength(f) > 2 && hs->slotGadget(1, "PlayerTemplate");
	}));
	GameWindow *faction = js->slotGadget(1, "PlayerTemplate");
	GadgetComboBoxSetSelectedPos(faction, 2, false);
	const int wanted = js->setup()->info().slots[1].playerTemplate;
	CHECK(wanted >= 0);
	REQUIRE(run([&] { return hostLan->currentGame()->info.slots[1].playerTemplate == wanted; }));
	CHECK(run([&] { return hs->setup()->info().slots[1].playerTemplate == wanted; }));
	// the host's slot is not the joiner's to change; the joiner's is not the host's
	REQUIRE(js->slotGadget(0, "PlayerTemplate"));
	auto enabled = [](GameWindow *w) { return (w->winGetStatus() & WIN_STATUS_ENABLED) != 0; };
	CHECK(!enabled(js->slotGadget(0, "PlayerTemplate")));
	CHECK(enabled(js->slotGadget(1, "PlayerTemplate")));
	CHECK(!enabled(hs->slotGadget(1, "PlayerTemplate")));
	// chat (lane UI-1: RotWK's Send reads the ChatEntry gadget, RW 0x9BEDE0, and a line reads "[name] text", RW 0x649E5C)
	REQUIRE(run([&] { return pressChatTab(*join.wm, js->level()) && pressChatTab(*host.wm, hs->level()); }));
	// GitHub #23: one REQUIRE per side, so a failure says which window is missing
	REQUIRE(run([&] { return js->chatEntryWindow() != nullptr; }));
	REQUIRE(run([&] { return hs->chatListWindow() != nullptr; }));
	GadgetTextEntrySetText(js->chatEntryWindow(), u"  hello host ");
	CHECK(join.wm->invokeCallback("AptMpChat::Send", ""));
	CHECK(GadgetTextEntryGetText(js->chatEntryWindow()).empty());
	REQUIRE(run([&] { return !hs->chatLines().empty() && hs->chatLines().back() != "[Joiner] lobby line"; }));
	CHECK(hs->chatLines().back() == "[Joiner] hello host");
	REQUIRE(hs->chatListWindow());
	CHECK(GadgetListBoxGetText(hs->chatListWindow(), GadgetListBoxGetNumEntries(hs->chatListWindow()) - 1, 0) == u"[Joiner] hello host");
	// Play Game before the joiner accepted: refused, the movie's EnablePlayGame
	CHECK(host.wm->invokeCallback("AptLanLobby::OnStartGameBttn", ""));
	run([&] { return hs->state() == 4 && hasNote(*host.wm, "lan-start-refused"); }, 30);
	CHECK(hasNote(*host.wm, "lan-start-refused"));
	CHECK(!hostLan->started());
	// the host kicks the joiner (MpGameSetup::OnKickPlayer): its screen goes back to the list (state 9 -> 0 -> 1), and it joins again
	CHECK(host.wm->invokeCallback("MpGameSetup::OnKickPlayer", "1"));
	REQUIRE(run([&] { return js->state() == 1 && joinLan->inLobby(); }));
	CHECK(hostLan->currentGame()->info.slots[1].state == SLOT_OPEN);
	REQUIRE(js->messageBox());
	REQUIRE(js->messageBox()->type() == AptMessageBox::TYPE_OK);
	js->messageBox()->hide(true);
	join.tick(10);
	CHECK(js->messageBox()->type() == AptMessageBox::TYPE_NONE);
	// back on the list (the movie's CancelGame: LanOpenPlay seeks back to "_lobby"): the list refills, keeps a selection across the announcements'
	// refills, and Join seats the joiner again
	REQUIRE(run([&] { return js->gameRows().size() == 1 && js->gamesList(); }));
	run([] { return false; }, 40);
	REQUIRE(js->gamesList());
	GadgetListBoxSetSelected(js->gamesList(), 0);
	run([] { return false; }, 20);
	int selected = -1;
	REQUIRE(js->gamesList());
	GadgetListBoxGetSelected(js->gamesList(), &selected);
	CHECK(selected == 0);
	CHECK(join.wm->invokeCallback("AptLanLobby::OnJoinGameBttn", ""));
	REQUIRE(run([&] { return js->state() == 4 && hostLan->currentGame()->info.slots[1].isHuman(); }));
	CHECK(joinLan->localSlot() == 1);
	// lane OWNERFIX-2 (Sol's review): the rejoined joiner's own Handicap combo (RW 0x840B9D, item data the value) reaches the host through its slot request,
	// the host's own slot keeps its handicap, and the START carries it below
	REQUIRE(run([&] {
		GameWindow *h = js->slotGadget(1, "Handicap");
		return h && GadgetComboBoxGetLength(h) == 20;
	}));
	GadgetComboBoxSetSelectedPos(js->slotGadget(1, "Handicap"), 6, false); // -30%
	REQUIRE(js->setup()->info().slots[1].handicap == -30);
	REQUIRE(run([&] { return hostLan->currentGame()->info.slots[1].handicap == -30; }));
	CHECK(run([&] { return hs->setup()->info().slots[1].handicap == -30; }));
	CHECK(hostLan->currentGame()->info.slots[0].handicap == 0);
	// lane ONLINE-5: the Ready column (the LAN panel's flag 0x20, RW 0x848C6B): each screen told its movie the boxes' states (RW 0x84211D): the host's
	// slot ticked, the joiner's own box the only one that takes a press
	REQUIRE(run([&] { return hs->readyIcon(1) == "_disabledUnchecked" && js->readyIcon(1) == "_enabledUnchecked"; }));
	CHECK(hs->readyIcon(0) == "_disabledChecked");
	CHECK(js->readyIcon(0) == "_disabledChecked");
	CHECK(hs->readyIcon(2) == "_none");
	// The local Ready box must draw and accept through mouse input, not an invoked callback.
	join.tick(60);
	AptCharacterInst *ready = join.wm->apt().resolvePath(join.wm->apt().level(js->level()),
		"LanOpenPlay.JoinMain.instance1.PlayerList.~1.Ready");
	REQUIRE(ready);
	REQUIRE(ready->globallyVisible());
	AptButtonInst *readyButton = starttest::firstButtonIn(ready);
	REQUIRE(readyButton);
	AptRenderList readyDraw;
	join.wm->apt().buildRenderList(readyDraw);
	const std::string readyPath = ready->targetPath() + ".";
	CHECK(std::any_of(readyDraw.commands.begin(), readyDraw.commands.end(), [&](const AptRenderCommand &cmd) {
		return cmd.path.rfind(readyPath, 0) == 0 && cmd.kind == AptRenderCommand::Kind::Shape
			&& cmd.geometry && !cmd.fills.empty() && cmd.color.mul[3] > 0;
	}));
	starttest::clickButton(join, *readyButton);
	REQUIRE(run([&] { return hostLan->currentGame()->accepted[1]; }));
	REQUIRE(run([&] { return hs->readyIcon(1) == "_disabledChecked" && js->readyIcon(1) == "_enabledChecked"; }));
	CHECK(!enabled(js->slotGadget(1, "PlayerTemplate"))); // RW 0x843F6E: a joiner who accepted cannot change its row
	auto *message = host.at(guiFX.level(), "MessageBox");
	REQUIRE(message);
	const std::string messagePath = message->targetPath() + ".";
	auto drawsMessage = [&]() {
		AptRenderList draw;
		host.wm->apt().buildRenderList(draw);
		return std::any_of(draw.commands.begin(), draw.commands.end(), [&](const AptRenderCommand &cmd) {
			return cmd.path.rfind(messagePath, 0) == 0 && cmd.kind == AptRenderCommand::Kind::Shape
				&& cmd.geometry && !cmd.fills.empty() && cmd.color.mul[3] > 0;
		});
	};
	CHECK_FALSE(drawsMessage());
	CHECK(host.wm->invokeCallback("AptLanLobby::OnStartGameBttn", ""));
	// lane UI-1: the start counts down first (RW 0x843840 / 0x84392C: six seconds of LAN:GameStartTimer lines to every player, then five seconds of the
	// QM:STARTINGGAME box)
	REQUIRE(run([&] { return hs->countingDown(); }, 100));
	REQUIRE(run([&] { return hs->startingBoxShown(); }, 20000));
	REQUIRE(hs->messageBox() != nullptr);
	CHECK(hs->messageBox()->type() == AptMessageBox::TYPE_NON_INTERACTIVE);
	REQUIRE(run(drawsMessage, 60));
	CHECK(js->chatLines().size() >= 5); // the five countdown lines reached the joiner
	REQUIRE(run([&] { return hasRequest(host.services, ShellAction::LanGameStart) && hasRequest(join.services, ShellAction::LanGameStart); }, 20000));
	CHECK_FALSE(hs->startingBoxShown());
	CHECK(hs->messageBox() == nullptr);
	REQUIRE(host.at(guiFX.level(), "MessageBox"));
	CHECK_FALSE(drawsMessage());
	CHECK(hostLan->started());
	CHECK(joinLan->started());
	CHECK(joinLan->start().game.game == hostLan->start().game.game);
	CHECK(joinLan->start().game.game.slots[1].name == u"Joiner");
	CHECK(joinLan->start().localSlot == 1);
	CHECK(joinLan->start().game.game.slots[1].handicap == -30); // lane OWNERFIX-2
	CHECK(hostLan->start().game.game.slots[0].handicap == 0);
	CHECK(hostLan->errors().empty());
	CHECK(joinLan->errors().empty());
}

// lane UBERJOIN-1 (S-4860): the LAN game list tags an Uber game; Join from Normal asks Yes / No: No stays in the list, Yes switches the profile for the
// game and joins it, leaving the room puts the player's own mode back. The mode is the announced GameInfo's simulation profile (UBER-1's wire field)
TEST_CASE("uberjoin1 retail: the LAN list tags an Uber game; Join from Normal asks Yes / No: No stays, Yes switches and joins, leaving restores")
{
	OPENBFME_REQUIRE_START(s);
	MountedArchive a;
	a.install = "rotwk";
	a.canonicalPath = "test.big";
	a.size = 1;
	a.md5 = "0123456789abcdef0123456789abcdef";
	const ProfileIdentity normal = ProfileIdentity::compute({ a }, RandomAlgorithm::ZH_CarryChain, {}, SimulationProfile::Faithful);
	const ProfileIdentity uber = ProfileIdentity::compute({ a }, RandomAlgorithm::ZH_CarryChain, {}, SimulationProfile::Uber);
	std::unique_ptr<LANAPI> hostLan = testLan(uber, u"Host", s->world->playerTemplates().getPlayerTemplateCount(), (int)s->settings.multiplayerColors.size());
	std::unique_ptr<LANAPI> joinLan = testLan(normal, u"Joiner", s->world->playerTemplates().getPlayerTemplateCount(), (int)s->settings.multiplayerColors.size());
	starttest::ShellFx host(*s, 21);
	starttest::ShellFx join(*s, 22);
	// the host program's side of the switch (GodotGameWorld::switch_profile_for_game / restore_simulation_profile): the LAN lobby follows the identity
	int requests = 0, restores = 0;
	SimulationProfile current = SimulationProfile::Faithful;
	std::string refuse;
	ProfileSwitch ps;
	ps.current = [&]() { return current; };
	ps.digestOf = [&](SimulationProfile p) { return (p == SimulationProfile::Uber ? uber : normal).digest; };
	ps.request = [&](SimulationProfile p, std::string *why) {
		++requests;
		if (!refuse.empty())
		{
			*why = refuse;
			return false;
		}
		if (!joinLan->setProfile(p == SimulationProfile::Uber ? uber : normal))
		{
			*why = "in a game";
			return false;
		}
		current = p;
		return true;
	};
	ps.restore = [&]() {
		++restores;
		current = SimulationProfile::Faithful;
		joinLan->setProfile(normal);
	};
	host.environment.lan = hostLan.get();
	host.environment.services = &host.services;
	join.environment.lan = joinLan.get();
	join.environment.services = &join.services;
	join.environment.profileSwitch = &ps;
	host.shell->push("LanLobby.apt");
	join.shell->push("LanLobby.apt");
	REQUIRE(host.shell->errors().empty());
	REQUIRE(join.shell->errors().empty());
	AptLanLobby *hs = dynamic_cast<AptLanLobby *>(host.shell->top());
	AptLanLobby *js = dynamic_cast<AptLanLobby *>(join.shell->top());
	REQUIRE(hs);
	REQUIRE(js);
	auto run = [&](const std::function<bool()> &done, int limit = 300) {
		for (int i = 0; i < limit; ++i)
		{
			host.tick(1);
			join.tick(1);
			NetSleepMilliseconds(2);
			if (done())
			{
				return true;
			}
		}
		return false;
	};
	REQUIRE(run([&] { return hs->state() == 1 && js->state() == 1; }));
	CHECK(host.wm->invokeCallback("AptLanLobby::OnCreateGameBttn", ""));
	REQUIRE(run([&] { return hs->state() == 4; }));
	CHECK(std::find(hs->chatLines().begin(), hs->chatLines().end(), "This room uses Enhanced mode.") != hs->chatLines().end());
	REQUIRE(run([&] { return js->gameRows().size() == 1; }));
	const std::string row = js->gameRows()[0];
	CHECK(row.rfind("|uber") == row.size() - 5);
	{
		// the header cells are the movie's own: the four sort buttons of the list's frame (Status, Game Name, Map, Players), read from the APT; the movie
		// has no Ping header (the fifth column's cell must still start right of the Players header's left edge and inside the list)
		std::map<std::string, std::pair<float, float>> headers; // name -> stage x of the cell's left and right edge
		std::function<void(AptCharacterInst *)> walk = [&](AptCharacterInst *c) {
			if (!c)
			{
				return;
			}
			if (c->instName().rfind("OnSort", 0) == 0)
			{
				float x0, y0, x1, y1, a, b, cx, d;
				REQUIRE(c->contentBounds(x0, y0, x1, y1));
				c->globalMatrix().apply(x0, y0, a, b);
				c->globalMatrix().apply(x1, y1, cx, d);
				headers[c->instName()] = { a, cx };
			}
			if (AptSpriteInst *sp = c->asSprite())
			{
				for (AptCharacterInst *k : sp->children())
				{
					walk(k);
				}
			}
		};
		walk(join.wm->apt().level(js->level()));
		REQUIRE(headers.size() == 4); // exactly Status, Game Name, Map, Players: a movie without one of them fails here, not silently
		REQUIRE(headers.count("OnSortStatus"));
		REQUIRE(headers.count("OnSortName"));
		REQUIRE(headers.count("OnSortMap"));
		REQUIRE(headers.count("OnSortPlayers"));
		int listX = 0, listY = 0, listW = 0, listH = 0;
		js->gamesList()->winGetScreenPosition(&listX, &listY);
		js->gamesList()->winGetSize(&listW, &listH);
		float cellLeft[5];
		float x = (float)listX;
		for (int c = 0; c < 5; ++c)
		{
			cellLeft[c] = x;
			x += (float)GadgetListBoxGetColumnWidth(js->gamesList(), c);
		}
		const char *order[4] = { "OnSortStatus", "OnSortName", "OnSortMap", "OnSortPlayers" };
		for (int c = 0; c < 4; ++c)
		{
			const auto &h = headers[order[c]];
			// the windows' integer coordinates may sit up to one pixel left of a header cell's fractional edge
			CHECK_MESSAGE(cellLeft[c] >= std::floor(h.first), "column " << c << " starts at " << cellLeft[c] << ", its header " << order[c] << " at " << h.first); // tolerance: containment in the header cell read from the APT (a cell's left edge is a range, not one value); the window coordinates are integers
			CHECK_MESSAGE(cellLeft[c] < h.second, "column " << c << " starts at " << cellLeft[c] << ", past its header " << order[c] << "'s right edge " << h.second); // tolerance: containment in the header cell read from the APT (a cell's left edge is a range, not one value); the window coordinates are integers
		}
		CHECK_MESSAGE(cellLeft[4] >= std::floor(headers["OnSortPlayers"].first), "the Ping column starts at " << cellLeft[4]); // tolerance: containment in the header cell read from the APT (a cell's left edge is a range, not one value); the window coordinates are integers
		CHECK_MESSAGE(cellLeft[4] < (float)(listX + listW), "the Ping column starts inside the list"); // tolerance: containment in the header cell read from the APT (a cell's left edge is a range, not one value); the window coordinates are integers
	}
	// the cells sit under the movie's headers Status, Game Name, Map, Players, Ping (they once stood one column off: the name under Status); an empty cell holds a space
	REQUIRE(js->gamesList());
	CHECK(GadgetListBoxGetText(js->gamesList(), 0, 0) == u" ");
	CHECK(GadgetListBoxGetText(js->gamesList(), 0, 1) == u"Host  - ENHANCED");
	CHECK(GadgetListBoxGetText(js->gamesList(), 0, 2) == u"map mp adorn river");
	CHECK(GadgetListBoxGetText(js->gamesList(), 0, 3) == u"1/8");
	CHECK(GadgetListBoxGetText(js->gamesList(), 0, 4) == u" ");
	const std::string prompt = "mode-switch|This game uses Enhanced mode. Switch to Enhanced mode and join? (Your setting changes back after the game.)";
	// Join: the box asks; nothing switched, nothing sent
	REQUIRE(js->gamesList());
	GadgetListBoxSetSelected(js->gamesList(), 0);
	CHECK(join.wm->invokeCallback("AptLanLobby::OnJoinGameBttn", ""));
	REQUIRE(run([&] { return js->boxesShown().size() == 1; }));
	CHECK(js->boxesShown()[0] == prompt);
	CHECK(requests == 0);
	CHECK(js->messageBox()->type() == AptMessageBox::TYPE_YES_NO);
	run([] { return false; }, 20);
	CHECK(!joinLan->currentGame());
	// No: stays in the list, unswitched, no error box
	join.wm->fscommand("_level" + std::to_string(js->messageBox()->level()) + ".MessageBox_OnButtonNo", "");
	run([] { return false; }, 30);
	CHECK(js->state() == 1);
	CHECK(requests == 0);
	CHECK(joinLan->profile().simulationProfile() == SimulationProfile::Faithful);
	CHECK(!joinLan->currentGame());
	CHECK(js->boxesShown().size() == 1);
	// Yes: switched, joined
	GadgetListBoxSetSelected(js->gamesList(), 0);
	CHECK(join.wm->invokeCallback("AptLanLobby::OnJoinGameBttn", ""));
	REQUIRE(run([&] { return js->boxesShown().size() == 2; }));
	join.wm->fscommand("_level" + std::to_string(js->messageBox()->level()) + ".MessageBox_OnButtonYes", "");
	REQUIRE(run([&] { return js->state() == 4 && hostLan->currentGame()->info.slots[1].isHuman(); }));
	CHECK(requests == 1);
	CHECK(current == SimulationProfile::Uber);
	CHECK(joinLan->profile().simulationProfile() == SimulationProfile::Uber);
	CHECK(js->boxesShown().size() == 2);
	CHECK(std::find(js->chatLines().begin(), js->chatLines().end(), "This room uses Enhanced mode.") != js->chatLines().end());
	// leaving: the player's own mode again
	const int restoresBefore = restores;
	CHECK(join.wm->invokeCallback("AptLanLobby::OnCancelBttn", ""));
	REQUIRE(run([&] { return js->state() == 1; }));
	CHECK(restores == restoresBefore + 1);
	CHECK(current == SimulationProfile::Faithful);
	CHECK(joinLan->profile().simulationProfile() == SimulationProfile::Faithful);
	// a refused switch: a named box, still in the list
	refuse = "the simulation profile cannot change inside a LAN game (leave it first)";
	REQUIRE(run([&] { return js->gameRows().size() == 1; }));
	GadgetListBoxSetSelected(js->gamesList(), 0);
	CHECK(join.wm->invokeCallback("AptLanLobby::OnJoinGameBttn", ""));
	REQUIRE(run([&] { return js->boxesShown().size() == 3; }));
	join.wm->fscommand("_level" + std::to_string(js->messageBox()->level()) + ".MessageBox_OnButtonYes", "");
	REQUIRE(run([&] { return js->boxesShown().size() == 4; }));
	CHECK(js->boxesShown()[3] == "mode-switch-failed|The game mode could not be switched: " + refuse);
	CHECK(!joinLan->currentGame());
	CHECK(joinLan->profile().simulationProfile() == SimulationProfile::Faithful);
}

TEST_CASE("uberjoin1: sorted LAN list maps display rows to the advertised game for mode prompt and join")
{
	using namespace apttest;
	MountedArchive a;
	a.install = "rotwk";
	a.canonicalPath = "test.big";
	a.size = 1;
	a.md5 = "0123456789abcdef0123456789abcdef";
	const ProfileIdentity normal = ProfileIdentity::compute({ a }, RandomAlgorithm::ZH_CarryChain, {}, SimulationProfile::Faithful);
	const ProfileIdentity uber = ProfileIdentity::compute({ a }, RandomAlgorithm::ZH_CarryChain, {}, SimulationProfile::Uber);

	std::unique_ptr<LANAPI> hostNormal = testLan(normal, u"NormalHost", 7, 10);
	std::unique_ptr<LANAPI> hostUber = testLan(uber, u"UberHost", 7, 10);
	std::unique_ptr<LANAPI> joinLan = testLan(normal, u"Joiner", 7, 10);

	// Synthetic LanLobby + GuiFX movies so this test runs without retail archives.
	MemorySource source;
	TestMovie emptyMovie;
	emptyMovie.setRootFrames({ {} });
	source.add("AptLevel0", emptyMovie);
	source.add("GuiFX", emptyMovie);
	TestMovie lobbyMovie;
	const auto shape = lobbyMovie.addCharacter(lobbyMovie.addShape(0, 0, 300, 120, 0));
	const auto sprite = lobbyMovie.addCharacter(lobbyMovie.addSprite({ { lobbyMovie.addPlaceItem(placeChar(shape, 1, "bounds")) } }));
	lobbyMovie.addExport("GamesList", sprite);
	auto placement = placeChar(sprite, 1, "gamesList");
	placement.flags |= APT_PLACE_HASCLIPACTION;
	placement.events.push_back({ APT_CLIP_CONSTRUCT, 0, program(lobbyMovie, [](Asm &code) {
		code.pushString("_type").setStringVar("GamesList");
		code.pushString("_Init").setStringVar("AptLanLobby::InitGadgets");
		code.pushString("_WindowId").setStringVar("LanLobby::CustomGamesList");
	}) });
	lobbyMovie.setRootFrames({ {
		lobbyMovie.addPlaceItem(placement),
		lobbyMovie.addActionItem(program(lobbyMovie, [](Asm &code) {
			fscmd(code, "AptLanLobby::OnInitialized");
			code.op(APT_OP_STOP);
		})),
	} });
	source.add("LanLobby", lobbyMovie);

	RecordingShellServices services;
	WindowManager wm(source, services);
	GadgetSkinData skins;
	AptGadgetLayer layer(wm, source, skins);
	wm.setGadgetLayer(&layer);
	wm.registerComponent("GamesList", [&](AptComponentRequest &) -> std::shared_ptr<GameWindow> {
		WinInstanceData instance;
		instance.m_style = GWS_SCROLL_LISTBOX;
		ListboxData data;
		data.columns = 5;
		data.columnWidthPercentage = { 14, 37, 42, 6, 1 };
		data.listLength = 16;
		return std::shared_ptr<GameWindow>(layer.gadgets().gogoGadgetListBox(nullptr, WIN_STATUS_ENABLED, 0, 0, 300, 120, &instance, &data, nullptr, false),
			[&layer](GameWindow *w) { layer.gadgets().winDestroy(w); });
	});

	int switchRequests = 0, restores = 0;
	SimulationProfile current = SimulationProfile::Faithful;
	ProfileSwitch ps;
	ps.current = [&]() { return current; };
	ps.digestOf = [&](SimulationProfile p) { return (p == SimulationProfile::Uber ? uber : normal).digest; };
	ps.request = [&](SimulationProfile p, std::string *why) {
		++switchRequests;
		if (!joinLan->setProfile(p == SimulationProfile::Uber ? uber : normal))
		{
			*why = "in a game";
			return false;
		}
		current = p;
		return true;
	};
	ps.restore = [&]() {
		++restores;
		current = SimulationProfile::Faithful;
		joinLan->setProfile(normal);
	};

	ShellEnvironment env;
	env.lan = joinLan.get();
	env.services = &services;
	env.profileSwitch = &ps;
	AptScreenFactoryTable factories;
	factories.registerFactory("LanLobby.apt", [](AptScreenContext &ctx) {
		return std::make_unique<AptLanLobby>(ctx.windows, ctx.shell, ctx.environment);
	});
	Shell shell(wm, factories, services, env);
	shell.push("LanLobby.apt");
	REQUIRE(shell.errors().empty());
	auto *screen = dynamic_cast<AptLanLobby *>(shell.top());
	REQUIRE(screen);

	auto pump = [&](const std::function<bool()> &done, int limit = 400) {
		for (int i = 0; i < limit; ++i)
		{
			const std::uint64_t now = NetMilliseconds();
			hostNormal->update(now);
			hostUber->update(now);
			wm.update(16);
			NetSleepMilliseconds(2);
			if (done()) return true;
		}
		return false;
	};
	REQUIRE(pump([&] { return screen->state() == 1 && screen->gamesList() != nullptr; }));

	// Advertise NormalHost (2/3 players: host + 1 AI, one open slot) first so joinLan->games()[0] is NormalHost.
	SkirmishGameInfo normalInfo;
	normalInfo.mapName = "maps/map mp adorn river/map mp adorn river.map";
	normalInfo.mapStartCount = 8;
	normalInfo.slots[1].state = SLOT_EASY_AI;
	normalInfo.slots[2].state = SLOT_OPEN;
	hostNormal->requestGameCreate(normalInfo);
	REQUIRE(pump([&] { return joinLan->games().size() == 1; }));

	// Advertise UberHost (1/2 players) second so joinLan->games()[1] is UberHost.
	// Default Players sort (ascending) puts UberHost at display row 0 and NormalHost at display row 1.
	SkirmishGameInfo uberInfo;
	uberInfo.mapName = "maps/map mp adorn river/map mp adorn river.map";
	uberInfo.mapStartCount = 8;
	uberInfo.slots[1].state = SLOT_OPEN;
	hostUber->requestGameCreate(uberInfo);
	REQUIRE(pump([&] { return screen->gameRows().size() == 2; }));

	REQUIRE(joinLan->games()[0].name == u"NormalHost");
	REQUIRE(joinLan->games()[1].name == u"UberHost");
	REQUIRE(screen->gameRows()[0].find("UberHost|1/2|") == 0);
	REQUIRE(screen->gameRows()[1].find("NormalHost|2/3|") == 0);

	// Selecting display row 0 (UberHost) must prompt for Uber mode switch and join UberHost.
	GadgetListBoxSetSelected(screen->gamesList(), 0);
	CHECK(wm.invokeCallback("AptLanLobby::OnJoinGameBttn", ""));
	REQUIRE(pump([&] { return screen->boxesShown().size() == 1; }));
	CHECK(screen->boxesShown()[0].find("mode-switch|This game uses Enhanced mode.") == 0);
	REQUIRE(screen->messageBox() != nullptr);
	wm.fscommand("_level" + std::to_string(screen->messageBox()->level()) + ".MessageBox_OnButtonYes", "");
	REQUIRE(pump([&] { return screen->state() == 4 && hostUber->currentGame()->info.slots[1].isHuman(); }));
	CHECK(switchRequests == 1);
	CHECK(current == SimulationProfile::Uber);
	CHECK_FALSE(hostNormal->currentGame()->info.slots[2].isHuman());

	// Leave UberHost and verify mode restores to Faithful.
	CHECK(wm.invokeCallback("AptLanLobby::OnCancelBttn", ""));
	REQUIRE(pump([&] { return screen->state() == 1 && screen->gameRows().size() == 2; }));
	CHECK(current == SimulationProfile::Faithful);

	// Selecting display row 1 (NormalHost) must join NormalHost directly without any mode-switch prompt.
	GadgetListBoxSetSelected(screen->gamesList(), 1);
	CHECK(wm.invokeCallback("AptLanLobby::OnJoinGameBttn", ""));
	REQUIRE(pump([&] { return screen->state() == 4 && hostNormal->currentGame()->info.slots[2].isHuman(); }));
	CHECK(screen->boxesShown().size() == 1);
	CHECK(switchRequests == 1);
	CHECK(current == SimulationProfile::Faithful);
}

namespace
{
void collectButtons(AptCharacterInst *c, std::vector<AptButtonInst *> &out)
{
	if (!c)
	{
		return;
	}
	if (AptButtonInst *b = c->asButton())
	{
		if (b->globallyVisible())
		{
			out.push_back(b);
		}
		return;
	}
	if (AptSpriteInst *sp = c->asSprite())
	{
		for (AptCharacterInst *k : sp->children())
		{
			collectButtons(k, out);
		}
	}
}

// presses the visible button whose path holds `part` when the pointer at its centre reaches it (a player's click); false: none reachable
bool pressReachable(starttest::ShellFx &fx, AptLanLobby &screen, const std::string &part)
{
	std::vector<AptButtonInst *> all;
	collectButtons(fx.wm->apt().level(screen.level()), all);
	for (AptButtonInst *b : all)
	{
		float x0, y0, x1, y1, x, y;
		if (b->targetPath().find(part) == std::string::npos || !b->contentBounds(x0, y0, x1, y1))
		{
			continue;
		}
		b->globalMatrix().apply((x0 + x1) / 2, (y0 + y1) / 2, x, y);
		AptButtonInst *hit = fx.wm->apt().input().hitTestButtons(x, y);
		const std::string clip = b->targetPath().substr(0, b->targetPath().rfind('.'));
		if (hit && (hit == b || hit->targetPath().compare(0, clip.size(), clip) == 0))
		{
			starttest::clickAt(fx, x, y);
			return true;
		}
	}
	return false;
}

// the shown rule rows (the movie's RuleComboBox / RuleCheckBox placeholders) that are not the screen's filed rows or reach into the player list
std::string lanRulesProblems(starttest::ShellFx &fx, AptLanLobby &screen)
{
	std::set<const GameWindow *> filed;
	for (int i = 0; i < 16; ++i)
	{
		filed.insert(screen.ruleComboWindow(i));
		filed.insert(screen.ruleCheckWindow(i));
	}
	GameWindow *firstRow = screen.slotGadget(0, "Player");
	if (!firstRow)
	{
		return "no player list";
	}
	int lx = 0, listTop = 0;
	firstRow->winGetScreenPosition(&lx, &listTop);
	std::ostringstream out;
	int shown = 0;
	for (GameWindow *w : fx.wm->gadgetLayer()->gadgets().allWindows())
	{
		const std::string &n = w->aptInstanceName();
		bool visible = true;
		for (GameWindow *p = w; p; p = p->winGetParent())
		{
			visible = visible && !p->winIsHidden();
		}
		if ((n.rfind("RuleComboBox", 0) != 0 && n.rfind("RuleCheckBox", 0) != 0) || !visible)
		{
			continue;
		}
		++shown;
		int x = 0, y = 0, ww = 0, hh = 0;
		w->winGetScreenPosition(&x, &y);
		w->winGetSize(&ww, &hh);
		if (!filed.count(w))
		{
			out << "an unfiled " << n << " is shown at (" << x << "," << y << "); ";
		}
		if (y + hh > listTop)
		{
			out << n << " at (" << x << "," << y << ") is over the player list (its top " << listTop << "); ";
		}
	}
	return shown == 0 ? std::string("no rule row is shown") : out.str();
}
} // namespace

TEST_CASE("rulesov1 retail: the LAN game's RULES tab shows one set of rule rows, above the player list, after the LAN list's own RULES tab")
{
	OPENBFME_REQUIRE_START(s);
	MountedArchive a;
	a.install = "rotwk";
	a.canonicalPath = "test.big";
	a.size = 1;
	a.md5 = "0123456789abcdef0123456789abcdef";
	const ProfileIdentity profile = ProfileIdentity::compute({ a }, RandomAlgorithm::ZH_CarryChain, {});
	std::unique_ptr<LANAPI> hostLan = testLan(profile, u"Host", s->world->playerTemplates().getPlayerTemplateCount(), (int)s->settings.multiplayerColors.size());
	starttest::ShellFx host(*s, 21);
	host.environment.lan = hostLan.get();
	host.environment.services = &host.services;
	host.shell->push("LanLobby.apt");
	REQUIRE(host.shell->errors().empty());
	AptLanLobby *hs = dynamic_cast<AptLanLobby *>(host.shell->top());
	REQUIRE(hs);
	auto run = [&](const std::function<bool()> &done, int limit = 300) {
		for (int i = 0; i < limit; ++i)
		{
			host.tick(1);
			NetSleepMilliseconds(2);
			if (done())
			{
				return true;
			}
		}
		return false;
	};
	REQUIRE(run([&] { return hs->state() == 1; }));
	// the LAN list's own MAP / RULES panel: its RULES tab when the page has one
	const bool listRules = run([&] { return pressReachable(host, *hs, "TabButtons.RulesTab"); }, 120);
	MESSAGE("the LAN list's RULES tab " << (listRules ? "pressed" : "not on the page"));
	host.tick(120);
	CHECK(host.wm->invokeCallback("AptLanLobby::OnCreateGameBttn", ""));
	REQUIRE(run([&] { return hs->state() == 4; }));
	host.tick(60);
	REQUIRE(run([&] { return pressReachable(host, *hs, "TabButtons.RulesTab"); }));
	REQUIRE(run([&] { return hs->rulesPopulated() && hs->slotGadget(0, "Player") != nullptr; }));
	host.tick(120);
	CHECK_MESSAGE(lanRulesProblems(host, *hs).empty(), lanRulesProblems(host, *hs));
	for (const char *tab : { "TabButtons.MapTab", "TabButtons.ChatTab", "TabButtons.RulesTab" })
	{
		REQUIRE_MESSAGE(run([&] { return pressReachable(host, *hs, tab); }), tab);
		host.tick(60);
	}
	REQUIRE(run([&] { return hs->rulesPopulated(); }));
	host.tick(60);
	CHECK_MESSAGE(lanRulesProblems(host, *hs).empty(), lanRulesProblems(host, *hs));
}
