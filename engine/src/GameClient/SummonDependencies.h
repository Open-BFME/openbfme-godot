// OpenBFME. GPL-3.0.
#pragma once

#include "Common/Thing/ThingFactory.h"
#include "GameClient/SummonPrewarm.h"
#include "GameLogic/Map/CastleTemplates.h"
#include "GameLogic/Module/CastleModules.h"
#include "GameLogic/Module/CombatModules.h"
#include "GameLogic/Module/SpellEffectModules.h"
#include "GameLogic/Object/Contain/HordeContainBehaviorData.h"
#include "GameLogic/ObjectCreationList.h"

#include <set>
#include <string>
#include <utility>
#include <vector>

// Presentation only. Enumerate possibilities without rolling creation lists,
// choosing a BuildVariation, or instantiating gameplay objects. The queue is
// per local cast root. Count, horde size and flood path repetition must not
// multiply the number of models prepared. False reports incomplete coverage.
template <class VisitObject, class VisitEffect>
bool visitSummonDependencies(const ThingFactory &things, const ObjectCreationListStore &lists, const std::string &name,
	bool justBuilt, const VisitObject &visitObject, const VisitEffect &visitEffect,
	CastleTemplateStore *layouts = nullptr, const std::string &side = {})
{
	// Bound loading work even for cyclic or unusually broad mod graphs.
	constexpr std::size_t maxStates = 64;
	std::vector<std::pair<const ThingTemplate *, bool>> queue;
	std::set<const ThingTemplate *> seen[2];
	bool complete = true;
	auto enqueue = [&](const std::string &child, bool built) {
		const auto *thing = things.findTemplate(child);
		if (!thing)
		{
			complete = false;
			return;
		}
		thing = thing->getFinalOverride();
		auto &states = seen[built ? 1 : 0];
		if (states.count(thing)) return;
		if (queue.size() == maxStates)
		{
			complete = false;
			return;
		}
		states.insert(thing);
		queue.emplace_back(thing, built);
	};

	enqueue(name, justBuilt);
	for (std::size_t i = 0; i < queue.size(); ++i)
	{
		const auto [thing, built] = queue[i];
		visitObject(*thing, built);
		if (const auto *field = thing->findField("BuildVariations"))
		{
			if (const auto *variants = std::get_if<std::vector<std::string>>(field))
				for (const auto &variant : *variants) enqueue(variant, built);
		}

		const auto &modules = thing->behaviorModules().nuggets();
		bool expires = false;
		for (const auto &module : modules)
		{
			if (module.name == "LifetimeUpdate") expires = true;
			// CastleBehavior::onCreate unpacks a summoned castle for the
			// owner's side. The caster itself may have no visible model.
			const auto *castle = dynamic_cast<const CastleBehaviorModuleData *>(module.data.get());
			if (castle && castle->m_summoned)
			{
				const auto *faction = castle->entryFor(side);
				std::string error;
				const auto *layout = layouts && faction && !faction->base.empty() ? layouts->find(faction->base, &error) : nullptr;
				if (!layout)
				{
					complete = false;
					continue;
				}
				for (const auto &entry : layout->entries)
					if (!entry.templateName.empty()) enqueue(entry.templateName, true);
			}
			if (const auto *group = dynamic_cast<const HordeContainBehaviorData *>(module.data.get()))
			{
				for (const auto &member : group->horde.m_transport.m_initialPayload) enqueue(member.name, false);
			}
			if (const auto *flood = dynamic_cast<const FloodUpdateModuleData *>(module.data.get()))
			{
				for (const auto &member : flood->m_members) enqueue(member.templateName, false);
			}
		}

		// Timed eggs can be visible. Their death lists drive the actual
		// summon regardless of whether their own draw module had a mesh.
		if (!expires)
		{
			// Keep the original direct OCL path for invisible intermediaries
			// whose death is triggered by something other than a timer.
			if (i != 0) continue;
			bool visible = false;
			for (const auto &module : thing->drawModules().nuggets())
			{
				const auto *draw = dynamic_cast<const W3DModelDrawModuleData *>(module.data.get());
				if (draw && visitSummonModels(*draw, false, [](const auto &, const auto &) {}))
				{
					visible = true;
					break;
				}
			}
			if (visible) continue;
		}
		for (const auto &module : modules)
		{
			const auto *death = dynamic_cast<const SlowDeathBehaviorModuleData *>(module.data.get());
			if (!death) continue;
			for (const auto &phase : death->m_fx)
				for (const auto &fx : phase) visitEffect(fx);
			for (const auto &phase : death->m_ocl)
			{
				for (const auto &listName : phase)
				{
					const auto *list = lists.findObjectCreationList(listName);
					if (!list)
					{
						complete = false;
						continue;
					}
					for (const auto &entry : list->nuggets())
					{
						if (entry.kind != OCLNugget::CREATE_OBJECT) continue;
						for (const auto &child : entry.objectNames) enqueue(child, entry.useJustBuiltFlag);
					}
				}
			}
		}
	}
	return complete;
}
