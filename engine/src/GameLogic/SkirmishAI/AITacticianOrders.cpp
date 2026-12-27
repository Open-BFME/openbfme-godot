// OpenBFME. GPL-3.0. See AITactician.h (Commander v2, phase 4; not a port): how the bands of the strategist walk, fight and raze.

#include "GameLogic/SkirmishAI/AITactician.h"

#include "Common/Player.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Economy.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SkirmishAI/AIActuator.h"
#include "GameLogic/SkirmishAI/AIKnowledge.h"
#include "GameLogic/SkirmishAI/AIPlan.h"

#include <algorithm>
#include <array>
#include <climits>
#include <iterator>

namespace
{
constexpr std::uint32_t kStillThere = 125; // frames an enemy who left sight is fought where he was
constexpr int kReachOnTheMarch = 650;      // enemies this near stop a marching band
constexpr int kReachOfColumn = 500;        // reinforcements have somewhere to be
constexpr int kReachOfCreeps = 420;
constexpr int kLeash = 1500;               // from the place that is defended
constexpr int kGuardLeash = 750;           // from the place of an attack that some squads were sent to meet: the next one is for others
constexpr int kHuddled = 500;              // who is farther than this from the place where all wait goes there first
constexpr int kHuddleLeash = 650;          // and an enemy who is nearer to it than this is met
constexpr int kRazeReach = 1000;
constexpr int kHoldsPlace = 1400;          // a razeHold above this keeps the place at a building as well
constexpr int kGateWay = 160;              // a closed gate this near to the straight way is in the way
constexpr int kArrived = 300;              // around the place of an order,
constexpr std::uint32_t kHornSounds = 15;  // frames from the last look at the upgrade in the queue until the battalion stands
constexpr int kElbowRoom = 20;             // and this much more for every squad of the group
constexpr int kSamePlace = 150;
constexpr int kStepBack = 700;             // the wounded step back this far towards home
constexpr std::uint32_t kMarchRests = 15;  // frames between two march orders to the same place
constexpr std::uint32_t kPatience = 300;   // frames a new order waits for those who are behind
constexpr int kBehind = 2500;              // who is farther behind than this is not waited for
constexpr int kDrawUpFrom = 1000;          // between these distances from the target a band closes its ranks
constexpr int kDrawUpTo = 1900;
constexpr int kRanks = 450;                // the radius of closed ranks
constexpr int kSquadRadius = 60;           // so far from its middle a squad still has men
constexpr int kBesideBlast = 60;           // who stands no farther than this from the circle of a spell stays out of it

using Task = AIStrategist::Task;
using Band = AIStrategist::Band;
using Target = AIBattlefield::Target;

int dist(int x0, int y0, int x1, int y1)
{
	return AICombatModel::dist2d(x0, y0, x1, y1);
}

bool isIdle(const Object &unit)
{
	const AIUpdateInterface *ai = unit.getAIUpdateInterface();
	return !ai || ai->isIdle();
}
} // namespace

struct AITactician::Turn
{
	const GameLogic &logic;
	const AIKnowledge &known;
	const AIBattlefield &field;
	const AIStrategist &orders;
	const AIPlan &plan;
	AIActuator &act;
	std::uint32_t now;
};

// whoever works a special ability is left alone: an order would break it off. So is a single man with an upgrade on its way: the horn that calls his battalion sounds only
// once, and it is lost when he walks in the frame in which he should begin
bool AITactician::mayTakeOrders(const Unit &unit)
{
	const std::uint32_t now = unit.own->obj->logic().getFrame();
	const ProductionUpdateInterface *queue = unit.own->obj->getProductionUpdate();
	std::uint32_t &called = m_memos[unit.squad.id].abilityFrame;
	if (queue && !unit.own->obj->logic().economy().templateKindOf(*unit.own->obj->getTemplate(), "HORDE"))
	{
		called = queue->firstProduction() ? now : called;
		if (called > 0 && now < called + kHornSounds)
		{
			return false;
		}
	}
	static const int working = CombatNames::status("SPECIAL_ABILITY_PACKING_UNPACKING_OR_USING"), deaf = CombatNames::status("IGNORE_AI_COMMAND");
	const Object &o = *unit.own->obj;
	const AIUpdateInterface *ai = o.getAIUpdateInterface();
	return !(working >= 0 && o.testStatus((unsigned)working)) && !(deaf >= 0 && o.testStatus((unsigned)deaf)) && !(ai && ai->isBusy());
}

void AITactician::carryOut(const GameLogic &logic, const Player &self, const AIKnowledge &known, const AIBattlefield &field, const AIStrategist &orders, const AIPlan &plan, AIActuator &act)
{
	Turn t{ logic, known, field, orders, plan, act, logic.getFrame() };
	if (t.now % kTickPeriod != 0)
	{
		return;
	}
	pruneDeadMemos(logic, self);
	std::vector<Unit> all;
	all.reserve(field.own.size());
	std::array<Units, (size_t)Band::COUNT> bands;
	for (const AIBattlefield::Own &own : field.own)
	{
		const auto member = orders.members().find(own.squad.id);
		if (member == orders.members().end())
		{
			continue; // new; the strategist has not seen it yet
		}
		all.push_back(Unit{ &own, own.squad });
		all.back().squad.underFire = feelsFire(*own.obj, t.now);
		if (plan.dodge > 0 && dodges(t, all.back()))
		{
			continue;
		}
		bands[(size_t)member->second.band].push_back(&all.back());
	}
	std::map<std::pair<int, int>, Units> guards; // who meets the same attack
	std::map<ObjectID, Units> parties;           // who goes for the same flag
	for (const Unit *u : bands[(size_t)Band::Errand])
	{
		const AIStrategist::Order &errand = orders.members().at(u->squad.id).errand;
		if (errand.task == Task::Defend)
		{
			guards[{ errand.x, errand.y }].push_back(u);
		}
		else if (errand.task == Task::Capture && plan.flagParty > 1)
		{
			parties[errand.target].push_back(u);
		}
		else
		{
			runErrand(t, *u, errand);
		}
	}
	for (const auto &[flag, units] : parties)
	{
		leadParty(t, orders.members().at(units.front()->squad.id).errand, units);
	}
	for (const auto &[place, units] : guards)
	{
		leadBand(t, Band::Errand, orders.members().at(units.front()->squad.id).errand, units);
	}
	for (Band band : { Band::Host, Band::Column, Band::Reserve })
	{
		leadBand(t, band, orders.order(band), bands[(size_t)band]);
	}
	if (field.hasHome)
	{
		updateRallyPoints(logic, self, act, orders.rallyX(), orders.rallyY(), t.now);
	}
}

// who stands where a spell comes down leaves its circle by the shortest way, if he can be out in time, and takes no other order until it has come down
bool AITactician::dodges(Turn &t, const Unit &unit)
{
	for (const AIBattlefield::Blast &b : t.field.blasts)
	{
		const int safe = b.radius + kSquadRadius, d = dist(unit.squad.x, unit.squad.y, b.x, b.y);
		if (d >= safe + kBesideBlast || (long long)(safe - d) * 100 > (long long)unit.squad.speed * b.frames || !mayTakeOrders(unit))
		{
			continue;
		}
		if (d >= safe)
		{
			return true;
		}
		const int dx = d > 0 ? unit.squad.x - b.x : 1, dy = d > 0 ? unit.squad.y - b.y : 0, out = safe + kBesideBlast / 2;
		int x = b.x + dx * out / std::max(1, d), y = b.y + dy * out / std::max(1, d);
		t.field.clamp(x, y);
		OrderMemo &memo = m_memos[unit.squad.id];
		if (memo.actionKind == 5 && dist(memo.dstX, memo.dstY, x, y) <= kBesideBlast)
		{
			return true;
		}
		if (t.act.move({ unit.squad.id }, (float)x, (float)y, AIActuator::Move::Normal) == AIActuator::Result::Sent)
		{
			memo.script = 0;
			memo.actionKind = 5;
			memo.target = INVALID_ID;
			memo.dstX = x;
			memo.dstY = y;
			memo.frame = t.now;
			return true;
		}
	}
	return false;
}

void AITactician::runErrand(Turn &t, const Unit &unit, const AIStrategist::Order &order)
{
	OrderMemo &memo = m_memos[unit.squad.id];
	const bool idle = isIdle(*unit.own->obj);
	if (!mayTakeOrders(unit))
	{
		return;
	}
	const int way = dist(unit.squad.x, unit.squad.y, order.x, order.y);
	if (order.task == Task::Raid && way <= kRazeReach && std::any_of(t.field.targets.begin(), t.field.targets.end(), [&](const Target &b) { return b.id == order.target && b.visible && dist(b.x, b.y, order.x, order.y) <= kRazeReach; }))
	{
		if ((memo.actionKind != 1 || memo.target != order.target || (idle && t.now >= memo.frame + kMarchRests)) && t.act.attack({ unit.squad.id }, order.target) == AIActuator::Result::Sent)
		{
			memo.actionKind = 1;
			memo.target = order.target;
			memo.dstX = order.x;
			memo.dstY = order.y;
			memo.frame = t.now;
		}
		return;
	}
	if (order.task == Task::Capture && way <= 550)
	{
		if (memo.actionKind == 6 && memo.target == order.target && !idle && t.now < memo.frame + 90)
		{
			return;
		}
		if (t.act.capture({ unit.squad.id }, order.target) == AIActuator::Result::Sent)
		{
			memo.actionKind = 6;
			memo.target = order.target;
			memo.dstX = order.x;
			memo.dstY = order.y;
			memo.frame = t.now;
			return;
		}
	}
	if (memo.actionKind != 5 || dist(memo.dstX, memo.dstY, order.x, order.y) > kSamePlace || (idle && t.now >= memo.frame + kMarchRests))
	{
		t.act.move({ unit.squad.id }, (float)order.x, (float)order.y, AIActuator::Move::Normal);
		memo.actionKind = 5;
		memo.target = INVALID_ID;
		memo.dstX = order.x;
		memo.dstY = order.y;
		memo.frame = t.now;
	}
}

// one of them raises the flag as soon as the others are enough for the enemies there
void AITactician::leadParty(Turn &t, const AIStrategist::Order &order, const Units &units)
{
	const Unit *taker = units.size() == 1 ? units.front() : nullptr;
	int least = INT_MAX, others = 0;
	long long foes = 0;
	for (const Unit *u : units)
	{
		const int d = dist(u->squad.x, u->squad.y, order.x, order.y);
		if (units.size() > 1 && u->own->captures && d < least)
		{
			least = d;
			taker = u;
		}
		others += u->own->worth;
	}
	for (const std::vector<AIBattlefield::Foe> *side : { &t.field.foes, &t.field.creeps })
	{
		for (const AIBattlefield::Foe &f : *side)
		{
			foes += (f.visible || (!f.placeEmpty && f.age <= kStillThere)) && dist(f.squad.x, f.squad.y, order.x, order.y) <= kReachOfCreeps ? f.worth : 0;
		}
	}
	if (units.size() > 1 && taker && foes > 0 && (others - taker->own->worth) * 1000LL < foes * t.plan.fightShare)
	{
		taker = nullptr;
	}
	if (taker)
	{
		runErrand(t, *taker, order);
	}
	Units rest;
	std::copy_if(units.begin(), units.end(), std::back_inserter(rest), [&](const Unit *u) { return u != taker; });
	leadBand(t, Band::Errand, AIStrategist::Order{ Task::Defend, order.x, order.y, INVALID_ID, order.since }, rest);
}

void AITactician::leadBand(Turn &t, Band band, const AIStrategist::Order &order, const Units &units)
{
	if (units.empty())
	{
		return;
	}
	if (order.task == Task::Retire)
	{
		march(t, units, order.x, order.y, true);
		return;
	}
	// squads that stand together are one group
	std::vector<Units> groups;
	std::vector<bool> taken(units.size(), false);
	for (size_t i = 0; i < units.size(); ++i)
	{
		if (taken[i])
		{
			continue;
		}
		taken[i] = true;
		Units group = { units[i] };
		for (size_t g = 0; g < group.size(); ++g)
		{
			for (size_t j = 0; j < units.size(); ++j)
			{
				if (!taken[j] && dist(group[g]->squad.x, group[g]->squad.y, units[j]->squad.x, units[j]->squad.y) <= kGroupRadius)
				{
					taken[j] = true;
					group.push_back(units[j]);
				}
			}
		}
		groups.push_back(std::move(group));
	}
	auto worthOf = [](const Units &g) {
		int sum = 0;
		for (const Unit *u : g)
		{
			sum += u->own->worth;
		}
		return sum;
	};
	auto middle = [](const Units &g) {
		long long x = 0, y = 0;
		for (const Unit *u : g)
		{
			x += u->squad.x;
			y += u->squad.y;
		}
		return std::pair<int, int>((int)(x / (long long)g.size()), (int)(y / (long long)g.size()));
	};
	std::stable_sort(groups.begin(), groups.end(), [&](const Units &a, const Units &b) { return worthOf(a) > worthOf(b); });
	const auto [x, y] = middle(groups.front());
	const int toGo = dist(x, y, order.x, order.y);
	const bool attacks = order.task == Task::Assault;
	int behind = 0; // worth of those who are on their way to the main group
	for (size_t g = 0; g < groups.size(); ++g)
	{
		AIStrategist::Order mine = order;
		if (g > 0 && attacks)
		{
			const auto [gx, gy] = middle(groups[g]);
			if (const int gap = dist(gx, gy, x, y); gap > kGroupRadius && dist(gx, gy, order.x, order.y) > kDrawUpFrom && gap <= kBehind)
			{
				mine = AIStrategist::Order{ Task::Join, x, y, INVALID_ID, order.since };
				behind += worthOf(groups[g]);
			}
		}
		if (g > 0)
		{
			leadGroup(t, band, mine, groups[g]);
		}
	}
	// the main group last: it knows by now who is behind. A new assault waits for them, and closes its ranks before it is at the enemy
	AIStrategist::Order main = order;
	if (attacks && toGo > kDrawUpFrom)
	{
		int inRanks = 0;
		for (const Unit *u : groups.front())
		{
			inRanks += dist(u->squad.x, u->squad.y, x, y) <= kRanks ? u->own->worth : 0;
		}
		const int all = worthOf(groups.front());
		const bool waits = t.now < order.since + kPatience && behind * 6 > all;
		const bool loose = toGo <= kDrawUpTo && inRanks * 4 < all * 3 && t.now < order.since + 4 * kPatience;
		if (waits || loose)
		{
			main = AIStrategist::Order{ Task::Join, x, y, INVALID_ID, order.since };
		}
	}
	leadGroup(t, band, main, groups.front());
}

void AITactician::leadGroup(Turn &t, Band band, const AIStrategist::Order &order, const Units &all)
{
	Units units;
	std::copy_if(all.begin(), all.end(), std::back_inserter(units), [&](const Unit *u) { return mayTakeOrders(*u); });
	const bool huddles = order.task == Task::Huddle;
	if (huddles)
	{
		const auto out = std::stable_partition(units.begin(), units.end(), [&](const Unit *u) { return dist(u->squad.x, u->squad.y, order.x, order.y) <= kHuddled; });
		march(t, Units(out, units.end()), order.x, order.y, true);
		units.erase(out, units.end());
	}
	if (units.empty())
	{
		return;
	}
	const bool holds = huddles || order.task == Task::Gather || order.task == Task::Defend;
	int toPlace = INT_MAX, own = 0;
	for (const Unit *u : units)
	{
		toPlace = std::min(toPlace, dist(u->squad.x, u->squad.y, order.x, order.y));
		own += u->own->worth;
	}
	const int reach = band == Band::Column ? kReachOfColumn : holds || toPlace <= kEngageRadius ? kEngageRadius : kReachOnTheMarch;
	auto nearestUnit = [&](int x, int y) {
		int least = INT_MAX;
		for (const Unit *u : units)
		{
			least = std::min(least, dist(u->squad.x, u->squad.y, x, y));
		}
		return least;
	};
	const int leash = huddles ? kHuddleLeash : band != Band::Errand ? kLeash : kGuardLeash;
	std::vector<AICombatModel::Squad> foes;
	int worth = 0;
	for (const AIBattlefield::Foe &f : t.field.foes)
	{
		if (!f.visible && (f.placeEmpty || f.age > kStillThere))
		{
			continue;
		}
		const int d = nearestUnit(f.squad.x, f.squad.y);
		if (d <= reach && (!holds || (d <= kReachOfCreeps && !huddles) || dist(f.squad.x, f.squad.y, order.x, order.y) <= leash))
		{
			foes.push_back(f.squad);
			worth += f.worth;
		}
	}
	const bool hunts = order.task == Task::Assault && std::any_of(t.field.lairs.begin(), t.field.lairs.end(), [&](const AIBattlefield::Lair &l) { return l.id == order.target; });
	for (const AIBattlefield::Foe &f : t.field.creeps)
	{
		if (nearestUnit(f.squad.x, f.squad.y) <= (hunts ? kReachOnTheMarch : kReachOfCreeps))
		{
			foes.push_back(f.squad);
			worth += f.worth;
		}
	}
	Units rest = units;
	if (!foes.empty())
	{
		// the nearest fight, as many as it takes; whoever has a building to break goes on breaking it
		auto toFoe = [&](const Unit *u) {
			int least = INT_MAX;
			for (const AICombatModel::Squad &f : foes)
			{
				least = std::min(least, dist(u->squad.x, u->squad.y, f.x, f.y));
			}
			return least;
		};
		auto hasBuilding = [&](const Unit *u) {
			return order.task == Task::Assault && std::any_of(t.field.targets.begin(), t.field.targets.end(), [&](const Target &b) {
				return !b.wall && dist(u->squad.x, u->squad.y, b.x, b.y) <= std::max(kReachOnTheMarch, u->squad.range + 200);
			});
		};
		Units order2 = units;
		std::stable_sort(order2.begin(), order2.end(), [&](const Unit *a, const Unit *b) { return a->own->siege != b->own->siege ? b->own->siege : toFoe(a) < toFoe(b); });
		Units fighters;
		rest.clear();
		int sent = 0;
		for (const Unit *u : order2)
		{
			const bool spared = hasBuilding(u) && (u->own->siege || (long long)sent * 1000 >= (long long)worth * t.plan.fightShare);
			(spared ? rest : fighters).push_back(u);
			sent += spared ? 0 : u->own->worth;
		}
		if (!fighters.empty())
		{
			std::sort(fighters.begin(), fighters.end(), [](const Unit *a, const Unit *b) { return a->squad.id < b->squad.id; });
			std::vector<const Object *> objs;
			std::vector<AICombatModel::Squad> squads;
			long long sx = 0, sy = 0;
			for (const Unit *u : fighters)
			{
				objs.push_back(u->own->obj);
				squads.push_back(u->squad);
				sx += u->squad.x;
				sy += u->squad.y;
			}
			for (const AIBattlefield::Own &f : t.field.friends)
			{
				if (std::any_of(foes.begin(), foes.end(), [&](const AICombatModel::Squad &e) { return dist(e.x, e.y, f.squad.x, f.squad.y) <= kEngageRadius; }))
				{
					squads.push_back(f.squad);
				}
			}
			// the wounded step back towards home, or away from the enemy when home is here
			int bx = (int)(sx / (long long)fighters.size()), by = (int)(sy / (long long)fighters.size());
			int tx = t.field.hasHome ? t.field.homeX : t.orders.rallyX(), ty = t.field.hasHome ? t.field.homeY : t.orders.rallyY();
			if (dist(bx, by, tx, ty) < kReachOfCreeps)
			{
				tx = 2 * bx - foes.front().x;
				ty = 2 * by - foes.front().y;
			}
			const int way = std::max(1, dist(bx, by, tx, ty)), step = std::min(way, kStepBack);
			bx += (int)((long long)(tx - bx) * step / way);
			by += (int)((long long)(ty - by) * step / way);
			t.field.clamp(bx, by);
			fightOut(t.logic, t.known, objs, std::move(squads), foes, bx, by, t.act, t.now);
		}
	}
	if (rest.empty())
	{
		return;
	}
	if (order.task == Task::Assault)
	{
		raze(t, rest, !foes.empty());
		return;
	}
	march(t, rest, order.x, order.y, false);
}

// every squad gets the building that is worth most for the time it takes, walking included; who finds none marches on
void AITactician::raze(Turn &t, const Units &units, bool foesNear)
{
	const AIStrategist::Order &order = t.orders.order(Band::Host);
	std::map<ObjectID, int> melee;               // squads at a building that need room
	std::map<ObjectID, AIActuator::Units> gangs; // who gets a new order, per building
	Units idleHands;
	std::vector<const Target *> buildings;
	for (const Target &b : t.field.targets)
	{
		if (!b.wall && !b.gate)
		{
			buildings.push_back(&b);
		}
	}
	Target nest; // the lair the host was sent to
	for (const AIBattlefield::Lair &l : t.field.lairs)
	{
		if (l.id == order.target)
		{
			nest.id = l.id;
			nest.x = l.x;
			nest.y = l.y;
			nest.cost = AIBattlefield::kLeastWorth;
			nest.squad = l.squad;
			buildings.push_back(&nest);
		}
	}
	auto worthOf = [](const Target &b) { return (long long)b.cost * (b.counts ? 2000 : b.farm ? 1500 : 1000) / 1000 * (b.armed ? 1300 : 1000) / 1000; };
	Units asked = units;
	if (t.plan.razeHold > kHoldsPlace) // who has a building is asked first
	{
		std::stable_partition(asked.begin(), asked.end(), [&](const Unit *u) {
			const OrderMemo &memo = m_memos[u->squad.id];
			return memo.actionKind == 1 && std::any_of(buildings.begin(), buildings.end(), [&](const Target *b) { return b->id == memo.target; });
		});
	}
	for (const Unit *u : asked)
	{
		OrderMemo &memo = m_memos[u->squad.id];
		const Target *best = nullptr;
		long long most = 0;
		for (const Target *building : buildings)
		{
			const Target &b = *building;
			const int d = dist(u->squad.x, u->squad.y, b.x, b.y);
			if (d > kRazeReach || (!u->squad.isRanged && melee[b.id] >= t.plan.razeCrew))
			{
				continue;
			}
			const long long hurt = AIArsenal::weaponDamagePerFrame(const_cast<GameLogic &>(t.logic), u->squad.fighter, b.squad.fighter) * (AIArsenal::Tuning::byCount ? AICombatModel::strikesPm(u->squad, u->squad.hp) : 1000) / 1000; // thousandths
			if (hurt <= 0)
			{
				continue;
			}
			const long long walk = (long long)std::max(0, d - u->squad.range) * 100 / std::max(1, u->squad.speed); // frames
			const long long work = (long long)b.squad.hp * 1000 / (hurt * std::clamp<long long>(t.plan.razeCrew, 1, (long long)units.size()));
			long long score = worthOf(b) * 100000 / (walk + work + 25);
			score = score * (b.id == memo.target ? t.plan.razeHold : 1000) / 1000 * (b.id == order.target ? 1500 : 1000) / 1000;
			if (score > most)
			{
				most = score;
				best = &b;
			}
		}
		for (const Target &gate : t.field.targets)
		{
			const bool closed = gate.gate && dist(u->squad.x, u->squad.y, gate.x, gate.y) <= kRazeReach;
			if (closed && (best ? AICombatModel::fromWay(gate.x, gate.y, u->squad.x, u->squad.y, best->x, best->y) : AICombatModel::fromWay(gate.x, gate.y, u->squad.x, u->squad.y, order.x, order.y)) <= kGateWay)
			{
				best = &gate;
			}
		}
		if (!best)
		{
			idleHands.push_back(u);
			continue;
		}
		melee[best->id] += u->squad.isRanged ? 0 : 1;
		if (!mayTakeOrders(*u) || (memo.actionKind == 1 && memo.target == best->id && !(isIdle(*u->own->obj) && t.now >= memo.frame + kMarchRests)))
		{
			continue;
		}
		// nobody to fear: more damage for less armour
		if (!foesNear && !u->squad.underFire && u->squad.stance != 2 && u->squad.stanceDmgPm[2] > u->squad.stanceDmgPm[1] && t.act.setStance({ u->squad.id }, 2) == AIActuator::Result::Sent)
		{
			memo.stance = 2;
			memo.stanceFrame = t.now;
		}
		gangs[best->id].push_back(u->squad.id);
		memo.actionKind = 1;
		memo.target = best->id;
		memo.dstX = best->x;
		memo.dstY = best->y;
		memo.frame = t.now;
	}
	for (const auto &[building, gang] : gangs)
	{
		t.act.attack(gang, building);
	}
	if (!idleHands.empty())
	{
		march(t, idleHands, order.x, order.y, false);
	}
}

// one order for all of them; later on only for those who have lost it
void AITactician::march(Turn &t, const Units &units, int x, int y, bool flee)
{
	const int kind = flee ? 4 : 5, near = kArrived + kElbowRoom * (int)units.size();
	AIActuator::Units going, lost;
	bool news = false;
	for (const Unit *u : units)
	{
		const OrderMemo &memo = m_memos[u->squad.id];
		const bool idle = isIdle(*u->own->obj), has = memo.actionKind == kind && dist(memo.dstX, memo.dstY, x, y) <= kSamePlace;
		if (!mayTakeOrders(*u) || (idle && dist(u->squad.x, u->squad.y, x, y) <= near))
		{
			continue;
		}
		going.push_back(u->squad.id);
		news = news || !has;
		if (idle && t.now >= memo.frame + kMarchRests)
		{
			lost.push_back(u->squad.id);
		}
	}
	if (!news)
	{
		going = std::move(lost);
	}
	if (going.empty())
	{
		return;
	}
	const AIActuator::Move how = flee ? AIActuator::Move::Force : AIActuator::Move::Attack;
	if (t.act.move(going, (float)x, (float)y, how) != AIActuator::Result::Sent)
	{
		t.act.move(going, (float)x, (float)y, AIActuator::Move::Normal);
	}
	for (ObjectID id : going)
	{
		OrderMemo &memo = m_memos[id];
		memo.script = 0;
		memo.actionKind = kind;
		memo.target = INVALID_ID;
		memo.dstX = x;
		memo.dstY = y;
		memo.frame = t.now;
	}
}
