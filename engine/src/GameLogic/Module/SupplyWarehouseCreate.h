// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (SupplyWarehouseCreate.h).
//
// SupplyWarehouseCreate: on object creation, registers the object as a supply warehouse in every player's
// ResourceGatheringManager (in descending player-index order, matching SupplyCenterCreate / retail).
//
// Target facts (RotWK 2.01, engine/data/rotwk-201/module-registry.json):
//   * Module registration: site RW 0x65AC5D, create RW 0x65086B, createData RW 0x708243, vtable RW 0xC07A30,
//     type MODULETYPE_BEHAVIOR (0), mask 0x08 (CREATE).
//   * Field tables: none (table 0x0).
//
// Donor facts (BFME2 1.06, Open-BFME/BFME2-Rebuild SupplyWarehouseCreate.cpp):
//   * onCreate (BFME2 0x004B8F22): loops i = ThePlayerList->getPlayerCount() - 1 down to 0, calling
//     player->m_resourceGatheringManager->addSupplyWarehouse(getObject()) (RW 0x8FAA31).
#pragma once

#include "Common/INI.h"
#include "GameLogic/Module/BehaviorModule.h"

class ModuleFactory;

class SupplyWarehouseCreateModuleData : public ModuleData
{
public:
	static void buildFieldParse(MultiIniFieldParse &p);
};

class SupplyWarehouseCreate : public BehaviorModule, public CreateModuleInterface
{
public:
	OBFME_MODULE_XFER(SupplyWarehouseCreate)
	SupplyWarehouseCreate(Thing *thing, const SupplyWarehouseCreateModuleData *data)
		: BehaviorModule(thing, data) {}

	CreateModuleInterface *getCreate() override { return this; }
	void onCreate() override; // BFME2 0x004B8F22
	void onBuildComplete() override {}
	void crc(StateHasher &hasher) const override;

	static void registerClass(ModuleFactory &factory);
};
