#include "doctest.h"
#include "CombatTestUtil.h"

#include "Common/StateHash.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/Module/SpecialAbilityModules.h"
#include "GameLogic/Module/SpecialPowerModules.h"
#include "GameLogic/Weapon.h"
#include "GameLogic/WeaponState.h"

#include "Common/ModelState.h"

TEST_CASE("Hero mode starts its unpacking animation even when the default weapon set wins")
{
	combattest::CombatWorld f;
	SpecialAbilityModules::registerAll(f.w.modules);
	REQUIRE(f.w.load(R"ini(Object ModeHero
 KindOf = INFANTRY SELECTABLE CAN_ATTACK
 WeaponSet
  Conditions = None
  Weapon = PRIMARY SwordWeapon
 End
 Body = ActiveBody BodyTag
  MaxHealth = 100
 End
 Behavior = AIUpdateInterface AiTag
 End
 Behavior = HeroModeSpecialAbilityUpdate AbilityTag
  UnpackingVariation = 1
  UnpackTime = 1800
  PackTime = 1600
  IgnoreFacingCheck = Yes
  HeroEffectDuration = 30000
 End
End
)ini").empty());
	Object *o = f.unit("ModeHero", 'A', 300, 300);
	REQUIRE(o);
	auto *p = dynamic_cast<HeroModeSpecialAbilityUpdate *>(o->findModule("HeroModeSpecialAbilityUpdate"));
	REQUIRE(p);
	auto has = [&](const char *name) { return o->testModelCondition(ModelCondition::indexOf(name)); };
	CHECK_FALSE(has("WEAPONSET_HERO_MODE"));
	p->initiateIntentToDoSpecialPower(nullptr, nullptr, nullptr, 0, 0);
	f.frames(3);
	CHECK(has("UNPACKING"));
	CHECK(has("PACKING_TYPE_1"));
	CHECK(has("WEAPONSET_HERO_MODE"));
	CHECK_FALSE(has("HERO"));
	CHECK(o->getWeapons()->weaponInSlot(PRIMARY_WEAPON)->getTemplate()->getName() == "SwordWeapon");
	f.frames(10);
	CHECK(has("HERO"));
	CHECK(has("PACKING"));
	CHECK(has("PACKING_TYPE_1"));
	CHECK(p->abilitiesTriggered() == 1);
	f.frames(150);
	CHECK_FALSE(has("WEAPONSET_HERO_MODE"));
}
