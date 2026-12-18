// OpenBFME unit tests (lane MODULES-1): the module coverage of the runtime registry.
//
// The registry is built the way RetailObjectWorld builds it (ModuleFactory::init, the typed draw data, the horde contain data, LogicModules::registerAll).
// Each of the binary's 329 classes is then one of:
//   * ported: a runtime class is bound (ModuleFactory::bindModuleProc);
//   * base AI: an AI module class bound to the base AIUpdateInterface runtime, its own behaviour not ported (stop S-222);
//   * parsed only: the data is typed (its fields are parsed) but the runtime is the explicit UnportedModule (stop S-140);
//   * missing: raw data and the UnportedModule.
// Every class's status is pinned in tests/data/module_status.tsv, so a change that ports a class edits that class's row on purpose. With OPENBFME_MODULE_COVERAGE_OUT set, the test also writes the per-class
// table that tools/rw_object_model/module_coverage.py joins with the census into workspace/rebuild/specs/module-coverage.md.

#include "doctest.h"

#include "ObjectTestUtil.h"
#include "RetailTestMount.h"

#include "GameClient/MapHordeSpawn.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DDrawModules.h"
#include "GameLogic/Module/LogicModules.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <string>
#include <typeinfo>
#include <vector>

namespace
{
struct CoverageWorld : objtest::World
{
	CoverageWorld()
	{
		W3DDrawModules::registerTypedDrawModuleData(modules);
		MapHordeSpawn::bindHordeContainData(modules);
		LogicModules::registerAll(modules);
	}
};

const char *const kTypeNames[] = { "Behavior", "Draw", "ClientUpdate", "ClientBehavior" };

struct Counts
{
	int ported = 0, baseAi = 0, parsedOnly = 0, missing = 0;
};

std::string statusOf(const ModuleFactory::ModuleTemplate &mt, const std::type_info &baseAiProc)
{
	if (mt.portedModule)
	{
		// every AI class without a runtime of its own shares the lambda of AIUpdateInterface::registerClasses; HordeAIUpdate shares it but is ported there
		if (mt.isAiModuleData && mt.name != "AIUpdateInterface" && mt.name != "HordeAIUpdate" && mt.newModule.target_type() == baseAiProc)
		{
			return "base-ai";
		}
		return "ported";
	}
	return mt.typed ? "parsed-only" : "missing";
}
} // namespace

TEST_CASE("module coverage: every registry class is ported, base AI, parsed only or missing, as pinned per class (S-140)")
{
	CoverageWorld w;
	const ModuleFactory::ModuleTemplate *ai = w.modules.findModuleTemplate("AIUpdateInterface", MODULETYPE_BEHAVIOR);
	REQUIRE(ai);
	REQUIRE(ai->portedModule);
	const std::type_info &baseAiProc = ai->newModule.target_type();

	Counts c;
	std::vector<std::string> rows;
	std::string table = "class\ttype\tstatus\ttyped\tai\tdrawkind\n";
	// the registry golden's class order
	std::vector<std::pair<std::string, int>> classes;
	for (const RwClass &cls : RwBinaryData::embedded().classes)
	{
		classes.emplace_back(cls.name, cls.type);
	}
	int seen = 0;
	for (const auto &cls : classes)
	{
		const ModuleFactory::ModuleTemplate *mt = w.modules.findModuleTemplate(cls.first, (ModuleType)cls.second);
		REQUIRE(mt);
		if (table.find("\n" + cls.first + "\t" + kTypeNames[cls.second] + "\t") != std::string::npos) // a class listed once per (name, type)
		{
			continue; // WeaponBonusUpgrade: two sites, one class
		}
		++seen;
		const std::string status = statusOf(*mt, baseAiProc);
		// a draw class is drawn by the W3D draw runtime (GameClient), not by a bound module proc: its kind (W3DDrawKind) goes into the table
		const W3DDrawClassInfo *draw = cls.second == MODULETYPE_DRAW ? W3DDrawModules::find(cls.first) : nullptr;
		const std::string drawKind = draw ? std::to_string((int)draw->kind) : "-";
		c.ported += status == "ported";
		c.baseAi += status == "base-ai";
		c.parsedOnly += status == "parsed-only";
		c.missing += status == "missing";
		rows.push_back(cls.first + "\t" + kTypeNames[cls.second] + "\t" + status);
		table += cls.first + "\t" + kTypeNames[cls.second] + "\t" + status + "\t" + (mt->typed ? "1" : "0") + "\t" + (mt->isAiModuleData ? "1" : "0") + "\t" + drawKind + "\n";
	}
	CHECK(seen == 329);
	CHECK(c.ported + c.baseAi + c.parsedOnly + c.missing == 329);
	CHECK((int)w.modules.portedModuleCount() == c.ported + c.baseAi);
	MESSAGE("module coverage: ported " << c.ported << ", base AI " << c.baseAi << ", parsed only " << c.parsedOnly << ", missing " << c.missing);

	// the pins: one row per class, sorted by name, so a change that ports a class moves that class's row and no shared number
	std::sort(rows.begin(), rows.end());
	std::ifstream in(retailtest::dataDir() + "/module_status.tsv", std::ios::binary);
	REQUIRE(in);
	std::vector<std::string> pinned;
	for (std::string line; std::getline(in, line);)
	{
		// A blank line stands between two rows: git can then merge changes to neighbouring rows.
		if (!line.empty())
		{
			pinned.push_back(line);
		}
	}
	for (const std::string &row : rows)
	{
		CHECK_MESSAGE(std::binary_search(pinned.begin(), pinned.end(), row), "tests/data/module_status.tsv does not hold this build's row: " << row);
	}
	CHECK(pinned == rows);

	if (const char *out = std::getenv("OPENBFME_MODULE_COVERAGE_OUT"))
	{
		std::ofstream f(out, std::ios::binary);
		REQUIRE(f);
		f << table;
	}
}
