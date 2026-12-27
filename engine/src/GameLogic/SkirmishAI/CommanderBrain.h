// OpenBFME. GPL-3.0.
//
// CommanderBrain (Commander v2): full fair skirmish commander integrating Phase 2 (AIQuartermaster + AISpellbook),
// Phase 3 (AITactician + AICombatModel + AIPortfolioSearch), and Phase 4 (AIStrategist) (docs/COMMANDER-V2-SPEC.md).

#pragma once

#include "GameLogic/GameLogic.h"
#include "GameLogic/SkirmishAI/AIBattlefield.h"
#include "GameLogic/SkirmishAI/AICommander.h"
#include "GameLogic/SkirmishAI/AIQuartermaster.h"
#include "GameLogic/SkirmishAI/AIStrategist.h"
#include "GameLogic/SkirmishAI/AITactician.h"

class CommanderBrain : public AICommanderBrain
{
public:
	const char *name() const override { return "v2"; }
	std::unique_ptr<AICommanderBrain> fresh() const override { return std::make_unique<CommanderBrain>(); }
	void think(const GameLogic &logic, const Player &self, const AIKnowledge &known, AIActuator &act) override
	{
		AIArsenalTuning::byCount = quartermaster.plan.front > 0; // EXPERIMENT
		if (logic.getFrame() % AITactician::kTickPeriod != 0)
		{
			quartermaster.think(logic, self, known, act, &strategist.economy(), &strategist.spells());
			return;
		}
		const AIBattlefield field(logic, self, known);
		strategist.think(logic, self, field, quartermaster.plan, act, quartermaster.refunded());
		quartermaster.think(logic, self, known, act, &strategist.economy(), &strategist.spells());
		tactician.carryOut(logic, self, known, field, strategist, quartermaster.plan, act);
	}
	void crc(StateHasher &h) const override
	{
		strategist.crc(h);
		quartermaster.crc(h);
		tactician.crc(h);
	}
	void xfer(Xfer &x, const GameLogic &) override
	{
		strategist.xfer(x);
		quartermaster.xfer(x);
		tactician.xfer(x);
	}

	AIStrategist strategist;
	AIQuartermaster quartermaster;
	AITactician tactician;
};
