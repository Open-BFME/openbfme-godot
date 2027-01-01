// OpenBFME tests of command button hotkey conflict detection for user key bindings (lane KEYBIND-4, issue #259; not retail).
// Verifies KeyBindings::hotKeyConflicts and KeyBindings::hotKeyConflictMessage against HotKeyTranslator entries (no game files).

#include "doctest.h"

#include "GameClient/KeyBindings.h"
#include "GameClient/MessageStream/HotKey.h"
#include "GameClient/MessageStream/MetaEvent.h"

namespace
{
HotKeyTranslator::Entry makeEntry(char32_t key, int slot, bool inPalantir, HotKeyTranslator::Availability avail)
{
	HotKeyTranslator::Entry e;
	e.key = key;
	e.slot = slot;
	e.inPalantir = inPalantir;
	e.availability = avail;
	return e;
}
} // namespace

TEST_CASE("KEYBIND-4: default bindings and non-overlapping modifiers report no hotkey conflicts")
{
	const std::vector<HotKeyTranslator::Entry> entries = {
		makeEntry(U'F', 0, false, HotKeyTranslator::Availability::Enabled),
		makeEntry(U'Z', 1, false, HotKeyTranslator::Availability::Enabled),
		makeEntry(U'H', 2, false, HotKeyTranslator::Availability::Hidden),
	};

	// Defaults never report conflicts even when a command button uses 'Z' (ToggleFreeCamera default is CTRL+KEY_Z).
	KeyBindings defaults;
	CHECK(defaults.hotKeyConflicts(entries).empty());

	// Ctrl and Alt press bindings do not overlap HotKeyTranslator (which refuses Ctrl/Alt, RW 0x75B0E1).
	// Hidden entries and unbound (NONE) actions also report no conflict.
	KeyBindings k;
	REQUIRE(k.parse(
		"ToggleFreeCamera = CTRL+KEY_F\n"
		"ObserveNextPlayer = ALT+KEY_F\n"
		"ObservePreviousPlayer = KEY_H\n"
		"CameraZoomOut = NONE\n",
		nullptr));
	CHECK(k.hotKeyConflicts(entries).empty());
}

TEST_CASE("KEYBIND-4: held camera keys and plain/Shift press keys conflict with active command button hotkeys")
{
	std::vector<HotKeyTranslator::Entry> entries = {
		makeEntry(U'F', 2, false, HotKeyTranslator::Availability::Enabled),
		makeEntry(U'g', 4, true, HotKeyTranslator::Availability::Disabled),
		makeEntry(U'B', -1, false, HotKeyTranslator::Availability::Enabled),
	};

	KeyBindings k;
	REQUIRE(k.parse(
		"CameraScrollUp = KEY_F\n"
		"ObserveNextPlayer = KEY_G\n"
		"ObservePreviousPlayer = SHIFT+KEY_B\n",
		nullptr));

	const std::vector<KeyBindings::HotKeyConflict> conflicts = k.hotKeyConflicts(entries);
	REQUIRE(conflicts.size() == 3);

	CHECK(conflicts[0].action == KeyBindings::CameraScrollUp);
	CHECK(conflicts[0].hotkey == U'F');
	CHECK(conflicts[0].slot == 2);
	CHECK_FALSE(conflicts[0].inPalantir);
	CHECK(KeyBindings::hotKeyConflictMessage(conflicts[0], k.binding(KeyBindings::CameraScrollUp)) ==
		"CameraScrollUp = KEY_F: conflicts with active command button hotkey 'F' (slot 2)");

	CHECK(conflicts[1].action == KeyBindings::ObserveNextPlayer);
	CHECK(conflicts[1].hotkey == U'g');
	CHECK(conflicts[1].slot == 4);
	CHECK(conflicts[1].inPalantir);
	CHECK(KeyBindings::hotKeyConflictMessage(conflicts[1], k.binding(KeyBindings::ObserveNextPlayer)) ==
		"ObserveNextPlayer = KEY_G: conflicts with active command button hotkey 'g' (palantir slot 4)");

	CHECK(conflicts[2].action == KeyBindings::ObservePreviousPlayer);
	CHECK(conflicts[2].hotkey == U'B');
	CHECK(conflicts[2].slot == -1);
	CHECK_FALSE(conflicts[2].inPalantir);
	CHECK(KeyBindings::hotKeyConflictMessage(conflicts[2], k.binding(KeyBindings::ObservePreviousPlayer)) ==
		"ObservePreviousPlayer = SHIFT+KEY_B: conflicts with active command button hotkey 'B'");

	// When the selection changes and clears the hotkeys, the conflicts clear too.
	entries.clear();
	CHECK(k.hotKeyConflicts(entries).empty());
}

TEST_CASE("KEYBIND-4: layout character mapping handles non-US layouts (e.g. AZERTY) with US fallback")
{
	const std::vector<HotKeyTranslator::Entry> entries = {
		makeEntry(U'A', 1, false, HotKeyTranslator::Availability::Enabled),
		makeEntry(U'F', 2, false, HotKeyTranslator::Availability::Enabled),
	};

	// On AZERTY, physical KEY_Q produces 'a' and physical KEY_A produces 'q'; KEY_F still falls back to 'f'.
	auto azertyCharOf = [](int scanCode) -> char32_t {
		if (scanCode == KEY_Q) return U'a';
		if (scanCode == KEY_A) return U'q';
		return 0;
	};

	KeyBindings k;
	REQUIRE(k.parse(
		"CameraScrollUp = KEY_Q\n"
		"CameraScrollDown = KEY_A\n"
		"ObserveNextPlayer = KEY_F\n",
		nullptr));

	const std::vector<KeyBindings::HotKeyConflict> conflicts = k.hotKeyConflicts(entries, azertyCharOf);
	REQUIRE(conflicts.size() == 2);
	CHECK(conflicts[0].action == KeyBindings::CameraScrollUp);
	CHECK(conflicts[0].hotkey == U'A');
	CHECK(conflicts[0].slot == 1);
	CHECK(conflicts[1].action == KeyBindings::ObserveNextPlayer);
	CHECK(conflicts[1].hotkey == U'F');
	CHECK(conflicts[1].slot == 2);
}

TEST_CASE("KEYBIND-4: resolution mirrors HotKeyTranslator::find (lower before upper, first registration shadows)")
{
	// 1) Lower-case 'f' (slot 5) wins over earlier upper-case 'F' (slot 1).
	// 2) Hidden 'g' (slot 2) shadows later Enabled 'g' (slot 3), so no conflict for 'g'.
	// 3) Disabled 'b' (slot 4) yields to Enabled 'B' (slot 6).
	const std::vector<HotKeyTranslator::Entry> entries = {
		makeEntry(U'F', 1, false, HotKeyTranslator::Availability::Enabled),
		makeEntry(U'f', 5, false, HotKeyTranslator::Availability::Enabled),
		makeEntry(U'g', 2, false, HotKeyTranslator::Availability::Hidden),
		makeEntry(U'g', 3, false, HotKeyTranslator::Availability::Enabled),
		makeEntry(U'b', 4, false, HotKeyTranslator::Availability::Disabled),
		makeEntry(U'B', 6, false, HotKeyTranslator::Availability::Enabled),
	};

	KeyBindings k;
	REQUIRE(k.parse(
		"CameraScrollUp = KEY_F\n"
		"CameraScrollDown = KEY_G\n"
		"ObserveNextPlayer = KEY_B\n",
		nullptr));

	const std::vector<KeyBindings::HotKeyConflict> conflicts = k.hotKeyConflicts(entries);
	REQUIRE(conflicts.size() == 2);

	CHECK(conflicts[0].action == KeyBindings::CameraScrollUp);
	CHECK(conflicts[0].hotkey == U'f');
	CHECK(conflicts[0].slot == 5);

	CHECK(conflicts[1].action == KeyBindings::ObserveNextPlayer);
	CHECK(conflicts[1].hotkey == U'B');
	CHECK(conflicts[1].slot == 6);
}
