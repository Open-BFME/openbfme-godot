// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "CombatTestUtil.h"
#include "GameLogic/Combat/WeaponDelivery.h"
#include "GameLogic/Module/AttachUpdate.h"

TEST_CASE("Enhanced NOT_SIMILAR protects only the dying producer's own attached parts")
{
	combattest::CombatWorld world;
	AttachUpdate::registerClass(world.w.modules);
	REQUIRE(world.w.load(R"ini(Object AttachedPart
 KindOf = STRUCTURE
 Body = ActiveBody BodyTag
  MaxHealth = 100
 End
 Behavior = AttachUpdate AttachTag
  ObjectFilter = NONE +Dummy
  ScanRange = 100
 End
End
)ini").empty());
	Object *source = world.unit("Dummy", 'A', 100, 100);
	Object *part = world.unit("AttachedPart", 'A', 105, 100);
	REQUIRE(source);
	REQUIRE(part);
	auto &logic = source->logic();
	const auto *weapon = TheWeaponStore->findWeaponTemplate("SwordWeapon");
	REQUIRE(weapon);
	WeaponTemplate burst;
	burst.m_nuggets = weapon->m_nuggets;
	burst.m_affectsMask = WEAPON_AFFECTS_ALLIES | WEAPON_DOESNT_AFFECT_SIMILAR;
	auto hits = [&]() { return WeaponTemplateAnyNuggetApplicable(logic, burst, source->getID(), part); };
	source->friend_setEffectivelyDead(true);
	part->setProducer(source);
	CHECK(hits());
	logic.setSimulationProfile(SimulationProfile::Uber);
	CHECK_FALSE(hits());
	part->setProducer(nullptr);
	CHECK(hits());
	part->setProducer(source);
	burst.m_affectsMask = WEAPON_AFFECTS_ALLIES;
	CHECK(hits());
}
