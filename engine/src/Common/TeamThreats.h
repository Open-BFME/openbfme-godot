// OpenBFME. GPL-3.0.
//
// Lane UBER-MT (docs/UBER.md; Enhanced only): the read-only half of every team's threat order (Team::updateThreatOrder, RW 0x7A59CB: the walk over all its
// members and their hordes, RW 0x7A0141), made on the logic job pool before the pass over the teams (ScriptEngine::updateTeamStates).
// enhanced-only: a team's threat is of the start of that pass, so it misses what the team scripts that ran before its turn changed.
#pragma once

#include "Common/Team.h"

#include <vector>

struct TeamThreat
{
	float total = 0.0f;
	Coord3D position{};
	ObjectID target = INVALID_ID;
	int openHordes = 0; ///< hordes with a free slot
	static TeamThreat of(Team &team, GameLogic &logic);
};

class TeamThreats
{
public:
	// the threats of `teams`; Team::updateThreatOrder takes them from here while this object lives (on its thread)
	TeamThreats(GameLogic &logic, const std::vector<Team *> &teams);
	~TeamThreats();
	TeamThreats(const TeamThreats &) = delete;
	TeamThreats &operator=(const TeamThreats &) = delete;
	static const TeamThreat *find(const Team &team); ///< null: none was made for it

private:
	std::vector<std::pair<const Team *, TeamThreat>> m_threats; ///< by address
	const TeamThreats *m_outer;
};
