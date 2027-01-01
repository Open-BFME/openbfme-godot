// OpenBFME. GPL-3.0.
// FloatUpdate moves enabled objects to the water surface; wobble remains a client visual stop.
#pragma once

#include "Common/INI.h"
#include "GameLogic/Module/UpdateModule.h"

class ModuleFactory;

class FloatUpdateModuleData : public ModuleData
{
public:
	bool m_enabled = false;
	static void buildFieldParse(MultiIniFieldParse &parse);
};

class FloatUpdate : public UpdateModule
{
public:
	OBFME_MODULE_XFER(FloatUpdate)
	FloatUpdate(Thing *thing, const FloatUpdateModuleData *data);
	UpdateSleepTime update() override;
	void crc(StateHasher &hasher) const override;
	static void registerClass(ModuleFactory &factory);

private:
	bool m_enabled;
};
