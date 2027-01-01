// OpenBFME unit tests. GPL-3.0.
// Lane PERF-1: the performance benchmarks of the simulation and the proof that the optimisations keep it identical. The benchmarks are measurements
// (skipped by default; run them with --no-skip):
//
//   openbfme_tests -tc="perf1 bench*" --no-skip
//
//   * "perf1 bench: big battle": MODULES-2's partition bench scenario (about 1080 objects: Gondor / Mordor hordes, heroes, attack trolls fighting on
//     map mp fall back 4p), every frame's state hash and the logic time per frame (OPENBFME_BENCH_FRAMES, default 400);
//   * "perf1 bench: 4-player skirmish": four medium computer players (Men, Mordor, Elves, Isengard, free for all) on map mp fall back 4p for
//     OPENBFME_BENCH_FRAMES frames (default 6000 = 20 game minutes at 5 logic frames per second);
//   * "perf1 bench: allied blob": the big battle's 24 Gondor hordes with no enemy, all sent to one point, for OPENBFME_BENCH_FRAMES frames (default
//     300): the soldiers overlap, so the contact pairs grow with the square of the crowd; it also prints the pairs per frame.
//
// Each prints the logic time (thread CPU: mean / p95 / p99 / max), the user instructions per frame and the chain of every frame's state hash; equal
// chains before and after a change prove the change kept every frame's state. OPENBFME_BENCH_HASHES=<prefix> writes the per-frame hashes to
// <prefix>.<scenario>.txt. SKIP without ROTWK_INSTALL / BFME2_INSTALL.

#include "doctest.h"

#include "HudTestUtil.h"
#include "PerfBenchUtil.h"
#include "PerfScenarios.h"
#include "StartTestUtil.h"

#include "Common/AsciiString.h"
#include "Common/NameKeyGenerator.h"
#include "Common/Player.h"
#include "Common/Thing/KindOfTokens.h"
#include "Common/PlayerList.h"
#include "Common/PlayerTemplate.h"
#include "GameClient/GUI/Skirmish/IniSkirmishSetupSource.h"
#include "GameClient/LiveGame.h"
#include "GameEngineDevice/Win32Device/Common/Win32BIGFileSystem.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/PhysicsBehavior.h"
#include "GameLogic/Module/SlavedUpdate.h"
#include "GameLogic/NewGame/NewGame.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SkirmishAI/SkirmishAIData.h"
#include "GameLogic/SkirmishAI/SkirmishAIManager.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"

#include <chrono>
#include <cstdint>
#include <stdexcept>
#include <cstdio>
#include <string>
#include <vector>

using namespace hudtest;

extern const char *const TheKindOfNames[];

TEST_CASE("perf1: KindOfTokens::indexOf (sorted lookup) returns what the scan of RW 0xDA0E68 in table order returns, for every name in any case")
{
	// the scan the lookup replaced: the first name equal under AsciiStringUtil::compareNoCase
	auto scan = [](const std::string &name) {
		for (int i = 0; TheKindOfNames[i]; ++i)
		{
			if (AsciiStringUtil::compareNoCase(name, TheKindOfNames[i]) == 0)
			{
				return i;
			}
		}
		return -1;
	};
	int names = 0;
	for (int i = 0; TheKindOfNames[i]; ++i, ++names)
	{
		const std::string upper = TheKindOfNames[i];
		std::string lower = upper, mixed = upper;
		AsciiStringUtil::toLower(lower);
		for (size_t k = 0; k < mixed.size(); k += 2)
		{
			mixed[k] = lower[k];
		}
		for (const std::string &n : { upper, lower, mixed, upper + "X", upper.substr(0, upper.size() - 1), "+" + upper })
		{
			INFO(n);
			CHECK(KindOfTokens::indexOf(n) == scan(n));
		}
	}
	CHECK(names > 200);
	for (const char *n : { "", "NONE", "horde", "Horde_", "ZZZZ", "\xff", "A", "_" })
	{
		INFO(n);
		CHECK(KindOfTokens::indexOf(n) == scan(n));
	}
}

namespace perf1
{
// the partition bench's battle (test_partition_bench.cpp): 24 Gondor and 24 Mordor hordes in rows facing each other around the middle of the map's
// objects, Aragorn and Boromir, four attack trolls; two settling frames, then every unit attacks the enemy facing it
// the mean position of the map's objects
void mapCentre(GameLogic &logic, float &cx, float &cy)
{
	float sx = 0.0f, sy = 0.0f;
	int n = 0;
	for (Object *o = logic.getFirstObject(); o; o = o->getNextObject())
	{
		sx += o->getPosition()->x;
		sy += o->getPosition()->y;
		++n;
	}
	REQUIRE(n > 0);
	cx = sx / (float)n;
	cy = sy / (float)n;
}

void setUpBigBattle(Rig &rig)
{
	GameLogic &logic = rig.logic();
	Player *enemy = rig.game->players().findPlayerWithName("Player_2");
	REQUIRE(enemy);
	float cx = 0.0f, cy = 0.0f;
	mapCentre(logic, cx, cy);
	const char *ours[] = { "GondorFighterHorde", "GondorFighterHorde", "GondorTowerShieldGuardHorde", "GondorArcherHorde" };
	const char *theirs[] = { "MordorFighterHorde", "MordorFighterHorde", "MordorFighterHorde", "MordorArcherHorde" };
	std::vector<Object *> good, evil;
	const int rows = 4, cols = 6;
	for (int r = 0; r < rows; ++r)
	{
		for (int c = 0; c < cols; ++c)
		{
			const float y = cy + ((float)c - (cols - 1) * 0.5f) * 90.0f;
			good.push_back(rig.make(ours[(r + c) % 4], cx - 260.0f - 90.0f * (float)r, y));
			evil.push_back(rig.make(theirs[(r + c) % 4], cx + 260.0f + 90.0f * (float)r, y, enemy));
		}
	}
	good.push_back(rig.make("GondorAragorn", cx - 200.0f, cy));
	good.push_back(rig.make("GondorBoromir", cx - 200.0f, cy + 60.0f));
	for (int i = 0; i < 4; ++i)
	{
		evil.push_back(rig.make("MordorAttackTroll", cx + 200.0f, cy + ((float)i - 1.5f) * 120.0f, enemy));
	}
	logic.runLogicFrame();
	logic.runLogicFrame();
	for (size_t i = 0; i < good.size(); ++i)
	{
		if (AIUpdateInterface *ai = good[i]->getAIUpdateInterface())
		{
			ai->aiAttackObject(evil[i % evil.size()], CMD_FROM_PLAYER);
		}
	}
	for (size_t i = 0; i < evil.size(); ++i)
	{
		if (AIUpdateInterface *ai = evil[i]->getAIUpdateInterface())
		{
			ai->aiAttackObject(good[i % good.size()], CMD_FROM_PLAYER);
		}
	}
}

size_t countObjects(GameLogic &logic)
{
	size_t n = 0;
	for (Object *o = logic.getFirstObject(); o; o = o->getNextObject())
	{
		++n;
	}
	return n;
}

void report(const char *scenario, const std::vector<double> &ms, long long instructions, const std::vector<std::uint32_t> &hashes, size_t objectsStart,
	size_t objectsEnd)
{
	const perfbench::FrameStats s = perfbench::stats(ms);
	std::printf("  info: perf1 %s: %zu frames, %zu objects at the start, %zu at the end; logic (thread CPU) mean %.3f ms, p95 %.3f ms, p99 %.3f ms, max %.3f ms "
	            "(frame %d); %.2f M user instructions per frame; final state hash %08x, hash chain %08x\n",
		scenario, ms.size(), objectsStart, objectsEnd, s.mean, s.p95, s.p99, s.max, s.worstFrame, instructions >= 0 ? (double)instructions / (double)ms.size() / 1.0e6 : -1.0,
		hashes.empty() ? 0u : (unsigned)hashes.back(), (unsigned)perfbench::chain(hashes));
	perfbench::writeHashes(scenario, hashes);
}

// the big battle's 24 Gondor hordes on their own (no enemy), two settling frames, then every horde ordered to the same point: the armies pile up there
// and the allied soldiers overlap (S-781), so the contact pairs grow with the square of the crowd
void setUpAlliedBlob(Rig &rig, std::vector<Object *> &hordes)
{
	GameLogic &logic = rig.logic();
	float cx = 0.0f, cy = 0.0f;
	mapCentre(logic, cx, cy);
	const char *ours[] = { "GondorFighterHorde", "GondorFighterHorde", "GondorTowerShieldGuardHorde", "GondorArcherHorde" };
	const int rows = 4, cols = 6;
	for (int r = 0; r < rows; ++r)
	{
		for (int c = 0; c < cols; ++c)
		{
			const float y = cy + ((float)c - (cols - 1) * 0.5f) * 90.0f;
			hordes.push_back(rig.make(ours[(r + c) % 4], cx - 260.0f - 90.0f * (float)r, y));
		}
	}
	logic.runLogicFrame();
	logic.runLogicFrame();
	const Coord3D goal{ cx - 100.0f, cy, 0.0f };
	for (Object *h : hordes)
	{
		REQUIRE(h->getAIUpdateInterface());
		h->getAIUpdateInterface()->aiMoveToPosition(goal, CMD_FROM_PLAYER);
	}
}

// the allied blob on world `sh` for `frames` logic frames; `pairs` (if set) gets each frame's contact pair count
void runAlliedBlob(SharedWorld &sh, int frames, Run &out, std::vector<unsigned long long> *pairs = nullptr)
{
	auto scope = sh.world->enterContext();
	Rig rig(sh);
	GameLogic &logic = rig.logic();
	std::vector<Object *> hordes;
	setUpAlliedBlob(rig, hordes);
	out.objectsStart = countObjects(logic);
	out.ms.reserve((size_t)frames);
	out.hashes.reserve((size_t)frames);
	perfbench::InstructionCounter counter;
	long long instructions = 0;
	for (int f = 0; f < frames; ++f)
	{
		const long long i0 = counter.read();
		const double t0 = perfbench::nowMs();
		logic.runLogicFrame();
		out.ms.push_back(perfbench::nowMs() - t0);
		instructions += counter.read() - i0;
		out.hashes.push_back(logic.computeStateHash());
		if (pairs)
		{
			pairs->push_back(rig.game->ai().collisionPairsLastFrame());
		}
	}
	out.instructions = counter.fd >= 0 ? instructions : -1;
	out.objectsEnd = countObjects(logic);
}

int playerTemplateIndex(const PlayerTemplateStore &store, const std::string &name)
{
	for (int i = 0; i < store.getPlayerTemplateCount(); ++i)
	{
		if (store.getNthPlayerTemplate(i)->getName() == name)
		{
			return i;
		}
	}
	return -1;
}
} // namespace perf1

namespace perf1
{
// the big battle on world `sh` for `frames` logic frames
void runBigBattle(SharedWorld &sh, int frames, Run &out)
{
	auto scope = sh.world->enterContext();
	Rig rig(sh);
	GameLogic &logic = rig.logic();
	setUpBigBattle(rig);
	out.objectsStart = countObjects(logic);
	out.ms.reserve((size_t)frames);
	out.hashes.reserve((size_t)frames);
	perfbench::InstructionCounter counter;
	long long instructions = 0;
	for (int f = 0; f < frames; ++f)
	{
		const long long i0 = counter.read();
		const double t0 = perfbench::nowMs();
		logic.runLogicFrame();
		out.ms.push_back(perfbench::nowMs() - t0);
		instructions += counter.read() - i0;
		out.hashes.push_back(logic.computeStateHash());
	}
	out.instructions = counter.fd >= 0 ? instructions : -1;
	out.objectsEnd = countObjects(logic);
}

// OPENBFME_BENCH_BREAKDOWN=<n>: after the n-th frame of the skirmish, the state hash by section and by object (diff two runs to find what diverged)
void printBreakdown(const GameLogic &logic)
{
	std::vector<GameLogic::StateHashSection> sections;
	std::vector<GameLogic::ObjectStateHash> objects;
	const std::uint32_t total = logic.computeStateHashBreakdown(sections, &objects);
	std::printf("  breakdown frame %u total %08x\n", (unsigned)logic.getFrame(), (unsigned)total);
	for (const GameLogic::StateHashSection &sec : sections)
	{
		std::printf("  section %-32s %08x\n", sec.name.c_str(), (unsigned)sec.value);
	}
	for (const GameLogic::ObjectStateHash &o : objects)
	{
		std::printf("  object %u %-40s %08x\n", (unsigned)o.id, o.templateName.c_str(), (unsigned)o.value);
	}
}

// a skirmish of medium computer players (`factions`, start positions 0.., free for all) on map mp fall back 4p (seed 7) for `frames` logic frames
void runAISkirmish(ArchiveFileSystem &fs, RetailObjectWorld &world, const MapObjectOptions &options, const GameLogicSettings &settings,
	const std::vector<std::string> &factions, int frames, Run &out)
{
	auto scope = world.enterContext();
	std::vector<MapCacheEntry> cache;
	std::string error;
	REQUIRE_MESSAGE(IniSkirmishSetupSource::loadMapCache(fs, cache, &error), error);
	NewGameMessage m;
	m.game.mapName = "maps/map mp fall back 4p/map mp fall back 4p.map";
	m.game.seed = 7;
	m.game.startingCash = 1500;
	for (size_t i = 0; i < factions.size(); ++i)
	{
		SkirmishGameSlot &slot = m.game.slots[i];
		slot.state = SLOT_MED_AI;
		slot.name = std::u16string(u"Player") + (char16_t)(u'0' + (int)i);
		slot.playerTemplate = playerTemplateIndex(world.playerTemplates(), factions[i]);
		REQUIRE(slot.playerTemplate >= 0);
		slot.startPos = (int)i;
		slot.color = (int)i;
		slot.teamNumber = (int)i;
	}
	NewGameStart start(RandomAlgorithm::ZH_CarryChain);
	REQUIRE_MESSAGE(NewGame::prepareNewGame(m, world.playerTemplates(), settings, cache, RandomAlgorithm::ZH_CarryChain, start, &error), error);
	ArchiveW3DFileSource source(fs);
	WW3DAssetManager assets(source);
	LiveGame game(world, fs, assets, options);
	LiveGame::Options o;
	o.start = &start;
	const auto loadStart = std::chrono::steady_clock::now();
	REQUIRE_MESSAGE(game.load(o, &error), error);
	out.loadMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - loadStart).count();
	GameLogic &logic = game.logic();
	out.objectsStart = out.peakObjects = countObjects(logic);
	out.ms.reserve((size_t)frames);
	out.hashes.reserve((size_t)frames);
	perfbench::InstructionCounter counter;
	long long instructions = 0;
	for (int f = 0; f < frames; ++f)
	{
		const unsigned before = logic.getFrame();
		const long long i0 = counter.read();
		const double t0 = perfbench::nowMs();
		const int ran = game.advance(0.2);
		const double t = perfbench::nowMs() - t0;
		instructions += counter.read() - i0;
		REQUIRE(ran == 1);
		REQUIRE(logic.getFrame() == before + 1u);
		out.ms.push_back(t);
		out.hashes.push_back(logic.computeStateHash());
		if (const char *at = std::getenv("OPENBFME_BENCH_BREAKDOWN"); at && std::atoi(at) == f + 1)
		{
			printBreakdown(logic);
		}
		if ((f % 100) == 0)
		{
			out.peakObjects = std::max(out.peakObjects, countObjects(logic));
		}
	}
	out.instructions = counter.fd >= 0 ? instructions : -1;
	out.objectsEnd = countObjects(logic);
}

// the stored per-frame hashes (tests/data/perf1/*.hashes: one hex value a line)
void storeHashes(const char *name, const std::vector<std::uint32_t> &hashes)
{
	const std::string path = std::string(OPENBFME_TEST_DATA_DIR) + "/perf1/" + name;
	FILE *f = std::fopen(path.c_str(), "w");
	REQUIRE_MESSAGE(f != nullptr, path);
	for (std::uint32_t h : hashes)
	{
		std::fprintf(f, "%08x\n", (unsigned)h);
	}
	std::fclose(f);
}

std::vector<std::uint32_t> readHashes(const char *name)
{
	std::vector<std::uint32_t> out;
	const std::string path = std::string(OPENBFME_TEST_DATA_DIR) + "/perf1/" + name;
	if (FILE *f = std::fopen(path.c_str(), "r"))
	{
		unsigned v = 0;
		while (std::fscanf(f, "%x", &v) == 1)
		{
			out.push_back((std::uint32_t)v);
		}
		std::fclose(f);
	}
	return out;
}

// the first frame whose hash differs from the reference (-1: none)
int firstDifference(const std::vector<std::uint32_t> &got, const std::vector<std::uint32_t> &want)
{
	for (size_t i = 0; i < got.size() || i < want.size(); ++i)
	{
		if (i >= got.size() || i >= want.size() || got[i] != want[i])
		{
			return (int)i;
		}
	}
	return -1;
}
} // namespace perf1

TEST_CASE("perf1 bench: big battle (the partition bench's armies) - logic time per frame and every frame's state hash" * doctest::skip())
{
	if (!haveWorld("perf1 bench: big battle"))
	{
		return;
	}
	perf1::Run run;
	perf1::runBigBattle(shared(), perfbench::envInt("OPENBFME_BENCH_FRAMES", 400), run);
	perf1::report("big battle", run.ms, run.instructions, run.hashes, run.objectsStart, run.objectsEnd);
	CHECK(run.objectsEnd < run.objectsStart); // the armies fought
}

TEST_CASE("perf1 bench: allied blob (24 hordes sent to one point) - logic time per frame, contact pairs and every frame's state hash" * doctest::skip())
{
	if (!haveWorld("perf1 bench: allied blob"))
	{
		return;
	}
	perf1::Run run;
	std::vector<unsigned long long> pairs;
	perf1::runAlliedBlob(shared(), perfbench::envInt("OPENBFME_BENCH_FRAMES", 300), run, &pairs);
	perf1::report("allied blob", run.ms, run.instructions, run.hashes, run.objectsStart, run.objectsEnd);
	unsigned long long peak = 0, total = 0;
	for (unsigned long long p : pairs)
	{
		peak = std::max(peak, p);
		total += p;
	}
	std::printf("  info: perf1 allied blob: contact pairs per frame mean %.0f, peak %llu, last %llu\n", pairs.empty() ? 0.0 : (double)total / (double)pairs.size(),
		peak, pairs.empty() ? 0ull : pairs.back());
	if (pairs.size() >= 2) // OPENBFME_BENCH_FRAMES=1 measures one frame: no growth to compare
	{
		CHECK(pairs.back() > pairs.front()); // tolerance: a measurement, not a port check; the hordes piled up (the counts move with any simulation change)
	}
}

TEST_CASE("perf1 bench: 4-player skirmish (medium computer players, 20 game minutes) - logic time per frame and every frame's state hash" * doctest::skip())
{
	OPENBFME_REQUIRE_START(s);
	perf1::Run run;
	perf1::runAISkirmish(*s->mount->fs, *s->world, s->options, s->settings, perf1::fourFactions(), perfbench::envInt("OPENBFME_BENCH_FRAMES", 6000), run);
	perf1::report("4-player skirmish", run.ms, run.instructions, run.hashes, run.objectsStart, run.objectsEnd);
	std::printf("  info: perf1 4-player skirmish: peak objects (sampled every 100 frames) %zu\n", run.peakObjects);
}

// The optimisations of lane PERF-1 (the KindOf lookup, the pathfind adapter's movement info, processCollisions' arrays, the animation lookup memo, the
// client-side ones) must not change a single frame. tests/data/perf1 holds every frame's state hash of both benchmark scenarios measured with the
// build WITHOUT them: archive-legacy-codebase 84035d1a (the last merge, MODULES-3 and END-1 included) plus the S-1080 fix of review r2 (the AI's unit
// name keys created at load), each scenario the first game on a freshly loaded world (`perf1 bench` in a fresh process, OPENBFME_BENCH_HASHES). A merge
// that changes the simulation re-measures them the same way (the merged tree with the PERF-1 source changes reverted, the key fix kept). Here both run on a world this test loads itself:
// the battle first, then a 2-player AI game (Mordor and Isengard: before the S-1080 fix it created their units' keys first and changed every later AI
// game), then the 4-player skirmish, which must hash as the first game of a fresh process did, frame for frame. A change that alters the
// simulation on purpose re-measures the files (and says why); an optimisation never does.
// pin: lane FIRINGTRACKER-1 re-measured all three (OPENBFME_PERF1_REGEN=1 on its tree, a Boat box): the FiringTracker's horde id and loop-sound stop frame
// and the FiringTrackerHelper's update schedule are hashed (from frame 0), and a weapon without ContinuousFireCoast keeps its shot count (PER_ATTACK
// pre-attack delays on the first shot only, RW 0x68C54E -> 0x8E2E12).
// Lane TARGET-1 re-measured both (OPENBFME_PERF1_REGEN=1 on its tree): RotWK's mood scan and target search change which enemy every unit picks and when
// it looks, and the new AI state and AIData rows are hashed. Community #73 (the formations centred on their hordes, RW 0x86C4EA) and #74 (the destination
// adjustment spiralling around the cell, RW 0x6FA2A4) re-measured both on the merged tree (OPENBFME_PERF1_REGEN=1); #73 alone differs from these from frame 0
// (the big battle) and frame 69 (the skirmish).
// Lane AIDATA-1 re-measured both (OPENBFME_PERF1_REGEN=1 on its tree): a horde running down a fleeing target sets RUNNING_DOWN_FROM_BEHIND on its members
// (RW 0x748650) with the goal's speed in the gap (RW 0x74AA69) and its riders are in melee range within ChaseFromBehindLimit (RW 0x6CC07C, 0 before); the
// battle's first changed frame is 36, the skirmish's 820. Lane IDLEMOTION-1 re-measured the skirmish (OPENBFME_PERF1_REGEN=1 on its tree): the crush state
// requests its point unadjusted and not as a final goal (RW 0x74F28D / RW 0x742425), so the riders' crush paths differ from frame 1184; the big battle is unchanged.
// Lane AIEXPAND-1 re-measured both (OPENBFME_PERF1_REGEN=1): the skirmish AI's state hash holds the EXPANSION heuristic's frame counter (both differ from
// frame 0) and the AIs take expansion targets and run SimpleExpansion (RW 0x97D035 / 0x97D191 / 0x90C50C).
// Merge queue q29 re-measured both once on the merged tree (OPENBFME_PERF1_REGEN=1, a CI host): AIEXPAND-1's frame counter in the skirmish AI's hash moves
// both from frame 0; before it, compared at merge points, the big battle reached its value at AIDATA-1's merge point (DEVPORT-SIM / KILLSRC-1's points differ
// from frame 23) and the skirmish still moved after it.
// Merge queue q30 re-measured both once on the merged tree (OPENBFME_PERF1_REGEN=1, a CI host), compared at each merge point: PORTERFOG-1 (an object out of
// the world keeps its shroud record, RW 0x68C18F / 0x68E31F) moves the skirmish from frame 8 and leaves the battle; #130 (allied clearing runs the move
// state's update and exit, RW 0x749497 -> 0x748E46 / 0x74949C -> 0x748D8A: MOVING while clearing) moves the battle from frame 103 and the skirmish again from frame 2506.
// Lane BFME2CAMP1 re-measured the skirmish on main's tree after q30 (OPENBFME_PERF1_REGEN=1, a CI host): a destroyed creep lair leaves its hole and is
// rebuilt (RebuildHoleExposeDie RW 0x889AAF, RebuildHoleBehavior RW 0x8868C2); the skirmish differs from frame 1566, the big battle is unchanged.
// Lane MODCOMPAT-AI re-measured the skirmish (OPENBFME_PERF1_REGEN=1, a CI host): from frame 23 the retail skirmish AI's SET_UNIT_REFERENCE (four calls at frame 25)
// writes the side's reference map (RW 0x7C2AF6 -> RW 0x608397), which is hashed, and completed upgrades enter the script engine's lists (RW 0x759A1C); the battle is unchanged.
// The capture release re-measured the skirmish (OPENBFME_PERF1_REGEN=1, Windows llvm-mingw): an idle capture ability clears CAPTURING on its capturer
// (RW 0x85266D), so the AI capture squads take their next order after a capture; it moves the skirmish from frame 717 and leaves the battle.
// Merge queue q32 re-measured both once on the merged tree (OPENBFME_PERF1_REGEN=1, a CI host), compared at each merge point: #137 (the rebuild holes),
// MODCOMPAT-AI (the skirmish AI's references and completed upgrades) and #156 (the capture release) each move the skirmish; #140, TEAMEVENTS-1 and #159 move
// neither; the big battle is unchanged.
// Merge queue q33 re-measured them once on the merged tree (OPENBFME_PERF1_REGEN=1, a CI host), compared at each merge point: #164 (the logic-frame
// caches) moves neither; MODCOMPAT-MOD1 (its eleven modules in the update vectors and the object hash, MODCOMPAT-MOD1's own vectors were measured on its
// older base) and #133 (the straight production exits) each move both; #166 (Uber only) moves neither.
// Lane MODCOMPAT-MOD1 re-measured them at GeometryUpgrade's commit (OPENBFME_PERF1_REGEN=1, a CI host): GeometryUpgrade (every object reads its own
// GeometryInfo: the pathfinder footprint, the combat circle and sphere, the partition cells, RW 0x68B244 / 0xAD2CE0; the structures' level shapes switch)
// moves the skirmish from frame 0.
// Lane MODCOMPAT-MOD1 re-measured them at RebuildHoleExposeDie's commit (OPENBFME_PERF1_REGEN=1, a CI host): RebuildHoleExposeDie / RebuildHoleBehavior
// (every object's mask bit, Object + 0x459 bit 1, and the dozers' rebuild byte, AI + 0x4D0, are hashed; a dead creep lair or Wild structure leaves its hole,
// RW 0x889AAF, which rebuilds it, RW 0x8868C2) moves the battle from frame 0 and the skirmish from frame 0.
// Lane MODCOMPAT-MOD1 re-measured them at SlaveWatcherBehavior's commit (OPENBFME_PERF1_REGEN=1, a CI host): SlaveWatcherBehavior (the castle expansions' and
// citadels' watched slave id and its state in the hash; the slave shares the structure's upgrades, RW 0x887AF5, and SlaveAttackNugget orders it, RW 0x910EA1)
// moves the skirmish from frame 0.
// Lane MODCOMPAT-MOD1 re-measured them at CommandButtonHuntUpdate's commit (OPENBFME_PERF1_REGEN=1, a CI host): CommandButtonHuntUpdate (its button and hunt
// state, RW 0x89903C, are in the object hash; the skirmish AI's TEAM_HUNT_WITH_COMMAND_BUTTON hunts with it) moves the battle from frame 0 and the skirmish
// from frame 375.
// Lane MODCOMPAT-MOD1 re-measured them at GrabPassengerSpecialPower's commit (OPENBFME_PERF1_REGEN=1, a CI host): GrabPassengerSpecialPower (the trolls' grab
// power is a special power module with its state in the object hash, RW 0x8C942D; its grab of an object runs, RW 0x8C94D7) moves the battle from frame 0 and
// the skirmish from frame 0.
// Lane MODCOMPAT-MOD1 re-measured them at CritterEmitterUpdate's commit (OPENBFME_PERF1_REGEN=1, a CI host): CritterEmitterUpdate (the BirdEmitter's module
// state, RW 0x8CD256, in the object hash; a unit walking into it draws the logic random for its FXList and OCL, RW 0x8CD297, and the emitter rests out of the
// collision manager, RW 0x8CD1F6) moves the battle from frame 0 and the skirmish from frame 0.
// Lane MODCOMPAT-MOD1 re-measured them at AudioLoopUpgrade's commit (OPENBFME_PERF1_REGEN=1, a CI host): AudioLoopUpgrade (its update module and upgrade mux
// are in the object hash, crc after RW 0x8BBF93's xfer; the upgrade wakes its update after KillAfterMS, RW 0x8BBE71, in the logic's update vectors) moves the
// skirmish from frame 0.
// Lane MODCOMPAT-MOD1 re-measured them at ClickReactionBehavior's commit (OPENBFME_PERF1_REGEN=1, a CI host): ClickReactionBehavior (the trolls' click meter
// and reaction countdown, xfer RW 0x85C5DE, are in the object hash; its update RW 0x85C704 joins the sleepy update vectors) moves the battle from frame 0 and
// the skirmish from frame 0.
// Lane MODCOMPAT-MOD1 re-measured them at PickupStuffUpdate's commit (OPENBFME_PERF1_REGEN=1, a CI host): PickupStuffUpdate (every horde's update module, RW
// 0x8957B7: a human player's sleeps for ever after its first update, which reorders the sleepy update vectors, RW 0x62E982; the AI's kept temporary machine,
// RW 0x6630A9, is in the AI hash) moves the battle from frame 0 and the skirmish from frame 296.
// Lane MODCOMPAT-MOD1 re-measured them at AutoPickUpUpdate's commit (OPENBFME_PERF1_REGEN=1, a CI host): AutoPickUpUpdate (the trolls' and the Watcher's scan
// countdown starts at a logic random value, RW 0x8994BF, and its state is in the object hash; a scan grabs or eats through the grab power, RW 0x89958F) moves
// the battle from frame 0 and the skirmish from frame 0.
// Lane MODCOMPAT-MOD1 re-measured them at BoredUpdate's commit (OPENBFME_PERF1_REGEN=1, a CI host): BoredUpdate (the trolls' scan countdown starts at a logic
// random value, RW 0x899F1F, and its state is in the object hash; an idle troll clubs a troll friend through its bored power, RW 0x899F9D) moves the battle
// from frame 0 and the skirmish from frame 0.
// Lane MODCOMPAT-MOD1 re-measured them at SalvageCrateCollide's commit (OPENBFME_PERF1_REGEN=1, a CI host): SalvageCrateCollide (a unit that touches a crate
// collects it, CrateCollide RW 0x8C06B6, and the crate is destroyed; the AI hordes' pick-ups now begin and end, RW 0x895715) moves the skirmish from frame
// 1577.
// Lane MODCOMPAT-MOD1 re-measured them at the run-down aim fix's commit (OPENBFME_PERF1_REGEN=1, a CI host): the aim state of a unit running a target down
// ends at once (AIAttackAimAtTargetState RW 0x753426 / 0x7524B5: the riders strike on other frames) moves the battle from frame 129 and the skirmish from
// frame 598.
// Lane SPELLFIX-1 re-measured both (OPENBFME_PERF1_REGEN=1, a CI host), each change switched off alone to name its cause: an omitted ShroudClearingRange
// clearing the VisionRange (RW 0x73FB7A / 0x69990F) moves both from frame 0; the economy's PRODUCTION product from the object's pool (levelled resource
// buildings pay their level lists) moves the skirmish again from frame 2910; StartingBusyTime, ClearRemovables and the banner carrier's first update
// (RW 0x89A258) move neither.
// The horde contain fix re-measured both (OPENBFME_PERF1_REGEN=1, Windows llvm-mingw): a horde makes its members where it stands at build complete
// (RW 0x8718ED) and a move no longer puts them on their slots (RW 0x871536); it moves the battle from frame 0 and the skirmish from frame 2510.
// The hierarchical block zones re-measured both (OPENBFME_PERF1_REGEN=1, Windows llvm-mingw): the block search compares block zones (RW 0x9389A6) and
// walks the walkways' connect cells (RW 0x9389CE), so its corridors and the cell searches held to them change; it moves the battle from frame 11 and the
// skirmish from frame 13.
// Merge queue q34 re-measured them once on the merged tree (OPENBFME_PERF1_REGEN=1, a CI host), compared at each merge point: SPELLFIX-1 (an omitted
// ShroudClearingRange clears the VisionRange, RW 0x73FB7A / 0x69990F; the economy's PRODUCTION product) moves the battle, the skirmish and the allied blob;
// #160 (members made where their horde stands, RW 0x8718ED, and left where they are by a move, RW 0x871536) moves the battle and the allied blob, not the
// skirmish; #161 (the block search's block zones RW 0x9389A6 and raised branch RW 0x9389CE) moves all three.
// Lane SIMSMALL-1 re-measured the skirmish (OPENBFME_PERF1_REGEN=1, a CI host): the rubble ExperienceTracker reset (RW 0x8C1BB7), the dead-but-kept heals
// (RW 0x8C2FC1) and the PreferredTargetBone aim (RW 0x6CB85A) move the skirmish from frame 795; the battle does not move.
// Merge queue q35 re-measured the skirmish once on the merged tree (OPENBFME_PERF1_REGEN=1, a CI host), compared at each merge point: SIMSMALL-1 moves it
// from frame 766 on the archive's tree; #178 and #179 keep all four vectors byte-identical (and pass with the logic job pool at 1, 4 and 16 threads); #132
// (ground-structure melee reach from the footprint's obstacle ring, OCL structures in the pathfinder map) moves it from frame 588. The battle, the allied
// blob and the Uber battle do not move.
// PR #184 re-measured the skirmish (OPENBFME_PERF1_REGEN=1, macOS arm64): the dozer's completion-time body visual refresh (RW 0x88DF6B;
// clean BFME2 1.06 0x88AC76) clears the stale REALLYDAMAGED model condition left by 1-hit-point placement once the building is healthy.
// The skirmish moves from frame 167; the big battle is unchanged.
// Lane WARG-1 re-measured both once on the lane's tree after the archive merge (OPENBFME_PERF1_REGEN=1, a CI host): FindClosestPath (RW 0x6FB869) at
// computePath's fallback and the attack and melee approach paths, the unclamped cells of RW 0x6E8CE6 and the attack-follow states (RW 0x755D78).
// Merge queue q36 re-measured the skirmish once on the merged tree (OPENBFME_PERF1_REGEN=1), compared at each merge point: WARG-1 on top of #184 moves
// it (both had moved it apart); PR #182 (Uber only) keeps all four vectors.
// Lane PATH-REBUILD re-measured all three (OPENBFME_PERF1_REGEN=1 on its tree): every found path is rebuilt from its optimised nodes (RW 0x767B0E) and
// the mover hash covers the path's node chain, so the big battle and the allied blob differ from frame 0, the skirmish from frame 2.
// Merge queue q37 re-measured once on the merged tree (OPENBFME_PERF1_REGEN=1), compared at each merge point: #187 on top of WARG-1's FindClosestPath
// moves the big battle and the skirmish, and ATKRESET-1 (attack orders end the FiringDuration lock) moves both again; the allied blob keeps #187's vector.
// pin: merge queue q44 re-measured all three once on the merged tree (OPENBFME_PERF1_REGEN=1), compared at each merge point: AIRBORNE-1 alone (the locomotor
// update sets AIRBORNE_TARGET from the height above terrain, RW 0x66A472) moves the big battle and the allied blob from frame 0 and the skirmish from
// frame 2; the Brutal discount and the garrison weapon set leave all three as they were.
// pin: merge queue q46 re-measured the skirmish once on the merged tree (OPENBFME_PERF1_REGEN=1), compared at each merge point: #262 keeps it (the group
// task adder has no caller); #270 (the team threat orders, Team + 0x13C) moves it from frame 774; #267, #269 and #271 each port a targetless tactic, so the
// hashed unported-tactic counter moves it from frame 8; the review fix (the threat walk newest first, RW 0x66362D; a horde soldier counts nothing, RW 0x693A1A)
// moves it from frame 868. The big battle and the allied blob do not move.
// pin: PORT-12 hashes MinDistFromEdgeOfMapForBuild in GameLogicSettings::crc (RotWK GlobalData +0xA68; BFME2 1.06's data/ini/gamedata.ini carries the
// same 30.0 row) and refuses a footprint sample inside the active boundary's margin (RW 0x794BF2 .. 0x794C5A): all three vectors move from frame 0.
// Re-measured once (OPENBFME_PERF1_REGEN=1, Windows MSVC) on this tree with the other open ports merged; every pin above is otherwise as it was.
// pin: BUILDCLEAR-1 (isLocationClearOfObjects as RotWK's RW 0x796D37, the options in RotWK's numbering) moves the skirmish from frame 2197 only: every
// placement check before it answers as before (both runs logged, 136 checks), and there Isengard's computer player checks its next Furnace site with
// 0x85 (terrain, overlap, fogged objects ignored): the retail clear test refuses it (code 8) where ZH's overlap rule passed it and the porter's 0x49F
// gate refused it a step later. The big battle does not move. Re-measured once on this lane's head (OPENBFME_PERF1_REGEN=1).
// pin: BLDGDEBRIS-1 (the siege side damage of ActiveBody, RW 0x8C3E70 -> 0x8C3CB8, hashed only once a side value is set) moves both vectors at their first
// SIEGE hit: the big battle from vector frame 39 (a siege rock on GondorAragorn, logic frame 43), the skirmish from vector frame 1156 (a siege hit on a
// MordorEasterlingHorde, logic frame 1158); nothing of the change runs earlier in either game (an instrumented run logged every side fill, side stage,
// revive reset and OCL). Later the side stages (DESTROYED_<side>, the chunk OCLs) move the games themselves. Re-measured once on this lane's head
// (OPENBFME_PERF1_REGEN=1).
// pin: merge queue q59 (VISIONDEF-1's ground reference, RW 0x69264D, then BLDGDEBRIS-1's siege side damage, RW 0x8C3CB8): measured once on the merged
// tree and at the VISIONDEF-1 merge point. VISIONDEF-1 alone moves only the skirmish (its lane's vector); BLDGDEBRIS-1 on top of it moves the big
// battle at its first SIEGE hit (as on its own lane) and the skirmish again, whose games now differ from both lanes' runs. Re-measured with
// OPENBFME_PERF1_REGEN=1; uber1 does not move.
// pin: merge queue q63 (#355 ForceHordesToLowLOD, AIData + 0xBB; retail aidata.ini sets it): every horde member is created with the hashed status
// CREATE_DRAWABLE_WITH_LOW_DETAIL (bit 55, RW 0x86A151 / 0x86B282 / 0x8A25E4), so the big battle, the allied blob and the skirmish move from their first
// horde. Measured once on the merged tree with OPENBFME_PERF1_REGEN=1 and at the merge points (#350 moves nothing; #358's equals the merged tree's).
// pin: merge queue q65 (APPROACHGIVEUP-1, the attack approach's give-up, RW 0x749D46, S-7162: the approach state hashes the owner's position at
// its start, RW state + 0x58, and the AIs' units give up fleeing or unreachable victims): the big battle and the skirmish move. Measured once on the merged
// tree with OPENBFME_PERF1_REGEN=1 and at APPROACHGIVEUP-1's merge point (equal); POSTERNPLOT-1 keeps them.
// pin: lane SPAWNUNIT-1 (SpawnUnitBehavior's update is ported and wakes every 5 frames as retail's does, RW 0x8BC9B0; the unported shell slept forever):
// every citadel with the module moves the update order, so the skirmish moves from frame 0; the big battle does not. Re-measured on the lane's tree with
// OPENBFME_PERF1_REGEN=1.
// pin: merge queue q71 (#520 SpawnUnitBehavior on the archive's tree, whose earlier batches the PR's own re-pin on public main lacked): the skirmish
// moves from frame 1 again; the big battle does not. #360 / #362 keep it. Measured once on the merged tree with OPENBFME_PERF1_REGEN=1 and at the
// #520 merge point.
// pin: #367 (LargeGroupAudioUpdate runs while its unit is disabled, one random draw each time, RW 0x8AF0D0),
// #368 (ObjectCreationUpgrade enslaves what it creates, one random draw each, RW 0x8B86DB) and
// #509 (the burning death, RW 0x8C4169) with its BurningDeathTime read from the #define (a fire death in a battle takes 25 frames, not none) move the big battle and the skirmish.
// Measured on main after #583; each cause found by running this test at every merge since 716bff11.
// pin: AIAttackState::update() dead/fleeing victim delegation (RW 0x00751438 / BFME2 0x0074F758, S-583) and inner-state
// isGoalObjectDestroyed() checks (RW 0x008DBDFF) keep driving HordeSquishState crush chaining, FinishAttackOnceStarted, and
// AIMeleeReAcquireState on victim death; big_battle_400 moves from frame 40 and skirmish4_6000 moves from frame 654 (allied_blob_300 unchanged).
// pin: AIBaseBuilder::saveMoney signed max(heroCost, min(difficulty, 2) * 5000) (RW 0x8F0502 / 0x8F056C cmp+jg, RotWK only)
// fixes the unsigned cast of heroCost == -1 to 0xFFFFFFFFu that made Skirmish AIs hoard money indefinitely when no hero was queued;
// skirmish4_6000 moves from frame 148 (retryTimer = 150), while big_battle_400 and allied_blob_300 are unchanged.
// pin: Player::setPlayerType (RW 0x6AA450): a computer side without a skirmish AI gets a plain AIPlayer, whose ctor clears Player + 0x358 (RW 0x8F7FB5),
// so the hashed flag moves both vectors from frame 0. Re-measured on main d707a70c + the lane with OPENBFME_PERF1_REGEN=1; with the flag hashed as true
// the old vectors still pass, so nothing else moves.
// pin: the rotated rectangle (a turned LARGE_RECTANGLE_PATHFIND unit reserves and checks its turned rectangle, RW 0x8E216E / 0x6F0195):
// hordes are such units, so the big battle moves from frame 0 and the skirmish from frame 309. Re-measured with OPENBFME_PERF1_REGEN=1.
// pin: accuracy/game-start: on map mp fall back 4p, GenericAIObjectType = 0 resolves to WallHubTemplate (RW 0x70EF74 / BFME2 0x70D773; +16 objects,
// moving big_battle_400 from frame 0 via the extra map objects and shifted mapCentre()), and for the started 4-player skirmish (skirmish4_6000) the
// started-game path also creates the four fixed tree stand-in objects (RW 0x62F397 / BFME2 0x646422), makes retail game-start script/music draws
// (RW 0x605E03 / 0x609092 / 0x73173A), creates spell books before skirmishAI (RW 0x631392), and settles starting units (RW 0x629ECE / 0x62B0D1 /
// 0x6EA1F2). Re-measured with OPENBFME_PERF1_REGEN=1 and verified bit-for-bit across 1, 2, 4, 6, and 20 threads in test_perf2_determinism.
// pin: #676 (a porter's GiveUpgradeUpdate starts no search at its creation, RW 0x89FB64 / the empty onObjectCreated RW 0x63F3BF): the module's hashed state moves
// the skirmish from frame 0; the big battle and the allied blob are unchanged. Re-measured on main b9102c9b + the fix with OPENBFME_PERF1_REGEN=1.
// pin: the man a horde gets back comes from the creator of its first men (RW 0x873B4A -> RW 0x86A104), so it carries their hashed status
// CREATE_DRAWABLE_WITH_LOW_DETAIL (bit 55, RW 0x86A15A): skirmish4_6000 moves in 1306 of its frames, vector frames 2300 to 4346, and not after;
// the big battle does not move. With only that status left out the old vector holds in all 6000 frames. Re-measured with OPENBFME_PERF1_REGEN=1.
// pin: fix/map-object-properties-first (a transport is filled when it is complete, RW 0x869ED4, not inside its creation): the cave trolls of a lair are transports
// without passengers that nobody completes, so their hashed "filled" flag stays false and moves both vectors from frame 0. With the flag hashed as true the battle keeps
// its old vector and the skirmish its first 3622 frames, until a siege engine with a crew is built; with the old moment both old vectors hold. Re-measured with
// OPENBFME_PERF1_REGEN=1.
// pin: AttributeModifierPoolUpdate's update (RW 0x80585F / BFME2 0x803CA8): every pool is an update module in the scheduler's hashed vectors and hashes its wake
// frame, from frame 0, and lists that run out end. With the update, the removal's side effects and the hashed fields switched off the
// old vectors hold. Re-measured with OPENBFME_PERF1_REGEN=1.
// pin: that pool update on top of #884 (the horde men's hashed creation status, above): both move the skirmish, which differs from main's vector in every frame; the big
// battle and the allied blob keep the vectors measured with the pool update. Re-measured on main 679e2b52 + the change with OPENBFME_PERF1_REGEN=1.
// pin: the same pool update on top of #894 (the lairs' "filled" flag, above): each of the two moves both vectors from frame 0. Re-measured on main c9ae5d67 + the change
// with OPENBFME_PERF1_REGEN=1.
// pin: fix/replacement-soldiers (HordeContainCore::removeMember pushes freed slots to the front of the hashed free list, RW 0x873749 / 0x86DC96; bannerCheck joins the
// horde's banner carrier via combine, RW 0x870204 -> 0x876481; spawnReplacementMember draws a random free slot and hands down upgrades, RW 0x873AE3): moves big_battle_400
// from frame 54 and skirmish4_6000 from frame 590; allied_blob_300 (no deaths or banner joins) is unchanged. Re-measured on main 6bdf7bac + the change with OPENBFME_PERF1_REGEN=1.
// pin: accuracy/simmath-terrain-geometry: three changes each move both vectors: the ground height and normal in the original's order and precision (RW 0x46A575 /
// BFME2 0x46AD6A; both from frame 0), the CRT's arc cosine (MSVCR71 0x7C34394E; the battle from frame 0, the skirmish from vector frame 23) and the partition's
// distance types 1 and 2 (RW 0xDBDAF8 / BFME2 0xDD7EC0; from vector frame 12 and 480). The 24-bit length, the standing water and GeometryIsSmall alone keep both
// vectors, and with all of them switched back the old ones hold. Re-measured on main 51f7c283c + the change with OPENBFME_PERF1_REGEN=1.
// pin: PATHFIND-RECT-SEARCH-UNITS (RotWK only, on main 4f046256e): retail pathfind rect/search/units/rebuild parity (updatePos on footprint insert RW 0x936B7D,
// turned rectangle RW 0x6F0195 / 0x8E216E, behind-goal offset RW 0x6FD1FE, findSimplePath RW 0x6F74D0, cellFreeOfUnits RW 0x6EF3C3, fast inverse sqrt rebuild RW 0x441C56)
// moves both vectors from frame 0. Re-measured on main 4f046256e + the change with OPENBFME_PERF1_REGEN=1.
// pin: the collision manager (RW 0xDE4360, BFME2 1.06 has the same class: CollisionManager.h) decides who touches and hashes its lists: both vectors move from frame 0. With the old
// passes back and its state left out of the hash both old vectors hold in all 400 and 6000 frames, so nothing else moves. The first changed contact is a BirdEmitter that
// stands against a ruin (GondorAmonHenR3): only one of the two is IMMOBILE, so they are a pair (RW 0xB6D730) and the emitter draws its FX at frame 1 (CritterEmitter.cpp:127),
// which shifts every later random draw. With that contact and the hash left out, the next differences are the old flat circles against the shapes (RW 0xAD2CE0), again at a
// BirdEmitter: vector frame 16 of the battle (a MordorFighterHorde's circle reaches it, its box does not) and 31 of the skirmish (a Crow 60 above it). Re-measured on
// merged main c118a8217 with OPENBFME_PERF1_REGEN=1.
// pin: accuracy/construction-dozer-action: both vectors move from frame 0. The plots', castles' and BuildingBehavior's updates are in the scheduler's hashed lists from their
// creation (RW 0x85826C, 0x8592BE / BFME2 0x8551B3, 0x856217; with the plots' first-update flag), the castles make their parts with the plots' own function (RW 0x858701 /
// BFME2 0x85569D: producers, upgrades, workers and the push out's draws) and a lair's troll or drake leaves through the middle of its exit's cell (RW 0x8A4156 / BFME2
// 0x8A0A8A): with these three switched back the big battle's old vector holds. The skirmish then still differs at frame 0 by the parts turned by exactly -pi, now pi
// (RW 0x644FD0 / BFME2 0x638954), and with that switched back too from vector frame 20, where the computer players' builders start to play by the change's other rules.
// Re-measured on main 3f294b73e + the change with OPENBFME_PERF1_REGEN=1.
// pin: accuracy/attack-approach-move-ability (both editions' code): moves both vectors from frame 0: every AI machine starts the four attack machines nested in its states as it
// is made and each start draws the generator (RW 0x753755, RW 0x7489B6 / BFME2 0x751C48, 0x746FD0), and the attack, approach and attack-move states hash their new fields.
// Later frames also move because an attack starts by aiming (RW 0x7486FD / BFME2 0x746D17), an attack-move is the state 0x21 (RW 0x755798 / BFME2 0x753C8B) and a battalion's
// member keeps its detour (RW 0x66CC8C .. 0x66CCD0). Re-measured on merged main ef065815f with OPENBFME_PERF1_REGEN=1.
// pin: banner carriers take their MorphCondition look and locomotor set as they join the horde (RW 0x86BF96 -> 0x89A5C5), not in their first update, and a reform
// leaves the leader, the banner carrier and a machine on their places (RW 0x877ED7 -> 0x86C4BE): the big battle moves from vector frame 120, the skirmish from
// 792, the allied blob is unchanged. Re-measured on merged main cf84ff735 (#896 included) with OPENBFME_PERF1_REGEN=1 and confirmed by a second run.
TEST_CASE("perf1: the big battle (400 frames) and a 4-player AI skirmish after another AI game (6000 frames) hash as the build before PERF-1 did in every frame")
{
	// Ambient movement: target idle wandering adds RNG draws and origin state,
	// so these engine references are measured again for this simulation change.
	const std::vector<std::uint32_t> battleRef = perf1::readHashes("big_battle_400.hashes");
	const std::vector<std::uint32_t> skirmishRef = perf1::readHashes("skirmish4_6000.hashes");
	// OPENBFME_PERF1_REGEN=1 rewrites the two reference vectors from this build instead of comparing: run it only when a merged change is MEANT to
	// change the simulation (a retail port), and say so in the commit; a pure optimisation must pass against the stored vectors unchanged
	const char *regenEnv = std::getenv("OPENBFME_PERF1_REGEN");
	const bool regen = regenEnv && *regenEnv == '1';
	if (!regen)
	{
		REQUIRE(battleRef.size() == 400u);
		REQUIRE(skirmishRef.size() == 6000u);
	}
	if (!retailtest::pureMount())
	{
		retailtest::printSkip("perf1 determinism (fresh world)");
		return;
	}
	SharedWorld w;
	GameLogicSettings settings;
	std::string error;
	REQUIRE_MESSAGE(perf1::loadFreshWorld(w, settings, error), error);
	{
		perf1::Run run;
		perf1::runBigBattle(w, 400, run);
		if (regen)
		{
			perf1::storeHashes("big_battle_400.hashes", run.hashes);
		}
		else
		{
			CHECK_MESSAGE(perf1::firstDifference(run.hashes, battleRef) == -1, "big battle: first different frame");
		}
	}
	{
		perf1::Run warmUp;
		perf1::runAISkirmish(*w.mount->fs, *w.world, w.options, settings, { "FactionMordor", "FactionIsengard" }, 300, warmUp);
		CHECK(warmUp.objectsEnd > warmUp.objectsStart); // the computer players built and trained
	}
	{
		perf1::Run run;
		perf1::runAISkirmish(*w.mount->fs, *w.world, w.options, settings, perf1::fourFactions(), 6000, run);
		if (regen)
		{
			perf1::storeHashes("skirmish4_6000.hashes", run.hashes);
		}
		else
		{
			CHECK_MESSAGE(perf1::firstDifference(run.hashes, skirmishRef) == -1, "4-player skirmish: first different frame");
		}
	}
}

// The allied blob (24 hordes sent to one point, 300 frames) on a world this test loads itself, against tests/data/perf1/allied_blob_300.hashes measured
// with the build before the collision module caches (upstream main 87579746): the contact pairs' lookups must not change a frame. OPENBFME_PERF1_REGEN=1
// rewrites the vector, as above. Merge queue q33 measured it on the archive's tree at #164's merge point (where every other PERF-1 / UBER-1 vector is the
// archive's, byte for byte), then once on the merged tree: MODCOMPAT-MOD1 and #133 each move it, #166 keeps it.
// pin: Player::setPlayerType (RW 0x6AA450, AIPlayer ctor RW 0x8F7FB5): the hashed Player + 0x358 of the computer sides without a skirmish AI moves the
// vector from frame 0, nothing else (with the flag hashed as true the old vector holds). Re-measured with OPENBFME_PERF1_REGEN=1.
// pin: the rotated rectangle (RW 0x8E216E / 0x6F0195, as above) moves the vector from frame 0. Re-measured with OPENBFME_PERF1_REGEN=1.
// pin: accuracy/game-start: GenericAIObjectType = 0 resolves to WallHubTemplate (RW 0x70EF74 / BFME2 0x70D773; +16 objects on map mp fall back 4p,
// shifting mapCentre() and object count from frame 0), moving allied_blob_300 from frame 0. Re-measured with OPENBFME_PERF1_REGEN=1.
// pin: fix/map-object-properties-first (a transport is filled when it is complete, RW 0x869ED4, not inside its creation): the "filled" flag of the lairs' cave trolls, as above,
// moves the vector from frame 0, nothing else (with the flag hashed as true the old vector holds). Re-measured with OPENBFME_PERF1_REGEN=1.
// pin: AttributeModifierPoolUpdate's update (RW 0x80585F / BFME2 0x803CA8): every pool is an update module in the scheduler's hashed vectors and hashes its wake
// frame, from frame 0. With the update, the removal's side effects and the hashed fields switched off the
// old vector holds. Re-measured with OPENBFME_PERF1_REGEN=1.
// pin: the same pool update on top of #894 (above): each of the two moves the vector from frame 0. Re-measured on main c9ae5d67 + the change with OPENBFME_PERF1_REGEN=1.
// pin: accuracy/simmath-terrain-geometry: the ground height and normal in the original's order and precision (RW 0x46A575 / BFME2 0x46AD6A) and the CRT's arc
// cosine (MSVCR71 0x7C34394E) each move the vector from frame 0; the branch's other rules alone keep it (nobody fights here, so the closest-enemy search does not
// count), and with all of them switched back the old vector holds. Re-measured on main 51f7c283c + the change with OPENBFME_PERF1_REGEN=1.
// pin: PATHFIND-RECT-SEARCH-UNITS (RotWK only, on main 4f046256e): retail pathfind rect/search/units/rebuild parity (RW 0x936B7D / 0x6F0195 / 0x8E216E / 0x6FD1FE / 0x441C56)
// moves allied_blob_300 from frame 0. Re-measured on main 4f046256e + the change with OPENBFME_PERF1_REGEN=1.
// pin: the collision manager (CollisionManager.h, as above) moves the vector from frame 0: its hashed lists and the BirdEmitter against the ruin. With that one contact and the
// hash left out the next difference is vector frame 29: a Crow flies 60 above a BirdEmitter whose shape is 0.8 high; the old flat circles met, the shapes (RW 0xAD2CE0) do not.
// With the old passes back the old vector holds. Re-measured on merged main c118a8217 with OPENBFME_PERF1_REGEN=1.
// pin: accuracy/construction-dozer-action: two changes each move the vector from frame 0: the plots', castles' and BuildingBehavior's updates are in the scheduler's hashed
// lists from their creation (RW 0x85826C, 0x8592BE / BFME2 0x8551B3, 0x856217; with the plots' first-update flag), and a lair's troll or drake leaves through the middle of
// its exit's cell (RW 0x8A4156 / BFME2 0x8A0A8A). With both switched back the old vector holds. Re-measured on main 3f294b73e + the change with OPENBFME_PERF1_REGEN=1.
// pin: accuracy/attack-approach-move-ability: the AI machines' draws and hashed fields, as above, move the vector from frame 0. Re-measured on merged main ef065815f with
// OPENBFME_PERF1_REGEN=1.
TEST_CASE("perf1: the allied blob (300 frames) hashes as the build before the collision module caches did in every frame")
{
	const std::vector<std::uint32_t> blobRef = perf1::readHashes("allied_blob_300.hashes");
	const char *regenEnv = std::getenv("OPENBFME_PERF1_REGEN");
	const bool regen = regenEnv && *regenEnv == '1';
	if (!regen)
	{
		REQUIRE(blobRef.size() == 300u);
	}
	if (!retailtest::pureMount())
	{
		retailtest::printSkip("perf1 allied blob determinism (fresh world)");
		return;
	}
	SharedWorld w;
	GameLogicSettings settings;
	std::string error;
	REQUIRE_MESSAGE(perf1::loadFreshWorld(w, settings, error), error);
	perf1::Run run;
	perf1::runAlliedBlob(w, 300, run);
	if (regen)
	{
		perf1::storeHashes("allied_blob_300.hashes", run.hashes);
	}
	else
	{
		CHECK_MESSAGE(perf1::firstDifference(run.hashes, blobRef) == -1, "allied blob: first different frame");
	}
}

namespace
{
// what PhysicsBehavior::find and SlavedUpdateInterface::of answered before Object kept them (lane PERF-HD): the first such module of the list
template <class T>
T *scannedModule(const Object &o)
{
	for (const std::unique_ptr<BehaviorModule> &m : o.modules())
	{
		if (T *p = dynamic_cast<T *>(m.get()))
		{
			return p;
		}
	}
	return nullptr;
}

bool lookupsAsScanned(Object &o)
{
	return o.moduleLookupsCached() && o.physicsModule() == scannedModule<PhysicsBehavior>(o) && PhysicsBehavior::find(o) == scannedModule<PhysicsBehavior>(o) &&
		o.slavedModule() == scannedModule<SlavedUpdateInterface>(o) && SlavedUpdateInterface::of(o) == scannedModule<SlavedUpdateInterface>(o);
}
} // namespace

TEST_CASE("perf1: every template with a PhysicsBehavior, a SlavedUpdate or an AI keeps the modules the scans find (lane PERF-HD)")
{
	if (!haveWorld("perf1 module lookups"))
	{
		return;
	}
	SharedWorld &s = shared();
	auto scope = s.world->enterContext();
	Rig rig(s);
	GameLogic &logic = rig.logic();
	size_t created = 0, withPhysics = 0, slaved = 0;
	std::vector<std::string> problems;
	for (const ThingTemplate *t : s.world->things().templates())
	{
		const ThingTemplate *tt = t->getFinalOverride();
		bool wanted = false;
		for (const ThingTemplate::Nugget &n : tt->behaviorModules().nuggets())
		{
			wanted = wanted || n.name == "PhysicsBehavior" || n.name == "SlavedUpdate" || n.name.find("AIUpdate") != std::string::npos;
		}
		if (!wanted)
		{
			continue;
		}
		Object *o = logic.newObject(tt, rig.local->getDefaultTeam(), ObjectStatusMaskType{});
		if (!o)
		{
			problems.push_back(tt->getName() + ": not created");
			continue;
		}
		++created;
		withPhysics += scannedModule<PhysicsBehavior>(*o) ? 1 : 0;
		slaved += scannedModule<SlavedUpdateInterface>(*o) ? 1 : 0;
		if (!lookupsAsScanned(*o))
		{
			problems.push_back(tt->getName());
		}
	}
	// RotWK 2.01's templates with a PhysicsBehavior, a SlavedUpdate or an AIUpdate class, their PhysicsBehaviors and their SlavedUpdates
	CHECK(created == 1550u);
	CHECK(withPhysics == 1297u);
	CHECK(slaved == 39u);
	CHECK_MESSAGE(problems.empty(), (problems.empty() ? std::string() : problems.front()));
}

TEST_CASE("perf1: a formation swap (friend_replaceModule) keeps the horde object's and its members' modules as the scans find them (lane PERF-HD)")
{
	if (!haveWorld("perf1 module lookups (formation swap)"))
	{
		return;
	}
	SharedWorld &s = shared();
	auto scope = s.world->enterContext();
	Rig rig(s);
	Object *h = rig.make("GondorTowerShieldGuardHorde", 600.0f, 600.0f);
	rig.logic().runLogicFrame();
	HordeContain *hc = dynamic_cast<HordeContain *>(h->getContain());
	REQUIRE(hc != nullptr);
	CHECK(lookupsAsScanned(*h));
	REQUIRE(hc->canToggleFormation());
	HordeContain *alt = hc->toggleFormation();
	REQUIRE(alt != nullptr);
	CHECK(h->getContain() == alt);
	CHECK(lookupsAsScanned(*h));
	rig.logic().runLogicFrame();
	HordeContain *back = alt->toggleFormation();
	REQUIRE(back != nullptr);
	CHECK(lookupsAsScanned(*h));
	for (const Object *m : *back->getContainedItemsList())
	{
		CHECK(lookupsAsScanned(*const_cast<Object *>(m)));
	}
}

TEST_CASE("perf1: the skirmish AI's unit name keys are created when the ArmyDefinitions load; keyOf only looks them up (review r2, was S-1080)")
{
	NameKeyGenerator keys;
	keys.init();
	SkirmishAIStore store(keys);
	const NameKeyType next = keys.nextId();
	CHECK_THROWS_AS(store.keyOf("PerfOneProbeUnit"), std::logic_error); // a game never creates a key (lane BUGS-1: a missing key is an error)
	CHECK(keys.findKey("PerfOneProbeUnit") == NAMEKEY_INVALID);
	CHECK(keys.nextId() == next);
	const NameKeyType made = keys.nameToKey("PerfOneProbeUnit");
	CHECK(store.keyOf("PerfOneProbeUnit") == made);
	for (const std::string &l : SkirmishAIManager::stopLines())
	{
		CHECK(l.rfind("[S-1080]", 0) != 0); // closed
	}
}
