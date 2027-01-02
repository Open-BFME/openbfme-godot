// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (AIStates.cpp AIAttackMoveToState).
//
// RotWK's attack-move, state 0x21 (RW 0x753755): AIAttackMoveToState, the move state with an attack-then-idle machine of its own (state + 0x54, RW 0x74E083).
// AI commands 0xF and 0x51 (with a final angle) enter it (AI vslot 0x38, RW 0x66C0B9).
//
// Both games run it. The BFME2 1.06 functions have the same code with other field offsets (`BFME2` virtual addresses): onEnter 0x74EC7B, update 0x753C8B, onExit
// 0x74A011, isActive 0x740F25, the attack machine 0x74C6EF, the command 0x66C04E.
//
// TARGET FACTS (`RW`: RotWK 2.01 game.dat virtual addresses):
//   * onEnter RW 0x75060F: the attack machine is cleared and enters idle (which draws the logic generator, RW 0x7489B6), the AI's command source is kept
//     (+ 0x50), no retry sleep (+ 0x58), 5 retries (+ 0x5C), AIMoveToState::onEnter (RW 0x74E151), then the machine's goal object (+ 0x6C) or goal position
//     (+ 0x60) is kept.
//   * update RW 0x755798: while the attack machine is busy it follows a changed goal object of the outer machine and runs; still busy: CONTINUE. Just idle
//     again: the kept command source comes back and the march repaths. Then getNextMoodTarget (calledByAI unless the attack just ended, not during idle, RW
//     0x66844A): a victim becomes the attack machine's goal, state 10, command source CMD_FROM_AI, the auto-acquired flag. Without one, a machine goal more
//     than 5 (Coord3D::GetLengthEstimate) from the kept goal is put back with a repath; a kept goal object that is gone fails the state. Inside the retry
//     sleep: CONTINUE; on its last frame: repath. A repath is AIMoveToState::onEnter plus an impossible path goal. Then AIMoveToState::update (RW 0x755572):
//     when that ends with a retry left and the unit at least 80 from the path goal, one retry goes and the march sleeps 15 frames.
//   * onExit RW 0x74B9FC: the attack machine enters idle (a draw), then the move state's exit.
//   * isActive (slot 0x24, RW 0x7428D6): the attack machine is not idle.
// NOT PORTED (S-1189): the crate pickup (RW 0x66810B, the attack machine's state 0x27).

#pragma once

#include "GameLogic/AI/AIStateMachine.h"

static const unsigned AI_ATTACK_MOVE_TO = 0x21;

class AIAttackMoveToState : public AIMoveToMachineState
{
public:
	static constexpr int kRetries = 5; // RW 0x75060F

	explicit AIAttackMoveToState(AIStateMachine &m);
	~AIAttackMoveToState() override;
	StateReturnType onEnter() override;
	StateReturnType update() override;
	void onExit(StateExitType status) override;
	bool isActive() const override;
	void crc(class StateHasher &hasher) const override;
	void xfer(class Xfer &x) override;

	int retries() const { return m_retries; }
	UnsignedInt sleepUntil() const { return m_sleepUntil; }
	const AIStateMachine *attackMachine() const { return m_attackMachine.get(); }

private:
	std::unique_ptr<AIStateMachine> makeAttackMachine();
	bool attackMachineIdle() const;

	CommandSourceType m_commandSource = CMD_FROM_PLAYER; ///< + 0x50
	std::unique_ptr<AIStateMachine> m_attackMachine;     ///< + 0x54; RW makes it with the state (AIUpdateInterface::drawNestedMachineStarts), the port at the first entry
	UnsignedInt m_sleepUntil = 0;                        ///< + 0x58
	int m_retries = kRetries;                            ///< + 0x5C
	Coord3D m_keptPosition{ 0.0f, 0.0f, 0.0f };          ///< + 0x60
	ObjectID m_keptObject = INVALID_ID;                  ///< + 0x6C
};
