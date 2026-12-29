// OpenBFME. GPL-3.0. See AIHoldings.h (Commander v2; not a port).

#include "GameLogic/SkirmishAI/AIHoldings.h"

#include "Common/Player.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/DozerAIUpdate.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SkirmishAI/AIBattlefield.h"
#include "GameLogic/SkirmishAI/AICatalog.h"

#include <algorithm>
#include <utility>

void AIHoldings::scan(const GameLogic &logic, const Player &self, const AICatalog &catalog)
{
	workers.clear();
	buildings.clear();
	units.clear();
	unknown.clear();
	owned.assign(catalog.items().size(), 0);
	coming.assign(catalog.items().size(), 0);
	hasHome = false;
	std::pair<bool, int> dearest(false, -1);
	static const int phantom = ObjectTemplateInfoBuilder::objectStatusIndex("PHANTOM_STRUCTURE");
	for (const Object *o = logic.getFirstObject(); o; o = o->getNextObject())
	{
		// a building whose worker is still on the way is inert (dead and out of the world), but it is paid for and holds its ground
		const bool planned = o->testStatus((unsigned)phantom);
		if (o->getControllingPlayer() != &self || o->isDestroyed() || (o->isEffectivelyDead() && !planned))
		{
			continue;
		}
		if (const Object *horde = o->getHordeObject(false); horde && horde != o)
		{
			continue;
		}
		const int at = catalog.find(*o->getTemplate());
		if (at < 0)
		{
			if (o->isKindOfName("SELECTABLE") && std::find(unknown.begin(), unknown.end(), o->getTemplate()->getName()) == unknown.end())
			{
				unknown.push_back(o->getTemplate()->getName());
			}
			continue;
		}
		const AICatalog::Item &item = catalog.items()[(size_t)at];
		if (item.worker && !o->isKindOfName("SELECTABLE"))
		{
			continue; // the hidden builder of a fortress expansion: he stays there for good and takes no orders
		}
		const bool finished = !planned && !o->isUnderConstruction();
		++(finished ? owned : coming)[(size_t)at];
		if (item.worker)
		{
			const DozerAIUpdate *hands = dynamic_cast<const DozerAIUpdate *>(o->getAIUpdateInterface());
			const bool busy = !hands || hands->isAnyTaskPending() || hands->getCurrentTask() != DozerAIUpdate::DOZER_TASK_INVALID || o->getContainedBy() || !o->isInWorld();
			workers.push_back(Worker{ o, !busy, hands ? hands->taskTarget() : INVALID_ID });
		}
		else if (item.structure)
		{
			buildings.push_back(Building{ o, at, finished, planned });
			// a fortress is home whatever it costs: in some factions' data its foundation has the price
			if (const std::pair<bool, int> rank(AIBattlefield::isFortress(logic, *o->getTemplate()), item.cost); finished && rank > dearest)
			{
				dearest = rank;
				hasHome = true;
				home = *o->getPosition();
			}
		}
		else if (o->getAIUpdateInterface() && !AIBattlefield::isFixture(logic, *o->getTemplate()))
		{
			units.push_back(Unit{ o, at });
		}
		if (const ProductionUpdateInterface *queue = finished ? o->getProductionUpdate() : nullptr)
		{
			for (const ProductionEntry *e = queue->firstProduction(); e; e = queue->nextProduction(e))
			{
				const int made = e->type != PRODUCTION_UPGRADE && e->objectToProduce ? catalog.find(*e->objectToProduce) : -1;
				if (made >= 0)
				{
					++coming[(size_t)made];
				}
			}
		}
	}
}
