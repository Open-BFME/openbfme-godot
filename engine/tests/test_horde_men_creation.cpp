// OpenBFME unit tests. GPL-3.0.
// The men a horde is made with (HordeContain::createPayload, RW 0x871B9B) and the man it gets back (spawnReplacementMember, RW 0x873AE3) come from TransportContain's
// creator RW 0x86A104: their create modules' onBuildComplete has run before they join, and an indestructible horde makes them indestructible.
#include "doctest.h"
#include "CombatTestUtil.h"
#include "HudTestUtil.h"
#include "StealthArena.h"

#include "Common/SpecialPower.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Module/SpecialAbilityModules.h"
#include "GameLogic/Module/SpecialPowerModules.h"
#include "GameLogic/Module/UpgradeModuleClasses.h"
#include "GameLogic/Object/Contain/HordeContainBehaviorData.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"

#include <algorithm>
#include <string>
#include <vector>

namespace
{
HordeContain *hordeOf(Object *o)
{
	return dynamic_cast<HordeContain *>(o->getContain());
}

bool mounted(const Object &man)
{
	static const int kMounted = CombatNames::modelCondition("MOUNTED");
	return man.testModelCondition(kMounted);
}

// a man of the horde dies and the horde gets one back where it stands
Object *replaceOne(Object &horde, Object &victim)
{
	victim.kill(DAMAGE_UNRESISTABLE, 0);
	return hordeOf(&horde)->spawnReplacementMember(*horde.getPosition(), horde.getOrientation());
}

std::string rider(const std::string &name, const std::string &atOnce)
{
	return "Object " + name + "\n KindOf = INFANTRY SELECTABLE CAN_ATTACK SCORE\n"
		" Geometry = CYLINDER\n GeometryMajorRadius = 8\n GeometryMinorRadius = 8\n GeometryHeight = 20\n"
		" ArmorSet\n  Conditions = None\n  Armor = NoArmor\n End\n ArmorSet\n  Conditions = MOUNTED\n  Armor = PlainArmor\n End\n"
		" WeaponSet\n  Conditions = None\n  Weapon = PRIMARY SwordWeapon\n End\n"
		" Body = ActiveBody BodyTag\n  MaxHealth = 100\n End\n Behavior = AIUpdateInterface AiTag\n End\n Behavior = DestroyDie DieTag\n End\n"
		" Behavior = SpecialPowerModule PowerTag\n  SpecialPowerTemplate = SpecialAbilityTestMount\n  UpdateModuleStartsAttack = Yes\n End\n"
		" Behavior = ToggleMountedSpecialAbilityUpdate MountTag\n  SpecialPowerTemplate = SpecialAbilityTestMount\n  TriggerInstantlyOnCreate = " + atOnce + "\n End\n"
		" LocomotorSet\n  Locomotor = WalkerLoco\n  Condition = SET_NORMAL\n  Speed = 40\n End\n LocomotorSet\n  Locomotor = WalkerLoco\n  Condition = SET_MOUNTED\n  Speed = 90\n End\nEnd\n"
		"Object " + name + "Horde\n KindOf = HORDE MELEE_HORDE LARGE_RECTANGLE_PATHFIND SELECTABLE CAN_ATTACK\n"
		" Geometry = BOX\n GeometryMajorRadius = 30\n GeometryMinorRadius = 45\n GeometryHeight = 20\n"
		" Body = ActiveBody BodyTag\n  MaxHealth = 1\n End\n Behavior = HordeAIUpdate AiTag\n End\n"
		" Behavior = HordeContain ContainTag\n  RankInfo = RankNumber:1 UnitType:" + name + " Position:X:50 Y:0 Position:X:50 Y:20 Position:X:50 Y:-20\n"
		"  Slots = 3\n  InitialPayload = " + name + " 3\n End\n"
		" LocomotorSet\n  Locomotor = HordeLoco\n  Condition = SET_NORMAL\n  Speed = 50\n End\nEnd\n";
}

// CombatWorld with the special power modules and both rider hordes
struct RiderWorld : combattest::CombatWorld
{
	SpecialPowerStore powers, *saved = TheSpecialPowerStore;

	RiderWorld()
	{
		TheSpecialPowerStore = &powers;
		w.fx.env.blocks.registerBlock("SpecialPower", [](INI *ini) { SpecialPowerStore::parseSpecialPowerDefinitionGlobal(ini); });
		SpecialAbilityModules::registerAll(w.modules);
		SpecialPowerModules::registerAll(w.modules);
		const std::string err = w.load("SpecialPower SpecialAbilityTestMount\n  Enum = SPECIAL_TOGGLE_MOUNTED\nEnd\n" + rider("BornRider", "Yes") + rider("LateRider", "No"));
		REQUIRE_MESSAGE(err.empty(), err);
	}
	~RiderWorld() { TheSpecialPowerStore = saved; }
};
} // namespace

TEST_CASE("horde men: riders who mount when they are made ride in a placed horde, and so does the one it gets back")
{
	RiderWorld w;
	for (const bool rides : { true, false })
	{
		CAPTURE(rides);
		Object *horde = w.unit(rides ? "BornRiderHorde" : "LateRiderHorde", 'A', 300, rides ? 300.0f : 600.0f);
		const std::vector<Object *> men = w.membersOf(horde);
		REQUIRE(men.size() == 3);
		Object *back = replaceOne(*horde, *men[0]);
		REQUIRE(back != nullptr);
		CHECK(back->getContainedBy() == horde);
		for (Object *man : { men[1], men[2], back })
		{
			CHECK(mounted(*man) == rides);
			CHECK(man->getAIUpdateInterface()->locomotorSetSpeed() == (rides ? 90.0f : 40.0f));
			CHECK(dynamic_cast<ActiveBody *>(man->getBodyModule())->currentArmor()->m_name == (rides ? "PlainArmor" : "NoArmor"));
		}
	}
}

TEST_CASE("horde men: a horde that is indestructible when it is completed has indestructible men, and so is the man it gets back")
{
	RiderWorld w;
	for (const bool lasting : { true, false })
	{
		CAPTURE(lasting);
		Object *horde = w.logic->newObject(w.logic->things().findTemplate("LateRiderHorde"), w.teamA(), ObjectStatusMaskType{});
		REQUIRE(horde != nullptr);
		horde->getBodyModule()->setIndestructible(lasting);
		horde->friend_onBuildComplete();
		const std::vector<Object *> men = w.membersOf(horde);
		REQUIRE(men.size() == 3);
		for (const Object *man : men)
		{
			CHECK(man->getBodyModule()->isIndestructible() == lasting);
		}
		men[0]->getBodyModule()->setIndestructible(false);
		Object *back = replaceOne(*horde, *men[0]);
		REQUIRE(back != nullptr);
		CHECK(back->getBodyModule()->isIndestructible() == lasting);
	}
}

TEST_CASE("horde men: the man a horde gets back has the low detail status of the men it was made with")
{
	for (const bool low : { true, false })
	{
		CAPTURE(low);
		RiderWorld w;
		w.logic->settings().forceHordesToLowLOD = low;
		Object *horde = w.unit("LateRiderHorde", 'A', 300, 300);
		const std::vector<Object *> men = w.membersOf(horde);
		REQUIRE(men.size() == 3);
		Object *back = replaceOne(*horde, *men[0]);
		REQUIRE(back != nullptr);
		for (const Object *man : { men[1], men[2], back })
		{
			CHECK(man->testStatus(OBJECT_STATUS_CREATE_DRAWABLE_WITH_LOW_DETAIL) == low);
		}
	}
}

TEST_CASE("horde men retail: every placed horde whose riders mount when they are made rides, and so does the man it gets back")
{
	if (!hudtest::haveWorld("horde men"))
	{
		return;
	}
	stealthtest::Arena a(hudtest::shared());
	auto bornMounted = [](const ThingTemplate &t) {
		for (const ThingTemplate::Nugget &n : t.behaviorModules().nuggets())
		{
			const auto *mount = dynamic_cast<const ToggleMountedSpecialAbilityUpdateModuleData *>(n.data.get());
			if (mount && mount->m_triggerInstantlyOnCreate && mount->m_mountedTemplate.empty())
			{
				return true;
			}
		}
		return false;
	};
	std::vector<std::string> riding;
	for (const ThingTemplate *t : a.logic.things().templates())
	{
		const HordeContainBehaviorData *data = nullptr;
		for (const ThingTemplate::Nugget &n : t->getFinalOverride()->behaviorModules().nuggets())
		{
			data = data ? data : dynamic_cast<const HordeContainBehaviorData *>(n.data.get());
		}
		const bool rides = data && std::any_of(data->horde.m_transport.m_initialPayload.begin(), data->horde.m_transport.m_initialPayload.end(), [&](const InitialPayloadEntry &e) {
			const ThingTemplate *man = a.logic.things().findTemplate(e.name);
			return man && bornMounted(*man->getFinalOverride());
		});
		if (!rides)
		{
			continue;
		}
		INFO(t->getName());
		riding.push_back(t->getName());
		Object *horde = a.place(t->getName().c_str(), 0, 600, 600);
		std::vector<Object *> men = stealthtest::membersOf(*horde);
		REQUIRE(!men.empty());
		Object *back = replaceOne(*horde, *men[0]);
		REQUIRE(back != nullptr);
		men[0] = back;
		for (Object *man : men)
		{
			CHECK(mounted(*man) == bornMounted(*static_cast<const ThingTemplate *>(man->getTemplate())->getFinalOverride()));
		}
		a.logic.destroyObject(horde);
		a.run(1);
	}
	std::sort(riding.begin(), riding.end());
	CHECK(riding == std::vector<std::string>{ "MordorBlackRiderHorde" });
}

TEST_CASE("horde men retail: the summoned dwarves have the upgrades their creation step gives them")
{
	if (!hudtest::haveWorld("horde men"))
	{
		return;
	}
	stealthtest::Arena a(hudtest::shared());
	float y = 300;
	for (const char *name : { "DwarvenGuardianHorde_Summoned", "DwarvenAxeThrowerHorde_Summoned", "DwarvenPhalanxHorde_Summoned" })
	{
		INFO(name);
		Object *horde = a.place(name, 0, 500, y += 150);
		const std::vector<Object *> men = stealthtest::membersOf(*horde);
		REQUIRE(!men.empty());
		for (const Object *man : men)
		{
			int granted = 0;
			for (const ThingTemplate::Nugget &n : static_cast<const ThingTemplate *>(man->getTemplate())->getFinalOverride()->behaviorModules().nuggets())
			{
				if (const auto *grant = dynamic_cast<const GrantUpgradeCreateModuleData *>(n.data.get()))
				{
					CAPTURE(grant->m_upgradeToGrant);
					CHECK(man->hasUpgrade(grant->m_upgradeToGrant));
					++granted;
				}
			}
			CHECK(granted == 3);
		}
	}
}
