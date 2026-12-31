// OpenBFME. GPL-3.0. See AIBuildOrder.h (Commander v2; not a port).

#include "GameLogic/SkirmishAI/AIBuildOrder.h"

#include "GameLogic/SkirmishAI/AIPlan.h"

#include <algorithm>
#include <climits>

namespace AIBuildOrder
{
namespace
{
constexpr int kPurchases = 4;  // in one step
constexpr int kPrizeWay = 50;  // seconds until a new squad has taken a flag
constexpr int kSoon = 60;      // seconds
constexpr int kStays = 100;    // resources by which another first step has to be better
constexpr int kLeftOver = 500; // per mille: money that nothing can be made of by then
constexpr int kFarms[] = { 0, 1, 2, 3, 4, 6, 8 };
constexpr int kFarmsFirst[] = { 0, 1, 2, 4 };
constexpr int kFactories[] = { 0, 1, 2 };
constexpr int kGuards[] = { 0, 200, 400, 700, 1000 }; // per mille of the enemies' soldiers

// They seldom come with everything. How many of them are at a base at once, measured in 112 openings of Retail Brutal: (per mille of his soldiers, per mille of the time)
struct Visit
{
	int part, often;
};
constexpr Visit kVisits[] = { { 200, 300 }, { 400, 200 }, { 700, 100 }, { 1000, 50 } };

long long unopposed(int foes, int soldiers) // thousandths of a resource
{
	long long sum = 0;
	for (const Visit &v : kVisits)
	{
		sum += std::max(0LL, (long long)foes * v.part / 1000 - soldiers) * v.often;
	}
	return sum;
}

struct Course
{
	int farms = 0, farmsFirst = 0, factories = 0, guard = 0;
	int takers = 0; // squads for the flags, before anything else
	bool worker = false;
};

struct Game
{
	const Books &b;
	const std::array<int, kMostSteps> &foes;
	const int steps;
	long long money, income;
	int soldiers, room;
	int farms = 0, factories = 0, squads = 0, handCount = 0, lineCount = 0;
	std::array<int, kMostHands> hands{};
	std::array<int, kMostLines> lines{};
	struct Due
	{
		int income = 0, points = 0, lines = 0, hands = 0;
	};
	std::array<Due, kMostSteps> due{};
	long long burned = 0; // thousandths of a missing soldier's resource x seconds
	long long fought = 0; // soldiers x seconds in which there is somebody to fight
	Step first = Step::Nothing;

	Game(const Books &books, const std::array<int, kMostSteps> &needed, int count) : b(books), foes(needed), steps(count)
	{
		money = (long long)b.money * 1000;
		income = b.income;
		soldiers = b.soldiers;
		room = b.room;
		for (int seconds : b.hands)
		{
			if (handCount < kMostHands)
			{
				hands[(size_t)handCount++] = seconds;
			}
		}
		for (int seconds : b.lines)
		{
			if (lineCount < kMostLines)
			{
				lines[(size_t)lineCount++] = seconds;
			}
		}
		for (const Rising &r : b.rising)
		{
			later(r.seconds, Due{ r.income, r.points, r.line ? 1 : 0, 0 });
		}
	}

	void later(int second, const Due &what)
	{
		const int step = (second + kStep - 1) / kStep;
		if (step < steps)
		{
			Due &d = due[(size_t)std::max(0, step)];
			d.income += what.income;
			d.points += what.points;
			d.lines += what.lines;
			d.hands += what.hands;
		}
	}

	enum class Result
	{
		Done,
		Short, // of money: it is saved for
		Cannot
	};
	Result pay(int price)
	{
		if (money < (long long)price * 1000)
		{
			return Result::Short;
		}
		money -= (long long)price * 1000;
		return Result::Done;
	}
	Result build(const Building &what, int now, const Due &brings)
	{
		int *free = std::find_if(hands.data(), hands.data() + handCount, [now](int at) { return at <= now; });
		if (what.price <= 0 || free == hands.data() + handCount)
		{
			return Result::Cannot;
		}
		const Result r = pay(what.price);
		if (r == Result::Done)
		{
			*free = now + what.seconds;
			later(now + what.seconds, brings);
		}
		return r;
	}
	Result buy(Step what, int now)
	{
		Result r = Result::Cannot;
		if (what == Step::Army)
		{
			int *free = std::find_if(lines.data(), lines.data() + lineCount, [now](int at) { return at <= now; });
			if (b.squad <= 0 || room < b.squad || free == lines.data() + lineCount)
			{
				return Result::Cannot;
			}
			r = pay(b.squad);
			if (r == Result::Done)
			{
				*free = now + b.squadSeconds;
				soldiers += b.squad;
				room -= b.squad;
				if ((size_t)squads < b.prizes.size())
				{
					later(now + b.squadSeconds + kPrizeWay, Due{ b.prizes[(size_t)squads], 0, 0, 0 });
				}
				++squads;
			}
		}
		else if (what == Step::Farm)
		{
			const int gain = b.gains.empty() ? 0 : b.gains[std::min((size_t)farms, b.gains.size() - 1)];
			r = build(b.farm, now, Due{ gain, b.farm.points, 0, 0 });
			farms += r == Result::Done ? 1 : 0;
		}
		else if (what == Step::Factory)
		{
			r = build(b.factory, now, Due{ 0, 0, 1, 0 });
			factories += r == Result::Done ? 1 : 0;
		}
		else if (what == Step::Worker && b.worker.price > 0)
		{
			r = pay(b.worker.price);
			if (r == Result::Done)
			{
				later(now + b.worker.seconds, Due{ 0, 0, 0, 1 });
			}
		}
		if (first == Step::Nothing && r != Result::Cannot)
		{
			first = what;
		}
		return r;
	}

	// `turns`: the smallest guard above this one with which the game would have gone otherwise
	long long play(const Course &c, const AIPlan &plan, long long &turns)
	{
		bool hired = !c.worker;
		for (int t = 0; t < steps; ++t)
		{
			const int now = t * kStep;
			const Due &d = due[(size_t)t];
			income += d.income;
			room += d.points;
			for (int i = 0; i < d.lines && lineCount < kMostLines; ++i)
			{
				lines[(size_t)lineCount++] = now;
			}
			for (int i = 0; i < d.hands && handCount < kMostHands; ++i)
			{
				hands[(size_t)handCount++] = now;
			}
			money += t > 0 ? income * 1000 * kStep / 60 : 0;
			for (int n = 0; n < kPurchases; ++n)
			{
				Result r = Result::Cannot;
				if (squads < c.takers || (long long)soldiers * 1000 < (long long)foes[(size_t)t] * c.guard)
				{
					r = buy(Step::Army, now);
				}
				else if (foes[(size_t)t] > 0)
				{
					turns = std::min(turns, (long long)soldiers * 1000 / foes[(size_t)t] + 1);
				}
				if (r == Result::Cannot && !hired)
				{
					r = buy(Step::Worker, now);
					hired = r == Result::Done;
				}
				if (r == Result::Cannot && factories < c.factories && farms >= std::min(c.farmsFirst, c.farms))
				{
					r = buy(Step::Factory, now);
				}
				else if (r == Result::Cannot && farms < c.farms)
				{
					r = buy(Step::Farm, now);
				}
				if (r == Result::Cannot)
				{
					r = buy(Step::Army, now);
				}
				if (r != Result::Done)
				{
					break;
				}
			}
			burned += unopposed(foes[(size_t)t], soldiers) * kStep;
			fought += (long long)std::min(soldiers, foes[(size_t)t]) * kStep;
		}
		// what the minutes after it bring, as far as there are buildings to make soldiers and command points to have them
		const long long toCome = money / 1000 + income * plan.buildFuture / 1000;
		const long long made = b.squadSeconds > 0 ? (long long)lineCount * b.squad * 60 / b.squadSeconds * plan.buildFuture / 1000 : 0;
		const long long useful = std::clamp(toCome, 0LL, std::min<long long>(made, std::max(0, room)));
		return soldiers + useful + (toCome - useful) * kLeftOver / 1000 - burned / 1000 * plan.buildRisk / 60000 + fought * plan.buildFight / 60000;
	}
};
} // namespace

Choice best(const Books &books, const AIPlan &plan, Step last)
{
	const int steps = std::clamp(plan.buildAhead / kStep, 1, kMostSteps);
	std::array<int, kMostSteps> foes{};
	for (int t = 0; t < steps && !books.foes.empty(); ++t)
	{
		foes[(size_t)t] = books.foes[std::min((size_t)t, books.foes.size() - 1)];
	}
	Choice best;
	bool any = false;
	auto consider = [&](const Course &c) -> long long {
		long long turns = LLONG_MAX;
		if ((c.worker && books.worker.price <= 0) || (c.farms > 0 && books.farm.price <= 0) || (c.factories > 0 && books.factory.price <= 0) || c.farmsFirst > c.farms
			|| (c.factories == 0 && c.farmsFirst > 0))
		{
			return turns; // cannot be done, or is another course
		}
		Game game(books, foes, steps);
		const long long made = game.play(c, plan, turns);
		const long long worth = made + (last != Step::Nothing && game.first == last ? kStays : 0);
		if (!any || worth > best.worth)
		{
			any = true;
			best.worth = worth;
			best.step = game.first;
			best.farms = c.farms;
			best.factories = c.factories;
		}
		return turns;
	};
	for (int takers = 0; takers <= (int)books.prizes.size(); ++takers)
	{
		for (bool worker : { false, true })
		{
			for (int farms : kFarms)
			{
				for (int factories : kFactories)
				{
					for (int farmsFirst : kFarmsFirst)
					{
						long long turns = 0;
						for (int guard : kGuards) // rising; the first of those that play the same game stands for them
						{
							turns = guard >= turns ? consider(Course{ farms, farmsFirst, factories, guard, takers, worker }) : turns;
						}
					}
				}
			}
		}
	}
	best.pressed = *std::max_element(foes.begin(), foes.begin() + std::min(steps, kSoon / kStep)) > books.soldiers;
	return best;
}
} // namespace AIBuildOrder
