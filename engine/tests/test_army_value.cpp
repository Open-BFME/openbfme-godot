// OpenBFME unit tests. GPL-3.0.
// ArmyValue (Commander v2): the value of a horde falls with every man it loses and never rises when somebody dies. The measure it replaces, build cost times the mean
// health of the living men, rose when a wounded man died.

#include "doctest.h"

#include "CombatTestUtil.h"
#include "StealthArena.h"

#include "Common/BuildAssistant.h"
#include "GameLogic/Damage.h"
#include "GameLogic/Module/SlavedUpdate.h"
#include "GameLogic/Module/StructureModules.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SkirmishAI/ArmyValue.h"

#include <random>
#include <string>
#include <vector>

namespace
{
const char kValueObjects[] =
	"Object ValueMan\n"
	"  KindOf = INFANTRY SELECTABLE\n"
	"  VisionRange = 200\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"  End\n"
	"  LocomotorSet\n"
	"    Locomotor = WalkerLoco\n"
	"    Condition = SET_NORMAL\n"
	"    Speed = 55\n"
	"  End\n"
	"End\n"
	"Object ValueHorde\n"
	"  BuildCost = 300\n"
	"  KindOf = HORDE MELEE_HORDE SELECTABLE CAN_ATTACK\n"
	"  Body = ImmortalBody ModuleTag_Body\n"
	"    MaxHealth = 1\n"
	"  End\n"
	"  Behavior = HordeAIUpdate ModuleTag_AI\n"
	"  End\n"
	"  Behavior = HordeContain ModuleTag_Contain\n"
	"    RankInfo = RankNumber:1 UnitType:ValueMan Position:X:50 Y:0 Position:X:50 Y:20 Position:X:50 Y:-20\n"
	"    Slots = 3\n"
	"    InitialPayload = ValueMan 3\n"
	"  End\n"
	"  LocomotorSet\n"
	"    Locomotor = HordeLoco\n"
	"    Condition = SET_NORMAL\n"
	"    Speed = 50\n"
	"  End\n"
	"End\n"
	"Object ValueHero\n"
	"  BuildCost = 1000\n"
	"  KindOf = HERO INFANTRY SELECTABLE CAN_ATTACK\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 800\n"
	"  End\n"
	"End\n"
	"Object ValueSummon\n"
	"  BuildCost = 600\n"
	"  KindOf = INFANTRY SELECTABLE CAN_ATTACK\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"  Behavior = LifetimeUpdate ModuleTag_Life\n"
	"    MinLifetime = 60000\n"
	"    MaxLifetime = 60000\n"
	"  End\n"
	"End\n"
	"Object ValueSleeper\n"
	"  BuildCost = 600\n"
	"  KindOf = INFANTRY SELECTABLE CAN_ATTACK\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"  Behavior = LifetimeUpdate ModuleTag_Life\n"
	"    MinLifetime = 60000\n"
	"    MaxLifetime = 60000\n"
	"    WaitForWakeUp = Yes\n"
	"  End\n"
	"End\n"
	"Object ValueSpider\n"
	"  BuildCost = 250\n"
	"  KindOf = INFANTRY SELECTABLE CAN_ATTACK\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"  Behavior = SlavedUpdate ModuleTag_Slave\n"
	"  End\n"
	"End\n"
	"Object ValueNest\n"
	"  BuildCost = 500\n"
	"  KindOf = STRUCTURE IMMOBILE SELECTABLE\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 1000\n"
	"  End\n"
	"  Behavior = SpawnBehavior ModuleTag_Spawn\n"
	"    SpawnNumber = 5\n"
	"    SpawnReplaceDelay = 60000\n"
	"    SpawnTemplateName = ValueSpider\n"
	"  End\n"
	"End\n"
	"Object ValueFarm\n"
	"  BuildCost = 250\n"
	"  KindOf = STRUCTURE IMMOBILE SELECTABLE\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 1000\n"
	"  End\n"
	"End\n";

void wound(Object &o, float amount)
{
	DamageInfo d;
	d.m_input.m_amount = amount;
	d.m_input.m_damageType = DAMAGE_UNRESISTABLE;
	o.attemptDamage(d);
}

std::vector<Object *> livingMembers(Object &horde)
{
	std::vector<Object *> out;
	for (Object *m : *horde.getContain()->getContainedItemsList())
	{
		if (!m->isEffectivelyDead())
		{
			out.push_back(m);
		}
	}
	return out;
}
} // namespace

TEST_CASE("army value: a horde is worth its cost per living man by health, and the death of a wounded man lowers it")
{
	combattest::CombatWorld w(kValueObjects);
	Object *horde = w.unit("ValueHorde", 'A', 300, 300);
	std::vector<Object *> men = livingMembers(*horde);
	REQUIRE(men.size() == 3u);
	CHECK(ArmyValue::kindOf(*horde) == ArmyValue::Kind::Unit);
	CHECK(ArmyValue::milliValue(*horde) == 300000);
	CHECK(ArmyValue::milliPerMember(*horde) == 100000);
	// a member is counted through its horde only
	CHECK(ArmyValue::kindOf(*men[0]) == ArmyValue::Kind::None);
	CHECK(ArmyValue::milliValue(*men[0]) == 0);

	wound(*men[0], 90.0f); // 10 + 100 + 100 of 300 health; the mean of the living is 70 %
	CHECK(ArmyValue::milliValue(*horde) == 210000);
	men[0]->kill(DAMAGE_UNRESISTABLE, 0); // the mean of the living is back at 100 %, the horde is not
	const ArmyValue::Strength s = ArmyValue::strengthOf(*horde);
	CHECK(s.living == 2);
	CHECK(s.full == 3);
	CHECK(s.permille() == 666);
	CHECK(ArmyValue::milliValue(*horde) == 200000);
	men[1]->kill(DAMAGE_UNRESISTABLE, 0);
	CHECK(ArmyValue::milliValue(*horde) == 100000);
	men[2]->kill(DAMAGE_UNRESISTABLE, 0);
	CHECK(ArmyValue::milliValue(*horde) == 0);
	CHECK(ArmyValue::kindOf(*horde) == ArmyValue::Kind::None);
}

TEST_CASE("army value: a summon whose time is running is worth nothing; a unit whose clock has not been started is worth its cost")
{
	combattest::CombatWorld w(kValueObjects);
	Object *summon = w.unit("ValueSummon", 'A', 300, 300);
	Object *sleeper = w.unit("ValueSleeper", 'A', 500, 300);
	CHECK(ArmyValue::kindOf(*summon) == ArmyValue::Kind::None);
	CHECK(ArmyValue::milliValue(*summon) == 0);
	CHECK(ArmyValue::kindOf(*sleeper) == ArmyValue::Kind::Unit);
	CHECK(ArmyValue::milliValue(*sleeper) == 600000);
	LifetimeUpdate *life = dynamic_cast<LifetimeUpdate *>(sleeper->findModule("LifetimeUpdate"));
	REQUIRE(life != nullptr);
	life->wakeUp();
	CHECK(ArmyValue::milliValue(*sleeper) == 0);
}

TEST_CASE("army value: those who live in a building that sends out others share its price, whatever a battalion of them costs")
{
	combattest::CombatWorld w(kValueObjects);
	Object *nest = w.unit("ValueNest", 'A', 300, 300);
	Object *guard = w.unit("ValueSpider", 'A', 340, 300), *wild = w.unit("ValueSpider", 'A', 500, 500);
	SlavedUpdate *slaved = dynamic_cast<SlavedUpdate *>(guard->findModule("SlavedUpdate"));
	REQUIRE(slaved != nullptr);
	CHECK(ArmyValue::milliValue(*guard) == 250000);
	slaved->onEnslave(nest);
	CHECK(ArmyValue::milliValue(*guard) == 100000);
	CHECK(ArmyValue::kindOf(*guard) == ArmyValue::Kind::Unit);
	wound(*guard, 50.0f);
	CHECK(ArmyValue::milliValue(*guard) == 50000);
	CHECK(ArmyValue::milliValue(*wild) == 250000);
	CHECK(ArmyValue::milliValue(*nest) == 500000);
}

TEST_CASE("army value: heroes and buildings by health, an object without a cost is worth nothing, and a player's totals add up")
{
	combattest::CombatWorld w(kValueObjects);
	Object *hero = w.unit("ValueHero", 'A', 300, 300);
	Object *farm = w.unit("ValueFarm", 'A', 500, 300);
	Object *free = w.unit("ValueMan", 'A', 400, 400);
	w.unit("ValueHorde", 'A', 300, 500);
	w.unit("ValueHorde", 'B', 700, 700);
	wound(*hero, 200.0f);
	wound(*farm, 500.0f);
	CHECK(ArmyValue::milliValue(*hero) == 750000);
	CHECK(ArmyValue::milliValue(*farm) == 125000);
	CHECK(ArmyValue::milliValue(*free) == 0);
	CHECK(ArmyValue::kindOf(*hero) == ArmyValue::Kind::Hero);
	CHECK(ArmyValue::kindOf(*farm) == ArmyValue::Kind::Structure);
	CHECK(ArmyValue::kindOf(*free) == ArmyValue::Kind::None);

	const ArmyValue::Totals t = ArmyValue::totalsOf(*w.logic, *w.playerOf('A'));
	CHECK(t.unitMilli == 300000);
	CHECK(t.heroMilli == 750000);
	CHECK(t.structureMilli == 125000);
	CHECK(t.armyMilli() == 1050000);
	CHECK(t.units == 1);
	CHECK(t.heroes == 1);
	CHECK(t.structures == 1);
}

TEST_CASE("army value retail: the engines on a fortress and on walls belong to their building, those of the field to the army")
{
	if (!hudtest::haveWorld("army value: the retail engines"))
	{
		return;
	}
	stealthtest::Arena a(hudtest::shared());
	auto kindOf = [&a](const char *name) {
		const Object *o = a.place(name, 0, 600.0f, 600.0f);
		REQUIRE_MESSAGE(o, name);
		return ArmyValue::kindOf(*o);
	};
	for (const char *name : { "MordorFortressCatapult", "MordorMinasMorgulCatapult", "MenTrebuchetFortress", "GondorMinasMorgulTrebuchet", "DwarvenCatapultFortress", "DwarvenMinasMorgulCatapult",
			 "DwarvenWallCatapult", "IsengardFortressBallista", "IsengardWallBallista", "AngmarTrollSlingFortress", "AngmarTrollSlingMinasMorgul", "WildMountainGiantSentry" })
	{
		CHECK_MESSAGE(kindOf(name) == ArmyValue::Kind::Structure, name);
	}
	for (const char *name : { "MordorCatapult", "GondorTrebuchet", "DwarvenCatapult", "IsengardBallista", "AngmarTrollSling", "WildMountainGiant" })
	{
		CHECK_MESSAGE(kindOf(name) == ArmyValue::Kind::Unit, name);
	}
}

TEST_CASE("army value retail: for every horde the game can sell, wounding and killing its men in any order never raises its value, which ends at 0")
{
	if (!hudtest::haveWorld("army value: the retail hordes"))
	{
		return;
	}
	static const int hordeKind = ObjectTemplateInfoBuilder::kindOfIndex("HORDE");
	std::mt19937 rng(20261222u);
	int hordes = 0, timedHordes = 0, meanRose = 0, notFull = 0;
	std::string firstRise, unusual, immortal;
	std::vector<std::string> names;
	for (const ThingTemplate *t : hudtest::shared().world->things().templates())
	{
		if (t && !t->getName().empty() && BuildAssistant::calcCostToBuild(*t, nullptr, nullptr, -1) > 0)
		{
			names.push_back(t->getName());
		}
	}
	stealthtest::Arena a(hudtest::shared());
	for (const std::string &name : names)
	{
		const ThingTemplate *t = hudtest::shared().world->things().findTemplate(name);
		if (!MaskTest(a.logic.templateInfo(t->getFinalOverride()).kindOf, (unsigned)hordeKind))
		{
			continue;
		}
		Object *o = a.place(name.c_str(), 0, 600.0f, 600.0f);
		if (!dynamic_cast<HordeContain *>(o->getContain()) || livingMembers(*o).empty())
		{
			a.logic.destroyObject(o);
			a.run(1);
			continue;
		}
		++hordes;
		const LifetimeUpdate *life = dynamic_cast<const LifetimeUpdate *>(o->findModule("LifetimeUpdate"));
		const bool timed = life && !life->waitingForWakeUp();
		timedHordes += timed ? 1 : 0;
		const long long cost = timed ? 0 : 1000LL * BuildAssistant::calcCostToBuild(*t, nullptr, nullptr, -1);
		long long value = ArmyValue::milliValue(*o);
		// a new horde of the initial payload is worth its cost, a summon nothing
		if (value != cost)
		{
			++notFull;
			unusual += " " + name + " " + std::to_string(value) + "/" + std::to_string(cost);
		}
		for (std::vector<Object *> men = livingMembers(*o); !men.empty(); men = livingMembers(*o))
		{
			Object &man = *men[rng() % men.size()];
			const BodyModuleInterface *body = man.getBodyModule();
			float sum = 0.0f;
			for (const Object *m : men)
			{
				sum += m->getBodyModule()->getHealth() / m->getBodyModule()->getMaxHealth();
			}
			const float meanBefore = sum / (float)men.size();
			const bool kill = rng() % 2 == 0 || body->getHealth() < 2.0f;
			const float ratio = body->getHealth() / body->getMaxHealth();
			if (kill)
			{
				man.kill(DAMAGE_UNRESISTABLE, 0);
				if (!man.isEffectivelyDead()) // an immortal body: the horde ends by its lifetime, not by losses
				{
					immortal += " " + name;
					value = 0;
					break;
				}
				if (men.size() > 1 && (sum - ratio) / (float)(men.size() - 1) > meanBefore)
				{
					++meanRose;
				}
			}
			else
			{
				wound(man, body->getHealth() * 0.5f);
			}
			const long long now = ArmyValue::milliValue(*o);
			if (now > value && firstRise.empty())
			{
				firstRise = name + " " + std::to_string(value) + " -> " + std::to_string(now);
			}
			value = now;
		}
		if (value != 0 && firstRise.empty())
		{
			firstRise = name + " is worth " + std::to_string(value) + " without a living man";
		}
		a.run(1);
	}
	MESSAGE(hordes << " hordes, " << timedHordes << " of them timed summons; the mean health of the living, the old measure, rose on " << meanRose << " of the kills; " << notFull << " new hordes not worth their cost:" << unusual << "; immortal men:" << immortal);
	CHECK(hordes > 100); // tolerance: the count is the loaded game's data; this only proves the loop ran over the rosters
	CHECK(meanRose > 100); // tolerance: random wounds; this only proves the kills include the case the old measure got wrong
	CHECK_MESSAGE(firstRise.empty(), firstRise);
	CHECK(notFull == 0);
}
