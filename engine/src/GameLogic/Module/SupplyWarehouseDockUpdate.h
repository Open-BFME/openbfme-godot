// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (SupplyWarehouseDockUpdate.cpp).
//
// SupplyWarehouseDockUpdate: the dock supply carriers (SupplyTruckAIUpdate, WorkerAIUpdate) fetch their boxes from. Every docking action moves one box.
//
// Target facts (read in the disassembly of both games; the code is the same in RotWK 2.01 and BFME2 1.06, so there is no edition gate):
//   * registration: RW site 0x659BCE, create RW 0x64ECDC, createData RW 0x64ED17, MODULETYPE_BEHAVIOR, mask 1 (UPDATE).
//   * data: DockUpdate's table (RW 0xC87674), then RW 0xC6A15C: StartingBoxes (parseInt RW 0x42EC5E, default 1), DeleteWhenEmpty (parseBool RW 0x42E558,
//     default No); data ctor BFME2 0x8A7FF0.
//   * ctor RW 0x8AB4C0 / BFME2 0x8A7DEA; action RW 0x8AB53D / BFME2 0x8A7E67; setCashValue RW 0x8AB64E / BFME2 0x8A7F78; setDockCrippled RW 0x8AB6E3 /
//     BFME2 0x8A800D; xfer RW 0x8AB451 / BFME2 0x8A7D7B; the update is DockUpdate's (RW 0x991F8A).
//   * onObjectCreated RW 0x8AB519 / BFME2 0x8A7E43 and loadPostProcess RW 0x8AB69B / BFME2 0x8A7FC5 only tell the drawable its supply status
//     (Drawable::updateDrawableSupplyStatus RW 0x671948 / BFME2 0x67164E: the boxes shown by W3DSupplyDraw, a draw module that is not ported: S-7801).
// No retail template of either game uses the module.
#pragma once

#include "GameLogic/Module/DockUpdate.h"

#include <string>

class SupplyWarehouseDockUpdateModuleData : public DockUpdateModuleData
{
public:
	int m_startingBoxes = 1;        ///< + 0x10
	bool m_deleteWhenEmpty = false; ///< + 0x14

	static void buildFieldParse(MultiIniFieldParse &p);
};

class SupplyWarehouseDockUpdate : public DockUpdate
{
public:
	OBFME_MODULE_XFER(SupplyWarehouseDockUpdate) // RW 0x8AB451
	SupplyWarehouseDockUpdate(Thing *thing, const SupplyWarehouseDockUpdateModuleData *data);

	bool reserveApproachPosition(Object &docker, Coord3D *pos, int *index) override;
	bool action(Object &docker, Object *drone) override; // RW 0x8AB53D
	void setDockCrippled(bool setting) override;         // RW 0x8AB6E3

	int getBoxesStored() const { return m_boxesStored; }
	// RW 0x8AB64E: the boxes worth `cashValue`, rounded up (the script action WAREHOUSE_SET_VALUE)
	void setCashValue(int cashValue);

	void crc(StateHasher &hasher) const override;
	static void registerClass(ModuleFactory &modules);
	static std::string supplyStatusStopLine(); ///< [S-7801]

private:
	const SupplyWarehouseDockUpdateModuleData *m_data;
	int m_boxesStored; ///< + 0x88
};
