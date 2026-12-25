// OpenBFME. GPL-3.0. See AIFair.h (Commander v2; not a port).

#include "GameLogic/SkirmishAI/AIFair.h"

#include "Common/Player.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DModelDraw.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/System/InvisibilityManager.h"
#include "GameLogic/System/ShroudManager.h"

#include <algorithm>

namespace AIFair
{
namespace
{
// The client's rule (GameClient/StealthLook): look 5 hides a drawable unless one of its models ignores stealth, and a horde's man takes the look of his horde
bool notDrawnForStealth(const Player &viewer, const Object &obj)
{
	const Object *horde = obj.getHordeObject(false);
	const Object &look = horde ? *horde : obj;
	if (InvisibilityManager::clientLook(look, &viewer) != 5)
	{
		return false;
	}
	for (const ThingTemplate::Nugget &n : look.getTemplate()->getFinalOverride()->drawModules().nuggets())
	{
		const W3DModelDrawModuleData *model = dynamic_cast<const W3DModelDrawModuleData *>(n.data.get());
		if (model && !model->m_affectedByStealth)
		{
			return false;
		}
	}
	return true;
}

Knowledge knowledgeOfOne(const GameLogic &logic, const Player &viewer, const Object &obj)
{
	if (!obj.isInWorld() || obj.isDrawableHidden())
	{
		return Knowledge::Hidden; // inside a container, or not drawn for anyone but its owner (a phantom building)
	}
	// The second test is the one orders use: it knows disguises, but it answers "detected" for men the client does not draw (their horde is hidden as a whole, or
	// only their own side detects them). Its null viewer means a human: no exception for a computer player while the unit fires
	if (notDrawnForStealth(viewer, obj) || InvisibilityManager::isStealthedAndUndetected(obj, nullptr))
	{
		return Knowledge::Hidden;
	}
	const ShroudManager *shroud = logic.shroud();
	if (!shroud)
	{
		return Knowledge::Visible; // a game without a shroud hides nothing from a human
	}
	switch (shroud->clientObjectStatus(obj, viewer.getPlayerIndex()))
	{
	case OBJECTSHROUD_CLEAR:
	case OBJECTSHROUD_PARTIAL_CLEAR:
		return Knowledge::Visible;
	case OBJECTSHROUD_FOGGED:
		return Knowledge::Remembered;
	default:
		return Knowledge::Hidden;
	}
}
} // namespace

Knowledge knowledgeOf(const GameLogic &logic, const Player &viewer, const Object &obj)
{
	if (obj.isEffectivelyDead())
	{
		return Knowledge::Hidden;
	}
	const Player *owner = obj.getControllingPlayer();
	if (owner && (owner == &viewer || viewer.getRelationship(owner) == ALLIES))
	{
		return Knowledge::Visible;
	}
	if (ContainModuleInterface *contain = obj.getContain(); contain && contain->getHordeContainInterface())
	{
		Knowledge best = Knowledge::Hidden;
		if (const ContainModuleInterface::ContainedItemsList *members = contain->getContainedItemsList())
		{
			for (const Object *m : *members)
			{
				if (m && !m->isEffectivelyDead())
				{
					best = std::max(best, knowledgeOfOne(logic, viewer, *m));
				}
			}
		}
		return best;
	}
	return knowledgeOfOne(logic, viewer, obj);
}

bool isCellClear(const GameLogic &logic, const Player &viewer, float x, float y)
{
	const ShroudManager *shroud = logic.shroud();
	return !shroud || shroud->getStatusAt(viewer.getPlayerIndex(), x, y) == CELLSHROUD_CLEAR;
}
} // namespace AIFair
