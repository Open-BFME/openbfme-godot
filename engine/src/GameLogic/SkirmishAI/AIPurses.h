// OpenBFME. GPL-3.0.
//
// AIPurses (Commander v2; OpenBFME, not a port): the player's money, divided among what it is for.
//
// What comes in is divided by shares. A purse holds no more than it has room for (what it wants to buy next); the rest goes to those that have room left, so nothing
// lies idle while anybody can use it. A purse that has not all it wants yet lends what it has to the others, as much as each will have earned back by the time the lender
// has the rest; a purse may therefore be below zero. The sum of the purses is the player's money.
//
// Simulation state of its owner: hashed and saved with it.

#pragma once

#include <array>

class StateHasher;
class Xfer;

class AIPurses
{
public:
	enum Purse
	{
		Economy, ///< farms and workers
		Units,   ///< units and the buildings that make them
		Later,   ///< what has to be saved for
		COUNT
	};
	typedef std::array<int, COUNT> Shares;     ///< parts of the income
	typedef std::array<long long, COUNT> Room; ///< what each may hold

	// the player has `money` now; `wants`: the price of what each buys next, at most its room
	void settle(long long money, const Shares &shares, const Room &wants, const Room &room);
	long long holds(Purse p) const { return m_holds[p]; }
	long long canSpend(Purse p) const; ///< with what is lent to it, as of the last `settle`
	void pay(Purse p, long long cost) { m_holds[p] -= cost; }

	void crc(StateHasher &h) const;
	void xfer(Xfer &x);

private:
	void divide(long long amount, const Shares &shares);
	void balance(const Shares &shares, const Room &room);

	std::array<long long, COUNT> m_holds{};
	std::array<long long, COUNT> m_lent{}; ///< not state: of the last `settle`
	long long m_money = 0;                 ///< not state
};
