#include <string>

#include "doctest.h"
#include "CombatTestUtil.h"

#include "Common/StateHash.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/Module/SpecialAbilityModules.h"
#include "GameLogic/Module/SpecialPowerModules.h"
#include "GameLogic/Weapon.h"
#include "GameLogic/WeaponState.h"

#include "Common/ModelState.h"
#include "GameClient/ClientEvents.h"
#include "GameLogic/AI/AIGroup.h"
#include "GameLogic/Module/AIUpdate.h"

namespace
{
Object *makeModeHero(combattest::CombatWorld &f, int preparationMs)
{
	SpecialAbilityModules::registerAll(f.w.modules);
	const std::string ini = R"ini(Object ModeHero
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
 LocomotorSet
  Locomotor = WalkerLoco
  Condition = SET_NORMAL
  Speed = 55
 End
 Behavior = HeroModeSpecialAbilityUpdate AbilityTag
  UnpackingVariation = 1
  PreparationTime = )ini" + std::to_string(preparationMs) + R"ini(
  UnpackTime = 1800
  PackTime = 1600
  IgnoreFacingCheck = Yes
  HeroEffectDuration = 30000
 End
End
)ini";
	const auto error = f.w.load(ini);
	REQUIRE_MESSAGE(error.empty(), error);
	return f.unit("ModeHero", 'A', 300, 300);
}
} // namespace

TEST_CASE("Enhanced solo move during hero preparation waits for the ability to finish")
{
	combattest::CombatWorld f;
	f.logic->setSimulationProfile(SimulationProfile::Uber);
	Object *o = makeModeHero(f, 1800);
	REQUIRE(o);
	auto *p = dynamic_cast<HeroModeSpecialAbilityUpdate *>(o->findModule("HeroModeSpecialAbilityUpdate"));
	REQUIRE(p);
	p->initiateIntentToDoSpecialPower(nullptr, nullptr, nullptr, 0, 0);
	f.frames(13);
	REQUIRE(p->packingState() == 4);
	REQUIRE(o->testModelCondition(ModelCondition::indexOf("PREPARING")));
	REQUIRE(p->abilitiesTriggered() == 0);
	AIGroup(o->logic(), { o->getID() }).groupMoveToPosition({ 500, 300, 0 }, false, CMD_FROM_PLAYER);
	CHECK(o->getAIUpdateInterface()->lastCommandSource() == CMD_FROM_AI);
	f.frames(2);
	CHECK(o->getPosition()->x == 300.0f);
	f.frames(14);
	CHECK_FALSE(p->isActive());
	CHECK(p->abilitiesTriggered() == 1);
	CHECK(o->getAIUpdateInterface()->lastCommandSource() == CMD_FROM_PLAYER);
	CHECK(o->getAIUpdateInterface()->stateMachine().goalPosition().x == 505.0f);
}

TEST_CASE("Hero mode starts its unpacking animation even when the default weapon set wins")
{
	combattest::CombatWorld f;
	Object *o = makeModeHero(f, 0);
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
	SUBCASE("Enhanced solo move waits for the finish and uses the latest destination")
	{
		o->logic().setSimulationProfile(SimulationProfile::Uber);
		AIGroup group(o->logic(), { o->getID() });
		group.groupMoveToPosition({ 200, 300, 0 }, false, CMD_FROM_PLAYER);
		group.planningMoveToPosition({ 500, 300, 0 }, false, CMD_FROM_PLAYER);
		CHECK(o->getAIUpdateInterface()->lastCommandSource() == CMD_FROM_AI);
		f.frames(2);
		CHECK(has("PACKING"));
		CHECK(o->getPosition()->x == 300.0f);
		f.frames(6);
		CHECK_FALSE(has("PACKING"));
		CHECK_FALSE(p->isActive());
		CHECK(has("HERO"));
		CHECK(p->abilitiesTriggered() == 1);
		CHECK(o->getAIUpdateInterface()->lastCommandSource() == CMD_FROM_PLAYER);
		// The planner reserves the centre of the clicked 10-unit cell.
		CHECK(o->getAIUpdateInterface()->stateMachine().goalPosition().x == 505.0f);
		CHECK(o->getAIUpdateInterface()->stateMachine().goalPosition().y == 305.0f);
	}
	SUBCASE("Enhanced abort discards a pending move")
	{
		o->logic().setSimulationProfile(SimulationProfile::Uber);
		REQUIRE(p->deferMove({ 500, 300, 0 }));
		p->finishAbility(false, true);
		f.frames(10);
		CHECK(o->getPosition()->x == 300.0f);
		CHECK_FALSE(p->isActive());
	}
	SUBCASE("Original still executes the move immediately")
	{
		AIGroup(o->logic(), { o->getID() }).groupMoveToPosition({ 500, 300, 0 }, false, CMD_FROM_PLAYER);
		CHECK(o->getAIUpdateInterface()->lastCommandSource() == CMD_FROM_PLAYER);
	}
	SUBCASE("Interrupting the finish with a move cannot replay it on later stops")
	{
		ClientEventRecorder recorder(o->logic());
		const int moving = ModelCondition::indexOf("MOVING");
		const int packing = ModelCondition::indexOf("PACKING");
		bool shown = true;
		auto move = [&](bool on) {
			recorder.modelConditionChanged(*o, moving, on);
			for (const auto &event : recorder.take())
				if (event.kind == ClientEvent::MODEL_CONDITION && event.bit == packing) shown = event.on;
		};
		move(false);
		CHECK(shown);
		p->finishAbility(false, true);
		for (int i = 0; i < 4; ++i)
		{
			move(true);
			move(false);
			CHECK_FALSE(shown);
		}
		CHECK(has("HERO"));
		CHECK(p->abilitiesTriggered() == 1);
	}
	f.frames(150);
	CHECK_FALSE(has("WEAPONSET_HERO_MODE"));
}

TEST_CASE("Hero mode rejects unrelated weapon sets and keeps BFME1 explicit-only")
{
	bool bfme1 = false;
	std::string condition = "PLAYER_UPGRADE";
	bool expected = false;
	SUBCASE("An unrelated condition is not a neutral weapon set") {}
	SUBCASE("BFME1 keeps the default set without setting the hero bit")
	{
		bfme1 = true;
		condition = "None";
	}
	SUBCASE("BFME1 still accepts an explicit hero set")
	{
		bfme1 = true;
		condition = "WEAPONSET_HERO_MODE";
		expected = true;
	}

	combattest::CombatWorld f("", 100, bfme1);
	SpecialAbilityModules::registerAll(f.w.modules);
	const std::string ini = R"ini(Object ConditionalHero
 KindOf = INFANTRY SELECTABLE CAN_ATTACK
 WeaponSet
  Conditions = )ini" + condition + R"ini(
  Weapon = PRIMARY SwordWeapon
 End
 Body = ActiveBody BodyTag
  MaxHealth = 100
 End
 Behavior = AIUpdateInterface AiTag
 End
 Behavior = HeroModeSpecialAbilityUpdate AbilityTag
  UnpackTime = 1800
  IgnoreFacingCheck = Yes
  HeroEffectDuration = 30000
 End
End
)ini";
	const auto error = f.w.load(ini);
	REQUIRE_MESSAGE(error.empty(), error);
	Object *o = f.unit("ConditionalHero", 'A', 300, 300);
	REQUIRE(o);
	REQUIRE(o->getTemplate()->bfme1Data() == bfme1);
	auto *p = dynamic_cast<HeroModeSpecialAbilityUpdate *>(o->findModule("HeroModeSpecialAbilityUpdate"));
	REQUIRE(p);
	p->initiateIntentToDoSpecialPower(nullptr, nullptr, nullptr, 0, 0);
	f.frames(3);
	CHECK(o->testModelCondition(ModelCondition::indexOf("UNPACKING")));
	CHECK(o->testModelCondition(ModelCondition::indexOf("WEAPONSET_HERO_MODE")) == expected);
}
