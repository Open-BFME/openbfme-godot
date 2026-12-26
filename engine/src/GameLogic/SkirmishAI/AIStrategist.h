// OpenBFME. GPL-3.0.
//
// AIStrategist (Commander v2, phase 4; OpenBFME, not a port): what the army is for. It decides where the squads go and why; how they fight there is the tactician's work.
//
//   bands    Every squad belongs to one: the RESERVE at home, the HOST (the army), a COLUMN on its way from the one to the other, or it is on an ERRAND of its own. It
//            keeps its band until the band's work is done, so nobody walks to and fro between two plans.
//   enemy    What was seen of his army counts on after it left sight, with a weight that fades over minutes. What nobody has seen is guessed: a player who earns like
//            us and has lost only what we saw die has the rest somewhere.
//   attack   A site (an enemy's buildings that stand together, an unknown start position, a lair) is attacked when AIForecast says that the host beats what would be met
//            there and that enough of it is left. Of those sites the one with the most gained in a second is taken: buildings razed and men killed against men lost, the
//            way there included. A building that keeps the enemy in the game (the data's victory rule) is worth more than its price.
//   home     An attack on the own base is for the reserve and the towers when they can stop it. Whether the host turns back is a sum too: what the enemy would raze
//            against what the host would gain in that time.
//
// Fog of war: everything about others comes from AIBattlefield (AIKnowledge); the start positions are on the map for everybody. Integers only. The bands, the orders and
// the memory are state of the brain (crc, xfer); the numbers it goes by are in AIPlan.

#pragma once

#include "GameLogic/ObjectTypes.h"
#include "GameLogic/SkirmishAI/AIBattlefield.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

class AIActuator;
class GameLogic;
class Player;
class StateHasher;
class Xfer;
struct AIPlan;

class AIStrategist
{
public:
	static constexpr std::uint32_t kTickPeriod = 6; ///< frames; a multiple of the tactician's, so both read the same battlefield
	static constexpr int kCoordBound = 100000;

	enum class Band : int
	{
		Reserve,
		Host,
		Column,
		Errand,
		COUNT
	};
	enum class Task : int
	{
		Gather,  ///< stand at the place
		Defend,  ///< meet the enemy at the place
		Meet,    ///< each other at the place, in front of an enemy, without a fight if he lets them
		Assault, ///< raze the target and what is around it
		Retire,  ///< to the place, without a fight
		Join,    ///< to the host
		Fetch,   ///< pick up a crate
		Capture, ///< take a flag
		Scout,   ///< have a look at the place
		Raid,    ///< alone: raze the target, or look for one at the place
		COUNT
	};
	struct Order
	{
		Task task = Task::Gather;
		int x = 0, y = 0;
		ObjectID target = INVALID_ID;
		std::uint32_t since = 0; ///< frame
	};
	struct Member
	{
		Band band = Band::Reserve;
		Order errand; ///< of a squad on an errand
		bool guards() const { return band == Band::Errand && (errand.task == Task::Defend || errand.task == Task::Meet); }
	};

	// what the economy should know about the war
	struct EconomyDirective
	{
		bool underAttack = false;
		bool emergencyDefense = false; ///< a force that the army at home may not stop
		static constexpr int kWaves = 10, kWaveSeconds = 15;
		std::array<int, kWaves> foes{}; ///< resources: the enemies' soldiers who can be at the base within i + 1 times kWaveSeconds; the last: all of them
		int foeWay = 0;                 ///< seconds from their base to ours
		std::array<int, 3> prizes{};    ///< a minute: flags that pay and that the next squads could take
		int enemies = 0;                ///< players
		int foeFarms = 0;               ///< all of theirs together, as far as one can tell
		static constexpr int kOtherIncome = 3; ///< farms: what a fortress and its soldiers earn besides
		int structureShareBoost = 0;   ///< per mille on AIPlan::structureShare
	};
	// where the powers of the spell book are of use
	struct SpellTargets
	{
		bool hasScoutSpot = false, hasEnemyBase = false, hasRally = false;
		int scoutX = 0, scoutY = 0;
		int enemyBaseX = 0, enemyBaseY = 0;
		int rallyX = 0, rallyY = 0;
		bool pushing = false;
	};

	void think(const GameLogic &logic, const Player &self, const AIBattlefield &field, const AIPlan &plan, AIActuator &act, long long refunded = 0); ///< `refunded`: resources the score counts as earned that were only a price that came back

	const std::map<ObjectID, Member> &members() const { return m_members; }
	const Order &order(Band band) const { return m_orders[(size_t)band]; }
	int rallyX() const { return m_rallyX; } ///< where new squads go
	int rallyY() const { return m_rallyY; }
	const EconomyDirective &economy() const { return m_economy; }
	const SpellTargets &spells() const { return m_spells; }

	void crc(StateHasher &h) const;
	void xfer(Xfer &x);

	typedef std::function<void(const std::string &)> Journal;
	void setJournal(Journal journal) { m_journal = std::move(journal); } ///< for the tools; no state

private:
	struct View; ///< what one turn reads and works out
	struct Site;
	struct Start
	{
		int x = 0, y = 0;
		bool seen = false;
	};

	void begin(const GameLogic &logic, const Player &self, const AIBattlefield &field);
	void look(View &v);
	void countEnemy(View &v);
	int farmsOf(const View &v) const;
	long long foesMade(const View &v);
	void callRoll(View &v);
	void enroll(View &v);
	void findThreat(View &v) const;
	void guardHome(View &v);
	void chooseRally(View &v);
	void runErrands(View &v);
	void giveErrands(View &v);
	void takeFlag(View &v);
	void sendParties(View &v, int &running);
	std::vector<const AIBattlefield::Own *> partyTo(const View &v, ObjectID flag) const; ///< all who go for it
	int partyLeft(const View &v, const std::vector<const AIBattlefield::Own *> &who, int x, int y, bool march) const;
	void sendRaiders(View &v);
	bool raid(View &v, const AIBattlefield::Own &who);
	std::vector<const AIBattlefield::Own *> raidersAt(const View &v, ObjectID farm, const AIBattlefield::Own &who) const; ///< `who` and those near it who go for the same
	long long raidPays(const View &v, const std::vector<const AIBattlefield::Own *> &who, const AIBattlefield::Target &farm, bool there) const; ///< resources; less than 0: it does not
	bool stillRaids(View &v, const AIBattlefield::Own &who, const Order &errand);
	void search(View &v);
	void lookAtBase(View &v);
	bool joinColumn(View &v);
	void commandHost(View &v);
	void commandReserve(View &v);
	void tellEconomy(View &v);
	void tellSpells(View &v);
	void workGates(View &v);
	void callBattalions(View &v) const;

	std::vector<Site> sitesOf(const View &v, const std::vector<const AIBattlefield::Own *> &who) const;
	bool holdsAtHome(const View &v, bool withHost) const;
	bool staysToDefend(const View &v) const;
	bool sellsDearly(const View &v) const;
	bool failedAt(const View &v, const Site &s, const std::vector<const AIBattlefield::Own *> &who) const;
	void noteFailure(const View &v, const Order &o, int worth); ///< `worth`: of the host that went there
	struct Goal;
	Goal bestGoal(const View &v, const std::vector<const AIBattlefield::Own *> &who) const;
	void noteBands(const View &v) const;
	bool enoughAtHome(const View &v, std::vector<const AIBattlefield::Own *> &few) const;
	long long defenceRate(const View &v) const;
	struct Attack;
	long long atRisk(const View &v, const Attack &a) const; ///< resources
	bool everythingFound(const View &v) const; ///< no building is known any more and every start position was seen
	void give(View &v, Band band, Task task, int x, int y, ObjectID target, const std::string &why);
	void send(View &v, ObjectID squad, Task task, int x, int y, ObjectID target);
	int cellOf(const AIBattlefield &field, int x, int y) const;
	bool isOpen(const View &v, const Start &s) const;

	// ---- state ----
	std::map<ObjectID, Member> m_members;
	std::array<Order, (size_t)Band::COUNT> m_orders;
	int m_rallyX = 0, m_rallyY = 0;
	bool m_begun = false;
	std::vector<Start> m_starts;
	int m_columns = 0;                   ///< of the grid below
	std::vector<std::uint32_t> m_looked; ///< per cell of the map: the last frame it was in sight, 0 never
	std::map<ObjectID, int> m_foeWorth;  ///< the enemies' squads that may still live, as last seen
	long long m_foeEarned = 0;           ///< resources: what the enemies are taken to have earned
	long long m_earned = 0;              ///< what we had when that was worked out
	int m_mostFarms = 0;                 ///< of ours that ever stood at a time
	long long m_foeLost = 0;             ///< resources of soldiers the enemies lost in our sight
	std::map<ObjectID, std::uint32_t> m_spoiled; ///< an errand's target that nobody goes to before this frame
	int m_badTurns = 0;                  ///< in a row that the host's fight looked lost
	int m_gain = 0;                      ///< thousandths of a resource in a second: what the host's assault was worth when it was last thought over
	int m_setOut = 0;                    ///< resources: the most the host was worth since it went for its target; 0: it goes for none
	std::uint32_t m_yielded = 0;         ///< the last frame the host gave up a defence
	struct Failure
	{
		int x = 0, y = 0, worth = 0;
		std::uint32_t until = 0;         ///< the frame it is forgotten
	} m_failure;                         ///< where the host lost a fight or saw that it would
	std::uint32_t m_gateFrame = 0;
	EconomyDirective m_economy;
	SpellTargets m_spells;

	Journal m_journal;
};
