// OpenBFME. GPL-3.0.
//
// AISpellbook (Commander v2; OpenBFME, not a port): which powers the commander buys with its spell points, and the powers it uses at home.
//
// A power is known by its class, which the data gives (AISpecialPowerUpdate's SpecialPowerAIType on the spell book object): it heals, it strikes, it breaks buildings.
// The plan holds what a point spent on each class is worth. A science is judged with everything that has to be bought before it: the way to it with the best worth per
// point is taken, and of that way the best that can be bought next.
//
// Used here: the powers for the own buildings and the wounded. The powers of a battle belong to who leads the battle.
//
// No simulation state.

#pragma once

#include "Common/Science.h"
#include "GameLogic/SkirmishAI/AIActuator.h"

#include <string>
#include <vector>

class AIHoldings;
class AICatalog;
class GameLogic;
class Player;
struct AIPlan;

class AISpellbook
{
public:
	AISpellbook(const GameLogic &logic, const Player &self, const AIPlan &plan, AIActuator &act);

	// buys and casts what is due; what it did, for the journal
	std::vector<std::string> think(const AICatalog &catalog, const AIHoldings &have);

private:
	struct Way
	{
		bool possible = false;
		int cost = 0;
		std::vector<size_t> steps; ///< indices into m_sciences, what comes first first
	};
	Way wayTo(ScienceType science, std::vector<ScienceType> &onTheWay) const;
	int worthOf(int type) const; ///< of a point, per mille
	int nextToBuy() const;       ///< a slot; -1: nothing, or it saves for something

	const GameLogic &m_logic;
	const Player &m_self;
	const AIPlan &m_plan;
	AIActuator &m_act;
	std::vector<AIActuator::Science> m_sciences;
	std::vector<int> m_worth;     ///< per science
	struct Power
	{
		AIActuator::Spell spell;
		int type = -1; ///< AISpecialPowerType, -1: the data names none
	};
	std::vector<Power> m_powers;
};
