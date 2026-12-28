// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (DynamicShroudClearingRangeUpdate.h).
//
// DynamicShroudClearingRangeUpdate: animates an object's shroud-clearing range through grow, sustain,
// shrink, and final-vision phases over simulation frames.
//
// Target facts (RotWK 2.01, engine/data/rotwk-201/module-registry.json & field-tables.json):
//   * Module registration: create RW 0x64CAE2, createData RW 0x64CB1D, vtable RW 0xC62720, site RW 0x658CBA,
//     type MODULETYPE_BEHAVIOR (0), mask 0x1 (Update).
//   * Field table RW 0xC62648: ChangeInterval (+0x1C), GrowInterval (+0x20), ShrinkDelay (+0x08),
//     ShrinkTime (+0x0C), GrowDelay (+0x10), GrowTime (+0x14) (all RW 0x73A429 parseDurationUnsignedInt),
//     FinalVision (+0x18, RW 0x42ED00 parseReal), GridDecalTemplate (+0x28, RW 0x7327BC).
//
//   * Constructor RW 0x88E6D8, update RW 0x88E9B0, xfer RW 0x88EB76, read in the RotWK binary: the donor's steps below, unchanged (constructor and
//     update compared instruction by instruction with BFME2 0x88B067 / 0x88B33F).
//
// Donor facts (BFME2 1.06, Open-BFME/BFME2-Rebuild):
//   * DynamicShroudClearingRangeUpdateModuleData.h (size 0x5C) & DynamicShroudClearingRangeUpdate.h (size 0x230).
//   * DynamicShroudClearingRangeUpdate.cpp:
//       - ctor (BFME2 0x88B067): computes state countdown/deadlines from ShrinkDelay/ShrinkTime/GrowDelay/GrowTime
//         and reads native shroud clearing range when object has a controlling player (default 200.0f).
//       - update (BFME2 0x88B33F): transitions NOT_STARTED_YET -> GROWING -> SUSTAINING -> SHRINKING ->
//         DONE_FOREVER -> SLEEPING, updates m_currentClearingRange via SimMath, and calls Object::setShroudClearingRange
//         on the configured GrowInterval / ChangeInterval cadence.
//       - xfer (BFME2 0x88B505): UpdateModule::xfer + state fields.
//   * Client-side 30-entry RadiusDecal grid rendering (BFME2 0x88B20E / 0x88B256) is presentation-only;
//     GridDecalTemplate is parsed faithfully into module data while simulation updates the object's shroud range.
//
// BFME1 data (S-5017): Open-BFME/Open-BFME-1 has the same eight module rows (table BFME1 0xCBDF48), RadiusDecalTemplate's rows without SpiralAcceleration
// (RadiusDecal.cpp) and the first 13 of the 17 shadow names (TheShadowNames, EnumNameTables.cpp): all of them are read by the tables here, no BFME1 rows needed.
#pragma once

#include "Common/INI.h"
#include "GameLogic/Module/UpdateModule.h"

#include <cstdint>
#include <string>

class ModuleFactory;
class StateHasher;

// RadiusDecalTemplate, defaults of its constructor RW 0x732888 (GameClient/RadiusCursor.h's, kept here because the simulation includes no client code)
struct DynamicShroudGridDecalData
{
	std::string texture;
	std::string texture2;
	std::uint32_t style = 0x20; // SHADOW_ALPHA_DECAL
	float opacityMin = 1.0f;
	float opacityMax = 1.0f;
	float opacityThrobTime = 1000.0f;
	float rotationsPerMinute = 0.0f;
	std::uint32_t color = 0;
	bool onlyVisibleToOwningPlayer = true;
	float maxRadius = 0.0f;
	float minRadius = 0.0f;
	unsigned maxSelectedUnits = 0;
	float spiralAcceleration = 0.0f;
};

class DynamicShroudClearingRangeUpdateModuleData : public ModuleData
{
public:
	unsigned m_shrinkDelay = 0;    ///< +0x08 (frames)
	unsigned m_shrinkTime = 0;     ///< +0x0C (frames)
	unsigned m_growDelay = 0;      ///< +0x10 (frames)
	unsigned m_growTime = 0;       ///< +0x14 (frames)
	float m_finalVision = 0.0f;    ///< +0x18
	unsigned m_changeInterval = 0; ///< +0x1C (frames)
	unsigned m_growInterval = 0;   ///< +0x20 (frames)
	DynamicShroudGridDecalData m_gridDecalTemplate; ///< +0x28 (RW 0x7327BC)

	static void buildFieldParse(MultiIniFieldParse &p);
};

class DynamicShroudClearingRangeUpdate : public UpdateModule
{
public:
	enum State : std::int32_t
	{
		DSCRU_NOT_STARTED_YET = 0,
		DSCRU_GROWING = 1,
		DSCRU_SUSTAINING = 2,
		DSCRU_SHRINKING = 3,
		DSCRU_DONE_FOREVER = 4,
		DSCRU_SLEEPING = 5,
	};

	OBFME_MODULE_XFER(DynamicShroudClearingRangeUpdate) // BFME2 0x88B505
	DynamicShroudClearingRangeUpdate(Thing *thing, const DynamicShroudClearingRangeUpdateModuleData *data);
	~DynamicShroudClearingRangeUpdate() override = default;

	void onObjectCreated() override;
	UpdateSleepTime update() override; // BFME2 0x88B33F
	void crc(StateHasher &h) const override;

	State state() const { return m_state; }
	int stateCountDown() const { return m_stateCountDown; }
	float nativeClearingRange() const { return m_nativeClearingRange; }
	float currentClearingRange() const { return m_currentClearingRange; }

	static void registerClass(ModuleFactory &factory);

private:
	void initSchedule();

	const DynamicShroudClearingRangeUpdateModuleData *m_data;
	State m_state = DSCRU_NOT_STARTED_YET;          ///< +0x20
	int m_stateCountDown = 0;                       ///< +0x24
	int m_totalFrames = 1;                          ///< +0x28
	unsigned m_growStartDeadline = 0;               ///< +0x2C
	unsigned m_sustainDeadline = 0;                 ///< +0x30
	unsigned m_shrinkStartDeadline = 0;             ///< +0x34
	unsigned m_doneForeverFrame = 0;                ///< +0x38
	unsigned m_changeIntervalCountdown = 0;         ///< +0x3C
	bool m_decalsCreated = false;                   ///< +0x40
	float m_visionChangePerInterval = 0.0f;         ///< +0x44
	float m_nativeClearingRange = 200.0f;           ///< +0x48
	float m_currentClearingRange = 0.0f;            ///< +0x4C
};
