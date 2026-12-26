// OpenBFME. GPL-3.0.
//
// MatchFilm (Commander v2, phase 4): where everything of both players stood, every `every` frames, and which building stood from when to when. film.py draws it. It sees
// through the fog of war and only reads the game: it is for whoever looks at a match, never for a player in it.
//
//   buildings  id, side, kind ("fortress", "factory", "farm", "tower", "wall", "other"), name, x, y, worth, first frame, last frame (-1: still stood at the end),
//              whether its owner sold it, and whether it keeps its owner in the game (the data's VictoryConditionStructureObjectFilter)
//   shots      frame, then for every unit (a horde is one): id, side, kind ("melee", "ranged", "siege", "hero", "worker"), x, y, worth, command points it holds
//   names      the data's name of every unit, by id
//
// Sides: 0 and 1 are the players, 2 is everybody else who is the first one's enemy (creeps and their lairs).

#pragma once

#include "Common/BuildAssistant.h"
#include "Common/Player.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/Economy.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SkirmishAI/AIBattlefield.h"
#include "GameLogic/SkirmishAI/AICombatModel.h"
#include "GameLogic/SkirmishAI/ArmyValue.h"

#include <array>
#include <map>
#include <sstream>
#include <string>

class MatchFilm
{
public:
	MatchFilm(GameLogic &logic, const Player *a, const Player *b, int every) : m_logic(logic), m_players{ a, b }, m_every(every) {}

	void frame()
	{
		const std::uint32_t now = m_logic.getFrame();
		if (m_every <= 0 || (int)now % m_every != 0)
		{
			return;
		}
		static const int sold = ObjectTemplateInfoBuilder::objectStatusIndex("SOLD");
		++m_stamp;
		std::map<ObjectID, int> points; // the members of a horde hold them, not the horde
		for (const Object *o = m_logic.getFirstObject(); o; o = o->getNextObject())
		{
			if (o->isCountedInCommandPoints())
			{
				const Object *horde = o->getHordeObject(false);
				points[horde ? horde->getID() : o->getID()] += m_logic.economy().commandPointUsageOf(*o);
			}
		}
		std::ostringstream shot;
		for (const Object *o = m_logic.getFirstObject(); o; o = o->getNextObject())
		{
			const Player *owner = o->getControllingPlayer();
			const int side = owner == m_players[0] ? 0 : (owner == m_players[1] ? 1 : (owner && m_players[0] && m_players[0]->getRelationship(owner->getDefaultTeam()) == ENEMIES ? 2 : -1));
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
			const bool worker = is(tt, "DOZER");
			if (is(tt, "HORDE_MEMBER") || (!worker && ArmyValue::kindOf(*o) == ArmyValue::Kind::None))
			{
				continue;
			}
			m_names.try_emplace(o->getID(), tt.getName());
			shot << (shot.tellp() > 0 ? "," : "") << "[" << o->getID() << "," << side << ",\"" << (worker ? "worker" : unitKind(*o)) << "\"," << x << "," << y << "," << ArmyValue::milliValue(*o) / 1000 << "," << points[o->getID()] << "]";
		}
		m_shots << (m_shots.tellp() > 0 ? "," : "") << "[" << now << ",[" << shot.str() << "]]";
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
		out << "}}";
		return out.str();
	}

private:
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
	std::array<const Player *, 2> m_players;
	int m_every;
	unsigned m_stamp = 0;
	std::map<ObjectID, Building> m_buildings;
	std::map<ObjectID, std::string> m_names;
	std::ostringstream m_shots;
};
