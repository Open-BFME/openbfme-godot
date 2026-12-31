// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "GameClient/SpellPrewarm.h"

TEST_CASE("Local spell inventory includes direct effects, weather and heal objects once")
{
	SpellPrewarm inventory;
	PlayerHealSpecialPowerModuleData heal;
	heal.m_triggerFX = "Start";
	heal.m_healFX = "Heal";
	heal.m_healOCL = "Replenish";
	inventory.collect(heal);
	inventory.collect(heal);
	CloudBreakSpecialPowerModuleData weather;
	weather.m_sunbeamObject = "Sunbeam";
	weather.m_fx = "Centre";
	inventory.collect(weather);
	OCLSpecialPowerModuleData summon;
	summon.m_ocl = "Summon";
	summon.m_upgradeOCL.emplace_back("Upgrade", "Veteran");
	inventory.collect(summon);
	CHECK(inventory.effects == std::set<std::string>{ "Centre", "Heal", "Start" });
	CHECK(inventory.creations == std::set<std::string>{ "Replenish", "Summon", "Veteran" });
	CHECK(inventory.roots == std::set<std::string>{ "Sunbeam" });
	CHECK(inventory.weapons.empty());
}

TEST_CASE("Spell weapons include delayed repeated shots without requiring a lifetime module")
{
	SpellPrewarm inventory;
	FireWeaponUpdateModuleData volley;
	volley.m_nuggets.resize(3);
	volley.m_nuggets[0].weaponName = "First";
	volley.m_nuggets[1].weaponName = "Second";
	volley.m_nuggets[2].weaponName = "First";
	inventory.collect(volley);
	DevastateSpecialPowerModuleData trees;
	trees.m_fireWeapon = "Final";
	trees.m_fx = "Tree";
	inventory.collect(trees);
	CHECK(inventory.weapons == std::set<std::string>{ "Final", "First", "Second" });
	WeaponTemplate weapon;
	weapon.m_fireFXs[0] = "Burst";
	weapon.m_fireFXs[1] = "Burst";
	weapon.m_fireFXs[3] = "Elite";
	weapon.m_preAttackFXs[0] = "Windup";
	weapon.m_projectileExhaust[0] = "Smoke";
	inventory.collect(weapon);
	CHECK(inventory.effects == std::set<std::string>{ "Burst", "Elite", "Tree", "Windup" });
	CHECK(inventory.particles == std::set<std::string>{ "Smoke" });
}
