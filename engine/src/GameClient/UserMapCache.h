// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
//
// UserMapCache (issue #627 part 1, stop S-5160): the user maps of the skirmish and multiplayer map lists. Client code: no simulation state.
//
// TARGET FACTS (RotWK game.dat, caveat S-001; GameClient/UserDataFolder.h):
//   * the user maps folder is MapCache::getUserMapDir (RW 0x70254F): the user data folder + "Maps";
//   * the scan is MapCache::updateCache (RW 0x706F1E) and the user folder's MapCache.ini (RW 0x706A71 / 0x704BDE). Their bodies are not read in this
//     change: what they do below is ZH's, not RotWK's.
//   * a MapCache.ini block is entered by INI::parseMapCacheDefinition (RW 0x93B9F0): not when its displayName is empty, nor when it is official and its
//     map file does not exist (IniSkirmishSetupSource::loadMapCache applies that to the user folder's MapCache.ini as to maps\mapcache.ini).
// DONOR FACTS (ZH GameClient/MapUtil.cpp):
//   * MapCache::updateCache: loadUserMaps, writeCacheINI(TRUE) when it changed something, then loadStandardMaps, whose maps\MapCache.ini blocks replace
//     a user block of the same name;
//   * MapCache::loadUserMaps: reads <user maps folder>\MapCache.ini, lists "*.map" under the folder and its subfolders (getFileListInDirectory, TRUE),
//     keeps a file only when its path ends with <name>\<name>.map (else DEBUG_CRASH "Found map ... in wrong spot"), adds each (addMap), then
//     clearUnseenMaps drops the blocks under the folder whose file it did not see (a block outside the folder stays);
//   * MapCache::addMap: a block of the same name with the same file size and a CRC that is not 0 is kept; else the map is read (loadMap: the
//     HeightMapData size, the WorldInfo dict, the ObjectsList waypoints) into a new block: fileSize, fileCRC (calcCRC: CRC::computeCRC over the file as
//     stored), isOfficial no, numPlayers (WaypointMap::update: Player_1_Start, Player_2_Start, .. up to the first missing, at least 1),
//     isMultiplayer (numPlayers >= 2), the start and InitialCameraPosition waypoints, extentMin 0 and extentMax the playable cells * MAP_XY_FACTOR
//     (getExtent), and the name: the map's own label (WorldInfo "mapName", fetched from its map.str) or, without one, the file's name.
// A MAP'S NAME (issue #627): a user map is named by its portable path, "userdata/maps/<name>/<name>.map", never by its path on this disk. The name goes
// into the game's setup, which the LAN and online lobbies send to every player, and the disk path holds the account's name. RETAIL sends the portable
// path too: GameState::realMapPathToPortableMapPath (RW 0x6DD947, BFME2 0x6DC833: a path under getUserMapDir becomes "UserData\Maps\" + the map's
// folder and file, lower case), called by GameInfoToAsciiString (RW 0x8023C1). DIFFERENCES: the port converts once, where the list is built, so no
// sender can forget it; a map in a deeper folder keeps its whole path below the folder (retail keeps the last folder only and could not open it).
// INFERENCE (RotWK not checked, no game files here):
//   * the block's displayName: RotWK's MapCache.ini keeps a label in displayName ("$Map:..."; ZH writes nameLookupTag instead), so a map with a
//     WorldInfo mapName gets "$" + that label, which SkirmishGameSetup::mapBaseDisplayName looks up in the map's map.str; without one it gets the
//     file's name, "<name>.map", as ZH shows it. The " (N)" ZH adds to the name is added by SkirmishGameSetup::mapDisplayName;
//   * the CRC is ZH's CRC::computeCRC (crc = rotl32(crc, 1) + byte); RotWK's map CRC is not checked.
// OpenBFME DIFFERENCES (stop S-5160): the folder is listed on disk here (getFileListInDirectory does not list the local folder yet); a block's CRC is
// contentCRC, also in a kept block; a kept block gives the map's names only: its start spots and size are read from the map file, since the random
// start positions go by them and another player's MapCache.ini may say something else of the same file; the MapCache.ini is
// read, never written (ZH's writeCacheINI); a rebuilt block has no techPosition / supplyPosition (ZH reads them from the objects' KindOf
// TECH_BUILDING / SUPPLY_SOURCE_ON_PREVIEW, which needs the object templates) and no timestamps (ZH stores them but never compares them); a map
// that cannot be read, or is in the wrong spot, is a named problem in the report instead of a debug crash or a thrown error.

#pragma once

#include "GameClient/MapCache.h"
#include "GameNetwork/GameInfo.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

class ArchiveFileSystem;

namespace UserMapCache
{

// What a scan did. Every map it could not list is in `problems`, by path, with the reason.
struct Report
{
	std::string folder;
	int cached = 0;  // maps named by a block of the user MapCache.ini for a map file of the same size (ZH addMap)
	int rebuilt = 0; // maps without such a block
	std::vector<std::string> problems;
};

// ZH CRC::computeCRC (Common/crc.cpp): every byte, crc = (crc << 1) + byte + the bit shifted out.
std::uint32_t fileCRC(const std::uint8_t *bytes, std::size_t size, std::uint32_t crc = 0);

// The CRC a user map's block carries: fileCRC over the map file, then over each other file of its folder a game reads (.ini, .inc, .lua, .xml), in name
// order, then over each file of the user maps folder that those .ini files #include from anywhere else (TextFile, as the game expands them). OpenBFME's
// own: ZH's covers the map file alone, but a changed map.ini changes the game as much, and no archive digest counts these files.
// False + *error when the folder or one of those files cannot be read, or two of them differ in case only: a CRC without it would pass a map whose
// files differ.
bool contentCRC(ArchiveFileSystem &fs, const std::string &mapPath, const std::vector<std::uint8_t> &mapBytes, std::uint32_t &out, std::string *error);

// A game started here without a lobby (a script's, map size and CRC 0): on a user map its setup gets those of `maps`, so that its replay and save state
// the files it was made with (NewGame refuses a setup without them).
void stateMapFiles(const std::vector<MapCacheEntry> &maps, SkirmishGameInfo &info);

// A map cache name: lower case, '\\' -> '/' (MapCacheEntry::name).
std::string keyOf(const std::string &path);

// The map cache name of a user map: `path` under `folder`, or already portable, as "userdata/maps/<rest>"; empty for any other path, one that steps out of
// the folder included.
std::string portableKeyOf(const std::string &folder, const std::string &path);

// Whether the user map `name` (portable) has the files of that size and contentCRC on disk now: the map list is read once, the files may change after it.
// False + *error with the reason otherwise.
bool sameFiles(ArchiveFileSystem &fs, const std::string &name, std::uint32_t crc, std::uint32_t size, std::string *error);

// Whether `maps` (the skirmish list's) has the user map of that name with the same files, and they are still on disk (sameFiles): ZH
// GameInfo::setMapCRC's look into the map cache; the answer to the host of a network game, LANAPI::Options::hasUserMap.
bool hasUserMap(ArchiveFileSystem &fs, const std::vector<MapCacheEntry> &maps, const std::string &name, std::uint32_t crc, std::uint32_t size);

// The map cache key of a map name a player's profile keeps ("Map", with '\\' separators). A build before the portable names wrote a user map's disk path
// there: it becomes the portable name when it lies in `folder` (which may be empty: no user maps).
std::string keptMapKey(const std::string &folder, const std::string &kept);

// The map files of a user maps folder on disk, <...>\<name>\<name>.map at any depth (ZH loadUserMaps), as "<folder>/<relative path>" in name order.
// A ".map" file in any other spot goes to *misplaced. False + *error when the folder cannot be listed (a missing folder lists nothing).
bool listMapFiles(const std::string &folder, std::vector<std::string> &maps, std::vector<std::string> *misplaced, std::string *error);

// ZH addMap's new block for the map file `bytes` (as stored) under the name `key`: false + *error when the map cannot be read.
bool entryFromMap(const std::string &key, const std::vector<std::uint8_t> &bytes, MapCacheEntry &out, std::string *error);

// The path of the folder's MapCache.ini (ZH loadUserMaps: "%s\\%s", the folder and m_mapCacheName).
std::string cacheFile(const std::string &folder);

// ZH loadUserMaps over the folder: `cachedBlocks` are the blocks of its MapCache.ini already entered (RW 0x93B9F0). Each map file is read through
// `fs` (its local folder, ArchiveFileSystem::setLocalFolder, is the user maps folder). `out` gets the blocks of the maps found, kept or rebuilt, each under
// its portable name and marked isUserMap. A cached block outside the folder is a problem and not listed: ZH clearUnseenMaps keeps it, but its map cannot
// be read here and its name is a disk path.
void scan(ArchiveFileSystem &fs, const std::string &folder, std::vector<MapCacheEntry> cachedBlocks, std::vector<MapCacheEntry> &out, Report &report);

} // namespace UserMapCache
