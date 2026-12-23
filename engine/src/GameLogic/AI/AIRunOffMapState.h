// OpenBFME. GPL-3.0. The two states of a unit that runs off the map (issue #631); editions: both.
//
// TARGET FACTS (read from each edition's game.dat; the bodies are the same but for member offsets. RotWK addresses below, BFME2's here):
//   BFME2 commands 0x38 / 0x41: 0x862224 / 0x862290, handlers 0x66B78E / 0x66B7FC. State 0x1E: constructor 0x742DAB, onEnter 0x74ECDB, update 0x74A02D,
//   xfer 0x740F42. State 0x37: constructor 0x742DD2 (registered at 0x752916), onEnter 0x74FFBE, update 0x7513C9, xfer 0x742502. Both: onExit 0x74A0CB.
//   (DONOR: the BFME2 decomp's AIStates.cpp names the first, AIMoveAndDeleteState.)
//   * the commands: 0x38 (RW 0x865332 -> jump table RW 0x66B07C -> AI vslot 0x54, RW 0x66B7A2) and 0x41 (RW 0x86539E -> AI vslot 0x58, RW 0x66B817): an
//     object that cannot move (RW 0x690E97) does nothing; else the locomotor's preferred point (RW 0x5E39CE), the machine cleared, the goal set (clipped
//     for a player's, RW 0x6654AD), the blocked frames and flag cleared, the source kept, state 0x1E (0x38) or 0x37 (0x41). Every AI class shares both.
//   * the states: AIInternalMoveToState with a byte + 0x4C (constructors RW 0x7447B2 / 0x7447D9), both ending in idle (RW 0x753C1C / 0x754420).
//     onEnter RW 0x75066F (0x1E) / 0x751A28 (0x37): the destination is not adjusted (+ 0x48 = 0), the machine is locked, the goal is the goal object's
//     position or the goal position, + 0x4C = 1; 0x1E alone sets the model conditions 61 and 252; then the move's (RW 0x74DADA).
//     update RW 0x74BA18 / 0x752E33: dead -> FAILURE; the locomotor's flag 2; once the path is there the goal itself (on the ground) is appended to it, so
//     the unit walks past the path's last cell; then the move's (RW 0x748E46): at its end 0x1E destroys the object (RW 0x62BBAB), 0x37 scores the kill for
//     the last damage's source (RW 0x6955BC) and kills it (RW 0x698EC3(8, 0)).
//     onExit RW 0x74DA04: the machine is unlocked, then the move's (RW 0x748D8A).
//     xfer RW 0x7428F3 / 0x743F05: a version, the move, + 0x4C.
// ENHANCED ONLY (SimulationProfile::Uber), a wanted divergence from RW 0x74BA18 / BFME2 0x74A02D: in retail the unit of state 0x1E brakes for the goal as in
// any move (RW 0x5E594A; neither state sets the locomotor's flag 0x10) and stands there before it is destroyed. In Enhanced it does not brake, and it is
// destroyed when what is left is one frame's step or less. State 0x37 dies in view, so it keeps retail's halt. Original is untouched.
// NOT PORTED: a player's voice for the command (RW 0x66B379, client; the only caller gives it from the AI).

#pragma once

#include "GameLogic/AI/AIMove.h"
#include "GameLogic/AI/AIStateMachine.h"

#include <memory>

enum AIRunOffMapStateType
{
	AI_MOVE_AND_DELETE = 0x1E,
	AI_MOVE_AND_DIE = 0x37
};

class AIRunOffMapState : public AIState
{
public:
	AIRunOffMapState(AIStateMachine &m, bool dies) : AIState(m, dies ? "AIMoveAndDieState" : "AIMoveAndDeleteState"), m_dies(dies) {}
	StateReturnType onEnter() override;
	StateReturnType update() override;
	void onExit(StateExitType status) override;
	void onTemporaryStateEnded() override; // RW 0x740C97
	void crc(class StateHasher &hasher) const override;
	void xfer(class Xfer &x) override;

private:
	bool leavesAtFullSpeed(); // Enhanced only

	const bool m_dies;                     ///< state 0x37
	std::unique_ptr<AIMoveToState> m_move; ///< the AIInternalMoveToState base
	Coord3D m_goal{ 0.0f, 0.0f, 0.0f };    ///< + 0x20
	bool m_appendGoal = false;             ///< + 0x4C
};
