// OpenBFME. GPL-3.0.
// See GameLogic/Module/TooltipUpgrade.h for target facts (RotWK 2.01) and donor facts (BFME2 1.06).

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/TooltipUpgrade.h"
#include "GameLogic/SnapshotXfer.h"

#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/Object/Object.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
#define TU_OFF(m) (int)offsetof(TooltipUpgradeModuleData, m)
// RW 0xC6F898 (DisplayName +0x138, Description +0x13C, both RW 0x42EE5E parseAsciiString)
const FieldParse kTooltipUpgrade[] = {
	{ "DisplayName", INI::parseAsciiString, nullptr, TU_OFF(m_displayName) },
	{ "Description", INI::parseAsciiString, nullptr, TU_OFF(m_description) },
	{ nullptr, nullptr, nullptr, 0 },
};
#undef TU_OFF
} // namespace

void TooltipUpgradeModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	buildBaseFieldParse(p);
	p.add(kTooltipUpgrade);
}

void TooltipUpgrade::clearSiblingOwnership(Object &obj)
{
	for (const std::unique_ptr<BehaviorModule> &mod : obj.modules())
	{
		if (auto *tu = dynamic_cast<TooltipUpgrade *>(mod.get()))
		{
			tu->m_ownsOverride = false;
		}
	}
}

void TooltipUpgrade::upgradeImplementation()
{
	// BFME2 0x004B7A9D (O004B7A9D.cpp): sets the single display name and description overrides on the object
	Object *obj = getObject();
	clearSiblingOwnership(*obj);
	m_ownsOverride = true;
	obj->setTooltipOverrides(m_data->m_displayName, m_data->m_description);
}

void TooltipUpgrade::processUpgradeRemoval()
{
	// BFME2 0x004B7ADB (O004B7A9D.cpp): clears tooltip overrides only when isAlreadyUpgraded(),
	// preserving the retail quirk where Object::removeUpgrade clears executed first via resetUpgrade.
	if (!isAlreadyUpgraded())
	{
		return;
	}
	Object *obj = getObject();
	clearSiblingOwnership(*obj);
	obj->clearTooltipOverrides();
	setUpgradeExecuted(false);
}

// Version 2 is the ported layout (UpgradeModule::xfer + m_ownsOverride so save/load restores the exact
// single active override regardless of module-list order).
// Version 1 is the pre-port UnportedBehaviorModule shell (BehaviorModule block only): loaded un-executed, then finishShellLoad runs a held upgrade.
void TooltipUpgrade::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		xferBehaviorModule(x);
		m_ownsOverride = false;
		loadedFromShell();
		return;
	}
	UpgradeModule::xfer(x);
	x.xferBool(&m_ownsOverride);
	if (x.isLoading() && m_ownsOverride)
	{
		getObject()->setTooltipOverrides(m_data->m_displayName, m_data->m_description);
	}
}

std::string TooltipUpgrade::displayNameOf(const Object &obj)
{
	return obj.tooltipDisplayNameOverride();
}

std::string TooltipUpgrade::descriptionOf(const Object &obj)
{
	return obj.tooltipDescriptionOverride();
}

void TooltipUpgrade::registerClass(ModuleFactory &factory)
{
	// RW 0x65A7F2 / create RW 0x6504C2 / createData RW 0x655697
	factory.bindTypedData<TooltipUpgradeModuleData>("TooltipUpgrade", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("TooltipUpgrade", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const TooltipUpgradeModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("TooltipUpgrade: the module data is not typed");
			}
			return std::make_unique<TooltipUpgrade>(thing, typed);
		});
}
