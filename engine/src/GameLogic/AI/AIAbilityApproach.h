// OpenBFME. GPL-3.0.
//
// RotWK's state 0x3F (RW 0x753755, constructor RW 0x741A7B, vtable RW 0xC28560): the move a special ability makes toward its target (AI commands 0x47, a
// position, and 0x48, an object). A move state that first makes sure its goal can be reached.
//
// Both games run it. The BFME2 1.06 functions have the same code with other field offsets (`BFME2` virtual addresses): constructor 0x7400CE, onEnter 0x74C8C5,
// computePath 0x747959, update 0x747A51, the step back 0x744249.
//
// TARGET FACTS (`RW`: RotWK 2.01 game.dat virtual addresses):
//   * onEnter RW 0x74E259: AIMoveToState's (the goal object's position, the destination adjusted unless that object is the AI's ignored obstacle); a goal
//     that cannot be reached (+ 0x50) takes the locomotor's goal away from a moving unit (AI vslot 0x220).
//   * computePath RW 0x749344: nothing while the state waits for a path. The goal is the goal object's middle (RW 0x68C9AC), else the machine's goal
//     position. Nothing approaches it (RW 0x6FB754 without a weapon): the goal steps back toward the unit (RW 0x745C6C), and when that fails the state
//     is unreachable until 10 seconds from now (+ 0x4C) and no path is asked for. An open goal object's point is adjusted (RW 0x6F3C87, then RW 0x6FE456).
//     Then the move state's own request (RW 0x745BFE).
//   * update RW 0x74943C: unreachable: MOVING is dropped, FAILURE once + 0x4C has passed; else the goal follows the object and AIInternalMoveToState::update.
//   * + 0x4C and + 0x50 are written by computePath only: a state that found its goal unreachable stays so for the life of its machine.

#pragma once

#include "GameLogic/AI/AIStateMachine.h"
#include "GameLogic/AI/AIMove.h"

static const unsigned AI_ABILITY_APPROACH = 0x3F;

class AIAbilityApproachState : public AIMoveToMachineState, private AIMovePathGate
{
public:
	explicit AIAbilityApproachState(AIStateMachine &m);
	StateReturnType onEnter() override;
	StateReturnType update() override;
	void crc(class StateHasher &hasher) const override;
	void crcPersistent(class StateHasher &hasher) const override;
	bool hasPersistentCrc() const override { return true; }
	void xfer(class Xfer &x) override;

	bool unreachable() const { return m_unreachable; }
	UnsignedInt giveUpFrame() const { return m_giveUpFrame; }

protected:
	void onMoveMade(AIMoveToState &move) override;

private:
	bool beforePathRequest(Coord3D &goal) override;
	void stopIfUnreachable();

	UnsignedInt m_giveUpFrame = 0; ///< + 0x4C
	bool m_unreachable = false;    ///< + 0x50
};
