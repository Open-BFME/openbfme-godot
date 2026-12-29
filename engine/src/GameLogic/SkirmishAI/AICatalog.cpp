// OpenBFME. GPL-3.0.
//
// AICatalog (Commander v2): see AICatalog.h.

#include "GameLogic/SkirmishAI/AICatalog.h"

#include "Common/BuildAssistant.h"
#include "Common/PlayerTemplate.h"
#include "Common/Thing/ThingFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/Upgrade.h"
#include "GameClient/ControlBarCommands.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Economy.h"
#include "GameLogic/ExperienceLevels.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/Module/AutoDepositUpdate.h"
#include "GameLogic/Module/ObjectCreationUpgrade.h"
#include "GameLogic/Module/ReplaceSelfUpgrade.h"
#include "GameLogic/Module/TerrainResourceBehavior.h"
#include "GameLogic/Module/UpgradeModuleClasses.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"

#include <algorithm>
#include <deque>

namespace
{
std::string textField(const ThingTemplate &tt, const char *field)
{
	const FieldValue *v = tt.findField(field);
	const std::string *s = v ? std::get_if<std::string>(v) : nullptr;
	return s ? *s : std::string();
}

void addOnce(std::vector<std::string> &to, const std::string &name)
{
	if (!name.empty() && std::find(to.begin(), to.end(), name) == to.end())
	{
		to.push_back(name);
	}
}

bool makesObject(int command)
{
	return command == GUI_COMMAND_UNIT_BUILD || command == GUI_COMMAND_DOZER_CONSTRUCT || command == GUI_COMMAND_FOUNDATION_CONSTRUCT;
}

bool sellsUpgrade(int command)
{
	return command == GUI_COMMAND_OBJECT_UPGRADE || command == GUI_COMMAND_PLAYER_UPGRADE || command == GUI_COMMAND_CASTLE_UPGRADE;
}

bool isWaterOnlyTemplate(const GameLogic &logic, const ThingTemplate &tt)
{
	if (logic.economy().templateKindOf(tt, "SHIP"))
	{
		return true;
	}
	if (AIWorld *ai = const_cast<GameLogic &>(logic).aiWorld())
	{
		const LocomotorSetTemplate &sets = ai->movementInfo(tt).locomotorSets;
		if (!sets.slots().empty())
		{
			unsigned allSurfaces = 0;
			bool anyLoco = false;
			for (const auto &[cond, slot] : sets.slots())
			{
				for (const LocomotorTemplate *lt : slot.locomotors)
				{
					if (!lt) continue;
					anyLoco = true;
					allSurfaces |= lt->m_surfaces;
				}
			}
			if (anyLoco && (allSurfaces & (LOCOMOTORSURFACE_WATER | LOCOMOTORSURFACE_DEEP_WATER)) != 0
				&& (allSurfaces & (LOCOMOTORSURFACE_GROUND | LOCOMOTORSURFACE_AIR)) == 0)
			{
				return true;
			}
		}
	}
	return false;
}
} // namespace

int AICatalog::find(const ThingTemplate &tt) const
{
	return find(tt.getFinalOverride()->getName());
}

int AICatalog::find(const std::string &name) const
{
	const auto it = m_byName.find(name);
	return it == m_byName.end() ? -1 : it->second;
}

const AICatalog::Offer *AICatalog::offerToBuild(int item, const Object &worker) const
{
	const int at = find(*worker.getTemplate());
	const std::string set = worker.getCommandSetName();
	const std::vector<Offer> &makers = m_items[(size_t)item].makers;
	const auto it = std::find_if(makers.begin(), makers.end(), [&](const Offer &o) { return o.at == at && o.set == set && o.button->m_command == GUI_COMMAND_DOZER_CONSTRUCT; });
	return it == makers.end() ? nullptr : &*it;
}

void AICatalog::build(const GameLogic &logic, const PlayerTemplate &faction, const std::vector<std::string> &roots)
{
	m_items.clear();
	m_byName.clear();
	m_upgrades.clear();
	m_problems.clear();

	std::vector<std::string> spawned; // what an upgrade puts next to the item or turns it into
	auto add = [&](const std::string &name) {
		const ThingTemplate *found = name.empty() ? nullptr : logic.things().findTemplate(name);
		const ThingTemplate *tt = found ? found->getFinalOverride() : nullptr;
		if (!tt || m_byName.count(tt->getName()))
		{
			return tt ? m_byName[tt->getName()] : -1;
		}
		const int index = (int)m_items.size();
		m_byName.emplace(tt->getName(), index);
		m_items.emplace_back();
		Item &item = m_items.back();
		item.tmpl = tt;
		const Economy &economy = logic.economy();
		item.structure = economy.templateKindOf(*tt, "STRUCTURE");
		item.worker = economy.templateKindOf(*tt, "DOZER");
		item.hero = economy.templateKindOf(*tt, "HERO");
		item.horde = economy.templateKindOf(*tt, "HORDE");
		item.wall = economy.templateKindOf(*tt, "WALL_HUB") || economy.templateKindOf(*tt, "WALL_SEGMENT") || economy.templateKindOf(*tt, "WALL_UPGRADE");
		item.waterOnly = !item.structure && isWaterOnlyTemplate(logic, *tt);
		item.cost = (int)BuildAssistant::buildCost(*tt);
		item.seconds = SimMath::truncToInt32(BuildAssistant::buildTime(*tt));
		item.commandPoints = BuildAssistant::commandPoints(*tt);
		item.commandPointBonus = (int)Economy::templateInt(*tt, "CommandPointBonus");
		item.ownSet = textField(*tt, "CommandSet");
		addOnce(item.sets, item.ownSet);
		for (const ThingTemplate::Nugget &n : tt->behaviorModules().nuggets())
		{
			const ModuleData *d = n.data.get();
			if (const auto *farm = dynamic_cast<const TerrainResourceBehaviorModuleData *>(d))
			{
				item.claimRadius = farm->m_radius;
				if (farm->m_maxIncome > 0 && farm->m_incomeInterval > 0)
				{
					item.income.push_back(Income{ farm->m_maxIncome, farm->m_incomeInterval, farm->m_radius, farm->m_highPriority, farm->m_upgrade, farm->m_upgradeBonusPercent });
				}
			}
			else if (const auto *deposit = dynamic_cast<const AutoDepositUpdateModuleData *>(d))
			{
				if (deposit->m_depositAmount > 0 && deposit->m_depositTiming > 0 && !deposit->m_onlyWhenGarrisoned)
				{
					item.income.push_back(Income{ deposit->m_depositAmount, deposit->m_depositTiming, 0.0f, false, deposit->m_upgrade, deposit->m_upgradeBonusPercent });
				}
			}
			else if (const auto *set = dynamic_cast<const CommandSetUpgradeModuleData *>(d))
			{
				addOnce(item.sets, set->m_commandSet);
				if (!set->m_commandSet.empty() && set->m_commandSet != item.ownSet) // a mod's may have CommandButtons only (edain-unchained)
				{
					for (const std::string &trigger : set->m_triggeredBy)
					{
						addOnce(item.setUpgrades[set->m_commandSet], trigger);
					}
				}
			}
			else if (const auto *made = dynamic_cast<const ObjectCreationUpgradeModuleData *>(d))
			{
				addOnce(spawned, made->m_thingToSpawn);
			}
			else if (const auto *turned = dynamic_cast<const ReplaceSelfUpgradeModuleData *>(d))
			{
				for (const std::string &piece : turned->m_pieces)
				{
					addOnce(spawned, piece);
				}
			}
		}
		return index;
	};

	for (const std::string &name : roots)
	{
		add(name);
	}
	add(faction.m_startingBuilding);
	for (const std::string &name : faction.m_startingUnit)
	{
		add(name);
	}
	std::vector<std::string> heroes = faction.m_buildableHeroesMP;
	heroes.insert(heroes.end(), faction.m_buildableRingHeroesMP.begin(), faction.m_buildableRingHeroesMP.end());
	for (const std::string &name : heroes)
	{
		add(name);
	}

	std::vector<Offer> summoners; // the buttons that make or bring back a hero
	for (int at = 0; at < (int)m_items.size(); ++at)
	{
		const std::vector<std::string> sets = m_items[(size_t)at].sets; // `add` moves the items
		for (const std::string &name : sets)
		{
			const CommandSet *set = TheCommandStore ? TheCommandStore->findCommandSet(name) : nullptr;
			if (!set)
			{
				addOnce(m_problems, "command set " + name + " of " + m_items[(size_t)at].tmpl->getName() + " does not exist");
				continue;
			}
			for (int slot = 0; slot < CommandSet::MAX_BUTTONS; ++slot)
			{
				const CommandButton *b = set->getCommandButton(slot);
				if (!b)
				{
					continue;
				}
				const Offer offer{ at, name, slot, b };
				if (makesObject(b->m_command) && b->getThingTemplate())
				{
					const int made = add(b->getThingTemplate()->getName());
					if (made >= 0)
					{
						m_items[(size_t)made].makers.push_back(offer);
						Item &maker = m_items[(size_t)at];
						maker.factory = maker.factory || (maker.structure && b->m_command == GUI_COMMAND_UNIT_BUILD && !m_items[(size_t)made].worker && !m_items[(size_t)made].waterOnly);
					}
				}
				else if (b->m_command == GUI_COMMAND_REVIVE)
				{
					summoners.push_back(offer);
				}
				else if (sellsUpgrade(b->m_command))
				{
					const UpgradeTemplate *u = TheUpgradeCenter ? TheUpgradeCenter->findUpgrade(b->m_upgradeName) : nullptr;
					if (!u)
					{
						addOnce(m_problems, "upgrade " + b->m_upgradeName + " of button " + b->m_name + " does not exist");
						continue;
					}
					Upgrade &upgrade = m_upgrades[u->getUpgradeName()];
					upgrade.tmpl = u;
					upgrade.ofPlayer = u->m_type == UPGRADE_TYPE_PLAYER;
					upgrade.sellers.push_back(offer);
				}
			}
		}
		for (; !spawned.empty(); spawned.erase(spawned.begin()))
		{
			add(spawned.front());
		}
		const std::string own = m_items[(size_t)at].tmpl->getName();
		const auto *levels = TheExperienceLevelSystem ? TheExperienceLevelSystem->levelsFor(own) : nullptr;
		if (levels)
		{
			for (const ExperienceLevelTemplate *level : *levels)
			{
				for (const UpgradeTemplate *u : level->m_upgrades)
				{
					if (u && !level->m_singlePlayerOnly)
					{
						Upgrade &upgrade = m_upgrades[u->getUpgradeName()];
						upgrade.tmpl = u;
						upgrade.ofPlayer = u->m_type == UPGRADE_TYPE_PLAYER;
						upgrade.earned.emplace_back(at, level->m_rank);
					}
				}
			}
		}
	}
	for (const std::string &name : heroes)
	{
		const int hero = add(name);
		if (hero >= 0)
		{
			m_items[(size_t)hero].makers = summoners;
		}
	}

	std::vector<int> each;
	for (const Item &item : m_items)
	{
		if (!item.structure && !item.worker && !item.hero && item.cost > 0 && item.commandPoints > 0 && !item.makers.empty())
		{
			each.push_back(item.cost * 1000 / item.commandPoints);
		}
	}
	std::sort(each.begin(), each.end());
	m_pointCost = each.empty() ? 0 : each[each.size() / 2];
}
