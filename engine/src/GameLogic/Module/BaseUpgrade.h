// OpenBFME. GPL-3.0.
//
// BaseUpgrade: spawns a structure for the controlling player when its upgrade triggers,
// placing it at the owner's configured placement bone (or owner position/orientation fallback).
//
// TARGET FACTS (RotWK 2.01 game.dat; engine/data/rotwk-201/module-registry.json & field-tables.json):
//   * Registered as Behavior module "BaseUpgrade" (type 0, interface mask 132 / 0x84 =
//     MODULEINTERFACE_UPGRADE | ..., create RW 0x64fb99, createData RW 0x64fbd1, vtable RW 0xc6de00,
//     registration site RW 0x65a2b2).
//   * Field table chain: UpgradeModuleData (RW 0xc76ad8, extra 8) + own table RW 0xc6deb8:
//     - BuildingTemplateName (fn RW 0x42ee5e = INI::parseAsciiString, offset 312)
//     - PlacementPrefix (fn RW 0x42ee5e = INI::parseAsciiString, offset 316)
//     - PlacementIndex (fn RW 0x42ec5e = INI::parseInt, offset 320)
//
// DONOR FACTS (Open-BFME/BFME2-Rebuild: include/GameLogic/Module/BaseUpgrade{,ModuleData}.h,
//   src/unk/O004B362D.cpp, src/unk/G004B37CA.cpp):
//   * BaseUpgrade inherits UpgradeModule with no extra runtime fields (sizeof == 0x1C).
//   * upgradeImplementation (BFME2 0x004B37CA): validates owner object, controlling player, and
//     ThingTemplate for BuildingTemplateName; resolves placement bone via Drawable::getPristineBonePositions
//     using PlacementPrefix and PlacementIndex (falling back to owner position and orientation when bone
//     index is out of range); spawns building on player->getDefaultTeam(), sets producer & builder to owner,
//     sets position & orientation, adds building to pathfind map, and notifies player->onStructureCreated.
//   * upgradeRemovalImplementation: empty no-op (BFME2 0x000B3FD0).
//   * xfer (BFME2 0x004B8710): delegates to UpgradeModule::xfer.
//
// UNPORTED / INFERENCE:
//   * Placement bones are queried through the deterministic simulation bone provider
//     (CombatState::launchOffsets()->multiLogicalBones, matching Drawable::getPristineBonePositions);
//     when no provider is installed, BaseUpgrade reports via GameLogic::reportError and falls back to
//     the owner's position and orientation (BFME2 0x004B37CA else-branch).
//   * Native save version 2 delegates to UpgradeModule::xfer; version 1 loads pre-port saves that stored
//     an UnportedBehaviorModule shell (xferBehaviorModule only) and resets upgradeExecuted to false.

#pragma once

#include "GameLogic/Module/UpgradeModule.h"

#include <string>

class ModuleFactory;

class BaseUpgradeModuleData : public UpgradeModuleData
{
public:
	std::string m_buildingTemplateName; ///< RW 0xc6deb8 +0x138 (BFME2 +0x118)
	std::string m_placementPrefix;      ///< RW 0xc6deb8 +0x13C (BFME2 +0x11C)
	int m_placementIndex = 0;           ///< RW 0xc6deb8 +0x140 (BFME2 +0x120)

	static void buildFieldParse(MultiIniFieldParse &p);
};

class BaseUpgrade : public UpgradeModule
{
public:
	OBFME_MODULE_XFER(BaseUpgrade)
	BaseUpgrade(Thing *thing, const BaseUpgradeModuleData *data);
	~BaseUpgrade() override = default;

	static void registerClass(ModuleFactory &modules);

	const BaseUpgradeModuleData *baseUpgradeData() const { return m_data; }

protected:
	void upgradeImplementation() override;
	void processUpgradeRemoval() override {}

private:
	const BaseUpgradeModuleData *m_data = nullptr;
};
