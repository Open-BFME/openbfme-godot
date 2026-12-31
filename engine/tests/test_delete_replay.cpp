// OpenBFME unit tests. GPL-3.0.
// The replay page's Delete (RW 0x81680D, RW 0x81707F with the type 4, S-1126): it asks first, then the chosen file goes to the host, which deletes it and
// gives the list again. SKIPs without the installs.

#include "doctest.h"

#include "StartShellFx.h"

#include "GameClient/GUI/AptScreens/AptSaveLoad.h"
#include "GameClient/GUI/SaveLoadInfo.h"

#include <string>
#include <vector>

using namespace starttest;

TEST_CASE("delete replay retail: Delete asks, the confirmed file goes to the host and the page lists the others; no selection does nothing")
{
	OPENBFME_REQUIRE_START(s);
	ShellFx fx(*s, 7);
	SaveLoadInfo info;
	info.mode = 2;
	info.flags = 4;
	info.lastReplayNameUtf8 = "Last Replay";
	info.replays.push_back({ "/r/Last Replay.replay", "Last Replay", "map mp evendim", "10/06/2026", "12:00", true });
	info.replays.push_back({ "/r/duel.replay", "duel", "map mp fall back 4p", "10/05/2026", "09:30", true });
	info.replays.push_back({ "/r/old.replay", "old", "map mp harlindon", "09/01/2026", "18:45", false });
	fx.environment.saveLoad = &info;
	fx.environment.services = &fx.services;
	fx.shell->push("SaveLoad.apt");
	AptSaveLoad *screen = dynamic_cast<AptSaveLoad *>(fx.shell->top());
	REQUIRE(screen);
	for (int i = 0; i < 120 && screen->rows().empty(); ++i)
	{
		fx.tick(1);
	}
	fx.tick(10);
	const std::vector<std::string> all = screen->rows();
	REQUIRE(all.size() == 3);
	const auto command = [&](const char *name) {
		fx.wm->fscommand(std::string("AptSaveLoad::") + name, "");
		fx.tick(3);
	};
	command("Delete"); // nothing selected
	CHECK(screen->confirmations().empty());
	CHECK(screen->state() == 0);

	GadgetListBoxSetSelected(screen->gameList(), 0);
	fx.tick(3);
	command("Delete");
	CHECK(screen->confirmations() == std::vector<std::string>{ "Delete" });
	CHECK(screen->state() == 20);
	command("ConfirmationCancel");
	CHECK(screen->state() == 0);
	CHECK(fx.services.countRequests(ShellAction::DeleteReplayFile) == 0);

	command("Delete");
	command("ConfirmationOk");
	REQUIRE(fx.services.countRequests(ShellAction::DeleteReplayFile) == 1);
	CHECK(fx.services.requests.back().argument == "/r/duel.replay");
	CHECK(fx.services.countRequests(ShellAction::DeleteGameFile) == 0);
	info.replays.erase(info.replays.begin() + 1); // the host's answer
	++info.generation;
	fx.tick(3);
	CHECK(screen->rows() == std::vector<std::string>{ all[0], all[2] });
	command("Delete"); // the list is new: nothing is selected
	CHECK(screen->state() == 0);
	CHECK(fx.services.countRequests(ShellAction::DeleteReplayFile) == 1);

	// the last game's replay, in its own list (RW 0x8162E5: the AutoSaveList when the GameList has no selection)
	GadgetListBoxSetSelected(screen->autoSaveList(), 0);
	fx.tick(3);
	command("Delete");
	command("ConfirmationOk");
	REQUIRE(fx.services.countRequests(ShellAction::DeleteReplayFile) == 2);
	CHECK(fx.services.requests.back().argument == "/r/Last Replay.replay");
}
