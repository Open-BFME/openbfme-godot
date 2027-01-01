// OpenBFME. GPL-3.0.
// OpenContain field table: RW 0xC59F30 / BFME2 0xC438B0.

#include "GameLogic/Module/OpenContainBehaviorModule.h"

#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/Module/TransportContainBehavior.h"

#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

void OpenContainBehaviorModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	OpenContainModuleData::buildFieldParse(p, (unsigned)offsetof(OpenContainBehaviorModuleData, m_open));
	p.add(DieMuxContainFieldParse(), (unsigned)offsetof(OpenContainBehaviorModuleData, m_dieMux));
}

void OpenContain::registerClass(ModuleFactory &modules)
{
	static const char kName[] = "OpenContain";
	modules.bindTypedData<OpenContainBehaviorModuleData>(kName, MODULETYPE_BEHAVIOR);
	modules.bindModuleProc(kName, MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const OpenContainBehaviorModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error(std::string("OpenContain: module data is not typed (OpenContainBehaviorModuleData)"));
			}
			return std::make_unique<OpenContain>(thing, data, typed->m_open, typed->m_dieMux);
		});
}
