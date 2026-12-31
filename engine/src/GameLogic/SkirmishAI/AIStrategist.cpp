// OpenBFME. GPL-3.0. See AIStrategist.h (Commander v2, phase 4; not a port).

#include "GameLogic/SkirmishAI/AIStrategist.h"

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/PlayerTemplate.h"
#include "Common/ScoreKeeper.h"
#include "Common/StateHash.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/Upgrade.h"
#include "GameClient/ControlBarCommands.h"
#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/AI/AIXfer.h"
#include "GameLogic/Economy.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/GateModules.h"
#include "GameLogic/Module/ObjectCreationUpgrade.h"
#include "GameLogic/Module/ReplaceSelfUpgrade.h"
#include "GameLogic/Module/SpawnBehavior.h"
#include "GameLogic/Module/UpgradeModuleClasses.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SkirmishAI/AIActuator.h"
#include "GameLogic/SkirmishAI/AIFair.h"
#include "GameLogic/SkirmishAI/AIForecast.h"
#include "GameLogic/SkirmishAI/AIPlan.h"
#include "GameNetwork/GameInfo.h"

#include <algorithm>
#include <climits>
#include <functional>
#include <iterator>
#include <optional>

namespace
{
constexpr std::uint32_t kDecide = 30;        // frames between two looks at all the sites; a multiple of kTickPeriod
constexpr std::uint32_t kFresh = 75;         // frames an attacker who left sight is still taken to be there
constexpr std::uint32_t kStay = 100;         // frames an assault is not called off for a forecast alone
constexpr std::uint32_t kErrandLasts = 450;  // frames
constexpr std::uint32_t kSpoiled = 1500;     // frames
constexpr std::uint32_t kFlagSpoiled = 150;  // frames nobody goes alone to a flag where an enemy was
constexpr int kCapture = 25;                 // seconds until a flag is ours
constexpr int kPartyWins = 600;               // per mille of those who go for a flag that must be left of the fight there,
constexpr int kPartyLost = 300;               // and of those who are at it already
constexpr int kPoorFlag = 300;               // resources: one that pays nothing
constexpr std::uint32_t kGateRests = 20;     // frames
constexpr int kSite = 450;                   // buildings this near to the dearest of them make one site
constexpr size_t kSitesWeighed = 6;          // the sites that get a forecast
constexpr int kFewLeft = 750;                // resources: an army is not taken for less when it is to be finished
constexpr int kFinishWorth = 3000;           // per mille: what a building that keeps him in the game is worth then
constexpr int kFinishLeft = 300;             // per mille of AIPlan::attackLeft that is enough for it
constexpr int kStickiness = 2000;            // per mille: the site the host goes for against the others
constexpr int kDetour = 1250;                // per mille of the straight way
constexpr int kLongest = 150;                // seconds of razing that a plan looks ahead
constexpr int kUnknownRaze = 60;             // seconds
constexpr int kPreparation = 15;             // seconds
constexpr int kTogether = 1000;              // squads this near to the host belong to it
constexpr int kStraggler = 1800;
constexpr int kArrived = 600;
constexpr int kContact = 900;                // an enemy this near is a fight
constexpr int kHomeGuarded = 1100;
constexpr int kCore = 950;                   // around the dearest building
constexpr int kFactoryCore = 520;
constexpr int kRallyAhead = 450;
constexpr int kFallsBack = 1500;             // an army that gives something up with enemies near waits so far away
constexpr int kDefenceSeconds = 120;         // how long an attacker that nobody stops would raze
constexpr int kCell = 400;                   // of the grid of places looked at
constexpr int kMostCells = 4096;
constexpr int kMostFloor = 100000;            // resources
constexpr int kGift = 500;                    // resources: an ally gets no less at a time
constexpr int kMostPlayers = 20;             // RW 0x14: what the data gives and the slots of the game
constexpr int kFoeSpeed = 600;               // world units in 100 frames: foot soldiers, with the detours of their way
constexpr int kFarthest = 3600;              // seconds
constexpr int kErrandSquads = 3;
constexpr int kSearchSquads = 8;
constexpr std::uint32_t kSearchLasts = 1500; // frames: across the greatest maps
constexpr int kCrateWay = 1200;
constexpr int kFlagWay = 2600;
constexpr int kErrandDanger = 550;
constexpr int kCreepsDanger = 350;           // those who live there go no farther than that from their lair (SlavedUpdate GuardMaxRange, 250 for most)
constexpr int kErrandDares = 800;            // per mille of its own worth: the enemies near it that a squad on an errand risks
constexpr int kRaidLasts = 60;               // seconds one squad may need for a farm
constexpr std::uint32_t kRaidLate = 900;     // frames
constexpr std::uint32_t kRaidSpoiled = 300;  // frames
constexpr std::uint32_t kSeenLately = 900;   // frames
constexpr int kDoubts = 16;                  // the part of the enemies nobody has seen that is given up in every turn that shows his base without them
constexpr int kFarmGrows = 1500;            // per mille: what a farm of the highest level pays, against a new one
constexpr int kFarmsFrom = 400;              // how far around its base an enemy has its farms
constexpr int kFarmsTo = 1500;
constexpr std::uint32_t kFarmRises = 900;    // frames after a look at some ground until a farm can stand there again
constexpr int kGrown = 10000;                // resources earned: who has so much builds little else than soldiers from then on
constexpr int kGrownShare = 900;             // per mille
constexpr int kAtBuilding = 250;             // besides their range: enemies this near to a building of ours are those who raze it
constexpr int kLastMoment = 4;               // seconds: two ticks, and what the forecast is wrong by
constexpr int kNearlyRisen = 800;            // per mille: a building that is finished pays nothing back any more
constexpr int kMostAttacks = 6;              // places at home that get squads of their own
constexpr int kStaysFor = 10;                // seconds: a farm that falls so soon is not left for anybody
constexpr std::uint32_t kMinute = 300;       // frames; a multiple of kTickPeriod
constexpr int kOldBase = 2;                 // a place this much nearer to where he lived is searched as if it were on the way

using Squads = AIForecast::Squads;
using Own = AIBattlefield::Own;
using Foe = AIBattlefield::Foe;

int dist(int x0, int y0, int x1, int y1)
{
	return AICombatModel::dist2d(x0, y0, x1, y1);
}

// the middle of the squads around the one with the most worth near it: a straggler does not move it
void middleOf(const Squads &who, int &x, int &y)
{
	long long best = -1;
	const Own *heart = nullptr;
	for (const Own *u : who)
	{
		long long near = 0;
		for (const Own *w : who)
		{
			near += dist(u->squad.x, u->squad.y, w->squad.x, w->squad.y) <= kContact ? w->worth : 0;
		}
		if (near > best)
		{
			best = near;
			heart = u;
		}
	}
	long long sx = 0, sy = 0, n = 0;
	for (const Own *u : who)
	{
		if (heart && dist(u->squad.x, u->squad.y, heart->squad.x, heart->squad.y) <= kContact)
		{
			sx += u->squad.x;
			sy += u->squad.y;
			++n;
		}
	}
	if (n > 0)
	{
		x = (int)(sx / n);
		y = (int)(sy / n);
	}
}

const char *nameOf(AIStrategist::Task t)
{
	static const char *const names[(size_t)AIStrategist::Task::COUNT] = { "gather", "defend", "assault", "retire", "join", "fetch", "capture", "scout", "raid" };
	return names[(size_t)t];
}

const char *nameOf(AIStrategist::Band b)
{
	static const char *const names[(size_t)AIStrategist::Band::COUNT] = { "reserve", "host", "column", "errand" };
	return names[(size_t)b];
}

std::string at(int x, int y)
{
	return std::to_string(x) + "," + std::to_string(y);
}
} // namespace

// ---- a turn's reading --------------------------------------------------------------------------------------------------------------------------

// enemies who stand together at our buildings
struct AIStrategist::Attack
{
	std::vector<const AIBattlefield::Foe *> foes;
	int x = 0, y = 0; ///< the one with the most of them around it
	int worth = 0;
	bool core = false;
};

// an enemy player, as far as is known or to be expected
struct AIStrategist::Rival
{
	int player = -1;        ///< player index
	int known = 0;          ///< resources of his soldiers: those that were seen, weighted
	int farms = 0;
	bool lost = true;       ///< no building that keeps him in the game is known
	bool finishing = false; ///< see AIPlan::finish
	bool hasBase = false;   ///< where he lives
	int baseX = 0, baseY = 0;
	AIForecast::Unseen unseen;
};

struct AIStrategist::View
{
	const GameLogic &logic;
	const Player &self;
	const AIBattlefield &field;
	const AIPlan &plan;
	AIActuator &act;
	std::uint32_t now = 0;
	long long refunded = 0;

	std::vector<Rival> rivals; ///< in the order of their player indices
	int main = -1;             ///< the one the host is after, else the nearest: index into rivals
	int ownWorth = 0;    ///< resources in soldiers
	int seenWorth = 0;   ///< enemies in sight
	int knownWorth = 0;  ///< with what is remembered, weighted
	int farms = 0;       ///< ours that stand
	bool lost = false;    ///< no building that keeps an enemy in the game is known
	bool hasBase = false; ///< where the main one lives
	int baseX = 0, baseY = 0;

	Squads reserve, host, column;
	int hostX = 0, hostY = 0; ///< the host's middle
	bool hostHome = true;
	bool contact = false;     ///< the host fights

	std::vector<Attack> attacks; ///< the greatest first
	bool guarded = false; ///< every one of them has met squads enough, and the others are free
	int threat = 0;       ///< resources of enemies at our buildings
	int coreThreat = 0;   ///< of them, at the heart of the base
	int threatX = 0, threatY = 0;
	std::vector<Attack> troubles; ///< at the allies' buildings

	AIForecast forecast() const
	{
		std::vector<AIForecast::Unseen> unseen;
		for (const Rival &r : rivals)
		{
			unseen.push_back(r.unseen);
		}
		return AIForecast(logic, field, plan, std::move(unseen));
	}
	Rival *rival(int player)
	{
		const auto it = std::find_if(rivals.begin(), rivals.end(), [&](const Rival &r) { return r.player == player; });
		return it != rivals.end() ? &*it : nullptr;
	}
	const Rival *rival(int player) const { return const_cast<View *>(this)->rival(player); }
	const Rival *mainRival() const { return main >= 0 ? &rivals[(size_t)main] : nullptr; }
	// the one who lives at a place, or is taken to
	const Rival *livesAt(int x, int y) const
	{
		const auto it = std::find_if(rivals.begin(), rivals.end(), [&](const Rival &r) { return r.hasBase && dist(r.baseX, r.baseY, x, y) <= 150; });
		return it != rivals.end() ? &*it : nullptr;
	}
	const Own *find(ObjectID id) const
	{
		const auto it = std::lower_bound(field.own.begin(), field.own.end(), id, [](const Own &u, ObjectID i) { return u.squad.id < i; });
		return it != field.own.end() && it->squad.id == id ? &*it : nullptr;
	}
	// resources of enemies beside a way, weighted; armed buildings that reach it count with their price
	int dangerOn(int x0, int y0, int x1, int y1, int radius, int creepsWithin = INT_MAX) const
	{
		int sum = 0;
		for (const std::vector<AIBattlefield::Foe> *side : { &field.foes, &field.creeps })
		{
			const int within = side == &field.creeps ? std::min(radius, creepsWithin) : radius;
			for (const AIBattlefield::Foe &f : *side)
			{
				sum += AICombatModel::fromWay(f.squad.x, f.squad.y, x0, y0, x1, y1) <= within ? f.worth * AIForecast::weightOf(f, plan) / 1000 : 0;
			}
		}
		for (const AIBattlefield::Target &t : field.targets)
		{
			sum += t.armed && AICombatModel::fromWay(t.x, t.y, x0, y0, x1, y1) <= t.squad.range + 100 ? t.cost : 0;
		}
		return sum;
	}
	int dangerAt(int x, int y, int radius) const { return dangerOn(x, y, x, y, radius); }
	int dangerTo(const Own &u) const { return dangerOn(u.squad.x, u.squad.y, u.squad.x, u.squad.y, kErrandDanger, kCreepsDanger); } ///< who would come for it
	// resources: what the loss of a building of ours costs
	long long worthOf(const AIBattlefield::House &h) const
	{
		return priceOf(h.cost, h.farm, h.earning) * (h.counts ? plan.countWorth : h.farm ? plan.farmWorth : 1000) / 1000;
	}
	// and of theirs
	long long worthOf(const AIBattlefield::Target &t) const { return priceOf(t.cost, t.farm, t.earning) * (t.counts ? plan.countWorth : t.farm ? plan.farmWorth : 1000) / 1000; }
	long long priceOf(int cost, bool farm, int earning) const { return farm ? std::max<long long>(cost, (long long)cost * earning / 1000) : cost; }
};

struct AIStrategist::Site
{
	std::vector<const AIBattlefield::Target *> buildings;
	int owner = -1;           ///< player index
	const AIBattlefield::Lair *lair = nullptr;
	const AIBattlefield::Flag *flag = nullptr; ///< one squad takes it, the others see to it that it can
	bool trouble = false;     ///< enemies at an ally's buildings
	bool base = false;        ///< something of it keeps the enemy in the game
	bool unknown = false;     ///< a start position nobody has looked at
	bool again = false;       ///< one that was empty when somebody did, or razed
	int x = 0, y = 0;         ///< its dearest building
	int doorX = 0, doorY = 0; ///< the building the host comes to first
	ObjectID door = INVALID_ID;
	long long worth = 0;      ///< resources, weighed by what the buildings are for
	int walk = 0;             ///< seconds
	long long rough = 0;      ///< the order in which sites are looked at more closely
	bool current = false;     ///< the host is on it, or it lies next to what the host has razed
};

struct AIStrategist::Goal
{
	std::optional<Site> site; ///< none: nothing can be won
	int rate = 0;             ///< thousandths of a resource in a second
	long long pull = 0;       ///< the same, and more for the site it is on
	std::string why, left;    ///< for the journal: what it promises, and what the site that it is on does
};

void AIStrategist::begin(const GameLogic &logic, const Player &self, const AIBattlefield &field)
{
	m_begun = true;
	m_rallyX = field.homeX;
	m_rallyY = field.homeY;
	m_columns = std::max(1, (field.maxX - field.minX + kCell - 1) / kCell);
	const int rows = std::max(1, (field.maxY - field.minY + kCell - 1) / kCell);
	m_looked.assign((size_t)std::min(kMostCells, m_columns * rows), 0u);
	std::array<bool, LEGACY_MAX_SLOTS> ours{};
	for (int i = 0; i < logic.players().getPlayerCount(); ++i)
	{
		const Player *p = logic.players().getNthPlayer(i);
		const int start = p ? p->getMultiplayerStartIndex() : -1;
		if (start >= 0 && start < LEGACY_MAX_SLOTS && (p == &self || self.getRelationship(p) == ALLIES))
		{
			ours[(size_t)start] = true;
		}
	}
	for (int i = 0; logic.terrain() && i < LEGACY_MAX_SLOTS; ++i)
	{
		const Waypoint *wp = ours[(size_t)i] ? nullptr : logic.terrain()->findWaypointByName("Player_" + std::to_string(i + 1) + "_Start");
		if (wp)
		{
			Start s;
			s.x = SimMath::truncToInt32(wp->location.x);
			s.y = SimMath::truncToInt32(wp->location.y);
			field.clamp(s.x, s.y);
			m_starts.push_back(s);
		}
	}
}

// nobody has been there, or nobody knows any more where he lives and that place was out of sight for a while
bool AIStrategist::isOpen(const View &v, const Start &s) const
{
	return !s.seen || (v.plan.revisit > 0 && v.lost && v.now - m_looked[(size_t)cellOf(v.field, s.x, s.y)] >= (std::uint32_t)v.plan.revisit * 5);
}

int AIStrategist::cellOf(const AIBattlefield &field, int x, int y) const
{
	const int column = std::clamp((x - field.minX) / kCell, 0, m_columns - 1), row = std::max(0, (y - field.minY) / kCell);
	return std::min(m_columns * row + column, (int)m_looked.size() - 1);
}

void AIStrategist::look(View &v)
{
	for (size_t c = 0; c < m_looked.size(); ++c)
	{
		const int x = v.field.minX + ((int)c % m_columns) * kCell + kCell / 2, y = v.field.minY + ((int)c / m_columns) * kCell + kCell / 2;
		if (AIFair::isCellClear(v.logic, v.self, (float)std::min(x, v.field.maxX), (float)std::min(y, v.field.maxY)))
		{
			m_looked[c] = v.now;
		}
	}
	for (Start &s : m_starts)
	{
		s.seen = s.seen || AIFair::isCellClear(v.logic, v.self, (float)s.x, (float)s.y)
			|| std::any_of(v.field.targets.begin(), v.field.targets.end(), [&](const AIBattlefield::Target &t) { return t.counts && dist(t.x, t.y, s.x, s.y) <= kTogether; });
	}
}

// Where each of them lives: his dearest building that is known, else one of the start positions nobody has looked at, the nearest first. When those are all known,
// what he builds next stands most likely where somebody lived and nobody else does now.
void AIStrategist::findBases(View &v) const
{
	std::vector<int> dearest(v.rivals.size(), -1);
	for (const AIBattlefield::Target &t : v.field.targets)
	{
		Rival *r = t.counts ? v.rival(t.owner) : nullptr;
		int *most = r ? &dearest[(size_t)(r - v.rivals.data())] : nullptr;
		if (r && t.cost > *most)
		{
			*most = t.cost;
			r->lost = false;
			r->hasBase = true;
			r->baseX = t.x;
			r->baseY = t.y;
		}
	}
	std::vector<bool> taken(m_starts.size(), false);
	for (size_t i = 0; i < m_starts.size(); ++i)
	{
		taken[i] = v.rivals.size() > 1 && std::any_of(v.rivals.begin(), v.rivals.end(), [&](const Rival &r) { return !r.lost && dist(r.baseX, r.baseY, m_starts[i].x, m_starts[i].y) <= kTogether; });
	}
	for (Rival &r : v.rivals)
	{
		int best = -1;
		long long least = LLONG_MAX;
		for (size_t i = 0; r.lost && i < m_starts.size(); ++i)
		{
			const Start &s = m_starts[i];
			const long long looked = m_looked[(size_t)cellOf(v.field, s.x, s.y)];
			const long long cost = !s.seen ? dist(s.x, s.y, v.field.homeX, v.field.homeY) : v.plan.revisit > 0 ? kCoordBound * 4LL + looked : LLONG_MAX;
			if (!taken[i] && (cost < least || (s.seen && cost == least && cost < LLONG_MAX)))
			{
				least = cost;
				best = (int)i;
			}
		}
		if (best >= 0)
		{
			taken[(size_t)best] = true;
			r.hasBase = true;
			r.baseX = m_starts[(size_t)best].x;
			r.baseY = m_starts[(size_t)best].y;
		}
	}
	// the main one
	const Order &host = m_orders[(size_t)Band::Host];
	int nearest = INT_MAX;
	for (size_t i = 0; i < v.rivals.size(); ++i)
	{
		const Rival &r = v.rivals[i];
		const bool chosen = host.task == Task::Assault && (host.target == INVALID_ID ? r.hasBase && dist(r.baseX, r.baseY, host.x, host.y) <= kSite
				: std::any_of(v.field.targets.begin(), v.field.targets.end(), [&](const AIBattlefield::Target &t) { return t.id == host.target && t.owner == r.player; }));
		const int d = chosen ? -1 : r.hasBase ? dist(r.baseX, r.baseY, v.field.homeX, v.field.homeY) : INT_MAX - 1;
		if (d < nearest)
		{
			nearest = d;
			v.main = (int)i;
		}
	}
	if (const Rival *r = v.mainRival())
	{
		v.hasBase = r->hasBase;
		v.baseX = r->baseX;
		v.baseY = r->baseY;
	}
	v.lost = std::all_of(v.rivals.begin(), v.rivals.end(), [](const Rival &r) { return r.lost; });
}

// The farms each of them has: those that are known, and on the ground on his side that nobody has looked at lately as many more as we had at our best. Ground that
// was seen without one has none.
void AIStrategist::guessFarms(View &v) const
{
	std::vector<int> theirs(v.rivals.size(), 0), unseen(v.rivals.size(), 0);
	for (int c = 0; c < (int)m_looked.size(); ++c)
	{
		const int x = v.field.minX + (c % m_columns) * kCell + kCell / 2, y = v.field.minY + (c / m_columns) * kCell + kCell / 2;
		int nearest = dist(x, y, v.field.homeX, v.field.homeY), whose = -1;
		for (size_t i = 0; i < v.rivals.size(); ++i)
		{
			const int d = v.rivals[i].hasBase ? dist(x, y, v.rivals[i].baseX, v.rivals[i].baseY) : INT_MAX;
			if (d < nearest)
			{
				nearest = d;
				whose = (int)i;
			}
		}
		const bool mates = std::any_of(v.field.mates.begin(), v.field.mates.end(), [&](const AIBattlefield::Mate &m) { return m.hasHome && dist(x, y, m.homeX, m.homeY) <= nearest; });
		if (whose >= 0 && !mates)
		{
			++theirs[(size_t)whose];
			unseen[(size_t)whose] += m_looked[(size_t)c] == 0 || v.now - m_looked[(size_t)c] >= kFarmRises ? 1 : 0;
		}
	}
	for (size_t i = 0; i < v.rivals.size(); ++i)
	{
		Rival &r = v.rivals[i];
		const int known = (int)std::count_if(v.field.targets.begin(), v.field.targets.end(), [&](const AIBattlefield::Target &t) { return t.farm && t.owner == r.player; });
		r.farms = known + std::max(0, m_mostFarms - known) * unseen[i] / std::max(1, theirs[i]);
	}
}

// What each of them has in soldiers nobody has seen: what he put into them without what he lost and what is known. He earns what we do, but for the farms: more or
// fewer than ours.
void AIStrategist::guessSoldiers(View &v)
{
	const long long earnings = std::max(m_earned, (long long)v.self.getScoreKeeper().moneyEarned() - v.refunded - m_calledOff);
	long long mine = 0; // thousandths of a new farm
	for (const AIBattlefield::House &h : v.field.houses)
	{
		mine += h.farm && h.finished ? h.earning : 0;
	}
	// those of his that nobody saw have grown like ours; that a power is on them one has to see
	const long long usual = v.farms > 0 ? std::clamp(mine / v.farms, 1000LL, (long long)kFarmGrows) : 1000;
	const long long other = EconomyDirective::kOtherIncome * 1000LL, guard = v.plan.guardFrom;
	const long long ours = std::max(0LL, earnings - guard);
	for (Rival &r : v.rivals)
	{
		Account &his = m_accounts[r.player];
		long long farms = r.farms * usual;
		for (const AIBattlefield::Target &t : v.field.targets)
		{
			farms += t.farm && t.owner == r.player ? t.earning - usual : 0;
		}
		his.earned += (earnings - m_earned) * std::max(0LL, farms + other) / (mine + other);
		const long long theirs = std::clamp(his.earned - guard, 0LL, (long long)kGrown) * v.plan.foeShare / 1000 + std::max(0LL, his.earned - guard - kGrown) * kGrownShare / 1000;
		const long long made = (theirs * v.plan.foeEarns + ours * v.plan.foeShare / 1000 * (1000 - std::min(1000, v.plan.foeEarns))) / 1000;
		r.unseen.owner = r.player;
		r.unseen.worth = (int)std::clamp(made - his.lost - r.known, 0LL, std::max(0LL, (long long)v.plan.foeMost - r.known));
		if (r.hasBase && AIFair::isCellClear(v.logic, v.self, (float)r.baseX, (float)r.baseY))
		{
			// at home they are not, as one can see: he made fewer than was guessed, or they died where nobody saw it
			his.lost += r.unseen.worth / (v.plan.doubt > 0 ? kDoubts / 4 : kDoubts);
			r.unseen.worth /= 2;
		}
		r.finishing = v.plan.finish > 0 && !r.lost && v.ownWorth * 1000LL >= (long long)std::max(kFewLeft, r.known + r.unseen.worth) * v.plan.finish;
		r.unseen.x = r.hasBase ? r.baseX : (v.field.minX + v.field.maxX) / 2;
		r.unseen.y = r.hasBase ? r.baseY : (v.field.minY + v.field.maxY) / 2;
	}
	m_earned = earnings;
}

void AIStrategist::countEnemy(View &v)
{
	for (int i = 0; i < v.logic.players().getPlayerCount(); ++i)
	{
		const Player *p = v.logic.players().getNthPlayer(i);
		if (p && !p->isDefeated() && p->getPlayerTemplate() && p->getPlayerTemplate()->m_playableSide && v.self.getRelationship(p) == ENEMIES)
		{
			v.rivals.emplace_back().player = i;
		}
	}
	// what died in our sight is gone from the records; men a squad lost are lost as well
	std::map<ObjectID, Seen> now;
	for (const AIBattlefield::Foe &f : v.field.foes)
	{
		now[f.id] = Seen{ f.owner, f.worth };
		const int counts = f.worth * AIForecast::weightOf(f, v.plan) / 1000;
		v.seenWorth += f.visible ? f.worth : 0;
		v.knownWorth += counts;
		if (Rival *r = v.rival(f.owner))
		{
			r->known += counts;
		}
	}
	for (const auto &[id, was] : m_foeWorth)
	{
		const auto it = now.find(id);
		m_accounts[was.owner].lost += std::max(0, was.worth - (it != now.end() ? it->second.worth : 0));
	}
	m_foeWorth = std::move(now);
	for (auto it = m_accounts.begin(); it != m_accounts.end();)
	{
		it = v.rival(it->first) ? std::next(it) : m_accounts.erase(it);
	}
	for (const Own &u : v.field.own)
	{
		v.ownWorth += u.worth;
	}
	v.farms = (int)std::count_if(v.field.houses.begin(), v.field.houses.end(), [](const AIBattlefield::House &h) { return h.farm && h.finished; });
	m_mostFarms = std::max(m_mostFarms, v.farms);
	findBases(v);
	guessFarms(v);
	guessSoldiers(v);
}

// ---- who belongs where ---------------------------------------------------------------------------------------------------------------------------

void AIStrategist::callRoll(View &v)
{
	for (auto it = m_members.begin(); it != m_members.end();)
	{
		it = v.find(it->first) ? std::next(it) : m_members.erase(it);
	}
	for (const Own &u : v.field.own)
	{
		m_members.try_emplace(u.squad.id);
	}
}

void AIStrategist::enroll(View &v)
{
	auto fill = [&]() {
		v.reserve.clear();
		v.host.clear();
		v.column.clear();
		for (const auto &[id, m] : m_members)
		{
			if (m.band != Band::Errand)
			{
				(m.band == Band::Host ? v.host : m.band == Band::Column ? v.column : v.reserve).push_back(v.find(id));
			}
		}
	};
	fill();
	const Order &order = m_orders[(size_t)Band::Host];
	if (v.host.empty())
	{
		// what is there is the host from now on, a column on its way included
		for (auto &[id, m] : m_members)
		{
			m.band = m.band == Band::Errand ? m.band : Band::Host;
		}
		m_orders[(size_t)Band::Host] = Order{ Task::Gather, m_rallyX, m_rallyY, INVALID_ID, v.now };
		m_badTurns = 0;
		m_gain = 0;
		fill();
	}
	v.hostX = m_rallyX;
	v.hostY = m_rallyY;
	middleOf(v.host, v.hostX, v.hostY);
	v.hostHome = v.host.empty() || dist(v.hostX, v.hostY, m_rallyX, m_rallyY) <= kTogether + 200;
	if (v.plan.swap > 0 && order.task != Task::Assault && !v.hostHome && !camps(v) && AIForecast::worthOf(v.reserve) > 2 * AIForecast::worthOf(v.host)) // a beaten or a stuck squad is not what the army waits for
	{
		for (auto &[id, m] : m_members)
		{
			m.band = m.band == Band::Errand ? m.band : m.band == Band::Reserve ? Band::Host : Band::Reserve;
		}
		m_orders[(size_t)Band::Host] = Order{ Task::Gather, m_rallyX, m_rallyY, INVALID_ID, v.now };
		m_badTurns = 0;
		m_gain = 0;
		fill();
		middleOf(v.host, v.hostX, v.hostY);
		v.hostHome = dist(v.hostX, v.hostY, m_rallyX, m_rallyY) <= kTogether + 200;
	}
	const bool resting = (order.task == Task::Gather && !camps(v)) || order.task == Task::Defend;
	bool moved = false;
	for (auto &[id, m] : m_members)
	{
		const Own &u = *v.find(id);
		const int d = dist(u.squad.x, u.squad.y, v.hostX, v.hostY);
		Band to = m.band;
		if ((m.band == Band::Column && d <= kTogether - 300) || (m.band == Band::Reserve && ((v.hostHome && v.coreThreat == 0) || (v.threat == 0 && d <= kTogether - 300))))
		{
			to = Band::Host;
		}
		else if (m.band == Band::Column && resting)
		{
			to = Band::Reserve; // the host is at home or on its way there
		}
		else if (m.band == Band::Host && !v.hostHome && d > kStraggler && dist(u.squad.x, u.squad.y, m_rallyX, m_rallyY) < d)
		{
			to = Band::Reserve;
		}
		moved = moved || to != m.band;
		m.band = to;
	}
	if (moved)
	{
		fill();
		middleOf(v.host, v.hostX, v.hostY);
	}
	for (const AIBattlefield::Foe &f : v.field.foes)
	{
		v.contact = v.contact || (f.age <= kFresh && dist(f.squad.x, f.squad.y, v.hostX, v.hostY) <= kContact);
	}
}

// those who stand together, the greatest crowd first; the bool: at the heart of a base
std::vector<AIStrategist::Attack> AIStrategist::gathered(std::vector<std::pair<const Foe *, bool>> there)
{
	std::vector<Attack> attacks;
	while (!there.empty())
	{
		Attack a;
		int most = -1;
		for (const auto &[f, core] : there)
		{
			int around = 0;
			for (const auto &[g, coreToo] : there)
			{
				around += dist(f->squad.x, f->squad.y, g->squad.x, g->squad.y) <= kSite ? g->worth : 0;
			}
			if (around > most)
			{
				most = around;
				a.x = f->squad.x;
				a.y = f->squad.y;
			}
		}
		for (auto it = there.begin(); it != there.end();)
		{
			if (dist(it->first->squad.x, it->first->squad.y, a.x, a.y) > kSite)
			{
				++it;
				continue;
			}
			a.foes.push_back(it->first);
			a.worth += it->first->worth;
			a.core = a.core || it->second;
			it = there.erase(it);
		}
		attacks.push_back(std::move(a));
	}
	return attacks;
}

void AIStrategist::findThreat(View &v) const
{
	std::vector<std::pair<const Foe *, bool>> there; // and whether at the heart of the base
	for (const Foe &f : v.field.foes)
	{
		if (f.age > kFresh)
		{
			continue;
		}
		const int x = f.squad.x, y = f.squad.y;
		const int toHome = v.field.hasHome ? dist(x, y, v.field.homeX, v.field.homeY) : INT_MAX;
		bool near = toHome <= kHomeGuarded, core = toHome <= kCore;
		for (const AIBattlefield::House &h : v.field.houses)
		{
			const int d = dist(x, y, h.x, h.y);
			near = near || d <= v.plan.guardReach;
			core = core || (h.factory && d <= kFactoryCore);
		}
		if (near)
		{
			there.emplace_back(&f, core);
			v.threat += f.worth;
			v.coreThreat += core ? f.worth : 0;
		}
	}
	v.attacks = gathered(std::move(there));
	if (!v.attacks.empty())
	{
		v.threatX = v.attacks.front().x;
		v.threatY = v.attacks.front().y;
	}
}

// the same at the allies' buildings; what stands between theirs and ours is a threat to us first
void AIStrategist::findTroubles(View &v) const
{
	std::vector<std::pair<const Foe *, bool>> there;
	for (const Foe &f : v.field.foes)
	{
		const int x = f.squad.x, y = f.squad.y;
		const bool ours = std::any_of(v.attacks.begin(), v.attacks.end(), [&](const Attack &a) { return std::find(a.foes.begin(), a.foes.end(), &f) != a.foes.end(); });
		if (f.age <= kFresh && !ours && std::any_of(v.field.mateHouses.begin(), v.field.mateHouses.end(), [&](const AIBattlefield::House &h) { return dist(x, y, h.x, h.y) <= v.plan.guardReach; }))
		{
			there.emplace_back(&f, false);
		}
	}
	v.troubles = gathered(std::move(there));
}

// where the army waits: straight ahead of the fortress
void AIStrategist::chooseRally(View &v)
{
	if (!v.field.hasHome)
	{
		return; // where it was
	}
	int x = v.field.homeX, y = v.field.homeY;
	if (v.hasBase && v.coreThreat == 0)
	{
		const int way = std::max(1, dist(x, y, v.baseX, v.baseY)), ahead = std::min(kRallyAhead, way / 3);
		x += (int)((long long)(v.baseX - x) * ahead / way);
		y += (int)((long long)(v.baseY - y) * ahead / way);
	}
	v.field.clamp(x, y);
	m_rallyX = x;
	m_rallyY = y;
}

void AIStrategist::give(View &v, Band band, Task task, int x, int y, ObjectID target, const std::string &why)
{
	v.field.clamp(x, y);
	Order &o = m_orders[(size_t)band];
	const bool news = o.task != task || o.target != target;
	if (!news && dist(o.x, o.y, x, y) <= 150)
	{
		return; // the order in force
	}
	o = Order{ task, x, y, target, news ? v.now : o.since };
	if (m_journal && news)
	{
		const Squads &who = band == Band::Host ? v.host : band == Band::Column ? v.column : v.reserve;
		m_journal(std::to_string(v.now) + " " + nameOf(band) + " (" + std::to_string(who.size()) + ", " + std::to_string(AIForecast::worthOf(who)) + "): " + nameOf(task) + " at " + at(x, y) + (why.empty() ? "" : ": ") + why);
	}
}

void AIStrategist::send(View &v, ObjectID squad, Task task, int x, int y, ObjectID target)
{
	v.field.clamp(x, y);
	Member &m = m_members[squad];
	m.band = Band::Errand;
	m.errand = Order{ task, x, y, target, v.now };
	if (m_journal)
	{
		m_journal(std::to_string(v.now) + " " + "squad " + std::to_string(squad) + ": " + nameOf(task) + " at " + at(x, y));
	}
}

// ---- errands: one squad, one thing to do ----------------------------------------------------------------------------------------------------------

void AIStrategist::runErrands(View &v)
{
	for (auto it = m_spoiled.begin(); it != m_spoiled.end();)
	{
		it = it->second <= v.now ? m_spoiled.erase(it) : std::next(it);
	}
	const bool searching = searches(v);
	for (auto &[id, m] : m_members)
	{
		if (m.band != Band::Errand)
		{
			continue;
		}
		const Own &u = *v.find(id);
		const Order &e = m.errand;
		if (m.guards())
		{
			continue; // see guardHome
		}
		if (e.task == Task::Raid || e.task == Task::Retire)
		{
			if (!stillRaids(v, u, Order(e)))
			{
				m = Member{};
			}
			continue;
		}
		bool done = false;
		const auto flag = std::find_if(v.field.flags.begin(), v.field.flags.end(), [&](const AIBattlefield::Flag &f) { return e.task == Task::Capture && f.id == e.target; });
		const bool pays = flag != v.field.flags.end() && flag->income > 0;
		if (e.task == Task::Fetch)
		{
			done = std::none_of(v.field.prizes.begin(), v.field.prizes.end(), [&](const AIBattlefield::Prize &p) { return p.id == e.target; });
		}
		else if (e.task == Task::Capture)
		{
			done = flag == v.field.flags.end();
		}
		else
		{
			done = AIFair::isCellClear(v.logic, v.self, (float)e.x, (float)e.y) || dist(u.squad.x, u.squad.y, e.x, e.y) <= 150;
		}
		const bool seeks = searching && e.task == Task::Scout;
		const std::uint32_t lasts = kErrandLasts * (std::uint32_t)(pays ? std::max(2, 2 * v.plan.flagWay / kFlagWay) : 1); // the way to some is longer than that for slow squads
		const bool late = v.now - e.since > (seeks && reaches(v, u, e.x, e.y) ? kSearchLasts : lasts);
		const bool spies = v.plan.doubt > 0 && e.task == Task::Scout && (seeks || v.livesAt(e.x, e.y)); // what he sees there is worth more than he is
		const int danger = v.dangerTo(u);
		bool hunted = !spies && danger * 1000LL > (long long)u.worth * (pays ? v.plan.flagDares : kErrandDares);
		if (hunted && pays && v.plan.flagParty > 1)
		{
			Squads near = partyTo(v, e.target);
			near.erase(std::remove_if(near.begin(), near.end(), [&](const Own *o) { return dist(o->squad.x, o->squad.y, u.squad.x, u.squad.y) > kTogether; }), near.end());
			hunted = partyLeft(v, near, u.squad.x, u.squad.y, false) < kPartyLost;
		}
		if (!done && !late && !hunted)
		{
			continue;
		}
		if (m_journal && !done)
		{
			m_journal(std::to_string(v.now) + " squad " + std::to_string(id) + ": gives up the " + nameOf(e.task) + " at " + at(e.x, e.y) + ", " + (late ? "late" : "enemies of " + std::to_string(danger))
				+ ", " + std::to_string(dist(u.squad.x, u.squad.y, e.x, e.y)) + " to go");
		}
		if (!done && e.target != INVALID_ID)
		{
			m_spoiled[e.target] = v.now + (e.task == Task::Capture ? kFlagSpoiled : kSpoiled);
		}
		if (e.task == Task::Scout)
		{
			m_looked[(size_t)cellOf(v.field, e.x, e.y)] = v.now; // as near as anybody gets
		}
		m = Member{};
	}
}

void AIStrategist::giveErrands(View &v)
{
	int running = 0;
	std::vector<ObjectID> taken;
	for (const auto &[id, m] : m_members)
	{
		const bool counts = m.band == Band::Errand && m.errand.task != Task::Raid && m.errand.task != Task::Retire && !m.guards();
		running += counts && (m.errand.task != Task::Capture || std::find(taken.begin(), taken.end(), m.errand.target) == taken.end()) ? 1 : 0; // those who go together are one
		taken.push_back(m.band == Band::Errand ? m.errand.target : (ObjectID)INVALID_ID);
	}
	auto free = [&](ObjectID target) { return m_spoiled.count(target) == 0 && std::find(taken.begin(), taken.end(), target) == taken.end(); };
	// the nearest squad that may leave: out of a fighting army nobody does, out of a marching one only for what lies beside the way
	auto nearest = [&](int x, int y, int way, bool captures, int dares = kErrandDares) -> const Own * {
		const Own *best = nullptr;
		int least = way + 1;
		for (const Squads *band : { &v.reserve, &v.host })
		{
			const bool host = band == &v.host;
			for (const Own *u : *band)
			{
				const int d = dist(u->squad.x, u->squad.y, x, y);
				const bool alone = band->size() < 2 && (!captures || v.threat > 0); // the first squad there is takes a flag before it waits for others
				if ((host && (v.contact || alone || (!v.hostHome && d > way / 3))) || u->siege || (captures && !u->captures) || m_members[u->squad.id].band == Band::Errand)
				{
					continue;
				}
				if (d < least && v.dangerAt(x, y, kErrandDanger) * 1600LL <= (long long)u->worth * dares // to set out it wants more than to go on
					&& v.dangerTo(*u) * 1000LL <= (long long)u->worth * dares) // else it would give up at once, and nobody goes there for a while
				{
					least = d;
					best = u;
				}
			}
		}
		return best;
	};
	for (const AIBattlefield::Prize &p : v.field.prizes)
	{
		if (const Own *u = running < kErrandSquads && free(p.id) ? nearest(p.x, p.y, kCrateWay, false) : nullptr)
		{
			send(v, u->squad.id, Task::Fetch, p.x, p.y, p.id);
			++running;
		}
	}
	if (v.plan.flagParty > 1)
	{
		sendParties(v, running);
	}
	for (int pass = v.plan.flagParty > 1 ? 1 : 0; pass < 2; ++pass) // those that pay first
	{
		for (const AIBattlefield::Flag &f : v.field.flags)
		{
			if (const Own *u = running < kErrandSquads && (f.income > 0) == (pass == 0) && free(f.id) ? nearest(f.x, f.y, f.income > 0 ? v.plan.flagWay : kFlagWay, true, f.income > 0 ? v.plan.flagDares : kErrandDares) : nullptr)
			{
				send(v, u->squad.id, Task::Capture, f.x, f.y, f.id);
				taken.push_back(f.id);
				++running;
			}
		}
	}
	// which of several start positions an enemy has is worth a look; when there are no more than enemies who are not found yet, they need none
	const Rival *lost = nullptr;
	auto way = [&](const Rival &r) { return dist(r.baseX, r.baseY, v.field.homeX, v.field.homeY); };
	for (const Rival &r : v.rivals)
	{
		lost = r.lost && r.hasBase && (!lost || way(r) < way(*lost)) ? &r : lost;
	}
	const auto homeless = std::count_if(v.rivals.begin(), v.rivals.end(), [](const Rival &r) { return r.lost; });
	const auto unseen = std::count_if(m_starts.begin(), m_starts.end(), [](const Start &s) { return !s.seen; });
	if (lost && unseen > homeless && running < kErrandSquads)
	{
		if (const Own *u = nearest(lost->baseX, lost->baseY, INT_MAX - 1, false))
		{
			send(v, u->squad.id, Task::Scout, lost->baseX, lost->baseY, INVALID_ID);
		}
	}
}

Squads AIStrategist::partyTo(const View &v, ObjectID flag) const
{
	Squads all;
	for (const auto &[id, m] : m_members)
	{
		if (m.band == Band::Errand && m.errand.task == Task::Capture && m.errand.target == flag)
		{
			all.push_back(v.find(id));
		}
	}
	return all;
}

// per mille of them after a fight with the enemies and the creeps who are known to be there
int AIStrategist::partyLeft(const View &v, const Squads &who, int x, int y, bool march) const
{
	AIForecast::Question q;
	q.who = who;
	q.x = x;
	q.y = y;
	q.march = march;
	q.before = kErrandDanger / 2;
	q.rumours = 0;
	q.foesWithin = kErrandDanger;
	return v.forecast().fight(q).ownLeft;
}

// to every flag that pays the nearest squads, until they win the fight there and one of them can raise it; those on their way get help when it takes more
void AIStrategist::sendParties(View &v, int &running)
{
	for (const AIBattlefield::Flag &f : v.field.flags)
	{
		Squads party = partyTo(v, f.id);
		if (f.income <= 0 || m_spoiled.count(f.id) > 0 || (party.empty() && running >= kErrandSquads))
		{
			continue;
		}
		const size_t before = party.size();
		auto enough = [&] {
			return party.size() >= (f.hostile ? 2u : 1u) && std::any_of(party.begin(), party.end(), [](const Own *u) { return u->captures; }) && partyLeft(v, party, f.x, f.y, true) >= kPartyWins;
		};
		std::vector<std::pair<int, const Own *>> able; // the way, and who
		for (const Squads *band : { &v.reserve, &v.host })
		{
			const bool host = band == &v.host;
			for (const Own *u : *band)
			{
				const int d = dist(u->squad.x, u->squad.y, f.x, f.y);
				if (d <= v.plan.flagWay && !u->siege && m_members[u->squad.id].band != Band::Errand && !(host && (v.contact || (!v.hostHome && d > v.plan.flagWay / 3))))
				{
					able.emplace_back(d, u);
				}
			}
		}
		std::stable_sort(able.begin(), able.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
		bool wins = before > 0 && enough();
		for (size_t i = 0; !wins && i < able.size() && (int)party.size() < v.plan.flagParty; ++i)
		{
			party.push_back(able[i].second);
			wins = enough();
		}
		for (size_t i = before; wins && i < party.size(); ++i)
		{
			send(v, party[i]->squad.id, Task::Capture, f.x, f.y, f.id);
		}
		running += wins && before == 0 ? 1 : 0;
	}
}

// ---- raids: one squad burns a farm in a quarter of a minute, and an army that is after it is not at our base -----------------------------------------------

// the way of one squad to a farm of his: straight on, or by a point beside his base when those who stand on the straight way could stop it. length -1: neither is free
// the farm that is worth most for the time it takes, with nobody at it or beside the way who could stop one squad; while none is known, a look around the enemy's base
bool AIStrategist::raid(View &v, const Own &who)
{
	const int dares = (int)((long long)who.worth * v.plan.raidDares / 1000), x = who.squad.x, y = who.squad.y, pace = AIForecast::slowest({ &who });
	std::vector<const Order *> others;
	for (const auto &[id, m] : m_members)
	{
		if (id != who.squad.id && m.band == Band::Errand && m.errand.task == Task::Raid)
		{
			others.push_back(&m.errand);
		}
	}
	const AIBattlefield::Target *farm = nullptr;
	long long most = 0;
	for (const AIBattlefield::Target &t : v.field.targets)
	{
		if ((!t.farm && !t.hole) || t.armed || m_spoiled.count(t.id) != 0 || std::any_of(others.begin(), others.end(), [&](const Order *o) { return o->target == t.id; }))
		{
			continue;
		}
		const int work = v.forecast().razeSeconds({ &who.squad }, { &t.squad });
		const long long rate = v.priceOf(t.cost, t.farm, t.earning) * 1000 / ((long long)dist(x, y, t.x, t.y) * kDetour / 1000 / pace + work + kPreparation);
		if (work <= kRaidLasts && rate > most && v.dangerOn(x, y, t.x, t.y, kErrandDanger) <= dares)
		{
			most = rate;
			farm = &t;
		}
	}
	if (farm)
	{
		send(v, who.squad.id, Task::Raid, farm->x, farm->y, farm->id);
		return true;
	}
	int least = INT_MAX, toX = 0, toY = 0;
	for (int c = 0; v.hasBase && c < (int)m_looked.size(); ++c)
	{
		const int cx = v.field.minX + (c % m_columns) * kCell + kCell / 2, cy = v.field.minY + (c / m_columns) * kCell + kCell / 2;
		int toBase = INT_MAX / 4;
		for (const Rival &r : v.rivals)
		{
			toBase = r.hasBase ? std::min(toBase, dist(cx, cy, r.baseX, r.baseY)) : toBase;
		}
		const int d = dist(x, y, cx, cy) + 2 * toBase; // the nearer to his base, the more of them
		const bool lately = m_looked[(size_t)c] != 0 && v.now - m_looked[(size_t)c] < kSeenLately;
		if (lately || toBase < kFarmsFrom || toBase > kFarmsTo || d >= least || std::any_of(others.begin(), others.end(), [&](const Order *o) { return dist(o->x, o->y, cx, cy) <= 2 * kCell; })
			|| v.dangerOn(x, y, cx, cy, kErrandDanger) > dares)
		{
			continue;
		}
		least = d;
		toX = cx;
		toY = cy;
	}
	if (least < INT_MAX)
	{
		send(v, who.squad.id, Task::Raid, toX, toY, INVALID_ID);
	}
	return least < INT_MAX;
}

// false: the squad goes back to the others
bool AIStrategist::stillRaids(View &v, const Own &who, const Order &errand)
{
	const int x = who.squad.x, y = who.squad.y;
	const long long danger = v.dangerAt(x, y, kErrandDanger), dares = (long long)who.worth * v.plan.raidDares / 1000;
	const auto farm = std::find_if(v.field.targets.begin(), v.field.targets.end(), [&](const AIBattlefield::Target &t) { return t.id == errand.target; });
	const bool looks = errand.target == INVALID_ID, fallen = !looks && farm == v.field.targets.end();
	if (errand.task == Task::Retire)
	{
		return danger > 0 && dist(x, y, m_rallyX, m_rallyY) > kArrived;
	}
	const int way = looks || fallen ? 0 : dist(x, y, farm->x, farm->y);
	const bool nearlyDone = !looks && !fallen && way <= kSite && v.forecast().razeSeconds({ &who.squad }, { &farm->squad }) <= kStaysFor;
	if (danger > dares && !nearlyDone)
	{
		if (errand.target != INVALID_ID)
		{
			m_spoiled[errand.target] = v.now + kRaidSpoiled;
		}
		send(v, who.squad.id, Task::Retire, m_rallyX, m_rallyY, INVALID_ID);
		return true;
	}
	const AIUpdateInterface *ai = who.obj->getAIUpdateInterface();
	const bool late = v.now - errand.since > kRaidLate;
	const bool arrived = looks && (AIFair::isCellClear(v.logic, v.self, (float)errand.x, (float)errand.y) || dist(x, y, errand.x, errand.y) <= 150 || (v.now - errand.since > 60 && ai && ai->isIdle()));
	if (arrived || (looks && late))
	{
		m_looked[(size_t)cellOf(v.field, errand.x, errand.y)] = v.now; // as near as anybody gets
	}
	const bool guarded = !looks && !fallen && !nearlyDone && v.now % kDecide == 0 && v.dangerOn(x, y, farm->x, farm->y, kErrandDanger) > (long long)who.worth * v.plan.raidDares / 1000;
	if (!looks && (late || guarded))
	{
		m_spoiled[errand.target] = v.now + (late ? kSpoiled : kRaidSpoiled);
	}
	const bool finds = looks && v.now % kDecide == 0 && std::any_of(v.field.targets.begin(), v.field.targets.end(), [&](const AIBattlefield::Target &t) { return (t.farm || t.hole) && m_spoiled.count(t.id) == 0; });
	return arrived || fallen || late || guarded || finds ? raid(v, who) : true;
}

void AIStrategist::sendRaiders(View &v)
{
	const auto model = std::find_if(v.field.houses.begin(), v.field.houses.end(), [](const AIBattlefield::House &h) { return h.farm; }); // his farms will be much like ours
	if (!v.hasBase || v.coreThreat > 0 || model == v.field.houses.end())
	{
		return;
	}
	int out = 0, worth = 0;
	for (const auto &[id, m] : m_members)
	{
		const bool raids = m.band == Band::Errand && (m.errand.task == Task::Raid || m.errand.task == Task::Retire);
		out += raids ? 1 : 0;
		worth += raids ? v.find(id)->worth : 0;
	}
	std::vector<std::pair<long long, const Own *>> able; // how little time it needs, and who
	for (const Squads *band : { &v.reserve, &v.host })
	{
		for (const Own *u : *band)
		{
			const int work = u->siege || (band == &v.host && (v.contact || !v.hostHome)) || m_members[u->squad.id].band == Band::Errand ? AIForecast::kNever : v.forecast().razeSeconds({ &u->squad }, { &model->squad });
			if (work <= kRaidLasts)
			{
				able.emplace_back((long long)work + 2 * kFarmsTo / AIForecast::slowest({ u }), u);
			}
		}
	}
	std::stable_sort(able.begin(), able.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
	for (const auto &[time, u] : able)
	{
		if (out < v.plan.raiders && (long long)(worth + u->worth) * 1000 <= (long long)v.ownWorth * v.plan.raidShare && raid(v, *u))
		{
			++out;
			worth += u->worth;
		}
	}
}

bool AIStrategist::everythingFound(const View &v) const
{
	return std::none_of(v.field.targets.begin(), v.field.targets.end(), [](const AIBattlefield::Target &t) { return t.counts; })
		&& std::all_of(m_starts.begin(), m_starts.end(), [](const Start &s) { return s.seen; });
}

// the game goes on, so something of his still stands, and nobody knows where. A stronger army of his that is known comes first.
bool AIStrategist::searches(const View &v) const
{
	return everythingFound(v) && v.troubles.empty() && v.knownWorth * 10 <= v.ownWorth * (v.plan.doubt > 0 ? 10 : 4);
}

// whether there is a way for him at all
bool AIStrategist::reaches(const View &v, const Own &u, int x, int y) const
{
	AIUpdateInterface *ai = u.obj->getAIUpdateInterface();
	AIWorld *world = v.logic.aiWorld();
	const Coord3D to{ (float)x, (float)y, v.logic.terrain() ? v.logic.terrain()->getGroundHeight((float)x, (float)y) : 0.0f };
	return ai && world && world->mapReady() && world->pathfinder().quickDoesPathExist(ai->adapter(), u.obj->getPosition(), &to, nullptr);
}

// many squads look at the places nobody has seen, or not for the longest time
void AIStrategist::search(View &v)
{
	std::vector<int> taken;
	for (const auto &[id, m] : m_members)
	{
		if (m.band == Band::Errand && m.errand.task == Task::Scout)
		{
			taken.push_back(cellOf(v.field, m.errand.x, m.errand.y));
		}
	}
	for (const Squads *band : { &v.reserve, &v.host })
	{
		for (const Own *u : *band)
		{
			if ((int)taken.size() >= kSearchSquads || u->siege || m_members[u->squad.id].band == Band::Errand)
			{
				continue;
			}
			int best = -1;
			long long least = LLONG_MAX;
			for (int c = 0; c < (int)m_looked.size(); ++c)
			{
				const int x = v.field.minX + (c % m_columns) * kCell + kCell / 2, y = v.field.minY + (c / m_columns) * kCell + kCell / 2;
				int home = v.plan.doubt > 0 && !m_starts.empty() ? INT_MAX : 0; // what is left of him is most likely where he lived
				for (const Start &s : m_starts)
				{
					home = std::min(home, dist(s.x, s.y, x, y));
				}
				const long long cost = (long long)(m_looked[(size_t)c] / kDecide) * 1000 + dist(u->squad.x, u->squad.y, x, y) + (long long)home * kOldBase;
				if (cost < least && std::find(taken.begin(), taken.end(), c) == taken.end())
				{
					least = cost;
					best = c;
				}
			}
			if (best >= 0)
			{
				taken.push_back(best);
				send(v, u->squad.id, Task::Scout, v.field.minX + (best % m_columns) * kCell + kCell / 2, v.field.minY + (best / m_columns) * kCell + kCell / 2, INVALID_ID);
			}
		}
	}
}

// The host finds nothing to win because of soldiers nobody has seen: the cheapest squad goes and looks whether they are there
void AIStrategist::lookAtBase(View &v)
{
	const std::uint32_t looked = v.hasBase ? m_looked[(size_t)cellOf(v.field, v.baseX, v.baseY)] : v.now;
	const bool goes = std::any_of(m_members.begin(), m_members.end(), [](const auto &m) { return m.second.band == Band::Errand && m.second.errand.task == Task::Scout; });
	const Rival *his = v.mainRival();
	if (v.plan.doubt == 0 || goes || v.threat > 0 || !his || his->unseen.worth == 0 || v.now - looked < (std::uint32_t)v.plan.doubt * 5)
	{
		return;
	}
	const Own *cheapest = nullptr;
	for (const Own *u : v.host)
	{
		const bool fits = !u->siege && !u->squad.isHero && m_members[u->squad.id].band != Band::Errand;
		cheapest = fits && (!cheapest || u->worth < cheapest->worth) ? u : cheapest;
	}
	if (cheapest && v.host.size() > 1)
	{
		send(v, cheapest->squad.id, Task::Scout, v.baseX, v.baseY, INVALID_ID);
	}
}

// ---- the army -----------------------------------------------------------------------------------------------------------------------------------

std::vector<AIStrategist::Site> AIStrategist::sitesOf(const View &v, const Squads &who) const
{
	const Order &o = m_orders[(size_t)Band::Host];
	const bool stands = std::any_of(v.field.targets.begin(), v.field.targets.end(), [&](const AIBattlefield::Target &t) { return t.id == o.target; });
	const int pace = AIForecast::slowest(who);
	auto measure = [&](Site &s) {
		s.walk = (int)((long long)dist(v.hostX, v.hostY, s.doorX, s.doorY) * kDetour / 1000 / pace);
		s.rough = s.worth * 1000 / (s.walk + 3 * kPreparation);
	};
	std::vector<const AIBattlefield::Target *> rest;
	for (const AIBattlefield::Target &t : v.field.targets)
	{
		if (!t.wall && !t.gate)
		{
			rest.push_back(&t);
		}
	}
	std::stable_sort(rest.begin(), rest.end(), [&](const AIBattlefield::Target *a, const AIBattlefield::Target *b) { return v.worthOf(*a) > v.worthOf(*b); });
	std::vector<Site> sites;
	while (!rest.empty())
	{
		Site s;
		s.owner = rest.front()->owner;
		s.x = rest.front()->x;
		s.y = rest.front()->y;
		int nearest = INT_MAX;
		std::vector<const AIBattlefield::Target *> others;
		for (const AIBattlefield::Target *t : rest)
		{
			if (dist(t->x, t->y, s.x, s.y) > kSite)
			{
				others.push_back(t);
				continue;
			}
			s.buildings.push_back(t);
			s.worth += v.worthOf(*t);
			s.base = s.base || t->counts;
			const bool chosen = o.task == Task::Assault && t->id == o.target;
			const int d = chosen ? -1 : dist(t->x, t->y, v.hostX, v.hostY); // the one it goes for stays the one
			s.current = s.current || chosen;
			if (d < nearest)
			{
				nearest = d;
				s.door = t->id;
				s.doorX = t->x;
				s.doorY = t->y;
			}
		}
		rest = std::move(others);
		s.current = s.current || (o.task == Task::Assault && !stands && dist(o.x, o.y, s.x, s.y) <= 2 * kSite); // the next building of the same base
		measure(s);
		sites.push_back(std::move(s));
	}
	for (const Start &start : m_starts)
	{
		if (isOpen(v, start))
		{
			Site s;
			const Rival *his = v.livesAt(start.x, start.y);
			s.unknown = true;
			s.again = start.seen;
			s.owner = his ? his->player : -1;
			s.x = s.doorX = start.x;
			s.y = s.doorY = start.y;
			s.worth = v.plan.unknownWorth;
			s.current = o.task == Task::Assault && o.target == INVALID_ID && dist(o.x, o.y, s.x, s.y) <= kSite;
			measure(s);
			sites.push_back(std::move(s));
		}
	}
	for (const AIBattlefield::Flag &flag : v.field.flags)
	{
		Site s;
		s.flag = &flag;
		s.x = s.doorX = flag.x;
		s.y = s.doorY = flag.y;
		s.door = flag.id;
		s.worth = flag.income > 0 ? (long long)flag.income * v.plan.flagFuture / 1000 * (flag.hostile ? 2 : 1) : kPoorFlag; // his is one more for us and one less for him
		s.current = o.task == Task::Assault && o.target == flag.id;
		measure(s);
		sites.push_back(std::move(s));
	}
	for (const Attack &a : v.troubles)
	{
		Site s;
		s.trouble = true;
		s.x = s.doorX = a.x;
		s.y = s.doorY = a.y;
		s.worth = atRisk(v, a, v.field.mateHouses) * v.plan.mateWorth / 1000;
		s.current = o.task == Task::Assault && o.target == INVALID_ID && dist(o.x, o.y, s.x, s.y) <= kContact;
		measure(s);
		sites.push_back(std::move(s));
	}
	for (const AIBattlefield::Lair &lair : v.field.lairs)
	{
		if (m_spoiled.count(lair.id) == 0)
		{
			Site s;
			s.lair = &lair;
			s.x = s.doorX = lair.x;
			s.y = s.doorY = lair.y;
			s.door = lair.id;
			s.worth = v.plan.lairWorth;
			s.current = o.task == Task::Assault && o.target == lair.id;
			measure(s);
			sites.push_back(std::move(s));
		}
	}
	std::stable_sort(sites.begin(), sites.end(), [](const Site &a, const Site &b) { return a.current != b.current ? a.current : a.rough > b.rough; });
	return sites;
}

bool AIStrategist::holdsAtHome(const View &v, bool withHost) const
{
	AIForecast::Question q;
	q.who = v.reserve;
	if (withHost)
	{
		q.who.insert(q.who.end(), v.host.begin(), v.host.end());
	}
	if (q.who.empty())
	{
		return false;
	}
	q.x = v.threatX;
	q.y = v.threatY;
	q.march = false;
	q.rumours = 0;
	q.ourHouses = true;
	q.foesWithin = kStraggler;
	return v.forecast().fight(q).won();
}

// all of them against those at the heart of the base: they hold, or it costs the enemy so much more that it is worth it
bool AIStrategist::sellsDearly(const View &v) const
{
	if (v.plan.patience <= 0 || holdsAtHome(v, true))
	{
		return true;
	}
	AIForecast::Question q;
	q.who = v.reserve;
	q.who.insert(q.who.end(), v.host.begin(), v.host.end());
	q.x = v.threatX;
	q.y = v.threatY;
	q.march = false;
	q.rumours = 0;
	q.ourHouses = true;
	q.foesWithin = kStraggler;
	const AIForecast::Result r = v.forecast().fight(q);
	return r.foeLoss * 1000 >= r.ownLoss * v.plan.patience;
}

// what they would raze of these buildings if nobody came
long long AIStrategist::atRisk(const View &v, const Attack &a, const std::vector<AIBattlefield::House> &all) const
{
	AIForecast::Bodies attackers;
	for (const AIBattlefield::Foe *f : a.foes)
	{
		attackers.push_back(&f->squad);
	}
	const AIForecast ask = v.forecast();
	// one after the other, first what falls soonest for its worth: a raid that never breaks the fortress still burns the farm beside it
	using Prize = std::pair<long long, int>; // what it is worth, and the seconds it stands
	std::vector<Prize> each;
	for (const AIBattlefield::House &h : all)
	{
		if (dist(h.x, h.y, a.x, a.y) <= kContact)
		{
			each.emplace_back(v.worthOf(h), std::max(1, ask.razeSeconds(attackers, { &h.squad })));
		}
	}
	std::stable_sort(each.begin(), each.end(), [](const Prize &l, const Prize &r) { return l.first * r.second > r.first * l.second; });
	long long falls = 0;
	int left = kDefenceSeconds;
	for (const auto &[price, time] : each)
	{
		const int spent = time < AIForecast::kNever ? std::min(left, time) : 0;
		falls += price * spent / time;
		left -= spent;
	}
	return falls;
}

// Enemies at several places at home: each place gets as many of the nearest squads as beat them well, first where most is won in a second. An army that runs after one of
// them loses its farms to the others. Who is left over stays with its band.
void AIStrategist::guardHome(View &v)
{
	std::map<ObjectID, Order> before; // whom each of them was sent to meet
	for (auto &[id, m] : m_members)
	{
		if (m.guards())
		{
			before[id] = m.errand;
		}
	}
	auto placeOf = [&](const Order &o) -> const Attack * {
		const Attack *near = nullptr;
		for (const Attack &a : v.attacks)
		{
			near = dist(a.x, a.y, o.x, o.y) <= kContact && (!near || dist(a.x, a.y, o.x, o.y) < dist(near->x, near->y, o.x, o.y)) ? &a : near;
		}
		return near;
	};
	auto judge = [&]() { // with some at every place and a small raid the army may go on
		int guards = 0;
		std::vector<const Attack *> met;
		for (const auto &[id, m] : m_members)
		{
			if (m.guards())
			{
				guards += v.find(id)->worth;
				met.push_back(placeOf(m.errand));
			}
		}
		v.guarded = std::all_of(v.attacks.begin(), v.attacks.end(), [&](const Attack &a) { return std::find(met.begin(), met.end(), &a) != met.end(); })
			&& guards * 1000LL <= (long long)(guards + AIForecast::worthOf(v.reserve) + AIForecast::worthOf(v.host)) * v.plan.guardMost;
	};
	if (v.now % kDecide != 0)
	{
		for (const auto &[id, order] : before)
		{
			Member &m = m_members[id];
			const Attack *a = placeOf(order);
			if (!a)
			{
				m = Member{};
			}
			else if (order.task == Task::Defend)
			{
				m.errand.x = a->x; // it moves
				m.errand.y = a->y;
			}
		}
		judge();
		return;
	}
	for (const auto &[id, order] : before)
	{
		m_members[id] = Member{};
	}
	if (v.attacks.empty())
	{
		return;
	}
	const Order &host = m_orders[(size_t)Band::Host];
	Squads free;
	for (const auto &[id, m] : m_members)
	{
		const Own *u = v.find(id);
		if (!u->siege && (m.band == Band::Reserve || (m.band == Band::Host && v.hostHome && (v.coreThreat > 0 || host.task != Task::Assault))))
		{
			free.push_back(u);
		}
	}
	const int all = AIForecast::worthOf(free);
	std::vector<std::pair<long long, const Attack *>> places; // what is won there in a second
	for (const Attack &a : v.attacks)
	{
		int way = AIForecast::kNever;
		for (const Own *u : free)
		{
			way = std::min(way, dist(u->squad.x, u->squad.y, a.x, a.y) / AIForecast::slowest({ u }));
		}
		places.emplace_back((atRisk(v, a, v.field.houses) + (long long)a.worth * v.plan.killWorth / 1000) * 1000 / (way + kPreparation), &a);
	}
	std::stable_sort(places.begin(), places.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
	const size_t whole = free.size();
	// at home everybody can guard, and everybody could be on his way to something better
	long long elsewhere = 0;
	if (v.hostHome && host.task != Task::Assault)
	{
		Squads everybody = v.host;
		everybody.insert(everybody.end(), v.reserve.begin(), v.reserve.end());
		for (const auto &[id, order] : before)
		{
			everybody.push_back(v.find(id));
		}
		elsewhere = everybody.empty() ? 0 : bestGoal(v, everybody).rate;
	}
	auto worthIt = [&](const Attack &a, long long rate, const Squads &who) {
		const long long saved = rate * v.plan.homeWorth / 1000;
		return a.core || saved >= elsewhere * AIForecast::worthOf(who) / std::max(1, all);
	};
	auto go = [&](const Attack &a, const Squads &who) {
		if (m_journal && std::none_of(who.begin(), who.end(), [&](const Own *u) { return before.count(u->squad.id) != 0; }))
		{
			m_journal(std::to_string(v.now) + " guard (" + std::to_string(who.size()) + ", " + std::to_string(AIForecast::worthOf(who)) + " of " + std::to_string(all) + "): meets " + std::to_string(a.worth) + " of " + std::to_string(v.threat) + " at "
				+ at(a.x, a.y));
		}
		for (const Own *u : who)
		{
			const auto was = before.find(u->squad.id);
			const std::uint32_t since = was != before.end() && placeOf(was->second) == &a ? was->second.since : v.now;
			m_members[u->squad.id] = Member{ Band::Errand, Order{ Task::Defend, a.x, a.y, INVALID_ID, since } };
			free.erase(std::find(free.begin(), free.end(), u));
		}
	};
	auto togetherOf = [&](AIForecast::Question q) { // for the journal: if they went for them side by side
		q.march = true;
		const AIForecast::Result r = v.forecast().fight(q);
		std::string text = "together " + std::to_string(r.ownLeft) + " left, " + std::to_string(r.foeLeft) + " of them; ours";
		for (const Own *u : q.who)
		{
			text += " " + (u->squad.fighter.men.empty() ? std::string("?") : u->squad.fighter.men.front().tmpl->getName()) + ":" + std::to_string(u->worth) + "@" + std::to_string(dist(u->squad.x, u->squad.y, q.x, q.y));
		}
		return text;
	};
	auto whoAre = [](const Attack &a) { // for the journal
		std::string names;
		for (const Foe *f : a.foes)
		{
			const auto &men = f->squad.fighter.men;
			names += (names.empty() ? " [" : ", ") + (men.empty() || !men.front().tmpl ? std::string("?") : men.front().tmpl->getName()) + " " + std::to_string(f->squad.hp) + "/" + std::to_string(f->squad.maxHp);
		}
		return names + "]";
	};
	AIForecast::Question q;
	q.march = false;
	q.rumours = 0;
	q.ourHouses = true;
	q.foesWithin = kSite + 1;
	for (size_t i = 0; i < std::min(places.size(), (size_t)kMostAttacks) && !free.empty(); ++i)
	{
		const Attack &a = *places[i].second;
		auto seconds = [&](const Own *u) {
			const auto was = before.find(u->squad.id);
			const bool onIt = was != before.end() && placeOf(was->second) == &a;
			return std::max(0, dist(u->squad.x, u->squad.y, a.x, a.y) - u->squad.range) / AIForecast::slowest({ u }) - (onIt ? kPreparation : 0);
		};
		std::stable_sort(free.begin(), free.end(), [&](const Own *l, const Own *r) { return seconds(l) < seconds(r); });
		q.who.clear();
		q.x = a.x;
		q.y = a.y;
		int sent = 0, asked = 0;
		bool enough = false;
		AIForecast::Result r;
		for (const Own *u : free)
		{
			q.who.push_back(u);
			sent += u->worth;
			if (sent * 10 >= a.worth * 8 && (sent * 10 >= asked * 12 || q.who.size() == free.size()))
			{
				asked = sent;
				r = v.forecast().fight(q);
				if ((enough = r.won() && r.ownLeft >= v.plan.guardLeft))
				{
					break;
				}
			}
		}
		if (enough && worthIt(a, places[i].first, q.who))
		{
			go(a, q.who);
		}
		else if (m_journal)
		{
			m_journal(std::to_string(v.now) + " nobody meets " + std::to_string(a.worth) + " at " + at(a.x, a.y) + ": " + std::to_string(sent) + " of " + std::to_string(all) + (enough ? " would do" : " are not enough") + " (" + std::to_string(r.ownLeft) + " left, " + std::to_string(r.foeLeft) + " of " + std::to_string(r.met) + " of them; " + togetherOf(q) + ")" + whoAre(a) + ", the first in "
				+ std::to_string(free.empty() ? 0 : seconds(free.front())) + " s, " + std::to_string(places[i].first) + " a second there, " + std::to_string(elsewhere) + " elsewhere");
		}
	}
	if (m_journal && whole == 0)
	{
		m_journal(std::to_string(v.now) + " nobody is free to meet " + std::to_string(v.threat));
	}
	// too few for any of them: all together where it costs him the most for what it costs us
	if (free.size() == whole)
	{
		const Attack *best = nullptr;
		long long most = 0;
		for (size_t i = 0; i < std::min(places.size(), (size_t)kMostAttacks); ++i)
		{
			const Attack &a = *places[i].second;
			q.who = free;
			q.x = a.x;
			q.y = a.y;
			const AIForecast::Result r = v.forecast().fight(q);
			const long long trade = r.foeLoss - r.ownLoss * v.plan.lossWorth / 1000 + (r.won() ? atRisk(v, a, v.field.houses) : 0);
			if (trade > most && worthIt(a, places[i].first, free))
			{
				most = trade;
				best = &a;
			}
		}
		if (best)
		{
			go(*best, Squads(free));
		}
	}
	enroll(v);
	judge();
}

// where most is won in a second, if these set out from where the host is
AIStrategist::Goal AIStrategist::bestGoal(const View &v, const Squads &who) const
{
	const AIForecast ask = v.forecast();
	const std::vector<Site> sites = sitesOf(v, who);
	const int points = v.self.commandPoints().getUsage(), limit = std::max(1, v.self.commandPointLimit());
	const int need = v.plan.attackLeft * (points * 10 >= limit * 9 ? v.plan.fullEase : 1000) / 1000;
	Goal goal;
	size_t best = sites.size();
	for (size_t i = 0; i < std::min(sites.size(), kSitesWeighed); ++i)
	{
		const Site &s = sites[i];
		AIForecast::Question q;
		q.who = who;
		q.x = s.x;
		q.y = s.y;
		q.march = dist(v.hostX, v.hostY, s.x, s.y) > kContact;
		q.rumours = s.lair || s.trouble ? 0 : s.current ? v.plan.nerve : 1000;
		q.guards = s.lair ? v.plan.lairGuards : 0;
		q.foesWithin = s.lair || s.trouble ? kStraggler : 0;
		q.ourHouses = s.trouble;
		q.stronghold = s.unknown && !s.again;
		q.owner = s.owner;
		AIForecast::Result r = ask.fight(q);
		AIForecast::Bodies buildings;
		for (const AIBattlefield::Target *t : s.buildings)
		{
			buildings.push_back(&t->squad);
		}
		if (s.lair)
		{
			buildings.push_back(&s.lair->squad);
		}
		int seconds = ask.razeSeconds(AIForecast::bodies(who), buildings);
		long long there = s.worth;
		if (seconds >= AIForecast::kNever && s.buildings.size() > 1) // what nobody of them can hurt keeps them from nothing else
		{
			buildings.clear();
			for (const AIBattlefield::Target *t : s.buildings)
			{
				if (ask.razeSeconds(AIForecast::bodies(who), { &t->squad }) < AIForecast::kNever)
				{
					buildings.push_back(&t->squad);
				}
				else
				{
					there -= v.worthOf(*t);
				}
			}
			seconds = ask.razeSeconds(AIForecast::bodies(who), buildings);
		}
		const int raze = s.unknown ? kUnknownRaze : s.flag ? kCapture : s.trouble ? 1 : std::max(1, seconds * 1000 / std::max(300, r.ownLeft));
		const int razed = std::min(raze, kLongest);
		const Rival *his = v.rival(s.owner);
		const bool ends = s.base && his && his->finishing;
		const long long worth = there * (ends ? kFinishWorth : 1000) / 1000;
		const int least = need * (ends ? kFinishLeft : 1000) / 1000;
		// his army is met once, wherever it is: next to what falls it counts little, or a farm that is quick to raze would always come before a base
		const long long trade = (r.foeLoss * (s.lair ? v.plan.creepWorth : 1000) / 1000 - r.ownLoss * v.plan.lossWorth / 1000) * v.plan.killWorth / 1000;
		const long long rate = (worth * razed / raze + trade) * 1000 / (s.walk + r.seconds + razed + kPreparation);
		const bool possible = r.foeLeft <= 150 && r.ownLeft >= (s.current ? std::min(least, v.plan.retireLeft) : least) && rate > 0; // what was begun is brought to an end
		const long long pull = s.current ? rate * kStickiness / 1000 : rate;
		const std::string promise = !m_journal ? std::string() : std::string(s.trouble ? "an ally's, " : s.lair ? "lair, " : s.flag ? "flag, " : s.again ? "old base, " : s.unknown ? "unseen, " : "") + std::to_string(s.worth) + " to raze in " + std::to_string(raze)
			+ " s, " + std::to_string(r.met) + " to meet, " + std::to_string(r.ownLeft) + " left, " + std::to_string(rate) + " a second";
		if (s.current && s.door == m_orders[(size_t)Band::Host].target)
		{
			goal.left = promise + ", " + std::to_string(r.foeLeft) + " of them left";
		}
		if (possible && pull > goal.pull)
		{
			best = i;
			goal.pull = pull;
			goal.rate = (int)std::min<long long>(rate, INT_MAX);
			goal.why = promise;
		}
	}
	if (best < sites.size())
	{
		goal.site = sites[best];
	}
	return goal;
}

// what the host would save at our buildings in a second, thousandths of a resource: to be held against what it gains where it is or could go
long long AIStrategist::defenceRate(const View &v) const
{
	const int back = (int)((long long)dist(v.hostX, v.hostY, v.threatX, v.threatY) * kDetour / 1000 / AIForecast::slowest(v.host));
	long long lost = (long long)v.threat * v.plan.killWorth / 1000; // the attackers are a gain as well
	for (const Attack &a : v.attacks)
	{
		lost += atRisk(v, a, v.field.houses);
	}
	return lost * v.plan.homeWorth / (back + kDefenceSeconds / 2);
}

// `few`: so many of the host, the nearest first, beat the enemies at home together with the reserve; false: that takes more than AIPlan::guardMost of it
bool AIStrategist::enoughAtHome(const View &v, Squads &few) const
{
	Squads near = v.host;
	near.erase(std::remove_if(near.begin(), near.end(), [](const Own *u) { return u->siege; }), near.end());
	std::stable_sort(near.begin(), near.end(), [&](const Own *a, const Own *b) {
		return dist(a->squad.x, a->squad.y, v.threatX, v.threatY) < dist(b->squad.x, b->squad.y, v.threatX, v.threatY);
	});
	AIForecast::Question q;
	q.who = v.reserve;
	q.x = v.threatX;
	q.y = v.threatY;
	q.march = false;
	q.rumours = 0;
	q.ourHouses = true;
	q.foesWithin = kStraggler;
	const int all = AIForecast::worthOf(v.host);
	for (const Own *u : near)
	{
		few.push_back(u);
		q.who.push_back(u);
		if (AIForecast::worthOf(few) * 1000LL > (long long)all * v.plan.guardMost)
		{
			return false;
		}
		const AIForecast::Result r = v.forecast().fight(q);
		if (r.won() && r.ownLeft >= v.plan.guardLeft)
		{
			return true;
		}
	}
	return false;
}

// the host waits out in the field, and those from home come to it
bool AIStrategist::camps(const View &v) const
{
	const Order &o = m_orders[(size_t)Band::Host];
	return v.plan.camp > 0 && o.task == Task::Gather && dist(o.x, o.y, m_rallyX, m_rallyY) > kTogether + 200;
}

// an army in the field that has to wait does it there, for AIPlan::camp seconds: the way home and back takes minutes. False: it goes home
bool AIStrategist::makeCamp(View &v, const std::string &why)
{
	const Order &o = m_orders[(size_t)Band::Host];
	if (v.hostHome || v.plan.camp <= 0 || (o.task == Task::Gather && v.now - o.since > (std::uint32_t)(v.plan.camp * LOGICFRAMES_PER_SECOND)))
	{
		return false;
	}
	int x = o.x, y = o.y;
	if (!camps(v))
	{
		const int home = std::max(1, dist(v.hostX, v.hostY, m_rallyX, m_rallyY)), back = v.contact ? kFallsBack : 0;
		if (home - back <= kTogether + 200)
		{
			return false;
		}
		x = v.hostX + (int)((long long)(m_rallyX - v.hostX) * back / home);
		y = v.hostY + (int)((long long)(m_rallyY - v.hostY) * back / home);
	}
	give(v, Band::Host, Task::Gather, x, y, INVALID_ID, why + ", in the field");
	return true;
}

// back to those who are on their way to it, if together they are another army
bool AIStrategist::joinColumn(View &v)
{
	if (v.hostHome || AIForecast::worthOf(v.column) * 2 < AIForecast::worthOf(v.host) || v.column.empty())
	{
		return false;
	}
	int x = 0, y = 0;
	middleOf(v.column, x, y);
	give(v, Band::Host, Task::Retire, x, y, INVALID_ID, "meets those who come: " + std::to_string(AIForecast::worthOf(v.column)));
	return true;
}

void AIStrategist::commandHost(View &v)
{
	const Order o = m_orders[(size_t)Band::Host];
	if (v.host.empty())
	{
		return;
	}
	const AIForecast ask = v.forecast();
	const int toRally = dist(v.hostX, v.hostY, m_rallyX, m_rallyY);

	// a fight that is being lost
	bool lost = false;
	if (v.contact && toRally > kHomeGuarded && o.task != Task::Retire)
	{
		AIForecast::Question q;
		q.who = v.host;
		q.x = v.hostX;
		q.y = v.hostY;
		q.march = false;
		q.rumours = 0;
		q.ourHouses = true;
		q.foesWithin = kStraggler;
		const AIForecast::Result r = ask.fight(q);
		lost = r.foeLeft > 300 && r.ownLeft < v.plan.retireLeft && (long long)r.ownLoss * 2 > r.foeLoss * 3LL;
	}
	m_badTurns = lost ? std::min(m_badTurns + 1, 100) : 0;
	if (m_badTurns >= 2 || (o.task == Task::Retire && toRally > kArrived))
	{
		m_gain = 0;
		give(v, Band::Host, Task::Retire, m_rallyX, m_rallyY, INVALID_ID, "the fight is lost");
		return;
	}

	// the enemy at home: a raid is for a few, the rest goes on
	long long defence = 0; // for buildings outside the base: the host saves them when nothing better is to be had
	auto defend = [&]() {
		m_gain = 0;
		if (v.coreThreat > 0 ? sellsDearly(v) : holdsAtHome(v, true))
		{
			give(v, Band::Host, Task::Defend, v.threatX, v.threatY, INVALID_ID, std::to_string(v.threat));
		}
		else
		{
			give(v, Band::Host, Task::Gather, v.field.homeX, v.field.homeY, INVALID_ID, "too many of them: " + std::to_string(v.threat));
		}
	};
	if (v.threat > 0 && !v.guarded && ((v.hostHome && o.task != Task::Assault) || o.task == Task::Defend || (!holdsAtHome(v, false) && defenceRate(v) > m_gain)))
	{
		if (v.coreThreat == 0)
		{
			if (v.now % kDecide != 0 && o.task == Task::Defend)
			{
				defend();
				return;
			}
			defence = std::max(1LL, defenceRate(v));
		}
		else if (Squads few; !enoughAtHome(v, few))
		{
			defend();
			return;
		}
		else
		{
			for (const Own *u : few)
			{
				m_members[u->squad.id].band = Band::Reserve;
				v.reserve.push_back(u);
				v.host.erase(std::find(v.host.begin(), v.host.end(), u));
			}
		}
	}

	// where to
	const bool onIt = o.task == Task::Assault;
	const bool fallen = onIt && o.target != INVALID_ID && std::none_of(v.field.targets.begin(), v.field.targets.end(), [&](const AIBattlefield::Target &t) { return t.id == o.target; })
		&& std::none_of(v.field.lairs.begin(), v.field.lairs.end(), [&](const AIBattlefield::Lair &l) { return l.id == o.target; })
		&& std::none_of(v.field.flags.begin(), v.field.flags.end(), [&](const AIBattlefield::Flag &f) { return f.id == o.target; });
	const bool found = onIt && o.target == INVALID_ID && std::any_of(m_starts.begin(), m_starts.end(), [&](const Start &s) { return !isOpen(v, s) && dist(s.x, s.y, o.x, o.y) <= kSite; });
	if (v.now % kDecide != 0 && !fallen && !found && (onIt || o.task == Task::Gather))
	{
		return;
	}
	const bool atWork = onIt && dist(v.hostX, v.hostY, o.x, o.y) <= kContact;
	long long others = 0; // those it has to wait for before it goes anywhere
	if (v.plan.mass > 0 && !v.contact && !(atWork && !fallen))
	{
		others = AIForecast::worthOf(v.column);
		if (v.hostHome || v.plan.camp <= 0) // to set out it wants more than to go on
		{
			others += AIForecast::worthOf(v.reserve);
			for (const auto &[id, m] : m_members)
			{
				others += m.guards() ? v.find(id)->worth : 0;
			}
		}
		const long long here = AIForecast::worthOf(v.host);
		others = here * 1000 < (here + others) * v.plan.mass ? others : 0;
	}
	auto wait = [&]() {
		m_gain = 0;
		if (defence > 0)
		{
			defend();
		}
		else if (!makeCamp(v, "waits for " + std::to_string(others)) && !joinColumn(v))
		{
			give(v, Band::Host, Task::Gather, m_rallyX, m_rallyY, INVALID_ID, "waits for " + std::to_string(others));
		}
	};
	if (others > 0)
	{
		wait();
		return;
	}
	const Goal goal = bestGoal(v, v.host);
	const std::optional<Site> &best = goal.site;
	const long long most = goal.pull;
	if (defence > 0 && most < defence)
	{
		defend();
		return;
	}
	if (best)
	{
		m_gain = goal.rate;
		const bool turns = onIt && !fallen && !found && best->door != o.target;
		give(v, Band::Host, Task::Assault, best->doorX, best->doorY, best->door, goal.why + (turns ? "; leaves " + goal.left : std::string()));
		return;
	}
	if (onIt && !fallen && !found && v.now - o.since < kStay)
	{
		return; // on second thoughts; a lost fight is seen above
	}
	m_gain = 0;
	if (v.plan.revisit > 0 && v.lost && v.hasBase && v.threat == 0 && dist(v.hostX, v.hostY, v.baseX, v.baseY) <= kContact)
	{
		give(v, Band::Host, Task::Gather, v.baseX, v.baseY, INVALID_ID, "stays where he lived");
		return;
	}
	const std::string why = "nothing to win" + (onIt && !fallen && !found ? "; leaves " + goal.left : std::string());
	if (!makeCamp(v, why))
	{
		give(v, Band::Host, Task::Gather, m_rallyX, m_rallyY, INVALID_ID, why);
	}
	lookAtBase(v);
}

void AIStrategist::commandReserve(View &v)
{
	if (v.threat > 0 && (v.coreThreat > 0 ? sellsDearly(v) : holdsAtHome(v, false)))
	{
		give(v, Band::Reserve, Task::Defend, v.threatX, v.threatY, INVALID_ID, std::to_string(v.threat));
	}
	else
	{
		give(v, Band::Reserve, Task::Gather, v.threat > 0 ? v.field.homeX : m_rallyX, v.threat > 0 ? v.field.homeY : m_rallyY, INVALID_ID, "");
	}
	const bool wanted = (m_orders[(size_t)Band::Host].task == Task::Assault || camps(v)) && !v.hostHome;
	if (v.column.empty() && wanted && v.threat == 0 && AIForecast::worthOf(v.reserve) >= std::max(v.plan.columnWorth, AIForecast::worthOf(v.host) / 4))
	{
		for (const Own *u : v.reserve)
		{
			m_members[u->squad.id].band = Band::Column;
		}
		v.column = std::move(v.reserve);
		v.reserve.clear();
	}
	if (v.column.empty())
	{
		return;
	}
	int x = 0, y = 0;
	middleOf(v.column, x, y);
	if (std::any_of(v.field.foes.begin(), v.field.foes.end(), [&](const AIBattlefield::Foe &f) { return f.age <= kFresh && dist(f.squad.x, f.squad.y, x, y) <= kContact; }))
	{
		AIForecast::Question q;
		q.who = v.column;
		q.x = x;
		q.y = y;
		q.march = false;
		q.rumours = 0;
		q.foesWithin = kStraggler;
		const AIForecast::Result r = v.forecast().fight(q);
		if (r.foeLeft > 300 && r.ownLeft < v.plan.retireLeft)
		{
			for (const Own *u : v.column)
			{
				m_members[u->squad.id].band = Band::Reserve; // back to where it came from
			}
			v.column.clear();
			return;
		}
	}
	give(v, Band::Column, Task::Join, v.hostX, v.hostY, INVALID_ID, "");
}

// once a minute: what everybody is at
void AIStrategist::noteBands(const View &v) const
{
	std::map<std::string, int> worth;
	for (const auto &[id, m] : m_members)
	{
		const Own *u = v.find(id);
		const bool far = m.band == Band::Host && dist(u->squad.x, u->squad.y, v.hostX, v.hostY) > kTogether;
		worth[m.band == Band::Errand ? nameOf(m.errand.task) : far ? "host far" : nameOf(m.band)] += u->worth;
	}
	std::string text = std::to_string(v.now) + " bands of " + std::to_string(v.ownWorth) + ":";
	for (const auto &[what, sum] : worth)
	{
		text += " " + what + " " + std::to_string(sum) + ",";
	}
	for (const Rival &r : v.rivals)
	{
		text += (v.rivals.size() > 1 ? " [" + std::to_string(r.player) + (r.lost ? "?" : "") + "]" : std::string()) + " his farms " + std::to_string(r.farms) + ", his " + std::to_string(r.known) + " known " + std::to_string(r.unseen.worth) + " guessed";
	}
	m_journal(text);
}

// ---- what the others want to know ------------------------------------------------------------------------------------------------------------------

void AIStrategist::tellEconomy(View &v)
{
	int siege = 0;
	for (const Own &u : v.field.own)
	{
		siege += u.siege ? 1 : 0;
	}
	m_economy.underAttack = v.threat > 0;
	m_economy.emergencyDefense = (v.coreThreat >= 400 && v.coreThreat * 100 >= v.ownWorth * 45) || (v.coreThreat >= 1200 && v.ownWorth < 3000)
		|| (v.seenWorth >= 700 && v.seenWorth * 100 > v.ownWorth * 135 && v.ownWorth < 2200);
	// who can be here when: everybody whose place is known by his way, those nobody has seen from their base
	m_economy.foes = {};
	m_economy.enemies = (int)v.rivals.size();
	m_economy.foeFarms = 0;
	auto wayOf = [&](const Rival &r) { return r.hasBase && v.field.hasHome ? std::min(dist(r.baseX, r.baseY, v.field.homeX, v.field.homeY) * 20 / kFoeSpeed, kFarthest) : 0; };
	m_economy.foeWay = v.rivals.empty() ? 0 : kFarthest;
	for (const Rival &r : v.rivals)
	{
		m_economy.foeFarms += r.farms;
		m_economy.foeWay = std::min(m_economy.foeWay, wayOf(r));
	}
	std::map<int, std::array<int, EconomyDirective::kWaves>> waves; // by player
	auto expect = [&](int player, int worth, int seconds) {
		for (int i = std::min(seconds / EconomyDirective::kWaveSeconds, EconomyDirective::kWaves - 1); i < EconomyDirective::kWaves; ++i)
		{
			int &there = waves[player][(size_t)i];
			there = std::min(there + worth, kMostFloor);
		}
	};
	for (const AIBattlefield::Foe &f : v.field.foes)
	{
		const int way = v.field.hasHome ? dist(f.squad.x, f.squad.y, v.field.homeX, v.field.homeY) : 0;
		expect(f.owner, (int)((long long)f.worth * AIForecast::weightOf(f, v.plan) / 1000), way * 20 / std::max(kFoeSpeed / 2, f.squad.speed));
	}
	for (const Rival &r : v.rivals)
	{
		expect(r.player, std::min(r.unseen.worth, kMostFloor), wayOf(r));
	}
	for (size_t i = 0; i < m_economy.foes.size(); ++i)
	{
		long long all = 0, most = 0;
		for (const auto &[player, his] : waves)
		{
			all += his[i];
			most = std::max<long long>(most, his[i]);
		}
		m_economy.foes[i] = (int)std::min<long long>(most + (all - most) * v.plan.crowd / 1000, kMostFloor);
	}
	// flags that pay and wait for a squad we do not have yet
	m_economy.prizes = {};
	std::vector<int> prizes;
	for (const AIBattlefield::Flag &f : v.field.flags)
	{
		if (f.income > 0 && dist(f.x, f.y, v.field.homeX, v.field.homeY) <= kFlagWay)
		{
			prizes.push_back(std::min(f.income, kMostFloor));
		}
	}
	std::sort(prizes.begin(), prizes.end(), std::greater<int>());
	for (size_t i = v.field.own.size(), n = 0; i < prizes.size() && n < m_economy.prizes.size(); ++i, ++n)
	{
		m_economy.prizes[n] = prizes[i];
	}
	const bool walls = std::any_of(v.field.targets.begin(), v.field.targets.end(), [](const AIBattlefield::Target &t) { return t.wall || t.gate; });
	const int points = v.self.commandPoints().getUsage(), limit = std::max(1, v.self.commandPointLimit());
	const bool strong = v.ownWorth >= 1600 || points * 100 >= limit * 55;
	m_economy.structureShareBoost = siege >= (walls ? 3 : 2)  ? -200
		: walls												  ? 250
		: m_orders[(size_t)Band::Host].task == Task::Assault ? 220
		: strong || v.now >= 1500							  ? 150
															  : 0;
}

// An army that is as large as it may be needs no more money: the ally with the fewest soldiers gets what is over
void AIStrategist::shareMoney(View &v)
{
	const int money = (int)v.self.getMoney()->countMoney(), limit = v.self.commandPointLimit();
	if (v.plan.tribute <= 0 || v.field.mates.empty() || money < v.plan.tribute + kGift || v.self.commandPoints().getUsage() * 10 < limit * 9 || limit < v.self.commandPoints().getCap())
	{
		return;
	}
	const AIBattlefield::Mate *poorest = nullptr;
	long long least = LLONG_MAX;
	for (const AIBattlefield::Mate &m : v.field.mates)
	{
		long long worth = 0;
		for (const Own &u : v.field.friends)
		{
			worth += u.obj->getControllingPlayer() == v.logic.players().getNthPlayer(m.player) ? u.worth : 0;
		}
		if (worth < least)
		{
			least = worth;
			poorest = &m;
		}
	}
	const AIActuator::Result r = v.act.tribute(poorest->player, money - v.plan.tribute);
	if (m_journal)
	{
		m_journal(std::to_string(v.now) + " gives " + std::to_string(money - v.plan.tribute) + " to player " + std::to_string(poorest->player) + ": " + AIActuator::name(r));
	}
}

void AIStrategist::tellSpells(View &v)
{
	m_spells = SpellTargets{};
	m_spells.hasRally = v.field.hasHome;
	m_spells.rallyX = m_rallyX;
	m_spells.rallyY = m_rallyY;
	m_spells.hasEnemyBase = v.hasBase;
	m_spells.enemyBaseX = v.baseX;
	m_spells.enemyBaseY = v.baseY;
	m_spells.pushing = m_orders[(size_t)Band::Host].task == Task::Assault;
	if (v.hasBase && !AIFair::isCellClear(v.logic, v.self, (float)v.baseX, (float)v.baseY))
	{
		m_spells.hasScoutSpot = true;
		m_spells.scoutX = v.baseX;
		m_spells.scoutY = v.baseY;
	}
}

// Who calls off an unfinished building gets its whole price back, whatever is left of it (MSG_DOZER_CANCEL_CONSTRUCT, RW 0x77B1A0); what a finished one is sold for falls with
// its health. Until the last moment it keeps the enemies busy.
void AIStrategist::callOff(View &v)
{
	if (v.plan.callOff <= 0)
	{
		return;
	}
	const AIForecast ask = v.forecast();
	for (const AIBattlefield::House &h : v.field.houses)
	{
		if (h.finished || h.refund <= 0)
		{
			continue;
		}
		AIForecast::Bodies razers;
		for (const Foe &f : v.field.foes)
		{
			if (f.visible && dist(f.squad.x, f.squad.y, h.x, h.y) <= f.squad.range + kAtBuilding)
			{
				razers.push_back(&f.squad);
			}
		}
		if (razers.empty())
		{
			continue;
		}
		AICombatModel::Squad whole = h.squad;
		whole.hp = whole.maxHp;
		const int left = ask.razeSeconds(razers, { &h.squad }) - AIForecast::kBetweenBuildings, falls = ask.razeSeconds(razers, { &whole }) - AIForecast::kBetweenBuildings;
		if (falls > v.plan.callOff || (left > kLastMoment && h.risen < kNearlyRisen))
		{
			continue;
		}
		AIForecast::Question q;
		q.x = h.x;
		q.y = h.y;
		q.march = false;
		q.rumours = 0;
		q.ourHouses = true;
		q.foesWithin = kSite + 1;
		for (const Own &u : v.field.own)
		{
			if (std::max(0, dist(u.squad.x, u.squad.y, h.x, h.y) - u.squad.range) / AIForecast::slowest({ &u }) < std::max(1, left))
			{
				q.who.push_back(&u);
			}
		}
		if ((!q.who.empty() && ask.fight(q).won()) || v.act.cancelConstruction(h.id) != AIActuator::Result::Sent)
		{
			continue;
		}
		m_calledOff += h.refund;
		if (m_journal)
		{
			m_journal(std::to_string(v.now) + " calls off what rises at " + at(h.x, h.y) + ": " + std::to_string(h.refund) + " come back, " + std::to_string(h.risen / 10) + " % built, it would fall in " + std::to_string(left) + " s");
		}
	}
}

// the own gates stand open, but not in the face of an enemy
void AIStrategist::workGates(View &v)
{
	if (m_gateFrame > 0 && v.now < m_gateFrame + kGateRests)
	{
		return;
	}
	const bool siege = v.coreThreat * 2 > v.ownWorth;
	for (const AIBattlefield::House &h : v.field.houses)
	{
		const Object *o = v.logic.findObjectByID(h.id);
		const GateOpenAndCloseBehavior *gate = o && h.finished ? GateOpenAndCloseBehavior::findGate(*o) : nullptr;
		if (!gate)
		{
			continue;
		}
		const bool faced = std::any_of(v.field.foes.begin(), v.field.foes.end(), [&](const AIBattlefield::Foe &f) { return f.visible && dist(f.squad.x, f.squad.y, h.x, h.y) <= 320; });
		const bool open = !siege && !faced;
		if (gate->isOpen() == open)
		{
			continue;
		}
		for (const AIActuator::Button &b : v.act.buttons(h.id))
		{
			const int command = b.button ? b.button->m_command : -1;
			const bool pressable = b.state == ButtonState::Enabled || b.state == ButtonState::Active; // an open gate's button is Active
			if (pressable && (command == GUI_COMMAND_TOGGLE_GATE || command == (open ? GUI_COMMAND_OPEN_GATE : GUI_COMMAND_CLOSE_GATE)))
			{
				if (v.act.press({ h.id }, b.slot) == AIActuator::Result::Sent)
				{
					m_gateFrame = v.now;
				}
				break;
			}
		}
	}
}

// units that call men of their own with an upgrade button; free ones at once, others while there is money to spare. Those that turn into a battalion: AIArmyPlanner::calls
void AIStrategist::callBattalions(View &v) const
{
	for (const Own &u : v.field.own)
	{
		const Object &o = *u.obj;
		std::vector<std::string> calls; // the upgrades that call them
		const auto &modules = o.getTemplate()->getFinalOverride()->behaviorModules().nuggets();
		auto called = [&](const std::vector<std::string> &by) { calls.insert(calls.end(), by.begin(), by.end()); };
		for (const ThingTemplate::Nugget &n : modules)
		{
			if (const auto *creates = dynamic_cast<const ObjectCreationUpgradeModuleData *>(n.data.get()))
			{
				if (!creates->m_thingToSpawn.empty() || !creates->m_upgradeObject.empty())
				{
					called(creates->m_triggeredBy);
				}
			}
			else if (const auto *replaces = dynamic_cast<const ReplaceSelfUpgradeModuleData *>(n.data.get()))
			{
				if (!replaces->m_pieces.empty())
				{
					called(replaces->m_triggeredBy);
				}
			}
			else if (const auto *spawns = dynamic_cast<const SpawnBehaviorModuleData *>(n.data.get()))
			{
				if (!spawns->m_spawnTemplateNames.empty())
				{
					called(spawns->m_triggeredBy);
				}
			}
		}
		if (calls.empty())
		{
			continue;
		}
		std::vector<std::pair<int, int>> offers; // price, slot
		for (const AIActuator::Button &b : v.act.buttons(u.squad.id))
		{
			const bool pressable = b.button && (b.state == ButtonState::Enabled || b.state == ButtonState::Active) && b.button->m_command == GUI_COMMAND_OBJECT_UPGRADE;
			if (pressable && std::find(calls.begin(), calls.end(), b.button->m_upgradeName) != calls.end())
			{
				const UpgradeTemplate *up = TheUpgradeCenter ? TheUpgradeCenter->findUpgrade(b.button->m_upgradeName) : nullptr;
				offers.emplace_back(up ? std::max(0, up->calcCostToBuild(&v.self, &o)) : 0, b.slot);
			}
		}
		const int money = (int)v.self.getMoney()->countMoney();
		const int cheapest = offers.empty() ? 0 : std::min_element(offers.begin(), offers.end())->first;
		std::vector<int> slots;
		for (const auto &[price, slot] : offers)
		{
			if (price == 0 || (money >= price + 350 && (cheapest > 0 || money >= 750)) || (price == cheapest && price <= 150 && money >= price + 150))
			{
				slots.push_back(slot);
			}
		}
		if (!slots.empty())
		{
			v.act.press({ u.squad.id }, slots[(size_t)u.squad.id % slots.size()]);
		}
	}
}

// ---- the turn --------------------------------------------------------------------------------------------------------------------------------------

void AIStrategist::think(const GameLogic &logic, const Player &self, const AIBattlefield &field, const AIPlan &plan, AIActuator &act, long long refunded)
{
	View v{ logic, self, field, plan, act };
	v.now = logic.getFrame();
	v.refunded = refunded;
	if (v.now % kTickPeriod != 0)
	{
		return;
	}
	if (!m_begun)
	{
		begin(logic, self, field);
	}
	look(v);
	countEnemy(v);
	findThreat(v);
	findTroubles(v);
	chooseRally(v);
	callRoll(v);
	runErrands(v);
	enroll(v);
	guardHome(v);
	if (v.now % kDecide == 0 && v.threat == 0)
	{
		if (searches(v))
		{
			search(v);
		}
		else if (!everythingFound(v))
		{
			giveErrands(v);
		}
		enroll(v);
	}
	if (v.now % kDecide == 0)
	{
		sendRaiders(v);
		enroll(v);
		shareMoney(v);
	}
	commandHost(v);
	commandReserve(v);
	if (m_journal && v.now % kMinute == 0)
	{
		noteBands(v);
	}
	tellEconomy(v);
	tellSpells(v);
	workGates(v);
	callOff(v);
	callBattalions(v);
}

// ---- state -----------------------------------------------------------------------------------------------------------------------------------------

void AIStrategist::crc(StateHasher &h) const
{
	auto order = [&h](const Order &o) {
		h.addI32((int)o.task);
		h.addI32(o.x);
		h.addI32(o.y);
		h.addU32(o.target);
		h.addU32(o.since);
	};
	h.addU32((std::uint32_t)m_members.size());
	for (const auto &[id, m] : m_members)
	{
		h.addU32(id);
		h.addI32((int)m.band);
		order(m.errand);
	}
	for (const Order &o : m_orders)
	{
		order(o);
	}
	h.addI32(m_rallyX);
	h.addI32(m_rallyY);
	h.addBool(m_begun);
	h.addU32((std::uint32_t)m_starts.size());
	for (const Start &s : m_starts)
	{
		h.addI32(s.x);
		h.addI32(s.y);
		h.addBool(s.seen);
	}
	h.addI32(m_columns);
	h.addU32((std::uint32_t)m_looked.size());
	for (std::uint32_t frame : m_looked)
	{
		h.addU32(frame);
	}
	h.addU32((std::uint32_t)m_foeWorth.size());
	for (const auto &[id, seen] : m_foeWorth)
	{
		h.addU32(id);
		h.addI32(seen.owner);
		h.addI32(seen.worth);
	}
	h.addU32((std::uint32_t)m_accounts.size());
	for (const auto &[player, his] : m_accounts)
	{
		h.addI32(player);
		h.addU64((std::uint64_t)his.earned);
		h.addU64((std::uint64_t)his.lost);
	}
	h.addU64((std::uint64_t)m_earned);
	h.addU64((std::uint64_t)m_calledOff);
	h.addI32(m_mostFarms);
	h.addU32((std::uint32_t)m_spoiled.size());
	for (const auto &[id, until] : m_spoiled)
	{
		h.addU32(id);
		h.addU32(until);
	}
	h.addI32(m_badTurns);
	h.addI32(m_gain);
	h.addU32(m_gateFrame);
	h.addBool(m_economy.underAttack);
	h.addBool(m_economy.emergencyDefense);
	for (int worth : m_economy.foes)
	{
		h.addI32(worth);
	}
	for (int income : m_economy.prizes)
	{
		h.addI32(income);
	}
	h.addI32(m_economy.foeWay);
	h.addI32(m_economy.enemies);
	h.addI32(m_economy.foeFarms);
	h.addI32(m_economy.structureShareBoost);
	h.addBool(m_spells.hasScoutSpot);
	h.addBool(m_spells.hasEnemyBase);
	h.addBool(m_spells.hasRally);
	h.addBool(m_spells.pushing);
	for (int c : { m_spells.scoutX, m_spells.scoutY, m_spells.enemyBaseX, m_spells.enemyBaseY, m_spells.rallyX, m_spells.rallyY })
	{
		h.addI32(c);
	}
}

void AIStrategist::xfer(Xfer &x)
{
	auto number = [&x](int &n, long long lo, long long hi, const char *what) {
		std::int32_t v = n;
		x.xferInt(&v);
		AIXfer::inRange(v, lo, hi, what);
		n = v;
	};
	auto place = [&](int &px, int &py) {
		number(px, -kCoordBound, kCoordBound, "commander: strategist place x");
		number(py, -kCoordBound, kCoordBound, "commander: strategist place y");
	};
	auto order = [&](Order &o) {
		AIXfer::enumIn(x, o.task, 0, (int)Task::COUNT - 1, "commander: strategist task");
		place(o.x, o.y);
		AIXfer::objectId(x, o.target, "commander: strategist target");
		x.xferUnsignedInt(&o.since);
	};
	AIXfer::map(x, m_members, 28, [&](ObjectID &id, Member &m) {
		AIXfer::objectId(x, id, "commander: strategist squad");
		AIXfer::enumIn(x, m.band, 0, (int)Band::COUNT - 1, "commander: strategist band");
		order(m.errand);
	});
	for (Order &o : m_orders)
	{
		order(o);
	}
	place(m_rallyX, m_rallyY);
	x.xferBool(&m_begun);
	x.xferVectorSize(m_starts, 9);
	for (Start &s : m_starts)
	{
		place(s.x, s.y);
		x.xferBool(&s.seen);
	}
	number(m_columns, 0, kMostCells, "commander: strategist columns");
	AIXfer::ids(x, m_looked);
	AIXfer::inRange((long long)m_looked.size(), m_begun ? 1 : 0, m_begun ? kMostCells : 0, "commander: strategist cells");
	AIXfer::inRange(m_columns, m_begun ? 1 : 0, kMostCells, "commander: strategist columns of a grid");
	AIXfer::map(x, m_foeWorth, 12, [&](ObjectID &id, Seen &seen) {
		AIXfer::objectId(x, id, "commander: strategist enemy");
		number(seen.owner, 0, kMostPlayers - 1, "commander: strategist enemy's player");
		number(seen.worth, 0, INT_MAX, "commander: strategist enemy's worth");
	});
	auto resources = [&x](long long &n, const char *what) {
		std::int64_t v = n;
		x.xferInt64(&v);
		AIXfer::inRange(v, 0, 1000000000000LL, what);
		n = v;
	};
	AIXfer::map(x, m_accounts, 20, [&](int &player, Account &his) {
		number(player, 0, kMostPlayers - 1, "commander: strategist account's player");
		resources(his.earned, "commander: strategist enemy's earnings");
		resources(his.lost, "commander: strategist enemy's losses");
	});
	resources(m_earned, "commander: strategist earnings");
	resources(m_calledOff, "commander: strategist prices that came back");
	number(m_mostFarms, 0, INT_MAX, "commander: strategist farms");
	AIXfer::map(x, m_spoiled, 8, [&](ObjectID &id, std::uint32_t &until) {
		AIXfer::objectId(x, id, "commander: strategist spoiled errand");
		x.xferUnsignedInt(&until);
	});
	number(m_badTurns, 0, 100, "commander: strategist bad turns");
	number(m_gain, 0, INT_MAX, "commander: strategist gain");
	x.xferUnsignedInt(&m_gateFrame);
	x.xferBool(&m_economy.underAttack);
	x.xferBool(&m_economy.emergencyDefense);
	for (int &worth : m_economy.foes)
	{
		number(worth, 0, kMostFloor, "commander: strategist enemies on their way");
	}
	for (int &income : m_economy.prizes)
	{
		number(income, 0, kMostFloor, "commander: strategist flags that pay");
	}
	number(m_economy.foeWay, 0, kFarthest, "commander: strategist enemies' way");
	number(m_economy.enemies, 0, LEGACY_MAX_SLOTS, "commander: strategist enemies");
	number(m_economy.foeFarms, 0, INT_MAX, "commander: strategist enemies' farms");
	number(m_economy.structureShareBoost, -1000, 1000, "commander: strategist structure share");
	x.xferBool(&m_spells.hasScoutSpot);
	x.xferBool(&m_spells.hasEnemyBase);
	x.xferBool(&m_spells.hasRally);
	x.xferBool(&m_spells.pushing);
	place(m_spells.scoutX, m_spells.scoutY);
	place(m_spells.enemyBaseX, m_spells.enemyBaseY);
	place(m_spells.rallyX, m_spells.rallyY);
}
