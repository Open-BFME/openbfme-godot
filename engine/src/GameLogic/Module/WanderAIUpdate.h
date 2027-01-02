// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (GameLogic/Object/Update/AIUpdate/WanderAIUpdate.cpp).
//
// WanderAIUpdate: a civilian that walks to a random place near it whenever it has nothing to do, or a wild beast that attacks the closest thing it sees and
// walks about when there is none.
//
// Target facts (read in the disassembly of both games; the code is the same in RotWK 2.01 and BFME2 1.06, so there is no edition gate):
//   * registration: RW site 0x659EE9, create RW 0x64EEF5, createData RW 0x64EF30.
//   * data (ctor RW 0x64EEB5 / BFME2 0x64F1CD, table RW 0xC05828): the AI's own fields, then WildBeast (parseBool, No), ConditionForEntry (RW 0x869F22, none),
//     Selectable (parseBool, Yes), WanderDistance (parseUnsignedInt, 30).
//   * ctor RW 0x8AC9F5 / BFME2 0x8A931F and makeStateMachine RW 0x8ACA9F / BFME2 0x8A93C9: nothing but the base machine under another name; update RW 0x8ACAFA /
//     BFME2 0x8A9424; xfer: the AI's, no fields.
// No retail template of either game uses the module.
#pragma once

#include "GameLogic/Module/AIUpdate.h"

class WanderAIUpdate : public AIUpdateInterface
{
public:
	WanderAIUpdate(Thing *thing, const ModuleData *data);
	OBFME_MODULE_XFER(WanderAIUpdate)
	static void registerClass(ModuleFactory &modules);

	UpdateSleepTime update() override; // RW 0x8ACAFA
	void xferAIStateBody(Xfer &x) override;

private:
	Object *closestPrey();

	bool m_wildBeast = false;        // data + 0x64
	int m_conditionForEntry = -1;    // data + 0x68, a model condition (-1: none)
	bool m_selectable = true;        // data + 0x6C
	unsigned m_wanderDistance = 30;  // data + 0x70
	bool m_loadedAmbientState = false; ///< a version 1 save was loaded: its AI state ends with the block of the class that ran civilians and animals together
};
