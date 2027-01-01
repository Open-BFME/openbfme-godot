// OpenBFME. GPL-3.0.
// See GameClient/AnimatedParticleSysBoneClientUpdate.h for the target facts.

#include "GameClient/AnimatedParticleSysBoneClientUpdate.h"

#include "Common/Thing/ModuleFactory.h"
#include "GameClient/Drawable.h"

#include <algorithm>
#include <memory>
#include <stdexcept>

void AnimatedParticleSysBoneClientUpdateModuleData::buildFieldParse(MultiIniFieldParse &)
{
	// RW 0x708243: no fields
}

AnimatedParticleSysBoneClientUpdate::AnimatedParticleSysBoneClientUpdate(Thing *thing, const AnimatedParticleSysBoneClientUpdateModuleData *data)
	: DrawableModule(thing, data)
{
}

bool AnimatedParticleSysBoneClientUpdate::on(const Drawable &d)
{
	const auto &modules = d.clientModules();
	return std::any_of(modules.begin(), modules.end(), [](const auto &m) { return dynamic_cast<const AnimatedParticleSysBoneClientUpdate *>(m.get()) != nullptr; });
}

void AnimatedParticleSysBoneClientUpdate::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<AnimatedParticleSysBoneClientUpdateModuleData>("AnimatedParticleSysBoneClientUpdate", MODULETYPE_CLIENT_UPDATE);
	modules.bindModuleProc("AnimatedParticleSysBoneClientUpdate", MODULETYPE_CLIENT_UPDATE,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const AnimatedParticleSysBoneClientUpdateModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("AnimatedParticleSysBoneClientUpdate: the module data is not typed");
			}
			return std::make_unique<AnimatedParticleSysBoneClientUpdate>(thing, typed);
		});
}
