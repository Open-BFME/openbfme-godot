// OpenBFME. GPL-3.0.
//
// CommanderBrain (Commander v2): the brain of the commander that plays. So far it runs its economy (phase 2, AIQuartermaster); how it fights and what it fights for come
// with phases 3 and 4 (docs/COMMANDER-V2-SPEC.md).

#pragma once

#include "GameLogic/SkirmishAI/AICommander.h"
#include "GameLogic/SkirmishAI/AIQuartermaster.h"
#include "GameLogic/SkirmishAI/AITactician.h"

class CommanderBrain : public AICommanderBrain
{
public:
	const char *name() const override { return "v2"; }
	std::unique_ptr<AICommanderBrain> fresh() const override { return std::make_unique<CommanderBrain>(); }
	void think(const GameLogic &logic, const Player &self, const AIKnowledge &known, AIActuator &act) override
	{
		quartermaster.think(logic, self, known, act);
		tactician.think(logic, self, known, act);
	}
	void crc(StateHasher &h) const override
	{
		quartermaster.crc(h);
		tactician.crc(h);
	}
	void xfer(Xfer &x, const GameLogic &) override
	{
		quartermaster.xfer(x);
		tactician.xfer(x);
	}

	AIQuartermaster quartermaster;
	AITactician tactician;
};
