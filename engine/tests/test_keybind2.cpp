// OpenBFME tests of the watch and pause keys in the player's key bindings (lane KEYBIND-2, issue #259; not retail): ObserveNextPlayer,
// ObservePreviousPlayer and PauseNetworkGame in OpenBFMEKeys.ini, the presses that also fire with more modifiers down. No game files. GPL-3.0.

#include "doctest.h"

#include "GameClient/KeyBindings.h"
#include "GameClient/MessageStream/MetaEvent.h"

#include <string>

namespace
{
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
} // namespace

TEST_CASE("keybind2: without a file Tab is the next player, Shift+Tab the previous one and Pause the pause, with any other modifier down as before")
{
	const KeyBindings k;
	CHECK(k.binding(KeyBindings::ObserveNextPlayer) == KeyBindings::Binding{ KEY_TAB, MOD_NONE });
	CHECK(k.binding(KeyBindings::ObservePreviousPlayer) == KeyBindings::Binding{ KEY_TAB, MOD_SHIFT });
	CHECK(k.binding(KeyBindings::PauseNetworkGame) == KeyBindings::Binding{ KeyBindings::kKeyPause, MOD_NONE });
	CHECK(KeyBindings::kKeyPause == 0xC5);
	CHECK(KeyBindings::takesMoreModifiers(KeyBindings::ObserveNextPlayer));
	CHECK(KeyBindings::takesMoreModifiers(KeyBindings::PauseNetworkGame));
	CHECK_FALSE(KeyBindings::takesMoreModifiers(KeyBindings::ToggleFreeCamera));
	CHECK_FALSE(KeyBindings::takesMoreModifiers(KeyBindings::CameraScrollUp));
	CHECK_FALSE(KeyBindings::isHeld(KeyBindings::ObservePreviousPlayer));
	// game.gd read Tab whatever was down, Shift choosing the previous player
	CHECK(k.fires(KeyBindings::ObserveNextPlayer, KEY_TAB, MOD_NONE));
	CHECK(k.fires(KeyBindings::ObserveNextPlayer, KEY_TAB, MOD_CTRL));
	CHECK_FALSE(k.fires(KeyBindings::ObserveNextPlayer, KEY_TAB, MOD_SHIFT));
	CHECK_FALSE(k.fires(KeyBindings::ObserveNextPlayer, KEY_TAB, MOD_SHIFT | MOD_CTRL));
	CHECK(k.fires(KeyBindings::ObservePreviousPlayer, KEY_TAB, MOD_SHIFT));
	CHECK(k.fires(KeyBindings::ObservePreviousPlayer, KEY_TAB, MOD_SHIFT | MOD_CTRL));
	CHECK_FALSE(k.fires(KeyBindings::ObservePreviousPlayer, KEY_TAB, MOD_NONE));
	CHECK(k.fires(KeyBindings::PauseNetworkGame, KeyBindings::kKeyPause, MOD_NONE));
	CHECK(k.fires(KeyBindings::PauseNetworkGame, KeyBindings::kKeyPause, MOD_CTRL | MOD_ALT));
	CHECK_FALSE(k.fires(KeyBindings::PauseNetworkGame, KEY_TAB, MOD_NONE));
	// the free camera toggle still fires with exactly its modifiers, a held camera key never through fires()
	CHECK(k.fires(KeyBindings::ToggleFreeCamera, KEY_Z, MOD_CTRL));
	CHECK_FALSE(k.fires(KeyBindings::ToggleFreeCamera, KEY_Z, MOD_CTRL | MOD_SHIFT));
	CHECK_FALSE(k.fires(KeyBindings::CameraScrollUp, KEY_UP, MOD_NONE));
	CHECK(KeyBindings::bindingText(k.binding(KeyBindings::PauseNetworkGame)) == "KEY_PAUSE");
	CHECK(KeyBindings::bindingText(k.binding(KeyBindings::ObservePreviousPlayer)) == "SHIFT+KEY_TAB");
	CHECK(KeyBindings::displayText(k.binding(KeyBindings::ObservePreviousPlayer)) == "Shift+Tab");
	CHECK(KeyBindings::displayText(k.binding(KeyBindings::PauseNetworkGame)) == "Pause");
	CHECK(KeyBindings::displayText(k.binding(KeyBindings::ToggleFreeCamera)) == "Ctrl+Z");
	CHECK(KeyBindings::displayText(k.binding(KeyBindings::CameraRotateLeft)) == "Kp4");
	CHECK(KeyBindings::displayText(KeyBindings::Binding{}) == "None");
	CHECK(KeyBindings::actionByName("observenextplayer") == KeyBindings::ObserveNextPlayer);
	CHECK(KeyBindings::actionByName("PauseNetworkGame") == KeyBindings::PauseNetworkGame);
}

TEST_CASE("keybind2: the watch and pause keys move to other keys, KEY_PAUSE is a name of the file, and each change is logged")
{
	KeyBindings k;
	CHECK(k.parse("ObserveNextPlayer = KEY_N\n"
				  "ObservePreviousPlayer = shift+key_n\n"
				  "PauseNetworkGame = CTRL+KEY_P\n",
		nullptr));
	CHECK(k.binding(KeyBindings::ObserveNextPlayer) == KeyBindings::Binding{ KEY_N, MOD_NONE });
	CHECK(k.binding(KeyBindings::ObservePreviousPlayer) == KeyBindings::Binding{ KEY_N, MOD_SHIFT });
	CHECK(k.binding(KeyBindings::PauseNetworkGame) == KeyBindings::Binding{ KEY_P, MOD_CTRL });
	REQUIRE(k.messages().size() == 3);
	CHECK(k.messages()[0] == "OpenBFMEKeys.ini line 1: ObserveNextPlayer = KEY_N (default KEY_TAB)");
	CHECK(k.messages()[1] == "OpenBFMEKeys.ini line 2: ObservePreviousPlayer = SHIFT+KEY_N (default SHIFT+KEY_TAB)");
	CHECK(k.messages()[2] == "OpenBFMEKeys.ini line 3: PauseNetworkGame = CTRL+KEY_P (default KEY_PAUSE)");
	CHECK(k.fires(KeyBindings::ObserveNextPlayer, KEY_N, MOD_ALT));
	CHECK_FALSE(k.fires(KeyBindings::ObserveNextPlayer, KEY_TAB, MOD_NONE));
	CHECK(k.fires(KeyBindings::ObservePreviousPlayer, KEY_N, MOD_SHIFT));
	CHECK_FALSE(k.fires(KeyBindings::ObserveNextPlayer, KEY_N, MOD_SHIFT));
	CHECK(k.fires(KeyBindings::PauseNetworkGame, KEY_P, MOD_CTRL | MOD_SHIFT));
	CHECK_FALSE(k.fires(KeyBindings::PauseNetworkGame, KEY_P, MOD_NONE));
	CHECK_FALSE(k.fires(KeyBindings::PauseNetworkGame, KeyBindings::kKeyPause, MOD_NONE));

	// the free camera toggle may take the Pause key by its file name
	KeyBindings pause;
	CHECK(pause.parse("PauseNetworkGame = NONE\nToggleFreeCamera = KEY_PAUSE\n", nullptr));
	CHECK(pause.binding(KeyBindings::ToggleFreeCamera) == KeyBindings::Binding{ KeyBindings::kKeyPause, MOD_NONE });
	CHECK(pause.binding(KeyBindings::PauseNetworkGame) == KeyBindings::Binding{});
	CHECK_FALSE(pause.fires(KeyBindings::PauseNetworkGame, KeyBindings::kKeyPause, MOD_NONE));
}

TEST_CASE("keybind2: a watch or pause key is refused where one press would fire two actions or a CommandMap record")
{
	MetaMap map;
	MetaMapRec &select = map.getMetaMapRec(CMSG_META_SELECT_ALL);
	select.key = KEY_Q;
	select.modState = MOD_CTRL;

	KeyBindings k;
	CHECK_FALSE(k.parse("ObserveNextPlayer = KEY_Z\n"                // 1: Ctrl+Z (ToggleFreeCamera) has Z with the next player's modifiers
						"ToggleFreeCamera = CTRL+KEY_TAB\n"           // 2: Ctrl+Tab fires the next player (Tab, more modifiers allowed)
						"ObservePreviousPlayer = KEY_TAB\n"           // 3: the next player's very key
						"PauseNetworkGame = KEY_UP\n"                 // 4: a held camera key's
						"PauseNetworkGame = SHIFT+KEY_TAB\n"          // 5: the previous player's
						"ObserveNextPlayer = KEY_Q\n"                 // 6: the CommandMap's Ctrl+Q (SELECT_ALL) has Q with Ctrl, more than none
						"PauseNetworkGame = ALT+KEY_TAB\n"           // 7: Alt and Shift are not one within the other: Alt+Shift+Tab fires both
						"PauseNetworkGame = CTRL+SHIFT+KEY_TAB\n"     // 8: accepted: the most modifiers on Tab take it
						"ObservePreviousPlayer = CTRL+KEY_TAB\n",     // 9: accepted: Ctrl+Shift+Tab holds Ctrl+Tab's modifiers and more
		&map));
	CHECK(hasMessage(k, "OpenBFMEKeys.ini line 1: ObserveNextPlayer = KEY_Z: the key is ToggleFreeCamera's: the line is ignored"));
	CHECK(hasMessage(k, "OpenBFMEKeys.ini line 2: ToggleFreeCamera = CTRL+KEY_TAB: the key is ObserveNextPlayer's: the line is ignored"));
	CHECK(hasMessage(k, "OpenBFMEKeys.ini line 3: ObservePreviousPlayer = KEY_TAB: the key is ObserveNextPlayer's: the line is ignored"));
	CHECK(hasMessage(k, "OpenBFMEKeys.ini line 4: PauseNetworkGame = KEY_UP: the key is CameraScrollUp's: the line is ignored"));
	CHECK(hasMessage(k, "OpenBFMEKeys.ini line 5: PauseNetworkGame = SHIFT+KEY_TAB: the key is ObservePreviousPlayer's: the line is ignored"));
	CHECK(hasMessage(k, "OpenBFMEKeys.ini line 6: ObserveNextPlayer = KEY_Q: the CommandMap binds the key to SELECT_ALL (CTRL+KEY_Q): the line is "
						"ignored"));
	CHECK(hasMessage(k, "OpenBFMEKeys.ini line 7: PauseNetworkGame = ALT+KEY_TAB: the key is ObservePreviousPlayer's: the line is ignored"));
	CHECK(hasMessage(k, "OpenBFMEKeys.ini line 8: PauseNetworkGame = CTRL+SHIFT+KEY_TAB (default KEY_PAUSE)"));
	CHECK(hasMessage(k, "OpenBFMEKeys.ini line 9: ObservePreviousPlayer = CTRL+KEY_TAB (default SHIFT+KEY_TAB)"));
	CHECK(k.messages().size() == 9);
	CHECK(k.binding(KeyBindings::ObserveNextPlayer) == KeyBindings::Binding{ KEY_TAB, MOD_NONE });
	CHECK(k.binding(KeyBindings::ToggleFreeCamera) == KeyBindings::Binding{ KEY_Z, MOD_CTRL });
	CHECK(k.binding(KeyBindings::ObservePreviousPlayer) == KeyBindings::Binding{ KEY_TAB, MOD_CTRL });
	CHECK(k.binding(KeyBindings::PauseNetworkGame) == KeyBindings::Binding{ KEY_TAB, MOD_CTRL | MOD_SHIFT });
	// one press, one action: the one with the most modifiers that are down
	CHECK(k.fires(KeyBindings::PauseNetworkGame, KEY_TAB, MOD_CTRL | MOD_SHIFT));
	CHECK_FALSE(k.fires(KeyBindings::ObservePreviousPlayer, KEY_TAB, MOD_CTRL | MOD_SHIFT));
	CHECK_FALSE(k.fires(KeyBindings::ObserveNextPlayer, KEY_TAB, MOD_CTRL | MOD_SHIFT));
	CHECK(k.fires(KeyBindings::ObservePreviousPlayer, KEY_TAB, MOD_CTRL | MOD_ALT));
	CHECK(k.fires(KeyBindings::ObserveNextPlayer, KEY_TAB, MOD_SHIFT));
}
