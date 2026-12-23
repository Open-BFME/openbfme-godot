// OpenBFME tests of the key bindings the Controls tab lists (lane KEYBIND-3, issue #259; not retail): KeyBindings::rows() and
// KeyBindings::loadForGame, the CommandMap read from an archive as the HUD reads it and OpenBFMEKeys.ini checked against it. No game files: the two
// CommandMap.ini files are an in-memory archive. GPL-3.0.

#include "doctest.h"

#include "Common/ArchiveFile.h"
#include "Common/ArchiveFileSystem.h"
#include "GameClient/KeyBindings.h"
#include "GameClient/MessageStream/MetaEvent.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <string>

namespace
{
std::string lower(std::string s)
{
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
	return s;
}

// the two files the HUD's CommandMap reads, by their archive paths
class CommandMapArchive : public ArchiveFile
{
public:
	CommandMapArchive()
	{
		put("data\\ini\\", "commandmap.ini", "CommandMap STOP\n  Key = KEY_S\n  Transition = DOWN\n  Modifiers = NONE\n  UseableIn = GAME\nEnd\n");
		put("", "commandmap.ini", "CommandMap SELECT_ALL\n  Key = KEY_Q\n  Transition = DOWN\n  Modifiers = CTRL\n  UseableIn = GAME\nEnd\n");
	}
	bool readFile(const std::string &path, std::vector<std::uint8_t> &out, std::string *error) override
	{
		const auto it = m_files.find(lower(path));
		if (it == m_files.end())
		{
			if (error)
			{
				*error = "keybind3 archive: unknown file " + path;
			}
			return false;
		}
		out.assign(it->second.begin(), it->second.end());
		return true;
	}
	std::string getName() const override { return "keybind3-memory"; }
	std::string getPath() const override { return getName(); }

private:
	void put(const std::string &dir, const std::string &name, const std::string &text)
	{
		ArchivedFileInfo f;
		f.m_filename = name;
		f.m_archiveFilename = getName();
		f.m_size = (std::uint32_t)text.size();
		addFile(dir, &f);
		m_files[dir + name] = text;
	}
	std::map<std::string, std::string> m_files;
};

class MemoryFileSystem : public ArchiveFileSystem
{
public:
	std::unique_ptr<ArchiveFile> openArchiveFile(const std::string &, std::string *error) override
	{
		if (error)
		{
			*error = "keybind3: no archives on disk";
		}
		return nullptr;
	}
};

std::string writeKeys(const std::string &name, const std::string &text)
{
	const std::filesystem::path p = std::filesystem::temp_directory_path() / name;
	std::ofstream(p, std::ios::binary) << text;
	return p.string();
}
} // namespace

TEST_CASE("keybind3: the Controls tab's rows are every action in order, with its words, its key and its default")
{
	KeyBindings k;
	std::vector<KeyBindings::Row> rows = k.rows();
	REQUIRE(rows.size() == (size_t)KeyBindings::ActionCount);
	CHECK(rows[0].action == "CameraScrollUp");
	CHECK(rows[0].label == "Scroll the camera up");
	CHECK(rows[0].key == "KEY_UP");
	CHECK(rows[0].display == "Up");
	CHECK(rows[0].defaultKey == "KEY_UP");
	CHECK_FALSE(rows[0].changed);
	CHECK(rows[KeyBindings::ToggleFreeCamera].label == "Free camera on / off");
	CHECK(rows[KeyBindings::ToggleFreeCamera].display == "Ctrl+Z");
	CHECK(rows[KeyBindings::ObservePreviousPlayer].label == "Watch the previous player");
	CHECK(rows[KeyBindings::ObservePreviousPlayer].display == "Shift+Tab");
	CHECK(rows[KeyBindings::PauseNetworkGame].label == "Pause a network game");
	CHECK(rows[KeyBindings::PauseNetworkGame].display == "Pause");
	for (int a = 0; a < KeyBindings::ActionCount; ++a)
	{
		CHECK(rows[a].action == KeyBindings::actionName((KeyBindings::Action)a));
		CHECK(std::string(KeyBindings::actionLabel((KeyBindings::Action)a)).empty() == false);
	}
	CHECK(k.refusedCount() == 0);

	CHECK_FALSE(k.parse("CameraZoomIn = KEY_PGUP\nCameraZoomOut = KEY_WHAT\n", nullptr));
	rows = k.rows();
	CHECK(rows[KeyBindings::CameraZoomIn].changed);
	CHECK(rows[KeyBindings::CameraZoomIn].key == "KEY_PGUP");
	CHECK(rows[KeyBindings::CameraZoomIn].display == "Pgup");
	CHECK(rows[KeyBindings::CameraZoomIn].defaultKey == "KEY_KP8");
	CHECK_FALSE(rows[KeyBindings::CameraZoomOut].changed);
	CHECK(k.messages().size() == 2); // one change, one refusal
	CHECK(k.refusedCount() == 1);
}

TEST_CASE("keybind3: loadForGame reads the HUD's two CommandMap files and checks the player's file against them")
{
	MemoryFileSystem fs;
	fs.mountArchive(std::make_unique<CommandMapArchive>(), "keybind3-memory", true);
	const std::string path = writeKeys("openbfme_keybind3_keys.ini", "CameraScrollDown = KEY_S\n"   // Data\INI\CommandMap.ini's STOP has S
																 "PauseNetworkGame = KEY_Q\n"    // the root CommandMap.ini's Ctrl+Q has Q with more modifiers
																 "ObserveNextPlayer = KEY_N\n"); // free
	KeyBindings k;
	std::string error;
	REQUIRE_MESSAGE(KeyBindings::loadForGame(fs, path, k, &error), error);
	CHECK(error.empty());
	REQUIRE(k.messages().size() == 3);
	CHECK(k.messages()[0] == "OpenBFMEKeys.ini line 1: CameraScrollDown = KEY_S: the CommandMap binds the key to STOP (KEY_S): the line is ignored");
	CHECK(k.messages()[1] == "OpenBFMEKeys.ini line 2: PauseNetworkGame = KEY_Q: the CommandMap binds the key to SELECT_ALL (CTRL+KEY_Q): the line is "
							 "ignored");
	CHECK(k.messages()[2] == "OpenBFMEKeys.ini line 3: ObserveNextPlayer = KEY_N (default KEY_TAB)");
	CHECK(k.refusedCount() == 2);
	CHECK(k.rows()[KeyBindings::ObserveNextPlayer].display == "N");
	CHECK(k.rows()[KeyBindings::CameraScrollDown].key == "KEY_DOWN");
	std::filesystem::remove(path);

	// without the CommandMap files it is an error and the keys stay as they were
	MemoryFileSystem empty;
	KeyBindings none;
	std::string missing;
	CHECK_FALSE(KeyBindings::loadForGame(empty, path, none, &missing));
	CHECK_FALSE(missing.empty());
	CHECK(none.messages().empty());
	CHECK(none.binding(KeyBindings::ObserveNextPlayer) == KeyBindings::Binding{ KEY_TAB, MOD_NONE });
}
