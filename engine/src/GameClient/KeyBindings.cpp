// OpenBFME. GPL-3.0.
// See GameClient/KeyBindings.h.

#include "GameClient/KeyBindings.h"

#include "Common/ArchiveFileSystem.h"
#include "Common/BfmeGame.h"
#include "Common/INI.h"
#include "Common/PathIO.h"
#include "GameClient/MessageStream/MetaEvent.h"

#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace
{
struct ActionRow
{
	const char *name;
	const char *label; // lane KEYBIND-3: the Controls tab's words
	KeyBindings::Binding binding;
	bool held;
	bool moreModifiers; // lane KEYBIND-2: a press that also fires with more modifiers down (KeyBindings::takesMoreModifiers)
};

// the keys the code read before lanes KEYBIND-1 and KEYBIND-2 (KeyBindings.h)
const ActionRow kActions[KeyBindings::ActionCount] = {
	{ "CameraScrollUp", "Scroll the camera up", { KEY_UP, MOD_NONE }, true, false },
	{ "CameraScrollDown", "Scroll the camera down", { KEY_DOWN, MOD_NONE }, true, false },
	{ "CameraScrollLeft", "Scroll the camera left", { KEY_LEFT, MOD_NONE }, true, false },
	{ "CameraScrollRight", "Scroll the camera right", { KEY_RIGHT, MOD_NONE }, true, false },
	{ "CameraRotateLeft", "Turn the camera left", { KEY_KP4, MOD_NONE }, true, false },
	{ "CameraRotateRight", "Turn the camera right", { KEY_KP6, MOD_NONE }, true, false },
	{ "CameraZoomIn", "Zoom in", { KEY_KP8, MOD_NONE }, true, false },
	{ "CameraZoomOut", "Zoom out", { KEY_KP2, MOD_NONE }, true, false },
	{ "ToggleFreeCamera", "Free camera on / off", { KEY_Z, MOD_CTRL }, false, false },
	{ "ObserveNextPlayer", "Watch the next player", { KEY_TAB, MOD_NONE }, false, true },     // game.gd read Tab without Shift
	{ "ObservePreviousPlayer", "Watch the previous player", { KEY_TAB, MOD_SHIFT }, false, true }, // and with Shift
	{ "PauseNetworkGame", "Pause a network game", { KeyBindings::kKeyPause, MOD_NONE }, false, true },
};

constexpr const char *kPauseName = "KEY_PAUSE";

// every bit of `inner` is in `outer`
bool within(int inner, int outer)
{
	return (inner & ~outer) == 0;
}

// a key name of the file: the CommandMap's, or KEY_PAUSE (KeyBindings.h); KEY_NONE when unknown
int keyByName(const std::string &upperName)
{
	return upperName == kPauseName ? KeyBindings::kKeyPause : MetaMap::keyByName(upperName);
}

const char *keyName(int key)
{
	return key == KeyBindings::kKeyPause ? kPauseName : MetaMap::keyName(key);
}

// some press fires both actions with these bindings (KeyBindings.h: two actions never fire on one press)
bool overlap(KeyBindings::Action a, const KeyBindings::Binding &x, KeyBindings::Action b, const KeyBindings::Binding &y)
{
	if (x.key != y.key)
	{
		return false;
	}
	if (KeyBindings::isHeld(a) || KeyBindings::isHeld(b))
	{
		return true; // a held key takes its key whatever the modifiers
	}
	const bool moreA = KeyBindings::takesMoreModifiers(a), moreB = KeyBindings::takesMoreModifiers(b);
	if (moreA && moreB)
	{
		// both fire once both sets are down; the one with more modifiers takes the press only when one set is within the other
		return x.modState == y.modState || (!within(x.modState, y.modState) && !within(y.modState, x.modState));
	}
	if (moreA)
	{
		return within(x.modState, y.modState); // b's exact press has a's modifiers down
	}
	if (moreB)
	{
		return within(y.modState, x.modState);
	}
	return x.modState == y.modState;
}

std::string upper(const std::string &s)
{
	std::string out = s;
	for (char &c : out)
	{
		c = (char)std::toupper((unsigned char)c);
	}
	return out;
}

std::string trim(const std::string &s)
{
	size_t b = 0, e = s.size();
	while (b < e && std::isspace((unsigned char)s[b]))
	{
		++b;
	}
	while (e > b && std::isspace((unsigned char)s[e - 1]))
	{
		--e;
	}
	return s.substr(b, e - b);
}

// "CTRL+SHIFT+KEY_A" -> binding; false + *why when it is not one
bool parseBinding(const std::string &value, KeyBindings::Binding &out, std::string *why)
{
	std::string rest = upper(trim(value));
	if (rest == "NONE")
	{
		out = KeyBindings::Binding{};
		return true;
	}
	int mods = MOD_NONE;
	for (;;)
	{
		const size_t plus = rest.find('+');
		if (plus == std::string::npos)
		{
			break;
		}
		const std::string mod = trim(rest.substr(0, plus));
		const int bit = mod == "CTRL" ? MOD_CTRL : mod == "SHIFT" ? MOD_SHIFT : mod == "ALT" ? MOD_ALT : -1;
		if (bit < 0)
		{
			*why = "unknown modifier \"" + mod + "\" (CTRL, SHIFT or ALT)";
			return false;
		}
		if (mods & bit)
		{
			*why = "the modifier " + mod + " is named twice";
			return false;
		}
		mods |= bit;
		rest = trim(rest.substr(plus + 1));
	}
	const int key = keyByName(rest);
	if (key <= KEY_NONE)
	{
		*why = "unknown key \"" + rest + "\" (a CommandMap key name such as KEY_A, KEY_KP4 or KEY_UP, KEY_PAUSE, or NONE)";
		return false;
	}
	out.key = key;
	out.modState = mods;
	return true;
}

// the CommandMap record that takes the binding's key (KeyBindings.h), "" when none
std::string commandMapConflict(const MetaMap &map, const KeyBindings::Binding &b, bool held, bool moreModifiers)
{
	for (const MetaMapRec &r : map.records())
	{
		if (r.key != b.key)
		{
			continue;
		}
		// a held key acts under any modifier, so every record on the key meets it; a press only meets a record with its own modifiers
		// lane KEYBIND-2: a watch or pause key meets a record with its modifiers or more
		if (held || r.modState == b.modState || (moreModifiers && within(b.modState, r.modState)))
		{
			return std::string(ClientMessageMetaName(r.meta)) + " (" + KeyBindings::bindingText(KeyBindings::Binding{ r.key, r.modState }) + ")";
		}
	}
	return {};
}
} // namespace

KeyBindings::KeyBindings()
{
	for (int a = 0; a < ActionCount; ++a)
	{
		m_bindings[a] = kActions[a].binding;
	}
}

const char *KeyBindings::actionName(Action action)
{
	return action >= 0 && action < ActionCount ? kActions[action].name : "";
}

int KeyBindings::actionByName(const std::string &name)
{
	const std::string u = upper(name);
	for (int a = 0; a < ActionCount; ++a)
	{
		if (upper(kActions[a].name) == u)
		{
			return a;
		}
	}
	return -1;
}

const char *KeyBindings::actionLabel(Action action)
{
	return action >= 0 && action < ActionCount ? kActions[action].label : "";
}

KeyBindings::Binding KeyBindings::defaultBinding(Action action)
{
	return kActions[action].binding;
}

bool KeyBindings::isHeld(Action action)
{
	return kActions[action].held;
}

bool KeyBindings::takesMoreModifiers(Action action)
{
	return kActions[action].moreModifiers;
}

int KeyBindings::modifiersOf(int keyState)
{
	int mods = MOD_NONE;
	if (keyState & KEY_STATE_CONTROL)
	{
		mods |= MOD_CTRL;
	}
	if (keyState & KEY_STATE_SHIFT)
	{
		mods |= MOD_SHIFT;
	}
	if (keyState & KEY_STATE_ALT)
	{
		mods |= MOD_ALT;
	}
	return mods;
}

std::string KeyBindings::bindingText(const Binding &b)
{
	if (b.key == KEY_NONE)
	{
		return "NONE";
	}
	std::string s;
	if (b.modState & MOD_CTRL)
	{
		s += "CTRL+";
	}
	if (b.modState & MOD_SHIFT)
	{
		s += "SHIFT+";
	}
	if (b.modState & MOD_ALT)
	{
		s += "ALT+";
	}
	return s + keyName(b.key);
}

std::string KeyBindings::displayText(const Binding &b)
{
	if (b.key == KEY_NONE)
	{
		return "None";
	}
	std::string s;
	if (b.modState & MOD_CTRL)
	{
		s += "Ctrl+";
	}
	if (b.modState & MOD_SHIFT)
	{
		s += "Shift+";
	}
	if (b.modState & MOD_ALT)
	{
		s += "Alt+";
	}
	// "KEY_TAB" -> "Tab", "KEY_KP4" -> "Kp4"
	std::string name = keyName(b.key);
	if (name.rfind("KEY_", 0) == 0)
	{
		name.erase(0, 4);
	}
	for (size_t i = 1; i < name.size(); ++i)
	{
		name[i] = (char)std::tolower((unsigned char)name[i]);
	}
	return s + name;
}

int KeyBindings::heldActionForKey(int key) const
{
	if (key == KEY_NONE)
	{
		return -1;
	}
	for (int a = 0; a < ActionCount; ++a)
	{
		if (kActions[a].held && m_bindings[a].key == key)
		{
			return a;
		}
	}
	return -1;
}

bool KeyBindings::matches(Action action, int key, int modState) const
{
	const Binding &b = m_bindings[action];
	return b.key != KEY_NONE && b.key == key && b.modState == modState;
}

bool KeyBindings::fires(Action action, int key, int modState) const
{
	if (isHeld(action))
	{
		return false;
	}
	if (!takesMoreModifiers(action))
	{
		return matches(action, key, modState);
	}
	const Binding &b = m_bindings[action];
	if (b.key == KEY_NONE || b.key != key || !within(b.modState, modState))
	{
		return false;
	}
	for (int other = 0; other < ActionCount; ++other)
	{
		const Binding &o = m_bindings[other];
		// another watch or pause key on this key whose modifiers are down and hold more of them takes the press (Shift+Tab beside Tab)
		if (other != action && takesMoreModifiers((Action)other) && o.key == key && within(o.modState, modState) && o.modState != b.modState &&
			within(b.modState, o.modState))
		{
			return false;
		}
	}
	return true;
}

bool KeyBindings::parse(const std::string &text, const MetaMap *commandMap, const std::string &source)
{
	bool ok = true;
	std::istringstream in(text);
	std::string raw;
	int lineNo = 0;
	auto refuse = [&](const std::string &why) {
		m_messages.push_back(source + " line " + std::to_string(lineNo) + ": " + why + ": the line is ignored");
		++m_refused;
		ok = false;
	};
	while (std::getline(in, raw))
	{
		++lineNo;
		std::string line = raw;
		const size_t comment = line.find_first_of(";#");
		if (comment != std::string::npos)
		{
			line.erase(comment);
		}
		line = trim(line);
		if (line.empty())
		{
			continue;
		}
		const size_t eq = line.find('=');
		if (eq == std::string::npos)
		{
			refuse("\"" + line + "\" is not \"Action = Key\"");
			continue;
		}
		const std::string name = trim(line.substr(0, eq));
		const int action = actionByName(name);
		if (action < 0)
		{
			refuse("unknown action \"" + name + "\"");
			continue;
		}
		const Action a = (Action)action;
		std::string why;
		if (!setBindingText(a, line.substr(eq + 1), commandMap, &why))
		{
			refuse(why);
			continue;
		}
		const Binding &b = m_bindings[a];
		if (b != defaultBinding(a))
		{
			m_messages.push_back(source + " line " + std::to_string(lineNo) + ": " + actionName(a) + " = " + bindingText(b) + " (default " +
				bindingText(defaultBinding(a)) + ")");
		}
	}
	return ok;
}

bool KeyBindings::setBinding(Action a, const Binding &b, const MetaMap *commandMap, std::string *error)
{
	if (a < 0 || a >= ActionCount)
	{
		if (error) *error = "unknown action";
		return false;
	}
	if (isHeld(a) && b.modState != MOD_NONE)
	{
		if (error) *error = std::string(actionName(a)) + " is a held camera key: it acts whatever modifier is down and takes no modifier";
		return false;
	}
	if (b.key != KEY_NONE)
	{
		std::string taken;
		for (int other = 0; other < ActionCount && taken.empty(); ++other)
		{
			// a held key takes its key whatever the modifiers; two press actions share a key only when no press fires both
			if (other != (int)a && overlap(a, b, (Action)other, m_bindings[other]))
			{
				taken = kActions[other].name;
			}
		}
		if (!taken.empty())
		{
			if (error) *error = std::string(actionName(a)) + " = " + bindingText(b) + ": the key is " + taken + "'s";
			return false;
		}
		if (commandMap && b != defaultBinding(a))
		{
			const std::string record = commandMapConflict(*commandMap, b, isHeld(a), takesMoreModifiers(a));
			if (!record.empty())
			{
				if (error) *error = std::string(actionName(a)) + " = " + bindingText(b) + ": the CommandMap binds the key to " + record;
				return false;
			}
		}
	}
	m_bindings[a] = b;
	return true;
}

bool KeyBindings::setBindingText(Action a, const std::string &keyText, const MetaMap *commandMap, std::string *error)
{
	if (a < 0 || a >= ActionCount)
	{
		if (error) *error = "unknown action";
		return false;
	}
	Binding b;
	std::string why;
	if (!parseBinding(keyText, b, &why))
	{
		if (error) *error = std::string(actionName(a)) + ": " + why;
		return false;
	}
	return setBinding(a, b, commandMap, error);
}

std::string KeyBindings::serialize() const
{
	std::ostringstream out;
	out << "; OpenBFMEKeys.ini: one \"Action = Key\" line per binding\n";
	// If any changed action claims the default key of another changed action (e.g. a swap or cycle),
	// free those default keys with NONE first so sequential parse() reloads the file without spurious conflicts.
	bool freed[ActionCount] = {};
	for (int a = 0; a < ActionCount; ++a)
	{
		if (m_bindings[a] == kActions[a].binding || m_bindings[a].key == KEY_NONE)
		{
			continue;
		}
		for (int other = 0; other < ActionCount; ++other)
		{
			if (other != a && m_bindings[other] != kActions[other].binding && !freed[other] &&
				overlap((Action)a, m_bindings[a], (Action)other, kActions[other].binding))
			{
				freed[other] = true;
				out << kActions[other].name << " = NONE\n";
			}
		}
	}
	for (int a = 0; a < ActionCount; ++a)
	{
		if (m_bindings[a] != kActions[a].binding && !(freed[a] && m_bindings[a].key == KEY_NONE))
		{
			out << kActions[a].name << " = " << bindingText(m_bindings[a]) << "\n";
		}
	}
	return out.str();
}

bool KeyBindings::save(const std::string &path, std::string *error) const
{
	std::error_code ec;
	const auto native = PathIO::native(path);
	const auto parent = native.parent_path();
	if (!parent.empty())
	{
		std::filesystem::create_directories(parent, ec);
		if (ec)
		{
			if (error) *error = std::string(kFileName) + ": cannot create directory: " + ec.message();
			return false;
		}
	}
	std::ofstream f(native, std::ios::binary | std::ios::trunc);
	if (!f)
	{
		if (error) *error = std::string(kFileName) + ": cannot open file for writing";
		return false;
	}
	const std::string content = serialize();
	f.write(content.data(), (std::streamsize)content.size());
	if (!f || f.bad())
	{
		if (error) *error = std::string(kFileName) + ": write failed";
		return false;
	}
	return true;
}

bool KeyBindings::load(const std::string &path, const MetaMap *commandMap)
{
	std::error_code ec;
	if (!std::filesystem::exists(PathIO::native(path), ec) && !ec)
	{
		return true; // no file: the player's keys are the defaults, no message
	}
	std::ifstream f(PathIO::native(path), std::ios::binary);
	std::ostringstream text;
	if (f)
	{
		text << f.rdbuf();
	}
	if (!f || f.bad() || ec)
	{
		m_messages.push_back(std::string(kFileName) + ": the file cannot be read: the default keys are used");
		++m_refused;
		return false;
	}
	return parse(text.str(), commandMap, kFileName);
}

std::vector<KeyBindings::Row> KeyBindings::rows() const
{
	std::vector<Row> out;
	for (int a = 0; a < ActionCount; ++a)
	{
		Row r;
		r.action = kActions[a].name;
		r.label = kActions[a].label;
		r.key = bindingText(m_bindings[a]);
		r.display = displayText(m_bindings[a]);
		r.defaultKey = bindingText(kActions[a].binding);
		r.changed = m_bindings[a] != kActions[a].binding;
		out.push_back(r);
	}
	return out;
}

bool KeyBindings::loadForGame(ArchiveFileSystem &fs, const std::string &path, KeyBindings &keys, std::string *error)
{
	INIEnvironment env;
	env.fileSystem = &fs;
	MetaMap map;
	map.registerBlocks(env);
	const bool bfme1Keys = isBfme1Data(fs); // BFME1: no root CommandMap.ini (docs/BFME1.md)
	if (!map.load(env, "Data\\INI\\CommandMap.ini", error) || (!bfme1Keys && !map.load(env, "CommandMap.ini", error)))
	{
		return false;
	}
	keys.load(path, &map);
	return true;
}

namespace
{
bool applyOverridesOrderIndependent(const std::vector<std::pair<std::string, std::string>> &overrides,
	const MetaMap *commandMap, KeyBindings::Binding out[KeyBindings::ActionCount], std::string *error)
{
	for (int a = 0; a < KeyBindings::ActionCount; ++a)
	{
		out[a] = KeyBindings::defaultBinding((KeyBindings::Action)a);
	}
	for (const auto &ov : overrides)
	{
		const int idx = KeyBindings::actionByName(ov.first);
		if (idx < 0)
		{
			if (error) *error = "unknown action \"" + ov.first + "\"";
			return false;
		}
		const KeyBindings::Action a = (KeyBindings::Action)idx;
		KeyBindings::Binding b;
		std::string why;
		if (!parseBinding(ov.second, b, &why))
		{
			if (error) *error = std::string(KeyBindings::actionName(a)) + ": " + why;
			return false;
		}
		out[a] = b;
	}
	for (int a = 0; a < KeyBindings::ActionCount; ++a)
	{
		const KeyBindings::Action act = (KeyBindings::Action)a;
		const KeyBindings::Binding &b = out[a];
		if (KeyBindings::isHeld(act) && b.modState != MOD_NONE)
		{
			if (error) *error = std::string(KeyBindings::actionName(act)) + " is a held camera key: it acts whatever modifier is down and takes no modifier";
			return false;
		}
		if (b.key == KEY_NONE)
		{
			continue;
		}
		for (int other = 0; other < KeyBindings::ActionCount; ++other)
		{
			if (other != a && overlap(act, b, (KeyBindings::Action)other, out[other]))
			{
				if (error) *error = std::string(KeyBindings::actionName(act)) + " = " + KeyBindings::bindingText(b) + ": the key is " + KeyBindings::actionName((KeyBindings::Action)other) + "'s";
				return false;
			}
		}
		if (commandMap && b != KeyBindings::defaultBinding(act))
		{
			const std::string record = commandMapConflict(*commandMap, b, KeyBindings::isHeld(act), KeyBindings::takesMoreModifiers(act));
			if (!record.empty())
			{
				if (error) *error = std::string(KeyBindings::actionName(act)) + " = " + KeyBindings::bindingText(b) + ": the CommandMap binds the key to " + record;
				return false;
			}
		}
	}
	return true;
}
} // namespace

bool KeyBindings::validateForGame(ArchiveFileSystem &fs, Action action, const std::string &keyText,
	const std::vector<std::pair<std::string, std::string>> &pendingOverrides, Row &outRow, std::string *error)
{
	if (action < 0 || action >= ActionCount)
	{
		if (error) *error = "unknown action";
		return false;
	}
	INIEnvironment env;
	env.fileSystem = &fs;
	MetaMap map;
	map.registerBlocks(env);
	const bool bfme1Keys = isBfme1Data(fs);
	if (!map.load(env, "Data\\INI\\CommandMap.ini", error) || (!bfme1Keys && !map.load(env, "CommandMap.ini", error)))
	{
		return false;
	}
	std::vector<std::pair<std::string, std::string>> combined;
	combined.reserve(pendingOverrides.size() + 1);
	for (const auto &ov : pendingOverrides)
	{
		if (actionByName(ov.first) != (int)action)
		{
			combined.push_back(ov);
		}
	}
	combined.emplace_back(actionName(action), keyText);
	Binding finalBindings[ActionCount];
	if (!applyOverridesOrderIndependent(combined, &map, finalBindings, error))
	{
		return false;
	}
	const Binding &b = finalBindings[action];
	outRow.action = actionName(action);
	outRow.label = actionLabel(action);
	outRow.key = bindingText(b);
	outRow.display = displayText(b);
	outRow.defaultKey = bindingText(defaultBinding(action));
	outRow.changed = b != defaultBinding(action);
	return true;
}

bool KeyBindings::saveForGame(ArchiveFileSystem &fs, const std::string &path,
	const std::vector<std::pair<std::string, std::string>> &overrides, std::vector<Row> &outRows, std::string *error)
{
	INIEnvironment env;
	env.fileSystem = &fs;
	MetaMap map;
	map.registerBlocks(env);
	const bool bfme1Keys = isBfme1Data(fs);
	if (!map.load(env, "Data\\INI\\CommandMap.ini", error) || (!bfme1Keys && !map.load(env, "CommandMap.ini", error)))
	{
		return false;
	}
	Binding finalBindings[ActionCount];
	if (!applyOverridesOrderIndependent(overrides, &map, finalBindings, error))
	{
		return false;
	}
	KeyBindings keys;
	for (int a = 0; a < ActionCount; ++a)
	{
		keys.m_bindings[a] = finalBindings[a];
	}
	if (!keys.save(path, error))
	{
		return false;
	}
	outRows = keys.rows();
	return true;
}
