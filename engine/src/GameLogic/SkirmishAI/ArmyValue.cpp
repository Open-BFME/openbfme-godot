// OpenBFME. GPL-3.0. See ArmyValue.h (Commander v2; not a port).

#include "GameLogic/SkirmishAI/ArmyValue.h"

#include "Common/BuildAssistant.h"
#include "Common/Player.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Module/HordeContain.h"
#include "GameLogic/Module/SlavedUpdate.h"
#include "GameLogic/Module/SpawnBehavior.h"
#include "GameLogic/Module/StructureModules.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SkirmishAI/AIBattlefield.h"

#include <algorithm>

namespace ArmyValue
{
namespace
{
const HordeContain *hordeOf(const Object &obj)
{
	ContainModuleInterface *c = obj.getContain();
	return c && c->getHordeContainInterface() ? dynamic_cast<const HordeContain *>(c) : nullptr;
}

int healthPermille(const Object &obj)
{
	const BodyModuleInterface *body = obj.getBodyModule();
	if (!body)
	{
		return 1000; // nothing can wound it
	}
	const float health = body->getHealth(), maxHealth = body->getMaxHealth();
	if (!(maxHealth > 0.0f) || !(health > 0.0f))
	{
		return 0;
	}
	return std::clamp(SimMath::truncToInt32(SimMath::divf32(SimMath::mulf32(health, 1000.0f), maxHealth)), 0, 1000);
}

int fullMembers(const HordeContain &horde)
{
	int count = 0;
	for (const InitialPayloadEntry &e : horde.hordeData().m_transport.m_initialPayload)
	{
		count += std::max(0, e.count);
	}
	return count > 0 ? count : std::max(1, horde.getSlotCapacity());
}

// it leaves by itself when its time is up (a summon). A clock that waits to be started does not count yet
bool isTimed(const Object &obj)
{
	const LifetimeUpdate *life = dynamic_cast<const LifetimeUpdate *>(obj.findModule("LifetimeUpdate"));
	return life && !life->waitingForWakeUp();
}

long long costOf(const Object &obj)
{
	const ThingTemplate *t = obj.getTemplate();
	const int cost = t ? BuildAssistant::calcCostToBuild(*t, nullptr, nullptr, -1) : 0;
	if (cost <= 0 || isTimed(obj))
	{
		return 0;
	}
	// one who lives in a building that sends out others when he falls: its price is all they cost
	const SlavedUpdate *slaved = dynamic_cast<const SlavedUpdate *>(obj.findModule("SlavedUpdate"));
	const Object *keeper = slaved ? obj.logic().findObjectByID(slaved->getSlaverID()) : nullptr;
	const SpawnBehavior *home = keeper && keeper != &obj ? dynamic_cast<const SpawnBehavior *>(keeper->findModule("SpawnBehavior")) : nullptr;
	const int price = home && home->data()->m_spawnNumber > 0 ? BuildAssistant::calcCostToBuild(*keeper->getTemplate(), nullptr, nullptr, -1) : 0;
	return price > 0 ? std::min(cost, std::max(1, price / home->data()->m_spawnNumber)) : cost; // a lair that nobody paid for says nothing
}
} // namespace

Strength strengthOf(const Object &obj)
{
	Strength s;
	const HordeContain *horde = hordeOf(obj);
	if (!horde)
	{
		s.full = 1;
		if (!obj.isEffectivelyDead())
		{
			s.living = 1;
			s.healthPermille = healthPermille(obj);
		}
		return s;
	}
	s.full = fullMembers(*horde);
	auto add = [&s](const Object *m) {
		if (m && !m->isEffectivelyDead())
		{
			++s.living;
			s.healthPermille += healthPermille(*m);
		}
	};
	for (const Object *m : *horde->getContainedItemsList())
	{
		add(m);
	}
	for (ObjectID id : horde->membersEntering()) // out of the list on their way into a garrison, still this horde's
	{
		add(obj.logic().findObjectByID(id));
	}
	return s;
}

Kind kindOf(const Object &obj)
{
	static const int structure = ObjectTemplateInfoBuilder::kindOfIndex("STRUCTURE"), hero = ObjectTemplateInfoBuilder::kindOfIndex("HERO");
	if (costOf(obj) == 0)
	{
		return Kind::None;
	}
	const Object *horde = obj.getHordeObject(false);
	if (horde && horde != &obj)
	{
		return Kind::None;
	}
	if (strengthOf(obj).living == 0)
	{
		return Kind::None;
	}
	if ((structure >= 0 && obj.isKindOf((unsigned)structure)) || AIBattlefield::isFixture(obj.logic(), *obj.getTemplate()))
	{
		return Kind::Structure;
	}
	return hero >= 0 && obj.isKindOf((unsigned)hero) ? Kind::Hero : Kind::Unit;
}

long long milliPerMember(const Object &obj)
{
	return costOf(obj) * 1000 / strengthOf(obj).full;
}

long long milliValue(const Object &obj)
{
	const Object *horde = obj.getHordeObject(false);
	if (horde && horde != &obj)
	{
		return 0;
	}
	const Strength s = strengthOf(obj);
	return costOf(obj) * s.healthPermille / s.full;
}

Totals totalsOf(const GameLogic &logic, const Player &player)
{
	Totals t;
	for (const Object *o = logic.getFirstObject(); o; o = o->getNextObject())
	{
		if (o->getControllingPlayer() != &player)
		{
			continue;
		}
		switch (kindOf(*o))
		{
		case Kind::Unit:
			t.unitMilli += milliValue(*o);
			++t.units;
			break;
		case Kind::Hero:
			t.heroMilli += milliValue(*o);
			++t.heroes;
			break;
		case Kind::Structure:
			t.structureMilli += milliValue(*o);
			++t.structures;
			break;
		case Kind::None:
			break;
		}
	}
	return t;
}
} // namespace ArmyValue
