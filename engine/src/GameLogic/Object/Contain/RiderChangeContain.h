// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (RiderChangeContain.h).
//
// RiderChangeContain: a vehicle that becomes what its rider makes of it: each of up to eight rider templates gives it a model condition, a weapon set flag,
// an object status, a command set and a locomotor set, and the rider's experience. Without a rider it is scuttled.
//
// TARGET FACTS, read in RotWK 2.01 and BFME2 1.06 (the same instructions in both, addresses aside):
//   * create RW 0x64BA11 / BFME2 0x64BD28, createData RW 0x64BA4C / BFME2 0x64BD63, type MODULETYPE_BEHAVIOR, interface mask 95; constructor RW 0x881501 /
//     BFME2 0x87E268 after SiegeEngineContain's: + 0x138, + 0x13C, + 0x140 (the scuttle frame) and + 0x144 ("containing") 0;
//   * buildFieldParse RW 0x881717 / BFME2 0x87E477: SiegeEngineContain's four tables, then RW 0xDAEE78 / BFME2 0xDC9CA0: Rider1 .. Rider8 (parseRiderInfo
//     RW 0x881681 / BFME2 0x87E3E1, + 0x1B8 and every 0x18 bytes), ScuttleDelay + 0x278 (parseDurationUnsignedInt RW 0x73A429, frames, 0), ScuttleStatus
//     + 0x27C (parseIndexList RW 0x42E956 over the model condition names RW 0xD9FAD8, default 0 = TOPPLED), KillRiderWhenVehicleDies + 0x280 (parseBool
//     RW 0x42E558, no); data constructor RW 0x881D4B / BFME2 0x87EABC;
//   * a RiderN line: template name, model condition, weapon set flag (RW 0xDA1328), object status (RW 0xD8AFF0), command set name, locomotor set (RW 0xDA0530);
//   * isValidContainerFor RW 0x8817AF / BFME2 0x87E520: SiegeEngineContain's without the capacity test; for an ALLIES object also: not scuttled and one of the
//     rider templates (Thing equivalence RW 0x73D5C2);
//   * onContaining RW 0x881863 / BFME2 0x87E5D4 (the rider is not ALLIES: SiegeEngineContain's only): the matching rider row's model condition, weapon set flag,
//     status, command set override and locomotor set go to the vehicle, RIDER_IS_PILOT (40) to the rider; a stealthed vehicle is revealed (StealthUpdate RW
//     0x7767A9, then the InvisibilityManager RW 0x81C32C); the rider's experience is copied to the vehicle and the rider's set to 0; then SiegeEngineContain's;
//   * onRemoving RW 0x881A5E / BFME2 0x87E7CF (not ALLIES: SiegeEngineContain's only): KillRiderWhenVehicleDies and a dead vehicle: the rider is destroyed,
//     nothing else; else SiegeEngineContain's; the row's model condition and DOOR_1_CLOSING (22), weapon set flag and status leave the vehicle; the vehicle's
//     experience is set to 0. The rider "takes back" its experience from itself (RW 0x881B55 hands the rider, not the vehicle, to RW 0x79D1C2), so what the
//     vehicle earned is lost: kept as it is. Then, unless another rider is coming in: the vehicle is scuttled (the frame, UNSELECTABLE, the ScuttleStatus model
//     condition, IMMOBILE when it does not move);
//   * update RW 0x88182D / BFME2 0x87E59E: ScuttleDelay frames after the scuttle the vehicle is killed (UNRESISTABLE, death type 6), then TransportContain's update;
//   * friend_getRider RW 0x881CB5 / BFME2 0x87EA26 (contain slot 0x120): the first rider, disabled and enabled with the vehicle; removeFirstCrewMember
//     RW 0x881CE7 / BFME2 0x87EA58 (slot 0x28); the exit interface never answers busy (RW 0xC5DF70 slot 0) and exits through SiegeEngineContain's RW 0x87F7B4;
//   * xfer RW 0x8815F7 / BFME2 0x87E357: version, SiegeEngineContain's, + 0x138, + 0x13C. The scuttle frame is not in retail's snapshot: a loaded retail
//     game never blows up a vehicle scuttled before the save. The port's own snapshot keeps it.
// NOT PORTED, all client: the selection's move from the rider to the vehicle and back, the control bar's refresh.

#pragma once

#include "GameLogic/Module/TransportContainBehavior.h"
#include "GameLogic/Object/Contain/SiegeEngineContainRuntime.h"

#include <array>
#include <string>

class ModuleFactory;

struct RiderInfo
{
	std::string m_templateName;  // + 0x00
	int m_weaponSetFlag = 0;     // + 0x04
	int m_modelCondition = 0;    // + 0x08
	int m_objectStatus = 0;      // + 0x0C
	std::string m_commandSet;    // + 0x10
	int m_locomotorSet = 0;      // + 0x14
};

class RiderChangeContainModuleData : public SiegeEngineContainBehaviorData
{
public:
	static constexpr size_t kMaxRiders = 8;
	std::array<RiderInfo, kMaxRiders> m_riders;  ///< + 0x1B8 Rider1 .. Rider8
	unsigned m_scuttleFrames = 0;                ///< + 0x278 ScuttleDelay
	int m_scuttleState = 0;                      ///< + 0x27C ScuttleStatus (a model condition)
	bool m_killRiderWhenVehicleDies = false;     ///< + 0x280 KillRiderWhenVehicleDies
	static void buildFieldParse(MultiIniFieldParse &p);
	static void parseRiderInfo(INI *ini, void *instance, void *store, const void *userData);
};

class RiderChangeContain : public SiegeEngineContain
{
public:
	OBFME_MODULE_XFER(RiderChangeContain)
	RiderChangeContain(Thing *thing, const RiderChangeContainModuleData *data);

	void crc(StateHasher &hasher) const override;
	UpdateSleepTime update() override;
	bool isValidContainerFor(const Object &obj, bool checkCapacity, bool checkPath) const override;
	bool isExitBusy() const override { return false; }
	Object *friend_getRider() const override;
	Object *removeFirstCrewMember();

	UnsignedInt scuttledOnFrame() const { return m_scuttledOnFrame; }

	static void registerClass(ModuleFactory &factory);

protected:
	void onContaining(Object *obj, bool wasSelected) override;
	void onRemoving(Object *obj) override;

private:
	const RiderInfo *rowOf(const Object &rider) const; // the first RiderN whose template is the rider's (RW 0x73D5C2), null for none

	const RiderChangeContainModuleData *m_data;
	UnsignedInt m_scuttledOnFrame = 0; // + 0x140
	bool m_containing = false;         // + 0x144
};
