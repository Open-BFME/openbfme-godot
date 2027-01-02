// OpenBFME unit tests. GPL-3.0.
// Issue #627 part 1 (stop S-5160): the user maps folder's maps in the skirmish and multiplayer map lists (GameClient/UserMapCache.h, ZH
// MapCache::loadUserMaps / addMap). Generated maps in temporary folders, never game files.

#include "doctest.h"
#include "IniTestUtil.h"
#include "MapTestUtil.h"

#include "GameClient/GUI/Skirmish/IniSkirmishSetupSource.h"
#include "GameClient/GUI/Skirmish/SkirmishGameSetup.h"
#include "GameClient/GUI/Skirmish/WorldSkirmishSetupSource.h"
#include "GameClient/UserMapCache.h"
#include "GameClient/GUI/Skirmish/SkirmishGameRecord.h"
#include "GameEngineDevice/Win32Device/Common/Win32BIGFileSystem.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/RetailObjectWorld.h"
#include "GameNetwork/NetPacket.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace
{
namespace stdfs = std::filesystem;

// a fresh folder under the system's temporary folder, removed when the test ends
struct TempFolder
{
	stdfs::path path;
	TempFolder()
	{
		const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
		path = stdfs::temp_directory_path() / ("openbfme-usermaps-" + std::to_string(stamp));
		stdfs::create_directories(path);
	}
	~TempFolder()
	{
		std::error_code ec;
		stdfs::remove_all(path, ec);
	}
	std::string folder() const { return path.u8string(); }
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

struct Waypoint
{
	std::string name;
	Coord3D at;
};

// a map with a 20 x 20 height map and a border of 2 (16 x 16 playable cells), the waypoints given and, with a label, WorldInfo's mapName
maptest::Bytes mapBytes(const std::vector<Waypoint> &waypoints, const std::string &label)
{
	using namespace maptest;
	Toc toc;
	W heights;
	heights.i32(20).i32(20).i32(2).i32(1).i32(16).i32(16).i32(20 * 20).zeros(20 * 20 * 2);
	Bytes chunks = chunk(toc, "HeightMapData", 5, heights.b);
	D world(toc);
	world.i("weather", 0);
	if (!label.empty())
	{
		world.s("mapName", label);
	}
	chunks = cat(chunks, chunk(toc, "WorldInfo", 1, world.bytes()));
	Bytes objects;
	int id = 1;
	for (const Waypoint &w : waypoints)
	{
		D props(toc);
		props.i("waypointID", id++).s("waypointName", w.name);
		objects = cat(objects, chunk(toc, "Object", 3, W().f32(w.at.x).f32(w.at.y).f32(w.at.z).f32(0).i32(0).astr("*Waypoints/Waypoint").raw(props.bytes()).b));
	}
	chunks = cat(chunks, chunk(toc, "ObjectsList", 3, objects));
	return file(toc, chunks);
}

// one MapCache.ini block (MapCache.h's format: the name and the display name escaped as "_XX", the display name UTF-16LE)
std::string cacheBlock(const std::string &key, std::uint32_t size, std::uint32_t crc, const std::string &display)
{
	auto escape = [](const std::string &s, bool wide) {
		static const char *hex = "0123456789ABCDEF";
		std::string out;
		for (char c : s)
		{
			const unsigned char u = (unsigned char)c;
			out += std::isalnum(u) ? std::string(1, c) : std::string("_") + hex[u >> 4] + hex[u & 15];
			if (wide)
			{
				out += "_00";
			}
		}
		return out;
	};
	std::string b = "MapCache " + escape(key, false) + "\n  fileSize = " + std::to_string(size) + "\n  fileCRC = " + std::to_string(crc) +
		"\n  isOfficial = no\n  isMultiplayer = yes\n  numPlayers = 2\n";
	if (!display.empty())
	{
		b += "  displayName = " + escape(display, true) + "\n";
	}
	return b + "END\n";
}

class ListSource : public SkirmishSetupSource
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

TEST_CASE("user maps: the map CRC is ZH's CRC::computeCRC, a rotate-add of every byte")
{
	const std::uint8_t bytes[] = { 1, 2, 3 };
	CHECK(UserMapCache::fileCRC(bytes, 3) == 11u); // 0 -> 1 -> 4 -> 11
	const std::uint8_t zero = 0;
	CHECK(UserMapCache::fileCRC(&zero, 1, 0x80000000u) == 1u); // the top bit comes back in at the bottom
	CHECK(UserMapCache::fileCRC(bytes, 0) == 0u);
	CHECK(UserMapCache::keyOf("D:\\Data\\Maps\\My Map\\My Map.map") == "d:/data/maps/my map/my map.map");
}

TEST_CASE("user maps: the folder lists <name>\\<name>.map at any depth in name order; a map anywhere else is misplaced; no folder lists nothing")
{
	TempFolder tmp;
	writeFile(tmp.path / "Pack" / "Deep" / "Deep.MAP", bytesOf("x"));
	writeFile(tmp.path / "My Map" / "my map.map", bytesOf("x"));
	writeFile(tmp.path / "Loose.map", bytesOf("x"));
	writeFile(tmp.path / "Other" / "Wrong.map", bytesOf("x"));
	writeFile(tmp.path / "Other" / "Other.txt", bytesOf("x"));
	std::vector<std::string> maps, misplaced;
	std::string error;
	REQUIRE_MESSAGE(UserMapCache::listMapFiles(tmp.folder(), maps, &misplaced, &error), error);
	CHECK(maps == std::vector<std::string>{ tmp.folder() + "/My Map/my map.map", tmp.folder() + "/Pack/Deep/Deep.MAP" });
	CHECK(misplaced == std::vector<std::string>{ tmp.folder() + "/Loose.map", tmp.folder() + "/Other/Wrong.map" });

	REQUIRE(UserMapCache::listMapFiles((tmp.path / "none").u8string(), maps, nullptr, &error));
	CHECK(maps.empty());
}

TEST_CASE("user maps: a map file becomes a block as ZH addMap reads it (start spots, camera, extent, label or file name)")
{
	const std::vector<Waypoint> waypoints = { { "Player_1_Start", { 10, 20, 0 } }, { "InitialCameraPosition", { 80, 80, 0 } },
		{ "Player_2_Start", { 30, 40, 0 } }, { "Player_3_Start", { 50, 60, 0 } }, { "Player_2_Start", { 35, 45, 0 } }, { "Player_5_Start", { 1, 1, 0 } } };
	const maptest::Bytes bytes = mapBytes(waypoints, "MAP:Ford");
	MapCacheEntry e;
	std::string error;
	REQUIRE_MESSAGE(UserMapCache::entryFromMap("d:/maps/ford/ford.map", bytes, e, &error), error);
	CHECK(e.name == "d:/maps/ford/ford.map");
	CHECK(e.fileSize == (std::uint32_t)bytes.size());
	CHECK(e.fileCRC == UserMapCache::fileCRC(bytes.data(), bytes.size()));
	CHECK_FALSE(e.isOfficial);
	CHECK(e.numPlayers == 3); // Player_1 .. Player_3; Player_5 is after the first missing one
	CHECK(e.isMultiplayer);
	REQUIRE(e.startPositions.size() == 3);
	CHECK(e.startPositions.at(2).x == 35.0f); // the later waypoint of the same name
	CHECK(e.startPositions.at(2).y == 45.0f);
	CHECK(e.startPositions.at(3).x == 50.0f);
	CHECK(e.hasInitialCamera);
	CHECK(e.initialCamera.x == 80.0f);
	CHECK(e.extentMin.x == 0.0f);
	CHECK(e.extentMax.x == 160.0f); // (20 - 2 * 2) cells * 10
	CHECK(e.extentMax.y == 160.0f);
	CHECK(e.extentMax.z == 0.0f);
	CHECK(e.displayName == u"$MAP:Ford");

	MapCacheEntry solo;
	REQUIRE_MESSAGE(UserMapCache::entryFromMap("d:/maps/solo/solo.map", mapBytes({ { "Player_2_Start", { 1, 1, 0 } } }, ""), solo, &error), error);
	CHECK(solo.numPlayers == 1); // no Player_1_Start: at least one start spot
	CHECK_FALSE(solo.isMultiplayer);
	CHECK(solo.startPositions.empty());
	CHECK_FALSE(solo.hasInitialCamera);
	CHECK(solo.displayName == u"solo.map"); // no label: the file's name

	CHECK_FALSE(UserMapCache::entryFromMap("d:/maps/bad/bad.map", bytesOf("not a map"), solo, &error));
	CHECK_FALSE(error.empty());
}

TEST_CASE("user maps: the map cache adds the folder's maps, keeps a cached block of the same size, drops a gone one and names every problem")
{
	TempFolder tmp;
	const std::string folder = tmp.folder();
	const maptest::Bytes ford = mapBytes({ { "Player_1_Start", { 1, 1, 0 } }, { "Player_2_Start", { 2, 2, 0 } } }, "MAP:Ford");
	const maptest::Bytes hill = mapBytes({ { "Player_1_Start", { 1, 1, 0 } }, { "Player_2_Start", { 2, 2, 0 } }, { "Player_3_Start", { 3, 3, 0 } } }, "");
	writeFile(tmp.path / "Ford" / "Ford.map", ford);
	writeFile(tmp.path / "Hill" / "Hill.map", hill);
	writeFile(tmp.path / "Broken" / "Broken.map", bytesOf("not a map"));
	writeFile(tmp.path / "Stray.map", bytesOf("x"));
	const std::string fordKey = "userdata/maps/ford/ford.map";
	const std::string hillKey = "userdata/maps/hill/hill.map";
	// Ford's cached block (named by its disk path, as ZH writes it) matches its size; Hill's (named by the portable path) does not; Gone's map is not in
	// the folder; Elsewhere is outside it; NoName has no display name
	const std::string cache = cacheBlock(UserMapCache::keyOf(folder + "/Ford/Ford.map"), (std::uint32_t)ford.size(), 7, "$Cached:Ford") +
		cacheBlock(hillKey, 1, 7, "$Old:Hill") +
		cacheBlock(UserMapCache::keyOf(folder + "/Gone/Gone.map"), 1, 7, "$Gone") + cacheBlock("e:/elsewhere/x/x.map", 1, 7, "$Elsewhere") +
		cacheBlock("userdata/maps/../x/x.map", 1, 7, "$Out") + cacheBlock(UserMapCache::keyOf(folder + "/../y/y.map"), 1, 7, "$OutByDiskPath") +
		cacheBlock(UserMapCache::keyOf(folder + "/NoName/NoName.map"), 1, 7, "");
	writeFile(tmp.path / "MapCache.ini", bytesOf(cache));

	const std::string official = "MapCache maps_5Ca_5Ca_2Emap\n  isOfficial = no\n  isMultiplayer = yes\n  numPlayers = 2\n  displayName = A_00\nEND\n";
	Win32BIGFileSystem fs;
	fs.setDerivedFile("maps\\mapcache.ini", bytesOf(official), "test");
	std::vector<MapCacheEntry> maps;
	std::string error;
	// no local folder: maps\mapcache.ini only, as before
	REQUIRE_MESSAGE(IniSkirmishSetupSource::loadMapCache(fs, maps, &error), error);
	CHECK(maps.size() == 1);

	fs.setLocalFolder(folder);
	UserMapCache::Report report;
	REQUIRE_MESSAGE(IniSkirmishSetupSource::loadMapCache(fs, maps, &error, &report), error);
	REQUIRE(maps.size() == 3);
	CHECK(maps[0].name == "maps/a/a.map");
	CHECK_FALSE(maps[0].isUserMap);
	CHECK(maps[1].name == fordKey); // the cached block names it
	CHECK(maps[1].displayName == u"$Cached:Ford");
	CHECK(maps[1].fileCRC == UserMapCache::fileCRC(ford.data(), ford.size())); // OpenBFME: always the files' own (contentCRC)
	CHECK(maps[1].isUserMap);
	REQUIRE(maps[1].startPositions.size() == 2); // the block has none: the map file's
	CHECK(maps[1].startPositions.at(2).x == 2.0f);
	CHECK(maps[2].name == hillKey); // read again from its file
	CHECK(maps[2].displayName == u"hill.map");
	CHECK(maps[2].numPlayers == 3);
	CHECK(maps[2].fileCRC == UserMapCache::fileCRC(hill.data(), hill.size()));
	CHECK(maps[2].isUserMap);
	CHECK(report.folder == folder);
	CHECK(report.cached == 1);
	CHECK(report.rebuilt == 1);
	REQUIRE(report.problems.size() == 5);
	CHECK(report.problems[0] == folder + "/Stray.map: not in a folder of its own name (ZH loadUserMaps lists only <name>\\<name>.map)");
	CHECK(report.problems[1] == UserMapCache::cacheFile(folder) + ": e:/elsewhere/x/x.map is not in the user maps folder (not listed)");
	CHECK(report.problems[2] == UserMapCache::cacheFile(folder) + ": userdata/maps/../x/x.map is not in the user maps folder (not listed)");
	CHECK(report.problems[3] == UserMapCache::cacheFile(folder) + ": " + UserMapCache::keyOf(folder + "/../y/y.map") + " is not in the user maps folder (not listed)");
	CHECK(report.problems[4].rfind(folder + "/Broken/Broken.map: ", 0) == 0);

	// a MapCache.ini that does not parse is named; every map is then read from its file
	writeFile(tmp.path / "MapCache.ini", bytesOf("not a block\n"));
	report = UserMapCache::Report();
	REQUIRE_MESSAGE(IniSkirmishSetupSource::loadMapCache(fs, maps, &error, &report), error);
	REQUIRE(maps.size() == 3);
	CHECK(maps[1].displayName == u"$MAP:Ford");
	CHECK(report.cached == 0);
	CHECK(report.rebuilt == 2);
	REQUIRE(report.problems.size() == 3);
	CHECK(report.problems[0].rfind(UserMapCache::cacheFile(folder) + ": MapCache.ini line 1: ", 0) == 0);
}

TEST_CASE("user maps: a stale MapCache.ini block does not change what a game goes by: the start spots and players are the map file's")
{
	TempFolder tmp;
	const maptest::Bytes hill = mapBytes({ { "Player_1_Start", { 1, 1, 0 } }, { "Player_2_Start", { 2, 2, 0 } }, { "Player_3_Start", { 3, 3, 0 } } }, "");
	writeFile(tmp.path / "Hill" / "Hill.map", hill);
	Win32BIGFileSystem fs;
	fs.setLocalFolder(tmp.folder());
	const std::string key = "userdata/maps/hill/hill.map";
	std::vector<MapCacheEntry> own, other;
	UserMapCache::Report report;
	UserMapCache::scan(fs, tmp.folder(), {}, own, report);
	REQUIRE(own.size() == 1);
	MapCacheEntry stale;
	stale.name = key;
	stale.fileSize = (std::uint32_t)hill.size();
	stale.fileCRC = 7;
	stale.numPlayers = 2;
	stale.isMultiplayer = false;
	stale.startPositions[1] = { 9, 9, 0 };
	stale.startPositions[2] = { 8, 8, 0 };
	stale.displayName = u"Old hill";
	report = UserMapCache::Report();
	UserMapCache::scan(fs, tmp.folder(), { stale }, other, report);
	REQUIRE(other.size() == 1);
	CHECK(report.cached == 1);
	CHECK(other[0].displayName == u"Old hill");
	CHECK(other[0].fileCRC == own[0].fileCRC);
	CHECK(other[0].numPlayers == 3);
	CHECK(other[0].isMultiplayer);
	REQUIRE(other[0].startPositions.size() == 3);
	for (int i = 1; i <= 3; ++i)
	{
		CAPTURE(i);
		CHECK(other[0].startPositions.at(i).x == own[0].startPositions.at(i).x);
		CHECK(other[0].startPositions.at(i).y == own[0].startPositions.at(i).y);
	}
}

TEST_CASE("user maps: a map whose files changed after the list was read is not the one the list names")
{
	TempFolder tmp;
	writeFile(tmp.path / "Ford" / "Ford.map", mapBytes({ { "Player_1_Start", { 1, 1, 0 } }, { "Player_2_Start", { 2, 2, 0 } } }, ""));
	writeFile(tmp.path / "Ford" / "map.ini", bytesOf("; one\n"));
	Win32BIGFileSystem fs;
	fs.setLocalFolder(tmp.folder());
	std::vector<MapCacheEntry> maps;
	UserMapCache::Report report;
	UserMapCache::scan(fs, tmp.folder(), {}, maps, report);
	REQUIRE(maps.size() == 1);
	const std::string name = maps[0].name;
	const std::uint32_t crc = maps[0].fileCRC, size = maps[0].fileSize;
	std::string error;
	CHECK(UserMapCache::hasUserMap(fs, maps, name, crc, size));
	CHECK_MESSAGE(UserMapCache::sameFiles(fs, name, crc, size, &error), error);
	CHECK_FALSE(UserMapCache::hasUserMap(fs, maps, name, crc + 1, size));
	CHECK_FALSE(UserMapCache::sameFiles(fs, name, crc, size + 1, &error));
	writeFile(tmp.path / "Ford" / "map.ini", bytesOf("; two\n"));
	CHECK_FALSE(UserMapCache::hasUserMap(fs, maps, name, crc, size));
	CHECK_FALSE(UserMapCache::sameFiles(fs, name, crc, size, &error));
	CHECK(error == "the files of the user map '" + name + "' on this disk are not the ones this game was made with");
	writeFile(tmp.path / "Ford" / "map.ini", bytesOf("; one\n"));
	CHECK(UserMapCache::hasUserMap(fs, maps, name, crc, size));
	stdfs::remove_all(tmp.path / "Ford");
	CHECK_FALSE(UserMapCache::hasUserMap(fs, maps, name, crc, size));
}

// where the disk tells upper from lower case (Linux) two maps, or two files beside a map, may have one name for the game
TEST_CASE("user maps: names that differ in case only are a problem, not a map whose files are a matter of chance")
{
	TempFolder tmp;
	const maptest::Bytes first = mapBytes({ { "Player_1_Start", { 1, 1, 0 } }, { "Player_2_Start", { 2, 2, 0 } } }, "");
	const maptest::Bytes second = mapBytes({ { "Player_1_Start", { 1, 1, 0 } } }, "");
	writeFile(tmp.path / "Foo" / "Foo.map", first);
	writeFile(tmp.path / "foo" / "foo.map", second);
	writeFile(tmp.path / "Bar" / "Bar.map", first);
	writeFile(tmp.path / "Bar" / "map.ini", bytesOf("a"));
	writeFile(tmp.path / "Bar" / "Map.ini", bytesOf("b"));
	int entries = 0;
	for (const auto &e : stdfs::directory_iterator(tmp.path))
	{
		entries += e.is_directory() ? 1 : 0;
	}
	if (entries != 3)
	{
		MESSAGE("this disk does not tell upper from lower case");
		return;
	}
	Win32BIGFileSystem fs;
	fs.setLocalFolder(tmp.folder());
	std::vector<MapCacheEntry> maps;
	UserMapCache::Report report;
	UserMapCache::scan(fs, tmp.folder(), {}, maps, report);
	REQUIRE(maps.size() == 1);
	CHECK(maps[0].name == "userdata/maps/foo/foo.map");
	CHECK(maps[0].numPlayers == 1); // the file the name opens
	REQUIRE(report.problems.size() == 2);
	CHECK(report.problems[0].find("differ in case only") != std::string::npos);
	CHECK(report.problems[1].find("differ in case only") != std::string::npos);
}

TEST_CASE("user maps: the skirmish and multiplayer list shows a multiplayer user map with the official ones, not a one-player one")
{
	ListSource source;
	SkirmishFaction men;
	men.templateName = "FactionMen";
	men.side = "Men";
	men.playableSide = true;
	source.fac.push_back(men);
	SkirmishColor blue;
	blue.name = "ColorBlue";
	source.col.push_back(blue);
	auto entry = [](const std::string &name, const std::u16string &display, int players, bool user) {
		MapCacheEntry m;
		m.name = name;
		m.displayName = display;
		m.numPlayers = players;
		m.isMultiplayer = players >= 2;
		m.isUserMap = user;
		return m;
	};
	source.map.push_back(entry("maps/a/a.map", u"Alpha", 2, false));
	source.map.push_back(entry("userdata/maps/ford/ford.map", u"ford.map", 2, true));
	source.map.push_back(entry("userdata/maps/solo/solo.map", u"solo.map", 1, true));
	source.map.push_back(entry("d:/data/other/x/x.map", u"x.map", 2, false)); // neither official nor the user folder's
	SkirmishGameSetup setup(source, nullptr);
	CHECK(setup.listedMaps() == std::vector<int>{ 0, 1 });
	CHECK(setup.mapDisplayName(source.map[1], true) == u"ford.map (2)");
}

// RW 0x6DD947 (BFME2 0x6DC833) GameState::realMapPathToPortableMapPath: what a game's setup names a user map by
TEST_CASE("user maps: a user map is named by its portable path, never by its place on this disk")
{
	CHECK(UserMapCache::portableKeyOf("D:\\Some Data\\Maps", "d:/some data/maps/My Map/My Map.map") == "userdata/maps/my map/my map.map");
	CHECK(UserMapCache::portableKeyOf("/data/leaf/Maps/", "/data/leaf/Maps/Pack/Deep/Deep.map") == "userdata/maps/pack/deep/deep.map");
	CHECK(UserMapCache::portableKeyOf("/data/leaf/Maps", "UserData\\Maps\\My Map\\My Map.map") == "userdata/maps/my map/my map.map"); // already portable
	for (const char *none : { "userdata/maps/", "userdata/maps/../x/x.map", "UserData\\Maps\\a\\..\\..\\x.map", "userdata/maps/./x.map", "userdata/maps/d:/x/x.map",
			 "/data/leaf/Maps/../x/x.map", "\\data\\leaf\\maps\\a\\..\\..\\x.map", "/data/leaf/Maps/./x.map", "/data/leaf/Maps/d:/x/x.map" })
	{
		CAPTURE(none);
		CHECK(UserMapCache::portableKeyOf("/data/leaf/Maps", none).empty());
	}
	for (const char *none : { "/data/leaf/Maps/../x/x.map", "/data/leaf/Maps/./x/x.map", "/data/leaf/Maps/d:/x/x.map" })
	{
		CAPTURE(none);
		CHECK(UserMapCache::portableKeyOf("/data/leaf/Maps", none).empty());
	}
	CHECK(UserMapCache::portableKeyOf("/data/leaf/Maps", "/data/leaf/MapsAside/x/x.map").empty());
	CHECK(UserMapCache::portableKeyOf("/data/leaf/Maps", "/data/leaf/Maps/").empty());
	CHECK(UserMapCache::portableKeyOf("/data/leaf/Maps", "maps/a/a.map").empty());
	CHECK(UserMapCache::portableKeyOf("", "/a/a.map").empty()); // no folder: no path lies in it
}

TEST_CASE("user maps: the portable name opens the folder's file and steps nowhere else")
{
	TempFolder tmp;
	writeFile(tmp.path / "Maps" / "My Map" / "My Map.map", bytesOf("map"));
	writeFile(tmp.path / "Maps" / "My Map" / "map.str", bytesOf("text"));
	writeFile(tmp.path / "Options.ini", bytesOf("options"));
	Win32BIGFileSystem fs;
	CHECK_FALSE(fs.doesFileExist("userdata/maps/my map/my map.map")); // no local folder: nothing is read from disk
	fs.setLocalFolder((tmp.path / "Maps").u8string());
	std::vector<std::uint8_t> out;
	std::string error;
	REQUIRE_MESSAGE(fs.readFile("userdata/maps/my map/my map.map", out, &error), error);
	CHECK(out == bytesOf("map"));
	REQUIRE_MESSAGE(fs.readFile("UserData\\Maps\\My Map\\map.str", out, &error), error);
	CHECK(out == bytesOf("text"));
	CHECK_FALSE(fs.doesFileExist("userdata/maps/"));
	CHECK_FALSE(fs.doesFileExist("userdata/maps/my map"));
	CHECK_FALSE(fs.doesFileExist("userdata/maps/../options.ini"));
	CHECK_FALSE(fs.doesFileExist("userdata/options.ini"));
	CHECK_FALSE(fs.doesFileExist("maps/my map/my map.map"));
}

TEST_CASE("user maps: the setup sent to the other players and the game record name the map without the player's folder")
{
	TempFolder tmp;
	writeFile(tmp.path / "Ford" / "Ford.map", mapBytes({ { "Player_1_Start", { 1, 1, 0 } }, { "Player_2_Start", { 2, 2, 0 } } }, ""));
	Win32BIGFileSystem fs;
	fs.setDerivedFile("maps\\mapcache.ini", bytesOf("MapCache maps_5Ca_5Ca_2Emap\n  isOfficial = no\n  isMultiplayer = yes\n  numPlayers = 2\n  displayName = A_00\nEND\n"), "test");
	fs.setLocalFolder(tmp.folder());
	ListSource source;
	SkirmishFaction men;
	men.templateName = "FactionMen";
	men.side = "Men";
	men.playableSide = true;
	source.fac.push_back(men);
	SkirmishColor blue;
	blue.name = "ColorBlue";
	source.col.push_back(blue);
	std::string error;
	UserMapCache::Report report;
	REQUIRE_MESSAGE(IniSkirmishSetupSource::loadMapCache(fs, source.map, &error, &report), error);
	REQUIRE(source.map.size() == 2);
	SkirmishGameSetup setup(source, nullptr);
	REQUIRE(setup.listedMaps() == std::vector<int>{ 0, 1 });
	REQUIRE_MESSAGE(setup.init(u"Player", 1, source.map[1].name, &error), error);

	const std::string leaf = UserMapCache::keyOf(tmp.path.filename().u8string()); // the folder's own name stands for the account's
	NetByteWriter w;
	NetPacket::writeGameInfo(w, setup.info(), true, true);
	const std::string sent = UserMapCache::keyOf(std::string(w.data().begin(), w.data().end()));
	CHECK(sent.find("userdata/maps/ford/ford.map") != std::string::npos);
	CHECK(sent.find(leaf) == std::string::npos);
	const std::string record = SkirmishGameInfoToString(setup.info(), 0);
	CHECK(record.find("userdata\\maps\\ford\\ford.map;") != std::string::npos);
	CHECK(UserMapCache::keyOf(record).find(leaf) == std::string::npos);

	// a profile kept by a build before the portable names holds the disk path: the kept game still finds its map
	std::string kept = tmp.folder() + "/Ford/Ford.map";
	std::replace(kept.begin(), kept.end(), '/', '\\');
	SkirmishGameInfo old = setup.info();
	old.mapName = UserMapCache::keyOf(kept);
	CHECK_FALSE(setup.restoreSaved(old, UserMapCache::keyOf(kept), 2, &error));
	CHECK(UserMapCache::keptMapKey(tmp.folder(), kept) == "userdata/maps/ford/ford.map");
	REQUIRE_MESSAGE(setup.restoreSaved(old, UserMapCache::keptMapKey(tmp.folder(), kept), 2, &error), error);
	CHECK(setup.info().mapName == "userdata/maps/ford/ford.map");
	CHECK(UserMapCache::keptMapKey(tmp.folder(), "userdata\\maps\\ford\\ford.map") == "userdata/maps/ford/ford.map");
	CHECK(UserMapCache::keptMapKey(tmp.folder(), "maps\\Map A\\Map A.map") == "maps/map a/map a.map");
	CHECK(UserMapCache::keptMapKey("", "maps\\a\\a.map") == "maps/a/a.map");
}

TEST_CASE("user maps: the game's setup source names the folder its user maps were read from")
{
	TempFolder tmp;
	writeFile(tmp.path / "Ford" / "Ford.map", mapBytes({ { "Player_1_Start", { 1, 1, 0 } }, { "Player_2_Start", { 2, 2, 0 } } }, ""));
	Win32BIGFileSystem fs;
	fs.setDerivedFile("maps\\mapcache.ini", bytesOf("MapCache maps_5Ca_5Ca_2Emap\n  isOfficial = no\n  isMultiplayer = yes\n  numPlayers = 2\n  displayName = A_00\nEND\n"), "test");
	fs.setLocalFolder(tmp.folder());
	std::string error;
	initest::Fixture files; // the logic's data: no templates are needed here
	files.mount({ { "Data\\INI\\Default\\SoundEffects.ini", "AudioEvent DefaultSoundEffect\n Volume = 100\n Type = ui everyone\n Type = +DEFAULT\nEnd\n" },
		{ "Data\\INI\\Default\\SubsystemLegendExpansion1.ini", "LoadSubsystem TheThingFactory\n InitFile = Data\\INI\\SyntheticObjects.ini\nEnd\n" },
		{ "Data\\INI\\SyntheticObjects.ini", "" } });
	RetailObjectWorld world(files.fsys);
	REQUIRE_MESSAGE(world.load(&error), error);
	GameLogicSettings settings;
	settings.multiplayerColors.emplace_back();
	settings.multiplayerColors.back().name = "ColorBlue";
	WorldSkirmishSetupSource source;
	CHECK(source.userMapFolder().empty());
	REQUIRE_MESSAGE(source.load(world, settings, fs, &error), error);
	REQUIRE(source.maps().size() == 2);
	CHECK(source.userMapFolder() == tmp.folder());
	CHECK(UserMapCache::keptMapKey(source.userMapFolder(), tmp.folder() + "/Ford/Ford.map") == source.maps()[1].name);
}
