// OpenBFME unit tests. GPL-3.0.
// AIArsenal (Commander v2): what a unit can do is read from its templates, and the time the numbers give for a duel is the time the engine takes.

#include "doctest.h"

#include "CombatTestUtil.h"
#include "HudTestUtil.h"
#include "StealthArena.h"

#include "Common/SpecialPower.h"
#include "GameLogic/AttributeModifiers.h"
#include "GameLogic/ExperienceLevels.h"
#include "GameLogic/Module/MaxHealthUpgrade.h"
#include "GameLogic/Module/SpecialAbilityModules.h"
#include "GameLogic/Module/SpecialPowerModules.h"
#include "GameLogic/Module/SquishCollide.h"
#include "GameLogic/SkirmishAI/AIArsenal.h"
#include "GameLogic/WeaponSet.h"

#include <cstdlib>
#include <string>
#include <vector>

namespace
{
const char kFighters[] =
	"ChildObject PaidSwordsman Swordsman\n"
	"  BuildCost = 100\n"
	"End\n"
	"ChildObject DearSwordsman Swordsman\n"
	"  BuildCost = 200\n"
	"End\n"
	"ChildObject PaidDummy Dummy\n"
	"  BuildCost = 100\n"
	"End\n"
	"ChildObject PaidArcher Archer\n"
	"  BuildCost = 100\n"
	"End\n"
	"ChildObject PaidHorde SwordHorde\n"
	"  BuildCost = 600\n"
	"End\n";

AIArsenal::Fighter read(GameLogic &logic, const std::string &name)
{
	const ThingTemplate *tt = logic.things().findTemplate(name);
	REQUIRE_MESSAGE(tt != nullptr, name);
	return AIArsenal::read(logic, *tt, UpgradeMaskType{}, false);
}
} // namespace

TEST_CASE("ai arsenal: men, health, reach and pace come from the templates")
{
	combattest::CombatWorld w(kFighters);
	const AIArsenal::Fighter one = read(*w.logic, "PaidSwordsman"), archer = read(*w.logic, "PaidArcher"), horde = read(*w.logic, "PaidHorde");
	CHECK(one.cost == 100);
	CHECK(one.health() == 100);
	CHECK(one.range == 11);
	CHECK(one.speed == 1100); // 55 a second, 5 frames a second
	CHECK(archer.health() == 60);
	CHECK(archer.range == 200);
	REQUIRE(horde.men.size() == 1);
	CHECK(horde.men[0].count == 6);
	CHECK(horde.health() == 600);
}

TEST_CASE("ai arsenal: an upgrade that only adds health counts, as the engine adds it")
{
	combattest::CombatWorld w(kFighters);
	MaxHealthUpgrade::registerClass(w.w.modules);
	const std::string error = w.w.load("Upgrade Upgrade_Hides\n  Type = OBJECT\nEnd\n"
									   "ChildObject ToughSwordsman Swordsman\n"
									   "  BuildCost = 100\n"
									   "  Behavior = MaxHealthUpgrade ModuleTag_Hides\n"
									   "    TriggeredBy = Upgrade_Hides\n"
									   "    AddMaxHealth = 50\n"
									   "  End\n"
									   "End\n",
		INI_LOAD_OVERWRITE, "mod.ini");
	REQUIRE_MESSAGE(error.empty(), error);
	const UpgradeTemplate *hides = TheUpgradeCenter->findUpgrade("Upgrade_Hides");
	REQUIRE(hides != nullptr);
	UpgradeMaskType held{};
	held.set((unsigned)hides->getMaskBit());
	CHECK(read(*w.logic, "ToughSwordsman").health() == 100);
	CHECK(AIArsenal::read(*w.logic, *w.logic->things().findTemplate("ToughSwordsman"), held, false).health() == 150);
	Object *man = w.unit("ToughSwordsman", 'A', 500, 500);
	REQUIRE(man != nullptr);
	man->giveUpgrade("Upgrade_Hides");
	CHECK(man->getBodyModule()->getMaxHealth() == 150.0f);
}

TEST_CASE("ai arsenal: the blows on paper are the blows in the engine")
{
	struct Timing
	{
		int windUp, delay, firing, frames; ///< milliseconds of the weapon; frames from blow to blow
	};
	for (const Timing &t : { Timing{ 0, 200, 0, 3 }, Timing{ 0, 400, 0, 3 }, Timing{ 0, 1000, 0, 7 }, Timing{ 0, 1200, 600, 7 }, Timing{ 0, 400, 1000, 7 }, Timing{ 400, 1400, 0, 10 },
			 Timing{ 600, 1000, 200, 9 }, Timing{ 600, 1200, 0, 9 }, Timing{ 600, 2000, 200, 13 }, Timing{ 1000, 1000, 200, 11 } })
	{
		INFO("wind-up " << t.windUp << ", delay " << t.delay << ", firing " << t.firing);
		const std::string ini = std::string(kFighters) + "Weapon TimedWeapon\n  AttackRange = 11.5\n  MeleeWeapon = Yes\n  DelayBetweenShots = " + std::to_string(t.delay)
			+ "\n  PreAttackDelay = " + std::to_string(t.windUp) + "\n  PreAttackType = PER_SHOT\n  FiringDuration = " + std::to_string(t.firing)
			+ "\n  DamageNugget\n    Damage = 10\n    Radius = 0.0\n    DelayTime = 0\n    DamageType = SLASH\n    DeathType = NORMAL\n  End\nEnd\n"
			  "ChildObject TimedMan Swordsman\n  BuildCost = 100\n  WeaponSet\n    Conditions = None\n    Weapon = PRIMARY TimedWeapon\n  End\nEnd\n";
		combattest::CombatWorld w(ini.c_str());
		// 10 SLASH against PlainArmor's 50 %
		CHECK(AIArsenal::damagePerFrame(*w.logic, read(*w.logic, "TimedMan"), read(*w.logic, "PaidDummy")) == 5 * 1000 / t.frames);
		Object *attacker = w.unit("TimedMan", 'A', 500, 500);
		Object *victim = w.unit("PaidDummy", 'B', 514, 500);
		const ObjectID id = victim->getID();
		REQUIRE(attacker->getAIUpdateInterface()->aiAttackObject(victim, CMD_FROM_PLAYER));
		std::vector<std::uint32_t> blows;
		float health = victim->getBodyModule()->getHealth();
		for (int i = 0; i < 400 && w.logic->findObjectByID(id); ++i)
		{
			w.frames(1);
			const Object *still = w.logic->findObjectByID(id);
			const float now = still ? still->getBodyModule()->getHealth() : 0.0f;
			if (now < health)
			{
				CHECK(health - now == 5.0f);
				health = now;
				blows.push_back(w.logic->getFrame());
			}
		}
		REQUIRE(blows.size() == 20);
		CHECK(blows.back() - blows.front() == 19u * (unsigned)t.frames);
	}
}

TEST_CASE("ai arsenal: a warhead that asks who its victim is meets an enemy of the side he is on")
{
	auto harm = [](const std::string &scalar, bool evil) {
		const std::string ini = std::string(kFighters) + "Weapon AskingWeapon\n  AttackRange = 11.5\n  MeleeWeapon = Yes\n  DelayBetweenShots = 1000\n  DamageNugget\n    Damage = 70\n    Radius = 0.0\n"
			"    DelayTime = 0\n    DamageType = SLASH\n    DeathType = NORMAL\n    DamageScalar = " + scalar + "\n  End\nEnd\n"
			"ChildObject AskingMan Swordsman\n  BuildCost = 100\n  WeaponSet\n    Conditions = None\n    Weapon = PRIMARY AskingWeapon\n  End\nEnd\n";
		combattest::CombatWorld w(ini.c_str());
		const AIArsenal::Fighter victim = AIArsenal::read(*w.logic, *w.logic->things().findTemplate("PaidDummy"), UpgradeMaskType{}, evil);
		return AIArsenal::damagePerFrame(*w.logic, read(*w.logic, "AskingMan"), victim);
	};
	CHECK(harm("0% ALL ALLIES", false) == 5000); // 70 against PlainArmor's 50 %, every 7 frames: what spares friends hurts enemies in full
	CHECK(harm("0% ALL ENEMIES", false) == 0);
	CHECK(harm("200% ALL ENEMIES", false) == 10000);
	CHECK(harm("200% ALL EVIL", true) == 10000);
	CHECK(harm("200% ALL EVIL", false) == 5000);
}

TEST_CASE("ai arsenal: a rock bursts on the walls of a wide building, where the data leaves less of its blow")
{
	const std::string warhead = "Weapon FadingWarhead\n  DamageNugget\n    Damage = 600\n    DamageTaperOff = 50\n    Radius = 50\n    DelayTime = 0\n    DamageType = SIEGE\n    DeathType = NORMAL\n  End\nEnd\n"
		"Weapon RockWeapon\n  AttackRange = 200\n  DelayBetweenShots = 1000\n  ProjectileNugget\n    ProjectileTemplateName = Stone\n    WarheadTemplateName = FadingWarhead\n  End\nEnd\n"
		"Weapon FistWeapon\n  AttackRange = 11.5\n  MeleeWeapon = Yes\n  DelayBetweenShots = 1000\n  DamageNugget\n    Damage = 600\n    DamageTaperOff = 50\n    Radius = 50\n    DelayTime = 0\n"
		"    DamageType = SIEGE\n    DeathType = NORMAL\n  End\nEnd\n";
	auto man = [](const std::string &name, const std::string &weapon) {
		return "ChildObject " + name + " Swordsman\n  BuildCost = 100\n  WeaponSet\n    Conditions = None\n    Weapon = PRIMARY " + weapon + "\n  End\nEnd\n";
	};
	auto house = [](const std::string &name, int radius) {
		const std::string r = std::to_string(radius);
		return "Object " + name + "\n  KindOf = STRUCTURE IMMOBILE SELECTABLE\n  BuildCost = 500\n  Geometry = CYLINDER\n  GeometryMajorRadius = " + r + "\n  GeometryMinorRadius = " + r
			+ "\n  GeometryHeight = 20\n  ArmorSet\n    Conditions = None\n    Armor = NoArmor\n  End\n  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 5000\n  End\nEnd\n";
	};
	combattest::CombatWorld w((kFighters + warhead + man("Thrower", "RockWeapon") + man("Boxer", "FistWeapon") + house("Hut", 40) + house("Hall", 100) + house("Keep", 200)).c_str());
	auto blow = [&](const char *by, const char *at) { return AIArsenal::damagePerFrame(*w.logic, read(*w.logic, by), read(*w.logic, at)); };
	CHECK(blow("Thrower", "Hut") == (600 - 550 * 14 / 50) * 1000 / 7);  // 35 % of the radius from the middle, a shot every 7 frames
	CHECK(blow("Thrower", "Hall") == (600 - 550 * 35 / 50) * 1000 / 7);
	CHECK(blow("Thrower", "Keep") == 50 * 1000 / 7);                    // never less than the data's rim
	CHECK(blow("Boxer", "Keep") == 600 * 1000 / 7);                     // no projectile: the blow is as strong as its victim is near
}

TEST_CASE("ai arsenal: the weapon meant for a kind of victim is the one that counts against it")
{
	auto harm = [](const std::string &line) {
		auto weapon = [](const std::string &name, int damage) {
			return "Weapon " + name + "\n  AttackRange = 11.5\n  MeleeWeapon = Yes\n  DelayBetweenShots = 1000\n  DamageNugget\n    Damage = " + std::to_string(damage)
				+ "\n    Radius = 0.0\n    DelayTime = 0\n    DamageType = SIEGE\n    DeathType = NORMAL\n  End\nEnd\n";
		};
		const std::string ini = kFighters + weapon("StrongWeapon", 140) + weapon("MeantWeapon", 70) + "ChildObject TwoHanded Swordsman\n  BuildCost = 100\n  WeaponSet\n    Conditions = None\n"
			"    Weapon = PRIMARY StrongWeapon\n    Weapon = SECONDARY MeantWeapon\n" + line + "  End\nEnd\n";
		combattest::CombatWorld w(ini.c_str());
		return AIArsenal::damagePerFrame(*w.logic, read(*w.logic, "TwoHanded"), read(*w.logic, "PaidDummy"));
	};
	CHECK(harm("") == 20000);
	CHECK(harm("    OnlyAgainst = SECONDARY INFANTRY\n") == 10000);
	CHECK(harm("    OnlyAgainst = SECONDARY STRUCTURE\n") == 20000);
	CHECK(harm("    PreferredAgainst = SECONDARY INFANTRY\n") == 10000);
	CHECK(harm("    PreferredAgainst = SECONDARY INFANTRY\n    OnlyAgainst = PRIMARY INFANTRY\n") == 10000);
}

TEST_CASE("ai arsenal: what a level adds counts once, armour never more than the data allows, and of one category what lasts longest where the data says so")
{
	ExperienceLevelSystem levels;
	AttributeModifierStore modifiers;
	struct Stores
	{
		ExperienceLevelSystem *levels = TheExperienceLevelSystem;
		AttributeModifierStore *modifiers = TheAttributeModifierStore;
		~Stores()
		{
			TheExperienceLevelSystem = levels;
			TheAttributeModifierStore = modifiers;
		}
	} before;
	TheExperienceLevelSystem = &levels;
	TheAttributeModifierStore = &modifiers;
	combattest::CombatWorld w((std::string(kFighters) + "Weapon HeavyWeapon\n  AttackRange = 11.5\n  MeleeWeapon = Yes\n  DelayBetweenShots = 1000\n  DamageNugget\n    Damage = 700\n    Radius = 0.0\n"
		"    DelayTime = 0\n    DamageType = SIEGE\n    DeathType = NORMAL\n  End\nEnd\n"
		"ChildObject HeavyMan Swordsman\n  BuildCost = 100\n  WeaponSet\n    Conditions = None\n    Weapon = PRIMARY HeavyWeapon\n  End\nEnd\n").c_str());
	levels.registerBlocks(w.w.fx.env.blocks);
	modifiers.registerBlock(w.w.fx.env.blocks);
	const std::string error = w.w.load("ModifierList Thicker\n  Category = SPELL\n  Duration = 0\n  Modifier = ARMOR 50%\nEnd\n"
		"ModifierList Stronger\n  Category = LEVEL\n  Duration = 0\n  Modifier = HEALTH 1000\nEnd\n"
		"ModifierList Thickest\n  Category = SPELL\n  Duration = 0\n  Modifier = ARMOR 40%\nEnd\n"
		"ModifierList Passing\n  Category = SPELL\n  Duration = 5000\n  Modifier = ARMOR 50%\nEnd\n"
		"ModifierList Lasting\n  Category = SPELL\n  Duration = 0\n  ReplaceInCategoryIfLongest = Yes\n  Modifier = ARMOR 25%\nEnd\n"
		"ModifierList Brief\n  Category = SPELL\n  Duration = 5000\n  ReplaceInCategoryIfLongest = Yes\n  Modifier = ARMOR 50%\nEnd\n"
		"Object Shaft\n  KindOf = STRUCTURE IMMOBILE SELECTABLE\n  BuildCost = 300\n  Geometry = CYLINDER\n  GeometryMajorRadius = 20\n  GeometryMinorRadius = 20\n  GeometryHeight = 20\n"
		"  ArmorSet\n    Conditions = None\n    Armor = NoArmor\n  End\n  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 2000\n  End\n"
		"  Behavior = AttributeModifierPoolUpdate ModuleTag_Pool\n  End\nEnd\n"
		"ExperienceLevel ShaftLevel1\n  TargetNames = Shaft\n  RequiredExperience = 1\n  Rank = 1\nEnd\n"
		"ExperienceLevel ShaftLevel2\n  TargetNames = Shaft\n  RequiredExperience = 50\n  Rank = 2\n  AttributeModifiers = Thicker Stronger\nEnd\n"
		"ExperienceLevel ShaftLevel3\n  TargetNames = Shaft\n  RequiredExperience = 100\n  Rank = 3\n  AttributeModifiers = Thicker Stronger\nEnd\n"
		"ExperienceLevel ShaftLevel4\n  TargetNames = Shaft\n  RequiredExperience = 200\n  Rank = 4\n  AttributeModifiers = Thickest\nEnd\n"
		"ChildObject Tower Shaft\nEnd\n"
		"ExperienceLevel TowerLevel1\n  TargetNames = Tower\n  RequiredExperience = 1\n  Rank = 1\n  AttributeModifiers = Passing\nEnd\n"
		"ExperienceLevel TowerLevel2\n  TargetNames = Tower\n  RequiredExperience = 50\n  Rank = 2\n  AttributeModifiers = Lasting\nEnd\n"
		"ExperienceLevel TowerLevel3\n  TargetNames = Tower\n  RequiredExperience = 100\n  Rank = 3\n  AttributeModifiers = Brief\nEnd\n", INI_LOAD_OVERWRITE, "shaft.ini");
	REQUIRE_MESSAGE(error.empty(), error);
	w.logic->settings().attributeModifierArmorMaxBonus = 0.75f;
	w.frames(1); // in the first frame no modifier counts
	const AIArsenal::Fighter man = read(*w.logic, "HeavyMan");
	struct Level
	{
		const char *of;
		int rank, blow, health;
	};
	// Tower: Lasting drives Passing out, and Brief does not get in
	for (const Level &level : { Level{ "Shaft", 1, 700, 2000 }, Level{ "Shaft", 2, 350, 3000 }, Level{ "Shaft", 3, 350, 3000 }, Level{ "Shaft", 4, 175, 3000 },
			 Level{ "Tower", 1, 350, 2000 }, Level{ "Tower", 2, 525, 2000 }, Level{ "Tower", 3, 525, 2000 } })
	{
		INFO(level.of << " level " << level.rank);
		const AIArsenal::Fighter shaft = AIArsenal::read(*w.logic, *w.logic->things().findTemplate(level.of), UpgradeMaskType{}, false, level.rank);
		CHECK(shaft.health() == level.health);
		CHECK(AIArsenal::damagePerFrame(*w.logic, man, shaft) == level.blow * 1000 / 7); // a blow every 7 frames
		// and so it is in the engine
		Object *real = w.unit(level.of, 'B', 500, 500);
		for (const ExperienceLevelTemplate *l : *levels.levelsFor(level.of))
		{
			for (size_t i = 0; l->m_rank <= level.rank && i < l->m_attributeModifiers.size(); ++i)
			{
				const std::string &list = l->m_attributeModifiers[i];
				CHECK(real->addAttributeModifier(list, -1) == (list != "Brief"));
			}
		}
		CHECK(real->getBodyModule()->getMaxHealth() == (float)level.health);
		DamageInfo blow;
		blow.m_input.m_damageType = DAMAGE_SIEGE;
		blow.m_input.m_deathType = DEATH_NORMAL;
		blow.m_input.m_amount = 700.0f;
		const float whole = real->getBodyModule()->getHealth();
		real->attemptDamage(blow);
		CHECK(whole - real->getBodyModule()->getHealth() == (float)level.blow);
		w.logic->destroyObject(real);
		w.frames(1);
	}
}

TEST_CASE("ai arsenal: the trade is even between equals, turns with the price, and is what the other side loses")
{
	combattest::CombatWorld w(kFighters);
	const AIArsenal::Fighter one = read(*w.logic, "PaidSwordsman"), dear = read(*w.logic, "DearSwordsman"), archer = read(*w.logic, "PaidArcher"), dummy = read(*w.logic, "PaidDummy");
	CHECK(AIArsenal::trade(*w.logic, one, one) == 1000);
	CHECK(AIArsenal::trade(*w.logic, one, dear) == 4000); // twice the men against half of them: Lanchester's square
	CHECK(AIArsenal::trade(*w.logic, dear, one) == 250);
	CHECK(AIArsenal::trade(*w.logic, one, dummy) == AIArsenal::kMost); // it cannot strike back
	CHECK(AIArsenal::trade(*w.logic, dummy, one) == AIArsenal::kLeast);
	const long long there = AIArsenal::trade(*w.logic, archer, one), back = AIArsenal::trade(*w.logic, one, archer);
	CHECK(std::abs(there * back - 1000000) < 5000); // tolerance: both are rounded to a thousandth
	AIArsenal::Tuning silent;
	silent.freeShots = 0;
	// tolerance: relational check; free shots before contact strictly raise the archer's trade
	CHECK(AIArsenal::trade(*w.logic, archer, one, silent) < there);
}

TEST_CASE("ai arsenal: in a battle a unit is worth more the farther it reaches, an engine only beyond the ground it cannot hit")
{
	combattest::CombatWorld w(kFighters);
	const AIArsenal::Fighter sword = read(*w.logic, "PaidSwordsman"), archer = read(*w.logic, "PaidArcher");
	CHECK(AIArsenal::fromAfar(sword, 0) == 1000);
	CHECK(AIArsenal::fromAfar(archer, 0) == 1000);
	CHECK(AIArsenal::fromAfar(sword, 1000) == 1110); // range 11
	CHECK(AIArsenal::fromAfar(archer, 1000) == 3000); // 200
	CHECK(AIArsenal::fromAfar(archer, 500) == 2000);
	AIArsenal::Fighter engine = archer;
	engine.range = 450;
	REQUIRE(!engine.men.front().weapons.empty());
	engine.men.front().weapons.front().minRange = 150;
	CHECK(AIArsenal::fromAfar(engine, 1000) == 4000);
	engine.range = 2000;
	CHECK(AIArsenal::fromAfar(engine, 1000) == 6000); // kFarthest
	engine.structure = true;
	CHECK(AIArsenal::fromAfar(engine, 1000) == 1000);
}

TEST_CASE("ai arsenal retail: the counters of the loaded data, before one of the units exists")
{
	if (!hudtest::haveWorld("ai arsenal"))
	{
		return;
	}
	stealthtest::Arena a(hudtest::shared());
	GameLogic &logic = a.logic;
	auto trade = [&](const char *x, const char *y) { return AIArsenal::trade(logic, read(logic, x), read(logic, y)); };
	// tolerance: directional counter property, independent of exact model tuning
	CHECK(trade("GondorTowerShieldGuardHorde", "RohanRohirrimHorde") > 1500);
	// tolerance: directional counter property, independent of exact model tuning
	CHECK(trade("RohanRohirrimHorde", "GondorArcherHorde") > 1500);
	const AIArsenal::Fighter guard = read(logic, "GondorTowerShieldGuardHorde"), keep = read(logic, "MenFortress"), ram = read(logic, "GondorTrebuchet"), bow = read(logic, "GondorArcherHorde");
	CHECK(guard.cost > 0); // tolerance: confirms the loaded retail horde carries a positive build cost
	CHECK(keep.structure);
	// tolerance: directional siege-vs-structure check; one siege engine razes far more than a horde of archers
	CHECK(AIArsenal::damagePerFrame(logic, ram, keep) > 2 * AIArsenal::damagePerFrame(logic, bow, keep));
	// both higher levels of a goblin mine name the same armour, which it has once
	const ThingTemplate *mine = logic.things().findTemplate("WildMineShaft");
	REQUIRE(mine != nullptr);
	auto shaft = [&](int rank) { return AIArsenal::damagePerFrame(logic, guard, AIArsenal::read(logic, *mine, UpgradeMaskType{}, true, rank)); };
	CHECK(std::abs(shaft(1) - 2 * shaft(2)) < 200); // tolerance: every man's part is rounded, 15 men
	CHECK(shaft(2) == shaft(3));
	// an upgrade is seen without being bought: heavy armour lets less through
	const UpgradeTemplate *armor = TheUpgradeCenter->findUpgrade("Upgrade_GondorHeavyArmor");
	REQUIRE(armor != nullptr);
	const ThingTemplate *fighters = logic.things().findTemplate("GondorFighterHorde");
	const AIArsenal::Fighter plain = AIArsenal::read(logic, *fighters, UpgradeMaskType{}, false), clad = AIArsenal::read(logic, *fighters, armor->grantMask(), false);
	// tolerance: relational check; heavy armor strictly reduces incoming arrow damage
	CHECK(AIArsenal::damagePerFrame(logic, bow, clad) < AIArsenal::damagePerFrame(logic, bow, plain));
}

namespace
{
// what the paper says of a man against the object the engine made of the same template
void compare(const AIArsenal::Fighter &f, const Object &man)
{
	REQUIRE(f.men.size() == 1);
	const AIArsenal::Man &paper = f.men[0];
	CHECK(paper.crusher == ObjectCrush::crusherLevel(man));
	CHECK(paper.crushable == ObjectCrush::crushableLevel(man));
	CHECK(paper.armor == dynamic_cast<const ActiveBody *>(man.getBodyModule())->currentArmor());
	const WeaponTemplateSet *set = man.getWeapons()->templateSet();
	REQUIRE(set != nullptr);
	REQUIRE(set->m_template[0] != nullptr);
	REQUIRE(!paper.weapons.empty());
	CHECK(paper.weapons[0].range == (int)set->m_template[0]->m_attackRange);
}
} // namespace

TEST_CASE("ai arsenal: a man who is mounted when he is made counts as a rider, one who needs an ability for it as on foot")
{
	combattest::CombatWorld w;
	SpecialPowerStore powers, *savedPowers = TheSpecialPowerStore;
	TheSpecialPowerStore = &powers;
	w.w.fx.env.blocks.registerBlock("SpecialPower", [](INI *ini) { SpecialPowerStore::parseSpecialPowerDefinitionGlobal(ini); });
	SpecialAbilityModules::registerAll(w.w.modules);
	SpecialPowerModules::registerAll(w.w.modules);
	auto rider = [](const std::string &name, const std::string &atOnce) {
		return "Object " + name + "\n KindOf = INFANTRY SELECTABLE CAN_ATTACK\n BuildCost = 100\n CrusherLevel = 0\n MountedCrusherLevel = 2\n CrushableLevel = 1\n MountedCrushableLevel = 3\n"
			" ArmorSet\n  Conditions = None\n  Armor = NoArmor\n End\n ArmorSet\n  Conditions = MOUNTED\n  Armor = PlainArmor\n End\n"
			" WeaponSet\n  Conditions = None\n  Weapon = PRIMARY SwordWeapon\n End\n WeaponSet\n  Conditions = MOUNTED\n  Weapon = PRIMARY BowWeapon\n End\n"
			" Body = ActiveBody BodyTag\n  MaxHealth = 100\n End\n Behavior = AIUpdateInterface AiTag\n End\n"
			" Behavior = SpecialPowerModule PowerTag\n  SpecialPowerTemplate = SpecialAbilityTestMount\n  UpdateModuleStartsAttack = Yes\n End\n"
			" Behavior = ToggleMountedSpecialAbilityUpdate MountTag\n  SpecialPowerTemplate = SpecialAbilityTestMount\n  TriggerInstantlyOnCreate = " + atOnce + "\n End\n"
			" LocomotorSet\n  Locomotor = WalkerLoco\n  Condition = SET_NORMAL\n  Speed = 40\n End\n LocomotorSet\n  Locomotor = WalkerLoco\n  Condition = SET_MOUNTED\n  Speed = 90\n End\nEnd\n";
	};
	const std::string err = w.w.load("SpecialPower SpecialAbilityTestMount\n  Enum = SPECIAL_TOGGLE_MOUNTED\nEnd\n" + rider("BornRider", "Yes") + rider("LateRider", "No"));
	REQUIRE_MESSAGE(err.empty(), err);
	for (const bool rides : { true, false })
	{
		const char *name = rides ? "BornRider" : "LateRider";
		INFO(name);
		const AIArsenal::Fighter f = read(*w.logic, name);
		Object *made = w.unit(name, 'A', 500, rides ? 500.0f : 700.0f);
		made->friend_onBuildComplete();
		compare(f, *made);
		CHECK(f.men[0].crusher == (rides ? 2 : 0));
		CHECK(f.men[0].crushable == (rides ? 3 : 1));
		CHECK(f.men[0].armor->m_name == (rides ? "PlainArmor" : "NoArmor"));
		CHECK(f.range == (rides ? 200 : 11));
		CHECK(made->getAIUpdateInterface()->locomotorSetSpeed() == (rides ? 90.0f : 40.0f));
		CHECK(f.speed == (rides ? 1800 : 800)); // hundredths a frame
	}
	TheSpecialPowerStore = savedPowers;
}

TEST_CASE("ai arsenal retail: the riders of the loaded data are on paper what a building makes of them")
{
	if (!hudtest::haveWorld("ai arsenal"))
	{
		return;
	}
	stealthtest::Arena a(hudtest::shared());
	float y = 300;
	auto check = [&](const char *name, int crusher) {
		INFO(name);
		const AIArsenal::Fighter f = read(a.logic, name);
		Object *made = a.place(name, 0, 500, y += 150);
		made->friend_onBuildComplete();
		const std::vector<Object *> men = stealthtest::membersOf(*made);
		compare(f, men.empty() ? *made : *men[0]);
		CHECK(f.men[0].crusher == crusher);
		CHECK(f.speed == (int)(made->getAIUpdateInterface()->locomotorSetSpeed() * 20)); // hundredths a frame
	};
	// TriggerInstantlyOnCreate: mounted when they are made
	check("AngmarWitchking", 1);
	check("MordorMouthOfSauron", 1);
	check("MordorBlackRiderHorde", 1);
	// heroes with a horse they have to call
	for (const char *name : { "RohanTheoden", "RohanEomer", "GondorGandalf", "ElvenGlorfindel", "WildGoblinKing" })
	{
		REQUIRE(CrushTemplateInfo::of(*a.logic.things().findTemplate(name)).mountedCrusherLevel == 1);
		check(name, 0);
	}
	// who never dismounts
	check("RohanRohirrimHorde", 1);
}
