// OpenBFME. GPL-3.0.
#pragma once

#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/Module/CombatModules.h"

// A spell may create an invisible seed, then a visible timed projectile.
// The latter still needs its impact list, even though its model is visible.
template <class Visit>
bool visitTimedPayloadFX(const ThingTemplate &thing, const Visit &visit)
{
	bool timed = false, armed = false;
	const auto &modules = thing.behaviorModules().nuggets();
	for (const auto &module : modules)
	{
		timed |= module.name == "LifetimeUpdate";
		armed |= module.name == "FireWeaponUpdate";
	}
	if (!timed || !armed) return false;
	for (const auto &module : modules)
	{
		const auto *death = dynamic_cast<const SlowDeathBehaviorModuleData *>(module.data.get());
		if (!death) continue;
		for (const auto &phase : death->m_fx)
			for (const auto &name : phase) visit(name);
	}
	return true;
}
