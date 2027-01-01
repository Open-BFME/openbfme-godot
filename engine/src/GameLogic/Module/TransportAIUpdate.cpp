// OpenBFME. GPL-3.0.
// See GameLogic/Module/TransportAIUpdate.h for the target facts.

#include "GameLogic/Module/TransportAIUpdate.h"

#include "Common/Thing/ModuleFactory.h"
#include "Common/Xfer.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/Object/Object.h"

#include <memory>
#include <vector>

// RW 0x8AC81D / 0x8AC8B6 / 0x8AC94F (BFME2 0x8A9147 / 0x8A91E0 / 0x8A9279): three copies of one loop, past aiDoCommand's gate. The base order then runs for the
// transport itself (false: not handled here)
bool TransportAIUpdate::routeCommand(const RoutedCommand &command)
{
	enum { ATTACK_OBJECT = 0xB, FORCE_ATTACK_OBJECT = 0xC, ATTACK_POSITION = 0xE };
	const bool attack = command.type == ATTACK_OBJECT || command.type == FORCE_ATTACK_OBJECT || command.type == ATTACK_POSITION;
	const bool ordered = command.source == CMD_FROM_PLAYER || command.source == CMD_FROM_SCRIPT;
	const ContainModuleInterface *contain = getObject()->getContain();
	if (!attack || !ordered || !contain || !contain->isPassengerAllowedToFire()) // contain vslot 0xB4
	{
		return false;
	}
	const ContainModuleInterface::ContainedItemsList *items = contain->getContainedItemsList(); // vslot 0x118
	if (!items)
	{
		return false;
	}
	static const int portableStructure = CombatNames::kindOf("PORTABLE_STRUCTURE"); // template + 0x10F bit 1
	const std::vector<Object *> passengers(items->begin(), items->end());           // an order may change the list
	for (Object *passenger : passengers)
	{
		if (passenger->isKindOf((unsigned)portableStructure) && (passenger->isDisabledByType(DISABLED_EMP) || passenger->isDisabledByType(DISABLED_PARALYZED)))
		{
			continue; // Object + 0x1C8 & 0x14
		}
		AIUpdateInterface *ai = passenger->getAIUpdateInterface();
		if (!ai)
		{
			continue;
		}
		switch (command.type)
		{
		case ATTACK_OBJECT:
			ai->aiAttackObject(command.target, command.source, command.maxShots); // RW 0x66C536
			break;
		case FORCE_ATTACK_OBJECT:
			ai->aiForceAttackObject(command.target, command.source, command.maxShots);
			break;
		default:
			ai->aiAttackPosition(command.position, command.maxShots, command.source); // RW 0x6961F1
			break;
		}
	}
	return false;
}

// Version 1 is what the class wrote while it ran as the base AI: AIUpdateInterface's block. The class has no state of its own (RW 0x89DF93), so both versions are
// followed by the same AI state (AIUpdateInterface::xferAIStateBody)
void TransportAIUpdate::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		xferUpdateModule(x);
	}
	else
	{
		AIUpdateInterface::xfer(x);
	}
}

void TransportAIUpdate::registerClass(ModuleFactory &modules)
{
	modules.bindModuleProc("TransportAIUpdate", MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &info) -> std::unique_ptr<Module> {
		if (!thing->asObject() || !thing->asObject()->logic().aiWorld()) // as AIUpdateInterface::registerClasses
		{
			return makeUnportedModule(thing, data, info.name, info.type, info.interfaceMask);
		}
		return std::make_unique<TransportAIUpdate>(thing, data);
	});
}
