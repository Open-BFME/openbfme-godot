// OpenBFME unit tests: what combat and weapons do differently in BFME2 1.06 and RotWK 2.01 (GameLogic/Combat/CombatEditionRules.h, docs/EDITIONS.md).
//
// Read in both game.dat files; each test runs the same scene under both editions, and on BFME1 data, which keeps RotWK's rules (docs/BFME1.md, S-5017):
//   * a SUICIDE weapon kills its shooter in RotWK (RW 0x90E603 .. 0x90E61A); in BFME2 the shooter takes the damage (BFME2 0x908493 .. 0x908497);
//   * a nugget reaches a battalion or its men by AffectHordes / AffectHordeMembers in RotWK only (RW 0x9100A3, 0x90EB15, 0x90F193; BFME2 0x909E76, 0x908987,
//     0x908FA8);
//   * ParalyzeNugget's immunity status and FreezeAnimation are RotWK's (RW 0x90F0F4, 0x90F356; BFME2 0x908F1E, 0x908FA8);
//   * DoNotRandomizeMidpoint is RotWK's (RW 0x86107E; BFME2 0x85E04A);
//   * a weapon change or a special weapon's model condition reaches a battalion's men in RotWK only (RW 0x8C8420, 0x895F4A; BFME2 0x8C40BA, 0x89283E);
//   * the target search passes over plain wall pieces in RotWK only (RW 0x700C55; BFME2 0x6FF5F9);
//   * a player's orders match and free the speeds of a group in RotWK only (RW 0x77AAEE, 0x76FD04; BFME2 0x778584, 0x777F55);
//   * the computer draws FormationAttack, PincerAttack and FeintAttack in RotWK only (RW 0x90BE31; BFME2 0x905E5D).
// No game files are needed.

#include "doctest.h"
#include "CombatTestUtil.h"

#include "Common/GameEdition.h"
#include "Common/SpecialPower.h"
#include "GameClient/FormationAssistant.h"
#include "GameLogic/AI/AIClosestEnemy.h"
#include "GameLogic/AI/AIGroup.h"
#include "GameLogic/AI/WeaponCommands.h"
#include "GameLogic/AttributeModifiers.h"
#include "GameLogic/Combat/CombatEditionRules.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Combat/WeaponDelivery.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/Module/SpecialAbilityModules.h"
#include "GameLogic/Module/SpecialPowerModules.h"
#include "GameLogic/Module/WeaponChangeSpecialPower.h"
#include "GameLogic/Object/AttributeModifierPool.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ScriptEngine/AttackPriority.h"
#include "GameLogic/ScriptEngine/ScriptEngine.h"
#include "GameLogic/SkirmishAI/AITacticalAI.h"

#include <string>
#include <vector>

using namespace combattest;

namespace
{
const char kParityPowers[] = R"ini(
SpecialPower CwpPower
 Enum = SPECIAL_AT_VISIBLE_OBJECT
 ReloadTime = 0
End

ModifierList CwpWeak
 Category = DEBUFF
 Duration = 600000
 Modifier = DAMAGE_MULT 50%
End

; HordeContain keeps a list of this category to the battalion object in both games (RW 0x870EB5, BFME2 0x86DBD8)
ModifierList CwpRank
 Category = LEVEL
 Duration = 600000
 Modifier = DAMAGE_MULT 50%
End

; 10 SLASH against a PlainArmor (SLASH 50%) is 5
Weapon CwpSuicide
 RadiusDamageAffects = ALLIES ENEMIES SELF SUICIDE
 DamageNugget
  Damage = 10
  Radius = 20
  DamageType = SLASH
  DeathType = NORMAL
 End
End

Weapon CwpShock
 RadiusDamageAffects = ENEMIES
 MetaImpactNugget
  ShockWaveAmount = 100.0
  ShockWaveRadius = 200.0
  ShockWaveTaperOff = 1.0
  AffectHordes = Yes
 End
End

Weapon CwpShockMenOnly
 RadiusDamageAffects = ENEMIES
 MetaImpactNugget
  ShockWaveAmount = 100.0
  ShockWaveRadius = 200.0
  ShockWaveTaperOff = 1.0
 End
End

Weapon CwpWeaken
 RadiusDamageAffects = ENEMIES
 AttributeModifierNugget
  AttributeModifier = CwpWeak
  AffectHordeMembers = Yes
 End
End

Weapon CwpOutrank
 RadiusDamageAffects = ENEMIES
 AttributeModifierNugget
  AttributeModifier = CwpRank
  AntiCategories = LEADERSHIP
  AffectHordeMembers = Yes
 End
End

Weapon CwpStun
 RadiusDamageAffects = ENEMIES
 ParalyzeNugget
  Duration = 2000
  AffectHordeMembers = Yes
 End
End

Weapon CwpFreeze
 RadiusDamageAffects = ENEMIES
 ParalyzeNugget
  Duration = 2000
  FreezeAnimation = Yes
 End
End

Weapon CwpShot
 AttackRange = 600
 DelayBetweenShots = 200
 DamageNugget
  Damage = 25
  Radius = 0.0
  DamageType = PIERCE
  DeathType = NORMAL
 End
End
)ini";

const char kParityObjects[] = R"ini(
Object CwpMan
 KindOf = INFANTRY SELECTABLE CAN_ATTACK SCORE
 VisionRange = 150
 Geometry = CYLINDER
 GeometryMajorRadius = 8
 GeometryMinorRadius = 8
 GeometryHeight = 20
 ArmorSet
  Conditions = None
  Armor = PlainArmor
 End
 WeaponSet
  Conditions = None
  Weapon = PRIMARY SwordWeapon
 End
 Body = ActiveBody ModuleTag_Body
  MaxHealth = 100
 End
 Behavior = AttributeModifierPoolUpdate ModuleTag_Pool
 End
 Behavior = AIUpdateInterface ModuleTag_AI
 End
 Behavior = PhysicsBehavior ModuleTag_Physics
 End
 Behavior = SlowDeathBehavior ModuleTag_Death
  DeathTypes = ALL
  DestructionDelay = 20000
  DoNotRandomizeMidpoint = Yes
 End
 LocomotorSet
  Locomotor = WalkerLoco
  Condition = SET_NORMAL
  Speed = 80
 End
End

; the same man without the row, and a slower one
Object CwpPlainDeathMan
 KindOf = INFANTRY SELECTABLE SCORE
 Geometry = CYLINDER
 GeometryMajorRadius = 8
 GeometryMinorRadius = 8
 GeometryHeight = 20
 ArmorSet
  Conditions = None
  Armor = PlainArmor
 End
 Body = ActiveBody ModuleTag_Body
  MaxHealth = 100
 End
 Behavior = AttributeModifierPoolUpdate ModuleTag_Pool
 End
 Behavior = AIUpdateInterface ModuleTag_AI
 End
 Behavior = PhysicsBehavior ModuleTag_Physics
 End
 Behavior = SlowDeathBehavior ModuleTag_Death
  DeathTypes = ALL
  DestructionDelay = 20000
 End
 LocomotorSet
  Locomotor = WalkerLoco
  Condition = SET_NORMAL
  Speed = 80
 End
End

Object CwpSlowMan
 KindOf = INFANTRY SELECTABLE CAN_ATTACK SCORE
 VisionRange = 150
 Geometry = CYLINDER
 GeometryMajorRadius = 8
 GeometryMinorRadius = 8
 GeometryHeight = 20
 ArmorSet
  Conditions = None
  Armor = PlainArmor
 End
 WeaponSet
  Conditions = None
  Weapon = PRIMARY SwordWeapon
 End
 Body = ActiveBody ModuleTag_Body
  MaxHealth = 100
 End
 Behavior = AIUpdateInterface ModuleTag_AI
 End
 LocomotorSet
  Locomotor = WalkerLoco
  Condition = SET_NORMAL
  Speed = 30
 End
End

; three men in one rank, with the two powers
Object CwpHorde
 KindOf = HORDE MELEE_HORDE SELECTABLE CAN_ATTACK
 Geometry = BOX
 GeometryMajorRadius = 20
 GeometryMinorRadius = 30
 GeometryHeight = 20
 Body = ImmortalBody ModuleTag_Body
  MaxHealth = 1
 End
 Behavior = AttributeModifierPoolUpdate ModuleTag_Pool
 End
 Behavior = HordeAIUpdate ModuleTag_AI
 End
 Behavior = HordeContain ModuleTag_Contain
  RankInfo = RankNumber:1 UnitType:CwpMan Position:X:10 Y:0 Position:X:10 Y:20 Position:X:10 Y:-20
  InitialPayload = CwpMan 3
 End
 LocomotorSet
  Locomotor = HordeLoco
  Condition = SET_NORMAL
  Speed = 50
 End
End
ChildObject CwpTorchHorde CwpHorde
 Behavior = WeaponChangeSpecialPowerModule ModuleTag_Change
  SpecialPowerTemplate = CwpPower
  FlagsUsedForToggle = WEAPONSET_TOGGLE_1
  ToggleOnSleepFrames = 10
  ToggleOffSleepFrames = 4
  ToggleOnAttributeModifier = CwpWeak
 End
End
ChildObject CwpVolleyHorde CwpHorde
 Behavior = SpecialPowerModule ModuleTag_SP
  SpecialPowerTemplate = CwpPower
  UpdateModuleStartsAttack = Yes
 End
 Behavior = WeaponFireSpecialAbilityUpdate ModuleTag_Ability
  SpecialPowerTemplate = CwpPower
  SpecialWeapon = CwpShot
  WhichSpecialWeapon = 1
  StartAbilityRange = 400
  AbilityAbortRange = 400
  IgnoreFacingCheck = Yes
  UnpackTime = 2000
  PackTime = 200
 End
End

Object CwpWall
 KindOf = STRUCTURE SELECTABLE IMMOBILE WALL_SEGMENT
 Geometry = BOX
 GeometryMajorRadius = 10
 GeometryMinorRadius = 10
 GeometryHeight = 20
 ArmorSet
  Conditions = None
  Armor = PlainArmor
 End
 Body = ActiveBody ModuleTag_Body
  MaxHealth = 1000
 End
End
ChildObject CwpArmedWall CwpWall
 KindOf = STRUCTURE SELECTABLE IMMOBILE WALL_SEGMENT CAN_ATTACK
End
)ini";

struct ParityWorld : CombatWorld
{
	SpecialPowerStore powers;
	SpecialPowerStore *savedPowers = TheSpecialPowerStore;
	AttributeModifierStore modifiers;
	AttributeModifierStore *savedModifiers = TheAttributeModifierStore;

	explicit ParityWorld(GameEdition edition, bool bfme1 = false)
		: CombatWorld("", 100, bfme1)
	{
		logic->setEdition(edition);
		TheSpecialPowerStore = &powers;
		TheAttributeModifierStore = &modifiers;
		modifiers.registerBlock(w.fx.env.blocks);
		w.fx.env.blocks.registerBlock("SpecialPower", [](INI *i) { SpecialPowerStore::parseSpecialPowerDefinitionGlobal(i); });
		SpecialAbilityModules::registerAll(w.modules);
		SpecialPowerModules::registerAll(w.modules);
		WeaponCommands::registerHandlers(dispatcher);
		for (const char *text : { kParityPowers, kParityObjects })
		{
			const std::string err = w.load(text, INI_LOAD_OVERWRITE, "combat_weapons.ini");
			REQUIRE_MESSAGE(err.empty(), err);
		}
		combat().setAutoAcquireEnabled(false);
	}
	~ParityWorld()
	{
		logic->reset();
		TheSpecialPowerStore = savedPowers;
		TheAttributeModifierStore = savedModifiers;
	}
	// every nugget of `weapon`, fired by `source` at `victim` (or, without one, at `at`)
	void hit(Object *source, const char *weapon, Object *victim, const Coord3D *at = nullptr)
	{
		const WeaponTemplate *t = TheWeaponStore->findWeaponTemplate(weapon);
		REQUIRE_MESSAGE(t, weapon);
		DeliverNuggets(*logic, source->getID(), *t, WeaponBonus{}, victim, victim ? victim->getPosition() : at, false, nullptr);
	}
	template <class Pred> int countMen(Object *horde, Pred pred)
	{
		int n = 0;
		for (Object *m : membersOf(horde))
		{
			n += pred(*m) ? 1 : 0;
		}
		return n;
	}
};

// the three games a rule is tested in: BFME1's data keeps RotWK's rules
struct Game
{
	const char *name;
	GameEdition edition;
	bool bfme1;
	bool rotwkRules() const { return edition == GameEdition::RotWK201; }
};
const Game kGames[] = { { "BFME2 1.06", GameEdition::BFME2_106, false }, { "RotWK 2.01", GameEdition::RotWK201, false }, { "BFME1", GameEdition::RotWK201, true } };

AttributeModifierPool *poolOf(Object &o)
{
	return dynamic_cast<AttributeModifierPool *>(o.findModule("AttributeModifierPoolUpdate"));
}

bool hasToggle(const Object &o)
{
	constexpr size_t kToggle1 = 24; // WEAPONSET_TOGGLE_1 of TheWeaponConditionNames
	return ((o.getWeaponSetFlags()[kToggle1 >> 5] >> (kToggle1 & 31)) & 1u) != 0;
}
} // namespace

TEST_CASE("combat weapons: a SUICIDE weapon kills its shooter in RotWK; BFME2 1.06 only deals it the damage")
{
	for (const Game &g : kGames)
	{
		const std::string game = g.name;
		CAPTURE(game);
		ParityWorld w(g.edition, g.bfme1);
		Object *shooter = w.unit("CwpMan", 'A', 300.0f, 300.0f);
		Object *enemy = w.unit("Dummy", 'B', 310.0f, 300.0f);
		w.frames(2);
		w.hit(shooter, "CwpSuicide", nullptr, shooter->getPosition());
		// 10 SLASH * 50%; RotWK's kill takes the health that is left (RW 0x8C4218)
		CHECK(w.health(shooter) == (g.rotwkRules() ? 0.0f : 95.0f));
		CHECK(shooter->isEffectivelyDead() == g.rotwkRules());
		CHECK(w.health(enemy) == 95.0f); // anyone else takes the damage in both games
	}
}

TEST_CASE("combat weapons: a shock wave with AffectHordes takes the battalion and its men in RotWK; BFME2 1.06 has no such row")
{
	for (const Game &g : kGames)
	{
		const std::string game = g.name;
		CAPTURE(game);
		ParityWorld w(g.edition, g.bfme1);
		Object *source = w.unit("CwpMan", 'A', 300.0f, 300.0f);
		Object *horde = w.unit("CwpHorde", 'B', 350.0f, 300.0f);
		w.frames(2);
		REQUIRE(w.membersOf(horde).size() == 3u);
		const auto hits = [&] { return (int)w.combat().counters().metaImpactHits; };
		// around a point: RotWK finds the men through their battalion and then the battalion; BFME2 the three men alone
		w.hit(source, "CwpShock", nullptr, source->getPosition());
		CHECK(hits() == (g.rotwkRules() ? 4 : 3));
		// without the row both games do what BFME2 always does
		const int before = hits();
		w.hit(source, "CwpShockMenOnly", nullptr, source->getPosition());
		CHECK(hits() - before == 3);
	}
}

TEST_CASE("combat weapons: AffectHordeMembers passes a modifier and a paralysis to a battalion's men in RotWK; BFME2 1.06 touches the battalion alone")
{
	for (const Game &g : kGames)
	{
		const std::string game = g.name;
		CAPTURE(game);
		ParityWorld w(g.edition, g.bfme1);
		Object *source = w.unit("CwpMan", 'A', 300.0f, 300.0f);
		Object *horde = w.unit("CwpHorde", 'B', 350.0f, 300.0f);
		w.frames(2);
		const int men = g.rotwkRules() ? 3 : 0;
		REQUIRE(poolOf(*horde) != nullptr);
		// any modifier but a LEVEL one reaches the men in both games, by the battalion itself (HordeContain, RW 0x870EB5, BFME2 0x86DBD8)
		w.hit(source, "CwpWeaken", horde);
		CHECK(poolOf(*horde)->hasList("CwpWeak"));
		CHECK(w.countMen(horde, [](Object &m) { return poolOf(m)->hasList("CwpWeak"); }) == 3);
		// so the row shows in what the nugget alone does: a LEVEL list, and the categories it switches off
		w.hit(source, "CwpOutrank", horde);
		const unsigned now = w.logic->getFrame();
		CHECK(poolOf(*horde)->hasList("CwpRank"));
		CHECK(poolOf(*horde)->categoryDisabledUntil(1) == now + 3000u); // LEADERSHIP, for the list's 600000 ms
		CHECK(w.countMen(horde, [](Object &m) { return poolOf(m)->hasList("CwpRank"); }) == men);
		CHECK(w.countMen(horde, [&](Object &m) { return poolOf(m)->categoryDisabledUntil(1) == now + 3000u; }) == men);
		w.hit(source, "CwpStun", horde);
		CHECK(horde->isDisabledByType(DISABLED_USER_PARALYZED));
		CHECK(w.countMen(horde, [](Object &m) { return m.isDisabledByType(DISABLED_USER_PARALYZED); }) == men);
	}
}

TEST_CASE("combat weapons: ParalyzeNugget's immunity status and FreezeAnimation are RotWK's; BFME2 1.06 always paralyzes")
{
	for (const Game &g : kGames)
	{
		const std::string game = g.name;
		CAPTURE(game);
		ParityWorld w(g.edition, g.bfme1);
		Object *source = w.unit("CwpMan", 'A', 300.0f, 300.0f);
		Object *immune = w.unit("Dummy", 'B', 350.0f, 300.0f);
		Object *frozen = w.unit("Dummy", 'B', 350.0f, 350.0f);
		w.frames(2);
		immune->setStatus((unsigned)CombatNames::status("IGNORE_PARALYZE_NUGGET"), true);
		w.hit(source, "CwpStun", immune);
		CHECK(immune->isDisabledByType(DISABLED_USER_PARALYZED) == !g.rotwkRules());
		w.hit(source, "CwpFreeze", frozen);
		CHECK(frozen->isDisabledByType(DISABLED_USER_FROZEN) == g.rotwkRules());
		CHECK(frozen->isDisabledByType(DISABLED_USER_PARALYZED) == !g.rotwkRules());
		// 2000 ms = 10 frames in both
		w.frames(9);
		CHECK(frozen->isDisabledByType(g.rotwkRules() ? DISABLED_USER_FROZEN : DISABLED_USER_PARALYZED));
		w.frames(2);
		CHECK_FALSE(frozen->isDisabledByType(g.rotwkRules() ? DISABLED_USER_FROZEN : DISABLED_USER_PARALYZED));
	}
}

TEST_CASE("combat weapons: DoNotRandomizeMidpoint fixes the middle of a death in RotWK; BFME2 1.06 draws it as if the row were not there")
{
	// the midpoint of a death of 100 frames (DestructionDelay 20000 ms), counted from the death
	const auto midpoint = [](const Game &g, const char *man) {
		ParityWorld w(g.edition, g.bfme1);
		Object *o = w.unit(man, 'A', 300.0f, 300.0f);
		w.frames(2);
		auto *death = dynamic_cast<SlowDeathBehavior *>(o->findModule("SlowDeathBehavior"));
		REQUIRE(death != nullptr);
		const unsigned now = w.logic->getFrame();
		o->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
		REQUIRE(death->destructionFrame() == now + 100u);
		return death->midpointFrame() - now;
	};
	for (const Game &g : kGames)
	{
		const std::string game = g.name;
		CAPTURE(game);
		const unsigned drawn = midpoint(g, "CwpPlainDeathMan");
		REQUIRE(drawn != 50u); // this world's draw of 35 .. 65 is not the middle by chance
		CHECK(midpoint(g, "CwpMan") == (g.rotwkRules() ? 50u : drawn));
	}
}

TEST_CASE("combat weapons: a battalion's weapon change reaches its men in RotWK; BFME2 1.06 changes the battalion object alone")
{
	constexpr unsigned kPause = 4;              // the disabled type of both games (RW 0x8C86A4, BFME2 0x8C41E5)
	constexpr int kSwapping = 0x149;            // the special model condition of both games (RW 0x8C877B, BFME2 0x8C41F5)
	for (const Game &g : kGames)
	{
		const std::string game = g.name;
		CAPTURE(game);
		ParityWorld w(g.edition, g.bfme1);
		Object *horde = w.unit("CwpTorchHorde", 'A', 300.0f, 300.0f);
		w.frames(2);
		auto *change = dynamic_cast<WeaponChangeSpecialPowerModule *>(horde->findModule("WeaponChangeSpecialPowerModule"));
		REQUIRE(change != nullptr);
		REQUIRE(w.membersOf(horde).size() == 3u);
		const int men = g.rotwkRules() ? 3 : 0;
		change->doSpecialPower(0);
		CHECK(hasToggle(*horde));
		CHECK(horde->isDisabledByType(kPause));
		CHECK(horde->testModelCondition(kSwapping));
		CHECK(poolOf(*horde)->hasList("CwpWeak"));
		CHECK(w.countMen(horde, [](Object &m) { return hasToggle(m); }) == men);
		CHECK(w.countMen(horde, [&](Object &m) { return m.isDisabledByType(kPause); }) == men);
		CHECK(w.countMen(horde, [&](Object &m) { return m.testModelCondition(kSwapping); }) == men);
		CHECK(w.countMen(horde, [](Object &m) { return poolOf(m)->hasList("CwpWeak"); }) == 3); // by the battalion itself in BFME2 (see above)
		// and back
		w.frames(12);
		CHECK_FALSE(horde->isDisabledByType(kPause));
		change->doSpecialPower(0);
		CHECK_FALSE(hasToggle(*horde));
		CHECK(horde->isDisabledByType(kPause));
		CHECK(w.countMen(horde, [](Object &m) { return hasToggle(m); }) == 0);
		CHECK(w.countMen(horde, [&](Object &m) { return m.isDisabledByType(kPause); }) == men);
	}
}

// RotWK's step to the men is not ported (S-859): it is counted, and only in the games that have it
TEST_CASE("combat weapons: the special weapon's model condition stays on the battalion object in BFME2 1.06; RotWK's step to its men is the counted one (S-859)")
{
	for (const Game &g : kGames)
	{
		const std::string game = g.name;
		CAPTURE(game);
		ParityWorld w(g.edition, g.bfme1);
		Object *horde = w.unit("CwpVolleyHorde", 'A', 300.0f, 300.0f);
		Object *target = w.unit("Dummy", 'B', 450.0f, 300.0f);
		w.frames(2);
		auto *fire = dynamic_cast<WeaponFireSpecialAbilityUpdate *>(horde->findModule("WeaponFireSpecialAbilityUpdate"));
		REQUIRE(fire != nullptr);
		const int condition = CombatNames::modelCondition("SPECIAL_WEAPON_ONE");
		const unsigned long long before = fire->unported();
		fire->initiateIntentToDoSpecialPower(fire->abilityData()->m_specialPowerTemplate, target, nullptr, 0, 0);
		w.runUntil([&] { return horde->testModelCondition(condition); }, 20);
		REQUIRE(horde->testModelCondition(condition));
		CHECK(fire->unported() - before == (g.rotwkRules() ? 1u : 0u));
		CHECK(w.countMen(horde, [&](Object &m) { return m.testModelCondition(condition); }) == 0);
	}
}

TEST_CASE("combat weapons: the target search passes over a plain wall piece in RotWK; in BFME2 1.06 it is a target like any other")
{
	const unsigned kScan = AI::CAN_ATTACK | AI::ATTACK_BUILDINGS | AI::AUTO_ACQUIRE;
	for (const Game &g : kGames)
	{
		const std::string game = g.name;
		CAPTURE(game);
		ParityWorld w(g.edition, g.bfme1);
		Object *seeker = w.unit("CwpMan", 'A', 300.0f, 300.0f);
		Object *wall = w.unit("CwpWall", 'B', 340.0f, 300.0f);
		Object *man = w.unit("Dummy", 'B', 300.0f, 400.0f);
		w.frames(2);
		const AttackPriorityInfo *info = w.logic->scriptEngine().attackPriorities().getAttackInfo("DefaultAttackPriority");
		REQUIRE(info != nullptr);
		REQUIRE(info->getPriority(*seeker, *wall, true) == info->getPriority(*seeker, *man, true)); // so the nearer one wins
		CHECK(AI::findClosestEnemy(*seeker, 150.0f, kScan, info, nullptr, 0) == (g.rotwkRules() ? man : wall));
		// a wall piece that can attack is a target in both games
		Object *armed = w.unit("CwpArmedWall", 'B', 300.0f, 265.0f);
		w.frames(1);
		CHECK(AI::findClosestEnemy(*seeker, 150.0f, kScan, info, nullptr, 0) == armed);
	}
}

TEST_CASE("combat weapons: a player's attack-move matches the speeds of a group and his next order frees them in RotWK; BFME2 1.06 does neither")
{
	for (const Game &g : kGames)
	{
		const std::string game = g.name;
		CAPTURE(game);
		ParityWorld w(g.edition, g.bfme1);
		Object *fast = w.unit("CwpMan", 'A', 300.0f, 300.0f);
		Object *slow = w.unit("CwpSlowMan", 'A', 330.0f, 300.0f);
		Object *enemy = w.unit("Dummy", 'B', 700.0f, 700.0f);
		w.frames(2);
		const int alice = w.playerIndex("Alice");
		Locomotor *loco = w.aiOf(fast)->curLocomotor();
		REQUIRE(loco != nullptr);
		REQUIRE(loco->temporarySpeedCap() == -1.0f);
		w.select(alice, { fast, slow });
		w.moveTo(alice, 800.0f, 300.0f, MSG_DO_ATTACKMOVETO);
		w.frames(1);
		CHECK(loco->temporarySpeedCap() == (g.rotwkRules() ? 6.0f : -1.0f)); // the slow man's 30 a second over 5 frames
		// a cap left by something else (a script's or the computer's group): a player's order frees it in RotWK, and leaves it in BFME2
		for (const int order : { (int)MSG_DO_FORCEMOVETO, (int)MSG_DO_ATTACK_OBJECT, (int)MSG_DO_FORCE_ATTACK_GROUND, (int)MSG_DO_WEAPON_AT_OBJECT })
		{
			CAPTURE(order);
			AIGroup(*w.logic, { fast->getID(), slow->getID() }).cohereMoveSpeed(false);
			loco->setTemporarySpeedCap(3.0f);
			if (order == MSG_DO_ATTACK_OBJECT)
			{
				w.attackMessage(alice, enemy);
			}
			else if (order == MSG_DO_WEAPON_AT_OBJECT)
			{
				GameMessage m(MSG_DO_WEAPON_AT_OBJECT, alice);
				m.appendIntegerArgument(PRIMARY_WEAPON);
				m.appendObjectIDArgument(enemy->getID());
				m.appendIntegerArgument(0x7FFFFFFF);
				w.send(m);
			}
			else
			{
				w.moveTo(alice, 500.0f, 500.0f, order);
			}
			w.frames(1);
			CHECK(loco->temporarySpeedCap() == (g.rotwkRules() ? -1.0f : 3.0f));
		}
	}
}

// Enhanced only: the drawn front (docs/BATTLE-LINES.md) caps the group's speed in every edition, so the next order has to free it in BFME2 too
TEST_CASE("combat weapons: Enhanced: the speed a battle line gives a group ends with the player's next order, in BFME2 1.06 as in RotWK")
{
	for (const Game &g : kGames)
	{
		const std::string game = g.name;
		CAPTURE(game);
		ParityWorld w(g.edition, g.bfme1);
		w.logic->setSimulationProfile(SimulationProfile::Uber);
		FormationAssistant formations;
		std::string error;
		REQUIRE_MESSAGE(formations.scan("FormationAssistant\n ColumnPadding = 10\n RowPadding = 10\n UnitDefinition Inf\n ObjectFilter = ALL\n End\n FormationTemplate Line\n Rows\n"
			" Row = Inf\n End\n End\n FormationSelection Line\n MaxDragLength = 400\n MaxUnitsSelected = 10\n End\nEnd\n", &error), error);
		w.aiCommands.setFormationAssistant(&formations);
		Object *fast = w.unit("CwpMan", 'A', 300.0f, 300.0f);
		Object *slow = w.unit("CwpSlowMan", 'A', 330.0f, 300.0f);
		w.frames(2);
		const int alice = w.playerIndex("Alice");
		Locomotor *loco = w.aiOf(fast)->curLocomotor();
		REQUIRE(loco != nullptr);
		w.select(alice, { fast, slow });
		GameMessage line(MSG_DO_MOVETO_FORMATION, alice);
		line.appendLocationArgument({ 600.0f, 600.0f, 0.0f });
		line.appendRealArgument(0.0f);
		line.appendIntegerArgument(0);
		line.appendBooleanArgument(false);
		line.appendRealArgument(200.0f);
		w.send(line);
		w.frames(1);
		REQUIRE(w.aiCommands.stats().formationMoves == 1u);
		CHECK(loco->temporarySpeedCap() == 6.0f);
		w.moveTo(alice, 400.0f, 400.0f, MSG_DO_MOVETO);
		w.frames(1);
		CHECK(loco->temporarySpeedCap() == -1.0f);
		w.aiCommands.setFormationAssistant(nullptr);
	}
}

TEST_CASE("combat weapons: the computer draws its attacks from its own game's list of tactics (S-7940)")
{
	using Names = std::vector<std::string>;
	CHECK(AITacticalAI::offensiveTacticsForTest(GameEdition::BFME2_106) ==
		Names{ "SimpleAttack", "FlankAttack", "SimpleSiege", "SiegeGates", "AIBasePenetrationTroopsTactic" });
	// RotWK, and BFME1's data with it
	CHECK(AITacticalAI::offensiveTacticsForTest(GameEdition::RotWK201) ==
		Names{ "SimpleAttack", "SimpleAttack", "FormationAttack", "FormationAttack", "FlankAttack", "PincerAttack", "FeintAttack", "AIBasePenetrationTroopsTactic",
			"SimpleSiege", "SiegeGates" });
}
