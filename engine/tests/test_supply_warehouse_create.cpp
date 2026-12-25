// OpenBFME. GPL-3.0.
// Unit tests for SupplyWarehouseCreate (RotWK RW 0x65AC5D; onCreate RW 0x8BD063, BFME2 0x8B8F22).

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

#include <list>
#include <vector>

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
		CHECK(list == std::list<ObjectID>{ wid });
	}
}

TEST_CASE("SupplyWarehouseCreate: the create module's flag is hashed and saved (RW 0x8BD56C)")
{
	combattest::CombatWorld world("");
	const std::string err = world.w.load(kWarehouseIni, INI_LOAD_OVERWRITE, "supply_warehouse_create.ini");
	REQUIRE_MESSAGE(err.empty(), err);

	const SupplyWarehouseCreate *created = [&] {
		Object *warehouse = world.unit("TestSupplyWarehouse", 'N', 100.0f, 100.0f);
		REQUIRE(warehouse != nullptr);
		return findWarehouseCreate(*warehouse);
	}();
	REQUIRE(created != nullptr);
	Object *owner = world.unit("TestSupplyWarehouse", 'N', 200.0f, 100.0f);
	REQUIRE(owner != nullptr);
	const auto hashOf = [](const SupplyWarehouseCreate &m) {
		StateHasher h;
		m.crc(h);
		return h.value();
	};

	// two modules built apart from the objects' own, so that neither has met onBuildComplete
	const auto *moduleData = static_cast<const SupplyWarehouseCreateModuleData *>(created->getModuleData());
	SupplyWarehouseCreate built(owner, moduleData), fresh(owner, moduleData);
	const auto pending = hashOf(fresh);
	CHECK(hashOf(built) == pending);
	built.onBuildComplete(); // RW 0x6507E3
	const auto complete = hashOf(built);
	CHECK(complete != pending);

	XferSave saved;
	built.xfer(saved);
	XferLoad loader(saved.data());
	fresh.xfer(loader);
	CHECK(loader.atEnd());
	CHECK(hashOf(fresh) == complete);
}
