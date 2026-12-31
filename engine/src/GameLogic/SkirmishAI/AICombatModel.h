// OpenBFME. GPL-3.0.
//
// AICombatModel (Commander v2, phase 3; OpenBFME, not a port): fast, exact-integer multi-squad Lanchester combat estimator built on AIArsenal.
//
// Given two sides' active squads (real positions, living strength, AIArsenal combat stats, stances, and scripts), it simulates up to kHorizonSteps one-second
// (5-frame) steps in pure 64-bit integer arithmetic: movement to weapon range, ranged free shots, stance damage/armor modifiers, Lanchester living-strength
// scaling, cavalry trample pass-throughs (respecting crush levels, speed, charge-only flags, and crush-revenge safety), ranged kiting, screening, and retreat.
//
// No simulation state, no floating-point arithmetic, deterministic on every OS and compiler.

#pragma once

#include "GameLogic/ObjectTypes.h"
#include "GameLogic/SkirmishAI/AIArsenal.h"
#include "GameLogic/SkirmishAI/AIKnowledge.h"

#include <array>
#include <cstdint>
#include <vector>

// 256 times the roots of 64 .. 255, each taken in the middle between two numbers
constexpr std::array<std::uint16_t, 192> aiFirstRoots()
{
	std::array<std::uint16_t, 192> roots{};
	unsigned r = 2048;
	for (unsigned n = 64; n < 256; ++n)
	{
		while (2 * (r + 1) * (r + 1) <= (2 * n + 1) * 65536)
		{
			++r;
		}
		roots[n - 64] = (std::uint16_t)r;
	}
	return roots;
}

class GameLogic;
class Object;
class Player;

class AICombatModel
{
public:
	static constexpr int kStepFrames = 5;        ///< 1 second per abstract combat step
	static constexpr int kHorizonSteps = 35;     ///< 35-second tactical lookahead horizon for search
	static constexpr int kEstimateSteps = 100;   ///< 100-second full-fight horizon for winner estimation (early-exits on wipe)
	static constexpr int kRangedMin = 150;       ///< world units: ranged vs melee boundary
	static constexpr int kTrampleMinSpeed = 1400; ///< Fighter::speed (units / 100 frames) for sustained trample
	// openbfme_combat_arena --raze, --siege: so many melee hordes hit one building at a time, whether four or twelve of them stand around it
	static constexpr int kRoomAtBuilding = 2500, kRoomAtFortress = 4500; ///< thousandths of a horde

	enum class Script : int
	{
		FocusBest = 0,    ///< highest counter DPS / remaining target HP (maximizes enemy DPS drop)
		FocusWeak = 1,    ///< lowest remaining time-to-kill among reachable targets
		FocusThreat = 2,  ///< highest incoming DPS enemy threatening our side
		FocusNearest = 3, ///< closest live enemy
		Trample = 4,      ///< fast crusher charges through best crushable non-revenge enemy
		Kite = 5,         ///< ranged squad fires and steps back when melee threats close
		Screen = 6,       ///< frontline squad intercepts nearest threat to our ranged/siege
		Retreat = 7,      ///< pull wounded squad back toward retreat anchor out of danger
		COUNT
	};

	struct Squad
	{
		ObjectID id = INVALID_ID;
		int x = 0;
		int y = 0;
		int hp = 1;           ///< current total living HP (integer)
		int maxHp = 1;        ///< full-strength total HP (from AIArsenal::Fighter::health())
		int memberCount = 1;  ///< total men in full-strength squad (1 for heroes/monsters/siege)
		long long value = 0;  ///< current ArmyValue milli-resources
		int range = 0;        ///< weapon range (world units)
		int minRange = 0;     ///< minimum weapon range (world units, >0 for siege/artillery)
		int speed = 0;        ///< world units per 100 frames (Fighter::speed)
		int crusher = 0;      ///< effective crusher level
		int crushable = 127;  ///< crushable level
		bool canTrample = false;
		bool hasCrushRevenge = false;
		bool isRanged = false;
		bool isHero = false;
		bool isStructure = false;
		int room = kRoomAtBuilding;           ///< of a building
		bool underFire = false;               ///< true when squad took damage recently (own-unit HP telemetry, 100% fog-safe)
		bool holdGroundFreezesMelee = false;  ///< true iff StanceTemplate HoldGround sets MeleeBehavior=HOLD_GROUND (its men keep their places)
		int stance = 1;                       ///< 1=battle, 2=aggressive, 3=hold ground
		// Actual stance multipliers read from StanceTemplate (per mille, indexed by 1=battle, 2=aggressive, 3=hold ground)
		std::array<int, 4> stanceDmgPm = { 1000, 1000, 1000, 1000 };
		std::array<int, 4> stanceTakenPm = { 1000, 1000, 1000, 1000 };
		AIArsenal::Fighter fighter;
	};

	static int roomTaken(const Squad &s) { return s.isRanged ? 0 : s.memberCount > 1 ? 1000 : 350; } ///< at a building, thousandths of a horde: of single fighters, trolls and giants, there is room for three times as many

	struct Assignment
	{
		Script script = Script::FocusBest;
		int stance = 1; ///< 1=battle, 2=aggressive, 3=hold ground
	};

	// Precomputed pairwise combat matrix for one engagement, reused across PortfolioSearch rollouts
	struct Engagement
	{
		std::vector<Squad> own;
		std::vector<Squad> enemy;
		int retreatX = 0;
		int retreatY = 0;
		// Pairwise full-strength weapon damage per 5-frame step (whole HP, excluding trample)
		// Indexed as [i * enemy.size() + j] and [j * own.size() + i]
		std::vector<long long> dpsOwnToEnemy;
		std::vector<long long> dpsEnemyToOwn;
		// True iff own[i] can safely trample enemy[j] (and vice versa)
		std::vector<std::uint8_t> canTrampleOE;
		std::vector<std::uint8_t> canTrampleEO;
		// One-pass trample burst damage (whole HP) when a fast crusher sweeps through a crushable non-revenge squad
		std::vector<long long> trampleBurstOE;
		std::vector<long long> trampleBurstEO;
		// CrushRevenge burst (whole HP) inflicted by enemy[j] onto own[i] (or own[i] onto enemy[j]) on frontal crush collision
		std::vector<long long> crushRevengeEO; ///< indexed [j * own.size() + i]: enemy[j] revenge on own[i]
		std::vector<long long> crushRevengeOE; ///< indexed [i * enemy.size() + j]: own[i] revenge on enemy[j]
		// What own[i] destroys of enemy[j] in a step, in hundredths of a resource, a third of a pass over it included: [i * enemy.size() + j]
		std::vector<long long> razedOE;
	};

	// What the squads of one simulated step share, each worked out for the first who asks (-1: nobody has yet)
	struct Round
	{
		std::vector<long long> threats;  ///< what each enemy does to all of us
		std::vector<long long> finishes; ///< per mille: how much more it is worth to hit him now that he has lost hit points
		std::vector<int> ways;           ///< the distances, [i * enemies + j], until one of the two moves
		size_t enemies = 0;

		explicit Round(const Engagement &eng) : threats(eng.enemy.size(), -1), finishes(eng.enemy.size(), -1), ways(eng.own.size() * eng.enemy.size(), -1), enemies(eng.enemy.size()) {}
		int way(size_t i, size_t j, int x0, int y0, int x1, int y1)
		{
			int &d = ways[i * enemies + j];
			d = d < 0 ? dist2d(x0, y0, x1, y1) : d;
			return d;
		}
		void next(); ///< hit points have changed
		void ownWent(size_t i);
		void enemyWent(size_t j);
	};

	struct Outcome
	{
		long long ownStartMilli = 0;
		long long enemyStartMilli = 0;
		long long ownEndMilli = 0;
		long long enemyEndMilli = 0;
		int ownSurvivedPermille = 0;   ///< 0 .. 1000
		int enemySurvivedPermille = 0; ///< 0 .. 1000
		int ratioPermille = 1000;      ///< own surviving value ratio vs enemy (>1000 favors own)
		long long score = 0;           ///< utility score for PortfolioSearch (higher is better)
		bool ownWins = false;
	};

	// what a simulated fight left of every squad (hit points, 0 dead)
	struct Aftermath
	{
		std::vector<int> ownHp;
		std::vector<int> enemyHp;
		int steps = 0;      ///< after which it was over, or the horizon
		int foesDown = 0;   ///< the steps until no enemy but buildings was left; `steps` when some lived on
	};

	// Per mille of its full strength that a squad with so many hit points left strikes with: a single hero or monster all of it until it is dead, a horde what its living
	// men do
	static int strikesPm(const Squad &s, int hp);

	// Build a Squad from one of our own live objects
	static Squad fromOwnObject(GameLogic &logic, const Player &self, const Object &obj);
	// Build a Squad strictly from an AIKnowledge record (fog-of-war safe; reads upgrades only when Visible)
	static Squad fromKnownEnemy(GameLogic &logic, const Player &self, ObjectID id, const AIKnowledge::Record &rec);
	// Build a Squad from a live enemy object (for arena/unit tests with full visibility only)
	static Squad fromTestObject(GameLogic &logic, const Object &obj);

	// Precompute the pairwise DPS & trample matrices for an engagement
	static Engagement prepare(GameLogic &logic, std::vector<Squad> own, std::vector<Squad> enemy, int retreatX, int retreatY, const AIArsenal::Tuning &tuning = {});

	// Simulate an engagement under the given per-squad assignments for `own` (enemies run FocusNearest in battle stance)
	static Outcome simulate(const Engagement &eng, const std::vector<Assignment> &ownAssign, int horizonSteps = kHorizonSteps, Aftermath *after = nullptr);

	// Fast baseline estimate (both sides run FocusNearest in their current stances) — used for fight-winner prediction
	static Outcome estimate(const Engagement &eng, int horizonSteps = kEstimateSteps, Aftermath *after = nullptr);

	// Pick the concrete enemy index (0..enemy.size()-1, or -1 if none) that `script` selects for own squad `i` right now.
	// Optional `assignedMelee` discourages >2 melee hordes piling onto one enemy horde; `rangedFocusIdx` rewards ranged focus fire;
	// `prevTargetIdx` adds stickiness so squads finish wounded targets instead of thrashing. Without a `round` it makes its own.
	static int pickTarget(const Engagement &eng, size_t ownIdx, Script script, const std::vector<int> &ownHp, const std::vector<int> &enemyHp, const std::vector<int> &ownX,
		const std::vector<int> &ownY, const std::vector<int> &enemyX, const std::vector<int> &enemyY, const std::vector<int> *assignedMelee = nullptr, int rangedFocusIdx = -1,
		int prevTargetIdx = -1, Round *round = nullptr);

	// Pure integer Euclidean distance (exact floor of sqrt(dx^2 + dy^2))
	static int isqrt64(long long v)
	{
		// every distance of a simulated fight is one, millions in a great battle: a first guess by the table, right to 1 in 250, and one step of Newton's, which never
		// ends below the root and at most one above it
		if (v < 64 || v > 0xFFFFFFFFLL)
		{
			return rootByBits(v);
		}
		const std::uint32_t whole = (std::uint32_t)v;
		int shift = whole >> 28 ? 24 : whole >> 24 ? 20 : whole >> 20 ? 16 : whole >> 16 ? 12 : whole >> 12 ? 8 : whole >> 8 ? 4 : 0;
		shift -= whole >> shift < 64 ? 2 : 0;
		const std::uint32_t guess = ((std::uint32_t)kFirstRoots[(whole >> shift) - 64] << (shift / 2)) >> 8;
		const std::uint32_t root = (guess + whole / guess) / 2;
		return (int)(root - ((std::uint64_t)root * root > whole ? 1 : 0));
	}
	static int dist2d(int x0, int y0, int x1, int y1)
	{
		const long long dx = (long long)x1 - (long long)x0;
		const long long dy = (long long)y1 - (long long)y0;
		return isqrt64(dx * dx + dy * dy);
	}
	static int fromWay(int px, int py, int ax, int ay, int bx, int by); ///< how far (px, py) is from the straight way a - b

private:
	static constexpr std::array<std::uint16_t, 192> kFirstRoots = aiFirstRoots();
	static int rootByBits(long long v);
};
