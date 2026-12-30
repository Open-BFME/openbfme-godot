// OpenBFME. GPL-3.0.
//
// AIQuartermaster (Commander v2, phase 2; OpenBFME, not a port): what the commander buys, where it builds, and in which order.
//
// All that comes in is divided among three purses, and each buys from its own:
//
//   economy  farms and workers, as long as a farm still earns clearly more than its price within the plan's horizon, or its command points are needed
//   units    units, and production buildings as many as this purse's income can keep busy. One that stands is never kept waiting for money that is there
//   later    what has to be saved for: upgrades, heroes, better buildings and what is behind them
//
// At first everything goes into farms, but for a guard: an enemy whom nobody has seen may have made soldiers of a part of what he earned, so the own soldiers are worth that
// much of the own earnings before anything else is bought. Command points have a price when the money to come is more than the free ones can hold.
//
// AIPurses keeps the money: nothing lies idle while anybody can use it. What a thing costs, earns, needs and is worth is read from the loaded data (AICatalog); the plan
// holds the few numbers that data cannot tell.
//
// Simulation state: the plan, the roots of the catalog, the purses, the sites it builds on, those that failed and the last looks for one. Hashed and saved with the brain.

#pragma once

#include "Common/INIDataTypes.h"
#include "GameLogic/ObjectTypes.h"
#include "GameLogic/SkirmishAI/AIArmyPlanner.h"
#include "GameLogic/SkirmishAI/AICatalog.h"
#include "GameLogic/SkirmishAI/AIHoldings.h"
#include "GameLogic/SkirmishAI/AIPlan.h"
#include "GameLogic/SkirmishAI/AIPurses.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

class AIActuator;
class AIKnowledge;
class GameLogic;
class Player;
class StateHasher;
class Xfer;

class AIQuartermaster
{
public:
	AIPlan plan;

	void think(const GameLogic &logic, const Player &self, const AIKnowledge &known, AIActuator &act);

	void crc(StateHasher &h) const;
	void xfer(Xfer &x);

	typedef std::function<void(const std::string &)> Journal;
	void setJournal(Journal journal) { m_journal = std::move(journal); } ///< why it does what it does (tools only)

	// what each of `many` farms still earns, per cent: PlayerTemplate ResourceModifierValues as TerrainResourceBehavior::update reads them (an empty list: nothing)
	static int farmFactor(const std::vector<int> &values, int many);

private:
	struct Disc
	{
		Coord3D centre{};
		int radius = 0;
	};
	struct Scene
	{
		const GameLogic &logic;
		const Player &self;
		const AIKnowledge &known;
		AIActuator &act;
		std::uint32_t now = 0;
		int income = 0;     ///< a minute, with what is being built
		int freePoints = 0; ///< command points, what is in the queues taken off
		int pointsRising = 0; ///< those of the buildings that rise
		int unitIncome = 0; ///< of it, what goes to units and their buildings
		bool hasFoe = false;
		Coord3D foe{};      ///< the nearest start position of somebody else
		std::vector<Disc> dangers;   ///< where a worker would meet an enemy, as far as the player knows
		std::vector<Disc> buildings; ///< the ground its own buildings stand on
	};
	struct Purchase
	{
		enum class Kind
		{
			None,
			Build, ///< a worker puts a building on the map
			Press  ///< a button that needs no place: a unit, a hero, an upgrade
		} kind = Kind::None;
		int item = -1;
		int cost = 0;
		bool ready = false; ///< only the money may be missing
		std::string goal;
		ObjectID seller = INVALID_ID;
		int slot = -1;
		Coord3D place{};
		float angle = 0.0f;
	};
	struct Search ///< the last look for a place, good for a while: the map is large
	{
		std::string what; ///< the building's template
		std::uint32_t frame = 0;
		bool found = false;
		Coord3D place{};
	};
	struct Site
	{
		Coord3D place{};
		std::uint32_t frame = 0;
		std::string what; ///< an order: the template that should rise there. Empty: nothing did, nobody builds there for a while
		ObjectID worker = INVALID_ID; ///< who was sent
		int shunned = 0; ///< how far around: more where the worker died
	};

	void refreshCatalog(const GameLogic &logic, const Player &self);
	void lookAround(Scene &s, const AIKnowledge &known);
	void checkSites(const Scene &s);
	void finishRising(const Scene &s);
	bool spend(Scene &s);
	int pointPrice(const Scene &s) const;
	bool carryOut(Scene &s, const Purchase &p, AIPurses::Purse from);
	Purchase wantForEconomy(const Scene &s);
	Purchase wantForUnits(const Scene &s);
	Purchase wantWorker(const Scene &s);
	Purchase wantFarm(const Scene &s);
	Purchase wantFactory(const Scene &s);
	Purchase wantUnit() const;
	Purchase wantInvestment(const Scene &s);
	// a worker's offer to build `item`: a free worker if there is one, else `ready` is false
	bool offerToBuild(const Scene &s, int item, Purchase &out) const;
	bool findSite(const Scene &s, const std::function<int(const Coord3D &, int)> &worth, float radius, int step, int gap, Purchase &p, Search &last) const;
	bool findFactorySite(const Scene &s, Purchase &p);
	bool isSafe(const Scene &s, const Coord3D &from, const Coord3D &place) const;
	int incomeWith(const Scene &s, int extraGround, int extraFarms) const; ///< a minute
	bool makesUnits(int item) const;
	const std::string &nameOf(int item) const;
	int unitsPerMinuteCost(int factoryItem) const;
	int factoryCapacity() const; ///< a minute, of all that stand or rise
	void note(const Scene &s, const std::string &text) const;

	AICatalog m_catalog;
	AIArmyPlanner m_army;
	bool m_catalogReady = false; ///< not state: built again after a load
	AIHoldings m_have;           ///< not state: scanned before every use
	std::vector<std::string> m_roots;
	std::vector<Site> m_sites;
	Search m_farmSearch, m_factorySearch;
	AIPurses m_purses;
	int m_handsShort = 0; ///< looks in a row at which a building could be paid but nobody was free to build it
	Journal m_journal;
	std::string m_lastWants; ///< for the journal only
};
