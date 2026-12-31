// OpenBFME. GPL-3.0.
// Use pointer events through the quit menu. Choosing by key bypasses the button hit test.
#include "doctest.h"
#include "StartShellFx.h"

#include "GameClient/GUI/AptScreens/AptQuitMenu.h"
#include "GameClient/GUI/ShellEnvironment.h"

TEST_CASE("cheat panel: dropdown owns clicks over action rows and outside clicks only dismiss it")
{
	OPENBFME_REQUIRE_START(s);
	starttest::ShellFx fx(*s, 7);
	QuitMenuContext context;
	context.inGame = true;
	context.gameMode = 2;
	context.gameKind = 3;
	fx.environment.quitMenu = &context;
	REQUIRE(fx.wm->loadBackground());
	fx.tick(3);
	AptQuitMenu menu(*fx.wm, *fx.shell, fx.environment);
	fx.tick(10);
	fx.shell->setOverlay(&menu);
	menu.setCheatButton(u"CHEAT MODE");

	OpenBFMEPageSpec spec;
	spec.tabs = { u"Units", u"Game" };
	OpenBFMEPageRow unit;
	unit.kind = OpenBFMEPageRow::Kind::Choice;
	unit.key = "unit";
	unit.help = u"Choose a unit";
	unit.items = { { u"First" }, { u"Second" }, { u"Third" }, { u"Fourth" } };
	auto count = unit;
	count.key = "count";
	OpenBFMEPageRow spawn;
	spawn.kind = OpenBFMEPageRow::Kind::Button;
	spawn.key = "spawn";
	spawn.valueText = u"SPAWN";
	spawn.help = u"Spawn now";
	auto back = spawn;
	back.key = "back";
	back.valueText = u"BACK TO MENU";
	spec.rows = { unit, count, spawn, OpenBFMEPageRow{}, back };
	std::string error;
	REQUIRE_MESSAGE(menu.openCheatPage(spec, &error), error);
	fx.tick(3);
	auto *page = menu.cheatPage();
	auto *combo = page->gadget("unit");
	REQUIRE(combo);
	auto open = [&]() {
		starttest::clickWindowCentre(fx, GadgetComboBoxGetDropDownButton(combo));
		REQUIRE(fx.layer->openDropDown() == combo);
	};
	std::array<int, 4> rect;
	REQUIRE(page->rect("spawn", rect));
	const int x = (rect[0] + rect[2]) / 2;
	const int y = (rect[1] + rect[3]) / 2;
	open();
	// Verify that the third entry is visibly over Spawn before clicking there.
	int row = -1, column = -1;
	GadgetListBoxGetEntryBasedOnXY(GadgetComboBoxGetListBox(combo), x, y, row, column);
	REQUIRE(row == 2);
	fx.wm->postMouseMove((float)x, (float)y);
	CHECK(page->helpText() == u"Choose a unit");
	starttest::clickAt(fx, (float)x, (float)y);
	auto events = menu.takeCheatEvents();
	REQUIRE(events.size() == 1);
	CHECK(events[0].kind == OpenBFMEPageEvent::Kind::Value);
	CHECK(events[0].key == "unit");
	CHECK(events[0].value == 2);
	REQUIRE(fx.layer->openDropDown() == nullptr);

	open();
	REQUIRE(page->rect("back", rect));
	starttest::clickAt(fx, (float)x, (float)(rect[3] - 2));
	CHECK(menu.takeCheatEvents().empty());
	REQUIRE(fx.layer->openDropDown() == nullptr);
	starttest::clickAt(fx, (float)x, (float)y);
	events = menu.takeCheatEvents();
	REQUIRE(events.size() == 1);
	CHECK(events[0].kind == OpenBFMEPageEvent::Kind::Press);
	CHECK(events[0].key == "spawn");
	CHECK(fx.wm->postMouseMove(30, 40) == false);
	CHECK(fx.wm->postMouseButton(true));
	CHECK(fx.wm->postMouseButton(false));
	CHECK(menu.takeCheatEvents().empty());
}
