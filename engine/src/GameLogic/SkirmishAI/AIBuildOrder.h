// OpenBFME. GPL-3.0.
//
// AIBuildOrder (Commander v2, phase 4; OpenBFME, not a port): what the money of the next minutes goes to first: a farm, a production building, a worker or soldiers.
//
// It plays the next minutes in its head, once for every COURSE: so many farms more, so many production buildings more and after how many of the farms, and how large the
// army is kept against the one the enemies can have at our base by then. In that game money comes in, workers and production buildings are busy for as long as the data
// says, and farms raise the income less and less. A course is worth what stands at its end:
//
//   the soldiers it has made, and those the income will pay for in the minutes after it, as far as production buildings and command points can make them,
//   and a part of what the soldiers are worth for every minute in which there are enemies they can fight: they kill more than they cost,
//   less what the enemies would have burned: they come with a part of their army, now and then with all of it, and those whom no soldier of ours meets burn farms
//
// The first thing the best course does is what is bought next. Nothing is fixed in advance: a short way to the enemy, a dear barracks or a lost farm change the
// numbers, not the rule.
//
// No simulation state: whole numbers in, whole numbers out.

#pragma once

#include <array>
#include <vector>

struct AIPlan;

namespace AIBuildOrder
{
constexpr int kStep = 3;      ///< seconds
constexpr int kMostSteps = 100;
constexpr int kMostHands = 8; ///< workers and production buildings that are counted
constexpr int kMostLines = 12;

struct Building
{
	int price = 0; ///< 0: there is none to be had
	int seconds = 0;
	int points = 0; ///< soldiers (resources) that find room in its command points
};
struct Rising ///< what stands in so many seconds
{
	int seconds = 0, income = 0, points = 0;
	bool line = false;
};
struct Books
{
	int money = 0;
	int income = 0; ///< a minute, of what stands
	int soldiers = 0;
	int room = 0; ///< more soldiers (resources) that the command points hold
	int falls = 0; ///< a minute: soldiers (resources) whose room others get
	Building farm, factory, worker;
	std::vector<int> gains;  ///< a minute: the first farm more, the second ...; the last holds for all after it
	std::vector<Rising> rising;
	std::vector<int> hands;  ///< per worker: seconds until he is free
	std::vector<int> lines;  ///< per production building: seconds until it can begin the next squad
	int squad = 0, squadSeconds = 0; ///< a middling one
	std::vector<int> foes;   ///< per step: the soldiers the enemies can have at our base by then
	std::vector<int> prizes; ///< a minute: what a flag pays that waits for the next squad, for the one after it ...
};

enum class Step
{
	Nothing,
	Army,
	Farm,
	Factory,
	Worker
};
struct Choice
{
	Step step = Step::Nothing; ///< bought now, or saved for
	bool pressed = false;      ///< the enemies can come with more than we have within a minute
	int farms = 0, factories = 0; ///< of the best course, for the journal
	long long worth = 0;
};

// `last`: what was saved for a moment ago; only something clearly better comes before it, or nothing dear would ever be bought
Choice best(const Books &books, const AIPlan &plan, Step last = Step::Nothing);
} // namespace AIBuildOrder
