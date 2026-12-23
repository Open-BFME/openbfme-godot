// OpenBFME. GPL-3.0.
//
// AIPortfolioSearch (Commander v2, phase 3; OpenBFME, not a port): fixed-budget, deterministic Portfolio Greedy Search over AICombatModel.
//
// Starts from the best uniform squad script across the engagement, then runs kPasses coordinate-descent passes improving one squad's script at a time
// (capped at kMaxSearchSquads squads in deterministic order, never wall-clock), and assigns each squad its optimal stance (Aggressive when unthreatened/flanking,
// Hold Ground when tanking heavy focus or bracing pikes against cavalry, Battle otherwise).

#pragma once

#include "GameLogic/SkirmishAI/AICombatModel.h"

#include <vector>

class AIPortfolioSearch
{
public:
	static constexpr size_t kMaxSearchSquads = 16;
	static constexpr int kPasses = 2;

	struct Plan
	{
		std::vector<AICombatModel::Assignment> assignments;
		AICombatModel::Outcome expected;
		int rollouts = 0;
	};

	static Plan search(const AICombatModel::Engagement &eng);
};
