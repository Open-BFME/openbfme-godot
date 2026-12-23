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
// The camera keys are held keys: as in retail they act whatever modifier is down, so they take no modifier. ToggleFreeCamera is a press and takes one.
//
// The file: one "Action = Key" line per binding; ';' or '#' starts a comment; blank lines are skipped. Key is a CommandMap key name (KEY_A, KEY_KP4,
// KEY_UP, ...: MetaMap::keyByName, the 86 names of RW 0xBF0B50), optionally after "CTRL+", "SHIFT+" and "ALT+" (any order, any case), or NONE
// (the action has no key). Names are case insensitive. A line is refused, with a named message and the action keeping the key it had, when:
//   * the action or the key is unknown, or the line has no '=';
//   * a held camera action is given a modifier;
//   * the key and modifiers are another action's already (two actions never share a key);
//   * the loaded CommandMap has a record on the key: for a held action with any modifier (the scroll would fire beside the command), for a press
//     action with exactly its modifiers (MetaMap::isBound, the check lane INPUT-1's Ctrl+Z made). A binding equal to the action's default is never
//     checked against the CommandMap: the defaults are the keys the game always read.
// Every refused line is reported (messages()); none is a silent default, and a file that cannot be read is reported too. A missing file is no error.
// Not covered yet (issue #259): Tab / Shift+Tab and Pause of the network game (GDScript), the ping wheel's key (Options.ini OpenBFMEPingKey), the
// conflict check against the selection's command button hotkeys (HotKeyTranslator: they change with the selection) and editing in the Controls tab.

#pragma once

#include <string>
#include <vector>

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
		ActionCount
	};
	struct Binding
	{
		int key = 0;      ///< a KeyCode (MetaEvent.h, the DirectInput scan code); 0 (KEY_NONE): no key
		int modState = 0; ///< MOD_* (MetaEvent.h): MOD_CTRL 0x04, MOD_SHIFT 0x10, MOD_ALT 0x40
		bool operator==(const Binding &o) const { return key == o.key && modState == o.modState; }
		bool operator!=(const Binding &o) const { return !(*this == o); }
	};

	static constexpr const char *kFileName = "OpenBFMEKeys.ini";

	KeyBindings(); ///< every action on its default

	static const char *actionName(Action action);
	static int actionByName(const std::string &name); ///< -1 when unknown (case insensitive)
	static Binding defaultBinding(Action action);
	// a held key (the camera's): any modifier state, no modifier in the file
	static bool isHeld(Action action);
	// the MOD_* state of a KEY_STATE_* word, either side's key counting (as the MetaEventTranslator reads it, MetaEvent.cpp)
	static int modifiersOf(int keyState);
	// "CTRL+KEY_Z", "KEY_UP", "NONE"
	static std::string bindingText(const Binding &binding);

	const Binding &binding(Action action) const { return m_bindings[action]; }
	// the held action whose key this is (-1: none)
	int heldActionForKey(int key) const;
	// a press of `key` with exactly the MOD_* state `modState` is the binding of `action`
	bool matches(Action action, int key, int modState) const;

	// Reads the file's text over the current bindings (line by line, in file order). `commandMap`: the loaded CommandMap the bindings must not
	// share a key with (null: no such check). `source` names the file in the messages. Returns false when a line was refused.
	bool parse(const std::string &text, const MetaMap *commandMap, const std::string &source = kFileName);
	// The file at `path`: a missing file is no error (true, nothing changes); a file that exists and cannot be read is a message and false.
	bool load(const std::string &path, const MetaMap *commandMap);
	// one line per refused line or unreadable file ("OpenBFMEKeys.ini line 3: ..."); one per binding that differs from its default ("... set: ...")
	const std::vector<std::string> &messages() const { return m_messages; }

private:
	Binding m_bindings[ActionCount];
	std::vector<std::string> m_messages;
};
