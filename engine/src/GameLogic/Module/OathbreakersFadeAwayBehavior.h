// OpenBFME. GPL-3.0.
//
// OathbreakersFadeAwayBehavior: fades out and destroys Army of the Dead units once model condition
// OATH_FULLFILLED (bit 0xD7 / 215) is set.
//
// TARGET FACTS (RotWK 2.01 game.dat; engine/data/rotwk-201/module-registry.json & field-tables.json):
//   * Registered as Behavior module "OathbreakersFadeAwayBehavior" (type 0, interface mask 1 =
//     MODULEINTERFACE_UPDATE, create RW 0x6506f8, createData RW 0x65469c, vtable RW 0xc07a30,
//     registration site RW 0x658095).
//   * Field table 0xc6ff84 has 1 field: FadeOutTime (fn RW 0x73a429 = INI::parseDurationUnsignedInt, offset 8).
//   * Model condition index 0xD7 (215) is OATH_FULLFILLED.
//
// DONOR FACTS (Open-BFME/BFME2-Rebuild: include/GameLogic/Module/OathbreakersFadeAwayBehavior{,ModuleData}.h,
//   src/unk/O004B89C4.cpp, src/unk/O004B8AE1.cpp):
//   * Constructor (BFME2 0x004B8A8A): m_fading = false (+0x20), m_opacity = 1.0f (+0x24).
//   * calcSleepTime (BFME2 0x004B8AE1): UPDATE_SLEEP_FOREVER if object is effectively dead,
//     UPDATE_SLEEP_NONE if OATH_FULLFILLED model condition is set, else LOGICFRAMES_PER_SECOND (5 frames).
//   * Start-fading helper (BFME2 0x004B8B0F): if object does not have OBJECT_STATUS_HORDE_MEMBER and has an
//     AIUpdateInterface, issues AI command 0x31 (aiBusy(CMD_FROM_AI), BFME2 0x0045003E) and makes the object
//     unselectable.
//   * update (BFME2 0x004B8B41): when OATH_FULLFILLED is set, runs the start-fading helper once (setting
//     m_fading = true), decrements m_opacity by 1.0f / max(m_fadeOutTime, 1u); when m_opacity < 0.0f,
//     clamps m_opacity to 0.0f, notifies the producer horde contain if the producer is a HORDE with a
//     HordeContainInterface, and calls GameLogic::destroyObject(obj); otherwise updates drawable opacity
//     (client visual, omitted in headless simulation).
//   * xfer (BFME2 0x004B8A28): transfers UpdateModule, m_opacity (Real), and m_fading (Bool).
//
// INFERENCE:
//   * ModuleData default m_fadeOutTime = 0 (runtime clamps 0 to 1 frame per BFME2 0x004B8B41).
//   * Object unselectability maps to OBJECT_STATUS_UNSELECTABLE (status bit 3), matching engine conventions.
//   * Notifying the producer horde contain maps to ContainModuleInterface::removeFromContain(obj) before
//     destroyObject(obj).
//   * Native save version 2 stores UpdateModule + m_opacity + m_fading; version 1 loads pre-port saves that
//     stored an UnportedUpdateModule shell (xferUpdateModule + legacy uint32 call count).

#pragma once

#include "Common/Module.h"
#include "GameLogic/Module/UpdateModule.h"

class ModuleFactory;
class MultiIniFieldParse;

class OathbreakersFadeAwayBehaviorModuleData : public ModuleData
{
public:
	UnsignedInt m_fadeOutTime = 0; ///< RW 0xc6ff84 +0x08 (BFME2 +0x08), frames (INI::parseDurationUnsignedInt)

	static void buildFieldParse(MultiIniFieldParse &p);
};

class OathbreakersFadeAwayBehavior : public UpdateModule
{
public:
	OBFME_MODULE_XFER(OathbreakersFadeAwayBehavior)
	OathbreakersFadeAwayBehavior(Thing *thing, const OathbreakersFadeAwayBehaviorModuleData *data);
	~OathbreakersFadeAwayBehavior() override = default;

	static void registerClass(ModuleFactory &modules);

	UpdateSleepTime update() override;
	void crc(StateHasher &hasher) const override;

	const OathbreakersFadeAwayBehaviorModuleData *fadeData() const { return m_data; }
	bool isFading() const { return m_fading; }
	float opacity() const { return m_opacity; }

private:
	UpdateSleepTime calcSleepTime() const;
	void beginFadeAway();

	const OathbreakersFadeAwayBehaviorModuleData *m_data = nullptr;
	bool m_fading = false;   ///< BFME2 +0x20
	float m_opacity = 1.0f;  ///< BFME2 +0x24
};
