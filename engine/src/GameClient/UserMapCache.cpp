// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
// See GameClient/UserMapCache.h (issue #627 part 1, stop S-5160).

#include "GameClient/UserMapCache.h"

#include "Common/ArchiveFileSystem.h"
#include "Common/AsciiString.h"
#include "Common/PathIO.h"
#include "GameClient/MapUtil.h"
#include "GameNetwork/GameInfo.h"
#include "Libraries/file/TextFile.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <map>

namespace
{
namespace stdfs = std::filesystem;

constexpr float kMapXYFactor = 10.0f; // ZH MAP_XY_FACTOR, getExtent's cell size

std::u16string asciiToU16(const std::string &s)
{
	return std::u16string(s.begin(), s.end());
}

bool isMapFile(const stdfs::path &path)
{
	return AsciiStringUtil::compareNoCase(path.extension().u8string(), ".map") == 0;
}
} // namespace

namespace UserMapCache
{

std::uint32_t fileCRC(const std::uint8_t *bytes, std::size_t size, std::uint32_t crc)
{
	for (std::size_t i = 0; i < size; ++i)
	{
		const std::uint32_t hibit = crc >> 31; // ZH CRC::addCRC: the bit shifted out goes back in at the bottom
		crc = (crc << 1) + bytes[i] + hibit;
	}
	return crc;
}

bool contentCRC(ArchiveFileSystem &fs, const std::string &mapPath, const std::vector<std::uint8_t> &mapBytes, std::uint32_t &out, std::string *error)
{
	std::uint32_t crc = fileCRC(mapBytes.data(), mapBytes.size());
	const std::string onDisk = fs.findLocalFile(mapPath); // the map may be named by its portable path
	const stdfs::path folder = PathIO::native(onDisk.empty() ? mapPath : onDisk).parent_path();
	std::vector<std::string> names;
	std::error_code ec;
	for (stdfs::directory_iterator it(folder, ec), last; !ec && it != last; it.increment(ec))
	{
		std::error_code fileEc;
		const std::string extension = keyOf(it->path().extension().u8string());
		if (it->is_regular_file(fileEc) && !PathIO::isMacOSMetadataFile(it->path()) && (extension == ".ini" || extension == ".inc" || extension == ".lua" || extension == ".xml"))
		{
			names.push_back(it->path().filename().u8string());
		}
	}
	if (ec)
	{
		if (error)
		{
			*error = "cannot list the map's folder: " + ec.message();
		}
		return false;
	}
	std::sort(names.begin(), names.end(), [](const std::string &a, const std::string &b) { return keyOf(a) < keyOf(b); });
	const std::string base = mapPath.substr(0, mapPath.find_last_of("/\\") + 1);
	const std::string portable = portableKeyOf(fs.localFolder(), mapPath); // the same on every machine
	const std::string portableBase = portable.substr(0, portable.rfind('/') + 1);
	std::map<std::string, std::vector<std::uint8_t>> included; // by portable name
	for (std::size_t i = 0; i < names.size(); ++i)
	{
		const std::string &name = names[i];
		if (i > 0 && keyOf(names[i - 1]) == keyOf(name))
		{
			if (error)
			{
				*error = names[i - 1] + " and " + name + " beside the map differ in case only";
			}
			return false;
		}
		std::vector<std::uint8_t> bytes;
		std::string readError;
		if (!fs.readFile(base + name, bytes, &readError))
		{
			if (error)
			{
				*error = name + " beside the map cannot be read: " + readError;
			}
			return false;
		}
		const std::string key = keyOf(name);
		crc = fileCRC((const std::uint8_t *)key.data(), key.size(), crc); // a renamed file counts too
		crc = fileCRC(bytes.data(), bytes.size(), crc);
		if (key.size() > 4 && key.compare(key.size() - 4, 4, ".ini") == 0 && !portableBase.empty())
		{
			// the files its #include lines name, as the game reads them; the archives' are counted by the profile identity, the ones beside the map here
			TextFile text;
			std::string ignored; // an #include that cannot be read stops the game's own parse at the same place
			std::string opened = portableBase + key;
			std::replace(opened.begin(), opened.end(), '/', '\\'); // as RetailObjectWorld::applyMapIni names it: an #include is resolved from the last backslash
			text.parseBytes(opened, bytes, [&](const std::string &path, std::vector<std::uint8_t> &includeBytes, std::string *includeError) {
				if (!fs.readFile(path, includeBytes, includeError))
				{
					return false;
				}
				const std::string includeKey = keyOf(path);
				const bool beside = includeKey.compare(0, portableBase.size(), portableBase) == 0 &&
					std::any_of(names.begin(), names.end(), [&](const std::string &n) { return keyOf(n) == includeKey.substr(portableBase.size()); });
				if (!beside && fs.getArchiveFilenameForFile(path).empty() && !fs.findLocalFile(path).empty())
				{
					included[includeKey] = includeBytes;
				}
				return true;
			}, &ignored);
		}
	}
	for (const auto &[key, bytes] : included)
	{
		crc = fileCRC((const std::uint8_t *)key.data(), key.size(), crc);
		crc = fileCRC(bytes.data(), bytes.size(), crc);
	}
	out = crc;
	return true;
}

void stateMapFiles(const std::vector<MapCacheEntry> &maps, SkirmishGameInfo &info)
{
	if (info.mapCRC != 0 || info.mapSize != 0)
	{
		return;
	}
	const auto map = std::find_if(maps.begin(), maps.end(), [&](const MapCacheEntry &m) { return m.name == info.mapName; });
	if (map != maps.end() && map->isUserMap)
	{
		info.mapCRC = map->fileCRC;
		info.mapSize = map->fileSize;
	}
}

std::string keyOf(const std::string &path)
{
	std::string out = path;
	for (char &c : out)
	{
		c = c == '\\' ? '/' : (char)std::tolower((unsigned char)c);
	}
	return out;
}

std::string portableKeyOf(const std::string &folder, const std::string &path)
{
	const std::string portable = ArchiveFileSystem::kPortableLocalFolder;
	const std::string key = keyOf(path);
	auto below = [&](std::size_t prefix) {
		// a MapCache.ini may say anything here: nothing below the folder, or a step out of it, names no user map (ArchiveFileSystem::findLocalFile)
		const std::string rest = "/" + key.substr(prefix) + "/";
		return rest == "//" || rest.find("/../") != std::string::npos || rest.find("/./") != std::string::npos || rest.find(':') != std::string::npos
			? std::string()
			: portable + key.substr(prefix);
	};
	if (key.compare(0, portable.size(), portable) == 0)
	{
		return below(portable.size());
	}
	std::string under = keyOf(folder);
	while (!under.empty() && under.back() == '/')
	{
		under.pop_back();
	}
	under += '/';
	return key.compare(0, under.size(), under) == 0 ? below(under.size()) : std::string();
}

std::string keptMapKey(const std::string &folder, const std::string &kept)
{
	const std::string portable = folder.empty() ? std::string() : portableKeyOf(folder, kept);
	return portable.empty() ? keyOf(kept) : portable;
}

bool listMapFiles(const std::string &folder, std::vector<std::string> &maps, std::vector<std::string> *misplaced, std::string *error)
{
	maps.clear();
	const stdfs::path root = PathIO::native(folder);
	std::error_code ec;
	if (!stdfs::is_directory(root, ec))
	{
		return true; // ZH createDirectory's empty folder: no user maps
	}
	std::string base = folder;
	while (!base.empty() && (base.back() == '\\' || base.back() == '/'))
	{
		base.pop_back();
	}
	std::vector<std::string> found;
	stdfs::recursive_directory_iterator it(root, stdfs::directory_options::skip_permission_denied, ec), last;
	for (; !ec && it != last; it.increment(ec))
	{
		std::error_code fileEc;
		if (!it->is_regular_file(fileEc) || !isMapFile(it->path()))
		{
			continue;
		}
		const std::string relative = it->path().lexically_relative(root).generic_u8string();
		const std::string path = base + "/" + relative;
		// ZH loadUserMaps: the path must end with <name>\<name>.map, the file's own name without ".map" being the folder's
		const std::string stem = it->path().stem().u8string();
		const std::string parent = it->path().parent_path() == root ? std::string() : it->path().parent_path().filename().u8string();
		if (parent.empty() || AsciiStringUtil::compareNoCase(stem, parent) != 0)
		{
			if (misplaced)
			{
				misplaced->push_back(path);
			}
			continue;
		}
		found.push_back(path);
	}
	if (ec)
	{
		if (error)
		{
			*error = "cannot list the user maps folder " + folder + ": " + ec.message();
		}
		return false;
	}
	// the directory walk has no set order; the list is in name order so every machine reads the maps the same way
	std::sort(found.begin(), found.end(), [](const std::string &a, const std::string &b) { return keyOf(a) < keyOf(b); });
	if (misplaced)
	{
		std::sort(misplaced->begin(), misplaced->end(), [](const std::string &a, const std::string &b) { return keyOf(a) < keyOf(b); });
	}
	maps = std::move(found);
	return true;
}

bool entryFromMap(const std::string &key, const std::vector<std::uint8_t> &bytes, MapCacheEntry &out, std::string *error)
{
	MapReadOptions options;
	options.strict = false; // ZH loadMap registers three chunks and skips every other one
	LoadedMap map;
	if (!MapReader::load(bytes, key, options, map, error))
	{
		return false;
	}
	if (!map.hasHeightMap)
	{
		if (error)
		{
			*error = "no HeightMapData chunk (ZH loadMap reads the map's size from it)";
		}
		return false;
	}
	out = MapCacheEntry();
	out.name = key;
	out.rawName = key;
	out.fileSize = (std::uint32_t)bytes.size();
	out.fileCRC = fileCRC(bytes.data(), bytes.size());
	out.isOfficial = false;

	// ZH ParseObjectDataChunk: (*m_waypoints)[name] = location, so a later waypoint of the same name replaces the earlier one
	std::map<std::string, Coord3D> waypoints;
	for (const MapObject &object : map.chunks.objects)
	{
		if (object.isWaypoint())
		{
			waypoints[object.getWaypointName()] = object.m_location;
		}
	}
	// ZH WaypointMap::update: InitialCameraPosition, then Player_1_Start .. up to the first one missing; at least one start spot
	auto camera = waypoints.find("InitialCameraPosition");
	if (camera != waypoints.end())
	{
		out.hasInitialCamera = true;
		out.initialCamera = camera->second;
	}
	int starts = 0;
	for (int i = 1; i <= MAX_SLOTS; ++i)
	{
		auto start = waypoints.find("Player_" + std::to_string(i) + "_Start");
		if (start == waypoints.end())
		{
			break;
		}
		out.startPositions[i] = start->second;
		++starts;
	}
	out.numPlayers = std::max(1, starts);
	out.isMultiplayer = out.numPlayers >= 2;

	// ZH getExtent: from the origin to the playable cells (the height map less its border on each side) times MAP_XY_FACTOR, z 0
	const int border = map.heightMap.getBorderSize();
	out.extentMax.x = (float)(map.heightMap.getXExtent() - 2 * border) * kMapXYFactor;
	out.extentMax.y = (float)(map.heightMap.getYExtent() - 2 * border) * kMapXYFactor;

	// ZH addMap: the WorldInfo "mapName" label, else the file's name (inference: RotWK keeps the label in displayName as "$" + label)
	bool exists = false;
	const std::string label = map.chunks.worldInfo.getAsciiString("mapName", &exists);
	if (exists && !label.empty())
	{
		out.displayName = asciiToU16("$" + label);
	}
	else
	{
		const std::size_t slash = key.rfind('/');
		out.displayName = asciiToU16(slash == std::string::npos ? key : key.substr(slash + 1));
	}
	return true;
}

std::string cacheFile(const std::string &folder)
{
	return folder + "\\MapCache.ini";
}

bool sameFiles(ArchiveFileSystem &fs, const std::string &name, std::uint32_t crc, std::uint32_t size, std::string *error)
{
	std::vector<std::uint8_t> bytes;
	std::uint32_t now = 0;
	if (!fs.readFile(name, bytes, error) || !contentCRC(fs, name, bytes, now, error))
	{
		return false;
	}
	if (now == crc && (std::uint32_t)bytes.size() == size)
	{
		return true;
	}
	if (error)
	{
		*error = "the files of the user map '" + name + "' on this disk are not the ones this game was made with";
	}
	return false;
}

bool hasUserMap(ArchiveFileSystem &fs, const std::vector<MapCacheEntry> &maps, const std::string &name, std::uint32_t crc, std::uint32_t size)
{
	return std::any_of(maps.begin(), maps.end(), [&](const MapCacheEntry &m) { return m.isUserMap && m.name == name && m.fileCRC == crc && m.fileSize == size; }) &&
		sameFiles(fs, name, crc, size, nullptr);
}

void scan(ArchiveFileSystem &fs, const std::string &folder, std::vector<MapCacheEntry> cachedBlocks, std::vector<MapCacheEntry> &out, Report &report)
{
	out.clear();
	report.folder = folder;
	std::vector<std::string> files, misplaced;
	std::string error;
	if (!listMapFiles(folder, files, &misplaced, &error))
	{
		report.problems.push_back(error);
	}
	for (const std::string &path : misplaced)
	{
		report.problems.push_back(path + ": not in a folder of its own name (ZH loadUserMaps lists only <name>\\<name>.map)");
	}
	// the folder's MapCache.ini may name its maps by their disk path (ZH writeCacheINI) or by the portable one
	std::vector<MapCacheEntry> blocks;
	for (MapCacheEntry &block : cachedBlocks)
	{
		const std::string key = portableKeyOf(folder, block.name);
		if (key.empty())
		{
			report.problems.push_back(cacheFile(folder) + ": " + block.name + " is not in the user maps folder (not listed)");
			continue;
		}
		block.name = key;
		block.rawName = key;
		blocks.push_back(std::move(block));
	}
	for (const std::string &path : files)
	{
		const std::string key = portableKeyOf(folder, path);
		std::error_code ec;
		if (const std::string opened = fs.findLocalFile(key); opened.empty() || !stdfs::equivalent(PathIO::native(opened), PathIO::native(path), ec))
		{
			report.problems.push_back(path + ": its name opens " + (opened.empty() ? std::string("no file") : opened) + " (names that differ in case only)");
			continue;
		}
		std::vector<std::uint8_t> bytes;
		if (!fs.readFile(path, bytes, &error))
		{
			report.problems.push_back(path + ": " + error);
			continue;
		}
		std::uint32_t crc = 0;
		if (!contentCRC(fs, path, bytes, crc, &error))
		{
			report.problems.push_back(path + ": " + error);
			continue;
		}
		const std::uint32_t mapFileCRC = fileCRC(bytes.data(), bytes.size());
		MapCacheEntry entry;
		if (!entryFromMap(key, bytes, entry, &error))
		{
			report.problems.push_back(path + ": " + error);
			continue;
		}
		entry.isUserMap = true;
		entry.fileCRC = crc;
		entry.mapFileCRC = mapFileCRC;
		// ZH addMap: the cached block stands when the size matches and its CRC is not 0; here for what the lists show, not for what the game goes by
		auto cached = std::find_if(blocks.begin(), blocks.end(), [&](const MapCacheEntry &e) { return e.name == key; });
		if (cached != blocks.end() && cached->fileSize == entry.fileSize && cached->fileCRC != 0)
		{
			entry.displayName = cached->displayName;
			entry.description = cached->description;
			entry.techPositions = cached->techPositions;
			entry.supplyPositions = cached->supplyPositions;
			++report.cached;
		}
		else
		{
			++report.rebuilt;
		}
		out.push_back(std::move(entry));
	}
	// ZH clearUnseenMaps: a cached block whose file is gone is dropped (it is not in `out`)
}

} // namespace UserMapCache
