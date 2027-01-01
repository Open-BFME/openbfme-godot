// OpenBFME. GPL-3.0.
// AssistedTargetingUpdate receives weapon assistance dispatch and issues the bounded attack order.
#pragma once

#include "Common/INI.h"
#include "GameLogic/Module/UpdateModule.h"

#include <string>

class ModuleFactory;
class Object;

class AssistedTargetingUpdateModuleData : public ModuleData
{
public:
	int m_clipSize = 1;
	int m_weaponSlot = 0;
	std::string m_laserFromAssisted;
	std::string m_laserToTarget;
	static void buildFieldParse(MultiIniFieldParse &parse);
};

class AssistedTargetingUpdate : public UpdateModule
{
public:
	OBFME_MODULE_XFER(AssistedTargetingUpdate)
	AssistedTargetingUpdate(Thing *thing, const AssistedTargetingUpdateModuleData *data);
	UpdateSleepTime update() override { return UPDATE_SLEEP_FOREVER; }
	bool isFreeToAssist() const;
	void assistAttack(Object *requester, Object *victim);
	void crc(StateHasher &hasher) const override;
	static void registerClass(ModuleFactory &factory);

private:
	const AssistedTargetingUpdateModuleData *m_data;
};
