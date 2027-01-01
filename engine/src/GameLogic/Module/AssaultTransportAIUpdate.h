// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0
// (GameLogic/Object/Update/AIUpdate/AssaultTransportAIUpdate.cpp).
//
// AssaultTransportAIUpdate: a transport that leads the soldiers it carried. It keeps a list of up to ten members (everyone who was inside it), sends the healthy
// ones out against its target, calls the wounded ones back in to heal, and gives the members a last order when it dies.
//
// Target facts (read in the disassembly of both games; the code is the same in RotWK 2.01 and BFME2 1.06, so there is no edition gate):
//   * registration: RW site 0x658D2A, create RW 0x64CF3C, createData RW 0x64CF77.
//   * data (ctor RW 0x64CEFA / BFME2 0x64D221, table RW 0xC050D4): the AI's own fields, then MembersGetHealedAtLifeRatio (parseReal, 0) and
//     ClearRangeRequiredToContinueAttackMove (parseReal, 50).
//   * ctor RW 0x892C38 / BFME2 0x88F5A3; aiDoCommand RW 0x892E3C / BFME2 0x88F7A7; update RW 0x892EBD / BFME2 0x88F828; isIdle is the AI's (RW 0x892AFD /
//     BFME2 0x88F46D); xfer RW 0x892B3C / BFME2 0x88F4AC. The helpers' addresses are at their declarations.
//   * beginAssault RW 0x892AEC / BFME2 0x88F45C names the target. Neither executable calls it (Zero Hour's DEPLOY weapon did), so in both games the list only
//     does something for an attack-move, for a retrieve and at the transport's death.
// No retail template of either game uses the module.
#pragma once

#include "GameLogic/Module/AIUpdate.h"

#include <array>

class AssaultTransportAIUpdate : public AIUpdateInterface
{
public:
	static constexpr int MAX_MEMBERS = 10; // RW 0x893018

	AssaultTransportAIUpdate(Thing *thing, const ModuleData *data); // RW 0x892C38
	OBFME_MODULE_XFER(AssaultTransportAIUpdate)                      // RW 0x892B3C
	static void registerClass(ModuleFactory &modules);

	UpdateSleepTime update() override; // RW 0x892EBD

	// RW 0x892AEC (BFME2 0x88F45C): the members attack `designatedTarget` from the next update on; a null target changes nothing
	void beginAssault(const Object *designatedTarget);

	struct Member
	{
		ObjectID id = INVALID_ID; ///< + 0x4AC
		bool healing = false;     ///< + 0x4D4: it was wounded when it joined (written and saved, never read: RW has no reader)
		bool isNew = false;       ///< + 0x4DE: it got in after the others were sent out, and is not sent out itself
	};
	int memberCount() const { return m_memberCount; }
	const Member &member(int i) const { return m_members[(size_t)i]; }
	ObjectID designatedTarget() const { return m_designatedTarget; }
	bool isAttackMoveOrder() const { return m_isAttackMove; }
	bool isAttackObjectOrder() const { return m_isAttackObject; }
	const Coord3D &attackMoveGoal() const { return m_attackMoveGoalPos; }
	bool newOccupantsAreNewMembers() const { return m_newOccupantsAreNewMembers; }

	void crc(StateHasher &hasher) const override;
	void xferAIStateBody(Xfer &x) override;

protected:
	void commandArriving(CommandSourceType source, int command, Object *target, const Coord3D *position) override; // RW 0x892E3C before the base

private:
	void reset();                                         // RW 0x8929F5 (BFME2 0x88F365)
	bool isAttackPointless() const;                       // RW 0x892CAF (BFME2 0x88F61A)
	bool isMemberWounded(const Object &member) const;     // RW 0x892CE3 (BFME2 0x88F64E)
	static bool isMemberHealthy(const Object &member);    // RW 0x892B02 (BFME2 0x88F472)
	void retrieveMembers();                               // RW 0x892D25 (BFME2 0x88F690)
	void giveFinalOrders();                               // RW 0x892D83 (BFME2 0x88F6EE)
	void pruneMembers();                                  // RW 0x892EE7 .. 0x892FB5
	void addPassengers();                                 // RW 0x892FBB .. 0x893082
	void commandMembers(Object &target);                  // RW 0x8930E4 .. 0x893201
	Object *memberObject(int i, AIUpdateInterface **ai) const;

	float m_membersGetHealedAtLifeRatio = 0.0f; // data + 0x64
	float m_clearRange = 50.0f;                 // data + 0x68, ClearRangeRequiredToContinueAttackMove: parsed, read by nothing in either executable

	// the slots past m_memberCount keep what they had, as retail's arrays: a member that joins sets its flags but does not clear them (RW 0x893043 .. 0x893062)
	std::array<Member, MAX_MEMBERS> m_members{};
	int m_memberCount = 0;                             ///< + 0x500
	Coord3D m_attackMoveGoalPos{ 0.0f, 0.0f, 0.0f };   ///< + 0x4E8
	ObjectID m_designatedTarget = INVALID_ID;          ///< + 0x4F4 (+ 0x4F8 and + 0x4FC, the state and its frames, are zeroed and saved but read by nothing)
	bool m_isAttackMove = false;                       ///< + 0x504
	bool m_isAttackObject = false;                     ///< + 0x505
	bool m_newOccupantsAreNewMembers = false;          ///< + 0x506
	bool m_loadedBaseState = false; ///< a save of the class while it ran as the base AI was loaded: its AI state is the base's alone
};
