// OpenBFME unit tests. GPL-3.0.
// HordeTransportContainDamage (RW 0x8BF2BF): a transport's hordes lose members as it loses health. Synthetic data, and one retail Mumakil.

#include "doctest.h"

#include "CombatTestUtil.h"
#include "HudTestUtil.h"

#include "GameLogic/Damage.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/HordeTransportContainDamage.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/System/ShroudManager.h"

#include <string>
#include <vector>

namespace
{
const char kRider[] =
	"Object RiderHorde\n"
	"  KindOf = HORDE SELECTABLE CAN_ATTACK INFANTRY\n"
	"  Geometry = BOX\n  GeometryMajorRadius = 30\n  GeometryMinorRadius = 45\n  GeometryHeight = 20\n"
	"  Body = ImmortalBody ModuleTag_Body\n    MaxHealth = 1\n  End\n"
	"  Behavior = HordeAIUpdate ModuleTag_AI\n  End\n"
	"  Behavior = HordeContain ModuleTag_Contain\n"
	"    RankInfo = RankNumber:1 UnitType:Archer Position:X:50 Y:0 Position:X:50 Y:20 Position:X:50 Y:-20\n"
	"    RankInfo = RankNumber:2 UnitType:Archer Position:X:30 Y:0 Position:X:30 Y:20 Position:X:30 Y:-20\n"
	"    InitialPayload = Archer 6\n"
	"    Slots = 6\n"
	"  End\n"
	"  LocomotorSet\n    Locomotor = HordeLoco\n    Condition = SET_NORMAL\n    Speed = 50\n  End\n"
	"End\n";

std::string beast(const char *name, const char *payload, bool module)
{
	return std::string("Object ") + name + "\n"
		"  KindOf = VEHICLE SELECTABLE TRANSPORT\n"
		"  Geometry = CYLINDER\n  GeometryMajorRadius = 25\n  GeometryMinorRadius = 25\n  GeometryHeight = 30\n"
		"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 600\n  End\n"
		"  Behavior = AIUpdateInterface ModuleTag_AI\n  End\n"
		"  Behavior = PhysicsBehavior ModuleTag_Physics\n  End\n"
		"  Behavior = HordeTransportContain ModuleTag_Contain\n"
		"    Slots = 1\n    PassengerFilter = ANY +INFANTRY\n    DamagePercentToUnits = 0%\n"
		"    ObjectStatusOfContained = UNSELECTABLE CAN_ATTACK\n    InitialPayload = " + payload + " 1\n"
		"  End\n" +
		(module ? "  Behavior = HordeTransportContainDamage ModuleTag_Damage\n  End\n" : "") +
		"  LocomotorSet\n    Locomotor = WalkerLoco\n    Condition = SET_NORMAL\n    Speed = 20\n  End\n"
		"End\n";
}

void hit(Object &victim, float amount, DamageType type = DAMAGE_UNRESISTABLE)
{
	DamageInfo info;
	info.m_input.m_damageType = type;
	info.m_input.m_deathType = DEATH_NORMAL;
	info.m_input.m_amount = amount;
	victim.attemptDamage(info);
}

Object *firstRider(Object &transport)
{
	const ContainModuleInterface::ContainedItemsList *riders = transport.getContain()->getContainedItemsList();
	REQUIRE(riders != nullptr);
	REQUIRE(riders->size() == 1u);
	return riders->front();
}

std::vector<ObjectID> membersOf(Object &horde)
{
	std::vector<ObjectID> ids;
	for (const Object *m : *horde.getContain()->getContainedItemsList())
	{
		if (!m->isEffectivelyDead())
		{
			ids.push_back(m->getID());
		}
	}
	return ids;
}
} // namespace

TEST_CASE("HordeTransportContainDamage: how many members a hit costs (RW 0x8BF3C5 .. 0x8BF42B)")
{
	const auto lost = [](unsigned count, float before, float health) { return HordeTransportContainDamage::membersLost(count, 6u, before, health, 600.0f); };
	CHECK(lost(6u, 600.0f, 500.0f) == 0u); // int(5.0) + 1 = all six
	CHECK(lost(6u, 600.0f, 499.0f) == 1u);
	CHECK(lost(5u, 499.0f, 450.0f) == 0u); // the same sixth of the health
	CHECK(lost(6u, 600.0f, 250.0f) == 3u);
	CHECK(lost(4u, 600.0f, 250.0f) == 1u); // two were lost already: never fewer than the three the health keeps
	CHECK(lost(3u, 600.0f, 250.0f) == 0u);
	CHECK(lost(6u, 450.0f, 420.0f) == 0u); // more than the health keeps, but this hit crossed no member's share
	CHECK(lost(6u, 600.0f, 0.0f) == 5u);   // one stays
	CHECK(lost(1u, 600.0f, 0.0f) == 0u);
	CHECK(HordeTransportContainDamage::membersLost(6u, 0u, 600.0f, 0.0f, 600.0f) == 0u); // a horde without Slots
}

TEST_CASE("HordeTransportContainDamage: the first members of the riding horde die with the transport's health; a transport without the module keeps them")
{
	combattest::CombatWorld f((std::string(kRider) + beast("Beast", "RiderHorde", true) + beast("PlainBeast", "RiderHorde", false)).c_str());
	f.combat().setAutoAcquireEnabled(false);
	Object *b = f.unit("Beast", 'A', 300.0f, 300.0f);
	Object *plain = f.unit("PlainBeast", 'A', 600.0f, 600.0f);
	f.frames(2);
	Object *riders = firstRider(*b), *plainRiders = firstRider(*plain);
	const std::vector<ObjectID> all = membersOf(*riders);
	REQUIRE(all.size() == 6u);
	REQUIRE(membersOf(*plainRiders).size() == 6u);
	hit(*b, 100.0f);
	CHECK(membersOf(*riders) == all);
	hit(*b, 1.0f);
	CHECK(membersOf(*riders) == std::vector<ObjectID>(all.begin() + 1, all.end()));
	f.frames(2);
	hit(*b, 249.0f); // 250 left: three stay
	CHECK(membersOf(*riders) == std::vector<ObjectID>(all.begin() + 3, all.end()));
	f.frames(2);
	hit(*b, 249.0f); // 1 left
	CHECK(b->getBodyModule()->getHealth() == 1.0f);
	CHECK(membersOf(*riders) == std::vector<ObjectID>(all.begin() + 5, all.end()));
	hit(*plain, 599.0f);
	CHECK(membersOf(*plainRiders).size() == 6u);
}

TEST_CASE("HordeTransportContainDamage: a rider that is no horde is left alone")
{
	combattest::CombatWorld f(beast("SoloBeast", "Archer", true).c_str());
	f.combat().setAutoAcquireEnabled(false);
	Object *b = f.unit("SoloBeast", 'A', 300.0f, 300.0f);
	f.frames(2);
	Object *archer = firstRider(*b);
	hit(*b, 599.0f);
	CHECK_FALSE(archer->isEffectivelyDead());
}

TEST_CASE("HordeTransportContainDamage retail: a Mumakil brought to half its health keeps four of its six Haradrim archers")
{
	if (!hudtest::haveWorld("horde transport contain damage"))
	{
		return;
	}
	hudtest::Rig r(hudtest::shared());
	const ShroudManager *sm = r.game->logic().shroud();
	REQUIRE(sm != nullptr);
	const Coord3D centre{ sm->originX() + sm->cellSize() * (float)sm->cellCountX() * 0.5f, sm->originY() + sm->cellSize() * (float)sm->cellCountY() * 0.5f, 0.0f };
	std::string err;
	Object *mumak = r.game->createObject("MordorMumakil", r.local->getPlayerIndex(), centre, 0.0f, &err);
	REQUIRE_MESSAGE(mumak != nullptr, err);
	r.frame(3);
	Object *riders = firstRider(*mumak);
	CHECK(riders->getTemplate()->getName() == "MordorHaradrimArcherHordeOnMumakil");
	REQUIRE(membersOf(*riders).size() == 6u);
	const float max = mumak->getBodyModule()->getMaxHealth();
	REQUIRE(mumak->getBodyModule()->getHealth() == max);
	hit(*mumak, max * 0.5f - 1.0f); // just above half: int(3.0..) + 1
	CHECK(membersOf(*riders).size() == 4u);
}
