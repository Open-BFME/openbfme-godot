# Game editions: BFME2 1.06 and RotWK 2.01

The engine is growing two editions with their own rules (owner decision,
2026-10-29; rules for contributors in `AGENTS.md`):

- **BFME2 1.06** is the base. Its rules come from the clean BFME2 1.06
  `game.dat` (md5 `34391b253b0ee12d6cec1178f46d3bf9`); the Open-BFME-2
  decompilation is the reading aid.
- **RotWK 2.01** is BFME2 plus its differences (`RW 0x...` cites).

Today a BFME2 game runs RotWK's rules except for the variants listed under
"The edition variants so far". BFME1 is frozen in maintenance-only
experimental mode (RotWK's rules on BFME1 data, stop `S-5017`; see
`docs/BFME1.md#scope--maintenance-freeze`).

## Phase 0 (lane BFME2MODE-0)

Phase 0 measures the work and proves the first slice. It changes no version,
wire format or save format, and RotWK games are unchanged.

### The developer switch

`OPENBFME_EDITION=bfme2` (the game) or `openbfme_peer --edition=bfme2` mounts
BFME2 1.06's archives **alone** (no RotWK archive), for gameplay. There is no
player-visible option yet. The data decides the edition: `isBfme2Data`
(`engine/src/Common/GameEdition.h`) recognises BFME2 1.06's archives by their
legend (`SubsystemLegend.ini` and `AwardSystem.ini` without RotWK's
`SubsystemLegendExpansion1.ini`). The INI load then reads BFME2's legend; the
rules are RotWK's, but for the variants listed below. Any other value of the
switch is an error.

Because the data identity already covers every mounted archive, a BFME2 game
and a RotWK game can never join, replay or load each other's saves by mistake.
Since Phase 1's identity line (below) they are also refused by name.

### What Phase 0 proves

The tests are `engine/tests/test_bfme2mode0.cpp` (BFME2_INSTALL) and
`tools/re/test_edition_census.py`.

1. **BFME2 1.06 alone loads.** Every INI, every template and every BFME2
   map's object list load without an error. The named list in the test
   (`namedIniErrors`) is empty; its history is below.
2. **A BFME2-map AI-vs-AI skirmish is deterministic.** Two Medium computers
   play on BFME2's own Evendim for 3000 frames. They play twice, and the two
   runs agree on every frame hash. The same digest comes out on two CI hosts.
3. **The census below** measures the work.
4. **One constant branch is checked against the BFME2 1.06 `game.dat`**
   through `tools/retail_oracle` (section "Oracle" below).

### The named load errors (BFME2 1.06 alone)

BFME2 1.06 alone loads 4,238 templates with **no INI error**. Its 120 maps
place 123,461 objects, and every one of them resolves (no unresolved template,
no `map.ini` or read error). The named list in the test is empty.

The last named error was `Data\INI\Campaigns\RiskCampaign.ini`. Its
`WOTRTutorial` campaign has the rows `AddPlayer` and `Tutorial`, which no
other campaign of either game uses and the Living World parser had left as
stop S-1321. Both games have the same code for them, so both are now read in
both editions: `AddPlayer` (RW `0x6E309A`, BFME2 `0x6E1D22`) and `Tutorial`
(RW `0x7FAA42`, BFME2 `0x7F9258`). The campaign is read, not played (S-7880):
it is not in the list of scenarios, as in retail, where a campaign with a
tutorial is never offered (RW `0x7B9551`, BFME2 `0x7B8B2A`). BFME2 1.06
therefore offers 43 scenarios. RotWK 2.01 still offers its 15.

The first run with RotWK's field tables had two errors, both from one cause.
`BezierProjectileBehavior`'s row `PreLandingEmotionAffectsAllies` is in BFME2
1.06's table (BFME2 `0xC41B58`, parseBool, +0xB4) but not in RotWK's
(RW `0xC58368`). So `evilfactionsubobjects.ini` stopped at line 1590, as
retail stops a file on an unknown field, and its 53 later templates were not
defined: `MumakilHowda`, the Mordor catapult rocks, `RainOfFireProjectile`, ...
`CreateAHeroSystem.ini`'s `MUMAKILS_KILLED` stat then named a missing template.

The fix is a BFME2 row, registered per table like BFME1's rows. It is found
only in BFME2 1.06 data (`INIEnvironment::bfme2Data`); RotWK data still fails
on it as retail does.

Two names the scope review expected were never errors. `FadeAndDieOrnamentUpdate`
is a RotWK module too (RW `0x7A76CF`). `IFarmTemplate` is in no BFME2 1.06 INI.

### The edition variants so far

| System | Variant | RotWK 2.01 | BFME2 1.06 | Checked by |
|---|---|---|---|---|
| skirmish AI | FarmKillSquad team priority (`SkirmishAIEditionRules.h`) | 500 (RW `0x9BB49D`) | 30 (`0x9AD00B`) | `tools/retail_oracle/test_edition_oracle.py` (both game.dat files) |
| War of the Ring | the strategic game's rules (`LivingWorldEditionRules.h`, 20 rows; the table is in [WOTR-EDITIONS.md](WOTR-EDITIONS.md), section 1.1) | the treasury, its costs and income (RW `0x6E1A40`); a hero army moves two regions (RW `0x6B57B0`) | no treasury, recruits limited by world command points (`0x8FA83E`); every army moves one region (`0x6B27B5`); its own AI plans (`0x99DD3F`, `0x99D2DA`, `0x99BB50`, `0x99C93C`) | `test_bfme2_livingworld_edition.cpp` |
| projectiles | pre-landing scare relationship mask (`BezierProjectileBehaviorModuleData::preLandingRelationshipMask`) | 7, every object (RW `0x85F31A`) | 3 (enemies, neutral), or 7 with `PreLandingEmotionAffectsAllies` (`0x85C2B8 .. 0x85C2D4`) | `test_bfme2mode0.cpp`; the one BFME2 user, `MordorCatapultHumanHeadsProjectile`, says `No` |
| structures | a produced horde and the building's rally point (`StructureEditionRules.h`, as all the structure rows) | ordered there as soon as its last man is out of the door (RW `0x8A3D23 .. 0x8A3D32`) | stands until its men have walked to their places, then goes; an order given before that wins (`0x8A065C .. 0x8A0665`, `0x89ABEB .. 0x89AC28`) | `test_bfme2_castles_structures_parity.cpp` |
| structures | `buildObjectNow` of a horde by a builder | completed without its producer, so its men stand at once (RW `0x7979D4 .. 0x797A02`) | completed with its producer: no men from `InitialPayload` (`0x795511`) | the same test |
| structures | command set slots looked at for a Sell button or an offered unit | 33 (RW `0x793D8E`, `0x7950E2`) | 32 (`0x7919CB`, `0x792C81`) | the same test |
| structures | the computer's open gate with none of its units near | closes (RW `0x8B4DA6`) | closes only when an enemy is near (`0x8B0C9E`) | the same test |
| structures | an object put somewhere by `Object::teleportTo` (foundations, production exits) | its AI idles as on a player's order, unless it is leaving a factory (RW `0x696EE3 .. 0x696EF7`) | always as on the AI's own (`0x69668B`) | the same test |
| hordes | a man who joins a horde takes its rank (`HordeContain::menJoinAtItsRank`) | yes (RW `0x872D50`) | no: only his kind's experience in the horde counts (`0x86FA46` has no such call) | `test_horde_replacement_men.cpp` |
| INI data | field rows RotWK added (`IniEditionRules.h`, 40 names in 20 tables) | read, each by its parser (for example `FreezeAnimation`, RW `0xC7B2B8`) | "Unknown field" (`0x42DA1D`), as its tables do not have them (`0xC64450`) | `test_bfme2_ini_client_parity.cpp` |
| INI data | names RotWK added to 14 name lists (`IniEditionRules.h`, 47 names) | in the list (KindOf has 222 names, RW `0xDA0E68`) | not a member of the list (218 names, `0xDBBE18`): the list's own error, no value for the two AI lists that have none, an object's name in an object filter | the same test |
| INI data | the module class `SummonReplacementSpecialAbilityUpdate` | registered (RW `0x659991`) | not registered: the unknown module error (S-075) | the same test |
| client drawing | the subtractive shadow decal (type `0x10000`) and the frozen animation | drawn and held (RW `0x50977A`, `0x4BF62A`) | no such code (`0x509E11`, `0x4BFDFE`): only the rows and names above ask for them, so a BFME2 game never does | the same test |
| script engine | the map script action `NAMED_STOP_FLUSH` (599) (`ScriptEngineEditionRules.h`, as all the script engine rows) | stops the unit (RW `0x7C9CA2`; dispatch bound RW `0x7CAFCA`) | does not exist: the record does nothing (`0x7CA4E3`, `0x7B5FA8`) | `test_bfme2_script_engine_parity.cpp` |
| script engine | the map script condition `PLAYER_HAS_UNIT_TYPE_IN_TRIGGER_AREA_UNDER_ATTACK` (202) | exists (RW `0x7EA042`; the engine does not evaluate it yet and reports it) | does not exist: always false, even with NOT (`0x7EA9BD`, `0x7B6E07`) | the same test |
| script engine | command set slots the scripts walk (button edits, auto abilities, hunts, use-button actions, castle unpack test, computer upgrades) | 33 (for example RW `0x7C62B3`, `0x7C47AC`, `0x7E5248`) | 32 (`0x7C5819`, `0x7C3D16`, `0x7E466B`) | the same test |
| script engine | an object status named in a map script (`UNIT_CHANGE_OBJECT_STATUS`, `UNIT_HAS_OBJECT_STATUS` and the three for teams) | 106 names (RW `0x68CE4F`, `0xD8AFF0`) | the first 101 of them (`0x68C819`, `0xDA5F30`): `USER_DEFINED_1` and four more are unknown names | the same test |
| script engine | what a unit counts for in `SKIRMISH_VALUE_IN_AREA` and the threat level scripts | its own threat, by rank and health (RW `0x7E7EDB`, `0x69609F`, `0x7A5B03`) | its template's `ThreatLevel` (`0x7E7303`, `0x695844`, `0x7A2DBB`) | the same test; `test_script_threat.cpp` |
| script engine | a team whose units are all `SUPPORT` | joins its owner's default team (RW `0x7A2508 .. 0x7A2560`) | stays as it is (`0x79F0E3`) | the same test |
| script engine | a team's order list and threat order | written and expired every frame (RW `0x7A2567 .. 0x7A2577`) | no such list (`0x7A3C1E`) | the same test |
| combat | a SUICIDE weapon that hits its own shooter (`CombatEditionRules.h`, as all the combat rows without a name) | kills it, whatever the damage (RW `0x90E603 .. 0x90E61A`) | deals it the damage, no more (`0x908493 .. 0x908497`) | `test_bfme2_combat_weapons_parity.cpp` |
| combat | `MetaImpactNugget`'s `AffectHordes` | a shock wave also takes the battalion object (RW `0x9100A3`, `0x910128`, `0x9109A9 .. 0x9109EC`) | no such row: the men alone (`0x909E76 .. 0x909E81`) | the same test |
| combat | `AffectHordeMembers` of `AttributeModifierNugget` and `ParalyzeNugget` | the nugget goes on to every man (RW `0x90EB15`, `0x90F193`) | no such row: the object that was hit (`0x908987`, `0x908FA8`). A battalion still hands modifiers that are not `LEVEL` to its men, in both games (RW `0x870EB5`, `0x86DBD8`) | the same test |
| combat | `ParalyzeNugget` and the status `IGNORE_PARALYZE_NUGGET` | protects (RW `0x90F0F4`) | no such status (`0x908F1E`) | the same test |
| combat | `ParalyzeNugget`'s `FreezeAnimation` | `USER_FROZEN` in place of `USER_PARALYZED` (RW `0x90F356`) | always `USER_PARALYZED` (`0x908FA8`) | the same test |
| combat | `SlowDeathBehavior`'s `DoNotRandomizeMidpoint` | the middle of the death is at half its length (RW `0x86107E`) | always drawn between 35% and 65% (`0x85E04A .. 0x85E08B`) | the same test |
| combat | `WeaponChangeSpecialPowerModule` on a battalion | every man changes too (RW `0x8C8420`) | the battalion object alone (`0x8C40BA`) | the same test |
| combat | the model condition of a battalion's special weapon | also for its men (RW `0x895F4A .. 0x895FBF`, `0x8960B6`; not ported, `S-859`) | the battalion object alone (`0x89283E`, `0x892930`) | the same test |
| combat | a plain `WALL_SEGMENT` in the search for a target | passed over (RW `0x700C55`) | a target like any other (`0x6FF5F9`) | the same test |
| combat | a player's orders and the speeds of a group | an attack-move matches them (RW `0x77AAEE`), the next order frees them (RW `0x76FD04`, `0x77A342`) | neither (`0x778584`, `0x778596`, `0x779693`, `0x778608`, `0x777EDB`, `0x777F55`, `0x778A65`) | the same test |
| combat | a unit near its target and its group's speed (`AIAttackState::leavesGroupSpeedNearTarget`) | a human player's unit leaves it (RW `0x75110F .. 0x7511D7`) | stays at it (`0x74F758`) | `test_attack_approach_move_parity.cpp` |
| skirmish AI | the attack tactics it draws from (`SkirmishAIEditionRules.h`) | ten, with `FormationAttack`, `PincerAttack` and `FeintAttack` (RW `0x90BE31`) | five, each once (`0x905E5D .. 0x905F6E`); what its siege and base tactics ask is not ported (`S-7940`) | `test_bfme2_combat_weapons_parity.cpp` |
| modules | a capture ability before its unit is in range (`ModuleEditionRules.h`, as all the module rows without a name) | in use from the start, so a new order or a defection breaks it off (RW `0x851CE3 .. 0x851CFD`) | in use only within range, as any other ability (`0x84EF1B`) | `test_bfme2_modules_special_upgrade_body_edition.cpp` |
| modules | `AutoHealBehavior`'s `HealOnlyIfNotUnderAttack` on a battalion | stops for a hit on its men (RW `0x855571 .. 0x85559E`) | looks at the battalion object's own body, so hits on the men do not stop it (`0x852519 .. 0x852551`) | the same test |
| modules | `PlayerHealSpecialPower` used without a target | recharges once more after the heal, also when the power is paused (RW `0x8CC5D2 .. 0x8CC5DC`) | no second recharge (`0x8C81AE .. 0x8C81B4`) | the same test |
| modules | the object that `ToggleMountedSpecialAbilityUpdate`'s `MountedTemplate` makes | gets the old one's team (RW `0x8B1565 .. 0x8B156D`), target, script name and last order (the last three not ported, `S-861`) | stays in its player's default team (`0x8ADE7D .. 0x8ADEFA`) | the same test |
| modules | a special power's `UnitCost` | a battalion with too few men is refused, and the men are spent (RW `0x82D622`, `0x82DA19`, `0x82E001`, `0x855042`, `0x85521F`) | no such cost (`0x81CD14`, `0x81D0D1`, `0x81D654`, `0x8521E3`, `0x8522A4`) | the same test |
| modules | `SpecialAbilityUpdate`'s `TriggerModelCondition` | shown when the unpacking starts (RW `0x853913 .. 0x853927`) | no such step (`0x8508B7`) | the same test |
| modules | the SNOW or NIGHT look when a modifier list that set it ends on a snowy map or a map at night (`AttributeModifierPool::restoreMapConditions`) | stays (RW `0x8058F9 .. 0x805959`) | goes with the list (`0x803CA8`) | `test_timed_modifiers.cpp` (snow) |
| client shell | absent GameData `ShellMapOn` | an error (RotWK's data sets it) | GlobalData's constructor default 1 (`0x6369FD`) | `test_bfme2mode0.cpp` |
| audio | enter-action voice response ids (`AudioEditionRules.h`) | enter `0xB9`, contest `0xBA`, slaughter `0xCB`, deliver ring `0xCC` (RW `0x82CEFB`, picker RW `0x8DEDBB`) | enter `0xAF`, contest `0xB0`, slaughter `0xC1`, deliver ring `0xC2` (`0x81C5F6`, picker `0x8DAAFD`) | `test_bfme2_audio_campaign_edition.cpp`, `test_unit_voice.cpp` |
| audio | a sound-effect loop refused at its due-time play check | rolls another delay and stays queued (RW `0x461A83`) | drops the request (`0x46236D`) | `test_bfme2_audio_campaign_edition.cpp`, `test_audio3.cpp` |
| linear campaigns | campaign records and carry-over use the mounted data edition | expansion legend owns Angmar; persistent-upgrade scan is `0x480` bits (RW `0x5EBD4F`) | BFME2 legend owns Good/Evil; scan is `0x400` bits (`0x5EC616`) | `test_bfme2_audio_campaign_edition.cpp`, `test_camp1.cpp`, `test_bfme2camp1.cpp` |
| economy | command points in a multiplayer game (`EconomyEditionRules.h`, as all the economy rows) | the multiplayer pair of the player count only for game kind 3; the two player pair for the other kinds; the solo and AI numbers in a War of the Ring battle (RW `0x6A7C86`) | the pair of the live player count in every multiplayer game (`0x6A71BC`) | `test_bfme2_edition_economy_fields.cpp` |
| economy | `AutoDepositUpdate` income | truncated once, after the multiplayer multiplier (RW `0x89DC9C`) | truncated before the multiplier and again after it, so it can pay 1 less (`0x89A4E3`) | the same test |
| economy | a Create-a-Hero's build cost | its template's cost plus its powers (RW `0x73C28F`) | its template's cost (`0x73A69A`) | the same test |
| economy | a dead Create-a-Hero's revival cost | its build cost times `HeroRevivalDiscount` (RW `0x780F21`) | its `RespawnRules` cost, as any hero (`0x77EA7B`) | the same test |
| economy | a PRODUCTION modifier on a producer | is added to the progress each frame (RW `0x8A1EBC`) | divides the total time, truncated (`0x89CDBC`, `0x89E6D8`) | the same test |
| economy | which entry of a production queue runs | first one that has made a part of its units (RW `0x8A0732`) | no such pass: a dozer or a ready hero goes in front of it (`0x89CFEB`) | the same test |
| economy | the price of an OBJECT upgrade | kept on the producer (RW `0x8A1106`) | not kept (`0x89D867`) | the same test |
| economy | command points of an object that changes its owner | move in every owner change, for this object alone (RW `0x696F2D`) | stay with the old owner (`0x6966A0`), except when a player's assets (`0x6AEBE7`), a team (`0x79D9AE`) or a unit by script (`0x7BD8E6`) are handed over, each with all it contains (`0x690DBB`) | the same test |
| engine core | a unit that changes sides while it attacks (`CoreEditionRules.h`, as all the engine core rows) | loses its three attack model conditions and five attack statuses at once (RW `0x69948B .. 0x6994FD`) | keeps them until its own AI clears them (`0x698A97`) | `test_bfme2_engine_core_edition.cpp` |
| engine core | the kinds of objects a player's handicap reaches | ships too (RW `0x6940D2 .. 0x6940D9`) | no ships: the last kind is HERO (`0x6938A4 .. 0x6938AB`) | the same test |
| engine core | the favourite unit of the score screen | mines count; laid mines and monster hordes do not (RW `0x9CD60C`, `0x79E30C .. 0x79E31E`) | none of the three rules (`0x6618FA`, `0x79BE0F .. 0x79BE18`) | the same test |
| engine core | a Create-a-Hero's powers after an empty slot | unlocked and shown (RW `0x80AB3F`, `0x80A0D5`) | neither: both loops end at the first empty slot (`0x8082F5`, `0x807833`) | the same test |
| engine core | the order of a Create-a-Hero's levels, whose last one his bounty is measured against | level by level (RW `0x80ABEC`, `0x689045`) | the levels that unlock a power, then the others (`0x808302`, `0x688940`) | the same test |
| engine core | mounting, the Balrog's wings and Gimli's leap to a cell the map closes to players | refused (RW `0x82E1BB`) | allowed; a cliff is refused in both games (`0x81D7A0`, `0x81D7AB`) | the same test |
| engine core | a death by the instant damage type (`BECOME_UNDEAD`) whose killer is gone | the body is removed (RW `0x889307 .. 0x88932F`) | the body stays and dies as usual (`0x886066 .. 0x8860E2`) | the same test |
| engine core | the logic random numbers | open: the `game.dat` at hand is a patched one (S-001) with another generator (RW `0x6D315D`, S-080) | the six word carry chain (`0x633EC3`, `0x633F3A`), which every game here uses | the same test, against values run from BFME2's own code |
| menus | the main menu's Angmar campaign, epilogue and its lock (`AptEditionRules.h`, as all the menu and screen rows) | registered (RW `0x91CB02`, `0x91CB5C`, `0x91D253`) | only the good and the evil campaign (`0x91636A`, `0x9163C4`); the rows themselves follow the campaigns the data holds (`linear campaigns` above) | `test_bfme2_ui_net_terrain_parity.cpp` |
| menus | Create-a-Hero: the promo page, the hero's price, the "no power" choice | all three (RW `0x91AA84`, `0x9C0527`, `0x9C34D4`) | none of them (`0x9B12C5`, `0x9B414F`, `0x9B3676`) | the same test |
| menus | Profile Stats' faction colours | seven (RW `0x9EFFB7`, Angmar's at `0x9EFFDE`) | six (`0x9DCFCE`), then white | the same test |
| menus | a lobby's chat entry after Send | always emptied (RW `0x9BEE1B`) | emptied only when the line went out (`0x9B007F`) | the same test |
| menus | War of the Ring setup: the hint page and the victory type in the scenario text | both (RW `0x929D18`, `0x97606B`) | neither (`0x922B0E`, `0x97C99E`) | the same test |
| menus | the score screen's best value and the others | white and a dull blue (RW `0x9F082F`) | green and white (`0x9DD89D`, `0x9DD88A`) | the same test |
| in-game screens | Restart in the quit menu of a network game, for a defeated player | disabled (RW `0x921DEE`) | left enabled (`0x91B5B5`) | the same test |
| in-game screens | the spell store's page for Angmar in a campaign game | Angmar's own (RW `0x822E15`) | the evil players' page (`0x83C933`) | the same test |
| in-game screens | War of the Ring: reinforcement banners in a battle; the income line on the map | four; shown (RW `0x616AF0`, `0x984070`) | two; no such line (`0x616DBC`, `0x979E82`) | the same test |
| multiplayer | the host's start and a scenario's `MinPlayers` (`NetworkEditionRules.h`, as all the multiplayer rows) | refused with fewer players (RW `0x84326D`, `0x843575`) | not asked (`0x840BDF`) | the same test |
| multiplayer | the message that adds a selection to a control group (`MSG_ADD_TO_TEAM0 .. 9`) | ten messages and their keys (RW `0x83D252`, `0x77CDDB`) | no such message (`0x83003C`, `0x70FA44`) | the same test and `test_bfme2_add_to_team_parity.cpp` |
| multiplayer | the LAN list's map column for a War of the Ring game | the scenario's name (RW `0x8485AF`) | empty (`0x845981`) | the same test |
| multiplayer | the chat line Quit sends from the disconnect screen | the game's own text (RW `0x91962C`) | the name and fixed English words (`0x91330A`) | the same test |

The other functions the economy, hero cost and production code cites were
compared in both `game.dat` files too, and behave the same: the supply center,
the warehouses, the terrain resources, `RefundDie`, the cost modifiers, the
money crate, the bounty, and the upgrade and hero prices and times. The census
still counts some of them as divergent, because their mapped ranges also hold
small neighbouring functions or changed struct sizes.

The INI parser, the templates and the client's drawing code were compared the
same way. Every difference comes from the longer lists and tables of RotWK:
the rows above, and array sizes, field offsets and "invalid" numbers that grow
with a list (36 words of upgrade bits against 32, 28 damage types against 27,
33 command slots against 32). Those sizes change nothing a BFME2 game can see.
The parsers themselves, and all other field rows, behave the same.
Two readers outside this step still know RotWK's names in a BFME2 game: the
building nugget type `IncreaseTreasury` of the living world (its only field,
`TreasureAmount`, is refused, so it adds nothing), and the object status names
of Lua's status events, which never fire yet (`S-129`). BFME2's own data uses
none of them.

Every function the script engine cites was compared in both files as well. The
ones that only look different in the census (struct sizes, folded accessors,
line numbers) are listed at the top of `test_bfme2_script_engine_parity.cpp`.

What still plays by RotWK's rules in a BFME2 game is everything else,
including the other divergent functions below.

Under the switch the real client runs a BFME2 skirmish end to end on BFME2
1.06's archives alone: BFME2's menus, its skirmish lobby, the load screen and
the game with the HUD. No load error and no client error.

### Castles and structures

Every function the castle, construction, production exit, gate and wall code
cites was compared in both `game.dat` files. The real differences are the
`structures` rows above, and one in code that is not ported in either edition:
the wall between two standing hubs (`S-7910`). The castle, castle member,
foundation, self-building, rebuild hole, collapse, topple, gate door and wall
upgrade code behaves the same in both games. The census still counts some of it
as divergent or RotWK-only, because the mapped ranges also hold small
neighbouring functions, line numbers or changed struct sizes.

### Combat and weapons

Every function the combat, weapon, armour, damage and attack code cites was
compared in both `game.dat` files. The real differences are the `combat` rows
above, the two rows in code of their own (the pre-landing scare and the attack
tactics), and BFME2's siege and base tactics (`S-7940`). The damage amount, the
armour, the damage effects, the rate of fire, range and pre-attack of a weapon,
the choice of a weapon set, the firing tracker and the projectiles behave the
same in both games. The census still counts many of them as divergent or
RotWK-only. RotWK has one more damage type (28, BFME2 27), six more damage
effect types and a wider upgrade mask, so its structs and tables are larger;
and the mapped ranges also hold small neighbouring functions, line numbers or
vtable slots. The functions the census lists as BFME2-only in this code hold no
rule of their own: RotWK has the same code under another address, or they are
getters, constructors and the sizes of name lists.

The audit also read one difference that belongs to another system. It still
runs by RotWK's rules in a BFME2 game:

- BFME2's own group speed has no band for leaders (BFME2 `0x76DF92`, RW
  `0x77005F`; AI).

### Special powers, upgrades, bodies and other modules

The 172 module classes of the special power, special ability, upgrade, body,
die, create, damage, emotion, modifier and aura families were compared in both
`game.dat` files: every virtual function, constructor and field default, and
what they call, three calls deep. Both games register the same classes, but for
`SummonReplacementSpecialAbilityUpdate` (the INI row above). The real
differences are the `modules` rows above, plus two that live in
`CoreEditionRules.h` under `engine core` (`DamageFilteredCreateObjectDie`
without a killer and the landing cell check). The three functions that decide
whether a power may be used (`ActionManager::canDoSpecialPower`, `...AtObject`,
`...AtLocation`) were compared with them, type by type: they differ only in the
unit cost and the landing rows.

The census still counts many of these functions as divergent or RotWK-only.
RotWK has 36 words of upgrade bits (BFME2 32) and 33 command slots (BFME2 32),
so offsets, sizes and vtable slots differ; and the mapped ranges also hold
small neighbouring functions and line numbers. `RemoveUpgradeUpgrade` only
formats an error text in RotWK and drops it. The functions the census lists as
BFME2-only in this code hold no rule of their own: 654 of 665 have a twin of
the same shape in RotWK under another address, and the other 11 were read and
match a RotWK function (or are one of the rows above).

Not rows, because a BFME2 game cannot reach them: the 5 frame limit of
`BECOME_UNDEAD_ONCE` (RW `0x889141`) and the status `SUMMONING_REPLACEMENT` (RW
`0x854F10`); BFME2 knows neither name. Two more differences were read and
belong to the AI. They still run by RotWK's rules, or are not ported:

- `AISpecialPowerUpdate` picks its power in another way (RW `0x8B714F`, BFME2
  `0x8B303F`);
- RotWK notes the end of an ability in a record of the unit's team (RW
  `0x853413 .. 0x853452`, `0x7A1C0D`; BFME2 `0x8502CE` has no such step).

### Engine core

The census counts 132 real divergences, 87 RotWK-only and 69 BFME2-only
functions under `engine core / system`. All of them were listed and compared in
both `game.dat` files. Those that only AI, combat, horde, script, sound or
interface code uses belong to those parts of the census. The rest is objects,
players, teams, the score, sciences, upgrades, special powers, experience, the
partition and the shroud, stealth, ghosts, the random numbers, Create-a-Hero
and the message dispatcher. The real differences a BFME2 game can meet there
are the `engine core` rows above and two that are not ported: the size of the
computer's pool of team prototypes (`S-7960`) and the fifth rule of the War of
the Ring lobby (`S-7961`).

Compared, and the same in both games:

- **Special powers.** `canDoSpecialPowerAtLocation` (RW `0x82DFB7`, BFME2
  `0x81D60B`) has the same test for every power type both games name; only the
  impassable cell of the row above differs. The object and targetless forms
  differ by `UnitCost` alone, a field BFME2's own table does not have.
- **Create-a-Hero.** The level button (RW `0x80A190`, BFME2 `0x8078A8`) and the
  copy of a level (RW `0x68AB07`, BFME2 `0x68A473`) behave the same. Reading
  them showed one mistake in both editions here, now corrected: a weapon toggle
  unlocks the upgrade in its button's `NeededUpgrade` list (RW `0x80A1E2`, BFME2
  `0x8078FA`), not the one in `Upgrade`, which retail's toggles leave empty. A
  subclass without a faction is Neutral in both: 8 in RotWK's list, 6 in
  BFME2's.
- **Experience and rewards.** The bounty of a kill (RW `0x68DDF1`, BFME2
  `0x68D796`), the skill points and the victory conditions.
- **Teams.** The one difference in the team's update is its end, which the
  `script engine` rows above hold (the `SUPPORT` team and the order list).
- **BFME2-only functions.** 80 were read for this group (the census counts 69).
  77 have a RotWK function with the same body that the map had not paired. The
  other three read and write the army summary, which belongs to the War of the
  Ring rows.

Different in the code, but out of reach in a BFME2 game:

- **Names RotWK added.** The object status `SUMMONING_REPLACEMENT` (RW
  `0x693928`, `0x697061`; BFME2 `0x693105`, `0x6967DC`), the damage sub type
  `BECOME_UNDEAD_ONCE` (RW `0x889141`), the Angmar skill points (RW
  `0x5FFB02`) and Angmar's faction upgrade (RW `0x6AF8A6`). BFME2's lists do
  not have them, and the INI rows above refuse them.
- **A frozen unit.** Only RotWK's `FreezeAnimation` disables a unit this way.
- **Ten messages that add a selection to a team** (RW `0x77CDDB`) exist only in
  RotWK.
- **Default numbers that grow with a list**: the side of a player without a
  template (9 and 7), the command slots (33 and 32).

Not ported in either edition, so without an edition row yet: the recharge of a
science bought in a game kind the port does not have (RW `0x6AE27D`, BFME2
`0x6AD745`, `S-525`).

### Menus, multiplayer, map and math

Every function these four census groups count as different was compared in both
`game.dat` files. The real differences are the `menus`, `in-game screens` and
`multiplayer` rows above, and two in code that is not ported in either edition:
the faction and team a start region brings in RotWK's War of the Ring setup
(`S-7950`), and the places of the reinforcement banners beside a long spell
book (`S-7951`).

**Map, terrain and math have no rule of their own.** The RotWK-only and
BFME2-only functions there are constructors, getters and small thunks of moved
or longer structures (`PolygonTrigger`, RW `0x6E5275`, BFME2 `0x6E3EB8`), and
the math functions compute the same (`atan2`, RW `0x441BD2`, BFME2 `0x4422A0`).
So there is no header for them.

Some differences need data BFME2 cannot have: a 33rd command button, the
`UnitCost` line, historical scenarios and disabled factions. The INI reader
already refuses those rows in a BFME2 game (`IniEditionRules.h`), so the code
behind them has no second test. The same goes for RotWK's limit of 8 players on
a map: neither game has a map for more.

### The oracle check (deliverable d)

`AIFarmKillSquad::initializeTeamTemplate` writes the team template's priority:
500 in RotWK (RW `0x9BB49D`) and 30 in BFME2 (`0x9AD00B`). This is the first
edition variant: `engine/src/GameLogic/SkirmishAI/SkirmishAIEditionRules.h`,
read through `GameLogic::edition()`.

`tools/retail_oracle/test_edition_oracle.py` runs both retail instruction
sequences on a zeroed template and compares the stored value with the
engine's constant. It passes, an exact match on both images. The BFME2 image
is the clean 1.06 one (md5 checked); the RotWK image carries the S-001
caveat.

The same function's forbidden KindOf mask differs too: RotWK adds the bit the
port reads as `ARCHER`. That difference is counted but not ported, because
BFME2's KindOf numbering is unverified.

The oracle helper is MSVC-built on Windows (`build.bat`). It also builds with
llvm-mingw (`tools/retail_oracle/build_mingw.sh`) and runs under Wine, which
`oracle.py` uses off Windows with RotWK's / BFME2's own `msvcr71` / `msvcp71`
forced native. That is how this check ran (Wine 11.19). Under Wine the rest of
the oracle suite gave 29 passed and 10 skipped (the drivers that need MSVC).
The 5 failures came from the host environment: the venv has no `numpy`, and
`tasklist` is Windows-only. No Windows runner is needed for this kind of
check, and no game file goes to a hosted runner.

### Phase 1, sized from the census

1. **Plumbing** (small to medium):
   - **done (EDITION-1):** the profile identity's version 4 has the line
     `edition rotwk` / `edition bfme2`, the mounted data's edition (BFME1 data
     state none), and the digest counts it. The LAN JOIN and START, the replay header and the save
     head carry the identity's text, so they state the edition too. A mismatch
     is refused by the editions' names (`ProfileIdentity::difference`,
     `ReplayFile::loadRefusal`, `SaveGameCompatibility`), before the archives or
     the data are listed; the LAN lobby's join denial names the host's edition
     (`LANAPI` protocol 10). An older text has no line: its edition is "not
     stated", never RotWK, and it is compared in its own format. Tests:
     `test_edition_identity.cpp`. The online lobby compares digests only, so its
     refusal does not name the edition yet;
   - a player-visible choice in the launcher and skirmish setup;
   - **done (EDITION-1):** BFME2 Good/Evil campaigns load from BFME2 1.06's
     own subsystem legend and carry the edition through lookup; RotWK's Angmar
     campaigns remain in RotWK's expansion legend.
2. **BFME2 field tables** (**done**): every INI field table of BFME2 1.06's
   `game.dat` (570 tables) was paired with its RotWK 2.01 table (574) and
   compared row by row, 5,260 rows with the same token. RotWK dropped exactly
   one row: `PreLandingEmotionAffectsAllies`, registered in Phase 0. So no
   other BFME2 row is needed, for BFME2 1.06's own data or for its mods. The
   other direction is done too: a row, a list name or a module class RotWK
   added stops BFME2 data with the parser's own error, as in BFME2 1.06
   (`engine/src/Common/IniEditionRules.h`). BFME2's own data uses none of them.
3. **Real divergences: 573 functions**, ported per subsystem:
   - AI 148
   - objects / modules 124 (**part done**: the special power, upgrade, body, die,
     create, damage, emotion and aura modules, see the `modules` variants above;
     the other module families are open)
   - engine core 107 (**done** but the team pool and a lobby rule, `S-7960` and
     `S-7961`; see "Engine core" above)
   - combat 45 (**done** but BFME2's siege and base tactics, `S-7940`; see the
     `combat` variants above)
   - script engine 35 (**done**, see the variants above)
   - horde 27
   - INI 20 (**done**, see the variants above; the client's drawing too)
   - castles 15 (**done** but the wall between two hubs, `S-7910`; see the
     `structures` variants above)
   - economy 8 (**done**, see the variants above)
   - menus and screens 26, multiplayer 2, map 1, math, support and other 5
     (**done** but `S-7950` and `S-7951`, see the variants above)
   - ...

   They break down into 319 edited (branches), 90 constants, 67 calls and 86
   diverged. Each is a variant row citing both binaries, with oracle checks
   where a leaf can run.
4. **RotWK-only off in BFME2: 590 functions.** Each needs an explicit "not in
   BFME2" path (a named stop, not a silent RotWK run).
5. **BFME2-only GameLogic: 777 functions, never ported.** The biggest groups
   are objects / modules 271, AI 135, War of the Ring 111 and combat 85.
6. **Unresolved data cites: 1,187** (941 `.rdata` tables and constants, 245
   globals). They need a data-table diff between the binaries, which the
   census does not do yet.

A fixed small BFME2 pin set (this AI-vs-AI twin plus a load census) keeps the
gate budget flat.

## Census

`tools/re/edition_census.py` resolves every `RW 0x...` cite in
`engine/src/GameLogic` and `engine/src/Common` to its RotWK function through
the xmap (`docs/XMAP.md`, `tools/re/README.md`). It then compares each
function with its BFME2 1.06 counterpart instruction by instruction:

- **same behaviour**: tier A (identical after masking addresses), or a tier B
  same-shape pair whose differences are layout only. Layout means struct field
  offsets and vtable slots, stack frames, `this` + offset arithmetic and array
  strides, allocation sizes, `__LINE__` numbers, register choice, and the
  addresses of the same strings and globals.
- **real divergence**, any of these:
  - a same-shape pair with a changed immediate constant (a constructor
    default, a compared value, an enum count);
  - a changed float or other constant that the code loads from `.rdata`;
  - a call to a different function (both callees are paired by the map, and
    the pairs disagree);
  - tier B edited (instructions added or removed: branches);
  - tier C / D (diverged).
- **RotWK-only**: no BFME2 counterpart. This is the expansion's code, which is
  off in the BFME2 edition.
- **BFME2-only GameLogic**: BFME2 1.06 functions with no RotWK counterpart
  whose decomp source is under `GameLogic`. They were never ported, because
  every port starts from RotWK.

These are heuristics with known limits. A "constant" includes enum counts that
RotWK grew (`cmp reg, 0x21` against `0x20`), which may not change behaviour.
`this` + offset arithmetic counts as layout, so a counter that changed by a
multiple of 4 is missed. A call whose callee the map cannot pair is counted as
layout (`call-unpaired`), not as divergence. Cites that do not land inside a
mapped function are listed as unresolved, by section.

Regenerate this section on a machine with the xmap and both binaries:

```sh
python3 tools/re/edition_census.py --rotwk "$ROTWK_INSTALL/game.dat" --bfme2 "$BFME2_INSTALL/game.dat" \
    --json edition_census.json --doc docs/EDITIONS.md
```

<!-- edition_census:begin (generated by tools/re/edition_census.py; do not edit by hand) -->

Inputs: engine source 1301e87ad; xmap rw_map.csv (68433 RotWK functions); BFME2 inventory 66336 functions, decomp ledger 100822 rows; binaries RotWK md5 daed3668006cd90f01c34e5a7da1901f, BFME2 md5 34391b253b0ee12d6cec1178f46d3bf9

| Class | Functions | Meaning |
|---|---|---|
| same behaviour | 5235 | tier A identical 3557 + tier B same-shape with layout-only differences 1678 |
| real divergence | 703 | branches 377, call 79, constant 122, data-constant 1, diverged 114, opcode 15 |
| RotWK-only | 731 | no BFME2 counterpart: off in the BFME2 edition |
| BFME2-only GameLogic | 811 | BFME2 functions with no RotWK counterpart, never ported |

6669 RotWK functions are cited from 14563 distinct addresses in engine/src/GameLogic and engine/src/Common. A function counts once, in the first class that applies (divergent if any difference is real).

Unresolved cites (the address is not inside a mapped function):

- data (.rdata: constants, field / lookup tables, vtables): 1143
- globals (.data): 266
- no section: 3

Per subsystem (the xmap's subsystem of the RotWK function; "economy" = money, resources, supply, command points, taxes):

| Subsystem | Identical | Offset-only | Real divergence | RotWK-only | BFME2-only GameLogic |
|---|---|---|---|---|---|
| objects / modules | 578 | 464 | 132 | 135 | 268 |
| AI / pathfinding | 660 | 412 | 164 | 123 | 141 |
| engine core / system | 720 | 260 | 132 | 87 | 69 |
| combat / weapons | 255 | 81 | 47 | 57 | 90 |
| script engine | 257 | 133 | 39 | 10 | 30 |
| War of the Ring / LivingWorld | 135 | 92 | 55 | 39 | 120 |
| horde / locomotion | 156 | 99 | 30 | 27 | 22 |
| GameClient / draw | 188 | 19 | 15 | 9 | 14 |
| INI / templates | 148 | 20 | 21 | 7 | 0 |
| unclassified | 0 | 0 | 0 | 196 | 0 |
| castles / structures | 91 | 42 | 17 | 7 | 23 |
| audio | 92 | 8 | 7 | 14 | 12 |
| economy | 60 | 23 | 10 | 0 | 17 |
| APT / UI / shell | 44 | 12 | 26 | 7 | 0 |
| math / support libs | 66 | 12 | 2 | 2 | 0 |
| library | 45 | 1 | 1 | 1 | 0 |
| map / terrain logic | 37 | 0 | 1 | 3 | 5 |
| network / online | 9 | 0 | 2 | 6 | 0 |
| EH/compiler glue | 9 | 0 | 0 | 0 | 0 |
| other | 7 | 0 | 2 | 0 | 0 |
| Create-a-Hero | 0 | 0 | 0 | 1 | 0 |
| **total** | 3557 | 1678 | 703 | 731 | 811 |

<details><summary>The 811 BFME2-only GameLogic functions, by class</summary>

- `(free functions)` (249): `$L10047`, `$L10540`, `$L10541`, `$L10542`, `$L10543`, `$L11455`, `$L1188`, `$L12291`, `$L12299`, `$L12301`, `$L12303`, `$L12304`, `$L12305`, `$L12307`, `$L12308`, `$L1256`, `$L1276`, `$L1399`, `$L14321`, `$L1440`, `$L1630`, `$L17338`, `$L1808`, `$L1810`, `$L1816`, `$L1990`, `$L2065`, `$L21793`, `$L21821`, `$L21823`, `$L21825`, `$L21827`, `$L21828`, `$L21829`, `$L23734`, `$L25154`, `$L26885`, `$L2798`, `$L29113`, `$L29149` ...
- `AIWall` (7): `buildGate`, `calcGatePosition`, `informInstanceOnTriggerEntered`, `init`, `rva004EADBA`, `rva004EBB58`, `updateState`
- `LivingWorldAIBuilder` (7): `FillBuildingOrders`, `rva0059CEE4`, `rva0059CF34`, `rva0059D089`, `rva0059D1A9`, `rva0059D1C3`, `rva0059D1DD`
- `AIStructureCreepTactic` (6): `canRun`, `findBestInterestZone`, `moveDozerAway`, `rva005AC294`, `update`, `validateTemplateName`
- `AIUpdateInterface` (5): ``scalar deleting destructor'`, `friend_newModuleInstance`, `rva00262D40`, `rva00265667`, `setLastCommandSource`
- `Object` (5): `defect`, `findModule`, `makeDirty`, `onCapture`, `rva0028F518`
- `GhostObject` (4): `vslot00`, `vslot04`, `vslot08`, `vslot0C`
- `ProductionUpdate` (4): `GetEntryToProcess`, `ProductionUpdate`, `calcTotalProductionFrames`, `getModuleNameKey`
- `AIGroup` (3): `cohereMoveSpeed`, `containsAnyObjectsNotOwnedByPlayer`, `rva0036E071`
- `AITeamBuilder` (3): `checkIdleTeams`, `doesTeamMeetThreat`, `recruitUnDefined`
- `AutoHealBehavior` (3): `pulseHealObject`, `rva00045235E`, `xfer`
- `CastleBehavior` (3): `friend_newModuleInstance`, `rva003977F6`, `rva0039A7D6`
- `CaveContain` (3): `iterateContained`, `removeAllContained`, `xfer`
- `GameLogic` (3): `getFirstObject`, `isInMultiplayerGame`, `rva0023D17D`
- `LivingWorldRegion` (3): `rva003F0F48`, `rva003F1B7C`, `rva003F1BD3`
- `ScriptEngine` (3): `notifyOfAcquiredScience`, `rva00357A97`, `rva00357AF8`
- `WorkerAIUpdate` (3): `getModuleNameKey`, `isSupplyTruckBrainActiveAndBusy`, `xfer`
- `AIFarmKillSquad` (2): `findFarmTarget`, `findProductionTarget`
- `AIGateUpdate` (2): `friend_newModuleInstance`, `~AIGateUpdate`
- `AIStatCollector` (2): `UnRegister`, `rva004DFB7E`
- `AITacticsGenerator` (2): `rva00505D91`, `rva00506020`
- `AITargetChooser` (2): `isAchievableTarget`, `rva00505408`
- `AimWeaponBehavior` (2): `getModuleNameKey`, `update`
- `ArmorTemplate` (2): `ArmorTemplate`, `parseArmorCoefficients`
- `AssistedTargetingUpdate` (2): ``scalar deleting destructor'`, `~AssistedTargetingUpdate`
- `AudioLoopUpgrade` (2): `loadPostProcess`, `update`
- `AutoFindHealingUpdate` (2): `getModuleNameKey`, `update`
- `CastleUpgrade` (2): `upgradeImplementation`, `~CastleUpgrade`
- `CitadelSlaughterHordeContain` (2): `rva00480E9A`, `xfer`
- `CreateObjectDieIfEldestKindof` (2): `getModuleNameKey`, `~CreateObjectDieIfEldestKindof`
- `DozerAIUpdate` (2): `onDelete`, `privateRepair`
- `EvacuateGarrisonSpecialPowerModuleData` (2): `EvacuateGarrisonSpecialPowerModuleData`, `friend_newModuleData`
- `ExperienceLevelCreate` (2): `onBuildComplete`, `rva004B9201`
- `FoundationAIUpdate` (2): `friend_newModuleInstance`, `xfer`
- `GateOpenAndCloseBehavior` (2): `friend_newModuleInstance`, `xfer`
- `GeometryUpgrade` (2): `xfer`, `~GeometryUpgrade`
- `GettingBuiltBehavior` (2): `loadPostProcess`, `onObjectCreated`
- `GettingBuiltBehaviorModuleData` (2): ``scalar deleting destructor'`, `~GettingBuiltBehaviorModuleData`
- `HordeContain` (2): `checkSpecialUnitDeath`, `rva004690D0`
- `HordeSiegeEngineContain` (2): `onDelete`, `removeFromContainList`
- `InvisibilityUpdateModuleData` (2): `friend_newModuleData`, `~InvisibilityUpdateModuleData`
- `LargeGroupAudioUpdate` (2): `friend_newModuleInstance`, `rva004AB7C8`
- `LivingWorldAIArmyMover` (2): `DefendHomeTerritory`, `rva0059C631`
- `LivingWorldCampaignManager` (2): `GetCampaign`, `rva003B8E2B`
- `LivingWorldLogic` (2): `PrepareRetreats`, `armyMoveRequest`
- `Locomotor` (2): `rva001E7ECA`, `setFlag`
- `MaxHealthUpgradeModuleData` (2): `MaxHealthUpgradeModuleData`, `friend_newModuleData`
- `MissileUpdateModuleData` (2): `friend_newModuleData`, `~MissileUpdateModuleData`
- `Pathfinder` (2): `iterateCellsAlongLine`, `rva002EE96B`
- `QueueProductionExitUpdate` (2): `getModuleNameKey`, `~QueueProductionExitUpdate`
- `RampageBehavior` (2): `getModuleNameKey`, `update`
- `RebuildHoleExposeDieModuleData` (2): `RebuildHoleExposeDieModuleData`, `friend_newModuleData`
- `ReplenishUnitsBehavior` (2): `update`, `~ReplenishUnitsBehavior`
- `RousingSpeechUpdate` (2): `rva004ACF1D`, `update`
- `Rva00204136` (2): `freeNodes`, `rva00204984`
- `Rva002A8F24` (2): `Rva002A8F24`, `update`
- `Rva003ECA69Element` (2): `rva003ECB52`, `rva003ECB94`
- `Rva004FD1BC` (2): `Rva004FD1BC`, `~Rva004FD1BC`
- `SalvageCrateCollide` (2): ``scalar deleting destructor'`, `rva004BD2D0`
- `ScaleWallSpecialAbilityUpdateModuleData` (2): `ScaleWallSpecialAbilityUpdateModuleData`, `friend_newModuleData`
- `ScriptAction` (2): `getParameter`, `getUiStrings`
- `ScriptActions` (2): `Rva003BD884Set`, `doModifyBuildableStatus`
- `SpecialAbilityUpdate` (2): `rva0044EE80`, `update`
- `StatusBitsUpgrade` (2): `upgradeRemovalImplementation`, `~StatusBitsUpgrade`
- `SupplyCenterDockUpdate` (2): `update`, `xfer`
- `SymbioticStructuresBody` (2): `getModuleNameKey`, `rva004C123C`
- `TeleportToCasterSpecialPowerModuleData` (2): `TeleportToCasterSpecialPowerModuleData`, `friend_newModuleData`
- `ToggleHiddenSpecialAbilityUpdateModuleData` (2): `ToggleHiddenSpecialAbilityUpdateModuleData`, `friend_newModuleData`
- `ToggleMountedSpecialAbilityUpdate` (2): `createMountedTemplate`, `getModuleNameKey`
- `TransportAIUpdate` (2): `friend_newModuleInstance`, `xfer`
- `TunnelContain` (2): `scatterToNearbyPosition`, `xfer`
- `UnpauseSpecialPowerUpgradeModuleData` (2): `UnpauseSpecialPowerUpgradeModuleData`, `friend_newModuleData`
- `VictoryConditions` (2): `testDefeat`, `update`
- `WeaponFireSpecialAbilityUpdateModuleData` (2): `WeaponFireSpecialAbilityUpdateModuleData`, `~WeaponFireSpecialAbilityUpdateModuleData`
- `WeaponSetSpecialAbilityUpdateModuleData` (2): `WeaponSetSpecialAbilityUpdateModuleData`, `friend_newModuleData`
- `WeaponStore` (2): `allocateNewWeapon`, `rva002CE964`
- `$$CBW4LocomotorSetType::pair<>` (1): `~pair<>`
- `AI` (1): `parseScience`
- `AIAttackAreaState` (1): `xfer`
- `AIAttackPositionFireWeaponState` (1): `update`
- `AIBuilder` (1): `moneySaverUpdate`
- `AIChargeTargetState` (1): `rva0034BFFF`
- `AIDockState` (1): `onExit`
- `AIGiantBirdAttack` (1): `xfer`
- `AIGiantBirdSwoopState` (1): `xfer`
- `AIGuardRetaliateMachine` (1): `xfer`
- `AIMoveToPositionAndEnterState` (1): `onExit`
- `AIPickUpCrateState` (1): `update`
- `AISpecialPowerCaptureBuilding` (1): `shouldActivate`
- `AISpecialPowerSelfBuff` (1): `shouldActivate`
- `AISpecialPowerUpdate` (1): `~AISpecialPowerUpdate`
- `AISpellBookHeal` (1): `shouldActivate`
- `AIStateMachine` (1): `setGoalWaypoint`
- `AITactic` (1): `end`
- `AITargetHeuristicTechBuilding` (1): `findBestTarget`
- `AIUnitBuilder` (1): `rva00598016`
- `AIUpgrade` (1): `rva005975C0`
- `AIUpgradeHeuristicFortress` (1): `getUpgradeHeuristicResult`
- `AIUpgradeScienceBuilder` (1): `buildExpansionUpgrades`
- `AODCrushCollideModuleData` (1): `AODCrushCollideModuleData`
- `AllowBannerSpawnUpgrade` (1): `~AllowBannerSpawnUpgrade`
- `AmoebaAttackEntry` (1): `rva005872CF`
- `AnimalAIUpdate` (1): `getModuleNameKey`
- `ArmorStore` (1): `ArmorStore`
- `ArmorUpgrade` (1): `~ArmorUpgrade`
- `ArmySummary` (1): `Load`
- `ArmySummarySystem` (1): `GetArmyIDOfFirstWalkOnArmy`
- `ArrowStormUpdate` (1): `startPreparation`
- `AttachUpdate` (1): `getModuleNameKey`
- `AttackNugget` (1): `~AttackNugget`
- `AttackObjectGroupOrder` (1): `xfer`
- `AttackOrdersMember` (1): `rva0031996D`
- `AttributeModifierPoolUpdate` (1): `friend_newModuleInstance`
- `AttributeModifierUpgrade` (1): `~AttributeModifierUpgrade`
- `AudioLoopUpgradeModuleData` (1): `~AudioLoopUpgradeModuleData`
- `AutoDepositUpdateModuleData` (1): `~AutoDepositUpdateModuleData`
- `BaseUpgradeModuleData` (1): `BaseUpgradeModuleData`
- `BehaviorModule` (1): `xfer`
- `BezierProjectileBehavior` (1): `friend_newModuleData`
- `BfmeNodeZ` (1): `~BfmeNodeZ`
- `BfmeSelectionState` (1): `isSelectionLocked`
- `BfmeThingDTK` (1): `bfmeGoDTK`
- `BloodthirstyUpdate` (1): `getModuleNameKey`
- `BloodthirstyUpdateModuleData` (1): `friend_newModuleData`
- `BodyModule` (1): `xfer`
- `BoneFXDamage` (1): `rva004B9757`
- `BoneFXUpdate` (1): `killRunningParticleSystems`
- `BoredUpdateModuleData` (1): `BoredUpdateModuleData`
- `BridgeScaffoldBehavior` (1): `rva0004583BD`
- `BridgeTowerBehavior` (1): `~BridgeTowerBehavior`
- `BroadcastStealthUpdate` (1): `xfer`
- `BuffManager` (1): ``scalar deleting destructor'`
- `BuildListInfo` (1): `getDesiredGatherers`
- `CallHelpOnDamageModuleData` (1): `CallHelpOnDamageModuleData`
- `CastleMemberBehavior` (1): ``scalar deleting destructor'`
- `CastleMemberBehaviorModuleData` (1): `~CastleMemberBehaviorModuleData`
- `CastleUpgradeModuleData` (1): `CastleUpgradeModuleData`
- `CaveSystem` (1): `DoXfer`
- `ChangeStanceGroupOrder` (1): `ChangeStanceGroupOrder`
- `CivilianSpawnCollideModuleData` (1): `CivilianSpawnCollideModuleData`
- `CivilianSpawnUpdate` (1): `getModuleNameKey`
- `ClickReactionBehavior` (1): `getModuleNameKey`
- `CloudBreakSpecialPower` (1): `doSpecialPowerAtLocation`
- `CommandSetUpgrade` (1): `~CommandSetUpgrade`
- `CommandSetUpgradeModuleData` (1): `friend_newModuleData`
- `Condition` (1): `Condition`
- `CrateCollideModuleData` (1): `buildFieldParse`
- `CreateAHeroManager` (1): `FindBlingByUpgradeName`
- `CreateCrateDie` (1): `getModuleNameKey`
- `CreateModule` (1): `xfer`
- `CritterEmitterUpdate` (1): `~CritterEmitterUpdate`
- `CritterEmitterUpdateModuleData` (1): `friend_newModuleData`
- `CurseSpecialPower` (1): `triggerAbilityEffect`
- `CurseSpecialPowerModuleData` (1): `CurseSpecialPowerModuleData`
- `CursorParticleSystemFXNugget` (1): `~CursorParticleSystemFXNugget`
- `D::StringBase<>` (1): `debugIgnoreLeaks`
- `DOTManager` (1): `DoXfer`
- `DamageFilteredCreateObjectDie` (1): `~DamageFilteredCreateObjectDie`
- `DamageFilteredCreateObjectDieModuleData` (1): `DamageFilteredCreateObjectDieModuleData`
- `DarknessSpecialPowerModuleData` (1): `DarknessSpecialPowerModuleData`
- `DefectorSpecialPowerModuleData` (1): `DefectorSpecialPowerModuleData`
- `DeflectSpecialPower` (1): `~DeflectSpecialPower`
- `DelayedExperienceLevelGrantSystem` (1): ``scalar deleting destructor'`
- `DelayedUpgrade` (1): `~DelayedUpgrade`
- `DelayedWeaponSetUpgradeUpdate` (1): `~DelayedWeaponSetUpgradeUpdate`
- `DemoTrapUpdateModuleData` (1): `DemoTrapUpdateModuleData`
- `DestroyDie` (1): `~DestroyDie`
- `DetachableRiderBodyModuleData` (1): `DetachableRiderBodyModuleData`
- `DevastateSpecialPowerModuleData` (1): `~DevastateSpecialPowerModuleData`
- `DllHandle` (1): `DllHandle`
- `DoCommandUpgrade` (1): `~DoCommandUpgrade`
- `DockUpdateModuleData` (1): `DockUpdateModuleData`
- `DrawableModule` (1): `DrawableModule`
- `DualWeaponBehavior` (1): `~DualWeaponBehavior`
- `Emotion` (1): `rva004DCEC4`
- `EvacuateGarrisonSpecialPower` (1): `finishAbility`
- `ExperienceScalarUpgradeModuleData` (1): `ExperienceScalarUpgradeModuleData`
- `FXListDie` (1): `~FXListDie`
- `FakePathfindPortalBehaviour` (1): `rva0046190A`
- `FakePathfindPortalBehaviourModuleData` (1): `friend_newModuleData`
- `FireWeaponUpdateModuleData` (1): ``scalar deleting destructor'`
- `FireWeaponWhenDamagedBehavior` (1): `friend_newModuleInstance`
- `FireWeaponWhenDamagedBehaviorModuleData` (1): `FireWeaponWhenDamagedBehaviorModuleData`
- `FormationSquad` (1): `rva00549345`
- `FreezingRainSpecialPowerModuleData` (1): `FreezingRainSpecialPowerModuleData`
- `GarrisonObjectGroupOrder` (1): `xfer`
- `GarrisonUpgrade` (1): `~GarrisonUpgrade`
- `GenericObjectCreationNugget::AnimSet` (1): `~AnimSet`
- `GenericObjectCreationNugget::PAUAnimSet` (1): `__uninitialized_fill_n<>`
- `GeometryShape` (1): `operator=`
- `GiantBirdFollowPathState` (1): `update`
- `GiantBirdFollowWaypointPathState` (1): `update`
- `GiantBirdGuardOuterState` (1): `xfer`
- `GiveOrRestoreUpgradeSpecialPowerModuleData` (1): `~GiveOrRestoreUpgradeSpecialPowerModuleData`
- `GloriousChargeUpdate` (1): `rva004AD613`
- `GloriousChargeUpdateModuleData` (1): `friend_newModuleData`
- `GrabPassengerSpecialPowerModuleData` (1): `GrabPassengerSpecialPowerModuleData`
- `GrantUpgradeCreate` (1): `onBuildComplete`
- `GrantUpgradeCreateModuleData` (1): `~GrantUpgradeCreateModuleData`
- `GroupOrder` (1): `GroupOrder`
- `HealCrateCollide` (1): `executeCrateBehavior`
- `HeightDieUpdate` (1): `getModuleNameKey`
- `HeroDie` (1): ``scalar deleting destructor'`
- `HeroModeSpecialAbilityUpdateModuleData` (1): `~HeroModeSpecialAbilityUpdateModuleData`
- `HighlanderBody` (1): `attemptDamage`
- `HijackerUpdate` (1): `rva0004A4010`
- `HitReactionBehavior` (1): `getModuleNameKey`
- `HordeAIUpdate` (1): `aiDoCommand`
- `HordeContainModuleData` (1): `friend_newModuleData`
- `HordeGarrisonContainModuleData` (1): `~HordeGarrisonContainModuleData`
- `HordeSiegeEngineContainModuleData` (1): `friend_newModuleData`
- `ImmortalBody` (1): `internalChangeHealth`
- `InheritUpgradeCreateModuleData` (1): `friend_newModuleData`
- `InstantDeathBehavior` (1): `rva00045CF10`
- `LargeGroupAudio` (1): ``scalar deleting destructor'`
- `LargeGroupBonusUpdate` (1): `xfer`
- `LaserUpdate` (1): `rva000363102`
- `LevelGrantSpecialPower` (1): `triggerAbilityEffect`
- `LevelGrantSpecialPowerModuleData` (1): `LevelGrantSpecialPowerModuleData`
- `LevelUpUpgrade` (1): `~LevelUpUpgrade`
- `LifetimeUpdate` (1): `getModuleNameKey`
- `LinearCampaignManager` (1): `rva001EC981`
- `LivingWorldBattle` (1): `DoXfer`
- `LivingWorldBuildingNuggetSpawnArmy` (1): `canQueueUnit`
- `LivingWorldBuildingTemplate` (1): `findNugget`
- `LivingWorldCampaign` (1): `~LivingWorldCampaign`
- `LivingWorldPlayer` (1): `FindArmyWithHero`
- `LivingWorldScenario::OwnershipSet` (1): `spawnArmiesInRegionsForPlayer`
- `LockWeaponCreateModuleData` (1): `friend_newModuleData`
- `LocomotorSetUpgrade` (1): `~LocomotorSetUpgrade`
- `Made002CC711` (1): ``scalar deleting destructor'`
- `Made002CC8A4` (1): `rva0050A4A2`
- `Made002CCA37` (1): `Made002CCA37`
- `Matrix3D` (1): `Pre_Rotate_Z`
- `MineshaftPortalBehaviourModuleData` (1): `friend_newModuleData`
- `MissileLauncherBuildingUpdate` (1): ``scalar deleting destructor'`
- `ModelConditionAudioLoopClientBehaviorModuleData` (1): `friend_newModuleData`
- `ModelConditionSpecialAbilityUpdateModuleData` (1): `friend_newModuleData`
- `MoneyCrateCollideModuleData` (1): `MoneyCrateCollideModuleData`
- `MonitorConditionUpdateModuleData` (1): `MonitorConditionUpdateModuleData`
- `MoveToGroupOrder` (1): `rva00547368`
- `NotifyTargetsOfImminentProbableCrushingUpdate` (1): `xfer`
- `OCLSpecialPowerModuleData` (1): `friend_newModuleData`
- `OCLUpdate` (1): `getRemainingFrames`
- `OathbreakerBody` (1): ``scalar deleting destructor'`
- `ObjectCreationUpgrade` (1): ``scalar deleting destructor'`
- `ObjectTypes` (1): `isInSet`
- `OilSpillUpdate` (1): `xfer`
- `OneRingPenaltyUpdate` (1): `getModuleNameKey`
- `OneRingPenaltyUpdateModuleData` (1): `~OneRingPenaltyUpdateModuleData`
- `OpenContain` (1): `getModuleNameKey`
- `Overridable` (1): `markAsOverride`
- `PAPAVTeamPrototype::_STLP_alloc_proxy<>` (1): `_STLP_alloc_proxy<>`
- `PAUDynamicPortalLink` (1): `_Destroy<>`
- `PAURva0032CD3BRecord` (1): `__copy<>`
- `PAURva00332EF3Element` (1): `__copy<>`
- `PAURva00395D77` (1): `_Destroy<>`
- `PAURva0047BAF7Element::list<>` (1): `remove`
- `PAVObjectTypes::vector<>` (1): `erase`
- `PAVRva004E18A2` (1): `__uninitialized_copy<>`
- `PartTheHeavensUpdate` (1): `~PartTheHeavensUpdate`
- `PartitionFilterFlammable` (1): `allow`
- `PartitionManager` (1): `rva00625300`
- `Path` (1): `SetLastNodePortal`
- `PathfinderPosGoalManager` (1): `rva004DE2ED`
- `PickupStuffUpdateModuleData` (1): `PickupStuffUpdateModuleData`
- `PillageModule` (1): `rva00484FE2`
- `PoisonedBehavior` (1): `calcSleepTime`
- `PoisonedBehaviorModuleData` (1): `friend_newModuleData`
- `PolygonTrigger` (1): `rva0007E03A`
- `ProductionQueueHordeContain` (1): `xfer`
- `ProductionQueueHordeContainModuleData` (1): `iniParseTemplateContainer`
- `ProjectileStreamUpdate` (1): `update`
- `PropagandaTowerBehavior` (1): `getModuleNameKey`
- `RadarMarkerClientUpdateModuleData` (1): `friend_newModuleData`
- `RadarUpdate` (1): `extendRadar`
- `RadarUpgradeModuleData` (1): `RadarUpgradeModuleData`
- `RadiusDecalUpdate` (1): `xfer`
- `RebuildHoleBehavior` (1): `getRebuildHoleBehaviorInterfaceFromObject`
- `RefundDie` (1): `~RefundDie`
- `RefundDieModuleData` (1): `RefundDieModuleData`
- `RegionAwardDispute` (1): `rva004FBF8E`
- `RemoveUpgradeUpgrade` (1): `upgradeRemovalImplementation`
- `RemoveUpgradeUpgradeModuleData` (1): `friend_newModuleData`
- `RepairDockUpdate` (1): `action`
- `RepairSpecialPower` (1): ``scalar deleting destructor'`
- `ReplaceSelfUpgrade` (1): `xfer`
- `ReplenishUnitsBehaviorModuleData` (1): `ReplenishUnitsBehaviorModuleData`
- `RespawnBodyModuleData` (1): `~RespawnBodyModuleData`
- `RespawnUpdate` (1): `getModuleNameKey`
- `RiderChangeContain` (1): `friend_newModuleInstance`
- `RunOffMapBehaviorModuleData` (1): `~RunOffMapBehaviorModuleData`
- `Rva000635AB` (1): `rva000635AB`
- `Rva000D3FA0Map` (1): ``scalar deleting destructor'`
- `Rva00199FCC` (1): `rva00199FCC`
- `Rva001DFEAABase` (1): ``scalar deleting destructor'`
- `Rva001EAF7B` (1): `rva001EAF7B`
- `Rva001EB0B1Holder` (1): `rva001EB0B1`
- `Rva001EB0FB` (1): `rva001EB0FB`
- `Rva001F9B52` (1): `Rva001F9B52`
- `Rva001FB8A9` (1): `Rva001FB8A9`
- `Rva001FBBE4` (1): `Rva001FBBE4`
- `Rva0020E100Owner` (1): `forwardAndFinish`
- `Rva0020E205` (1): `~Rva0020E205`
- `Rva00210C66CmpBoolField` (1): `get`
- `Rva0023D377` (1): ``scalar deleting destructor'`
- `Rva0023E7D9` (1): `rva0023E7D9`
- `Rva00240000` (1): `Rva00240000`
- `Rva0024076D` (1): ``scalar deleting destructor'`
- `Rva00242D1DLoadView` (1): `loadPostProcess`
- `Rva00243B48` (1): `~Rva00243B48`
- `Rva00246FD7` (1): `Rva00246FD7`
- `Rva00248CDD` (1): `rva00248CDD`
- `Rva002542F3Member` (1): `Rva002542F3Member`
- `Rva00261409Filter` (1): `getPlayerMask`
- `Rva0026AF86` (1): `~Rva0026AF86`
- `Rva0027C230` (1): `Rva0027C230`
- `Rva0027D30D` (1): `rva0027D30D`
- `Rva0027D347` (1): `rva0027D347`
- `Rva002913EB` (1): `rva002913EB`
- `Rva002A8D49` (1): `Rva002A8D49`
- `Rva002C5FD9` (1): `rva002C5FD9`
- `Rva002C6EA4` (1): `rva002C6EA4`
- `Rva002E1948Lookup` (1): `find`
- `Rva002E2AAE` (1): `loadPostProcess`
- `Rva002E3766Holder` (1): `notifyObjectExited`
- `Rva003058F9` (1): `Rva003058F9`
- `Rva00308139` (1): `rva00308139`
- `Rva00329D0E` (1): ``scalar deleting destructor'`
- `Rva00332E60` (1): `rva00332E60`
- `Rva00368344` (1): `rva0036BB2F`
- `Rva00376A62` (1): `rva0059E872`
- `Rva0037F77C` (1): `rva0037F77C`
- `Rva0039627D` (1): `Rva0039627D`
- `Rva003B7C1E` (1): `rva003B7C1E`
- `Rva003ECD60Object` (1): `xfer`
- `Rva003EE083` (1): `rva003EE083`
- `Rva003EFC1CHost` (1): `rva003EFC1C`
- `Rva003F1093` (1): `rva003F1CFE`
- `Rva003F1C56Plot` (1): `rva004FC33E`
- `Rva003F7177Callback` (1): `Rva003F7177Callback`
- `Rva003FD4DA` (1): ``scalar deleting destructor'`
- `Rva00406F9C` (1): `rva004CE4D4`
- `Rva0041E6BE` (1): `Rva0041E6BE`
- `Rva00439E0C` (1): `rva00438D58`
- `Rva0044EECA` (1): `rva0044EECA`
- `Rva004543C6ByteField` (1): `get`
- `Rva00458BE1` (1): `rva00458BE1`
- `Rva0045EF55List` (1): `forEach`
- `Rva0046262D` (1): `Rva0046262D`
- `Rva00466E23` (1): `~Rva00466E23`
- `Rva004697E1Contain` (1): `rva004783D7`
- `Rva00472620` (1): `rva00472620`
- `Rva004783F4` (1): `rva004783F4`
- `Rva0047BDED` (1): `rva0047BE23`
- `Rva0048130E` (1): `~Rva0048130E`
- `Rva00485ADCFilter` (1): `Rva00485ADCFilter`
- `Rva00492179` (1): `startUnpacking`
- `Rva00496A63` (1): `~Rva00496A63`
- `Rva004987FEFloatField` (1): `get`
- `Rva004B2A9D` (1): `rva004B2A9D`
- `Rva004B2F7B` (1): `rva004B2F7B`
- `Rva004B4130` (1): `rva004B4130`
- `Rva004B4CDF` (1): `loadPostProcess`
- `Rva004B5982` (1): `~Rva004B5982`
- `Rva004B5D0B` (1): `~Rva004B5D0B`
- `Rva004B82A5` (1): `~Rva004B82A5`
- `Rva004B8DB1` (1): ``scalar deleting destructor'`
- `Rva004B9301` (1): `rva004B9301`
- `Rva004C447D` (1): `xfer`
- `Rva004CBE31` (1): `rva004CBE31`
- `Rva004CBEB0` (1): `Rva004CBEB0`
- `Rva004DC1BF` (1): `rva004DC096`
- `Rva004E194E` (1): `Rva004E194E`
- `Rva004EA3B8` (1): `~Rva004EA3B8`
- `Rva004EB5E9` (1): `~Rva004EB5E9`
- `Rva004FAC6B` (1): `Rva004FAC6B`
- `Rva00501E3FElement` (1): `operator=`
- `Rva005447ED` (1): `onEnter`
- `Rva0054482D` (1): `update`
- `Rva00583794` (1): `rva00583794`
- `Rva005990DF` (1): `Rva005990DF`
- `Rva0059BB50` (1): `rva0059BB50`
- `Rva0059D90C` (1): `rva0059D90C`
- `Rva0059DA34` (1): `rva0059DB48`
- `Rva0059DD3F` (1): `rva0059D8A5`
- `Rva005C98C0` (1): `rva005C98C0`
- `Rva005D8223` (1): `shouldActivate`
- `Rva005D84F6` (1): `rva005D8619`
- `Rva0061EEE0` (1): ``scalar deleting destructor'`
- `Rva008291D` (1): ``scalar deleting destructor'`
- `Rva2225E0Filter` (1): `accepts`
- `ScriptList` (1): `WriteScriptsDataChunk`
- `ShareExperienceBehaviorModuleData` (1): `ShareExperienceBehaviorModuleData`
- `SiegeAIUpdate` (1): `friend_newModuleInstance`
- `SiegeAIUpdateModuleData` (1): `SiegeAIUpdateModuleData`
- `SlaughterHordeContain` (1): `rva004804DD`
- `SlaveWatcherBehavior` (1): `~SlaveWatcherBehavior`
- `SpawnBehavior` (1): `getModuleNameKey`
- `SpawnUnitBehavior` (1): `xfer`
- `SpecialDisguiseUpdateModuleData` (1): `SpecialDisguiseUpdateModuleData`
- `SpecialPowerCompletionDie` (1): `getModuleNameKey`
- `SpecialPowerCompletionDieModuleData` (1): `SpecialPowerCompletionDieModuleData`
- `SpecialPowerCreate` (1): `onBuildComplete`
- `SplitHordeSpecialPower` (1): `doSpecialPower`
- `StateMachine` (1): `setGoalPosition`
- `StatusBitsUpgradeModuleData` (1): `StatusBitsUpgradeModuleData`
- `StealthDetectorUpdate` (1): ``scalar deleting destructor'`
- `StealthUpdate` (1): `rva00373D5E`
- `StealthUpgrade` (1): `~StealthUpgrade`
- `StoreObjectsSpecialPowerModuleData` (1): `friend_newModuleData`
- `StructureBodyModuleData` (1): `~StructureBodyModuleData`
- `SubObjectsUpgradeModuleData` (1): ``scalar deleting destructor'`
- `SupplyWarehouseCripplingBehavior` (1): `getModuleNameKey`
- `SupplyWarehouseDockUpdate` (1): `getModuleNameKey`
- `SymbioticStructuresBodyModuleData` (1): `friend_newModuleData`
- `SynchronizeGroupOrder` (1): `~SynchronizeGroupOrder`
- `TaintSpecialPower` (1): `doSpecialPowerAtLocation`
- `TeleportSpecialAbilityUpdateModuleData` (1): `friend_newModuleData`
- `TerrainResourceBehavior` (1): `getModuleNameKey`
- `TerrainResourceBehaviorModuleData` (1): `friend_newModuleData`
- `ToggleDeploySpecialAbilityUpdateModuleData` (1): `friend_newModuleData`
- `ToggleMountedSpecialAbilityUpdateModuleData` (1): `friend_newModuleData`
- `TooltipUpgrade` (1): `~TooltipUpgrade`
- `ToppleUpdateModuleData` (1): `ToppleUpdateModuleData`
- `TransportContain` (1): `xfer`
- `UBfmeE12` (1): `?8U?$_Deque_iterator<>`
- `UBfmePod128::$$CBHV?$vector::HU?$pair::_Rb_tree<>` (1): `_Rb_tree<>`
- `UBridgeBehaviorListValue12::list<>` (1): `~list<>`
- `UCoord3D::list<>` (1): `list<>`
- `URva00423BD8Element::deque<>` (1): `push_back`
- `UntamedAllegianceSpecialPower` (1): `ApplyPowerToObject`
- `UntamedAllegianceSpecialPowerModuleData` (1): `UntamedAllegianceSpecialPowerModuleData`
- `UpgradeDie` (1): `~UpgradeDie`
- `UpgradeModule` (1): ``scalar deleting destructor'`
- `UpgradeSoundSelectorClientBehaviorModuleData` (1): `friend_newModuleData`
- `VAsciiString` (1): `?0U?$pair<>`
- `VAsciiString::U?$pair::_Rb_tree<>` (1): `insert_unique`
- `VAsciiString::pair<>` (1): `pair<>`
- `VLocomotorTemplate::OVERRIDE<>` (1): `operator->`
- `VRva00285BEC` (1): `_Construct<>`
- `W3DRenderObjectSnapshot` (1): `~W3DRenderObjectSnapshot`
- `W4NameKeyType::hash_map<>` (1): `erase`
- `W4ObjectID::U?$_List_iterator` (1): `__find<>`
- `W4ParticleSystemID::vector<>` (1): `erase`
- `WallUpgradeUpdate` (1): `friend_newModuleInstance`
- `WeaponBonusUpgrade` (1): `~WeaponBonusUpgrade`
- `WeaponChangeSpecialPowerModuleData` (1): `~WeaponChangeSpecialPowerModuleData`
- `WeaponFireSpecialAbilityUpdate` (1): `update`
- `WeaponSetUpgrade` (1): `~WeaponSetUpgrade`
- `WorkerAIUpdateModuleData` (1): `friend_newModuleData`
- `WoundArrowUpdateModuleData` (1): `WoundArrowUpdateModuleData`
- `_STL::$$CBGE::U?$pair` (1): `_Construct<>`
- `_STL::H::HU?$_Nonconst_traits::U?$_List_iterator` (1): `find<>`
- `_STL::U_Bit_reference::_Bit_iter<>` (1): `operator--`

</details>

<!-- edition_census:end -->
