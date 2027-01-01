// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (GameLogic/ScriptEngine/ScriptActions.cpp).
//
// ScriptActions, lane SCRIPT-4: the guard / idle / stand-ground orders, the team moves to the nearest object, recruiting, the garrison of a named
// building, the unit reference and the timed model condition (RW 0x7CAFA5's cases), by retail use. See ScriptActions.h.
//
// TARGET FACTS (RotWK game.dat, caveat S-001; each body read in Ghidra next to the BFME2 decomp's helper; the jump table RW 0x7CF857):
//   * TEAM_IDLE_FOR_FRAMECOUNT (200) / TEAM_GUARD_FOR_FRAMECOUNT (199) -> RW 0x7CDAC2 (seconds 0), TEAM_IDLE_FOR_SECONDS (414) / TEAM_GUARD_FOR_SECONDS (413)
//     -> RW 0x7CED62 (seconds 1): both RW 0x7C1704 doTeamIdleForFramecount (BFME2 ScriptActions_doTeamIdleForFramecount.cpp, tier A). The GUARD forms
//     idle (ZH has the same shared case; the guard body RW 0x7C9E48 has no caller). The team (RW 0x759FDA), its AI group (RW 0x70042A / 0x7A3D3D), the
//     group's centre (RW 0x76EDA7, unused), groupIdle(CMD_FROM_SCRIPT) (RW 0x771F49), then setSequentialTimer(team, seconds ? n * 5 : n) (RW 0x60396C;
//     5 = LOGICFRAMES_PER_SECOND RW 0xD9F608, imul).
//   * groupIdle RW 0x771F49 (BFME2 0x36FC23, tier B), per member: with an AI (+ 0x260) aiIdle(source) (RW 0x5E821A; for a player's source also + 0x3CC and
//     the mood check: not a script's); without one the contain's passengers with an AI idle (vslot 0x110, callback RW 0x771F28); then the member's spawn
//     interface (RW 0x68C3A3) slot 8 orderSlavesToGoIdle (RW 0x863850).
//   * UNIT_IDLE_FOR_FRAMECOUNT (198) / _SECONDS (412) RW 0x7C9DF6: the unit (RW 0x75A3D8) with an AI: aiIdle(CMD_FROM_SCRIPT), setSequentialTimer(unit, n)
//     (RW 0x603939). UNIT_GUARD_FOR_FRAMECOUNT (197) / _SECONDS (411) RW 0x7C9D7D: aiGuardPosition(its position, GUARDMODE_NORMAL, CMD_FROM_SCRIPT)
//     (RW 0x771790) instead of the idle.
//   * NAMED_GUARD (58) RW 0x7C9306: the unit with an AI leaves its group (RW 0x68C6EE: the port keeps no AI groups) and guards its position.
//     TEAM_GUARD (59) RW 0x7C9367 (BFME2 ScriptActions_doUnitGuardForFramecount.cpp:166): every member in list order but a HORDE_MEMBER (status 0x26) or an
//     UNDER_CONSTRUCTION one (status 2), with an AI, guards its own position (the raw members: not the AI group).
//   * UNIT_GUARD_POSITION (452) RW 0x7C9400: the waypoint (TheTerrainLogic vslot 0x88), the unit with an AI, aiGuardPosition(the waypoint). TEAM_GUARD_POSITION
//     (206) RW 0x7C01B1: the waypoint, the team, its AI group -> RW 0x7726F5: every member with an AI guards the waypoint.
//   * UNIT_STAND_GROUND (500) RW 0x7C6B82 / TEAM_STAND_GROUND (501) RW 0x7C6C2B (BFME2 ScriptActions_doStandGround.cpp, tier A): Object::setStatus(0x44
//     STAND_GROUND, the bool) on the unit / every raw member; a HORDE (template + 0x115 bit 5) with a horde interface (RW 0x68C866) also sets it on each
//     member of its list (slot 0x10C).
//   * TEAM_MOVE_TO_NEAREST_OBJECT_OF_TYPE (393) RW 0x7C30F7 / _OWNED_BY_PLAYER (394) RW 0x7C31FF (BFME2 ScriptActions_closestOfObjectTypes.cpp, tier A): the
//     team, its centre over EVERY member (RW 0x7A0ECD: dead ones too, the sums in member order, times 1 / n), the type (an object list, else a template:
//     neither -> nothing); the closest object (the partition's getClosestObject RW 0xA39090, FROM_CENTER_2D, 1e6, the type filter, for 394 the owner);
//     an object list takes per type the strictly nearest by the squared 3D distance (RW 0x7C2F85); 394 walks the players of the mask in index order and
//     keeps the strictly nearest by the 3D length (a tie: the lower index); then the team's AI group moves to the object's position (RW 0x774897,
//     CMD_FROM_SCRIPT).
//   * TEAM_RECRUIT_UNITS_FROM_TEAM (398) RW 0x7C2C7A -> Team RW 0x7A449F (BFME2 ScriptActions.cpp / TeamGetControllingPlayer.cpp:974): the
//     destination team (created when missing), the source team; the template and the object list of the type (neither required); the destination's
//     centre over its live members (RW 0x7A02E1), once; up to the count: over the source prototype's teams, newest first (prototype + 0x334), their
//     members in order: of the type (RW 0x73D5C2, or the list, RW 0x778EA0), not DISABLED_HELD (+ 0x1C8 bit 3), recruitable (AI + 0x3BE): the nearest by
//     the squared 2D distance, a tie going to the later one (<=); it joins the destination (Object::setTeam RW 0x69954A).
//   * RECRUIT_COMBO_UNITS_FROM_TEAM (535) RW 0x7CEB9B -> RW 0x7CAE09 -> Team RW 0x7A4606: the destination (made when missing) and the source; the type's
//     object list, else a list of the one name. Per name: a COMBO_HORDE template (+ 0x115 bit 6) whose first HordeContain data (ModuleData vslot 0x54)
//     has two or more SplitHorde entries; their first two SplitResults are the parts. A pass over the source prototype's teams (newest first) and
//     their members finds one of each part (equivalent, RW 0x73D5C2, or among the part's BuildVariations, RW 0x7A407A, which replaces one already
//     found); both join the destination player's default team; then the part that is a HORDE asks its HordeContainInterface slot 0x70 (RW 0x871D41)
//     and slot 0x74 (RW 0x876481) combines the two, the result joins the destination, counts, and the pass repeats; without a combination the next
//     name. The count is tested only after a pass (RW 0x7A48BE). RotWK 2.01 defines none of the combo templates the nine library uses name
//     (IsengardCrossbowPikemanComboHorde ... RohanPeasantArcherComboHorde) and no ComboHorde entry (all commented out), so there it does nothing.
//   * TEAM_RECRUIT_UNITS (397) RW 0x7C2BFB (the case RW 0x7CEAF2 .. 0x7CEB1E) -> Team RW 0x7A491C: params 0 team (RW 0x759FDA, found only), 1 count
//     (int), 2 unit type (a template RW 0x6D1305 or an object list RW 0x759158). The radius (RW 0x7C2C47 -> RW 0x7A0956(0) over the team's members):
//     with a live member it is AIData MaxRecruitRadius ([TheGameLogic 0xDE4B40] + 0x18 + 0x5C, read RW 0x7C2C5B), without one the constant 1000000.0
//     (RW 0xBDCDC0, read RW 0x7C2C60). The worker itself (RW 0x7A491C): the destination's centre over its live members (RW 0x7A02E1) and the radius
//     squared, both once; up to the count: over EVERY object (RW 0x97338F of RW 0xDE412C, the next + 0x8C): controlled by the destination's player
//     (RW 0x79FD6F / RW 0x68B678), of the type (RW 0x73D5C2, or the filter's name list RW 0x7A407A, or the object list RW 0x778EA0), in another team,
//     whose team is active (+ 0x5D) and its prototype's teamProductionPriority (+ 0x21C, RW 0x7A383A) below the destination's prototype's (RW 0x7A4A00
//     jge skips), recruitable (RW 0x7A49D4: a member of its player's default team (+ 0x30C); else the prototype's teamIsAIRecruitable, + 0x210,
//     RW 0x7A35EA; else the team's override + 0x110 / + 0x111) and not DISABLED_HELD (+ 0x1C8 bit 3; the AI's recruitable + 0x3BE, read as true,
//     S-1186): the nearest by the squared 2D distance (a tie goes to the later, `comiss` + `ja`), it joins the team (setTeam RW 0x69954A) and the scan
//     restarts with the radius squared again.
//   * TEAM_AVAILABLE_FOR_RECRUITMENT (94) RW 0x7C0C3E / TEAM_SET_AI_RECRUITABLE_FLAG (566) RW 0x7C199C (cases RW 0x7CC9A8 / RW 0x7CDE2B): the team,
//     then + 0x110 = 1 and + 0x111 = the bool parameter (the per-team recruitable override the gate above reads).
//   * SET_UNIT_REFERENCE (376) RW 0x7C2AAC(ref, unit, 0): the unit (RW 0x75A3D8); the side's reference map (RW 0x608397) and the named cache (RW 0x60A1D5).
//     SET_UNIT_REFERENCE_TO_REFERENCE (378) is RW 0x7C2AAC(ref, source, 1) -> RW 0x608504 (ScriptActionsUnits.cpp, lane MODCOMPAT-AI).
//   * SET_TEAM_REFERENCE (377) RW 0x7CAFA5 case 0x179 (RW 0x7CE7C4) -> RW 0x7C2B5F(ref, team, 0): the team (RW 0x759FDA(name, 0): found, never made),
//     then ScriptEngine RW 0x608627(ref, team) without a test: the team references (+ 0x191C4) by (the current side, the name as given) take the team's
//     id (+ 0x34); the team lookup RW 0x759FDA answers them (ScriptConditions::team). A team it does not find is read as null + 0x34 there (S-7770).
//     SET_TEAM_REFERENCE_TO_REFERNECE (379, RW 0x7C2B5F(ref, source, 1) -> RW 0x608794) has no retail use and is not ported (S-1180 counts it).
//   * TEAM_GARRISON_SPECIFIC_BUILDING (106) / _INSTANTLY (570) RW 0x7C7091 (BFME2 ScriptActions_garrison.cpp): the team, the named building with a contain
//     (+ 0x258). Instantly: every raw member but a HORDE_MEMBER -> RW 0x7C5DCE: isValidContainerFor(member, 1, 0) (slot 0x98), addToContain (slot 0x9C),
//     and a HORDE whose contain has a horde interface (slot 0x7C) -> RW 0x7C562E: each member of its list (slot 0x10C) leaves the horde for the garrison
//     (slot 0xA8) and is added. Otherwise: the contain's entered-player mask (slot 0x144, RW 0x5F2DC6); a non-STRUCTURE or an entered contain must have been
//     entered by the team's player (the mask equals 1 << its index); then the AI group enters (RW 0x7724BE: aiEnterObject(building, CMD_FROM_SCRIPT), AI
//     command 0x17, RW 0x66C5A4).
//   * TEAM_GARRISON_TEAM_INSTANTLY (573) RW 0x7CCC25 -> RW 0x7C7998(troops, containers, 1) (its only caller): both teams (RW 0x759FDA(name, 0); either missing:
//     nothing); the ids of every container-team member, retail order (RW 0x66362D walks from the newest member), taken once; a cursor at the first; every
//     troop member, retail order, but a HORDE_MEMBER (status 0x26) or one already contained (Object + 0x27C) -> RW 0x7C5E29: from the cursor on, each id
//     once, the cursor moving on (and wrapping) before the test, the first object that exists, is not the member, has a contain and lets it in (slot
//     0x98(member, 1, !instantly)) -> RW 0x7C5DCE as above. The cursor lives across the members, so they are dealt out round robin.
//   * NAMED_GARRISON_SPECIFIC_BUILDING (110) / _INSTANTLY (567) RW 0x7C9925 (BFME2 ScriptActions_garrison.cpp doUnitGarrisonSpecificBuilding, tier B): the
//     unit with an AI, the building with a contain; the entered mask as for the team, but the exception is a GARRISON (template + 0x116 bit 6) nobody
//     entered; isValidContainerFor(unit, 1, !instantly); instantly the unit (and a horde's members, RW 0x7C562E) goes in, else aiEnterObject(building,
//     CMD_FROM_SCRIPT).
//   * TEAM_LOAD_TRANSPORTS (52) RW 0x7CBF91 -> RW 0x7C8F1E (ZH ScriptActions::doLoadAllTransports with PartitionSolver, tier B): the team (RW 0x759FDA;
//     none: nothing); its members in retail's order (RW 0x66362D / 0x6632C9, the newest first). A TRANSPORT (template + 0x10A bit 5, KindOf 21) with a
//     contain (+ 0x258) is a space {id (+ 0x74), the contain's slot 0x70 getContainMax}; one without a contain is skipped. Any other member is replaced by
//     its container (+ 0x27C) when that is a HORDE (+ 0x115 bit 5) and is an entry {id, TransportSlotCount (RW 0x69029B)} unless its id is listed already
//     (RotWK only: ZH has no horde step and no duplicate test). PartitionSolver(entries, spaces, PREFER_FAST_SOLUTION 0) (RW 0x96EE48), solve (RW 0x96F0B3):
//     both lists sorted by the size, largest first (STLport std::sort RW 0x96F070, introsort RW 0x96EFE3 + final insertion sort RW 0x96EF7E, the comparator
//     RW 0x96E8D0 an unsigned a.size > b.size); each entry in that order goes to the first space whose remaining size is at least its own (unsigned `jbe`),
//     which shrinks by it; an entry that fits nowhere is left out. Per pair of the solution (RW 0x8F1151) in order: both objects by id (RW 0x449681), the
//     entry with an AI (+ 0x260) gets aiEnterObject(space, CMD_FROM_SCRIPT) (RW 0x66C5A4); RotWK does not call ZH's chooseLocomotorSet first. The
//     capacity is the whole getContainMax: riders already inside are not counted.
//   * SET_PLAYER_MONEY_TO_COUNTER (404) RW 0x7C3655: the money of the mask's players summed into the counter. SET_PLAYER_KILLS_OF_TYPE_TO_COUNTER (420)
//     RW 0x7C38F6: the one player of the mask (RW 0x6A85B6), its ScoreKeeper's kills of the raw type name (RW 0x79E4D8) into the counter.
//     SET_PLAYER_KILLS_OF_KINDOF_TO_COUNTER (421) RW 0x7C395E: the same player, its kills of the templates with the KindOf bit (RW 0x79E47A).
//   * UNIT_SET_MODELCONDITION (328) RW 0x7CD989 -> RW 0x7C17FD (unit, value, flag = the boolean != 0) / TEAM_SET_MODELCONDITION (329) RW 0x7CD9BA ->
//     RW 0x7C1823 (the team RW 0x759FDA(name, 0), every member in the team's order RW 0x66362D / 0x6632C9): RW 0x7C1781: value 2 / 3 / 4 -> USER_2 /
//     USER_3 / USER_4 (bits 0xB9 .. 0xBB), anything else USER_1 (0xB8); the bit of Object + 0x10C set or cleared only when it differs, then RW 0x68B53C
//     (the drawable told)
//   * UNIT_SET_MODELCONDITION_FOR_DURATION (434) RW 0x7C6404 (BFME2 ScriptActions_modelConditionTimed.cpp, tier A): the unit; the model condition whose name
//     equals the parameter (case kept, the 591 names RW 0xD9FAD8); frames = _ftol2(5 * seconds) (x87); Object RW 0x695209(bit, frames, fraction) (BFME2
//     ObjectModelConditionFraction.cpp): the horde of the object (RW 0x693A1A(0)) with a horde interface gives its member list: wanted =
//     cvttss2si(count * fraction + 0.5f), at least 1 and at most count; every member draws GameLogicRandomValue(1, remaining--) (RW 0x6D328E, line 0xC48)
//     and takes the condition while the draw <= wanted (each taker lowers wanted); without a horde interface the object itself takes it. Taking it:
//     frames 0 sets the bit for good (when clear), else the SMCHelper's timed bit (RW 0x8E2C0F).
//   * NAMED_USE_COMMANDBUTTON_ABILITY (244) RW 0x7C6243 / _ON_NAMED (202) RW 0x7C62BF / _AT_WAYPOINT (203) RW 0x7C6363 (BFME2 ScriptActions_Rva003C57A9Do.cpp,
//     tier B: RotWK walks 33 slots, bound 0x21, BFME2 32): the unit (RW 0x75A3D8; the target by name RW 0x75A243, the waypoint TheTerrainLogic vslot 0x88:
//     each required), its command set (RW 0x69156B -> 0x71EFA2); every slot (RW 0x80C837) whose button's name equals the parameter (exact) runs
//     Object::doCommandButton[AtObject / AtPosition](button, [target / the waypoint], CMD_FROM_SCRIPT, 0): a button in two slots runs twice.
//   * TEAM_USE_COMMANDBUTTON_ABILITY (245) RW 0x7C11EE / _ON_NAMED (242) RW 0x7C1254 / _AT_WAYPOINT (243) RW 0x7C12DC (BFME2 ScriptActions.cpp,
//     tier A): the team, [the target / the waypoint], the button by name (RW 0x71D6EA, its final override; no command set test), the team's AI group:
//     AIGroup RW 0x76F9FF / 0x76FA59 / 0x76FA2A run it on every member in the group's order (auto 0).
//   * PLAYER_FIRE_SPECIAL_POWER_AT_WAYPOINT (571) RW 0x7C4C50 (BFME2 ScriptActions_doFireSpecialPowerAtWaypoint.cpp, tier A): the waypoint, the power by name (RW 0x69C146);
//     RW 0x7C112E: the players of the mask in index order, each one's team prototypes (Player + 0x34C), their teams from the list head (+ 0x334, the newest
//     first), the members in order: the FIRST one with a module of the power (RW 0x68C26D) fires it at the position through the module's own slot 0x30
//     with options 0x40000 exactly (no Object gate: a disabled caster fires; no readiness test). NAMED_FIRE_SPECIAL_POWER_AT_WAYPOINT (171) RW 0x7C4A99 /
//     _AT_NAMED (172) RW 0x7C4CDB (tier A): the unit's module, slot 0x30 at the waypoint / slot 0x2C at the named target, options 0x40000.
//   * TEAM_HUNT_WITH_COMMAND_BUTTON (282) RW 0x7C46A0 (lane MODCOMPAT-MOD1; BFME2 ScriptActions_doTeamHuntWithCommandButton.cpp, same shape, 32 slots):
//     the team (RW 0x759FDA), the button by name (RW 0x71D6EA); FIRE_WEAPON 0x17 / SWITCH_WEAPON 0x1B go on; SPECIAL_POWER 0x18 / SPELL_BOOK 0x26 with
//     a power go on when the button needs a target object (Options & 7), else the debug line "ERROR-Team hunt with command button - cannot hunt with
//     ability <name>"; without a power nothing; any other command that line. Then every member of the team's list (RW 0x66362D) with an AI
//     (Object + 0x260) whose command set (RW 0x69156B -> 0x71EFA2) holds that very button in one of its 33 slots (RW 0x80C837, pointer equality) gets
//     its CommandButtonHuntUpdate's setCommandButton(name) (RW 0x68BDA5 by name key, RW 0x898EE8); a member without the button or the module gets the
//     debug line "Error - Team hunt with command button - unit type '<template>' is not valid for ability <name>" / "... requires
//     CommandButtonHuntUpdate in .ini definition to hunt with <name>".
//
// INFERENCE / NOT PORTED: the AI recruitable flag (AI + 0x3BE) is read as true (ZH's default; its only writer, the panel flag AI_Recruitable, is not
// ported, S-1186); (lane BFME2CAMP1 ported the area guards UNIT_ / TEAM_GUARD_AREA[_FROM_POSITION] and the squad attacks TEAM_ / NAMED_ATTACK_TEAM,
// AIHunt.cpp); the command-button types that Object::doCommandButton* lacks (fire weapon, the message-stream commands ..., stop S-5305) are noted by
// name (S-1190). RECRUIT_COMBO_UNITS_FROM_TEAM: the horde combination itself (slot 0x74, RW 0x876481) and slot 0x70's leader / banner carrier path
// are not ported (S-7680: noted, nothing recruited; the pair stays in the default team).

#include "GameLogic/ScriptEngine/ScriptActions.h"
#include "Common/PlayerHeroList.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/ExperienceLevels.h"
#include "GameLogic/Economy.h"

#include "Common/GameCommon.h"
#include "Common/SpecialPower.h"
#include "GameClient/ControlBarCommands.h"
#include "Common/Money.h"
#include "Common/Player.h"
#include "Common/ScoreKeeper.h"
#include "Common/Team.h"
#include "Common/Thing/ThingFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/AI/AIGroup.h"
#include "GameLogic/BitFlags.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Module/CommandButtonHuntUpdate.h"
#include "GameLogic/Module/SpawnBehavior.h"
#include "GameLogic/Module/SpecialPowerModules.h"
#include "GameLogic/Object/Contain/HordeContainBehaviorData.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/ObjectCommandButton.h"
#include "GameLogic/ActionManager.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/Object/Contain/OpenContainRuntime.h"
#include "GameLogic/Object/Contain/TransportContainRuntime.h"
#include "GameLogic/LivingWorld/StlportAlgorithm.h"
#include "GameLogic/ScriptEngine/ScriptConditions.h"
#include "GameLogic/ScriptEngine/ScriptEngine.h"
#include "GameLogic/ScriptEngine/ScriptEngineEditionRules.h"
#include "GameLogic/SimMath.h"

#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{

const ScriptParameter &param(const ScriptActionRec &a, size_t i)
{
	static const ScriptParameter kEmpty;
	return i < a.params.size() ? a.params[i] : kEmpty;
}

bool isKindOfName(const Object &o, const char *name)
{
	const int b = ObjectTemplateInfoBuilder::kindOfIndex(name);
	return b >= 0 && o.isKindOf((unsigned)b);
}

bool hasStatus(const Object &o, const char *name)
{
	const int b = ObjectTemplateInfoBuilder::objectStatusIndex(name);
	return b >= 0 && o.testStatus((unsigned)b);
}

// contain slot 0x70 getContainMax: OpenContain's ContainMax (RW 0x86584C) and its subclasses' (TransportContain's Slots RW 0x869F86, ...); RotWK's
// HordeContain derives from TransportContain (its contain vtable RW 0xC5B480, slot 0x70 = RW 0x869F86: data + 0x98, the Slots the horde interface's
// slot 10 RW 0x86C8AC answers too). The port has no other ContainModuleInterface class.
int containMaxOf(ContainModuleInterface &c)
{
	if (const OpenContain *open = dynamic_cast<const OpenContain *>(&c))
	{
		return open->getContainMax();
	}
	if (HordeContainInterface *h = c.getHordeContainInterface())
	{
		return h->getSlotCapacity();
	}
	return 0;
}

// TEAM_LOAD_TRANSPORTS RW 0x7C8F1E: the entries and spaces as {object id, size}; PartitionSolver::solve RW 0x96F0B3 with PREFER_FAST_SOLUTION
typedef std::pair<ObjectID, std::uint32_t> LoadSize;

std::vector<std::pair<ObjectID, ObjectID>> partitionFast(std::vector<LoadSize> entries, std::vector<LoadSize> spaces)
{
	auto larger = [](const LoadSize &a, const LoadSize &b) { return a.second > b.second; }; // RW 0x96E8D0: cmp / sbb, unsigned
	Stlport::sort(entries, larger); // RW 0x96F12F -> RW 0x96F070
	Stlport::sort(spaces, larger);  // RW 0x96F13C
	std::vector<std::pair<ObjectID, ObjectID>> solution;
	for (const LoadSize &e : entries) // RW 0x96F172 .. 0x96F1D4
	{
		for (LoadSize &s : spaces)
		{
			if (e.second <= s.second) // RW 0x96F187: jbe
			{
				s.second -= e.second; // RW 0x96F1A8
				solution.emplace_back(e.first, s.first); // RW 0x96F1C0
				break;
			}
		}
	}
	return solution;
}

bool endsWith(const std::string &s, const char *tail)
{
	const std::string t(tail);
	return s.size() >= t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0;
}

// the frames of a FRAMECOUNT / SECONDS parameter: n, or n * LOGICFRAMES_PER_SECOND (RW 0xD9F608, imul: 32-bit wrap)
std::int32_t framesOf(const ScriptActionRec &a, bool seconds)
{
	const std::int32_t n = param(a, 1).intValue;
	return seconds ? (std::int32_t)((std::uint32_t)n * (std::uint32_t)LOGICFRAMES_PER_SECOND) : n;
}

// RW 0x771F49 groupIdle for a script's group (see the header)
void scriptGroupIdle(const std::vector<Object *> &group, CommandSourceType source)
{
	for (Object *o : group)
	{
		if (AIUpdateInterface *ai = o->getAIUpdateInterface())
		{
			ai->aiIdle(source);
		}
		else if (ContainModuleInterface *c = o->getContain())
		{
			if (const ContainModuleInterface::ContainedItemsList *items = c->getContainedItemsList())
			{
				const std::vector<Object *> passengers(items->begin(), items->end());
				for (Object *p : passengers)
				{
					if (p && p->getAIUpdateInterface())
					{
						p->getAIUpdateInterface()->aiIdle(source); // RW 0x771F28
					}
				}
			}
		}
		if (SpawnBehaviorInterface *s = SpawnBehaviorInterface::of(*o))
		{
			s->orderSlavesToGoIdle(source); // RW 0x68C3A3 slot 8
		}
	}
}

// RW 0x7C6B82 / 0x7C6C2B: the status on the object, and on every member of a horde's list
void setStandGround(Object &o, bool on)
{
	static const int standGround = ObjectTemplateInfoBuilder::objectStatusIndex("STAND_GROUND");
	o.setStatus((unsigned)standGround, on);
	if (!isKindOfName(o, "HORDE"))
	{
		return;
	}
	ContainModuleInterface *c = o.getContain();
	if (!c || !c->getHordeContainInterface()) // RW 0x68C866
	{
		return;
	}
	if (const ContainModuleInterface::ContainedItemsList *items = c->getContainedItemsList())
	{
		const std::vector<Object *> members(items->begin(), items->end()); // slot 0x10C fills a list first
		for (Object *m : members)
		{
			m->setStatus((unsigned)standGround, on);
		}
	}
}

std::vector<ObjectID> idsOf(const std::vector<Object *> &objects)
{
	std::vector<ObjectID> ids;
	ids.reserve(objects.size());
	for (const Object *o : objects)
	{
		ids.push_back(o->getID());
	}
	return ids;
}

// RW 0x7A0956(0): a member that is alive, not DESTROYED (+ 0x94 bit 0), not PROJECTILE / INERT / IGNORE_FOR_VICTORY (the same member filter as
// ScriptConditions.cpp's copy of this helper)
bool teamHasAnyUnits(const Team &t)
{
	for (const Object *o = t.getFirstMember(); o; o = o->friend_teamNext())
	{
		if (!o->isEffectivelyDead() && !o->isDestroyed() && !isKindOfName(*o, "PROJECTILE") && !isKindOfName(*o, "INERT") &&
			!isKindOfName(*o, "IGNORE_FOR_VICTORY"))
		{
			return true;
		}
	}
	return false;
}

// RW 0x7A02E1: the mean position of the live members (not dead, not destroyed); (0, 0, 0) without one
Coord3D teamCentreLiving(const Team &t)
{
	Coord3D c{ 0.0f, 0.0f, 0.0f };
	int n = 0;
	for (const Object *o = t.getFirstMember(); o; o = o->friend_teamNext())
	{
		if (!o->isEffectivelyDead() && !o->isDestroyed())
		{
			c.x = SimMath::sseAdd(c.x, o->getPosition()->x);
			c.y = SimMath::sseAdd(o->getPosition()->y, c.y);
			c.z = SimMath::sseAdd(o->getPosition()->z, c.z);
			++n;
		}
	}
	if (n > 0)
	{
		const float inv = SimMath::sseDiv(1.0f, SimMath::sseFromInt32(n));
		c.x = SimMath::sseMul(inv, c.x);
		c.y = SimMath::sseMul(inv, c.y);
		c.z = SimMath::sseMul(inv, c.z);
	}
	return c;
}

// the partition's closest object of the template (RW 0xA39090: FROM_CENTER_2D within 1e6), owned by `owner` when there is one
Object *closestOfTemplate(GameLogic &logic, const Coord3D &c, const ThingTemplate *tt, const Player *owner)
{
	auto typed = [tt](Object &o) { return ScriptConditions::equivalentTemplates(o.getTemplate(), tt); };
	auto owned = [owner](Object &o) { return o.getControllingPlayer() == owner; };
	PartitionFilterFn<decltype(typed)> fTyped(typed);
	PartitionFilterFn<decltype(owned)> fOwned(owned);
	if (owner)
	{
		return logic.partition().getClosestObject(c, 1000000.0f, FROM_CENTER_2D, { &fTyped, &fOwned });
	}
	return logic.partition().getClosestObject(c, 1000000.0f, FROM_CENTER_2D, { &fTyped });
}

// RW 0x7C2F85: per type of the list (a name without a template is skipped) the closest; the strictly nearest by the squared 3D distance (FLT_MAX first)
Object *closestOfList(GameLogic &logic, const Coord3D &c, const std::vector<std::string> &list, const Player *owner)
{
	Object *found = nullptr;
	float best = 3.4028235e38f;
	for (const std::string &typeName : list)
	{
		const ThingTemplate *tt = logic.things().findTemplate(typeName);
		Object *o = tt ? closestOfTemplate(logic, c, tt, owner) : nullptr;
		if (!o)
		{
			continue;
		}
		const float dx = SimMath::sseSub(c.x, o->getPosition()->x);
		const float dz = SimMath::sseSub(c.z, o->getPosition()->z);
		const float dy = SimMath::sseSub(c.y, o->getPosition()->y);
		const float d = SimMath::sseAdd(SimMath::sseAdd(SimMath::sseMul(dz, dz), SimMath::sseMul(dy, dy)), SimMath::sseMul(dx, dx));
		if (d < best)
		{
			best = d;
			found = o;
		}
	}
	return found;
}

// RW 0x695209 (see the header): `apply` for the object, or for the drawn share of its horde's members
template <typename F>
void applyToFractionOfHorde(GameLogic &logic, Object &o, float fraction, F apply)
{
	Object *horde = o.getHordeObject(false); // RW 0x693A1A(0)
	ContainModuleInterface *ct = horde ? horde->getContain() : nullptr;
	const ContainModuleInterface::ContainedItemsList *items = ct && ct->getHordeContainInterface() ? ct->getContainedItemsList() : nullptr;
	if (!items)
	{
		apply(o);
		return;
	}
	const std::vector<Object *> members(items->begin(), items->end());
	int remaining = (int)members.size();
	int wanted = SimMath::cvttss2si(SimMath::sseAdd(SimMath::sseMul(SimMath::sseFromInt32(remaining), fraction), 0.5f)); // RW 0xBD869C
	if ((wanted < remaining ? wanted : remaining) < 1)
	{
		wanted = 1;
	}
	else if (wanted >= remaining)
	{
		wanted = remaining;
	}
	for (Object *m : members)
	{
		const int r = logic.random().getValue(1, remaining, "Object.cpp", 0xC48); // RW 0x6D328E
		--remaining;
		if (r <= wanted)
		{
			--wanted;
			apply(*m);
		}
	}
}

// RW 0x7C5DCE / 0x7C9A0B after the entry test: the unit into the contain (slot 0x9C); a HORDE whose contain has a horde interface (slot 0x7C) -> RW 0x7C562E:
// each member of its list (slot 0x10C) leaves the horde for the garrison (slot 0xA8) and is added
void garrisonNow(ContainModuleInterface &contain, Object &u)
{
	contain.addToContain(&u);
	ContainModuleInterface *own = isKindOfName(u, "HORDE") ? u.getContain() : nullptr;
	HordeContainInterface *h = own ? own->getHordeContainInterface() : nullptr;
	if (h && own->getContainedItemsList())
	{
		const std::vector<Object *> members(own->getContainedItemsList()->begin(), own->getContainedItemsList()->end());
		for (Object *m : members)
		{
			h->releaseMemberForGarrison(m);
			contain.addToContain(m);
		}
	}
}

// RW 0x7C5E29 (see the header): from the cursor on, each container id once; the cursor moves on before the test and wraps
ContainModuleInterface *nextContainerFor(GameLogic &logic, const std::vector<ObjectID> &ids, size_t &cursor, Object &u, bool checkPath)
{
	for (size_t tries = 0; tries < ids.size(); ++tries)
	{
		Object *c = logic.findObjectByID(ids[cursor]); // RW 0x449681
		cursor = (cursor + 1) % ids.size();            // RW 0x7C5E52 .. 0x7C5E5E
		// RW checks the unit itself (c != u); the port also refuses a container whose containment chain already reaches the unit (a boat riding in
		// this boat): entering it would close a cycle. INFERENCE: what retail's isValidContainerFor (slot 0x98) does with such a container was not read
		bool insideU = false;
		for (const Object *up = c; up && !insideU; up = up->getContainedBy())
		{
			insideU = up->getID() == u.getID();
		}
		ContainModuleInterface *contain = c && !insideU ? c->getContain() : nullptr;
		if (contain && contain->isValidContainerFor(u, true, checkPath)) // slot 0x98(member, 1, flag)
		{
			return contain;
		}
	}
	return nullptr;
}

// RW 0x7C112E (see the header): true when a caster was found
bool fireSpecialPowerAtPosition(ScriptEngine &engine, const std::string &playerName, const SpecialPowerTemplate &sp, const Coord3D &pos)
{
	GameLogic &logic = engine.logic();
	for (Player *p : ScriptConditions::players(engine, playerName))
	{
		for (const auto &proto : logic.players().teams().prototypes())
		{
			if (proto->getControllingPlayer() != p)
			{
				continue;
			}
			const std::vector<Team *> &instances = proto->teams();
			for (auto it = instances.rbegin(); it != instances.rend(); ++it) // + 0x334: from the head, the newest first
			{
				for (Object *o : ScriptConditions::members(**it))
				{
					if (SpecialPowerModuleInterface *m = SpecialPowerModules::findModule(*o, &sp))
					{
						m->doSpecialPowerAtLocation(pos, 0x40000u); // slot 0x30
						return true;
					}
				}
			}
		}
	}
	return false;
}

void noteUnportedButton(ScriptEngine &engine, const std::string &action, const CommandButton &b)
{
	engine.note("[S-1190] " + action + ": command button " + b.m_name + " (command " + std::to_string(b.m_command) + ") has a retail case that is not ported");
}

// CommandButton::isReady (RW 0x75CC3E): a FIRE_WEAPON button (command 0x17) needs its upgrade, if any (RW 0x691421), then the frame at Object + 0x478,
// which nothing ports (S-1871): not ready, counted and reported. Else the power's module exactly 100 % ready (vslot 8, fld1 / fucompi: an exact compare),
// or the button's upgrade one the object would take (RW 0x694914) and lacks (RW 0x691421)
bool commandButtonIsReady(const CommandButton &b, Object &o)
{
	const UpgradeTemplate *up = b.m_upgradeName.empty() ? nullptr : Player::resolveUpgrade(b.m_upgradeName, false);
	if (b.m_command == GUI_COMMAND_FIRE_WEAPON) // RW 0x75CC4A
	{
		if (!up || o.hasUpgrade(up))
		{
			ActionManager::noteFireWeaponButton(o); // the stop reaches the report (#343 review)
		}
		return false;
	}
	const SpecialPowerTemplate *sp = TheSpecialPowerStore && !b.m_specialPowerName.empty() ? TheSpecialPowerStore->findSpecialPowerTemplate(b.m_specialPowerName) : nullptr;
	const SpecialPowerModuleInterface *mod = sp ? SpecialPowerModules::findModule(o, sp) : nullptr; // RW 0x68C26D
	if (mod && mod->getPercentReady() == 1.0f)
	{
		return true;
	}
	return up && o.affectedByUpgrade(up) && !o.hasUpgrade(up);
}

// Object::canUseCommandButton (RW 0x692A75): a button with a power needs the object's module for it (RW 0x68C26D); then the object's command set must hold
// this very button in one of its 33 slots (RW 0x69156B / RW 0x71EFA2, RW 0x80C837 bound 0x21, BFME2 32, a pointer compare); no command set: false
bool objectCanUseCommandButton(const Object &o, const CommandButton &b)
{
	if (!b.m_specialPowerName.empty())
	{
		const SpecialPowerTemplate *sp = TheSpecialPowerStore ? TheSpecialPowerStore->findSpecialPowerTemplate(b.m_specialPowerName) : nullptr;
		if (!sp || !SpecialPowerModules::findModule(o, sp))
		{
			return false;
		}
	}
	const CommandSet *set = TheCommandStore ? TheCommandStore->findCommandSet(o.getCommandSetName()) : nullptr;
	for (int i = 0; set && i < ScriptEngineEditionRules::commandSetSlots(o.logic().edition()); ++i)
	{
		if (set->getCommandButton(i) == &b)
		{
			return true;
		}
	}
	return false;
}

// the enemy filter of the nearest enemy search (vtable 0xC1676C, flags 4, match true: + 0x10 = 4, + 0xC = 1): allow RW 0x66110A, `relTo`'s relationship
// to the candidate's team (Object + 0x31C, RW 0x6ADBEB) is ENEMIES; its player layers RW 0x6610E2 -> RW 0x6A8695(relTo's index, 4 | 1, false): relTo's own
// layer (flag 1) and each other player's (RW 0x6A844E, index order) whose default team (Player + 0x30C) relTo sees as ENEMIES (RW 0x6ADBEB). A candidate
// of a player outside the mask is never read unless its team has relationship overrides (layer -1, always walked; RW 0x68EE53). INFERENCE: a null relTo
// crashes retail (RW 0x6610E8 reads Player + 0x54); the port allows nothing and walks only layer -1
class NearestEnemyFilter : public PartitionFilter
{
public:
	NearestEnemyFilter(const PlayerList &players, const Player *relTo)
		: m_relTo(relTo)
	{
		if (!relTo)
		{
			return;
		}
		const int self = relTo->getPlayerIndex();
		m_mask = self >= 0 && self < 32 ? 1u << self : 0u;
		for (int i = 0; i < players.getPlayerCount(); ++i)
		{
			const Player *q = players.getNthPlayer(i);
			const int k = q ? q->getPlayerIndex() : -1;
			if (q && q != relTo && k >= 0 && k < 32 && relTo->getRelationship(q->getDefaultTeam()) == ENEMIES)
			{
				m_mask |= 1u << k;
			}
		}
	}
	bool allow(Object &c) override { return m_relTo && m_relTo->getRelationship(c.getTeam()) == ENEMIES; }
	std::uint32_t playerLayerMask() const override { return m_mask; }

private:
	const Player *m_relTo;
	std::uint32_t m_mask = 0;
};

// the target search of NAMED_ / TEAM_ALL_USE_COMMANDBUTTON_ON_NEAREST_ENEMY_UNIT (RW 0x7BE3FA .. 0x7BE54E, RW 0x7C1C25 .. 0x7C1D78): the closest object
// (RW 0xA39090: 1000000.0f from RW 0xBDCDC0, FROM_CENTER_2D) that is an enemy of `relTo` on the filter's player layers (NearestEnemyFilter), for a button
// without NEED_TARGET_POS also a valid target of `validSource` (vtable 0xC36084 -> RW 0x6611FD -> RW 0x75CF21 with CMD_FROM_SCRIPT), none of INERT,
// UNATTACKABLE and NOT_AUTOACQUIRABLE (KindOf 89 / 54 / 130 set at ebp-0x55 / -0x5A / -0x50, RW 0x445139 with the mask as must-be-clear) and on the
// same map as `mapRef` (vtable 0xC0F374 -> RW 0x660E93). The filters in retail's order (RW 0xA394C0 appends); no stealth, shroud or alive test
Object *nearestEnemyForButton(GameLogic &logic, const Coord3D &from, Player *relTo, const Object &mapRef, Object &validSource, const CommandButton &b)
{
	static const int kInert = ObjectTemplateInfoBuilder::kindOfIndex("INERT");
	static const int kUnattackable = ObjectTemplateInfoBuilder::kindOfIndex("UNATTACKABLE");
	static const int kNotAutoAcquirable = ObjectTemplateInfoBuilder::kindOfIndex("NOT_AUTOACQUIRABLE");
	if (kInert < 0 || kUnattackable < 0 || kNotAutoAcquirable < 0)
	{
		throw std::logic_error("RW 0x7BE3FF: a KindOf of the nearest enemy search is unknown");
	}
	auto allowedKind = [](Object &c) { return !c.isKindOf((unsigned)kInert) && !c.isKindOf((unsigned)kUnattackable) && !c.isKindOf((unsigned)kNotAutoAcquirable); };
	auto sameMap = [&mapRef](Object &c) { return mapRef.isOffMap() == c.isOffMap(); };
	auto validTarget = [&validSource, &b](Object &c) { return ActionManager::canUseCommandButtonAtObject(validSource, b, c, CMD_FROM_SCRIPT); };
	NearestEnemyFilter fEnemy(logic.players(), relTo);
	PartitionFilterFn<decltype(allowedKind)> fKind(allowedKind);
	PartitionFilterFn<decltype(sameMap)> fSameMap(sameMap);
	PartitionFilterFn<decltype(validTarget)> fValid(validTarget);
	if (b.hasOption(COMMAND_OPTION_NEED_TARGET_POS)) // + 0x1C bit 5
	{
		return logic.partition().getClosestObject(from, 1000000.0f, FROM_CENTER_2D, { &fEnemy, &fKind, &fSameMap });
	}
	return logic.partition().getClosestObject(from, 1000000.0f, FROM_CENTER_2D, { &fEnemy, &fValid, &fKind, &fSameMap });
}

// the button run on a target found by nearestEnemyForButton: its position for NEED_TARGET_POS (RW 0x6979D9), else the object (RW 0x697890)
bool doCommandButtonOnTarget(Object &o, const CommandButton &b, Object &target)
{
	return b.hasOption(COMMAND_OPTION_NEED_TARGET_POS) ? ObjectCommandButton::doCommandButtonAtPosition(o, &b, *target.getPosition(), CMD_FROM_SCRIPT)
	                                                   : ObjectCommandButton::doCommandButtonAtObject(o, &b, &target, CMD_FROM_SCRIPT);
}

// RW 0x7A407A(ecx = the object's template, eax = ref): the object's template name (+ 0x64) is one of ref's BuildVariations (+ 0x330), compared exactly
// (RW 0x4065AA); an empty list answers false
bool inBuildVariations(GameLogic &logic, const ThingTemplate *objectTemplate, const ThingTemplate *ref)
{
	if (!objectTemplate || !ref)
	{
		return false;
	}
	for (const std::string &n : logic.templateInfo(ref).buildVariations)
	{
		if (n == objectTemplate->getName())
		{
			return true;
		}
	}
	return false;
}

// HordeContainInterface vslot 0x70 (RW 0x871D41) of the horde `owner`, asked by RW 0x7A4847 / 0x7A4878 whether `other` can join it
enum class ComboTest
{
	NO,
	YES,        // retail goes on to the combination (vslot 0x74), not ported: S-7680
	LEADER_PATH // `other` is no horde and in none: the LeadersAllowed / BannerCarriersAllowed tests (RW 0x871DFE .. 0x871E82), not ported: S-7680
};

ComboTest hordeCanCombine(const Object &owner, const HordeContainModuleData &data, const Object *other)
{
	// RW 0x871D52 .. 0x871DC6, in this order: `other` effectively dead (+ 0x458 bit 0), its status 0x3B (DEPLOYED) or 0x3E (TEMPORARILY_DEFECTED), the
	// owner's 0x3E, any disabled bit of `other` (RW 0x9325B4 over + 0x1C8), its model condition 0xDA (JUST_BUILT, RW 0x46E918 over + 0x10C)
	if (!other || other->isEffectivelyDead() || other->testStatus(0x3B) || other->testStatus(0x3E) || owner.testStatus(0x3E) ||
		other->getDisabledMask() != 0 || other->testModelCondition(0xDA))
	{
		return ComboTest::NO;
	}
	const Object *otherHorde = other->getHordeObject(false); // RW 0x693A1A(0)
	if (owner.getControllingPlayer() != other->getControllingPlayer()) // RW 0x68B678 twice, RW 0x871DEC
	{
		return ComboTest::NO;
	}
	if (!otherHorde)
	{
		return ComboTest::LEADER_PATH;
	}
	if (otherHorde == &owner) // RW 0x871E92
	{
		return ComboTest::NO;
	}
	// RW 0x87043B: the owner's ComboHorde entries (module data + 0x198) in order, the first whose Target equals the other horde's template name
	// (+ 0x64, exact: RW 0x4065AA); none: no
	bool named = false;
	for (const ComboHordeEntry &e : data.m_comboHorde)
	{
		if (e.target == otherHorde->getTemplate()->getName())
		{
			named = true;
			break;
		}
	}
	if (!named)
	{
		return ComboTest::NO;
	}
	// RW 0x871ECE .. 0x871F02: neither the other horde nor the owner UNDER_CONSTRUCTION (2) or UNSELECTABLE (3)
	if (otherHorde->testStatus(2) || otherHorde->testStatus(3) || owner.testStatus(2) || owner.testStatus(3))
	{
		return ComboTest::NO;
	}
	return ComboTest::YES;
}

// Team RW 0x7A4606 (dst = this, the type names, the count, the source team): the number recruited. See the header (RECRUIT_COMBO_UNITS_FROM_TEAM)
std::int32_t recruitComboUnits(ScriptEngine &engine, GameLogic &logic, Team &dst, const std::vector<std::string> &types, std::int32_t count, Team &src)
{
	static const int comboHorde = ObjectTemplateInfoBuilder::kindOfIndex("COMBO_HORDE"); // template + 0x115 bit 6
	static const int horde = ObjectTemplateInfoBuilder::kindOfIndex("HORDE");             // template + 0x114 & 0x2000 (+ 0x115 bit 5)
	std::int32_t recruited = 0;
	// RW 0x7A4616 .. 0x7A463E: no source, no list or an empty one: 0. Retail reads the source's prototype (+ 0x30) without a test; this Team may have none
	if (!src.getPrototype() || types.empty() || comboHorde < 0 || horde < 0)
	{
		return 0;
	}
	for (const std::string &typeName : types) // RW 0x7A4656 .. 0x7A48EE: the names in order (RW 0x603B6A)
	{
		// RW 0x7A4673 .. 0x7A4687: the name's template (RW 0x6D1305), a COMBO_HORDE
		const ThingTemplate *combo = logic.things().findTemplate(typeName);
		if (!combo || !MaskTest(logic.templateInfo(combo).kindOf, (unsigned)comboHorde))
		{
			continue;
		}
		// RW 0x7A468D .. 0x7A46CB: the first behavior module (template + 0x2E4, 0x14-byte entries, RW 0x73C667) whose data answers ModuleData vslot 0x54
		// (HordeContain's data RW 0xC5BE10: RW 0x8CEF91 returns itself; the base RW 0x851E97 null). INFERENCE: HorseHordeContain's data (the port's
		// same class) answers too and no other data class does
		const HordeContainModuleData *data = nullptr;
		for (const ThingTemplate::Nugget &n : combo->behaviorModules().nuggets())
		{
			if (const auto *typed = dynamic_cast<const HordeContainBehaviorData *>(n.data.get()))
			{
				data = &typed->horde;
				break;
			}
		}
		// RW 0x7A46D0 .. 0x7A4721: its SplitHorde list (+ 0x1A4, entry pointers) holds more than one entry; the first two SplitResults name templates
		if (!data || data->m_splitHorde.size() <= 1)
		{
			continue;
		}
		const ThingTemplate *ta = logic.things().findTemplate(data->m_splitHorde[0].splitResult);
		const ThingTemplate *tb = logic.things().findTemplate(data->m_splitHorde[1].splitResult);
		if (!ta || !tb)
		{
			continue;
		}
		for (;;) // RW 0x7A4734: one pass per combination
		{
			Object *first = nullptr;
			Object *second = nullptr;
			bool combined = false; // RW 0x7A4744 (ebp - 0xD)
			// RW 0x7A4734 .. 0x7A47E1: the source prototype's teams from the list head (+ 0x334, newest first; the next + 0x40, RW 0x895BF7), their members
			// newest first (RW 0x66362D / 0x6632C9, head insertion RW 0x68AD89), until both are found. For the first SplitResult: while none is found, a member equivalent to it
			// (RW 0x73D5C2); then (and when that fails) a member among its BuildVariations (RW 0x7A407A) replaces the one found. A member taken for the
			// first is not tried for the second; the second the same way
			const std::vector<Team *> instances = src.getPrototype()->teams();
			for (auto it = instances.rbegin(); it != instances.rend() && !(first && second); ++it)
			{
				for (Object *o = (*it)->getLastMember(); o; o = o->friend_teamPrev())
				{
					const ThingTemplate *t = o->getTemplate();
					if ((!first && ScriptConditions::equivalentTemplates(t, ta)) || inBuildVariations(logic, t, ta))
					{
						first = o;
					}
					else if ((!second && ScriptConditions::equivalentTemplates(t, tb)) || inBuildVariations(logic, t, tb))
					{
						second = o;
					}
					if (first && second)
					{
						break;
					}
				}
			}
			if (first && second)
			{
				// RW 0x7A47F9: the squared edge distance of the two (RW 0x66352C) is read only for the combined object below (none in this port)
				if (Player *p = dst.getControllingPlayer()) // RW 0x7A4805 (RW 0x79FD6F): both join that player's default team (+ 0x30C), RW 0x69954A
				{
					Team *def = p->getDefaultTeam();
					first->setTeam(def);
					second->setTeam(def);
				}
				// RW 0x7A4825 .. 0x7A4889: the first when its template is a HORDE, else the second when its is, asks its horde interface (RW 0x68C866)
				// slot 0x70 for the other; yes: slot 0x74(other, horde, 0) makes the combination
				Object *hordeObject = nullptr;
				Object *other = nullptr;
				if (MaskTest(logic.templateInfo(first->getTemplate()).kindOf, (unsigned)horde))
				{
					hordeObject = first;
					other = second;
				}
				else if (MaskTest(logic.templateInfo(second->getTemplate()).kindOf, (unsigned)horde))
				{
					hordeObject = second;
					other = first;
				}
				ContainModuleInterface *contain = hordeObject ? hordeObject->getContain() : nullptr;
				const HordeContain *hc = contain && contain->getHordeContainInterface() ? dynamic_cast<const HordeContain *>(contain) : nullptr;
				if (hc)
				{
					const ComboTest test = hordeCanCombine(*hordeObject, hc->hordeData(), other);
					if (test != ComboTest::NO)
					{
						// retail: YES -> slot 0x74 (RW 0x876481) makes the combined object, which joins `dst` (RW 0x7A4897), counts, sets the flag and, when
						// the pair's squared edge distance is above 22500 (150^2, RW 0xC31554), is teleported to its own position (RW 0x696E63(pos, 0));
						// LEADER_PATH -> the leader / banner carrier tests decide first. Neither is ported: nothing is recruited (as a null result)
						engine.note(std::string("[S-7680] RECRUIT_COMBO_UNITS_FROM_TEAM: ") +
							(test == ComboTest::YES ? "the horde combination (HordeContainInterface slot 0x74, RW 0x876481)"
													: "the leader / banner carrier test of the horde combination (slot 0x70, RW 0x871DFE)") +
							" is not ported; " + hordeObject->getTemplate()->getName() + " and " + other->getTemplate()->getName() + " stay apart");
					}
				}
			}
			// RW 0x7A48BE .. 0x7A48CA: the count reached ends the worker, also after a pass without a combination (a count of 0 or less ends it after the
			// first such pass); a combination scans again, otherwise the next name
			if (recruited >= count)
			{
				return recruited;
			}
			if (!combined)
			{
				break;
			}
		}
	}
	return recruited;
}

} // namespace

bool ScriptActions::executeOrderAction(ScriptEngine &engine, const ScriptActionRec &a, const std::string &name)
{
	GameLogic &logic = engine.logic();
	const TerrainLogic *terrain = logic.terrain();
	if (name == "TEAM_IDLE_FOR_FRAMECOUNT" || name == "TEAM_GUARD_FOR_FRAMECOUNT" || name == "TEAM_IDLE_FOR_SECONDS" || name == "TEAM_GUARD_FOR_SECONDS")
	{
		if (Team *t = ScriptConditions::team(engine, param(a, 0).stringValue)) // RW 0x7C1704
		{
			scriptGroupIdle(teamAIGroup(*t), CMD_FROM_SCRIPT);
			engine.setSequentialTimer(INVALID_ID, t->getID(), framesOf(a, endsWith(name, "SECONDS")));
		}
		return true;
	}
	if (name == "UNIT_IDLE_FOR_FRAMECOUNT" || name == "UNIT_IDLE_FOR_SECONDS" || name == "UNIT_GUARD_FOR_FRAMECOUNT" || name == "UNIT_GUARD_FOR_SECONDS")
	{
		Object *o = engine.getUnitNamed(param(a, 0).stringValue); // RW 0x7C9DF6 / 0x7C9D7D
		AIUpdateInterface *ai = o ? o->getAIUpdateInterface() : nullptr;
		if (!ai)
		{
			return true;
		}
		if (name.compare(0, 10, "UNIT_GUARD") == 0)
		{
			ai->aiGuardPosition(*o->getPosition(), 0, CMD_FROM_SCRIPT); // GUARDMODE_NORMAL
		}
		else
		{
			ai->aiIdle(CMD_FROM_SCRIPT);
		}
		engine.setSequentialTimer(o->getID(), 0, framesOf(a, endsWith(name, "SECONDS")));
		return true;
	}
	if (name == "NAMED_GUARD")
	{
		Object *o = engine.getUnitNamed(param(a, 0).stringValue); // RW 0x7C9306
		if (o && o->getAIUpdateInterface())
		{
			o->getAIUpdateInterface()->aiGuardPosition(*o->getPosition(), 0, CMD_FROM_SCRIPT);
		}
		return true;
	}
	if (name == "TEAM_GUARD")
	{
		if (Team *t = ScriptConditions::team(engine, param(a, 0).stringValue)) // RW 0x7C9367
		{
			for (Object *o : ScriptConditions::members(*t))
			{
				if (hasStatus(*o, "HORDE_MEMBER") || hasStatus(*o, "UNDER_CONSTRUCTION") || !o->getAIUpdateInterface())
				{
					continue;
				}
				o->getAIUpdateInterface()->aiGuardPosition(*o->getPosition(), 0, CMD_FROM_SCRIPT);
			}
		}
		return true;
	}
	if (name == "UNIT_GUARD_POSITION" || name == "TEAM_GUARD_POSITION")
	{
		const Waypoint *w = terrain ? terrain->findWaypointByName(param(a, 1).stringValue) : nullptr; // RW 0x7C9400 / 0x7C01B1: the waypoint first
		if (!w)
		{
			return true;
		}
		std::vector<Object *> who;
		if (name == "TEAM_GUARD_POSITION")
		{
			if (Team *t = ScriptConditions::team(engine, param(a, 0).stringValue))
			{
				who = teamAIGroup(*t);
			}
		}
		else if (Object *o = engine.getUnitNamed(param(a, 0).stringValue))
		{
			who.push_back(o);
		}
		for (Object *o : who)
		{
			if (AIUpdateInterface *ai = o->getAIUpdateInterface())
			{
				ai->aiGuardPosition(w->location, 0, CMD_FROM_SCRIPT); // RW 0x7726F5 for the group
			}
		}
		return true;
	}
	if (name == "UNIT_GUARD_AREA" || name == "UNIT_GUARD_AREA_FROM_POSITION" || name == "TEAM_GUARD_AREA" || name == "TEAM_GUARD_AREA_FROM_POSITION")
	{
		// lane BFME2CAMP1: executeAction cases 0x1C6 / 0x1E6 -> RW 0x7C94B1(unit, area, position) and 0xD0 / 0x1E7 -> RW 0x7C02A6(team, area, position); the
		// plain forms pass "" as the position. The area by name first (RW 0x759194), then the unit (RW 0x75A3D8, with an AI) or the team (RW 0x759FDA); both
		// needed. The position is TheTerrainLogic's waypoint of that name (vslot 0x88): none -> aiGuardArea(area, 0, CMD_FROM_SCRIPT) (RW 0x7718E1), else
		// aiGuardAreaFromPosition(area, 0, CMD_FROM_SCRIPT, the waypoint's location) (RW 0x77194F); a team: its AI group's members with an AI (RW 0x7727B8 /
		// 0x7727F9)
		const bool team = name[0] == 'T';
		const bool fromPosition = name.size() > 14 && name.compare(name.size() - 14, 14, "_FROM_POSITION") == 0;
		const TriggerArea *area = engine.findTrigger(param(a, 1).stringValue);
		std::vector<Object *> who;
		if (team)
		{
			Team *t = ScriptConditions::team(engine, param(a, 0).stringValue);
			if (t && area)
			{
				who = teamAIGroup(*t);
			}
		}
		else if (Object *o = engine.getUnitNamed(param(a, 0).stringValue))
		{
			if (o->getAIUpdateInterface() && area)
			{
				who.push_back(o);
			}
		}
		if (who.empty())
		{
			return true;
		}
		const Waypoint *w = fromPosition && terrain ? terrain->findWaypointByName(param(a, 2).stringValue) : nullptr;
		for (Object *o : who)
		{
			if (AIUpdateInterface *ai = o->getAIUpdateInterface())
			{
				ai->aiGuardArea(*area, 0, CMD_FROM_SCRIPT, w ? &w->location : nullptr);
			}
		}
		return true;
	}
	if (name == "UNIT_STAND_GROUND" || name == "TEAM_STAND_GROUND")
	{
		const bool on = param(a, 1).intValue != 0;
		if (name == "TEAM_STAND_GROUND")
		{
			if (Team *t = ScriptConditions::team(engine, param(a, 0).stringValue))
			{
				for (Object *o : ScriptConditions::members(*t))
				{
					setStandGround(*o, on);
				}
			}
		}
		else if (Object *o = engine.getUnitNamed(param(a, 0).stringValue))
		{
			setStandGround(*o, on);
		}
		return true;
	}
	if (name == "TEAM_MOVE_TO_NEAREST_OBJECT_OF_TYPE" || name == "TEAM_MOVE_TO_NEAREST_OBJECT_OF_TYPE_OWNED_BY_PLAYER")
	{
		const bool byPlayer = name == "TEAM_MOVE_TO_NEAREST_OBJECT_OF_TYPE_OWNED_BY_PLAYER"; // RW 0x7C31FF; else RW 0x7C30F7
		Team *t = ScriptConditions::team(engine, param(a, 0).stringValue);
		Coord3D c;
		if (!t || !ScriptConditions::teamCentreAllMembers(*t, c))
		{
			return true;
		}
		const std::vector<std::string> *list = engine.findObjectList(param(a, 1).stringValue);
		const ThingTemplate *tt = list ? nullptr : logic.things().findTemplate(param(a, 1).stringValue);
		if (!list && !tt)
		{
			return true;
		}
		auto closestFor = [&](const Player *p) { return list ? closestOfList(logic, c, *list, p) : closestOfTemplate(logic, c, tt, p); };
		Object *best = nullptr;
		if (!byPlayer)
		{
			best = closestFor(nullptr);
		}
		else
		{
			float bestDist = 99999.0f; // RW 0xBDF350 (the first hit always wins: `best` is null)
			for (Player *p : ScriptConditions::players(engine, param(a, 2).stringValue))
			{
				Object *o = closestFor(p);
				if (!o)
				{
					continue;
				}
				const float d = SimMath::fstpDword(SimMath::length3d(SimMath::sseSub(o->getPosition()->x, c.x), SimMath::sseSub(o->getPosition()->y, c.y),
					SimMath::sseSub(o->getPosition()->z, c.z))); // Coord3D::length
				if (!best || d < bestDist)
				{
					best = o;
					bestDist = d;
				}
			}
		}
		if (best)
		{
			AIGroup group(logic, idsOf(teamAIGroup(*t)));
			group.groupMoveToPosition(*best->getPosition(), false, CMD_FROM_SCRIPT); // RW 0x774897
		}
		return true;
	}
	if (name == "TEAM_RECRUIT_UNITS")
	{
		Team *dst = ScriptConditions::team(engine, param(a, 0).stringValue); // RW 0x7C2BFB -> RW 0x759FDA: found only, never created
		if (!dst || !dst->getPrototype())
		{
			return true;
		}
		const Player *owner = dst->getControllingPlayer(); // RW 0x79FD6F
		const ThingTemplate *tt = logic.things().findTemplate(param(a, 2).stringValue);         // RW 0x6D1305 (null when the type names no template)
		const std::vector<std::string> *list = engine.findObjectList(param(a, 2).stringValue);  // RW 0x759158
		const Coord3D home = teamCentreLiving(*dst);                                            // RW 0x7A02E1, once
		// RW 0x7C2C47 -> RW 0x7A0956(0): a team with a live member recruits within AIData MaxRecruitRadius (+ 0x5C, RW 0x7C2C5B); a team without
		// one takes the constant 1000000.0 (RW 0xBDCDC0, RW 0x7C2C60): the whole map
		const float radius = teamHasAnyUnits(*dst) ? logic.settings().maxRecruitRadius : 1000000.0f;
		const float reach = SimMath::sseMul(radius, radius); // RW 0x7A4933 / RW 0x7A4939 (mulss), once
		const std::int32_t maxCount = param(a, 1).intValue;
		for (std::int32_t count = 0; count < maxCount; ++count) // RW 0x7A491C
		{
			Object *best = nullptr;
			float bestD = reach; // the first pass: the radius squared (RW 0x7A4943), then the running best, restored per recruit (RW 0x7A4A99)
			for (Object *o = logic.getFirstObject(); o; o = o->getNextObject()) // RW 0x97338F (RW 0xDE412C), the next + 0x8C
			{
				if (o->getControllingPlayer() != owner) // RW 0x68B678, the candidate keeps its own player's objects
				{
					continue;
				}
				bool match = tt && ScriptConditions::equivalentTemplates(o->getTemplate(), tt); // RW 0x73D5C2, or the name list RW 0x7A407A
				if (!match && list && o->getTemplate())
				{
					for (const std::string &n : *list)
					{
						if (n == o->getTemplate()->getName()) // RW 0x778EA0
						{
							match = true;
							break;
						}
					}
				}
				if (!match)
				{
					continue;
				}
				Team *cur = o->getTeam(); // RW 0x7A49CC: the object + 0x31C
				// RW 0x7A49DE (the team itself) / RW 0x7A49E7 (+ 0x5D, active). Retail reads those fields without a null test; this Object's team may be
				// null (an object created without one), so the null case skips here where retail would not have one at all
				if (cur == nullptr || cur == dst || !cur->isActive() || cur->getPrototype() == nullptr)
				{
					continue;
				}
				// RW 0x7A49F1 .. 0x7A4A06: recruited only into a strictly higher teamProductionPriority (TeamTemplateInfo + 0xF0 <-> prototype + 0x21C)
				if (cur->getPrototype()->teamProductionPriority() >= dst->getPrototype()->teamProductionPriority())
				{
					continue;
				}
				bool recruitable = cur == owner->getDefaultTeam(); // RW 0x7A49D4: player + 0x30C
				recruitable = recruitable || cur->getPrototype()->teamIsAIRecruitable(); // RW 0x7A4A08: prototype + 0x210
				if (cur->hasAIRecruitableOverride()) // RW 0x7A4A13 .. 0x7A4A22: team + 0x110 / + 0x111
				{
					recruitable = cur->aiRecruitableOverride();
				}
				if (!recruitable || (o->getDisabledMask() & (1u << 3)) != 0) // the override / DISABLED_HELD (+ 0x1C8 bit 3); the AI's flag (+ 0x3BE) is read as true, S-1186
				{
					continue;
				}
				const float dx = SimMath::sseSub(home.x, o->getPosition()->x);
				const float dy = SimMath::sseSub(home.y, o->getPosition()->y);
				const float d = SimMath::sseAdd(SimMath::sseMul(dx, dx), SimMath::sseMul(dy, dy)); // RW 0x7A4A42 .. 0x7A4A65
				if (d > bestD) // RW 0x7A4A65: comiss + ja — a candidate beyond the running best (the radius squared at first) is skipped; a tie goes to the later one
				{
					continue;
				}
				bestD = d;
				best = o;
			}
			if (!best)
			{
				break;
			}
			best->setTeam(dst); // RW 0x69954A
		}
		return true;
	}
	if (name == "TEAM_AVAILABLE_FOR_RECRUITMENT") // RW 0x7C0C3E (the case RW 0x7CC9A8): team + 0x110 = 1, + 0x111 = the bool parameter
	{
		if (Team *t = ScriptConditions::team(engine, param(a, 0).stringValue)) // RW 0x759FDA
		{
			t->setAIRecruitableOverride(param(a, 1).intValue != 0);
		}
		return true;
	}
	if (name == "TEAM_SET_AI_RECRUITABLE_FLAG") // RW 0x7C199C (the case RW 0x7CDE2B): as above
	{
		if (Team *t = ScriptConditions::team(engine, param(a, 0).stringValue)) // RW 0x759FDA
		{
			t->setAIRecruitableOverride(param(a, 1).intValue != 0);
		}
		return true;
	}
	if (name == "TEAM_RECRUIT_UNITS_FROM_TEAM")
	{
		Team *dst = ScriptConditions::team(engine, param(a, 0).stringValue, true); // RW 0x7C2C7A
		Team *src = dst ? ScriptConditions::team(engine, param(a, 3).stringValue) : nullptr;
		if (!dst || !src || !src->getPrototype())
		{
			return true;
		}
		const ThingTemplate *tt = logic.things().findTemplate(param(a, 2).stringValue);
		const std::vector<std::string> *list = engine.findObjectList(param(a, 2).stringValue);
		const Coord3D home = teamCentreLiving(*dst); // RW 0x7A02E1, once
		const std::int32_t maxCount = param(a, 1).intValue;
		for (std::int32_t count = 0; count < maxCount; ++count) // RW 0x7A449F
		{
			Object *best = nullptr;
			float bestD = 0.0f;
			const std::vector<Team *> instances = src->getPrototype()->teams();
			for (auto it = instances.rbegin(); it != instances.rend(); ++it) // prototype + 0x334: newest first
			{
				for (Object *o = (*it)->getFirstMember(); o; o = o->friend_teamNext())
				{
					bool match = tt && ScriptConditions::equivalentTemplates(o->getTemplate(), tt);
					if (!match && list && o->getTemplate())
					{
						for (const std::string &n : *list)
						{
							if (n == o->getTemplate()->getName()) // RW 0x778EA0
							{
								match = true;
								break;
							}
						}
					}
					if (!match || (o->getDisabledMask() & (1u << 3)) != 0) // DISABLED_HELD; AI + 0x3BE: see the header
					{
						continue;
					}
					const float dx = SimMath::sseSub(home.x, o->getPosition()->x);
					const float dy = SimMath::sseSub(home.y, o->getPosition()->y);
					const float d = SimMath::sseAdd(SimMath::sseMul(dy, dy), SimMath::sseMul(dx, dx));
					if (!best || d <= bestD)
					{
						bestD = d;
						best = o;
					}
				}
			}
			if (!best)
			{
				break;
			}
			best->setTeam(dst); // RW 0x69954A
		}
		return true;
	}
	if (name == "RECRUIT_COMBO_UNITS_FROM_TEAM")
	{
		// RW 0x7CEB9B (case 535) -> RW 0x7CAE09(team, count, type, source): the destination made when missing (RW 0x759FDA(.., 1)), the source found
		// only; the type's object list (RW 0x759158), else a list of the one name (RW 0x778E37 / 0x778F6C: no template test) -> Team RW 0x7A4606
		Team *dst = ScriptConditions::team(engine, param(a, 0).stringValue, true);
		Team *src = dst ? ScriptConditions::team(engine, param(a, 3).stringValue) : nullptr;
		if (!dst || !src)
		{
			return true;
		}
		std::vector<std::string> single;
		const std::vector<std::string> *types = engine.findObjectList(param(a, 2).stringValue);
		if (!types)
		{
			single.push_back(param(a, 2).stringValue);
			types = &single;
		}
		recruitComboUnits(engine, logic, *dst, *types, param(a, 1).intValue, *src);
		return true;
	}
	if (name == "SET_UNIT_REFERENCE")
	{
		if (Object *o = engine.getUnitNamed(param(a, 1).stringValue)) // RW 0x7C2AAC(ref, unit, 0)
		{
			engine.setReference(param(a, 0).stringValue, *o); // RW 0x7C2AF6 -> RW 0x608397 (lane MODCOMPAT-AI: the side's reference map)
			engine.nameInCache(param(a, 0).stringValue, *o);  // RW 0x7C2B07 -> RW 0x60A1D5
		}
		return true;
	}
	if (name == "SET_TEAM_REFERENCE")
	{
		// RW 0x7C2B8A .. 0x7C2BAD: RW 0x759FDA(team, 0), then RW 0x608627(ref, team) whatever it answered
		Team *t = ScriptConditions::team(engine, param(a, 1).stringValue);
		if (!t)
		{
			// RW 0x6086A1: + 0x34 of the team pointer, here null: retail faults. The port leaves the references as they were
			logic.noteStop("[S-7770] SET_TEAM_REFERENCE names no team (retail reads the missing team's id at RW 0x6086A4 and faults): the reference is "
						   "left as it was");
			return true;
		}
		engine.setTeamReference(param(a, 0).stringValue, *t);
		return true;
	}
	if (name == "EXIT_SPECIFIC_BUILDING")
	{
		// lane BFME2CAMP1: RW 0x7C970A: the named object (RW 0x75A243) that is a STRUCTURE (template + 0x108 bit 7); with an AI it gets AI command 0x1B
		// (RW 0x6AF1AC(0, CMD_FROM_SCRIPT) -> RW 0x66E0DC: with a contain, its first argument 0 skips the contain's slot 0x90, the AI goes idle (RW 0x5E821A)
		// and the contain's slot 0x80 orders every rider out); without one the contain's slot 0xA8 (OpenContain::removeAllContained RW 0x866675) lets them
		// all out at once
		static const int structure = ObjectTemplateInfoBuilder::kindOfIndex("STRUCTURE");
		Object *b = engine.getUnitNamed(param(a, 0).stringValue);
		if (!b || structure < 0 || !b->isKindOf((unsigned)structure))
		{
			return true;
		}
		if (AIUpdateInterface *ai = b->getAIUpdateInterface())
		{
			ContainModuleInterface *c = b->getContain();
			if (ai->acceptCommand(CMD_FROM_SCRIPT, 0x1B) && c) // RW 0x667174, then RW 0x66E0E5
			{
				ai->aiIdle(CMD_FROM_SCRIPT);
				c->orderAllPassengersToExit((int)CMD_FROM_SCRIPT);
			}
		}
		else if (OpenContain *open = dynamic_cast<OpenContain *>(b->getContain()))
		{
			open->removeAllContained();
		}
		else if (b->getContain())
		{
			engine.note("[S-1180] EXIT_SPECIFIC_BUILDING: a contain without OpenContain's removeAllContained (contain slot 0xA8) lets nobody out");
		}
		return true;
	}
	if (name == "TEAM_GARRISON_SPECIFIC_BUILDING" || name == "TEAM_GARRISON_SPECIFIC_BUILDING_INSTANTLY")
	{
		Team *t = ScriptConditions::team(engine, param(a, 0).stringValue); // RW 0x7C7091
		Object *b = t ? engine.getUnitNamed(param(a, 1).stringValue) : nullptr;
		ContainModuleInterface *contain = b ? b->getContain() : nullptr;
		if (!contain)
		{
			return true;
		}
		if (name == "TEAM_GARRISON_SPECIFIC_BUILDING_INSTANTLY")
		{
			for (Object *u : ScriptConditions::members(*t))
			{
				if (hasStatus(*u, "HORDE_MEMBER") || !contain->isValidContainerFor(*u, true, false)) // RW 0x7C5DCE
				{
					continue;
				}
				garrisonNow(*contain, *u);
			}
			return true;
		}
		const std::uint32_t entered = contain->getPlayerWhoEntered(); // slot 0x144
		if (!isKindOfName(*b, "STRUCTURE") || entered != 0)
		{
			const Player *owner = t->getControllingPlayer();
			if (!owner || entered != (1u << ((unsigned)owner->getPlayerIndex() & 31u)))
			{
				return true; // INFERENCE: retail reads the controlling player without a test
			}
		}
		AIGroup group(logic, idsOf(teamAIGroup(*t))); // RW 0x7724BE: each member with an AI
		for (Object *o : group.members())
		{
			o->getAIUpdateInterface()->aiEnterObject(b, CMD_FROM_SCRIPT); // RW 0x66C5A4, AI command 0x17
		}
		return true;
	}
	if (name == "TEAM_LOAD_TRANSPORTS")
	{
		Team *t = ScriptConditions::team(engine, param(a, 0).stringValue); // RW 0x7C8F1E -> RW 0x759FDA
		if (!t)
		{
			return true;
		}
		std::vector<LoadSize> passengers, transports; // RW [ebp - 0x2C] / [ebp - 0x38]
		for (Object *o = t->getLastMember(); o; o = o->friend_teamPrev()) // RW 0x66362D / 0x6632C9: the newest first
		{
			if (isKindOfName(*o, "TRANSPORT")) // template + 0x10A & 0x20
			{
				if (ContainModuleInterface *c = o->getContain()) // + 0x258; none: the member is skipped (RW 0x7C8F9D)
				{
					transports.emplace_back(o->getID(), (std::uint32_t)containMaxOf(*c)); // slot 0x70 (RW 0x7C8FAF)
				}
				continue;
			}
			Object *entry = o;
			Object *holder = o->getContainedBy(); // + 0x27C
			if (holder && isKindOfName(*holder, "HORDE")) // + 0x115 & 0x20
			{
				entry = holder;
			}
			const ObjectID id = entry->getID();
			bool listed = false;
			for (const LoadSize &p : passengers) // RW 0x7C8FF0: the id already listed
			{
				listed = listed || p.first == id;
			}
			if (!listed)
			{
				passengers.emplace_back(id, (std::uint32_t)TransportContain::transportSlotCount(*entry)); // RW 0x69029B
			}
		}
		for (const auto &pair : partitionFast(passengers, transports)) // RW 0x7C9024 .. 0x7C90AE
		{
			Object *unit = logic.findObjectByID(pair.first); // RW 0x449681
			Object *trans = logic.findObjectByID(pair.second);
			if (unit && trans && unit->getAIUpdateInterface()) // + 0x260
			{
				unit->getAIUpdateInterface()->aiEnterObject(trans, CMD_FROM_SCRIPT); // RW 0x66C5A4(trans, 1)
			}
		}
		return true;
	}
	if (name == "TEAM_GARRISON_TEAM_INSTANTLY")
	{
		Team *troops = ScriptConditions::team(engine, param(a, 0).stringValue); // RW 0x7C7998: create 0
		Team *boats = troops ? ScriptConditions::team(engine, param(a, 1).stringValue) : nullptr;
		if (!boats)
		{
			return true;
		}
		std::vector<ObjectID> ids; // RW 0x7C79F5 .. 0x7C7A31: every member, retail order (newest first), before anything moves
		for (Object *o = boats->getLastMember(); o; o = o->friend_teamPrev())
		{
			ids.push_back(o->getID());
		}
		std::vector<Object *> members; // RW 0x7C7A3F: retail order
		for (Object *o = troops->getLastMember(); o; o = o->friend_teamPrev())
		{
			members.push_back(o);
		}
		size_t cursor = 0; // RW 0x7C7A33
		for (Object *u : members)
		{
			if (hasStatus(*u, "HORDE_MEMBER") || u->getContainedBy()) // RW 0x7C7A46 / 0x7C7A53
			{
				continue;
			}
			if (ContainModuleInterface *contain = nextContainerFor(logic, ids, cursor, *u, false)) // flag = (instantly == 0) = 0 (RW 0x7C7A61)
			{
				garrisonNow(*contain, *u); // RW 0x7C5DCE (its second slot 0x98 test answers the same)
			}
		}
		return true;
	}
	if (name == "NAMED_GARRISON_SPECIFIC_BUILDING" || name == "NAMED_GARRISON_SPECIFIC_BUILDING_INSTANTLY")
	{
		Object *u = engine.getUnitNamed(param(a, 0).stringValue); // RW 0x7C9925: the unit (RW 0x75A3D8) with an AI
		if (!u || !u->getAIUpdateInterface())
		{
			return true;
		}
		Object *b = engine.getUnitNamed(param(a, 1).stringValue); // RW 0x75A243
		ContainModuleInterface *contain = b ? b->getContain() : nullptr;
		if (!contain)
		{
			return true;
		}
		const bool instant = name == "NAMED_GARRISON_SPECIFIC_BUILDING_INSTANTLY";
		const std::uint32_t entered = contain->getPlayerWhoEntered(); // slot 0x144
		if (!isKindOfName(*b, "GARRISON") || entered != 0) // template + 0x116 bit 6: GARRISON (the team form tests STRUCTURE)
		{
			const Player *owner = u->getControllingPlayer();
			if (!owner || entered != (1u << ((unsigned)owner->getPlayerIndex() & 31u)))
			{
				return true; // INFERENCE: retail reads the controlling player without a test
			}
		}
		if (!contain->isValidContainerFor(*u, true, !instant)) // slot 0x98(unit, 1, !instant)
		{
			return true;
		}
		if (instant)
		{
			garrisonNow(*contain, *u);
		}
		else
		{
			u->getAIUpdateInterface()->aiEnterObject(b, CMD_FROM_SCRIPT); // RW 0x66C5A4
		}
		return true;
	}
	if (name == "SET_PLAYER_MONEY_TO_COUNTER")
	{
		// RW 0x7C3655 (BFME2 ScriptActions::Rva003C2BC0Do, tier A): the money (Player + 0x90's + 4) of every player of the mask, summed (int), into the
		// counter (get or create, RW 0x60817A)
		std::int32_t sum = 0;
		for (Player *p : ScriptConditions::players(engine, param(a, 0).stringValue))
		{
			sum = (std::int32_t)((std::uint32_t)sum + (std::uint32_t)p->getMoney()->countMoney());
		}
		engine.counter(param(a, 1).stringValue).value = sum;
		return true;
	}
	// PORT-113: the light points of the War of the Ring. The ordinals are the jump table's
	// (RW 0x7CF857): 351 .. 354 and 405. Each body walks the players of its first parameter (RW 0x758F7C the mask, RW 0x6A85EE the next player)
	if (name == "PLAYER_GIVE_LIGHT_POINTS")
	{
		// case 351, RW 0x7CE5B7 -> RW 0x7BD2D0 (players, amount): Player RW 0x6AB148 (the points, then LightPointsUpSound for a positive amount)
		for (Player *p : ScriptConditions::players(engine, param(a, 0).stringValue))
		{
			p->giveLightPoints(param(a, 1).intValue);
		}
		return true;
	}
	if (name == "PLAYER_RESET_LIGHT_POINTS")
	{
		// case 352, RW 0x7CE5DB -> RW 0x7BD311 (players): Player RW 0x6AA931 (the points become 0, the levels stay)
		for (Player *p : ScriptConditions::players(engine, param(a, 0).stringValue))
		{
			p->resetLightPoints();
		}
		return true;
	}
	if (name == "PLAYER_GIVE_LIGHT_POINT_LEVEL" || name == "PLAYER_REMOVE_LIGHT_POINT_LEVEL")
	{
		// cases 353 / 354, RW 0x7CE5F3 -> RW 0x7BD34F and RW 0x7CE618 -> RW 0x7BD390 (players, level name): Player RW 0x6AA939 / 0x6AA957
		const bool give = name == "PLAYER_GIVE_LIGHT_POINT_LEVEL";
		for (Player *p : ScriptConditions::players(engine, param(a, 0).stringValue))
		{
			if (give)
			{
				p->giveLightPointLevel(param(a, 1).stringValue);
			}
			else
			{
				p->removeLightPointLevel(param(a, 1).stringValue);
			}
		}
		return true;
	}
	if (name == "SET_PLAYER_LIGHT_POINTS_TO_COUNTER")
	{
		// case 405, RW 0x7CEC62 -> RW 0x7C36BD (players, counter): the points (RW 0x6AA8F4) of every player of the mask, summed (RW 0x7C36F8), into the
		// counter (get or create, RW 0x60817A; RW 0x7C371D). No player: 0
		std::int32_t sum = 0;
		for (Player *p : ScriptConditions::players(engine, param(a, 0).stringValue))
		{
			sum = (std::int32_t)((std::uint32_t)sum + (std::uint32_t)p->getLightPoints());
		}
		engine.counter(param(a, 1).stringValue).value = sum;
		return true;
	}
	if (name == "SET_PLAYER_KILLS_OF_TYPE_TO_COUNTER")
	{
		// RW 0x7C38F6 (BFME2 Rva003C2E61Do, tier B): the player only for a one-player mask (RW 0x6A85B6); its ScoreKeeper (+ 0x3DC) RW 0x79E4D8(the raw type
		// name: no object list): the destroyed-by-template entries of that name over the 20 victims; the counter (get or create) takes it
		const Player *p = ScriptConditions::playerOfMask(engine, param(a, 0).stringValue);
		if (!p)
		{
			return true;
		}
		std::int32_t kills = 0;
		for (int i = 0; i < ScoreKeeper::MAX_PLAYERS; ++i)
		{
			const std::map<std::string, int> &m = p->getScoreKeeper().destroyedByTemplate(i);
			const auto it = m.find(param(a, 1).stringValue);
			kills += it != m.end() ? it->second : 0;
		}
		engine.counter(param(a, 2).stringValue).value = kills;
		return true;
	}
	if (name == "UNIT_SET_MODELCONDITION" || name == "TEAM_SET_MODELCONDITION")
	{
		// RW 0x7C1781: 2 / 3 / 4 -> USER_2 / 3 / 4, any other value USER_1; set or clear when it differs (setModelConditionState tells the client
		// only on a change, as RW 0x68B53C after the test)
		const int value = param(a, 1).intValue;
		const int bit = value == 2 ? 0xB9 : value == 3 ? 0xBA : value == 4 ? 0xBB : 0xB8;
		const bool on = param(a, 2).intValue != 0; // RW 0x7CD992: cmp [eax + 8], 0; setne
		auto apply = [bit, on](Object &o) {
			if (o.testModelCondition(bit) != on)
			{
				o.setModelConditionState(bit, on);
			}
		};
		if (name == "UNIT_SET_MODELCONDITION")
		{
			if (Object *o = engine.getUnitNamed(param(a, 0).stringValue)) // RW 0x7C17FD: RW 0x75A3D8; none: nothing
			{
				apply(*o);
			}
		}
		else if (Team *t = ScriptConditions::team(engine, param(a, 0).stringValue)) // RW 0x7C1823: RW 0x759FDA(name, 0)
		{
			// RW 0x66362D / 0x6632C9: the team iterator walks from the list head, the newest member first; the client hears the changes in that order
			for (Object *o = t->getLastMember(); o; o = o->friend_teamPrev())
			{
				apply(*o);
			}
		}
		return true;
	}
	if (name == "SET_PLAYER_KILLS_OF_KINDOF_TO_COUNTER")
	{
		// RW 0x7CAFA5 case 421 (RW 0x7CEE30) -> RW 0x7C395E (BFME2 0x7C2EC9, the same but for offsets): the player only for a one-player mask (RW 0x758F7C,
		// RW 0x6A85B6; none: the counter is neither made nor changed); its ScoreKeeper (+ 0x3DC) RW 0x79E47A(mustBeSet = the KindOf bit of parameter 1,
		// mustBeClear = none); the counter (RW 0x60817A, get or create) takes it. Retail sets the bit without a range test (a bit past 223 writes past its
		// mask); MaskTest answers false there
		const Player *p = ScriptConditions::playerOfMask(engine, param(a, 0).stringValue);
		if (!p)
		{
			return true;
		}
		const std::int32_t kind = param(a, 1).intValue;
		engine.counter(param(a, 2).stringValue).value = kind >= 0 ? p->getScoreKeeper().destroyedOfKindOf(logic, (unsigned)kind) : 0;
		return true;
	}
	if (name == "UNIT_SET_MODELCONDITION_FOR_DURATION")
	{
		Object *o = engine.getUnitNamed(param(a, 0).stringValue); // RW 0x7C6404
		if (!o)
		{
			return true;
		}
		int bit = -1;
		for (int i = 0; i < 591 && TheModelConditionNames[i] && bit < 0; ++i)
		{
			if (param(a, 1).stringValue == TheModelConditionNames[i]) // RW 0x4065AA: case kept
			{
				bit = i;
			}
		}
		if (bit < 0)
		{
			return true;
		}
		const int frames = (int)SimMath::ftol2(SimMath::pc24MulW(5.0, (double)param(a, 2).realValue)); // RW 0x7C645C: fild 5, fmul seconds, _ftol2
		applyToFractionOfHorde(logic, *o, param(a, 3).realValue, [bit, frames](Object &target) {
			if (frames == 0)
			{
				if (!target.testModelCondition(bit))
				{
					target.setModelConditionState(bit, true);
				}
			}
			else
			{
				target.setSpecialModelConditionState(bit, (UnsignedInt)frames);
			}
		});
		return true;
	}
	if (name == "HUMAN_IMPASSABLE_AREA")
	{
		// lane BFME2CAMP1: RW 0x7C4040 (area, on): the area by name (RW 0x759194; none: nothing); TheAI's pathfinder (+ 0x10) RW 0x934D51(area, on): the
		// area's integer bounds (RW 0x6E4D2C: floor of the low corner, ceil of the high) divided by 10 (C division) give the cell range; every ground cell
		// (RW 0x5E2E9C(1, x, y)) whose centre (x * 10 + 5, y * 10 + 5) is in the area (RW 0x6E4DC7: the integers as floats) whose bit 18 (impassable to
		// human players, cell + 0xC) changes (RW 0x9349C8) marks its zone block dirty (RW 0x937D96). Then (not a reload: the third argument 0) the
		// engine records (name, on) at + 0x191D0 (RW 0x6093D8), the list a retail load applies again; the port's snapshot keeps the cells' bit 18 itself
		// (AIPathfindSnapshot.cpp), so the list is not kept
		const TriggerArea *area = engine.findTrigger(param(a, 0).stringValue);
		AIWorld *ai = logic.aiWorld();
		if (!area || area->points.empty() || !ai || !ai->mapReady())
		{
			return true;
		}
		const bool on = param(a, 1).intValue != 0;
		float loX = area->points[0].x, loY = area->points[0].y, hiX = loX, hiY = loY;
		for (const Point2F &q : area->points)
		{
			loX = q.x < loX ? q.x : loX;
			loY = q.y < loY ? q.y : loY;
			hiX = q.x > hiX ? q.x : hiX;
			hiY = q.y > hiY ? q.y : hiY;
		}
		const int x0 = SimMath::floorToInt(loX) / 10, y0 = SimMath::floorToInt(loY) / 10;
		const int x1 = SimMath::ceilToInt(hiX) / 10, y1 = SimMath::ceilToInt(hiY) / 10;
		Pathfinder &pf = ai->pathfinder();
		for (int cx = x0; cx <= x1; ++cx)
		{
			for (int cy = y0; cy <= y1; ++cy)
			{
				if (!ScriptConditions::pointInTrigger(*area, SimMath::sseFromInt32(cx * 10 + 5), SimMath::sseFromInt32(cy * 10 + 5)))
				{
					continue;
				}
				PathfindCell *cell = pf.getCell(LAYER_GROUND, cx, cy);
				if (cell && cell->getImpassableToPlayers() != on)
				{
					cell->setImpassableToPlayers(on);
					pf.zoneManager().markCellDirty(cx, cy);
				}
			}
		}
		return true;
	}
	if (name == "CREATE_UNIT_REVIVAL_ENTRY_AT_LEVEL")
	{
		// lane BFME2CAMP1: RW 0x7C6D8E (template, player, level): the template (RW 0x6D1305; none: nothing), the first player of the mask (RW 0x758F7C ->
		// RW 0x6A85EE; none: nothing); a record of the template for the player's hero list (Player + 0x758, RW 0x780713); a level other than -1 that the
		// experience levels have for the template (RW 0x689509: the first level of the template's list whose final override is valid for the game type,
		// RW 0x688DB0, and has that rank, + 0xFC) gives the record its RequiredExperience (+ 0x18, cvtsi2ss) and rank and base rank (+ 0xFC, RW 0x688EEC);
		// otherwise the rank is RW 0x73CE2A's; the record is appended (RW 0x781861 -> RW 0x6E40A6)
		const ThingTemplate *tt = logic.things().findTemplate(param(a, 0).stringValue);
		const std::vector<Player *> ps = tt ? ScriptConditions::players(engine, param(a, 1).stringValue) : std::vector<Player *>{};
		if (ps.empty())
		{
			return true;
		}
		HeroRecord r = PlayerHeroList::recordFromTemplate(*tt);
		const int level = param(a, 2).intValue;
		const ExperienceLevelTemplate *found = nullptr;
		if (level != -1 && TheExperienceLevelSystem)
		{
			const bool multiplayer = logic.economy().isMultiplayerGame(); // RW 0x625456
			if (const std::vector<const ExperienceLevelTemplate *> *levels = TheExperienceLevelSystem->levelsFor(tt->getName()))
			{
				for (const ExperienceLevelTemplate *l : *levels)
				{
					const ExperienceLevelTemplate *f = l ? l->getFinal() : nullptr;
					if (f && !(multiplayer ? f->m_singlePlayerOnly : f->m_multiPlayerOnly) && f->m_rank == level)
					{
						found = f;
						break;
					}
				}
			}
		}
		if (found)
		{
			r.experience = SimMath::sseFromInt32(found->m_requiredExperience); // cvtsi2ss
			r.rank = found->m_rank;
			r.baseRank = found->m_rank;
		}
		ps.front()->heroes().addRecord(r);
		return true;
	}
	if (name == "TEAM_SET_MODELCONDITION_FOR_DURATION")
	{
		// lane BFME2CAMP1: RW 0x7C649A (4 arguments, ret 0x10): the team (RW 0x759FDA); the model condition whose name equals the parameter (case kept, RW
		// 0x4065AA over the 591 names RW 0xD9FAD8; none: nothing); frames = _ftol2(5 * seconds) (RW 0x7C6502, x87); every member in the team's order (RW
		// 0x66362D) gets RW 0x68B581(bit, frames) -> the SMCHelper's timed bit (RW 0x8E2C0F) whatever the frames; the fraction (the 4th) is not read
		Team *t = ScriptConditions::team(engine, param(a, 0).stringValue);
		if (!t)
		{
			return true;
		}
		int bit = -1;
		for (int i = 0; i < 591 && TheModelConditionNames[i] && bit < 0; ++i)
		{
			if (param(a, 1).stringValue == TheModelConditionNames[i])
			{
				bit = i;
			}
		}
		if (bit < 0)
		{
			return true;
		}
		const int frames = (int)SimMath::ftol2(SimMath::pc24MulW(5.0, (double)param(a, 2).realValue));
		for (Object *o : ScriptConditions::members(*t))
		{
			o->setSpecialModelConditionState(bit, (UnsignedInt)frames);
		}
		return true;
	}
	if (name == "TEAM_ENTER_NAMED") // RW 0x7CBFCB -> RW 0x7BFA20 (team, targetName) -> AIGroup::groupEnter (RW 0x7724BE)
	{
		Team *t = ScriptConditions::team(engine, param(a, 0).stringValue); // RW 0x759FDA(team, 0)
		Object *target = t ? engine.getUnitNamed(param(a, 1).stringValue) : nullptr; // RW 0x75A243
		if (t && target)
		{
			AIGroup group(logic, idsOf(teamAIGroup(*t))); // RW 0x70042A / RW 0x7A3D3D
			for (Object *o : group.members())
			{
				if (o->getAIUpdateInterface())
				{
					o->getAIUpdateInterface()->aiEnterObject(target, CMD_FROM_SCRIPT); // RW 0x7724BE -> RW 0x66C5A4
				}
			}
		}
		return true;
	}
	if (name == "NAMED_USE_COMMANDBUTTON_ON_NEAREST_KINDOF") // RW 0x7CD60B -> RW 0x7BE6EE (unit, buttonName, kindOfInt)
	{
		Object *o = engine.getUnitNamed(param(a, 0).stringValue); // RW 0x75A3D8
		const CommandButton *btn = (o && TheCommandStore) ? TheCommandStore->findCommandButton(param(a, 1).stringValue) : nullptr; // RW 0x71D6EA
		if (!o || !btn)
		{
			return true;
		}
		if (!commandButtonIsReady(*btn, *o) || !objectCanUseCommandButton(*o, *btn)) // RW 0x75CC3E, then RW 0x692A75
		{
			return true;
		}
		const int kindOfBit = param(a, 2).intValue; // RW 0x444D39: KindOf bit index
		if (kindOfBit < 0)
		{
			return true;
		}
		Player *owner = o->getControllingPlayer();
		auto sameMap = [o](Object &c) { return o->isOffMap() == c.isOffMap(); }; // RW 0xC0F374 -> RW 0x660E93
		auto hasKind = [kindOfBit](Object &c) { return c.isKindOf((unsigned)kindOfBit); }; // RW 0x444D39 + RW 0x445139
		auto isEnemy = [owner](Object &c) { return owner && owner->getRelationship(c.getTeam()) == ENEMIES; }; // RW 0xC1676C -> RW 0x66110A (mask 4)
		PartitionFilterFn<decltype(sameMap)> fSameMap(sameMap);
		PartitionFilterFn<decltype(hasKind)> fKind(hasKind);
		PartitionFilterFn<decltype(isEnemy)> fEnemy(isEnemy);
		if (btn->hasOption(COMMAND_OPTION_NEED_TARGET_POS)) // RW 0x7BE753: +0x1C bit 5
		{
			if (Object *target = logic.partition().getClosestObject(*o->getPosition(), 1000000.0f, FROM_CENTER_2D, { &fSameMap, &fKind, &fEnemy }))
			{
				if (!ObjectCommandButton::doCommandButtonAtPosition(*o, btn, *target->getPosition(), CMD_FROM_SCRIPT)) // RW 0x6979D9
				{
					noteUnportedButton(engine, name, *btn);
				}
			}
		}
		else
		{
			auto validTarget = [o, btn](Object &c) {
				return ActionManager::canUseCommandButtonAtObject(*o, *btn, c, CMD_FROM_SCRIPT); // RW 0xC36084 -> RW 0x6611FD -> RW 0x75CF21
			};
			PartitionFilterFn<decltype(validTarget)> fValid(validTarget);
			if (Object *target = logic.partition().getClosestObject(*o->getPosition(), 1000000.0f, FROM_CENTER_2D, { &fSameMap, &fValid, &fKind, &fEnemy }))
			{
				if (!ObjectCommandButton::doCommandButtonAtObject(*o, btn, target, CMD_FROM_SCRIPT)) // RW 0x697890
				{
					noteUnportedButton(engine, name, *btn);
				}
			}
		}
		return true;
	}
	if (name == "NAMED_USE_COMMANDBUTTON_ON_NEAREST_ENEMY_UNIT") // RW 0x7CD5C7 -> RW 0x7BE38E (unit, button)
	{
		Object *o = engine.getUnitNamed(param(a, 0).stringValue); // RW 0x75A3D8
		const CommandButton *btn = (o && TheCommandStore) ? TheCommandStore->findCommandButton(param(a, 1).stringValue) : nullptr; // RW 0x71D6EA
		// unlike 425 / 426, canUseCommandButton before isReady (RW 0x7BE3D6, RW 0x7BE3E6): a button outside the command set never reads the module
		if (!o || !btn || !objectCanUseCommandButton(*o, *btn) || !commandButtonIsReady(*btn, *o))
		{
			return true;
		}
		// the enemies of the unit's controlling player (RW 0x68B678), searched from its position; the unit is the same-map and valid-target source
		Object *target = nearestEnemyForButton(logic, *o->getPosition(), o->getControllingPlayer(), *o, *o, *btn);
		if (target && !doCommandButtonOnTarget(*o, *btn, *target))
		{
			noteUnportedButton(engine, name, *btn);
		}
		return true;
	}
	if (name == "TEAM_ALL_USE_COMMANDBUTTON_ON_NEAREST_ENEMY_UNIT") // RW 0x7CD7AF -> RW 0x7C1B6B (team, button)
	{
		Team *t = ScriptConditions::team(engine, param(a, 0).stringValue); // RW 0x759FDA(team, 0)
		const CommandButton *btn = (t && TheCommandStore) ? TheCommandStore->findCommandButton(param(a, 1).stringValue) : nullptr; // RW 0x71D6EA
		if (!t || !btn)
		{
			return true;
		}
		// TheAI's new group (RW 0x70042A) filled by RW 0x7A3D3D from the team's member list head (RW 0x66362D: Team + 0x38, the NEWEST member, Object
		// ::prependToTeamMemberList RW 0x68AD89; next RW 0x6632C9 -> RW 0x8D3349, Object + 0x348), each appended before the list's sentinel (RW 0x770917 ->
		// RW 0x60011F -> RW 0x5FFFBF): the group is newest first, and the source searches (RW 0x76FDCF / 0x76FE16), the centre (RW 0x76EDA7) and the casts
		// (RW 0x76FA2A / 0x76FA59) walk it forward. teamAIGroup keeps the port's insertion order (oldest first), so its reverse
		const std::vector<Object *> oldestFirst = teamAIGroup(*t);
		const std::vector<Object *> members(oldestFirst.rbegin(), oldestFirst.rend());
		// the source: with a power (+ 0x44), the first member (newest first) with a module for the template whose final override has the id of the button power's final
		// override (RW 0x688D3C + 0x14 -> RW 0x76FDCF -> TheSpecialPowerStore RW 0x7B1B05, which compares each entry's final override id); no readiness or
		// disabled test. Without one, the first member whose command set holds any button of the same command (RW 0x76FE16: 33 slots, + 0x14 compared)
		Object *source = nullptr;
		const SpecialPowerTemplate *power = TheSpecialPowerStore && !btn->m_specialPowerName.empty() ? TheSpecialPowerStore->findSpecialPowerTemplate(btn->m_specialPowerName) : nullptr;
		if (power)
		{
			const unsigned id = power->getFinalOverride()->getID();
			const SpecialPowerTemplate *byId = nullptr;
			for (size_t i = 0; !byId && TheSpecialPowerStore->getSpecialPowerByIndex(i); ++i) // RW 0x7B1B05
			{
				const SpecialPowerTemplate *e = TheSpecialPowerStore->getSpecialPowerByIndex(i); // the entry's final override (RW 0x7B1AE7)
				byId = e->getID() == id ? e : nullptr;
			}
			for (Object *m : members)
			{
				if (SpecialPowerModules::findModule(*m, byId)) // RW 0x68C26D (none for a null template)
				{
					source = m;
					break;
				}
			}
		}
		else
		{
			for (Object *m : members)
			{
				const CommandSet *set = TheCommandStore->findCommandSet(m->getCommandSetName()); // RW 0x69156B / RW 0x71EFA2
				for (int i = 0; set && !source && i < ScriptEngineEditionRules::commandSetSlots(logic.edition()); ++i) // RW 0x80C837
				{
					const CommandButton *b = set->getCommandButton(i);
					source = b && b->m_command == btn->m_command ? m : nullptr;
				}
				if (source)
				{
					break;
				}
			}
		}
		// only the source's readiness counts (RW 0x7C1C05); the team form has no canUseCommandButton
		if (!source || !commandButtonIsReady(*btn, *source))
		{
			return true;
		}
		// the search from the group's centre (RW 0x76EDA7), the enemies of the team's controlling player (RW 0x79FD6F), the source as the same-map and
		// valid-target object. INFERENCE: with no member counted retail searches from a NaN centre (1 / 0); the port's partition search isn't defined for
		// one, so a team whose members are all held does nothing
		Coord3D center;
		if (!AIGroup::centerOf(members, center))
		{
			return true;
		}
		Object *target = nearestEnemyForButton(logic, center, t->getControllingPlayer(), *source, *source, *btn);
		if (!target)
		{
			return true;
		}
		// every member runs the button on the one target (RW 0x76FA2A / 0x76FA59: the group's order, no per-member test); one S-1190 note per action
		bool reported = false;
		for (Object *m : members)
		{
			if (!doCommandButtonOnTarget(*m, *btn, *target) && !reported)
			{
				noteUnportedButton(engine, name, *btn);
				reported = true;
			}
		}
		return true;
	}
	if (name == "NAMED_USE_COMMANDBUTTON_ABILITY" ||name == "NAMED_USE_COMMANDBUTTON_ABILITY_ON_NAMED" || name == "NAMED_USE_COMMANDBUTTON_ABILITY_AT_WAYPOINT")
	{
		Object *o = engine.getUnitNamed(param(a, 0).stringValue); // RW 0x7C6243 / 0x7C62BF / 0x7C6363
		if (!o)
		{
			return true;
		}
		Object *target = nullptr;
		const Waypoint *w = nullptr;
		if (name == "NAMED_USE_COMMANDBUTTON_ABILITY_ON_NAMED" && !(target = engine.getUnitNamed(param(a, 2).stringValue)))
		{
			return true;
		}
		if (name == "NAMED_USE_COMMANDBUTTON_ABILITY_AT_WAYPOINT" && !(w = terrain ? terrain->findWaypointByName(param(a, 2).stringValue) : nullptr))
		{
			return true;
		}
		const CommandSet *set = TheCommandStore ? TheCommandStore->findCommandSet(o->getCommandSetName()) : nullptr; // RW 0x69156B / 0x71EFA2
		const std::string &ability = param(a, 1).stringValue;
		for (int i = 0; set && i < ScriptEngineEditionRules::commandSetSlots(logic.edition()); ++i) // RW 0x80C837
		{
			const CommandButton *b = set->getCommandButton(i);
			if (!b || b->m_name.empty() || b->m_name != ability)
			{
				continue;
			}
			const bool ran = target ? ObjectCommandButton::doCommandButtonAtObject(*o, b, target, CMD_FROM_SCRIPT)
							: w      ? ObjectCommandButton::doCommandButtonAtPosition(*o, b, w->location, CMD_FROM_SCRIPT)
									 : ObjectCommandButton::doCommandButton(*o, b, CMD_FROM_SCRIPT);
			if (!ran)
			{
				noteUnportedButton(engine, name, *b);
			}
		}
		return true;
	}
	if (name == "TEAM_USE_COMMANDBUTTON_ABILITY" || name == "TEAM_USE_COMMANDBUTTON_ABILITY_ON_NAMED" || name == "TEAM_USE_COMMANDBUTTON_ABILITY_AT_WAYPOINT")
	{
		Team *t = ScriptConditions::team(engine, param(a, 0).stringValue); // RW 0x7C11EE / 0x7C1254 / 0x7C12DC
		if (!t)
		{
			return true;
		}
		Object *target = nullptr;
		const Waypoint *w = nullptr;
		if (name == "TEAM_USE_COMMANDBUTTON_ABILITY_ON_NAMED" && !(target = engine.getUnitNamed(param(a, 2).stringValue)))
		{
			return true;
		}
		if (name == "TEAM_USE_COMMANDBUTTON_ABILITY_AT_WAYPOINT" && !(w = terrain ? terrain->findWaypointByName(param(a, 2).stringValue) : nullptr))
		{
			return true;
		}
		const CommandButton *b = TheCommandStore ? TheCommandStore->findCommandButton(param(a, 1).stringValue) : nullptr; // RW 0x71D6EA
		if (!b)
		{
			return true;
		}
		bool reported = false;
		for (Object *o : teamAIGroup(*t)) // RW 0x76F9FF / 0x76FA59 / 0x76FA2A: the group's order
		{
			const bool ran = target ? ObjectCommandButton::doCommandButtonAtObject(*o, b, target, CMD_FROM_SCRIPT)
							: w      ? ObjectCommandButton::doCommandButtonAtPosition(*o, b, w->location, CMD_FROM_SCRIPT)
									 : ObjectCommandButton::doCommandButton(*o, b, CMD_FROM_SCRIPT);
			if (!ran && !reported)
			{
				noteUnportedButton(engine, name, *b);
				reported = true;
			}
		}
		return true;
	}
	if (name == "TEAM_PARTIAL_USE_COMMANDBUTTON")
	{
		// lane MODCOMPAT-AI: RW 0x7CAFA5 case 0x111 -> RW 0x7C7D12(percent, team, button): the team (RW 0x759FDA, not created; none: nothing), the button by
		// name (TheControlBar RW 0x71D6EA; none: nothing); the members in retail's order (RW 0x66362D / 0x6632C9: the newest first) that pass the
		// ActionManager's test with no target and no location (RW 0x75CF21(member, 0, 0, 1)) are collected; count = the x87 (pc24) fild n, fmul percent,
		// fmul 0.01f (RW 0xBE5600), stored as a double, the CRT ceil (RW [0xBD0588]), stored as a float, fistp; the first `count` of them run
		// Object::doCommandButton(button, CMD_FROM_SCRIPT, 0) (RW 0x696FD2)
		Team *t = ScriptConditions::team(engine, param(a, 1).stringValue);
		const CommandButton *b = t && TheCommandStore ? TheCommandStore->findCommandButton(param(a, 2).stringValue) : nullptr;
		if (!b)
		{
			return true;
		}
		std::vector<Object *> usable;
		for (Object *o = t->getLastMember(); o; o = o->friend_teamPrev())
		{
			if (ActionManager::canUseCommandButton(*o, *b))
			{
				usable.push_back(o);
			}
		}
		const double wanted = SimMath::pc24MulW(SimMath::pc24MulW((double)(std::int32_t)usable.size(), (double)param(a, 0).realValue), (double)0.01f);
		const std::int32_t count = SimMath::fistp32((double)SimMath::fstpDword(SimMath::ceilD(wanted)));
		for (std::int32_t i = 0; i < count && i < (std::int32_t)usable.size(); ++i)
		{
			if (!ObjectCommandButton::doCommandButton(*usable[(size_t)i], b, CMD_FROM_SCRIPT))
			{
				noteUnportedButton(engine, name, *b); // one note per button run (S-1190)
			}
		}
		return true;
	}
	if (name == "TEAM_HUNT_WITH_COMMAND_BUTTON")
	{
		Team *t = ScriptConditions::team(engine, param(a, 0).stringValue); // RW 0x7C46A0 -> RW 0x759FDA
		const std::string &ability = param(a, 1).stringValue;
		const CommandButton *b = t && TheCommandStore ? TheCommandStore->findCommandButton(ability) : nullptr; // RW 0x71D6EA
		if (!b)
		{
			return true;
		}
		switch (b->m_command) // + 0x14
		{
		case GUI_COMMAND_FIRE_WEAPON:
		case GUI_COMMAND_SWITCH_WEAPON:
			break;
		case GUI_COMMAND_SPECIAL_POWER:
		case GUI_COMMAND_SPELL_BOOK:
			if (b->m_specialPowerName.empty()) // + 0x44
			{
				return true;
			}
			if (b->m_options & 7u) // + 0x1C: NEED_TARGET_ENEMY / NEUTRAL / ALLY_OBJECT
			{
				break;
			}
			engine.note("ERROR-Team hunt with command button - cannot hunt with ability " + ability);
			return true;
		default:
			engine.note("ERROR-Team hunt with command button - cannot hunt with ability " + ability);
			return true;
		}
		for (Object *o : ScriptConditions::members(*t)) // RW 0x66362D: the team's member list
		{
			if (!o->getAIUpdateInterface()) // Object + 0x260
			{
				continue;
			}
			const CommandSet *set = TheCommandStore->findCommandSet(o->getCommandSetName()); // RW 0x69156B / 0x71EFA2
			bool found = false;
			for (int i = 0; set && i < ScriptEngineEditionRules::commandSetSlots(logic.edition()) && !found; ++i) // RW 0x80C837
			{
				found = set->getCommandButton(i) == b;
			}
			if (!found)
			{
				engine.note("Error - Team hunt with command button - unit type '" + o->getTemplate()->getName() + "' is not valid for ability " + ability);
				continue;
			}
			if (CommandButtonHuntUpdate *hunt = dynamic_cast<CommandButtonHuntUpdate *>(o->findModule("CommandButtonHuntUpdate"))) // RW 0x68BDA5
			{
				hunt->setCommandButton(ability); // RW 0x898EE8
			}
			else
			{
				engine.note("Error - Team hunt with command button - unit type '" + o->getTemplate()->getName() +
					"' requires CommandButtonHuntUpdate in .ini definition to hunt with " + ability);
			}
		}
		return true;
	}
	if (name == "SKIRMISH_FIRE_SPECIAL_POWER_AT_MOST_COST")
	{
		// LOCAL-94: case 255 (RW 0x7CD240) -> RW 0x7C4B06 (DONOR BFME2 0x003C4070, ScriptActions::doSkirmishFireSpecialPowerAtMostCost).
		// Asks TheScriptEngine->getSkirmishEnemyPlayer() (RW 0x758AB1) and TheSpecialPowerStore->findSpecialPowerTemplate (RW 0x69C146); either missing: returns.
		// weaponRadius = max(50.0f, sp->m_radiusCursorRadius) (RW 0x7C4B4A .. 0x7C4B78, RW 0xBD88C4 = 50.0f). Then walks each player of param(0)
		// (RW 0x758F7C / 0x6A85EE), computes targetPos via Player::computeSuperweaponTarget (RW 0x6AA5CA -> RW 0x8F481C / RW 0x8F66BD), and fires
		// via doFireSpecialPowerAtLocation (RW 0x7C112E), stopping on the first true return.
		Player *enemy = engine.getSkirmishEnemyPlayer();
		const SpecialPowerTemplate *sp = TheSpecialPowerStore ? TheSpecialPowerStore->findSpecialPowerTemplate(param(a, 1).stringValue) : nullptr;
		if (!enemy || !sp)
		{
			return true;
		}
		float weaponRadius = 50.0f;
		if (sp->m_radiusCursorRadius > 50.0f)
		{
			weaponRadius = sp->m_radiusCursorRadius;
		}
		Coord3D targetPos{ 0.0f, 0.0f, 0.0f };
		for (Player *p : ScriptConditions::players(engine, param(a, 0).stringValue))
		{
			p->computeSuperweaponTarget(logic, sp, targetPos, enemy->getPlayerIndex(), weaponRadius);
			if (fireSpecialPowerAtPosition(engine, param(a, 0).stringValue, *sp, targetPos))
			{
				return true;
			}
		}
		return true;
	}
	if (name == "PLAYER_FIRE_SPECIAL_POWER_AT_WAYPOINT")
	{
		const Waypoint *w = terrain ? terrain->findWaypointByName(param(a, 2).stringValue) : nullptr; // RW 0x7C4C50
		const SpecialPowerTemplate *sp = TheSpecialPowerStore ? TheSpecialPowerStore->findSpecialPowerTemplate(param(a, 1).stringValue) : nullptr; // RW 0x69C146
		if (w && sp)
		{
			fireSpecialPowerAtPosition(engine, param(a, 0).stringValue, *sp, w->location);
		}
		return true;
	}
	if (name == "NAMED_FIRE_SPECIAL_POWER_AT_WAYPOINT" || name == "NAMED_FIRE_SPECIAL_POWER_AT_NAMED")
	{
		Object *o = engine.getUnitNamed(param(a, 0).stringValue); // RW 0x7C4A99 / 0x7C4CDB
		const SpecialPowerTemplate *sp = TheSpecialPowerStore ? TheSpecialPowerStore->findSpecialPowerTemplate(param(a, 1).stringValue) : nullptr;
		SpecialPowerModuleInterface *m = o && sp ? SpecialPowerModules::findModule(*o, sp) : nullptr; // RW 0x68C26D
		if (!m)
		{
			return true;
		}
		if (name == "NAMED_FIRE_SPECIAL_POWER_AT_NAMED")
		{
			if (Object *target = engine.getUnitNamed(param(a, 2).stringValue))
			{
				m->doSpecialPowerAtObject(target, 0x40000u); // slot 0x2C
			}
		}
		else if (const Waypoint *w = terrain ? terrain->findWaypointByName(param(a, 2).stringValue) : nullptr)
		{
			m->doSpecialPowerAtLocation(w->location, 0x40000u); // slot 0x30
		}
		return true;
	}
	return false;
}
