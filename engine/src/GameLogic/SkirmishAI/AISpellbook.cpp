// OpenBFME. GPL-3.0. See AISpellbook.h (Commander v2; not a port).

#include "GameLogic/SkirmishAI/AISpellbook.h"

#include "Common/Player.h"
#include "Common/SpecialPower.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameClient/ControlBarCommands.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AISpecialPowerInternal.h"
#include "GameLogic/Module/AISpecialPowerUpdate.h"
#include "GameLogic/Module/SpecialPowerModules.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SkirmishAI/AICatalog.h"
#include "GameLogic/SkirmishAI/AIHoldings.h"
#include "GameLogic/SkirmishAI/AIPlan.h"
#include "GameLogic/SkirmishAI/ArmyValue.h"

#include <algorithm>

using namespace AISpecialPowerDetail; // the names of the classes

namespace
{
struct Spot
{
	Coord3D place{};
	long long worth = 0;
};

// the one of the spots with the most worth around it
Spot bestSpot(const std::vector<Spot> &spots, float radius)
{
	Spot best;
	for (const Spot &at : spots)
	{
		long long worth = 0;
		for (const Spot &s : spots)
		{
			worth += SimMath::length2d(SimMath::subf32(s.place.x, at.place.x), SimMath::subf32(s.place.y, at.place.y)) <= radius ? s.worth : 0;
		}
		if (worth > best.worth)
		{
			best = Spot{ at.place, worth };
		}
	}
	return best;
}
} // namespace

AISpellbook::AISpellbook(const GameLogic &logic, const Player &self, const AIPlan &plan, AIActuator &act) : m_logic(logic), m_self(self), m_plan(plan), m_act(act)
{
	const Object *book = SpecialPowerModules::findSpellBookObject(logic, self);
	for (const AIActuator::Spell &spell : act.spells())
	{
		Power p{ spell, -1 };
		for (const ThingTemplate::Nugget &n : book->getTemplate()->getFinalOverride()->behaviorModules().nuggets())
		{
			const auto *ai = dynamic_cast<const AISpecialPowerUpdateModuleData *>(n.data.get());
			p.type = ai && ai->m_commandButtonName == spell.button->m_name ? ai->m_specialPowerAIType : p.type;
		}
		m_powers.push_back(p);
	}
	m_sciences = act.sciences();
	for (const AIActuator::Science &s : m_sciences)
	{
		int type = -1;
		for (const Power &p : m_powers)
		{
			const std::vector<ScienceType> &needed = p.spell.power->getRequiredSciences();
			type = std::find(needed.begin(), needed.end(), s.science) != needed.end() ? p.type : type;
		}
		m_worth.push_back(worthOf(type));
	}
}

int AISpellbook::worthOf(int type) const
{
	switch (type)
	{
	case AISP_SPELLBOOK_HEAL:
		return m_plan.spellHeal;
	case AISP_SPELLBOOK_REBUILD:
		return m_plan.spellRebuild;
	case AISP_SPELLBOOK_ASSIST_BATTLE_BUFF:
		return m_plan.spellBuff;
	case AISP_SPELLBOOK_ASSIST_BATTLE_DEBUFF:
	case AISP_SPELLBOOK_ARMY_BREAKER:
		return m_plan.spellStrike;
	case AISP_SPELLBOOK_STRUCTURE_BREAKER:
	case AISP_SPELLBOOK_STRUCTURE_BREAKER_PREF_WALLS:
	case AISP_SPELLBOOK_STRUCTURE_BASEKILL:
		return m_plan.spellSiege;
	case AISP_SPELLBOOK_ALWAYS_FIRE:
		return m_plan.spellSky;
	case AISP_SPELLBOOK_BUFFTERRAIN:
		return m_plan.spellGround;
	case AISP_SPELLBOOK_BUFFECONOMYBUILDING:
	case AISP_SPELLBOOK_TREE_KILLER:
		return m_plan.spellEconomy;
	case AISP_SPELLBOOK_DEBUFFECONOMYBUILDING:
	case AISP_SPELLBOOK_DEBUFFPRODUCTIONBUILDING:
		return m_plan.spellHarm;
	case AISP_SPELLBOOK_SHROUD_REVEAL:
		return m_plan.spellSight;
	default:
		return m_plan.spellOther;
	}
}

AISpellbook::Way AISpellbook::wayTo(ScienceType science, std::vector<ScienceType> &onTheWay) const
{
	Way best;
	if (m_self.science().hasScience(science))
	{
		best.possible = true;
		return best;
	}
	const auto it = std::find_if(m_sciences.begin(), m_sciences.end(), [&](const AIActuator::Science &s) { return s.science == science; });
	const ScienceInfo *info = TheScienceStore->findScienceInfo(science);
	if (it == m_sciences.end() || !info || it->cost <= 0 || std::find(onTheWay.begin(), onTheWay.end(), science) != onTheWay.end())
	{
		return best;
	}
	const size_t self = (size_t)(it - m_sciences.begin());
	onTheWay.push_back(science);
	auto consider = [&](Way way) {
		way.possible = true;
		way.steps.push_back(self);
		way.cost = 0;
		for (size_t s : way.steps)
		{
			way.cost += m_sciences[s].cost;
		}
		best = !best.possible || way.cost < best.cost ? way : best;
	};
	if (info->m_prereqSciences.empty())
	{
		consider(Way());
	}
	for (const ScienceVec &group : info->m_prereqSciences)
	{
		Way way;
		bool all = true;
		for (ScienceType needed : group)
		{
			const Way before = wayTo(needed, onTheWay);
			all = all && before.possible;
			for (size_t s : before.steps)
			{
				if (std::find(way.steps.begin(), way.steps.end(), s) == way.steps.end())
				{
					way.steps.push_back(s);
				}
			}
		}
		if (all)
		{
			consider(way);
		}
	}
	onTheWay.pop_back();
	return best;
}

int AISpellbook::nextToBuy() const
{
	Way best;
	long long bestWorth = -1;
	for (const AIActuator::Science &s : m_sciences)
	{
		std::vector<ScienceType> onTheWay;
		const Way way = s.owned ? Way() : wayTo(s.science, onTheWay);
		if (!way.possible)
		{
			continue;
		}
		long long worth = 0;
		for (size_t step : way.steps)
		{
			worth += (long long)m_worth[step] * m_sciences[step].cost;
		}
		worth = worth * 1000 / way.cost;
		if (worth > bestWorth || (worth == bestWorth && way.cost > best.cost))
		{
			bestWorth = worth;
			best = way;
		}
	}
	int next = -1;
	for (size_t step : best.steps)
	{
		const bool open = TheScienceStore->playerHasPrereqsForScience(m_self.science(), m_sciences[step].science);
		next = open && (next < 0 || m_worth[step] > m_worth[(size_t)next]) ? (int)step : next;
	}
	return next >= 0 && m_sciences[(size_t)next].available ? m_sciences[(size_t)next].slot : -1;
}

std::vector<std::string> AISpellbook::think(const AICatalog &catalog, const AIHoldings &have)
{
	std::vector<std::string> did;
	if (!TheScienceStore)
	{
		return did;
	}
	if (const int slot = nextToBuy(); slot >= 0)
	{
		const auto s = std::find_if(m_sciences.begin(), m_sciences.end(), [&](const AIActuator::Science &x) { return x.slot == slot; });
		did.push_back("science " + TheScienceStore->getInternalNameForScience(s->science) + " at " + std::to_string(s->cost) + ": " + AIActuator::name(m_act.buyScience(slot)));
	}
	for (const Power &p : m_powers)
	{
		if (!p.spell.ready || !p.spell.needsPlace)
		{
			continue;
		}
		std::vector<Spot> spots;
		long long enough = 0;
		if (p.type == AISP_SPELLBOOK_BUFFECONOMYBUILDING)
		{
			enough = 3;
			for (const AIHoldings::Building &b : have.buildings)
			{
				if (b.finished && catalog.items()[(size_t)b.item].claimRadius > 0.0f && !catalog.items()[(size_t)b.item].income.empty())
				{
					spots.push_back(Spot{ *b.obj->getPosition(), 1 });
				}
			}
			enough = std::min<long long>(enough, std::max<long long>(1, (long long)spots.size()));
		}
		else if (p.type == AISP_SPELLBOOK_HEAL)
		{
			enough = m_plan.healWorth;
			for (const AIHoldings::Unit &u : have.units)
			{
				const ArmyValue::Strength s = ArmyValue::strengthOf(*u.obj);
				spots.push_back(Spot{ *u.obj->getPosition(), (long long)catalog.items()[(size_t)u.item].cost * (s.living * 1000 - s.healthPermille) / std::max(1, s.full * 1000) });
			}
		}
		else if (p.type == AISP_SPELLBOOK_REBUILD)
		{
			enough = m_plan.healWorth;
			for (const AIHoldings::Building &b : have.buildings)
			{
				const ArmyValue::Strength s = ArmyValue::strengthOf(*b.obj);
				spots.push_back(Spot{ *b.obj->getPosition(), b.finished ? (long long)catalog.items()[(size_t)b.item].cost * (1000 - s.permille()) / 1000 : 0 });
			}
		}
		const Spot at = bestSpot(spots, p.spell.power->getRadiusCursorRadius());
		if (at.worth > 0 && at.worth >= enough)
		{
			did.push_back("cast " + p.spell.power->getName() + ": " + AIActuator::name(m_act.castSpell(p.spell.slot, AIActuator::Target::at(at.place.x, at.place.y, 0.0f))));
		}
	}
	return did;
}
