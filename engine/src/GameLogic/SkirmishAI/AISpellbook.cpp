// OpenBFME. GPL-3.0. See AISpellbook.h (Commander v2; not a port).

#include "GameLogic/SkirmishAI/AISpellbook.h"

#include "Common/BuildAssistant.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/PlayerTemplate.h"
#include "Common/SpecialPower.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameClient/ControlBarCommands.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/AttributeModifiers.h"
#include "GameLogic/Economy.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AISpecialPowerInternal.h"
#include "GameLogic/Module/AISpecialPowerUpdate.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/Module/SpecialPowerModules.h"
#include "GameLogic/Module/TerrainResourceBehavior.h"
#include "GameLogic/Object/AttributeModifierPool.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectFilterMatch.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SkirmishAI/AICatalog.h"
#include "GameLogic/SkirmishAI/AICombatModel.h"
#include "GameLogic/SkirmishAI/AIFair.h"
#include "GameLogic/SkirmishAI/AIHoldings.h"
#include "GameLogic/SkirmishAI/AIKnowledge.h"
#include "GameLogic/SkirmishAI/AIPlan.h"
#include "GameLogic/SkirmishAI/ArmyValue.h"

#include <algorithm>
#include <array>

using namespace AISpecialPowerDetail; // the names of the classes

namespace
{
constexpr int kClusters = 4; // places a power is tried at
constexpr int kSides = 3;    // circles that are tried to either side of the middle of two buildings
constexpr int kEdge = 5;     // so much inside its reach a building has to be

struct Spot
{
	int x = 0;
	int y = 0;
	long long worth = 0;
};

// Pure-integer best cluster center within `radius` (zero float arithmetic for sim_audit)
Spot bestSpotInt(const std::vector<Spot> &spots, int radius)
{
	Spot best;
	const int r = std::max(80, radius);
	for (const Spot &at : spots)
	{
		if (at.worth <= 0) continue;
		long long worth = 0;
		for (const Spot &s : spots)
		{
			if (AICombatModel::dist2d(s.x, s.y, at.x, at.y) <= r)
			{
				worth += s.worth;
			}
		}
		if (worth > best.worth)
		{
			best = Spot{ at.x, at.y, worth };
		}
	}
	return best;
}

// The place whose circle holds most. A circle that holds two or more can be moved until two of them are on its edge or it is as small as they allow: so between any
// two, and beside the line through them, one is tried. The best first
std::vector<Spot> bestCircles(const std::vector<Spot> &spots, int reach)
{
	std::vector<Spot> tried = spots;
	for (size_t a = 0; a < spots.size(); ++a)
	{
		for (size_t b = a + 1; b < spots.size(); ++b)
		{
			const long long dx = spots[b].x - spots[a].x, dy = spots[b].y - spots[a].y, apart = AICombatModel::dist2d(spots[a].x, spots[a].y, spots[b].x, spots[b].y);
			for (int side = -kSides; apart > 0 && apart <= 2LL * reach && side <= kSides; ++side)
			{
				const long long aside = (long long)reach * side / (kSides + 1);
				tried.push_back(Spot{ (int)((spots[a].x + spots[b].x) / 2 - dy * aside / apart), (int)((spots[a].y + spots[b].y) / 2 + dx * aside / apart), 0 });
			}
		}
	}
	for (Spot &at : tried)
	{
		at.worth = 0;
		for (const Spot &s : spots)
		{
			at.worth += AICombatModel::dist2d(s.x, s.y, at.x, at.y) <= reach ? s.worth : 0;
		}
	}
	std::stable_sort(tried.begin(), tried.end(), [](const Spot &a, const Spot &b) { return a.worth > b.worth; });
	return tried;
}

bool isPlayableFoe(const GameLogic &logic, const Player &self, int ownerIdx)
{
	if (ownerIdx < 0 || ownerIdx >= logic.players().getPlayerCount()) return false;
	const Player *p = logic.players().getNthPlayer(ownerIdx);
	return p && p->getPlayerTemplate() && p->getPlayerTemplate()->m_playableSide && self.getRelationship(p->getDefaultTeam()) == ENEMIES;
}

bool isCreepFoe(const GameLogic &logic, const Player &self, int ownerIdx)
{
	if (ownerIdx < 0 || ownerIdx >= logic.players().getPlayerCount()) return false;
	const Player *p = logic.players().getNthPlayer(ownerIdx);
	return p && (!p->getPlayerTemplate() || !p->getPlayerTemplate()->m_playableSide) && self.getRelationship(p->getDefaultTeam()) == ENEMIES;
}

bool hasIncomeModule(const ThingTemplate &tt)
{
	for (const ThingTemplate::Nugget &n : tt.getFinalOverride()->behaviorModules().nuggets())
	{
		if (const auto *tr = dynamic_cast<const TerrainResourceBehaviorModuleData *>(n.data.get()))
		{
			if (tr->m_maxIncome > 0) return true;
		}
	}
	return false;
}

bool isFactoryTemplate(const ThingTemplate &tt)
{
	for (const ThingTemplate::Nugget &n : tt.getFinalOverride()->behaviorModules().nuggets())
	{
		if (dynamic_cast<const ProductionUpdateModuleData *>(n.data.get()))
		{
			return true;
		}
	}
	return false;
}

// Cast a place-targeted spell, clamping inside the map's pathfind extent (shrunk by cursor radius) and retrying cardinal/diagonal offsets if BadPlace
AIActuator::Result castAtOrNear(const GameLogic &logic, AIActuator &act, int slot, int x, int y, int radius, bool tryOffsets)
{
	int loX = 0, loY = 0, hiX = 0, hiY = 0;
	bool hasBounds = false;
	if (const AIWorld *ai = logic.aiWorld())
	{
		if (const PathfindTerrain *pt = ai->pathfinder().terrainView())
		{
			float fLoX = 0.0f, fLoY = 0.0f, fHiX = 0.0f, fHiY = 0.0f;
			pt->getMaximumPathfindExtent(fLoX, fLoY, fHiX, fHiY);
			const int pad = std::max(32, radius + 16);
			loX = SimMath::truncToInt32(fLoX) + pad;
			loY = SimMath::truncToInt32(fLoY) + pad;
			hiX = SimMath::truncToInt32(fHiX) - pad;
			hiY = SimMath::truncToInt32(fHiY) - pad;
			hasBounds = (hiX > loX && hiY > loY);
		}
	}
	auto clampPt = [&](int &px, int &py) {
		if (hasBounds)
		{
			px = std::clamp(px, loX, hiX);
			py = std::clamp(py, loY, hiY);
		}
	};
	int cx = x, cy = y;
	clampPt(cx, cy);
	AIActuator::Result r = act.castSpell(slot, AIActuator::Target::at((float)cx, (float)cy, 0.0f));
	if (r == AIActuator::Result::Sent || !tryOffsets)
	{
		return r;
	}
	static constexpr std::array<std::pair<int, int>, 24> kOffsets = {
		{ { 140, 0 }, { -140, 0 }, { 0, 140 }, { 0, -140 }, { 240, 0 }, { -240, 0 }, { 0, 240 }, { 0, -240 },
		  { 200, 200 }, { -200, 200 }, { 200, -200 }, { -200, -200 }, { 340, 0 }, { -340, 0 }, { 0, 340 }, { 0, -340 },
		  { 360, 360 }, { -360, 360 }, { 360, -360 }, { -360, -360 }, { 600, 0 }, { -600, 0 }, { 0, 600 }, { 0, -600 } }
	};
	for (const auto &[ox, oy] : kOffsets)
	{
		int tx = x + ox, ty = y + oy;
		clampPt(tx, ty);
		r = act.castSpell(slot, AIActuator::Target::at((float)tx, (float)ty, 0.0f));
		if (r == AIActuator::Result::Sent)
		{
			return r;
		}
	}
	return r;
}

// on the best cluster that takes it: most powers need a place that is seen now, and the pool has remembered buildings as well
AIActuator::Result castOnBest(const GameLogic &logic, AIActuator &act, int slot, std::vector<Spot> pool, int reach, int radius, long long least)
{
	for (int tries = 0; tries < kClusters; ++tries)
	{
		const Spot at = bestSpotInt(pool, reach);
		if (at.worth < least)
		{
			break;
		}
		if (castAtOrNear(logic, act, slot, at.x, at.y, radius, true) == AIActuator::Result::Sent)
		{
			return AIActuator::Result::Sent;
		}
		pool.erase(std::remove_if(pool.begin(), pool.end(), [&](const Spot &s) { return AICombatModel::dist2d(s.x, s.y, at.x, at.y) <= std::max(80, reach); }), pool.end());
	}
	return AIActuator::Result::BadPlace;
}
} // namespace

AISpellbook::AISpellbook(const GameLogic &logic, const Player &self, const AIPlan &plan, AIActuator &act) : m_logic(logic), m_self(self), m_plan(plan), m_act(act)
{
	const Object *book = SpecialPowerModules::findSpellBookObject(logic, self);
	for (const AIActuator::Spell &spell : act.spells())
	{
		Power p{ spell, -1 };
		if (book && book->getTemplate())
		{
			for (const ThingTemplate::Nugget &n : book->getTemplate()->getFinalOverride()->behaviorModules().nuggets())
			{
				const auto *ai = dynamic_cast<const AISpecialPowerUpdateModuleData *>(n.data.get());
				p.type = ai && ai->m_commandButtonName == spell.button->m_name ? ai->m_specialPowerAIType : p.type;
				const auto *module = dynamic_cast<const SpecialPowerModuleData *>(n.data.get());
				const bool helps = module && module->m_specialPowerTemplate == spell.power && module->m_attributeModifierAffects && !module->m_targetEnemy && module->m_antiCategory == 0;
				const ModifierListTemplate *list = helps && TheAttributeModifierStore ? TheAttributeModifierStore->find(module->m_attributeModifier) : nullptr;
				float production = 1.0f;
				if (spell.needsPlace && list && list->m_duration == 0 && list->value(ATTRIBUTE_PRODUCTION, nullptr, production))
				{
					p.industry = Industry{ list->m_name, std::max(0, SimMath::truncToInt32(SimMath::mulf32(production, 1000.0f)) - 1000),
						SimMath::truncToInt32(module->m_attributeModifierRange) - kEdge, module->m_attributeModifierAffects.get() };
				}
			}
		}
		m_powers.push_back(p);
	}
	m_sciences = act.sciences();
	int ownedCount = 0;
	for (const AIActuator::Science &s : m_sciences)
	{
		if (s.owned) ++ownedCount;
	}
	for (const AIActuator::Science &s : m_sciences)
	{
		const Power *power = nullptr;
		for (const Power &p : m_powers)
		{
			const std::vector<ScienceType> &needed = p.spell.power->getRequiredSciences();
			power = std::find(needed.begin(), needed.end(), s.science) != needed.end() ? &p : power;
		}
		int w = worthOf(power);
		// Buy our best opening Tier-1 (5 PP) combat buff / heal FIRST (when ownedCount == 0),
		// then climb cleanly up the spellbook tree to game-ending Tier-3 (15 PP) and Tier-4 (25 PP) superweapons!
		if (ownedCount >= 1)
		{
			if (s.cost >= 20) w = (int)((long long)w * 1750 / 1000);
			else if (s.cost >= 15) w = (int)((long long)w * 1350 / 1000);
		}
		m_worth.push_back(w);
	}
}

int AISpellbook::worthOf(const Power *power) const
{
	if (power && power->industry.more > 0 && m_plan.spellIndustry > 0)
	{
		return m_plan.spellIndustry;
	}
	switch (power ? power->type : -1)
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
	case AISP_SPELLBOOK_ENSHROUDINGMIST:
		return m_plan.spellGround;
	case AISP_SPELLBOOK_BUFFECONOMYBUILDING:
	case AISP_SPELLBOOK_TREE_KILLER:
	case AISP_SPELLBOOK_CAPTURE_CREEP:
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
		// of two that cost the same, the one whose steps are worth more
		auto gains = [&](const Way &w) {
			long long sum = 0;
			for (size_t s : w.steps)
			{
				sum += (long long)m_worth[s] * m_sciences[s].cost;
			}
			return sum;
		};
		best = !best.possible || way.cost < best.cost || (way.cost == best.cost && gains(way) > gains(best)) ? way : best;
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

// On the farms where it brings most and is not at work yet, as soon as there is one: the sooner, the longer it pays, and the sooner it comes back
void AISpellbook::castIndustry(const Power &p, const AIHoldings &have, const std::vector<int> &pays, std::vector<std::string> &did) const
{
	std::vector<Spot> spots;
	for (size_t i = 0; i < have.buildings.size(); ++i)
	{
		const Object *o = have.buildings[i].obj;
		const auto *pool = static_cast<const AttributeModifierPool *>(o->attributeModifierPoolModule());
		const long long more = (long long)pays[i] * p.industry.more / 1000;
		if (more > 0 && pool && !pool->hasList(p.industry.list) && ObjectFilterMatch::allows(o->logic(), *p.industry.who, *o, &m_self))
		{
			spots.push_back(Spot{ SimMath::truncToInt32(o->getPosition()->x), SimMath::truncToInt32(o->getPosition()->y), more });
		}
	}
	const std::vector<Spot> places = bestCircles(spots, p.industry.reach);
	for (size_t i = 0; i < places.size() && i < 2 * kClusters; ++i)
	{
		if (castAtOrNear(m_logic, m_act, p.spell.slot, places[i].x, places[i].y, 0, false) == AIActuator::Result::Sent)
		{
			did.push_back("cast " + p.spell.power->getName() + " for " + std::to_string(places[i].worth) + " more a minute: sent");
			break;
		}
	}
}

std::vector<std::string> AISpellbook::think(const AICatalog &catalog, const AIHoldings &have, const std::vector<int> &pays, const AIKnowledge *known, const AIStrategist::SpellTargets *targets)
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

	// Precompute strictly fog-fair battlefield spots once for all ready spells
	std::vector<Spot> visibleEnemyUnits;
	std::vector<Spot> enemyStructures;
	std::vector<Spot> enemyWalls;
	std::vector<Spot> enemyEcoBuildings;
	std::vector<Spot> enemyProdBuildings;
	std::vector<Spot> creepLairs;
	if (known)
	{
		const Economy &eco = m_logic.economy();
		for (const auto &[id, r] : known->records())
		{
			if (!r.tmpl) continue;
			const int rx = SimMath::truncToInt32(r.position.x);
			const int ry = SimMath::truncToInt32(r.position.y);
			if ((r.kind == AIKnowledge::Kind::Unit || r.kind == AIKnowledge::Kind::Hero) && r.state == AIKnowledge::State::Visible && isPlayableFoe(m_logic, m_self, r.owner))
			{
				if (!eco.templateKindOf(*r.tmpl, "HORDE_MEMBER") && !eco.templateKindOf(*r.tmpl, "UNATTACKABLE"))
				{
					visibleEnemyUnits.push_back(Spot{ rx, ry, std::max(100LL, r.milliValue / 1000) });
				}
			}
			else if (r.kind == AIKnowledge::Kind::Structure)
			{
				if (isPlayableFoe(m_logic, m_self, r.owner))
				{
					if (eco.templateKindOf(*r.tmpl, "EXPANSION_PAD") || eco.templateKindOf(*r.tmpl, "BASE_FOUNDATION") || eco.templateKindOf(*r.tmpl, "UNATTACKABLE")) continue;
					const long long cost = std::max(100LL, (long long)BuildAssistant::buildCost(*r.tmpl));
					const bool wall = eco.templateKindOf(*r.tmpl, "WALL_GATE") || eco.templateKindOf(*r.tmpl, "BLOCKING_GATE")
						|| eco.templateKindOf(*r.tmpl, "WALL_SEGMENT") || eco.templateKindOf(*r.tmpl, "DEFENSIVE_WALL");
					if (wall)
					{
						enemyWalls.push_back(Spot{ rx, ry, cost + 600 });
					}
					else if (!eco.templateKindOf(*r.tmpl, "IGNORE_FOR_VICTORY"))
					{
						enemyStructures.push_back(Spot{ rx, ry, cost });
						if (hasIncomeModule(*r.tmpl)) enemyEcoBuildings.push_back(Spot{ rx, ry, cost });
						if (isFactoryTemplate(*r.tmpl)) enemyProdBuildings.push_back(Spot{ rx, ry, cost });
					}
				}
				else if (isCreepFoe(m_logic, m_self, r.owner))
				{
					creepLairs.push_back(Spot{ rx, ry, 1000 });
				}
			}
		}
	}

	// Own engaged combat units (within 650 units of a Visible playable enemy!) for battle buffs & terrain buffs
	std::vector<Spot> engagedOwnUnits;
	long long totalOwnEngaged = 0;
	long long totalOwnArmy = 0;
	for (const AIHoldings::Unit &u : have.units)
	{
		if (!u.obj || !u.obj->getPosition()) continue;
		const long long val = std::max(0LL, ArmyValue::milliValue(*u.obj) / 1000);
		totalOwnArmy += val;
		const int ux = SimMath::truncToInt32(u.obj->getPosition()->x);
		const int uy = SimMath::truncToInt32(u.obj->getPosition()->y);
		bool nearEnemy = false;
		for (const Spot &e : visibleEnemyUnits)
		{
			if (AICombatModel::dist2d(ux, uy, e.x, e.y) <= 650)
			{
				nearEnemy = true;
				break;
			}
		}
		if (nearEnemy && val > 0)
		{
			engagedOwnUnits.push_back(Spot{ ux, uy, val });
			totalOwnEngaged += val;
		}
	}

	for (const Power &p : m_powers)
	{
		if (!p.spell.ready || !p.spell.power || p.spell.button->hasOption(COMMAND_OPTION_NONPRESSABLE)) // that one works by itself from the day it is bought, and is always ready
		{
			continue;
		}
		if (p.industry.more > 0 && p.industry.reach > 0 && m_plan.spellIndustry > 0)
		{
			castIndustry(p, have, pays, did);
			continue;
		}
		const int radius = std::max(120, SimMath::truncToInt32(p.spell.power->getRadiusCursorRadius()));

		// Global / targetless spells (e.g. Darkness, Freezing Rain, Cloud Break, Call the Horde when targetless)
		if (!p.spell.needsPlace)
		{
			const bool bigFight = totalOwnEngaged >= 600 || (targets && targets->pushing && totalOwnArmy >= 1400);
			if (p.type == AISP_SPELLBOOK_ALWAYS_FIRE || p.type == AISP_SPELLBOOK_CALLTHEHORDE || p.type == -1)
			{
				if (bigFight || (p.type == AISP_SPELLBOOK_CALLTHEHORDE && totalOwnArmy >= 400))
				{
					did.push_back("cast " + p.spell.power->getName() + ": " + AIActuator::name(m_act.castSpell(p.spell.slot, AIActuator::Target::none())));
				}
			}
			continue;
		}

		// Place-targeted spells
		if (p.type == AISP_SPELLBOOK_BUFFECONOMYBUILDING)
		{
			std::vector<Spot> spots;
			for (const AIHoldings::Building &b : have.buildings)
			{
				if (b.finished && catalog.items()[(size_t)b.item].livesOnGround() && b.obj->getPosition())
				{
					spots.push_back(Spot{ SimMath::truncToInt32(b.obj->getPosition()->x), SimMath::truncToInt32(b.obj->getPosition()->y), 1 });
				}
			}
			// Farms must be placed >= claimRadius (250-300) apart, so even 1-2 farms in cursor radius is worth casting DwarvenRiches / Industry immediately!
			const Spot at = bestSpotInt(spots, radius);
			if (at.worth >= 1)
			{
				did.push_back("cast " + p.spell.power->getName() + ": " + AIActuator::name(castAtOrNear(m_logic, m_act, p.spell.slot, at.x, at.y, radius, true)));
			}
			continue;
		}
		if (p.type == AISP_SPELLBOOK_HEAL)
		{
			std::vector<Spot> spots;
			for (const AIHoldings::Unit &u : have.units)
			{
				if (!u.obj || !u.obj->getPosition()) continue;
				const ArmyValue::Strength s = ArmyValue::strengthOf(*u.obj);
				// SpellBookHeal heals BOTH missing HP and fallen horde members!
				const long long dmg = (long long)catalog.items()[(size_t)u.item].cost * std::max(0, s.full * 1000 - s.healthPermille) / std::max(1, s.full * 1000);
				if (dmg > 0) spots.push_back(Spot{ SimMath::truncToInt32(u.obj->getPosition()->x), SimMath::truncToInt32(u.obj->getPosition()->y), dmg });
			}
			const Spot at = bestSpotInt(spots, std::max(180, radius));
			const int minHeal = !engagedOwnUnits.empty() ? std::min(m_plan.healWorth, 260) : m_plan.healWorth;
			if (at.worth >= minHeal)
			{
				did.push_back("cast " + p.spell.power->getName() + ": " + AIActuator::name(castAtOrNear(m_logic, m_act, p.spell.slot, at.x, at.y, radius, false)));
			}
			continue;
		}
		if (p.type == AISP_SPELLBOOK_REBUILD)
		{
			std::vector<Spot> spots;
			for (const AIHoldings::Building &b : have.buildings)
			{
				if (!b.finished || !b.obj || !b.obj->getPosition()) continue;
				const ArmyValue::Strength s = ArmyValue::strengthOf(*b.obj);
				const long long dmg = (long long)catalog.items()[(size_t)b.item].cost * (1000 - s.permille()) / 1000;
				if (dmg > 0) spots.push_back(Spot{ SimMath::truncToInt32(b.obj->getPosition()->x), SimMath::truncToInt32(b.obj->getPosition()->y), dmg });
			}
			const Spot at = bestSpotInt(spots, radius);
			if (at.worth >= m_plan.healWorth)
			{
				did.push_back("cast " + p.spell.power->getName() + ": " + AIActuator::name(castAtOrNear(m_logic, m_act, p.spell.slot, at.x, at.y, radius, false)));
			}
			continue;
		}
		if (p.type == AISP_SPELLBOOK_ASSIST_BATTLE_BUFF || p.type == AISP_SPELLBOOK_BUFFTERRAIN || p.type == AISP_SPELLBOOK_ENSHROUDINGMIST)
		{
			const Spot at = bestSpotInt(engagedOwnUnits, std::max(180, radius));
			const long long minVal = m_logic.getFrame() < 1800 ? 300 : 450;
			if (at.worth >= minVal)
			{
				did.push_back("cast " + p.spell.power->getName() + ": " + AIActuator::name(castAtOrNear(m_logic, m_act, p.spell.slot, at.x, at.y, radius, true)));
			}
			continue;
		}
		if (p.type == AISP_SPELLBOOK_ASSIST_BATTLE_DEBUFF)
		{
			const Spot at = bestSpotInt(visibleEnemyUnits, radius);
			if (at.worth >= 550)
			{
				// who is summoned cannot stand on a building, and comes beside it; volleys and curses fall where the enemies are or not at all
				const bool summons = (p.spell.power->getFinalOverride()->getFlags() & SPF_NO_FORBIDDEN_OBJECTS) != 0;
				did.push_back("cast " + p.spell.power->getName() + ": " + AIActuator::name(castAtOrNear(m_logic, m_act, p.spell.slot, at.x, at.y, radius, summons)));
			}
			continue;
		}
		if (p.type == AISP_SPELLBOOK_ARMY_BREAKER)
		{
			bool isTier4 = false;
			for (ScienceType req : p.spell.power->getRequiredSciences())
			{
				for (const AIActuator::Science &sc : m_sciences)
				{
					if (sc.science == req && sc.cost >= 20) { isTier4 = true; break; }
				}
			}
			// Summons & heavy strikes: cast onto visible enemy army clusters or directly onto enemy Fortress/base!
			// Never waste a 25-PP Tier-4 superweapon on a 700g probe when we can drop it on the enemy Fortress or main army!
			const Spot armyAt = bestSpotInt(visibleEnemyUnits, std::max(220, radius));
			const long long minArmy = isTier4 ? 1500 : 700;
			if (isTier4 && !enemyStructures.empty())
			{
				const Spot baseAt = bestSpotInt(enemyStructures, std::max(260, radius));
				if (baseAt.worth >= 2500 && armyAt.worth < 2200)
				{
					AIActuator::Result r = castAtOrNear(m_logic, m_act, p.spell.slot, baseAt.x, baseAt.y, radius, true);
					if (r == AIActuator::Result::Sent)
					{
						did.push_back("cast " + p.spell.power->getName() + ": " + AIActuator::name(r));
						continue;
					}
				}
			}
			if (armyAt.worth >= minArmy)
			{
				AIActuator::Result r = castAtOrNear(m_logic, m_act, p.spell.slot, armyAt.x, armyAt.y, radius, true);
				if (r != AIActuator::Result::Sent && !engagedOwnUnits.empty())
				{
					const Spot ownAt = bestSpotInt(engagedOwnUnits, std::max(220, radius));
					r = castAtOrNear(m_logic, m_act, p.spell.slot, ownAt.x, ownAt.y, radius, true);
				}
				if (r != AIActuator::Result::Sent && targets && targets->hasRally)
				{
					r = castAtOrNear(m_logic, m_act, p.spell.slot, targets->rallyX, targets->rallyY, radius, true);
				}
				if (r == AIActuator::Result::Sent) did.push_back("cast " + p.spell.power->getName() + ": " + AIActuator::name(r));
			}
			else if (!enemyStructures.empty() && (isTier4 || (targets && targets->pushing)))
			{
				const Spot baseAt = bestSpotInt(enemyStructures, std::max(250, radius));
				if (baseAt.worth >= 1500)
				{
					AIActuator::Result r = castAtOrNear(m_logic, m_act, p.spell.slot, baseAt.x, baseAt.y, radius, true);
					if (r != AIActuator::Result::Sent && targets && targets->hasRally)
					{
						r = castAtOrNear(m_logic, m_act, p.spell.slot, targets->rallyX, targets->rallyY, radius, true);
					}
					if (r == AIActuator::Result::Sent) did.push_back("cast " + p.spell.power->getName() + ": " + AIActuator::name(r));
				}
			}
			continue;
		}
		if (p.type == AISP_SPELLBOOK_STRUCTURE_BREAKER || p.type == AISP_SPELLBOOK_STRUCTURE_BREAKER_PREF_WALLS || p.type == AISP_SPELLBOOK_STRUCTURE_BASEKILL)
		{
			std::vector<Spot> pool = enemyStructures;
			if (p.type == AISP_SPELLBOOK_STRUCTURE_BREAKER_PREF_WALLS)
			{
				pool.insert(pool.end(), enemyWalls.begin(), enemyWalls.end());
			}
			// buildings first, else a large army: such a power is not kept while the base burns
			if (castOnBest(m_logic, m_act, p.spell.slot, pool, std::max(240, radius), radius, 1000) == AIActuator::Result::Sent
				|| castOnBest(m_logic, m_act, p.spell.slot, visibleEnemyUnits, std::max(240, radius), radius, 1500) == AIActuator::Result::Sent)
			{
				did.push_back("cast " + p.spell.power->getName() + ": sent");
			}
			continue;
		}
		if (p.type == AISP_SPELLBOOK_DEBUFFECONOMYBUILDING)
		{
			std::vector<Spot> seen = !enemyEcoBuildings.empty() ? enemyEcoBuildings : enemyStructures;
			seen.erase(std::remove_if(seen.begin(), seen.end(), [&](const Spot &s) { return !AIFair::isCellClear(m_logic, m_self, (float)s.x, (float)s.y); }), seen.end());
			if (castOnBest(m_logic, m_act, p.spell.slot, seen, radius, radius, 300) == AIActuator::Result::Sent)
			{
				did.push_back("cast " + p.spell.power->getName() + ": sent");
			}
			continue;
		}
		if (p.type == AISP_SPELLBOOK_DEBUFFPRODUCTIONBUILDING)
		{
			std::vector<Spot> seen = !enemyProdBuildings.empty() ? enemyProdBuildings : enemyStructures;
			seen.erase(std::remove_if(seen.begin(), seen.end(), [&](const Spot &s) { return !AIFair::isCellClear(m_logic, m_self, (float)s.x, (float)s.y); }), seen.end());
			if (castOnBest(m_logic, m_act, p.spell.slot, seen, radius, radius, 300) == AIActuator::Result::Sent)
			{
				did.push_back("cast " + p.spell.power->getName() + ": sent");
			}
			continue;
		}
		if (p.type == AISP_SPELLBOOK_SHROUD_REVEAL)
		{
			if (targets && targets->hasScoutSpot)
			{
				did.push_back("cast " + p.spell.power->getName() + ": " + AIActuator::name(castAtOrNear(m_logic, m_act, p.spell.slot, targets->scoutX, targets->scoutY, radius, false)));
			}
			continue;
		}
		if (p.type == AISP_SPELLBOOK_CAPTURE_CREEP)
		{
			if (!creepLairs.empty())
			{
				const int hx = have.hasHome ? SimMath::truncToInt32(have.home.x) : 0;
				const int hy = have.hasHome ? SimMath::truncToInt32(have.home.y) : 0;
				std::vector<Spot> sorted = creepLairs;
				std::stable_sort(sorted.begin(), sorted.end(), [&](const Spot &a, const Spot &b) {
					return AICombatModel::dist2d(hx, hy, a.x, a.y) < AICombatModel::dist2d(hx, hy, b.x, b.y);
				});
				for (const Spot &cl : sorted)
				{
					const AIActuator::Result r = castAtOrNear(m_logic, m_act, p.spell.slot, cl.x, cl.y, radius, true);
					if (r == AIActuator::Result::Sent)
					{
						did.push_back("cast " + p.spell.power->getName() + ": " + AIActuator::name(r));
						break;
					}
				}
			}
			continue;
		}
		if (p.type == AISP_SPELLBOOK_TREE_KILLER)
		{
			// Devastation: hit enemy economy if seen, else near own home/outer base to harvest trees for cash
			if (!enemyEcoBuildings.empty())
			{
				const Spot at = bestSpotInt(enemyEcoBuildings, radius);
				did.push_back("cast " + p.spell.power->getName() + ": " + AIActuator::name(castAtOrNear(m_logic, m_act, p.spell.slot, at.x, at.y, radius, true)));
			}
			else if (have.hasHome)
			{
				did.push_back("cast " + p.spell.power->getName() + ": " + AIActuator::name(castAtOrNear(m_logic, m_act, p.spell.slot, SimMath::truncToInt32(have.home.x), SimMath::truncToInt32(have.home.y), radius, true)));
			}
			continue;
		}
		if (p.type == AISP_SPELLBOOK_ALWAYS_FIRE)
		{
			if (totalOwnEngaged >= 600 || (targets && targets->pushing && totalOwnArmy >= 1400))
			{
				const int tx = !engagedOwnUnits.empty() ? engagedOwnUnits.front().x : (targets && targets->hasEnemyBase ? targets->enemyBaseX : SimMath::truncToInt32(have.home.x));
				const int ty = !engagedOwnUnits.empty() ? engagedOwnUnits.front().y : (targets && targets->hasEnemyBase ? targets->enemyBaseY : SimMath::truncToInt32(have.home.y));
				did.push_back("cast " + p.spell.power->getName() + ": " + AIActuator::name(castAtOrNear(m_logic, m_act, p.spell.slot, tx, ty, radius, false)));
			}
			continue;
		}
		if (p.type == AISP_SPELLBOOK_CITADEL || p.type == AISP_SPELLBOOK_CALLTHEHORDE)
		{
			if (targets && targets->hasRally && totalOwnArmy >= 600)
			{
				did.push_back("cast " + p.spell.power->getName() + ": " + AIActuator::name(castAtOrNear(m_logic, m_act, p.spell.slot, targets->rallyX, targets->rallyY, radius, true)));
			}
			continue;
		}
		// Unclassified mod spell with place target: cast on engaged battle cluster if available
		if (p.type == -1 && !visibleEnemyUnits.empty())
		{
			const Spot at = bestSpotInt(visibleEnemyUnits, radius);
			if (at.worth >= 800)
			{
				did.push_back("cast " + p.spell.power->getName() + ": " + AIActuator::name(castAtOrNear(m_logic, m_act, p.spell.slot, at.x, at.y, radius, true)));
			}
		}
	}
	return did;
}
