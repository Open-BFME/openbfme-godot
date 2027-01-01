// OpenBFME. GPL-3.0. See IniEditionRules.h.

#include "Common/IniEditionRules.h"

#include <algorithm>
#include <cstring>
#include <string_view>

namespace
{
// The rows of RotWK 2.01's field tables that BFME2 1.06's do not have, sorted. The comment gives the two tables (RW / BFME2).
constexpr std::string_view kRotwkOnlyRows[] = {
	"33",                              // CommandSet 0xC4F3D8 / 0xC38DD0: RotWK's set has 33 buttons, BFME2's 32
	"AffectHordeMembers",              // AttributeModifierNugget 0xC7B148 / 0xC64300 and ParalyzeNugget 0xC7B2B8 / 0xC64450
	"AffectHordes",                    // MetaImpactNugget 0xC7B6A8 / 0xC64810
	"AngmarAnts",                      // LivingWorldMapInfo 0xBFA838 / 0xBE4560
	"AngmarBanner",                    // 0xBFA838 / 0xBE4560
	"BannerCarrierDestroyHordeOnDeath", // HordeContain 0xC5BB50 / 0xC45530
	"BannerCarrierHordeDeathType",     // 0xC5BB50 / 0xC45530
	"BannerCarrierMinLevel",           // 0xC5BB50 / 0xC45530
	"BonusPreferenceTreasury",         // LivingWorldAITemplate 0xC530A8 / 0xC3BC20
	"BuildingDiscountBonus",           // a region campaign's ConcurrentRegionBonus 0xBFA6B0 / 0xBE4448
	"CreateAHeroUICostIfSelected",     // CommandButton 0xC2BAC8 / 0xC15468
	"DesiredSiegeRatio",               // 0xC530A8 / 0xC3BC20
	"DesiredSupportRatio",             // 0xC530A8 / 0xC3BC20
	"DisabledFactions",                // LivingWorldCampaign Scenario 0xC7A578 / 0xC63870
	"DiscountedBarracksUnitsBonus",    // 0xBFA6B0 / 0xBE4448
	"DiscountedHeroUnitsBonus",        // 0xBFA6B0 / 0xBE4448
	"DiscountedSeigeUnitsBonus",       // 0xBFA6B0 / 0xBE4448 (retail's spelling)
	"DoNotRandomizeMidpoint",          // SlowDeathBehavior 0xC58A98 / 0xC42290
	"ExtraStartResourcesBonus",        // 0xBFA6B0 / 0xBE4448
	"FactionDozerTemplateName",        // LivingWorldPlayerTemplate 0xC1AC78 / 0xC04820
	"FactionInnUnitTemplateName",      // 0xC1AC78 / 0xC04820
	"FertileTerritoryBonus",           // a region campaign's Region 0xC4C8A0 / 0xC36560
	"FreeBuilderBonus",                // 0xBFA6B0 / 0xBE4448
	"FreeInnUnitsBonus",               // 0xBFA6B0 / 0xBE4448
	"FreezeAnimation",                 // ParalyzeNugget 0xC7B2B8 / 0xC64450
	"HeroRevivalDiscount",             // CreateAHeroSystem 0xBFCBD8 / 0xBE6888
	"HistoricalScenario",              // 0xC7A578 / 0xC63870
	"LivingWorldOverloadTemplate",     // 0xC5BB50 / 0xC45530
	"LivingWorldVictoryType",          // LivingWorldCampaign 0xC7F898 / 0xC688A8
	"ScenarioMaxResources",            // 0xC1AC78 / 0xC04820
	"ScenarioStartResources",          // 0xC1AC78 / 0xC04820
	"SkillPointsNeededAngmar",         // Rank 0xBF89C8 / 0xBE2870
	"SpecialPowerDiscountPerLevel",    // 0xBFCBD8 / 0xBE6888
	"StrategicResourceCost",           // LivingWorldBuilding 0xC1A6A8 / 0xC04310
	"TreasureAmount",                  // the building nugget IncreaseTreasury 0xC8C788 / BFME2 has no such table
	"TriggerModelCondition",           // SpecialAbilityUpdate 0xC55F40 / 0xC3F7F8
	"TriggerModelConditionDuration",   // 0xC55F40 / 0xC3F7F8
	"UnitCost",                        // SpecialPower 0xDA5FD8 / 0xDC0E78
	"UnitCostDeathType",               // 0xDA5FD8 / 0xDC0E78
	"UseMpRulesVictoryCondition",      // 0xC7A578 / 0xC63870
};

// The names of RotWK 2.01's name lists that BFME2 1.06's do not have; `list` is the list's first name. The comment gives the two lists (RW / BFME2) with
// their sizes.
struct ListName
{
	const char *list;
	const char *name;
};
constexpr ListName kRotwkOnlyNames[] = {
	// KindOf 0xDA0E68 (222) / 0xDBBE18 (218)
	{ "OBSTACLE", "SUPPORT" },
	{ "OBSTACLE", "TROLL" },
	{ "OBSTACLE", "SIEGEENGINE" },
	{ "OBSTACLE", "HORDE_MONSTER" },
	// the object status 0xD8AFF0 (106) / 0xDA5F30 (101)
	{ "DESTROYED", "IGNORE_PARALYZE_NUGGET" },
	{ "DESTROYED", "SUMMONING_REPLACEMENT" },
	{ "DESTROYED", "HOLDING_THE_SHARD" },
	{ "DESTROYED", "USER_DEFINED_1" },
	{ "DESTROYED", "USER_DEFINED_2" },
	// the damage type 0xDA15A8 (28) / 0xDBC530 (27)
	{ "FORCE", "FROST" },
	// the damage FX type 0xDA1510 (36) / 0xDBC4B0 (30)
	{ "SWORD_SLASH", "NECRO1" },
	{ "SWORD_SLASH", "NECRO2" },
	{ "SWORD_SLASH", "NECRO3" },
	{ "SWORD_SLASH", "NECRO4" },
	{ "SWORD_SLASH", "NECRO5" },
	{ "SWORD_SLASH", "NECRO6" },
	// the damage sub type 0xDB5D9C (4) / 0xDD09B8 (2)
	{ "NORMAL", "SELF" },
	{ "NORMAL", "BECOME_UNDEAD_ONCE" },
	// the factions of a Create-a-Hero 0xD9EDD0 / 0xDB9D18
	{ "Men", "Angmar" },
	{ "Men", "Arnor" },
	// the shadow type 0xD99EB0 (17) / 0xDB4E00 (16)
	{ "SHADOW_DECAL", "SHADOW_SUBTRACT_DECAL_DYNAMIC" },
	// the DynamicDecal shader 0xD9DE90 (3) / 0xDB8DE8 (2)
	{ "ALPHA", "SUBTRACT" },
	// the disabled type 0xDAD904 (12) / 0xDC828C (11)
	{ "DEFAULT", "DISABLED_USER_FROZEN" },
	// the auto resolve unit type 0xDADBE4 (10) / 0xDC85C4 (8)
	{ "AutoResolveUnit_Soldier", "AutoResolveUnit_Siege" },
	{ "AutoResolveUnit_Soldier", "AutoResolveUnit_Support" },
	// the special power type 0xDA5C90 (159) / 0xDC0B40 (154)
	{ "SPECIAL_INVALID", "SPECIAL_SPELL_BOOK_GENERAL_SUMMON" },
	{ "SPECIAL_INVALID", "SPECIAL_SPELL_BOOK_BLIGHT" },
	{ "SPECIAL_INVALID", "SPECIAL_SPELL_BOOK_SNOWBIND" },
	{ "SPECIAL_INVALID", "SPECIAL_SPELL_BOOK_CHILL_WIND" },
	{ "SPECIAL_INVALID", "SPECIAL_AOE_ATTACK_HEAL" },
	// the AI's upgrade heuristic 0xDB4F44 (8) / 0xDCFC24 (4)
	{ "AI_UPGRADEHEURISTIC_IMPORTANT", "AI_UPGRADEHEURISTIC_ANTICAVALRY" },
	{ "AI_UPGRADEHEURISTIC_IMPORTANT", "AI_UPGRADEHEURISTIC_ANTIARCHER" },
	{ "AI_UPGRADEHEURISTIC_IMPORTANT", "AI_UPGRADEHEURISTIC_ANTISPECIAL" },
	{ "AI_UPGRADEHEURISTIC_IMPORTANT", "AI_UPGRADEHEURISTIC_ANTIINFANTRY" },
	// the AI's kinds 0xDB55C8 (17) / 0xDD0240 (16)
	{ "INFANTRY", "SUPPORT" },
	// the AI's use of a special power 0xDB84F8 (53) / 0xDD3068 (41)
	{ "AI_SPECIAL_POWER_BASIC_SELF_BUFF", "AI_SPELLBOOK_DEBUFFECONOMYBUILDING" },
	{ "AI_SPECIAL_POWER_BASIC_SELF_BUFF", "AI_SPELLBOOK_DEBUFFPRODUCTIONBUILDING" },
	{ "AI_SPECIAL_POWER_BASIC_SELF_BUFF", "AI_SPECIAL_POWER_AOE_AND_BUFF" },
	{ "AI_SPECIAL_POWER_BASIC_SELF_BUFF", "AI_SPECIAL_POWER_SOUL_FREEZE" },
	{ "AI_SPECIAL_POWER_BASIC_SELF_BUFF", "AI_SPECIAL_POWER_DOMINATE_ENEMY" },
	{ "AI_SPECIAL_POWER_BASIC_SELF_BUFF", "AI_SPECIAL_POWER_DOMINATE_TROLL" },
	{ "AI_SPECIAL_POWER_BASIC_SELF_BUFF", "AI_SPECIAL_POWER_TAME_THE_BEAST" },
	{ "AI_SPECIAL_POWER_BASIC_SELF_BUFF", "AI_SPECIAL_POWER_BASIC_SELF_DEBUFF" },
	{ "AI_SPECIAL_POWER_BASIC_SELF_BUFF", "AI_SPECIAL_POWER_ATTACK_HEAL_AOE" },
	{ "AI_SPECIAL_POWER_BASIC_SELF_BUFF", "AI_SPECIAL_POWER_RANGED_AOE_ATTACK_UNITS" },
	{ "AI_SPECIAL_POWER_BASIC_SELF_BUFF", "AI_SPECIAL_POWER_MORGUL_BLADE" },
	{ "AI_SPECIAL_POWER_BASIC_SELF_BUFF", "AI_SPECIAL_POWER_GOBLIN_POISON" },
};

// The one module class that only RotWK 2.01 registers (RW 0x659991). BFME2's registration function (its entries 0x6581D1 .. 0x65B3B8) has no such entry
constexpr const char *kRotwkOnlyModule = "SummonReplacementSpecialAbilityUpdate";

thread_local GameEdition t_loadEdition = GameEdition::RotWK201;
} // namespace

bool IniEditionRules::hasFieldRow(GameEdition e, const char *token)
{
	return e != GameEdition::BFME2_106 || !std::binary_search(std::begin(kRotwkOnlyRows), std::end(kRotwkOnlyRows), std::string_view(token));
}

bool IniEditionRules::hasListName(GameEdition e, const char *listFirst, const char *name)
{
	if (e != GameEdition::BFME2_106)
	{
		return true;
	}
	return std::none_of(std::begin(kRotwkOnlyNames), std::end(kRotwkOnlyNames),
		[&](const ListName &n) { return std::strcmp(n.name, name) == 0 && std::strcmp(n.list, listFirst) == 0; });
}

bool IniEditionRules::hasModuleClass(GameEdition e, const char *className)
{
	return e != GameEdition::BFME2_106 || std::strcmp(className, kRotwkOnlyModule) != 0;
}

GameEdition IniEditionRules::loadEdition()
{
	return t_loadEdition;
}

IniEditionRules::LoadScope::LoadScope(GameEdition e)
	: m_outer(t_loadEdition)
{
	t_loadEdition = e;
}

IniEditionRules::LoadScope::~LoadScope()
{
	t_loadEdition = m_outer;
}
