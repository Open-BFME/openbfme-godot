// OpenBFME. GPL-3.0.
//
// MatchFilm (Commander v2, phase 4): where everything of the players stood, every `every` frames, and which building stood from when to when. film.py draws it. It sees
// through the fog of war and only reads the game: it is for whoever looks at a match, never for a player in it.
//
//   buildings  id, side, kind ("fortress", "factory", "farm", "tower", "wall", "other"), name, x, y, worth, first frame, last frame (-1: still stood at the end),
//              whether its owner sold it, and whether it keeps its owner in the game (the data's VictoryConditionStructureObjectFilter)
//   shots      frame, then for every unit (a horde is one): id, side, kind ("melee", "ranged", "siege", "hero", "worker"), x, y, worth, command points it holds;
//              then the blows at buildings since the last shot: who (0: nobody known), the building, hit points; then the buildings whose health changed: id, now, whole;
//              then what every unit of the players is about: id, the state of its AI, the object it is sent to (0: none), and how many of its men attack, walk and stand
//              then the units somebody leads (a modifier list of the data's category LEADERSHIP or BUFF): id, how many of the men, of how many
//              then every horde: id, its rank, whether it has a banner carrier, its men without him, how many it can have
//   names      the data's name of every unit, by id
//   harm       side, minute, what hurt it (the data's name of the unit or the building), the damage type, the worth of the soldiers who fell to it, wounds as parts of a man
//   income     side, minute, who was paid (the data's name of a building; "kill" for the bounty of a fighter), resources, payments, for farms the sum of their shares of
//              the ground they need, thousandths
//
// Sides: 0 and up are the players in the order of their seats; the number after the last one is everybody else who is the first one's enemy (creeps and their lairs).

#pragma once

#include "Common/BuildAssistant.h"
#include "Common/Player.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/Economy.h"
#include "GameLogic/AttributeModifiers.h"
#include "GameLogic/Damage.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/AI/AIStateMachine.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/HordeContain.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/ExperienceTracker.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/Module/TerrainResourceBehavior.h"
#include "GameLogic/Object/AttributeModifierPool.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SkirmishAI/AIBattlefield.h"
#include "GameLogic/SkirmishAI/AICombatModel.h"
#include "GameLogic/SkirmishAI/ArmyValue.h"

#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

class MatchFilm
{
public:
	MatchFilm(GameLogic &logic, std::vector<const Player *> players, int every) : m_logic(logic), m_players(std::move(players)), m_every(every)
	{
		if (m_every > 0)
		{
			m_logic.economy().setIncomeListener([this](const Economy::IncomeEvent &e) { notePaid(e); });
		}
	}
	~MatchFilm()
	{
		if (m_every > 0)
		{
			m_logic.economy().setIncomeListener({});
		}
	}
	MatchFilm(const MatchFilm &) = delete;
	MatchFilm &operator=(const MatchFilm &) = delete;

	void frame()
	{
		const std::uint32_t now = m_logic.getFrame();
		if (m_every <= 0)
		{
			return;
		}
		watchHarm(now);
		if ((int)now % m_every != 0)
		{
			return;
		}
		static const int sold = ObjectTemplateInfoBuilder::objectStatusIndex("SOLD");
		++m_stamp;
		std::map<ObjectID, int> points; // the members of a horde hold them, not the horde
		std::map<ObjectID, std::array<int, 3>> hands; // men who attack, walk, stand
		std::map<ObjectID, std::array<int, 2>> led;   // men somebody leads, all men
		for (const Object *o = m_logic.getFirstObject(); o; o = o->getNextObject())
		{
			if (o->isCountedInCommandPoints())
			{
				const Object *horde = o->getHordeObject(false);
				points[horde ? horde->getID() : o->getID()] += m_logic.economy().commandPointUsageOf(*o);
			}
			if (const AIUpdateInterface *ai = is(*o->getTemplate(), "STRUCTURE") || is(*o->getTemplate(), "HORDE") ? nullptr : o->getAIUpdateInterface())
			{
				const Object *horde = o->getHordeObject(false);
				++hands[(horde ? horde : o)->getID()][ai->isAttacking() && !ai->isMoving() ? 0 : ai->isMoving() ? 1 : 2];
				std::array<int, 2> &men = led[(horde ? horde : o)->getID()];
				men[0] += isLed(*o) ? 1 : 0;
				++men[1];
			}
		}
		std::ostringstream shot, about, leads, ranks;
		for (const Object *o = m_logic.getFirstObject(); o; o = o->getNextObject())
		{
			const Player *owner = o->getControllingPlayer();
			const int player = sideOf(owner), side = player < 0 && owner && m_players[0]->getRelationship(owner->getDefaultTeam()) == ENEMIES ? (int)m_players.size() : player;
			if (side < 0 || o->isEffectivelyDead() || !o->getPosition())
			{
				continue;
			}
			const ThingTemplate &tt = *o->getTemplate();
			const int x = (int)o->getPosition()->x, y = (int)o->getPosition()->y;
			if (is(tt, "STRUCTURE"))
			{
				const auto [it, fresh] = m_buildings.try_emplace(o->getID());
				if (fresh)
				{
					it->second = Building{ side, buildingKind(*o), tt.getName(), x, y, (int)BuildAssistant::buildCost(tt), now, now, false, AIBattlefield::countsForVictory(m_logic, tt), 0 };
				}
				it->second.last = now;
				it->second.stamp = m_stamp;
				it->second.sold = it->second.sold || (sold >= 0 && o->testStatus((unsigned)sold));
				continue;
			}
			const bool worker = is(tt, "DOZER"), fixed = AIBattlefield::isFixture(m_logic, tt); // a building's own engine is no army
			if (is(tt, "HORDE_MEMBER") || (!worker && ArmyValue::kindOf(*o) == ArmyValue::Kind::None))
			{
				continue;
			}
			m_names.try_emplace(o->getID(), tt.getName());
			shot << (shot.tellp() > 0 ? "," : "") << "[" << o->getID() << "," << side << ",\"" << (worker ? "worker" : fixed ? "fixed" : unitKind(*o)) << "\"," << x << "," << y << "," << (fixed ? 0 : ArmyValue::milliValue(*o) / 1000) << "," << points[o->getID()] << "]";
			const AIUpdateInterface *ai = o->getAIUpdateInterface();
			if (player >= 0 && ai)
			{
				const AIStateMachine *machine = ai->stateMachineOrNull();
				const std::array<int, 3> &men = hands[o->getID()];
				about << (about.tellp() > 0 ? "," : "") << "[" << o->getID() << "," << ai->aiStateType() << "," << (machine ? machine->goalObjectID() : INVALID_ID) << "," << men[0] << "," << men[1] << "," << men[2] << "]";
				if (const std::array<int, 2> &of = led[o->getID()]; of[0] > 0)
				{
					leads << (leads.tellp() > 0 ? "," : "") << "[" << o->getID() << "," << of[0] << "," << of[1] << "]";
				}
				if (const HordeContain *horde = dynamic_cast<const HordeContain *>(o->getContain()))
				{
					const ExperienceTracker *skill = o->getExperienceTracker();
					ranks << (ranks.tellp() > 0 ? "," : "") << "[" << o->getID() << "," << (skill ? skill->getRank() : 0) << "," << (horde->bannerCarrier() != INVALID_ID ? 1 : 0) << "," << horde->payloadCount() << "," << horde->getSlotCapacity() << "]";
				}
			}
		}
		m_shots << (m_shots.tellp() > 0 ? "," : "") << "[" << now << ",[" << shot.str() << "],[";
		const char *comma = "";
		for (const auto &[who, lost] : m_blows)
		{
			m_shots << comma << "[" << who.first << "," << who.second << "," << (int)lost << "]";
			comma = ",";
		}
		m_shots << "],[";
		comma = "";
		for (ObjectID id : m_changed)
		{
			const Object *o = m_logic.findObjectByID(id);
			const ActiveBody *body = o ? dynamic_cast<const ActiveBody *>(o->getBodyModule()) : nullptr;
			if (body)
			{
				m_shots << comma << "[" << id << "," << (int)body->getHealth() << "," << (int)body->getMaxHealth() << "]";
				comma = ",";
			}
		}
		m_shots << "],[" << about.str() << "],[" << leads.str() << "],[" << ranks.str() << "]]";
		m_blows.clear();
		m_changed.clear();
	}

	std::string json() const
	{
		std::ostringstream out;
		float x = 0.0f, y = 0.0f;
		m_logic.getActiveExtent(x, y);
		out << "{\"map\":[" << (int)x << "," << (int)y << "],\"buildings\":[";
		const char *comma = "";
		for (const auto &[id, b] : m_buildings)
		{
			out << comma << "[" << id << "," << b.side << ",\"" << b.kind << "\",\"" << b.name << "\"," << b.x << "," << b.y << "," << b.cost << "," << b.first << ","
				<< (b.stamp == m_stamp ? -1 : (long long)b.last) << "," << (b.sold ? 1 : 0) << "," << (b.counts ? 1 : 0) << "]";
			comma = ",";
		}
		out << "],\"shots\":[" << m_shots.str() << "],\"names\":{";
		comma = "";
		for (const auto &[id, name] : m_names)
		{
			out << comma << "\"" << id << "\":\"" << name << "\"";
			comma = ",";
		}
		out << "},\"harm\":[";
		comma = "";
		for (const auto &[key, worth] : m_harm)
		{
			const auto &[side, minute, source, type] = key;
			out << comma << "[" << side << "," << minute << ",\"" << source << "\",\"" << type << "\"," << (long long)worth << "]";
			comma = ",";
		}
		out << "],\"income\":[";
		comma = "";
		for (const auto &[key, paid] : m_income)
		{
			const auto &[side, minute, source] = key;
			out << comma << "[" << side << "," << minute << ",\"" << source << "\"," << paid[0] << "," << paid[1] << "," << paid[2] << "]";
			comma = ",";
		}
		out << "]}";
		return out.str();
	}

private:
	// the seat of a player; -1: he is none of them
	int sideOf(const Player *owner) const
	{
		const auto it = std::find(m_players.begin(), m_players.end(), owner);
		return owner && it != m_players.end() ? (int)(it - m_players.begin()) : -1;
	}

	static bool isLed(const Object &man)
	{
		const auto *pool = dynamic_cast<const AttributeModifierPool *>(man.attributeModifierPoolModule());
		const std::vector<std::string> lists = pool && TheAttributeModifierStore ? pool->listNames() : std::vector<std::string>();
		return std::any_of(lists.begin(), lists.end(), [](const std::string &name) {
			const ModifierListTemplate *list = TheAttributeModifierStore->find(name);
			const std::string category = list && list->m_category >= 0 && list->m_category < ATTRIBUTE_CATEGORY_COUNT ? TheAntiCategoryNames[list->m_category] : "";
			return (category == "LEADERSHIP" || category == "BUFF") && list->mayHave(ATTRIBUTE_DAMAGE_MULT);
		});
	}

	void notePaid(const Economy::IncomeEvent &e)
	{
		const Player *owner = m_logic.players().getNthPlayer(e.playerIndex);
		const int side = sideOf(owner);
		const Object *o = m_logic.findObjectByID(e.object);
		if (side < 0 || !o)
		{
			return;
		}
		const TerrainResourceBehavior *farm = nullptr;
		for (const auto &m : o->modules())
		{
			farm = farm ? farm : dynamic_cast<const TerrainResourceBehavior *>(m.get());
		}
		std::array<long long, 3> &paid = m_income[{ side, (int)(e.frame / 300), farm || is(*o->getTemplate(), "STRUCTURE") ? o->getTemplate()->getName() : "kill" }];
		paid[0] += e.amount;
		paid[1] += 1;
		paid[2] += farm ? (long long)(farm->claimShare() * 1000.0f) : 0;
	}

	// every fighter's health against the frame before; the body knows who hit it last
	void watchHarm(std::uint32_t now)
	{
		for (const Object *o = m_logic.getFirstObject(); o; o = o->getNextObject())
		{
			const Player *owner = o->getControllingPlayer();
			const int side = sideOf(owner);
			const ThingTemplate &tt = *o->getTemplate();
			if (side < 0 || is(tt, "HORDE") || is(tt, "PROJECTILE"))
			{
				continue;
			}
			const ActiveBody *body = dynamic_cast<const ActiveBody *>(o->getBodyModule());
			if (!body || !(body->getMaxHealth() > 0.0f))
			{
				continue;
			}
			const auto [it, fresh] = m_health.try_emplace(o->getID(), body->getHealth());
			const float lost = it->second - body->getHealth();
			it->second = body->getHealth();
			if (is(tt, "STRUCTURE"))
			{
				if (!fresh && lost != 0.0f)
				{
					m_changed.insert(o->getID());
				}
				if (!fresh && lost > 0.0f)
				{
					const Object *who = m_logic.findObjectByID(body->lastDamager());
					const Object *with = who ? who->getHordeObject(false) : nullptr;
					m_blows[{ with ? with->getID() : who ? who->getID() : INVALID_ID, o->getID() }] += (double)lost;
				}
				continue;
			}
			if (fresh || !(lost > 0.0f))
			{
				continue;
			}
			const Object *horde = o->getHordeObject(false);
			const ThingTemplate &whole = horde ? *horde->getTemplate() : tt;
			auto [man, unknown] = m_manWorth.try_emplace(&whole, 0.0);
			if (unknown)
			{
				man->second = (double)BuildAssistant::buildCost(whole) / std::max(1, AICombatModel::fromTestObject(m_logic, horde ? *horde : *o).memberCount);
			}
			std::string source = "nobody";
			if (const Object *who = m_logic.findObjectByID(body->lastDamager()))
			{
				const Object *with = who->getHordeObject(false);
				source = m_hitters[who->getID()] = (with ? with : who)->getTemplate()->getName();
			}
			else if (const auto gone = m_hitters.find(body->lastDamager()); gone != m_hitters.end())
			{
				source = gone->second;
			}
			int type = -1;
			const char *how = body->lastDamageRecordType(type) && type >= 0 && type < 28 ? TheDamageNames[type] : "?";
			m_harm[{ side, (int)(now / 300), source, how }] += man->second * (double)lost / (double)body->getMaxHealth();
		}
	}

	struct Building
	{
		int side = 0;
		const char *kind = "";
		std::string name;
		int x = 0, y = 0, cost = 0;
		std::uint32_t first = 0, last = 0;
		bool sold = false, counts = false;
		unsigned stamp = 0;
	};

	bool is(const ThingTemplate &tt, const char *kind) const { return m_logic.economy().templateKindOf(tt, kind); }

	const char *buildingKind(const Object &o) const
	{
		const ThingTemplate &tt = *o.getTemplate();
		if (AIBattlefield::earns(tt)) // first: some farms are command centres to the data
		{
			return "farm";
		}
		if (is(tt, "COMMANDCENTER") || is(tt, "CASTLE_KEEP"))
		{
			return "fortress";
		}
		if (AIBattlefield::isWall(m_logic, tt) || AIBattlefield::isGate(m_logic, tt))
		{
			return "wall";
		}
		return o.getProductionUpdate() ? "factory" : (is(tt, "CAN_ATTACK") ? "tower" : "other");
	}

	const char *unitKind(const Object &o)
	{
		const AICombatModel::Squad s = AICombatModel::fromTestObject(m_logic, o);
		return s.isHero ? "hero" : (s.minRange > 0 || is(*o.getTemplate(), "SIEGEENGINE") ? "siege" : (s.isRanged ? "ranged" : "melee"));
	}

	GameLogic &m_logic;
	std::vector<const Player *> m_players;
	int m_every;
	unsigned m_stamp = 0;
	std::map<ObjectID, Building> m_buildings;
	std::map<ObjectID, std::string> m_names;
	std::ostringstream m_shots;
	std::map<ObjectID, float> m_health;
	std::map<ObjectID, std::string> m_hitters;
	std::map<std::pair<ObjectID, ObjectID>, double> m_blows; ///< since the last shot
	std::set<ObjectID> m_changed;
	std::map<const ThingTemplate *, double> m_manWorth;
	std::map<std::tuple<int, int, std::string, std::string>, double> m_harm;
	std::map<std::tuple<int, int, std::string>, std::array<long long, 3>> m_income;
};
