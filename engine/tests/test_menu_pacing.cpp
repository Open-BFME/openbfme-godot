// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "AptPlayerTestUtil.h"
#include "GameClient/GUI/ShellServices.h"
#include "GameClient/GUI/WindowManager.h"

TEST_CASE("Menu pacing keeps retail timing and bounds Enhanced movie catch-up")
{
	apttest::MemorySource source;
	apttest::TestMovie level;
	level.addCharacter(0);
	level.setRootFrames({ {} });
	source.add("AptLevel0", level);
	RecordingShellServices services;
	WindowManager windows(source, services);
	windows.init();
	windows.update(33);
	REQUIRE(windows.apt().msPerFrame() == 33);
	windows.update(99);
	CHECK(windows.lastAptSteps() == 1);
	windows.update(6);
	CHECK(windows.lastAptSteps() == 1);
	windows.update(99, true);
	CHECK(windows.lastAptSteps() == 3);
	windows.update(1000, true);
	CHECK(windows.lastAptSteps() == 4);
	windows.update(16, true);
	CHECK(windows.lastAptSteps() == 0);
	windows.update(17, true);
	CHECK(windows.lastAptSteps() == 1);
}
