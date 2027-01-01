// OpenBFME unit tests. GPL-3.0.
// Lane SAVE-4b on the retail game (docs/SAVES.md T1, T2, T4 as far as SAVE-4b's blocks allow, and the measurement the brief asks for): a real 4-player
// skirmish (four Medium AIs on Fall Back 8p) at frame 3,000 is saved with SAVE-4b's blocks and the core, and loaded into the same START's game at frame
// 2,000: every object of the saved game is made again (the later game's objects are gone), and each object, the scheduler and the object-side subsystems
// hash as in the saved game; saving again gives the same bytes. The AI update family's modules (AIUpdateInterface and its subclasses) are SAVE-4c's: the
// test leaves them out on both sides (GameLogic::setSnapshotModuleFilter), named. The blocks' size and write time are reported.
// SKIP loudly without ROTWK_INSTALL / BFME2_INSTALL.

#include "doctest.h"

#include "StartTestUtil.h"

#include "GameEngineDevice/Win32Device/Common/Win32BIGFileSystem.h"

#include "Common/GameState.h"
#include "Common/PlayerTemplate.h"
#include "Common/StateHash.h"
#include "Common/Xfer.h"
#include "GameClient/GUI/Skirmish/IniSkirmishSetupSource.h"
#include "GameClient/LiveGame.h"
#include "GameLogic/NewGame/NewGame.h"
#include "GameLogic/Object/Object.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace
{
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

const std::vector<MapCacheEntry> &mapCache(starttest::Shared &s)
{
	static std::vector<MapCacheEntry> cache;
	if (cache.empty())
	{
		std::string error;
		REQUIRE_MESSAGE(IniSkirmishSetupSource::loadMapCache(*s.mount->fs, cache, &error), error);
	}
	return cache;
}

// SAVE-4a's game: four Medium AIs (Men, Mordor, Elves, Isengard) on the 8-player Fall Back, each on a team of its own
NewGameMessage fourPlayerMessage(const starttest::Shared &s, std::uint32_t seed)
{
	NewGameMessage m;
	m.game.mapName = "maps/map mp fall back 8p/map mp fall back 8p.map";
	m.game.seed = seed;
	m.game.startingCash = 1500;
	const char *factions[4] = { "FactionMen", "FactionMordor", "FactionElves", "FactionIsengard" };
	for (int i = 0; i < 4; ++i)
	{
		SkirmishGameSlot &sl = m.game.slots[(size_t)i];
		sl.state = SLOT_MED_AI;
		sl.name = u"Computer";
		sl.playerTemplate = templateIndex(s.world->playerTemplates(), factions[i]);
		REQUIRE(sl.playerTemplate != -1);
		sl.startPos = i;
		sl.color = i;
		sl.teamNumber = i;
	}
	return m;
}

struct Game
{
	NewGameStart start{ RandomAlgorithm::ZH_CarryChain };
	std::unique_ptr<ArchiveW3DFileSource> source;
	std::unique_ptr<WW3DAssetManager> assets;
	std::unique_ptr<LiveGame> game;
};

void load(starttest::Shared &s, const NewGameMessage &m, Game &out)
{
	std::string error;
	REQUIRE_MESSAGE(NewGame::prepareNewGame(m, s.world->playerTemplates(), s.settings, mapCache(s), RandomAlgorithm::ZH_CarryChain, out.start, &error), error);
	out.source = std::make_unique<ArchiveW3DFileSource>(*s.mount->fs);
	out.assets = std::make_unique<WW3DAssetManager>(*out.source);
	out.game = std::make_unique<LiveGame>(*s.world, *s.mount->fs, *out.assets, s.options);
	LiveGame::Options o;
	o.start = &out.start;
	REQUIRE_MESSAGE(out.game->load(o, &error), error);
}

void runTo(Game &g, UnsignedInt frame)
{
	while (g.game->logic().getFrame() < frame)
	{
		REQUIRE(g.game->advance(0.2) == 1);
		g.game->drainFrames();
	}
	REQUIRE(g.game->logic().getFrame() == frame);
}

// SAVE-4b's blocks, after the core they need loaded first (the object ids and teams), in the registry's order
const std::vector<std::string> kCore = { "obfme:TeamFactory", "obfme:Players", "obfme:GameLogic", "obfme:Random" };
const std::vector<std::string> kSave4b = { "obfme:Objects", "obfme:UpdateScheduler", "obfme:TunnelTracker", "obfme:Combat", "obfme:SellList",
	"obfme:Experience", "obfme:Invisibility", "obfme:DamageOverTime" };

std::vector<std::string> coreAndSave4b()
{
	std::vector<std::string> v = kCore;
	v.insert(v.end(), kSave4b.begin(), kSave4b.end());
	return v;
}

// the AI update family (AIUpdateInterface and its subclasses: SAVE-4c's xfers)
bool isAIUpdateFamily(const BehaviorModule &m)
{
	return const_cast<BehaviorModule &>(m).getAIUpdateInterface() != nullptr;
}

struct ObjectRecord
{
	ObjectID id;
	std::string templateName;
	std::uint32_t hash; ///< Object::crc without the AI update family's modules
	bool operator==(const ObjectRecord &o) const { return id == o.id && templateName == o.templateName && hash == o.hash; }
};

std::vector<ObjectRecord> objectRecords(const GameLogic &logic)
{
	std::vector<ObjectRecord> out;
	for (const Object *o = logic.getFirstObject(); o; o = o->getNextObject())
	{
		StateHasher h;
		o->crcOmittingModules(h, isAIUpdateFamily);
		out.push_back(ObjectRecord{ o->getID(), o->getTemplate()->getName(), h.value() });
	}
	return out;
}

std::map<std::string, std::uint32_t> sectionValues(const GameLogic &logic)
{
	std::vector<GameLogic::StateHashSection> sections;
	logic.computeStateHashBreakdown(sections, nullptr);
	std::map<std::string, std::uint32_t> out;
	for (const GameLogic::StateHashSection &s : sections)
	{
		out[s.name] = s.value;
	}
	return out;
}

// the sections SAVE-4b's blocks and the core hold entirely ("objects" holds the AI update family's modules too: compared object by object above)
const std::vector<std::string> kSave4bSections = { "frame, object ids, RNG", "players and teams", "scheduler", "combat", "sell list", "experience",
	"invisibility", "damage over time" };
} // namespace

TEST_CASE("save4b retail T1 and T2 (SAVE-4b's part): a 4-player skirmish at frame 3,000 loads into the same START's game at frame 2,000; every object, "
		  "the scheduler and the object-side subsystems hash as saved, and the snapshot saves the same bytes again; the size and write time are reported")
{
	OPENBFME_REQUIRE_START(s);
	const NewGameMessage m = fourPlayerMessage(*s, 4190);
	// the loaded game has a world of its own (one live game per world, S-3808); its loads and queries run with its world's stores selected
	starttest::Shared *peer = starttest::peerWorld();
	REQUIRE(peer);
	REQUIRE_MESSAGE(peer->world, peer->error);
	Game a, b;
	load(*s, m, a);
	{
		auto peerContext = peer->world->enterContext();
		load(*peer, m, b);
	}
	runTo(a, 3000);
	runTo(b, 2000);
	GameLogic &la = a.game->logic();
	GameLogic &lb = b.game->logic();
	la.setSnapshotModuleFilter(isAIUpdateFamily);
	lb.setSnapshotModuleFilter(isAIUpdateFamily);

	const std::vector<ObjectRecord> saved = objectRecords(la);
	const std::map<std::string, std::uint32_t> savedSections = sectionValues(la);
	// the game at 2,000 differs in each compared part (the load must change it): its objects, and every section the game changed in those 1,000 frames
	REQUIRE_FALSE(objectRecords(lb) == saved);
	std::set<ObjectID> laterIds, earlierIds;
	for (const ObjectRecord &r : saved)
	{
		laterIds.insert(r.id);
	}
	for (const Object *o = lb.getFirstObject(); o; o = o->getNextObject())
	{
		earlierIds.insert(o->getID());
	}
	size_t made = 0, gone = 0;
	for (ObjectID id : laterIds)
	{
		made += earlierIds.count(id) ? 0 : 1;
	}
	for (ObjectID id : earlierIds)
	{
		gone += laterIds.count(id) ? 0 : 1;
	}
	REQUIRE(made > 0); // tolerance: a precondition, the game created objects between the two frames (the load must make them; their number is the game's)
	REQUIRE(gone > 0); // tolerance: a precondition, the game destroyed objects between the two frames (the load must remove them)

	std::vector<std::uint8_t> stream;
	la.gameState().saveBlocks(coreAndSave4b(), stream);
	{
		auto peerContext = peer->world->enterContext();
		lb.gameState().loadBlocks(coreAndSave4b(), stream);

		CHECK(lb.getFrame() == 3000);
		CHECK(lb.getObjectCount() == la.getObjectCount());
		const std::vector<ObjectRecord> loaded = objectRecords(lb);
		REQUIRE(loaded.size() == saved.size());
		size_t differing = 0;
		for (size_t i = 0; i < saved.size(); ++i)
		{
			if (!(loaded[i] == saved[i]))
			{
				if (differing < 10)
				{
					MESSAGE("object " << i << ": saved " << saved[i].id << " '" << saved[i].templateName << "' " << saved[i].hash << ", loaded " << loaded[i].id << " '"
						<< loaded[i].templateName << "' " << loaded[i].hash);
				}
				++differing;
			}
		}
		CHECK(differing == 0);
		const std::map<std::string, std::uint32_t> loadedSections = sectionValues(lb);
		for (const std::string &name : kSave4bSections)
		{
			CHECK_MESSAGE(loadedSections.count(name) == savedSections.count(name), name);
			if (savedSections.count(name) == 1 && loadedSections.count(name) == 1)
			{
				CHECK_MESSAGE(loadedSections.at(name) == savedSections.at(name), name);
			}
		}
		// T2: the loaded game saves the same bytes
		std::vector<std::uint8_t> again;
		lb.gameState().saveBlocks(coreAndSave4b(), again);
		CHECK(again == stream);
	}

	// the measurement (no threshold): each SAVE-4b block's size and the blocks' write time, the best of 20 (the AI update family's modules are left out: their
	// state is SAVE-4c's)
	std::string sizes;
	size_t total = 0;
	for (const std::string &t : kSave4b)
	{
		std::vector<std::uint8_t> one;
		la.gameState().saveBlocks({ t }, one);
		const size_t payload = one.size() - 16 - 7; // without the stream's 16-byte header and the 7-byte end token
		total += payload;
		sizes += t + " " + std::to_string(payload) + " B; ";
	}
	double best = 1e9;
	for (int i = 0; i < 20; ++i)
	{
		const auto t0 = std::chrono::steady_clock::now();
		std::vector<std::uint8_t> w;
		la.gameState().saveBlocks(kSave4b, w);
		const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
		best = ms < best ? ms : best;
	}
	MESSAGE("SAVE-4b blocks of a 4-player skirmish at frame 3000 (" << la.getObjectCount() << " objects; made again " << made << ", removed " << gone
		<< "): " << total << " bytes (" << sizes << "), written in " << best << " ms (best of 20)");
}

TEST_CASE("save4b retail T4: a real 4-player skirmish's snapshot is written (SAVE-4c and 4d merged, SAVE-4e); every module class of its objects saves "
		  "with an xfer of its own, the AI update family's (SAVE-4e) included")
{
	OPENBFME_REQUIRE_START(s);
	Game g;
	load(*s, fourPlayerMessage(*s, 4191), g);
	runTo(g, 1500);
	GameLogic &logic = g.game->logic();
	std::vector<std::uint8_t> out;
	std::string error;
	REQUIRE_MESSAGE(logic.saveSnapshot(out, &error), error);
	// lane SAVE-4e: without the filter every module saves, the AI update family through its own classes' xfers (their state is obfme:AIWorld's)
	std::vector<std::uint8_t> stream;
	logic.gameState().saveBlocks(coreAndSave4b(), stream);
	CHECK(!stream.empty());
	// with the AI update family left out, every module of every object saves through its own class's xfer (Object::xfer refuses an inherited one)
	logic.setSnapshotModuleFilter(isAIUpdateFamily);
	std::set<std::string> classes, aiClasses;
	for (const Object *o = logic.getFirstObject(); o; o = o->getNextObject())
	{
		for (const std::unique_ptr<BehaviorModule> &m : o->modules())
		{
			(isAIUpdateFamily(*m) ? aiClasses : classes).insert(m->getModuleClassName());
		}
	}
	stream.clear();
	logic.gameState().saveBlocks(coreAndSave4b(), stream);
	std::string list;
	for (const std::string &c : classes)
	{
		list += c + " ";
	}
	std::string aiList;
	for (const std::string &c : aiClasses)
	{
		aiList += c + " ";
	}
	MESSAGE("module classes saved: " << classes.size() << ": " << list);
	// the exact inventory of this game's module classes (the INI class names; the unported ones save through their shell's xfer, S-140). Re-measured by
	// SAVE-4e on the merged trees (archive b5c2095d, then 612cff02 with merge queue q16's pathfinder patch), the same on the Deck and a CI gate: the
	// AIs' play changed since 0a18ec56, so this game at frame 1,500 has no CommandButtonHuntUpdate, AutoHealBehavior or RepairSpecialPower object.
	// Lane SUMMON-1 (the OCLs' retail random draws and DoCommandUpgrade's rock-throw toggles move the AIs' game): it has a CommandButtonHuntUpdate object again
	// Lane AI5 (the AIs buy their structures' and units' upgrades and fortress expansions, and save money for heroes): those three classes are back
	// Merge queue q22 (SUMMON-1 + FX-4 + AI5 + NUGGET-1, measured on the merged tree on srv1): SUMMON-1's OCL draws and AI5's purchases together move the
	// AIs' game again: at frame 1,500 it has no AutoHealBehavior object
	// AIs' play changed since 0a18ec56, so this game at frame 1,500 had no CommandButtonHuntUpdate, AutoHealBehavior or RepairSpecialPower object; lane
	// TARGET-1 (retail's target search and mood-scan cadence) changes the fights, and the game at frame 1,500 holds those three again
	// Lane ATTACKPATH-1 (the AIs' fights move with RotWK's attack paths and the towards-goal corridor term): at frame 1,500 the game now has AutoHealBehavior
	// and CommandButtonHuntUpdate objects and no cavalry horde (HorseHordeContain) or horde crush warning (HordeNotifyTargetsOfImminentProbableCrushingUpdate)
	// Merge queue q23 (TARGET-1 + ATTACKPATH-1 + FLANK-1 + PRODUCTION1 + LUMBER1 on q22's tree, measured once): the inventory is q22's again (no AutoHealBehavior)
	// Lane OFFMAP-1 (RotWK's idle state RW 0x745A64 does not snap the start units onto cell centres as ZH's did at frame <= 1): the AIs' play moved
	// again, and AutoHealBehavior and RepairSpecialPower are back (112 classes, measured)
	// Merge queue q26 (community #73 / #74, BANNER-1, SIEGE-1 and the rest, measured once on the merged tree): a CommandButtonHuntUpdate object again (113)
	// Merge queue q27 (LOS-1's terrain line of sight, measured at each merge point): no CommandButtonHuntUpdate object; a crush warning
	// (NotifyTargetsOfImminentProbableCrushingUpdate), a respawning hero (RespawnBody / RespawnUpdate) and a mount toggle (ToggleMountedSpecialAbilityUpdate)
	// instead (116)
	// Merge queue q28 (#117's fortress module in the update schedule, #124 and the archive's plain batch; measured once on the merged tree and at each merge
	// point): now also CommandButtonHuntUpdate; no HordeDispatchSpecialPower, NotifyTargetsOfImminentProbableCrushingUpdate, RespawnBody, RespawnUpdate, ToggleMountedSpecialAbilityUpdate object (112)
	// Merge queue q29 (measured once on the merged tree and at each merge point; the frame-3000 census follows the AIs' play, which every simulation item of the
	// batch moves: DEVPORT-SIM 111, PATHPRIO-1 110, community #113 113, IDLEMOTION-1 113, FBSIM-1 112): a HordeDispatchSpecialPower and a PillageModule
	// object; no AutoHealBehavior or RepairSpecialPower object (112)
	// Merge queue q31 (measured once on the merged tree and at each merge point; #68's ambient wanderers draw from the game's random numbers and move the AIs'
	// play): an AutoHealBehavior and a RepairSpecialPower object again; no PillageModule object (113)
	// Lane BFME2CAMP1 on main's tree (a destroyed creep lair leaves its hole and is rebuilt, RebuildHoleExposeDie RW 0x889AAF / RebuildHoleBehavior RW
	// 0x8868C2, so the AIs' play moves; measured on a CI host): a salvage crate now stands at frame 3000 (DeletionUpdate, SalvageCrateCollide) (114)
	// Merge queue q32 (measured once on the merged tree and at each merge point): #137's rebuild holes move the AIs' play; a salvage crate stands at frame
	// 3000 (SalvageCrateCollide) and the rest is q31's inventory (115)
	// Lane MODCOMPAT-MOD1 (measured at GeometryUpgrade's commit, a CI host): GeometryUpgrade (the structures' own level footprints move the AIs' play): now also
	// AutoHealBehavior (113)
	// Lane MODCOMPAT-MOD1 (measured at RebuildHoleExposeDie's commit, a CI host): RebuildHoleExposeDie / RebuildHoleBehavior (the dead Wild structures leave
	// their holes, RW 0x889AAF, and the AIs rebuild them, RW 0x90D16A: the AIs' play moves): now also DeletionUpdate, SalvageCrateCollide; no PillageModule
	// object (114)
	// Lane MODCOMPAT-MOD1 (measured at CritterEmitterUpdate's commit, a CI host): CritterEmitterUpdate (a unit walking into a BirdEmitter draws the logic random
	// for its FXList and OCL, RW 0x8CD297, and the OCL makes objects: the shared random stream and the AIs' play move): now also PillageModule,
	// RepairSpecialPower (116)
	// Lane MODCOMPAT-MOD1 (measured at ClickReactionBehavior's commit, a CI host): ClickReactionBehavior (the trolls' update module, RW 0x85C704, in the logic's
	// sleepy update vectors, RW 0x62E982, reorders the modules' updates: the AIs' play moves): no AutoHealBehavior, CommandButtonHuntUpdate,
	// HordeNotifyTargetsOfImminentProbableCrushingUpdate, HorseHordeContain object (112)
	// Lane MODCOMPAT-MOD1 (measured at PickupStuffUpdate's commit, a CI host): PickupStuffUpdate (every horde's update in the sleepy update vectors, RW
	// 0x62E982, and the AI hordes' crate scans move the AIs' play): now also AutoHealBehavior (113)
	// Lane MODCOMPAT-MOD1 (measured at BoredUpdate's commit, a CI host): BoredUpdate (the trolls' logic random draw at creation, RW 0x899F1F, and their bored
	// power, RW 0x899F9D, move the AIs' play): no AutoHealBehavior, RepairSpecialPower object (111)
	// Lane MODCOMPAT-MOD1 (measured at SalvageCrateCollide's commit, a CI host): SalvageCrateCollide (the AI hordes collect the crates and treasure chests they
	// walk to, RW 0x8C06B6, so no crate is left and their pick-ups end): no DeletionUpdate, SalvageCrateCollide object (109)
	// Merge queue q33 (measured once on the merged tree and at each merge point): MODCOMPAT-MOD1 (its AI hordes collect the crates they walk to, RW 0x8C06B6)
	// and #133 move the AIs' play: no salvage crate stands at frame 3000 (no DeletionUpdate, SalvageCrateCollide), no CommandButtonHuntUpdate or
	// SiegeDeployHordeSpecialPower object; the rest is q32's inventory (111)
	// Merge queue q34 (measured once on the merged tree and at each merge point; SPELLFIX-1 and #160 keep the census): #161's block search moves the AIs'
	// play: a CommandButtonHuntUpdate and a SiegeDeployHordeSpecialPower object; no HordeNotifyTargetsOfImminentProbableCrushingUpdate or HorseHordeContain
	// object (111)
	// Merge queue q35 (measured once on the merged tree and at each merge point; SIMSMALL-1, #178 and #179 keep the census): #132's melee reach moves the
	// AIs' play: a salvage crate stands at frame 3000 (DeletionUpdate, SalvageCrateCollide) and a RebuildHoleBehavior object (114)
	// Lane PATH-REBUILD (the found paths rebuilt from their optimised nodes, RW 0x767B0E, move the AIs' play; measured twice on the lane's tree): no salvage
	// crate stands at frame 3000 (no DeletionUpdate, SalvageCrateCollide), no RebuildHoleBehavior or RepairSpecialPower object; a
	// HordeNotifyTargetsOfImminentProbableCrushingUpdate and a HorseHordeContain object (112); with the arc's segment count at x87 precision control 24 (RW 0x765E00; measured twice on the lane's tree) also no
	// CommandButtonHuntUpdate, HordeDispatchSpecialPower, HordeNotifyTargetsOfImminentProbableCrushingUpdate or HorseHordeContain object (108)
	// Merge queue q37 (#187's rebuilt paths on top of WARG-1, measured once on the merged tree): a HordeNotifyTargetsOfImminentProbableCrushingUpdate and a
	// HorseHordeContain object again (109)
	// Merge queue q38 (LOCODIST-1's retail locomotor distance to the goal, RW 0x664127, moves the AIs' play; measured once on the merged tree and at each merge point, #172 keeps the census): a
	// CommandButtonHuntUpdate and a HordeDispatchSpecialPower object; no HordeNotifyTargetsOfImminentProbableCrushingUpdate or HorseHordeContain object (109)
	// Merge queue q41 (DECOMPFIX-1104B: AIMAIM-1's aim, RW 0x75232F, with BUMP-1's give-way rules and STARTRANGE-1's start range, moves the AIs' play;
	// measured once on the merged tree and at its merge point, NECRODIE-1 keeps the census): no CommandButtonHuntUpdate object; an AutoHealBehavior,
	// HordeNotifyTargetsOfImminentProbableCrushingUpdate, HorseHordeContain and RepairSpecialPower object (112)
	// Merge queue q42 (CASTLEATK-1: nothing attacks an object with the status UNATTACKABLE, RW 0x6C9207, with ATKSTATE-1a's attack-state gates, moves the
	// AIs' play; measured once on the merged tree and at each merge point, #216, #220 and #225 keep the census): no
	// HordeNotifyTargetsOfImminentProbableCrushingUpdate or HorseHordeContain object (110)
	// Merge queue q43 (#231's DEFENSIVE tactic moves the AIs' play; measured once on the merged tree, the census moves from #231's merge point on): a CommandButtonHuntUpdate
	// object again; no AutoHealBehavior or RepairSpecialPower object (109)
	// Merge queue q49 (DECOMPFIX-1109's FLEECHASE-1, the chase of a fleeing target goes on, moves the AIs' play; measured once on the merged tree, the only
	// item): no CommandButtonHuntUpdate or HordeDispatchSpecialPower object; an AutoHealBehavior and RepairSpecialPower object (109)
	// Merge queue q52 (#294's SlaughterHordeContain under the citadels moves the 4-AI play; measured once on the merged tree and at #294 / #295's merge
	// point, #297 and #298 keep it): a HordeDispatchSpecialPower object again; no AutoHealBehavior object (109)
	// Lane VISIONDEF-1 (the vision height bonus with RotWK's ThingTemplate defaults and per-object ground reference, RW 0x73FB7A / 0x69264D: every unit's sight
	// moves the 4-AI play; measured on the lane's tree): a CommandButtonHuntUpdate, AutoHealBehavior, HordeNotifyTargetsOfImminentProbableCrushingUpdate and
	// HorseHordeContain object; no RepairSpecialPower object (112)
	// pin: lane FIRINGTRACKER-1 (the FiringTracker read on the bytes, RW 0x8E326D / 0x8E30DD: a weapon without ContinuousFireCoast keeps its shot count between shots instead of losing it on every AI update, so a PER_ATTACK pre-attack delay, RW 0x68C54E -> 0x8E2E12, is paid on the first shot at a target only; the tracker runs as the PHASE_FINAL FiringTrackerHelper; measured on the lane's tree): the 4-AI play moves: a RebuildHoleBehavior object; no AutoHealBehavior or HordeDispatchSpecialPower object (111)
	// pin: merge queue q64 (measured once on the merged tree and at each merge point: #334's builders turn to face the site before they build or repair, RW 0x88DD3E / 0x88DA7A, so every AI build starts a few frames later and the AI game moves; #341 keeps it, FIRINGTRACKER-1 alone keeps its own lane values): an AutoHealBehavior, DeletionUpdate, HordeDispatchSpecialPower, RepairSpecialPower and SalvageCrateCollide object again (116)
	// pin: merge queue q65 (measured once on the merged tree; APPROACHGIVEUP-1, the attack approach giving up a fleeing or unreachable victim, RW 0x749D46, moves the 4-AI play, POSTERNPLOT-1 keeps it): an AutoHealBehavior object again; no RebuildHoleBehavior object (115)
	// pin: merge queue q66 (measured once on the merged tree and at each merge point; #338's idle stance countdown, RW 0x7553AB / 0x743864: a Battle / HoldGround / Porcupine unit idle after a fight or a move guards where it stands again, moves the AI game, #363 keeps it): a RebuildHoleBehavior object again (116)
	// pin: lane SPAWNUNIT-1 (measured on the lane's tree: SpawnUnitBehavior's update is ported and wakes every 5 frames as retail's does (RW 0x8BC9B0; the unported shell slept forever), so every citadel with the module moves the update order and the 4-AI play): no salvage crate stands at frame 3000 (no DeletionUpdate, SalvageCrateCollide); no AutoHealBehavior, CommandButtonHuntUpdate, HordeNotifyTargetsOfImminentProbableCrushingUpdate, HorseHordeContain or RebuildHoleBehavior object (109)
	// pin: merge queue q72b (measured once on the merged tree and at each merge point: #493's porters deliver their upgrade to the horde or unit they are sent to, RW 0x8A01B2, which moves the 4-AI play; #466 and #465 keep it, #480 and #488 keep it): a CommandButtonHuntUpdate, HordeNotifyTargetsOfImminentProbableCrushingUpdate and HorseHordeContain object; no HordeDispatchSpecialPower object (111)
	// pin: merge queue q76 (measured once on the merged tree and at each merge point: ATTACKMOVE-2's attack-move retry tail, RW 0x755798, moves the 4-AI play; ISMOBILE-1 and #413 #414 #417 #421 #412 #410 keep the census): an AutoHealBehavior and HordeDispatchSpecialPower object; no CommandButtonHuntUpdate object (112)
	// pin: #367 (LargeGroupAudioUpdate runs while its unit is disabled, one random draw each time, RW 0x8AF0D0) moves the
	// 4-AI play (measured on main after #583; each cause found by running this test at every merge since 716bff11): a CommandButtonHuntUpdate object; no AutoHealBehavior object (112)
	// pin: AIAttackState::update() dead/fleeing victim delegation (RW 0x00751438 / BFME2 0x0074F758, S-583) moves the 4-AI play from frame 654: no RepairSpecialPower object at frame 3000 (111)
	// pin: the rotated rectangle (a turned LARGE_RECTANGLE_PATHFIND unit reserves and checks its turned rectangle, RW 0x8E216E / 0x6F0195)
	// moves the 4-AI play: a DeletionUpdate and a SalvageCrateCollide object, no GiveUpgradeUpdate object at frame 3000 (112)
	// pin: #712 (the game start's random draws, object ids and unit placement as the original; measured on both sides of the merge, 7d7440de and b9102c9b)
	// moves the 4-AI play: a FlingPassengerSpecialAbilityUpdate, GiveUpgradeUpdate, NotifyTargetsOfImminentProbableCrushingUpdate, PillageModule and RepairSpecialPower
	// object; no HordeDispatchSpecialPower, PorcupineFormationBodyModule or SalvageCrateCollide object at frame 3000 (114)
	// pin: #723 (GiveUpgradeUpdate searches only once its order is given, RW 0x8A006C / 0x8A00C2, not at creation; measured on the merge of #740 and #723, with and
	// without #723's engine change) moves the 4-AI play: a PorcupineFormationBodyModule object again at frame 3000 (115)
	// pin: PATHFIND-RECT-SEARCH-UNITS (RotWK only, on main 4f046256e): retail pathfind rect/search/rebuild/footprint parity moves the 4-AI play: a HordeDispatchSpecialPower and RebuildHoleBehavior object, no FlingPassengerSpecialAbilityUpdate or NotifyTargetsOfImminentProbableCrushingUpdate object at frame 3000 (115)
	// pin: accuracy/collision-manager (RW 0xDE4360 / 0xAD2CE0 / 0x8CD297, merged with main c118a8217): moves the 4-AI play so a FlingPassengerSpecialAbilityUpdate and a NotifyTargetsOfImminentProbableCrushingUpdate object are present again at frame 3000 (117)
	// pin: accuracy/construction-dozer-action: the castles' parts and their workers, the awake plots, castles and BuildingBehaviors, the exit cells and the AIs' builders (the
	// rules and addresses in test_construction_dozer_action_parity.cpp) move the 4-AI play: an AutoHealBehavior and a SalvageCrateCollide object, no RebuildHoleBehavior object at
	// frame 3000 (118)
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f; attacks start by aiming, RW 0x7486FD; attack-moves are the state 0x21, RW 0x755798; the AI machines' starts draw the
	// generator, RW 0x753755) moves the 4-AI play: no CommandButtonHuntUpdate, FlingPassengerSpecialAbilityUpdate, HordeDispatchSpecialPower, NotifyTargetsOfImminentProbableCrushingUpdate or
	// RebuildHoleBehavior object at frame 3000; AutoHealBehavior and SalvageCrateCollide present (114)
	CHECK(classes == std::set<std::string>{
		"ActiveBody", "AISpecialPowerUpdate", "ArmorUpgrade", "ArrowStormUpdate", "AttributeModifierAuraUpdate", "AttributeModifierPoolUpdate",
		"AttributeModifierUpgrade", "AudioLoopUpgrade", "AutoAbilityBehavior", "AutoDepositUpdate", "AutoHealBehavior", "AutoPickUpUpdate", "BannerCarrierUpdate",
		"BezierProjectileBehavior", "BloodthirstyUpdate", "BoredUpdate", "BuildableHeroListUpgrade", "BuildingBehavior", "CastleBehavior",
		"CastleMemberBehavior", "CastleUpgrade", "CitadelSlaughterHordeContain", "ClickReactionBehavior", "CloudBreakSpecialPower",
		"CommandPointsUpgrade", "CommandSetUpgrade", "CostModifierUpgrade", "CreateObjectDie", "CritterEmitterUpdate",
		"DamageFilteredCreateObjectDie", "DarknessSpecialPower", "DefectionHelper", "DelayedDeathBody", "DeletionUpdate", "DestroyDie", "DevastateSpecialPower",
		"DoCommandUpgrade", "DualWeaponBehavior", "ElvenWoodSpecialPower", "EmotionTrackerUpdate", "FiringTrackerHelper",
		"FoundationAIUpdate", "FreezingRainSpecialPower", "FXListDie", "GeometryUpgrade", "GettingBuiltBehavior", "GiveUpgradeUpdate", "GrabPassengerSpecialPower",
		"GrantUpgradeCreate", "GuardingHelper", "HighlanderBody", "HitReactionBehavior", "HordeContain", "HordeMemberCollide",
		"HordeNotifyTargetsOfImminentProbableCrushingUpdate", "HorseHordeContain", "ImmortalBody", "InactiveBody", "InvisibilityUpdate", "KeepObjectDie",
		"LargeGroupAudioUpdate", "LargeGroupBonusUpdate", "LevelUpUpgrade", "LifetimeUpdate", "ModelConditionUpgrade", "MonitorConditionUpdate",
		"ObjectCreationUpgrade", "OCLSpecialPower", "PassiveAreaEffectBehavior", "PhysicsBehavior",
		"PickupStuffUpdate", "PillageModule", "PlayerHealSpecialPower", "PlayerUpgradeSpecialPower", "PorcupineFormationBodyModule", "ProductionSpeedBonus",
		"ProductionUpdate", "QueueProductionExitUpdate", "RebuildHoleExposeDie", "RecoveryHelper", "RefundDie", "RepairSpecialPower",
		"SalvageCrateCollide", "ScavengerSpecialPower", "ShareExperienceBehavior", "SiegeDeployHordeSpecialPower", "SlaughterHordeContain", "SlavedUpdate", "SlaveWatcherBehavior",
		"SlowDeathBehavior", "SMCHelper", "SpawnBehavior", "SpawnPointProductionExitUpdate", "SpawnUnitBehavior", "SpecialAbilityUpdate", "SpecialPowerModule",
		"SpellRechargeModifierUpgrade",
		"SquishCollide", "StancesBehavior", "StatusBitsUpgrade", "StealthDetectorUpdate", "StructureBody", "StructureCollapseUpdate", "SubObjectsUpgrade",
		"TaintSpecialPower", "TemporarilyDefectUpdate", "TerrainResourceBehavior", "TransitionDamageFX", "TransportContain", "UnpauseSpecialPowerUpgrade",
		"UntamedAllegianceSpecialPower", "WeaponFireSpecialAbilityUpdate", "WeaponSetUpgrade", "WeaponStatusHelper" });
	MESSAGE("AI update family classes left to SAVE-4c: " << aiList);
	// Lane MODCOMPAT-MOD1 (measured at AutoPickUpUpdate's commit, a CI host): the AI update family of this game: now also WorkerAIUpdate: AutoPickUpUpdate's
	// random draws and grabs move the AIs' play (RW 0x8994BF / 0x89958F)
	// Lane MODCOMPAT-MOD1 (measured at BoredUpdate's commit, a CI host): the AI update family of this game: no WorkerAIUpdate: BoredUpdate's random draws move
	// the AIs' play (RW 0x899F1F)
	CHECK(aiClasses == std::set<std::string>{ "AIUpdateInterface", "AnimalAIUpdate", "DozerAIUpdate", "HordeAIUpdate" });
}
