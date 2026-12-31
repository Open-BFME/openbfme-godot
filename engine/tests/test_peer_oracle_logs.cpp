// OpenBFME unit tests. GPL-3.0.
// openbfme_peer's --draw-log, --object-log (Main/PeerOracleLog.h) and --lobby-rules: the lines' exact text, the refused command lines (no game data needed:
// the installs named there do not exist, so an accepted command line fails at the mount and a refused one before it) and, with the retail files, a short
// --solo game. The retail part prints SKIP without ROTWK_INSTALL / BFME2_INSTALL.
#include "doctest.h"

#include "LogicTestUtil.h"
#include "ProcessTestUtil.h"
#include "RetailTestMount.h"

#include "Main/PeerOracleLog.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <random>
#include <sstream>
#include <string>
#include <vector>

namespace
{
// a folder of its own per use: test processes run side by side
struct ScratchFolder
{
	std::filesystem::path path = std::filesystem::temp_directory_path() / ("openbfme-peer-oracle-" + std::to_string(std::random_device{}()));
	ScratchFolder() { std::filesystem::create_directories(path); }
	~ScratchFolder()
	{
		std::error_code ec;
		std::filesystem::remove_all(path, ec);
	}
	std::string file(const char *name) const { return (path / name).string(); }
};

std::string readFile(const std::string &path)
{
	std::ifstream f(path, std::ios::binary);
	REQUIRE_MESSAGE(f.good(), path);
	return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

std::vector<std::string> linesOf(const std::string &text)
{
	std::vector<std::string> out;
	std::istringstream in(text);
	for (std::string line; std::getline(in, line);)
	{
		if (!line.empty() && line.back() == '\r')
		{
			line.pop_back();
		}
		out.push_back(line);
	}
	return out;
}
} // namespace

TEST_CASE("peer oracle log: a draw line is `frame I|R low high result file:line`, one per number the generator drew")
{
	GameLogicRandom random(RandomAlgorithm::RotWK_GameDat_LCG);
	random.seedRandom(1234);
	random.enableCallLog(true);
	random.getValue(0, 10, "ScriptEngine.cpp", 2740);
	random.getValue(-5, 5, "/src/GameLogic/AI/AIMove.cpp", 12);
	random.getValueReal(0.0f, 1.0f, "C:\\src\\GameLogic\\EmotionTrackerUpdate.cpp", 606);
	random.getValueReal(3.0f, 3.0f, "NoDraw.cpp", 1); // an empty range returns its bound and draws nothing: no line
	random.getValue(7, 7, "OneValue.cpp", 2);         // a range of one value does draw
	random.getValueReal(-0.25f, 1234567.0f, "Bounds.cpp", 3);
	random.getValue(0, 1, nullptr, 0);
	REQUIRE(random.callLog().size() == 7);
	std::ostringstream out;
	PeerOracleLog::writeDraws(random, 1, out);
	// the results worked out from the generator's definition (RandomValue.h), outside this program
	CHECK(out.str() == "1 I 0 10 3 ScriptEngine.cpp:2740\n"
					   "1 I -5 5 -5 AIMove.cpp:12\n"
					   "1 R 0 1 0.30965355 EmotionTrackerUpdate.cpp:606\n"
					   "1 I 7 7 7 OneValue.cpp:2\n"
					   "1 R -0.25 1.23457e+06 710552.375 Bounds.cpp:3\n"
					   "1 I 0 1 0 ?:0\n");

	// the next call writes only the draws made since, and a frame without a draw nothing
	CHECK(random.callLog().empty());
	std::ostringstream next;
	PeerOracleLog::writeDraws(random, 2, next);
	CHECK(next.str().empty());
	random.getValue(0, 99, "ScriptEngine.cpp", 1);
	PeerOracleLog::writeDraws(random, 4294967295u, next);
	CHECK(next.str() == "4294967295 I 0 99 19 ScriptEngine.cpp:1\n");
}

TEST_CASE("peer oracle log: an object line is `frame id template x y z`, in the logic's list order")
{
	logictest::LogicWorld w;
	const std::string err = w.w.load("Object Fighter\nEnd\nObject Archer\nEnd\n");
	REQUIRE_MESSAGE(err.empty(), err);
	std::ostringstream none;
	PeerOracleLog::writeObjects(*w.logic, 0, none);
	CHECK(none.str().empty());

	Object *fighter = w.make("Fighter"), *archer = w.make("Archer"), *second = w.make("Fighter");
	const Coord3D a{ 4102.08203125f, 1489.756591796875f, 80.0f }, b{ -0.5f, 0.00006103515625f, 0.0f }, c{ 1000000.0f, -12.34375f, 7.0f };
	fighter->setPosition(&a);
	archer->setPosition(&b);
	second->setPosition(&c);
	REQUIRE(fighter->getID() == 1);
	REQUIRE(archer->getID() == 2);
	REQUIRE(second->getID() == 3);
	const std::uint32_t before = w.logic->computeStateHash();
	std::ostringstream out;
	PeerOracleLog::writeObjects(*w.logic, 12, out);
	CHECK(out.str() == "12 1 Fighter 4102.0820 1489.7566 80.0000\n"
					   "12 2 Archer -0.5000 0.0001 0.0000\n"
					   "12 3 Fighter 1000000.0000 -12.3438 7.0000\n");
	CHECK(w.logic->computeStateHash() == before);
}

TEST_CASE("peer oracle log: a log that was not asked for is no file; one that cannot be opened is a named error")
{
	std::string error;
	PeerOracleLog::File off("--draw-log", "");
	CHECK_FALSE(off.wanted());
	CHECK(off.open(&error));
	CHECK(off.close(&error));
	CHECK(error.empty());

	const ScratchFolder scratch;
	const std::string missing = scratch.file("no-such-folder") + "/objects.txt";
	PeerOracleLog::File bad("--object-log", missing);
	CHECK(bad.wanted());
	CHECK_FALSE(bad.open(&error));
	CHECK(error == "cannot open the --object-log file " + missing);

	error.clear();
	const std::string path = scratch.file("draws.txt");
	PeerOracleLog::File log("--draw-log", path);
	REQUIRE(log.open(&error));
	log.out() << "1 I 0 1 0 A.cpp:1\n";
	CHECK(log.close(&error));
	CHECK(error.empty());
	CHECK(readFile(path) == "1 I 0 1 0 A.cpp:1\n"); // LF on every OS
}

#ifdef OPENBFME_PEER_EXE
namespace
{
const char kMounting[] = "openbfme_peer: the retail mount failed (a headless peer needs every archive a rendering peer reads, the W3D archives included):";
const char kLogsNeedSolo[] = "openbfme_peer: --draw-log and --object-log require --solo";
const char kRulesNeedSetup[] = "openbfme_peer: --lobby-rules requires --solo, --host, or --lan-host";

// the first line the peer prints for these arguments, over installs that do not exist
std::string firstLine(const std::string &args)
{
	const ScratchFolder scratch;
	const std::string out = scratch.file("out.txt");
	CHECK(processtest::runCommand(std::string("\"") + OPENBFME_PEER_EXE + "\" --rotwk no-such-rotwk --bfme2 no-such-bfme2 " + args + " > \"" + out + "\" 2>&1") == 1);
	const std::vector<std::string> lines = linesOf(readFile(out));
	return lines.empty() ? std::string() : lines.front();
}
} // namespace

TEST_CASE("openbfme_peer: --draw-log and --object-log need --solo, --lobby-rules a game this peer sets up")
{
	CHECK(firstLine("--solo --draw-log d.txt") == kMounting);
	CHECK(firstLine("--solo --object-log o.txt") == kMounting);
	CHECK(firstLine("--draw-log d.txt --object-log o.txt --lobby-rules --solo") == kMounting); // the order does not matter

	CHECK(firstLine("--draw-log d.txt") == kLogsNeedSolo);
	CHECK(firstLine("--object-log o.txt") == kLogsNeedSolo);
	CHECK(firstLine("--replay g.replay --draw-log d.txt") == kLogsNeedSolo);
	CHECK(firstLine("--retail-replay g.BfME2Replay --object-log o.txt") == kLogsNeedSolo);
	CHECK(firstLine("--host 27900 --draw-log d.txt") == kLogsNeedSolo);
	CHECK(firstLine("--solo --draw-log") == "openbfme_peer: --draw-log needs a value");
	CHECK(firstLine("--solo --object-log") == "openbfme_peer: --object-log needs a value");

	CHECK(firstLine("--host 27900 --lobby-rules") == kMounting);
	CHECK(firstLine("--lan-host --lobby-rules") == kMounting);
	CHECK(firstLine("--lobby-rules") == kRulesNeedSetup);
	CHECK(firstLine("--join 127.0.0.1:1 --lobby-rules") == kRulesNeedSetup);
	CHECK(firstLine("--lan-join --lobby-rules") == kRulesNeedSetup);
	CHECK(firstLine("--replay g.replay --lobby-rules") == kRulesNeedSetup);
	// --host does not make these a hosted game: an online START and a joined game (--host 0 hosts nothing) bring their own setup
	CHECK(firstLine("--online-start g.json --host 27900 --lobby-rules") == kRulesNeedSetup);
	CHECK(firstLine("--join 127.0.0.1:1 --host 0 --lobby-rules") == kRulesNeedSetup);
	CHECK(firstLine("--host 0 --lobby-rules") == kRulesNeedSetup);
	CHECK(firstLine("--solo --lobby-rules --cash 1500") ==
		"openbfme_peer: --lobby-rules and --cash are mutually exclusive (the InitialResources rule is the starting cash)");
	CHECK(firstLine("--solo --cash 1500") == kMounting);
}

TEST_CASE("peer oracle log retail: a --solo game's logs hold every draw and object, leave the game as it is, and --lobby-rules starts it with 1000 resources")
{
	const std::string rotwk = PathIO::environment("ROTWK_INSTALL"), bfme2 = PathIO::environment("BFME2_INSTALL");
	if (rotwk.empty() || bfme2.empty())
	{
		retailtest::printSkip("peer oracle log retail");
		return;
	}
	const ScratchFolder scratch;
	auto run = [&](const std::string &name, const std::string &more) {
		return processtest::runCommand(std::string("\"") + OPENBFME_PEER_EXE + "\" --rotwk \"" + rotwk + "\" --bfme2 \"" + bfme2 +
			"\" --solo --map \"maps/map mp evendim/map mp evendim.map\" --seed 1234 --slot human,FactionMen,1,0 --slot brutal,FactionMordor,2,1 --frames 12"
			" --rng rotwk --lobby-rules --telemetry-interval 1 --telemetry \"" + scratch.file((name + ".jsonl").c_str()) + "\" --hashes \"" +
			scratch.file((name + ".hashes").c_str()) + "\" --report \"" + scratch.file((name + ".report").c_str()) + "\" " + more);
	};
	const std::string drawPath = scratch.file("draws.txt"), objectPath = scratch.file("objects.txt");
	auto plain = std::async(std::launch::async, [&] { return run("plain", "--logic-threads 1"); });
	CHECK(run("logged", "--logic-threads 4 --draw-log \"" + drawPath + "\" --object-log \"" + objectPath + "\"") == 0);
	CHECK(plain.get() == 0);

	// the logs change nothing: every frame's state hash and generator state, and the telemetry, are the unlogged game's
	const std::string hashes = readFile(scratch.file("logged.hashes")), telemetry = readFile(scratch.file("logged.jsonl"));
	CHECK(hashes == readFile(scratch.file("plain.hashes")));
	CHECK(telemetry == readFile(scratch.file("plain.jsonl")));

	// --lobby-rules: both players start with the InitialResources rule's 1000 (--cash's default is 1500)
	const std::string firstRecord = telemetry.substr(0, telemetry.find('\n'));
	std::vector<std::string> money;
	const std::string key = "\"money\":";
	for (size_t at = firstRecord.find(key); at != std::string::npos; at = firstRecord.find(key, at + 1))
	{
		const size_t value = at + key.size();
		money.push_back(firstRecord.substr(value, firstRecord.find(',', value) - value));
	}
	CHECK(money == std::vector<std::string>{ "1000", "1000" });

	// the draw log is complete: a second generator with the game's seed, making the logged calls in order, returns the logged results and is in the game's
	// own state (the --hashes file's third column) after each frame. One draw missing or out of order and both differ from there on
	const std::vector<std::string> draws = linesOf(readFile(drawPath));
	GameLogicRandom replay(RandomAlgorithm::RotWK_GameDat_LCG);
	replay.initGameLogicRandom(1234, -1);
	replay.enableCallLog(true);
	size_t at = 0, wrongResults = 0;
	unsigned frames = 0;
	for (const std::string &row : linesOf(hashes))
	{
		std::istringstream hashRow(row);
		std::string frame, state, generator;
		hashRow >> frame >> state >> generator;
		CHECK(frame == std::to_string(++frames)); // the loaded game is at frame 1
		for (; at < draws.size() && draws[at].rfind(frame + " ", 0) == 0; ++at)
		{
			std::istringstream call(draws[at]);
			std::string callFrame, kind, low, high, result, site;
			call >> callFrame >> kind >> low >> high >> result >> site;
			const size_t colon = site.rfind(':');
			REQUIRE_MESSAGE(colon != std::string::npos, draws[at]);
			const std::string file = site.substr(0, colon);
			if (kind == "R")
			{
				replay.getValueReal(std::strtof(low.c_str(), nullptr), std::strtof(high.c_str(), nullptr), file.c_str(), std::atoi(site.c_str() + colon + 1));
			}
			else
			{
				replay.getValue(std::atoi(low.c_str()), std::atoi(high.c_str()), file.c_str(), std::atoi(site.c_str() + colon + 1));
			}
			std::ostringstream again;
			PeerOracleLog::writeDraws(replay, frames, again);
			// a real call's bounds are logged with six digits (a full turn is 6.28319), so its result can only be made again from bounds that are exact
			const bool exactBounds = kind == "I" || (low == "0" && high == "1");
			wrongResults += exactBounds && again.str() != draws[at] + "\n" ? 1 : 0;
		}
		std::uint32_t digest = 0x811C9DC5u;
		for (std::uint32_t word : replay.seedArray())
		{
			digest = (digest ^ word) * 0x01000193u;
		}
		char text[16];
		std::snprintf(text, sizeof(text), "0x%08X", digest);
		CHECK_MESSAGE(generator == text, "frame " << frame);
	}
	CHECK(frames == 12);
	CHECK(at == draws.size());
	CHECK(wrongResults == 0);
	// the first draws are the ones the original RotWK 2.01 makes with this seed, map and slots (measured by tracing it)
	REQUIRE(draws.size() > 5); // tolerance: how many draws the later frames make is the simulation's business, not the log's
	CHECK(std::vector<std::string>(draws.begin(), draws.begin() + 5) == std::vector<std::string>{ "1 I 0 10 3 ScriptEngine.cpp:2740", "1 I 0 10 0 ScriptEngine.cpp:2740",
			"1 I 0 10 3 ScriptEngine.cpp:2740", "1 I 0 10 0 ScriptEngine.cpp:2740", "1 I 0 10 5 ScriptEngine.cpp:2740" });

	// the object log: the map's first objects where the map places them, and in the last frame as many as the game's report counts
	const std::vector<std::string> objects = linesOf(readFile(objectPath));
	REQUIRE(objects.size() > 3); // tolerance: the exact count of the last frame is checked below
	CHECK(std::vector<std::string>(objects.begin(), objects.begin() + 3) == std::vector<std::string>{ "1 1 CaptureFlag 4102.0820 1489.7566 80.0000",
			"1 2 Outpost 3980.6218 1478.6799 80.0000", "1 3 CaptureFlag 3482.6973 4073.1816 80.0000" });
	size_t inLastFrame = 0;
	for (const std::string &line : objects)
	{
		inLastFrame += line.rfind("12 ", 0) == 0 ? 1 : 0;
	}
	CHECK(readFile(scratch.file("logged.report")).find("\nobjects " + std::to_string(inLastFrame) + "\n") != std::string::npos);
}
#endif
