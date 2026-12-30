// OpenBFME. GPL-3.0.
//
// AIQuartermaster (Commander v2, phase 2; OpenBFME, not a port): what the commander buys, where it builds, and in which order.
//
// Every second AIBuildOrder plays the next minutes in its head and says what comes first: a farm, a production building, a worker or soldiers. That is bought, or saved
// for. While there are soldiers enough, a part of the army's money is saved for what is worth more than another unit: upgrades, heroes, better buildings and what is
// behind them (AIArmyPlanner). Command points have a price when the money to come is more than the free ones can hold.
//
// AIPurses keeps the money: nothing lies idle while anybody can use it. What a thing costs, earns, needs and is worth is read from the loaded data (AICatalog); the plan
// holds the few numbers that data cannot tell.
//
// Simulation state: the plan, the roots of the catalog, the purses, the sites it builds on, those that failed, the last looks for one, its farms and when some burned. Hashed and saved with the brain.

#pragma once

#include "Common/INIDataTypes.h"
#include "GameLogic/ObjectTypes.h"
#include "GameLogic/SkirmishAI/AIArmyPlanner.h"
#include "GameLogic/SkirmishAI/AIBuildOrder.h"
#include "GameLogic/SkirmishAI/AIBuildSites.h"
#include "GameLogic/SkirmishAI/AICatalog.h"
#include "GameLogic/SkirmishAI/AIHoldings.h"
#include "GameLogic/SkirmishAI/AIPlan.h"
#include "GameLogic/SkirmishAI/AIPurses.h"
#include "GameLogic/SkirmishAI/AIStrategist.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

class AIActuator;
class AIKnowledge;
class AISpellbook;
class GameLogic;
class Player;
class StateHasher;
class Xfer;

class AIQuartermaster
{
public:
	AIPlan plan;

	void think(const GameLogic &logic, const Player &self, const AIKnowledge &known, AIActuator &act,
		const AIStrategist::EconomyDirective *directive = nullptr, const AIStrategist::SpellTargets *spellTargets = nullptr);

	void crc(StateHasher &h) const;
	void xfer(Xfer &x);

	typedef std::function<void(const std::string &)> Journal;
	void setJournal(Journal journal) { m_journal = std::move(journal); } ///< why it does what it does (tools only)
	long long refunded() const { return m_refunded; } ///< the score counts prices that come back as earned
	// whether the straight way from - place keeps clear of an enemy; `going`: the worker has set out already
	static bool keepsClear(const Coord3D &from, const Coord3D &place, const Coord3D &enemy, int danger, bool going);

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
		const AIStrategist::EconomyDirective *directive = nullptr;
		std::uint32_t now = 0;
		int income = 0;     ///< a minute, with what is being built
		int freePoints = 0; ///< command points, what is in the queues taken off
		int pointsRising = 0; ///< those of the buildings that rise
		long long soldiers = 0; ///< resources, those in the queues included
		bool hasFoe = false;
		Coord3D foe{};      ///< the nearest start position of somebody else
		std::vector<Disc> dangers;   ///< where a worker would meet an enemy, as far as the player knows
		std::vector<Disc> shunned;   ///< spots where building recently failed (for the place itself, not for the way)
		std::vector<Disc> buildings; ///< the ground its own buildings stand on
		std::vector<ObjectID> hunted; ///< workers who run home
		mutable std::optional<AIBuildSites> ground; ///< around home, until the next purchase: farms and production buildings are looked for on the same map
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
		int ground = 0; ///< per mille of the ground it needs that is free there
	};
	struct Search ///< the last look for a place, good for a while: the map is large
	{
		std::string what; ///< the building's template
		std::uint32_t frame = 0;
		bool found = false;
		Coord3D place{};
		int ground = 0;
	};
	struct Site
	{
		Coord3D place{};
		std::uint32_t frame = 0;
		std::string what; ///< an order: the template that should rise there. Empty: nothing did, nobody builds there for a while
		ObjectID worker = INVALID_ID; ///< who was sent
		int shunned = 0; ///< how far around: more where the worker died
	};
	struct Farm
	{
		ObjectID id = INVALID_ID;
		Coord3D place{};
		int health = 0; ///< hit points
	};
	struct Shelled ///< a place where a farm was shot at and nobody was seen near it
	{
		Coord3D place{};
		std::uint32_t frame = 0; ///< the last time
	};
	struct Trip ///< a worker on his way to a place where he will build: nothing is ordered and nothing paid until he is there
	{
		ObjectID worker = INVALID_ID;
		std::string what; ///< the building's template
		int slot = 0, cost = 0;
		Coord3D place{};
		float angle = 0.0f;
		std::uint32_t frame = 0; ///< in which he set out
	};

	void refreshCatalog(const GameLogic &logic, const Player &self);
	void countBurned(const Scene &s);
	void noteFire(const Scene &s, const Coord3D &farm);
	void lookAround(Scene &s, const AIKnowledge &known);
	Disc groundFor(int item, const Coord3D &place) const;
	void checkSites(const Scene &s);
	void scan(const GameLogic &logic, const Player &self);
	void followTrips(Scene &s);
	int wayOf(const Trip &t) const; ///< frames
	int keptForTrips(const Scene &s) const; ///< resources: what the trips need of today's money
	void saveWorkers(Scene &s);
	void finishRising(const Scene &s);
	bool spend(Scene &s);
	AIBuildOrder::Books books(const Scene &s, const Purchase &farm, const Purchase &factory, const Purchase &worker, const Purchase &unit) const;
	int pointPrice(const Scene &s) const;
	bool carryOut(Scene &s, const Purchase &p, AIPurses::Purse from);
	Purchase wantWorker(const Scene &s);
	Purchase wantFarm(const Scene &s);
	Purchase wantFactory(const Scene &s);
	Purchase wantUnit() const;
	Purchase wantInvestment(const Scene &s);
	// a worker's offer to build `item`: a free worker if there is one, else `ready` is false
	bool offerToBuild(const Scene &s, int item, Purchase &out) const;
	bool findSite(const Scene &s, const std::function<int(const Coord3D &, int)> &worth, float radius, int step, int gap, Purchase &p, Search &last) const;
	bool findFactorySite(const Scene &s, Purchase &p);
	bool isSafe(const Scene &s, const Coord3D &from, const Coord3D &place, bool going = false, const Disc **danger = nullptr) const; ///< `going`: he has set out; `danger`: who was in the way of the last place, asked first about this one
	int incomeWith(const Scene &s, int extraGround, int extraFarms, std::vector<int> *each = nullptr) const; ///< a minute; `each`: of every building, with all that is on it
	bool makesUnits(int item) const;
	const std::string &nameOf(int item) const;
	int unitsPerMinuteCost(int factoryItem, int *price = nullptr) const; ///< `price`: of a middling one
	int farmsOwned() const;
	int makersOwned() const; ///< with those that rise
	int factoryCapacity() const; ///< a minute, of all that stand or rise
	void note(const Scene &s, const std::string &text) const;
	void noteWork(const Scene &s, const Purchase &unit, int idle, int money);

	AICatalog m_catalog;
	AIArmyPlanner m_army;
	bool m_catalogReady = false; ///< not state: built again after a load
	AIHoldings m_have;           ///< not state: scanned before every use
	std::vector<std::string> m_roots;
	std::vector<Site> m_sites;
	std::vector<Trip> m_trips;
	Search m_farmSearch, m_factorySearch;
	AIPurses m_purses;
	long long m_refunded = 0;              ///< resources: prices of buildings that never rose
	std::vector<Farm> m_farms;             ///< that stood at the last look
	std::vector<std::uint32_t> m_burned;   ///< the frames in which some of them were gone, for a while
	std::vector<Shelled> m_shelled;        ///< for a while
	AIBuildOrder::Step m_wish = AIBuildOrder::Step::Nothing; ///< what the last look wanted to buy next and could not pay
	Journal m_journal;
	std::string m_lastWants; ///< for the journal only
	struct Work ///< for the journal only: looks of this minute x production buildings, and those of them that stood idle by the reason
	{
		std::uint32_t minute = 0;
		int lines = 0, nothing = 0, notReady = 0, poor = 0, saving = 0;
	} m_work;
};
