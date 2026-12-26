// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
//
// Reader of Maps\MapCache.ini (the retail list of official maps and their metadata).
//   donor: ZH GameClient/MapUtil.cpp:372-430, 641-760 (MapCache::loadMapCache / parseMapCache and
//     the "MapCache <escaped name> ... END" block); spec maps-and-terrain.md 2.15.
//   corpus: RotWK 2.01's file lives in _patch201maps.big (wins over maps.big) and lists 122 maps.
//
// This is NOT the INI system (another lane owns engine/src/Common/INI*): the file has one block
// shape and a fixed key set, so it is read with a small dedicated scanner. Any block, key or
// value it does not recognise is an error.
//
// Block name escaping (ZH MapCache::getMapKey / map-name mangling): a character that is not
// alphanumeric is written as "_XX" (two hex digits), so "maps\a_b.map" is stored as
// "maps_5Ca_5Fb_2Emap". displayName/description are UTF-16LE strings escaped the same way.

#pragma once

#include "Common/MapObject.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

struct MapCacheEntry
{
	std::string name;        // unescaped, lower-cased, '\\' -> '/', e.g. "maps/camera_demo/camera_demo.map"
	std::string rawName;     // as written
	std::uint32_t fileSize = 0;
	std::uint32_t fileCRC = 0;
	std::int32_t timestampLo = 0;
	std::int32_t timestampHi = 0;
	bool isOfficial = false;
	bool isMultiplayer = false;
	bool isScenarioMP = false;
	std::int32_t numPlayers = 0;
	Coord3D extentMin, extentMax;
	bool hasInitialCamera = false;
	Coord3D initialCamera;
	std::u16string displayName;
	std::u16string description;
	std::map<int, std::map<std::string, std::string>> playerPositions; // scenario slot restrictions
	std::vector<Coord3D> techPositions;   // lane MODS-2: techPosition = X:.. Y:.. Z:.. (retail writer format; Edain's mapcache.ini)
	std::vector<Coord3D> supplyPositions; // supplyPosition = X:.. Y:.. Z:..
	std::map<int, Coord3D> startPositions; // Player_N_Start, keyed by N (1-based)
	std::uint32_t mapFileCRC = 0; // a user map's: the CRC of its .map alone, which a retail setup states (fileCRC is UserMapCache::contentCRC)
	bool isUserMap = false; // issue #627 (S-5160): the block is the user maps folder's (UserMapCache::scan), not maps\\mapcache.ini's
};

namespace MapCache
{
// Parses the whole file. Returns false + *error on the first unrecognised construct.
// bfme1 (community PR #36): BFME1 data's mapcache.ini (its PlayerPosition blocks)
bool parse(const std::string &text, std::vector<MapCacheEntry> &out, std::string *error, bool bfme1 = false);

// Startup contract, separate from cache syntax: contiguous finite Player_1..N_Start, N in 1..16.
bool validateStartPositions(const MapCacheEntry &map, std::string *error);

// One map waypoint, read the way BFME2's start code reads them (placeNetworkBuildingsForPlayer, open-bfme-2 GameLogic.cpp, WB VA 0x00CFABB0;
// the start-spot distances, GameLogicInit.cpp): only "Player_%d_Start" for 1..map.numPlayers is looked up, so any other name (Edain's
// "Player_y_Start", a Player_2_Start on a map whose shipped mapcache.ini lists one player) is skipped. A second copy of a used start replaces
// the first (lane EDAINMAPS-3: RW 0x628C29 answers the last such waypoint of the map file; pass the waypoints in file order).
bool addStartWaypoint(MapCacheEntry &map, const std::string &name, const Coord3D &location, std::string *error);

// "maps_5Ccamera_5Fdemo_5Ccamera_5Fdemo_2Emap" -> bytes with every "_XX" replaced by the byte XX.
std::string unescape(const std::string &escaped);
} // namespace MapCache
