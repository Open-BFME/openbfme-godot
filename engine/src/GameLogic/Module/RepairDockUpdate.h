// OpenBFME. GPL-3.0.
// Repair dock fields: RW 0xC87674 / 0xC68608; BFME2 0xC702CC / 0xBEEAF8.

#pragma once

#include "GameLogic/Module/DockUpdate.h"

class ModuleFactory;

class RepairDockUpdateModuleData : public DockUpdateModuleData
{
public:
	float m_framesForFullHeal = 1.0f;
	static void buildFieldParse(MultiIniFieldParse &p);
};

class RepairDockUpdate : public DockUpdate
{
public:
	OBFME_MODULE_XFER(RepairDockUpdate)
	RepairDockUpdate(Thing *thing, const RepairDockUpdateModuleData *data);

	static void registerClass(ModuleFactory &modules);
	bool action(Object &docker, Object *drone) override;
	void crc(StateHasher &hasher) const override;

	ObjectID lastRepair() const { return m_lastRepair; }
	float healthToAddPerFrame() const { return m_healthToAddPerFrame; }

private:
	const RepairDockUpdateModuleData *m_data;
	ObjectID m_lastRepair = INVALID_ID;
	float m_healthToAddPerFrame = 0.0f;
};
