// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (GameLogic/Object/Update/AIUpdate/SupplyTruckAIUpdate.cpp).
//
// SupplyTruckAIUpdate: a unit that only carries supplies: it fetches boxes from a supply warehouse (or cuts trees) and brings them to a supply center. It runs
// the same supply-truck machine as a worker (WorkerAIUpdate.h describes it), beside its AI. The interface it implements is in SupplyTruckAIUpdate.h.
//
// Target facts (read in the disassembly of both games; the code is the same in RotWK 2.01 and BFME2 1.06, so there is no edition gate):
//   * registration: RW site 0x6592DA, create RW 0x64EBBE, createData RW 0x64EBF9.
//   * data (ctor RW 0x64EB5F / BFME2 0x64EE77, table RW 0xC05758): the AI's own fields, then MaxBoxes (parseInt, 0), SupplyCenterActionDelay and
//     SupplyWarehouseActionDelay (parseDurationUnsignedInt, 0), SupplyWarehouseScanDistance (parseReal, 100), HarvestTrees (parseBool, No),
//     HarvestActivationRange (parseReal, 50), HarvestPreparationTime and HarvestActionTime (parseDurationUnsignedInt, 1 frame: unlike a worker's 0).
//   * ctor RW 0x8AA877 / BFME2 0x8A71A1: makes the machine (RW 0x8AA6E6 / BFME2 0x8A7010) and enters its default state BUSY at once.
//   * update RW 0x8AA129 / BFME2 0x8A6A58; privateIdle RW 0x8AA186 / BFME2 0x8A6AB5; privateDock RW 0x8AA1AC / BFME2 0x8A6ADB; privateHarvest RW 0x8AA1D7 /
//     BFME2 0x8A6B06; xfer RW 0x8AA20B / BFME2 0x8A6B3A.
//   * the supply interface: vtable RW 0xC699A0 / BFME2 0xC52F38 (each method's address below).
// Unlike a worker it shows no CARRYING model condition: gaining and losing a box only tells the drawable (RW 0x671948, W3DSupplyDraw: S-7801).
// No retail template of either game uses the module.
#pragma once

#include "GameLogic/AI/AIStateMachine.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/SupplyTruckAIUpdate.h"

#include <memory>

class SupplyTruckAIUpdate : public AIUpdateInterface, public SupplyTruckAIInterface
{
public:
	SupplyTruckAIUpdate(Thing *thing, const ModuleData *data); // RW 0x8AA877
	~SupplyTruckAIUpdate() override;
	OBFME_MODULE_XFER(SupplyTruckAIUpdate) // RW 0x8AA20B
	static void registerClass(ModuleFactory &modules);

	UpdateSleepTime update() override; // RW 0x8AA129

	SupplyTruckAIInterface *getSupplyTruckAIInterface() override { return this; }
	const SupplyTruckAIInterface *getSupplyTruckAIInterface() const override { return this; }

	// ---- SupplyTruckAIInterface (RW vtable 0xC699A0) ----
	int getNumberBoxes() const override { return m_numberBoxes; }                               // RW 0x7B0F25
	int getMaxBoxes() const override { return m_maxBoxes; }                                     // RW 0x8AA4FA
	bool loseOneBox() override;                                                                 // RW 0x8AA55F
	bool gainOneBox(int remainingStock) override;                                               // RW 0x8AA597
	bool isAvailableForSupplying() const override { return true; }                              // RW 0x8BD372
	bool isCurrentlyFerryingSupplies() const override;                                          // RW 0x8AA152
	bool isHarvestTrees() const override { return m_harvestTrees; }                             // RW 0x8AA6B6
	float getHarvestActivationRange() const override { return m_harvestActivationRange; }       // RW 0x8AA6C0
	unsigned getHarvestPreparationTime() const override { return m_harvestPreparationTime; }    // RW 0x8AA6CA
	unsigned getHarvestActionTime() const override { return m_harvestActionTime; }              // RW 0x8AA6D4
	float getWarehouseScanDistance() const override;                                            // RW 0x8AA690
	void setForceWantingState(bool v) override { m_forceWanting = v; }                          // RW 0x8AA101
	bool isForcedIntoWantingState() const override { return m_forceWanting; }                   // RW 0x8B4E0D
	void setForceBusyState(bool v) override { m_forceBusy = v; }                                // RW 0x8AA10B
	bool isForcedIntoBusyState() const override { return m_forceBusy; }                         // RW 0x9DBF60
	ObjectID getPreferredDockID() const override { return m_preferredDock; }                    // RW 0x9F9F16
	bool getHarvestPosition(Coord3D &out) const override                                        // RW 0x8AA115
	{
		out = m_harvestPosition;
		return m_hasHarvestPosition;
	}
	void setCurrentTree(int index) override { (void)index; } // RW 0x9F3A3C: nothing, so a truck does not go back to the tree it cut
	int getCurrentTree() const override { return 0; }        // RW 0x851E97
	unsigned getActionDelayForDock(const Object *dock) const override; // RW 0x8AA5DB

	int supplyTruckState() const { return (int)m_supplyMachine->currentStateId(); }

	void crc(StateHasher &hasher) const override;
	void xferAIStateBody(Xfer &x) override;

protected:
	void commandAccepted(CommandSourceType source, int command, Object *target) override;
	void privateHarvest(const Coord3D &pos, CommandSourceType source) override; // RW 0x8AA1D7
	void privateDock(Object *dock, CommandSourceType source) override;          // RW 0x8AA1AC

private:
	void resetSupplyState();

	// the module data (RW table 0xC05758)
	int m_maxBoxes = 0;
	unsigned m_centerDelay = 0;
	unsigned m_warehouseDelay = 0;
	float m_warehouseScanDistance = 100.0f;
	bool m_harvestTrees = false;
	float m_harvestActivationRange = 50.0f;
	unsigned m_harvestPreparationTime = 1;
	unsigned m_harvestActionTime = 1;

	std::unique_ptr<AIStateMachine> m_supplyMachine; ///< + 0x4AC
	ObjectID m_preferredDock = INVALID_ID;           ///< + 0x4B0
	Coord3D m_harvestPosition{ 0.0f, 0.0f, 0.0f };   ///< + 0x4B4
	bool m_hasHarvestPosition = false;               ///< + 0x4C0
	int m_numberBoxes = 0;                           ///< + 0x4C4
	bool m_forceWanting = false;                     ///< + 0x4C8
	bool m_forceBusy = false;                        ///< + 0x4C9
	bool m_loadedBaseState = false; ///< a save of the class while it ran as the base AI was loaded: its AI state is the base's alone
};
