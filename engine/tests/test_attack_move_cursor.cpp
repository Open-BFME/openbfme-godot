// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "SyntheticHudTestUtil.h"

TEST_CASE("attack move: the hotkey shows the command cursor without a second mouse event")
{
	synthetichud::Rig r;
	r.bind(CMSG_META_TOGGLE_ATTACKMOVE, KEY_A, MOD_NONE);
	auto *fighter = r.place("TestFighter", 100, 100);
	r.click(100, 100);
	r.selected({ fighter->getID() });
	r.drain();
	r.move(300, 300);
	REQUIRE(r.input->ui().cursor() == "Move");
	CommandButton order;
	order.m_command = GUI_COMMAND_ATTACK_MOVE;
	order.m_options = COMMAND_OPTION_NEED_TARGET_POS;
	order.m_cursorName = "AttackMove";
	r.input->hotKeyTranslator().setEntries({ { U'A', 13, false, HotKeyTranslator::Availability::Enabled, [&]() {
		r.input->ui().setGUICommand(&order);
		return true;
	}, true } });
	r.input->key(KEY_A, KEY_STATE_DOWN, U'a');
	r.input->update();
	REQUIRE(r.input->ui().getGUICommand() == &order);
	CHECK(r.input->ui().cursor() == "AttackMove");
	r.move(320, 300);
	CHECK(r.input->ui().cursor() == "AttackMove");
	r.click(320, 300, HudInput::Button::Right);
	r.locationCommand(MSG_DO_ATTACKMOVETO, 320, 300);
	r.input->key(KEY_A, KEY_STATE_UP);
	r.input->update();
	CHECK(r.input->ui().getGUICommand() == nullptr);
	CHECK(r.input->ui().cursor() == "Arrow");
}
