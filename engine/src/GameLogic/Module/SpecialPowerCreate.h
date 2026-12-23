// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (SpecialPowerCreate.h).
//
// SpecialPowerCreate: on build completion, calls onSpecialPowerCreation (SpecialPowerModuleInterface slot 0x1C,
// named onScienceAcquired in OpenBFME) on every SpecialPowerModuleInterface attached to the object.
//
// Target facts (RotWK 2.01, engine/data/rotwk-201/module-registry.json):
//   * Module registration: site RW 0x65AC92, create RW 0x6509ED, createData RW 0x708243, vtable RW 0xC07A30,
//     type MODULETYPE_BEHAVIOR (0), mask 0x08 (CREATE).
//   * Field tables: none (table 0x0).
//
// Donor facts (BFME2 1.06, Open-BFME/BFME2-Rebuild SpecialPowerCreate.cpp):
//   * onBuildComplete (BFME2 0x004B93EF): if (!shouldDoOnBuildComplete()) return; clears m_needToRunOnBuildComplete;
//     for each BehaviorModule on getObject(), if getSpecialPower() != nullptr, calls onSpecialPowerCreation()
//     (BFME2 0x004933C2 / RW 0x896B56).
#pragma once

#include "Common/INI.h"
#include "GameLogic/Module/BehaviorModule.h"

class ModuleFactory;

class SpecialPowerCreateModuleData : public ModuleData
{
public:
	static void buildFieldParse(MultiIniFieldParse &p);
};

class SpecialPowerCreate : public BehaviorModule, public CreateModuleInterface
{
public:
	OBFME_MODULE_XFER(SpecialPowerCreate)
	SpecialPowerCreate(Thing *thing, const SpecialPowerCreateModuleData *data)
		: BehaviorModule(thing, data) {}

	CreateModuleInterface *getCreate() override { return this; }
	void onCreate() override {}
	void onBuildComplete() override; // BFME2 0x004B93EF
	void crc(StateHasher &hasher) const override;

	bool needToRunOnBuildComplete() const { return m_needToRunOnBuildComplete; }

	static void registerClass(ModuleFactory &factory);

private:
	bool m_needToRunOnBuildComplete = true; // CreateModule +0x14
};
