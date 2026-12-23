// OpenBFME. GPL-3.0.
// Unit tests for SupplyWarehouseCreate (RotWK RW 0x65AC5D; BFME2 0x004B8F22).

#include "doctest.h"

#include "CombatTestUtil.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/ResourceGatheringManager.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/SupplyWarehouseCreate.h"
#include "GameLogic/Object/Object.h"

#include <algorithm>

namespace
{
const char *kWarehouseIni = R"(
Object TestSupplyWarehouse
  KindOf = PRELOAD SELECTABLE IMMOBILE STRUCTURE
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 500
  End
  Behavior = SupplyWarehouseCreate ModuleTag_SWCreate
  End
End
)";

SupplyWarehouseCreate *findWarehouseCreate(Object &obj)
{
	for (const std::unique_ptr<BehaviorModule> &m : obj.modules())
	{
		if (auto *c = dynamic_cast<SupplyWarehouseCreate *>(m.get()))
		{
			return c;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("SupplyWarehouseCreate: onCreate registers warehouse in every player's ResourceGatheringManager")
{
	combattest::CombatWorld world("");
	const std::string err = world.w.load(kWarehouseIni, INI_LOAD_OVERWRITE, "supply_warehouse_create.ini");
	REQUIRE_MESSAGE(err.empty(), err);

	Object *warehouse = world.unit("TestSupplyWarehouse", 'N', 100.0f, 100.0f);
	REQUIRE(warehouse != nullptr);
	const ObjectID wid = warehouse->getID();

	PlayerList &players = world.logic->players();
	REQUIRE(players.getPlayerCount() == 3);
	for (int i = 0; i < players.getPlayerCount(); ++i)
	{
		Player *p = players.getNthPlayer(i);
		REQUIRE(p != nullptr);
		const auto &list = p->resourceGatheringManager().supplyWarehouses();
		CHECK(std::find(list.begin(), list.end(), wid) != list.end());
	}
}

TEST_CASE("SupplyWarehouseCreate: xfer and crc round-trip cleanly")
{
	combattest::CombatWorld world("");
	const std::string err = world.w.load(kWarehouseIni, INI_LOAD_OVERWRITE, "supply_warehouse_create.ini");
	REQUIRE_MESSAGE(err.empty(), err);

	Object *warehouse = world.unit("TestSupplyWarehouse", 'N', 100.0f, 100.0f);
	REQUIRE(warehouse != nullptr);
	SupplyWarehouseCreate *mod = findWarehouseCreate(*warehouse);
	REQUIRE(mod != nullptr);

	StateHasher before;
	mod->crc(before);

	XferSave saved;
	mod->xfer(saved);

	XferLoad loader(saved.data());
	CHECK_NOTHROW(mod->xfer(loader));
	CHECK(loader.atEnd());

	StateHasher after;
	mod->crc(after);
	CHECK(after.value() == before.value());
}
