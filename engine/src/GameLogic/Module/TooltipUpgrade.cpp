// OpenBFME. GPL-3.0.
// See GameLogic/Module/TooltipUpgrade.h for target facts (RotWK 2.01) and donor facts (BFME2 1.06).

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/TooltipUpgrade.h"
#include "GameLogic/SnapshotXfer.h"

#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/GameLogic.h"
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

void TooltipUpgrade::upgradeImplementation()
{
	// BFME2 0x004B7A9D (O004B7A9D.cpp): record active DisplayName / Description override for UI readers
	m_appliedFrame = getObject()->logic().getFrame() + 1u;
}

void TooltipUpgrade::processUpgradeRemoval()
{
	// BFME2 0x004B7ADB (O004B7A9D.cpp): clear tooltip string overrides and mark not executed
	m_appliedFrame = 0u;
	setUpgradeExecuted(false);
}

void TooltipUpgrade::crc(StateHasher &h) const
{
	UpgradeModule::crc(h);
	h.addU32(m_appliedFrame);
}

// Saves UpgradeModule::xfer + m_appliedFrame (same layout as ObjectImageUpgrade::xfer).
void TooltipUpgrade::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	UpgradeModule::xfer(x);
	x.xferUnsignedInt(&m_appliedFrame);
}

std::string TooltipUpgrade::lookupField(const Object &obj, bool wantDescription)
{
	std::string best;
	unsigned bestFrame = 0u;
	for (const std::unique_ptr<BehaviorModule> &mod : obj.modules())
	{
		const auto *tu = dynamic_cast<const TooltipUpgrade *>(mod.get());
		if (!tu || tu->m_appliedFrame == 0u)
		{
			continue;
		}
		const std::string &val = wantDescription ? tu->m_data->m_description : tu->m_data->m_displayName;
		if (!val.empty() && tu->m_appliedFrame >= bestFrame)
		{
			bestFrame = tu->m_appliedFrame;
			best = val;
		}
	}
	return best;
}

std::string TooltipUpgrade::displayNameOf(const Object &obj)
{
	return lookupField(obj, false);
}

std::string TooltipUpgrade::descriptionOf(const Object &obj)
{
	return lookupField(obj, true);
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
