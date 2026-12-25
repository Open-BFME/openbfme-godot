// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (InstantDeathBehavior.h).
//
// InstantDeathBehavior: when an object dies with matching DieMux criteria and its AI is not already marked dead,
// marks AI dead, randomly selects and executes one entry each from FX, OCL, Weapon, and Sound lists, and destroys the object.
//
// Target facts (RotWK 2.01, engine/data/rotwk-201/module-registry.json & field-tables.json):
//   * Module registration: site RW 0x657ED2, create RW 0x64AEC4, createData RW 0x64AEFC, vtable RW 0xC58728,
//     type MODULETYPE_BEHAVIOR (0), mask 0x02 (DIE).
//   * Field tables: DieModuleData / DieMux (RW 0xC76BD8, extra 8) + own table RW 0xC587A8:
//       - FX     (RW 0x73B549)
//       - OCL    (RW 0x8601EB: a name the store does not know is pushed as NULL)
//       - Weapon (RW 0x86022E: the same)
//       - Sound  (RW 0x860324: parseAudioEventRTS RW 0x73AA94, "NoSound" clears, an unknown event is "Invalid Sound '%s'")
//   * Die interface table RW 0xC58644: onDie RW 0x85FFC9, read in RotWK's own code: the donor's steps below, the same draws and lines
//     (0x87, 0x91, 0x9B, 0xA9); a NULL pick is skipped after its draw.
//
// Donor facts (BFME2 1.06, Open-BFME/BFME2-Rebuild InstantDeathBehavior.cpp, Tier A):
//   * onDie (BFME2 0x85CF9B):
//       1. if (!isDieApplicable(damageInfo)) return;
//       2. if (ai) { if (ai->m_isAiDead) return; ai->markAsDead(); }
//       3. if (!m_fx.empty()): pick = GetGameLogicRandomValue(0, n-1, ..., 135); FXList::doFXObj(fx, obj, 0).
//       4. if (!m_ocls.empty()): pick = GetGameLogicRandomValue(0, n-1, ..., 145); ocl->create(obj, 0, 0).
//       5. if (!m_weapons.empty()): pick = GetGameLogicRandomValue(0, n-1, ..., 155); TheWeaponStore->createAndFireTempWeapon(...).
//       6. if (!m_sounds.empty()): pick = GetGameLogicRandomValue(0, n-1, ..., 169); play sound on obj.
//       7. TheGameLogic->destroyObject(getObject()).
#pragma once

#include "Common/INI.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Module/DieModule.h"
#include "GameLogic/Module/MoneyEventModules.h"

#include <string>
#include <vector>

class ModuleFactory;

class InstantDeathBehaviorModuleData : public ModuleData
{
public:
	DieMuxData m_dieMux;
	std::vector<std::string> m_fx;
	std::vector<std::string> m_ocls;
	std::vector<std::string> m_weapons;
	std::vector<std::string> m_sounds;
	static void buildFieldParse(MultiIniFieldParse &p);
};

class InstantDeathBehavior : public BehaviorModule, public DieModuleInterface
{
public:
	OBFME_MODULE_XFER(InstantDeathBehavior)
	InstantDeathBehavior(Thing *thing, const InstantDeathBehaviorModuleData *data)
		: BehaviorModule(thing, data), m_data(data) {}

	DieModuleInterface *getDie() override { return this; }
	void onDie(const DieModuleInterface::Event &event) override; // RW 0x85FFC9 (BFME2 0x85CF9B)

	static void registerClass(ModuleFactory &factory);

private:
	const InstantDeathBehaviorModuleData *m_data;
};
