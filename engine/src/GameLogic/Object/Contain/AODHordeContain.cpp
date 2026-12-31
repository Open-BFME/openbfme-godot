// OpenBFME. GPL-3.0.
// See GameLogic/Object/Contain/AODHordeContain.h.

#include "GameLogic/Object/Contain/AODHordeContain.h"

#include "Common/INI.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AODCrushCollide.h"
#include "GameLogic/Object/ExperienceTracker.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/ObjectGeometry.h"
#include "GameLogic/SnapshotXfer.h"

#include <algorithm>
#include <cstdint>
#include <stdexcept>

namespace
{
const char kStop[] = "[S-7775] AODHordeContain: the Army of the Dead's members stand on HordeContain's formation slots; its own wave and scatter offsets (BFME2 "
					 "0x0047A77E, 0x0047AC8F, 0x0047B690: the fields FrequencyScale .. ScatterRandomness, and the height over a large unit) are not ported";
} // namespace

void AODHordeContainModuleData::buildFieldParse(MultiIniFieldParse &p, unsigned baseOffset)
{
	// RotWK table 0xc5ce50 (engine/data/rotwk-201/field-tables.json) and BFME2 s_aODHordeContainModuleDataFieldParse.
	static const FieldParse dataFieldParse[] = {
		{ "FrequencyScale", INI::parseReal, nullptr, offsetof(AODHordeContainModuleData, m_frequencyScale) },
		{ "FrequencyRandomness", INI::parseReal, nullptr, offsetof(AODHordeContainModuleData, m_frequencyRandomness) },
		{ "AmplitudeScale", INI::parseReal, nullptr, offsetof(AODHordeContainModuleData, m_amplitudeScale) },
		{ "AmplitudeRandomness", INI::parseReal, nullptr, offsetof(AODHordeContainModuleData, m_amplitudeRandomness) },
		{ "StillAmplitude", INI::parseReal, nullptr, offsetof(AODHordeContainModuleData, m_stillAmplitude) },
		{ "FrequencyScaleZ", INI::parseReal, nullptr, offsetof(AODHordeContainModuleData, m_frequencyScaleZ) },
		{ "FrequencyRandomnessZ", INI::parseReal, nullptr, offsetof(AODHordeContainModuleData, m_frequencyRandomnessZ) },
		{ "AmplitudeScaleZ", INI::parseReal, nullptr, offsetof(AODHordeContainModuleData, m_amplitudeScaleZ) },
		{ "AmplitudeRandomnessZ", INI::parseReal, nullptr, offsetof(AODHordeContainModuleData, m_amplitudeRandomnessZ) },
		{ "StillAmplitudeZ", INI::parseReal, nullptr, offsetof(AODHordeContainModuleData, m_stillAmplitudeZ) },
		{ "OathFulfilledZFactor", INI::parseReal, nullptr, offsetof(AODHordeContainModuleData, m_oathFulfilledZFactor) },
		{ "LargeUnitHeightFactor", INI::parseReal, nullptr, offsetof(AODHordeContainModuleData, m_largeUnitHeightFactor) },
		{ "LargeUnitMinHeight", INI::parseReal, nullptr, offsetof(AODHordeContainModuleData, m_largeUnitMinHeight) },
		{ "LargeUnitMaxHeight", INI::parseReal, nullptr, offsetof(AODHordeContainModuleData, m_largeUnitMaxHeight) },
		{ "LargeUnitTimeout", INI::parseDurationUnsignedInt, nullptr, offsetof(AODHordeContainModuleData, m_largeUnitTimeout) },
		{ "LargeUnitTailOff", INI::parseReal, nullptr, offsetof(AODHordeContainModuleData, m_largeUnitTailOff) },
		{ "ScatterSpeedFactor", INI::parseReal, nullptr, offsetof(AODHordeContainModuleData, m_scatterSpeedFactor) },
		{ "ScatterRandomness", INI::parseReal, nullptr, offsetof(AODHordeContainModuleData, m_scatterRandomness) },
		{ nullptr, nullptr, nullptr, 0 }
	};
	p.add(dataFieldParse, baseOffset);
}

AODHordeContain::AODHordeContain(Thing *thing, const AODHordeContainBehaviorData *data)
	: HordeContain(thing, data)
	, m_aodData(data)
{
	if (!m_aodData)
	{
		throw std::logic_error("AODHordeContain: the module data is not typed (AODHordeContainBehaviorData)");
	}
}

void AODHordeContain::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<AODHordeContainBehaviorData>("AODHordeContain", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("AODHordeContain", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			return std::make_unique<AODHordeContain>(thing, dynamic_cast<const AODHordeContainBehaviorData *>(data));
		});
}

// Donor fact (BFME2 0x0047A3CB): AODHordeContain::onContaining fades in the member's drawable (client visual,
// omitted in headless sim), calls obj->getExperienceTracker()->grantNextLevel(true), and delegates to
// HordeContain::onContaining.
// Inference: guard against null or already-contained objects before granting the level so duplicate addToContain
// calls cannot level a member twice.
bool AODHordeContain::addToContain(Object *obj)
{
	if (!obj)
	{
		return false;
	}
	getObject()->logic().noteStop(kStop);
	const ContainedItemsList *items = getContainedItemsList();
	const bool alreadyContained = items && std::find(items->begin(), items->end(), obj) != items->end();
	if (!alreadyContained)
	{
		if (ExperienceTracker *xp = obj->getExperienceTracker())
		{
			xp->gainLevel(true);
		}
	}
	return HordeContain::addToContain(obj);
}

// RW 0x87E894 (BFME2 0x87B628, the same instructions): a living LARGE unit (template DeadCollideSize, + 0x605) other than the one tracked becomes the
// tracked one, with this frame; the blend is left as it is
void AODHordeContain::memberCollided(Object &, Object &other)
{
	if (other.isEffectivelyDead())
	{
		return;
	}
	if (AODCrushCollide::deadCollideSizeOf(other) != 2 || other.getID() == m_trackedLargeUnit)
	{
		return;
	}
	m_trackedLargeUnit = other.getID();
	refreshTrackedLargeUnit();
	m_largeUnitTimeoutFrame = getObject()->logic().getFrame();
}

// Donor fact (BFME2 0x0047B2AA): resolves tracked large unit by ObjectID; clears to INVALID_ID when gone,
// else caches position, radius 17.0f, and geometry max height above position.
void AODHordeContain::refreshTrackedLargeUnit()
{
	Object *unit = getObject()->logic().findObjectByID(m_trackedLargeUnit);
	if (!unit)
	{
		m_trackedLargeUnit = INVALID_ID;
		return;
	}
	m_largeUnitPos = *unit->getPosition();
	m_largeUnitRadius = 17.0f;
	m_largeUnitHeight = ObjectGeometry::maxHeightAbovePosition(unit->geometryShapes());
}

void AODHordeContain::setTrackedLargeUnit(ObjectID id, UnsignedInt timeoutFrame, float blend)
{
	m_trackedLargeUnit = id;
	m_largeUnitTimeoutFrame = timeoutFrame;
	m_largeUnitBlend = blend;
	if (m_trackedLargeUnit != INVALID_ID)
	{
		refreshTrackedLargeUnit();
	}
	else
	{
		m_largeUnitPos = { 0.0f, 0.0f, 0.0f };
		m_largeUnitRadius = 0.0f;
		m_largeUnitHeight = 0.0f;
	}
}

void AODHordeContain::crc(StateHasher &h) const
{
	HordeContain::crc(h);
	h.addU32(m_trackedLargeUnit);
	h.addU32(m_largeUnitTimeoutFrame);
	h.addFloat(m_largeUnitPos.x);
	h.addFloat(m_largeUnitPos.y);
	h.addFloat(m_largeUnitPos.z);
	h.addFloat(m_largeUnitRadius);
	h.addFloat(m_largeUnitHeight);
	h.addFloat(m_largeUnitBlend);
}

// OpenBFME native snapshot (version 3).
// Version 1 is the pre-port UnportedUpdateModule shell (AODHordeContain has interface mask 95 / 0x5F which
// includes MODULEINTERFACE_UPDATE): xferUpdateModule + uint32 m_calls.
// Version 2 follows donor BFME2 0x0047B2FB: HordeContain::xfer, tracked large unit ID, blend factor, timeout
// frame, refreshTrackedLargeUnit() on load if valid, then cached position.
// Version 3 adds the cached radius and height, which the hash covers and a unit that is gone cannot give back; a load looks nothing up.
void AODHordeContain::xfer(Xfer &x)
{
	XferVersion v{ 1, 3 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		xferUpdateModule(x);
		std::uint32_t legacyCalls = 0;
		x.xferUnsignedInt(&legacyCalls);
		if (x.isLoading())
		{
			m_trackedLargeUnit = INVALID_ID;
			m_largeUnitTimeoutFrame = 0;
			m_largeUnitPos = { 0.0f, 0.0f, 0.0f };
			m_largeUnitRadius = 0.0f;
			m_largeUnitHeight = 0.0f;
			m_largeUnitBlend = 0.0f;
		}
		return;
	}
	HordeContain::xfer(x);
	x.xferObjectID(&m_trackedLargeUnit);
	x.xferReal(&m_largeUnitBlend);
	x.xferUnsignedInt(&m_largeUnitTimeoutFrame);
	if (x.isLoading() && v.current < 3 && m_trackedLargeUnit != INVALID_ID)
	{
		refreshTrackedLargeUnit();
	}
	SnapshotXfer::coord3D(x, m_largeUnitPos);
	if (v.current >= 3)
	{
		x.xferReal(&m_largeUnitRadius);
		x.xferReal(&m_largeUnitHeight);
	}
}
