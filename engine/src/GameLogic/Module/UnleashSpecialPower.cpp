// OpenBFME. GPL-3.0.
// See GameLogic/Module/UnleashSpecialPower.h for sources, donor facts, and inference notes.

#include "GameLogic/Module/UnleashSpecialPower.h"

#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/SlaveWatcherBehavior.h"
#include "GameLogic/Module/SlavedUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SnapshotXfer.h"

#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>

void UnleashSpecialPowerModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	SpecialAbilityUpdateModuleData::buildFieldParse(p);
}

UnleashSpecialPower::UnleashSpecialPower(Thing *thing, const UnleashSpecialPowerModuleData *data)
	: SpecialAbilityUpdate(thing, data)
{
}

bool UnleashSpecialPower::allowsSpecialPowerUse() const
{
	const Object *owner = getObject();
	if (!owner)
	{
		return false;
	}
	const SlaveWatcherBehavior *watcher = SlaveWatcherBehavior::of(*owner);
	if (!watcher)
	{
		return false;
	}
	const Object *watched = owner->logic().findObjectByID(watcher->getSlaveID());
	if (!watched || watched->isEffectivelyDead())
	{
		return false;
	}
	for (const std::unique_ptr<BehaviorModule> &m : watched->modules())
	{
		if (const SlavedUpdateInterface *slaved = dynamic_cast<const SlavedUpdateInterface *>(m.get()))
		{
			if (slaved->selfTaskFlag())
			{
				return false;
			}
		}
	}
	return true;
}

void UnleashSpecialPower::triggerAbilityEffect()
{
	SpecialAbilityUpdate::triggerAbilityEffect();
	Object *owner = getObject();
	if (!owner)
	{
		return;
	}
	const SlaveWatcherBehavior *watcher = SlaveWatcherBehavior::of(*owner);
	if (!watcher)
	{
		return;
	}
	Object *watched = owner->logic().findObjectByID(watcher->getSlaveID());
	if (!watched)
	{
		return;
	}
	for (const std::unique_ptr<BehaviorModule> &m : watched->modules())
	{
		if (SlavedUpdateInterface *slaved = dynamic_cast<SlavedUpdateInterface *>(m.get()))
		{
			slaved->setSelfTaskFlag();
			if (AIUpdateInterface *ai = watched->getAIUpdateInterface())
			{
				ai->aiHunt(CMD_FROM_AI);
			}
		}
	}
}

void UnleashSpecialPower::crc(StateHasher &h) const
{
	SpecialAbilityUpdate::crc(h);
}

void UnleashSpecialPower::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		xferUpdateModule(x);
		std::uint32_t legacyCalls = 0;
		x.xferUnsignedInt(&legacyCalls);
		m_triggerCount = 0;
		m_packFramesLeft = 0;
		m_effectExpiry = 0;
		m_packingState = 0;
		m_prepFrames = 0;
		m_targetID = INVALID_ID;
		m_targetPos = Coord3D{};
		m_lastTargetPos = Coord3D{};
		m_extra = 0;
		m_persistentLeft = 0;
		m_options = 0;
		m_captureAccumulator = 0.0f;
		m_active = false;
		m_approachCounter = 0;
		m_keepActive = false;
		m_noTarget = false;
		m_facingIssued = false;
		m_facingDone = false;
		m_withinRange = false;
		m_chargeSpeed = false;
		m_chargeMove = false;
		m_customAnimFrame = 0;
		m_abilitiesTriggered = 0;
		m_captures = 0;
		m_unported = 0;
		m_activeLoopHeld = false;
		return;
	}
	SpecialAbilityUpdate::xfer(x);
}

void UnleashSpecialPower::registerClass(ModuleFactory &modules)
{
	static const char kName[] = "UnleashSpecialPower"; // registration RW 0x65AA48
	modules.bindTypedData<UnleashSpecialPowerModuleData>(kName, MODULETYPE_BEHAVIOR);
	modules.bindModuleProc(kName, MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
		const UnleashSpecialPowerModuleData *typed = dynamic_cast<const UnleashSpecialPowerModuleData *>(data);
		if (!typed)
		{
			throw std::logic_error(std::string(kName) + ": the module data is not typed");
		}
		return std::make_unique<UnleashSpecialPower>(thing, typed);
	});
}
