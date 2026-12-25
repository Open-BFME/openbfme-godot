// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (ProneUpdate.h).
//
// ProneUpdate: places an object prone (MODELCONDITION_PRONE + OBJECT_STATUS_NO_ATTACK) for a duration proportional
// to damage taken (DamageToFramesRatio) when goProne() is invoked, then clears both effects when the timer expires.
//
// Target facts (RotWK 2.01, engine/data/rotwk-201/module-registry.json & field-tables.json):
//   * Module registration: site RW 0x659D0C, create RW 0x64E5C8, createData RW 0x64E600, vtable RW 0xC07A30,
//     type MODULETYPE_BEHAVIOR (0), mask 0x01 (UPDATE).
//   * Field tables: own table RW 0xC6829C:
//       - DamageToFramesRatio (offset 8, RW 0x42ED00 parseReal, default 1.0f)
//
// Donor facts (BFME2 1.06, Open-BFME/BFME2-Rebuild ProneUpdate.cpp & AIUpdate.cpp):
//   * startProneEffects (BFME2 0x0049FF50): sets MODELCONDITION_PRONE and OBJECT_STATUS_NO_ATTACK.
//   * stopProneEffects (BFME2 0x0049FF78): clears MODELCONDITION_PRONE and OBJECT_STATUS_NO_ATTACK.
//   * update (BFME2 0x0049FFA0): if m_proneFrames > 0, decrements it; if it reaches 0, calls stopProneEffects(); returns UPDATE_SLEEP_NONE.
//   * goProne (BFME2 0x0049FFB9): adds (int)damageInfo.m_actualDamageDealt * m_damageToFramesRatio to m_proneFrames;
//     if !wasProne && m_proneFrames > 0, calls startProneEffects().
//   * AIUpdateInterface::privateGoProne (BFME2 0x00262F5E, called from SlavedUpdate::onSlaverDamage RW 0x8A52FB):
//     finds ProneUpdate on the object and calls goProne(damageInfo).
#pragma once

#include "Common/INI.h"
#include "GameLogic/Module/UpdateModule.h"

class ModuleFactory;
struct DamageInfo;

class ProneUpdateModuleData : public ModuleData
{
public:
	float m_damageToFramesRatio = 1.0f; ///< DamageToFramesRatio (RW 0xC6829C offset 8; BFME2 0x0049FEDF default 1.0f)
	static void buildFieldParse(MultiIniFieldParse &p);
};

class ProneUpdate : public UpdateModule
{
public:
	OBFME_MODULE_XFER(ProneUpdate)
	ProneUpdate(Thing *thing, const ProneUpdateModuleData *data)
		: UpdateModule(thing, data), m_data(data) {}

	UpdateSleepTime update() override; // BFME2 0x0049FFA0
	void crc(StateHasher &hasher) const override;

	void goProne(const DamageInfo &damageInfo); // BFME2 0x0049FFB9
	int proneFrames() const { return m_proneFrames; }

	static void registerClass(ModuleFactory &factory);

private:
	void startProneEffects(); // BFME2 0x0049FF50
	void stopProneEffects();  // BFME2 0x0049FF78

	const ProneUpdateModuleData *m_data;
	int m_proneFrames = 0;
};
