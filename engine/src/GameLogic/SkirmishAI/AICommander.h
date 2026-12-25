// OpenBFME. GPL-3.0.
//
// AICommanders (Commander v2; OpenBFME, not a port): the computer players that play by a human's rules. Such a player is a human to the logic (PLAYER_HUMAN: none of
// the gifts, upgrades and shortcuts that the retail game hands to its computer players) whose orders come from the logic itself instead of from a machine's mouse.
//
//   what it knows    AIKnowledge: what it has seen
//   what it can do   AIActuator: what a human can order, as the same messages through the same dispatcher
//   what it wants    AICommanderBrain
//
// The turn comes once per logic frame, right after the players' commands (phase 1), so it acts on the picture of the frame before, as a human does at best. Every
// peer runs every commander: its orders never travel over the network and are in no replay.
//
// The retail AI does not know of this class, and a game without a commander has the hash and the saves that it had before.

#pragma once

#include "GameLogic/SkirmishAI/AIActuator.h"
#include "GameLogic/SkirmishAI/AIKnowledge.h"

#include <cstdint>
#include <memory>
#include <vector>

class GameLogic;
class Player;
class StateHasher;
class Xfer;

// Deterministic: a function of its own state and of what it is given. No clock, no address, no randomness but its own, all of its memory in crc and xfer.
// `logic` is for the player's own and allied objects, the map and the game's data; whatever belongs to anybody else is asked of `known`.
class AICommanderBrain
{
public:
	virtual ~AICommanderBrain() = default;
	virtual const char *name() const = 0;
	virtual std::unique_ptr<AICommanderBrain> fresh() const = 0; ///< a new one of its kind (a saved game is read into it)
	virtual void think(const GameLogic &logic, const Player &self, const AIKnowledge &known, AIActuator &act) = 0;
	virtual void crc(StateHasher &h) const = 0;
	virtual void xfer(Xfer &x, const GameLogic &logic) = 0;
};

class AICommanders
{
public:
	struct Commander
	{
		int player = -1;
		AIKnowledge knowledge;
		std::unique_ptr<AICommanderBrain> brain; ///< null: it looks and remembers, and orders nothing
		unsigned long long messages = 0;         ///< sent so far: how busy its hands are
	};

	explicit AICommanders(GameLogic &logic) : m_logic(logic) {}

	// who carries out the orders (GameLogicDispatch::attach)
	void setSink(AIActuator::Sink sink) { m_sink = std::move(sink); }
	// the players the game's setup made commanders (Player::isCommander), in index order
	void newGame();
	// before the first frame, on every peer alike; std::logic_error when `player` is no commander
	void setBrain(int player, std::unique_ptr<AICommanderBrain> brain);
	void update();
	void reset() { m_commanders.clear(); }

	bool empty() const { return m_commanders.empty(); }
	const std::vector<Commander> &all() const { return m_commanders; }
	const Commander *find(int player) const;

	void crc(StateHasher &h) const;
	void xfer(Xfer &x);
	// a load reads into a fresh set with the game's players and brains, and the game takes it when everything has been read
	void prepareLoad(const AICommanders &game);
	void take(AICommanders &loaded) { m_commanders = std::move(loaded.m_commanders); }

private:
	GameLogic &m_logic;
	AIActuator::Sink m_sink;
	std::vector<Commander> m_commanders;
};
