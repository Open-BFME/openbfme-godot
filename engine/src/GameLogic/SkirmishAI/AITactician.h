// OpenBFME. GPL-3.0.
//
// AITactician (Commander v2, phase 3; OpenBFME, not a port): tactical combat controller shared identically by CommanderBrain (full games) and
// openbfme_combat_arena (phase 3 combat gate).
//
// Responsibilities:
//   * Collect own combat squads (hordes, heroes, single combat units; excluding workers/structures) and strictly fog-limited enemies (AIKnowledge).
//   * Cluster active combat units into coherent army groups (proximity <= kGroupRadius) so reinforcements rally together rather than trickling in.
//   * For every engaged group (enemy within kEngageRadius), build an AICombatModel::Engagement, run AIPortfolioSearch (fixed-budget deterministic
//     Portfolio Greedy Search), and execute each squad's winning script through AIActuator (human commands only):
//       - Stance-dancing (Aggressive +25% dmg when unthreatened/backline, HoldGround +25% armor when focused/pikes vs cav, Battle default;
//         HoldGround always issued BEFORE attack/move so the engine's AICMD_IDLE does not stall the squad).
//       - Windup-preserving order deduplication (never resets attack animations on identical orders).
//       - Data-driven cavalry trample (Move::Force past crushable non-revenge targets).
//       - Ranged kiting (step back when melee closes inside 55% range, shoot otherwise).
//       - Frontline screening (intercept threats closing on our ranged/siege/heroes).
//       - Wounded hero/horde retreat toward friendly base/rear anchor.
//       - Data-driven active combat abilities (read from AISpecialPowerUpdateModuleData::m_specialPowerAIType via AIActuator::buttons).
//   * Set production building rally points near the army's anchor.
//
// Simulation state: per-squad OrderMemo map (object id order) + last rally frame/position, fully hashed in crc() and saved/loaded in xfer().

#pragma once

#include "Common/INIDataTypes.h"
#include "GameLogic/ObjectTypes.h"
#include "GameLogic/SkirmishAI/AIBattlefield.h"
#include "GameLogic/SkirmishAI/AICombatModel.h"
#include "GameLogic/SkirmishAI/AIPowers.h"
#include "GameLogic/SkirmishAI/AIStrategist.h"

#include <cstdint>
#include <map>
#include <vector>

class AIActuator;
class AIKnowledge;
struct AIPlan;
class GameLogic;
class Object;
class Player;
class StateHasher;
class Xfer;

class AITactician
{
public:
	static constexpr std::uint32_t kTickPeriod = 3;   ///< 0.6 s at 5 Hz logic
	static constexpr int kGroupRadius = 550;          ///< world units: cluster squads into one army group
	static constexpr int kEngageRadius = 900;         ///< world units: enemies within this range enter tactical search
	static constexpr int kCoordBound = 100000;        ///< closed-set coordinate bound for save/load

	struct OrderMemo
	{
		int script = 0;                 ///< AICombatModel::Script (0 .. COUNT-1)
		int stance = 1;                 ///< 1=battle, 2=aggressive, 3=hold ground
		int actionKind = 0;             ///< 0=none, 1=attack, 2=kite, 3=trample, 4=retreat, 5=march, 6=capture
		ObjectID target = INVALID_ID;
		int dstX = 0;
		int dstY = 0;
		std::uint32_t frame = 0;
		std::uint32_t stanceFrame = 0;  ///< last frame stance was switched (hysteresis)
		std::uint32_t abilityFrame = 0; ///< last frame a unit ability was triggered
		int kitePhase = 0;              ///< 0=shoot, 1=step-back
		int lastHpPm = 1000;            ///< last observed own-unit HP permille (0..1000) for reactive tank-and-spank
		std::uint32_t lastHitFrame = 0; ///< last frame this squad's HP decreased
	};

	// The full game: carries out the strategist's orders (phase 4, AITacticianOrders.cpp). A band that marches gets ONE order for all its squads, so that they walk at the
	// slowest one's pace (AIGroup::cohereMoveSpeed) and arrive together; squads at the enemy fight as in the arena; those the fight does not need raze.
	void carryOut(const GameLogic &logic, const Player &self, const AIKnowledge &known, const AIBattlefield &field, const AIStrategist &orders, const AIPlan &plan, AIActuator &act);

	// Without orders: every group against whom it meets (arena fights and tests)
	void think(const GameLogic &logic, const Player &self, const AIKnowledge &known, AIActuator &act, bool marchWhenClear = true);

	// Set an optional retreat anchor override (used by combat_arena when no Fortress stands)
	void setRetreatAnchor(int x, int y)
	{
		m_hasAnchorOverride = true;
		m_anchorX = x;
		m_anchorY = y;
	}

	const std::map<ObjectID, OrderMemo> &memos() const { return m_memos; }
	AIPowers::Tuning m_powers; ///< need 0: nobody presses a button of his own (combat_arena)

	void crc(StateHasher &h) const;
	void xfer(Xfer &x);

private:
	void pruneDeadMemos(const GameLogic &logic, const Player &self);
	void executeSquad(const GameLogic &logic, const AIKnowledge &known, const Object &unit, const AICombatModel::Engagement &eng, size_t ownIdx, const AICombatModel::Assignment &assign, int targetIdx,
		AIActuator &act, OrderMemo &memo, std::uint32_t now);
	// `squads`: those of `objs`, and behind them the allies' in the same fight, whom nobody here gives an order
	void fightOut(const GameLogic &logic, const AIKnowledge &known, const std::vector<const Object *> &objs, std::vector<AICombatModel::Squad> squads,
		std::vector<AICombatModel::Squad> enemies, int retreatX, int retreatY, AIActuator &act, std::uint32_t now);
	// the buttons of heroes and squads, before anybody gets another order; who pressed one has OrderMemo::abilityFrame `now`
	void usePowers(const GameLogic &logic, const AIKnowledge &known, const std::vector<std::pair<const Object *, const AICombatModel::Squad *>> &own, const AIPowers::Squads &foes, AIActuator &act, std::uint32_t now);
	bool feelsFire(const Object &unit, std::uint32_t now);

	// ---- AITacticianOrders.cpp ----
	struct Turn;
	struct Unit
	{
		const AIBattlefield::Own *own = nullptr;
		AICombatModel::Squad squad; ///< own->squad with underFire
	};
	typedef std::vector<const Unit *> Units;
	void leadBand(Turn &t, AIStrategist::Band band, const AIStrategist::Order &order, const Units &units);
	void leadGroup(Turn &t, AIStrategist::Band band, const AIStrategist::Order &order, const Units &units);
	void runErrand(Turn &t, const Unit &unit, const AIStrategist::Order &order);
	void leadParty(Turn &t, const AIStrategist::Order &order, const Units &units);
	void raze(Turn &t, const Units &units, bool foesNear);
	void march(Turn &t, const Units &units, int x, int y, bool flee);
	bool mayTakeOrders(const Unit &unit);

	void updateRallyPoints(const GameLogic &logic, const Player &self, AIActuator &act, int rallyX, int rallyY, std::uint32_t now);

	std::map<ObjectID, OrderMemo> m_memos;
	bool m_hasAnchorOverride = false;
	int m_anchorX = 0;
	int m_anchorY = 0;
	std::uint32_t m_lastRallyFrame = 0;
	int m_lastRallyX = 0;
	int m_lastRallyY = 0;
};
