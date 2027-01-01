// OpenBFME. GPL-3.0.
//
// DestroyEnvironmentUpdate: Gandalf's Part the Heavens (object PartTheHeavens) ends a rain of fire: from StartTime on it takes the rain down over
// DestructionTime, then removes the rain's object.
//
// Target facts (RotWK 2.01; the BFME2 1.06 code is the same, layout from BFME2-Rebuild's DestroyEnvironmentUpdate.h / RainOfFireUpdate.h):
//   * data: field table RW 0xC6B844 / BFME2 0xC54D28: StartTime (+ 0x08), DestructionTime (+ 0x0C), both durations in frames, 0 and 100 by default
//     (RW 0x8AFC7F).
//   * constructor RW 0x8AFCA4 / BFME2 0x8AC63A: the start frame (+ 0x20) is the current one, no rain (+ 0x24).
//   * update RW 0x8AFEB5 / BFME2 0x8AC84B, elapsed = frame - start:
//       - no rain known: RW 0x8AFE33 takes the first ENVIRONMENT object (KindOf 0x65) of the partition manager's list (RW 0xA39420) that has a
//         RainOfFireUpdate (behaviour slot 31, RW 0x8AFC5F); none: sleeps forever;
//       - before StartTime: sleeps the rest;
//       - from StartTime + DestructionTime on: the end below, wakes next frame (and looks for another rain);
//       - else adds -1 / DestructionTime to the rain's scale (interface slot 1), wakes next frame.
//   * the end, RW 0x8AFD8C / BFME2 0x8AC722: the rain's scale set to 0 (interface slot 0), its object destroyed, the id cleared. The destructor
//     (RW 0x8AFDD1) runs it too, so deleting the PartTheHeavens object ends a rain it has found. The port does it in onDelete: in the same frame, but
//     when the object is destroyed, not when the destroy list deletes it, and not at the logic's teardown.
//   * xfer RW 0x8AFD35 / BFME2 0x8AC6CB: UpdateModule's, then (not for a light CRC) version (1, 1), the start frame, the rain's id. The port keeps its
//     own snapshot (S-4190): version 2; version 1, the unported shell's block, still loads.
//
// In the retail data the only object with a RainOfFireUpdate (RainOfFire in system.ini) is commented out, in both editions: the module finds nothing
// and sleeps from its first update. When a mod creates one, RainOfFireUpdateInterface lets this module reduce its deterministic intensity; the
// camera-centered strike placement and weapon impacts remain the explicit stop S-7782. BFME1 has a module of this name with the same two fields; it
// runs this code, its binary was not read.
#pragma once

#include "Common/Module.h"
#include "GameLogic/Module/UpdateModule.h"

#include <cstdint>

class ModuleFactory;
class MultiIniFieldParse;

// the two-slot interface of RainOfFireUpdate that behaviour slot 31 returns (names: BFME2-Rebuild; slot 1 adds to the scale)
class RainOfFireUpdateInterface
{
public:
	virtual ~RainOfFireUpdateInterface() = default;
	virtual void setScale(float scale) = 0;
	virtual void addScale(float delta) = 0;
};

class DestroyEnvironmentUpdateModuleData : public ModuleData
{
public:
	std::uint32_t m_startTime = 0;         ///< + 0x08 StartTime
	std::uint32_t m_destructionTime = 100; ///< + 0x0C DestructionTime
	static void buildFieldParse(MultiIniFieldParse &p);
};

class DestroyEnvironmentUpdate : public UpdateModule
{
public:
	OBFME_MODULE_XFER(DestroyEnvironmentUpdate)
	DestroyEnvironmentUpdate(Thing *thing, const DestroyEnvironmentUpdateModuleData *data);
	UpdateSleepTime update() override;
	void onDelete() override; ///< for the destructor's call, RW 0x8AFDD1
	void crc(StateHasher &hasher) const override;
	ObjectID rain() const { return m_rain; }
	std::uint32_t startFrame() const { return m_startFrame; }
	static void registerClass(ModuleFactory &modules);

private:
	ObjectID findRain() const; ///< RW 0x8AFE33
	void endRain();            ///< RW 0x8AFD8C

	const DestroyEnvironmentUpdateModuleData *m_data;
	std::uint32_t m_startFrame = UPDATE_SLEEP_FOREVER; ///< + 0x20
	ObjectID m_rain = INVALID_ID;                      ///< + 0x24
};
