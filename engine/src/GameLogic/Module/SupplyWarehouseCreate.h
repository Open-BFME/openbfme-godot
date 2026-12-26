// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (SupplyWarehouseCreate.h).
//
// SupplyWarehouseCreate: on object creation, registers the object as a supply warehouse in every player's
// ResourceGatheringManager (in descending player-index order, matching SupplyCenterCreate / retail).
//
// Target facts (RotWK 2.01, engine/data/rotwk-201/module-registry.json):
//   * Module registration: site RW 0x65AC5D, create RW 0x65086B, createData RW 0x708243, vtable RW 0xC07A30,
//     type MODULETYPE_BEHAVIOR (0), mask 0x08 (CREATE).
//   * Constructor RW 0x8BCFB9 over the create module base RW 0x8BCE38 (+ 0x14 the "run onBuildComplete" flag, set to 1); the create interface's
//     table RW 0xC700A0: onCreate RW 0x8BD063, onBuildComplete the base's RW 0x6507E3 (clears the flag, nothing else).
//   * onCreate (RW 0x8BD063) has no flag test (SupplyCenterCreate's onBuildComplete RW 0x8BCF6C has one): for every player from the last
//     (ThePlayerList + 0x14 - 1) down to 0, a player with a ResourceGatheringManager (Player + 0x304) gets addSupplyWarehouse(object)
//     (RW 0x8FAA31). A warehouse is therefore listed from its creation, not from its completion.
//   * xfer RW 0x8BD56C (SupplyCenterCreate's too): version 1, then the create module base's (RW 0x8BCE8F: the flag).
//   * Field tables: none (table 0x0).
//
// Donor facts (BFME2 1.06, Open-BFME/BFME2-Rebuild SupplyWarehouseCreate.cpp):
//   * onCreate (BFME2 0x8B8F22) is the same loop: the editions do not differ here.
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
	void onCreate() override; // RW 0x8BD063 (BFME2 0x8B8F22)
	void onBuildComplete() override { m_needToRunOnBuildComplete = false; } // RW 0x6507E3
	void crc(StateHasher &hasher) const override;

	static void registerClass(ModuleFactory &factory);

private:
	bool m_needToRunOnBuildComplete = true; ///< the create module's flag (+ 0x14)
};
