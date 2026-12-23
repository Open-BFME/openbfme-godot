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
//   * Model conditions: 62 (1*32 + 30) = DYING, 122 (3*32 + 26) = SPLATTED.
//
// DONOR FACTS (Open-BFME/BFME2-Rebuild: include/GameLogic/Module/FlingPassengerSpecialAbilityUpdate{,ModuleData}.h,
//   src/unk/O0024DE1C.cpp, src/unk/O00494F15.cpp, src/unk/O004CE037.cpp):
//   * Inherits SpecialAbilityUpdate with no extra runtime fields (sizeof == sizeof(SpecialAbilityUpdate) == 0x88).
//   * triggerAbilityEffect (BFME2 0x00494FCC): calls SpecialAbilityUpdate::triggerAbilityEffect(); checks
//     contain->getCount(false) > 0; fetches passenger via containSlot79(0); if FlingPassengerLandingWarhead
//     is set, fires it via WeaponStore::createAndFireTempWeaponAt (BFME2 0x002CE964 / RW 0x6CF590) from
//     object onto passenger; if passenger->isEffectivelyDead(), sets model conditions DYING (62) and
//     SPLATTED (122); else if passenger has PhysicsBehavior, calls standUp() (BFME2 0x003906BF / RW 0x792AFF).
//   * xfer (BFME2 0x004CE0BE): delegates directly to SpecialAbilityUpdate::xfer.
//
// INFERENCE:
//   * Guard against null contain or empty contained items list before accessing passenger.
//   * containSlot79(0) is modeled by taking the first contained passenger and removing it via
//     ContainModuleInterface::removeFromContain(passenger) so the flung passenger leaves the container.
//   * FlingPassengerVelocity is parsed and stored per table 0xc0556c; BFME2 0x00494FCC does not read it
//     directly (it triggers the landing warhead and standUp/splat), so no extra fling impulse is invented.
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
