// OpenBFME. GPL-3.0.
//
// AIForecast (Commander v2, phase 4; OpenBFME, not a port): what would come of it if these squads went there. The strategist asks it before every attack, before a
// defence and while a fight goes on.
//
//   who is met   the enemies' squads that are known, with the weight of what is left of the knowledge (a squad in sight counts in full, one that nobody has seen for
//                minutes hardly), and with their real distance: who is far away comes late, and not everybody comes. Then those nobody has seen: the strategist guesses
//                what each enemy has of them, here they get bodies: the kinds seen of him before, or our own kinds while nothing has been seen
//   the fight    AICombatModel, both sides as they stand, with the armed buildings that reach the place and the allies' squads that are there
//   the razing   the hit points of the buildings against the damage these squads do to them
//
// Integers only, no state.

#pragma once

#include "GameLogic/SkirmishAI/AIBattlefield.h"
#include "GameLogic/SkirmishAI/AICombatModel.h"

#include <vector>

class GameLogic;
struct AIPlan;

class AIForecast
{
public:
	typedef std::vector<const AIBattlefield::Own *> Squads;

	struct Unseen ///< soldiers that must be somewhere
	{
		int worth = 0;  ///< resources
		int x = 0, y = 0; ///< where they are taken to be
		int owner = -1;   ///< player index
	};
	struct Question
	{
		Squads who;
		int x = 0, y = 0;
		bool march = true;   ///< they arrive together, in front of the place; false: from where each of them stands
		int before = 700;    ///< world units: so far in front of it they are drawn up
		int seconds = 0;     ///< only so much of the fight; 0: until it is over, or the model's horizon
		int rumours = 1000;  ///< per mille of the enemies nobody has seen
		bool ourHouses = false; ///< our armed buildings around the place help, and our allies'
		int foesWithin = 0;  ///< only enemies this near to the place, 0: all, the farther the fewer
		int owner = -1;      ///< player index: whose place it is; fewer of the other enemies come there (AIPlan::foeHelps). -1: nobody's
		int guards = 0;      ///< resources: soldiers nobody has seen at the place itself, unless some are in sight there
		bool stronghold = false; ///< a base nobody has seen: it shoots like our own
	};
	struct Result
	{
		int ownLeft = 1000;  ///< per mille of our worth
		int foeLeft = 0;     ///< per mille of the worth of the soldiers met
		long long ownLoss = 0, foeLoss = 0; ///< resources
		long long met = 0;   ///< resources of soldiers met
		int seconds = 0;     ///< until none of them was left, or the model's horizon
		bool won() const { return foeLeft <= 100 && ownLeft > 0; }
	};

	AIForecast(const GameLogic &logic, const AIBattlefield &field, const AIPlan &plan, std::vector<Unseen> unseen);

	static int weightOf(const AIBattlefield::Foe &foe, const AIPlan &plan); ///< per mille
	Result fight(const Question &q) const;
	// how long `who` need for these buildings, one after the other as far as they get in each other's way
	typedef std::vector<const AICombatModel::Squad *> Bodies;
	static constexpr int kNever = 3600; ///< seconds: they cannot, or not in this game
	int razeSeconds(const Bodies &who, const Bodies &buildings) const;
	static Bodies bodies(const Squads &who);

	static int worthOf(const Squads &who);
	static int slowest(const Squads &who); ///< world units in a second

private:
	std::vector<AICombatModel::Squad> met(const Question &q) const;
	void imagine(long long milliWorth, int x, int y, int owner, std::vector<AICombatModel::Squad> &out) const;

	GameLogic &m_logic;
	const AIBattlefield &m_field;
	const AIPlan &m_plan;
	const std::vector<Unseen> m_unseen; ///< of each enemy
};
