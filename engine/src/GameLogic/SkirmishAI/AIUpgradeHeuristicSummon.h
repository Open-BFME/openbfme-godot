// OpenBFME. GPL-3.0.
//
// The skirmish AI's four summon heuristics (Upgrade SkirmishAIHeuristic AI_UPGRADEHEURISTIC_ANTICAVALRY / ANTIARCHER / ANTISPECIAL / ANTIINFANTRY, types 4 .. 7,
// RW 0xDB4F44): whether a Thrall Master calls the battalion that beats what the army needs an answer to. The retail names are those of the sources its random
// draws carry (RW 0xC8E9E0 / 0xC8E938 / 0xC8E898 / 0xC8E7F8 "...\SkirmishAI\AIUpgrade\AIUpgradeHeuristicSummonAnti*.cpp").
//
// TARGET FACTS (RotWK game.dat, disassembly of RW 0x9ECF7F ANTICAVALRY, 0x9ECC0D ANTIARCHER, 0x9EC8A1 ANTISPECIAL, 0x9EC539 ANTIINFANTRY; one body with four sets of
// constants). Each answers 2 (buy it now) or 3 (not now):
//   * 3 without the request's object, for one with the status SUMMONING_REPLACEMENT (Object + 0xA0 bit 6) or IS_LEAVING_FACTORY (+ 0x9C bit 26), and without a
//     skirmish AI of its player (RW 0x6A950B).
//   * the AI's game phase (+ 0x16C) 0: the army list of the player's record (RW 0x6A9999, + 0 -> + 4), 3 without a record: 2 when it is empty or when less than
//     0.25 (RW 0xC8E7E8 / 0xC8E888 / 0xC8E928 / 0xC8E9CC) of its entries are of the KindOf that the battalion adds: PIKE (template + 0x120 bit 6) for
//     ANTICAVALRY, CAVALRY (+ 0x109 bit 1) for ANTIARCHER, INFANTRY (+ 0x109 bit 0) for ANTISPECIAL, ARCHER (+ 0x118 bit 5) for ANTIINFANTRY; else 3.
//   * a later phase: 2 when the object's active goal (RW 0x68B36F) is no STRUCTURE (+ 0x108 bit 7) and of the KindOf it beats: CAVALRY, ARCHER, PIKE, INFANTRY.
//   * else the brain's attacked-at records (AI + 0x164 -> + 0x20): the nearest within 600 (squared 360000, RW 0xC8E9C0 / 0xC8E920 / 0xC8E880 / 0xC8E7E0; 2D, SSE,
//     strictly nearer) decides: 2 when the strongest category of its enemies' threat (+ 0x1C, RW 0x7EDAED) is CAVALRY (3), ARCHER (1), PIKEMAN (2) or INFANTRY
//     (0), else 3. Two peculiarities are kept: with an active goal a record whose position has a negative dot product with the goal's POSITION is skipped, and
//     each record that is measured is subtracted from the position the next one is measured from (the difference is stored over it, RW 0x9EC732 / 0x9EC746).
//   * without one, the objects within 400 (RW 0xC8E9C8 / 0xC8E924 / 0xC8E884 / 0xC8E7E4; from the centre in 2D, near to far) that are alive (RW 0xC10E20) and
//     whose team is ENEMIES or NEUTRAL to the player (RW 0xC1676C, mask 0xC): 2 when the first is of the KindOf it beats (ANTIARCHER: ARCHER or MONSTER,
//     + 0x109 bit 2). ANTICAVALRY also when the object's team has a target (RW 0x7A3E9B) that is a STRUCTURE and the object's active goal is within 600.
//   * else GetGameLogicRandomValueReal(0, 1) (lines 0xA1, 0x97, 0x98, 0x97) below 0.0005 (RW 0xC8E9D0 / 0xC8E92C / 0xC8E88C / 0xC8E7EC): 2, else 3.
// INFERENCE: ANTICAVALRY reads the position of the active goal without asking whether there is one (RW 0x9ED2B9, a crash without); the port goes on to the draw.
//
// RotWK only: BFME2 1.06 has the types 0 .. 3 (Open-BFME/BFME2-Rebuild include/GameLogic/SkirmishAI/AIUpgradeHeuristic.h), and no data of it names another.

#pragma once

#include "GameLogic/ObjectTypes.h"

class GameLogic;

namespace AIUpgradeHeuristicSummon
{
constexpr int kFirstType = 4, kLastType = 7;

// `type`: kFirstType .. kLastType; `summoner`: the request's object. 2 or 3
int evaluate(GameLogic &logic, int type, ObjectID summoner);
} // namespace AIUpgradeHeuristicSummon
