// OpenBFME. GPL-3.0. Build-complete callback: RW 0x008BD445 / BFME2 0x008B9301.

#include "GameLogic/Module/PreorderCreate.h"

#include "Common/Player.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SnapshotXfer.h"

#include <memory>
#include <stdexcept>

void PreorderCreate::onBuildComplete()
{
	Object *object = getObject();
	if (!object)
	{
		return;
	}
	const Player *player = object ? object->getControllingPlayer() : nullptr;
	object->setModelConditionState(CombatNames::modelCondition("PREORDER"), player && player->didPlayerPreorder());
}

void PreorderCreate::crc(StateHasher &hasher) const { BehaviorModule::crc(hasher); }

void PreorderCreate::xfer(Xfer &x)
{
	// This module has no state of its own; save the Create/BehaviorModule base.
	SnapshotXfer::version(x, 1, 1);
	xferBehaviorModule(x);
}

void PreorderCreate::registerClass(ModuleFactory &factory)
{
	factory.bindModuleProc("PreorderCreate", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			return std::make_unique<PreorderCreate>(thing, data);
		});
}
