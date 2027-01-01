// OpenBFME unit tests. GPL-3.0.
// Lanes PERF-1 / PERF-2: the parts of the benchmark scenarios (PerfScenarios.h) that test files beside test_perf1_bench.cpp start from.

#include "PerfScenarios.h"

namespace perf1
{
const std::vector<std::string> &fourFactions()
{
	static const std::vector<std::string> f = { "FactionMen", "FactionMordor", "FactionElves", "FactionIsengard" };
	return f;
}

// a world loaded the way hudtest::shared() and starttest::shared() load theirs, owned by the caller: no game has run on it (its name keys, stores and
// caches are the load's)
bool loadFreshWorld(hudtest::SharedWorld &w, GameLogicSettings &settings, std::string &error)
{
	w.mount = retailtest::pureMount();
	if (!w.mount || !w.mount->fs)
	{
		error = w.mount ? w.mount->error : "no retail mount";
		return false;
	}
	w.world = std::make_unique<RetailObjectWorld>(*w.mount->fs);
	if (!w.world->load(&error) || !MapObjectGameData::load(*w.mount->fs, w.options, &error) || !MapObjectGameData::loadPlayerTemplates(*w.mount->fs, w.options, &error) ||
		!MapCreationHooks::load(*w.mount->fs, w.options.creationScripts, &error) || !MouseSettings::load(*w.mount->fs, w.mouse, &error) ||
		!GameLogicSettingsLoader::load(*w.mount->fs, settings, &error))
	{
		return false;
	}
	w.metaEnv = std::make_unique<INIEnvironment>();
	w.metaEnv->fileSystem = w.mount->fs.get();
	w.meta.registerBlocks(*w.metaEnv);
	return w.meta.load(*w.metaEnv, "Data\\INI\\CommandMap.ini", &error) && w.meta.load(*w.metaEnv, "CommandMap.ini", &error);
}
} // namespace perf1
