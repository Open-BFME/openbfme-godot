// OpenBFME. GPL-3.0.
//
// Lane KEYBIND-5 (issue #259; client only, both editions, Original + Enhanced):
// Unit tests for KeyBindings::setBinding, setBindingText, serialize, and save/load round-trip.

#include "doctest.h"

#include "GameClient/KeyBindings.h"
#include "GameClient/MessageStream/MetaEvent.h"

#include <filesystem>
#include <string>

TEST_CASE("keybind5: setBindingText validates, applies, refuses conflicts, and clears to NONE")
{
	MetaMap map;
	MetaMapRec &select = map.getMetaMapRec(CMSG_META_SELECT_ALL);
	select.key = KEY_Q;
	select.modState = MOD_NONE;

	KeyBindings kb;
	std::string err;

	// Valid rebind of a held camera action
	CHECK(kb.setBindingText(KeyBindings::CameraScrollUp, "KEY_W", &map, &err));
	CHECK(KeyBindings::bindingText(kb.binding(KeyBindings::CameraScrollUp)) == "KEY_W");

	// Refused: held camera action with a modifier
	CHECK_FALSE(kb.setBindingText(KeyBindings::CameraScrollDown, "CTRL+KEY_S", &map, &err));
	CHECK(err == "CameraScrollDown is a held camera key: it acts whatever modifier is down and takes no modifier");
	CHECK(KeyBindings::bindingText(kb.binding(KeyBindings::CameraScrollDown)) == "KEY_DOWN");

	// Refused: conflict with another OpenBFME action
	CHECK_FALSE(kb.setBindingText(KeyBindings::CameraScrollDown, "KEY_W", &map, &err));
	CHECK(err == "CameraScrollDown = KEY_W: the key is CameraScrollUp's");
	CHECK(KeyBindings::bindingText(kb.binding(KeyBindings::CameraScrollDown)) == "KEY_DOWN");

	// Refused: conflict with CommandMap.ini
	CHECK_FALSE(kb.setBindingText(KeyBindings::CameraScrollDown, "KEY_Q", &map, &err));
	CHECK(err == "CameraScrollDown = KEY_Q: the CommandMap binds the key to SELECT_ALL (KEY_Q)");
	CHECK(KeyBindings::bindingText(kb.binding(KeyBindings::CameraScrollDown)) == "KEY_DOWN");

	// Valid clear to NONE
	CHECK(kb.setBindingText(KeyBindings::CameraZoomOut, "NONE", &map, &err));
	CHECK(KeyBindings::bindingText(kb.binding(KeyBindings::CameraZoomOut)) == "NONE");

	// Valid rebind of ToggleFreeCamera with modifiers
	CHECK(kb.setBindingText(KeyBindings::ToggleFreeCamera, "CTRL+SHIFT+KEY_F", &map, &err));
	CHECK(KeyBindings::bindingText(kb.binding(KeyBindings::ToggleFreeCamera)) == "CTRL+SHIFT+KEY_F");
}

TEST_CASE("keybind5: serialize and save/load round-trip non-default bindings")
{
	KeyBindings kb;
	std::string err;
	REQUIRE(kb.setBindingText(KeyBindings::CameraScrollUp, "KEY_W", nullptr, &err));
	REQUIRE(kb.setBindingText(KeyBindings::CameraZoomOut, "NONE", nullptr, &err));
	REQUIRE(kb.setBindingText(KeyBindings::ToggleFreeCamera, "CTRL+SHIFT+KEY_F", nullptr, &err));

	const std::string text = kb.serialize();
	CHECK(text ==
		"; OpenBFMEKeys.ini: one \"Action = Key\" line per binding\n"
		"CameraScrollUp = KEY_W\n"
		"CameraZoomOut = NONE\n"
		"ToggleFreeCamera = CTRL+SHIFT+KEY_F\n");

	const auto tmpPath = std::filesystem::temp_directory_path() / "openbfme_test_keybind5" / "OpenBFMEKeys.ini";
	std::error_code ec;
	std::filesystem::remove_all(tmpPath.parent_path(), ec);

	REQUIRE(kb.save(tmpPath.string(), &err));

	KeyBindings reloaded;
	CHECK(reloaded.load(tmpPath.string(), nullptr));
	CHECK(reloaded.refusedCount() == 0);
	CHECK(KeyBindings::bindingText(reloaded.binding(KeyBindings::CameraScrollUp)) == "KEY_W");
	CHECK(KeyBindings::bindingText(reloaded.binding(KeyBindings::CameraZoomOut)) == "NONE");
	CHECK(KeyBindings::bindingText(reloaded.binding(KeyBindings::ToggleFreeCamera)) == "CTRL+SHIFT+KEY_F");
	CHECK(KeyBindings::bindingText(reloaded.binding(KeyBindings::CameraScrollDown)) == "KEY_DOWN");

	std::filesystem::remove_all(tmpPath.parent_path(), ec);
}
