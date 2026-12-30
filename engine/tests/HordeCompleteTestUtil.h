// OpenBFME unit tests. GPL-3.0.
// A test that makes an object with GameLogic::newObject completes it as RotWK's creators do once they have placed it: onBuildComplete (RW 0x68D252),
// where a horde makes its members around where it stands (HordeContain create slot 1, RW 0x8718ED; the map loop RW 0x62DCE4, the OCL RW 0x5F1623, the
// script creators RW 0x7C595A / 0x7C5B3B, production). Only a horde is completed here: the other objects keep the state these tests were written for.

#pragma once

#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Object/Object.h"

namespace testutil
{
inline Object *completeHorde(Object *o)
{
	if (o && o->getContain() && o->getContain()->getHordeContainInterface())
	{
		o->friend_onBuildComplete();
	}
	return o;
}
// the object as it leaves the building that trained it (ProductionUpdate, RW 0x8A29D9): the creation step for it and, one by one, for a horde's men. Black Riders
// and some heroes are on their horse after it
inline void completeAsTrained(Object &o)
{
	o.friend_onBuildComplete();
	ContainModuleInterface *c = o.getContain() && o.getContain()->getHordeContainInterface() ? o.getContain() : nullptr;
	if (const ContainModuleInterface::ContainedItemsList *men = c ? c->getContainedItemsList() : nullptr)
	{
		for (Object *man : *men)
		{
			man->friend_onBuildComplete();
		}
	}
}
} // namespace testutil
