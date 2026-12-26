// OpenBFME. GPL-3.0.
//
// The skirmish AI's three targetless tactics that send one dozer out to build: StructureCreep, FarmBuilder and LumberMillBuild (S-893). The tactics generator
// (AITacticalAI.cpp) owns the prototypes, the pick, the clones and their end; this file holds what the three do.
//
// TARGET FACTS (RotWK RW 0x..., caveat S-001; BFME2 1.06 as BFME2 0x...; static disassembly of both executables):
//   * Shared shape. A prototype applies (vslot 1) when its next run frame (-1 at creation) is due, its "<name>_IsRunning" counter is 0, a free dozer exists
//     (RW 0x9A1D31 from the AI's base RW 0x8F0284) and the money with the reserve (RW 0x99E766) reaches its floor. The launch (vslot 0x18) makes one pooled team
//     "TARGETLESS_<name>_<id>_0" (type 4, wants no members) of that dozer, takes the dozer out of the free list (RW 0x9A1BC0(dozer, 0)), sets the start deadline to
//     frame + FPS * 30 and the counter to 1; without a dozer the tactic ends (0, 0). The started update (vslot 0x1C) idles the dozer and queues ONE plain structure
//     request (ctor RW 0x97DA21: priority -1.0, + 0x20 = 0, + 0x21 = 1 the money reserve, + 0x28 = 0 "keeps its own dozer"), then waits for it: finished (RW 0x8EDA5E),
//     or still waiting past the deadline. The cleanup (vslot 2) clears the counter, puts the living dozer back into the default team and the free list (RW 0x9A1CE6).
//     It also writes the next run frame (frame + FPS * 5; FarmBuilder FPS * 10), but on the CLONE, which is deleted unread at the next generator update (RW 0x90BA94):
//     only the applicability's own write (frame + FPS * 2 on the prototype, RotWK) delays a next run.
//   * StructureCreep, RotWK: applies RW 0x9BA3C2 (floor 1000), launch 0x9BA4EF, update 0x9BABBF, cleanup 0x9BA655. The zone is the first DEFENSIVE target of the
//     AI's own target chooser with a team on it (RW 0x9BA2EA), no farther than 1500 from the base: only a group's first AI has a chooser. The structure is the first
//     OffensiveBuildings entry that can attack, is not one of two already standing there (RW 0x9BA8DD) and wins a 75 % draw; it goes 200 from the zone toward the
//     base (RW 0x9BA6D5: five tries that each draw an angle and a distance and use neither). A finished GARRISON structure is manned by the dozer (RW 0x9B57D9).
//   * StructureCreep, BFME2: applies BFME2 0x9AC011 (floor 700), launch 0x9ABAF6, update 0x9AC549, cleanup 0x9ABC81. The zone is the newest attacked-at record with
//     fewer than 2 structures of this tactic and more than 15 allied CAN_ATTACK / HERO units (BFME2 0x9ABEA2). The dozer walks to within 250 of it first, the entries
//     are taken round robin from a drawn start (0x9ABA59, 0x9AC0B5), the site is half the zone's radius toward the base (0x9ABCFE), and the dozer is sent 500 toward
//     the base afterwards (0x9AC40C).
//   * FarmBuilder, RotWK only: applies RW 0x9B53C6 (floor 600, 4 farms on the map's sites finished, the command point limit below its cap with fewer than 100 free), launch
//     0x9B565F, update 0x9B5C53, cleanup 0x9B583C: the army's EconomyTemplate 460 .. 800 from the base, up to 72 degrees off the direction AWAY from the
//     enemy's fortress (RW 0x9B5914 / 0x9B59A5).
//   * LumberMillBuild, RotWK only: applies RW 0x9B9E06 (floor 600), launch 0x9B8E1E, update 0x9BA005, cleanup 0x9B9056: a ScavangedResourceBuildings entry at trees near the
//     fortress (RW 0x9B92F6) or near a farm (RW 0x9B90D6), then three of each unit its command set offers (RW 0x9B8F84).
//   * BFME2 1.06 registers no FarmBuilder and no LumberMillBuild: its game.dat holds neither name, its ArmyDefinition no ScavangedResourceBuildings data.
#pragma once

#include "Common/GameEdition.h"
#include "Common/INIDataTypes.h"
#include "GameLogic/ObjectTypes.h"

#include <cstdint>

class GameLogic;
class Object;
class StateHasher;
struct AIBrainState;
struct AISkirmishPlayer;
struct AITactic;

// a build tactic's own fields (the clone's + 0x58 ..)
struct AIBuildTacticState
{
	ObjectID dozer = INVALID_ID;               ///< + 0x58
	std::uint32_t deadline = 0;                ///< + 0x64: the frame after which a request that never started is given up
	Coord3D site{};                            ///< RotWK + 0x6C: StructureCreep's zone, LumberMillBuild's tree
	std::uint32_t zone = 0xFFFFFFFFu;          ///< BFME2 StructureCreep + 0x68: the attacked-at record's id
	int nextName = -1;                         ///< BFME2 StructureCreep + 0x6C, LumberMillBuild + 0x78: the round robin's last entry
	std::uint32_t nextScanFrame = 0xFFFFFFFFu; ///< BFME2 StructureCreep + 0x70
	std::uint32_t nextMoveFrame = 0xFFFFFFFFu; ///< BFME2 StructureCreep + 0x74
	bool done = false;                         ///< the request is over (or was never made)
	bool running = false;                      ///< the launch made the team (+ 0x5C = 1 with it) and raised the counter
	bool garrisoning = false;                  ///< RotWK StructureCreep + 0x84: the dozer was sent into the finished structure
};

// what a build tactic's prototype keeps between its applicability checks
struct AIBuildPrototype
{
	std::uint32_t nextRun = 0xFFFFFFFFu;       ///< RotWK + 0x80 / + 0x88 (-1: at once)
	Coord3D site{};                            ///< the clone copies it (RW 0x9BA2A6, LumberMillBuild's vslot 0x30)
	std::uint32_t zone = 0xFFFFFFFFu;          ///< the clone copies it (BFME2 0x9AB9AF)

	bool used() const { return nextRun != 0xFFFFFFFFu || zone != 0xFFFFFFFFu; } ///< it applied once
};

namespace AIBuildTactics
{
enum Kind
{
	STRUCTURE_CREEP = 0,
	LUMBER_MILL = 1,
	FARM_BUILDER = 2,
	KIND_COUNT = 3
};

// what the started update asks of the generator: the end RW 0x8F2006(success, 0), and for MOVE_AWAY the dozer's walk back after it
enum class Outcome
{
	RUNNING,
	FAILED,
	SUCCEEDED,
	SUCCEEDED_MOVE_AWAY
};

// the build tactic a tactic is; false: it is another one
bool ofTactic(const AITactic &tac, Kind &kind);
// the prototype of this edition's generator at the place `kind` has in RotWK's (RW 0x90C0EE)
bool exists(GameEdition edition, Kind kind);
// vslot 1 of the prototype
bool applies(GameLogic &logic, AISkirmishPlayer &ai, Kind kind);
// vslot 0x30: what the clone takes from its prototype
void clonePrototype(const AIBrainState &b, Kind kind, AITactic &tac);
// vslot 0x18; false: the tactic ends (0, 0)
bool launch(GameLogic &logic, AISkirmishPlayer &ai, Kind kind, AITactic &tac);
// vslot 0x1C
Outcome update(GameLogic &logic, AISkirmishPlayer &ai, Kind kind, AITactic &tac);
// vslot 2
void cleanup(GameLogic &logic, AISkirmishPlayer &ai, Kind kind, AITactic &tac);
// RW 0x9B9EC8 / BFME2 0x9AC40C: the dozer stops and walks 500 toward the base
void moveDozerAway(GameLogic &logic, AISkirmishPlayer &ai, const AITactic &tac);
void crcTactic(const AITactic &tac, StateHasher &h);
void crcPrototypes(const AIBrainState &b, StateHasher &h);

// test hooks: one site search of a tactic with its draws. RW 0x9B59A5 (FarmBuilder), RW 0x9B95EC (LumberMillBuild)
bool farmSiteForTest(GameLogic &logic, AISkirmishPlayer &ai, AITactic &tac, Coord3D &out);
bool lumberSiteForTest(GameLogic &logic, AISkirmishPlayer &ai, AITactic &tac, const char *templateName, Coord3D &out);
} // namespace AIBuildTactics
