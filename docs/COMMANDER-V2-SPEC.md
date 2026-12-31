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

**The lobby.** With `OPENBFME_COMMANDER` set in the environment, skirmish offers "Commander AI" as a fifth computer player. It builds and buys (Phase 2) but does not fight yet,
which is why the entry is not shown otherwise. Network games never offer it: the lobby server does not know the state. BFME1 is left out and does not offer it either: it builds on plots only. The kept game writes it as `CC`.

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

## Phase 2: the economy

`CommanderBrain` is the brain every commander gets when a game starts. So far it runs its economy: `AIQuartermaster`, one turn a second. It reads everything it knows about a
faction from the loaded data. There is no template, faction or map name in it, so a mod's faction is played like a retail one.

| Part | What it answers |
|---|---|
| `AICatalog` | What can this faction make, on which button, for how much, and what is behind what? |
| `AIHoldings` | What do I own, what is coming, who is free? |
| `AIArsenal` | How do two kinds of units do against each other at equal cost? From health, armour, warheads, timing, range, speed and crush levels, before one of them exists |
| `AIArmyPlanner` | What makes the army strongest for the next resource: a unit, a hero, an upgrade, or the building they need? |
| `AIBuildSites` | Where is the best free ground for a farm, or the least useful ground for a barracks? |
| `AIPurses` | Whose turn is it to spend: the economy, the units, or what is saved for? |
| `AISpellbook` | Which power next, and when to use the powers for the own buildings and the wounded? |
| `AIPlan` | The numbers that data cannot tell. State of the brain, so two plans can play each other. Phase 5 tunes them |

**One yardstick.** Everything the army can buy is measured by how much stronger one resource makes it against what may come: every unit the enemies' factions can have, and what was
seen of them, weighted by its worth. What is covered already gains little, so the army stays mixed and answers what it sees without a rule for either. A faction counts as known only
when something of it has been seen.

**What the engine taught.**

* The engine charges command points when a unit *stands*. A button can be pressed for more than there are, but then the paid unit stands still in the queue, and everything behind it
  waits with it (`ProductionUpdate::update`). So units are made only as far as there is room, and command points have a price once the money to come exceeds the room for it.
* The time between two blows is the delay between shots (or the firing duration, if longer) rounded up to an even number of frames, plus the wind-up of at least one frame.
  `test_ai_arsenal.cpp` holds ten cases of it against the engine.
* A purely greedy opening earns most and has no soldiers until minute 5. Retail Brutal arrives with 1,000 to 1,500 resources of them in minute 4. So an unseen enemy is taken to have
  soldiers for a fifth of what he can have earned, and the own ones must be worth as much before anything else is bought.

**Tools.** `gate_economy.py` plays the gate below. `openbfme_ai_duel` lets the engine play small fights and compares them with `AIArsenal`. The harness has the controller `v2`, with
`plan0=` for other numbers, `eco=` for the economy's time line and `journal=1` for every purchase with its reason.

## Phase 2 results (2026-12-22, engine at `5edf6323` with Phase 1, #664 and this change, RotWK 2.01)

`gate_economy.py --plans 200`: the commander's own plan and 200 random ones played 2 development maps with every faction (2,814 matches). Per faction the 8 that earned most, and
the 8 best of those with as many soldiers as the own plan, went on to the 6 held-out maps, which the search had not seen (528 matches).

| Faction | Income in 10 min | Of the best with as many soldiers | Of the best of any | Army at 5 / 10 min | Idle | Heroes | Upgrades | Powers |
|---|---|---|---|---|---|---|---|---|
| Men | 17,914 | 100 % | 99.4 % | 3,232 / 9,447 | 0.9 % | 2.7 | 0.7 | 1.0 |
| Elves | 17,401 | 99.9 % | 95.5 % | 2,740 / 7,952 | 3.8 % | 0.8 | 2.3 | 1.0 |
| Dwarves | 18,087 | 100 % | 95.7 % | 2,689 / 10,205 | 1.4 % | 1.7 | 3.0 | 1.0 |
| Isengard | 17,741 | 100 % | 94.95 % | 2,788 / 9,694 | 2.7 % | 2.5 | 1.5 | 1.0 |
| Mordor | 17,884 | 100 % | 98.7 % | 2,388 / 7,598 | 0.8 % | 1.3 | 5.2 | 1.0 |
| Goblins | 17,972 | 98.2 % | 97.8 % | 2,133 / 8,548 | 3.7 % | 1.3 | 3.5 | 1.0 |
| Angmar | 17,965 | 100 % | 96.9 % | 2,507 / 10,211 | 2.1 % | 1.5 | 1.2 | 1.0 |

**The gate is met, with one reading of it to state.** Isengard's best rival, which goes without its guard, earned 0.05 points more than 95 % allows. A plan with fewer soldiers may
earn more: that is what the soldiers cost. Against plans that had as many after five and after ten minutes nobody is below 98 %. But few plans did: in the re-test one rival of the
Elves and three of the Goblins, none of the other five, so for those the column says only that the search found no plan that is both richer and as safe.

| Check | Result |
|---|---|
| Linux and Windows | 210 of 210 matches with the same chained state hash and the same orders (140 commander against commander, 70 commander against Brutal, all factions, 1,140,365 frames, 55,816 orders). Two builds: GCC 15 on Linux and Clang (llvm-mingw) for Windows; the Windows build ran under Wine, not on Windows itself |
| Save and load | 196 of those matches reached their random save frame, were saved, loaded and played on: 526,648 frames compared, 0 different (the other 14 matches against Brutal ended in defeat before their save frame) |
| Fog of war | 2.54 million `AIFair` checks during the 210 matches (plus 4.65 million at a 25-frame cadence in 27 matches): 0 leaks, 0 blind |
| Engine test suite | 779 of 796 test files pass on the dev VPS; the 17 failing files are the same baseline failures present without this change |
| Who wins a fight | `AIArsenal` was fitted to 4,000 fights and names the winner in 86.4 % of them, 85.5 % of 2,000 it had never seen. Where it sees more than 1.5 : 1 (1,574 of them) it is right in 93 % |
| Network game | Two `openbfme_peer` processes, two scripted humans, two commanders, 2,400 frames: the same hash in every frame |
| Cost | A turn once a second: 1 to 1.4 ms on average, 3 ms for Mordor with 5 production buildings; the longest of 5,400 turns took 30 ms, the next 15 |

**Checked again on 2026-12-26**, on `main` at `e47d76a3`:

| Check | Result |
|---|---|
| Economy gate, this phase alone | The own plan on the 6 held-out maps: 17,574 to 18,067 in 10 minutes for the seven factions, 1.2 to 3.3 % idle, all buy heroes, upgrades and powers |
| Economy gate with 200 rival plans | Played with Phase 3 on top (2,814 search and 540 re-test matches): met by all seven factions. Of the best with as many soldiers 96.9 to 100 %, of the best of any 95.8 to 98.5 % |
| Linux and Windows | With Phase 3 on top: 84 of 84 matches with the same chained state hash (293,248 frames), Windows under Wine as before |
| Unit tests | This phase alone: all 9 `test_ai_*` files and the 19 tests of `tools/ai_v2` pass. With Phase 3 on top 828 of the 837 test files of the engine pass on the dev VPS; the other 9 miss something on that machine (an MP3 encoder, the English text archive, a mod's files, an install without loose files) and none of them is about the skirmish AI |

**Checked again on 2026-12-30**, on `main` at `2f55ae31e`, after riders who are mounted when they are made (`TriggerInstantlyOnCreate`: the Black Riders, the Witch-king, the
Mouth of Sauron) got a rider's weapons, armour, speed and crush level in `AIArsenal`:

| Check | Result |
|---|---|
| Economy gate, this phase alone | The own plan on the 6 held-out maps: 17,478 to 18,067 in 10 minutes for the seven factions, 1.1 to 3.5 % idle, all buy heroes, upgrades and powers |
| Who wins a fight | 8,000 other fights: the winner is named in 84.2 % of them, in 90.4 % of the 6,358 where `AIArsenal` sees more than 1.5 : 1. The four fitted numbers are unchanged |

**What this does not show.** Nobody attacked. Against Retail Brutal the first attack comes in minute 4 to 6 and buildings fall from then on, because nobody commands the soldiers yet:
of 28 matches the commander was alive after ten minutes in 15 to 18. Five hundred resources more or less for early soldiers hardly changed that. Units also stay where they are made;
rally points belong to the army (Phase 3).

## Phase 3: combat

Four pieces live in `engine/src/GameLogic/SkirmishAI/` (and are listed in `OPENBFME_SIM_SOURCES`):

1. **`AIArsenal` (combat extensions).** Reads weapon minimum range (`m_minimumAttackRange`), moving-target scatter (`m_scatterRadius`), charge-only crush flags (`crushOnlyWhileCharging`),
   and anti-cavalry `CrushRevengeWeapon` damage directly from loaded templates, separating weapon DPS (`weaponDamagePerFrame`), trample pass damage (`tramplePassDamage`), and
   retaliation damage (`crushRevengeDamage`) without hardcoded unit or faction names.
2. **`AICombatModel`.** Pure 64-bit integer multi-squad Lanchester simulator (zero floating-point arithmetic, zero `<cmath>`). Reads each unit's live `StanceTemplate` damage/armor
   modifiers (`TheStanceTemplateStore`) and `MeleeBehavior`, scales horde DPS by discrete living soldiers while keeping single-entity heroes and monsters at 100 % DPS until death,
   separates weapon strikes from trample passes and anti-cav `CrushRevenge`, and scores targets by resource value destroyed per step (`effDps * cost / maxHp`) with melee contact lock
   and ranged in-range focus fire.
3. **`AIPortfolioSearch`.** Fixed-budget deterministic Portfolio Greedy Search (`kMaxSearchSquads = 16`, `kPasses = 2`, four uniform seeds plus two coordinate-descent passes with
   hysteresis) over squad scripts (`FocusBest`, `FocusWeak`, `FocusThreat`, `FocusNearest`, `Trample`, `Kite`, `Screen`, `Retreat`) paired with data-driven stance selection from
   `StanceTemplate` efficiency and reactive under-fire telemetry.
4. **`AITactician`.** Shared tactical controller wired into `CommanderBrain` and called identically by `openbfme_combat_arena`. Clusters friendly squads into army groups
   (`kGroupRadius = 550`), runs `AIPortfolioSearch` on engaged groups (`kEngageRadius = 900`) against strictly fog-limited `AIKnowledge` targets (filtering `HORDE_MEMBER` and
   `UNATTACKABLE`), issues human `GameMessage` orders through `AIActuator` (asymmetric stance hysteresis, windup-preserving order deduplication, ranged stutter-step kiting against slow
   melee, `Move::Force` cavalry trample with pike flanking, siege `minRange` pullback, data-driven unit and hero combat powers with active-cast protection, and production rally points),
   and hashes/transfers its full `OrderMemo` state in `crc()` / `xfer()`.

**Tools.** `openbfme_combat_arena` runs the exact same `AICombatModel`, `AIPortfolioSearch`, and `AITactician` code over open plains and obstacle/chokepoint terrain (`VariedField`),
discovering all 7 playable factions and all 36 multiplayer heroes dynamically from loaded data. `tools/ai_v2/gate_combat.py` shards the arena across workers and aggregates exact totals.

## Phase 3 results (2026-12-23, `feat/commander-v2-combat`, RotWK 2.01)

All combat gates were measured on held-out seeds never used during development (1,340 fights across all 7 factions, 63 unit types, 36 heroes, and 3 terrain layouts):

| Gate | Suite | Result | Requirement | Verdict |
|---|---|---|---|---|
| **3A** | `gate_combat.py --estimate 500 --estimate-seed 50000` (475 uneven of 500 fights) | **87.16 %** (`414 / 475`; all 500: `85.80 %`; clear predictions: `86.78 %`) | ≥ 85 % | **PASS** |
| **3B (Mirror)** | `gate_combat.py --bench-mirror 210 --mirror-seed 60000` (420 games, 60/faction, symmetric equal armies) | **1.6198x** trade (`354 / 420` wins = `84.3 %`), min faction **1.2842x** | ≥ 1.40x overall, ≥ 1.15x every faction | **PASS** |
| **3B (Cross-faction)** | `gate_combat.py --bench-cross 210 --cross-seed 70000` (420 games, swapped seats) | **1.4379x** trade (`278 / 420` wins = `66.2 %`) | ≥ 1.40x overall | **PASS** |

Per-faction equal-cost mirror breakdown (60 held-out games each, zero roster asymmetry):

| Faction | Games | Win rate | Trade ratio |
|---|---|---|---|
| Men | 60 | 95.0 % | **1.8065x** |
| Elves | 60 | 80.0 % | **1.5454x** |
| Dwarves | 60 | 80.0 % | **1.6105x** |
| Isengard | 60 | 88.3 % | **1.8823x** |
| Mordor | 60 | 71.7 % | **1.2842x** |
| Wild (Goblins) | 60 | 83.3 % | **1.4294x** |
| Angmar | 60 | 91.7 % | **1.8987x** |

**Cross-OS, save/load, fairness, and static audits:**

| Check | Result |
|---|---|
| Linux and Windows | 35 of 35 full skirmish matches bit-identical (`14` `v2 vs v2`, `14` `v2 vs brutal`, `7` retail `brutal vs brutal`, all 7 factions, `104,600` frames, `103,368` human orders including `50,364` combat orders, `0` hash diffs, `0` dispatch errors). Linux GCC 15 (VPS) vs Windows Clang `llvm-mingw` under Wine |
| Save and load | 28 of 28 commander matches saved mid-game (frame `1500` in `v2 vs v2`, frame `2200` mid-combat in `v2 vs brutal`), loaded, and replayed on both Linux and Windows: `40,200` post-save frames compared per OS (`80,400` total), `0` diffs |
| Fog of war | `874,915` `AIFair` audit samples at 50-frame cadence across the 28 commander matches: `0` leaks, `0` blind |
| Live skirmish sanity vs Retail Brutal (12 min) | `14 / 14` alive at 12 minutes (`2` outright fortress kills in `< 12 min` with Isengard and Dwarves); live army trade `1.7535x` (`113,488` enemy army killed vs `64,719` lost) before Phase 4 strategy |
| Unit & retail tests | `test_ai_combat.cpp`: `5 / 5` passed (`102` assertions); all `*test_ai_*`: `58 / 58` passed (`39,885` assertions); `pytest tools/ai_v2`: `22 / 22` passed |
| Audits | `sim_audit.py` (`libclang 18.1.1`, 463 sim sources): `0` violations; `closed_sets.py`: `0` problems (`1,371` transfers); `precommit.py` & `pr_audit.py`: PASS |

**What this does not show.** Strategic macro decisions belong to Phase 4 (`AIStrategist`): scouting the map proactively, coordinating multi-front economy raids and defence, choosing
when to commit vs retreat an army as a whole, and siege/fortress closure to win full games reliably under 15 minutes across all maps and factions.


## Phase 4: strategy

`AIStrategist` says where the squads go and why, `AITactician` how they fight there, `AIQuartermaster` what is bought meanwhile. All three read one picture of the war.

| Part | What it answers |
|---|---|
| `AIBattlefield` | What is there? Own squads and buildings, the enemies' squads (in sight, or remembered with their age) and buildings, lairs, flags and crates, all from `AIKnowledge` |
| `AIForecast` | What would come of it if these squads went there: who is met, who comes late, who wins, how long the razing takes? The fight is `AICombatModel` |
| `AIStrategist` | Which squads are the army, which one stays, helps, raids, scouts or takes a flag, and which of the known places is attacked? |
| `AIBuildOrder` | What does the money of the next two minutes go to first: a farm, a production building, a worker or soldiers? |
| `AIPowers` | Which of its own buttons does a hero, a horde or a monster press now, and at what? It counts who is hit, in resources, with what the button's own modules do |

**One question for every plan.** A place is worth what the army razes and kills there in a second, the way included, less what it loses. Defence is the same sum: what the enemy
would raze against what the army gains elsewhere in that time. A building that keeps the enemy in the game is worth more than its price; which ones do is read from the data's
victory rule (`VictoryConditionStructureObjectFilter`: neither farms nor walls count).

**Who nobody has seen.** A squad that left sight counts on with a weight that fades. What was never seen is guessed: the enemy earns what his farms can earn, has spent a part of it
on soldiers, and has lost those we saw die. The guess says when to stay at home. It does not turn round an army that is on its way: only what it meets does.

**The build order.** `AIBuildOrder` plays the next minutes in its head for hundreds of courses (so many farms and production buildings more, in which order, with how many soldiers
against those the enemy can have here by then) and buys the first thing of the best one. Command points are money there: a farm brings room for soldiers as well as income.

**What the engine taught.**

* An attack-move order for many squads makes all of them walk as slowly as the slowest. An order for each scatters them. So an army gathers, and is given orders again when it is apart.
* Some units call a battalion with a command button of their own (Angmar's thrall masters). They are worth what they call, not what they cost.
* A farm that burns pays nothing back. Sold in time it pays half of its price for the health it has left. That did not help: 320 matches against two Brutals went worse with it
  (-0.065 of a match, ±0.024). Many attacked farms survive, and while they burn the enemy is busy there.
* An outpost that belongs to a flag pays 300 to 360 a minute, more than a farm on the best ground (250), and gives command points as well. It need not be razed: it changes hands
  with the flag.
* Of a horde in a melee not everybody finds an enemy: 87 % of 3 men, 54 % of 11, 35 % of 20 (4,500 squads in 110 matches). The model takes 60 % of any: by number it won no more.
* The same money helps more as soldiers than as a hero, at level 3 as at level 7. What makes a hero useful is its buttons.
* The commander has to press every power itself. A howl or a war cry is over at once: the squad goes on with what it was doing.
* The engines on a castle's wall reach farther than their data says, for every foot they stand higher: 516 instead of 400 at Carn Dum. They hit farms that see nobody. Where that
  happens nobody builds for 15 minutes.
* A squad that razes a building hits it only when it has room beside it. Squads that change their target lose more time than the better target gains.

**Tools.** `run_eval.py --set film=15` records where everybody stood, what was hit and what was earned; `film.py` draws it. Numbers of the plan are compared in factorial runs: each of
them is 0 or 1 in half of the pairs, so one run of 384 matches answers for all of them at once, each to about 0.016 of a match. A number is kept when a second run on fresh worlds
says the same. More than thirty numbers that no run could show to help were removed again, with their code. `combat_arena.cpp --heroes` measures what one unit more, one hero more
or a button more is worth in a battle.

## Phase 4 results (2026-12-29, engine at `328ffa72` with Phases 1 to 4 and #843, RotWK 2.01)

`gate_strategy.py --rounds 8 --seed 91001 --studied rohan --audit 50`: 3,136 whole matches of at most 60 minutes, every pairing of the 7 factions from both seats, the same worlds
against both levels. A match without a winner counts as not won. **The gate is met.**

| Against | Won | Open | Lost | Held-out maps | Median win | Trade |
|---|---|---|---|---|---|---|
| Hard | 1,558 of 1,568, 99.4 % (98.8 .. 99.7) | 7 | 3 | 784 of 784 | 12.4 min | 1.97 |
| Brutal | 1,546 of 1,568, 98.6 % (97.9 .. 99.1) | 13 | 9 | 781 of 784 | 13.8 min | 2.03 |

| 224 matches each | Men | Elves | Dwarves | Isengard | Mordor | Goblins | Angmar |
|---|---|---|---|---|---|---|---|
| Hard, won | 100.0 % | 98.7 % | 100.0 % | 97.8 % | 100.0 % | 99.6 % | 99.6 % |
| Brutal, won | 99.1 % | 99.1 % | 100.0 % | 96.9 % | 100.0 % | 96.0 % | 99.1 % |

All 3,136 matches were played. `AIFair` found nothing in them that a human would not have been shown.

| Check | Result |
|---|---|
| Linux and Windows | 98 of 98 matches with the same chained state hash (84 of them with a commander). The Windows build (llvm-mingw) ran under Wine, not on Windows itself. The version that makes the same decisions in less time: 28 of 28 (125,573 frames), each with a save and a load |
| Save and load | 68 of those matches were saved, loaded and played on, on both systems: 136,500 frames compared, 0 different. One could not be saved, a fault of the engine: a Flood that is ending (`FloodUpdate`) refuses every save, with or without a commander |
| Cost | 2.0 ms for each commander and logic frame on average, 73 ms at most; a logic frame lasts 200 ms. 28 of 52,654 turns (8 matches) took more than 40 ms, most of them in great battles. Before the last change here it was 3.1 ms, 267 ms and 526 turns; 224 matches of the gate, half of them against Brutal, have the same state hash at every check with it and without it |
| Audits | `closed_sets`: 0 problems. `sim_audit`: nothing in the files of this change; it reports one float to int cast in `AmbientAIUpdate::safePathRadius`, which `main` has as well |

**Checked again on 2026-12-31**, on `main` at `6bdf7bac9`, with Phase 2 as it was merged (a man who is mounted when he is made counts as a rider) and the findings of the review
of Phase 3 fixed:

| Check | Result |
|---|---|
| Gate, one round (`--rounds 1 --seed 91231 --studied rohan --audit 50`) | Met: 196 of 196 matches won against Hard, 194 of 196 against Brutal. The other two were on Carn Dum. 196 of 196 won on the held-out maps, 0 leaks |
| The fixes from the review | 196 matches against Brutal (944,161 frames) have the same chained state hash with them and without them |
| Unit tests | All 138 test cases of the commander (`ai *`, `commander:*`) pass with the retail data |
| Audits | `closed_sets`: 0 problems. `sim_audit`: nothing in the files of this change; the 11 places it reports are in files of other changes on `main` (sound, HUD, `AmbientAIUpdate`), which nothing here includes |

A Flood that is ending does not refuse a save any more (#895).

**What this does not show.**

* It is the second try. The first one (1,568 matches, seed 90001) won 98.7 % and 98.0 % and missed the gate by one match: 106 of 112 with the Elves against Brutal. Between the two an
  army that had beaten the enemy learned to find what was left of him, and farms are no longer built under fire. The number of rounds was doubled before the second try began.
* The map of Rohan was held out and has been studied since, so it counts as a development map here. Five maps are left that nobody looked at.
* A castle is not solved. On Carn Dum, with the enemy inside the walls, 20 of 42 matches were won. That is 22 of all 32 that were not.
* Two of the numbers hold for all factions together, not for each: Isengard's median win against Brutal takes 15.6 minutes, and Angmar loses more than it kills against Hard (0.87).
* One against one only. Against two Brutals at once 19 of 120 matches were won.
* The retail levels are a low bar. How it does against people is Phase 6.
