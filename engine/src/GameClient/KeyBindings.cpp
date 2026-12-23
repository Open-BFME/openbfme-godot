// OpenBFME. GPL-3.0.
// See GameClient/KeyBindings.h.

#include "GameClient/KeyBindings.h"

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
	KeyBindings::Binding binding;
	bool held;
};

// the keys the code read before lane KEYBIND-1 (KeyBindings.h)
const ActionRow kActions[KeyBindings::ActionCount] = {
	{ "CameraScrollUp", { KEY_UP, MOD_NONE }, true },
	{ "CameraScrollDown", { KEY_DOWN, MOD_NONE }, true },
	{ "CameraScrollLeft", { KEY_LEFT, MOD_NONE }, true },
	{ "CameraScrollRight", { KEY_RIGHT, MOD_NONE }, true },
	{ "CameraRotateLeft", { KEY_KP4, MOD_NONE }, true },
	{ "CameraRotateRight", { KEY_KP6, MOD_NONE }, true },
	{ "CameraZoomIn", { KEY_KP8, MOD_NONE }, true },
	{ "CameraZoomOut", { KEY_KP2, MOD_NONE }, true },
	{ "ToggleFreeCamera", { KEY_Z, MOD_CTRL }, false },
};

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
	const int key = MetaMap::keyByName(rest);
	if (key <= KEY_NONE)
	{
		*why = "unknown key \"" + rest + "\" (a CommandMap key name such as KEY_A, KEY_KP4 or KEY_UP, or NONE)";
		return false;
	}
	out.key = key;
	out.modState = mods;
	return true;
}

// the CommandMap record that takes the binding's key (KeyBindings.h), "" when none
std::string commandMapConflict(const MetaMap &map, const KeyBindings::Binding &b, bool held)
{
	for (const MetaMapRec &r : map.records())
	{
		if (r.key != b.key)
		{
			continue;
		}
		// a held key acts under any modifier, so every record on the key meets it; a press only meets a record with its own modifiers
		if (held || r.modState == b.modState)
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

KeyBindings::Binding KeyBindings::defaultBinding(Action action)
{
	return kActions[action].binding;
}

bool KeyBindings::isHeld(Action action)
{
	return kActions[action].held;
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
	return s + MetaMap::keyName(b.key);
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

bool KeyBindings::parse(const std::string &text, const MetaMap *commandMap, const std::string &source)
{
	bool ok = true;
	std::istringstream in(text);
	std::string raw;
	int lineNo = 0;
	auto refuse = [&](const std::string &why) {
		m_messages.push_back(source + " line " + std::to_string(lineNo) + ": " + why + ": the line is ignored");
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
		Binding b;
		std::string why;
		if (!parseBinding(line.substr(eq + 1), b, &why))
		{
			refuse(std::string(actionName(a)) + ": " + why);
			continue;
		}
		if (isHeld(a) && b.modState != MOD_NONE)
		{
			refuse(std::string(actionName(a)) + " is a held camera key: it acts whatever modifier is down and takes no modifier");
			continue;
		}
		if (b.key != KEY_NONE)
		{
			std::string taken;
			for (int other = 0; other < ActionCount && taken.empty(); ++other)
			{
				if (other == action || m_bindings[other].key != b.key)
				{
					continue;
				}
				// a held key takes its key whatever the modifiers; two press actions share a key only with other modifiers
				if (isHeld(a) || isHeld((Action)other) || m_bindings[other].modState == b.modState)
				{
					taken = kActions[other].name;
				}
			}
			if (!taken.empty())
			{
				refuse(std::string(actionName(a)) + " = " + bindingText(b) + ": the key is " + taken + "'s");
				continue;
			}
			if (commandMap && b != defaultBinding(a))
			{
				const std::string record = commandMapConflict(*commandMap, b, isHeld(a));
				if (!record.empty())
				{
					refuse(std::string(actionName(a)) + " = " + bindingText(b) + ": the CommandMap binds the key to " + record);
					continue;
				}
			}
		}
		m_bindings[a] = b;
		if (b != defaultBinding(a))
		{
			m_messages.push_back(source + " line " + std::to_string(lineNo) + ": " + actionName(a) + " = " + bindingText(b) + " (default " +
				bindingText(defaultBinding(a)) + ")");
		}
	}
	return ok;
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
		return false;
	}
	return parse(text.str(), commandMap, kFileName);
}
