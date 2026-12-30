// OpenBFME. GPL-3.0.
//
// HordeWorkerAIUpdate (issue #642, wave 2; both editions have the class, only RotWK 2.01's data uses it: RohanPeasantHorde, the peasants a Rohan or Arnor
// farm trains; BFME2 1.06's RohanPeasantHorde names HordeAIUpdate and has HordeWorkerAIUpdate commented out). A battalion of workers: HordeAIUpdate that takes a
// repair order. The horde walks to the structure, lets its DOZER members go to repair it, and takes them back when the structure is whole. An order to enter a
// damaged structure repairs it first. Any other order calls the members back.
//
// TARGET FACTS (RotWK 2.01 game.dat, each read in the disassembly; in brackets the BFME2 1.06 function, which is the same instruction for instruction but
// for its offsets and addresses; the constructor and canRepairObject were not compared):
//   * ctor RW 0x89E4DA (BFME2 0x49AD15): HordeAIUpdate, + 0x4AC / + 0x4B0 / + 0x4B4 = 0, the byte + 0x4B8 = 0, its first update after LOGICFRAMES_PER_SECOND.
//   * update RW 0x89E669 (BFME2 0x49AEA4), privateRepair RW 0x89E7C1 (BFME2 0x49AFFC), the move to the structure RW 0x89E884 (BFME2 0x49B0BF), command 0x42
//     RW 0x89E990 (BFME2 0x49B1CB), aiDoCommand RW 0x89E9F8 (BFME2 0x49B231), stop working RW 0x89E57C (BFME2 0x49ADB7), the working flag RW 0x89E623
//     (BFME2 0x49AE5E), xfer RW 0x89E5CC (BFME2 0x49AE07).
//   * ActionManager::canRepairObject RW 0x82D7F2: every condition is listed at canRepairObject.
// NOT PORTED: the byte + 0x4B8 (the constructor clears it, xfer saves it, no code of the class reads it); the constructor's first wake frame (the port's AI
// modules all start with the scheduler's); a structure of an ALLIED player: retail's canRepairObject accepts it, the port's DozerAIUpdate::repair takes its
// owner's only (S-1282), so the horde refuses it too instead of sending members that would refuse and never come back.
// The parked PR #486 (Gleb302596555) ported the class before; this one is written from the binary again and reaches the player's orders.

#pragma once

#include "GameLogic/Module/HordeAIUpdate.h"

class ModuleFactory;

class HordeWorkerAIUpdate : public HordeAIUpdate
{
public:
	HordeWorkerAIUpdate(Thing *thing, const ModuleData *data)
		: HordeAIUpdate(thing, data)
	{
	}
	static void registerClass(ModuleFactory &modules);

	UpdateSleepTime update() override; // RW 0x89E669
	// AI command 0x13 through aiDoCommand RW 0x89E9F8; false when the command gate refuses it or the horde is on this structure already
	bool aiRepair(Object &structure, CommandSourceType source);
	// AI command 0x42 through aiDoCommand RW 0x89E9F8 -> RW 0x89E990: a damaged structure the horde can repair is repaired first
	bool aiEnter(Object *container, CommandSourceType source) override;

	ObjectID approachTarget() const { return m_approachTarget; }
	ObjectID repairTarget() const { return m_repairTarget; }
	ObjectID enterTarget() const { return m_enterTarget; }
	bool working() const { return m_working; }

	void crc(StateHasher &hasher) const override;
	void xferAIStateBody(Xfer &x) override;
	OBFME_MODULE_XFER(HordeWorkerAIUpdate)

protected:
	void commandAccepted(CommandSourceType source, int command, Object *target) override; // RW 0x89E9F8's default case

private:
	static bool canRepairObject(const Object &horde, const Object &structure, CommandSourceType source); // RW 0x82D7F2
	void stopWorking();                                                      // RW 0x89E57C
	void updateWorkingFlag();                                                // RW 0x89E623
	void moveToStructure(Object &structure, CommandSourceType source);       // RW 0x89E884
	void sendMembersToRepair(Object &structure, CommandSourceType source);   // RW 0x89E7C1

	ObjectID m_approachTarget = INVALID_ID; ///< + 0x4AC: the horde is on its way to this structure
	ObjectID m_repairTarget = INVALID_ID;   ///< + 0x4B0: the structure to repair (set with + 0x4AC, kept while the members work)
	ObjectID m_enterTarget = INVALID_ID;    ///< + 0x4B4: the structure to enter once it is repaired
	bool m_working = false;                 ///< AIUpdateInterface + 0x3CA (the scripts' busy test does not read it yet: S-1185)
	bool m_loadedBaseState = false;         ///< a snapshot of before this class: its AI state block is AIUpdateInterface's (not state)
};
