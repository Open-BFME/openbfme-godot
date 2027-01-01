// OpenBFME. GPL-3.0.
// DemoTrapUpdate field tables: RW 0xC65580 / BFME2 0xC4EEC8.

#pragma once

#include "GameLogic/BitFlags.h"
#include "GameLogic/Module/UpdateModule.h"

#include <string>

class ModuleFactory;
class WeaponTemplate;

class DemoTrapUpdateModuleData : public ModuleData
{
public:
	bool m_defaultProximityMode = false;
	int m_detonationWeaponSlot = 0;
	int m_proximityModeWeaponSlot = 0;
	int m_manualModeWeaponSlot = 0;
	float m_triggerDetonationRange = 0.0f;
	KindOfMaskType m_ignoreTargetTypes{};
	UnsignedInt m_scanRate = 0;
	bool m_autoDetonationWithFriendsInvolved = false;
	const WeaponTemplate *m_detonationWeapon = nullptr;
	bool m_detonateWhenKilled = false;

	static void buildFieldParse(MultiIniFieldParse &p);
};

class DemoTrapUpdate : public UpdateModule
{
public:
	OBFME_MODULE_XFER(DemoTrapUpdate)
	DemoTrapUpdate(Thing *thing, const DemoTrapUpdateModuleData *data);
	static void registerClass(ModuleFactory &modules);

	void onObjectCreated() override;
	UpdateSleepTime update() override;
	void crc(StateHasher &hasher) const override;

	UnsignedInt nextScanFrames() const { return m_nextScanFrames; }
	bool detonated() const { return m_detonated; }

private:
	void detonate();

	const DemoTrapUpdateModuleData *m_data;
	UnsignedInt m_nextScanFrames = 0;
	bool m_detonated = false;
};
