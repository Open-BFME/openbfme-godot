// OpenBFME. GPL-3.0.
// AutoFindHealingUpdate scans for nearby heal pads on the retail cadence.
#pragma once

#include "Common/INI.h"
#include "GameLogic/Module/UpdateModule.h"

class ModuleFactory;

class AutoFindHealingUpdateModuleData : public ModuleData
{
public:
	UnsignedInt m_scanFrames = 0;
	float m_scanRange = 0.0f;
	float m_neverHeal = 0.95f;
	float m_alwaysHeal = 0.25f;
	static void buildFieldParse(MultiIniFieldParse &parse);
};

class AutoFindHealingUpdate : public UpdateModule
{
public:
	OBFME_MODULE_XFER(AutoFindHealingUpdate)
	AutoFindHealingUpdate(Thing *thing, const AutoFindHealingUpdateModuleData *data);
	UpdateSleepTime update() override;
	void crc(StateHasher &hasher) const override;
	static void registerClass(ModuleFactory &factory);

private:
	const AutoFindHealingUpdateModuleData *m_data;
	UnsignedInt m_nextScanFrames = 0;
};
