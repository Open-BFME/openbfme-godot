// OpenBFME. GPL-3.0.
// BoneFXUpdate retains the four damage-state FX/OCL/particle schedules and their attached-system state.
#pragma once

#include "Common/INI.h"
#include "GameLogic/Module/UpdateModule.h"

#include <array>
#include <cstdint>
#include <string>

class ModuleFactory;

struct BoneFXEntry
{
	std::string name;
	std::string bone;
	float minDelayFrames = 0.0f;
	float maxDelayFrames = 0.0f;
	bool onlyOnce = true;
};

class BoneFXUpdateModuleData : public ModuleData
{
public:
	std::array<std::array<BoneFXEntry, 8>, BODYDAMAGETYPE_COUNT> fx{};
	std::array<std::array<BoneFXEntry, 8>, BODYDAMAGETYPE_COUNT> ocl{};
	std::array<std::array<BoneFXEntry, 8>, BODYDAMAGETYPE_COUNT> particles{};
	std::uint32_t damageFXTypes = 0xFFFFFFFFu;
	std::uint32_t damageOCLTypes = 0xFFFFFFFFu;
	std::uint32_t damageParticleTypes = 0xFFFFFFFFu;
	static void parseEntry(INI *ini, void *instance, void *store, const void *userData);
	static void buildFieldParse(MultiIniFieldParse &parse);
};

class BoneFXUpdate : public UpdateModule
{
public:
	OBFME_MODULE_XFER(BoneFXUpdate)
	BoneFXUpdate(Thing *thing, const BoneFXUpdateModuleData *data);
	UpdateSleepTime update() override;
	void onObjectCreated() override;
	void changeBodyDamageState(BodyDamageType oldState, BodyDamageType newState);
	void crc(StateHasher &hasher) const override;
	static void registerClass(ModuleFactory &factory);

private:
	const BoneFXUpdateModuleData *m_data;
	BodyDamageType m_state = BODY_PRISTINE;
	std::array<std::array<std::int32_t, 8>, BODYDAMAGETYPE_COUNT> m_nextFXFrames{};
	std::array<std::array<std::int32_t, 8>, BODYDAMAGETYPE_COUNT> m_nextOCLFrames{};
	std::array<std::array<std::int32_t, 8>, BODYDAMAGETYPE_COUNT> m_nextParticleFrames{};
	bool m_active = false;
	std::uint32_t particleSlot(int state, int index) const;
	void initTimes();
	void stopStateParticles(int state);
};
