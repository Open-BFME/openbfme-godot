// OpenBFME. GPL-3.0.
//
// CommanderDrill (Commander v2): a brain that wants nothing and tries everything. It gives random orders of every kind AIActuator has, to random units at random
// targets, and counts what became of them. The match harness and the tests play it to show that every order of every faction gets through, that a game with a
// commander is the same on every machine, and that it can be saved and loaded. In no shipped build.

#pragma once

#include "Common/Player.h"
#include "Common/StateHash.h"
#include "GameLogic/AI/AIXfer.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/PlayerCommands.h"
#include "GameLogic/SkirmishAI/AICommander.h"

#include <algorithm>
#include <iterator>
#include <map>
#include <string>
#include <vector>

class CommanderDrill : public AICommanderBrain
{
public:
	typedef std::map<std::string, std::uint32_t> Tally; ///< "order: result" -> times

	explicit CommanderDrill(std::uint32_t seed, int triesPerFrame = 6) : m_state(seed * 2654435761u | 1u), m_tries(triesPerFrame) {}

	const char *name() const override { return "drill"; }
	std::unique_ptr<AICommanderBrain> fresh() const override { return std::make_unique<CommanderDrill>(0u, m_tries); }
	const Tally &tally() const { return m_tally; }

	void think(const GameLogic &logic, const Player &self, const AIKnowledge &known, AIActuator &act) override
	{
		Scene s{ logic, self, known, act };
		if (!logic.terrain() || !logic.terrain()->getLargestExtent(s.maxX, s.maxY))
		{
			return;
		}
		for (const Object *o = logic.getFirstObject(); o; o = o->getNextObject())
		{
			if (o->getControllingPlayer() != &self || o->isEffectivelyDead())
			{
				continue;
			}
			if (o->getContainedBy() && !o->getHordeObject(false))
			{
				s.riders.push_back(o);
			}
			else if (PlayerCommands::isSelectable(*o))
			{
				(o->isKindOfName("STRUCTURE") ? s.structures : s.units).push_back(o);
			}
		}
		for (const auto &[id, r] : known.records())
		{
			if (r.state == AIKnowledge::State::Visible)
			{
				(r.kind == AIKnowledge::Kind::Structure ? s.seenStructures : s.seenUnits).push_back(id);
			}
			s.records.push_back(&r);
		}
		for (int i = 0; i < m_tries; ++i)
		{
			order(s);
		}
	}

	void crc(StateHasher &h) const override
	{
		h.addU32(m_state);
		for (const auto &[what, times] : m_tally)
		{
			h.addString(what);
			h.addU32(times);
		}
	}
	void xfer(Xfer &x, const GameLogic &) override
	{
		x.xferUnsignedInt(&m_state);
		AIXfer::map(x, m_tally, 5, [&x](std::string &what, std::uint32_t &times) {
			x.xferAsciiString(&what);
			x.xferUnsignedInt(&times);
		});
	}

private:
	struct Scene
	{
		const GameLogic &logic;
		const Player &self;
		const AIKnowledge &known;
		AIActuator &act;
		float maxX = 0.0f, maxY = 0.0f;
		std::vector<const Object *> units, structures, riders;
		std::vector<ObjectID> seenUnits, seenStructures;
		std::vector<const AIKnowledge::Record *> records;
	};

	// 0 .. n - 1. Never two in one argument list: compilers differ in which comes first
	int pick(int n)
	{
		m_state ^= m_state << 13;
		m_state ^= m_state >> 17;
		m_state ^= m_state << 5;
		return (int)(m_state % (std::uint32_t)n);
	}
	template <typename T>
	T any(const std::vector<T> &from, T none)
	{
		return from.empty() ? none : from[(size_t)pick((int)from.size())];
	}
	float facing() { return (float)(pick(629) - 314) / 100.0f; }
	AIActuator::Target around(const Coord3D &p, int radius)
	{
		const int dx = pick(2 * radius + 1) - radius;
		const int dy = pick(2 * radius + 1) - radius;
		return AIActuator::Target::at(p.x + (float)dx, p.y + (float)dy, facing());
	}
	AIActuator::Target somewhere(const Scene &s)
	{
		const int how = pick(3);
		if (how == 0 && !s.records.empty())
		{
			return around(any(s.records, s.records.front())->position, 150);
		}
		if (how == 1 && !s.structures.empty())
		{
			return around(*any(s.structures, s.structures.front())->getPosition(), 400);
		}
		const int x = pick((int)s.maxX + 1);
		const int y = pick((int)s.maxY + 1);
		return AIActuator::Target::at((float)x, (float)y, facing());
	}
	ObjectID anyId(const std::vector<ObjectID> &from) { return any(from, (ObjectID)INVALID_ID); }
	AIActuator::Units someUnits(const Scene &s)
	{
		AIActuator::Units out;
		for (int n = 1 + pick(4); n > 0 && !s.units.empty(); --n)
		{
			const Object &unit = *any(s.units, s.units.front());
			if (!unit.isKindOfName("DOZER") || pick(15) == 0) // left alone, they finish something
			{
				out.push_back(unit.getID());
			}
		}
		return out;
	}
	ObjectID anyone(const Scene &s) // to aim at: seen, or its own
	{
		switch (pick(4))
		{
		case 0: return anyId(s.seenUnits);
		case 1: return anyId(s.seenStructures);
		case 2: return s.units.empty() ? INVALID_ID : any(s.units, s.units.front())->getID();
		default: return s.structures.empty() ? INVALID_ID : any(s.structures, s.structures.front())->getID();
		}
	}
	void note(const std::string &order, AIActuator::Result r) { ++m_tally[order + ": " + AIActuator::name(r)]; }

	void press(Scene &s)
	{
		const std::vector<const Object *> &from = pick(5) < 2 ? s.units : s.structures;
		if (from.empty())
		{
			return;
		}
		const Object &source = *any(from, from.front());
		std::map<int, std::vector<AIActuator::Button>> usable; // by command, so that a set of thirty buildings does not crowd out the one upgrade
		bool fortress = false; // recruits heroes
		for (const AIActuator::Button &b : s.act.buttons(source.getID()))
		{
			fortress = fortress || b.button->m_command == GUI_COMMAND_REVIVE;
			if (b.button->m_command == GUI_COMMAND_PUSH_VISIBLE_COMMAND_RANGE || b.button->m_command == GUI_COMMAND_POP_VISIBLE_COMMAND_RANGE)
			{
				continue; // pages of the bar: nothing to order
			}
			if (b.state == ButtonState::Enabled || b.state == ButtonState::Active)
			{
				usable[b.button->m_command].push_back(b);
			}
		}
		if (usable.empty())
		{
			return;
		}
		auto kind = usable.begin();
		std::advance(kind, pick((int)usable.size()));
		const AIActuator::Button b = kind->second[(size_t)pick((int)kind->second.size())];
		const std::string what = std::string("press ") + GUICommandName(b.button->m_command);
		if ((b.button->m_command == GUI_COMMAND_SELL || b.button->m_command == GUI_COMMAND_CASTLE_PACK) && (fortress || s.structures.size() < 12 || pick(40) != 0))
		{
			return; // or nothing would be left to give orders to
		}
		if (b.button->m_command == GUI_COMMAND_STOP && pick(10) != 0)
		{
			return;
		}
		AIActuator::Target target = pick(4) == 0 ? somewhere(s) : around(*source.getPosition(), 300);
		target.object = anyone(s);
		AIActuator::Units units{ source.getID() };
		if (!source.isKindOfName("STRUCTURE") && pick(3) == 0)
		{
			const AIActuator::Units more = someUnits(s);
			units.insert(units.end(), more.begin(), more.end());
		}
		note(what, s.act.press(units, b.slot, target));
		if (b.button->hasOption(COMMAND_OPTION_CANCELABLE) && pick(6) == 0)
		{
			note(std::string("cancel ") + GUICommandName(b.button->m_command), s.act.cancelQueued(source.getID(), b.slot, pick(2) == 0));
		}
		if (b.button->m_autoAbility && pick(3) == 0)
		{
			note(std::string("auto ") + GUICommandName(b.button->m_command), s.act.autoAbility(source.getID(), b.slot));
		}
	}

	void order(Scene &s)
	{
		const int roll = pick(100);
		const AIActuator::Units units = someUnits(s);
		const AIActuator::Target to = somewhere(s);
		if (roll < 50)
		{
			press(s);
		}
		else if (roll < 53)
		{
			const std::vector<AIActuator::Science> sciences = s.act.sciences();
			if (!sciences.empty())
			{
				note("science", s.act.buyScience(sciences[(size_t)pick((int)sciences.size())].slot));
			}
		}
		else if (roll < 56)
		{
			const std::vector<AIActuator::Spell> spells = s.act.spells();
			if (!spells.empty())
			{
				note("spell", s.act.castSpell(spells[(size_t)pick((int)spells.size())].slot, to));
			}
		}
		else if (roll < 66)
		{
			static const AIActuator::Move hows[] = { AIActuator::Move::Normal, AIActuator::Move::Attack, AIActuator::Move::Force, AIActuator::Move::Waypoint };
			static const char *const names[] = { "move", "attack-move", "force-move", "waypoint" };
			const int how = pick(4);
			note(names[how], s.act.move(units, to.place.x, to.place.y, hows[how]));
		}
		else if (roll < 68)
		{
			const bool attack = pick(2) == 0;
			note("formation", s.act.formation(units, to.place.x, to.place.y, to.angle, (float)(50 + pick(500)), attack));
		}
		else if (roll < 74)
		{
			note("attack", s.act.attack(units, pick(2) == 0 ? anyId(s.seenUnits) : anyId(s.seenStructures)));
		}
		else if (roll < 76)
		{
			const bool ground = pick(2) == 0;
			note(ground ? "force-attack ground" : "force-attack", s.act.forceAttack(units, ground ? to : AIActuator::Target::of(anyone(s))));
		}
		else if (roll < 80)
		{
			note("enter", s.act.enter(units, anyone(s)));
		}
		else if (roll < 84)
		{
			note("capture", s.act.capture(units, anyId(s.seenStructures)));
		}
		else if (roll < 88)
		{
			AIActuator::Units workers;
			for (const Object *o : s.units)
			{
				if (o->isKindOfName("DOZER"))
				{
					workers.push_back(o->getID());
				}
			}
			const AIActuator::Units worker = workers.empty() ? units : AIActuator::Units{ any(workers, workers.front()) };
			const ObjectID structure = s.structures.empty() ? INVALID_ID : any(s.structures, s.structures.front())->getID();
			note("work", s.act.work(worker, structure));
		}
		else if (roll < 90)
		{
			note("siege", s.act.deploySiege(units, anyId(s.seenStructures)));
		}
		else if (roll < 92)
		{
			note("stance", s.act.setStance(units, 1 + pick(3)));
		}
		else if (roll < 94)
		{
			note("rally", s.act.rally(s.structures.empty() ? INVALID_ID : any(s.structures, s.structures.front())->getID(), to.place.x, to.place.y));
		}
		else if (roll < 95)
		{
			note("firing arc", s.act.turnFiringArc(units, to.place.x, to.place.y));
		}
		else if (roll < 96)
		{
			const int ally = pick(s.logic.players().getPlayerCount());
			note("tribute", s.act.tribute(ally, 1 + pick(200)));
		}
		else if (roll < 97)
		{
			note("stop", s.act.stop(units));
		}
		else if (!s.riders.empty())
		{
			const Object &rider = *any(s.riders, s.riders.front());
			const ObjectID container = rider.getContainedBy()->getID();
			note(roll == 97 ? "evacuate" : "exit", roll == 97 ? s.act.evacuate(container) : s.act.exit(rider.getID(), container));
		}
		else if (!s.structures.empty())
		{
			const ObjectID structure = any(s.structures, s.structures.front())->getID();
			note("cancel construction", s.act.cancelConstruction(structure));
		}
	}

	std::uint32_t m_state;
	int m_tries;
	Tally m_tally;
};
