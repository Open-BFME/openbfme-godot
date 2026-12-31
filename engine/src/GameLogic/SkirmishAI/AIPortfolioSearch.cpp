// OpenBFME. GPL-3.0. See AIPortfolioSearch.h (Commander v2, phase 3; not a port).

#include "GameLogic/SkirmishAI/AIPortfolioSearch.h"

#include <algorithm>
#include <array>

namespace
{
// The stance by the unit's own StanceTemplate: what it deals for what it takes.
//  * Who runs over others (`Script::Trample`): Aggressive, for its damage.
//  * Melee: the best of the three, from the start of the fight. A change in the middle of it interrupts the men.
//  * Shooters: Aggressive while nobody hurts them, then HoldGround when it is the best.
//  * Who has the best ratio in Battle (most heroes) stays in it.
int recommendStance(const AICombatModel::Engagement &eng, size_t idx, AICombatModel::Script script)
{
	const AICombatModel::Squad &me = eng.own[idx];
	if (me.stanceDmgPm[2] == 1000 && me.stanceTakenPm[3] == 1000)
	{
		return 1;
	}

	if (script == AICombatModel::Script::Retreat)
	{
		return me.stanceTakenPm[3] < me.stanceTakenPm[1] ? 3 : 1;
	}
	if (script == AICombatModel::Script::Trample)
	{
		return me.stanceDmgPm[2] > me.stanceDmgPm[1] ? 2 : 1;
	}

	const long long effBattle = 1000;
	const long long effAgg = (long long)me.stanceDmgPm[2] * 1000 / std::max(1, me.stanceTakenPm[2]);
	const long long effHold = (long long)me.stanceDmgPm[3] * 1000 / std::max(1, me.stanceTakenPm[3]);

	// shooters
	if (me.isRanged)
	{
		if (!me.underFire)
		{
			return me.stanceDmgPm[2] > me.stanceDmgPm[1] ? 2 : 1;
		}
		if (effHold > effBattle && effHold >= effAgg) return 3;
		return 1;
	}

	// Battle is the best
	if (effBattle >= effHold && effBattle >= effAgg)
	{
		return 1;
	}

	// With MeleeBehavior = HOLD_GROUND the back rows never reach the enemy (HordeAIUpdateCombat.cpp, RW 0x98B7CC): only under fire before the contact, or for pikes that
	// wait for riders
	if (me.holdGroundFreezesMelee)
	{
		int closeMelee = 0;
		bool cavThreat = false;
		bool inRangedThreat = false;
		for (size_t j = 0; j < eng.enemy.size(); ++j)
		{
			const AICombatModel::Squad &e = eng.enemy[j];
			if (e.hp <= 0 || e.isStructure) continue;
			const int d = AICombatModel::dist2d(me.x, me.y, e.x, e.y);
			if (!e.isRanged && d <= 135) ++closeMelee;
			if (e.canTrample && d <= 260) cavThreat = true;
			if (e.isRanged && d <= e.range + 60) inRangedThreat = true;
		}
		if ((me.hasCrushRevenge && cavThreat) || (closeMelee == 0 && inRangedThreat))
		{
			return 3;
		}
		return effAgg > effBattle ? 2 : 1;
	}

	// the men still surround the enemy in HoldGround
	if (effHold >= effAgg && effHold > effBattle)
	{
		return 3;
	}
	if (effAgg > effBattle)
	{
		return 2;
	}
	return 1;
}
} // namespace

AIPortfolioSearch::Plan AIPortfolioSearch::search(const AICombatModel::Engagement &eng)
{
	Plan plan;
	const size_t nO = eng.own.size();
	if (nO == 0 || eng.enemy.empty())
	{
		return plan;
	}

	bool hasFriendlyRanged = false;
	long long ownVal = 0;
	long long enemyVal = 0;
	for (const auto &s : eng.own)
	{
		if (s.isRanged) hasFriendlyRanged = true;
		ownVal += s.value;
	}
	for (const auto &e : eng.enemy)
	{
		enemyVal += e.value;
	}
	const bool allowHeroRetreat = nO >= 3 && enemyVal * 4 > ownVal;

	static constexpr std::array<AICombatModel::Script, 4> kUniformSeeds = {
		AICombatModel::Script::FocusBest,
		AICombatModel::Script::FocusWeak,
		AICombatModel::Script::FocusThreat,
		AICombatModel::Script::FocusNearest
	};

	std::vector<AICombatModel::Assignment> best(nO);
	AICombatModel::Outcome bestOut;
	bool haveBest = false;

	for (AICombatModel::Script seed : kUniformSeeds)
	{
		std::vector<AICombatModel::Assignment> cur(nO);
		for (size_t i = 0; i < nO; ++i)
		{
			AICombatModel::Script s = seed;
			if (eng.own[i].canTrample)
			{
				for (size_t j = 0; j < eng.enemy.size(); ++j)
				{
					if (eng.canTrampleOE[i * eng.enemy.size() + j])
					{
						s = AICombatModel::Script::Trample;
						break;
					}
				}
			}
			cur[i] = AICombatModel::Assignment{ s, recommendStance(eng, i, s) };
		}
		const AICombatModel::Outcome o = AICombatModel::simulate(eng, cur);
		++plan.rollouts;
		if (!haveBest || o.score > bestOut.score)
		{
			haveBest = true;
			bestOut = o;
			best = std::move(cur);
		}
	}

	const size_t limit = std::min(nO, kMaxSearchSquads);
	std::vector<AICombatModel::Script> cands;
	cands.reserve(8);

	for (int pass = 0; pass < kPasses; ++pass)
	{
		bool improvedAny = false;
		for (size_t i = 0; i < limit; ++i)
		{
			const AICombatModel::Squad &me = eng.own[i];
			cands.clear();
			cands.push_back(AICombatModel::Script::FocusBest);
			cands.push_back(AICombatModel::Script::FocusWeak);
			cands.push_back(AICombatModel::Script::FocusThreat);
			cands.push_back(AICombatModel::Script::FocusNearest);
			if (me.canTrample)
			{
				bool anySafe = false;
				for (size_t j = 0; j < eng.enemy.size(); ++j)
				{
					if (eng.canTrampleOE[i * eng.enemy.size() + j])
					{
						anySafe = true;
						break;
					}
				}
				if (anySafe) cands.push_back(AICombatModel::Script::Trample);
			}
			if (me.isRanged)
			{
				cands.push_back(AICombatModel::Script::Kite);
			}
			if (!me.isRanged && !me.canTrample && hasFriendlyRanged)
			{
				cands.push_back(AICombatModel::Script::Screen);
			}
			if (allowHeroRetreat && me.isHero && me.underFire && me.hp * 100 < me.maxHp * 22)
			{
				cands.push_back(AICombatModel::Script::Retreat);
			}

			const AICombatModel::Assignment orig = best[i];
			for (AICombatModel::Script sc : cands)
			{
				if (sc == orig.script) continue;
				best[i] = AICombatModel::Assignment{ sc, recommendStance(eng, i, sc) };
				const AICombatModel::Outcome o = AICombatModel::simulate(eng, best);
				++plan.rollouts;
				if (o.score > bestOut.score + 2500)
				{
					bestOut = o;
					improvedAny = true;
					break;
				}
				else
				{
					best[i] = orig;
				}
			}
		}
		if (!improvedAny) break;
	}

	plan.assignments = std::move(best);
	plan.expected = bestOut;
	return plan;
}
