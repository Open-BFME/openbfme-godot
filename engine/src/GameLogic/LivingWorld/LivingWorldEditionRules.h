// OpenBFME. GPL-3.0.
//
// The War of the Ring's edition variant (AGENTS.md rule 4, docs/EDITIONS.md): the one place the strategic game's rules differ between BFME2 1.06 and
// RotWK 2.01. LivingWorldLogic::edition() picks the row (the host sets GameSetup::edition from the mounted data; a save keeps it). Every row was read
// from both game.dat files and cites both; "none" means the other binary holds no such code or field name.
//
// What RotWK added to the War of the Ring, all off in BFME2 1.06:
//   * the strategic treasury: RotWK's player template fields ScenarioStartResources, ScenarioMaxResources, FactionDozerTemplateName and
//     FactionInnUnitTemplateName (table RW 0xC1AC88, 19 rows; BFME2 0xC04830, 15 rows), StrategicResourceCost (RW 0xC1A778), TreasureAmount
//     (RW 0xC8C788) and FertileTerritoryBonus (RW 0xC4CA60) are not in BFME2's tables. BFME2's wars are limited by command points instead;
//   * the ConcurrentRegionBonus rows ExtraStartResources, BuildingDiscount, FreeInnUnits, DiscountedSeigeUnits, DiscountedHeroUnits, FreeBuilder and
//     DiscountedBarracksUnits;
//   * the scenario rows DisabledFactions (RW 0xC7A410), HistoricalScenario (RW 0xC7A3FC) and UseMpRulesVictoryCondition;
//   * a hero army's second step, the AutoResolveUnitTypes SIEGE and SUPPORT, and the AI's retreat vote.
#pragma once

#include "Common/GameEdition.h"
#include "GameLogic/LivingWorld/LivingWorldAutoResolveData.h"

namespace LivingWorld::EditionRules
{
constexpr bool bfme2(GameEdition e)
{
	return e == GameEdition::BFME2_106;
}

// ---- the treasury ----

// Costs, refunds, income and the ScenarioMaxResources clip: addTreasure RW 0x6E1A40, the unit cost RW 0x80F018, the building cost RW 0x6E0B4A, the
// income RW 0x6E291D. BFME2: none. Its queueUnit BFME2 0x8FAEAA (RW 0x8FFC4A), dequeue BFME2 0x8FA9B1 (RW 0x8FF6F8), startConstruction
// BFME2 0x7F1C56 (RW 0x7F32A8) and removeBuilding BFME2 0x7F1CA2 (RW 0x7F32F4) pay and refund nothing
constexpr bool strategicTreasury(GameEdition e)
{
	return !bfme2(e);
}

// the seven RotWK-only ConcurrentRegionBonus totals (LivingWorldPlayer + 0x2B4 .. + 0x2CC) and FertileTerritoryBonus; their readers: the battle's extra
// cash in Player::initFromDict's tail RW 0x6B07EF (BFME2 0x6AFCDF has none), the free units RW 0x812413 / 0x812492 (BFME2: none)
constexpr bool rotwkRegionBonuses(GameEdition e)
{
	return !bfme2(e);
}

// ---- command points ----

// canQueueUnit RW 0x8FF50E checks the cost and no world command points; BFME2 0x8FA83E refuses an army that does not fit: the armies' points, the
// queued points and the army's own within the limit (BFME2 0x6E1155, called at BFME2 0x8FA8B5)
constexpr bool queueNeedsWorldCommandPoints(GameEdition e)
{
	return bfme2(e);
}

// the production step RW 0x8FF849 tests only the region's CPLimit; BFME2 0x8FAA81 first asks that the armies' points and the army's own (not the queued
// ones) are within the limit (BFME2 0x6E112A, called at BFME2 0x8FAB57), and the head waits while they are not. spawnArmy BFME2 0x6B65B7 repeats the
// test (BFME2 0x6B65D3; RW 0x6B7229 has none)
constexpr bool productionNeedsWorldCommandPoints(GameEdition e)
{
	return bfme2(e);
}

// ---- movement ----

// what an army may spend on one move: RW 0x6B57B0 gives a garrison 1 and a hero army 2; BFME2 gives every army 1 (the order BFME2 0x6B27B5, compared
// at BFME2 0x6B27DD; a member's move BFME2 0x6B6B5B, compared at BFME2 0x6B6BA4; RW 0x6B57E7 / RW 0x6B77AC)
constexpr int moveAllowance(GameEdition e, bool garrison)
{
	return garrison || bfme2(e) ? 1 : 2;
}

// one step's price: RW 0x7F88CC charges 1 inside friendly land and 2 across a border; BFME2's ValidateArmyRegionEntry 0x60EC99 (RW 0x60F00C) returns the
// path's number of steps (BFME2 0x7EFA0A). Its search goes by the distance between the region centres (BFME2 0x7F71D4), which cannot matter here: with an
// allowance of one step only a direct connection is in reach, and no detour is shorter than it
constexpr int moveStepCost(GameEdition e, bool friendlyStep)
{
	return friendlyStep || bfme2(e) ? 1 : 2;
}

// ---- disbanding ----

// RW 0x6B4933 -> RW 0x71AAEC takes a disbanded member out at once and refunds it. BFME2 0x6B3F3B only marks the entry (+ 0xC4) and cancels its upgrade;
// BFME2 0x6BE284 takes the mark back, BFME2 0x6B3EFA marks a whole army, and the army's listener BFME2 0x7191E2 removes the marked entries
// (BFME2 0x80DDD6) when the orders phase ends, before the upgrades are applied
constexpr bool disbandWaitsForTurnEnd(GameEdition e)
{
	return bfme2(e);
}

// ---- retreats ----

// PrepareRetreats with no friendly neighbour: RW 0x6BABA8 destroys the army; BFME2 0x6B9FDB sends it home when the player or an ally owns its home
// region (BFME2 0x6BA13B .. 0x6BA166), else to the nearest friendly region by steps, whoever owns the land between (BFME2 0x7EFB2E with the goal
// BFME2 0xC370C4: each step 1.0, BFME2 0x8FF363; visit BFME2 0x7F7198), and never destroys it
constexpr bool cutOffArmyRetreatsHome(GameEdition e)
{
	return bfme2(e);
}

// ---- battles ----

// the AI's vote on a battle: RW 0x9001FB runs a test battle (RW 0x7F7C8D) and may retreat; BFME2 0x8FB350 is `return 4`, no opinion
constexpr bool aiVotesToRetreat(GameEdition e)
{
	return !bfme2(e);
}

// getSpawnPositions RW 0x80F754 tries the defender's or the army's own walk-on points once more when the first pair is not on the map
// (RW 0x80F8CB .. 0x80F8FC); BFME2 0x80CCC6 goes straight to the start position
constexpr bool reinforcementSecondTry(GameEdition e)
{
	return !bfme2(e);
}

// ConsumeGarrisonUnitsFromRTS, the units left over in a winner's garrison: RW 0x6BC7F0 keeps them all and charges the new ones; BFME2 0x6BBD52 keeps
// one per pre-battle entry (the same unit, else its type, else any that is no hero, never above the entry's command points: BFME2 0x6BC0DD ..
// 0x6BC17B) and drops the rest (BFME2 0x6BC1A3)
constexpr bool garrisonKeepsNewUnits(GameEdition e)
{
	return !bfme2(e);
}

// ---- autoresolve unit types ----

// RotWK's name table has ten AutoResolveUnit_ names, BFME2's (0xDC85E0) eight: no SIEGE and no SUPPORT. Its INVALID is 7 where RotWK's is 9 (the
// defaults RW 0x8FE4A6 / BFME2 0x8F97C3); the engine keeps RotWK's numbers, so only the two missing types are turned into INVALID
constexpr int autoResolveUnitType(GameEdition e, int type)
{
	return bfme2(e) && (type == AR_SIEGE || type == AR_SUPPORT) ? (int)AR_INVALID : type;
}

// ---- scenario and victory ----

// DisabledFactions and HistoricalScenario (RW 0xC7A410 / RW 0xC7A3FC; BFME2: none)
constexpr bool scenarioRestrictions(GameEdition e)
{
	return !bfme2(e);
}

// the campaign's LivingWorldVictoryType chosen on the Rules tab when the scenario says UseMpRulesVictoryCondition (the scenario's byte + 0xC1:
// RW 0x9026F2 / 0x902768 / 0x9027A3); BFME2 0x8FD5C7 / 0x8FD613 / 0x8FD656 read the scenario's own conditions only
constexpr bool campaignVictoryTypes(GameEdition e)
{
	return !bfme2(e);
}

// ---- the strategic AI (LivingWorldAI; BFME2's own steps are in LivingWorldAIBfme2.cpp) ----

// RotWK's AI plans with the treasury (step 0 RW 0x9004A6, the troop producer RW 0x9A747A, the builder RW 0x9A63BD); BFME2's plans with the world command
// points (step 0 BFME2 0x8FB582, the producer BFME2 0x99DD3F, the builder BFME2 0x99D2DA), and its garrison and army movers (BFME2 0x99BB50 /
// 0x99C93C for RW 0x9A4205 / 0x9A5807) score other terms
constexpr bool aiPlansByTreasury(GameEdition e)
{
	return !bfme2(e);
}

// the garrison orders run at the end of the phase: RW 0x9006E5 moves a garrison only into a region where another of the player's garrisons has room;
// BFME2 0x8FB7B2 moves it without a test
constexpr bool garrisonMoveNeedsRoom(GameEdition e)
{
	return !bfme2(e);
}

// WinTestBattle's reading of the autoresolve's winner (0 the region owner's side, 1 the other side) with a region owner: RW 0x9A4EBE asks for the
// player's own side (RW 0x9A50A6 .. 0x9A50C6); BFME2 0x99C15B takes any win of the other side too, for an ally of the owner as well
// (BFME2 0x99C331 .. 0x99C347), and a region without an owner always counts as won (BFME2 0x99C326)
constexpr bool aiTestBattleWon(GameEdition e, bool alliedWithOwner, int winner)
{
	return bfme2(e) ? winner == 1 || (alliedWithOwner && winner == 0) : winner == (alliedWithOwner ? 0 : 1);
}

// the enemy capitals among the army mover's targets: RW 0x901AA3 puts each in front of the list; BFME2 0x8FCDCF appends it (the first of two equally
// near targets is the one the scores use)
constexpr bool aiCapitalsFirst(GameEdition e)
{
	return !bfme2(e);
}

// the source lines the AI's random draws are logged with: ProcessRetreats RW 0x900533 / BFME2 0x8FB600, and WinTestBattle's collector RW 0x9A4A7F /
// BFME2 0x99BE1F
constexpr int aiRetreatDrawLine(GameEdition e)
{
	return bfme2(e) ? 249 : 0xFD;
}
constexpr int aiTestBattleDrawLine(GameEdition e)
{
	return bfme2(e) ? 289 : 340;
}
} // namespace LivingWorld::EditionRules
