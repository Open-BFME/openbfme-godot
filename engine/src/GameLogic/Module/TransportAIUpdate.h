// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (GameLogic/Object/Update/AIUpdate/TransportAIUpdate.cpp).
//
// TransportAIUpdate: a transport whose passengers can fire: an attack order of a player or a script to the transport goes to every passenger as well.
//
// Target facts (read in the disassembly of both games; the code is the same in RotWK 2.01 and BFME2 1.06, so there is no edition gate):
//   * registration: RW site 0x659EB4, create RW 0x64EE7A; the data is the AI's own (no fields added).
//   * ctor RW 0x8AC718 / BFME2 0x8A9042 and makeStateMachine RW 0x8AC7C2 / BFME2 0x8A90EC: nothing but the base machine under another name; the update is the AI's.
//   * privateAttackObject RW 0x8AC81D / BFME2 0x8A9147, privateForceAttackObject RW 0x8AC8B6 / BFME2 0x8A91E0, privateAttackPosition RW 0x8AC94F /
//     BFME2 0x8A9279: the passengers first, then the base order.
//   * xfer RW 0x89DF93 / BFME2 0x89060D: version 1 and the AI's: no fields.
// No retail template of either game uses the module.
#pragma once

#include "GameLogic/Module/AIUpdate.h"

class TransportAIUpdate : public AIUpdateInterface
{
public:
	TransportAIUpdate(Thing *thing, const ModuleData *data)
		: AIUpdateInterface(thing, data)
	{
	}
	OBFME_MODULE_XFER(TransportAIUpdate)
	static void registerClass(ModuleFactory &modules);

protected:
	bool routeCommand(const RoutedCommand &command) override;
};
