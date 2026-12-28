// OpenBFME. GPL-3.0.
// See GameLogic/Module/DynamicShroudClearingRangeUpdate.h for target facts (RotWK 2.01) and donor facts (BFME2 1.06 / Zero Hour).

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/DynamicShroudClearingRangeUpdate.h"
#include "GameLogic/SnapshotXfer.h"

#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/System/ShroudManager.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
// RW 0xDA37F8: the 17 shadow type names of RadiusDecalTemplate::Style (the list GameClient/RadiusCursor.cpp reads too)
const char *const kGridDecalShadowNames[] = {
	"SHADOW_DECAL",
	"SHADOW_VOLUME",
	"SHADOW_VOLUME_NEW",
	"SHADOW_DYNAMIC_PROJECTION",
	"SHADOW_DIRECTIONAL_PROJECTION",
	"SHADOW_ALPHA_DECAL",
	"SHADOW_ADDITIVE_DECAL",
	"SHADOW_VOLUME_NON_SELF_1",
	"SHADOW_VOLUME_NON_SELF_2",
	"SHADOW_VOLUME_NON_SELF_3",
	"SHADOW_ALPHA_DECAL_DYNAMIC",
	"SHADOW_ADDITIVE_DECAL_DYNAMIC",
	"SHADOW_MERGE_DECAL",
	"SHADOW_DECAL_TERRAIN_CLAIM",
	"SHADOW_VOLUME_OR_DECAL",
	"SHADOW_VOLUME_NEW_OR_DECAL",
	"SHADOW_SUBTRACT_DECAL_DYNAMIC",
	nullptr,
};

#define GD_OFF(f) (int)offsetof(DynamicShroudGridDecalData, f)
// RW 0xC24278 (RadiusDecalTemplate::parseRadiusDecalTemplate, RW 0x7327BC)
const FieldParse kGridDecalFieldParse[] = {
	{ "Texture", INI::parseAsciiString, nullptr, GD_OFF(texture) },
	{ "Texture2", INI::parseAsciiString, nullptr, GD_OFF(texture2) },
	{ "Style", INI::parseBitString32, kGridDecalShadowNames, GD_OFF(style) },
	{ "OpacityMin", INI::parsePercentToReal, nullptr, GD_OFF(opacityMin) },
	{ "OpacityMax", INI::parsePercentToReal, nullptr, GD_OFF(opacityMax) },
	{ "OpacityThrobTime", INI::parseReal, nullptr, GD_OFF(opacityThrobTime) },
	{ "RotationsPerMinute", INI::parseReal, nullptr, GD_OFF(rotationsPerMinute) },
	{ "Color", INI::parseColorInt, nullptr, GD_OFF(color) },
	{ "OnlyVisibleToOwningPlayer", INI::parseBool, nullptr, GD_OFF(onlyVisibleToOwningPlayer) },
	{ "MaxRadius", INI::parseReal, nullptr, GD_OFF(maxRadius) },
	{ "MinRadius", INI::parseReal, nullptr, GD_OFF(minRadius) },
	{ "MaxSelectedUnits", INI::parseUnsignedInt, nullptr, GD_OFF(maxSelectedUnits) },
	{ "SpiralAcceleration", INI::parseReal, nullptr, GD_OFF(spiralAcceleration) },
	{ nullptr, nullptr, nullptr, 0 },
};
#undef GD_OFF

void parseGridDecalTemplate(INI *ini, void *, void *store, const void *)
{
	auto *out = static_cast<DynamicShroudGridDecalData *>(store);
	ini->initFromINI(out, kGridDecalFieldParse);
}

#define DS_OFF(m) (int)offsetof(DynamicShroudClearingRangeUpdateModuleData, m)
// RW 0xC62648 (8 rows, terminated)
const FieldParse kDynamicShroudFields[] = {
	{ "ChangeInterval", INI::parseDurationUnsignedInt, nullptr, DS_OFF(m_changeInterval) },
	{ "GrowInterval", INI::parseDurationUnsignedInt, nullptr, DS_OFF(m_growInterval) },
	{ "ShrinkDelay", INI::parseDurationUnsignedInt, nullptr, DS_OFF(m_shrinkDelay) },
	{ "ShrinkTime", INI::parseDurationUnsignedInt, nullptr, DS_OFF(m_shrinkTime) },
	{ "GrowDelay", INI::parseDurationUnsignedInt, nullptr, DS_OFF(m_growDelay) },
	{ "GrowTime", INI::parseDurationUnsignedInt, nullptr, DS_OFF(m_growTime) },
	{ "FinalVision", INI::parseReal, nullptr, DS_OFF(m_finalVision) },
	{ "GridDecalTemplate", parseGridDecalTemplate, nullptr, DS_OFF(m_gridDecalTemplate) },
	{ nullptr, nullptr, nullptr, 0 },
};
#undef DS_OFF
} // namespace

void DynamicShroudClearingRangeUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kDynamicShroudFields);
}

DynamicShroudClearingRangeUpdate::DynamicShroudClearingRangeUpdate(
	Thing *thing, const DynamicShroudClearingRangeUpdateModuleData *data)
	: UpdateModule(thing, data)
	, m_data(data)
{
	initSchedule();
}

void DynamicShroudClearingRangeUpdate::initSchedule()
{
	// RW 0x88E6D8 (BFME2 0x88B067)
	m_changeIntervalCountdown = 0;
	m_visionChangePerInterval = 0.0f;
	m_stateCountDown = static_cast<int>(m_data->m_shrinkDelay + m_data->m_shrinkTime);
	m_totalFrames = m_stateCountDown > 1 ? m_stateCountDown : 1;
	m_shrinkStartDeadline = static_cast<unsigned>(m_stateCountDown) - m_data->m_shrinkDelay;
	m_growStartDeadline = static_cast<unsigned>(m_stateCountDown) - m_data->m_growDelay;
	m_sustainDeadline = m_growStartDeadline - m_data->m_growTime;
	const unsigned now = getObject() ? getObject()->logic().getFrame() : 0u;
	m_doneForeverFrame = now + static_cast<unsigned>(m_stateCountDown);
	m_decalsCreated = false;
	m_nativeClearingRange = 200.0f;
	m_currentClearingRange = 0.0f;
	m_state = DSCRU_NOT_STARTED_YET;

	Object *obj = getObject();
	if (!obj || !obj->getControllingPlayer())
	{
		return;
	}
	if (ShroudManager *sm = obj->logic().shroud())
	{
		m_nativeClearingRange = sm->visionRange(*obj);
	}
	else
	{
		// OpenBFME: RW 0x68E4E2 (the object's range with its modifiers and its height) runs in the ShroudManager; without one the plain range stands in
		obj->logic().noteStop("[S-7778] DynamicShroudClearingRangeUpdate: no shroud manager: the native range is the object's or its template's plain ShroudClearingRange (RW 0x68E4E2 adds the modifiers and the height)");
		m_nativeClearingRange = obj->hasShroudClearingRange()
			? obj->shroudClearingRangeOverride()
			: ShroudManager::templateVision(*static_cast<const ThingTemplate *>(obj->getTemplate())->getFinalOverride()).shroudClearingRange;
	}
}

void DynamicShroudClearingRangeUpdate::onObjectCreated()
{
	// Re-run once controlling player and shroud record are attached so m_nativeClearingRange matches live vision.
	initSchedule();
}

UpdateSleepTime DynamicShroudClearingRangeUpdate::update()
{
	// RW 0x88E9B0 (BFME2 0x88B33F)
	if (m_state == DSCRU_SLEEPING)
	{
		return UPDATE_SLEEP_NONE; // RW 0x88EB70: 1 frame in every state, this one too (it never returns the forever sleep)
	}

	Object *me = getObject();
	const unsigned currentFrame = me->logic().getFrame();

	if (!m_decalsCreated)
	{
		// RW 0x88E9F2 makes the 30 grid decals here (RW 0x88E87F, BFME2 0x88B20E); only the flag is state
		me->logic().noteStop("[S-7779] DynamicShroudClearingRangeUpdate: the GridDecalTemplate decals (30 RadiusDecals, RW 0x88E87F / 0x88E8C7) are not drawn");
		m_decalsCreated = true;
	}

	if (m_stateCountDown <= 0 || currentFrame > m_doneForeverFrame)
	{
		m_state = DSCRU_DONE_FOREVER;
	}
	else if (static_cast<unsigned>(m_stateCountDown) <= m_shrinkStartDeadline)
	{
		m_state = DSCRU_SHRINKING;
	}
	else if (static_cast<unsigned>(m_stateCountDown) <= m_sustainDeadline)
	{
		m_state = DSCRU_SUSTAINING;
	}
	else if (static_cast<unsigned>(m_stateCountDown) <= m_growStartDeadline)
	{
		m_state = DSCRU_GROWING;
	}

	switch (m_state)
	{
	case DSCRU_NOT_STARTED_YET:
		break;
	case DSCRU_GROWING:
	{
		const float growFrames = SimMath::fildU32(m_data->m_growTime);
		const float growDiv = growFrames > 1.0f ? growFrames : 1.0f;
		const float step = SimMath::pc24Div(m_nativeClearingRange, growDiv);
		m_currentClearingRange = SimMath::pc24Add(m_currentClearingRange, step);
		if (m_currentClearingRange >= m_nativeClearingRange)
		{
			m_state = DSCRU_SUSTAINING;
		}
		break;
	}
	case DSCRU_SUSTAINING:
		m_currentClearingRange = m_nativeClearingRange;
		break;
	case DSCRU_SHRINKING:
	{
		const float shrinkFrames = SimMath::fildU32(m_data->m_shrinkTime);
		const float shrinkDiv = shrinkFrames > 1.0f ? shrinkFrames : 1.0f;
		const float span = SimMath::pc24Sub(m_nativeClearingRange, m_data->m_finalVision);
		const float step = SimMath::pc24Div(span, shrinkDiv);
		m_currentClearingRange = SimMath::pc24Sub(m_currentClearingRange, step);
		break;
	}
	case DSCRU_DONE_FOREVER:
		m_currentClearingRange = m_data->m_finalVision;
		break;
	case DSCRU_SLEEPING:
		break;
	}

	if (m_stateCountDown > 0)
	{
		--m_stateCountDown;
	}

	if (m_changeIntervalCountdown > 0)
	{
		--m_changeIntervalCountdown;
	}
	else
	{
		m_changeIntervalCountdown = (m_state == DSCRU_GROWING) ? m_data->m_growInterval : m_data->m_changeInterval;
		me->setShroudClearingRange(m_currentClearingRange);
		if (m_state == DSCRU_DONE_FOREVER)
		{
			m_state = DSCRU_SLEEPING;
		}
	}

	return UPDATE_SLEEP_NONE;
}

void DynamicShroudClearingRangeUpdate::crc(StateHasher &h) const
{
	UpdateModule::crc(h);
	h.addI32(static_cast<std::int32_t>(m_state));
	h.addI32(m_stateCountDown);
	h.addI32(m_totalFrames);
	h.addU32(m_growStartDeadline);
	h.addU32(m_sustainDeadline);
	h.addU32(m_shrinkStartDeadline);
	h.addU32(m_doneForeverFrame);
	h.addU32(m_changeIntervalCountdown);
	h.addBool(m_decalsCreated);
	h.addFloat(m_visionChangePerInterval);
	h.addFloat(m_nativeClearingRange);
	h.addFloat(m_currentClearingRange);
}

// OpenBFME native snapshot. RW 0x88EB76 (BFME2 0x88B505) is version 1: UpdateModule, then + 0x24 .. + 0x4C (i32 x2, u32 x5, bool, real x3), without the
// state (+ 0x20), which its update works out again from the countdown. The port's version 1 is what this module saved before it was ported (the unported
// shell's call counter), so its own fields are version 2, and the state is saved so that a loaded game hashes as the saved one does.
void DynamicShroudClearingRangeUpdate::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	xferUpdateModule(x);
	if (v.current < 2)
	{
		std::uint32_t legacyCalls = 0;
		x.xferUnsignedInt(&legacyCalls);
		initSchedule();
		return;
	}
	SnapshotXfer::enumIn(x, m_state, DSCRU_NOT_STARTED_YET, DSCRU_SLEEPING, "DynamicShroudClearingRangeUpdate m_state");
	x.xferInt(&m_stateCountDown);
	SnapshotXfer::checkRange(m_stateCountDown, 0, 0x7FFFFFFF, "DynamicShroudClearingRangeUpdate m_stateCountDown");
	x.xferInt(&m_totalFrames);
	SnapshotXfer::checkRange(m_totalFrames, 1, 0x7FFFFFFF, "DynamicShroudClearingRangeUpdate m_totalFrames");
	x.xferUnsignedInt(&m_growStartDeadline);
	x.xferUnsignedInt(&m_sustainDeadline);
	x.xferUnsignedInt(&m_shrinkStartDeadline);
	x.xferUnsignedInt(&m_doneForeverFrame);
	x.xferUnsignedInt(&m_changeIntervalCountdown);
	x.xferBool(&m_decalsCreated);
	x.xferReal(&m_visionChangePerInterval);
	x.xferReal(&m_nativeClearingRange);
	x.xferReal(&m_currentClearingRange);
}

void DynamicShroudClearingRangeUpdate::registerClass(ModuleFactory &factory)
{
	// RW 0x658CBA / create RW 0x64CAE2 / createData RW 0x64CB1D
	factory.bindTypedData<DynamicShroudClearingRangeUpdateModuleData>("DynamicShroudClearingRangeUpdate", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("DynamicShroudClearingRangeUpdate", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const DynamicShroudClearingRangeUpdateModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("DynamicShroudClearingRangeUpdate: the module data is not typed");
			}
			return std::make_unique<DynamicShroudClearingRangeUpdate>(thing, typed);
		});
}
