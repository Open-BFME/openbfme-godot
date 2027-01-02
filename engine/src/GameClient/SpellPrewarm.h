// OpenBFME. GPL-3.0.
#pragma once

#include "GameLogic/Module/SpellBookPowers.h"
#include "GameLogic/Module/SpellEffectModules.h"
#include "GameLogic/Weapon.h"

#include <set>
#include <string>

// Client inventory only. Collect direct resources before filtering by
// creation-list type. Repeated targets and weapon phases can share a list.
struct SpellPrewarm
{
	std::set<std::string> effects, particles, creations, roots;
	std::set<std::string> weapons;

	static void add(std::set<std::string> &names, const std::string &name)
	{
		if (!name.empty()) names.insert(name);
	}

	void collect(const SpecialPowerModuleData &power)
	{
		add(effects, power.m_initiateFX);
		add(effects, power.m_triggerFX);
		add(effects, power.m_attributeModifierFX);
		add(effects, power.m_antiFX);
		if (const auto *heal = dynamic_cast<const PlayerHealSpecialPowerModuleData *>(&power))
		{
			add(effects, heal->m_healFX);
			add(creations, heal->m_healOCL);
		}
		if (const auto *area = dynamic_cast<const AreaSpecialPowerModuleData *>(&power)) add(effects, area->m_fx);
		if (const auto *cloud = dynamic_cast<const CloudBreakSpecialPowerModuleData *>(&power)) add(roots, cloud->m_sunbeamObject);
		if (const auto *trees = dynamic_cast<const DevastateSpecialPowerModuleData *>(&power))
		{
			add(effects, trees->m_fx);
			add(weapons, trees->m_fireWeapon);
		}
		if (const auto *land = dynamic_cast<const TaintSpecialPowerModuleData *>(&power))
		{
			add(effects, land->m_taintFX);
			add(roots, land->m_taintObject);
			add(creations, land->m_taintOCL);
		}
		if (const auto *wood = dynamic_cast<const ElvenWoodSpecialPowerModuleData *>(&power))
		{
			add(effects, wood->m_elvenWoodFX);
			add(roots, wood->m_elvenGroveObject);
			add(creations, wood->m_elvenWoodOCL);
		}
		if (const auto *ocl = dynamic_cast<const OCLSpecialPowerModuleData *>(&power))
		{
			add(creations, ocl->m_ocl);
			for (const auto &upgrade : ocl->m_upgradeOCL) add(creations, upgrade.second);
		}
	}

	// FireWeaponUpdate also runs on DeletionUpdate objects. Its firing
	// effects do not depend on how the object eventually disappears.
	void collect(const FireWeaponUpdateModuleData &fire)
	{
		for (const auto &shot : fire.m_nuggets) add(weapons, shot.weaponName);
	}

	void collect(const WeaponTemplate &weapon)
	{
		for (const auto &name : weapon.m_fireFXs) add(effects, name);
		for (const auto &name : weapon.m_preAttackFXs) add(effects, name);
		for (const auto &name : weapon.m_projectileExhaust) add(particles, name);
		add(effects, weapon.m_fireFlankFX);
	}
};
