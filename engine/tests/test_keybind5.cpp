// OpenBFME. GPL-3.0.
//
// Lane KEYBIND-5 (issue #259; client only, both editions, Original + Enhanced):
// Unit tests for KeyBindings::setBinding, setBindingText, serialize, and save/load round-trip.

#include "doctest.h"

#include "Common/ArchiveFile.h"
#include "Common/ArchiveFileSystem.h"
#include "GameClient/KeyBindings.h"
#include "GameClient/MessageStream/MetaEvent.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <map>
#include <memory>
#include <string>

namespace
{
std::string lowerStr(std::string s)
{
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
	return s;
}

class Keybind5Archive : public ArchiveFile
{
public:
	Keybind5Archive()
	{
		const std::string ini =
			"CommandMap SELECT_ALL\n"
			"  Key = KEY_Q\n"
			"  Transition = DOWN\n"
			"  Modifiers = NONE\n"
			"  UseableIn = GAME\n"
			"End\n";
		put("data\\ini\\", "commandmap.ini", ini);
		put("", "commandmap.ini", ini);
	}
	bool readFile(const std::string &path, std::vector<std::uint8_t> &out, std::string *error) override
	{
		const auto it = m_files.find(lowerStr(path));
		if (it == m_files.end())
		{
			if (error) *error = "not found: " + path;
			return false;
		}
		out.assign(it->second.begin(), it->second.end());
		return true;
	}
	std::string getName() const override { return "keybind5-memory"; }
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

class Keybind5Fs : public ArchiveFileSystem
{
public:
	Keybind5Fs() { mountArchive(std::make_unique<Keybind5Archive>(), "keybind5-memory", true); }
	std::unique_ptr<ArchiveFile> openArchiveFile(const std::string &, std::string *error) override
	{
		if (error) *error = "no archives on disk";
		return nullptr;
	}
};
} // namespace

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

TEST_CASE("keybind5: saveForGame and validateForGame are order-independent and report invalid pending overrides")
{
	Keybind5Fs fs;
	const auto tmpPath = std::filesystem::temp_directory_path() / "openbfme_test_keybind5_swap" / "OpenBFMEKeys.ini";
	std::error_code ec;
	std::filesystem::remove_all(tmpPath.parent_path(), ec);

	// Order-independent: CameraScrollUp takes KEY_DOWN before CameraScrollDown frees it to NONE
	std::vector<KeyBindings::Row> rows;
	std::string err;
	const std::vector<std::pair<std::string, std::string>> swapOverrides = {
		{ "CameraScrollUp", "KEY_DOWN" },
		{ "CameraScrollDown", "NONE" },
	};
	REQUIRE(KeyBindings::saveForGame(fs, tmpPath.string(), swapOverrides, rows, &err));
	CHECK(rows[KeyBindings::CameraScrollUp].key == "KEY_DOWN");
	CHECK(rows[KeyBindings::CameraScrollDown].key == "NONE");

	// Reloading the saved swap file via loadForGame must succeed with zero refusals
	KeyBindings reloadedSwap;
	REQUIRE(KeyBindings::loadForGame(fs, tmpPath.string(), reloadedSwap, &err));
	CHECK(reloadedSwap.refusedCount() == 0);
	CHECK(KeyBindings::bindingText(reloadedSwap.binding(KeyBindings::CameraScrollUp)) == "KEY_DOWN");
	CHECK(KeyBindings::bindingText(reloadedSwap.binding(KeyBindings::CameraScrollDown)) == "NONE");

	// Full 2-way swap (cycle): CameraScrollUp <-> CameraScrollDown also saves and reloads cleanly
	const std::vector<std::pair<std::string, std::string>> fullSwap = {
		{ "CameraScrollUp", "KEY_DOWN" },
		{ "CameraScrollDown", "KEY_UP" },
	};
	REQUIRE(KeyBindings::saveForGame(fs, tmpPath.string(), fullSwap, rows, &err));
	KeyBindings reloadedFullSwap;
	REQUIRE(KeyBindings::loadForGame(fs, tmpPath.string(), reloadedFullSwap, &err));
	CHECK(reloadedFullSwap.refusedCount() == 0);
	CHECK(KeyBindings::bindingText(reloadedFullSwap.binding(KeyBindings::CameraScrollUp)) == "KEY_DOWN");
	CHECK(KeyBindings::bindingText(reloadedFullSwap.binding(KeyBindings::CameraScrollDown)) == "KEY_UP");

	// validateForGame: invalid pending override is reported, never silently ignored
	KeyBindings::Row outRow;
	const std::vector<std::pair<std::string, std::string>> badPending = {
		{ "NotARealAction", "KEY_W" },
	};
	CHECK_FALSE(KeyBindings::validateForGame(fs, KeyBindings::CameraScrollUp, "KEY_W", badPending, outRow, &err));
	CHECK(err == "unknown action \"NotARealAction\"");

	std::filesystem::remove_all(tmpPath.parent_path(), ec);
}
