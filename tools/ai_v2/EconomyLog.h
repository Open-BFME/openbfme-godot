// OpenBFME. GPL-3.0.
//
// EconomyLog (Commander v2, phase 2): what a player did with its economy, watched from outside in every frame. The same measure for every controller, the retail AI
// included. It only reads the game.
//
//   series    every `every` frames: frame, money earned so far, cash, command points used / allowed, income buildings, production buildings, army value, structures' value
//   idle      of the frames of all finished production buildings: how many passed with an empty queue although a unit could have been made (money, requirements, and
//             command points that no unit in another queue will take). A siege tower does not count: it cannot fight
//   timeline  what was finished when: buildings, heroes, upgrades, sciences

#pragma once

#include "Common/BuildAssistant.h"
#include "Common/Player.h"
#include "Common/Science.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/Upgrade.h"
#include "GameClient/ControlBarCommands.h"
#include "GameLogic/CommandAvailability.h"
#include "GameLogic/Economy.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AutoDepositUpdate.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/Module/TerrainResourceBehavior.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SkirmishAI/ArmyValue.h"

#include <cstdint>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

class EconomyLog
{
public:
	EconomyLog(GameLogic &logic, const Player &player, int every) : m_logic(logic), m_player(player), m_every(every) {}

	void frame()
	{
		const std::uint32_t now = m_logic.getFrame();
		int farms = 0, factories = 0;
		int points = 0; // command points: asked for once a frame, only when a building is idle
		bool counted = false;
		for (Object *o = m_logic.getFirstObject(); o; o = o->getNextObject())
		{
			if (o->getControllingPlayer() != &m_player || o->isEffectivelyDead() || o->isUnderConstruction())
			{
				continue;
			}
			const Traits &t = traitsOf(*o->getTemplate());
			if ((t.structure || t.hero || t.worker) && m_seen.insert(o->getID()).second)
			{
				m_timeline << (m_timeline.tellp() > 0 ? "," : "") << "[" << now << ",\"" << o->getTemplate()->getName() << "\"]";
				m_heroes += t.hero ? 1 : 0;
			}
			farms += t.income ? 1 : 0;
			if (t.structure && makesUnits(*o))
			{
				++factories;
				++m_factoryFrames;
				const ProductionUpdateInterface *queue = o->getProductionUpdate();
				const bool empty = queue && !queue->firstProduction();
				if (empty && !counted)
				{
					counted = true;
					points = m_player.commandPointLimit() - m_player.commandPoints().getUsage() - pointsInQueues();
				}
				if (empty && couldMakeUnit(*o, points))
				{
					++m_idleFrames;
				}
			}
		}
		noteUpgrades(now);
		if (m_every > 0 && (int)now % m_every == 0)
		{
			const ArmyValue::Totals t = ArmyValue::totalsOf(m_logic, m_player);
			m_series << (m_series.tellp() > 0 ? "," : "") << "[" << now << "," << m_player.getScoreKeeper().moneyEarned() << "," << m_player.getMoney()->countMoney() << ","
				<< m_player.commandPoints().getUsage() << "," << m_player.commandPointLimit() << "," << farms << "," << factories << "," << t.armyMilli() / 1000 << ","
				<< t.structureMilli / 1000 << "]";
		}
	}

	std::string json() const
	{
		std::ostringstream out;
		out << "{\"factoryFrames\":" << m_factoryFrames << ",\"idleFrames\":" << m_idleFrames << ",\"heroes\":" << m_heroes << ",\"upgrades\":" << m_upgrades << ",\"sciences\":" << m_player.science().sciences().size() << ",\"points\":" << m_player.science().getSciencePurchasePoints()
			<< ",\"series\":[" << m_series.str() << "],\"timeline\":[" << m_timeline.str() << "]}";
		return out.str();
	}

private:
	struct Traits
	{
		bool structure = false, hero = false, worker = false, fighter = false, income = false;
	};
	const Traits &traitsOf(const ThingTemplate &named)
	{
		const ThingTemplate *tt = named.getFinalOverride();
		const auto it = m_traits.find(tt);
		if (it != m_traits.end())
		{
			return it->second;
		}
		Traits t;
		t.structure = m_logic.economy().templateKindOf(*tt, "STRUCTURE");
		t.hero = m_logic.economy().templateKindOf(*tt, "HERO");
		t.worker = m_logic.economy().templateKindOf(*tt, "DOZER");
		t.fighter = !t.worker && !m_logic.economy().templateKindOf(*tt, "SIEGE_TOWER");
		for (const ThingTemplate::Nugget &n : tt->behaviorModules().nuggets())
		{
			const auto *farm = dynamic_cast<const TerrainResourceBehaviorModuleData *>(n.data.get());
			t.income = t.income || (farm && farm->m_maxIncome > 0);
		}
		return m_traits.emplace(tt, t).first->second;
	}
	const CommandSet *setOf(const Object &o) const { return TheCommandStore ? TheCommandStore->findCommandSet(o.getCommandSetName()) : nullptr; }
	bool isUnitButton(const CommandButton *b)
	{
		return b && b->m_command == GUI_COMMAND_UNIT_BUILD && b->getThingTemplate() && traitsOf(*b->getThingTemplate()).fighter;
	}
	bool makesUnits(const Object &o)
	{
		const CommandSet *set = setOf(o);
		for (int i = 0; set && i < CommandSet::MAX_BUTTONS; ++i)
		{
			if (isUnitButton(set->getCommandButton(i)))
			{
				return true;
			}
		}
		return false;
	}
	int pointsInQueues()
	{
		int points = 0;
		for (const Object *o = m_logic.getFirstObject(); o; o = o->getNextObject())
		{
			const ProductionUpdateInterface *queue = o->getControllingPlayer() == &m_player && !o->isEffectivelyDead() ? o->getProductionUpdate() : nullptr;
			for (const ProductionEntry *e = queue ? queue->firstProduction() : nullptr; e; e = queue->nextProduction(e))
			{
				points += e->type != PRODUCTION_UPGRADE && e->objectToProduce ? BuildAssistant::commandPoints(*e->objectToProduce) : 0;
			}
		}
		return points;
	}
	bool couldMakeUnit(Object &o, int points)
	{
		const CommandSet *set = setOf(o);
		for (int i = 0; set && i < CommandSet::MAX_BUTTONS; ++i)
		{
			const CommandButton *b = set->getCommandButton(i);
			bool unused = false;
			if (isUnitButton(b) && b->m_showButton && BuildAssistant::commandPoints(*b->getThingTemplate()) <= points && CommandAvailability::evaluate(*b, o, unused) == ButtonState::Enabled)
			{
				return true;
			}
		}
		return false;
	}
	void noteUpgrades(std::uint32_t now)
	{
		for (const GameLogic::UpgradeCompleteNotice &n : m_logic.upgradeCompleteNotices())
		{
			if (n.seq > m_lastUpgrade)
			{
				m_lastUpgrade = n.seq;
				if (n.playerIndex == m_player.getPlayerIndex() && n.upgrade)
				{
					++m_upgrades;
					m_timeline << (m_timeline.tellp() > 0 ? "," : "") << "[" << now << ",\"" << n.upgrade->getUpgradeName() << "\"]";
				}
			}
		}
		for (const ScienceType s : m_player.science().sciences())
		{
			if (m_sciences.insert(s).second && now > 1 && TheScienceStore)
			{
				m_timeline << (m_timeline.tellp() > 0 ? "," : "") << "[" << now << ",\"" << TheScienceStore->getInternalNameForScience(s) << "\"]";
			}
		}
	}

	GameLogic &m_logic;
	const Player &m_player;
	int m_every;
	std::map<const ThingTemplate *, Traits> m_traits; // looked up only
	std::set<ObjectID> m_seen;
	std::set<ScienceType> m_sciences;
	long long m_factoryFrames = 0, m_idleFrames = 0;
	int m_heroes = 0, m_upgrades = 0;
	std::uint32_t m_lastUpgrade = 0;
	std::ostringstream m_series, m_timeline;
};
