# Commander v2: a fair skirmish AI

**Goal.** One computer opponent that beats retail Brutal and strong human players, with every faction, on every map and with mods. It replaces nothing: retail Easy, Medium,
Hard and Brutal keep their play and their state hashes.

**Rules it plays by**

| Rule | Meaning |
|---|---|
| Fog of war | It knows what a human in its seat is shown and nothing else (`AIFair`). This is the fairness criterion |
| No gifts | No resource, cost, build time or stat bonus, no AI-only upgrade. It gives the commands a human gives |
| Speed | It may be somewhat faster than a human. Its action rate is logged, not capped |
| Lockstep | Part of the simulation: `SimMath` and integers, fixed budgets (never the wall clock), fully hashed and saved |
| Any data | No template, faction or map name in the code; everything is read from the loaded game or mod |

**Design.** A deterministic player that reads the engine's own data (weapons, armor, costs, resource discs), with a small search over an abstract fight model. Learning is used only
for what can't be computed: tuning planner constants, correcting the fight estimate, guessing the hidden army. The earlier neural design is in
[`history/COMMANDER-V2-PPO-SPEC.md`](history/COMMANDER-V2-PPO-SPEC.md) with the reason it was stopped.

## Phases and gates

A phase is done when its gate is met on worlds that were not used to tune it.

| Phase | Builds | Gate |
|---|---|---|
| **0 Measurement** | `ArmyValue`, `AIFair`, `AICompetence`, match harness | See below |
| **1 Hands and eyes** | `AIActuator` (every player command), `AIKnowledge` (memory of what was seen), slot type, hash and save | Every command type with all 7 factions; 200 Linux / Windows matches and save / load runs without a desync; retail AI hashes unchanged |
| **2 Economy** | Economy, production and spellbook planners | Undisturbed 10 minutes, per faction: at least 95 % of the best of 200 searched build orders' income; production idle under 5 % while affordable; heroes, upgrades and powers bought |
| **3 Combat** | `CombatEstimator`, army groups, squad scripts, `PortfolioSearch`; the arena calls the same code | Names the winner of at least 85 % of uneven held-out fights; trade at least 1.4 against attack-move at equal cost, at least 1.15 with every faction |
| **4 Strategy** | `AIStrategist`: raids, defence, scouting, siege | At least 95 % against Hard and against Brutal **with every faction**, held-out maps included; median win under 15 minutes; trade at least 1.0 |
| **5 Tuning** | SPSA on the constants, a sequential test before every merge, scripted exploiters | At least 70 % against every exploiter, 60 % against the previous release, no faction under 50 % |
| **6 Humans** | Test matches with at least 8 strong players | At least 27 of 40 won, and no player wins three in a row with the same plan |

## Phase 0: how strength is measured

**One pair, one world.** A world is a map, a seed and the factions at the two start positions. It is played twice with the controllers swapped, so both play both sides of it and the
map, the factions and the start position cancel out. Two copies of one controller must give the same match twice, bit for bit, and therefore exactly 50 %. The 95 % interval is
computed from the spread between pairs, because the two matches of a pair are not independent.

**Nothing is swept under a draw.** A failed load, a crash, a timeout or an engine error is listed and makes the run fail; its pair is not scored. A match still open at the limit
(35 minutes by default) is half a point. The score adjudicated by assets (3 : 1) is a second number next to it, never mixed in.

**Held-out maps.** Every 4th official two-player map in name order (6 of 24) is never used for tuning: `--maps heldout` plays them.

**Value (`ArmyValue`).** Build cost × (sum of the living men's health) ÷ (men of a full horde), in integer thousandths. Every term is one man's, so a wound or a death can only lower
it. An object without a cost is worth 0; so is a summon with a running clock, whose template often has a cost that nobody paid. Upgrades and experience are not counted.

**Fairness (`AIFair`).** `Visible` (all of it may be read), `Remembered` (a scouted building in the fog: only that it stands there) or `Hidden`. The harness can check it during real
matches against the picture the client would draw (`--audit N`): *leak* means the AI knew something a human is not shown, *blind* the reverse.

**Damage (`AICompetence`).** `effectPercent` is the share of a shot's damage the game's own armor code leaves, from the attacker's best weapon.

### Use

```
ninja -C engine/build openbfme_eval_harness
python3 tools/ai_v2/run_eval.py --a brutal --b hard --pairs 98 --out <new folder> --pool local=8 --verify 10
```

`--pool NAME=COUNT:COMMAND` adds workers on another machine (for example over ssh); `--verify N` then replays matches on the other machine and compares the state hash. Set
`ROTWK_INSTALL`, `BFME2_INSTALL` and `OPENBFME_LOGIC_THREADS=1`. The controllers are `idle`, `easy`, `medium`, `hard`, `brutal`, `commander` and `drill` (Phase 1).

## Phase 0 results (2026-12-22, engine at `d707a70c`, RotWK 2.01)

| Gate | Result |
|---|---|
| Idle against idle | 50.0 %, 49 of 49 pairs bit-identical |
| Brutal against Brutal | 50.0 %, 142 of 142 played pairs bit-identical |
| Same match on another machine (GCC 15 on an i7, GCC 14 on a VPS) | 122 of 122 comparisons with the same chained state hash. Windows: see Phase 1 |
| A death never raises the owner's value | Holds for all 152 hordes with a build cost, wounded and killed in random order. The old measure rose on 563 of those kills |
| Fog and stealth | First audit: 7,027 mismatches in 54.7 million checks. Most were a wrong audit rule (a gate the client does draw), one a real leak (men of a horde hidden as a whole). After the fix: 0 leaks, 0 blind on the same 191 matches |
| v1's result against Brutal | In kind, not exactly: 35-1-4 where its notes have 39-0-1 (same 20 seeds and seats). It was replayed with its own later build, because its commander is wired into an older retail AI |

**The harness tells levels apart.** Brutal scores 94.9 % against Easy, 78.1 % against Medium, 69.5 % against Hard, 98.0 % against an idle player (median win after 8.8 minutes).

**What the numbers say about the opponent**

* Brutal depends heavily on its faction: against itself Goblins score 76 % and Angmar 15 %. A result with one pairing says little; hence the balanced schedule.
* Some maps favour one start position strongly (on Carn Dum one side owns a castle). Swapping seats cancels it, but such a pair tells little about strength.
* Brutal loses more army value than it destroys even when it wins (0.73 against Easy). Winning alone is not evidence of good fighting: watch the trade as well.

**Baselines for the commander**

| Player | Against Brutal, 49 worlds, all factions, 18 maps |
|---|---|
| Brutal itself | 50 % |
| v1's champion (its own engine build, 1500 starting cash) | 66.3 % (about 59 to 74), 44 wins, 42 draws, 12 losses; trade 0.89 |

The old neural micro was measured again on the corrected value: 42.3 % of 1,000 fights against 43.1 % for one scripted attack-move. It stays retired.

**Throughput.** About 435 frames a second per local core with two active armies, 105 on the VPS (0.24 of a local core); 9 local and 14 VPS workers play 1,700 to 2,000 matches an
hour. 98 pairs give about +-6.5 points.

**Known faults outside this work**

* A retail AI that weighs its battle-assist spell near the Men's `RohanOathbreakerHordeSmall` stops the game with an exception: `AODHordeContain` is not ported, so that horde has no
  container (`AISpecialPowerUpdate RW 0xA0260A`). 11 of 882 matches between retail levels ended so. They are listed as `engine_error` and not scored.
* `test_aiexpand1_expansion.cpp` fails with retail files on unmodified `d707a70c` too (four frame pins).

## Phase 1: hands and eyes

**A commander is a human player to the logic** (`PLAYER_HUMAN`): it gets none of the gifts, upgrades and shortcuts the game hands to its computer players. Its orders come from the
simulation instead of a mouse. Every peer computes them, so they never travel over the network and are in no replay.

| Part | What it is |
|---|---|
| `AIKnowledge` | What the player has seen, kept as an attentive human keeps it. *Visible*: this frame's facts. *Remembered*: a building in the fog as it was last seen. *Lost*: a unit that left sight, with where, when and in what state. A record ends only when the player sees the thing end |
| `AIActuator` | Everything a human can order with mouse and keyboard, as the same messages through the same dispatcher |
| `CommandAvailability` | Whether a button may be pressed. Moved out of the control bar unchanged, so that the interface and the commander ask the same code |
| `AICommanders` | The commanders of a game. All of them look first, then each acts, once per logic frame right after the players' commands |
| `AICommanderBrain` | What decides. Phases 2 to 5 fill it; without one a commander looks and remembers and orders nothing |

**Rules of the hands**

* Only the player's own objects take orders, and a foreign object can be named only while it is in sight. For everything else the answer is `NotInSight`, the same whether the thing
  is hidden, gone or never existed: a different answer would tell.
* The interface refuses much before a message exists, and the logic does not ask again. Those refusals are repeated here.
* A click means one thing, as it does for a human. In the interface's order: siege ladder, enter, attack, capture, finish a building, repair. A worker that may enter a tunnel cannot
  repair it with a click.
* Attack-move exists only as a button in this game, so only units that have it can do it.
* How many messages a commander sends is counted, hashed and saved, not capped.

**The lobby.** With `OPENBFME_COMMANDER` set in the environment, skirmish offers "Commander AI" as a fifth computer player. It has no brain yet and stands still, which is why the
entry is not shown otherwise. Network games never offer it: the lobby server does not know the state. The kept game writes it as `CC`.

**Hash and saves.** A game without a commander has the hash and the save bytes it had before. With one, `obfme:SkirmishAI` is version 10 and loads only into a game with the same
commanders ([SAVES.md](SAVES.md)).

**The drill** (`tools/ai_v2/CommanderDrill.h`) is a brain that wants nothing and tries everything: random orders of every kind. It is the controller `drill` of the harness;
`commander` is one without a brain. `save=N` in a job saves the match at frame N, plays on, loads, and compares every frame with what was played.

## Phase 1 results (2026-12-22, engine at `8fbfe50f` with this change and #664, RotWK 2.01)

| Gate | Result |
|---|---|
| Every command type, all 7 factions | `test_ai_actuator.cpp` presses every button of every object a faction can make, and clicks on ten kinds of targets, once through the real interface and once through `AIActuator`: 13,047 orders, 0 differences (about half are sent alike, half refused alike) |
| Linux and Windows | 210 of 210 matches with the same chained state hash and the same orders (140 drill against drill, 70 drill against Brutal, all factions, 903,025 frames). Three builds: GCC 15 and GCC 14 on Linux, Clang (llvm-mingw) for Windows; the Windows build ran under Wine, not on Windows itself |
| Save and load | 157 of those matches were saved at a random frame, loaded and played on: 391,871 frames compared, 0 different |
| Retail AI unchanged | Brutal against Hard, 60 pairs before and after: 118 of 118 finished matches with the same hash in every check (746,929 frames), on Linux and on Windows. The other pair stops in both with the fault listed under Phase 0 |
| Fog of war | 17.4 million `AIFair` checks during the matches: 0 leaks, 0 blind. A test asks every order about a thing in the fog and about one that does not exist, and gets the same answers |
| Cost | Looking and remembering takes about 7 microseconds a frame. A match against a commander without a brain is the same match as against an idle human |

**Three faults in the engine's own saves**, found by the drill. They were there before, concern every saved game and are fixed in a change of their own (#664): a unit hovering over
water could make a save unreadable, the pathfinder's leftover costs and a horde's switched formation were not in the save. The save and load row above was measured with those fixes.
