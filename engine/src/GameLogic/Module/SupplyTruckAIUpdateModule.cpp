// OpenBFME. GPL-3.0.
// See GameLogic/Module/SupplyTruckAIUpdateModule.h for the target facts.

#include "GameLogic/Module/SupplyTruckAIUpdateModule.h"

#include "Common/NumericState.h"
#include "Common/Player.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Xfer.h"
#include "GameLogic/AI/AIXfer.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/RawModuleFields.h"
#include "GameLogic/Module/SupplyWarehouseDockUpdate.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/Module/WorkerAIUpdate.h"
#include "GameLogic/Object/Object.h"

#include <algorithm>

// RW 0x8AA877 (BFME2 0x8A71A1)
SupplyTruckAIUpdate::SupplyTruckAIUpdate(Thing *thing, const ModuleData *data)
	: AIUpdateInterface(thing, data)
{
	const RawModuleFields fields(data, "SupplyTruckAIUpdate");
	m_maxBoxes = fields.integer("MaxBoxes", m_maxBoxes);
	m_centerDelay = fields.duration("SupplyCenterActionDelay", m_centerDelay);
	m_warehouseDelay = fields.duration("SupplyWarehouseActionDelay", m_warehouseDelay);
	m_warehouseScanDistance = fields.real("SupplyWarehouseScanDistance", m_warehouseScanDistance);
	m_harvestTrees = fields.boolean("HarvestTrees", m_harvestTrees);
	m_harvestActivationRange = fields.real("HarvestActivationRange", m_harvestActivationRange);
	m_harvestPreparationTime = fields.duration("HarvestPreparationTime", m_harvestPreparationTime);
	m_harvestActionTime = fields.duration("HarvestActionTime", m_harvestActionTime);
	resetSupplyState();
	getObject()->logic().noteStop(SupplyWarehouseDockUpdate::supplyStatusStopLine());
}

SupplyTruckAIUpdate::~SupplyTruckAIUpdate()
{
	if (m_supplyMachine)
	{
		m_supplyMachine->haltWithoutExit(); // as the worker's (WorkerAIUpdate::~WorkerAIUpdate): its states keep nothing
	}
}

// the state the constructor leaves
void SupplyTruckAIUpdate::resetSupplyState()
{
	m_preferredDock = INVALID_ID;
	m_harvestPosition = Coord3D{ 0.0f, 0.0f, 0.0f };
	m_hasHarvestPosition = false;
	m_numberBoxes = 0;
	m_forceWanting = false;
	m_forceBusy = false;
	m_supplyMachine = WorkerAIUpdate::makeSupplyTruckMachine(*this);
	m_supplyMachine->initDefaultState(); // BUSY
}

// RW 0x8AA129 (BFME2 0x8A6A58): the supply-truck machine, then the AI; the earlier of their wakes. No machine state sleeps, so a truck runs every frame
UpdateSleepTime SupplyTruckAIUpdate::update()
{
	const int state = (int)m_supplyMachine->updateStateMachine();
	const int supplySleep = state > 0 ? state : (int)UPDATE_SLEEP_NONE;
	const UpdateSleepTime aiSleep = AIUpdateInterface::update(); // RW 0x66E58F
	return (UpdateSleepTime)std::min(supplySleep, (int)aiSleep);
}

// RW 0x8AA55F (BFME2 0x8A6E8E)
bool SupplyTruckAIUpdate::loseOneBox()
{
	if (m_numberBoxes == 0)
	{
		return false;
	}
	--m_numberBoxes;
	return true;
}

// RW 0x8AA597 (BFME2 0x8A6EC6): no look for the next warehouse at the last box, and no SuppliesDepletedVoice (the worker's, RW 0x8AD334)
bool SupplyTruckAIUpdate::gainOneBox(int)
{
	if (m_numberBoxes >= m_maxBoxes)
	{
		return false;
	}
	++m_numberBoxes;
	return true;
}

// RW 0x8AA152 (BFME2 0x8A6A81): harvesting counts for a truck, not for a worker (RW 0x8ACCED)
bool SupplyTruckAIUpdate::isCurrentlyFerryingSupplies() const
{
	const int s = supplyTruckState();
	return s == WorkerAIUpdate::ST_WANTING || s == WorkerAIUpdate::ST_DOCKING || s == WorkerAIUpdate::ST_HARVESTING;
}

// RW 0x8AA690 (BFME2 0x8A6FBF): twice as far for a computer player (x87 fadd st, st)
float SupplyTruckAIUpdate::getWarehouseScanDistance() const
{
	const Player *p = getObject()->getControllingPlayer();
	if (p && p->getPlayerType() == PLAYER_COMPUTER)
	{
		return NumericState::fstpDword(NumericState::pc24AddW((double)m_warehouseScanDistance, (double)m_warehouseScanDistance));
	}
	return m_warehouseScanDistance;
}

// RW 0x8AA5DB (BFME2 0x8A6F0A)
unsigned SupplyTruckAIUpdate::getActionDelayForDock(const Object *dock) const
{
	if (!dock)
	{
		return 0;
	}
	if (dock->findModule("SupplyWarehouseDockUpdate"))
	{
		return m_warehouseDelay;
	}
	return dock->findModule("SupplyCenterDockUpdate") ? m_centerDelay : 0;
}

// RW 0x8AA186 (BFME2 0x8A6AB5) privateIdle: a player's stop order keeps the truck from going back to work on its own (the machine's BUSY state)
void SupplyTruckAIUpdate::commandAccepted(CommandSourceType source, int command, Object *target)
{
	if (command == kCommandIdle && source == CMD_FROM_PLAYER)
	{
		m_forceBusy = true;
	}
	AIUpdateInterface::commandAccepted(source, command, target);
}

// RW 0x8AA1D7 (BFME2 0x8A6B06)
void SupplyTruckAIUpdate::privateHarvest(const Coord3D &pos, CommandSourceType source)
{
	AIUpdateInterface::privateHarvest(pos, source);
	if (source == CMD_FROM_PLAYER)
	{
		m_harvestPosition = pos;
		m_hasHarvestPosition = true;
	}
}

// RW 0x8AA1AC (BFME2 0x8A6ADB)
void SupplyTruckAIUpdate::privateDock(Object *dock, CommandSourceType source)
{
	AIUpdateInterface::privateDock(dock, source);
	if (source == CMD_FROM_PLAYER && dock)
	{
		m_preferredDock = dock->getID();
	}
}

void SupplyTruckAIUpdate::crc(StateHasher &h) const
{
	AIUpdateInterface::crc(h);
	h.addI32(m_numberBoxes);
	h.addU32(m_preferredDock);
	h.addFloat(m_harvestPosition.x);
	h.addFloat(m_harvestPosition.y);
	h.addFloat(m_harvestPosition.z);
	h.addBool(m_hasHarvestPosition);
	h.addBool(m_forceWanting);
	h.addBool(m_forceBusy);
	m_supplyMachine->crc(h);
}

// Version 1 is what the class wrote while it ran as the base AI: AIUpdateInterface's block. Its AI state (xferAIStateBody, loaded after the objects) is then
// AIUpdateInterface's too
void SupplyTruckAIUpdate::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		xferUpdateModule(x);
	}
	else
	{
		AIUpdateInterface::xfer(x);
	}
	if (x.isLoading())
	{
		m_loadedBaseState = v.current < 2;
	}
}

// RW 0x8AA20B (BFME2 0x8A6B3A) in its order: the machine, the preferred dock, the harvest position and its flag, the boxes, force wanting, force busy
void SupplyTruckAIUpdate::xferAIStateBody(Xfer &x)
{
	const bool loading = x.isLoading();
	if (m_loadedBaseState && loading)
	{
		m_loadedBaseState = false; // first: a load that fails is undone from this class's own block (AIXfer::transaction)
		AIUpdateInterface::xferAIStateBody(x);
		resetSupplyState();
		setWakeFrame(getObject(), UPDATE_SLEEP_NONE); // an idle base AI sleeps, this class never does
		return;
	}
	AIUpdateInterface::xferAIStateBody(x);
	XferVersion v{ 1, 1 };
	x.xferVersion(v);
	std::unique_ptr<AIStateMachine> loaded; // made and loaded complete, then attached
	if (loading)
	{
		loaded = WorkerAIUpdate::makeSupplyTruckMachine(*this);
		loaded->xfer(x);
	}
	else
	{
		m_supplyMachine->xfer(x);
	}
	AIXfer::objectId(x, m_preferredDock, "supply truck ai: the preferred dock");
	AIXfer::coord(x, m_harvestPosition);
	x.xferBool(&m_hasHarvestPosition);
	x.xferInt(&m_numberBoxes);
	x.xferBool(&m_forceWanting);
	x.xferBool(&m_forceBusy);
	if (loading)
	{
		AIXfer::inRange(m_numberBoxes, 0, std::max(0, m_maxBoxes), "supply truck ai: the boxes");
		m_supplyMachine->haltWithoutExit();
		m_supplyMachine = std::move(loaded);
	}
}

void SupplyTruckAIUpdate::registerClass(ModuleFactory &modules)
{
	modules.bindModuleProc("SupplyTruckAIUpdate", MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &info) -> std::unique_ptr<Module> {
		if (!thing->asObject() || !thing->asObject()->logic().aiWorld()) // as AIUpdateInterface::registerClasses
		{
			return makeUnportedModule(thing, data, info.name, info.type, info.interfaceMask);
		}
		return std::make_unique<SupplyTruckAIUpdate>(thing, data);
	});
}
