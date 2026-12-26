// OpenBFME. GPL-3.0. See AIQuartermaster.h (Commander v2; not a port).

#include "GameLogic/SkirmishAI/AIQuartermaster.h"

#include "Common/BuildAssistant.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/PlayerTemplate.h"
#include "Common/StateHash.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameClient/ControlBarCommands.h"
#include "GameLogic/AI/AIXfer.h"
#include "GameLogic/BuildPlacement.h"
#include "GameLogic/Economy.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/Module/TerrainResourceBehavior.h"
#include "GameLogic/Object/AttributeModifierPool.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectFilterMatch.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SkirmishAI/AIActuator.h"
#include "GameLogic/SkirmishAI/AIBattlefield.h"
#include "GameLogic/SkirmishAI/AIBuildSites.h"
#include "GameLogic/SkirmishAI/AIKnowledge.h"
#include "GameLogic/SkirmishAI/AISpellbook.h"
#include "GameLogic/SkirmishAI/ArmyValue.h"
#include "GameNetwork/GameInfo.h"

#include <algorithm>
#include <array>
#include <climits>

namespace
{
constexpr int kEvery = 5;             // frames between two looks at the books: one second
constexpr std::uint32_t kFirstLook = 2;
constexpr int kMinute = 300;          // frames
constexpr int kPurchasesPerLook = 6;
constexpr std::uint32_t kStillThere = 1500;  // frames an enemy who left sight is taken to be where he was
constexpr std::uint32_t kSiteShunned = 450;  // frames nobody builds where a building did not come to stand (90 s)
constexpr int kAtHome = 350;           // from the fortress
constexpr int kThere = 150;           // world units from the place: he can be told to build
constexpr int kLate = 150;            // frames a worker may lose on the way to a site
constexpr int kWalk = 10;             // world units a worker walks in a frame, roughly: only the order of the sites depends on it
constexpr size_t kSitesTried = 200;
constexpr std::uint32_t kSearchHolds = 25; // frames until a place is looked for again
constexpr int kFirstMinutes = 3;      // in which a new production building has to be worth its price
constexpr int kStepAside = 50;        // a way that comes so much nearer to an enemy does not lead to him
constexpr int kNerve = 700;           // per mille of a danger: an enemy nearer than that to his way stops a worker who has set out
constexpr int kFarmPays = 2800;       // frames in which a rich farm far away is compared with a poor one nearby
constexpr int kCommonGround = 900;    // per mille of a farm's ground that is free, before a place was looked for
constexpr std::uint32_t kBurnedLately = 900; // frames
constexpr std::uint32_t kFallenLately = 600; // frames
constexpr int kFarmsAhead = 8;        // that AIBuildOrder may think of
constexpr int kOnTheWay = 6;          // seconds until a worker is where he builds
constexpr int kUsualFarms = 4;        // everybody has so many after two minutes
constexpr unsigned kManyLines = 1500; // resources at hand for which one more production building may be under construction at a time
constexpr int kSpare = 500;           // resources beyond a minute's need
constexpr long long kPerMille = 1000;
constexpr int kFewPoints = 50;        // command points: with fewer free ones they do not become dearer still

int distance(const Coord3D &a, const Coord3D &b)
{
	return SimMath::truncToInt32(SimMath::length2d(SimMath::subf32(a.x, b.x), SimMath::subf32(a.y, b.y)));
}

int ceilDiv(int a, int b)
{
	return (a + b - 1) / b;
}

int permille(float share)
{
	return SimMath::truncToInt32(SimMath::mulf32(share, 1000.0f));
}

std::string at(const Coord3D &place)
{
	return std::to_string(SimMath::truncToInt32(place.x)) + "," + std::to_string(SimMath::truncToInt32(place.y));
}

// how far `p` is from the straight way a - b
int distanceToWay(const Coord3D &p, const Coord3D &a, const Coord3D &b)
{
	const long long ax = SimMath::truncToInt32(a.x), ay = SimMath::truncToInt32(a.y), dx = SimMath::truncToInt32(b.x) - ax, dy = SimMath::truncToInt32(b.y) - ay;
	const long long px = SimMath::truncToInt32(p.x) - ax, py = SimMath::truncToInt32(p.y) - ay, length = dx * dx + dy * dy;
	const long long along = length > 0 ? std::clamp((px * dx + py * dy) * 1000 / length, 0LL, 1000LL) : 0;
	const Coord3D nearest{ (float)(int)(ax + dx * along / 1000), (float)(int)(ay + dy * along / 1000), 0.0f };
	return distance(p, nearest);
}

// the disc around an object's shapes
int groundRadius(const Object &obj)
{
	std::vector<BuildPlacement::Footprint> shapes;
	int most = 0;
	if (BuildPlacement::footprintsOf(obj.logic(), obj, shapes))
	{
		for (const BuildPlacement::Footprint &f : shapes)
		{
			const int reach = SimMath::truncToInt32(f.type == 0 ? SimMath::length2d(f.major, f.minor) : f.major);
			most = std::max(most, reach + distance(Coord3D{ f.x, f.y, 0.0f }, *obj.getPosition()));
		}
	}
	return most;
}

bool isFarm(const AICatalog::Item &item)
{
	return item.structure && item.livesOnGround();
}

const TerrainResourceBehavior *farmOf(const Object &obj)
{
	return dynamic_cast<const TerrainResourceBehavior *>(obj.findModule("TerrainResourceBehavior"));
}
} // namespace

const std::vector<AIPlan::Field> &AIPlan::fields()
{
	static const std::vector<Field> all = {
		{ "firstFarms", &AIPlan::firstFarms },
		{ "buildAhead", &AIPlan::buildAhead },
		{ "buildFuture", &AIPlan::buildFuture },
		{ "buildRisk", &AIPlan::buildRisk },
		{ "buildFight", &AIPlan::buildFight },
		{ "farmFear", &AIPlan::farmFear },
		{ "mostFarms", &AIPlan::mostFarms },
		{ "turnover", &AIPlan::turnover },
		{ "shooters", &AIPlan::shooters },
		{ "shootMore", &AIPlan::shootMore },
		{ "callShooters", &AIPlan::callShooters },
		{ "lineShare", &AIPlan::lineShare },
		{ "towers", &AIPlan::towers },
		{ "guardFrom", &AIPlan::guardFrom },
		{ "armyShare", &AIPlan::armyShare },
		{ "laterShare", &AIPlan::laterShare },
		{ "pointHorizon", &AIPlan::pointHorizon },
		{ "commandPointWorth", &AIPlan::commandPointWorth },
		{ "workers", &AIPlan::workers },
		{ "caution", &AIPlan::caution },
		{ "reach", &AIPlan::reach },
		{ "danger", &AIPlan::danger },
		{ "workerFear", &AIPlan::workerFear },
		{ "payThere", &AIPlan::payThere },
		{ "gap", &AIPlan::gap },
		{ "variety", &AIPlan::variety },
		{ "armyHorizon", &AIPlan::armyHorizon },
		{ "heroReserve", &AIPlan::heroReserve },
		{ "heroWorth", &AIPlan::heroWorth },
		{ "heroNext", &AIPlan::heroNext },
		{ "heroFade", &AIPlan::heroFade },
		{ "heroWait", &AIPlan::heroWait },
		{ "overflow", &AIPlan::overflow },
		{ "fullFrom", &AIPlan::fullFrom },
		{ "coverBase", &AIPlan::coverBase },
		{ "priorWorth", &AIPlan::priorWorth },
		{ "structureShare", &AIPlan::structureShare },
		{ "spellHeal", &AIPlan::spellHeal },
		{ "spellRebuild", &AIPlan::spellRebuild },
		{ "spellBuff", &AIPlan::spellBuff },
		{ "spellStrike", &AIPlan::spellStrike },
		{ "spellSiege", &AIPlan::spellSiege },
		{ "spellSky", &AIPlan::spellSky },
		{ "spellGround", &AIPlan::spellGround },
		{ "spellEconomy", &AIPlan::spellEconomy },
		{ "spellHarm", &AIPlan::spellHarm },
		{ "spellSight", &AIPlan::spellSight },
		{ "spellOther", &AIPlan::spellOther },
		{ "spellIndustry", &AIPlan::spellIndustry },
		{ "healWorth", &AIPlan::healWorth },
		{ "foeMemory", &AIPlan::foeMemory },
		{ "foeFade", &AIPlan::foeFade },
		{ "foeFar", &AIPlan::foeFar },
		{ "foeShare", &AIPlan::foeShare },
		{ "foeEarns", &AIPlan::foeEarns },
		{ "foeMost", &AIPlan::foeMost },
		{ "attackLeft", &AIPlan::attackLeft },
		{ "nerve", &AIPlan::nerve },
		{ "patience", &AIPlan::patience },
		{ "fullEase", &AIPlan::fullEase },
		{ "retireLeft", &AIPlan::retireLeft },
		{ "lossWorth", &AIPlan::lossWorth },
		{ "killWorth", &AIPlan::killWorth },
		{ "parity", &AIPlan::parity },
		{ "raidShare", &AIPlan::raidShare },
		{ "raiders", &AIPlan::raiders },
		{ "raidParty", &AIPlan::raidParty },
		{ "raidSum", &AIPlan::raidSum },
		{ "raidDares", &AIPlan::raidDares },
		{ "guardReach", &AIPlan::guardReach },
		{ "guardLeft", &AIPlan::guardLeft },
		{ "guardMost", &AIPlan::guardMost },
		{ "countWorth", &AIPlan::countWorth },
		{ "farmWorth", &AIPlan::farmWorth },
		{ "unknownWorth", &AIPlan::unknownWorth },
		{ "flagFuture", &AIPlan::flagFuture },
		{ "flagDares", &AIPlan::flagDares },
		{ "lairWorth", &AIPlan::lairWorth },
		{ "lairGuards", &AIPlan::lairGuards },
		{ "creepWorth", &AIPlan::creepWorth },
		{ "crowd", &AIPlan::crowd },
		{ "regret", &AIPlan::regret },
		{ "steady", &AIPlan::steady },
		{ "finish", &AIPlan::finish },
		{ "razeFast", &AIPlan::razeFast },
		{ "flagParty", &AIPlan::flagParty },
		{ "grab", &AIPlan::grab },
		{ "swap", &AIPlan::swap },
		{ "mass", &AIPlan::mass },
		{ "fightShare", &AIPlan::fightShare },
		{ "razeHold", &AIPlan::razeHold },
		{ "razeCrew", &AIPlan::razeCrew },
		{ "fightHold", &AIPlan::fightHold },
		{ "kept", &AIPlan::kept },
		{ "tempo", &AIPlan::tempo },
		{ "together", &AIPlan::together },
		{ "marginal", &AIPlan::marginal },
		{ "homeWorth", &AIPlan::homeWorth },
		{ "columnWorth", &AIPlan::columnWorth },
		{ "engineColumn", &AIPlan::engineColumn },
		{ "workerWorth", &AIPlan::workerWorth },
		{ "doubt", &AIPlan::doubt },
		{ "revisit", &AIPlan::revisit },
	};
	return all;
}

// ---- the turn --------------------------------------------------------------------------------------------------------------------------------

void AIQuartermaster::think(const GameLogic &logic, const Player &self, const AIKnowledge &known, AIActuator &act,
	const AIStrategist::EconomyDirective *directive, const AIStrategist::SpellTargets *spellTargets)
{
	Scene s{ logic, self, known, act, directive };
	s.now = logic.getFrame();
	// in the first frame nothing has lifted the fog yet: every place looks free, and the worker who finds a rock there gives the building up
	if (s.now < kFirstLook || (s.now + (std::uint32_t)self.getPlayerIndex()) % kEvery != 0)
	{
		return;
	}
	refreshCatalog(logic, self);
	if (!m_have.hasHome)
	{
		return;
	}
	AISpellbook book(logic, self, plan, act);
	checkSites(s);
	countBurned(s);
	countFallen(s);
	lookAround(s, known);
	saveWorkers(s);
	followTrips(s);
	finishRising(s);
	for (int i = 0; i < kPurchasesPerLook && spend(s); ++i)
	{
		scan(logic, self);
		for (AIHoldings::Worker &w : m_have.workers)
		{
			w.free = w.free && std::find(s.hunted.begin(), s.hunted.end(), w.obj->getID()) == s.hunted.end();
		}
	}
	std::vector<int> pays;
	incomeWith(s, 0, 0, &pays);
	for (const std::string &deed : book.think(m_catalog, m_have, pays, &known, spellTargets))
	{
		note(s, deed);
	}
}

// soldiers fall in every fight, and others get their command points
void AIQuartermaster::countFallen(const Scene &s)
{
	std::vector<Mustered> standing;
	for (const AIHoldings::Unit &u : m_have.units)
	{
		standing.push_back(Mustered{ u.obj->getID(), m_catalog.items()[(size_t)u.item].commandPoints });
	}
	for (const Mustered &m : m_muster)
	{
		if (m.points > 0 && std::none_of(standing.begin(), standing.end(), [&](const Mustered &now) { return now.id == m.id; }))
		{
			m_fallen.push_back(Fallen{ s.now, m.points });
		}
	}
	m_muster = std::move(standing);
	m_fallen.erase(std::remove_if(m_fallen.begin(), m_fallen.end(), [&](const Fallen &f) { return s.now - f.frame > kFallenLately; }), m_fallen.end());
}

// who burns farms comes back for the next one
void AIQuartermaster::countBurned(const Scene &s)
{
	std::vector<ObjectID> standing;
	for (const AIHoldings::Building &b : m_have.buildings)
	{
		if (!b.planned && isFarm(m_catalog.items()[(size_t)b.item]))
		{
			standing.push_back(b.obj->getID());
		}
	}
	for (const ObjectID id : m_farms)
	{
		if (std::find(standing.begin(), standing.end(), id) == standing.end())
		{
			m_burned.push_back(s.now);
		}
	}
	m_farms = std::move(standing);
	m_burned.erase(std::remove_if(m_burned.begin(), m_burned.end(), [&](std::uint32_t frame) { return s.now - frame > kBurnedLately; }), m_burned.end());
}

void AIQuartermaster::lookAround(Scene &s, const AIKnowledge &known)
{
	const TerrainLogic *map = s.logic.terrain();
	std::array<bool, LEGACY_MAX_SLOTS> friendly{};
	for (int i = 0; i < s.logic.players().getPlayerCount(); ++i)
	{
		const Player *p = s.logic.players().getNthPlayer(i);
		const int start = p ? p->getMultiplayerStartIndex() : -1;
		if (start >= 0 && start < LEGACY_MAX_SLOTS && (p == &s.self || s.self.getRelationship(p) == ALLIES))
		{
			friendly[(size_t)start] = true;
		}
	}
	for (int i = 0; map && i < LEGACY_MAX_SLOTS; ++i)
	{
		// everybody at the table knows the map's start positions, and where his friends are; not who of the others has which
		const Waypoint *start = friendly[(size_t)i] ? nullptr : map->findWaypointByName("Player_" + std::to_string(i + 1) + "_Start");
		if (start && (!s.hasFoe || distance(start->location, m_have.home) < distance(s.foe, m_have.home)))
		{
			s.hasFoe = true;
			s.foe = start->location;
		}
	}
	for (const auto &[id, r] : known.records())
	{
		const Player *owner = s.logic.players().getNthPlayer(r.owner);
		// Moving units leave quickly: only shun a Lost unit's last spot for 30 s (150 frames), not 5 minutes (1500 frames),
		// so a passing scout never marks 4,000+ farm sites "dangerous"! Keep full memory for static structures.
		const std::uint32_t expiry = r.kind == AIKnowledge::Kind::Structure ? kStillThere : 150u;
		const bool there = r.state != AIKnowledge::State::Lost || (!r.placeEmpty && s.now - r.lastSeen < expiry);
		if (there && r.kind != AIKnowledge::Kind::Pickup && owner && s.self.getRelationship(owner) == ENEMIES)
		{
			s.dangers.push_back(Disc{ r.position, plan.danger });
		}
	}
	for (const Site &site : m_sites)
	{
		if (site.what.empty())
		{
			s.shunned.push_back(Disc{ site.place, site.shunned });
		}
	}
	for (const AIHoldings::Building &b : m_have.buildings)
	{
		s.buildings.push_back(Disc{ *b.obj->getPosition(), groundRadius(*b.obj) });
	}
	for (const Trip &t : m_trips)
	{
		const int item = m_catalog.find(t.what);
		s.buildings.push_back(Disc{ t.place, item >= 0 ? std::max(kThere, SimMath::truncToInt32(m_catalog.items()[(size_t)item].claimRadius) * 3 / 2) : kThere });
	}
}

void AIQuartermaster::refreshCatalog(const GameLogic &logic, const Player &self)
{
	const PlayerTemplate &faction = *self.getPlayerTemplate();
	if (!m_catalogReady)
	{
		m_catalog.build(logic, faction, m_roots);
		m_catalogReady = true;
	}
	scan(logic, self);
	while (!m_have.unknown.empty())
	{
		m_roots.insert(m_roots.end(), m_have.unknown.begin(), m_have.unknown.end());
		m_catalog.build(logic, faction, m_roots);
		scan(logic, self);
	}
}

// what a worker is on his way to build is coming, and he has no hand free
void AIQuartermaster::scan(const GameLogic &logic, const Player &self)
{
	m_have.scan(logic, self, m_catalog);
	for (const Trip &t : m_trips)
	{
		const int item = m_catalog.find(t.what);
		if (item >= 0)
		{
			++m_have.coming[(size_t)item];
		}
		for (AIHoldings::Worker &w : m_have.workers)
		{
			w.free = w.free && w.obj->getID() != t.worker;
		}
	}
}

int AIQuartermaster::wayOf(const Trip &t) const
{
	const auto w = std::find_if(m_have.workers.begin(), m_have.workers.end(), [&](const AIHoldings::Worker &h) { return h.obj->getID() == t.worker; });
	return w != m_have.workers.end() ? std::max(0, distance(*w->obj->getPosition(), t.place) - kThere) / kWalk : 0;
}

// what comes in until each of them is there pays a part of it; who arrives first needs it first
int AIQuartermaster::keptForTrips(const Scene &s) const
{
	std::vector<std::pair<int, int>> bills; // frames, resources
	for (const Trip &t : m_trips)
	{
		bills.emplace_back(wayOf(t), t.cost);
	}
	std::sort(bills.begin(), bills.end());
	long long kept = 0, sum = 0;
	for (const auto &[way, cost] : bills)
	{
		sum += cost;
		kept = std::max(kept, sum - (long long)s.income * way / kMinute);
	}
	return (int)std::min(kept, 1000000LL);
}

void AIQuartermaster::followTrips(Scene &s)
{
	auto done = [&](const Trip &t) {
		const auto w = std::find_if(m_have.workers.begin(), m_have.workers.end(), [&](const AIHoldings::Worker &h) { return h.obj->getID() == t.worker; });
		const int item = m_catalog.find(t.what);
		auto over = [&](int shunned, const char *why) {
			m_sites.push_back(Site{ t.place, s.now, std::string(), t.worker, shunned });
			m_farmSearch = m_factorySearch = Search();
			note(s, "nobody builds " + t.what + " at " + at(t.place) + ": " + why);
			return true;
		};
		if (w == m_have.workers.end() || item < 0)
		{
			return over(plan.danger, "the worker died");
		}
		const Coord3D here = *w->obj->getPosition();
		const ThingTemplate &what = *m_catalog.items()[(size_t)item].tmpl;
		if (std::find(s.hunted.begin(), s.hunted.end(), t.worker) != s.hunted.end() || !isSafe(s, here, t.place, true))
		{
			if (distance(here, m_have.home) > kAtHome)
			{
				s.act.move({ t.worker }, m_have.home.x, m_have.home.y); // else he walks on to them; who gets another place now goes there
			}
			return over(100, "enemies");
		}
		if (!s.act.siteIsLegal(t.worker, what, AIActuator::Target::at(t.place.x, t.place.y, t.angle)))
		{
			return over(100, "the place is taken");
		}
		if (distance(here, t.place) > kThere)
		{
			if ((int)(s.now - t.frame) > 2 * kLate + distance(t.place, m_have.home) * 2 / kWalk)
			{
				return over(180, "no way there");
			}
			const AIUpdateInterface *legs = w->obj->getAIUpdateInterface();
			if (!legs || !legs->isMoving())
			{
				s.act.move({ t.worker }, t.place.x, t.place.y);
			}
			return false;
		}
		if ((long long)s.self.getMoney()->countMoney() < t.cost)
		{
			return false; // he waits for it
		}
		const AIActuator::Result r = s.act.press({ t.worker }, t.slot, AIActuator::Target::at(t.place.x, t.place.y, t.angle));
		note(s, "build " + t.what + " at " + std::to_string(t.cost) + ": " + AIActuator::name(r));
		if (r != AIActuator::Result::Sent)
		{
			return over(100, "the order was refused");
		}
		m_sites.push_back(Site{ t.place, s.now, t.what, t.worker, 0 });
		return true;
	};
	for (size_t i = 0; i < m_trips.size();) // each that ends changes what the next one finds
	{
		if (done(Trip(m_trips[i])))
		{
			m_trips.erase(m_trips.begin() + (std::ptrdiff_t)i);
			scan(s.logic, s.self);
			for (AIHoldings::Worker &w : m_have.workers)
			{
				w.free = w.free && std::find(s.hunted.begin(), s.hunted.end(), w.obj->getID()) == s.hunted.end();
			}
			continue;
		}
		++i;
	}
}

// an order to build is only an order: the worker may die on the way, find the place taken, or get stuck behind cliffs/walls
void AIQuartermaster::checkSites(const Scene &s)
{
	for (Site &site : m_sites)
	{
		if (site.what.empty())
		{
			continue;
		}
		const auto it = std::find_if(m_have.buildings.begin(), m_have.buildings.end(), [&](const AIHoldings::Building &b) { return nameOf(b.item) == site.what && distance(*b.obj->getPosition(), site.place) < 60; });
		if (it == m_have.buildings.end())
		{
			const bool died = !std::any_of(m_have.workers.begin(), m_have.workers.end(), [&](const AIHoldings::Worker &w) { return w.obj->getID() == site.worker; });
			const int item = m_catalog.find(site.what);
			m_refunded += item >= 0 ? m_catalog.items()[(size_t)item].cost : 0;
			site.what.clear();
			site.frame = s.now;
			site.shunned = died ? plan.danger : 100;
			note(s, "nothing came to stand at " + at(site.place) + (died ? ", the worker died" : ""));
		}
		else if (it->planned && (int)(s.now - site.frame) >= kLate + distance(site.place, m_have.home) * 3 / (2 * kWalk))
		{
			// the worker should have been there long ago: he is stuck behind a cliff or a wall. The price comes back, he is free again, and nobody goes there for a while
			s.act.cancelConstruction(it->obj->getID());
			if (site.worker != INVALID_ID) s.act.stop({ site.worker });
			site.what.clear();
			site.frame = s.now;
			site.shunned = 180;
			m_farmSearch = m_factorySearch = Search();
			note(s, "cancelled unreachable site at " + at(site.place));
		}
	}
	auto done = [&](const Site &site) {
		if (site.what.empty())
		{
			return s.now - site.frame > kSiteShunned;
		}
		return std::any_of(m_have.buildings.begin(), m_have.buildings.end(), [&](const AIHoldings::Building &b) { return b.finished && nameOf(b.item) == site.what && distance(*b.obj->getPosition(), site.place) < 60; });
	};
	m_sites.erase(std::remove_if(m_sites.begin(), m_sites.end(), done), m_sites.end());
}

// a worker costs as much as two squads and cannot fight: he goes home from everybody who comes near, whatever he was about to build
void AIQuartermaster::saveWorkers(Scene &s)
{
	for (AIHoldings::Worker &w : m_have.workers)
	{
		const Coord3D here = *w.obj->getPosition();
		if (!w.obj->isInWorld() || distance(here, m_have.home) <= kAtHome) // inside of what he builds nobody hits him
		{
			continue;
		}
		const bool hunted = std::any_of(s.known.records().begin(), s.known.records().end(), [&](const AIKnowledge::Records::value_type &e) {
			const AIKnowledge::Record &r = e.second;
			const bool fights = (r.kind == AIKnowledge::Kind::Unit || r.kind == AIKnowledge::Kind::Hero) && r.milliValue > 0;
			const Player *owner = fights && r.state == AIKnowledge::State::Visible ? s.logic.players().getNthPlayer(r.owner) : nullptr;
			return owner && s.self.getRelationship(owner->getDefaultTeam()) == ENEMIES && distance(r.position, here) <= plan.workerFear;
		});
		if (!hunted)
		{
			continue;
		}
		w.free = false;
		s.hunted.push_back(w.obj->getID());
		const AIUpdateInterface *legs = w.obj->getAIUpdateInterface();
		const AIStateMachine *mind = legs ? legs->stateMachineOrNull() : nullptr;
		if (!mind || !legs->isMoving() || distance(mind->goalPosition(), m_have.home) > kAtHome)
		{
			s.act.move({ w.obj->getID() }, m_have.home.x, m_have.home.y);
			note(s, "a worker flees from " + at(here));
		}
	}
}

// a rising building whose worker is gone, or a damaged core/production building when extra workers are free and safe
void AIQuartermaster::finishRising(const Scene &s)
{
	const Economy &eco = s.logic.economy();
	auto isWallScenery = [&](const AICatalog::Item &item) {
		return item.wall || eco.templateKindOf(*item.tmpl, "DEFENSIVE_WALL") || eco.templateKindOf(*item.tmpl, "WALL_SEGMENT")
			|| eco.templateKindOf(*item.tmpl, "WALL_HUB") || eco.templateKindOf(*item.tmpl, "WALL_GATE") || eco.templateKindOf(*item.tmpl, "WALL_UPGRADE");
	};
	for (const AIHoldings::Building &b : m_have.buildings)
	{
		if (b.finished || b.planned || std::any_of(m_have.workers.begin(), m_have.workers.end(), [&](const AIHoldings::Worker &w) { return w.builds == b.obj->getID(); }))
		{
			continue;
		}
		const AICatalog::Item &item = m_catalog.items()[(size_t)b.item];
		// Never trap Porters on pre-placed/unreachable castle walls (e.g. Carn Dum / WoR fortresses)!
		if (isWallScenery(item))
		{
			continue;
		}
		AIHoldings::Worker *nearest = nullptr;
		for (AIHoldings::Worker &w : m_have.workers)
		{
			if (w.free && (!nearest || distance(*w.obj->getPosition(), *b.obj->getPosition()) < distance(*nearest->obj->getPosition(), *b.obj->getPosition())))
			{
				nearest = &w;
			}
		}
		if (nearest && s.act.work({ nearest->obj->getID() }, b.obj->getID()) == AIActuator::Result::Sent)
		{
			nearest->free = false;
			nearest->builds = b.obj->getID();
		}
	}
	// Repair damaged Fortress or production buildings only when at least 2 workers are free (never blocking new construction!)
	int freeWorkers = 0;
	for (const AIHoldings::Worker &w : m_have.workers) freeWorkers += w.free ? 1 : 0;
	for (const AIHoldings::Building &b : m_have.buildings)
	{
		if (freeWorkers < 2) break;
		if (!b.finished || b.planned || !b.obj || !b.obj->getPosition()) continue;
		const AICatalog::Item &item = m_catalog.items()[(size_t)b.item];
		if (isWallScenery(item) || (item.cost < 2000 && !makesUnits(b.item) && !AIBattlefield::isFortress(s.logic, *item.tmpl))) continue;
		const ArmyValue::Strength st = ArmyValue::strengthOf(*b.obj);
		if (st.permille() >= 850) continue;
		if (std::any_of(m_have.workers.begin(), m_have.workers.end(), [&](const AIHoldings::Worker &w) { return w.builds == b.obj->getID(); })) continue;
		AIHoldings::Worker *nearest = nullptr;
		for (AIHoldings::Worker &w : m_have.workers)
		{
			if (!w.free || !w.obj || !w.obj->getPosition()) continue;
			if (!isSafe(s, *w.obj->getPosition(), *b.obj->getPosition())) continue;
			if (!nearest || distance(*w.obj->getPosition(), *b.obj->getPosition()) < distance(*nearest->obj->getPosition(), *b.obj->getPosition()))
			{
				nearest = &w;
			}
		}
		if (nearest && s.act.work({ nearest->obj->getID() }, b.obj->getID()) == AIActuator::Result::Sent)
		{
			nearest->free = false;
			nearest->builds = b.obj->getID();
			--freeWorkers;
		}
	}
}

// ---- what comes in ---------------------------------------------------------------------------------------------------------------------------

// TerrainResourceBehavior::update's arithmetic in per mille, for the farms that stand or rise and `extraFarms` more with `extraGround` each
int AIQuartermaster::incomeWith(const Scene &s, int extraGround, int extraFarms, std::vector<int> *each) const
{
	struct Farm
	{
		int amount, interval, ground;
		bool counts;
		int more; ///< per mille
		size_t of; ///< the building's place in m_have
	};
	auto moreOf = [&](const AIHoldings::Building &b, const AICatalog::Income &in) {
		const int upgrade = !in.upgrade.empty() && s.self.hasUpgradeComplete(in.upgrade) ? permille(in.upgradeFactor) : (int)kPerMille;
		return (int)std::clamp((long long)permille(s.logic.economy().productionMoneyProduct(*b.obj)) * upgrade / kPerMille, 0LL, (long long)AIKnowledge::kMostEarning);
	};
	if (each)
	{
		each->assign(m_have.buildings.size(), 0);
	}
	std::vector<Farm> farms;
	const PlayerTemplate &side = *s.self.getPlayerTemplate();
	const ObjectFilter *counted = side.m_resourceModifierObjectFilter.get();
	int minute = 0, many = 0;
	const AICatalog::Income *typical = nullptr;
	for (size_t i = 0; i < m_have.buildings.size(); ++i)
	{
		const AIHoldings::Building &b = m_have.buildings[i];
		for (const AICatalog::Income &in : m_catalog.items()[(size_t)b.item].income)
		{
			const TerrainResourceBehavior *farm = in.radius > 0.0f ? farmOf(*b.obj) : nullptr;
			const int more = moreOf(b, in);
			if (!farm)
			{
				const int pays = b.finished ? (int)((long long)in.amount * more / kPerMille * kMinute / (int)in.interval) : 0;
				minute += pays;
				if (each)
				{
					(*each)[i] += pays;
				}
				continue;
			}
			typical = &in;
			const bool counts = ObjectFilterMatch::isValid(counted) && ObjectFilterMatch::allows(b.obj->logic(), *counted, *b.obj, &s.self);
			many += counts ? 1 : 0;
			farms.push_back(Farm{ in.amount, (int)in.interval, permille(farm->claimShare()), counts, more, i });
		}
	}
	if (!typical)
	{
		for (const AICatalog::Item &item : m_catalog.items())
		{
			for (const AICatalog::Income &in : item.income)
			{
				typical = !typical && in.radius > 0.0f ? &in : typical;
			}
		}
	}
	for (int i = 0; typical && i < extraFarms; ++i)
	{
		farms.push_back(Farm{ typical->amount, (int)typical->interval, extraGround, true, (int)kPerMille, m_have.buildings.size() });
		++many;
	}
	const std::vector<int> &factors = side.m_resourceModifierValues;
	const int last = (int)factors.size() - 1;
	const int factor = last < 0 ? 100 : (many <= last ? factors[(size_t)many] : std::max(0, factors.back() - 2 * (many - last - 1)));
	for (const Farm &f : farms)
	{
		const int amount = (int)(((long long)f.amount * f.ground * f.more + 999999) / 1000000);
		const int pays = amount > 0 ? std::max(1, ceilDiv(amount * (f.counts ? factor : 100), 100)) * kMinute / f.interval : 0;
		minute += pays;
		if (each && f.of < each->size())
		{
			(*each)[f.of] += pays;
		}
	}
	return minute;
}

const std::string &AIQuartermaster::nameOf(int item) const
{
	return m_catalog.items()[(size_t)item].tmpl->getName();
}

// a fortress makes heroes and workers
bool AIQuartermaster::makesUnits(int item) const
{
	return m_catalog.items()[(size_t)item].factory && m_catalog.items()[(size_t)item].commandPointBonus == 0;
}

// what the units of a production building cost in a minute of work: average of its basic fighting units
int AIQuartermaster::unitsPerMinuteCost(int factoryItem, int *price) const
{
	long long sum = 0, prices = 0;
	int count = 0;
	for (const AICatalog::Item &unit : m_catalog.items())
	{
		for (const AICatalog::Offer &o : unit.makers)
		{
			if (o.at == factoryItem && o.button->m_command == GUI_COMMAND_UNIT_BUILD && o.button->m_neededUpgrade.empty() && !unit.worker && unit.seconds > 0)
			{
				sum += (long long)unit.cost * 60 / unit.seconds;
				prices += unit.cost;
				++count;
			}
		}
	}
	if (price)
	{
		*price = count > 0 ? (int)(prices / count) : 0;
	}
	return count > 0 ? (int)(sum / count) : 0;
}

// ---- what to buy -----------------------------------------------------------------------------------------------------------------------------

// thousandths of a resource for a command point: what the army's money of the horizon comes to for each free one, above what a unit costs for each of its own
int AIQuartermaster::pointPrice(const Scene &s) const
{
	const long long money = (long long)s.self.getMoney()->countMoney() + (long long)s.income * plan.armyShare / 1000 * plan.pointHorizon / kMinute;
	const long long each = money * 1000 / std::max(kFewPoints, s.freePoints + s.pointsRising) - m_catalog.pointCost();
	return (int)std::clamp(each * plan.commandPointWorth / 1000, 0LL, 1000000LL);
}

int AIQuartermaster::factoryCapacity(bool all) const
{
	int capacity = 0;
	for (const AIHoldings::Building &b : m_have.buildings)
	{
		capacity += makesUnits(b.item) && (all || isUsed(b)) ? unitsPerMinuteCost(b.item) : 0;
	}
	return capacity;
}

// so is one that rises, and one whose soldiers only wait for command points
bool AIQuartermaster::isUsed(const AIHoldings::Building &b) const
{
	return plan.turnover == 0 || !b.finished || m_army.makes(b.obj->getID());
}

int AIQuartermaster::farmsOwned() const
{
	int farms = 0;
	for (size_t i = 0; i < m_catalog.items().size(); ++i)
	{
		farms += isFarm(m_catalog.items()[i]) ? m_have.owned[i] + m_have.coming[i] : 0;
	}
	return farms;
}

// what AIBuildOrder has to know to play the next minutes in its head
AIBuildOrder::Books AIQuartermaster::books(const Scene &s, const Purchase &farm, const Purchase &factory, const Purchase &worker, const Purchase &unit) const
{
	auto secondsOf = [&](const Purchase &p) { return m_catalog.items()[(size_t)p.item].seconds; };
	auto roomOf = [&](int points) { return (int)std::min((long long)points * m_catalog.pointCost() / 1000, 1000000LL); };
	AIBuildOrder::Books b;
	b.money = (int)std::min<long long>(s.self.getMoney()->countMoney(), 1000000);
	for (const Trip &t : m_trips)
	{
		b.money -= t.cost;
	}
	b.soldiers = (int)std::min(s.soldiers, 1000000LL);
	b.room = roomOf(std::max(0, s.freePoints));
	long long fallen = 0;
	for (const Fallen &f : m_fallen)
	{
		fallen += f.points;
	}
	b.falls = roomOf((int)std::min(fallen * kMinute / (int)kFallenLately * plan.turnover / kPerMille, 1000000LL));
	if (farm.kind != Purchase::Kind::None)
	{
		const int points = m_catalog.items()[(size_t)farm.item].commandPointBonus;
		b.farm = AIBuildOrder::Building{ farm.cost, secondsOf(farm) + kOnTheWay, roomOf(std::min(points, std::max(0, s.self.commandPoints().getCap() - s.self.commandPointLimit()))) };
		const long long stand = std::max<long long>(1, (long long)m_farms.size()), lasting = stand * kPerMille / (stand + (long long)m_burned.size() * plan.farmFear / kPerMille);
		for (int i = 1, before = s.income; i <= kFarmsAhead; ++i)
		{
			const int with = incomeWith(s, farm.ground, i);
			b.gains.push_back((int)((long long)(with - before) * lasting / kPerMille));
			before = with;
		}
	}
	if (factory.kind != Purchase::Kind::None)
	{
		b.factory = AIBuildOrder::Building{ factory.cost, secondsOf(factory) + kOnTheWay, 0 };
	}
	if (worker.kind != Purchase::Kind::None)
	{
		b.worker = AIBuildOrder::Building{ worker.cost, secondsOf(worker), 0 };
	}
	// a middling squad: of the buildings there are, else of the one that would be built
	int count = 0, perMinute = 0, cost = 0;
	auto line = [&](int item) {
		int price = 0;
		const int spends = unitsPerMinuteCost(item, &price);
		count += spends > 0 ? 1 : 0;
		perMinute += spends;
		cost += price;
	};
	for (const AIHoldings::Building &h : m_have.buildings)
	{
		if (makesUnits(h.item) && isUsed(h))
		{
			line(h.item);
		}
	}
	if (count == 0 && factory.kind != Purchase::Kind::None)
	{
		line(factory.item);
	}
	b.squad = count > 0 ? std::max(1, unit.kind != Purchase::Kind::None ? unit.cost : cost / count) : 0;
	b.squadSeconds = count > 0 ? std::max(1, b.squad * 60 / std::max(1, perMinute / count)) : 0;
	b.income = s.income;
	for (const AIHoldings::Building &h : m_have.buildings)
	{
		const AICatalog::Item &item = m_catalog.items()[(size_t)h.item];
		if (h.finished)
		{
			const ProductionUpdateInterface *queue = makesUnits(h.item) && isUsed(h) ? h.obj->getProductionUpdate() : nullptr;
			const ProductionEntry *now = queue ? queue->firstProduction() : nullptr;
			if (queue)
			{
				const int left = now ? std::clamp(100 - SimMath::truncToInt32(now->percentComplete), 0, 100) : 0;
				b.lines.push_back(b.squadSeconds * left / 100);
			}
			continue;
		}
		if (item.wall)
		{
			continue;
		}
		const int done = h.planned ? 0 : std::clamp(SimMath::truncToInt32(h.obj->getConstructionPercent()), 0, 100);
		const int gain = isFarm(item) && !b.gains.empty() ? b.gains.front() : 0; // `income` has it already
		b.income -= gain;
		b.rising.push_back(AIBuildOrder::Rising{ item.seconds * (100 - done) / 100 + (h.planned ? kOnTheWay : 0), gain, roomOf(item.commandPointBonus), makesUnits(h.item) });
	}
	b.income = std::max(0, b.income);
	for (const Trip &t : m_trips)
	{
		if (const int item = m_catalog.find(t.what); item >= 0)
		{
			const AICatalog::Item &what = m_catalog.items()[(size_t)item];
			b.rising.push_back(AIBuildOrder::Rising{ what.seconds + wayOf(t) / 5, isFarm(what) && !b.gains.empty() ? b.gains.front() : 0, roomOf(what.commandPointBonus), makesUnits(item) });
		}
	}
	for (const AIHoldings::Worker &w : m_have.workers)
	{
		int seconds = w.free ? 0 : kOnTheWay * 2; // what repairs take is not known
		for (const Trip &t : m_trips)
		{
			const int item = t.worker == w.obj->getID() ? m_catalog.find(t.what) : -1;
			seconds = item >= 0 ? wayOf(t) / 5 + m_catalog.items()[(size_t)item].seconds : seconds;
		}
		for (const AIHoldings::Building &h : m_have.buildings)
		{
			if (!w.free && !h.finished && w.builds != INVALID_ID && h.obj->getID() == w.builds)
			{
				const int done = std::clamp(SimMath::truncToInt32(h.obj->getConstructionPercent()), 0, 100);
				seconds = std::max(AIBuildOrder::kStep, m_catalog.items()[(size_t)h.item].seconds * (100 - done) / 100 + (h.planned ? kOnTheWay : 0));
			}
		}
		b.hands.push_back(seconds);
	}
	for (size_t i = 0; i < m_catalog.items().size(); ++i)
	{
		for (int n = 1; m_catalog.items()[i].worker && n <= m_have.coming[i]; ++n)
		{
			b.hands.push_back(m_catalog.items()[i].seconds * n);
		}
	}
	int queued = 0;
	for (size_t i = 0; i < m_catalog.items().size(); ++i)
	{
		queued += m_catalog.items()[i].structure || m_catalog.items()[i].worker ? 0 : m_have.coming[i];
	}
	for (size_t i = (size_t)queued; s.directive && i < s.directive->prizes.size() && s.directive->prizes[i] > 0; ++i)
	{
		b.prizes.push_back(s.directive->prizes[i]);
	}
	// what the enemies can have here by then: those that are known or guessed, by their way, and what they will make meanwhile. A squad that is paid stands only later
	const AIStrategist::EconomyDirective none{}, &war = s.directive ? *s.directive : none;
	const int usual = b.gains.empty() ? s.income : incomeWith(s, farm.ground, std::max(0, kUsualFarms - farmsOwned())); // an enemy who has just begun will have farms as well
	const long long farms = std::max(kUsualFarms, farmsOwned()), theirs = (long long)usual * (war.foeFarms + war.kOtherIncome * war.enemies) / (farms + war.kOtherIncome);
	const long long gain = (plan.foeEarns > 0 ? theirs : (long long)usual * war.enemies) * plan.foeShare / 1000;
	for (int second = b.squadSeconds; second <= b.squadSeconds + std::min(plan.buildAhead, AIBuildOrder::kMostSteps * AIBuildOrder::kStep); second += AIBuildOrder::kStep)
	{
		const int wave = std::min(second / war.kWaveSeconds, war.kWaves - 1);
		const long long there = war.foes[(size_t)wave] + gain * std::max(0, second - war.foeWay) / 60;
		b.foes.push_back((int)std::min(std::min<long long>(there, std::max<long long>(war.foes[(size_t)wave], (long long)plan.foeMost * war.enemies)) * plan.parity / 1000, 1000000LL));
	}
	return b;
}

bool AIQuartermaster::spend(Scene &s)
{
	s.income = incomeWith(s, 0, 0);
	s.freePoints = s.self.commandPointLimit() - s.self.commandPoints().getUsage();
	s.pointsRising = 0;
	s.soldiers = 0;
	int farmsRising = 0, workers = 0, idle = 0;
	for (const AIHoldings::Unit &u : m_have.units)
	{
		s.soldiers += ArmyValue::milliValue(*u.obj) / 1000;
	}
	for (size_t i = 0; i < m_catalog.items().size(); ++i)
	{
		const AICatalog::Item &item = m_catalog.items()[i];
		if (!item.structure)
		{
			s.freePoints -= item.commandPoints * m_have.coming[i];
			s.soldiers += item.worker ? 0 : (long long)item.cost * m_have.coming[i];
			workers += item.worker ? m_have.owned[i] + m_have.coming[i] : 0;
		}
		farmsRising += isFarm(item) ? m_have.coming[i] : 0;
		s.pointsRising += item.commandPointBonus * m_have.coming[i];
	}
	for (const AIHoldings::Building &b : m_have.buildings)
	{
		const ProductionUpdateInterface *queue = b.finished && makesUnits(b.item) ? b.obj->getProductionUpdate() : nullptr;
		idle += queue && !queue->firstProduction() ? 1 : 0;
	}
	s.pointsRising = std::min(s.pointsRising, std::max(0, s.self.commandPoints().getCap() - s.self.commandPointLimit()));
	const int money = (int)s.self.getMoney()->countMoney() - keptForTrips(s), farms = farmsOwned();
	const bool emergency = s.directive && s.directive->emergencyDefense, underAttack = s.directive && s.directive->underAttack;
	constexpr AIPurses::Purse Units = AIPurses::Units, Later = AIPurses::Later;

	AIArmyPlanner::Means means;
	means.income = s.income * plan.armyShare / 1000;
	means.saving = means.income * plan.laterShare / 1000;
	means.saved = (int)m_purses.holds(Later);
	means.minute = means.income - means.saving;
	means.spare = (int)m_purses.holds(Units);
	// more than the production buildings can use
	const int over = plan.overflow > 0 && !emergency ? (int)std::max(0LL, money - (long long)factoryCapacity(true) * plan.overflow / kPerMille - kSpare) : 0;
	means.rich = over > 0;
	means.saved = std::max(means.saved, over);
	means.freePoints = s.freePoints;
	means.pointsRising = s.pointsRising;
	means.pointPrice = pointPrice(s);
	means.growing = s.self.commandPointLimit() < s.self.commandPoints().getCap() && farmsRising > 0;
	means.allowExpensiveLater = s.soldiers >= 1600 && farms >= 4;
	means.structureShareBoost = s.directive ? s.directive->structureShareBoost : 0;
	m_army.look(m_have.buildings.front().obj->logic(), s.self, s.known, m_catalog, m_have, s.act, plan, means);

	for (const AIArmyPlanner::Call &c : m_army.calls())
	{
		s.act.stop({ c.who }); // out of the group he marches with: the path it gives its members is an order, and an order ends his call
		const AIActuator::Result r = s.act.press({ c.who }, c.slot);
		note(s, "call " + c.what + " at " + std::to_string(c.cost) + ": " + AIActuator::name(r));
		if (r == AIActuator::Result::Sent)
		{
			m_purses.pay(Units, c.cost);
			m_muster.erase(std::remove_if(m_muster.begin(), m_muster.end(), [&](const Mustered &m) { return m.id == c.who; }), m_muster.end()); // he does not fall
			return true;
		}
	}

	const Purchase farm = farms < plan.mostFarms ? wantFarm(s) : Purchase(), factory = wantFactory(s), worker = workers < plan.workers ? wantWorker(s) : Purchase(), unit = wantUnit();
	AIBuildOrder::Choice next = AIBuildOrder::best(books(s, farm, factory, worker, unit), plan, m_wish);
	if (workers == 0 && worker.ready)
	{
		next.step = AIBuildOrder::Step::Worker; // without hands there is no future at all
	}
	else if (std::none_of(m_have.buildings.begin(), m_have.buildings.end(), [&](const AIHoldings::Building &b) { return makesUnits(b.item); })
		&& std::none_of(m_trips.begin(), m_trips.end(), [&](const Trip &t) { return m_catalog.find(t.what) >= 0 && makesUnits(m_catalog.find(t.what)); }))
	{
		// the first soldiers take flags and burn farms, which the build order does not see: measured, not computed
		next.step = farms < plan.firstFarms && farm.kind != Purchase::Kind::None ? AIBuildOrder::Step::Farm
			: factory.kind != Purchase::Kind::None								 ? AIBuildOrder::Step::Factory
																				 : next.step;
	}
	else if (next.step == AIBuildOrder::Step::Farm && farms >= kUsualFarms && factory.kind != Purchase::Kind::None && factoryCapacity() < (long long)s.income * plan.lineShare / kPerMille)
	{
		next.step = AIBuildOrder::Step::Factory;
	}
	m_wish = next.step;
	Purchase now = next.step == AIBuildOrder::Step::Farm ? farm
		: next.step == AIBuildOrder::Step::Factory ? factory
		: next.step == AIBuildOrder::Step::Worker ? worker
		: next.step == AIBuildOrder::Step::Army ? unit
		: Purchase();
	// soldiers are wanted, and every production building is busy or there is no room for more: what the next squads do not need buys one or the other
	if (plan.kept > 0 && next.step == AIBuildOrder::Step::Army && unit.kind == Purchase::Kind::None)
	{
		const bool room = s.freePoints >= plan.fullFrom;
		for (const Purchase *more : { room ? &factory : &farm, room ? &farm : &factory, &worker }) // the last when nobody is free to build
		{
			if (more->kind != Purchase::Kind::None && more->ready && money >= more->cost + plan.kept && (more != &worker || m_have.coming[(size_t)worker.item] == 0))
			{
				now = *more;
				break;
			}
		}
	}
	// what is worth more than soldiers is saved for while there are soldiers enough and nothing else is needed first
	// but more than the production buildings can use in a minute helps nobody by lying around
	const bool rich = money >= factoryCapacity() + now.cost + kSpare;
	const bool full = s.freePoints < plan.fullFrom, pressed = next.pressed && !full; // no soldier less for what is saved while no more of them fit
	const bool enough = rich || (full && !emergency) || (!pressed && !emergency && (next.step == AIBuildOrder::Step::Army || next.step == AIBuildOrder::Step::Nothing));
	Purchase better;
	int later = 0;
	if ((enough || means.rich) && m_army.investment().kind != AIArmyPlanner::Choice::Kind::None && (means.rich || m_army.investment().rate > m_army.unitRate()))
	{
		better = wantInvestment(s);
		if (better.kind != Purchase::Kind::None && better.ready && better.cost <= over)
		{
			return carryOut(s, better, Later);
		}
		const bool all = !underAttack && (s.soldiers >= 2400 || s.freePoints < 100) && !(better.cost > 1200 && idle > 0) && m_army.reserves();
		later = better.kind == Purchase::Kind::None ? 0 : all ? 1000 : plan.laterShare;
		now = all && better.kind != Purchase::Kind::None ? Purchase() : now;
	}
	const Purchase tower = emergency && workers > 0 ? wantFortressDefense(s, farms, s.soldiers) : Purchase();
	const bool shoots = tower.kind != Purchase::Kind::None && tower.cost <= money;
	std::array<Purchase, AIPurses::COUNT> wants;
	wants[Units] = now;
	wants[Later] = shoots ? tower : better;
	AIPurses::Room prices{};
	for (size_t p = 0; p < prices.size(); ++p)
	{
		prices[p] = wants[p].kind != Purchase::Kind::None ? wants[p].cost : 0;
	}
	AIPurses::Room room = prices;
	room[Later] = room[Later] > 0 ? std::max(room[Later], m_purses.holds(Later)) : 0; // savings stay when the plans change
	m_purses.settle(money, AIPurses::Shares{ 0, 1000 - later, later }, prices, room);
	for (AIPurses::Purse p : { Later, Units })
	{
		const Purchase &w = wants[p];
		const bool all = p == Later ? shoots || (s.freePoints < 75 && money >= 1200) : pressed || emergency;
		// what comes in while the worker walks there need not be there yet
		const Object *walks = w.kind == Purchase::Kind::Build && w.ready && plan.payThere > 0 ? s.logic.findObjectByID(w.seller) : nullptr;
		const int early = walks ? (int)((long long)s.income * (std::max(0, distance(*walks->getPosition(), w.place) - kThere) / kWalk) / kMinute) : 0;
		if (w.kind != Purchase::Kind::None && w.ready && w.cost - early <= (all ? (long long)money : m_purses.canSpend(p)))
		{
			m_wish = p == Units ? AIBuildOrder::Step::Nothing : m_wish;
			return carryOut(s, w, p);
		}
	}
	// what waits for a worker or for command points, not for money, does not hold up the soldiers that can be paid besides it
	if (now.kind != Purchase::Kind::None && !now.ready && unit.kind != Purchase::Kind::None && unit.ready && (long long)now.cost + unit.cost <= money)
	{
		return carryOut(s, unit, Units);
	}
	if (m_journal)
	{
		static const char *const names[] = { "nothing", "soldiers", "a farm", "a production building", "a worker" };
		std::string text = std::string("next: ") + names[(size_t)next.step] + (next.pressed ? ", pressed" : "") + "; course: farms +" + std::to_string(next.farms) + ", production +" + std::to_string(next.factories) + "; waits:";
		for (AIPurses::Purse p : { Units, Later })
		{
			const Purchase &w = wants[p];
			text += (p == Units ? " " : ", ") + (w.kind == Purchase::Kind::None ? std::string("nothing") : w.goal + " at " + std::to_string(w.cost) + (w.ready ? "" : " (not yet)"));
		}
		if (text != m_lastWants)
		{
			m_lastWants = text;
			note(s, text);
		}
		noteWork(s, unit, idle, money);
	}
	return false;
}

// once a minute: how much of the time the production buildings stood idle, and what for
void AIQuartermaster::noteWork(const Scene &s, const Purchase &unit, int idle, int money)
{
	int lines = 0;
	for (const AIHoldings::Building &b : m_have.buildings)
	{
		lines += b.finished && makesUnits(b.item) ? 1 : 0;
	}
	m_work.lines += lines;
	(unit.kind == Purchase::Kind::None ? m_work.nothing : !unit.ready ? m_work.notReady : unit.cost > money ? m_work.poor : m_work.saving) += idle;
	if (s.now / (std::uint32_t)kMinute == m_work.minute)
	{
		return;
	}
	auto share = [&](int part) { return std::to_string(part * 100 / std::max(1, m_work.lines)); };
	note(s, "work: " + std::to_string(lines) + " production buildings for " + std::to_string(factoryCapacity()) + " a minute, idle % for want of a unit " + share(m_work.nothing) + ", of its readiness "
			+ share(m_work.notReady) + ", of money " + share(m_work.poor) + ", saving " + share(m_work.saving) + "; soldiers " + std::to_string(s.soldiers) + "; farms " + std::to_string(farmsOwned()));
	note(s, "units: " + m_army.ranking());
	m_work = Work();
	m_work.minute = s.now / (std::uint32_t)kMinute;
}

bool AIQuartermaster::carryOut(Scene &s, const Purchase &p, AIPurses::Purse from)
{
	if (p.kind == Purchase::Kind::Build)
	{
		m_farmSearch = m_factorySearch = Search(); // the ground will not be what it was
		const Object *walks = plan.payThere > 0 ? s.logic.findObjectByID(p.seller) : nullptr;
		if (walks && distance(*walks->getPosition(), p.place) > kThere)
		{
			const AIActuator::Result r = s.act.move({ p.seller }, p.place.x, p.place.y);
			note(s, "go for " + p.goal + " to " + at(p.place) + ": " + AIActuator::name(r));
			if (r == AIActuator::Result::Sent)
			{
				const int kept = keptForTrips(s);
				m_trips.push_back(Trip{ p.seller, nameOf(p.item), p.slot, p.cost, p.place, p.angle, s.now });
				m_purses.pay(from, keptForTrips(s) - kept);
			}
			return r == AIActuator::Result::Sent;
		}
	}
	const AIActuator::Result r = p.kind == Purchase::Kind::Build ? s.act.press({ p.seller }, p.slot, AIActuator::Target::at(p.place.x, p.place.y, p.angle)) : s.act.press({ p.seller }, p.slot);
	note(s, std::string(p.kind == Purchase::Kind::Build ? "build " : "buy ") + p.goal + " at " + std::to_string(p.cost) + ": " + AIActuator::name(r));
	if (r != AIActuator::Result::Sent)
	{
		if (p.kind == Purchase::Kind::Build)
		{
			m_sites.push_back(Site{ p.place, s.now, std::string(), p.seller, 100 });
		}
		return false;
	}
	if (p.kind == Purchase::Kind::Build)
	{
		m_sites.push_back(Site{ p.place, s.now, nameOf(p.item), p.seller, 0 });
	}
	m_purses.pay(from, p.cost);
	return true;
}

AIQuartermaster::Purchase AIQuartermaster::wantWorker(const Scene &s)
{
	Purchase p;
	for (const AIHoldings::Building &b : m_have.buildings)
	{
		if (!b.finished)
		{
			continue;
		}
		for (const AIActuator::Button &button : s.act.buttons(b.obj->getID()))
		{
			const ThingTemplate *what = button.button->m_command == GUI_COMMAND_UNIT_BUILD ? button.button->getThingTemplate() : nullptr;
			const int item = what ? m_catalog.find(*what) : -1;
			if (item < 0 || !m_catalog.items()[(size_t)item].worker || (button.state != ButtonState::Enabled && button.state != ButtonState::CantAfford))
			{
				continue;
			}
			p.kind = Purchase::Kind::Press;
			p.item = item;
			p.cost = BuildAssistant::calcCostToBuild(*what, &s.self, b.obj, -1);
			p.ready = !button.commandPointsShort;
			p.goal = what->getName();
			p.seller = b.obj->getID();
			p.slot = button.slot;
			return p;
		}
	}
	return p;
}

bool AIQuartermaster::offerToBuild(const Scene &s, int item, Purchase &out) const
{
	const Object *builder = nullptr;
	bool free = false;
	for (const AIHoldings::Worker &w : m_have.workers)
	{
		const bool nearer = !builder || (w.free && !free) || (w.free == free && distance(*w.obj->getPosition(), m_have.home) < distance(*builder->getPosition(), m_have.home));
		if (nearer && (w.free || !free))
		{
			builder = w.obj;
			free = w.free;
		}
	}
	const AICatalog::Item &what = m_catalog.items()[(size_t)item];
	const int worker = builder ? m_catalog.find(*builder->getTemplate()) : -1;
	if (!builder)
	{
		// nobody can build now, but what a worker would build tells what he is worth
		if (std::none_of(what.makers.begin(), what.makers.end(), [&](const AICatalog::Offer &o) { return m_catalog.items()[(size_t)o.at].worker && o.button->m_command == GUI_COMMAND_DOZER_CONSTRUCT; }))
		{
			return false;
		}
		out.kind = Purchase::Kind::Build;
		out.item = item;
		out.cost = BuildAssistant::calcCostToBuild(*what.tmpl, &s.self, nullptr, -1);
		out.ready = false;
		return true;
	}
	for (const AICatalog::Offer &o : what.makers)
	{
		if (o.at != worker || o.button->m_command != GUI_COMMAND_DOZER_CONSTRUCT)
		{
			continue;
		}
		out.kind = Purchase::Kind::Build;
		out.item = item;
		out.seller = builder->getID();
		out.slot = o.slot;
		out.cost = BuildAssistant::calcCostToBuild(*what.tmpl, &s.self, builder, -1);
		if (!free) // in a building it builds: no buttons to ask
		{
			out.ready = false;
			return true;
		}
		for (const AIActuator::Button &b : s.act.buttons(builder->getID()))
		{
			if (b.slot == o.slot && (b.state == ButtonState::Enabled || b.state == ButtonState::CantAfford))
			{
				out.ready = true;
				return true;
			}
		}
		return false;
	}
	return false;
}

bool AIQuartermaster::keepsClear(const Coord3D &from, const Coord3D &place, const Coord3D &enemy, int danger, bool going)
{
	const int near = distance(enemy, from);
	// The same way must not be safe when he looks at the map and dangerous one step later, or he turns round again and again: what stops him has to be nearer than what
	// kept him from setting out, and a way that leads out of a danger is one that never comes much nearer to it
	const int least = going ? (int)((long long)danger * kNerve / kPerMille) : danger, slack = going ? 2 * kStepAside : kStepAside;
	return distance(enemy, place) >= least && distanceToWay(enemy, from, place) >= std::min(least, near - slack);
}

bool AIQuartermaster::isSafe(const Scene &s, const Coord3D &from, const Coord3D &place, bool going) const
{
	if (std::any_of(s.shunned.begin(), s.shunned.end(), [&](const Disc &sh) { return distance(sh.centre, place) < sh.radius; }))
	{
		return false;
	}
	return std::all_of(s.dangers.begin(), s.dangers.end(), [&](const Disc &d) { return keepsClear(from, place, d.centre, d.radius, going); });
}

bool AIQuartermaster::findSite(const Scene &s, const std::function<int(const Coord3D &, int)> &worth, float radius, int step, int gap, Purchase &p, Search &last) const
{
	const Coord3D from = *s.logic.findObjectByID(p.seller)->getPosition();
	const ThingTemplate &what = *m_catalog.items()[(size_t)p.item].tmpl;
	p.angle = 0.0f;
	if (last.what == nameOf(p.item) && s.now - last.frame < kSearchHolds
		&& (!last.found || (isSafe(s, from, last.place) && s.act.siteIsLegal(p.seller, what, AIActuator::Target::at(last.place.x, last.place.y, p.angle)))))
	{
		p.place = last.place;
		p.ground = last.ground;
		return last.found;
	}
	last = Search{ nameOf(p.item), s.now, false, {}, 0 };
	const AIBuildSites map(s.logic, s.self, m_have.home, plan.reach);
	const std::vector<AIBuildSites::Site> sites = map.best(radius, step, SIZE_MAX, [&](const Coord3D &place, int ground) {
		int value = worth(place, ground);
		if (s.hasFoe && value > 0)
		{
			const int here = distance(place, m_have.home), there = distance(place, s.foe);
			value = value * std::max(0, 1000 - plan.caution * 2 * here / std::max(1, here + there)) / 1000;
		}
		return value;
	});
	size_t tried = 0, built = 0, dangerous = 0;
	std::vector<Coord3D> failedSpots;
	for (const AIBuildSites::Site &site : sites)
	{
		if (std::any_of(s.buildings.begin(), s.buildings.end(), [&](const Disc &d) { return distance(site.place, d.centre) < d.radius + gap; }))
		{
			++built;
			continue;
		}
		if (!isSafe(s, from, site.place))
		{
			++dangerous;
			continue;
		}
		// Spread site checks across the map: skip points clustered within 80 units of a known illegal slope/forest spot!
		if (std::any_of(failedSpots.begin(), failedSpots.end(), [&](const Coord3D &bad) { return distance(site.place, bad) < 80; }))
		{
			continue;
		}
		if (++tried > kSitesTried)
		{
			break;
		}
		if (s.act.siteIsLegal(p.seller, what, AIActuator::Target::at(site.place.x, site.place.y, p.angle)))
		{
			last.found = true;
			p.place = last.place = site.place;
			p.ground = last.ground = site.ground;
			return true;
		}
		failedSpots.push_back(site.place);
	}
	if (m_journal)
	{
		note(s, "no place for " + what.getName() + ": " + std::to_string(sites.size()) + " worth it, " + std::to_string(built) + " built on, " + std::to_string(dangerous) + " dangerous, " + std::to_string(tried) + " tried");
	}
	return false;
}

AIQuartermaster::Purchase AIQuartermaster::wantFarm(const Scene &s)
{
	for (size_t i = 0; i < m_catalog.items().size(); ++i)
	{
		const AICatalog::Item &item = m_catalog.items()[i];
		Purchase p;
		if (!isFarm(item) || !offerToBuild(s, (int)i, p))
		{
			continue;
		}
		p.goal = item.tmpl->getName();
		if (!p.ready)
		{
			const bool known = m_farmSearch.found && m_farmSearch.what == p.goal;
			p.ground = known ? m_farmSearch.ground : kCommonGround;
			return p; // the place is looked for when a worker is free
		}
		std::vector<int> income(41);
		for (int g = 0; g <= 40; ++g)
		{
			income[(size_t)g] = incomeWith(s, g * 25, 1) - s.income;
		}
		const Coord3D from = *s.logic.findObjectByID(p.seller)->getPosition();
		const int working = kFarmPays - item.seconds * 5;
		auto worth = [&](const Coord3D &place, int ground) {
			return (int)((long long)income[(size_t)(ground / 25)] * std::max(0, working - distance(place, from) / kWalk) / kMinute);
		};
		if (findSite(s, worth, item.claimRadius, 40, 0, p, m_farmSearch))
		{
			return p;
		}
	}
	return Purchase();
}

AIQuartermaster::Purchase AIQuartermaster::wantFactory(const Scene &s)
{
	Purchase best;
	const int toSpend = s.income * plan.armyShare / 1000 - factoryCapacity();
	int standing = 0, rising = 0;
	for (const AIHoldings::Building &b : m_have.buildings)
	{
		(b.finished ? standing : rising) += makesUnits(b.item) ? 1 : 0;
	}
	rising += (int)std::count_if(m_trips.begin(), m_trips.end(), [&](const Trip &t) { return m_catalog.find(t.what) >= 0 && makesUnits(m_catalog.find(t.what)); });
	if (rising > 1 + s.self.getMoney()->countMoney() / kManyLines)
	{
		return best;
	}
	long long bestWorth = 0;
	for (size_t i = 0; i < m_catalog.items().size(); ++i)
	{
		const AICatalog::Item &item = m_catalog.items()[i];
		Purchase p;
		const int busy = item.structure && item.factory ? unitsPerMinuteCost((int)i) : 0;
		if (busy == 0 || !offerToBuild(s, (int)i, p))
		{
			continue;
		}
		// Prefer diverse factory types without picking an expensive siege-only factory (cheapest unit >= 500) as our 1st/2nd early building!
		int cheapestUnit = INT_MAX;
		for (const AICatalog::Item &unit : m_catalog.items())
		{
			for (const AICatalog::Offer &o : unit.makers)
			{
				if (o.at == (int)i && o.button->m_command == GUI_COMMAND_UNIT_BUILD && o.button->m_neededUpgrade.empty() && !unit.worker && !unit.waterOnly)
				{
					cheapestUnit = std::min(cheapestUnit, unit.cost);
				}
			}
		}
		const long long makes = std::max(50, std::min(busy, std::max(300, toSpend)) * kFirstMinutes - p.cost);
		const int copies = m_have.owned[i] + m_have.coming[i];
		const long long earlySiegePenalty = (standing < 2 && s.now < 1200 && cheapestUnit >= 500) ? 250LL : 1000LL;
		const long long costBonus = standing == 0 ? (1000LL * 400 / std::max(300, p.cost)) : 1000LL;
		const long long worth = m_army.factoryRate((int)i) * makes * 1000 / (1000 + (long long)plan.variety * copies) * costBonus / 1000 * earlySiegePenalty / 1000;
		if (worth > bestWorth)
		{
			bestWorth = worth;
			best = p;
		}
	}
	if (best.kind != Purchase::Kind::None)
	{
		best.goal = m_catalog.items()[(size_t)best.item].tmpl->getName();
		if (best.ready && !findFactorySite(s, best))
		{
			return Purchase();
		}
	}
	return best;
}

AIQuartermaster::Purchase AIQuartermaster::wantFortressDefense(const Scene &s, int farms, long long soldiers) const
{
	Purchase best;
	if (!s.directive || !s.directive->emergencyDefense || !m_have.hasHome || farms < 3 || soldiers < 300)
	{
		return best;
	}
	const int maxTowers = std::min(plan.towers, s.now >= 2400 && farms >= 5 ? 2 : 1);
	if (maxTowers <= 0)
	{
		return best;
	}
	const Economy &eco = s.logic.economy();
	int ownedTowers = 0;
	for (const AIHoldings::Building &b : m_have.buildings)
	{
		if (!b.obj || !b.obj->getPosition()) continue;
		const AICatalog::Item &it = m_catalog.items()[(size_t)b.item];
		if (!it.structure || it.wall || !it.income.empty() || makesUnits(b.item)) continue;
		if (eco.templateKindOf(*it.tmpl, "EXPANSION_PAD") || eco.templateKindOf(*it.tmpl, "COMMANDCENTER")
			|| eco.templateKindOf(*it.tmpl, "CASTLE_KEEP") || eco.templateKindOf(*it.tmpl, "BASE_FOUNDATION"))
		{
			continue;
		}
		if (eco.templateKindOf(*it.tmpl, "CAN_ATTACK") && distance(*b.obj->getPosition(), m_have.home) <= 450)
		{
			++ownedTowers;
		}
	}
	if (ownedTowers >= maxTowers)
	{
		return best;
	}
	static const int kUnselectable = ObjectTemplateInfoBuilder::objectStatusIndex("UNSELECTABLE");
	int bestPadScore = INT_MIN;
	for (const AIHoldings::Building &b : m_have.buildings)
	{
		if (!b.finished || !b.obj || !b.obj->getPosition()) continue;
		const ThingTemplate *pt = b.obj->getTemplate();
		if (!pt || !eco.templateKindOf(*pt, "EXPANSION_PAD")) continue;
		if (kUnselectable >= 0 && b.obj->testStatus((unsigned)kUnselectable)) continue;
		for (const AIActuator::Button &btn : s.act.buttons(b.obj->getID()))
		{
			if (!btn.button || btn.button->m_command != GUI_COMMAND_FOUNDATION_CONSTRUCT) continue;
			if (btn.state != ButtonState::Enabled && btn.state != ButtonState::CantAfford) continue;
			const ThingTemplate *what = btn.button->getThingTemplate();
			if (!what || !eco.templateKindOf(*what, "STRUCTURE") || !eco.templateKindOf(*what, "CAN_ATTACK")) continue;
			if (eco.templateKindOf(*what, "WALL_HUB") || eco.templateKindOf(*what, "WALL_SEGMENT") || eco.templateKindOf(*what, "DEFENSIVE_WALL")) continue;
			const int cost = BuildAssistant::calcCostToBuild(*what, &s.self, b.obj, -1);
			if (cost <= 0 || cost > 650) continue;
			const int dFoe = s.hasFoe ? distance(*b.obj->getPosition(), s.foe) : 0;
			const int score = 10000 - dFoe - cost * 2;
			if (score > bestPadScore)
			{
				bestPadScore = score;
				best.kind = Purchase::Kind::Press;
				best.item = m_catalog.find(*what);
				best.seller = b.obj->getID();
				best.slot = btn.slot;
				best.cost = cost;
				best.ready = true;
				best.goal = what->getName();
			}
		}
	}
	return best;
}

bool AIQuartermaster::findFactorySite(const Scene &s, Purchase &p)
{
	const float radius = m_catalog.items()[(size_t)p.item].claimRadius;
	// near home, on ground no farm could use
	auto worth = [&](const Coord3D &place, int ground) { return 4000 - distance(place, m_have.home) - ground / 2; };
	return findSite(s, worth, radius > 0.0f ? radius : 100.0f, 40, plan.gap + 40, p, m_factorySearch);
}

AIQuartermaster::Purchase AIQuartermaster::wantUnit() const
{
	const AIArmyPlanner::Choice &c = m_army.unit();
	Purchase p;
	if (c.kind == AIArmyPlanner::Choice::Kind::Press)
	{
		p.kind = Purchase::Kind::Press;
		p.item = c.item;
		p.cost = c.cost;
		p.ready = c.ready;
		p.goal = c.goal;
		p.seller = c.seller;
		p.slot = c.slot;
	}
	return p;
}

AIQuartermaster::Purchase AIQuartermaster::wantInvestment(const Scene &s)
{
	const AIArmyPlanner::Choice &c = m_army.investment();
	Purchase p;
	if (c.kind == AIArmyPlanner::Choice::Kind::Build)
	{
		if (offerToBuild(s, c.item, p))
		{
			p.goal = m_catalog.items()[(size_t)c.item].tmpl->getName() + " for " + c.goal;
			if (p.ready && !findFactorySite(s, p))
			{
				return Purchase();
			}
		}
	}
	else if (c.kind == AIArmyPlanner::Choice::Kind::Press)
	{
		p.kind = Purchase::Kind::Press;
		p.item = c.item;
		p.cost = c.cost;
		p.ready = c.ready;
		p.goal = c.upgrade ? c.upgrade->getUpgradeName() + " for " + c.goal : c.goal;
		p.seller = c.seller;
		p.slot = c.slot;
	}
	return p;
}

void AIQuartermaster::note(const Scene &s, const std::string &text) const
{
	if (m_journal)
	{
		m_journal(std::to_string(s.now) + " [" + std::to_string(s.self.getMoney()->countMoney()) + " +" + std::to_string(s.income) + " cp " + std::to_string(s.freePoints) + "] " + text);
	}
}

// ---- state -----------------------------------------------------------------------------------------------------------------------------------

void AIQuartermaster::crc(StateHasher &h) const
{
	for (const AIPlan::Field &f : AIPlan::fields())
	{
		h.addI32(plan.*(f.value));
	}
	h.addU32((std::uint32_t)m_roots.size());
	for (const std::string &name : m_roots)
	{
		h.addString(name);
	}
	h.addU32((std::uint32_t)m_sites.size());
	for (const Site &site : m_sites)
	{
		h.addFloat(site.place.x);
		h.addFloat(site.place.y);
		h.addU32(site.frame);
		h.addString(site.what);
		h.addU32((std::uint32_t)site.worker);
		h.addI32(site.shunned);
	}
	h.addU32((std::uint32_t)m_trips.size());
	for (const Trip &t : m_trips)
	{
		h.addU32((std::uint32_t)t.worker);
		h.addString(t.what);
		h.addI32(t.slot);
		h.addI32(t.cost);
		h.addFloat(t.place.x);
		h.addFloat(t.place.y);
		h.addFloat(t.angle);
		h.addU32(t.frame);
	}
	for (const Search *last : { &m_farmSearch, &m_factorySearch })
	{
		h.addString(last->what);
		h.addU32(last->frame);
		h.addBool(last->found);
		h.addFloat(last->place.x);
		h.addFloat(last->place.y);
		h.addI32(last->ground);
	}
	h.addU32((std::uint32_t)m_wish);
	h.addU32((std::uint32_t)m_farms.size());
	for (const ObjectID id : m_farms)
	{
		h.addU32((std::uint32_t)id);
	}
	h.addU32((std::uint32_t)m_burned.size());
	for (const std::uint32_t frame : m_burned)
	{
		h.addU32(frame);
	}
	h.addU32((std::uint32_t)m_muster.size());
	for (const Mustered &m : m_muster)
	{
		h.addU32((std::uint32_t)m.id);
		h.addI32(m.points);
	}
	h.addU32((std::uint32_t)m_fallen.size());
	for (const Fallen &f : m_fallen)
	{
		h.addU32(f.frame);
		h.addI32(f.points);
	}
	h.addU64((std::uint64_t)m_refunded);
	m_purses.crc(h);
}

void AIQuartermaster::xfer(Xfer &x)
{
	for (const AIPlan::Field &f : AIPlan::fields())
	{
		std::int32_t v = plan.*(f.value);
		x.xferInt(&v);
		AIXfer::inRange(v, 0, AIPlan::kMost, "commander: a number of the plan");
		plan.*(f.value) = v;
	}
	AIXfer::strings(x, m_roots);
	x.xferVectorSize(m_sites, 24);
	for (Site &site : m_sites)
	{
		x.xferReal(&site.place.x);
		x.xferReal(&site.place.y);
		x.xferUnsignedInt(&site.frame);
		x.xferAsciiString(&site.what);
		x.xferObjectID(&site.worker);
		std::int32_t shunned = site.shunned;
		x.xferInt(&shunned);
		AIXfer::inRange(shunned, 0, AIPlan::kMost, "commander: how far a building place is shunned");
		site.shunned = shunned;
	}
	x.xferVectorSize(m_trips, 28);
	for (Trip &t : m_trips)
	{
		x.xferObjectID(&t.worker);
		x.xferAsciiString(&t.what);
		std::int32_t slot = t.slot, cost = t.cost;
		x.xferInt(&slot);
		AIXfer::inRange(slot, 0, CommandSet::MAX_BUTTONS - 1, "commander: the button of a building");
		t.slot = slot;
		x.xferInt(&cost);
		AIXfer::inRange(cost, 0, AIPlan::kMost, "commander: the price of a building");
		t.cost = cost;
		x.xferReal(&t.place.x);
		x.xferReal(&t.place.y);
		x.xferReal(&t.angle);
		x.xferUnsignedInt(&t.frame);
	}
	for (Search *last : { &m_farmSearch, &m_factorySearch })
	{
		x.xferAsciiString(&last->what);
		x.xferUnsignedInt(&last->frame);
		x.xferBool(&last->found);
		x.xferReal(&last->place.x);
		x.xferReal(&last->place.y);
		std::int32_t ground = last->ground;
		x.xferInt(&ground);
		AIXfer::inRange(ground, 0, 1000, "commander: the ground of a building place");
		last->ground = ground;
	}
	AIXfer::enumIn(x, m_wish, 0, (int)AIBuildOrder::Step::Worker, "commander: what is bought next");
	x.xferVectorSize(m_farms, 4);
	for (ObjectID &id : m_farms)
	{
		x.xferObjectID(&id);
	}
	x.xferVectorSize(m_burned, 4);
	for (std::uint32_t &frame : m_burned)
	{
		x.xferUnsignedInt(&frame);
	}
	auto pointsOf = [&x](int &points) {
		std::int32_t v = points;
		x.xferInt(&v);
		AIXfer::inRange(v, 0, AIPlan::kMost, "commander: the command points of a squad");
		points = v;
	};
	x.xferVectorSize(m_muster, 8);
	for (Mustered &m : m_muster)
	{
		x.xferObjectID(&m.id);
		pointsOf(m.points);
	}
	x.xferVectorSize(m_fallen, 8);
	for (Fallen &f : m_fallen)
	{
		x.xferUnsignedInt(&f.frame);
		pointsOf(f.points);
	}
	std::int64_t refunded = m_refunded;
	x.xferInt64(&refunded);
	AIXfer::inRange(refunded, 0, 1000000000000LL, "commander: prices that came back");
	m_refunded = refunded;
	m_purses.xfer(x);
	m_catalogReady = false;
}
