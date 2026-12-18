// OpenBFME unit tests. GPL-3.0.
// Lane MODCOMPAT-1, docs/MOD-COMPAT.md row 9 (a save and a load) with Edain 4.8.5.4: a skirmish of the mod (a scripted human, Men, and four hard AIs of the
// mod's Mordor, Dwarves, Isengard and Elves on Fall Back 8p) is recorded under the peer's identity with the mod mounted, saved (the log to F and the
// snapshot at F, as GameWorld::save_game writes it) at about frame 1500 and 3000 and played on to the last save + 1500. Each save is loaded in a fresh
// process (openbfme_peer --load-save with the same --mod-install mount), once from its snapshot and once caught up from its log (--verify-log): every
// later frame's state hash must equal the unsaved game's. A save whose snapshot is one frame older than its header says must not pass (the check of the
// test itself). A case in this process compares the saved game's hash picture with the loaded one's section, object and module by module (it named
// CastleBehavior's stored price and explicit template, missing from its xfer before version 3). Needs ROTWK_INSTALL, BFME2_INSTALL and
// OPENBFME_MOD_CORPUS holding the All In One package edain-4.8.5.4 (SKIP otherwise).

#include "doctest.h"

#include "StartTestUtil.h"

#include "Common/MiniJson.h"
#include "Common/ModMount.h"
#include "Common/PlayerList.h"
#include "Common/PlayerTemplate.h"
#include "Common/Recorder.h"
#include "Common/RetailArchivePolicy.h"
#include "Common/BuildVersion.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/System/SaveGame/SaveGameFile.h"
#include "GameClient/LiveGame.h"
#include "GameClient/MapCache.h"
#include "GameClient/GUI/Skirmish/IniSkirmishSetupSource.h"
#include "GameEngineDevice/Win32Device/Common/Win32BIGFileSystem.h"
#include "GameLogic/NewGame/NewGame.h"
#include "GameLogic/Object/Object.h"
#include "GameNetwork/LockstepDriver.h"
#include "GameNetwork/ProfileIdentity.h"
#include "Common/StateHash.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <fstream>
#include <iterator>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

#ifdef OPENBFME_PEER_EXE
namespace
{
namespace fs = std::filesystem;

const char *const kPackage = "edain-4.8.5.4";

std::string env(const char *name)
{
	const char *v = std::getenv(name);
	return v ? std::string(v) : std::string();
}

std::string processTag()
{
#ifdef _WIN32
	return std::to_string((int)_getpid());
#else
	return std::to_string((int)getpid());
#endif
}

std::string readText(const std::string &path)
{
	std::ifstream in(path, std::ios::binary);
	return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::string reportField(const std::string &report, const std::string &key)
{
	std::istringstream in(report);
	std::string line;
	while (std::getline(in, line))
	{
		if (line.rfind(key + " ", 0) == 0)
		{
			return line.substr(key.size() + 1);
		}
	}
	return "";
}

// the package folder, or "" (the SKIP) when the corpus or the package is missing
fs::path packageFolder()
{
	const std::string corpus = env("OPENBFME_MOD_CORPUS");
	if (corpus.empty() || env("ROTWK_INSTALL").empty() || env("BFME2_INSTALL").empty())
	{
		return fs::path();
	}
	const fs::path p = fs::u8path(corpus) / kPackage;
	return fs::exists(p / "openbfme-aio.json") ? p : fs::path();
}

// the install/ folders of the package's stack in priority order, as tools/mod/gap_census.py mount_args and the corpus test take them. Edain 4.8.5.4 is
// install folders only: a -mod part or an engine edit (a modified game binary) would need more arguments, so it fails here rather than mounting less
std::vector<std::string> installFolders(const fs::path &package)
{
	std::string error;
	JsonValue root;
	REQUIRE_MESSAGE(JsonValue::parse(readText((package / "openbfme-aio.json").u8string()), root, &error), error);
	const JsonValue *stack = root.get("stack");
	REQUIRE(stack != nullptr);
	REQUIRE(stack->isArray());
	std::vector<std::string> installs;
	for (const JsonValue &member : stack->array)
	{
		const JsonValue *name = member.get("folder");
		REQUIRE_MESSAGE((name && !name->string.empty()), "a stack member of the package without its folder");
		const fs::path folder = package.parent_path() / fs::u8path(name->string);
		REQUIRE_MESSAGE(!fs::is_directory(folder / "mod"), "the package has a -mod part this test does not mount: " << folder.u8string());
		if (fs::is_directory(folder / "install"))
		{
			installs.push_back((folder / "install").u8string());
		}
	}
	const JsonValue *edits = root.get("engine_edits");
	REQUIRE_MESSAGE((!edits || edits->array.empty()), "the package needs an engine edit this test does not turn on");
	REQUIRE(!installs.empty());
	return installs;
}

// a path for the peer's command line, in double quotes. The command goes through a shell (cmd.exe, /bin/sh), which still reads some characters inside
// double quotes: % on Windows, $, ` and \ on the others, and " ends the quotes on both. The package's folders come from its openbfme-aio.json, so a path
// with one of them fails the test by name instead of reaching the shell
std::string shellQuoted(const std::string &path)
{
#ifdef _WIN32
	const char *const special = "\"%\r\n";
#else
	const char *const special = "\"$`\\\r\n";
#endif
	REQUIRE_MESSAGE(path.find_first_of(special) == std::string::npos, "a path the test does not pass through the shell: " << path);
	return "\"" + path + "\"";
}

std::string peerMountArgs(const std::vector<std::string> &installs)
{
	std::string args;
	for (const std::string &i : installs)
	{
		args += " --mod-install " + shellQuoted(i);
	}
	return args;
}

int runPeer(const std::string &args)
{
	const std::string cmd = shellQuoted(OPENBFME_PEER_EXE) + " --rotwk " + shellQuoted(env("ROTWK_INSTALL")) + " --bfme2 " + shellQuoted(env("BFME2_INSTALL")) + " " + args;
#ifdef _WIN32
	return std::system(("\"" + cmd + "\"").c_str());
#else
	const int rc = std::system(cmd.c_str());
	return WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
#endif
}

// the game world as the peer builds it with --mod-install (openbfme_peer.cpp loadWorld): the verified 2.01 + 1.06 archives, the install overlay over them,
// the object world, the map objects, the player templates, the creation hooks, the game settings and the map cache of the merged file system
struct ModWorld
{
	retailtest::Mount mount;
	starttest::Shared shared;
	std::vector<MapCacheEntry> maps;
	std::string mountArgs;
};

std::unique_ptr<ModWorld> loadModWorld(const std::vector<std::string> &installs)
{
	auto w = std::make_unique<ModWorld>();
	std::string error;
	std::vector<RetailInstall> retail(2);
	retail[0].label = "rotwk";
	retail[0].root = env("ROTWK_INSTALL");
	retail[1].label = "bfme2";
	retail[1].root = env("BFME2_INSTALL");
	REQUIRE_MESSAGE(RetailArchivePolicy::loadBuiltin("rotwk-201", retail[0].policy, &error), error);
	REQUIRE_MESSAGE(RetailArchivePolicy::loadBuiltin("bfme2-106", retail[1].policy, &error), error);
	Win32BIGFileSystem pure;
	RetailMountOptions ro;
	ro.md5CachePath = (fs::temp_directory_path() / "openbfme-modcompat-save-retail-md5.tsv").u8string();
	const RetailMountReport rr = MountRetailArchives(pure, retail, ro);
	REQUIRE_MESSAGE(rr.ok, (rr.errors.empty() ? std::string() : rr.errors.front()));
	auto merged = std::make_unique<Win32BIGFileSystem>();
	ModMountOptions mo;
	mo.md5CachePath = (fs::temp_directory_path() / "openbfme-modcompat-save-mod-md5.tsv").u8string();
	const ModMountReport im = MountInstallOverlay(*merged, rr, installs, mo);
	REQUIRE_MESSAGE(im.ok, (im.errors.empty() ? std::string() : im.errors.front()));
	w->mount.fs = std::move(merged);
	w->shared.mount = &w->mount;
	starttest::Shared &s = w->shared;
	s.world = std::make_unique<RetailObjectWorld>(*w->mount.fs);
	REQUIRE_MESSAGE(s.world->load(&s.error), s.error);
	REQUIRE_MESSAGE(MapObjectGameData::load(*w->mount.fs, s.options, &s.error), s.error);
	REQUIRE_MESSAGE(MapObjectGameData::loadPlayerTemplates(*w->mount.fs, s.options, &s.error), s.error);
	REQUIRE_MESSAGE(MapCreationHooks::load(*w->mount.fs, s.options.creationScripts, &s.error), s.error);
	REQUIRE_MESSAGE(GameLogicSettingsLoader::load(*w->mount.fs, s.settings, &s.error), s.error);
	REQUIRE_MESSAGE(IniSkirmishSetupSource::loadMapCache(*w->mount.fs, w->maps, &error), error);
	w->mountArgs = peerMountArgs(installs);
	return w;
}

int templateIndex(const PlayerTemplateStore &store, const std::string &name)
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

std::string templateNames(const PlayerTemplateStore &store)
{
	std::string out;
	for (int i = 0; i < store.getPlayerTemplateCount(); ++i)
	{
		out += " " + store.getNthPlayerTemplate(i)->getName();
	}
	return out;
}

// a human (slot 0, Men) and four hard AIs of the mod (Mordor, Dwarves, Isengard, Elves) on the 8-player Fall Back, every player on a team of its own
NewGameMessage edainMessage(const ModWorld &w, std::uint32_t seed)
{
	NewGameMessage m;
	m.game.mapName = "maps/map mp fall back 8p/map mp fall back 8p.map";
	m.game.seed = seed;
	m.game.startingCash = 1500;
	const PlayerTemplateStore &templates = w.shared.world->setupPlayerTemplates(); // as the peer's prepareNewGame reads them
	const char *factions[5] = { "FactionMen", "FactionMordor", "FactionDwarves", "FactionIsengard", "FactionElves" };
	for (int i = 0; i < 5; ++i)
	{
		SkirmishGameSlot &sl = m.game.slots[(size_t)i];
		sl.state = i == 0 ? SLOT_PLAYER : SLOT_HARD_AI;
		sl.name = i == 0 ? u"Human" : u"Computer";
		sl.playerTemplate = templateIndex(templates, factions[i]);
		REQUIRE_MESSAGE(sl.playerTemplate != -1, factions[i] << " is not one of the mod's player templates:" << templateNames(templates));
		sl.startPos = i;
		sl.color = i;
		sl.teamNumber = i;
	}
	return m;
}

// every 20 frames the human's first ten mobile objects are selected and moved around its start (every third time an attack-move): a function of the
// game's state, so the unsaved game and a loaded one issue the same commands when their states are the same (test_save2_retail.cpp's scripted human)
void humanCommands(LiveGame &game, CommandList &out)
{
	const UnsignedInt f = game.frame();
	if (f == 0 || f % 20 != 0)
	{
		return;
	}
	GameLogic &logic = game.logic();
	const Player *human = nullptr;
	for (int i = 0; i < logic.players().getPlayerCount(); ++i)
	{
		const Player *p = logic.players().getNthPlayer(i);
		if (p->getPlayerType() == PLAYER_HUMAN && p->getPlayerTemplate() && p->getPlayerTemplate()->m_playableSide)
		{
			human = p;
		}
	}
	REQUIRE(human != nullptr);
	GameMessage sel(MSG_CREATE_SELECTED_GROUP, human->getPlayerIndex());
	sel.appendBooleanArgument(true);
	Coord3D at{ 0, 0, 0 };
	int n = 0;
	for (Object *o = logic.getFirstObject(); o && n < 10; o = o->getNextObject())
	{
		if (o->getControllingPlayer() == human && !o->isEffectivelyDead() && !o->isKindOfName("STRUCTURE"))
		{
			sel.appendObjectIDArgument(o->getID());
			at = *o->getPosition();
			++n;
		}
	}
	if (n == 0)
	{
		return;
	}
	out.append(sel);
	GameMessage mv((f / 20) % 3 == 2 ? MSG_DO_ATTACKMOVETO : MSG_DO_MOVETO, human->getPlayerIndex());
	at.x += (f / 20) % 2 ? 120.0f : -120.0f;
	at.y += 60.0f;
	at.z = logic.getGroundHeight(at.x, at.y);
	mv.appendLocationArgument(at);
	out.append(mv);
}

struct Saved
{
	std::string name, path;
	UnsignedInt frame = 0;
};

// the recorded game, once per process (the cases share it); its files carry the process id and are removed when the process ends
struct EdainGame
{
	bool recorded = false;
	std::string fullPath, mountArgs;
	std::vector<Saved> saves; ///< "1500", "3000" and "early" (the snapshot of the frame before the header's)
	std::vector<std::string> writerErrors;
	UnsignedInt startFrame = 0, lastFrame = 0;
	std::uint32_t finalHash = 0;
	double recordSeconds = 0.0;
	void removeFiles()
	{
		for (const Saved &t : saves)
		{
			std::remove(t.path.c_str());
		}
		if (!fullPath.empty())
		{
			std::remove(fullPath.c_str());
		}
	}
	~EdainGame() { removeFiles(); }
	const Saved *find(const std::string &name) const
	{
		for (const Saved &t : saves)
		{
			if (t.name == name)
			{
				return &t;
			}
		}
		return nullptr;
	}
};

const int kSaveAt[2] = { 1500, 3000 }; // logic frames after the start
const int kAfterLast = 1500;

const EdainGame &edainGame(const fs::path &package)
{
	static EdainGame game;
	if (game.recorded)
	{
		return game;
	}
	game.removeFiles();
	game = EdainGame();
	const auto t0 = std::chrono::steady_clock::now();
	std::string error;
	const std::string tag = processTag();
	const std::vector<std::string> installs = installFolders(package);
	game.mountArgs = peerMountArgs(installs);
	// the peer's identity with the mod mounted (its archives and mod lines, hashed): the game is recorded under it, so the saves are this build's in
	// the fresh process too, and a peer that mounts something else refuses the replay
	const std::string profilePath = "modcompat_save_profile_" + tag + ".txt";
	REQUIRE(runPeer("--profile-text " + shellQuoted(profilePath) + game.mountArgs) == 0);
	const ProfileIdentity profile = ProfileIdentity::fromText(readText(profilePath));
	std::remove(profilePath.c_str());
	REQUIRE(profile.version() == 3);
	std::unique_ptr<ModWorld> w = loadModWorld(installs);
	starttest::Shared &s = w->shared;
	auto context = s.world->enterContext();
	game.fullPath = "modcompat_save_full_" + tag + ".replay";
	const NewGameMessage message = edainMessage(*w, 8644u);
	{
		NewGameStart start{ RandomAlgorithm::ZH_CarryChain };
		REQUIRE_MESSAGE(NewGame::prepareNewGame(message, s.world->setupPlayerTemplates(), s.settings, w->maps, RandomAlgorithm::ZH_CarryChain, start, &error), error);
		ArchiveW3DFileSource source(*w->mount.fs);
		WW3DAssetManager assets(source);
		LiveGame live(*s.world, *w->mount.fs, assets, s.options);
		LiveGame::Options o;
		o.start = &start;
		REQUIRE_MESSAGE(live.load(o, &error), error);
		ReplayWriter writer;
		writer.setKeepCopy(true);
		ReplayHeader h;
		h.game = message;
		h.recordingSlot = 0;
		h.profile = profile;
		REQUIRE_MESSAGE(writer.open(game.fullPath, h, &error), error);
		LockstepDriver driver(nullptr, &writer);
		RegisterLogicCRCHandler(live.dispatch());
		game.startFrame = live.frame();
		live.setFrameDriver(&driver);
		// the save as GameWorld::save_game writes it: the log to F and the snapshot at F. `snapshot` overrides the snapshot (the early save's)
		auto takeSave = [&](const std::string &name, const std::vector<std::uint8_t> *snapshot) {
			Saved t;
			t.name = name;
			t.frame = live.logic().getFrame();
			t.path = "modcompat_save_" + name + "_" + tag + ".obfmesave";
			SaveGameFile save;
			const std::uint32_t hash = live.logic().computeStateHash();
			REQUIRE_MESSAGE(writer.logUpTo(t.frame, hash, save.log, &error), error);
			if (snapshot)
			{
				save.snapshot = *snapshot;
			}
			else
			{
				REQUIRE_MESSAGE(live.logic().saveSnapshot(save.snapshot, &error), error);
			}
			SaveGameHeader &sh = save.header;
			sh.buildVersion = BuildVersion::kVersion;
			sh.engineId = ProfileIdentity::buildId();
			sh.profile = profile;
			sh.executionProfile = "enhanced";
			sh.gameKind = 2;
			sh.frame = t.frame;
			sh.stateHash = hash;
			sh.description = std::string("Edain ") + name;
			sh.mapPath = message.game.mapName;
			REQUIRE_MESSAGE(save.write(t.path, &error), error);
			game.saves.push_back(t);
		};
		std::vector<std::uint8_t> frameBefore; // the snapshot of the frame before the first save (the early save's)
		const int total = kSaveAt[1] + kAfterLast;
		for (int i = 0; i < total; ++i)
		{
			humanCommands(live, live.commands());
			REQUIRE(live.advance(0.2) == 1);
			if (i + 1 == kSaveAt[0] - 1)
			{
				live.drainFrames();
				REQUIRE_MESSAGE(live.logic().saveSnapshot(frameBefore, &error), error);
			}
			if (i + 1 == kSaveAt[0] || i + 1 == kSaveAt[1])
			{
				live.drainFrames();
				takeSave(std::to_string(i + 1), nullptr);
				if (i + 1 == kSaveAt[0])
				{
					takeSave("early", &frameBefore);
				}
			}
		}
		live.drainFrames();
		game.lastFrame = live.logic().getFrame();
		game.finalHash = live.logic().computeStateHash();
		writer.close(game.lastFrame, game.finalHash);
		game.writerErrors = writer.errors();
		live.setFrameDriver(nullptr);
		MESSAGE("Edain game: " << live.logic().getObjectCount() << " objects at frame " << game.lastFrame << ", final hash " << game.finalHash);
	}
	game.recordSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
	MESSAGE("Edain game recorded (mount, world, " << (game.lastFrame - game.startFrame) << " frames) in " << game.recordSeconds << " s");
	game.recorded = true;
	return game;
}

struct FreshLoad
{
	int rc = -1;
	std::string report, errors;
	double seconds = 0.0;
};

// `captureErrors`: the peer's stderr goes to a file read into `errors` (a save refused before the report is written names its reason there only)
FreshLoad loadFresh(const EdainGame &game, const Saved &t, bool snapshot, bool captureErrors = false)
{
	FreshLoad r;
	const std::string reportPath = t.path + (snapshot ? ".report" : ".verify.report");
	const std::string errorPath = reportPath + ".stderr";
	const auto t0 = std::chrono::steady_clock::now();
	r.rc = runPeer("--load-save " + shellQuoted(t.path) + " --replay " + shellQuoted(game.fullPath) + " --report " + shellQuoted(reportPath)
		+ (snapshot ? "" : " --verify-log") + game.mountArgs + (captureErrors ? " 2> " + shellQuoted(errorPath) : std::string()));
	r.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
	r.report = readText(reportPath);
	std::remove(reportPath.c_str());
	if (captureErrors)
	{
		r.errors = readText(errorPath);
		std::remove(errorPath.c_str());
	}
	return r;
}

// one save loaded in a fresh process, from its snapshot or caught up from its log; every frame after it must hash as the unsaved game's
void edainLoad(const std::string &name, bool snapshot)
{
	const fs::path package = packageFolder();
	if (package.empty())
	{
		retailtest::printSkip("modcompat save retail (Edain 4.8.5.4: OPENBFME_MOD_CORPUS with edain-4.8.5.4, ROTWK_INSTALL, BFME2_INSTALL)");
		return;
	}
	const EdainGame &game = edainGame(package);
	CHECK(game.writerErrors.empty());
	const Saved *t = game.find(name);
	REQUIRE(t != nullptr);
	const FreshLoad r = loadFresh(game, *t, snapshot);
	char want[64];
	std::snprintf(want, sizeof(want), "0x%08X recorded 0x%08X", game.finalHash, game.finalHash);
	INFO("Edain save at frame " << t->frame << ", " << std::string(snapshot ? "from its snapshot" : "caught up from its log") << ", fresh process report:\n" << r.report);
	CHECK(r.rc == 0);
	CHECK(reportField(r.report, "save_frame") == std::to_string(t->frame));
	CHECK(reportField(r.report, "load_mode") == (snapshot ? "snapshot" : "catch_up"));
	CHECK(reportField(r.report, "catch_up_hashes") == (snapshot ? std::string("0") : std::to_string(t->frame - game.startFrame)));
	CHECK(reportField(r.report, "hashes_compared") == std::to_string(game.lastFrame - t->frame));
	CHECK(reportField(r.report, "mismatches") == "0");
	CHECK(reportField(r.report, "final_hash") == want);
	MESSAGE("Edain save at frame " << t->frame << " " << std::string(snapshot ? "from its snapshot" : "caught up from its log") << ": rc " << r.rc << ", load_mode "
								   << reportField(r.report, "load_mode") << ", hashes_compared " << reportField(r.report, "hashes_compared") << ", mismatches "
								   << reportField(r.report, "mismatches") << ", load_ms " << reportField(r.report, "load_ms") << ", fresh process "
								   << r.seconds << " s");
}
} // namespace

TEST_CASE("modcompat save retail (MOD-COMPAT row 9, Edain 4.8.5.4): the save at frame 1500 loaded from its snapshot in a fresh process with the mod "
		  "mounted plays on with every frame's hash of the unsaved game")
{
	edainLoad("1500", true);
}

TEST_CASE("modcompat save retail (MOD-COMPAT row 9, Edain 4.8.5.4): the save at frame 1500 caught up from its log in a fresh process (its snapshot "
		  "compared at F) plays on with every frame's hash of the unsaved game")
{
	edainLoad("1500", false);
}

TEST_CASE("modcompat save retail (MOD-COMPAT row 9, Edain 4.8.5.4): the save at frame 3000 loaded from its snapshot in a fresh process with the mod "
		  "mounted plays on with every frame's hash of the unsaved game")
{
	edainLoad("3000", true);
}

TEST_CASE("modcompat save retail (MOD-COMPAT row 9, Edain 4.8.5.4): the save at frame 3000 caught up from its log in a fresh process (its snapshot "
		  "compared at F) plays on with every frame's hash of the unsaved game")
{
	edainLoad("3000", false);
}

TEST_CASE("modcompat save retail (MOD-COMPAT row 9, Edain 4.8.5.4): a save whose snapshot is of the frame before its header's (written one frame too "
		  "early) does not pass: the fresh process refuses it naming the frame, from its snapshot and caught up from its log")
{
	const fs::path package = packageFolder();
	if (package.empty())
	{
		retailtest::printSkip("modcompat save retail (Edain 4.8.5.4: OPENBFME_MOD_CORPUS with edain-4.8.5.4, ROTWK_INSTALL, BFME2_INSTALL)");
		return;
	}
	const EdainGame &game = edainGame(package);
	const Saved *t = game.find("early");
	REQUIRE(t != nullptr);
	for (const bool snapshot : { true, false })
	{
		const FreshLoad r = loadFresh(game, *t, snapshot, true);
		INFO(std::string(snapshot ? "from its snapshot" : "caught up from its log") << ", fresh process report:\n" << r.report << "stderr:\n" << r.errors);
		CHECK(r.rc == 2);
		CHECK(reportField(r.report, "mismatches").empty()); // it never plays on
		// from the snapshot the load is refused before the report is written (the frame check inside LiveGame::loadSnapshot), so the reason is on
		// stderr; caught up from the log the game reaches F and its own snapshot differs from the save's (CommandLogLoad's verify mode)
		const std::string why = snapshot ? r.errors : reportField(r.report, "catch_up_failed");
		CHECK(why.find(snapshot ? "it is of frame " + std::to_string(t->frame - 1) : std::string("is not the state its log replays to")) != std::string::npos);
	}
}
namespace
{
// the diagnosis of a snapshot load whose state hash differs: every hash section, every object (its own fields and each module on its own)
struct ObjectHashes
{
	std::string templateName;
	std::uint32_t own = 0;                                  ///< the object without its modules
	std::vector<std::pair<std::string, std::uint32_t>> modules; ///< "class/tag", the module's own hash
};
struct HashPicture
{
	std::uint32_t total = 0;
	std::vector<GameLogic::StateHashSection> sections;
	std::map<ObjectID, ObjectHashes> objects;
};

HashPicture hashPicture(const GameLogic &logic)
{
	HashPicture p;
	p.total = logic.computeStateHashBreakdown(p.sections, nullptr);
	for (Object *o = logic.getFirstObject(); o; o = o->getNextObject())
	{
		ObjectHashes &oh = p.objects[o->getID()];
		oh.templateName = o->getTemplate() ? o->getTemplate()->getName() : std::string("?");
		StateHasher own;
		o->crcOmittingModules(own, [](const BehaviorModule &) { return true; });
		oh.own = own.value();
		for (const std::unique_ptr<BehaviorModule> &m : o->modules())
		{
			StateHasher h;
			m->crc(h);
			oh.modules.emplace_back(m->getModuleClassName() + "/" + (m->getModuleData() ? m->getModuleData()->getModuleTagName() : std::string()), h.value());
		}
	}
	return p;
}

std::string pictureDifference(const HashPicture &a, const HashPicture &b)
{
	std::ostringstream out;
	for (size_t i = 0; i < a.sections.size() && i < b.sections.size(); ++i)
	{
		if (a.sections[i].value != b.sections[i].value)
		{
			out << "section " << a.sections[i].name << " differs\n";
		}
	}
	std::map<std::string, int> moduleCount, ownByTemplate;
	int objects = 0;
	for (const auto &e : a.objects)
	{
		const auto it = b.objects.find(e.first);
		if (it == b.objects.end())
		{
			out << "object " << e.first << " " << e.second.templateName << " missing after the load\n";
			continue;
		}
		const ObjectHashes &x = e.second, &y = it->second;
		bool differs = x.own != y.own || x.modules.size() != y.modules.size();
		std::string which;
		for (size_t i = 0; i < x.modules.size() && i < y.modules.size(); ++i)
		{
			if (x.modules[i] != y.modules[i])
			{
				differs = true;
				which += " " + x.modules[i].first;
				++moduleCount[x.modules[i].first];
			}
		}
		if (x.own != y.own)
		{
			++ownByTemplate[x.templateName];
		}
		if (differs && objects++ < 40)
		{
			out << "object " << e.first << " " << x.templateName << (x.own != y.own ? " own fields differ;" : "") << " modules:" << which << "\n";
		}
	}
	for (const auto &e : b.objects)
	{
		if (!a.objects.count(e.first))
		{
			out << "object " << e.first << " " << e.second.templateName << " only after the load\n";
		}
	}
	out << objects << " objects differ\n";
	for (const auto &m : moduleCount)
	{
		out << "module " << m.first << " differs in " << m.second << " objects\n";
	}
	for (const auto &m : ownByTemplate)
	{
		out << "own fields of " << m.first << " differ in " << m.second << " objects\n";
	}
	return out.str();
}
} // namespace

// the diagnosis (MOD-COMPAT row 9 failed from the snapshot, 2026-12-06): the Edain game to frame 1500 in this process, its hash picture; a new game from
// the same START takes the snapshot (its frame and hash not checked); the two pictures compared section by section, object by object, module by module
TEST_CASE("modcompat save retail diagnosis (Edain 4.8.5.4): the snapshot at frame 1500 loaded into a new game in this process has the saved game's hash "
		  "picture (every section, object and module)")
{
	const fs::path package = packageFolder();
	if (package.empty())
	{
		retailtest::printSkip("modcompat save retail (Edain 4.8.5.4: OPENBFME_MOD_CORPUS with edain-4.8.5.4, ROTWK_INSTALL, BFME2_INSTALL)");
		return;
	}
	std::string error;
	std::unique_ptr<ModWorld> w = loadModWorld(installFolders(package));
	starttest::Shared &s = w->shared;
	auto context = s.world->enterContext();
	const NewGameMessage message = edainMessage(*w, 8644u);
	std::vector<std::uint8_t> snapshot;
	HashPicture saved;
	{
		NewGameStart start{ RandomAlgorithm::ZH_CarryChain };
		REQUIRE_MESSAGE(NewGame::prepareNewGame(message, s.world->setupPlayerTemplates(), s.settings, w->maps, RandomAlgorithm::ZH_CarryChain, start, &error), error);
		ArchiveW3DFileSource source(*w->mount.fs);
		WW3DAssetManager assets(source);
		LiveGame live(*s.world, *w->mount.fs, assets, s.options);
		LiveGame::Options o;
		o.start = &start;
		REQUIRE_MESSAGE(live.load(o, &error), error);
		RegisterLogicCRCHandler(live.dispatch());
		for (int i = 0; i < kSaveAt[0]; ++i)
		{
			humanCommands(live, live.commands());
			REQUIRE(live.advance(0.2) == 1);
		}
		live.drainFrames();
		REQUIRE_MESSAGE(live.logic().saveSnapshot(snapshot, &error), error);
		saved = hashPicture(live.logic());
	}
	NewGameStart start{ RandomAlgorithm::ZH_CarryChain };
	REQUIRE_MESSAGE(NewGame::prepareNewGame(message, s.world->setupPlayerTemplates(), s.settings, w->maps, RandomAlgorithm::ZH_CarryChain, start, &error), error);
	ArchiveW3DFileSource source(*w->mount.fs);
	WW3DAssetManager assets(source);
	LiveGame live(*s.world, *w->mount.fs, assets, s.options);
	LiveGame::Options o;
	o.start = &start;
	REQUIRE_MESSAGE(live.load(o, &error), error);
	REQUIRE_MESSAGE(live.loadSnapshot(snapshot, &error, [](GameLogic &) { return std::string(); }), error);
	const HashPicture loaded = hashPicture(live.logic());
	const std::string diff = pictureDifference(saved, loaded);
	MESSAGE("saved total " << saved.total << ", loaded total " << loaded.total << "\n" << diff);
	CHECK(loaded.total == saved.total);
}
#endif
