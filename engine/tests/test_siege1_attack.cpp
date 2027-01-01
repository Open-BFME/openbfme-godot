// OpenBFME unit tests, lane SIEGE-1: the retail siege engines against the fortress maps' gates and walls (Siege1TestUtil.h). GPL-3.0.
//
// The weapon each engine picks against a gate (OnlyAgainst BLOCKING_GATE) and a wall section (OnlyAgainst WALK_ON_TOP_OF_WALL), where it stands when it
// hits, and what its hits do: Helm's Deep's main gate falls, its ImmortalBody walls stop at 1 (retail data: ImmortalBody, armour HelmsDeepWalls: SIEGE 25%),
// Grond's ram breaks Minas Tirith's gate (2000 SIEGE damage against DefaultWallArmor 100%: one blow). The frames and health values are this port's
// deterministic results (a fixed seed): regression pins, not retail measurements; re-measured when lanes WALL-2 (walkable walls and ramps, bit 17, the
// CanPathThroughGates default) and SIEGE-1 were merged: the same weapons, damage and outcomes, the drives' frames moved. SKIPs loudly without the installs.
// Merge queue q26b: these runs keep #64's Easy AI defender (siegeAttack's aiDefender true). SIEGEFIX-1 made the helper's default a human defender that
// gives no order (test_siege1_gate.cpp); with it the ram, the demolisher and the mumak ordered from Player_2_Start's side stop about 230 short of the gate
// (attack state, the gate their victim) and never strike: a follow-up, measured, not pinned here.

#include "Siege1TestUtil.h"

#include <cstdio>

using namespace siege1test;

namespace
{
const char *const kHelmsDeep = "maps/map wor helms deep/map wor helms deep.map";
const char *const kMinasTirith = "maps/map wor minas tirith/map wor minas tirith.map";

void print(const std::string &unit, const AttackResult &r)
{
	std::printf("  info: %s: health after the first hit %.9g, at the end %.9g\n", unit.c_str(), (double)r.healthAfterFirst, (double)r.healthAfter);
	MESSAGE(unit << " vs " << r.target << ": ordered " << r.ordered << ", first damage at frame " << r.firstHit << " from " << r.distAtHit << " with slot "
				 << r.slotAtHit << ", health " << r.healthBefore << " -> " << r.healthAfterFirst << " -> " << r.healthAfter << ", death frame " << r.deathFrame);
}
} // namespace

TEST_CASE("siege1 attack retail: Isengard's battering ram breaks Helm's Deep's main gate with its gate weapon (SECONDARY, OnlyAgainst BLOCKING_GATE)")
{
	OPENBFME_REQUIRE_START(s);
	const AttackResult r = siegeAttack(*s, kHelmsDeep, "Main Gate", "IsengardBatteringRam", false, 250.0f, 600, true);
	print("IsengardBatteringRam", r);
	CHECK(r.ordered);
	CHECK(r.target == "RBHelmsDeepGateDoorBig");
	CHECK(r.slotAtHit == 1); // IsengardBatteringRamGate (AttackRange 58)
	// merge queue q34 (#161's block search, block zones RW 0x9389A6 and raised branch RW 0x9389CE, gives the siege engine and the AI defender other routes at Helm's Deep;
	// measured once on the merged tree and at each merge point, SPELLFIX-1 and #160 keep the archive's values): first damage 269 -> 237, death 359 -> 322
	// lane PATH-REBUILD (the found paths rebuilt from their optimised nodes, RW 0x767B0E; a WHEELS_FOUR unit's first leg bent from its facing or reversed, RW 0x766F7F / 0x767800; the AI defender and the random stream move with every unit's lines; measured twice on the lane's tree): first damage 237 -> 273, death 322 -> 355
	// pin: #207 (ClassifyWall's edge pass RW 0x936686 .. 0x936811: the wall tops' rims refuse every locomotor, the closest height layer RW 0x9362A3, every ramp stamped again newest first RW 0x935BFF; routes and the random stream move at Helm's Deep), measured once on the merged tree and at each merge point (#211, QPATH-1, SIEGEFALL-1 and TOPPLE-1 keep it): first damage 273 -> 249
	// pin: merge queue q41 (DECOMPFIX-1104B: AIMAIM-1's aim, RW 0x75232F, with BUMP-1's give-way rules and STARTRANGE-1's start range; measured once on the merged tree and at its merge point, NECRODIE-1 keeps it): first damage 249 -> 248
	// pin: lane WALLMELEE-1 (adjustToMeleeDestination RW 0x6EEBC1 searches the destination's layer for the unit, RW 0x680A75: the approach point beside the gate, moved by 5 in x and y for the even footprint (RW 0x6EE62D), falls in a side cell of HelmsDeepGatehouseRight's ramp, layer 0x10 (RW 0x93527F), whose layer RW 0x6EE600 answers with no height test; the spiral's first cell is (269, 263) on that ramp, about 187 high, where the ground-layer search refused every cell. That goal is out of reach: FindClosestPath (RW 0x6FB869) moves the unit about 40 toward it before the attack falls back to a path to the gate itself, as on main, so it reaches the gate later; measured once on the merged tree, with that one rule switched off main's frames come back, the lane's other rules switched off change nothing, #220's goal layer switched back changes nothing): the ram gives way inside the gate (5.4; main: at 20.4) and strikes from 48.4 (main: 67.7); first damage 248 -> 288, death 315 -> 354
	// pin: #712 (the game start's random draws, object ids and unit placement as the original; measured on both sides of the merge, 7d7440de and b9102c9b): first damage 288 -> 277
	// pin: accuracy/simmath-terrain-geometry (the closest-enemy search measures to the target's 2D bounding circle: type 1 of RW 0xDBDAF8 / BFME2 0xDD7EC0, pushed at
	// RW 0x700A9B / BFME2 0x6FF43F; the AI defender's fights and the random stream move; with that one caller switched back the old frames hold): first damage 277 -> 284
	// pin: accuracy/construction-dozer-action: two rules move this file's values: a castle makes its parts with the plots' own function, RW 0x858701 / BFME2 0x85569D, whose draws at the game start shift the random stream, and the AI defender's idle builder turns towards its unfinished building
	// (RW 0x857DEA / BFME2 0x854D6C). With these two switched back the old values hold: first damage 284 -> 285
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f): first damage 285 -> 283, death 351 -> 349
	CHECK(r.firstHit == 283); // the drive round to the causeway, then the PreAttackDelay
	CHECK(r.healthAfterFirst == 3000.0f); // ISENGARD_BATTERINGRAM_DAMAGE 1000, the gate's armour full
	// merge queue q27: death 335 -> 366, GATEPUSH-1 (the gate repels the units colliding with it when it opens or closes, RepelCollidingUnits; measured
	// at each merge point)
	// merge queue q31 (#68's ambient wanderers draw from the game's random numbers; measured at each merge point): death 366 -> 364
	// merge queue q32 (#159's ramp cells (RW 0x93527F: Helm's Deep's ramps meet the ground and the wall tops only at their two ends) move the AI defender and the random stream; measured once on the merged tree, the change appears at #159's merge point): death 364 -> 359
	// pin: #207 (ClassifyWall's edge pass RW 0x936686 .. 0x936811: the wall tops' rims refuse every locomotor, the closest height layer RW 0x9362A3, every ramp stamped again newest first RW 0x935BFF; routes and the random stream move at Helm's Deep), measured once on the merged tree and at each merge point (#211, QPATH-1, SIEGEFALL-1 and TOPPLE-1 keep it): death 355 -> 315
	// pin: #712 (as above): death 354 -> 343
	// pin: accuracy/simmath-terrain-geometry (as above): death 343 -> 350
	// pin: accuracy/construction-dozer-action (as above): death 350 -> 351
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f): death 351 -> 349
	CHECK(r.deathFrame == 349);
	CHECK(r.dead);
}

TEST_CASE("siege1 attack retail: the battering ram hits a Helm's Deep wall with its wall weapon (TERTIARY), driving up the causeway ramp to its engagement point")
{
	OPENBFME_REQUIRE_START(s);
	const AttackResult r = siegeAttack(*s, kHelmsDeep, "Main Gate", "IsengardBatteringRam", true, 250.0f, 600, true);
	print("IsengardBatteringRam", r);
	CHECK(r.ordered);
	CHECK(r.target == "HelmsDeepGatehouseRight");
	CHECK(r.slotAtHit == 2); // IsengardBatteringRamWall (the PRIMARY ram's DamageScalar is 0% against the Helm's Deep pieces)
	// pin: #207 (ClassifyWall's edge pass RW 0x936686 .. 0x936811: the wall tops' rims refuse every locomotor, the closest height layer RW 0x9362A3, every ramp stamped again newest first RW 0x935BFF; routes and the random stream move at Helm's Deep), measured once on the merged tree and at each merge point (#211, QPATH-1, SIEGEFALL-1 and TOPPLE-1 keep it): first damage 48 -> 43
	// // pin: #220 (a goal in a ramp or wall-top cell is searched on its own layer, RW 0x6FD2B2 -> 0x680A75 and validMovementPosition RW 0x6EA52E .. 0x6EA547; the corridor's +1000 on every ground-grid layer RW 0x6F9DC7 / 0x76550F), measured once on the merged tree with #207 and #211: the ram's engagement point is a causeway ramp cell (RW 0x6F39AD names the ramp, RW 0x6F3A05 searches the ground grid for a WALK_ON_TOP_OF_WALL
	// target); the approximate search stopped short of it, in reach at the causeway's foot, the exact one drives up the ramp: first damage 43 -> 397, the wall's
	// health after 600 frames 1 -> 3500 (no longer down to its ImmortalBody floor in the window)
	// pin: #712 (as above): first damage 397 -> 392
	// pin: accuracy/construction-dozer-action (as above): first hit 392 -> 398
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f): the attack aims in the order's own frame (RW 0x7486FD / BFME2 0x746D17) and the AI machines' starts draw the generator (RW 0x753755, RW 0x7489B6),
	// so the ram and the AI defender start and move otherwise: first damage 398 -> 398, health 3500 -> 3500
	CHECK(r.firstHit == 398); // lane WARG-1 (FindClosestPath RW 0x6FB869 at the attack path's adjust RW 0x666E51 and computePath's fallback, the unclamped cells RW 0x6E8CE6; measured once on the lane's tree after the archive merge, a CI host): 47 -> 48
	CHECK(r.healthAfterFirst == 5750.0f); // 1000 x SIEGE 25%
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f): as above
	CHECK(r.healthAfter == 3500.0f);
	CHECK_FALSE(r.dead);
}

TEST_CASE("siege1 attack retail: Gondor's trebuchet hits a Helm's Deep wall from its range (PRIMARY, SIEGE damage against HelmsDeepWalls 25%)")
{
	OPENBFME_REQUIRE_START(s);
	const AttackResult r = siegeAttack(*s, kHelmsDeep, "Main Gate", "GondorTrebuchet", true, 500.0f, 300, true);
	print("GondorTrebuchet", r);
	CHECK(r.ordered);
	CHECK(r.slotAtHit == 0);
	// merge queue q26 (re-measured on the archive with SIEGE-1's pair rule and the rest): 20 / 5918.74951 / 5293.74854 -> 16 / 5929.4707 / 5506.29492
	// merge queue q31 (#68's ambient wanderers draw from the game's random numbers; measured at each merge point): 16 / 5974.28516 / 5597.16553 -> 17 / 5929.73 / 5557.55
	// pin: merge queue q41 (DECOMPFIX-1104B: AIMAIM-1's aim, RW 0x75232F, with BUMP-1's give-way rules and STARTRANGE-1's start range; measured once on the merged tree and at its merge point, NECRODIE-1 keeps it): first damage 17 -> 16
	// pin: #712 (as above): first damage 16 -> 15
	// pin: accuracy/construction-dozer-action (as above): first hit 15 -> 16
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f): first hit 16 -> 15
	CHECK(r.firstHit == 15); // in range at once: no drive, the PreAttackDelay and the stone's flight
	// lane FBSIM-1 (the scene's computer players build through their dozers, whose sites are now RotWK's phantoms until placed, RW 0x88D272 / 0x88D44F: the shared random stream and the AIs' play move), measured on the lane's tree (a CI host) with the AI defender: 5929.4707 / 5506.29492 -> 5974.28516 / 5597.16553
	// lane MODCOMPAT-MOD1 (GeometryUpgrade: every object reads its own GeometryInfo, RW Object + 0xA8, for its combat circle and sphere (+ 0xB8 / + 0xBC), partition cells and pathfinder footprint, and the gate's open / closed switch runs the full refresh RW 0x68B244; measured at its commit, a CI host):
	// 5974.28516 / 5597.16553 -> 5974.30127 / 5597.28369
	// merge queue q32 (#159's ramp cells (RW 0x93527F: Helm's Deep's ramps meet the ground and the wall tops only at their two ends) move the AI defender and the random stream; measured once on the merged tree, the change appears at #159's merge point): 5557.54834 -> 5565.90918
	// merge queue q33 (measured once on the merged tree and at each merge point): the archive's values hold through every item (MODCOMPAT-MOD1's own pair
	// was measured on its older base)
	// merge queue q38 (LOCODIST-1's retail locomotor distance to the goal, RW 0x664127, moves the AI defender and the random stream; measured once on the merged tree and at each merge point, #172 keeps it): 5929.73486 -> 5959.89404
	// pin: merge queue q41 (DECOMPFIX-1104B: AIMAIM-1's aim, RW 0x75232F, with BUMP-1's give-way rules and STARTRANGE-1's start range; measured once on the merged tree and at its merge point, NECRODIE-1 keeps it): 5959.89404 -> 5929.73389
	// pin: #712 (as above): 5929.73389 -> 5978.55127
	// pin: accuracy/construction-dozer-action (as above): health after the first stone 5978.55127 -> 5929.73389 (its scatter)
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f): the AI machines' draws (RW 0x753755, RW 0x7489B6) scatter the stones otherwise: 5929.73389 -> 5929.73486
	CHECK(r.healthAfterFirst == 5929.73486f); // the stone's damage (its scatter and splash: PROJ-2)
	// merge queue q34 (#161's block search, block zones RW 0x9389A6 and raised branch RW 0x9389CE, gives the siege engine and the AI defender other routes at Helm's Deep;
	// measured once on the merged tree and at each merge point, SPELLFIX-1 and #160 keep the archive's values): 5565.90918 -> 5530.59473
	// lane PATH-REBUILD (the found paths rebuilt from their optimised nodes, RW 0x767B0E; a WHEELS_FOUR unit's first leg bent from its facing or reversed, RW 0x766F7F / 0x767800; the AI defender and the random stream move with every unit's lines; measured twice on the lane's tree): 5530.59473 -> 5581.5; with the optimiser's layer rule (RW 0x766532: the causeway's ramp keeps its anchors) 5596.86768
	// merge queue q37 (#187's rebuilt paths on top of WARG-1's FindClosestPath; measured once on the merged tree, ATKRESET-1 keeps it): 5547.61523 -> 5577.25928
	// merge queue q38 (LOCODIST-1's retail locomotor distance to the goal, RW 0x664127, moves the AI defender and the random stream; measured once on the merged tree and at each merge point, #172 keeps it): 5577.25928 -> 5587.55957
	// pin: #207 (ClassifyWall's edge pass RW 0x936686 .. 0x936811: the wall tops' rims refuse every locomotor, the closest height layer RW 0x9362A3, every ramp stamped again newest first RW 0x935BFF; routes and the random stream move at Helm's Deep), measured once on the merged tree and at each merge point (#211, QPATH-1, SIEGEFALL-1 and TOPPLE-1 keep it): 5587.55957 -> 5607.5376
	// pin: merge queue q41 (DECOMPFIX-1104B: AIMAIM-1's aim, RW 0x75232F, with BUMP-1's give-way rules and STARTRANGE-1's start range; measured once on the merged tree and at its merge point, NECRODIE-1 keeps it): 5607.5376 -> 5538.26074
	// pin: merge queue q42 (#220's wall-top and ramp goals on top of q41's DECOMPFIX-1104B; measured once on the merged tree and at each merge point, #216 keeps the archive's value, CASTLEATK-1 and #225 keep #220's): 5538.26074 -> 5578.68506
	// pin: lane VISIONDEF-1 (the vision height bonus with RotWK's ThingTemplate defaults and per-object ground reference, RW 0x73FB7A / 0x69264D: every unit's sight, its targets and the AI's moves change; measured on the lane's tree): 5578.68506 -> 5527.08496
	// pin: #630 (AnimalAIUpdate orders no wander goal off the ground layer, RW 0x8827D3 / 0x882A72: Helm's Deep's animals no longer walk to its ramps and wall tops, so the random stream moves; measured in three runs, and with that one check switched off the old values come back): 5527.08496 -> 5568.33496
	// pin: #712 (as above): 5568.33496 -> 5613.49951
	// pin: accuracy/construction-dozer-action (as above): health at the end 5613.49951 -> 5553.60498
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f): as above: 5553.60498 -> 5565.17969
	CHECK(r.healthAfter == 5565.17969f); // with the arc's segment count at x87 precision control 24 (RW 0x765E00; measured twice on the lane's tree): 5596.86768 -> 5547.61523
}

TEST_CASE("siege1 attack retail: Grond breaks Minas Tirith's gate with its ram (PRIMARY MordorGrondRam, OnlyAgainst BLOCKING_GATE): one blow")
{
	OPENBFME_REQUIRE_START(s);
	// review prtrko (#220): Grond starts 500 out (was 300). 300 out its centre lands in a Minas Tirith wall-top cell (layer 20, z 104 over the ground 51): the
	// archive's search tunnelled it onto that top and down a ramp, which bit 17 forbids a CanPathThroughGates = No unit; with #220's same-layer tunnelling (RW
	// 0x6F9B7E .. 0x6F9C28) it has no path out of the cell, as in RotWK. From 500 it starts on the ground and drives there the whole way
	// pin: accuracy/attack-approach-move-ability: the gate stands open on the map, and RotWK lets a MACHINE with CanPathThroughGates = No attack a STRUCTURE only when it has a way to
	// it (RW 0x68D6B9 .. 0x68D6F1 -> 0x6F5F65 / BFME2 0x6F4B33): the open passage is closed to Grond, so nothing happens to the open gate (test_siege1_gate.cpp).
	// The blow is the closed gate's now (was: the open gate, one blow in frame 230)
	const AttackResult open = siegeAttack(*s, kMinasTirith, "Gate", "MordorGrond", false, 500.0f, 900, true);
	print("MordorGrond, the gate open", open);
	CHECK(open.ordered);
	CHECK(open.firstHit == -1);
	CHECK_FALSE(open.dead);
	const AttackResult r = siegeAttack(*s, kMinasTirith, "Gate", "MordorGrond", false, 500.0f, 900, true, true);
	print("MordorGrond", r);
	CHECK(r.ordered);
	CHECK(r.target == "MinisGateDoor");
	CHECK(r.slotAtHit == 0);
	// pin: #207 (ClassifyWall's edge pass RW 0x936686 .. 0x936811: the wall tops' rims refuse every locomotor, the closest height layer RW 0x9362A3, every ramp stamped again newest first RW 0x935BFF; routes and the random stream move at Helm's Deep), measured once on the merged tree and at each merge point (#211, QPATH-1, SIEGEFALL-1 and TOPPLE-1 keep it): first damage 291 -> 206
	// pin: #220 (the start moved from 300 to 500, above): first damage 206 -> 230
	// pin: accuracy/attack-approach-move-ability: the closed gate, from its closing on: 230 -> 261
	CHECK(r.firstHit == 261); // Grond (CanPathThroughGates No) keeps off Minas Tirith's wall and ramp cells (bit 17, lane WALL-2): the longer drive (q26: 297 -> 291)
	// pin: #207 (ClassifyWall's edge pass RW 0x936686 .. 0x936811: the wall tops' rims refuse every locomotor, the closest height layer RW 0x9362A3, every ramp stamped again newest first RW 0x935BFF; routes and the random stream move at Helm's Deep), measured once on the merged tree and at each merge point (#211, QPATH-1, SIEGEFALL-1 and TOPPLE-1 keep it): death 291 -> 206
	// pin: #220 (the start moved from 300 to 500, above): death 206 -> 230
	// pin: accuracy/attack-approach-move-ability: as above
	CHECK(r.deathFrame == 261);
	CHECK(r.dead);
}

TEST_CASE("siege1 attack retail: Mordor's catapult made inside its MinimumAttackRange (150) of Helm's Deep's gate backs off and then hits it")
{
	OPENBFME_REQUIRE_START(s);
	const AttackResult r = siegeAttack(*s, kHelmsDeep, "Main Gate", "MordorCatapult", false, 100.0f, 600, true);
	print("MordorCatapult", r);
	CHECK(r.ordered);
	CHECK(r.slotAtHit == 0);
	// merge queue q32 (#159's ramp cells (RW 0x93527F: Helm's Deep's ramps meet the ground and the wall tops only at their two ends) move the AI defender and the random stream; measured once on the merged tree, the change appears at #159's merge point): first damage 48 -> 49
	// merge queue q33 (MODCOMPAT-MOD1's modules move the AI defender and the random stream; measured at each merge point): 49 -> 59, at the end 2869.34985 ->
	// 2935.85986
	// lane PATH-REBUILD (the found paths rebuilt from their optimised nodes, RW 0x767B0E; a WHEELS_FOUR unit's first leg bent from its facing or reversed, RW 0x766F7F / 0x767800; the AI defender and the random stream move with every unit's lines; measured twice on the lane's tree): 59 -> 57, at the end 2935.87988 -> 2935.84985; with the optimiser's layer rule (RW 0x766532) 56 and 2869.33984
	// pin: merge queue q49 (DECOMPFIX-1109's FLEECHASE-1: a horde's melee wait state and a lone unit's melee approach give up on a fleeing target, RW 0x7469FD / 0x746F51, so the chase goes on; measured once on the merged tree, the only item): 56 -> 58
	// pin: #712 (as above): first damage 58 -> 54
	// pin: accuracy/attack-approach-move-ability: the attack aims first and its approach plans the way back otherwise (RW 0x7486FD, RW 0x749D46): 54 -> 58
	CHECK(r.firstHit == 58); // merge queue q26: 47 -> 63; lane MODCOMPAT-MOD1 (GeometryUpgrade's own GeometryInfo per object, RW 0x68B244): 63 -> 66
	CHECK(r.distAtHit > 150.0f); // tolerance: it fired from outside its minimum range (the drive ends where the attack state's approach puts it: 243.2)
	// merge queue q26 (the archive's pair rule, SIEGE-1 / test_siege1_gate.cpp): from its backed-off spot most stones are caught before the gate; at frame 600
	// the gate still stands at 2935.86 (a follow-up: test_siege1_gate.cpp's back-off case)
	CHECK(r.deathFrame == -1);
	// lane MODCOMPAT-MOD1 (GeometryUpgrade's own GeometryInfo per object, RW 0x68B244, measured at its commit): 2935.87988 -> 2935.84985
	// merge queue q32 (#159's ramp cells (RW 0x93527F: Helm's Deep's ramps meet the ground and the wall tops only at their two ends) move the AI defender and the random stream; measured once on the merged tree, the change appears at #159's merge point): 2869.33984 -> 2869.34985
	// merge queue q34 (#161's block search, block zones RW 0x9389A6 and raised branch RW 0x9389CE, gives the siege engine and the AI defender other routes at Helm's Deep;
	// measured once on the merged tree and at each merge point, SPELLFIX-1 and #160 keep the archive's values): 2935.85986 -> 2935.87988
	// merge queue q37 (measured once on the merged tree): 2869.35986 -> 2869.32983
	// merge queue q38 (LOCODIST-1's retail locomotor distance to the goal, RW 0x664127, moves the AI defender and the random stream; measured once on the merged tree and at each merge point, #172 keeps it): 2869.32983 -> 2869.34985
	// pin: #207 (ClassifyWall's edge pass RW 0x936686 .. 0x936811: the wall tops' rims refuse every locomotor, the closest height layer RW 0x9362A3, every ramp stamped again newest first RW 0x935BFF; routes and the random stream move at Helm's Deep), measured once on the merged tree and at each merge point (#211, QPATH-1, SIEGEFALL-1 and TOPPLE-1 keep it): 2869.34985 -> 2869.33984
	// // pin: #220 (a goal in a ramp or wall-top cell is searched on its own layer, RW 0x6FD2B2 -> 0x680A75 and validMovementPosition RW 0x6EA52E .. 0x6EA547; the corridor's +1000 on every ground-grid layer RW 0x6F9DC7 / 0x76550F), measured once on the merged tree with #207 and #211: a wanderer's ramp goal gets an exact path, the random stream moves: 2869.33984 -> 2869.35986
	// pin: merge queue q42 (#220's wall-top and ramp goals on top of q41's DECOMPFIX-1104B; measured once on the merged tree and at each merge point, #216 keeps the archive's value, CASTLEATK-1 and #225 keep #220's): 2869.33984 (#220 alone: 2869.35986) -> 2869.32983
	// pin: merge queue q43 (#231's DEFENSIVE tactic moves the AI defender and the random stream; measured once on the merged tree and at each merge point,
	// the later items keep it): 2869.32983 -> 2869.33984
	// pin: merge queue q49 (DECOMPFIX-1109's FLEECHASE-1: a horde's melee wait state and a lone unit's melee approach give up on a fleeing target, RW 0x7469FD / 0x746F51, so the chase goes on; measured once on the merged tree, the only item): 2869.33984 -> 2935.83984
	// pin: merge queue q74 (measured once on the merged tree and at each merge point): #395's area damage shape (RW 0x90DF35 .. 0x90DF77: a 3D bounding sphere,
	// or the geometry overlap from radius 10, instead of the 2D circle) changes which stones of the catapult's splash reach the gate; #391 .. #394 keep it: 2935.83984 -> 2991.98999
	// pin: #630 (AnimalAIUpdate orders no wander goal off the ground layer, RW 0x8827D3 / 0x882A72: Helm's Deep's animals no longer walk to its ramps and wall tops, so the random stream moves; measured in three runs, and with that one check switched off the old values come back): 2991.98999 -> 2987.96997
	// pin: #712 (as above): 2987.96997 -> 2925.47998
	// pin: the wall tops' rim zones join as CLEAR (the zone descriptor's three type bits, RW 0x937B14): the AI defender reaches more of Helm's Deep's wall
	// tops, so its units and the random stream move; the catapult's first damage (54) keeps; measured in two runs, on main without it 2925.47998 -> 2933.48999
	// pin: PATHFIND-RECT-SEARCH-UNITS (RotWK only, on main 4f046256e): retail pathfind rect/search/rebuild parity (RW 0x6F0195 / 0x6F74D0 / 0x6FD1FE / 0x441C56) moves the AI defender and random stream at Helm's Deep: 2933.48999 -> 2929.48999
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f): the AI machines' draws (RW 0x753755, RW 0x7489B6) scatter the stones otherwise: 2929.48999 -> 2979.94995
	CHECK(r.healthAfter == 2979.94995f); // with the arc's segment count at x87 precision control 24 (RW 0x765E00; measured twice on the lane's tree): 2869.33984 -> 2869.35986; lane FBSIM-1 (the AI defender's phantom sites move the random stream): 2935.85986 -> 2935.87988
}

TEST_CASE("siege1 attack retail: a mumak and the Dwarven demolisher break Helm's Deep's main gate; Mordor's catapult from 500 toward Player_2_Start hits the flanking tower")
{
	OPENBFME_REQUIRE_START(s);
	const AttackResult m = siegeAttack(*s, kHelmsDeep, "Main Gate", "MordorMumakil", false, 300.0f, 600, true);
	print("MordorMumakil", m);
	CHECK(m.slotAtHit == 1); // MordorMumakilKnockback
	// merge queue q26: the mumak's first damage 66 / 3400 -> 18 / 3997.75 (a knockback graze before its first full hit), death 282 -> 424
	// merge queue q27: first damage 18 -> 184, death 424 -> 415, LOS-1 (the terrain line of sight in the target search and the attack view; measured at
	// each merge point)
	// merge queue q31 (#68's ambient wanderers draw from the game's random numbers; measured at each merge point): first damage 184 -> 196 (3997.75 -> 3999.25), death 415 -> 423
	// merge queue q32 (#159's ramp cells (RW 0x93527F: Helm's Deep's ramps meet the ground and the wall tops only at their two ends) move the AI defender and the random stream; measured once on the merged tree, the change appears at #159's merge point): the first graze 3999.25 -> 3998.5
	// merge queue q34 (#161's block search, block zones RW 0x9389A6 and raised branch RW 0x9389CE, gives the siege engine and the AI defender other routes at Helm's Deep;
	// measured once on the merged tree and at each merge point, SPELLFIX-1 and #160 keep the archive's values): first damage 196 -> 140, death 407 -> 374 (#160's own 3996.25 graze was
	// measured on its base; on the archive's tree the graze stays 3998.5)
	// lane PATH-REBUILD (the found paths rebuilt from their optimised nodes, RW 0x767B0E; a WHEELS_FOUR unit's first leg bent from its facing or reversed, RW 0x766F7F / 0x767800; the AI defender and the random stream move with every unit's lines; measured twice on the lane's tree): the mumak's first damage 140 -> 134 (3998.5 -> 3997.75), death 374 -> 366; the demolisher's first damage 216 -> 241, death 283 -> 307;
	// with the optimiser's layer rule (RW 0x766532): the mumak's graze 3999.25, the demolisher's first damage 239, death 305; with the arc's segment count at x87 precision control 24 (RW 0x765E00; measured twice on the lane's tree): the graze
	// 3997, the demolisher's first damage 243, death 309
	// merge queue q37 (measured once on the merged tree): the mumak's graze 3997 -> 3997.75
	// pin: lane VISIONDEF-1 (the vision height bonus with RotWK's ThingTemplate defaults and per-object ground reference, RW 0x73FB7A / 0x69264D: every unit's sight, its targets and the AI's moves change; measured on the lane's tree): the mumak's first damage 134 -> 142
	// pin: merge queue q66 (measured once on the merged tree and at each merge point; #338's idle stance countdown, RW 0x7553AB / 0x743864: a Battle / HoldGround / Porcupine unit idle after a fight or a move guards where it stands again, moves the AI game, #363 keeps it): the demolisher's first damage 142 -> 138
	// pin: #630 (AnimalAIUpdate orders no wander goal off the ground layer, RW 0x8827D3 / 0x882A72: Helm's Deep's animals no longer walk to its ramps and wall tops, so the random stream moves; measured in three runs, and with that one check switched off the old values come back): the mumak's first damage 138 -> 142
	// pin: #712 (as above): the mumak's first damage 142 -> 139
	// pin: fix/map-object-properties-first (a transport makes its passengers when it is complete, RW 0x869ED4, so they are made after it and where it stands; measured with the old moment switched back on, which gives the old value): the mumak's first damage 139 -> 142
	// pin: PATHFIND-RECT-SEARCH-UNITS (RotWK only, on main 4f046256e): retail pathfind rect/search/rebuild parity moves the mumak's approach and the AI defender: first damage 142 -> 139
	// pin: accuracy/construction-dozer-action (as above): the mumak's first hit 139 -> 138
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f): an attack starts by aiming (RW 0x7486FD): first damage 138 -> 134
	CHECK(m.firstHit == 134);
	// merge queue q38 (LOCODIST-1's retail locomotor distance to the goal, RW 0x664127, moves the AI defender and the random stream; measured once on the merged tree and at each merge point, #172 keeps it): the mumak's graze 3997.75 -> 3997
	// pin: #207 (ClassifyWall's edge pass RW 0x936686 .. 0x936811: the wall tops' rims refuse every locomotor, the closest height layer RW 0x9362A3, every ramp stamped again newest first RW 0x935BFF; routes and the random stream move at Helm's Deep), measured once on the merged tree and at each merge point (#211, QPATH-1, SIEGEFALL-1 and TOPPLE-1 keep it): the mumak's graze 3997 -> 3997.75
	// pin: #220 (a goal in a ramp or wall-top cell is searched on its own layer, RW 0x6FD2B2 -> 0x680A75 and validMovementPosition RW 0x6EA52E .. 0x6EA547; the corridor's +1000 on every ground-grid layer RW 0x6F9DC7 / 0x76550F), measured once on the merged tree with #207 and #211: the AI defender and the random stream move with the wall-top and ramp goals: the mumak's graze 3997.75 -> 3998.5
	// pin: merge queue q42 (#220's wall-top and ramp goals on top of q41's DECOMPFIX-1104B; measured once on the merged tree and at each merge point, #216 keeps the archive's value, CASTLEATK-1 and #225 keep #220's): the mumak's graze 3997.75 (#220 alone: 3998.5) -> 3997.75
	// pin: merge queue q66 (as above): the mumak's graze 3997.75 -> 3999.25
	// pin: #630 (AnimalAIUpdate orders no wander goal off the ground layer, RW 0x8827D3 / 0x882A72: Helm's Deep's animals no longer walk to its ramps and wall tops, so the random stream moves; measured in three runs, and with that one check switched off the old values come back): the mumak's graze 3999.25 -> 3997
	// pin: PATHFIND-RECT-SEARCH-UNITS (as above): the mumak's graze 3997 -> 3999.25
	// pin: accuracy/construction-dozer-action (as above): health after it 3999.25 -> 3997.75
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f): as above: the graze 3997.75 -> 3999.25
	CHECK(m.healthAfterFirst == 3999.25f);
	// merge queue q33 (#133's straight production exits move the scene's computer players; measured at each merge point): death 423 -> 407
	// pin: lane VISIONDEF-1 (the vision height bonus with RotWK's ThingTemplate defaults and per-object ground reference, RW 0x73FB7A / 0x69264D: every unit's sight, its targets and the AI's moves change; measured on the lane's tree): death 366 -> 372
	// pin: accuracy/attack-approach-move-ability: as above: 372 -> 371
	CHECK(m.deathFrame == 371);
	const AttackResult d = siegeAttack(*s, kHelmsDeep, "Main Gate", "DwarvenDemolisher", false, 250.0f, 600, true);
	print("DwarvenDemolisher", d);
	CHECK(d.slotAtHit == 1); // DwarvenBatteringRamGate
	// merge queue q27: first damage 254 -> 316, death 320 -> 382, GATEPUSH-1 (the gate's RepelCollidingUnits; measured at each merge point)
	// merge queue q29: first damage 316 -> 315, death 382 -> 381, FBSIM-1 (the scene's computer defender builds phantom sites; measured at each merge point)
	// merge queue q31 (#68's ambient wanderers draw from the game's random numbers; measured at each merge point): first damage 315 -> 317, death 381 -> 383
	// merge queue q32 (#159's ramp cells (RW 0x93527F: Helm's Deep's ramps meet the ground and the wall tops only at their two ends) move the AI defender and the random stream; measured once on the merged tree, the change appears at #159's merge point): first damage 317 -> 313, death 383 -> 379
	// merge queue q34 (#161's block search, block zones RW 0x9389A6 and raised branch RW 0x9389CE, gives the siege engine and the AI defender other routes at Helm's Deep;
	// measured once on the merged tree and at each merge point, SPELLFIX-1 and #160 keep the archive's values): first damage 313 -> 209, death 379 -> 275
	// merge queue q35 (#132's ground-structure melee reach, measured once on the merged tree and at each merge point; SIMSMALL-1, #178 and #179 keep the archive's values): first damage 209 -> 216, death 275 -> 283
	// merge queue q37 (measured once on the merged tree): first damage 243 -> 245, death 309 -> 312
	// pin: #207 (ClassifyWall's edge pass RW 0x936686 .. 0x936811: the wall tops' rims refuse every locomotor, the closest height layer RW 0x9362A3, every ramp stamped again newest first RW 0x935BFF; routes and the random stream move at Helm's Deep), measured once on the merged tree and at each merge point (#211, QPATH-1, SIEGEFALL-1 and TOPPLE-1 keep it): the demolisher's first damage 245 -> 242
	// pin: merge queue q41 (DECOMPFIX-1104B: AIMAIM-1's aim, RW 0x75232F, with BUMP-1's give-way rules and STARTRANGE-1's start range; measured once on the merged tree and at its merge point, NECRODIE-1 keeps it): first damage 242 -> 250
	// pin: merge queue q43 (#231's DEFENSIVE tactic; measured once on the merged tree and at each merge point, the later items keep it): first damage 250 -> 249
	// pin: lane WALLMELEE-1 (adjustToMeleeDestination RW 0x6EEBC1 searches the destination's layer for the unit, RW 0x680A75: the approach point beside the gate, moved by 5 in x and y for the even footprint (RW 0x6EE62D), falls in a side cell of HelmsDeepGatehouseRight's ramp, layer 0x10 (RW 0x93527F), whose layer RW 0x6EE600 answers with no height test; the spiral's first cell is (269, 263) on that ramp, about 187 high, where the ground-layer search refused every cell. That goal is out of reach: FindClosestPath (RW 0x6FB869) moves the unit about 40 toward it before the attack falls back to a path to the gate itself, as on main, so it reaches the gate later; measured once on the merged tree, with that one rule switched off main's frames come back, the lane's other rules switched off change nothing, #220's goal layer switched back changes nothing): the demolisher strikes once from 5.4 against the gate, gives way and strikes on from 48.0 (main: every blow from 48.1); first damage 250 -> 241, death 318 -> 354 (on main; port onto merge queue q44's base, after q43's DEFENSIVE tactic: first damage 249 -> 241, death 317 -> 353)
	// pin: accuracy/simmath-terrain-geometry (as above): the demolisher's first damage 241 -> 247
	// pin: PATHFIND-RECT-SEARCH-UNITS (as above): the demolisher's first damage 247 -> 246
	// pin: accuracy/construction-dozer-action (as above): the demolisher's first hit 246 -> 270
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f): the attack aims first and the machines' draws move the AI defender and the random stream (RW 0x7486FD, RW 0x753755): first damage 270 -> 271
	CHECK(d.firstHit == 271);
	CHECK(d.healthAfterFirst == 3000.0f);
	// pin: #207 (ClassifyWall's edge pass RW 0x936686 .. 0x936811: the wall tops' rims refuse every locomotor, the closest height layer RW 0x9362A3, every ramp stamped again newest first RW 0x935BFF; routes and the random stream move at Helm's Deep), measured once on the merged tree and at each merge point (#211, QPATH-1, SIEGEFALL-1 and TOPPLE-1 keep it): its death 312 -> 309
	// pin: merge queue q41 (DECOMPFIX-1104B: AIMAIM-1's aim, RW 0x75232F, with BUMP-1's give-way rules and STARTRANGE-1's start range; measured once on the merged tree and at its merge point, NECRODIE-1 keeps it): death 309 -> 318
	// pin: merge queue q43 (#231's DEFENSIVE tactic; measured once on the merged tree and at each merge point, the later items keep it): death 318 -> 317
	// pin: #630 (AnimalAIUpdate orders no wander goal off the ground layer, RW 0x8827D3 / 0x882A72: Helm's Deep's animals no longer walk to its ramps and wall tops, so the random stream moves; measured in three runs, and with that one check switched off the old values come back): the demolisher's death 353 -> 352
	// pin: #712 (as above): the demolisher's death 352 -> 351
	// pin: accuracy/simmath-terrain-geometry (as above): the demolisher's death 351 -> 313
	// pin: PATHFIND-RECT-SEARCH-UNITS (as above): the demolisher's death 313 -> 312
	// pin: accuracy/construction-dozer-action (as above): the gate's death 312 -> 336
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f): as above: death 336 -> 338
	CHECK(d.deathFrame == 338);
	const AttackResult c = siegeAttack(*s, kHelmsDeep, "Main Gate", "MordorCatapult", false, 500.0f, 600, true);
	print("MordorCatapult", c);
	// on the archive (SIEGE-1, test_siege1_gate.cpp): from 500 toward Player_2_Start the catapult's stones meet HelmsDeepGatehouseRight in their line of fire,
	// as RotWK's rules give, so the gate takes nothing (#64 measured 24 / 3245.99 / 262 before FLANK-1)
	CHECK(c.firstHit == -1);
	CHECK(c.healthAfter == 4000.0f);
	CHECK(c.deathFrame == -1);
}
