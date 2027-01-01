// OpenBFME unit tests. GPL-3.0.
// BFME2 1.06 beside RotWK 2.01 (docs/EDITIONS.md): the INI data's edition variant (Common/IniEditionRules.h). RotWK added field rows, names of name lists
// and one module class to BFME2's. Data of BFME2 1.06 that uses one of them stops with the parser's own error, as in BFME2's game.dat; RotWK data and
// BFME1 data (frozen on RotWK's rules, S-5017) read it as before. The client rules RotWK added (the subtractive decal, the frozen animation) are reached
// through these names and rows only, so the same tests hold them off.
//
// Every row goes through the block that retail parses it in, and every list size is the one counted in the two game.dat files.

#include "doctest.h"

#include "IniTestUtil.h"

#include "Common/GameEdition.h"
#include "Common/INIException.h"
#include "Common/IniEditionRules.h"
#include "Common/SpecialPower.h"
#include "Common/Thing/KindOfTokens.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/Upgrade.h"
#include "GameClient/FXList.h"
#include "GameClient/RadiusCursor.h"
#include "GameLogic/BitFlags.h"
#include "GameLogic/CreateAHeroSystem.h"
#include "GameLogic/Damage.h"
#include "GameLogic/DamageFX.h"
#include "GameLogic/ExperienceLevels.h"
#include "GameLogic/LivingWorld/LivingWorldAutoResolveData.h"
#include "GameLogic/Module/AISpecialPowerUpdate.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/Object/RetailObjectWorld.h"
#include "GameLogic/ObjectFilter.h"
#include "GameLogic/SkirmishAI/SkirmishAIData.h"
#include "GameLogic/WeaponNugget.h"

#include <cstring>
#include <memory>
#include <numeric>
#include <string>
#include <thread>
#include <vector>

namespace
{
const std::pair<std::string, std::string> kLegend{ "Data\\INI\\Default\\SubsystemLegend.ini", "; a legend\r\n" };
const std::pair<std::string, std::string> kAwards{ "Data\\INI\\AwardSystem.ini", "; awards\r\n" };
const std::pair<std::string, std::string> kExpansion{ "Data\\INI\\Default\\SubsystemLegendExpansion1.ini", "; more\r\n" };

std::string firstLine(const std::string &message)
{
	return message.substr(0, message.find('\n'));
}

// a game world on one game's (empty) data: every INI block a game reads is registered with its real parser
struct Game
{
	initest::Fixture files;
	RetailObjectWorld world;
	explicit Game(const initest::FileList &legend)
		: files(legend)
		, world(files.fsys)
	{
	}
	// "" when the text loads, else the first line of the INI error: the parser's own words, before the lines that say where
	std::string load(const std::string &text, int *code = nullptr)
	{
		const auto context = world.enterContext(); // the Weapon, Upgrade, ... parsers fill the stores of the selected world
		return firstLine(initest::loadError(world.iniEnvironment(), "edition.ini", text, INI_LOAD_OVERWRITE, code));
	}
};
struct Bfme2 : Game
{
	Bfme2() : Game({ kLegend, kAwards }) { REQUIRE(isBfme2Data(files.fsys)); }
};
struct Rotwk : Game
{
	Rotwk() : Game({ kLegend, kAwards, kExpansion }) { REQUIRE(statedEdition(files.fsys) == GameEdition::RotWK201); }
};
struct Bfme1 : Game
{
	Bfme1() : Game({ kLegend }) { REQUIRE(isBfme1Data(files.fsys)); }
};

// `head`, the row, `tail`: a whole block
struct Row
{
	const char *token;
	const char *value;
	const char *head;
	const char *tail;
	std::string text() const { return std::string(head) + token + " = " + value + "\n" + tail; }
	std::string without() const { return std::string(head) + tail; }
};
const char kHorde[] = "Object Edition\n  KindOf = HORDE\n  Behavior = HordeContain ModuleTag_A\n    ";
const char kAbility[] = "Object Edition\n  KindOf = INFANTRY\n  Behavior = SpecialAbilityUpdate ModuleTag_A\n    ";
const char kModuleEnd[] = "  End\nEnd\n";
const char kRegionBonus[] = "LivingWorldRegionCampaign Edition\n  ConcurrentRegionBonus\n    ";
const char kScenario[] = "LivingWorldCampaign Edition\n  Scenario\n    ";

const char kVictoryType[] = "LivingWorldCampaign Edition\n  "; // the row opens a block of its own

const Row kRows[] = {
	{ "33", "Command_Edition", "CommandButton Command_Edition\nEnd\nCommandSet Edition\n  ", "End\n" },
	{ "AffectHordeMembers", "Yes", "Weapon Edition\n  AttributeModifierNugget\n    ", kModuleEnd },
	{ "AffectHordeMembers", "Yes", "Weapon Edition\n  ParalyzeNugget\n    ", kModuleEnd },
	{ "AffectHordes", "Yes", "Weapon Edition\n  MetaImpactNugget\n    ", kModuleEnd },
	{ "AngmarAnts", "Ants", "LivingWorldMapInfo\n  ", "End\n" },
	{ "AngmarBanner", "Banner", "LivingWorldMapInfo\n  ", "End\n" },
	{ "BannerCarrierDestroyHordeOnDeath", "Yes", kHorde, kModuleEnd },
	{ "BannerCarrierHordeDeathType", "ALL", kHorde, kModuleEnd },
	{ "BannerCarrierMinLevel", "2", kHorde, kModuleEnd },
	{ "BonusPreferenceTreasury", "1", "LivingWorldAITemplate Edition\n  ", "End\n" },
	{ "BuildingDiscountBonus", "1", kRegionBonus, kModuleEnd },
	{ "CreateAHeroUICostIfSelected", "5", "CommandButton Edition\n  ", "End\n" },
	{ "DesiredSiegeRatio", "1", "LivingWorldAITemplate Edition\n  ", "End\n" },
	{ "DesiredSupportRatio", "1", "LivingWorldAITemplate Edition\n  ", "End\n" },
	{ "DisabledFactions", "FactionMen", kScenario, kModuleEnd },
	{ "DiscountedBarracksUnitsBonus", "1", kRegionBonus, kModuleEnd },
	{ "DiscountedHeroUnitsBonus", "1", kRegionBonus, kModuleEnd },
	{ "DiscountedSeigeUnitsBonus", "1", kRegionBonus, kModuleEnd },
	{ "DoNotRandomizeMidpoint", "Yes", "Object Edition\n  KindOf = INFANTRY\n  Behavior = SlowDeathBehavior ModuleTag_A\n    ", kModuleEnd },
	{ "ExtraStartResourcesBonus", "1", kRegionBonus, kModuleEnd },
	{ "FactionDozerTemplateName", "Porter", "LivingWorldPlayerTemplate Edition\n  ", "End\n" },
	{ "FactionInnUnitTemplateName", "Ranger", "LivingWorldPlayerTemplate Edition\n  ", "End\n" },
	{ "FertileTerritoryBonus", "1", "LivingWorldRegionCampaign Edition\n  Region Shire\n    ", kModuleEnd },
	{ "FreeBuilderBonus", "1", kRegionBonus, kModuleEnd },
	{ "FreeInnUnitsBonus", "1", kRegionBonus, kModuleEnd },
	{ "FreezeAnimation", "Yes", "Weapon Edition\n  ParalyzeNugget\n    ", kModuleEnd },
	{ "HeroRevivalDiscount", "20", "CreateAHeroSystem\n  ", "End\n" },
	{ "HistoricalScenario", "Yes", kScenario, kModuleEnd },
	{ "LivingWorldOverloadTemplate", "Other", kHorde, kModuleEnd },
	{ "LivingWorldVictoryType", "Edition", kVictoryType, kModuleEnd },
	{ "ScenarioMaxResources", "9", "LivingWorldPlayerTemplate Edition\n  ", "End\n" },
	{ "ScenarioStartResources", "9", "LivingWorldPlayerTemplate Edition\n  ", "End\n" },
	{ "SkillPointsNeededAngmar", "100", "Rank 1\n  ", "End\n" },
	{ "SpecialPowerDiscountPerLevel", "20", "CreateAHeroSystem\n  ", "End\n" },
	{ "StrategicResourceCost", "9", "LivingWorldBuilding Edition\n  ", "End\n" },
	{ "TreasureAmount", "9", "LivingWorldBuilding Edition\n  BuildingNugget IncreaseTreasury Tag_A\n    ", kModuleEnd },
	{ "TriggerModelCondition", "ModelConditionState:USER_1", kAbility, kModuleEnd },
	{ "TriggerModelConditionDuration", "5", kAbility, kModuleEnd },
	{ "UnitCost", "9", "SpecialPower Edition\n  ", "End\n" },
	{ "UnitCostDeathType", "1", "SpecialPower Edition\n  ", "End\n" },
	{ "UseMpRulesVictoryCondition", "Yes", kScenario, kModuleEnd },
};

// a name inside a whole block
struct Name
{
	const char *name;
	const char *head;
	const char *tail;
	std::string text(const char *n) const { return std::string(head) + n + "\n" + tail; }
	std::string text() const { return text(name); }
};
const char kObjectKind[] = "Object Edition\n  KindOf = SELECTABLE ";
const char kHealKind[] = "Object Edition\n  KindOf = INFANTRY\n  Behavior = AutoHealBehavior ModuleTag_A\n    KindOf = INFANTRY ";
const char kStatus[] = "SpecialPower Edition\n  PreventActivationConditions = ";
const char kDamage[] = "Weapon Edition\n  DamageNugget\n    DamageType = ";
const char kArmor[] = "Armor Edition\n  Armor = ";
const char kDamageFX[] = "Weapon Edition\n  DamageNugget\n    DamageFXType = ";
const char kSubType[] = "Weapon Edition\n  DamageNugget\n    DamageSubType = ";
const char kDefaultFaction[] = "Upgrade Upgrade_Edition\nEnd\nCreateAHeroSystem\n  CreateAHeroClass\n    UpgradeName = Upgrade_Edition\n    SubClass\n      UpgradeName = Upgrade_Edition\n      DefaultFaction = ";
const char kClassEnd[] = "    End\n  End\nEnd\n";
const char kDecal[] = "ExperienceLevel Edition\n  SelectionDecal\n    Style = ";
const char kDisabled[] = "Object Edition\n  KindOf = STRUCTURE\n  Behavior = ProductionUpdate ModuleTag_A\n    DisabledTypesToProcess = ";
const char kAutoResolve[] = "Object Edition\n  AutoResolveUnitType = ";
const char kPowerEnum[] = "SpecialPower Edition\n  Enum = ";

const Name kNames[] = {
	{ "SUPPORT", kObjectKind, "End\n" },
	{ "TROLL", kObjectKind, "End\n" },
	{ "SIEGEENGINE", kObjectKind, "End\n" },
	{ "HORDE_MONSTER", kObjectKind, "End\n" },
	{ "SUPPORT", kHealKind, kModuleEnd },
	{ "TROLL", kHealKind, kModuleEnd },
	{ "SIEGEENGINE", kHealKind, kModuleEnd },
	{ "HORDE_MONSTER", kHealKind, kModuleEnd },
	{ "IGNORE_PARALYZE_NUGGET", kStatus, "End\n" },
	{ "SUMMONING_REPLACEMENT", kStatus, "End\n" },
	{ "HOLDING_THE_SHARD", kStatus, "End\n" },
	{ "USER_DEFINED_1", kStatus, "End\n" },
	{ "USER_DEFINED_2", kStatus, "End\n" },
	{ "FROST", kDamage, kModuleEnd },
	{ "NECRO1", kDamageFX, kModuleEnd },
	{ "NECRO2", kDamageFX, kModuleEnd },
	{ "NECRO3", kDamageFX, kModuleEnd },
	{ "NECRO4", kDamageFX, kModuleEnd },
	{ "NECRO5", kDamageFX, kModuleEnd },
	{ "NECRO6", kDamageFX, kModuleEnd },
	{ "SELF", kSubType, kModuleEnd },
	{ "BECOME_UNDEAD_ONCE", kSubType, kModuleEnd },
	{ "Angmar", kDefaultFaction, kClassEnd },
	{ "Arnor", kDefaultFaction, kClassEnd },
	{ "SHADOW_SUBTRACT_DECAL_DYNAMIC", kDecal, kModuleEnd },
	{ "DISABLED_USER_FROZEN", kDisabled, kModuleEnd },
	{ "AutoResolveUnit_Siege", kAutoResolve, "End\n" },
	{ "AutoResolveUnit_Support", kAutoResolve, "End\n" },
	{ "SPECIAL_SPELL_BOOK_GENERAL_SUMMON", kPowerEnum, "End\n" },
	{ "SPECIAL_SPELL_BOOK_BLIGHT", kPowerEnum, "End\n" },
	{ "SPECIAL_SPELL_BOOK_SNOWBIND", kPowerEnum, "End\n" },
	{ "SPECIAL_SPELL_BOOK_CHILL_WIND", kPowerEnum, "End\n" },
	{ "SPECIAL_AOE_ATTACK_HEAL", kPowerEnum, "End\n" },
};
// a name both games have, for each of the blocks above: the block itself is not what stops BFME2's data
const Name kShared[] = {
	{ "INFANTRY", kObjectKind, "End\n" },
	{ "CAVALRY", kHealKind, kModuleEnd },
	{ "STEALTHED", kStatus, "End\n" },
	{ "POISON", kDamage, kModuleEnd },
	{ "POISON", kDamageFX, kModuleEnd },
	{ "BECOME_UNDEAD", kSubType, kModuleEnd },
	{ "Wild", kDefaultFaction, kClassEnd },
	{ "SHADOW_ADDITIVE_DECAL_DYNAMIC", kDecal, kModuleEnd },
	{ "DISABLED_SCRIPT_UNDERPOWERED", kDisabled, kModuleEnd },
	{ "AutoResolveUnit_Fortress", kAutoResolve, "End\n" },
	{ "SPECIAL_SUMMON_ALLIES", kPowerEnum, "End\n" },
	// SELF is a RotWK name of the damage sub types only: BFME2 1.06 has it in this list, and its weapons use it
	{ "SELF", "Weapon Edition\n  RadiusDamageAffects = ", "End\n" },
};

std::string notInList(const char *name)
{
	return "Token '" + std::string(name) + "' is not a valid member of the index list";
}

template <class T>
const T *moduleData(RetailObjectWorld &world, const char *object)
{
	const ThingTemplate *t = world.things().findTemplate(object);
	REQUIRE(t != nullptr);
	for (const ThingTemplate::Nugget &n : t->behaviorModules().nuggets())
	{
		if (const T *data = dynamic_cast<const T *>(n.data.get()))
		{
			return data;
		}
	}
	return nullptr;
}

// the names of one engine list that an edition has
int listSize(const char *const *names, GameEdition e)
{
	int n = 0;
	for (int i = 0; names[i]; ++i)
	{
		n += IniEditionRules::hasListName(e, names[0], names[i]) ? 1 : 0;
	}
	return n;
}
void checkSizes(const char *const *names, int rotwk, int bfme2)
{
	CAPTURE(names[0]);
	CHECK(listSize(names, GameEdition::RotWK201) == rotwk);
	CHECK(listSize(names, GameEdition::BFME2_106) == bfme2);
}
} // namespace

TEST_CASE("bfme2 ini parity: each field row RotWK added is BFME2's unknown field, and loads from RotWK's and BFME1's data")
{
	for (const Row &r : kRows)
	{
		CAPTURE(r.text());
		Bfme2 bfme2;
		int code = 0;
		CHECK(bfme2.load(r.text(), &code).rfind("Unknown field '" + std::string(r.token) + "' in block '", 0) == 0);
		CHECK(code == 5);
		Rotwk rotwk;
		CHECK(rotwk.load(r.text()) == "");
		Bfme1 bfme1;
		CHECK(bfme1.load(r.text()) == "");
		if (r.head != kVictoryType) // the same block without the row is every game's
		{
			CHECK(Bfme2().load(r.without()) == "");
		}
	}
}

TEST_CASE("bfme2 ini parity: each name RotWK added to a list is not in BFME2's, and the names both games have load in both")
{
	for (const Name &n : kNames)
	{
		CAPTURE(n.text());
		int code = 0;
		CHECK(Bfme2().load(n.text(), &code) == notInList(n.name));
		CHECK(code == 3);
		CHECK(Rotwk().load(n.text()) == "");
		CHECK(Bfme1().load(n.text()) == "");
	}
	for (const Name &n : kShared)
	{
		CAPTURE(n.text());
		CHECK(Bfme2().load(n.text()) == "");
		CHECK(Rotwk().load(n.text()) == "");
		CHECK(Bfme1().load(n.text()) == "");
	}
}

TEST_CASE("bfme2 ini parity: the lists have the sizes of both game.dat files")
{
	checkSizes(TheKindOfNames, 222, 218);               // RW 0xDA0E68 / BFME2 0xDBBE18
	checkSizes(TheObjectStatusNames, 106, 101);         // RW 0xD8AFF0 / BFME2 0xDA5F30
	checkSizes(TheDamageNames, 28, 27);                 // RW 0xDA15A8 / BFME2 0xDBC530
	checkSizes(TheDamageFXTypeNames, 36, 30);           // RW 0xDA1510 / BFME2 0xDBC4B0
	checkSizes(TheDamageFXBlockTypeNames, 36, 30);      // RW 0xDA5110 / BFME2 0xDBFFF0
	checkSizes(TheDamageSubTypeNames, 4, 2);            // RW 0xDB5D9C / BFME2 0xDD09B8
	checkSizes(TheCreateAHeroFactionNames, 9, 7);       // RW 0xD9EDD0 / BFME2 0xDB9D18
	checkSizes(SpecialPowerStore::specialPowerTypeNames(), 159, 154);      // RW 0xDA5C90 / BFME2 0xDC0B40
	checkSizes(SkirmishAI::TheAIKindOfNames, 17, 16);   // RW 0xDB55C8 / BFME2 0xDD0240
	checkSizes(TheAISpecialPowerTypeNames, 53, 41);     // RW 0xDB84F8 / BFME2 0xDD3068
	checkSizes(LivingWorld::autoResolveUnitTypeNames(), 10, 8); // RW 0xDADBE4 / BFME2 0xDC85C4
	CHECK(IniEditionRules::hasListName(GameEdition::BFME2_106, "ENEMIES", "SELF")); // the same word in another list
	// every row of the rows' test is a row BFME2 lacks, and a neighbour is not
	for (const Row &r : kRows)
	{
		CHECK_FALSE(IniEditionRules::hasFieldRow(GameEdition::BFME2_106, r.token));
		CHECK(IniEditionRules::hasFieldRow(GameEdition::RotWK201, r.token));
	}
	for (const char *shared : { "32", "34", "AffectHorde", "affecthordes", "UnitCostDeath", "PreLandingEmotionAffectsAllies", "" })
	{
		CAPTURE(shared);
		CHECK(IniEditionRules::hasFieldRow(GameEdition::BFME2_106, shared));
	}
}

TEST_CASE("bfme2 ini parity: an object filter takes a RotWK kind as an object's name in BFME2 (RW 0x6AAD1A / BFME2 0x6AA2F9 find nothing)")
{
	const std::string text = "Weapon Edition\n  MetaImpactNugget\n    KillObjectFilter = ANY +INFANTRY +SUPPORT -TROLL\n  End\nEnd\n";
	auto filterOf = [&](Game &game) {
		ObjectFilter out;
		game.world.iniEnvironment().blocks.registerBlock("EditionFilter", [&out](INI *ini) { ParseObjectFilter(ini, nullptr, &out, nullptr); });
		REQUIRE(game.load("EditionFilter ANY +INFANTRY +SUPPORT -TROLL\n") == "");
		REQUIRE(game.load(text) == "");
		return out;
	};
	const size_t infantry = (size_t)KindOfTokens::indexOf("INFANTRY"), support = (size_t)KindOfTokens::indexOf("SUPPORT"), troll = (size_t)KindOfTokens::indexOf("TROLL");
	CHECK(support == 218);
	CHECK(troll == 219);
	Bfme2 bfme2;
	const ObjectFilter b = filterOf(bfme2);
	CHECK(BitFlagsTest(b.includeKindOf, infantry));
	CHECK_FALSE(BitFlagsTest(b.includeKindOf, support));
	CHECK_FALSE(BitFlagsTest(b.excludeKindOf, troll));
	CHECK(b.includeNames == std::vector<std::string>{ "SUPPORT" });
	CHECK(b.excludeNames == std::vector<std::string>{ "TROLL" });
	Rotwk rotwk;
	Bfme1 bfme1;
	for (Game *game : { static_cast<Game *>(&rotwk), static_cast<Game *>(&bfme1) })
	{
		const ObjectFilter r = filterOf(*game);
		CHECK(BitFlagsTest(r.includeKindOf, infantry));
		CHECK(BitFlagsTest(r.includeKindOf, support));
		CHECK(BitFlagsTest(r.excludeKindOf, troll));
		CHECK(r.includeNames.empty());
		CHECK(r.excludeNames.empty());
	}
}

TEST_CASE("bfme2 ini parity: the two AI lists without an error give no value for a RotWK name (RW 0x8E02AF, 0x992693 / BFME2 0x8DBFF1, 0x98A617)")
{
	auto heuristic = [](Game &game, const std::string &name) {
		REQUIRE(game.load("Upgrade " + name + "\n  SkirmishAIHeuristic = " + name + "\nEnd\n") == "");
		const UpgradeTemplate *u = game.world.upgrades().findUpgrade(name);
		REQUIRE(u != nullptr);
		return u->m_skirmishAIHeuristic;
	};
	auto aiType = [](Game &game, const std::string &name) {
		REQUIRE(game.load("Object " + name + "\n  KindOf = INFANTRY\n  Behavior = AISpecialPowerUpdate ModuleTag_A\n    SpecialPowerAIType = " + name + "\n  End\nEnd\n") == "");
		const auto *data = moduleData<AISpecialPowerUpdateModuleData>(game.world, name.c_str());
		REQUIRE(data != nullptr);
		return data->m_specialPowerAIType;
	};
	Bfme2 bfme2;
	Rotwk rotwk;
	Bfme1 bfme1;
	const char *const heuristics[] = { "AI_UPGRADEHEURISTIC_IMPORTANT", "AI_UPGRADEHEURISTIC_BOILINGOIL", "AI_UPGRADEHEURISTIC_FACTORY_UNITUNLOCK",
		"AI_UPGRADEHEURISTIC_FORTRESS", "AI_UPGRADEHEURISTIC_ANTICAVALRY", "AI_UPGRADEHEURISTIC_ANTIARCHER", "AI_UPGRADEHEURISTIC_ANTISPECIAL",
		"AI_UPGRADEHEURISTIC_ANTIINFANTRY" };
	const int bfme2Heuristics[] = { 0, 1, 2, 3, -1, -1, -1, -1 }; // BFME2 0x8DC055 stops after 4 names, RW 0x8E0313 after 8
	for (int i = 0; i < 8; ++i)
	{
		CAPTURE(i);
		CHECK(heuristic(bfme2, heuristics[i]) == bfme2Heuristics[i]);
		CHECK(heuristic(rotwk, heuristics[i]) == i);
		CHECK(heuristic(bfme1, heuristics[i]) == i);
	}
	std::vector<int> bfme2Types(AI_SPECIAL_POWER_TYPE_COUNT, -1); // RW 0x9926F7 stops after 53 names
	std::iota(bfme2Types.begin(), bfme2Types.begin() + 41, 0);     // BFME2 0x98A67B after 41
	for (int i = 0; i < AI_SPECIAL_POWER_TYPE_COUNT; ++i)
	{
		CAPTURE(i);
		CHECK(aiType(bfme2, TheAISpecialPowerTypeNames[i]) == bfme2Types[(size_t)i]);
		CHECK(aiType(rotwk, TheAISpecialPowerTypeNames[i]) == i);
		CHECK(aiType(bfme1, TheAISpecialPowerTypeNames[i]) == i);
	}
}

TEST_CASE("bfme2 ini parity: the AI's kind SUPPORT is invalid in BFME2's combat chains and threat blocks (RW 0x8ED505 / BFME2 0x8E8DE7)")
{
	const std::string chain = "SkirmishAIData\n  CombatChainDefinition\n    Unit = INFANTRY\n    TargetTypes = ARCHER ";
	const std::string unit = "SkirmishAIData\n  CombatChainDefinition\n    Unit = ";
	const std::string threat = "Object Edition\n  KindOf = INFANTRY\n  ThreatBreakdown\n    AIKindOf = ";
	for (const std::string &head : { chain, unit, threat })
	{
		CAPTURE(head);
		int code = 0;
		CHECK(Bfme2().load(head + "SUPPORT\n  End\nEnd\n", &code) == "invalid AI_KINDOF");
		CHECK(code == 2);
		CHECK(Bfme2().load(head + "HERO\n  End\nEnd\n") == "");
		CHECK(Rotwk().load(head + "SUPPORT\n  End\nEnd\n") == "");
		CHECK(Bfme1().load(head + "SUPPORT\n  End\nEnd\n") == "");
	}
}

TEST_CASE("bfme2 ini parity: Create-a-Hero's UsableFactions and a macro's names follow the data's edition")
{
	const std::string usable = "Upgrade Upgrade_Edition\nEnd\nCreateAHeroSystem\n  CreateAHeroClass\n    UpgradeName = Upgrade_Edition\n    SubClass\n      UpgradeName = Upgrade_Edition\n      UsableFactions = Men Angmar\n    End\n  End\nEnd\n";
	CHECK(Bfme2().load(usable) == "UsableFactions: 'Angmar' is not a faction");
	CHECK(Rotwk().load(usable) == "");
	CHECK(Bfme1().load(usable) == "");
	const std::string macro = "#define EDITION_KINDS INFANTRY +TROLL\nObject Edition\n  KindOf = EDITION_KINDS\nEnd\n";
	CHECK(Bfme2().load(macro) == notInList("TROLL"));
	CHECK(Rotwk().load(macro) == "");
	const std::string edit = "Object Edition\n  KindOf = -siegeengine\nEnd\n"; // any case, as the scan
	CHECK(Bfme2().load(edit) == notInList("SIEGEENGINE"));
	CHECK(Rotwk().load(edit) == "");
	// BFME2 0x656499 -> 0x655D58: plain NONE ends the line; NONE inside a macro ends only that macro; an earlier unknown token fails before a later RotWK kind
	CHECK(Bfme2().load("Object Edition\n  KindOf = NONE TROLL\nEnd\n") == "");
	CHECK(Bfme2().load("#define NONE_THEN_TROLL NONE TROLL\nObject Edition\n  KindOf = NONE_THEN_TROLL INFANTRY\nEnd\n") == "");
	CHECK(Bfme2().load("#define NONE_ONLY NONE INFANTRY\nObject Edition\n  KindOf = NONE_ONLY TROLL\nEnd\n") == notInList("TROLL"));
	CHECK(Bfme2().load("Object Edition\n  KindOf = NotAKind TROLL\nEnd\n") == notInList("NotAKind"));
}

TEST_CASE("bfme2 ini parity: the module class only RotWK registers is unknown to BFME2's data (RW 0x659991)")
{
	const std::string text = "Object Edition\n  KindOf = INFANTRY\n  Behavior = SummonReplacementSpecialAbilityUpdate ModuleTag_A\n  End\nEnd\n";
	int code = 0;
	CHECK(Bfme2().load(text, &code).rfind("Unknown module class 'SummonReplacementSpecialAbilityUpdate'", 0) == 0);
	CHECK(code == 3);
	CHECK(Rotwk().load(text) == "");
	CHECK(Bfme1().load(text) == "");
	CHECK(IniEditionRules::hasModuleClass(GameEdition::BFME2_106, "SpecialAbilityUpdate"));
	CHECK(IniEditionRules::hasModuleClass(GameEdition::RotWK201, "SummonReplacementSpecialAbilityUpdate"));
}

// The client side. RotWK's subtractive decal is the shadow type 0x10000 (addShadow RW 0x49A2EB, flushDecals RW 0x50977A); BFME2's renderer has no such case
// (0x49A8D3, 0x509E11). It is asked for by these two names only
TEST_CASE("bfme2 client parity: no data of BFME2 asks for RotWK's subtractive decal")
{
	// an FXList's DynamicDecal (RW 0x5E05AB maps SUBTRACT to 0x10000; BFME2 0x5E0E43 has ADDITIVE and the rest)
	auto shader = [](const initest::FileList &legend, const char *name, int &out) {
		initest::Fixture files(legend);
		FXListStore store;
		files.env.blocks.registerBlock("FXList", [&store](INI *ini) {
			FXListStore *const outer = TheFXListStore;
			TheFXListStore = &store;
			const std::shared_ptr<void> restore(nullptr, [outer](void *) { TheFXListStore = outer; });
			ParseFXListDefinitionGlobal(ini);
		});
		const std::string error = firstLine(initest::loadError(files.env, "fxlist.ini", std::string("FXList Edition\n  DynamicDecal\n    Shader = ") + name + "\n  End\nEnd\n"));
		out = -1;
		if (const FXList *list = store.findFXList("Edition"); error.empty() && list && list->nuggets().size() == 1)
		{
			out = dynamic_cast<const DynamicDecalFXNugget &>(*list->nuggets()[0]).m_shader;
		}
		return error;
	};
	int value = 0;
	CHECK(shader({ kLegend, kAwards }, "SUBTRACT", value) == notInList("SUBTRACT"));
	CHECK(shader({ kLegend, kAwards }, "ADDITIVE", value) == "");
	CHECK(value == 1);
	CHECK(shader({ kLegend, kAwards, kExpansion }, "SUBTRACT", value) == "");
	CHECK(value == 2);
	CHECK(shader({ kLegend }, "SUBTRACT", value) == "");
	CHECK(value == 2);

	// a radius cursor of the in-game UI
	const std::pair<std::string, std::string> ui{ "Data\\INI\\InGameUI.ini", "InGameUI\r\n  RadiusCursorTemplate Edition\r\n    Style = SHADOW_SUBTRACT_DECAL_DYNAMIC\r\n  End\r\nEnd\r\n" };
	std::string error;
	RadiusCursorTemplates bfme2, rotwk;
	initest::Fixture bfme2Files({ kLegend, kAwards, ui }), rotwkFiles({ kLegend, kAwards, kExpansion, ui });
	CHECK_FALSE(bfme2.load(bfme2Files.fsys, &error));
	CHECK(firstLine(error) == "data\\ini\\ingameui.ini: " + notInList("SHADOW_SUBTRACT_DECAL_DYNAMIC"));
	REQUIRE(rotwk.load(rotwkFiles.fsys, &error));
	REQUIRE(rotwk.find("Edition") != nullptr);
	CHECK(rotwk.find("Edition")->style == 0x10000); // the type the shared decal renderer draws subtractively
}

TEST_CASE("bfme2 ini parity: the edition belongs to one load: an error, a load inside a load and another thread leave the outer one's")
{
	using IniEditionRules::loadEdition;
	CHECK(loadEdition() == GameEdition::RotWK201);
	Bfme2 bfme2;
	Rotwk rotwk;
	std::vector<GameEdition> seen;
	bfme2.world.iniEnvironment().blocks.registerBlock("EditionProbe", [&](INI *) {
		seen.push_back(loadEdition());
		CHECK(rotwk.load("EditionProbe\n") == "");
		seen.push_back(loadEdition());
		std::thread([&] { seen.push_back(loadEdition()); }).join();
		CHECK(rotwk.load(std::string(kObjectKind) + "NotAKind\nEnd\nNoSuchBlock\n") != "");
		seen.push_back(loadEdition());
	});
	rotwk.world.iniEnvironment().blocks.registerBlock("EditionProbe", [&](INI *) { seen.push_back(loadEdition()); });
	CHECK(bfme2.load("EditionProbe\n") == "");
	const GameEdition b = GameEdition::BFME2_106, r = GameEdition::RotWK201;
	CHECK(seen == std::vector<GameEdition>{ b, r, b, r, b });
	CHECK(loadEdition() == r);
	CHECK(bfme2.load(std::string(kPowerEnum) + "SPECIAL_AOE_ATTACK_HEAL\nEnd\n") == notInList("SPECIAL_AOE_ATTACK_HEAL"));
	CHECK(loadEdition() == r); // an error ends the load too
	CHECK(INI::scanIndexList("SUPPORT", TheKindOfNames) == 218); // no INI load: the engine's own lookups know every name
}
