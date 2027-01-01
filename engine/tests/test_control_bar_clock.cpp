// OpenBFME unit tests: the button clock's step in the control bar's change keys (ControlBarButton::timerPercent). GPL-3.0.

#include "doctest.h"

#include "GameClient/ControlBar.h"

TEST_CASE("control bar clock: whole percents from 0 to 100, and -1 for no clock and for the values below zero a passed ready frame gives")
{
	ControlBarButton b;
	CHECK(b.timerPercent() == -1);
	b.timer = 0.0f;
	CHECK(b.timerPercent() == 0);
	b.timer = 0.5f;
	CHECK(b.timerPercent() == 50);
	b.timer = 1.0f;
	CHECK(b.timerPercent() == 100);
	// RW 0x991434 .. 0x991469: 1 - (unsigned)(ready - now) / ReloadTime, one frame past a ready frame with a reload of one frame
	b.timer = 1.0f - 4294967295.0f;
	CHECK(b.timerPercent() == -1);
}
