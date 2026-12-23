// OpenBFME. GPL-3.0.
// See GameLogic/Module/SupplyWarehouseCreate.h for target facts (RotWK 2.01) and donor facts (BFME2 1.06 / Zero Hour).

#include "GameLogic/Module/SupplyWarehouseCreate.h"
#include "GameLogic/SnapshotXfer.h"

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/ResourceGatheringManager.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"

#include <memory>
#include <stdexcept>

void SupplyWarehouseCreateModuleData::buildFieldParse(MultiIniFieldParse &)
{
}

void SupplyWarehouseCreate::onCreate()
{
	// BFME2 0x004B8F22 (SupplyWarehouseCreate.cpp)
	Object *obj = getObject();
	if (!obj)
	{
		return;
	}
	PlayerList &players = obj->logic().players();
	for (int i = players.getPlayerCount() - 1; i >= 0; --i)
	{
		if (Player *p = players.getNthPlayer(i))
		{
			p->resourceGatheringManager().addSupplyWarehouse(obj); // RW 0x8FAA31
		}
	}
}

void SupplyWarehouseCreate::crc(StateHasher &hasher) const
{
	BehaviorModule::crc(hasher);
}

void SupplyWarehouseCreate::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	xferBehaviorModule(x);
}

void SupplyWarehouseCreate::registerClass(ModuleFactory &factory)
{
	// RW 0x65AC5D / create RW 0x65086B / createData RW 0x708243
	factory.bindTypedData<SupplyWarehouseCreateModuleData>("SupplyWarehouseCreate", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("SupplyWarehouseCreate", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const SupplyWarehouseCreateModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("SupplyWarehouseCreate: the module data is not typed");
			}
			return std::make_unique<SupplyWarehouseCreate>(thing, typed);
		});
}
