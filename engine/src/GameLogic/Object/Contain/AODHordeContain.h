// OpenBFME. GPL-3.0.
//
// AODHordeContain: the Army of the Dead horde contain (RohanOathbreakerHorde, RohanOathbreakerHordeSmall).
//
// TARGET FACTS (RotWK 2.01 game.dat; engine/data/rotwk-201/module-registry.json & field-tables.json):
//   * Registered as Behavior module "AODHordeContain" (type 0, interface mask 95 / 0x5F including UPDATE,
//     create RW 0x64b80a, createData RW 0x64b845, vtable RW 0xc5cc70, registration site RW 0x6582d3).
//   * Field table chain: 0xc59f30 -> 0xc76bd8 (+8) -> 0xc5abd8 -> 0xc5bb50 (HordeContain) -> 0xc5ce50
//     (AODHordeContain: 18 distinct fields; FrequencyRandomness and FrequencyRandomnessZ appear twice in
//     table 0xc5ce50).
//   * Update phase vslot 0x30 is RW 0x490AC4 (PHASE_PHYSICS, inherited from HordeContain).
//   * Contain vtable RW 0xC5D268 implements HordeContainInterface; AISpecialPowerDecisions battleStats
//     (RW 0xA0260A, 0xA026D9..0xA026F8) calls HordeContainInterface slot 0x264 (averageMemberHealthRatio)
//     without a null check.
//
// DONOR FACTS (Open-BFME/BFME2-Rebuild):
//   * AODHordeContainModuleData (include/GameLogic/Module/AODHordeContainModuleData.h, src/unk/G0047A2A9.cpp,
//     ctor BFME2 0x0047A2E1): 18 fields and defaults matching RotWK table 0xc5ce50.
//   * AODHordeContain::onContaining (BFME2 0x0047A3CB): calls drawable->fadeIn(5s) (client visual, not ported),
//     grants next experience level via ExperienceTracker::gainLevel(true), then HordeContain::onContaining.
//   * AODHordeContain::refreshTrackedLargeUnit (BFME2 0x0047B2AA): resolves tracked ObjectID, clears to
//     INVALID_ID if missing, else caches position, radius 17.0f, and geometry max height above position.
//   * AODHordeContain::xfer (BFME2 0x0047B2FB): calls HordeContain::xfer, then xfers tracked large unit ID,
//     blend factor, timeout frame, refreshes tracked large unit if valid, then xfers cached position.
//
// UNPORTED / INFERENCE:
//   * The 3D wave-oscillation / scatter offset override (BFME2 0x0047A77E, 0x0047AC8F, 0x0047B690) is not yet
//     decompiled in BFME2-Rebuild (placeholder stubs only), so member formation positioning uses HordeContain's
//     standard slot placement rather than inventing oscillation formulas. STOP S-7775, noted when a member joins.
//   * Client-side drawable fadeIn(5s) is a visual-only effect and is omitted in headless simulation.
//   * INFERENCE: addToContain guards against already-contained objects before calling gainLevel(true) so a
//     duplicate addToContain call cannot double-level a member.
//   * INFERENCE: native save version 3 stores AODHordeContain state as it is (the hash covers all of it); version 2 left the large unit's
//     radius and height out and looked the unit up again; version 1 loads pre-port saves that stored
//     an UnportedUpdateModule shell (xferUpdateModule + legacy uint32 call count).

#pragma once

#include "GameLogic/Module/DieModule.h"
#include "GameLogic/Module/TransportContainBehavior.h"
#include "GameLogic/Object/Contain/HordeContainBehaviorData.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"

#include <cstddef>

struct AODHordeContainModuleData
{
	float m_frequencyScale = 0.0f;         ///< RW 0xc5ce50 +0x284 (BFME2 +0x274)
	float m_frequencyRandomness = 0.0f;    ///< RW 0xc5ce50 +0x288 (BFME2 +0x278)
	float m_amplitudeScale = 0.0f;         ///< RW 0xc5ce50 +0x28C (BFME2 +0x27C)
	float m_amplitudeRandomness = 0.0f;    ///< RW 0xc5ce50 +0x290 (BFME2 +0x280)
	float m_stillAmplitude = 0.0f;         ///< RW 0xc5ce50 +0x294 (BFME2 +0x284)
	float m_frequencyScaleZ = 0.0f;        ///< RW 0xc5ce50 +0x298 (BFME2 +0x288)
	float m_frequencyRandomnessZ = 0.0f;   ///< RW 0xc5ce50 +0x29C (BFME2 +0x28C)
	float m_amplitudeScaleZ = 0.0f;        ///< RW 0xc5ce50 +0x2A0 (BFME2 +0x290)
	float m_amplitudeRandomnessZ = 0.0f;   ///< RW 0xc5ce50 +0x2A4 (BFME2 +0x294)
	float m_stillAmplitudeZ = 0.0f;        ///< RW 0xc5ce50 +0x2A8 (BFME2 +0x298)
	float m_oathFulfilledZFactor = 1.0f;   ///< RW 0xc5ce50 +0x2AC (BFME2 +0x29C)
	float m_largeUnitHeightFactor = 0.45f; ///< RW 0xc5ce50 +0x2B0 (BFME2 +0x2A0)
	float m_largeUnitMinHeight = 0.0f;     ///< RW 0xc5ce50 +0x2B4 (BFME2 +0x2A4)
	float m_largeUnitMaxHeight = 999999.0f;///< RW 0xc5ce50 +0x2B8 (BFME2 +0x2A8)
	UnsignedInt m_largeUnitTimeout = 2;    ///< RW 0xc5ce50 +0x2BC (BFME2 +0x2AC), frames (INI::parseDurationUnsignedInt)
	float m_largeUnitTailOff = 1.0f;       ///< RW 0xc5ce50 +0x2C0 (BFME2 +0x2B0)
	float m_scatterSpeedFactor = 0.3f;     ///< RW 0xc5ce50 +0x2C4 (BFME2 +0x2B4)
	float m_scatterRandomness = 0.4f;      ///< RW 0xc5ce50 +0x2C8 (BFME2 +0x2B8)

	static void buildFieldParse(MultiIniFieldParse &p, unsigned baseOffset);
};

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

class AODHordeContainBehaviorData : public HordeContainBehaviorData
{
public:
	DieMuxData m_dieMux; ///< RW 0xc76bd8 (extra 8)
	AODHordeContainModuleData aod;

	static void buildFieldParse(MultiIniFieldParse &p)
	{
		HordeContainBehaviorData::buildFieldParse(p);
		p.add(DieMuxContainFieldParse(), (unsigned)offsetof(AODHordeContainBehaviorData, m_dieMux));
		AODHordeContainModuleData::buildFieldParse(p, (unsigned)offsetof(AODHordeContainBehaviorData, aod));
	}
};

#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

class AODHordeContain : public HordeContain
{
public:
	OBFME_MODULE_XFER(AODHordeContain)
	AODHordeContain(Thing *thing, const AODHordeContainBehaviorData *data);
	~AODHordeContain() override = default;

	static void registerClass(ModuleFactory &modules);

	bool addToContain(Object *obj) override;
	void crc(StateHasher &hasher) const override;

	void memberCollided(Object &member, Object &other) override; ///< slot 0x130 (RW 0x87E894, BFME2 0x87B628)
	void refreshTrackedLargeUnit();

	const AODHordeContainModuleData &aodData() const { return m_aodData->aod; }
	ObjectID trackedLargeUnit() const { return m_trackedLargeUnit; }
	UnsignedInt largeUnitTimeoutFrame() const { return m_largeUnitTimeoutFrame; }
	const Coord3D &largeUnitPos() const { return m_largeUnitPos; }
	float largeUnitRadius() const { return m_largeUnitRadius; }
	float largeUnitHeight() const { return m_largeUnitHeight; }
	float largeUnitBlend() const { return m_largeUnitBlend; }

	void setTrackedLargeUnit(ObjectID id, UnsignedInt timeoutFrame, float blend);

private:
	const AODHordeContainBehaviorData *m_aodData = nullptr;
	ObjectID m_trackedLargeUnit = INVALID_ID; ///< BFME2 +0x318
	UnsignedInt m_largeUnitTimeoutFrame = 0;  ///< BFME2 +0x31C
	Coord3D m_largeUnitPos{ 0.0f, 0.0f, 0.0f }; ///< BFME2 +0x320
	float m_largeUnitRadius = 0.0f;           ///< BFME2 +0x32C (17.0f when refreshed)
	float m_largeUnitHeight = 0.0f;           ///< BFME2 +0x330
	float m_largeUnitBlend = 0.0f;            ///< BFME2 +0x334
};
