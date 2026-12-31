// OpenBFME. GPL-3.0.
//
// AIArmyPlanner (Commander v2; OpenBFME, not a port): what the army's money is best spent on. Everything that can be bought is measured with one yardstick, the RATE:
// how much stronger a resource makes the army against what it may have to fight.
//
//   foes     every kind of unit the enemies can have, weighted: a prior over all that their factions can make (all playable factions until one of theirs has been seen),
//            plus what was seen of them, by its worth (AIKnowledge). Their buildings are one more kind
//   cover    for each foe the worth of the own army against it: the sum of value x sqrt(AIArsenal::trade)
//   rate     the relative gain in cover, summed over the foes by weight, for one resource (command points have a price too when they run short)
//
// What is already covered well gains little, so the army stays mixed without a rule for it, and counters come by themselves. An upgrade is the difference it makes to
// the units that can have it. What has to be saved for is worth less the longer it takes. A thing behind others (a unit that needs a level 2 building, an upgrade that
// needs a forge) carries their cost: its rate is what it will bring over the plan's horizon divided by all the money until then, and the first missing thing is what
// gets bought.
//
// No simulation state: computed from the world, the player's knowledge and the data each time.

#pragma once

#include "Common/Upgrade.h"
#include "GameLogic/ObjectTypes.h"
#include "GameLogic/SkirmishAI/AIActuator.h"
#include "GameLogic/SkirmishAI/AIArsenal.h"
#include "GameLogic/SkirmishAI/AICatalog.h"

#include <map>
#include <string>
#include <vector>

class AIActuator;
class AIHoldings;
class AIKnowledge;
class GameLogic;
class Object;
class Player;
struct AIPlan;

class AIArmyPlanner
{
public:
	struct Choice
	{
		enum class Kind
		{
			None,
			Press, ///< a button of `seller`: a unit, a hero, an upgrade
			Build  ///< a building is missing: `item`
		} kind = Kind::None;
		int item = -1;                           ///< the unit or the building
		const UpgradeTemplate *upgrade = nullptr;
		ObjectID seller = INVALID_ID;
		int slot = -1;
		int cost = 0;
		bool ready = false; ///< only the money may be missing
		int rate = 0;
		std::string goal;   ///< what it is bought for (the journal)
	};

	struct Means
	{
		int income = 0;     ///< the army's part, a minute
		int minute = 0;     ///< of it, what is for units; one that costs more is saved for like a hero
		int saved = 0;      ///< for later
		int saving = 0;     ///< what can be saved in a minute
		int spare = 0;      ///< for units; it can be saved for later as well
		int freePoints = 0; ///< command points
		int pointsRising = 0;
		int pointPrice = 0; ///< thousandths of a resource for one
		bool growing = false; ///< more command points are on their way
		bool allowExpensiveLater = true; ///< false early-game so Later doesn't hoard 1000g+ before core farms & army exist
		int structureShareBoost = 0; ///< extra per-mille boost to structureShare from AIStrategist (siege push / walled enemy)
	};
	// the state of things for this look; everything below answers from it
	void look(GameLogic &logic, const Player &self, const AIKnowledge &known, const AICatalog &catalog, const AIHoldings &have, AIActuator &act, const AIPlan &plan, const Means &means);

	// the best unit for a production building with nothing to do
	const Choice &unit() const { return m_unit; }
	struct Call ///< a unit of ours that turns into a battalion at the press of a button
	{
		ObjectID who = INVALID_ID;
		int slot = -1;
		int cost = 0;
		std::string what; ///< the battalion (the journal)
	};
	std::vector<Call> calls(); ///< for each of them the battalion that is worth most now and can be paid with `Means::spare`
	// the best rate of all the units that can be made now, whether or not a building is free
	int unitRate() const { return m_unitRate; }
	std::string ranking() const; ///< for the journal: the units that could be made in this look, the best first, and what he is taken to have
	// the best thing to save for
	const Choice &investment() const { return m_investment; }
	// what makes the soldiers beside it stronger: a building, or a button of one. Its rate: per mille of its price that they gain by it
	// no more units for now: the best thing to save for needs the last command points and can be paid soon
	bool reserves() const { return m_full; }
	// what the best unit of a new building of this kind would be worth (rate), one that has to be waited for less; 0: it makes none at once
	int factoryRate(int item) const;

private:
	struct Foe
	{
		const AIArsenal::Fighter *fighter = nullptr;
		int weight = 0;       ///< per mille
		long long cover = 0;  ///< resources
	};
	struct Own ///< a horde, a unit, a hero
	{
		const Object *obj = nullptr;
		int item = -1;
		int value = 0;
		const AIArsenal::Fighter *fighter = nullptr; ///< as it is now
	};
	// what is still missing for something
	struct Step
	{
		bool possible = false, waiting = false; ///< waiting: the missing thing is on its way
		int cost = 0;
		Choice next; ///< the first thing to buy
	};

	struct Faction
	{
		std::string name;
		bool evil = false;
		struct Thing
		{
			std::string name;
			int need = 0; ///< resources until the first one stands: its own price, its building's and what has to be bought before
		};
		std::vector<Thing> things; ///< its fighting units and production buildings
	};

	const AIArsenal::Fighter &fighter(const ThingTemplate &tt, const UpgradeMaskType &held, bool evil, int rank = 1);
	const std::vector<int> &strengths(const AIArsenal::Fighter &own); ///< against each of m_foes, per mille: what one resource of it is worth
	int measure(const AIArsenal::Fighter &own, const Foe &foe) const; ///< one of them, worked out anew
	const std::vector<AIActuator::Button> &buttonsOf(ObjectID source); ///< nothing is pressed during a look: they are asked for once
	void weighFoes(const AIKnowledge &known);
	int needOf(const AICatalog &catalog, const AICatalog::Item &item) const;
	void coverFoes();
	struct Summon ///< a battalion that a unit turns into
	{
		const ThingTemplate *what = nullptr;
		std::vector<std::string> upgrades; ///< any of them calls it
		int cost = 0;                      ///< of the cheapest
	};
	std::vector<Summon> summonsOf(const ThingTemplate &tt) const;
	int rateOfSummon(const AICatalog::Item &item, const Summon &summon);
	static bool shoots(const AIArsenal::Fighter &fighter); ///< from behind the others: no engine
	long long mixed(long long rate, const AIArsenal::Fighter &fighter) const; ///< both kinds side by side do more than either alone
	int rateOf(int item);                              ///< a new one of this kind, its command points priced
	int gainOf(const Own &u, const UpgradeTemplate &with); ///< thousandths of a rate x resource
	UpgradeMaskType heldBy(const Object &obj) const;
	Step toHave(const std::string &upgrade, const Object *where, int whereItem, int depth);
	Step toPress(const AICatalog::Offer &offer, const Object *on, int depth);
	Step toBuild(int item, int depth);
	void chooseUnit();
	void chooseInvestment();
	int wait(int cost) const;                 ///< frames until that much is saved
	int unitWait(int cost) const;             ///< frames until units got that much
	void consider(Choice c, long long total, int delay = 0); ///< `total`: with all that comes after it; `delay`: frames it cannot be had before
	void decide();                            ///< the best of what was considered

	GameLogic *m_logic = nullptr;
	const Player *m_self = nullptr;
	bool m_evil = false;
	const AICatalog *m_catalog = nullptr;
	const AIHoldings *m_have = nullptr;
	AIActuator *m_act = nullptr;
	const AIPlan *m_plan = nullptr;
	Means m_means;
	int m_unitRate = 0, m_reserved = 0;
	std::vector<int> m_offered; ///< the units of this look's buttons
	bool m_full = false;
	std::vector<Foe> m_foes;
	std::vector<Own> m_own;
	long long m_ownMeleeVal = 0;  ///< Owned + queued non-hero frontline melee value (combined-arms synergy)
	long long m_ownRangedVal = 0; ///< Owned + queued non-hero, non-artillery ranged value (combined-arms synergy)
	std::vector<int> m_rateCache; ///< per-look rateOf() cache (cleared each look)
	std::map<std::pair<const AIArsenal::Fighter *, const UpgradeTemplate *>, long long> m_gains; ///< of this look: what the upgrade adds to such a fighter
	std::map<ObjectID, std::vector<AIActuator::Button>> m_buttons;                                ///< of this look
	struct Option
	{
		Choice what;
		int delay = 0;
	};
	std::vector<Option> m_options; ///< what this look considers saving for
	Choice m_unit, m_investment, m_dear; ///< m_dear: the best unit that costs more than units get in a minute

	// remembered answers of pure functions of the data
	struct Key
	{
		std::string name;
		std::array<std::uint32_t, UpgradeMaskType::CAPACITY_WORDS> held{};
		int rank = 1;
		bool evil = false;
		bool operator<(const Key &o) const;
	};
	std::map<Key, AIArsenal::Fighter> m_fighters;
	std::map<std::pair<const AIArsenal::Fighter *, const AIArsenal::Fighter *>, int> m_strengths; // looked up only, never walked
	std::map<const AIArsenal::Fighter *, std::vector<int>> m_rows; // the same against m_rowFoes, in their order; looked up only
	std::vector<const AIArsenal::Fighter *> m_rowFoes;
	std::vector<Faction> m_factions; ///< the playable ones
};
