// OpenBFME unit tests. GPL-3.0.
// AIBuildOrder (Commander v2): what comes first with made-up books. No game data needed.

#include "doctest.h"

#include "GameLogic/SkirmishAI/AIBuildOrder.h"
#include "GameLogic/SkirmishAI/AIPlan.h"

using AIBuildOrder::Books;
using AIBuildOrder::Building;
using AIBuildOrder::Step;

namespace
{
// the start of a usual game: two workers, no production building, a farm pays for itself in three minutes
Books opening()
{
	Books b;
	b.money = 1000;
	b.income = 300;
	b.room = 3000;
	b.farm = Building{ 350, 30, 300 };
	b.factory = Building{ 350, 30, 0 };
	b.worker = Building{ 500, 20, 0 };
	b.gains = { 120, 118, 116, 114, 112, 110, 108, 106 };
	b.hands = { 0, 0 };
	b.squad = 300;
	b.squadSeconds = 25;
	return b;
}

// far-sighted enough that farms pay, whatever the defaults are tuned to
AIPlan plan()
{
	AIPlan p;
	p.buildAhead = 180;
	p.buildFuture = 3000;
	p.buildRisk = 6000;
	p.buildFight = 300;
	return p;
}

Books withBarracks()
{
	Books b = opening();
	b.lines = { 0 };
	return b;
}
} // namespace

TEST_CASE("ai build order: farms first while nobody can come")
{
	const AIBuildOrder::Choice c = AIBuildOrder::best(opening(), plan());
	CHECK(c.step == Step::Farm);
	CHECK(!c.pressed);
}

TEST_CASE("ai build order: soldiers when the enemies will be stronger before farms pay")
{
	Books b = withBarracks();
	b.money = 350; // for one thing only
	b.foes = { 1500 };
	const AIBuildOrder::Choice c = AIBuildOrder::best(b, plan());
	CHECK(c.step == Step::Army);
	CHECK(c.pressed);
	b.soldiers = 2000; // more than they have
	const AIBuildOrder::Choice safe = AIBuildOrder::best(b, plan());
	CHECK(safe.step == Step::Farm);
	CHECK(!safe.pressed);
}

TEST_CASE("ai build order: a flag that pays is worth the first squad before the next farm")
{
	Books b = withBarracks();
	b.money = 350;
	CHECK(AIBuildOrder::best(b, plan()).step == Step::Farm);
	b.prizes = { 360 };
	CHECK(AIBuildOrder::best(b, plan()).step == Step::Army);
}

TEST_CASE("ai build order: without a barracks an attack that comes calls for one, not for soldiers")
{
	Books b = opening();
	b.foes = { 900 };
	CHECK(AIBuildOrder::best(b, plan()).step == Step::Factory);
}

TEST_CASE("ai build order: without a worker one is hired, and no second one while he is on his way")
{
	Books b = withBarracks();
	b.money = 500;
	b.room = 0; // only farms make room for soldiers
	b.hands = {};
	CHECK(AIBuildOrder::best(b, plan()).step == Step::Worker);
	b.hands = { 10 };
	CHECK(AIBuildOrder::best(b, plan()).step == Step::Farm);
}

TEST_CASE("ai build order: another barracks when one cannot spend what comes in")
{
	Books b = withBarracks();
	b.income = 3000;
	b.room = 20000;
	b.farm.price = 0; // no place left
	b.lines = { 20 };
	CHECK(AIBuildOrder::best(b, plan()).step == Step::Factory);
}

TEST_CASE("ai build order: with an army that fights, another barracks is worth it though the command points are full")
{
	Books b = withBarracks();
	b.income = 3000;
	b.money = 3000;
	b.room = 700;
	b.farm.price = 0; // no place left
	b.lines = { 20 };
	CHECK(AIBuildOrder::best(b, plan()).step != Step::Factory);
	b.falls = 2000; // and the soldiers' places are free again
	CHECK(AIBuildOrder::best(b, plan()).step == Step::Factory);
}

TEST_CASE("ai build order: what cannot be had is not chosen")
{
	Books b = opening();
	b.farm.price = b.factory.price = b.worker.price = 0;
	CHECK(AIBuildOrder::best(b, plan()).step == Step::Nothing);
	Books full = withBarracks();
	full.room = 100; // command points for no squad, and no farm to raise them
	full.farm.price = full.factory.price = full.worker.price = 0;
	CHECK(AIBuildOrder::best(full, plan()).step == Step::Nothing);
}
