// OpenBFME. GPL-3.0.
// HeightDieUpdate tracks height and falling state and kills below its configured terrain-relative threshold.
#pragma once

#include "Common/INI.h"
#include "GameLogic/Module/UpdateModule.h"

class ModuleFactory;

class HeightDieUpdateModuleData : public ModuleData
{
public:
	float m_targetHeight = 0.0f;
	bool m_targetHeightIncludesStructures = false;
	bool m_onlyWhenMovingDown = false;
	float m_destroyAttachedParticlesAtHeight = -1.0f;
	bool m_snapToGroundOnDeath = false;
	UnsignedInt m_initialDelay = 0;
	static void buildFieldParse(MultiIniFieldParse &parse);
};

class HeightDieUpdate : public UpdateModule
{
public:
	OBFME_MODULE_XFER(HeightDieUpdate)
	HeightDieUpdate(Thing *thing, const HeightDieUpdateModuleData *data);
	UpdateSleepTime update() override;
	void crc(StateHasher &hasher) const override;
	static void registerClass(ModuleFactory &factory);

private:
	const HeightDieUpdateModuleData *m_data;
	bool m_hasDied = false;
	bool m_particlesDestroyed = false;
	Coord3D m_lastPosition{ -1.0f, -1.0f, -1.0f };
	UnsignedInt m_earliestDeathFrame = 0xFFFFFFFFu;
};
