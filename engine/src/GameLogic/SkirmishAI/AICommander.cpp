// OpenBFME. GPL-3.0. See AICommander.h (Commander v2; not a port).

#include "GameLogic/SkirmishAI/AICommander.h"

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/StateHash.h"
#include "GameLogic/AI/AIXfer.h"
#include "GameLogic/GameLogic.h"

#include <stdexcept>
#include <string>

void AICommanders::newGame()
{
	m_commanders.clear();
	for (int i = 0; i < m_logic.players().getPlayerCount(); ++i)
	{
		const Player *p = m_logic.players().getNthPlayer(i);
		if (p && p->isCommander())
		{
			m_commanders.emplace_back();
			m_commanders.back().player = i;
		}
	}
}

const AICommanders::Commander *AICommanders::find(int player) const
{
	for (const Commander &c : m_commanders)
	{
		if (c.player == player)
		{
			return &c;
		}
	}
	return nullptr;
}

void AICommanders::setBrain(int player, std::unique_ptr<AICommanderBrain> brain)
{
	for (Commander &c : m_commanders)
	{
		if (c.player == player)
		{
			c.brain = std::move(brain);
			return;
		}
	}
	throw std::logic_error("AICommanders::setBrain: player " + std::to_string(player) + " is not a commander");
}

void AICommanders::update()
{
	// everybody looks before anybody acts: no commander sees what another one orders in the same frame
	for (Commander &c : m_commanders)
	{
		const Player &self = *m_logic.players().getNthPlayer(c.player);
		if (!self.isDefeated())
		{
			c.knowledge.update(m_logic, self);
		}
	}
	for (Commander &c : m_commanders)
	{
		Player &self = *m_logic.players().getNthPlayer(c.player);
		if (!c.brain || self.isDefeated())
		{
			continue;
		}
		if (!m_sink)
		{
			throw std::logic_error("AICommanders::update: nobody carries out the orders (GameLogicDispatch::attach)");
		}
		AIActuator hands(m_logic, self, c.knowledge, m_sink);
		c.brain->think(m_logic, self, c.knowledge, hands);
		c.messages += (unsigned long long)hands.messagesSent();
	}
}

void AICommanders::crc(StateHasher &h) const
{
	h.addU32((std::uint32_t)m_commanders.size());
	for (const Commander &c : m_commanders)
	{
		h.addI32(c.player);
		h.addU64(c.messages);
		c.knowledge.crc(h);
		h.addString(c.brain ? c.brain->name() : "");
		if (c.brain)
		{
			c.brain->crc(h);
		}
	}
}

void AICommanders::prepareLoad(const AICommanders &game)
{
	m_commanders.clear();
	for (const Commander &c : game.m_commanders)
	{
		m_commanders.emplace_back();
		m_commanders.back().player = c.player;
		m_commanders.back().brain = c.brain ? c.brain->fresh() : nullptr;
	}
}

void AICommanders::xfer(Xfer &x)
{
	// the players are the game's (its setup made them, on a load too): a save that names others is another game's
	std::uint32_t count = (std::uint32_t)m_commanders.size();
	x.xferUnsignedInt(&count);
	if (count != m_commanders.size())
	{
		throw XferException("commander: the snapshot has " + std::to_string(count) + " commanders, this game " + std::to_string(m_commanders.size()));
	}
	for (Commander &c : m_commanders)
	{
		std::int32_t player = c.player;
		x.xferInt(&player);
		if (player != c.player)
		{
			throw XferException("commander: the snapshot's commander is player " + std::to_string(player) + ", this game's player " + std::to_string(c.player));
		}
		const std::string mine = c.brain ? c.brain->name() : "";
		std::string brain = mine;
		x.xferAsciiString(&brain);
		if (brain != mine)
		{
			throw XferException("commander: the snapshot's commander thinks with '" + brain + "', this game's with '" + mine + "'");
		}
		AIXfer::u64(x, c.messages);
		c.knowledge.xfer(x, m_logic);
		if (c.brain)
		{
			c.brain->xfer(x, m_logic);
		}
	}
}
