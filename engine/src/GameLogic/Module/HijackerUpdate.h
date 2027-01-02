// OpenBFME. GPL-3.0.
// Field tables: RW 0xC08628 / BFME2 0xBF2318.

#pragma once

#include "GameLogic/Module/UpdateModule.h"

#include <string>

class ModuleFactory;
class Object;

class HijackerUpdateModuleData : public ModuleData
{
public:
	std::string m_attachToBone;
	std::string m_parachuteName;
	static void buildFieldParse(MultiIniFieldParse &p);
};

class HijackerUpdate : public UpdateModule
{
public:
	OBFME_MODULE_XFER(HijackerUpdate)
	HijackerUpdate(Thing *thing, const HijackerUpdateModuleData *data);
	static void registerClass(ModuleFactory &modules);
	UpdateSleepTime update() override;
	void crc(StateHasher &hasher) const override;

	void setTargetObject(const Object *object);
	void setUpdate(bool update) { m_update = update; }
	void setIsInVehicle(bool inVehicle) { m_isInVehicle = inVehicle; }
	ObjectID targetID() const { return m_targetID; }
	bool isInVehicle() const { return m_isInVehicle; }
	bool wasTargetAirborne() const { return m_wasTargetAirborne; }
	static std::string stopLine();

private:
	const HijackerUpdateModuleData *m_data;
	ObjectID m_targetID = INVALID_ID;
	Coord3D m_ejectPosition{ 0.0f, 0.0f, 0.0f };
	bool m_update = false;
	bool m_isInVehicle = false;
	bool m_wasTargetAirborne = false;
};
