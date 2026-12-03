// OpenBFME. GPL-3.0.
// GameLogicSettingsLoader: the GameData / AIData / MultiplayerSettings values the object layer reads (see GameLogic/GameLogic.h), read through
// the shared INI pipeline (Common/INI: the lexer with #define / #include macros, the retail field parsers parseBool / parseReal /
// parseUnsignedInt, block by block in file order so a later block overrides an earlier one field by field). The three blocks have field tables of the
// fields this lane reads; every other field of them is consumed by a catch-all row that records its name (stop S-152) because the full GlobalData /
// AIData / MultiplayerSettings parse tables belong to other lanes; every other block of those files is a recording stub (INIBlockStubs).
//
// Targets (RW 0xDE4364 GlobalData, caveat S-001): ForceModelsToFollowTimeOfDay RW 0xBFFAC0, ForceModelsToFollowWeather RW 0xBFFAD0 (both
// Yes in RotWK gamedata.ini); UnitDamagedThreshold / UnitReallyDamagedThreshold are GlobalData + 0xB4 / + 0xB8 by INFERENCE (stop S-149);
// EnableRepulsors is AIData + 0x64 (RW 0x699FF4: `[0xDE4B40] + 0x18` then `byte + 0x64`; the name is the INI's, the offset tie is
// INFERENCE, stop S-149).

#include "Common/BfmeGame.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/ObjectFilter.h"
#include "GameLogic/ObjectFilterMatch.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/Weapon.h" // PORT-114: the GameData WeaponBonus row builds the global WeaponBonusSet (RW 0x6CB559)

#include "Common/ArchiveFileSystem.h"
#include "Common/AsciiString.h"
#include "Common/INI.h"
#include "Common/INIException.h"
#include "Common/INI/INIBlockStubs.h"
#include "Common/StateHash.h"

#include <cstdint>
#include <set>

namespace
{
// The parse targets of one block: the settings' values copied in, parsed over, and copied back, so a later block overrides only the fields it names.
// `seen` records which fields any block of the load set (a missing field is an error, never a default).
enum Seen : unsigned
{
	SEEN_TOD = 1u << 0,
	SEEN_WEATHER = 1u << 1,
	SEEN_DAMAGED = 1u << 2,
	SEEN_REALLY = 1u << 3,
	SEEN_CASH = 1u << 4,
	SEEN_REPULSORS = 1u << 5,
	SEEN_CREDITS0 = 1u << 6, // five bits from here
	SEEN_HEIGHTVAR = 1u << 11,
	SEEN_SUPPLYBORDER = 1u << 12,
	SEEN_LINEBUILD = 1u << 13,
	SEEN_GRAVITY = 1u << 14,
	SEEN_RUBBLE = 1u << 15,
	SEEN_VSTRUCT = 1u << 16,
	SEEN_VUNIT = 1u << 17,
	SEEN_CAMOFILTER = 1u << 18, // lane STEALTH-1: the five invisibility rows
	SEEN_REINVIS = 1u << 19,
	SEEN_OPMIN = 1u << 20,
	SEEN_OPMAX = 1u << 21,
	SEEN_OPCYCLE = 1u << 22,
	SEEN_REPULSED = 1u << 23, // lane MODULES-3: AIData RepulsedDistance
	SEEN_BUILDERMOVE = 1u << 24, // lane BUILD-3: GameData BuilderMoveFromNewStructureDistance
	SEEN_SELL = 1u << 25, // lane FACT-A: GameData SellPercentage
	SEEN_GUARD_CHASE = 1u << 26,  // lane PLAY-4: the guard machine's AIData durations
	SEEN_GUARD_SCAN = 1u << 27,
	SEEN_GUARD_RETURN = 1u << 28,
	SEEN_REPAIR_DELAY = 1u << 29,
	SEEN_BUILDERFADE_OUT = 1u << 30, // lane PORTERFOG-1: GameData BuilderFadeOutTime / BuilderFadeInTime
	SEEN_BUILDERFADE_IN = 1u << 31
};

struct BlockState
{
	GameLogicSettings values;
	// lane PORT-39: the entry an `SideInfo` block is parsed into before the settings take it (see parseSideInfoBlock)
	GameLogicSettings::AISideInfo sideInfoScratch;
	unsigned seen = 0;
	unsigned blocks = 0; ///< bit 0 GameData, 1 AIData, 2 MultiplayerSettings: which blocks were read
	bool minDistFromEdgeOfMapForBuildSeen = false; // PORT-12: the seen mask already uses all 32 bits
	bool maxCastleRadiusSeen = false;              // lane BUILDCLEAR-1
	bool weaponBonusSeen = false;                  // PORT-114: the same reason
	std::set<std::string> unapplied; ///< "Block.Field" of the fields no row of this lane reads
};

// an ObjectFilter row (RW 0x76392F) stored by value behind a shared pointer (the settings are copied around)
void parseFilterPtr(INI *ini, void *instance, void *store, const void *)
{
	ObjectFilter f;
	ParseObjectFilter(ini, instance, &f, nullptr);
	*static_cast<std::shared_ptr<const ObjectFilter> *>(store) = std::make_shared<const ObjectFilter>(std::move(f));
}

template <INIFieldParseProc Proc>
void parseNoting(INI *ini, void *instance, void *store, const void *userData)
{
	Proc(ini, instance, store, nullptr);
	static_cast<BlockState *>(instance)->seen |= (unsigned)(std::uintptr_t)userData;
}

// RotWK's GameData row RW 0xC002B0 calls the real parser RW 0x42ED00 and writes GlobalData +0xA68.
void parseMinDistFromEdgeOfMapForBuild(INI *ini, void *instance, void *store, const void *)
{
	INI::parseReal(ini, instance, store, nullptr);
	static_cast<BlockState *>(instance)->minDistFromEdgeOfMapForBuildSeen = true;
}

// BFME1 TAiDataCtor.cpp / AIPlayer.cpp and RW row 0xC1CCD0 (parseReal
// 0x42ED00) use the same INI key. One parse supplies both edition runtimes;
// duplicate field rows would hide the second runtime's destination.
void parseMaxRecruitRadius(INI *ini, void *instance, void *store, const void *)
{
	INI::parseReal(ini, instance, store, nullptr);
	static_cast<BlockState *>(instance)->values.legacyAI.maxRecruitRadius = *static_cast<float *>(store);
}

// lane BUILDCLEAR-1: GameData MaxCastleRadius, row RW 0xC011C0 (parseReal RW 0x42ED00, GlobalData + 0x1220; BuildAssistant::isLocationClearOfObjects reads it at
// RW 0x796DC3 / 0x796DFB). BFME2 1.06 and RotWK 2.01 both ship `MaxCastleRadius = 130` in data/ini/gamedata.ini.
void parseMaxCastleRadius(INI *ini, void *instance, void *store, const void *)
{
	INI::parseReal(ini, instance, store, nullptr);
	static_cast<BlockState *>(instance)->maxCastleRadiusSeen = true;
}

// PORT-114 (issue fork issue 298): the GameData row WeaponBonus (RW 0xC004D0, parser RW 0x6CB559 = WeaponBonusSet::parseWeaponBonusSetPtr, GlobalData +0xAD0).
// RotWK's parser dereferences the pointer the GlobalData constructor already made (BFME2 ctor 0x002369CB stores the object built by 0x00235A21, every
// entry 1.0) and parses one `<CONDITION> <FIELD> <percent>` entry into it (RW 0x6CA45B). The port's settings have no constructor to hang that allocation
// on, so the set is made on the first line exactly as WeaponTemplate::parseWeaponBonus does it (RW 0x6CB5AB, the same class): with no line the pointer
// stays null, which RW's only reader treats as "no global bonus" (it tests the pointer at RW 0x6CA7CF and skips the add), and an empty set would add
// value - 1.0 = 0.0 to every field anyway (RW 0x6CA434), so the two forms answer alike.
void parseWeaponBonus(INI *ini, void *instance, void *store, const void *)
{
	auto *slot = static_cast<std::shared_ptr<WeaponBonusSet> *>(store);
	if (!*slot)
	{
		*slot = std::make_shared<WeaponBonusSet>();
	}
	(*slot)->parseWeaponBonusSet(ini);
	static_cast<BlockState *>(instance)->weaponBonusSeen = true;
}

// the line without its ; or // comment
std::string withoutComment(const std::string &line)
{
	size_t cut = line.find(';');
	const size_t slashes = line.find("//");
	if (slashes != std::string::npos && (cut == std::string::npos || slashes < cut))
	{
		cut = slashes;
	}
	return cut == std::string::npos ? line : line.substr(0, cut);
}

// lane MODCOMPAT-1: a line opening one of the nested blocks of AIData's SideInfo / SkirmishBuildList / AttackPriority (no `=`, the first token one
// of RotWK's block rows): Structure (BuildListInfo), SkillSet1 .. SkillSet5 (SideInfo), and the blocks themselves when nested
bool opensSubBlock(const std::string &line)
{
	const std::string l = withoutComment(line);
	if (l.find('=') != std::string::npos)
	{
		return false;
	}
	const size_t b = l.find_first_not_of(" \t");
	if (b == std::string::npos)
	{
		return false;
	}
	const size_t e = l.find_first_of(" \t", b);
	const std::string token = l.substr(b, e == std::string::npos ? std::string::npos : e - b);
	for (const char *k : { "Structure", "SkillSet1", "SkillSet2", "SkillSet3", "SkillSet4", "SkillSet5", "SideInfo", "SkirmishBuildList", "AttackPriority" })
	{
		if (AsciiStringUtil::compareNoCase(token, k) == 0)
		{
			return true;
		}
	}
	return false;
}

bool firstTokenIsEnd(const std::string &line)
{
	const std::string l = withoutComment(line);
	const size_t b = l.find_first_not_of(" \t");
	if (b == std::string::npos)
	{
		return false;
	}
	const size_t e = l.find_first_of(" \t=", b);
	return AsciiStringUtil::compareNoCase(l.substr(b, e == std::string::npos ? std::string::npos : e - b), "End") == 0;
}

// the catch-all row (token NULL): userData is the field name. A `Field = value` line is consumed (the rest of the line is not read). A line without
// `=` is a nested block of the block being read (AIData's SideInfo / SkirmishBuildList, with their own Structure / SkillSet sub blocks). Retail reads
// these blocks token by token (ZH AI::parseSkirmishBuildList / BuildListInfo::parseStructure / AI::parseSideInfo through initFromINI; RotWK's AIData
// field names at RW 0x81D3A4 SkirmishBuildList, 0x81D3B8 SideInfo, 0x81D738 .. 0x81D768 SkillSet5 .. 1): every sub block ends at its own End, and
// the indentation means nothing (lane MODCOMPAT-1: Ennorath writes `SkirmishBuildList Rohan` at column 0 with deeper Ends, which the old
// indentation rule read past the AIData block's own End). So the skip counts them: a line whose first token opens one of those sub blocks goes a
// level deeper, an End goes a level up, and the block ends at the End of its own level.
// The skip itself, shared by the catch-all row and by the SideInfo block's own leftover rows (a `Row = value` line is consumed and never opens a level).
void skipNestedBlock(INI *ini, const void *userData)
{
	const std::string header = ini->currentLineText();
	if (withoutComment(header).find('=') != std::string::npos)
	{
		return;
	}
	int depth = 1;
	for (;;)
	{
		const std::string *next = ini->peekNextLine();
		if (!next)
		{
			throw INIException(4, "Missing 'END' token.\n\nError parsing nested block '%s' in file '%s', line %i.\n", static_cast<const char *>(userData), ini->getFilename().c_str(),
				ini->currentSourceLine());
		}
		const std::string line = *next;
		ini->readLine();
		if (firstTokenIsEnd(line))
		{
			if (--depth == 0)
			{
				return;
			}
		}
		else if (opensSubBlock(line))
		{
			++depth;
		}
	}
}

void noteUnapplied(INI *ini, void *instance, void *, const void *userData)
{
	static_cast<BlockState *>(instance)->unapplied.insert(std::string(ini->getCurBlockStart()) + "." + static_cast<const char *>(userData));
	skipNestedBlock(ini, userData);
}

#define SEEN_DATA(bit) ((const void *)(std::uintptr_t)(bit))

// lane TARGET-1, RW 0x7013C2 (the AttackPriority block's Target row): a ThingTemplate name, then an int (RW 0x42EC5E). RW resolves the template there
// (RW 0x73AD1F: "None" -> null, an unknown name -> null with a debug line) and keeps only a found template with a name; the port keeps the name and
// resolves it where the info is built (AttackPriorityStore::getAttackInfo), with the same skip (INFERENCE: the template store is complete by then)
void parseAttackPriorityTarget(INI *ini, void *instance, void *, const void *)
{
	const std::string name = ini->getNextToken();
	int priority = 0;
	INI::parseInt(ini, nullptr, &priority, nullptr);
	static_cast<GameLogicSettings::AttackPriorityDef *>(instance)->targets.emplace_back(name, priority);
}

// the AttackPriority block's field table (RW 0xC1D8EC)
const FieldParse kAttackPriorityFields[] = {
	{ "Default", INI::parseInt, nullptr, (int)offsetof(GameLogicSettings::AttackPriorityDef, defaultPriority) },
	{ "Target", parseAttackPriorityTarget, nullptr, 0 },
	{ nullptr, nullptr, nullptr, 0 }
};

// RW 0x70153B (the AIData row AttackPriority, RW 0xC1CD00): the name; a def of that name (exact compare) has its targets cleared and is parsed again,
// else a new def (Default 1, RW 0x701323) is pushed at the list head
void parseAttackPriorityBlock(INI *ini, void *instance, void *, const void *)
{
	std::vector<GameLogicSettings::AttackPriorityDef> &defs = static_cast<BlockState *>(instance)->values.attackPriorityDefs;
	const std::string name = ini->getNextToken();
	GameLogicSettings::AttackPriorityDef *def = nullptr;
	for (GameLogicSettings::AttackPriorityDef &d : defs)
	{
		if (d.name == name)
		{
			def = &d;
			break;
		}
	}
	if (!def)
	{
		defs.insert(defs.begin(), GameLogicSettings::AttackPriorityDef());
		def = &defs.front();
		def->name = name;
	}
	def->targets.clear(); // RW 0x75E707
	ini->initFromINI(def, kAttackPriorityFields);
}

// lane PORT-39, RW 0x70011F (the AIData row SideInfo, RW 0xC1CCF0): `SideInfo <side>`. A list entry the name matches is parsed into (the `strcmp` walk of
// RW 0x4065AA over `[AIData + 0x18] + 0xF4`, each entry's + 0x1BC next: the name is exact), else a new entry (0x1C0 bytes, ctor RW 0x6FFF8C: Easy 0, Normal 1,
// Hard 2) is pushed at the list head. Then the block's own lines are read against RW 0xC1D7D8 .. 0xC1D7F8: `ResourceGatherersEasy` + 0x8,
// `ResourceGatherersNormal` + 0xC, `ResourceGatherersHard` + 0x10, all parseInt RW 0x42EC5E.
// The block's other rows (RW 0xC1D808 BaseDefenseStructure1, RW 0xC1D818 .. 0xC1D858 SkillSet1 .. 5) are consumed and recorded by name, like the AIData
// catch-all's: retail and retail data may set them, and a block this lane reads must not turn a game's data into a load error. The block itself stays listed
// as `AIData.SideInfo` in the unapplied fields for the same reason (what it carries beyond the three counts is not applied, S-4194).
// The block is parsed into BlockState::sideInfoScratch (a copy of the entry, its three ints at a fixed place in the state, the way RW's table addresses its
// entry's fields) and the entry takes the result: a table row's store is a byte offset from the object the block parser was given, and the entry itself lives
// in the settings' vector, not in that object.
int sideInfoScratchOffset()
{
	static const int offset = [] {
		BlockState probe;
		return (int)((const char *)probe.sideInfoScratch.resourceGatherers - (const char *)&probe);
	}();
	return offset;
}

// The SideInfo block's own leftover rows (BaseDefenseStructure1, SkillSet1 .. 5, a mod's extras): recorded by the block's name too, so the report says
// where in the file they were, and a nested row (`SkillSet1` with `Science = ..` lines and its own End) is skipped to its End like the catch-all's.
void noteSideInfoUnapplied(INI *ini, void *instance, void *, const void *userData)
{
	static_cast<BlockState *>(instance)->unapplied.insert(std::string(ini->getCurBlockStart()) + ".SideInfo." + static_cast<const char *>(userData));
	skipNestedBlock(ini, userData);
}

void parseSideInfoBlock(INI *ini, void *instance, void *, const void *)
{
	BlockState *state = static_cast<BlockState *>(instance);
	state->unapplied.insert(std::string(ini->getCurBlockStart()) + ".SideInfo");
	std::vector<GameLogicSettings::AISideInfo> &list = state->values.sideInfos;
	const std::string name = ini->getNextToken();
	GameLogicSettings::AISideInfo *info = nullptr;
	for (GameLogicSettings::AISideInfo &i : list)
	{
		if (i.side == name)
		{
			info = &i;
			break;
		}
	}
	if (!info)
	{
		list.insert(list.begin(), GameLogicSettings::AISideInfo());
		info = &list.front();
		info->side = name;
	}
	// a re-parsed block keeps the rows the earlier one set (RW parses into the entry it found)
	state->sideInfoScratch = *info;
	const int base = sideInfoScratchOffset();
	FieldParse rows[] = {
		{ "ResourceGatherersEasy", INI::parseInt, nullptr, base },                          // row RW 0xC1D7D8, entry + 0x8
		{ "ResourceGatherersNormal", INI::parseInt, nullptr, base + (int)sizeof(int) },      // row RW 0xC1D7E8, entry + 0xC
		{ "ResourceGatherersHard", INI::parseInt, nullptr, base + (int)(2 * sizeof(int)) },  // row RW 0xC1D7F8, entry + 0x10
		{ nullptr, noteSideInfoUnapplied, nullptr, 0 }
	};
	ini->initFromINI(state, rows);
	info->resourceGatherers[0] = state->sideInfoScratch.resourceGatherers[0];
	info->resourceGatherers[1] = state->sideInfoScratch.resourceGatherers[1];
	info->resourceGatherers[2] = state->sideInfoScratch.resourceGatherers[2];
}

const FieldParse kGameDataFields[] = {
	{ "TimeAfterDamageUntilRepairAllowed", parseNoting<INI::parseUnsignedInt>, SEEN_DATA(SEEN_REPAIR_DELAY), (int)offsetof(BlockState, values.timeAfterDamageUntilRepairAllowed) },
	{ "ForceModelsToFollowTimeOfDay", parseNoting<INI::parseBool>, SEEN_DATA(SEEN_TOD), (int)offsetof(BlockState, values.forceModelsToFollowTimeOfDay) },
	{ "ForceModelsToFollowWeather", parseNoting<INI::parseBool>, SEEN_DATA(SEEN_WEATHER), (int)offsetof(BlockState, values.forceModelsToFollowWeather) },
	{ "UnitDamagedThreshold", parseNoting<INI::parseReal>, SEEN_DATA(SEEN_DAMAGED), (int)offsetof(BlockState, values.unitDamagedThreshold) },
	{ "UnitReallyDamagedThreshold", parseNoting<INI::parseReal>, SEEN_DATA(SEEN_REALLY), (int)offsetof(BlockState, values.unitReallyDamagedThreshold) },
	{ "DefaultStartingCash", parseNoting<INI::parseUnsignedInt>, SEEN_DATA(SEEN_CASH), (int)offsetof(BlockState, values.defaultStartingCash) },
	// lane BUILD-1 / PORT-12: the building placement rules. RW 0xC002C0 (parseReal RW 0x42ED00) writes SupplyBuildBorder to GlobalData +0xA6C;
	// MinDistFromEdgeOfMapForBuild is row RW 0xC002B0 (parseReal RW 0x42ED00), GlobalData +0xA68; BuildAssistant reads it at RW 0x794BF2.
	// The row is not an edition difference: clean BFME2 1.06 carries it at BFME2 0x00BE924C (its name pointer at 0x00BE9250, the same +4 slot), and its
	// data/ini/gamedata.ini (ini.big) reads MinDistFromEdgeOfMapForBuild = 30.0 as RotWK 2.01 does (_patch201ini.big).
	{ "AllowedHeightVariationForBuilding", parseNoting<INI::parseReal>, SEEN_DATA(SEEN_HEIGHTVAR), (int)offsetof(BlockState, values.allowedHeightVariationForBuilding) },
	{ "SupplyBuildBorder", parseNoting<INI::parseReal>, SEEN_DATA(SEEN_SUPPLYBORDER), (int)offsetof(BlockState, values.supplyBuildBorder) },
	{ "MinDistFromEdgeOfMapForBuild", parseMinDistFromEdgeOfMapForBuild, nullptr, (int)offsetof(BlockState, values.minDistFromEdgeOfMapForBuild) },
	{ "MaxLineBuildObjects", parseNoting<INI::parseInt>, SEEN_DATA(SEEN_LINEBUILD), (int)offsetof(BlockState, values.maxLineBuildObjects) },
	{ "MaxCastleRadius", parseMaxCastleRadius, nullptr, (int)offsetof(BlockState, values.maxCastleRadius) },
	// lane BUILD-3: BuilderMoveFromNewStructureDistance (row RW 0xC010D0, parseReal, GlobalData + 0x11E4): the walk of a porter out of the structure it built (RW 0x88D6AE)
	{ "BuilderMoveFromNewStructureDistance", parseNoting<INI::parseReal>, SEEN_DATA(SEEN_BUILDERMOVE), (int)offsetof(BlockState, values.builderMoveFromNewStructureDistance) },
	// lane PORTERFOG-1: BuilderFadeOutTime / BuilderFadeInTime (BFME2 decomp GlobalData.cpp:1199-1200: parseDurationUnsignedInt, GlobalData + 0x11DC / + 0x11E0): the porter's
	// drawable fades out when its work starts (RW 0x88DDC1) and in when it comes out (RW 0x88D6CE); client values, not hashed
	{ "BuilderFadeOutTime", parseNoting<INI::parseDurationUnsignedInt>, SEEN_DATA(SEEN_BUILDERFADE_OUT), (int)offsetof(BlockState, values.builderFadeOutFrames) },
	{ "BuilderFadeInTime", parseNoting<INI::parseDurationUnsignedInt>, SEEN_DATA(SEEN_BUILDERFADE_IN), (int)offsetof(BlockState, values.builderFadeInFrames) },
	// lane FACT-A: SellPercentage (row RW 0xC00690, parsePercentToReal RW 0x42EEFA, GlobalData + 0xB94): the share of the price a sold structure pays back (RW 0x794729)
	{ "SellPercentage", parseNoting<INI::parsePercentToReal>, SEEN_DATA(SEEN_SELL), (int)offsetof(BlockState, values.sellPercentage) },
	// lane COMBAT-2: Gravity (RW GlobalData + 0xC4, row RW 0xBFF9C0, parseAccelerationReal RW 0x73A4DC: value * k * k per frame^2) and DefaultStructureRubbleHeight (RW + 0xAE4,
	// row RW 0xC004E0, parseReal): the structure collapse (StructureCollapseUpdate) and the rubble state of a structure body read them
	{ "Gravity", parseNoting<INI::parseAccelerationReal>, SEEN_DATA(SEEN_GRAVITY), (int)offsetof(BlockState, values.gravity) },
	{ "DefaultStructureRubbleHeight", parseNoting<INI::parseReal>, SEEN_DATA(SEEN_RUBBLE), (int)offsetof(BlockState, values.defaultStructureRubbleHeight) },
	// lane COMBAT-2: the victory rules' filters (RW rows 0xC00C50 / 0xC00C60, offsets 0xEBC / 0xEC0, parser RW 0x76392F) and the seconds before the base check starts (row 0xC00EF0, + 0x110C)
	{ "VictoryConditionStructureObjectFilter", parseNoting<parseFilterPtr>, SEEN_DATA(SEEN_VSTRUCT), (int)offsetof(BlockState, values.victoryStructureFilter) },
	{ "VictoryConditionUnitObjectFilter", parseNoting<parseFilterPtr>, SEEN_DATA(SEEN_VUNIT), (int)offsetof(BlockState, values.victoryUnitFilter) },
	{ "SecondsBeforeBaseCheckActive", parseNoting<INI::parseReal>, 0, (int)offsetof(BlockState, values.secondsBeforeBaseCheckActive) },
	// lane END-1: ObjectsThatScore (row RW 0xC00F00, + 0x1168) and the ScoreKeeper multipliers (rows RW 0xC00F10 .. 0xC01040 in this order, all parseReal RW 0x42ED00)
	{ "ObjectsThatScore", parseFilterPtr, nullptr, (int)offsetof(BlockState, values.objectsThatScore) },
	{ "ScoreKeeper_UnitsBuiltMultiplier", INI::parseReal, nullptr, (int)offsetof(BlockState, values.score.unitsBuilt) }, // + 0x116C
	{ "ScoreKeeper_UnitsDestroyedMultiplier", INI::parseReal, nullptr, (int)offsetof(BlockState, values.score.unitsDestroyed) }, // + 0x1170
	{ "ScoreKeeper_StructuresBuiltMultiplier", INI::parseReal, nullptr, (int)offsetof(BlockState, values.score.structuresBuilt) }, // + 0x1174
	{ "ScoreKeeper_StructuresDestroyedMultiplier", INI::parseReal, nullptr, (int)offsetof(BlockState, values.score.structuresDestroyed) }, // + 0x1178
	{ "ScoreKeeper_HeroesVettedMultiplier", INI::parseReal, nullptr, (int)offsetof(BlockState, values.score.heroesVetted) }, // + 0x117C
	{ "ScoreKeeper_UnitsVettedMultiplier", INI::parseReal, nullptr, (int)offsetof(BlockState, values.score.unitsVetted) }, // + 0x1180
	{ "ScoreKeeper_ObjectivesCompletedMultiplier", INI::parseReal, nullptr, (int)offsetof(BlockState, values.score.objectivesCompleted) }, // + 0x1184
	{ "ScoreKeeper_SuppliesCollectedMultiplier", INI::parseReal, nullptr, (int)offsetof(BlockState, values.score.suppliesCollected) }, // + 0x1188
	{ "ScoreKeeper_PowerPointsMultiplier", INI::parseReal, nullptr, (int)offsetof(BlockState, values.score.powerPoints) }, // + 0x118C
	{ "ScoreKeeper_RegionCommandPointsMultiplier", INI::parseReal, nullptr, (int)offsetof(BlockState, values.score.regionCommandPoints) }, // + 0x1190
	{ "ScoreKeeper_RegionResourcesMultiplier", INI::parseReal, nullptr, (int)offsetof(BlockState, values.score.regionResources) }, // + 0x1194
	{ "ScoreKeeper_RegionPowerPointsMultiplier", INI::parseReal, nullptr, (int)offsetof(BlockState, values.score.regionPowerPoints) }, // + 0x1198
	{ "ScoreKeeper_SkillPointsMultiplier", INI::parseReal, nullptr, (int)offsetof(BlockState, values.score.skillPoints) }, // + 0x11B4
	{ "ScoreKeeper_PlayerEliminatedMultiplier", INI::parseReal, nullptr, (int)offsetof(BlockState, values.score.playerEliminated) }, // + 0x11B8
	{ "ScoreKeeper_TimeTakenMultiplier", INI::parseReal, nullptr, (int)offsetof(BlockState, values.score.timeTakenMultiplier) }, // + 0x119C
	{ "ScoreKeeper_TimeTakenMaximumScore", INI::parseReal, nullptr, (int)offsetof(BlockState, values.score.timeTakenMaximumScore) }, // + 0x11A0
	{ "ScoreKeeper_TimeTakenMinimumScore", INI::parseReal, nullptr, (int)offsetof(BlockState, values.score.timeTakenMinimumScore) }, // + 0x11A4
	{ "ScoreKeeper_TotalVictoryRequiredScore", INI::parseReal, nullptr, (int)offsetof(BlockState, values.score.totalVictoryRequiredScore) }, // + 0x11A8
	{ "ScoreKeeper_NormalVictoryRequiredScore", INI::parseReal, nullptr, (int)offsetof(BlockState, values.score.normalVictoryRequiredScore) }, // + 0x11AC
	{ "ScoreKeeper_NormalVictoryRequiredObjectivesPercentage", INI::parseReal, nullptr, (int)offsetof(BlockState, values.score.normalVictoryRequiredObjectivesPercentage) }, // + 0x11B0
	// lane RENDER-2: StandardPublicBone (row RW 0xC006D0, parseAsciiStringVectorAppend RW 0x42E59E, + 0xBA8): the pristine bone set of every model (RW 0x4BD9A7)
	{ "StandardPublicBone", INI::parseAsciiStringVectorAppend, nullptr, (int)offsetof(BlockState, values.standardPublicBones) },
	// lane SPELL-2: SpecialPowerViewObject (row RW 0xC006C0, parseAsciiString RW 0x42EE5E, + 0xBA4): the reveal object of RW 0x896FD9
	{ "SpecialPowerViewObject", INI::parseAsciiString, nullptr, (int)offsetof(BlockState, values.specialPowerViewObject) },
	// lane NUGGET-1: GenericDamageFieldName (row RW 0xBFF5D0, parseAsciiString RW 0x42EE5E, + 0x14): DamageFieldNugget's object (RW 0x90F600)
	{ "GenericDamageFieldName", INI::parseAsciiString, nullptr, (int)offsetof(BlockState, values.genericDamageFieldName) },
	// lane OWNERFIX-1: DefaultUnitHealingBuffFxList (row RW 0xBFF8C0, parseAsciiString RW 0x42EE5E, + 0x9DC): the healing glow of a healed unit (ActiveBody)
	{ "DefaultUnitHealingBuffFxList", INI::parseAsciiString, nullptr, (int)offsetof(BlockState, values.defaultUnitHealingBuffFxList) },
	// lane STEALTH-1: the invisibility rows (RW 0xC00C30 CamouflageDetectorObjectFilter + 0xEB4, RW 0xC01070 ReinvisibityDelay + 0x11CC, RW 0xC01080 / 0xC01090
	// InvisibilityOpacityMin / Max + 0x11D0 / + 0x11D4, RW 0xC010A0 InvisibilityOpacityCycleFrames + 0x11D8)
	{ "CamouflageDetectorObjectFilter", parseNoting<parseFilterPtr>, SEEN_DATA(SEEN_CAMOFILTER), (int)offsetof(BlockState, values.camouflageDetectorFilter) },
	{ "ReinvisibityDelay", parseNoting<INI::parseDurationUnsignedInt>, SEEN_DATA(SEEN_REINVIS), (int)offsetof(BlockState, values.reinvisibilityDelay) },
	{ "InvisibilityOpacityMin", parseNoting<INI::parseReal>, SEEN_DATA(SEEN_OPMIN), (int)offsetof(BlockState, values.invisibilityOpacityMin) },
	{ "InvisibilityOpacityMax", parseNoting<INI::parseReal>, SEEN_DATA(SEEN_OPMAX), (int)offsetof(BlockState, values.invisibilityOpacityMax) },
	{ "InvisibilityOpacityCycleFrames", parseNoting<INI::parseUnsignedInt>, SEEN_DATA(SEEN_OPCYCLE), (int)offsetof(BlockState, values.invisibilityOpacityCycleFrames) },
	// lane LOS-1: RW 0xC01060 (parseReal RW 0x42ED00, + 0x11C4; optional, the constructor's 40.0f stands otherwise)
	{ "ClampedLOSHeightForCastleStructures", parseNoting<INI::parseReal>, 0, (int)offsetof(BlockState, values.clampedLOSHeightForCastleStructures) },
	// lane GARRISON-1: the garrison rows (RW 0xC011D0 / 0xC011F0 / 0xC01200; optional, the GlobalData constructor's defaults stand otherwise)
	{ "GarrisonedRangeMultiplier", parseNoting<INI::parseReal>, 0, (int)offsetof(BlockState, values.garrisonedRangeMultiplier) },
	{ "MaxNumMembersToForceToImmediatelyEnter", parseNoting<INI::parseUnsignedInt>, 0, (int)offsetof(BlockState, values.maxNumMembersToForceToImmediatelyEnter) },
	{ "WaitToForceMemberToEnterDelay", parseNoting<INI::parseUnsignedInt>, 0, (int)offsetof(BlockState, values.waitToForceMemberToEnterDelay) },
	// lane GARRISON-2: RW 0xC00360 (parseInt RW 0x42EC5E, + 0xA98)
	{ "MaxTunnelCapacity", parseNoting<INI::parseInt>, 0, (int)offsetof(BlockState, values.maxTunnelCapacity) },
	// lane BACKLOG-8 r2: GroupMoveClickToGatherAreaFactor (row RW 0xC00600, parseReal RW 0x42ED00, GameData + 0xB60)
	{ "GroupMoveClickToGatherAreaFactor", parseNoting<INI::parseReal>, 0, (int)offsetof(BlockState, values.groupMoveClickToGatherAreaFactor) },
	// lane OCCLUDE-1: the behind-building marker (rows RW 0xBFF830 / 0xBFF9E0 / 0xBFFFE0; optional, the GlobalData constructor's defaults stand otherwise)
	{ "UseBehindBuildingMarker", parseNoting<INI::parseBool>, 0, (int)offsetof(BlockState, values.useBehindBuildingMarker) },
	{ "DefaultOcclusionDelay", parseNoting<INI::parseDurationUnsignedInt>, 0, (int)offsetof(BlockState, values.defaultOcclusionDelay) },
	{ "OccludedColorLuminanceScale", parseNoting<INI::parseReal>, 0, (int)offsetof(BlockState, values.occludedColorLuminanceScale) },
	// PORT-114 (issue fork issue 298): GameData WeaponBonus, row RW 0xC004D0 (parser RW 0x6CB559, GlobalData +0xAD0), the global weapon bonus set the object's
	// computeBonus adds (RW 0x6CA7AC -> 0x6CA7CF load, 0x6CA4B5 / 0x6CA434 add)
	{ "WeaponBonus", parseWeaponBonus, nullptr, (int)offsetof(BlockState, values.globalWeaponBonusSet) },
	{ nullptr, noteUnapplied, nullptr, 0 }
};
const FieldParse kAIDataFields[] = {
	// BFME1 TAiData's legacy production rows (TAiDataCtor.cpp / AIPlayer.cpp).
	// Read in every edition; only the BFME1 AI variant consumes/hashes them.
	{ "TeamSeconds", INI::parseReal, nullptr, (int)offsetof(BlockState, values.legacyAI.teamSeconds) },
	{ "Wealthy", INI::parseUnsignedInt, nullptr, (int)offsetof(BlockState, values.legacyAI.wealthy) },
	{ "Poor", INI::parseUnsignedInt, nullptr, (int)offsetof(BlockState, values.legacyAI.poor) },
	{ "TeamsWealthyRate", INI::parseReal, nullptr, (int)offsetof(BlockState, values.legacyAI.wealthyRate) },
	{ "TeamsPoorRate", INI::parseReal, nullptr, (int)offsetof(BlockState, values.legacyAI.poorRate) },
	{ "TeamResourcesToStart", INI::parseReal, nullptr, (int)offsetof(BlockState, values.legacyAI.resourcesToStart) },
	{ "EnableRepulsors", parseNoting<INI::parseBool>, SEEN_DATA(SEEN_REPULSORS), (int)offsetof(BlockState, values.enableRepulsors) },
	// lane MODULES-3: RepulsedDistance (row RW 0x81CC40, parseReal RW 0x42ED00, AIData + 0x60): the safe path's distance beyond the vision range (RW 0x668E94)
	{ "RepulsedDistance", parseNoting<INI::parseReal>, SEEN_DATA(SEEN_REPULSED), (int)offsetof(BlockState, values.repulsedDistance) },
	// lane PLAY-4: the guard rows (RW 0xC1CC00 / 0xC1CC10 / 0xC1CC20 parseDurationUnsignedInt RW 0x73A429; RW 0xC1CC60 / 0xC1CC70 parseReal RW 0x42ED00)
	{ "GuardChaseUnitsDuration", parseNoting<INI::parseDurationUnsignedInt>, SEEN_DATA(SEEN_GUARD_CHASE), (int)offsetof(BlockState, values.guardChaseUnitsFrames) },
	{ "GuardEnemyScanRate", parseNoting<INI::parseDurationUnsignedInt>, SEEN_DATA(SEEN_GUARD_SCAN), (int)offsetof(BlockState, values.guardEnemyScanRate) },
	{ "GuardEnemyReturnScanRate", parseNoting<INI::parseDurationUnsignedInt>, SEEN_DATA(SEEN_GUARD_RETURN), (int)offsetof(BlockState, values.guardEnemyReturnScanRate) },
	{ "AlertRangeModifier", parseNoting<INI::parseReal>, 0, (int)offsetof(BlockState, values.alertRangeModifier) },
	{ "AggressiveRangeModifier", parseNoting<INI::parseReal>, 0, (int)offsetof(BlockState, values.aggressiveRangeModifier) },
	// lane BACKLOG-8: the formation rows (RW 0xC1CDF0 / 0xC1CE00 / 0xC1CE10 parseReal RW 0x42ED00; RW 0xC1CE20 parseInt RW 0x42EC5E)
	{ "FormationColumnWidth", parseNoting<INI::parseReal>, 0, (int)offsetof(BlockState, values.formationColumnWidth) },
	{ "FormationRowDepth", parseNoting<INI::parseReal>, 0, (int)offsetof(BlockState, values.formationRowDepth) },
	{ "FormationSquadSpacing", parseNoting<INI::parseReal>, 0, (int)offsetof(BlockState, values.formationSquadSpacing) },
	{ "FormationColumns", parseNoting<INI::parseInt>, 0, (int)offsetof(BlockState, values.formationColumns) },
	// lane BACKLOG-8 r2: the march rows (RW 0xC1CD20 / 0xC1CD30 / 0xC1CE30 parseReal RW 0x42ED00; RW 0xC1CEA0 / 0xC1CE90 parseBool RW 0x42E558)
	{ "MinDistanceForGroup", parseNoting<INI::parseReal>, 0, (int)offsetof(BlockState, values.minDistanceForGroup) },
	{ "FormationEnemyDistance", parseNoting<INI::parseReal>, 0, (int)offsetof(BlockState, values.formationEnemyDistance) },
	{ "NarrowPassageScale", parseNoting<INI::parseReal>, 0, (int)offsetof(BlockState, values.narrowPassageScale) },
	{ "WaitForOthers", parseNoting<INI::parseBool>, 0, (int)offsetof(BlockState, values.waitForOthers) },
	// lane PORT-13: AttackMoveUsesFormations (row RW 0xC1CE50, parseBool RW 0x42E558, AIData + 0xBA): the formation gate of the group's attack-move
	// (AIGroup::groupAttackMoveToPosition, RW 0x774E6B)
	{ "AttackMoveUsesFormations", parseNoting<INI::parseBool>, 0, (int)offsetof(BlockState, values.attackMoveUsesFormations) },
	{ "UseFormations", parseNoting<INI::parseBool>, 0, (int)offsetof(BlockState, values.useFormations) },
	// lane STEALTHFLY1: MinFlightHeight (row RW 0xC1CE60 parseReal RW 0x42ED00, AIData + 0xB0): the aerial path's ground floor (RW 0x777ED7)
	{ "MinFlightHeight", parseNoting<INI::parseReal>, 0, (int)offsetof(BlockState, values.minFlightHeight) },
	// lane TARGET-1: the target search's rows (RW 0xC1CB60 ForceIdleMSEC parseDurationUnsignedInt + 0x14; AttackPriorityDistanceModifier parseReal + 0x54;
	// AttackUsesLineOfSight / AttackIgnoreInsignificantBuildings parseBool + 0x67 / + 0x68; ArtilleryMaxFriendlyFire parsePercentToReal + 0xF0; AttackPriority
	// RW 0x70153B, row RW 0xC1CD00)
	{ "ForceIdleMSEC", parseNoting<INI::parseDurationUnsignedInt>, 0, (int)offsetof(BlockState, values.forceIdleFrames) },
	{ "AttackPriorityDistanceModifier", parseNoting<INI::parseReal>, 0, (int)offsetof(BlockState, values.attackPriorityDistanceModifier) },
	{ "AttackUsesLineOfSight", parseNoting<INI::parseBool>, 0, (int)offsetof(BlockState, values.attackUsesLineOfSight) },
	{ "AttackIgnoreInsignificantBuildings", parseNoting<INI::parseBool>, 0, (int)offsetof(BlockState, values.attackIgnoreInsignificantBuildings) },
	{ "ArtilleryMaxFriendlyFire", parseNoting<INI::parsePercentToReal>, 0, (int)offsetof(BlockState, values.artilleryMaxFriendlyFire) },
	{ "AttackPriority", parseAttackPriorityBlock, nullptr, 0 },
	// lane PORT-39: the side info block (row RW 0xC1CCF0, parser RW 0x70011F): before the catch-all, so `AIData.SideInfo` is no longer merely skipped
	{ "SideInfo", parseSideInfoBlock, nullptr, 0 },
	// lane AIDATA-1: ChaseFromBehindLimit (row RW 0xC1CEF0, + 0xD0) and SkirmishGroupFudgeDistance (row RW 0xC1CC30, + 0x58), parseReal RW 0x42ED00
	{ "ChaseFromBehindLimit", parseNoting<INI::parseReal>, 0, (int)offsetof(BlockState, values.chaseFromBehindLimit) },
	{ "SkirmishGroupFudgeDistance", parseNoting<INI::parseReal>, 0, (int)offsetof(BlockState, values.skirmishGroupFudgeDistance) },
	// lane PORT-40: MaxRecruitRadius (row RW 0xC1CCD0, parseReal RW 0x42ED00, AIData + 0x5C): the recruit radius of TEAM_RECRUIT_UNITS (RW 0x7C2BFB
	// -> RW 0x7A491C) and of the AI player's own team building (RW 0x8F8E2C -> RW 0x7A41D4, not ported)
	{ "MaxRecruitRadius", parseMaxRecruitRadius, nullptr, (int)offsetof(BlockState, values.maxRecruitRadius) },
	// lane AIDATA-1: the pathfinder's rows (were PathfindConfigLoader's text scan): RW 0xC1CDD0 WadeWaterDepth + 0x98, 0xC1CDE0 DeepWaterDepth + 0x9C,
	// 0xC1CDB0 MeleeApproachTolerance + 0x90, 0xC1CDC0 MeleeApproachDist + 0x94, 0xC1CF00 CastleSiegeStandBackDistance + 0xD4 (parseReal RW 0x42ED00);
	// 0xC1CE40 HordesWaitForHordes + 0xB9 (parseBool RW 0x42E558)
	{ "WadeWaterDepth", parseNoting<INI::parseReal>, 0, (int)offsetof(BlockState, values.wadeWaterDepth) },
	{ "DeepWaterDepth", parseNoting<INI::parseReal>, 0, (int)offsetof(BlockState, values.deepWaterDepth) },
	{ "MeleeApproachTolerance", parseNoting<INI::parseReal>, 0, (int)offsetof(BlockState, values.meleeApproachTolerance) },
	{ "MeleeAcquireLimitDist", parseNoting<INI::parseReal>, 0, (int)offsetof(BlockState, values.bfme1MeleeAcquireLimitDist) },
	{ "MeleeApproachDist", parseNoting<INI::parseReal>, 0, (int)offsetof(BlockState, values.meleeApproachDist) },
	{ "CastleSiegeStandBackDistance", parseNoting<INI::parseReal>, 0, (int)offsetof(BlockState, values.castleSiegeStandBackDistance) },
	{ "HordesWaitForHordes", parseNoting<INI::parseBool>, 0, (int)offsetof(BlockState, values.hordesWaitForHordes) },
	// ForceHordesToLowLOD (row RW 0xC1CE70, parseBool RW 0x42E558, AIData + 0xBB) and low-LOD trees (rows RW 0xC1CF50 UseLowLODTrees + 0xD8,
	// RW 0xC1CF70..0xC1CF90 LowLodTreeName / NoGrab / NoHarvest + 0xDC..+0xE4 parseAsciiString, RW 0xC1CFA0 LowLodTreeScale + 0xE8 parseReal)
	{ "ForceHordesToLowLOD", parseNoting<INI::parseBool>, 0, (int)offsetof(BlockState, values.forceHordesToLowLOD) },
	{ "UseLowLODTrees", parseNoting<INI::parseBool>, 0, (int)offsetof(BlockState, values.useLowLODTrees) },
	{ "LowLodTreeName", parseNoting<INI::parseAsciiString>, 0, (int)offsetof(BlockState, values.lowLodTreeName) },
	{ "LowLodTreeNameNoGrab", parseNoting<INI::parseAsciiString>, 0, (int)offsetof(BlockState, values.lowLodTreeNameNoGrab) },
	{ "LowLodTreeNameNoHarvest", parseNoting<INI::parseAsciiString>, 0, (int)offsetof(BlockState, values.lowLodTreeNameNoHarvest) },
	{ "LowLodTreeScale", parseNoting<INI::parseReal>, 0, (int)offsetof(BlockState, values.lowLodTreeScale) },
	{ nullptr, noteUnapplied, nullptr, 0 }
};
const FieldParse kMultiplayerFields[] = {
	{ "InitialCreditsVeryLow", parseNoting<INI::parseUnsignedInt>, SEEN_DATA(SEEN_CREDITS0 << 0), (int)offsetof(BlockState, values.initialCredits[0]) },
	{ "InitialCreditsLow", parseNoting<INI::parseUnsignedInt>, SEEN_DATA(SEEN_CREDITS0 << 1), (int)offsetof(BlockState, values.initialCredits[1]) },
	{ "InitialCreditsMedium", parseNoting<INI::parseUnsignedInt>, SEEN_DATA(SEEN_CREDITS0 << 2), (int)offsetof(BlockState, values.initialCredits[2]) },
	{ "InitialCreditsHigh", parseNoting<INI::parseUnsignedInt>, SEEN_DATA(SEEN_CREDITS0 << 3), (int)offsetof(BlockState, values.initialCredits[3]) },
	{ "InitialCreditsVeryHigh", parseNoting<INI::parseUnsignedInt>, SEEN_DATA(SEEN_CREDITS0 << 4), (int)offsetof(BlockState, values.initialCredits[4]) },
	// lane CHAT-1: MaxBeaconsPerPlayer (the MultiplayerSettings row of table RW 0xC2F768, parseInt RW 0x42EC5E, + 0x18; read by RW 0x77C6C6 / 0x81F8D8)
	{ "MaxBeaconsPerPlayer", INI::parseInt, nullptr, (int)offsetof(BlockState, values.maxBeaconsPerPlayer) },
	{ nullptr, noteUnapplied, nullptr, 0 }
};

// `MultiplayerColor <Name>` (ZH MultiplayerSettings.cpp MultiplayerColorDefinition, field table: RotWK RW 0xC2F640 ff: TooltipName parseAsciiString RW 0x42EE5E,
// RGBColor / RGBNightColor / LivingWorldColor / LivingWorldBannerColor parseRGBColor RW 0x42EF99 (floats scaled by 1/255), AvailableInWotR parseBool RW 0x42E558; the
// row ORDER of the binary is the order of the fields in the block). The 8-bit colour is (int)(float * 255) of the parsed float: for every value 0..255 that
// round trip is exact in 24-bit precision (checked in test_logic_settings.cpp), so the integer the file wrote is the colour.
struct ColorBlock
{
	std::string tooltip;
	RGBColor rgb{ 0, 0, 0 }, night{ 0, 0, 0 }, livingWorld{ 0, 0, 0 }, banner{ 0, 0, 0 };
	bool wotr = true;
};
const FieldParse kColorFields[] = {
	{ "TooltipName", INI::parseAsciiString, nullptr, (int)offsetof(ColorBlock, tooltip) },
	{ "RGBColor", INI::parseRGBColor, nullptr, (int)offsetof(ColorBlock, rgb) },
	{ "RGBNightColor", INI::parseRGBColor, nullptr, (int)offsetof(ColorBlock, night) },
	{ "LivingWorldColor", INI::parseRGBColor, nullptr, (int)offsetof(ColorBlock, livingWorld) },
	{ "LivingWorldBannerColor", INI::parseRGBColor, nullptr, (int)offsetof(ColorBlock, banner) },
	{ "AvailableInWotR", INI::parseBool, nullptr, (int)offsetof(ColorBlock, wotr) },
	{ nullptr, nullptr, nullptr, 0 }
};
std::uint32_t packRgb(const RGBColor &c)
{
	return SimMath::packRgb8(c.red, c.green, c.blue); // (int)(channel * 255.0f) per channel, through the facade
}

// One load: an INI environment of its own (a fresh macro table: gamedata.ini defines its own #defines), the three real blocks, the
// recording stubs for every other block keyword, and the running BlockState.
class Load
{
public:
	// `aiDataOnly` (a map's map.ini / solo.ini): AIData is the one real block, every other keyword a recording stub
	Load(ArchiveFileSystem *fs, const GameLogicSettings &start, bool aiDataOnly = false)
	{
		m_env.fileSystem = fs;
		m_state.values = start;
		if (aiDataOnly)
		{
			// recording stubs only: the world's own map.ini pass parses the Weapon / Locomotor / Armor / DamageFX / FX blocks into their stores, a second
			// parse here would apply them again
			RegisterRecordingBlockStubs(m_env.blocks, m_recorder, { "AIData" }, StubExtent::LenientAfterEnd, false);
			reg("AIData", kAIDataFields, 2u);
			return;
		}
		RegisterRecordingBlockStubs(m_env.blocks, m_recorder, { "GameData", "AIData", "MultiplayerSettings", "MultiplayerColor" }, StubExtent::LenientAfterEnd);
		reg("GameData", kGameDataFields, 1u);
		reg("AIData", kAIDataFields, 2u);
		reg("MultiplayerSettings", kMultiplayerFields, 4u);
		m_env.blocks.registerBlock("MultiplayerColor", [this](INI *ini) {
			ColorBlock block;
			GameLogicSettings::MultiplayerColorDef def;
			def.name = ini->getNextToken();
			ini->initFromINI(&block, kColorFields);
			def.rgb = packRgb(block.rgb);
			def.nightRgb = packRgb(block.night);
			def.livingWorldRgb = packRgb(block.livingWorld);
			def.livingWorldBannerRgb = packRgb(block.banner);
			def.tooltipName = block.tooltip;
			def.availableInWotR = block.wotr;
			m_state.values.multiplayerColors.push_back(def);
		});
	}

	// loads one file (INI_LOAD_OVERWRITE: a later block of the same name updates the data); false + *error when it cannot be read or parsed
	bool file(const std::string &path, std::string *error)
	{
		INI ini(m_env);
		try
		{
			ini.load(path, INI_LOAD_OVERWRITE);
		}
		catch (const std::exception &e)
		{
			if (error)
			{
				*error = path + ": " + e.what();
			}
			return false;
		}
		m_files.push_back(path);
		return true;
	}
	bool text(const std::string &name, const std::string &text, std::string *error)
	{
		INI ini(m_env);
		try
		{
			ini.loadMemory(name, std::vector<std::uint8_t>(text.begin(), text.end()), INI_LOAD_OVERWRITE);
		}
		catch (const std::exception &e)
		{
			if (error)
			{
				*error = name + ": " + e.what();
			}
			return false;
		}
		return true;
	}
	bool globalMacros(ArchiveFileSystem &fs, std::string *error)
 {
  // Standalone AIData/map readers need the same global definitions as
  // the subsystem load. Preprocess only: do not apply GameData again.
  const char *file="data\\ini\\gamedata.ini";
  if(!fs.doesFileExist(file))return true;
  try { INI ini(m_env);ini.preprocessFile(file,INI_LOAD_OVERWRITE); }
  catch(const std::exception &e){if(error)*error=std::string(file)+": "+e.what();return false;}
  return true;
 }
	BlockState &state() { return m_state; }
	const std::vector<std::string> &files() const { return m_files; }

private:
	void reg(const char *name, const FieldParse *table, unsigned blockBit)
	{
		m_env.blocks.registerBlock(name, [this, table, blockBit](INI *ini) {
			m_state.blocks |= blockBit;
			ini->getNextTokenOrNull(); // a name after the keyword is not used
			ini->initFromINI(&m_state, table);
		});
	}

	INIEnvironment m_env;
	INIBlockRecorder m_recorder;
	BlockState m_state;
	std::vector<std::string> m_files;
};

// the first of `names` (bit i of `need`) that no block set, "" when all were set
std::string firstMissing(unsigned seen, const std::vector<std::pair<unsigned, const char *>> &need)
{
	for (const auto &n : need)
	{
		if (!(seen & n.first))
		{
			return n.second;
		}
	}
	return std::string();
}

const std::vector<std::pair<unsigned, const char *>> kGameDataNeeds = {
	{ SEEN_TOD, "ForceModelsToFollowTimeOfDay" }, { SEEN_WEATHER, "ForceModelsToFollowWeather" }, { SEEN_DAMAGED, "UnitDamagedThreshold" },
	{ SEEN_REALLY, "UnitReallyDamagedThreshold" }, { SEEN_CASH, "DefaultStartingCash" } };
// lane AIDATA-1: retail's AIData parser (RW 0x7017AA over table RW 0xC1CB20) requires no field: one left out keeps the constructor's value (RW 0x6FFBEF)
const std::vector<std::pair<unsigned, const char *>> kAIDataNeeds = {};
const std::vector<std::pair<unsigned, const char *>> kMultiplayerNeeds = {
	{ SEEN_CREDITS0 << 0, "InitialCreditsVeryLow" }, { SEEN_CREDITS0 << 1, "InitialCreditsLow" }, { SEEN_CREDITS0 << 2, "InitialCreditsMedium" },
	{ SEEN_CREDITS0 << 3, "InitialCreditsHigh" }, { SEEN_CREDITS0 << 4, "InitialCreditsVeryHigh" } };

// copies the values the load produced into `out` and checks that every field `need` names was written by some block
bool finish(Load &l, unsigned blockBit, const char *blockName, const std::vector<std::pair<unsigned, const char *>> &need, const char *what, GameLogicSettings &out, std::string *error)
{
	if (!(l.state().blocks & blockBit))
	{
		if (error)
		{
			*error = std::string(what) + ": no " + blockName + " block";
		}
		return false;
	}
	const std::string miss = firstMissing(l.state().seen, need);
	if (!miss.empty())
	{
		if (error)
		{
			*error = std::string(what) + ": no " + miss;
		}
		return false;
	}
	out = l.state().values;
	// set only, never cleared (review lane PRTRLW, Sol note): GameData fields are additive like retail's INI table, so a later scan that lacks a row (or a
	// separate AIData / MultiplayerSettings scan into the same settings object) keeps what an earlier GameData scan loaded
	if ((l.state().seen & (SEEN_HEIGHTVAR | SEEN_SUPPLYBORDER | SEEN_LINEBUILD)) == (SEEN_HEIGHTVAR | SEEN_SUPPLYBORDER | SEEN_LINEBUILD) &&
		l.state().minDistFromEdgeOfMapForBuildSeen)
	{
		out.buildRulesLoaded = true;
	}
	if (l.state().maxCastleRadiusSeen)
	{
		out.maxCastleRadiusLoaded = true; // lane BUILDCLEAR-1: set only, like the build rules (BFME1's GameData has no such row)
	}
	out.builderMoveLoaded = (l.state().seen & SEEN_BUILDERMOVE) != 0; // lane BUILD-3
	out.builderFadeLoaded = (l.state().seen & (SEEN_BUILDERFADE_OUT | SEEN_BUILDERFADE_IN)) == (SEEN_BUILDERFADE_OUT | SEEN_BUILDERFADE_IN); // lane PORTERFOG-1
	out.repairDamageDelayLoaded = (l.state().seen & SEEN_REPAIR_DELAY) != 0;
	out.weaponBonusLoaded = l.state().weaponBonusSeen; // PORT-114
	out.guardRulesLoaded = (l.state().seen & (SEEN_GUARD_CHASE | SEEN_GUARD_SCAN | SEEN_GUARD_RETURN)) == (SEEN_GUARD_CHASE | SEEN_GUARD_SCAN | SEEN_GUARD_RETURN); // lane PLAY-4
	out.sellPercentageLoaded = (l.state().seen & SEEN_SELL) != 0; // lane FACT-A
	if ((l.state().seen & (SEEN_VSTRUCT | SEEN_VUNIT)) == (SEEN_VSTRUCT | SEEN_VUNIT))
	{
		out.victoryRulesLoaded = true;
	}
	const unsigned invisibility = SEEN_CAMOFILTER | SEEN_REINVIS | SEEN_OPMIN | SEEN_OPMAX | SEEN_OPCYCLE;
	if ((l.state().seen & invisibility) == invisibility)
	{
		out.invisibilityRulesLoaded = true; // lane STEALTH-1
	}
	if ((l.state().seen & (SEEN_GRAVITY | SEEN_RUBBLE)) == (SEEN_GRAVITY | SEEN_RUBBLE))
	{
		out.structureRulesLoaded = true;
	}
	out.unappliedFields.insert(l.state().unapplied.begin(), l.state().unapplied.end());
	return true;
}
} // namespace

bool GameLogicSettingsLoader::scanGameData(const std::string &text, GameLogicSettings &out, std::string *error)
{
	Load l(nullptr, out);
	if (!l.text("gamedata.ini", text, error) || !finish(l, 1u, "GameData", kGameDataNeeds, "gamedata.ini", out, error))
	{
		return false;
	}
	out.bodyThresholdsLoaded = true;
	return true;
}

bool GameLogicSettingsLoader::scanAIData(const std::string &text, GameLogicSettings &out, std::string *error)
{
	Load l(nullptr, out);
	return l.text("default\\aidata.ini", text, error) && finish(l, 2u, "AIData", kAIDataNeeds, "default\\aidata.ini", out, error);
}

namespace
{
bool loadRequired(ArchiveFileSystem &fs, Load &l, const char *file, std::string *error)
{
	if (!fs.doesFileExist(file))
	{
		if (error)
		{
			*error = std::string("file not found in any mounted archive: ") + file;
		}
		return false;
	}
	return l.file(file, error);
}

// TheAI's InitFiles (SubsystemLegendExpansion1.ini `LoadSubsystem TheAI`: Data\INI\Default\AIData.ini, then Data\INI\AIData.ini). The second only overrides
// (retail's is an empty AIData block): INFERENCE, a missing one is skipped like the pathfinder's loader before lane AIDATA-1 did (the legend loader's handling
// of a missing InitFile was not traced)
bool loadAIDataFiles(ArchiveFileSystem &fs, Load &l, std::string *error)
{
	return loadRequired(fs, l, "data\\ini\\default\\aidata.ini", error) && (!fs.doesFileExist("data\\ini\\aidata.ini") || l.file("data\\ini\\aidata.ini", error));
}
} // namespace

bool GameLogicSettingsLoader::loadAIData(ArchiveFileSystem &fs, GameLogicSettings &out, std::string *error)
{
	Load l(&fs, out, true);
	return l.globalMacros(fs,error) && loadAIDataFiles(fs, l, error) && finish(l, 2u, "AIData", kAIDataNeeds, "default\\aidata.ini", out, error);
}

bool GameLogicSettingsLoader::scanMultiplayer(const std::string &text, GameLogicSettings &out, std::string *error)
{
	Load l(nullptr, out);
	l.state().values.multiplayerColors.clear(); // the colour list is what this text defines
	if (!l.text("multiplayer.ini", text, error) || !finish(l, 4u, "MultiplayerSettings", kMultiplayerNeeds, "multiplayer.ini", out, error))
	{
		return false;
	}
	out.startingCashLoaded = true;
	return true;
}

bool GameLogicSettingsLoader::load(ArchiveFileSystem &fs, GameLogicSettings &out, std::string *error)
{
	// the three files through one environment: the macros an earlier file defined are visible to the later ones, like retail's one INI table
	Load l(&fs, out);
	l.state().values.multiplayerColors.clear(); // the colour list is what the files define
	// lane AIDATA-1: AIData from default\\aidata.ini, then aidata.ini (TheAI's two InitFiles)
	if (!loadRequired(fs, l, "data\\ini\\gamedata.ini", error) || !loadAIDataFiles(fs, l, error) || !loadRequired(fs, l, "data\\ini\\multiplayer.ini", error))
	{
		return false;
	}
	if (isBfme1Data(fs) && (l.state().seen & (SEEN_VSTRUCT | SEEN_VUNIT)) != (SEEN_VSTRUCT | SEEN_VUNIT))
	{
		// BFME1's GameData has no victory filter rows (BFME2 made the rule data; BFME1 decides in code). INFERENCE (docs/BFME1.md): a player
		// still has a base while it has a STRUCTURE that is not IGNORE_FOR_VICTORY, and an army while it has a unit that is not a DOZER; the
		// compiled BFME1 rule (VictoryConditions, not in Open-BFME-1) was not decoded
		static const char *const kBfme1Victory = "GameData\n"
			"  VictoryConditionStructureObjectFilter = NONE +STRUCTURE -IGNORE_FOR_VICTORY\n"
			"  VictoryConditionUnitObjectFilter = ANY -DOZER\n"
			"End\n";
		if (!l.text("BFME1 victory rule (built in)", kBfme1Victory, error))
			return false;
	}
	GameLogicSettings result = out;
	if (!finish(l, 1u, "GameData", kGameDataNeeds, "gamedata.ini", result, error) || !finish(l, 2u, "AIData", kAIDataNeeds, "default\\aidata.ini", result, error) ||
		!finish(l, 4u, "MultiplayerSettings", kMultiplayerNeeds, "multiplayer.ini", result, error))
	{
		return false;
	}
	result.bodyThresholdsLoaded = true;
	result.startingCashLoaded = true;
	result.filesLoaded = l.files();
	out = result;
	return true;
}

bool GameLogicSettingsLoader::applyMapAIData(ArchiveFileSystem &fs, const std::string &mapDir, GameLogicSettings &out, std::vector<std::string> &errors)
{
	// RW 0x627224 / 0x627290: the map directory's map.ini, then its solo.ini, each through the INI table (load type 2); their AIData block writes TheAI's data
	// (+ 0x18) like aidata.ini's, field by field. Only the AIData block is read here: the world applies the object blocks (RetailObjectWorld::applyMapIni) and
	// the rest stays stop S-116
	bool ok = true;
	for (const char *file : { "map.ini", "solo.ini" })
	{
		const std::string path = mapDir + "\\" + file;
		if (!fs.doesFileExist(path))
		{
			continue;
		}
		std::vector<std::uint8_t> bytes;
		std::string error;
		if (!fs.readFile(path, bytes, &error))
		{
			errors.push_back(path + ": " + error);
			ok = false;
			continue;
		}
		Load l(&fs, out, true);
		if (!l.globalMacros(fs,&error) || !l.text(path, std::string(bytes.begin(), bytes.end()), &error))
		{
			errors.push_back(error);
			ok = false;
			continue;
		}
		std::set<std::string> unapplied = out.unappliedFields;
		unapplied.insert(l.state().unapplied.begin(), l.state().unapplied.end());
		out = l.state().values;
		out.unappliedFields = std::move(unapplied);
	}
	return ok;
}

void GameLogicSettings::crc(StateHasher &h) const
{
	h.addBool(enableRepulsors);
	h.addFloat(repulsedDistance);
	h.addBool(guardRulesLoaded); // lane PLAY-4
	h.addU32(guardChaseUnitsFrames);
	h.addU32(guardEnemyScanRate);
	h.addU32(guardEnemyReturnScanRate);
	h.addFloat(alertRangeModifier);
	h.addFloat(aggressiveRangeModifier);
	h.addFloat(formationColumnWidth); // lane BACKLOG-8
	h.addFloat(formationRowDepth);
	h.addFloat(formationSquadSpacing);
	h.addI32(formationColumns);
	h.addFloat(minDistanceForGroup); // lane BACKLOG-8 r2 (with UseFormations below; lane BACKLOG6 first read both)
	h.addFloat(formationEnemyDistance);
	h.addFloat(narrowPassageScale);
	h.addBool(waitForOthers);
	if (!attackMoveUsesFormations)
	{
		h.addBool(attackMoveUsesFormations); // lane PORT-13: both retail editions' default\aidata.ini set AttackMoveUsesFormations = Yes and the constructor stores 1,
		                                     // so only a mod that turns the formation attack-move off is hashed and retail games keep their pre-port settings hash
	}
	h.addBool(useFormations);
	if (minFlightHeight != FLT_MAX)
	{
		h.addFloat(minFlightHeight); // lane STEALTHFLY1: only a map that sets it (the hash of every other game is unchanged)
	}
	h.addFloat(groupMoveClickToGatherAreaFactor);
	h.addU32(forceIdleFrames); // lane TARGET-1
	h.addFloat(attackPriorityDistanceModifier);
	if(bfme1MeleeAcquireLimitDist!=100.0f){h.addU32(0xC94DB0);h.addFloat(bfme1MeleeAcquireLimitDist);}
	h.addBool(attackUsesLineOfSight);
	h.addBool(attackIgnoreInsignificantBuildings);
	h.addFloat(artilleryMaxFriendlyFire);
	if (maxRecruitRadius != 400.0f)
	{
		h.addFloat(maxRecruitRadius); // lane PORT-40: retail 2.01 and retail set 400.0 (default\aidata.ini:32, the mod keeps it), so a game with
		                             // that data is unchanged; a map.ini / mod AIData block with another value is hashed (as lane STEALTHFLY1 above)
	}
	if (!forceHordesToLowLOD)
	{
		h.addBool(forceHordesToLowLOD); // ctor RW 0x6FFDA5 and retail aidata.ini set true, so default games keep their settings hash
	}
	h.addU32((std::uint32_t)attackPriorityDefs.size());
	for (const AttackPriorityDef &d : attackPriorityDefs)
	{
		h.addString(d.name);
		h.addI32(d.defaultPriority);
		h.addU32((std::uint32_t)d.targets.size());
		for (const auto &t : d.targets)
		{
			h.addString(t.first);
			h.addI32(t.second);
		}
	}
	// lane PORT-39: the paths the AI reads (AIData SideInfo, the gatherer counts by difficulty). Only a game whose data has such a block is hashed, so
	// every existing game's hash is unchanged
	if (!sideInfos.empty())
	{
		h.addU32((std::uint32_t)sideInfos.size());
		for (const AISideInfo &s : sideInfos)
		{
			h.addString(s.side);
			h.addI32(s.resourceGatherers[0]);
			h.addI32(s.resourceGatherers[1]);
			h.addI32(s.resourceGatherers[2]);
		}
	}
	h.addBool(forceModelsToFollowTimeOfDay);
	h.addBool(forceModelsToFollowWeather);
	h.addBool(bodyThresholdsLoaded);
	h.addFloat(unitDamagedThreshold);
	h.addFloat(unitReallyDamagedThreshold);
	h.addBool(startingCashLoaded);
	h.addU32(defaultStartingCash);
	h.addBool(buildRulesLoaded);
	h.addFloat(allowedHeightVariationForBuilding);
	h.addFloat(supplyBuildBorder); // PORT-12: always hash the placement rule, including zero
	h.addI32(maxLineBuildObjects);
	h.addFloat(minDistFromEdgeOfMapForBuild); // RotWK GameData +0xA68: always hash this simulation input, including zero
	// lane BUILDCLEAR-1: GameData MaxCastleRadius (+ 0x1220) is not in the settings hash: an INI value with no state, and a mod changing it changes the INI
	// checksum; so the settings hash of every game is unchanged by its row
	h.addBool(builderMoveLoaded);
	h.addFloat(builderMoveFromNewStructureDistance);
	h.addBool(sellPercentageLoaded); // lane FACT-A
	h.addFloat(sellPercentage);
	h.addBool(structureRulesLoaded);
	h.addFloat(gravity);
	h.addFloat(defaultStructureRubbleHeight);
	h.addBool(victoryRulesLoaded);
	ObjectFilterMatch::crc(h, victoryStructureFilter.get());
	ObjectFilterMatch::crc(h, victoryUnitFilter.get());
	h.addFloat(secondsBeforeBaseCheckActive);
	ObjectFilterMatch::crc(h, objectsThatScore.get()); // lane END-1
	for (float v : { score.unitsBuilt, score.unitsDestroyed, score.structuresBuilt, score.structuresDestroyed, score.heroesVetted, score.unitsVetted, score.objectivesCompleted,
			 score.suppliesCollected, score.powerPoints, score.regionCommandPoints, score.regionResources, score.regionPowerPoints, score.timeTakenMultiplier,
			 score.timeTakenMaximumScore, score.timeTakenMinimumScore, score.totalVictoryRequiredScore, score.normalVictoryRequiredScore,
			 score.normalVictoryRequiredObjectivesPercentage, score.skillPoints, score.playerEliminated })
	{
		h.addFloat(v);
	}
	h.addBool(invisibilityRulesLoaded); // lane STEALTH-1
	ObjectFilterMatch::crc(h, camouflageDetectorFilter.get());
	h.addU32(reinvisibilityDelay);
	h.addFloat(invisibilityOpacityMin);
	h.addFloat(invisibilityOpacityMax);
	h.addU32(invisibilityOpacityCycleFrames);
	if (clampedLOSHeightForCastleStructures != 40.0f)
	{
		h.addFloat(clampedLOSHeightForCastleStructures); // lane LOS-1: only data that sets another value (the hash of every retail game is unchanged)
	}
	h.addFloat(garrisonedRangeMultiplier); // lane GARRISON-1
	h.addU32(maxNumMembersToForceToImmediatelyEnter);
	h.addU32(waitToForceMemberToEnterDelay);
	h.addI32(maxTunnelCapacity); // lane GARRISON-2
	h.addU32((std::uint32_t)standardPublicBones.size()); // RENDER-2: the bones feed the launch bone answer (RW 0x4BD9A7)
	for (const std::string &b : standardPublicBones)
	{
		h.addString(b);
	}
	// PORT-114 (issue fork issue 298): the global WeaponBonus set changes every weapon's delay, range and damage (RW 0x6CA7AC), so it is a simulation input. Hashed
	// only when data sets it: a GameData with no WeaponBonus line keeps its old hash exactly (retail 2.01 and BFME2 1.06 gamedata.ini both set nine rows)
	if (globalWeaponBonusSet)
	{
		for (int c = 0; c < WEAPONBONUS_CONDITION_COUNT; ++c)
		{
			for (int f = 0; f < WEAPONBONUS_FIELD_COUNT; ++f)
			{
				h.addFloat(globalWeaponBonusSet->get(c, f));
			}
		}
	}
	h.addString(specialPowerViewObject); // lane SPELL-2
	for (unsigned c : initialCredits)
	{
		h.addU32(c);
	}
	h.addU32((std::uint32_t)multiplayerColors.size());
	for (const MultiplayerColorDef &c : multiplayerColors)
	{
		h.addString(c.name);
		h.addU32(c.rgb);
		h.addU32(c.nightRgb);
		h.addU32(c.livingWorldRgb);
		h.addU32(c.livingWorldBannerRgb);
		h.addString(c.tooltipName);
		h.addBool(c.availableInWotR);
	}
	h.addBool(night);
	h.addBool(snowy);
}
