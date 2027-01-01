// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (BridgeScaffoldBehavior.h).
//
// BridgeScaffoldBehavior: moves one piece of the scaffolding of a bridge under repair. It rises out of the ground at an end of the bridge, slides across to
// its place in the span and stands still; when the bridge takes the scaffolding down it slides back, sinks and is destroyed.
//
// TARGET FACTS (RotWK 2.01 / BFME2 1.06 game.dat, caveat S-001; the code is the same in both, only the addresses differ):
//   * registration mask 0x01 (UPDATE), create RW 0x64A97D (BFME2 0x64AC90), no data of its own (an empty ModuleData).
//   * constructor RW 0x85B397 (BFME2 0x85831C): the four positions 0, both speeds 1.0, motion STILL.
//   * setPositions RW 0x85B2F4 (0x858279), setMotion RW 0x85B319 (0x85829E), reverseMotion RW 0x85B346 (0x8582CB), the lookup on an object
//     RW 0x85B36E (0x8582F3).
//   * update RW 0x85B48F (0x858422): SLEEP_NONE always; the constants 0.25, 0.08 and 0.001.
//   * xfer RW 0x85B6A5 (0x858638): the UpdateModule, version (1, 1), motion, create, riseTo, build, lateral speed, vertical speed, target.

#pragma once

#include "GameLogic/Module/UpdateModule.h"

class ModuleFactory;
class StateHasher;

enum ScaffoldTargetMotion // BFME2 BridgeScaffoldBehavior.h (ZH the same)
{
	STM_STILL = 0,            ///< not moving
	STM_RISE = 1,             ///< out of the ground, to the end of the bridge
	STM_BUILD_ACROSS = 2,     ///< across the bridge, to the place in the span
	STM_TEAR_DOWN_ACROSS = 3, ///< back to the end of the bridge
	STM_SINK = 4,             ///< into the ground; destroyed there
};

class BridgeScaffoldBehavior : public UpdateModule
{
public:
	OBFME_MODULE_XFER(BridgeScaffoldBehavior)
	using UpdateModule::UpdateModule;

	UpdateSleepTime update() override; ///< RW 0x85B48F (BFME2 0x858422)
	void crc(StateHasher &hasher) const override;

	void setPositions(const Coord3D &createPos, const Coord3D &riseToPos, const Coord3D &buildPos); ///< RW 0x85B2F4 (BFME2 0x858279)
	void setMotion(ScaffoldTargetMotion motion);                                                    ///< RW 0x85B319 (BFME2 0x85829E)
	ScaffoldTargetMotion getCurrentMotion() const { return m_targetMotion; }
	void reverseMotion();                                                                           ///< RW 0x85B346 (BFME2 0x8582CB)
	void setLateralSpeed(float speed) { m_lateralSpeed = speed; }
	void setVerticalSpeed(float speed) { m_verticalSpeed = speed; }
	float lateralSpeed() const { return m_lateralSpeed; }
	float verticalSpeed() const { return m_verticalSpeed; }
	const Coord3D &targetPos() const { return m_targetPos; }

	/// RW 0x85B36E (BFME2 0x8582F3): the module of an object, or null
	static BridgeScaffoldBehavior *of(const Object *obj);
	static void registerClass(ModuleFactory &factory);

private:
	ScaffoldTargetMotion m_targetMotion = STM_STILL;
	Coord3D m_createPos{};
	Coord3D m_riseToPos{};
	Coord3D m_buildPos{};
	float m_lateralSpeed = 1.0f;
	float m_verticalSpeed = 1.0f;
	Coord3D m_targetPos{};
};
