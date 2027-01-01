// OpenBFME. GPL-3.0. See AIPurses.h (Commander v2; not a port).

#include "GameLogic/SkirmishAI/AIPurses.h"

#include "Common/StateHash.h"
#include "Common/Xfer.h"

#include <algorithm>
#include <numeric>

void AIPurses::settle(long long money, const Shares &shares, const Room &wants, const Room &room)
{
	m_money = money;
	divide(money - std::accumulate(m_holds.begin(), m_holds.end(), 0LL), shares);
	balance(shares, room);
	m_lent = {};
	for (Purse from : { Economy, Units, Later })
	{
		const long long missing = std::clamp(wants[from] - m_holds[from], 0LL, 1000000000LL), has = std::max(0LL, m_holds[from]);
		for (Purse to : { Economy, Units, Later })
		{
			if (to != from && shares[from] > 0)
			{
				m_lent[to] += std::min(has, missing * shares[to] / shares[from]); // what that one gets until this one has all it wants
			}
		}
	}
}

long long AIPurses::canSpend(Purse p) const
{
	return std::max(0LL, std::min(m_money, m_holds[p] + m_lent[p]));
}

void AIPurses::divide(long long amount, const Shares &shares)
{
	long long left = amount;
	if (amount < 0) // money went another way: what is saved for later goes first
	{
		for (Purse p : { Later, Units, Economy })
		{
			const long long taken = std::clamp(m_holds[p], 0LL, -left);
			m_holds[p] -= taken;
			left += taken;
		}
		m_holds[Units] += left;
		return;
	}
	const long long parts = std::accumulate(shares.begin(), shares.end(), 0LL);
	for (Purse p : { Economy, Units, Later })
	{
		const long long part = parts > 0 ? amount * shares[p] / parts : 0;
		m_holds[p] += part;
		left -= part;
	}
	m_holds[Units] += left; // the odd ones
}

void AIPurses::balance(const Shares &shares, const Room &room)
{
	long long over = 0;
	for (Purse p : { Economy, Units, Later })
	{
		const long long extra = std::max(0LL, m_holds[p] - room[p]);
		m_holds[p] -= extra;
		over += extra;
	}
	for (int round = 0; round < COUNT && over > 0; ++round) // each fills at least one purse, or gives everything away
	{
		long long parts = 0;
		for (Purse p : { Economy, Units, Later })
		{
			parts += m_holds[p] < room[p] ? std::max(1, shares[p]) : 0;
		}
		const long long pot = over;
		for (Purse p : { Economy, Units, Later })
		{
			if (parts > 0 && m_holds[p] < room[p])
			{
				const long long part = std::min({ (pot * std::max(1, shares[p]) + parts - 1) / parts, room[p] - m_holds[p], over });
				m_holds[p] += part;
				over -= part;
			}
		}
	}
	m_holds[Units] += over;
}

void AIPurses::crc(StateHasher &h) const
{
	for (long long purse : m_holds)
	{
		h.addU64((unsigned long long)purse);
	}
}

void AIPurses::xfer(Xfer &x)
{
	for (long long &purse : m_holds)
	{
		std::int64_t amount = purse;
		x.xferInt64(&amount);
		purse = amount;
	}
}
