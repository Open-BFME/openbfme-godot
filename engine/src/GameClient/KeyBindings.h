// OpenBFME. GPL-3.0.
//
// KeyBindings (issue #259, lane KEYBIND-1; not retail, client only): the keyboard keys the HUD used to read as fixed scan codes, as named actions a
// player can rebind in a user file of their own, "OpenBFMEKeys.ini" in the user data folder beside Options.ini. The retail CommandMap.ini files are
// loaded first and never changed; this file names only OpenBFME's actions, never a CommandMap meta message.
//
// The actions and their defaults (the keys the code read before this lane, so a player without the file plays exactly as before):
//   CameraScrollUp / Down / Left / Right   KEY_UP / KEY_DOWN / KEY_LEFT / KEY_RIGHT   the LookAt translator's key scroll (RW 0x83B2FC reads DIK 0xC8, 0xD0,
//                                                                                    0xCB, 0xCD: LookAtXlat.h)
//   CameraRotateLeft / Right               KEY_KP4 / KEY_KP6                          its rotation keys (DIK 0x4B / 0x4D)
//   CameraZoomIn / Out                     KEY_KP8 / KEY_KP2                          its zoom keys (DIK 0x48 / 0x50)
//   ToggleFreeCamera                       CTRL+KEY_Z                                 lane INPUT-1's free camera toggle (OpenBFME's option, GodotInGameHud)
//   ObserveNextPlayer / ObservePreviousPlayer   KEY_TAB / SHIFT+KEY_TAB               lane KEYBIND-2: the next / previous player's view while watching a
//                                                                                    network game (game.gd, lane ONLINE-3)
//   PauseNetworkGame                       KEY_PAUSE                                  lane KEYBIND-2: pause / resume a network game for every player (game.gd,
//                                                                                    lane ONLINE-3, S-3901)
// The camera keys are held keys: as in retail they act whatever modifier is down, so they take no modifier. ToggleFreeCamera is a press and takes one;
// it fires with exactly its modifiers. The watch and pause keys (lane KEYBIND-2) are presses that also fire with more modifiers down, as game.gd read
// them (Tab was the next player with Ctrl down too, Pause paused whatever was down); when two of them on one key fire on one press, the one with more
// modifiers takes it (Shift+Tab is the previous player, not the next). KEY_PAUSE (DIK_PAUSE 0xC5, dinput.h) is this file's own name: the CommandMap has
// no name for the key.
//
// The file: one "Action = Key" line per binding; ';' or '#' starts a comment; blank lines are skipped. Key is a CommandMap key name (KEY_A, KEY_KP4,
// KEY_UP, ...: MetaMap::keyByName, the 86 names of RW 0xBF0B50), optionally after "CTRL+", "SHIFT+" and "ALT+" (any order, any case), or NONE
// (the action has no key). Names are case insensitive. A line is refused, with a named message and the action keeping the key it had, when:
//   * the action or the key is unknown, or the line has no '=';
//   * a held camera action is given a modifier;
//   * the key and modifiers are another action's already: two actions never fire on one press (a held key takes its key whatever the modifiers; two
//     watch or pause keys on one key need modifiers one within the other's, as Tab and Shift+Tab);
//   * the loaded CommandMap has a record on the key: for a held action with any modifier (the scroll would fire beside the command), for a press
//     action with exactly its modifiers (MetaMap::isBound, the check lane INPUT-1's Ctrl+Z made), for a watch or pause key with its modifiers or more.
//     A binding equal to the action's default is never checked against the CommandMap: the defaults are the keys the game always read.
// Every refused line is reported (messages()); none is a silent default, and a file that cannot be read is reported too. A missing file is no error.
// lane KEYBIND-3: the OpenBFME screen's Controls tab lists these bindings under the CommandMap's hot keys (rows(), loadForGame: GodotAptPlayer
// get_command_map), read only like the hot keys.
// lane KEYBIND-4 (issue #259; not retail): KeyBindings::hotKeyConflicts checks non-default bindings against the active (non-Hidden) command button
// hotkeys in HotKeyTranslator (which handles no-modifier and Shift-only letter/digit presses, refusing Ctrl and Alt, RW 0x75B0E1).
// Not covered yet (issue #259): the ping wheel's key (Options.ini OpenBFMEPingKey) and editing the bindings in the Controls tab.

#pragma once

#include "GameClient/MessageStream/HotKey.h"

#include <functional>
#include <string>
#include <vector>

class ArchiveFileSystem;
class MetaMap;

class KeyBindings
{
public:
	enum Action
	{
		CameraScrollUp = 0,
		CameraScrollDown,
		CameraScrollLeft,
		CameraScrollRight,
		CameraRotateLeft,
		CameraRotateRight,
		CameraZoomIn,
		CameraZoomOut,
		ToggleFreeCamera,
		ObserveNextPlayer,     ///< lane KEYBIND-2
		ObservePreviousPlayer, ///< lane KEYBIND-2
		PauseNetworkGame,      ///< lane KEYBIND-2
		ActionCount
	};
	struct Binding
	{
		int key = 0;      ///< a KeyCode (MetaEvent.h, the DirectInput scan code); 0 (KEY_NONE): no key
		int modState = 0; ///< MOD_* (MetaEvent.h): MOD_CTRL 0x04, MOD_SHIFT 0x10, MOD_ALT 0x40
		bool operator==(const Binding &o) const { return key == o.key && modState == o.modState; }
		bool operator!=(const Binding &o) const { return !(*this == o); }
	};

	// lane KEYBIND-3: a binding as the Controls tab lists it
	struct Row
	{
		std::string action;     ///< the file's name (actionName)
		std::string label;      ///< what it does, for the screen (actionLabel)
		std::string key;        ///< bindingText: "SHIFT+KEY_TAB"
		std::string display;    ///< displayText: "Shift+Tab"
		std::string defaultKey; ///< bindingText of the default
		bool changed = false;   ///< the binding is not the default
	};

	// lane KEYBIND-4: a non-default binding whose key and modifiers overlap an active (non-Hidden) command button hotkey in HotKeyTranslator
	struct HotKeyConflict
	{
		Action action = CameraScrollUp;
		char32_t hotkey = 0; ///< the matching HotKeyTranslator::Entry::key (character after '&')
		int slot = -1;       ///< HotKeyTranslator::Entry::slot (-1 for non-command-bar entries)
		bool inPalantir = false;
	};

	static constexpr const char *kFileName = "OpenBFMEKeys.ini";
	// lane KEYBIND-2: the Pause key's DirectInput scan code (DIK_PAUSE, dinput.h), named KEY_PAUSE in this file only (the CommandMap has no name for it)
	static constexpr int kKeyPause = 0xC5;

	KeyBindings(); ///< every action on its default

	static const char *actionName(Action action);
	static int actionByName(const std::string &name); ///< -1 when unknown (case insensitive)
	static const char *actionLabel(Action action);    ///< lane KEYBIND-3: "Scroll the camera up", "Watch the next player", ...
	static Binding defaultBinding(Action action);
	// a held key (the camera's): any modifier state, no modifier in the file
	static bool isHeld(Action action);
	// lane KEYBIND-2: a press that also fires with more modifiers down than its own (the watch and pause keys)
	static bool takesMoreModifiers(Action action);
	// the MOD_* state of a KEY_STATE_* word, either side's key counting (as the MetaEventTranslator reads it, MetaEvent.cpp)
	static int modifiersOf(int keyState);
	// "CTRL+KEY_Z", "KEY_UP", "NONE"
	static std::string bindingText(const Binding &binding);
	// lane KEYBIND-2: the binding as a player reads it on screen: "Ctrl+Z", "Shift+Tab", "Pause", "Kp4", "None"
	static std::string displayText(const Binding &binding);

	const Binding &binding(Action action) const { return m_bindings[action]; }
	// the held action whose key this is (-1: none)
	int heldActionForKey(int key) const;
	// a press of `key` with exactly the MOD_* state `modState` is the binding of `action`
	bool matches(Action action, int key, int modState) const;
	// lane KEYBIND-2: a press of `key` with the MOD_* state `modState` fires `action`: matches() for an exact press; for a watch or pause key its
	// modifiers are down (more may be) and no other such action on the key with more of the modifiers down fires instead. Never a held action.
	bool fires(Action action, int key, int modState) const;

	// Reads the file's text over the current bindings (line by line, in file order). `commandMap`: the loaded CommandMap the bindings must not
	// share a key with (null: no such check). `source` names the file in the messages. Returns false when a line was refused.
	bool parse(const std::string &text, const MetaMap *commandMap, const std::string &source = kFileName);
	// The file at `path`: a missing file is no error (true, nothing changes); a file that exists and cannot be read is a message and false.
	bool load(const std::string &path, const MetaMap *commandMap);
	// one line per refused line or unreadable file ("OpenBFMEKeys.ini line 3: ..."); one per binding that differs from its default ("... set: ...")
	const std::vector<std::string> &messages() const { return m_messages; }
	// lane KEYBIND-3: how many of messages() are refused lines or an unreadable file (the others are changed keys)
	int refusedCount() const { return m_refused; }
	// lane KEYBIND-3: every action in Action order with its binding now
	std::vector<Row> rows() const;
	// lane KEYBIND-4: non-default bindings that overlap an active (non-Hidden) command button hotkey (in Action order, at most one per action).
	// Mirrors HotKeyTranslator::translate: `layoutCharOf` maps a DirectInput scan code to the active keyboard layout's character (e.g. AZERTY/QWERTZ);
	// when null or returning 0, falls back to HotKeyTranslator::usCharOf (US QWERTY layout). Resolution checks lower case before upper case, with the
	// first registration per exact case standing for that key (RW 0x75AEFA).
	std::vector<HotKeyConflict> hotKeyConflicts(
		const std::vector<HotKeyTranslator::Entry> &entries, std::function<char32_t(int)> layoutCharOf = nullptr) const;
	std::vector<HotKeyConflict> hotKeyConflicts(const HotKeyTranslator &hotKeys, std::function<char32_t(int)> layoutCharOf = nullptr) const
	{
		return hotKeyConflicts(hotKeys.entries(), std::move(layoutCharOf));
	}
	static std::string hotKeyConflictMessage(const HotKeyConflict &conflict, const Binding &binding);
	// lane KEYBIND-3: the bindings the game will use: the CommandMap the HUD loads read from `fs` (Data\INI\CommandMap.ini, then CommandMap.ini except
	// on BFME1 data: GodotInGameHud attach, ListCommandMap), then the file at `path` over `keys` against it (load). False + *error when the CommandMap
	// does not load (`keys` unchanged); a refused line is one of keys.messages() and returns true.
	static bool loadForGame(ArchiveFileSystem &fs, const std::string &path, KeyBindings &keys, std::string *error);

private:
	Binding m_bindings[ActionCount];
	std::vector<std::string> m_messages;
	int m_refused = 0;
};
