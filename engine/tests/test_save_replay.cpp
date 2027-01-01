// OpenBFME unit tests. GPL-3.0.
// The score screen's Save Replay (S-1063, S-1125) through the real shell and the retail TimeLine.apt / SaveLoad.apt: the button (RW 0x924C83) asks the host for
// SaveLoad.apt's replay page with mode 3; the page (RW 0x818D41) starts with the new file's row, selected; the entry takes GUI:DefaultReplayFileName with the
// first free number (RW 0x77F9E3) or the chosen file's name (RW 0x816FA3); Save asks before it writes over a file (RW 0x817B5F) and hands the name to the host;
// the answer shows the replay's own texts (RW 0x817E36). The file copy is godot/tests/save_replay_test.gd's. SKIP loudly without the retail installs.

#include "doctest.h"

#include "StartShellFx.h"

#include "GameClient/GUI/AptScreens/AptSaveLoad.h"
#include "GameClient/GUI/Gadget.h"
#include "GameClient/GUI/GameWindow.h"
#include "GameClient/GUI/SaveLoadInfo.h"
#include "GameClient/GUI/ShellEnvironment.h"

#include <string>
#include <vector>

namespace
{
struct SavePage
{
	starttest::ShellFx fx;
	SaveLoadInfo info;
	AptSaveLoad *page = nullptr;

	explicit SavePage(starttest::Shared &s) : fx(s, 7)
	{
		fx.text.set("GUI:NewSaveReplayFile", "**NEW REPLAY FILE**");
		fx.text.set("GUI:DefaultReplayFileName", "Replay %d");
		fx.text.set("APT:SaveGameProgress", "Save Progress");
		fx.text.set("APT:ReplaySaveCompleteMessageBox", "Replay saved successfully");
		fx.text.set("APT:ReplaySaveErrorMessageBox", "Error with saving replay");
		fx.environment.services = &fx.services;
		info.mode = 3;
		info.flags = 4;
		info.lastReplayNameUtf8 = "Last Replay";
		info.replays.push_back({ "/r/Last Replay.replay", "Last Replay", "map mp evendim", "10/06/2026", "12:00", true });
		info.replays.push_back({ "/r/replay 1.replay", "replay 1", "map mp fall back 4p", "10/05/2026", "09:30", true });
		info.replays.push_back({ "/r/duel.replay", "duel", "map mp harlindon", "09/01/2026", "18:45", false });
		fx.environment.saveLoad = &info;
		fx.shell->push("SaveLoad.apt");
		REQUIRE(fx.shell->errors().empty());
		page = dynamic_cast<AptSaveLoad *>(fx.shell->top());
		REQUIRE(page);
		fx.tick(130);
		REQUIRE(page->gameList());
		CHECK(page->autoSaveList() == nullptr); // the movie's _saveGame frame has one list
		REQUIRE(page->fileNameEntry());
	}
	std::u16string entry() { return GadgetTextEntryGetText(page->fileNameEntry()); }
	int selected(GameWindow *list)
	{
		int row = -2;
		GadgetListBoxGetSelected(list, &row);
		return row;
	}
	void save()
	{
		fx.wm->fscommand("AptSaveLoad::Save", "");
		fx.tick(3);
	}
	int asked() { return (int)fx.services.countRequests(ShellAction::SaveReplayFile); }
};
} // namespace

TEST_CASE("save replay retail: the score screen's button asks the host for the save page (RW 0x924C83)")
{
	OPENBFME_REQUIRE_START(s);
	starttest::ShellFx fx(*s, 7);
	fx.environment.services = &fx.services;
	fx.shell->push("TimeLine.apt");
	REQUIRE(fx.shell->errors().empty());
	fx.tick(3);
	REQUIRE(fx.wm->invokeCallback("AptTimeLine::OnButtonSaveReplay", ""));
	CHECK(fx.services.countRequests(ShellAction::ScoreScreenSaveReplay) == 1);
	for (const WindowManagerNote &n : fx.wm->notes())
	{
		CHECK_MESSAGE(n.detail.find("OnButtonSaveReplay") == std::string::npos, n.kind << ": " << n.detail);
	}
}

TEST_CASE("save replay retail: the page lists the new file's row first, selected, and proposes the first free number (RW 0x818E91, 0x77F9E3)")
{
	OPENBFME_REQUIRE_START(s);
	SavePage p(*s);
	std::string value;
	CHECK(p.fx.wm->getExtern("SaveLoadMode", value) == AptExternResult::Value);
	CHECK(value == "Save");
	const std::vector<std::string> expected = { "GameList|**NEW REPLAY FILE**||||FFC8C8C8",
		"GameList|map mp fall back 4p|replay 1|09:30|10/05/2026|FFFFFFFF", "GameList|map mp harlindon|duel|18:45|09/01/2026|FF808080" };
	CHECK(p.page->rows() == expected);
	CHECK(p.selected(p.page->gameList()) == 0);
	CHECK(p.entry() == u"Replay 2"); // "replay 1" is there: the folder's names do not differ by case
	// a chosen file gives its name, the new file's row the free one again
	starttest::wheelAndClickRow(p.fx, p.page->gameList(), 2);
	CHECK(p.entry() == u"duel");
	starttest::wheelAndClickRow(p.fx, p.page->gameList(), 0);
	CHECK(p.entry() == u"Replay 2");
}

TEST_CASE("save replay retail: Save hands the typed name to the host, asks before it writes over a file and shows the replay's texts")
{
	OPENBFME_REQUIRE_START(s);
	SavePage p(*s);
	SUBCASE("a new name: saved at once; the box's Ok closes the page")
	{
		GadgetTextEntrySetText(p.page->fileNameEntry(), u"  good game ");
		p.save();
		CHECK(p.page->confirmations().empty());
		REQUIRE(p.asked() == 1);
		CHECK(p.fx.services.requests.back().argument == "good game");
		CHECK(p.fx.services.countRequests(ShellAction::SaveGameFile) == 0);
		p.page->saveFinished(true, "");
		p.fx.tick(10);
		CHECK(p.page->boxTitle() == u"Save Progress");
		CHECK(p.page->boxText() == u"Replay saved successfully");
		p.fx.wm->fscommand("_level11.MessageBox_OnButtonOk", "");
		p.fx.tick(3);
		CHECK((!p.fx.shell->top() || p.fx.shell->top()->filename() != "SaveLoad.apt"));
	}
	SUBCASE("an existing name in another case: the movie's question, then its Ok saves")
	{
		GadgetTextEntrySetText(p.page->fileNameEntry(), u"DUEL");
		p.save();
		CHECK(p.page->confirmations() == std::vector<std::string>{ "Save" });
		CHECK(p.asked() == 0);
		p.fx.wm->fscommand("AptSaveLoad::ConfirmationOk", "");
		p.fx.tick(3);
		REQUIRE(p.asked() == 1);
		CHECK(p.fx.services.requests.back().argument == "DUEL");
	}
	SUBCASE("a name no file can have: refused, nothing asked")
	{
		GadgetTextEntrySetText(p.page->fileNameEntry(), u"a/b");
		p.save();
		CHECK(p.asked() == 0);
		CHECK(p.page->boxText() == u"A replay's name cannot contain \\ / : * ? \" < > |");
	}
	SUBCASE("the host's failure: the error text, the page stays")
	{
		p.save();
		REQUIRE(p.asked() == 1);
		CHECK(p.fx.services.requests.back().argument == "Replay 2");
		p.page->saveFinished(false, "disk full");
		p.fx.tick(10);
		CHECK(p.page->boxText() == u"Error with saving replay");
		p.fx.wm->fscommand("_level11.MessageBox_OnButtonOk", "");
		p.fx.tick(3);
		REQUIRE(p.fx.shell->top());
		CHECK(p.fx.shell->top()->filename() == "SaveLoad.apt");
		CHECK(p.page->state() == 0);
	}
}
