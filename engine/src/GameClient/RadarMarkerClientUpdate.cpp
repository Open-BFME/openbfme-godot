// OpenBFME. GPL-3.0.
// See GameClient/RadarMarkerClientUpdate.h for the target facts.

#include "GameClient/RadarMarkerClientUpdate.h"

#include "Common/INI.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameClient/Drawable.h"
#include "GameClient/Radar.h"

#include <cstddef>
#include <stdexcept>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

namespace
{
// RW 0xC759C8
const FieldParse kRadarMarkerFieldParse[] = {
	{ "MarkerType", INI::parseAsciiString, nullptr, (int)offsetof(RadarMarkerClientUpdateModuleData, m_markerType) },
	{ nullptr, nullptr, nullptr, 0 }
};
} // namespace

void RadarMarkerClientUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kRadarMarkerFieldParse);
}

RadarMarkerClientUpdate::RadarMarkerClientUpdate(Thing *thing, const RadarMarkerClientUpdateModuleData *data) : DrawableModule(thing, data), m_data(data)
{
}

void RadarMarkerClientUpdate::clientUpdate(Radar &radar)
{
	// OpenBFME: a HUD made again while the game runs has a new radar, which does not know the old one's markers (retail's radar lives as long as its game)
	if (!m_marker || !radar.hasMarker(*m_marker))
	{
		m_marker = radar.createMarker(m_data->m_markerType);
	}
	m_marker->setPosition(*getDrawable()->getPosition());
}

void RadarMarkerClientUpdate::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<RadarMarkerClientUpdateModuleData>("RadarMarkerClientUpdate", MODULETYPE_CLIENT_UPDATE);
	modules.bindModuleProc("RadarMarkerClientUpdate", MODULETYPE_CLIENT_UPDATE,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const RadarMarkerClientUpdateModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("RadarMarkerClientUpdate: the module data is not typed");
			}
			return std::make_unique<RadarMarkerClientUpdate>(thing, typed);
		});
}
