// OpenBFME. GPL-3.0.
// BFME2 module factory/data procedures 0x0024ED27 / 0x0025616B; state transfer 0x004A3FAA; update 0x004A40DB.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/HijackerUpdate.h"

#include "Common/INI.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/Xfer.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/AI/AIPathfindHost.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object/Object.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
const FieldParse kHijackerFields[] = {
	{ "AttachToTargetBone", INI::parseAsciiString, nullptr, (int)offsetof(HijackerUpdateModuleData, m_attachToBone) },
	{ "ParachuteName", INI::parseAsciiString, nullptr, (int)offsetof(HijackerUpdateModuleData, m_parachuteName) },
	{ nullptr, nullptr, nullptr, 0 }
};
}

void HijackerUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kHijackerFields);
}

void HijackerUpdate::registerClass(ModuleFactory &modules)
{
	static const char kName[] = "HijackerUpdate";
	modules.bindTypedData<HijackerUpdateModuleData>(kName, MODULETYPE_BEHAVIOR);
	modules.bindModuleProc(kName, MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const HijackerUpdateModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("HijackerUpdate: the module data is not typed");
			}
			return std::make_unique<HijackerUpdate>(thing, typed);
		});
}

HijackerUpdate::HijackerUpdate(Thing *thing, const HijackerUpdateModuleData *data)
	: UpdateModule(thing, data)
	, m_data(data)
{
	getObject()->logic().noteStop("[S-7792] HijackerUpdate: hijack command/target wiring and world-manager re-registration after the hijacked vehicle is destroyed are not represented by the object runtime (BFME2 0x004A40DB)");
}

std::string HijackerUpdate::stopLine()
{
	return "[S-7792] HijackerUpdate: hijack command/target wiring and world-manager re-registration after the hijacked vehicle is destroyed are not represented by the object runtime (BFME2 0x004A40DB)";
}

void HijackerUpdate::setTargetObject(const Object *object)
{
	m_targetID = object ? object->getID() : INVALID_ID;
}

UpdateSleepTime HijackerUpdate::update()
{
	if (!m_update)
	{
		return UPDATE_SLEEP_NONE;
	}

	Object *obj = getObject();
	GameLogic &logic = obj->logic();
	if (!m_isInVehicle)
	{
		m_wasTargetAirborne = false;
		return UPDATE_SLEEP_NONE;
	}

	Object *target = m_targetID == INVALID_ID ? nullptr : logic.findObjectByID(m_targetID);
	if (target)
	{
		obj->setPosition(target->getPosition());
		AIUpdateInterface *targetAI = target->getAIUpdateInterface();
		m_wasTargetAirborne = targetAI && targetAI->adapter().isSignificantlyAboveTerrain();
		m_ejectPosition = *target->getPosition();
		return UPDATE_SLEEP_NONE;
	}

	obj->setDrawableHidden(false);
	obj->setStatus(CombatNames::status("NO_COLLISIONS"), false);
	obj->maskObject(false);
	obj->setStatus(CombatNames::status("UNSELECTABLE"), false);
	if (AIUpdateInterface *ai = obj->getAIUpdateInterface())
	{
		ai->aiIdle(CMD_FROM_AI);
	}

	if (m_wasTargetAirborne && !m_data->m_parachuteName.empty())
	{
		const ThingTemplate *parachute = logic.things().findTemplate(m_data->m_parachuteName);
		if (!parachute)
		{
			logic.reportError("HijackerUpdate: ParachuteName '" + m_data->m_parachuteName + "' is unknown");
		}
		else if (Object *container = logic.newObject(parachute, obj->getTeam(), ObjectStatusMaskType{}))
		{
			container->setPosition(&m_ejectPosition);
			if (ContainModuleInterface *contain = container->getContain(); contain && contain->isValidContainerFor(*obj, true, false))
			{
				contain->addToContain(obj);
			}
		}
		else
		{
			logic.reportError("HijackerUpdate: failed to create parachute container '" + m_data->m_parachuteName + "'");
		}
	}

	setTargetObject(nullptr);
	m_isInVehicle = false;
	m_update = false;
	m_wasTargetAirborne = false;
	return UPDATE_SLEEP_NONE;
}

void HijackerUpdate::crc(StateHasher &hasher) const
{
	UpdateModule::crc(hasher);
	hasher.addU32(m_targetID);
	hasher.addFloat(m_ejectPosition.x);
	hasher.addFloat(m_ejectPosition.y);
	hasher.addFloat(m_ejectPosition.z);
	hasher.addBool(m_update);
	hasher.addBool(m_isInVehicle);
	hasher.addBool(m_wasTargetAirborne);
}

// Saves the target id, ejection position, update/vehicle state and prior airborne state after the base update scheduler record.
void HijackerUpdate::xfer(Xfer &x)
{
	xferUpdateModule(x);
	XferVersion version{ 1, 1 };
	x.xferVersion(version);
	x.xferObjectID(&m_targetID);
	x.xferReal(&m_ejectPosition.x);
	x.xferReal(&m_ejectPosition.y);
	x.xferReal(&m_ejectPosition.z);
	x.xferBool(&m_update);
	x.xferBool(&m_isInVehicle);
	x.xferBool(&m_wasTargetAirborne);
}
