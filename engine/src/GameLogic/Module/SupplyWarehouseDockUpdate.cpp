// OpenBFME. GPL-3.0.
// See GameLogic/Module/SupplyWarehouseDockUpdate.h for the target facts.

#include "GameLogic/Module/SupplyWarehouseDockUpdate.h"

#include "Common/NumericState.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/Xfer.h"
#include "GameLogic/Combat/CombatQueries.h"
#include "GameLogic/Damage.h"
#include "GameLogic/Economy.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/SupplyTruckAIUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

namespace
{
#define WD_OFF(member) (int)offsetof(SupplyWarehouseDockUpdateModuleData, member)
// RW 0xC6A15C
const FieldParse kWarehouseDockFieldParse[] = {
	{ "StartingBoxes", INI::parseInt, nullptr, WD_OFF(m_startingBoxes) },
	{ "DeleteWhenEmpty", INI::parseBool, nullptr, WD_OFF(m_deleteWhenEmpty) },
	{ nullptr, nullptr, nullptr, 0 }
};
#undef WD_OFF

SupplyTruckAIInterface *supplyInterfaceOf(Object &docker)
{
	AIUpdateInterface *ai = docker.getAIUpdateInterface();
	return ai ? ai->getSupplyTruckAIInterface() : nullptr; // AI vslot 0x17C
}
} // namespace

void SupplyWarehouseDockUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	DockUpdateModuleData::buildFieldParse(p); // the base table first
	p.add(kWarehouseDockFieldParse);
}

std::string SupplyWarehouseDockUpdate::supplyStatusStopLine()
{
	return "[S-7801] the supply boxes shown on a supply warehouse or a supply truck (Drawable::updateDrawableSupplyStatus, RW 0x671948 / BFME2 0x67164E) are not drawn: "
		   "W3DSupplyDraw is not ported; the boxes themselves are counted as in retail";
}

// RW 0x8AB4C0 (BFME2 0x8A7DEA)
SupplyWarehouseDockUpdate::SupplyWarehouseDockUpdate(Thing *thing, const SupplyWarehouseDockUpdateModuleData *data)
	: DockUpdate(thing, data)
	, m_data(data)
	, m_boxesStored(data->m_startingBoxes)
{
	if (Object *obj = getObject())
	{
		obj->logic().noteStop(supplyStatusStopLine());
	}
}

// OpenBFME: retail's dock never sleeps (RW 0x991F8A), so this only acts on a warehouse loaded from a save made before the module was ported: that save's
// shell sleeps for good, and the dock would never let the waiting docker in
bool SupplyWarehouseDockUpdate::reserveApproachPosition(Object &docker, Coord3D *pos, int *index)
{
	if (getWakeFrame() >= (UnsignedInt)UPDATE_SLEEP_FOREVER)
	{
		setWakeFrame(getObject(), UPDATE_SLEEP_NONE);
	}
	return DockUpdate::reserveApproachPosition(docker, pos, index);
}

// RW 0x8AB53D (BFME2 0x8A7E67)
bool SupplyWarehouseDockUpdate::action(Object &docker, Object *)
{
	if (m_boxesStored == 0)
	{
		return false;
	}
	Object *dock = getObject();
	GameLogic &logic = dock->logic();

	// a docker farther from the warehouse's edge than its own bounding circle's diameter is nudged and gets nothing this time (RW 0x8AB557 .. 0x8AB5DF)
	const float radius = CombatQueries::boundingCircleRadius(docker);
	const float closeEnough = SimMath::fstpDword(SimMath::pc24AddW((double)radius, (double)radius));
	const double closeEnoughSqr = SimMath::pc24MulW((double)closeEnough, (double)closeEnough);
	const float distSqr = CombatQueries::edgeDistanceSquared2D(docker, *docker.getPosition(), *dock, *dock->getPosition()); // RW 0x66352C
	if ((double)distSqr > closeEnoughSqr)
	{
		Coord3D pos = *docker.getPosition();
		pos.x = SimMath::sseAdd(SimMath::sseFromInt32(logic.random().getValue(-4, 4, "SupplyWarehouseDockUpdate.cpp", 0x57)), pos.x);
		pos.y = SimMath::sseAdd(SimMath::sseFromInt32(logic.random().getValue(-4, 4, "SupplyWarehouseDockUpdate.cpp", 0x58)), pos.y);
		docker.setPosition(&pos); // RW 0x70C201
		return false;
	}

	--m_boxesStored;
	SupplyTruckAIInterface *sup = supplyInterfaceOf(docker);
	if (!sup || !sup->gainOneBox(m_boxesStored))
	{
		++m_boxesStored; // refused (a full docker, or one that carries no supplies)
		return false;
	}
	if (m_boxesStored == 0 && m_data->m_deleteWhenEmpty)
	{
		logic.destroyObject(dock); // RW 0x62BBAB
		return false;
	}
	return true;
}

// RW 0x8AB64E (BFME2 0x8A7F78): (int)ceil(cash / GlobalData::m_baseValuePerSupplyBox), the quotient at the x87's 24-bit precision (fild, fidiv)
void SupplyWarehouseDockUpdate::setCashValue(int cashValue)
{
	GameLogic &logic = getObject()->logic();
	const int perBox = logic.economy().settings().valuePerSupplyBox; // GlobalData + 0xA5C
	if (perBox == 0)
	{
		// retail's quotient is an infinity, which its float to int conversion turns into INT_MIN boxes
		logic.reportError("SupplyWarehouseDockUpdate: '" + getObject()->getTemplate()->getName() + "' cannot hold a value of " + std::to_string(cashValue) +
			": GameData ValuePerSupplyBox is 0");
		return;
	}
	m_boxesStored = (int)SimMath::ftol2Low32(SimMath::ceilD(SimMath::pc24DivW((double)cashValue, (double)perBox)));
}

// RW 0x8AB6E3 (BFME2 0x8A800D)
void SupplyWarehouseDockUpdate::setDockCrippled(bool setting)
{
	if (setting && activeDocker() != INVALID_ID)
	{
		if (Object *docker = getObject()->logic().findObjectByID(activeDocker()))
		{
			if (dockerInside())
			{
				if (!usesAirborneLocomotor(*docker)) // RW 0x68BEED
				{
					docker->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL); // RW 0x698EC3(8, 0): crushed inside
				}
			}
			else if (SupplyTruckAIInterface *sup = supplyInterfaceOf(*docker))
			{
				docker->getAIUpdateInterface()->aiIdle(CMD_FROM_AI); // RW 0x5E821A(2)
				sup->setForceWantingState(true);                    // it looks for another warehouse
			}
		}
	}
	DockUpdate::setDockCrippled(setting); // RW 0x991727
}

void SupplyWarehouseDockUpdate::crc(StateHasher &hasher) const
{
	DockUpdate::crc(hasher);
	hasher.addI32(m_boxesStored);
}

// RW 0x8AB451 (BFME2 0x8A7D7B): the dock's state, then the boxes. Version 2 is that layout; version 1 the shell this module was before its port
// (UpdateModule and its update count), which gets the constructor's state. The boxes are not checked: StartingBoxes and the script action
// WAREHOUSE_SET_VALUE may give any number, a negative one included
void SupplyWarehouseDockUpdate::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		xferUpdateModule(x);
		std::uint32_t shellCalls = 0; // UnportedUpdateModule::m_calls
		x.xferUnsignedInt(&shellCalls);
		resetDockState();
		m_boxesStored = m_data->m_startingBoxes;
		return;
	}
	xferDockUpdate(x);
	x.xferInt(&m_boxesStored);
}

// RW 0x659BCE
void SupplyWarehouseDockUpdate::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<SupplyWarehouseDockUpdateModuleData>("SupplyWarehouseDockUpdate", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("SupplyWarehouseDockUpdate", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const SupplyWarehouseDockUpdateModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("SupplyWarehouseDockUpdate: the module data is not typed");
			}
			return std::make_unique<SupplyWarehouseDockUpdate>(thing, typed);
		});
}
