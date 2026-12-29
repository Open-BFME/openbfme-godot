// OpenBFME. GPL-3.0.
//
// AIPowers (Commander v2, phase 4; OpenBFME, not a port): what the buttons of a hero or a squad are good for, on whom and when. Everything comes from what the
// player's own button shows him: who may be its target, the circle under the cursor, the range, the time until it is ready again, and the data's own hint for what a
// computer player should do with it (AISpecialPowerUpdate). No template is named here.
//
//   Rouse   no target: a rage, a horn, a terror around himself     enough enemies near him
//   Strike  one enemy                                              the dearest single one in reach; of a horde a hero hits one man
//   Blast   a place, or an enemy with a circle around him          where most of the enemies' worth stands in the circle
//   Break   one building
//   Call    allies who appear beside him                           enough enemies near him
//   Teach   experience for his own around a place                  where most of his own stand in the circle, in a fight or not
//   Heal    his own around him or a place                          where most is wounded
// Nobody mounts a horse: on it the heroes lose more and kill less in the same battles (openbfme_combat_arena --heroes), and their squads walk anyway.

#pragma once

#include "GameLogic/SkirmishAI/AICombatModel.h"

#include <vector>

class AIActuator;
class AIKnowledge;
class GameLogic;
class Object;

class AIPowers
{
public:
	enum class Use
	{
		None,
		Rouse,
		Strike,
		Blast,
		Break,
		Call,
		Teach,
		Heal
	};
	struct Tuning
	{
		int need = 1000; ///< per mille of the worth that has to be hit before a power is used; more for one that takes long to come back
	};
	enum class Pressed
	{
		Nothing,
		AtOnce,   ///< it works without him: he goes on with what he does
		TakesTime ///< an order would break it off
	};
	typedef std::vector<const AICombatModel::Squad *> Squads;

	// presses the best button of `unit` that is worth it now; `own` with `me` himself in it, `foes` with buildings
	static Pressed use(const GameLogic &logic, const AIKnowledge &known, const Object &unit, const AICombatModel::Squad &me, const Squads &own, const Squads &foes, const Tuning &tuning, AIActuator &act);
};
