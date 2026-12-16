// OpenBFME. GPL-3.0.
//
// The AI's combine command (lane COMBINE-1): a unit walks to a horde of its player and joins it (CombineHordeSpecialPower, MSG_COMBINE_HORDES_WITH_OBJECT).
//
// TARGET FACTS (RotWK game.dat, caveat S-001; BFME2 0x74612C, Open-BFME-2 AI/AICombineStateInternalUpdate.cpp names the shape):
//   * aiCombine RW 0x770F43: AICommandParms (command 0x45, the source), m_obj = the other object; aiDoCommand's table RW 0x66B07C[0x45] = RW 0x66AD2A -> AI vslot 0xC8
//     privateCombine RW 0x664533: only when ActionManager::canCombine(owner, other, source) (RW 0x82C254) agrees: the machine is cleared (slot 0x14), the other object is
//     the goal (slot 0x38), the source is kept (AI + 0x48) and state 60 runs (slot 0x20);
//   * ActionManager::canCombine RW 0x82C254(a, b, source): the source is not read; a and b are given; their hordes (RW 0x693A1A(0)) differ; with a horde for a only,
//     a's horde contain answers slot 0x70 (HordeContain::canCombineWith RW 0x871D41) for b, else b's horde contain for a;
//   * state 60 AICombineState (the machine constructor RW 0x753755, its definition RW 0x754066: success and failure both AI_IDLE): ctor RW 0x7448DE (0x4C bytes,
//     vtable RW 0xC29548) on AIInternalMoveToState (vtable RW 0xC27448);
//     - internalUpdate RW 0x747B4F: the owner effectively dead (+ 0x458 bit 0), no goal object, the goal effectively dead, or canCombine(owner, goal, the AI's
//       last command source, AI vslot 0x23C) refused: FAILURE. The move's goal becomes the goal's position; within an edge distance squared (RW 0x66352C) below
//       2500 (RW 0xBE5A00) and a height difference |dz| below 10 (RW 0xBD83D8): the owner's horde contain (Object + 0x258, slot 0x7C) with the goal as the other,
//       else the goal's with the owner as the other; its first member (slot 0x110, RW 0x87055D); with one, the contain's slot 0x74 (HordeContain::combine,
//       RW 0x876481)(other, member, false). CONTINUE;
//     - onEnter RW 0x751716: internalUpdate; not CONTINUE: that. The owner's horde contain with NotComboFormation (slot 0x220, RW 0x872B91: data + 0x25C) swaps its
//       formation (slot 0x60, RW 0x86C7F6); a debug-only CritterDesync log line (RW 0xDE9185); adjustsDestination (+ 0x48) false; AIInternalMoveToState::onEnter
//       (RW 0x74DADA);
//     - update RW 0x74D433: internalUpdate; not CONTINUE: that; else AIInternalMoveToState::update (RW 0x748E46);
//     - onExit RW 0x74933F: AIInternalMoveToState::onExit (RW 0x748D8A).
// The state keeps no field of its own beyond the move's (the goal position is the move's); the OpenBFME snapshot is the move (stop S-4220's layout).

#pragma once

#include "GameLogic/AI/AIStateMachine.h"

#include <memory>

// RotWK's machine id (RW 0x753755 / 0x754066)
enum AICombineStateType
{
	AI_COMBINE = 60
};

std::unique_ptr<AIState> makeCombineState(AIStateMachine &machine);
