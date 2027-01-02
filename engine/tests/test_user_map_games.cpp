// OpenBFME unit tests. GPL-3.0.
// Issue #627 (stop S-5160): a game on a user map. NewGame takes the map's folder from its portable name (UserMapCache.h), refuses a map whose files are not
// the ones the game was made with, and a retail map copied into a user maps folder plays exactly as its archive copy.

#include "doctest.h"

#include "BuildTestUtil.h"
#include "RetailTestMount.h"
#include "StartGolden.h"

#include "Common/AsciiString.h"
#include "Common/INI.h"
#include "Common/NameKeyGenerator.h"
#include "Common/PlayerTemplate.h"
#include "GameClient/GUI/Skirmish/IniSkirmishSetupSource.h"
#include "GameClient/GUI/Skirmish/SkirmishGameSetup.h"
#include "GameClient/UserMapCache.h"
#include "GameClient/WeatherSetting.h"
#include "GameEngineDevice/Win32Device/Common/Win32BIGFileSystem.h"
#include "GameLogic/NewGame/NewGame.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace
{
namespace stdfs = std::filesystem;

struct TempFolder
{
	stdfs::path path;
	TempFolder()
	{
		const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
		path = stdfs::temp_directory_path() / ("openbfme-usergames-" + std::to_string(stamp));
		stdfs::create_directories(path);
	}
	~TempFolder()
	{
		std::error_code ec;
		stdfs::remove_all(path, ec);
	}
};

void writeFile(const stdfs::path &path, const std::vector<std::uint8_t> &bytes)
{
	stdfs::create_directories(path.parent_path());
	std::ofstream out(path, std::ios::binary);
	out.write((const char *)bytes.data(), (std::streamsize)bytes.size());
}

std::vector<std::uint8_t> bytesOf(const std::string &s)
{
	return std::vector<std::uint8_t>(s.begin(), s.end());
}

struct LocalFolderScope
{
	ArchiveFileSystem &archives;
	LocalFolderScope(ArchiveFileSystem &a, const std::string &folder) : archives(a) { archives.setLocalFolder(folder); }
	~LocalFolderScope() { archives.setLocalFolder(std::string()); }
};

struct Store
{
	NameKeyGenerator keys;
	INIEnvironment env;
	PlayerTemplateStore store;
	Store() : store(keys)
	{
		store.registerBlock(env.blocks);
		INI ini(env);
		ini.loadMemory("start.ini", bytesOf("PlayerTemplate FactionMen\n  Side = Men\n  PlayableSide = Yes\n  StartingBuilding = MenFortress\nEnd\n"), INI_LOAD_OVERWRITE);
	}
};

// Evendim's start positions under a user map's name, with a stated size and CRC
MapCacheEntry userMap()
{
	MapCacheEntry m = startgolden::evendim();
	m.name = "userdata/maps/my map/my map.map";
	m.displayName = u"my map.map";
	m.isMultiplayer = true;
	m.isUserMap = true;
	m.fileSize = 100;
	m.fileCRC = 0x1234u;
	return m;
}

class OneMapSource : public SkirmishSetupSource
{
public:
	std::vector<SkirmishFaction> fac;
	std::vector<SkirmishColor> col;
	std::vector<MapCacheEntry> map;
	std::vector<int> cash{ 1000 };
	const std::vector<SkirmishFaction> &factions() const override { return fac; }
	const std::vector<SkirmishColor> &colors() const override { return col; }
	const std::vector<MapCacheEntry> &maps() const override { return map; }
	int defaultStartingCash() const override { return 1000; }
	const std::vector<int> &startingCashChoices() const override { return cash; }
	int mapContentsMask(const MapCacheEntry &) const override { return 1; }
	bool fileExists(const std::string &) const override { return false; }
	bool hasFileSystem() const override { return false; }
};
} // namespace

TEST_CASE("user map games: the map cache key gives the map's name and the folder it is in")
{
	std::string name, folder;
	REQUIRE(NewGame::mapNameOfKey("maps/map mp evendim/map mp evendim.map", name, &folder));
	CHECK(name == "map mp evendim");
	CHECK(folder == "maps");
	REQUIRE(NewGame::mapNameOfKey("userdata/maps/my map/my map.map", name, &folder));
	CHECK(name == "my map");
	CHECK(folder == "userdata\\maps");
	REQUIRE(NewGame::mapNameOfKey("userdata/maps/pack/deep/deep.map", name, &folder)); // a map in a deeper folder
	CHECK(name == "deep");
	CHECK(folder == "userdata\\maps\\pack");
	CHECK_FALSE(NewGame::mapNameOfKey("userdata/maps/my map.map", name, &folder));
	CHECK_FALSE(NewGame::mapNameOfKey("userdata/maps/a/b.map", name, &folder));
	CHECK_FALSE(NewGame::mapNameOfKey("d:/data/maps/a/a.map", name, &folder));
	CHECK_FALSE(NewGame::mapNameOfKey("maps/pack/a/a.map", name, &folder)); // the archives' maps lie in maps\<name> only
}

TEST_CASE("user map games: a map's CRC counts the files of its folder that a game reads, not its pictures")
{
	TempFolder tmp;
	const std::vector<std::uint8_t> map = bytesOf("map bytes");
	const stdfs::path dir = tmp.path / "My Map";
	writeFile(dir / "My Map.map", map);
	Win32BIGFileSystem fs;
	fs.setLocalFolder(tmp.path.u8string());
	const std::string path = tmp.path.u8string() + "/My Map/My Map.map";
	auto contentCRC = [&](ArchiveFileSystem &from) {
		std::uint32_t crc = 0;
		std::string error;
		REQUIRE_MESSAGE(UserMapCache::contentCRC(from, path, map, crc, &error), error);
		return crc;
	};
	const std::uint32_t alone = contentCRC(fs);
	CHECK(alone == UserMapCache::fileCRC(map.data(), map.size()));
	writeFile(dir / "My Map.tga", bytesOf("picture"));
	writeFile(dir / "map.str", bytesOf("text"));
	std::vector<std::uint8_t> appleDouble = { 0x00, 0x05, 0x16, 0x07, 0x00, 0x02, 0x00, 0x00 };
	appleDouble.resize(64);
	writeFile(dir / "._map.ini", appleDouble); // what macOS writes beside a file on a foreign disk; it is not the map's
	CHECK(contentCRC(fs) == alone);
	std::vector<std::uint32_t> seen{ alone };
	auto changed = [&]() {
		const std::uint32_t crc = contentCRC(fs);
		const bool fresh = std::find(seen.begin(), seen.end(), crc) == seen.end();
		seen.push_back(crc);
		return fresh;
	};
	writeFile(dir / "map.ini", bytesOf("a"));
	CHECK(changed());
	writeFile(dir / "map.ini", bytesOf("b"));
	CHECK(changed());
	writeFile(dir / "solo.ini", bytesOf("b"));
	CHECK(changed());
	writeFile(dir / "Scripts.lua", bytesOf("b"));
	CHECK(changed());
	writeFile(dir / "ScriptEvents.xml", bytesOf("b"));
	CHECK(changed());
	writeFile(dir / "more.inc", bytesOf("b"));
	CHECK(changed());

	// a file the map.ini includes from elsewhere in the user maps folder counts, at any depth; the map's portable name gives the same CRC as its disk path
	writeFile(tmp.path / "Shared" / "deep.inc", bytesOf("; one"));
	writeFile(tmp.path / "Shared" / "units.inc", bytesOf("#include \"deep.inc\"\n"));
	CHECK_FALSE(changed()); // nobody includes them
	writeFile(dir / "map.ini", bytesOf("#include \"rules\\own.inc\"\n#include \"..\\Shared\\units.inc\"\n#include \"more.inc\"\n"));
	writeFile(dir / "rules" / "own.inc", bytesOf("; one\n"));
	CHECK(changed());
	const std::uint32_t whole = seen.back();
	std::uint32_t byName = 0;
	std::string nameError;
	REQUIRE_MESSAGE(UserMapCache::contentCRC(fs, "userdata/maps/my map/my map.map", map, byName, &nameError), nameError);
	CHECK(byName == whole);
	writeFile(dir / "rules" / "own.inc", bytesOf("; two\n"));
	CHECK(changed());
	writeFile(tmp.path / "Shared" / "deep.inc", bytesOf("; two"));
	CHECK(changed());
	stdfs::remove(tmp.path / "Shared" / "deep.inc");
	CHECK(changed());
	writeFile(dir / "rules" / "own.inc", bytesOf("; one\n"));
	writeFile(tmp.path / "Shared" / "deep.inc", bytesOf("; one"));
	CHECK(contentCRC(fs) == whole);

	// a file that is there and cannot be read (this file system has no local folder) is an error with its name, not a CRC without it
	Win32BIGFileSystem closed;
	std::uint32_t crc = 7;
	std::string error;
	CHECK_FALSE(UserMapCache::contentCRC(closed, path, map, crc, &error));
	CHECK(crc == 7u);
	CHECK(error.rfind("map.ini beside the map cannot be read: ", 0) == 0);
	CHECK_FALSE(UserMapCache::contentCRC(fs, tmp.path.u8string() + "/Gone/Gone.map", map, crc, &error));
	CHECK(error.rfind("cannot list the map's folder: ", 0) == 0);
}

TEST_CASE("user map games: a skirmish on a user map is prepared; one made with other files, or with a player who does not have it, is refused by name")
{
	Store st;
	GameLogicSettings settings;
	for (int i = 0; i < 8; ++i)
	{
		settings.multiplayerColors.push_back({});
	}
	NewGameMessage message;
	startgolden::Spec human{ 0 }, computer{ 1 };
	human.tmpl = computer.tmpl = 0;
	message.game = startgolden::makeInfo({ human, computer });
	message.game.mapName = "userdata/maps/my map/my map.map";
	message.game.mapSize = 100;
	message.game.mapCRC = 0x1234u;
	auto prepare = [&](const NewGameMessage &m, NewGameStart &start, std::string &error) {
		error.clear();
		return NewGame::prepareNewGame(m, st.store, settings, { userMap() }, RandomAlgorithm::ZH_CarryChain, start, &error);
	};
	NewGameStart start(RandomAlgorithm::ZH_CarryChain);
	std::string error;
	REQUIRE_MESSAGE(prepare(message, start, error), error);
	CHECK(start.mapName == "my map");
	CHECK(start.mapsFolder == "userdata\\maps");

	const std::string changed = "the user map 'userdata/maps/my map/my map.map' is not the one this game was made with: its files changed";
	NewGameMessage other = message;
	other.game.mapCRC = 0x1235u;
	CHECK_FALSE(prepare(other, start, error));
	CHECK(error == changed);
	other = message;
	other.game.mapSize = 101;
	CHECK_FALSE(prepare(other, start, error));
	CHECK(error == changed);
	other.game.mapSize = 0; // a save or replay that states neither is refused, too
	other.game.mapCRC = 0;
	CHECK_FALSE(prepare(other, start, error));
	CHECK(error == "the game on the user map 'userdata/maps/my map/my map.map' does not state the map's size and CRC");
	UserMapCache::stateMapFiles({ userMap() }, other.game); // a script's start here takes them from the map cache
	CHECK(other.game.mapCRC == 0x1234u);
	CHECK(other.game.mapSize == 100u);
	CHECK_MESSAGE(prepare(other, start, error), error);
	other.game.mapCRC = 0x1235u; // a stated CRC stays
	UserMapCache::stateMapFiles({ userMap() }, other.game);
	CHECK(other.game.mapCRC == 0x1235u);
	MapCacheEntry official = userMap();
	official.isUserMap = false;
	other.game.mapCRC = 0;
	other.game.mapSize = 0;
	UserMapCache::stateMapFiles({ official }, other.game); // the archives' digest counts an official map
	CHECK(other.game.mapCRC == 0u);
	CHECK(other.game.mapSize == 0u);

	other = message;
	other.game.slots[1].state = SLOT_PLAYER;
	CHECK_MESSAGE(prepare(other, start, error), error); // a second player who has the map (the lobby's answer)
	CHECK(start.mapsFolder == "userdata\\maps");
	other.game.slots[1].hasMap = false;
	CHECK_FALSE(prepare(other, start, error));
	CHECK(error == "not every player has the user map 'userdata/maps/my map/my map.map'");
}

TEST_CASE("user map games: the start check goes by each player's answer for the map, and names the player without it")
{
	OneMapSource source;
	SkirmishFaction men;
	men.templateName = "FactionMen";
	men.side = "Men";
	men.playableSide = true;
	source.fac.push_back(men);
	SkirmishColor blue;
	blue.name = "ColorBlue";
	source.col.push_back(blue);
	for (bool user : { false, true })
	{
		CAPTURE(user);
		source.map = { userMap() };
		source.map[0].isUserMap = user;
		source.map[0].name = user ? "userdata/maps/my map/my map.map" : "maps/my map/my map.map";
		SkirmishGameSetup setup(source, nullptr);
		std::string error;
		REQUIRE_MESSAGE(setup.init(u"Host", 1, source.map[0].name, &error), error);
		CHECK(setup.checkStart().ok); // the skirmish
		setup.setNetwork(0);
		SkirmishGameInfo info = setup.info();
		info.slots[1].state = SLOT_PLAYER;
		info.slots[1].name = u"Guest";
		info.slots[1].accepted = true;
		for (bool has : { false, true })
		{
			CAPTURE(has);
			info.slots[1].hasMap = has;
			setup.replaceInfo(info);
			CHECK(setup.checkStart().ok == has);
		}
	}
}

// The same game twice, on a retail map in the archives and on its copy in a user maps folder: the same objects, the same state hash all along. The map
// has a map.ini of its own (its weather, and the first file the CRC counts beside the map).
TEST_CASE("user map games retail: a skirmish on a retail map copied into the user maps folder runs as on the archive's map")
{
	OPENBFME_REQUIRE_START(s);
	ArchiveFileSystem &archives = *s->mount->fs;
	const std::string retailName = "map mp withered heath";
	const std::string retailDir = "maps\\" + retailName;
	TempFolder tmp;
	std::string error;
	FilenameList files;
	archives.getFileListInDirectory("", retailDir + "\\", "*", files, true);
	bool copiedMap = false, copiedIni = false;
	for (const std::string &file : files)
	{
		std::vector<std::uint8_t> bytes;
		REQUIRE_MESSAGE(archives.readFile(file, bytes, &error), error);
		const std::string leaf = AsciiStringUtil::lowered(file.substr(retailDir.size() + 1));
		copiedMap = copiedMap || leaf == retailName + ".map";
		copiedIni = copiedIni || leaf == "map.ini";
		writeFile(tmp.path / retailName / stdfs::u8path(leaf), bytes); // the same name: the skirmish AI's base choice reads it (RW 0x7024E3)
	}
	REQUIRE(copiedMap);
	REQUIRE(copiedIni);
	LocalFolderScope scope(archives, tmp.path.u8string());

	std::vector<MapCacheEntry> cache;
	UserMapCache::Report scan;
	REQUIRE_MESSAGE(IniSkirmishSetupSource::loadMapCache(archives, cache, &error, &scan), error);
	CHECK(scan.problems.empty());
	const MapCacheEntry *official = nullptr, *user = nullptr;
	for (const MapCacheEntry &m : cache)
	{
		official = m.name == "maps/" + retailName + "/" + retailName + ".map" ? &m : official;
		user = m.name == "userdata/maps/" + retailName + "/" + retailName + ".map" ? &m : user;
	}
	REQUIRE(official);
	REQUIRE(user);
	CHECK(user->numPlayers == official->numPlayers);
	REQUIRE(user->startPositions.size() == official->startPositions.size());

	WeatherSettingStore weather;
	weather.setSoundValidator([](const std::string &) { return true; });
	REQUIRE_MESSAGE(weather.loadForMap(archives, "userdata\\maps\\" + retailName, &error), error);
	REQUIRE(weather.files().size() == 5);
	CHECK(weather.files()[4] == "userdata\\maps\\" + retailName + "\\map.ini");

	// run 0: the archive's map; run 1: its copy; run 2: the copy's files replaced by Evendim's map and a broken map.ini, which the archive's folder does
	// not have: it shows that the game reads the user maps folder and not the archive's map of the same name
	const MapCacheEntry officialEntry = *official, userEntry = *user;
	std::vector<std::uint32_t> hashes[2];
	size_t objects[3] = {};
	for (int i = 0; i < 3; ++i)
	{
		CAPTURE(i);
		MapCacheEntry map = i == 0 ? officialEntry : userEntry;
		if (i == 2)
		{
			std::vector<std::uint8_t> bytes;
			REQUIRE_MESSAGE(archives.readFile("maps\\map mp evendim\\map mp evendim.map", bytes, &error), error);
			writeFile(tmp.path / retailName / (retailName + ".map"), bytes);
			writeFile(tmp.path / retailName / "map.ini", bytesOf("NoSuchBlock\nEnd\n"));
			REQUIRE_MESSAGE(IniSkirmishSetupSource::loadMapCache(archives, cache, &error, &scan), error);
			for (const MapCacheEntry &m : cache)
			{
				map = m.name == userEntry.name ? m : map;
			}
			CHECK(map.fileCRC != userEntry.fileCRC);
			CHECK(map.numPlayers == 8);
		}
		buildtest::Game game;
		startgolden::Spec human{ 0 }, computer{ 1 };
		human.tmpl = buildtest::templateIndex(*s, "FactionMen");
		computer.tmpl = buildtest::templateIndex(*s, "FactionMordor");
		REQUIRE(s->world->playerTemplates().getNthPlayerTemplate(human.tmpl) != nullptr);
		REQUIRE(s->world->playerTemplates().getNthPlayerTemplate(computer.tmpl) != nullptr);
		human.color = 0;
		computer.color = 1;
		human.start = 0;
		computer.start = 1;
		NewGameMessage message;
		message.game = startgolden::makeInfo({ human, computer });
		message.game.mapName = map.name;
		message.game.mapCRC = map.fileCRC;
		message.game.mapSize = map.fileSize;
		message.game.seed = 77;
		message.game.startingCash = 5000;
		REQUIRE_MESSAGE(NewGame::prepareNewGame(message, s->world->playerTemplates(), s->settings, cache, RandomAlgorithm::ZH_CarryChain, game.start, &error), error);
		game.source = std::make_unique<ArchiveW3DFileSource>(archives);
		game.assets = std::make_unique<WW3DAssetManager>(*game.source);
		game.live = std::make_unique<LiveGame>(*s->world, archives, *game.assets, s->options);
		LiveGame::Options o;
		o.start = &game.start;
		if (i == 2)
		{
			// edited after the setup was made: no game of other files than the setup's
			writeFile(tmp.path / retailName / "map.ini", bytesOf("NoSuchBlock\nEnd\n; edited\n"));
			LiveGame other(*s->world, archives, *game.assets, s->options);
			CHECK_FALSE(other.load(o, &error));
			CHECK(error == "the files of the user map '" + map.name + "' on this disk are not the ones this game was made with");
			writeFile(tmp.path / retailName / "map.ini", bytesOf("NoSuchBlock\nEnd\n"));
		}
		REQUIRE_MESSAGE(game.live->load(o, &error), error);
		CHECK(game.live->report().mapsFolder == (i == 0 ? "maps" : "userdata\\maps"));
		objects[i] = game.live->report().mapObjects;
		if (i == 2)
		{
			REQUIRE_FALSE(game.live->report().mapIniErrors.empty());
			CHECK(game.live->report().mapIniErrors.front().rfind("userdata\\maps\\" + retailName + "\\map.ini: ", 0) == 0);
			continue;
		}
		CHECK(game.live->report().mapIniErrors.empty());
		for (int frame = 0; frame < 600; ++frame)
		{
			game.live->advance(0.2);
			if (frame % 50 == 0)
			{
				hashes[i].push_back(game.live->logic().computeStateHash());
			}
		}
	}
	CHECK(objects[1] == objects[0]);
	CHECK(objects[2] != objects[0]);
	CHECK(hashes[1] == hashes[0]);
	CHECK(hashes[0].front() != hashes[0].back()); // the game ran
}
