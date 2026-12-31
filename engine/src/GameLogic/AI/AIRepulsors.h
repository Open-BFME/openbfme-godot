// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
//
// Repulsors: a civilian (KindOf CAN_BE_REPULSED) runs from an enemy it sees and from another civilian that was just hurt.
//
// TARGET FACTS (RotWK game.dat, caveat S-001; donor: ZH AI::findClosestRepulsor, PartitionFilterRepulsor, AIMoveAwayFromRepulsorsState, ObjectRepulsorHelper):
//   * The scan RW 0x6FF3A2(me, range): nothing without AIData EnableRepulsors (+ 0x64); the closest object to me's position (distance type 1) that passes RW
//     0x66195E and is visible to my player (RW 0x660D71). RW 0x66195E: never me; an object with status REPULSOR (8) always; else alive (+ 0x458 bit 0), an ENEMY
//     of mine (RW 0x68D7AB), able to attack (RW 0x691269) and, unless a STRUCTURE (KindOf 7), not INERT (KindOf 89).
//   * Who scans, within its vision range (RW 0x68E43B): AIWanderState (RW 0x74BBCA .. 0x74BC06) and AIWanderInPlaceState (RW 0x750DC1 .. 0x750DDB) every
//     (id & 7) + 10 frames, and AIIdleState (RW 0x7554A2 .. 0x7554DE) each time it looks for a target. Only a CAN_BE_REPULSED object (template + 0x10D bit 5).
//     A fourth caller (RW 0x74BDAE) belongs to a state the port does not have.
//   * State 0x28 (ctor RW 0x744295, vtable 0xC28B98): onEnter RW 0x74E48A scans again (nobody: FAILURE), then does what AIPanicState does with the one it found
//     (LOCOMOTORSET_PANIC, PANICKING, the safe path RW 0x663C6B); update RW 0x749593, onExit RW 0x7495F9 and xfer RW 0x741AD0 are AIPanicState's own.
//     Success and failure go to 0x29 (AIWanderInPlaceState), RW 0x7538E0.
//   * A hit makes a CAN_BE_REPULSED object a repulsor itself (ActiveBody RW 0x8C4747 .. 0x8C4767, after doDamageFX). Object::setStatus (RW 0x68D48A .. 0x68D4AD)
//     then wakes its RepulsorHelper 2 seconds later, which takes the status away again (RW 0x8E3C12).
//   * The script actions NAMED_SET_REPULSOR / TEAM_SET_REPULSOR (RW 0x7BF941 / 0x7BF964) set or clear the same status.
#pragma once

#include "GameLogic/AI/AIEmotionStates.h"

// RW 0x6FF3A2: the closest repulsor within `range` of `me`, or nullptr
Object *findClosestRepulsor(Object &me, float range);
// the scan of the states: a CAN_BE_REPULSED owner with a repulsor in its vision range
bool seesRepulsor(AIUpdateInterface &ai);

// state 0x28
class AIMoveAwayFromRepulsorsState : public AIPanicState
{
public:
	explicit AIMoveAwayFromRepulsorsState(AIStateMachine &m) : AIPanicState(m, "AIMoveAwayFromRepulsorsState") {}
	StateReturnType onEnter() override;
	// the goal kept between two flights is hashed when the state runs again: every machine has this state and few ever enter it
	bool hasPersistentCrc() const override { return false; }
	void xfer(class Xfer &x) override; ///< version 1: never entered; 2: AIPanicState's fields

protected:
	Object *panicSource() override;

private:
	bool m_entered = false;
};
