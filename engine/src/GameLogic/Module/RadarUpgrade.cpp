// OpenBFME. GPL-3.0.
// See GameLogic/Module/RadarUpgrade.h.

#include "GameLogic/Module/RadarUpgrade.h"

#include "Common/Audio/AudioRequests.h"
#include "Common/Player.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SnapshotXfer.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

namespace
{
const char *const kStopRadarUpdate =
	"[S-7783] RadarUpgrade (RW 0x8B8A1D): the player has the radar, but the object's RadarUpdate module is not ported: its dish does not extend (RW 0x8A43DB)";

// RW 0xC6E4C0 / BFME2 0x008578D0
const FieldParse kRadarUpgradeFieldParse[] = {
	{ "DisableProof", INI::parseBool, nullptr, (int)offsetof(RadarUpgradeModuleData, m_isDisableProof) },
	{ nullptr, nullptr, nullptr, 0 }
};

bool isDisabled(const Object &obj)
{
	return obj.getDisabledMask() != DISABLEDMASK_NONE;
}
} // namespace

void RadarUpgradeModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	buildBaseFieldParse(p);
	p.add(kRadarUpgradeFieldParse);
}

RadarUpgrade::RadarUpgrade(Thing *thing, const RadarUpgradeModuleData *data)
	: UpgradeModule(thing, data)
	, m_data(data)
{
}

void RadarUpgrade::changeRadar(Player *player, bool add)
{
	if (!player)
	{
		return;
	}
	const bool edge = add ? player->addRadar(m_data->m_isDisableProof) : player->removeRadar(m_data->m_isDisableProof);
	const GameLogic &logic = getObject()->logic();
	if (edge && !player->isDefeated() && logic.isInUpdate() && logic.getFrame() > 0) // RW 0x6AAA6D
	{
		AudioApi::playMiscSoundForPlayer(add ? "RadarNotifyOnlineSound" : "RadarNotifyOfflineSound", player->getPlayerIndex());
	}
}

void RadarUpgrade::upgradeImplementation()
{
	Object *obj = getObject();
	changeRadar(obj->getControllingPlayer(), true);
	if (obj->findModule("RadarUpdate"))
	{
		obj->logic().noteStop(kStopRadarUpdate);
	}
}

void RadarUpgrade::onDelete()
{
	if (isAlreadyUpgraded() && !isDisabled(*getObject()))
	{
		changeRadar(getObject()->getControllingPlayer(), false);
		setUpgradeExecuted(false);
	}
}

void RadarUpgrade::onCapture(Player *oldOwner, Player *newOwner)
{
	if (!isAlreadyUpgraded() || isDisabled(*getObject()))
	{
		return;
	}
	if (oldOwner)
	{
		changeRadar(oldOwner, false);
		setUpgradeExecuted(false);
	}
	if (newOwner)
	{
		changeRadar(newOwner, true);
		setUpgradeExecuted(true);
	}
}

void RadarUpgrade::onDisabledEdge(Object &obj, bool disabled)
{
	RadarUpgrade *radar = dynamic_cast<RadarUpgrade *>(obj.findModule("RadarUpgrade")); // RW 0x68BDA5: the first one
	if (radar && radar->isAlreadyUpgraded())
	{
		radar->changeRadar(obj.getControllingPlayer(), !disabled);
	}
}

// Saved: UpgradeModule's executed flag; the class has no field of its own (the player saves its radar counts). Version 1 is the block of the unported shell: not
// executed, then a held upgrade runs.
void RadarUpgrade::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		xferBehaviorModule(x);
		loadedFromShell();
		return;
	}
	UpgradeModule::xfer(x);
}

void RadarUpgrade::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<RadarUpgradeModuleData>("RadarUpgrade", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("RadarUpgrade", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const RadarUpgradeModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("RadarUpgrade: the module data is not typed");
			}
			return std::make_unique<RadarUpgrade>(thing, typed);
		});
}
