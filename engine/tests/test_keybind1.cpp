// OpenBFME tests of the player's key bindings (lane KEYBIND-1, issue #259; not retail): OpenBFMEKeys.ini parsed over the defaults, its refusals, and the
// LookAt translator's camera keys following it. No game files. GPL-3.0.

#include "doctest.h"

#include "CombatTestUtil.h"
#include "SyntheticHudTestUtil.h"

#include "GameClient/HudInput.h"
#include "GameClient/KeyBindings.h"
#include "GameClient/MessageStream/MetaEvent.h"
#include "GameClient/TacticalCamera.h"

#include <filesystem>
#include <fstream>

namespace
{
constexpr int kDown = KEY_STATE_DOWN, kUp = KEY_STATE_UP;

bool hasMessage(const KeyBindings &k, const std::string &text)
{
	for (const std::string &m : k.messages())
	{
		if (m == text)
		{
			return true;
		}
	}
	return false;
}

// a CommandMap with the records the conflict tests need (MetaMap::getMetaMapRec makes a record as parseMetaMap does)
MetaMap commandMap()
{
	MetaMap map;
	MetaMapRec &planning = map.getMetaMapRec(CMSG_META_TOGGLE_PLANNING_MODE);
	planning.key = KEY_P;
	planning.modState = MOD_NONE;
	MetaMapRec &select = map.getMetaMapRec(CMSG_META_SELECT_ALL);
	select.key = KEY_Q;
	select.modState = MOD_CTRL;
	return map;
}

struct CameraRig
{
	combattest::CombatWorld world;
	synthetichud::PixelView view;
	MetaMap meta;
	CommandList commands;
	CameraSettings settings;
	std::unique_ptr<TacticalCamera> camera;
	std::unique_ptr<HudInput> input;
	unsigned nowMs = 1000;

	CameraRig()
	{
		settings.loaded = true;
		settings.keyboardScrollSpeedFactor = 1.0f;
		settings.horizontalScrollSpeedFactor = 0.4f;
		settings.verticalScrollSpeedFactor = 0.5f;
		settings.keyboardCameraRotateSpeed = 0.1f;
		settings.defaultMinHeight = 120.0f;
		settings.defaultMaxHeight = 300.0f;
		camera = std::make_unique<TacticalCamera>(settings);
		camera->setViewport(1024, 768);
		input = std::make_unique<HudInput>(*world.logic, world.ai.get(), view, commands, MouseSettings{ 15, 5, 150 }, meta);
		input->attachCamera(*camera);
		input->lookAt()->setEdgeScrollEnabled(false);
	}
	void key(int code, bool down, int mods = 0)
	{
		input->key(code, (down ? kDown : kUp) | mods);
		input->update();
	}
	void frame()
	{
		input->update();
		nowMs += 33;
		input->cameraFrame(nowMs);
	}
};
} // namespace

TEST_CASE("keybind1: without a file every action is on the key the code read before (the arrows, numpad 4 / 6 / 8 / 2, Ctrl+Z)")
{
	const KeyBindings k;
	CHECK(k.binding(KeyBindings::CameraScrollUp) == KeyBindings::Binding{ KEY_UP, MOD_NONE });
	CHECK(k.binding(KeyBindings::CameraScrollDown) == KeyBindings::Binding{ KEY_DOWN, MOD_NONE });
	CHECK(k.binding(KeyBindings::CameraScrollLeft) == KeyBindings::Binding{ KEY_LEFT, MOD_NONE });
	CHECK(k.binding(KeyBindings::CameraScrollRight) == KeyBindings::Binding{ KEY_RIGHT, MOD_NONE });
	CHECK(k.binding(KeyBindings::CameraRotateLeft) == KeyBindings::Binding{ KEY_KP4, MOD_NONE });
	CHECK(k.binding(KeyBindings::CameraRotateRight) == KeyBindings::Binding{ KEY_KP6, MOD_NONE });
	CHECK(k.binding(KeyBindings::CameraZoomIn) == KeyBindings::Binding{ KEY_KP8, MOD_NONE });
	CHECK(k.binding(KeyBindings::CameraZoomOut) == KeyBindings::Binding{ KEY_KP2, MOD_NONE });
	CHECK(k.binding(KeyBindings::ToggleFreeCamera) == KeyBindings::Binding{ KEY_Z, MOD_CTRL });
	// the LookAt translator's own retail codes are the defaults (LookAtXlat.h, RW 0x83B32B ..)
	CHECK(k.binding(KeyBindings::CameraRotateLeft).key == LookAtTranslator::DIK_KP4);
	CHECK(k.binding(KeyBindings::CameraZoomOut).key == LookAtTranslator::DIK_KP2);
	CHECK(k.messages().empty());
	for (int a = 0; a < KeyBindings::ActionCount; ++a)
	{
		CHECK(KeyBindings::actionByName(KeyBindings::actionName((KeyBindings::Action)a)) == a);
	}
	CHECK(KeyBindings::actionByName("camerascrollup") == KeyBindings::CameraScrollUp);
	CHECK(KeyBindings::actionByName("CameraScrollForward") == -1);
	CHECK(KeyBindings::bindingText(k.binding(KeyBindings::ToggleFreeCamera)) == "CTRL+KEY_Z");
	CHECK(KeyBindings::bindingText(KeyBindings::Binding{}) == "NONE");
	CHECK(KeyBindings::modifiersOf(KEY_STATE_RCONTROL | KEY_STATE_LSHIFT) == (MOD_CTRL | MOD_SHIFT));
	CHECK(KeyBindings::modifiersOf(KEY_STATE_DOWN | KEY_STATE_AUTOREPEAT) == MOD_NONE);
}

TEST_CASE("keybind1: a file's lines replace the defaults (any case, modifiers in any order, comments, NONE) and each change is logged")
{
	KeyBindings k;
	const MetaMap map = commandMap();
	CHECK(k.parse("; my keys\n"
				  "CameraScrollUp = KEY_W   # forward\n"
				  "\n"
				  "  camerarotateleft=key_kp7\n"
				  "CameraZoomOut = NONE\n"
				  "ToggleFreeCamera = shift+ctrl+KEY_F\n",
		&map));
	CHECK(k.binding(KeyBindings::CameraScrollUp) == KeyBindings::Binding{ KEY_W, MOD_NONE });
	CHECK(k.binding(KeyBindings::CameraRotateLeft) == KeyBindings::Binding{ KEY_KP7, MOD_NONE });
	CHECK(k.binding(KeyBindings::CameraZoomOut) == KeyBindings::Binding{ KEY_NONE, MOD_NONE });
	CHECK(k.binding(KeyBindings::ToggleFreeCamera) == KeyBindings::Binding{ KEY_F, MOD_CTRL | MOD_SHIFT });
	CHECK(k.binding(KeyBindings::CameraScrollDown) == KeyBindings::Binding{ KEY_DOWN, MOD_NONE });
	REQUIRE(k.messages().size() == 4);
	CHECK(k.messages()[0] == "OpenBFMEKeys.ini line 2: CameraScrollUp = KEY_W (default KEY_UP)");
	CHECK(k.messages()[1] == "OpenBFMEKeys.ini line 4: CameraRotateLeft = KEY_KP7 (default KEY_KP4)");
	CHECK(k.messages()[2] == "OpenBFMEKeys.ini line 5: CameraZoomOut = NONE (default KEY_KP2)");
	CHECK(k.messages()[3] == "OpenBFMEKeys.ini line 6: ToggleFreeCamera = CTRL+SHIFT+KEY_F (default CTRL+KEY_Z)");
	CHECK(k.heldActionForKey(KEY_W) == KeyBindings::CameraScrollUp);
	CHECK(k.heldActionForKey(KEY_UP) == -1);
	CHECK(k.heldActionForKey(KEY_NONE) == -1); // the unbound zoom out never matches
	CHECK(k.matches(KeyBindings::ToggleFreeCamera, KEY_F, MOD_CTRL | MOD_SHIFT));
	CHECK_FALSE(k.matches(KeyBindings::ToggleFreeCamera, KEY_F, MOD_CTRL));
	CHECK_FALSE(k.matches(KeyBindings::ToggleFreeCamera, KEY_Z, MOD_CTRL));
}

TEST_CASE("keybind1: every refused line is named, and its action keeps the key it had")
{
	KeyBindings k;
	const MetaMap map = commandMap();
	CHECK_FALSE(k.parse("CameraScrollUp KEY_W\n"                 // 1: no '='
						"CameraTilt = KEY_T\n"                    // 2: unknown action
						"CameraScrollUp = KEY_WW\n"               // 3: unknown key
						"CameraScrollUp = HYPER+KEY_W\n"          // 4: unknown modifier
						"ToggleFreeCamera = CTRL+CTRL+KEY_F\n"    // 5: a modifier twice
						"CameraScrollUp = SHIFT+KEY_W\n"          // 6: a held key takes no modifier
						"CameraScrollUp = KEY_DOWN\n"             // 7: CameraScrollDown's
						"CameraZoomIn = KEY_P\n"                  // 8: the CommandMap's TOGGLE_PLANNING_MODE (P in this map)
						"CameraZoomIn = KEY_Q\n"                  // 9: a held key meets Ctrl+Q (SELECT_ALL) too
						"ToggleFreeCamera = CTRL+KEY_Q\n"         // 10: a press with exactly the record's modifiers
						"CameraScrollLeft = KEY_Z\n"              // 11: a held key on ToggleFreeCamera's key
						"ToggleFreeCamera = SHIFT+KEY_Q\n",       // 12: accepted: no record has Shift+Q
		&map));
	CHECK(hasMessage(k, "OpenBFMEKeys.ini line 1: \"CameraScrollUp KEY_W\" is not \"Action = Key\": the line is ignored"));
	CHECK(hasMessage(k, "OpenBFMEKeys.ini line 2: unknown action \"CameraTilt\": the line is ignored"));
	CHECK(hasMessage(k, "OpenBFMEKeys.ini line 3: CameraScrollUp: unknown key \"KEY_WW\" (a CommandMap key name such as KEY_A, KEY_KP4 or KEY_UP, KEY_PAUSE, or NONE): "
						"the line is ignored"));
	CHECK(hasMessage(k, "OpenBFMEKeys.ini line 4: CameraScrollUp: unknown modifier \"HYPER\" (CTRL, SHIFT or ALT): the line is ignored"));
	CHECK(hasMessage(k, "OpenBFMEKeys.ini line 5: ToggleFreeCamera: the modifier CTRL is named twice: the line is ignored"));
	CHECK(hasMessage(k, "OpenBFMEKeys.ini line 6: CameraScrollUp is a held camera key: it acts whatever modifier is down and takes no modifier: the line is "
						"ignored"));
	CHECK(hasMessage(k, "OpenBFMEKeys.ini line 7: CameraScrollUp = KEY_DOWN: the key is CameraScrollDown's: the line is ignored"));
	CHECK(hasMessage(k, "OpenBFMEKeys.ini line 8: CameraZoomIn = KEY_P: the CommandMap binds the key to TOGGLE_PLANNING_MODE (KEY_P): the line is ignored"));
	CHECK(hasMessage(k, "OpenBFMEKeys.ini line 9: CameraZoomIn = KEY_Q: the CommandMap binds the key to SELECT_ALL (CTRL+KEY_Q): the line is ignored"));
	CHECK(hasMessage(k, "OpenBFMEKeys.ini line 10: ToggleFreeCamera = CTRL+KEY_Q: the CommandMap binds the key to SELECT_ALL (CTRL+KEY_Q): the line is "
						"ignored"));
	CHECK(hasMessage(k, "OpenBFMEKeys.ini line 11: CameraScrollLeft = KEY_Z: the key is ToggleFreeCamera's: the line is ignored"));
	CHECK(hasMessage(k, "OpenBFMEKeys.ini line 12: ToggleFreeCamera = SHIFT+KEY_Q (default CTRL+KEY_Z)"));
	CHECK(k.messages().size() == 12);
	CHECK(k.binding(KeyBindings::CameraScrollUp) == KeyBindings::defaultBinding(KeyBindings::CameraScrollUp));
	CHECK(k.binding(KeyBindings::CameraZoomIn) == KeyBindings::defaultBinding(KeyBindings::CameraZoomIn));
	CHECK(k.binding(KeyBindings::CameraScrollLeft) == KeyBindings::defaultBinding(KeyBindings::CameraScrollLeft));
	CHECK(k.binding(KeyBindings::ToggleFreeCamera) == KeyBindings::Binding{ KEY_Q, MOD_SHIFT });
}

TEST_CASE("keybind1: a default is never refused for the CommandMap, and two press actions may share a key with other modifiers")
{
	KeyBindings k;
	MetaMap map = commandMap();
	MetaMapRec &rec = map.getMetaMapRec(CMSG_META_BEGIN_CAMERA_SCROLL_UP); // a CommandMap that binds the retail camera action to the arrow
	rec.key = KEY_UP;
	CHECK(k.parse("CameraScrollUp = KEY_UP\nToggleFreeCamera = CTRL+KEY_Z\n", &map));
	CHECK(k.messages().empty());
	CHECK(k.binding(KeyBindings::CameraScrollUp) == KeyBindings::Binding{ KEY_UP, MOD_NONE });
	// without a CommandMap only the bindings themselves are compared
	KeyBindings free;
	CHECK(free.parse("CameraZoomIn = KEY_Z\n", nullptr) == false); // ToggleFreeCamera (Ctrl+Z) holds Z: a held key takes it whatever the modifiers
	CHECK(free.parse("ToggleFreeCamera = ALT+KEY_Z\nCameraZoomIn = KEY_Z\n", nullptr) == false);
	CHECK(free.binding(KeyBindings::ToggleFreeCamera) == KeyBindings::Binding{ KEY_Z, MOD_ALT });
	CHECK(free.binding(KeyBindings::CameraZoomIn) == KeyBindings::defaultBinding(KeyBindings::CameraZoomIn));
}

TEST_CASE("keybind1: a missing file is the defaults with no message; a file is read from its path")
{
	const std::filesystem::path dir = std::filesystem::temp_directory_path() / "openbfme-keybind1";
	std::filesystem::create_directories(dir);
	const std::filesystem::path file = dir / KeyBindings::kFileName;
	std::filesystem::remove(file);
	KeyBindings none;
	CHECK(none.load(file.string(), nullptr));
	CHECK(none.messages().empty());
	CHECK(none.binding(KeyBindings::CameraScrollUp) == KeyBindings::defaultBinding(KeyBindings::CameraScrollUp));
	{
		std::ofstream out(file, std::ios::binary);
		out << "CameraScrollRight = KEY_D\r\nCameraScrollLeft = KEY_A\r\n";
	}
	KeyBindings k;
	CHECK(k.load(file.string(), nullptr));
	CHECK(k.binding(KeyBindings::CameraScrollRight) == KeyBindings::Binding{ KEY_D, MOD_NONE });
	CHECK(k.binding(KeyBindings::CameraScrollLeft) == KeyBindings::Binding{ KEY_A, MOD_NONE });
	CHECK(k.messages().size() == 2);
	std::filesystem::remove_all(dir);
}

TEST_CASE("keybind1: the LookAt translator scrolls, rotates and zooms on the bound keys, and the old keys do nothing")
{
	CameraRig r;
	LookAtTranslator &la = *r.input->lookAt();
	// the defaults: the arrow scrolls as before
	r.key(KEY_UP, true);
	CHECK(la.isScrolling());
	CHECK(la.scrollType() == LookAtTranslator::SCROLL_KEY);
	r.key(KEY_UP, false);
	CHECK_FALSE(la.isScrolling());

	KeyBindings keys;
	REQUIRE(keys.parse("CameraScrollUp = KEY_W\nCameraRotateLeft = KEY_Q\nCameraZoomIn = KEY_E\n", nullptr));
	r.input->setKeyBindings(keys);
	CHECK(la.keys().binding(KeyBindings::CameraScrollUp).key == KEY_W);
	r.key(KEY_UP, true);
	CHECK_FALSE(la.isScrolling());
	r.key(KEY_UP, false);
	r.key(KEY_W, true);
	CHECK(la.isScrolling());
	CHECK(la.scrollType() == LookAtTranslator::SCROLL_KEY);
	r.frame();
	CHECK(la.offsetY() == -50.0f); // up: -(KeyboardScrollSpeedFactor 1 * VerticalScrollSpeedFactor 0.5 * 100), the retail tick of the arrow
	CHECK(la.offsetX() == 0.0f);
	r.key(KEY_W, false);
	CHECK_FALSE(la.isScrolling());

	// the rotation: KeyboardCameraRotateSpeed per frame while the bound key is held; the old numpad 4 turns nothing
	const float angle0 = r.camera->getAngle();
	r.key(KEY_KP4, true);
	r.frame();
	CHECK(r.camera->getAngle() == angle0);
	r.key(KEY_KP4, false);
	r.key(KEY_Q, true);
	r.frame();
	CHECK(r.camera->getAngle() == angle0 - 0.1f); // left: minus KeyboardCameraRotateSpeed 0.1 (the rotation scale 1)
	r.key(KEY_Q, false);
	const float angle1 = r.camera->getAngle();
	r.frame();
	CHECK(r.camera->getAngle() == angle1); // released: no more turn

	// the zoom: one zoomIn a frame while held (RW 0x65E803: the height above the ground times 0.96, less 1)
	const float height0 = r.camera->getHeightAboveGround();
	r.key(KEY_KP8, true);
	r.frame();
	CHECK(r.camera->getHeightAboveGround() == height0);
	r.key(KEY_KP8, false);
	r.key(KEY_E, true);
	r.frame();
	TacticalCamera once(r.settings); // the same camera with one zoomIn
	once.setViewport(1024, 768);
	once.zoomIn();
	CHECK(r.camera->getHeightAboveGround() == once.getHeightAboveGround());
	CHECK(r.camera->getHeightAboveGround() != height0);
	r.key(KEY_E, false);
}

TEST_CASE("keybind1: a held key the keyboard no longer has down is dropped on the bound key (RW 0x83BAF8's rule), and rebinding ends a held scroll")
{
	CameraRig r;
	LookAtTranslator &la = *r.input->lookAt();
	KeyBindings keys;
	REQUIRE(keys.parse("CameraScrollLeft = KEY_A\n", nullptr));
	r.input->setKeyBindings(keys);
	r.key(KEY_A, true);
	REQUIRE(la.isScrolling());
	r.input->resetKeys(); // the window lost the focus: no release reaches the stream
	r.frame();
	CHECK_FALSE(la.isScrolling());

	r.key(KEY_A, true);
	REQUIRE(la.isScrolling());
	r.input->setKeyBindings(KeyBindings{}); // back to the defaults while A is held
	CHECK_FALSE(la.isScrolling());
	CHECK_FALSE(r.input->ui().isScrolling());
	r.key(KEY_A, false);
	r.key(KEY_LEFT, true);
	CHECK(la.isScrolling());
}
