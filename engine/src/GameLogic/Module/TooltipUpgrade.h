// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (UpgradeModule.h).
//
// TooltipUpgrade: overrides an object's tooltip DisplayName and Description string labels when its
// trigger upgrade completes, and clears the override when the upgrade is removed.
//
// Target facts (RotWK 2.01, engine/data/rotwk-201/module-registry.json & field-tables.json):
//   * Module registration: create RW 0x6504C2, createData RW 0x655697, vtable RW 0xC09AD0, site RW 0x65A7F2,
//     type MODULETYPE_BEHAVIOR (0), mask 0x84 (Upgrade + Behavior).
//   * Field tables: UpgradeModuleData (RW 0xC76AD8, extra 8) + own table RW 0xC6F898:
//       - DisplayName (+0x138 / offset 312, RW 0x42EE5E parseAsciiString)
//       - Description (+0x13C / offset 316, RW 0x42EE5E parseAsciiString)
//
// Donor facts (BFME2 1.06, Open-BFME/BFME2-Rebuild):
//   * TooltipUpgradeModuleData.h (size 0x120): m_displayName (+0x118), m_description (+0x11C).
//   * src/unk/O004B7A9D.cpp:
//       - upgradeImplementation (BFME2 0x004B7A9D): sets display name and description overrides on the
//         object's drawable and marks UI dirty.
//       - upgradeRemovalImplementation (BFME2 0x004B7ADB): when isAlreadyUpgraded(), clears tooltip
//         string overrides on the drawable, marks UI dirty, and sets upgradeExecuted(false).
//   * src/unk/O004B79AD.cpp: runtime size 0x1C == sizeof(UpgradeModule); xfer is UpgradeModule::xfer.
//     Here m_appliedFrame records the logic frame + 1 of the latest application so multiple TooltipUpgrade
//     modules on one object resolve newest-wins for presentation readers (same pattern as ObjectImageUpgrade).
#pragma once

#include "GameLogic/Module/UpgradeModule.h"

#include <string>

class ModuleFactory;
class Object;
class StateHasher;

class TooltipUpgradeModuleData : public UpgradeModuleData
{
public:
	std::string m_displayName; ///< DisplayName (RW 0xC6F898 +0x138; BFME2 +0x118)
	std::string m_description; ///< Description (RW 0xC6F898 +0x13C; BFME2 +0x11C)
	static void buildFieldParse(MultiIniFieldParse &p);
};

class TooltipUpgrade : public UpgradeModule
{
public:
	OBFME_MODULE_XFER(TooltipUpgrade)
	TooltipUpgrade(Thing *thing, const TooltipUpgradeModuleData *data)
		: UpgradeModule(thing, data), m_data(data) {}

	void crc(StateHasher &h) const override;

	// Presentation lookups: returns the most recently applied active TooltipUpgrade's DisplayName / Description
	// label on `obj`, or empty string when no TooltipUpgrade override is active.
	static std::string displayNameOf(const Object &obj);
	static std::string descriptionOf(const Object &obj);

	static void registerClass(ModuleFactory &factory);

protected:
	void upgradeImplementation() override; // BFME2 0x004B7A9D
	void processUpgradeRemoval() override; // BFME2 0x004B7ADB

private:
	static std::string lookupField(const Object &obj, bool wantDescription);
	const TooltipUpgradeModuleData *m_data;
	unsigned m_appliedFrame = 0; ///< logic frame + 1 of the last application; 0 = not active
};
