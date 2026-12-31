// OpenBFME. GPL-3.0. See AIArmyPlanner.h (Commander v2; not a port).

#include "GameLogic/SkirmishAI/AIArmyPlanner.h"

#include "Common/BuildAssistant.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/PlayerTemplate.h"
#include "Common/ScoreKeeper.h"
#include "Common/SpecialPower.h"
#include "Common/Thing/ThingFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/Upgrade.h"
#include "GameClient/ControlBarCommands.h"
#include "GameLogic/CommandAvailability.h"
#include "GameLogic/Economy.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/ObjectCreationUpgrade.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/Module/ReplaceSelfUpgrade.h"
#include "GameLogic/Module/SpawnBehavior.h"
#include "GameLogic/Module/SpecialAbilityModules.h"
#include "GameLogic/Module/UpgradeModuleClasses.h"
#include "GameLogic/Object/ExperienceTracker.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectCreationList.h"
#include "GameLogic/SkirmishAI/AIActuator.h"
#include "GameLogic/SkirmishAI/AIBattlefield.h"
#include "GameLogic/SkirmishAI/AIHoldings.h"
#include "GameLogic/SkirmishAI/AIKnowledge.h"
#include "GameLogic/SkirmishAI/AIPlan.h"
#include "GameLogic/SkirmishAI/ArmyValue.h"

#include <algorithm>
#include <climits>
#include <tuple>

namespace
{
constexpr int kDeepest = 6;   // things behind things
constexpr int kShoots = 180;  // world units: from so far a soldier shoots
constexpr int kSomeSoldiers = 500;   // resources: fewer who fight hand to hand are no line for others
constexpr int kLineWaits = 800;      // and with so many and nobody behind them
constexpr int kFirstShooters = 1300; // per mille: what the first who shoot are worth
constexpr int kHaste = 300;   // frames: a unit that has to be waited for that long is worth half of one that can be made now
constexpr int kUseless = 4;   // a unit with less than this part of the best one's worth is not made, even if it is the only one there is room for
constexpr int kPerPoint = 5;  // frames until there is room for one more command point, while farms are being built

int rootOf(long long square) // the largest r with r * r <= square
{
	long long r = 0;
	for (long long bit = 1LL << 30; bit > 0; bit >>= 1)
	{
		if ((r + bit) * (r + bit) <= square)
		{
			r += bit;
		}
	}
	return (int)r;
}

bool pressable(ButtonState s)
{
	return s == ButtonState::Enabled || s == ButtonState::CantAfford;
}

bool fights(const AICatalog::Item &item)
{
	return !item.structure && !item.worker && !item.waterOnly && item.cost > 0 && item.commandPoints > 0;
}

bool isQueued(const Object &obj, const UpgradeTemplate &u)
{
	const ProductionUpdateInterface *queue = obj.getProductionUpdate();
	for (const ProductionEntry *e = queue ? queue->firstProduction() : nullptr; e; e = queue->nextProduction(e))
	{
		if (e->type == PRODUCTION_UPGRADE && e->upgradeToResearch == &u)
		{
			return true;
		}
	}
	return false;
}
} // namespace

bool AIArmyPlanner::Key::operator<(const Key &o) const
{
	if (rank != o.rank)
	{
		return rank < o.rank;
	}
	if (evil != o.evil)
	{
		return evil < o.evil;
	}
	const int names = name.compare(o.name);
	return names != 0 ? names < 0 : held < o.held;
}

const AIArsenal::Fighter &AIArmyPlanner::fighter(const ThingTemplate &tt, const UpgradeMaskType &held, bool evil, int rank)
{
	const Key key{ tt.getFinalOverride()->getName(), held.words, rank, evil };
	const auto it = m_fighters.find(key);
	return it != m_fighters.end() ? it->second : m_fighters.emplace(key, AIArsenal::read(*m_logic, tt, held, evil, rank)).first->second;
}

const std::vector<int> &AIArmyPlanner::strengths(const AIArsenal::Fighter &own)
{
	const auto known = m_rows.find(&own);
	if (known != m_rows.end())
	{
		return known->second;
	}
	std::vector<int> row;
	row.reserve(m_foes.size());
	for (const Foe &foe : m_foes)
	{
		const auto key = std::make_pair(&own, foe.fighter);
		auto it = m_strengths.find(key);
		if (it == m_strengths.end())
		{
			it = m_strengths.emplace(key, measure(own, foe)).first;
		}
		row.push_back(it->second);
	}
	return m_rows.emplace(&own, std::move(row)).first->second;
}

const std::vector<AIActuator::Button> &AIArmyPlanner::buttonsOf(ObjectID source)
{
	const auto it = m_buttons.find(source);
	return it != m_buttons.end() ? it->second : m_buttons.emplace(source, m_act->buttons(source)).first->second;
}

int AIArmyPlanner::measure(const AIArsenal::Fighter &own, const Foe &foe) const
{
	int s = 0;
	const long long harm = AIArsenal::damagePerFrame(*m_logic, own, *foe.fighter);
	if (foe.fighter->structure) // what it razes in a minute, in the building's worth, for one resource
	{
		s = (int)std::clamp(harm * 300 * foe.fighter->cost / std::max(1, foe.fighter->health()) / own.cost, 0LL, 4500LL);
	}
	else if (harm > 0) // the trade alone never says nothing
	{
		s = (int)((long long)rootOf((long long)AIArsenal::trade(*m_logic, own, *foe.fighter) * 1000) * AIArsenal::fromAfar(own, m_plan->afar) / 1000);
	}
	return s;
}

UpgradeMaskType AIArmyPlanner::heldBy(const Object &obj) const
{
	UpgradeMaskType held = m_self->getCompletedUpgradeMask();
	held.orWith(obj.getUpgradeMask());
	return held;
}

// ---- what may come -------------------------------------------------------------------------------------------------------------------------------

int AIArmyPlanner::needOf(const AICatalog &catalog, const AICatalog::Item &item) const
{
	auto cheapest = [&](const std::vector<std::string> &names) {
		int least = INT_MAX;
		for (const std::string &name : names)
		{
			const auto u = catalog.upgrades().find(name);
			least = u != catalog.upgrades().end() && u->second.tmpl ? std::min(least, u->second.tmpl->calcCostToBuild(m_self, nullptr)) : least;
		}
		return least == INT_MAX ? 0 : least; // what cannot be bought is earned
	};
	int least = INT_MAX;
	for (const AICatalog::Offer &o : item.makers)
	{
		const AICatalog::Item &maker = catalog.items()[(size_t)o.at];
		const auto set = maker.setUpgrades.find(o.set);
		const int building = maker.structure && !maker.makers.empty() ? maker.cost : 0; // a side starts with the others
		least = std::min(least, building + (set != maker.setUpgrades.end() ? cheapest(set->second) : 0) + cheapest(o.button->m_neededUpgrade));
	}
	return item.cost + (least == INT_MAX ? 0 : least);
}

void AIArmyPlanner::weighFoes(const AIKnowledge &known)
{
	const PlayerTemplateStore &store = m_logic->players().templates();
	if (m_factions.empty())
	{
		for (int i : store.playableSideIndices())
		{
			const PlayerTemplate *side = store.getNthPlayerTemplate(i);
			AICatalog catalog;
			catalog.build(*m_logic, *side, {});
			m_factions.push_back(Faction{ side->getName(), side->m_evil, {} });
			for (const AICatalog::Item &item : catalog.items())
			{
				const bool building = item.structure && item.cost > 0 && item.factory;
				if (building || (fights(item) && !item.makers.empty()))
				{
					m_factions.back().things.push_back({ item.tmpl->getName(), needOf(catalog, item) });
				}
			}
		}
	}
	// whose units: an enemy whose things have been seen is known to be of his faction, the others may be anything
	std::vector<bool> possible(m_factions.size(), false);
	std::map<std::tuple<std::string, bool, int>, long long> seen; // (template, evil, rank) -> worth
	std::vector<bool> met((size_t)m_logic->players().getPlayerCount(), false);
	long long seenValue = 0;
	for (const auto &[id, r] : known.records())
	{
		const Player *owner = m_logic->players().getNthPlayer(r.owner);
		if (!owner || !r.tmpl || m_self->getRelationship(owner) != ENEMIES)
		{
			continue;
		}
		met[(size_t)r.owner] = true;
		if ((r.kind == AIKnowledge::Kind::Unit || r.kind == AIKnowledge::Kind::Hero) && !AIBattlefield::isFixture(*m_logic, *r.tmpl))
		{
			seen[{ r.tmpl->getFinalOverride()->getName(), owner->getPlayerTemplate() && owner->getPlayerTemplate()->m_evil, std::max(1, r.rank) }] += r.milliValue / 1000;
			seenValue += r.milliValue / 1000;
		}
	}
	for (int i = 0; i < m_logic->players().getPlayerCount(); ++i)
	{
		const Player *p = m_logic->players().getNthPlayer(i);
		if (!p || !p->getPlayerTemplate() || m_self->getRelationship(p) != ENEMIES)
		{
			continue;
		}
		const auto faction = std::find_if(m_factions.begin(), m_factions.end(), [&](const Faction &f) { return f.name == p->getPlayerTemplate()->getName(); });
		if (faction == m_factions.end())
		{
			continue; // the creeps
		}
		if (met[(size_t)i])
		{
			possible[(size_t)(faction - m_factions.begin())] = true;
		}
		else
		{
			possible.assign(possible.size(), true);
		}
	}
	struct Guess
	{
		std::string name;
		bool evil;
		long long weight;
	};
	std::vector<Guess> prior;
	// what he can have paid by now: early on that is what his first building makes
	const long long paid = ((long long)m_logic->settings().defaultStartingCash + m_self->getScoreKeeper().moneyEarned()) * m_plan->foeShare / 1000;
	for (size_t f = 0; f < m_factions.size(); ++f)
	{
		for (const Faction::Thing &thing : m_factions[f].things)
		{
			if (possible[f] && std::none_of(prior.begin(), prior.end(), [&](const Guess &g) { return g.name == thing.name; }))
			{
				prior.push_back(Guess{ thing.name, m_factions[f].evil, 1 + std::max(0LL, paid - thing.need) });
			}
		}
	}
	m_foes.clear();
	long long units = 0; // the weights of all
	int buildings = 0;
	std::vector<long long> weights;
	for (const Guess &g : prior)
	{
		const ThingTemplate *tt = m_logic->things().findTemplate(g.name);
		if (tt)
		{
			m_foes.push_back(Foe{ &fighter(*tt, UpgradeMaskType{}, g.evil), 0, 0 });
			weights.push_back(g.weight);
			buildings += m_foes.back().fighter->structure ? 1 : 0;
			units += m_foes.back().fighter->structure ? 0 : g.weight;
		}
	}
	const long long total = std::max(1LL, m_plan->priorWorth + seenValue);
	const int effStructShare = std::clamp(m_plan->structureShare + m_means.structureShareBoost, 0, 550);
	for (size_t i = 0; i < m_foes.size(); ++i)
	{
		const long long guessed = (long long)(1000 - effStructShare) * 1000 * m_plan->priorWorth / total;
		m_foes[i].weight = m_foes[i].fighter->structure ? effStructShare * 1000 / std::max(1, buildings) : (int)(guessed * weights[i] / std::max(1LL, units));
	}
	for (const auto &[what, worth] : seen)
	{
		const ThingTemplate *tt = m_logic->things().findTemplate(std::get<0>(what));
		if (tt && worth > 0)
		{
			m_foes.push_back(Foe{ &fighter(*tt, UpgradeMaskType{}, std::get<1>(what), std::get<2>(what)), (int)((long long)(1000 - effStructShare) * 1000 * worth / total), 0 });
		}
	}
	std::vector<const AIArsenal::Fighter *> row;
	for (const Foe &foe : m_foes)
	{
		row.push_back(foe.fighter);
	}
	if (row != m_rowFoes)
	{
		m_rowFoes = std::move(row);
		m_rows.clear();
	}
}

void AIArmyPlanner::coverFoes()
{
	m_own.clear();
	m_ownMeleeVal = 0;
	m_ownRangedVal = 0;
	auto isRangedSupport = [&](const AICatalog::Item &it, const AIArsenal::Fighter &f) { return !it.hero && !it.structure && !m_logic->economy().templateKindOf(*it.tmpl, "SIEGEENGINE") && shoots(f); };
	for (const AIHoldings::Unit &u : m_have->units)
	{
		const int value = (int)(ArmyValue::milliValue(*u.obj) / 1000);
		if (value > 0)
		{
			const ExperienceTracker *level = u.obj->getExperienceTracker();
			m_own.push_back(Own{ u.obj, u.item, value, &fighter(*u.obj->getTemplate(), heldBy(*u.obj), m_evil, level ? std::max(1, level->getRank()) : 1) });
			const AICatalog::Item &it = m_catalog->items()[(size_t)u.item];
			if (!it.hero && !it.structure)
			{
				const AIArsenal::Fighter &f = fighter(*it.tmpl, heldBy(*u.obj), m_evil);
				if (isRangedSupport(it, f)) m_ownRangedVal += value;
				else if (!m_logic->economy().templateKindOf(*it.tmpl, "SIEGEENGINE")) m_ownMeleeVal += value;
			}
		}
	}
	for (size_t i = 0; i < m_have->coming.size(); ++i)
	{
		const AICatalog::Item &it = m_catalog->items()[i];
		if (m_have->coming[i] > 0 && fights(it) && !it.hero)
		{
			const long long val = (long long)m_have->coming[i] * it.cost;
			const AIArsenal::Fighter &f = fighter(*it.tmpl, m_self->getCompletedUpgradeMask(), m_evil);
			if (isRangedSupport(it, f)) m_ownRangedVal += val;
			else if (!m_logic->economy().templateKindOf(*it.tmpl, "SIEGEENGINE")) m_ownMeleeVal += val;
		}
	}
	for (Foe &foe : m_foes)
	{
		foe.cover = m_plan->coverBase;
	}
	auto cover = [&](long long value, const AIArsenal::Fighter &by) {
		const std::vector<int> &row = strengths(by);
		for (size_t f = 0; f < m_foes.size(); ++f)
		{
			m_foes[f].cover += value * row[f] / 1000;
		}
	};
	for (const Own &u : m_own)
	{
		cover(u.value, *u.fighter);
	}
	for (size_t i = 0; i < m_have->coming.size(); ++i)
	{
		const AICatalog::Item &item = m_catalog->items()[i];
		if (m_have->coming[i] > 0 && fights(item))
		{
			cover((long long)m_have->coming[i] * item.cost, fighter(*item.tmpl, m_self->getCompletedUpgradeMask(), m_evil));
		}
	}
}

// ---- rates -----------------------------------------------------------------------------------------------------------------------------------------

// the Thrall Master's kind: the upgrade presses the button of a power (DoCommandUpgrade), and the power puts a battalion in the unit's place
std::vector<AIArmyPlanner::Summon> AIArmyPlanner::summonsOf(const ThingTemplate &tt) const
{
	std::vector<Summon> summons;
	const auto &modules = tt.getFinalOverride()->behaviorModules().nuggets();
	for (const ThingTemplate::Nugget &n : modules)
	{
		const auto *does = dynamic_cast<const DoCommandUpgradeModuleData *>(n.data.get());
		const CommandButton *button = does && TheCommandStore && !does->m_getUpgradeCommandButtonName.empty() ? TheCommandStore->findCommandButton(does->m_getUpgradeCommandButtonName) : nullptr;
		const SpecialPowerTemplate *called = button ? CommandAvailability::specialPowerOf(*button) : nullptr;
		for (const ThingTemplate::Nugget &m : modules)
		{
			const auto *power = called ? dynamic_cast<const SummonReplacementSpecialAbilityUpdateModuleData *>(m.data.get()) : nullptr;
			if (!power || power->m_specialPowerTemplate != called)
			{
				continue;
			}
			Summon s;
			s.what = m_logic->things().findTemplate(power->m_mountedTemplate);
			s.cost = INT_MAX;
			for (const std::string &name : does->m_triggeredBy)
			{
				if (const UpgradeTemplate *u = Player::resolveUpgrade(name, false))
				{
					s.upgrades.push_back(name);
					s.cost = std::min(s.cost, u->calcCostToBuild(m_self, nullptr));
				}
			}
			if (s.what && !s.upgrades.empty())
			{
				summons.push_back(std::move(s));
			}
		}
	}
	return summons;
}

// the unit's price is the battalion's, with what the call costs
int AIArmyPlanner::rateOfSummon(const AICatalog::Item &item, const Summon &summon)
{
	const int cost = std::max(1, item.cost + summon.cost);
	const Key key{ summon.what->getFinalOverride()->getName() + " for " + std::to_string(cost), m_self->getCompletedUpgradeMask().words, 1, m_evil };
	auto it = m_fighters.find(key);
	if (it == m_fighters.end())
	{
		it = m_fighters.emplace(key, AIArsenal::read(*m_logic, *summon.what, m_self->getCompletedUpgradeMask(), m_evil)).first;
		it->second.cost = cost;
	}
	const std::vector<int> &row = strengths(it->second);
	long long sum = 0;
	for (size_t f = 0; f < m_foes.size(); ++f)
	{
		sum += (long long)m_foes[f].weight * row[f] / std::max(1LL, m_foes[f].cover);
	}
	const int points = std::max(item.commandPoints, BuildAssistant::commandPoints(*summon.what));
	sum = sum * cost / std::max(1LL, cost + (long long)points * m_means.pointPrice / 1000);
	return (int)std::min<long long>(mixed(sum, it->second), INT_MAX);
}

bool AIArmyPlanner::shoots(const AIArsenal::Fighter &fighter)
{
	return fighter.range >= kShoots && std::none_of(fighter.men.begin(), fighter.men.end(), [](const AIArsenal::Man &m) {
		return std::any_of(m.weapons.begin(), m.weapons.end(), [](const AIArsenal::Weapon &w) { return w.ground && w.minRange > 0; });
	});
}

// Combined arms: a duel knows nothing of the line that keeps the enemy off those who shoot, and the share of buildings among the foes is no work for them
long long AIArmyPlanner::mixed(long long rate, const AIArsenal::Fighter &fighter) const
{
	const bool shooter = shoots(fighter);
	if (shooter && m_ownMeleeVal >= kSomeSoldiers && m_ownRangedVal * 1000 < m_ownMeleeVal * m_plan->shooters)
	{
		const int buildings = std::clamp(m_plan->structureShare + m_means.structureShareBoost, 0, 550);
		return rate * (1000LL * 1000 / std::max(450, 1000 - buildings)) / 1000 * (m_ownRangedVal == 0 && m_ownMeleeVal >= kLineWaits ? std::max(kFirstShooters, m_plan->shootMore) : m_plan->shootMore) / 1000;
	}
	const bool plenty = m_ownRangedVal >= kSomeSoldiers + 100 && m_ownRangedVal * 1000 > m_ownMeleeVal * (m_plan->shooters + 200);
	return !plenty ? rate : shooter ? rate * 1000 / AIArsenal::fromAfar(fighter, m_plan->afar) : rate * 1250 / 1000; // who shoots without a line in front is reached
}

std::vector<AIArmyPlanner::Call> AIArmyPlanner::calls()
{
	std::vector<Call> out;
	int money = m_means.spare;
	for (const AIHoldings::Unit &u : m_have->units)
	{
		const ProductionUpdateInterface *queue = u.obj->getProductionUpdate();
		const std::vector<Summon> summons = queue && queue->firstProduction() ? std::vector<Summon>() : summonsOf(*u.obj->getTemplate());
		if (summons.empty())
		{
			continue;
		}
		const AICatalog::Item &item = m_catalog->items()[(size_t)u.item];
		Call best;
		long long most = 0;
		for (const AIActuator::Button &b : buttonsOf(u.obj->getID()))
		{
			for (const Summon &s : summons)
			{
				if (b.state != ButtonState::Enabled || b.button->m_command != GUI_COMMAND_OBJECT_UPGRADE || s.cost > money || std::find(s.upgrades.begin(), s.upgrades.end(), b.button->m_upgradeName) == s.upgrades.end())
				{
					continue;
				}
				// the unit is paid already: what the battalion is worth, less what other soldiers would be worth for the price of the call
				const long long gain = (long long)rateOfSummon(item, s) * (item.cost + s.cost) - (long long)m_unitRate * s.cost;
				if (gain > most)
				{
					most = gain;
					best = Call{ u.obj->getID(), b.slot, s.cost, s.what->getName() };
				}
			}
		}
		if (best.slot >= 0)
		{
			money -= best.cost;
			out.push_back(best);
		}
	}
	return out;
}

int AIArmyPlanner::rateOf(int item)
{
	if (item >= 0 && (size_t)item < m_rateCache.size() && m_rateCache[(size_t)item] >= 0)
	{
		return m_rateCache[(size_t)item];
	}
	const AICatalog::Item &what = m_catalog->items()[(size_t)item];
	const AIArsenal::Fighter &baseF = fighter(*what.tmpl, m_self->getCompletedUpgradeMask(), m_evil);
	auto scoreFighter = [&](const AIArsenal::Fighter &f, int extraCost, int effCp) -> long long {
		const std::vector<int> &row = strengths(f);
		long long sum = 0;
		for (size_t i = 0; i < m_foes.size(); ++i)
		{
			sum += (long long)m_foes[i].weight * row[i] / std::max(1LL, m_foes[i].cover);
		}
		const long long totalCost = std::max(1, what.cost + extraCost);
		const long long price = totalCost + (long long)effCp * m_means.pointPrice / 1000;
		return sum * totalCost / std::max(1LL, price);
	};
	const bool mixes = !what.hero && !what.structure && !m_logic->economy().templateKindOf(*what.tmpl, "SIEGEENGINE");
	const long long own = scoreFighter(baseF, 0, what.commandPoints);
	long long bestSum = mixes ? mixed(own, baseF) : own;
	// Who calls a battalion (ObjectCreationUpgrade, OCL, ReplaceSelfUpgrade, SpawnBehavior) is worth what he calls: the mean of the summons that cost no more than
	// 150, so that a single dear one does not decide
	long long spawnSum = 0;
	int spawnOpts = 0;
	auto evalSpawn = [&](const std::string &spawnName, const std::vector<std::string> &trigs, int spawnCount) {
		if (spawnName.empty() || trigs.empty()) return;
		const ThingTemplate *spTmpl = m_logic->things().findTemplate(spawnName);
		if (!spTmpl) return;
		int extraCost = INT_MAX;
		for (const std::string &tn : trigs)
		{
			const auto uit = m_catalog->upgrades().find(tn);
			if (uit != m_catalog->upgrades().end() && uit->second.tmpl && !uit->second.ofPlayer)
			{
				extraCost = std::min(extraCost, uit->second.tmpl->calcCostToBuild(m_self, nullptr));
			}
			else if (const UpgradeTemplate *ut = TheUpgradeCenter ? TheUpgradeCenter->findUpgrade(tn) : nullptr)
			{
				if (ut->getUpgradeType() != UPGRADE_TYPE_PLAYER)
				{
					extraCost = std::min(extraCost, ut->calcCostToBuild(m_self, nullptr));
				}
			}
		}
		if (extraCost > 150) return;
		const int totalCost = std::max(1, what.cost + extraCost);
		const int effCp = std::max(what.commandPoints, BuildAssistant::commandPoints(*spTmpl));
		const UpgradeMaskType held = m_self->getCompletedUpgradeMask();
		const Key cacheKey{ spTmpl->getFinalOverride()->getName() + "#S" + std::to_string(totalCost) + "x" + std::to_string(spawnCount), held.words, 1, m_evil };
		auto fit = m_fighters.find(cacheKey);
		if (fit == m_fighters.end())
		{
			AIArsenal::Fighter sf = AIArsenal::read(*m_logic, *spTmpl, held, m_evil, 1);
			sf.cost = totalCost;
			if (spawnCount > 1 && sf.men.size() == 1 && sf.men[0].count == 1)
			{
				sf.men[0].count = spawnCount;
			}
			fit = m_fighters.emplace(cacheKey, std::move(sf)).first;
		}
		if (fit->second.health() <= 0) return;
		const long long rate = scoreFighter(fit->second, extraCost, effCp);
		spawnSum += mixes ? mixed(rate, fit->second) : rate;
		++spawnOpts;
	};
	for (const ThingTemplate::Nugget &n : what.tmpl->getFinalOverride()->behaviorModules().nuggets())
	{
		if (const auto *ocu = dynamic_cast<const ObjectCreationUpgradeModuleData *>(n.data.get()))
		{
			if (!ocu->m_thingToSpawn.empty()) evalSpawn(ocu->m_thingToSpawn, ocu->m_triggeredBy, 1);
			if (!ocu->m_upgradeObject.empty() && TheObjectCreationListStore)
			{
				if (const ObjectCreationList *ocl = TheObjectCreationListStore->findObjectCreationList(ocu->m_upgradeObject))
				{
					for (const OCLNugget &on : ocl->nuggets())
					{
						if (!on.objectNames.empty()) evalSpawn(on.objectNames.front(), ocu->m_triggeredBy, std::max(1, on.count));
					}
				}
			}
		}
		else if (const auto *rsu = dynamic_cast<const ReplaceSelfUpgradeModuleData *>(n.data.get()))
		{
			if (!rsu->m_pieces.empty()) evalSpawn(rsu->m_pieces.front(), rsu->m_triggeredBy, 1);
		}
		else if (const auto *sb = dynamic_cast<const SpawnBehaviorModuleData *>(n.data.get()))
		{
			if (!sb->m_spawnTemplateNames.empty()) evalSpawn(sb->m_spawnTemplateNames.front(), sb->m_triggeredBy, std::max(1, sb->m_spawnNumber));
		}
	}
	if (spawnOpts > 0)
	{
		bestSum = std::max(bestSum, spawnSum / spawnOpts);
	}
	for (const Summon &s : summonsOf(*what.tmpl)) // a battalion that shoots counts as one
	{
		bestSum = std::max<long long>(bestSum, rateOfSummon(what, s));
	}
	const int out = (int)std::min<long long>(what.hero ? bestSum * m_plan->heroWorth / 1000 : bestSum, INT_MAX);
	if (item >= 0 && (size_t)item < m_rateCache.size())
	{
		m_rateCache[(size_t)item] = out;
	}
	return out;
}

int AIArmyPlanner::gainOf(const Own &u, const UpgradeTemplate &with)
{
	const auto key = std::make_pair(u.fighter, &with);
	auto it = m_gains.find(key);
	if (it == m_gains.end())
	{
		const ExperienceTracker *level = u.obj->getExperienceTracker();
		UpgradeMaskType then = heldBy(*u.obj);
		then.orWith(with.grantMask());
		const AIArsenal::Fighter &after = fighter(*u.obj->getTemplate(), then, m_evil, level ? std::max(1, level->getRank()) : 1);
		const std::vector<int> &now = strengths(*u.fighter), &better = strengths(after);
		long long sum = 0;
		for (size_t f = 0; &after != u.fighter && f < m_foes.size(); ++f)
		{
			sum += (long long)m_foes[f].weight * (better[f] - now[f]) / std::max(1LL, m_foes[f].cover);
		}
		it = m_gains.emplace(key, sum).first;
	}
	return (int)std::clamp<long long>(it->second * u.value / 1000, INT_MIN, INT_MAX);
}

int AIArmyPlanner::factoryRate(int building) const
{
	int best = 0;
	for (size_t i = 0; i < m_catalog->items().size(); ++i)
	{
		const AICatalog::Item &unit = m_catalog->items()[i];
		for (const AICatalog::Offer &o : unit.makers)
		{
			if (o.at == building && fights(unit) && o.button->m_command == GUI_COMMAND_UNIT_BUILD && o.button->m_neededUpgrade.empty() && o.set == m_catalog->items()[(size_t)building].ownSet)
			{
				const int rate = const_cast<AIArmyPlanner *>(this)->rateOf((int)i); // fills the memory only
				best = std::max(best, (int)((long long)rate * kHaste / (kHaste + unitWait(unit.cost))));
			}
		}
	}
	return best;
}

// ---- what is behind what ------------------------------------------------------------------------------------------------------------------------------

AIArmyPlanner::Step AIArmyPlanner::toBuild(int item, int depth)
{
	Step step;
	if (depth > kDeepest)
	{
		return step;
	}
	if (m_have->coming[(size_t)item] > 0)
	{
		step.possible = step.waiting = true;
		return step;
	}
	const AICatalog::Item &what = m_catalog->items()[(size_t)item];
	for (const AIHoldings::Worker &w : m_have->workers)
	{
		const AICatalog::Offer *o = m_catalog->offerToBuild(item, *w.obj);
		if (!o)
		{
			continue;
		}
		step.cost = BuildAssistant::calcCostToBuild(*what.tmpl, m_self, w.obj, -1);
		step.next.kind = Choice::Kind::Build;
		step.next.item = item;
		step.next.cost = step.cost;
		if (w.free)
		{
			const std::vector<AIActuator::Button> &buttons = buttonsOf(w.obj->getID());
			step.possible = std::any_of(buttons.begin(), buttons.end(), [&](const AIActuator::Button &b) { return b.slot == o->slot && pressable(b.state); });
			step.next.ready = true;
			return step;
		}
		step.possible = true;
	}
	return step;
}

AIArmyPlanner::Step AIArmyPlanner::toHave(const std::string &name, const Object *where, int whereItem, int depth)
{
	Step best;
	const auto it = m_catalog->upgrades().find(name);
	const UpgradeTemplate *u = it != m_catalog->upgrades().end() ? it->second.tmpl : Player::resolveUpgrade(name, false);
	if (!u || depth > kDeepest)
	{
		return best;
	}
	const bool ofPlayer = u->getUpgradeType() == UPGRADE_TYPE_PLAYER;
	if (ofPlayer ? m_self->hasUpgradeComplete(u) : where && where->hasUpgrade(u))
	{
		best.possible = true;
		return best;
	}
	if (ofPlayer ? m_self->hasUpgradeInProduction(u) : where && isQueued(*where, *u))
	{
		best.possible = best.waiting = true;
		return best;
	}
	if (it == m_catalog->upgrades().end())
	{
		return best;
	}
	for (const AICatalog::Offer &o : it->second.sellers)
	{
		if (!ofPlayer && o.at != whereItem)
		{
			continue;
		}
		Step step = toPress(o, ofPlayer ? nullptr : where, depth + 1);
		if (!step.possible)
		{
			continue;
		}
		const int price = u->calcCostToBuild(m_self, where);
		if (step.cost == 0 && !step.waiting)
		{
			step.next.kind = Choice::Kind::Press;
			step.next.upgrade = u;
			step.next.cost = price;
		}
		step.cost += price;
		if (!best.possible || step.cost < best.cost)
		{
			best = step;
		}
	}
	return best;
}

// `cost` 0 and not `waiting`: the button can be pressed now (next.seller, next.slot)
AIArmyPlanner::Step AIArmyPlanner::toPress(const AICatalog::Offer &o, const Object *on, int depth)
{
	Step best;
	if (depth > kDeepest)
	{
		return best;
	}
	auto missing = [&](const Object *at) {
		Step step;
		step.possible = true;
		auto need = [&](const Step &s) {
			if (step.cost == 0 && !step.waiting)
			{
				step.next = s.next;
			}
			step.possible = step.possible && s.possible;
			step.waiting = step.waiting || (s.waiting && step.cost == 0);
			step.cost += s.cost;
		};
		auto cheapestOf = [&](const std::vector<std::string> &names) {
			Step cheapest;
			for (const std::string &name : names)
			{
				const Step s = toHave(name, at, o.at, depth + 1);
				if (s.possible && (!cheapest.possible || s.cost < cheapest.cost))
				{
					cheapest = s;
				}
			}
			return cheapest;
		};
		const AICatalog::Item &item = m_catalog->items()[(size_t)o.at];
		if (!at)
		{
			need(toBuild(o.at, depth + 1));
		}
		if (at ? at->getCommandSetName() != o.set : o.set != item.ownSet)
		{
			const auto triggers = item.setUpgrades.find(o.set);
			need(triggers == item.setUpgrades.end() ? Step() : cheapestOf(triggers->second));
		}
		if (o.button->hasOption(COMMAND_OPTION_NEED_UPGRADE) && !o.button->m_neededUpgrade.empty())
		{
			if (o.button->m_neededUpgradeAny)
			{
				need(cheapestOf(o.button->m_neededUpgrade));
			}
			else
			{
				for (const std::string &name : o.button->m_neededUpgrade)
				{
					need(toHave(name, at, o.at, depth + 1));
				}
			}
		}
		if (step.possible && at && step.cost == 0 && !step.waiting)
		{
			step.possible = false;
			for (const AIActuator::Button &b : buttonsOf(at->getID()))
			{
				step.possible = step.possible || (b.slot == o.slot && pressable(b.state));
			}
			step.next.seller = at->getID();
			step.next.slot = o.slot;
			step.next.ready = true;
		}
		return step;
	};
	if (on)
	{
		return missing(on);
	}
	bool standing = false;
	for (const AIHoldings::Building &b : m_have->buildings)
	{
		if (b.item == o.at && b.finished)
		{
			standing = true;
			const Step step = missing(b.obj);
			if (step.possible && (!best.possible || step.cost < best.cost || (step.cost == best.cost && best.waiting && !step.waiting)))
			{
				best = step;
			}
		}
	}
	return standing || !m_catalog->items()[(size_t)o.at].structure ? best : missing(nullptr);
}

// ---- the choices ---------------------------------------------------------------------------------------------------------------------------------------

void AIArmyPlanner::chooseUnit()
{
	std::vector<std::pair<Choice, bool>> all; // and whether its building has nothing else to do
	int offered = 0;
	m_offered.clear();
	// the engine charges command points when a unit stands: a button can be pressed for more than there are, but the unit is paid and then stands still in the queue
	// until there is room, and everything behind it with it (ProductionUpdate::update)
	const int points = m_means.freePoints + m_means.pointsRising - m_reserved;
	const bool capSiege = m_means.structureShareBoost < 0;
	for (const AIHoldings::Building &b : m_have->buildings)
	{
		const ProductionUpdateInterface *queue = b.finished && m_catalog->items()[(size_t)b.item].factory ? b.obj->getProductionUpdate() : nullptr;
		if (!queue)
		{
			continue;
		}
		const ProductionEntry *e = queue->firstProduction();
		const bool free = !e || (queue->getProductionCount() == 1 && e->percentComplete >= 90.0f);
		for (const AIActuator::Button &button : buttonsOf(b.obj->getID()))
		{
			const ThingTemplate *what = button.button->m_command == GUI_COMMAND_UNIT_BUILD ? button.button->getThingTemplate() : nullptr;
			const int item = what ? m_catalog->find(*what) : -1;
			if (item < 0 || !fights(m_catalog->items()[(size_t)item]) || !pressable(button.state))
			{
				continue;
			}
			// the strategist has engines enough
			if (capSiege && m_logic->economy().templateKindOf(*what, "SIEGEENGINE"))
			{
				continue;
			}
			const int rate = rateOf(item);
			offered = std::max(offered, rate);
			m_offered.push_back(item);
			if (button.commandPointsShort || m_catalog->items()[(size_t)item].commandPoints > points)
			{
				continue;
			}
			Choice c;
			c.kind = Choice::Kind::Press;
			c.item = item;
			c.seller = b.obj->getID();
			c.slot = button.slot;
			c.cost = BuildAssistant::calcCostToBuild(*what, m_self, b.obj, -1);
			c.ready = true;
			c.rate = rate;
			c.goal = what->getName();
			all.emplace_back(c, free);
		}
	}
	all.erase(std::remove_if(all.begin(), all.end(), [&](const auto &c) { return c.first.rate < offered / kUseless; }), all.end());
	int cheapest = INT_MAX;
	for (const auto &[c, free] : all)
	{
		cheapest = std::min(cheapest, c.cost);
	}
	m_unit = m_dear = Choice();
	m_unitRate = 0;
	const int money = (int)std::min<long long>(m_self->getMoney()->countMoney(), INT_MAX);
	int bestNow = 0;
	// what costs more than a minute earns is saved for beside the others (m_dear), so that the production buildings do not wait for it
	const int unitCostCap = std::max(cheapest, m_means.minute);
	for (const auto &[c, free] : all)
	{
		if (c.cost > unitCostCap)
		{
			m_dear = c.rate > m_dear.rate ? c : m_dear;
			continue;
		}
		m_unitRate = std::max(m_unitRate, c.rate);
		const int now = (int)((long long)c.rate * kHaste / (kHaste + unitWait(std::max(0, c.cost - money))));
		if (free && now > bestNow)
		{
			bestNow = now;
			m_unit = c;
		}
	}
}

std::string AIArmyPlanner::ranking() const
{
	std::vector<std::pair<int, std::string>> units, foes;
	for (int item : m_offered)
	{
		const AICatalog::Item &what = m_catalog->items()[(size_t)item];
		const std::pair<int, std::string> entry{ m_rateCache[(size_t)item], what.tmpl->getName() + " " + std::to_string(what.cost) + "/" + std::to_string(what.commandPoints) };
		if (std::find(units.begin(), units.end(), entry) == units.end())
		{
			units.push_back(entry);
		}
	}
	for (const Foe &f : m_foes)
	{
		foes.emplace_back(f.weight, f.fighter->structure ? "a building" : "a unit of " + std::to_string(f.fighter->cost) + " covered " + std::to_string(f.cover));
	}
	std::string text;
	for (auto *list : { &units, &foes })
	{
		std::stable_sort(list->begin(), list->end(), [](const auto &a, const auto &b) { return a.first > b.first; });
		for (size_t i = 0; i < std::min<size_t>(list->size(), 5); ++i)
		{
			text += (i > 0 ? ", " : text.empty() ? "" : " | against ") + (*list)[i].second + ": " + std::to_string((*list)[i].first);
		}
	}
	return text;
}

int AIArmyPlanner::unitWait(int cost) const
{
	return (int)std::min(100000LL, (long long)cost * 300 / std::max(1, m_means.minute));
}

int AIArmyPlanner::wait(int cost) const
{
	return (int)std::min<long long>((long long)std::max(0, cost - m_means.saved) * 300 / std::max(1, m_means.saving), 100000);
}

void AIArmyPlanner::consider(Choice c, long long total, int delay)
{
	if (!m_means.allowExpensiveLater && c.cost > 750)
	{
		return;
	}
	const int horizon = std::max(1, m_plan->armyHorizon);
	c.rate = (int)((long long)c.rate * horizon / (horizon + std::max(delay, wait((int)std::min<long long>(total, INT_MAX)))));
	if (c.kind != Choice::Kind::None && c.rate > 0)
	{
		m_options.push_back(Option{ c, delay });
	}
}

void AIArmyPlanner::decide()
{
	const Option *best = nullptr, *meanwhile = nullptr;
	for (const Option &o : m_options)
	{
		best = !best || o.what.rate > best->what.rate ? &o : best;
	}
	if (best && !best->what.ready && best->delay > 0) // there is no room for it yet: what can be paid now and earned back until there is
	{
		const long long left = m_means.saved + (long long)m_means.saving * best->delay / 300 - best->what.cost;
		for (const Option &o : m_options)
		{
			const bool can = o.what.ready && o.delay == 0 && o.what.cost <= std::min<long long>(left, m_means.saved);
			meanwhile = can && (!meanwhile || o.what.rate > meanwhile->what.rate) ? &o : meanwhile;
		}
	}
	m_investment = meanwhile ? meanwhile->what : best ? best->what : Choice();
}

void AIArmyPlanner::chooseInvestment()
{
	m_options.clear();
	consider(m_dear, m_dear.cost);
	const long long budget = (long long)m_means.income * m_plan->armyHorizon / 300;
	long long armyWorth = 1000;
	for (const Own &u : m_own)
	{
		armyWorth += u.value;
	}
	// an upgrade needs no command points and multiplies with the others; strengths are roots of a trade, which hides about a third of its gain (1350 below)
	const long long later = 1000 + std::min(2500LL, budget * 1150 / armyWorth); // per mille: today's units and those to come
	int ownHeroes = 0;
	for (size_t i = 0; i < m_catalog->items().size(); ++i)
	{
		if (m_catalog->items()[i].hero) ownHeroes += m_have->owned[i] + m_have->coming[i];
	}

	struct SharedTech
	{
		Choice next;
		long long bestAmortGains = 0;
		long long sumGains = 0;
		long long bestAmortPrices = 0;
		long long bestExtraCost = 0;
		int count = 0;
	};
	std::map<std::tuple<int, int, std::string>, SharedTech> sharedTech; // by the upgrade's name: it is walked below, and of two that are worth the same the first is taken

	for (const auto &[name, u] : m_catalog->upgrades())
	{
		if (!u.tmpl || (u.ofPlayer && (m_self->hasUpgradeComplete(u.tmpl) || m_self->hasUpgradeInProduction(u.tmpl))))
		{
			continue;
		}
		long long gains = 0, prices = 0;
		int bestGain = 0;
		Choice direct;
		Step chain;
		for (const Own &own : m_own)
		{
			const AICatalog::Offer *offer = nullptr;
			for (const AICatalog::Offer &o : u.sellers)
			{
				offer = !offer && o.at == own.item && o.set == own.obj->getCommandSetName() ? &o : offer;
			}
			if (!u.ofPlayer && (!offer || own.obj->hasUpgrade(u.tmpl) || isQueued(*own.obj, *u.tmpl)))
			{
				continue;
			}
			const int gain = gainOf(own, *u.tmpl);
			if (gain <= 0)
			{
				continue;
			}
			gains += gain;
			if (u.ofPlayer)
			{
				continue;
			}
			const int price = std::max(1, u.tmpl->calcCostToBuild(m_self, own.obj));
			prices += price;
			if (gain > bestGain)
			{
				bestGain = gain;
				const Step step = toPress(*offer, own.obj, 1);
				if (!step.possible)
				{
					continue;
				}
				chain = step;
				direct = Choice();
				if (step.cost == 0 && !step.waiting)
				{
					direct = step.next;
					direct.kind = Choice::Kind::Press;
					direct.upgrade = u.tmpl;
					direct.cost = price;
					// an upgrade that costs more than the squad that gets it counts for less: it dies with the squad
					const long long unitFitPm = own.value < price ? (1000LL * std::max(1, own.value) / price) : 1000LL;
					direct.rate = (int)std::min<long long>((long long)gain * 1350 / price * unitFitPm / 1000, INT_MAX);
					direct.goal = name + " on " + m_catalog->items()[(size_t)own.item].tmpl->getName();
				}
			}
		}
		if (gains <= 0)
		{
			continue;
		}
		if (direct.kind != Choice::Kind::None)
		{
			consider(direct, direct.cost);
			continue;
		}
		if (u.ofPlayer)
		{
			chain = toHave(name, nullptr, -1, 1);
		}
		if (chain.possible && !chain.waiting && chain.cost > 0)
		{
			Choice c = chain.next;
			c.rate = (int)std::min<long long>(gains * 1350 / 1000 * later / std::max(1LL, prices * later / 1000 + chain.cost), INT_MAX);
			c.goal = name;
			consider(c, chain.cost);

			// a building, or a level of one, that several upgrades wait for: they share its price, and the best of them is not made worse by the weak ones
			if (chain.next.kind == Choice::Kind::Build || (chain.next.kind == Choice::Kind::Press && chain.next.upgrade != nullptr && chain.cost > chain.next.cost))
			{
				const auto key = std::make_tuple((int)chain.next.kind, chain.next.item, chain.next.upgrade ? chain.next.upgrade->getUpgradeName() : std::string());
				SharedTech &st = sharedTech[key];
				const long long extra = std::max(0, chain.cost - chain.next.cost);
				const long long scoreCur = gains * 1000 / std::max(1LL, prices * later / 1000 + extra + chain.next.cost / 2);
				const long long scoreBest = st.count > 0 ? (st.bestAmortGains * 1000 / std::max(1LL, st.bestAmortPrices * later / 1000 + st.bestExtraCost + chain.next.cost / 2)) : -1;
				if (st.count == 0 || scoreCur > scoreBest)
				{
					st.next = chain.next;
					st.next.goal = name;
					st.bestAmortGains = gains;
					st.bestAmortPrices = prices;
					st.bestExtraCost = extra;
				}
				st.sumGains += gains;
				++st.count;
			}
		}
	}
	for (const auto &[key, st] : sharedTech)
	{
		if (st.count >= 2 && st.bestAmortGains > 0)
		{
			Choice c = st.next;
			const long long amortCost = st.next.cost / st.count + st.bestExtraCost;
			c.rate = (int)std::min<long long>(st.bestAmortGains * 1650 / 1000 * later / std::max(1LL, st.bestAmortPrices * later / 1000 + amortCost), INT_MAX);
			consider(c, st.next.cost);
		}
	}

	// units that cannot be made yet
	for (size_t i = 0; i < m_catalog->items().size(); ++i)
	{
		const AICatalog::Item &item = m_catalog->items()[i];
		if (!fights(item))
		{
			continue;
		}
		Step best;
		for (const AICatalog::Offer &o : item.makers)
		{
			const Step step = o.button->m_command == GUI_COMMAND_UNIT_BUILD ? toPress(o, nullptr, 1) : Step();
			if (step.possible && (!best.possible || step.cost < best.cost))
			{
				best = step;
			}
		}
		if (!best.possible || best.waiting || best.cost == 0)
		{
			continue;
		}
		// what will be spent on them: half of the money, as far as there is room for them
		const long long room = (long long)std::max(0, m_means.freePoints + m_means.pointsRising) * item.cost / item.commandPoints;
		const long long rate = rateOf((int)i), spent = std::min(budget / 2, room);
		if (rate > m_unitRate)
		{
			Choice c = best.next;
			c.rate = (int)(spent * rate / std::max(1LL, spent + best.cost));
			c.goal = item.tmpl->getName();
			consider(c, best.cost);
		}
	}

	// heroes, new and fallen
	for (const AIHoldings::Building &b : m_have->buildings)
	{
		if (!b.finished || !b.obj->getProductionUpdate())
		{
			continue;
		}
		for (const AIActuator::Button &button : buttonsOf(b.obj->getID()))
		{
			if (button.hero < 0 || !pressable(button.state))
			{
				continue;
			}
			const ThingTemplate *hero = m_self->heroes().templateAt(*m_logic, button.hero);
			const int item = hero ? m_catalog->find(*hero) : -1;
			if (item < 0 || m_have->owned[(size_t)item] + m_have->coming[(size_t)item] > 0)
			{
				continue;
			}
			const bool fits = !button.commandPointsShort && m_catalog->items()[(size_t)item].commandPoints <= m_means.freePoints;
			unsigned cost = 0;
			m_self->heroes().availabilityAt(*m_logic, *m_self, button.hero, b.obj, &cost);
			// farms to come make room
			const int perPoint = m_means.growing ? kPerPoint : 0;
			if (!fits && perPoint == 0)
			{
				continue;
			}
			// no dear hero before there is an army (armyWorth begins at 1000), and every further one counts for less
			if (cost > 1200 && armyWorth < 3400)
			{
				continue;
			}
			// a dead hero comes back for less than his price; he is not worth more for it
			const unsigned effHeroCost = std::max<unsigned>(cost, (unsigned)std::max(1, m_catalog->items()[(size_t)item].cost));
			const long long heroScale = ownHeroes == 0 ? (cost > 1400 ? 750LL : 1000LL) : ((long long)m_plan->heroNext * 1000 / (1000 + (long long)m_plan->heroFade * ownHeroes));
			Choice c;
			c.kind = Choice::Kind::Press;
			c.item = item;
			c.seller = b.obj->getID();
			c.slot = button.slot;
			c.cost = (int)cost;
			c.ready = fits;
			c.rate = (int)std::min<long long>((long long)rateOf(item) * m_catalog->items()[(size_t)item].cost / effHeroCost * heroScale / 1000, INT_MAX);
			c.goal = hero->getName();
			consider(c, c.cost, fits ? 0 : std::max(0, m_catalog->items()[(size_t)item].commandPoints - m_means.freePoints) * perPoint);
		}
	}
	decide();
}

void AIArmyPlanner::look(GameLogic &logic, const Player &self, const AIKnowledge &known, const AICatalog &catalog, const AIHoldings &have, AIActuator &act, const AIPlan &plan, const Means &means)
{
	m_logic = &logic;
	m_self = &self;
	m_evil = self.getPlayerTemplate()->m_evil;
	m_catalog = &catalog;
	m_have = &have;
	m_act = &act;
	m_plan = &plan;
	m_means = means;
	m_rateCache.assign(catalog.items().size(), -1);
	m_gains.clear();
	m_buttons.clear();
	weighFoes(known);
	coverFoes();
	m_reserved = 0;
	m_full = false;
	chooseUnit();
	chooseInvestment();
	// the barracks leave room for the hero that is saved for, as soon as all the army's money together could pay him soon
	const int points = m_investment.item >= 0 ? m_catalog->items()[(size_t)m_investment.item].commandPoints : 0;
	const long long missing = std::max(0, m_investment.cost - m_means.saved - m_means.spare);
	if (points > 0 && m_investment.rate > m_unitRate && missing * 300 <= (long long)m_means.income * plan.heroReserve)
	{
		const int rate = m_unitRate;
		m_reserved = points;
		chooseUnit();
		m_full = m_unitRate == 0 && m_dear.rate == 0; // or there is room for both
		m_unitRate = rate;
	}
}
