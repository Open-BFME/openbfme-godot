// OpenBFME. GPL-3.0.
// Ported from the RotWK 2.01 binary (caveat S-001). ZH has no such class.
//
// ReplenishUnitsBehavior: an update module with an upgrade mux that, every ReplenishDelay, picks the closest object of its own player that has the
// ReplenishStatii, plays ReplenishFXList on it and, when the statii name RIDERLESS, gives it its rider back (DetachableRiderUpdate). With
// NoReplenishIfEnemyWithinRadius it does nothing while a visible enemy is that near; with ReplenishHordeMembersOnly the object must be a horde and only its
// own members count. RotWK 2.01's data has no template with it (Edain 4.8.5.4: 3); BFME2 1.06's code is the same.
//
// TARGET FACTS (RotWK game.dat, caveat S-001; registry golden engine/data/rotwk-201/module-registry.json: registration site RW 0x658777, tables RW 0xC60940
// and RW 0xC76AD8 (extra 8)):
//   * data: createData RW 0x64C2BA (0x15C bytes), constructor RW 0x887458 (vtable RW 0xC07A30; the upgrade data RW 0x653173 at +8, the status mask at
//     +0x144 cleared by RW 0x9C177A), buildFieldParse RW 0x887824: table RW 0xC60940 (offset 0) then the upgrade table RW 0xC76AD8 (RW 0x8D26E0, offset 8).
//     RW 0xC60940: StartsActive (+0x158, parseBool RW 0x42E558, false), ReplenishDelay (+0x154, parseDurationUnsignedInt RW 0x73A429, default
//     LOGICFRAMES_PER_SECOND [RW 0xD9F608] = 5 frames), ReplenishRadius (+0x138, parseReal RW 0x42ED00, 100.0 RW 0xBD88D8), NoReplenishIfEnemyWithinRadius
//     (+0x13C, parseReal, 0.0), ReplenishFXList (+0x140, RW 0x73A302, none), ReplenishStatii (+0x144, the object status names RW 0x7B1E5C, empty),
//     ReplenishHordeMembersOnly (+0x159, parseBool, false).
//   * module: create RW 0x64C282 (0x28 bytes), constructor RW 0x8874B3 (UpdateModule RW 0x653114; vtables RW 0xC6081C / 0xC67838 / 0xC60810; the mux at
//     + 0x20, RW 0x8D26E6, vtable RW 0xC5FE20). StartsActive: the module gives itself its upgrade (RW 0x855388) and the first update comes after
//     GameLogicRandomValue(1, ReplenishDelay) frames (RW 0x6D328E, ReplenishUnitsBehavior.cpp line 0x74); else it sleeps forever (0x3FFFFFFF).
//   * mux (vtable RW 0xC5FE20, FireWeaponWhenDamagedBehavior's): slot 7 isPermanent RW 0x9188EB false, slot 8 the removal RW 0x8B88A8 (slot 9
//     setUpgradeExecuted(false)), slot 10 the implementation RW 0x8554D6: the update wakes next frame (RW 0x850C32(obj, 1)).
//   * update RW 0x887616 (update vtable RW 0xC60810 slot 0; slot 1 RW 0x855830: it also runs while DISABLED_HELD): the mux not executed (slot 0) or the
//     object effectively dead (+ 0x458 bit 0): asleep for good. With ReplenishHordeMembersOnly the object's contain (+ 0x258) must have the horde
//     interface (contain slot 0x7C), else asleep for good. Then, unless NoReplenishIfEnemyWithinRadius == 0.0 (ucomiss: a NaN radius searches), the
//     closest object (RW 0xA39090, distance type 0, the object's position) within that radius that the filters RW 0xC11DC0(object, 1, 0) (an ENEMY of the
//     object, RW 0x660B85 / 0x68D7AB), RW 0xC10E20 (not effectively dead), RW 0xC0F374 (the same Object + 0x458 bit 3) and RW 0x660D2C(object, 0) (allow
//     RW 0x660D71: visible, or the object's player is a computer and the candidate is firing, RW 0x68C89B) allow; with one there is no replenish. Else the
//     closest object (RW 0xA39090, distance type 0) within ReplenishRadius that the filters RW 0xC10E14 (the object's controlling player, RW 0x68B678 /
//     0x660AFE), RW 0x76A28D (allow RW 0x66146A -> RW 0x661317: every bit of ReplenishStatii set, status 0x32 FLEE_OFF_MAP (RW 0x6267C7(0, 0x32)) not set),
//     RW 0xC10E20, RW 0xC0F374 and RW 0xC60804 (allow RW 0x660C4B: no horde interface, or the horde's slot 0x18 RW 0x86EE1B: a member or on its way into a
//     garrison) allow is replenished (RW 0x887569). It returns ReplenishDelay (an enemy near or no target included).
//   * replenish RW 0x887569: ReplenishFXList on the target (RW 0x4B1B5A(fx, target, 0)); when ReplenishStatii has bit 39 (RIDERLESS: data + 0x148 bit 7)
//     and the target has a DetachableRiderUpdate (RW 0x68BDA5 by its name key), its restoreRider (RW 0x8B29B8).
//   * xfer RW 0x8875F1: version (1, 1) (RW 0x404F15), UpdateModule (RW 0x850C60), the mux (RW 0x8D27E8).
//   * BFME2 1.06: the same code (update 0x88438A, replenish 0x8842DD, constructor 0x884227, data constructor 0x8841CC: instruction for instruction, only the
//     Object offsets (+ 0x438 / + 0x250), the data's (0x20 lower), the vtables and the callees' addresses differ; 100.0 and 5 the same constants).
// WHAT IS INFERENCE (OpenBFME): the visibility test of the enemy search (RW 0x660D71's RW 0x694CCC) is EmotionModules::visibleToScans, S-1022's reading of it;
// the Object + 0x458 bit 3 filter RW 0xC0F374 is left out (the bit is never set in the port, as S-856). The snapshot is OpenBFME native (S-4190): version
// 2 adds the replenish count; version 1, the unported shell's block, still loads.
// STOP S-7640: the two inferences of the enemy search above; noted when it runs.

#pragma once

#include "Common/INI.h"
#include "GameLogic/BitFlags.h"
#include "GameLogic/Module/UpdateModule.h"
#include "GameLogic/Module/UpgradeModule.h"

#include <string>

class ModuleFactory;
class StateHasher;

class ReplenishUnitsBehaviorModuleData : public UpgradeModuleData
{
public:
	float m_replenishRadius = 100.0f;       ///< +0x138 (RW 0xBD88D8)
	float m_enemyCheckRadius = 0.0f;        ///< +0x13C NoReplenishIfEnemyWithinRadius
	std::string m_replenishFX;              ///< +0x140 (empty: none)
	ObjectStatusMaskType m_replenishStatii{}; ///< +0x144
	unsigned m_replenishDelay = 5;          ///< +0x154 (frames: LOGICFRAMES_PER_SECOND, RW 0xD9F608)
	bool m_startsActive = false;            ///< +0x158
	bool m_hordeMembersOnly = false;        ///< +0x159 ReplenishHordeMembersOnly
	static void buildFieldParse(MultiIniFieldParse &p);
};

class ReplenishUnitsBehavior : public UpdateModule, public UpgradeMux
{
public:
	OBFME_MODULE_XFER(ReplenishUnitsBehavior)
	ReplenishUnitsBehavior(Thing *thing, const ReplenishUnitsBehaviorModuleData *data); ///< RW 0x8874B3
	UpgradeMux *getUpgrade() override { return this; }
	UpdateSleepTime update() override;                                                 ///< RW 0x887616
	DisabledMaskType getDisabledTypesToProcess() const override { return (DisabledMaskType)(1u << 3); } ///< RW 0x855830: DISABLED_HELD
	bool isPermanent() const override { return false; }                               ///< mux slot 7: RW 0x9188EB
	void crc(StateHasher &hasher) const override;

	const ReplenishUnitsBehaviorModuleData *data() const { return m_data; }
	/// targets replenished (OpenBFME counter: tests and the hash)
	unsigned long long replenished() const { return m_replenished; }

	static void registerModule(ModuleFactory &modules);

protected:
	void upgradeImplementation() override;                               // mux slot 10: RW 0x8554D6
	void processUpgradeRemoval() override { setUpgradeExecuted(false); } // mux slot 8: RW 0x8B88A8 (slot 9 with false)

private:
	void replenish(Object &target); ///< RW 0x887569
	const ReplenishUnitsBehaviorModuleData *m_data;
	unsigned long long m_replenished = 0;
};
