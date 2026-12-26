// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (CrushDie.h).
//
// CrushDie: on DAMAGE_CRUSH death, determines whether the crusher hit the front, back, or center of the victim,
// plays the corresponding crush sound (gated by percent), and sets FRONTCRUSHED / BACKCRUSHED model condition bits.
//
// Target facts (RotWK 2.01, engine/data/rotwk-201/module-registry.json & field-tables.json):
//   * Module registration: site RW 0x65888F, create RW 0x64C711, createData RW 0x65378A, vtable RW 0xC069F8,
//     type MODULETYPE_BEHAVIOR (0), mask 0x02 (DIE).
//   * Field tables: DieModuleData / DieMux (RW 0xC76BD8, extra 8) + own table RW 0xC06B00:
//       - TotalCrushSound          (offset 56, RW 0x73B217: "NoSound" clears, an unknown event is INIException 3 "Invalid Sound '%s'")
//       - BackEndCrushSound        (offset 60, RW 0x73B217)
//       - FrontEndCrushSound       (offset 64, RW 0x73B217)
//       - TotalCrushSoundPercent   (offset 72, RW 0x42EC5E parseInt, default 100)
//       - BackEndCrushSoundPercent (offset 76, RW 0x42EC5E parseInt, default 100)
//       - FrontEndCrushSoundPercent(offset 80, RW 0x42EC5E parseInt, default 100)
//
//   * Die interface table RW 0xC61428: onDie RW 0x8895D8, which calls the location check RW 0x88944B. Both were read in RotWK's own code and
//     do what the donor's do, as follows.
//
// Donor facts (BFME2 1.06, Open-BFME/BFME2-Rebuild CrushDie.cpp, Tier A):
//   * crushLocationCheck (BFME2 0x88619A): compares squared 2D distance from crusher to victim's center,
//     front (+dir * majorRadius * 0.5), and back (-dir * majorRadius * 0.5), skipping already-crushed halves.
//   * onDie (BFME2 0x886327): checks DieMux and DAMAGE_CRUSH; computes CrushEnum (TOTAL_CRUSH if no crusher);
//     rolls GameLogicRandomValue(0, 99, ..., 167) < percent to play sound; sets FRONTCRUSHED (1) and BACKCRUSHED (2).
//
// Inference:
//   * BodyModuleInterface::getFrontCrushed / getBackCrushed are mirrored via Object's FRONTCRUSHED / BACKCRUSHED
//     model condition flags, which CrushDie sets in lockstep.
#pragma once

#include "Common/INI.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Module/DieModule.h"
#include "GameLogic/Module/MoneyEventModules.h"

#include <array>
#include <string>

class ModuleFactory;

enum CrushType
{
	CRUSH_TOTAL = 0,
	CRUSH_BACK_END = 1,
	CRUSH_FRONT_END = 2,
	CRUSH_NONE = 3
};

class CrushDieModuleData : public ModuleData
{
public:
	DieMuxData m_dieMux;
	std::string m_crushSounds[3];
	int m_crushSoundPercent[3] = { 100, 100, 100 };
	static void buildFieldParse(MultiIniFieldParse &p);
};

class CrushDie : public BehaviorModule, public DieModuleInterface
{
public:
	OBFME_MODULE_XFER(CrushDie)
	CrushDie(Thing *thing, const CrushDieModuleData *data)
		: BehaviorModule(thing, data), m_data(data) {}

	DieModuleInterface *getDie() override { return this; }
	void onDie(const DieModuleInterface::Event &event) override; // RW 0x8895D8 (BFME2 0x886327)

	static void registerClass(ModuleFactory &factory);

private:
	const CrushDieModuleData *m_data;
};
