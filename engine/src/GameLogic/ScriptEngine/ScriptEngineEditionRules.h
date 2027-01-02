// OpenBFME. GPL-3.0.
//
// The script engine's edition variant (docs/EDITIONS.md): the one place where the rules of the map scripts, their actions, conditions and teams differ
// between BFME2 1.06 and RotWK 2.01. GameLogic::edition() picks the row (the mounted data decides it; BFME1 data runs RotWK's rows, S-5017). Every row
// was read in both game.dat files; the addresses are virtual addresses (ImageBase 0x00400000) of the differing instructions.
//
// The rest of the script engine is the same in both games. The functions that only look different in the edition census (folded accessors, struct
// offsets, __LINE__ values, register choice) are listed in engine/tests/test_bfme2_script_engine_parity.cpp; they have no row here.
#pragma once

#include "Common/GameEdition.h"

namespace ScriptEngineEditionRules
{
// The action registry. RotWK added one action, 599 NAMED_STOP_FLUSH (handler RW 0x7C9CA2, with its case the last of RW 0x7CAFCA's 0x257). BFME2 ends at 598:
//   the dispatch            RW 0x7CAFCA `cmp 0x257`   BFME2 0x7CA4E3 `cmp 0x256`
//   the parser's name scan  RW 0x7B69FC `cmp 0x258`   BFME2 0x7B5FA8 `cmp 0x257` (an unknown name becomes NO_OP at 0x7B5FB4)
//   getActionTemplate       RW 0x603278               BFME2 0x60392E
//   Lua ExecuteAction       RW 0x735D50               BFME2 0x7343BB
// The other 599 actions have the same ordinals, names, parameter types and game-mode masks in both games.
constexpr int actionCount(GameEdition e)
{
	return e == GameEdition::BFME2_106 ? 599 : 600;
}
constexpr bool hasAction(GameEdition e, int ordinal)
{
	return ordinal >= 0 && ordinal < actionCount(e);
}

// The condition registry. RotWK added one condition, 202 PLAYER_HAS_UNIT_TYPE_IN_TRIGGER_AREA_UNDER_ATTACK (RW 0x7EA042, its case at RW 0x7EC53A). BFME2 ends at
// 201, so its parser makes the record a CONDITION_FALSE (0), which the editor's NOT flag never inverts:
//   the dispatch            RW 0x7EB7DB `cmp 0xC5`    BFME2 0x7EA9BD `cmp 0xC4` (the ordinal - 5)
//   the parser's name scan  RW 0x7B77E2 `cmp 0xCB`    BFME2 0x7B6E07 `cmp 0xCA`
//   getConditionTemplate    RW 0x603293               BFME2 0x603949
//   Lua EvaluateCondition   RW 0x735BF4               BFME2 0x73425F
constexpr int conditionCount(GameEdition e)
{
	return e == GameEdition::BFME2_106 ? 202 : 203;
}
constexpr bool hasCondition(GameEdition e, int ordinal)
{
	return ordinal >= 0 && ordinal < conditionCount(e);
}

// How many slots of a command set the scripts walk: 33 in RotWK, 32 in BFME2. Every walk has its own bound (`cmp 0x21` / `cmp 0x20`):
//   COMMANDBAR_ADD_BUTTON_OBJECTTYPE_SLOT        RW 0x7BD68A             BFME2 0x7BCBA9
//   COMMANDBAR_REMOVE_BUTTON_OBJECTTYPE          RW 0x7C67FE, 0x7C688B   BFME2 0x7C5D64, 0x7C5DF1
//   NAME_ / TEAM_SET_AUTO_ABILITY                RW 0x7C3D4B, 0x7C3E39   BFME2 0x7C32B6, 0x7C33A4
//   TEAM_HUNT_WITH_COMMAND_BUTTON                RW 0x7C47AC             BFME2 0x7C3D16
//   NAMED_USE_COMMANDBUTTON_ABILITY              RW 0x7C62B3             BFME2 0x7C5819
//   NAMED_USE_COMMANDBUTTON_ABILITY_ON_NAMED     RW 0x7C6356             BFME2 0x7C58BC
//   NAMED_USE_COMMANDBUTTON_ABILITY_AT_WAYPOINT  RW 0x7C63F7             BFME2 0x7C595D
//   NAMED_BASE_UNPACKABLE_FOR_PLAYER             RW 0x7E5248             BFME2 0x7E466B
//   Object::canUseCommandButton                  RW 0x692ABB             BFME2 0x69231F
//   AIGroup::getCommandButtonSourceObject        RW 0x76FE65             BFME2 0x76E1A7
//   AIPlayer::buildUpgrade                       RW 0x8F77D0             BFME2 0x8F2E4B
constexpr int commandSetSlots(GameEdition e)
{
	return e == GameEdition::BFME2_106 ? 32 : 33;
}

// The object status a script names (UNIT_ / TEAM_CHANGE_OBJECT_STATUS, UNIT_HAS_OBJECT_STATUS, TEAM_ALL_HAS_ / TEAM_SOME_HAVE_OBJECT_STATUS). The map's parser
// looks the name up in the game's own list (RW 0x7B67BA -> 0x68CE4F, list RW 0xD8AFF0; BFME2 0x7B5D66 -> 0x68C819, list 0xDA5F30) and stores -1 for a name
// that is not in it. RotWK has 106 names, BFME2 the first 101 of them: IGNORE_PARALYZE_NUGGET and the four after it are unknown names there. The port's
// parser knows no edition, so the running game asks here
constexpr int objectStatus(GameEdition e, int parsedIndex)
{
	return e == GameEdition::BFME2_106 && parsedIndex >= 101 ? -1 : parsedIndex;
}

// What a unit counts for in a script's threat sum. RotWK calls the object's own threat value (RW 0x68F0EC: rank and health count, x87). BFME2 adds its template's
// ThreatLevel (+ 0x51C, addss), whatever its rank and health:
//   SKIRMISH_VALUE_IN_AREA                 RW 0x7E7EDB .. 0x7E7EE3   BFME2 0x7E72FC .. 0x7E7310
//   an object's threat (UNIT_THREAT_LEVEL) RW 0x69609F               BFME2 0x695844
//   a team's threat (TEAM_THREAT_LEVEL)    RW 0x7A5B03               BFME2 0x7A2DBB
constexpr bool threatSumUsesTemplateLevel(GameEdition e)
{
	return e == GameEdition::BFME2_106;
}

// The end of Team::updateState. RotWK (RW 0x7A2508 .. 0x7A2560) gives a team whose living members with an AI are all SUPPORT to its owner's default team. BFME2's
// function (0x79F0E3) ends at the idle check before it: such a team stays as it is
constexpr bool supportOnlyTeamJoinsDefaultTeam(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// The team's order list (Team + 0x13C / + 0x140), which the next lines expire (RW 0x7A2567, 0x7A256E) and fill with the team's threat order (RW 0x7A2577 -> RW
// 0x7A59CB); ATTACK_HEAL_AOE (RW 0x9E691D) reads it. BFME2 has none of the three: its Team ends at 0x13C (allocated at 0x7A3C1E; RotWK's 0x144 at RW 0x7A6F2E)
constexpr bool teamsKeepOrders(GameEdition e)
{
	return e == GameEdition::RotWK201;
}
} // namespace ScriptEngineEditionRules
