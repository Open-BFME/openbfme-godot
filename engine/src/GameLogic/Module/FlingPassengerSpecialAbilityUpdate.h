// OpenBFME. GPL-3.0.
//
// FlingPassengerSpecialAbilityUpdate: flings/slams a grabbed passenger, firing an optional landing warhead
// and applying DYING + SPLATTED if killed or PhysicsBehavior::standUp() if surviving.
//
// TARGET FACTS (RotWK 2.01 game.dat; engine/data/rotwk-201/module-registry.json & field-tables.json):
//   * Registered as Behavior module "FlingPassengerSpecialAbilityUpdate" (type 0, interface mask 1 =
//     MODULEINTERFACE_UPDATE, create RW 0x64db10, createData RW 0x64db4b, vtable RW 0xc763a8,
//     registration site RW 0x659843).
//   * Field table chain: 0xc55f40 (SpecialAbilityUpdate) -> 0xc0556c (FlingPassengerSpecialAbilityUpdate):
//     - FlingPassengerVelocity (fn RW 0x42f247 = INI::parseCoord3D, offset 208)
//     - FlingPassengerLandingWarhead (fn RW 0x73ae79 = WeaponTemplate name, "None" stores none, offset 220)
//   * triggerAbilityEffect RW 0x89875A (slot 0x44 of the table RW 0xC652D8), read in the RotWK binary: the base's (RW 0x853EDF); contain slot 0x114(0)
//     (the count) above 0; contain slot 0x13C(0) (TransportContain's RW 0x866367) takes the first passenger out of the contain and answers it; the
//     warhead (data + 0xDC), when set, is fired at it at once (RW 0x6CF590); then an effectively dead passenger (+ 0x458 bit 0) gets DYING and
//     SPLATTED, any other with a PhysicsBehavior (+ 0x264) stands up (RW 0x792AFF). There is no fling and nothing waits for a landing: the velocity
//     (data + 0xD0) is not read here, and the 2.01 data that sets it (Sharku, the Shade) sets 0 0 0.
//   * Model conditions: 62 (1*32 + 30) = DYING, 122 (3*32 + 26) = SPLATTED.
//
// DONOR FACTS (Open-BFME/BFME2-Rebuild: include/GameLogic/Module/FlingPassengerSpecialAbilityUpdate{,ModuleData}.h,
//   src/unk/O0024DE1C.cpp, src/unk/O00494F15.cpp, src/unk/O004CE037.cpp):
//   * Inherits SpecialAbilityUpdate with no extra runtime fields (sizeof == sizeof(SpecialAbilityUpdate) == 0x88).
//   * triggerAbilityEffect (BFME2 0x894FCC): calls SpecialAbilityUpdate::triggerAbilityEffect(); checks
//     contain->getCount(false) > 0; fetches passenger via containSlot79(0); if FlingPassengerLandingWarhead
//     is set, fires it via WeaponStore::createAndFireTempWeaponAt (BFME2 0x002CE964 / RW 0x6CF590) from
//     object onto passenger; if passenger->isEffectivelyDead(), sets model conditions DYING (62) and
//     SPLATTED (122); else if passenger has PhysicsBehavior, calls standUp() (BFME2 0x003906BF / RW 0x792AFF).
//   * xfer (BFME2 0x004CE0BE): delegates directly to SpecialAbilityUpdate::xfer.
//
// INFERENCE:
//   * Guard against null contain or empty contained items list before accessing passenger.
//   * A FlingPassengerLandingWarhead that is not a weapon is reported (RW 0x73AE79 stores NULL for it, silently).
//   * Native save version 2 delegates to SpecialAbilityUpdate::xfer; version 1 loads pre-port saves that
//     stored an UnportedUpdateModule shell (xferUpdateModule + legacy uint32 call count) and resets
//     SpecialAbilityUpdate base fields to defaults.

#pragma once

#include "Common/INIDataTypes.h"
#include "GameLogic/Module/SpecialAbilityModules.h"

#include <string>

class ModuleFactory;

class FlingPassengerSpecialAbilityUpdateModuleData : public SpecialAbilityUpdateModuleData
{
public:
	Coord3D m_flingPassengerVelocity{ 0.0f, 0.0f, 0.0f }; ///< RW 0xc0556c +0xD0 (BFME2 +0xC8)
	std::string m_flingPassengerLandingWarhead;           ///< RW 0xc0556c +0xDC (BFME2 +0xD4)

	static void buildFieldParse(MultiIniFieldParse &p);
};

class FlingPassengerSpecialAbilityUpdate : public SpecialAbilityUpdate
{
public:
	OBFME_MODULE_XFER(FlingPassengerSpecialAbilityUpdate)
	FlingPassengerSpecialAbilityUpdate(Thing *thing, const FlingPassengerSpecialAbilityUpdateModuleData *data);
	~FlingPassengerSpecialAbilityUpdate() override = default;

	static void registerClass(ModuleFactory &modules);

	const FlingPassengerSpecialAbilityUpdateModuleData *flingData() const { return m_flingData; }

	// Exposed for unit tests to exercise triggerAbilityEffect() directly.
	void triggerForTest() { triggerAbilityEffect(); }

protected:
	void triggerAbilityEffect() override;

private:
	const FlingPassengerSpecialAbilityUpdateModuleData *m_flingData = nullptr;
};
