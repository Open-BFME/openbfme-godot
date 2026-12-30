// OpenBFME unit tests. GPL-3.0.
// AIPurses (Commander v2): the money is divided by shares, nothing lies idle while somebody can use it, and savings are lent only as far as they come back in time.

#include "doctest.h"

#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/SkirmishAI/AIPurses.h"

#include <climits>

namespace
{
constexpr AIPurses::Purse Economy = AIPurses::Economy, Units = AIPurses::Units, Later = AIPurses::Later;
constexpr long long kMuch = LLONG_MAX / 4;

long long sum(const AIPurses &p)
{
	return p.holds(Economy) + p.holds(Units) + p.holds(Later);
}
} // namespace

TEST_CASE("ai purses: what comes in is divided by shares, the odd ones go to the units")
{
	AIPurses p;
	p.settle(1000, { 450, 350, 200 }, { kMuch, kMuch, kMuch }, { kMuch, kMuch, kMuch });
	CHECK(p.holds(Economy) == 450);
	CHECK(p.holds(Units) == 350);
	CHECK(p.holds(Later) == 200);
	p.settle(1010, { 1, 1, 1 }, { kMuch, kMuch, kMuch }, { kMuch, kMuch, kMuch });
	CHECK(p.holds(Economy) == 453);
	CHECK(p.holds(Units) == 354);
	CHECK(p.holds(Later) == 203);
	p.settle(1010, { 1, 1, 1 }, { kMuch, kMuch, kMuch }, { kMuch, kMuch, kMuch }); // nothing came in
	CHECK(p.holds(Units) == 354);
}

TEST_CASE("ai purses: a purse holds no more than it has room for, the others get the rest")
{
	AIPurses p;
	p.settle(1000, { 500, 300, 200 }, { 300, kMuch, 200 }, { 300, kMuch, 200 });
	CHECK(p.holds(Economy) == 300);
	CHECK(p.holds(Units) == 500);
	CHECK(p.holds(Later) == 200);
	// nobody has room: the units keep it
	p.settle(1000, { 500, 300, 200 }, { 100, 100, 100 }, { 100, 100, 100 });
	CHECK(p.holds(Economy) == 100);
	CHECK(p.holds(Units) == 800);
	CHECK(p.holds(Later) == 100);
	// a purse without a share is filled too before money lies idle
	AIPurses q;
	q.settle(900, { 0, 1000, 0 }, { 300, 300, 200 }, { 300, 300, 200 });
	CHECK(q.holds(Economy) == 300);
	CHECK(q.holds(Units) == 400);
	CHECK(q.holds(Later) == 200);
}

TEST_CASE("ai purses: what is saved is lent as far as it is earned back before it is needed")
{
	const AIPurses::Shares shares{ 400, 400, 200 };
	const AIPurses::Room prices{ 0, 0, 1000 }, room{ kMuch, kMuch, 1000 };
	AIPurses p;
	p.settle(1000, shares, prices, room);
	REQUIRE(p.holds(Later) == 200);
	CHECK(p.canSpend(Later) == 200);
	CHECK(p.canSpend(Units) == 600); // 800 are missing: until they are there the units get 1600, more than is there to lend
	p.pay(Units, 600);
	CHECK(p.holds(Units) == -200);
	p.settle(400, shares, prices, room);
	CHECK(sum(p) == 400);
	CHECK(p.canSpend(Units) == 0);
	// nearly complete: only 10 are missing, in that time the units earn 20
	AIPurses q;
	q.settle(4950, shares, prices, room);
	REQUIRE(q.holds(Later) == 990);
	CHECK(q.canSpend(Units) == q.holds(Units) + 20);
	// complete: nothing is lent
	q.settle(5000, shares, prices, room);
	REQUIRE(q.holds(Later) == 1000);
	CHECK(q.canSpend(Units) == q.holds(Units));
	CHECK(q.canSpend(Later) == 1000);
}

TEST_CASE("ai purses: two that each wait for their last coins lend to each other")
{
	const AIPurses::Shares shares{ 450, 550, 0 };
	const AIPurses::Room prices{ 300, 300, 0 };
	AIPurses p;
	p.settle(500, shares, prices, prices);
	REQUIRE(p.holds(Economy) == 225);
	REQUIRE(p.holds(Units) == 275);
	CHECK(p.canSpend(Units) == 275 + 75 * 550 / 450); // the farm lacks 75; when it has them the units have earned 91
	CHECK(p.canSpend(Economy) == 225 + 25 * 450 / 550);
	p.pay(Units, 300);
	p.settle(200, shares, prices, prices);
	CHECK(p.holds(Economy) == 225); // the lender keeps its claim
	CHECK(p.holds(Units) == -25);
	p.settle(200 + 167, shares, prices, prices); // 75 for the farm
	CHECK(p.holds(Economy) == 300);
	CHECK(p.canSpend(Economy) == 300 + 67); // and the units lend what they have
	CHECK(p.canSpend(Units) == 67);
}

TEST_CASE("ai purses: nobody spends more than there is, and money that went another way is taken from the savings first")
{
	AIPurses p;
	p.settle(1000, { 400, 400, 200 }, { kMuch, kMuch, kMuch }, { kMuch, kMuch, kMuch });
	p.settle(700, { 400, 400, 200 }, { kMuch, kMuch, kMuch }, { kMuch, kMuch, kMuch }); // 300 are gone
	CHECK(p.holds(Later) == 0);
	CHECK(p.holds(Units) == 300);
	CHECK(p.holds(Economy) == 400);
	p.settle(0, { 400, 400, 200 }, { kMuch, kMuch, kMuch }, { kMuch, kMuch, kMuch });
	CHECK(sum(p) == 0);
	for (AIPurses::Purse purse : { Economy, Units, Later })
	{
		CHECK(p.canSpend(purse) == 0);
	}
}

TEST_CASE("ai purses: the state is in the hash and in the saved game")
{
	AIPurses p;
	p.settle(1000, { 400, 400, 200 }, { kMuch, kMuch, 1000 }, { kMuch, kMuch, 1000 });
	p.pay(Units, 500); // below zero
	auto hash = [](const AIPurses &x) {
		StateHasher h;
		x.crc(h);
		return h.value();
	};
	const std::uint32_t before = hash(p);
	XferSave save;
	p.xfer(save);
	AIPurses q;
	CHECK(hash(q) != before);
	XferLoad load(save.data());
	q.xfer(load);
	CHECK(hash(q) == before);
	CHECK(q.holds(Units) == -100);
	q.pay(Later, 1);
	CHECK(hash(q) != before);
}
