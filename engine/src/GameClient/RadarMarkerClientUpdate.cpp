// OpenBFME. GPL-3.0.
// See GameClient/RadarMarkerClientUpdate.h.
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameClient/RadarMarkerClientUpdate.h"

#include "Common/INI.h"
#include "Common/Thing/ModuleFactory.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
const FieldParse kFields[] = { // RW 0xC759C8
	{ "MarkerType", INI::parseAsciiString, nullptr, (int)offsetof(RadarMarkerClientUpdateModuleData, m_markerType) },
	{ nullptr, nullptr, nullptr, 0 }
};
} // namespace

void RadarMarkerClientUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kFields);
}

RadarMarkerClientUpdate::RadarMarkerClientUpdate(Thing *thing, const RadarMarkerClientUpdateModuleData *data)
	: DrawableModule(thing, data)
	, m_data(data)
{
}

void RadarMarkerClientUpdate::registerClass(ModuleFactory &modules)
{
	static const char kName[] = "RadarMarkerClientUpdate"; // registration RW 0x65BAAD
	modules.bindTypedData<RadarMarkerClientUpdateModuleData>(kName, MODULETYPE_CLIENT_UPDATE);
	modules.bindModuleProc(kName, MODULETYPE_CLIENT_UPDATE,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const RadarMarkerClientUpdateModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error(std::string(kName) + ": the module data is not typed");
			}
			return std::make_unique<RadarMarkerClientUpdate>(thing, typed);
		});
}
