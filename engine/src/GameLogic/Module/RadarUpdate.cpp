// OpenBFME. GPL-3.0.
// Retail field tables: RW 0xC08208 / BFME2 0xBF1EF8. Retail update: BFME2 0x004A0D5F.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/RadarUpdate.h"

#include "Common/INI.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Xfer.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"

#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>

namespace
{
const FieldParse kRadarFields[] = { { "RadarExtendTime", INI::parseDurationReal, nullptr, (int)offsetof(RadarUpdateModuleData, m_radarExtendTime) },
	{ nullptr, nullptr, nullptr, 0 } };
}

void RadarUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kRadarFields);
}

void RadarUpdate::registerClass(ModuleFactory &modules)
{
	static const char kName[] = "RadarUpdate";
	modules.bindTypedData<RadarUpdateModuleData>(kName, MODULETYPE_BEHAVIOR);
	modules.bindModuleProc(kName, MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const RadarUpdateModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("RadarUpdate: the module data is not typed");
			}
			return std::make_unique<RadarUpdate>(thing, typed);
		});
}

RadarUpdate::RadarUpdate(Thing *thing, const RadarUpdateModuleData *data)
	: UpdateModule(thing, data)
	, m_data(data)
{
	getObject()->logic().noteStop("[S-7794] RadarUpdate: the radar activation hook for extendRadar (BFME2 0x004A0D0F) has no caller in the current logic runtime");
}

std::string RadarUpdate::stopLine()
{
	return "[S-7794] RadarUpdate: the radar activation hook for extendRadar (BFME2 0x004A0D0F) has no caller in the current logic runtime";
}

// RW 0x008A43DB..0x008A442A / BFME2 RVA 0x004A0D0F..0x004A0D5E: one-shot radar extension sets RADAR_EXTENDING,
// computes m_extendDoneFrame and sets m_radarActive = true without clearing m_extendComplete or RADAR_UPGRADED.
void RadarUpdate::extendRadar()
{
	getObject()->setModelConditionState(CombatNames::modelCondition("RADAR_EXTENDING"), true);
	const float frame = SimMath::sseFromInt32((int)getObject()->logic().getFrame());
	m_extendDoneFrame = (UnsignedInt)SimMath::truncToInt32(SimMath::addf32(frame, m_data->m_radarExtendTime));
	m_radarActive = true;
}

// RW 0x008A442B..0x008A4477 / BFME2 RVA 0x004A0D5F..0x004A0DAB.
UpdateSleepTime RadarUpdate::update()
{
	if (m_extendDoneFrame != 0 && !m_extendComplete && getObject()->logic().getFrame() > m_extendDoneFrame)
	{
		m_extendDoneFrame = 0;
		m_extendComplete = true;
		getObject()->setModelConditionState(CombatNames::modelCondition("RADAR_EXTENDING"), false);
		getObject()->setModelConditionState(CombatNames::modelCondition("RADAR_UPGRADED"), true);
	}
	return UPDATE_SLEEP_NONE;
}

void RadarUpdate::crc(StateHasher &hasher) const
{
	UpdateModule::crc(hasher);
	hasher.addU32(m_extendDoneFrame);
	hasher.addBool(m_extendComplete);
	hasher.addBool(m_radarActive);
}

// Saves the update scheduler state, the extension end frame, completion bit and active bit (retail version 1).
void RadarUpdate::xfer(Xfer &x)
{
	xferUpdateModule(x);
	XferVersion version{ 1, 1 };
	x.xferVersion(version);
	x.xferUnsignedInt(&m_extendDoneFrame);
	x.xferBool(&m_extendComplete);
	x.xferBool(&m_radarActive);
}
