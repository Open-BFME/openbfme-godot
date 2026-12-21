// OpenBFME. GPL-3.0.
//
// StrafeAreaUpdate (S-931: Dragon Strike): drives a GiantBirdAIUpdate flyer in from the map edge at
// LOCOMOTORSET_SUPERSONIC, slows to LOCOMOTORSET_NORMAL across StrafeAreaRadius while sweeping a
// temporary weapon along a sine wave, then flies to the opposite map edge and fades out.
//
// TARGET FACTS (RotWK 2.01 / BFME2 1.06, identical across both editions):
//   * data (RW 0x007A81E8 ctor, field table RW 0x00C31968 / BFME2 0x00C1B1F8, vtable RW 0x00C319D8 / BFME2 0x00C1B268):
//     WeaponName (+0x8, parseAsciiString), StrafeAreaRadius (+0xC, default 150.0f RW 0x00C041F8),
//     Sweepfrequency (+0x10, default 0.4f RW 0x00BE0DE4), SweepAmplitude (+0x14, default 100.0f RW 0x00BD88D8),
//     Slope (+0x18, default 50.0f RW 0x00BD88C4), InitialSweepPhase (+0x1C, default 0.0f).
//   * module (RW 0x007A80B1 ctor, RW 0x007A814E xfer, RW 0x007A82AF / BFME2 0x007A4F21 startStrafe,
//     RW 0x007A8368..0x007A871B / BFME2 0x007A4FDA update):
//     +0x20 m_targetPos, +0x2C m_startPos, +0x38 m_sweepPhase, +0x3C m_state (0 approach, 1 strafe, 2 exit),
//     +0x40 m_exiting, +0x44 m_fireStartFrame.
//   * factory: RW 0x00659666 / BFME2 0x00659934.

#pragma once

#include "Common/INI.h"
#include "GameLogic/Module/UpdateModule.h"

#include <cstdint>
#include <string>

class ModuleFactory;
class Object;
class StateHasher;

class StrafeAreaUpdateModuleData : public ModuleData
{
public:
	std::string m_weaponName;          ///< +0x8 WeaponName
	float m_strafeAreaRadius = 150.0f; ///< +0xC StrafeAreaRadius (RW 0x00C041F8)
	float m_sweepFrequency = 0.4f;     ///< +0x10 Sweepfrequency (RW 0x00BE0DE4)
	float m_sweepAmplitude = 100.0f;   ///< +0x14 SweepAmplitude (RW 0x00BD88D8)
	float m_slope = 50.0f;             ///< +0x18 Slope (RW 0x00BD88C4)
	float m_initialSweepPhase = 0.0f;  ///< +0x1C InitialSweepPhase
	static void buildFieldParse(MultiIniFieldParse &p);
};

class StrafeAreaUpdate : public UpdateModule
{
public:
	OBFME_MODULE_XFER(StrafeAreaUpdate)
	StrafeAreaUpdate(Thing *thing, const StrafeAreaUpdateModuleData *data); // RW 0x007A80B1
	~StrafeAreaUpdate() override = default;

	// RW 0x007A82AF / BFME2 0x007A4F21: begins a strafe run from `startPos` toward `targetPos`.
	// Returns false if the owning object has no GiantBirdAIUpdate aircraft interface (vslot 0x188).
	bool startStrafe(const Coord3D &startPos, const Coord3D &targetPos);

	UpdateSleepTime update() override; // RW 0x007A8368 / BFME2 0x007A4FDA
	void crc(StateHasher &h) const override;

	const StrafeAreaUpdateModuleData *moduleData() const { return m_data; }
	int state() const { return m_state; }
	bool exiting() const { return m_exiting; }
	float sweepPhase() const { return m_sweepPhase; }
	UnsignedInt fireStartFrame() const { return m_fireStartFrame; }
	const Coord3D &targetPos() const { return m_targetPos; }
	const Coord3D &startPos() const { return m_startPos; }

	static StrafeAreaUpdate *findOn(Object &obj);
	static void registerClass(ModuleFactory &modules);

private:
	const StrafeAreaUpdateModuleData *m_data = nullptr;
	Coord3D m_targetPos{ 0.0f, 0.0f, 0.0f }; ///< +0x20
	Coord3D m_startPos{ 0.0f, 0.0f, 0.0f };  ///< +0x2C
	float m_sweepPhase = 0.0f;               ///< +0x38
	int m_state = 0;                         ///< +0x3C (0 = approach, 1 = strafe, 2 = exit)
	bool m_exiting = false;                  ///< +0x40
	UnsignedInt m_fireStartFrame = 0;        ///< +0x44
};
