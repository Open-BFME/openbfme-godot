// OpenBFME. GPL-3.0.
// BFME2 action reference: 0x004A12B6.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/RepairDockUpdate.h"

#include "Common/INI.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Xfer.h"
#include "GameLogic/Damage.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
const FieldParse kRepairDockFields[] = { { "TimeForFullHeal", INI::parseDurationReal, nullptr, (int)offsetof(RepairDockUpdateModuleData, m_framesForFullHeal) },
	{ nullptr, nullptr, nullptr, 0 } };
}

void RepairDockUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	DockUpdateModuleData::buildFieldParse(p);
	p.add(kRepairDockFields);
}

void RepairDockUpdate::registerClass(ModuleFactory &modules)
{
	static const char kName[] = "RepairDockUpdate";
	modules.bindTypedData<RepairDockUpdateModuleData>(kName, MODULETYPE_BEHAVIOR);
	modules.bindModuleProc(kName, MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const RepairDockUpdateModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("RepairDockUpdate: the module data is not typed");
			}
			return std::make_unique<RepairDockUpdate>(thing, typed);
		});
}

RepairDockUpdate::RepairDockUpdate(Thing *thing, const RepairDockUpdateModuleData *data)
	: DockUpdate(thing, data)
	, m_data(data)
{
}

// RW 0x008A4961..0x008A49CB / BFME2 RVA 0x004A12B6..0x004A131E: both retail binaries check ONLY
// `m_lastRepair == INVALID_ID` (`cmp [esi+0x68], 0; jne`), never comparing against docker->getID(), and clear
// `m_lastRepair = INVALID_ID` only when `health >= maxHealth` (RepairDockUpdate inherits DockUpdate::cancelDock).
bool RepairDockUpdate::action(Object &docker, Object *drone)
{
	BodyModuleInterface *body = docker.getBodyModule();
	if (!body)
	{
		return false;
	}
	if (m_lastRepair == INVALID_ID)
	{
		m_lastRepair = docker.getID();
		m_healthToAddPerFrame = SimMath::divf32(SimMath::subf32(body->getMaxHealth(), body->getHealth()), m_data->m_framesForFullHeal);
	}

	if (body->getHealth() >= body->getMaxHealth())
	{
		m_lastRepair = INVALID_ID;
		return false;
	}

	DamageInfo healing;
	healing.m_input.m_amount = m_healthToAddPerFrame;
	healing.m_input.m_sourceID = getObject()->getID();
	healing.m_input.m_damageType = DAMAGE_HEALING;
	healing.m_input.m_deathType = DEATH_NONE;
	body->attemptHealing(healing);
	if (drone)
	{
		if (BodyModuleInterface *droneBody = drone->getBodyModule())
		{
			healing.m_input.m_amount = droneBody->getMaxHealth();
			droneBody->attemptHealing(healing);
		}
	}
	return true;
}

void RepairDockUpdate::crc(StateHasher &hasher) const
{
	DockUpdate::crc(hasher);
	hasher.addU32(m_lastRepair);
	hasher.addFloat(m_healthToAddPerFrame);
}

// Saves the dock queue and repair target/rate (retail version 1).
void RepairDockUpdate::xfer(Xfer &x)
{
	xferDockUpdate(x);
	XferVersion version{ 1, 1 };
	x.xferVersion(version);
	x.xferObjectID(&m_lastRepair);
	x.xferReal(&m_healthToAddPerFrame);
}
