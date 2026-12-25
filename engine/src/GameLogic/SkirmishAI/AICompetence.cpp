// OpenBFME. GPL-3.0. See AICompetence.h (Commander v2; not a port).

#include "GameLogic/SkirmishAI/AICompetence.h"

#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectFilterMatch.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/Weapon.h"
#include "GameLogic/WeaponNugget.h"
#include "GameLogic/WeaponStores.h"

#include <algorithm>
#include <memory>

namespace AICompetence
{
namespace
{
Object &representative(Object &obj)
{
	ContainModuleInterface *c = obj.getContain();
	if (c && c->getHordeContainInterface())
	{
		if (const ContainModuleInterface::ContainedItemsList *members = c->getContainedItemsList())
		{
			for (Object *m : *members)
			{
				if (m && !m->isEffectivelyDead())
				{
					return *m;
				}
			}
		}
	}
	return obj;
}

// the first damage nugget, the projectile's warhead included: the walk of ObjectWeapons::estimateWeaponDamage
const DamageNugget *firstDamageNugget(const WeaponTemplate &weapon)
{
	const WeaponTemplate *source = &weapon;
	for (int pass = 0; pass < 2; ++pass)
	{
		const WeaponTemplate *warhead = nullptr;
		for (const std::shared_ptr<WeaponNugget> &n : source->m_nuggets)
		{
			if (n->kind() == NUGGET_DAMAGE || n->kind() == NUGGET_DOT)
			{
				return static_cast<const DamageNugget *>(n.get());
			}
			if (pass == 0 && !warhead && n->kind() == NUGGET_PROJECTILE && TheWeaponStore)
			{
				warhead = TheWeaponStore->findWeaponTemplate(static_cast<const ProjectileNugget *>(n.get())->m_warheadTemplateName);
			}
		}
		if (!warhead)
		{
			return nullptr;
		}
		source = warhead;
	}
	return nullptr;
}

int nuggetPercent(const DamageNugget &nugget, Object &attacker, Object &victim)
{
	const BodyModuleInterface *body = victim.getBodyModule();
	if (!body || nugget.m_damageType == DAMAGE_HEALING)
	{
		return -1;
	}
	DamageInfoInput in;
	in.m_amount = 1000.0f;
	in.m_damageType = nugget.m_damageType;
	const long long armourPermille = SimMath::truncToInt32(body->estimateDamage(in));
	long long scalarPermille = 1000;
	for (const DamageScalarEntry &e : nugget.m_damageScalar)
	{
		if (ObjectFilterMatch::allows(attacker.logic(), e.filter, victim, attacker.getControllingPlayer()))
		{
			scalarPermille = SimMath::truncToInt32(SimMath::mulf32(e.scalar, 1000.0f));
			break;
		}
	}
	return (int)std::max(0LL, armourPermille * scalarPermille / 10000);
}
} // namespace

int effectPercent(Object &attacker, Object &victim)
{
	Object &a = representative(attacker);
	Object &v = representative(victim);
	const ObjectWeapons *weapons = a.getWeapons();
	int best = -1;
	for (int slot = 0; weapons && slot < WEAPONSLOT_COUNT; ++slot)
	{
		const Weapon *weapon = weapons->weaponInSlot(slot);
		if (!weapon || !weapon->getTemplate() || !weapons->canDamage(*weapon, v))
		{
			continue;
		}
		if (const DamageNugget *nugget = firstDamageNugget(*weapon->getTemplate()))
		{
			best = std::max(best, nuggetPercent(*nugget, a, v));
		}
	}
	return best;
}
} // namespace AICompetence
