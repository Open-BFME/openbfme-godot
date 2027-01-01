// OpenBFME. GPL-3.0.
// RadarUpdate data: RotWK 2.01 table RW 0xC08208; BFME2 1.06 table 0xBF1EF8.

#pragma once

#include "GameLogic/Module/UpdateModule.h"

#include <string>

class ModuleFactory;

class RadarUpdateModuleData : public ModuleData
{
public:
	float m_radarExtendTime = 0.0f;
	static void buildFieldParse(MultiIniFieldParse &p);
};

class RadarUpdate : public UpdateModule
{
public:
	OBFME_MODULE_XFER(RadarUpdate)
	RadarUpdate(Thing *thing, const RadarUpdateModuleData *data);

	static void registerClass(ModuleFactory &modules);
	void extendRadar();
	static std::string stopLine();
	UpdateSleepTime update() override;
	void crc(StateHasher &hasher) const override;

	UnsignedInt extendDoneFrame() const { return m_extendDoneFrame; }
	bool extendComplete() const { return m_extendComplete; }
	bool radarActive() const { return m_radarActive; }

private:
	const RadarUpdateModuleData *m_data;
	UnsignedInt m_extendDoneFrame = 0;
	bool m_extendComplete = false;
	bool m_radarActive = false;
};
