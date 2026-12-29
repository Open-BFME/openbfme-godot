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
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/Module/TerrainResourceBehavior.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectFilterMatch.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SkirmishAI/AIActuator.h"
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
constexpr int kMinute = 300;          // frames
constexpr int kPurchasesPerLook = 6;
constexpr std::uint32_t kStillThere = 1500;  // frames an enemy who left sight is taken to be where he was
constexpr std::uint32_t kSiteShunned = 1500; // frames nobody builds where a building did not come to stand
constexpr int kWalk = 10;             // world units a worker walks in a frame, roughly: only the order of the sites depends on it
constexpr size_t kSitesTried = 200;
constexpr std::uint32_t kSearchHolds = 25; // frames until a place is looked for again
constexpr int kFirstMinutes = 3;      // in which a new production building has to be worth its price
constexpr int kFewPoints = 50;        // command points: with fewer free ones they do not become dearer still
constexpr int kSoon = 20;             // seconds: what a purse is expected to have by then is as good as there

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

const TerrainResourceBehavior *farmOf(const Object &obj)
{
	return dynamic_cast<const TerrainResourceBehavior *>(obj.findModule("TerrainResourceBehavior"));
}
} // namespace

const std::vector<AIPlan::Field> &AIPlan::fields()
{
	static const std::vector<Field> all = {
		{ "openingFarms", &AIPlan::openingFarms },
		{ "guardShare", &AIPlan::guardShare },
		{ "guardFrom", &AIPlan::guardFrom },
		{ "guardHaste", &AIPlan::guardHaste },
		{ "armyShare", &AIPlan::armyShare },
		{ "laterShare", &AIPlan::laterShare },
		{ "farmHorizon", &AIPlan::farmHorizon },
		{ "farmGain", &AIPlan::farmGain },
		{ "pointHorizon", &AIPlan::pointHorizon },
		{ "commandPointWorth", &AIPlan::commandPointWorth },
		{ "workers", &AIPlan::workers },
		{ "patience", &AIPlan::patience },
		{ "caution", &AIPlan::caution },
		{ "reach", &AIPlan::reach },
		{ "danger", &AIPlan::danger },
		{ "gap", &AIPlan::gap },
		{ "factoryLoad", &AIPlan::factoryLoad },
		{ "armyHorizon", &AIPlan::armyHorizon },
		{ "heroReserve", &AIPlan::heroReserve },
		{ "heroWorth", &AIPlan::heroWorth },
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
		{ "healWorth", &AIPlan::healWorth },
	};
	return all;
}

// ---- the turn --------------------------------------------------------------------------------------------------------------------------------

void AIQuartermaster::think(const GameLogic &logic, const Player &self, const AIKnowledge &known, AIActuator &act)
{
	Scene s{ logic, self, known, act };
	s.now = logic.getFrame();
	if ((s.now + (std::uint32_t)self.getPlayerIndex()) % kEvery != 0)
	{
		return;
	}
	refreshCatalog(logic, self);
	if (!m_have.hasHome)
	{
		return;
	}
	checkSites(s);
	lookAround(s, known);
	finishRising(s);
	for (int i = 0; i < kPurchasesPerLook && spend(s); ++i)
	{
		m_have.scan(logic, self, m_catalog);
	}
	for (const std::string &deed : AISpellbook(logic, self, plan, act).think(m_catalog, m_have))
	{
		note(s, deed);
	}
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
		const bool there = r.state != AIKnowledge::State::Lost || (!r.placeEmpty && s.now - r.lastSeen < kStillThere);
		if (there && r.kind != AIKnowledge::Kind::Pickup && owner && s.self.getRelationship(owner) == ENEMIES)
		{
			s.dangers.push_back(Disc{ r.position, plan.danger });
		}
	}
	for (const Site &site : m_sites)
	{
		if (site.what.empty())
		{
			s.dangers.push_back(Disc{ site.place, site.shunned });
		}
	}
	for (const AIHoldings::Building &b : m_have.buildings)
	{
		s.buildings.push_back(Disc{ *b.obj->getPosition(), groundRadius(*b.obj) });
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
	m_have.scan(logic, self, m_catalog);
	while (!m_have.unknown.empty())
	{
		m_roots.insert(m_roots.end(), m_have.unknown.begin(), m_have.unknown.end());
		m_catalog.build(logic, faction, m_roots);
		m_have.scan(logic, self, m_catalog);
	}
}

// an order to build is only an order: the worker may die on the way, or find the place taken
void AIQuartermaster::checkSites(const Scene &s)
{
	for (Site &site : m_sites)
	{
		if (site.what.empty())
		{
			continue;
		}
		const bool stands = std::any_of(m_have.buildings.begin(), m_have.buildings.end(), [&](const AIHoldings::Building &b) { return nameOf(b.item) == site.what && distance(*b.obj->getPosition(), site.place) < 60; });
		if (!stands)
		{
			const bool died = !std::any_of(m_have.workers.begin(), m_have.workers.end(), [&](const AIHoldings::Worker &w) { return w.obj->getID() == site.worker; });
			site.what.clear();
			site.frame = s.now;
			site.shunned = died ? plan.danger : 100;
			note(s, "nothing came to stand at " + at(site.place) + (died ? ", the worker died" : ""));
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

// a rising building whose worker is gone
void AIQuartermaster::finishRising(const Scene &s)
{
	for (const AIHoldings::Building &b : m_have.buildings)
	{
		if (b.finished || b.planned || std::any_of(m_have.workers.begin(), m_have.workers.end(), [&](const AIHoldings::Worker &w) { return w.builds == b.obj->getID(); }))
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
}

// ---- what comes in ---------------------------------------------------------------------------------------------------------------------------

// TerrainResourceBehavior::update's arithmetic in per mille, for the farms that stand or rise and `extraFarms` more with `extraGround` each
int AIQuartermaster::incomeWith(const Scene &s, int extraGround, int extraFarms) const
{
	struct Farm
	{
		int amount, interval, ground;
		bool counts;
	};
	std::vector<Farm> farms;
	const PlayerTemplate &side = *s.self.getPlayerTemplate();
	const ObjectFilter *counted = side.m_resourceModifierObjectFilter.get();
	int minute = 0, many = 0;
	const AICatalog::Income *typical = nullptr;
	for (const AIHoldings::Building &b : m_have.buildings)
	{
		for (const AICatalog::Income &in : m_catalog.items()[(size_t)b.item].income)
		{
			const TerrainResourceBehavior *farm = in.radius > 0.0f ? farmOf(*b.obj) : nullptr;
			if (!farm)
			{
				minute += b.finished ? in.amount * kMinute / (int)in.interval : 0;
				continue;
			}
			typical = &in;
			const bool counts = ObjectFilterMatch::isValid(counted) && ObjectFilterMatch::allows(b.obj->logic(), *counted, *b.obj, &s.self);
			many += counts ? 1 : 0;
			farms.push_back(Farm{ in.amount, (int)in.interval, permille(farm->claimShare()), counts });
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
		farms.push_back(Farm{ typical->amount, (int)typical->interval, extraGround, true });
		++many;
	}
	const std::vector<int> &factors = side.m_resourceModifierValues;
	const int last = (int)factors.size() - 1;
	const int factor = last < 0 ? 100 : (many <= last ? factors[(size_t)many] : std::max(0, factors.back() - 2 * (many - last - 1)));
	for (const Farm &f : farms)
	{
		const int amount = ceilDiv(f.amount * f.ground, 1000);
		minute += amount > 0 ? std::max(1, ceilDiv(amount * (f.counts ? factor : 100), 100)) * kMinute / f.interval : 0;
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

// what the units of a production building cost in a minute of work: its cheapest way to stay busy
int AIQuartermaster::unitsPerMinuteCost(int factoryItem) const
{
	int most = 0;
	for (const AICatalog::Item &unit : m_catalog.items())
	{
		for (const AICatalog::Offer &o : unit.makers)
		{
			if (o.at == factoryItem && o.button->m_command == GUI_COMMAND_UNIT_BUILD && o.button->m_neededUpgrade.empty() && !unit.worker && unit.seconds > 0)
			{
				most = std::max(most, unit.cost * 60 / unit.seconds);
			}
		}
	}
	return most;
}

// ---- what to buy -----------------------------------------------------------------------------------------------------------------------------

// thousandths of a resource for a command point: what the army's money of the horizon comes to for each free one, above what a unit costs for each of its own
int AIQuartermaster::pointPrice(const Scene &s) const
{
	const long long money = (long long)s.self.getMoney()->countMoney() + (long long)s.income * plan.armyShare / 1000 * plan.pointHorizon / kMinute;
	const long long each = money * 1000 / std::max(kFewPoints, s.freePoints + s.pointsRising) - m_catalog.pointCost();
	return (int)std::clamp(each * plan.commandPointWorth / 1000, 0LL, 1000000LL);
}

int AIQuartermaster::factoryCapacity() const
{
	int capacity = 0;
	for (const AIHoldings::Building &b : m_have.buildings)
	{
		capacity += makesUnits(b.item) ? unitsPerMinuteCost(b.item) : 0;
	}
	return capacity;
}

bool AIQuartermaster::spend(Scene &s)
{
	s.income = incomeWith(s, 0, 0);
	s.freePoints = s.self.commandPointLimit() - s.self.commandPoints().getUsage();
	s.pointsRising = 0;
	int farms = 0, farmsRising = 0;
	long long soldiers = 0; // resources
	for (const AIHoldings::Unit &u : m_have.units)
	{
		soldiers += ArmyValue::milliValue(*u.obj) / 1000;
	}
	for (size_t i = 0; i < m_catalog.items().size(); ++i)
	{
		const AICatalog::Item &item = m_catalog.items()[i];
		if (!item.structure)
		{
			s.freePoints -= item.commandPoints * m_have.coming[i];
			soldiers += item.worker ? 0 : (long long)item.cost * m_have.coming[i];
		}
		else if (item.claimRadius > 0.0f && !item.income.empty())
		{
			farms += m_have.owned[i] + m_have.coming[i];
			farmsRising += m_have.coming[i];
		}
		s.pointsRising += item.commandPointBonus * m_have.coming[i];
	}
	s.pointsRising = std::min(s.pointsRising, std::max(0, s.self.commandPoints().getCap() - s.self.commandPointLimit()));
	const int money = (int)s.self.getMoney()->countMoney();
	constexpr AIPurses::Purse Economy = AIPurses::Economy, Units = AIPurses::Units, Later = AIPurses::Later;
	std::array<Purchase, AIPurses::COUNT> wants;
	wants[Economy] = wantForEconomy(s);
	const bool noFarm = wants[Economy].kind == Purchase::Kind::None, opening = farms < plan.openingFarms && !noFarm;
	const long long earned = s.self.getScoreKeeper().moneyEarned();
	const bool exposed = soldiers * 1000 < std::max(0LL, earned - plan.guardFrom) * plan.guardShare;
	AIPurses::Shares shares{ 1000, 0, 0 };
	if (!opening || exposed)
	{
		const int army = noFarm ? 1000 : opening ? plan.guardHaste : plan.armyShare;
		AIArmyPlanner::Means means;
		means.income = s.income * army / 1000;
		means.saving = exposed ? 0 : means.income * plan.laterShare / 1000;
		means.saved = (int)m_purses.holds(Later);
		means.minute = means.income - means.saving;
		means.spare = (int)m_purses.holds(Units);
		means.freePoints = s.freePoints;
		means.pointsRising = s.pointsRising;
		means.pointPrice = pointPrice(s);
		means.growing = s.self.commandPointLimit() < s.self.commandPoints().getCap() && (!noFarm || farmsRising > 0);
		m_army.look(m_have.buildings.front().obj->logic(), s.self, s.known, m_catalog, m_have, s.act, plan, means);
		const bool saves = !exposed && m_army.investment().kind != AIArmyPlanner::Choice::Kind::None && m_army.investment().rate > m_army.unitRate();
		const int later = !saves ? 0 : m_army.reserves() ? army : army * plan.laterShare / 1000;
		shares = { noFarm ? 0 : 1000 - army, army - later, later };
		s.unitIncome = opening ? s.income * plan.guardShare / 1000 : means.income - means.income * plan.laterShare / 1000; // the buildings have to be fed while it saves, too
		wants[Later] = exposed ? Purchase() : wantInvestment(s);
		wants[Units] = saves && m_army.reserves() ? Purchase() : wantForUnits(s);
	}
	AIPurses::Room prices{};
	for (size_t p = 0; p < prices.size(); ++p)
	{
		prices[p] = wants[p].kind != Purchase::Kind::None ? wants[p].cost : 0;
	}
	AIPurses::Room room = prices;
	room[Later] = room[Later] > 0 ? std::max(room[Later], m_purses.holds(Later)) : 0;             // savings stay when the plans change
	m_purses.settle(money, shares, prices, room);
	for (AIPurses::Purse p : { Units, Economy, Later })
	{
		// a building with nothing to do takes any money there is: how many buildings there are decides what goes to units, not who saves faster
		const long long most = p == Units && wants[p].kind == Purchase::Kind::Press ? money : m_purses.canSpend(p);
		if (wants[p].kind != Purchase::Kind::None && wants[p].ready && wants[p].cost <= most)
		{
			return carryOut(s, wants[p], p);
		}
	}
	const bool noHands = std::any_of(wants.begin(), wants.end(), [&](const Purchase &p) { return p.kind == Purchase::Kind::Build && !p.ready && p.cost <= money; });
	const bool hiring = wants[Economy].kind == Purchase::Kind::Press;
	m_handsShort = noHands ? std::min(m_handsShort + 1, AIPlan::kMost) : (hiring ? m_handsShort : 0);
	if (m_journal)
	{
		std::string text = "waits:";
		for (AIPurses::Purse p : { Economy, Units, Later })
		{
			const Purchase &w = wants[p];
			text += (p == Economy ? " " : ", ") + (w.kind == Purchase::Kind::None ? std::string("nothing") : w.goal + " at " + std::to_string(w.cost) + (w.ready ? "" : " (not yet)"));
		}
		if (text != m_lastWants)
		{
			m_lastWants = text;
			note(s, text);
		}
	}
	return false;
}

bool AIQuartermaster::carryOut(Scene &s, const Purchase &p, AIPurses::Purse from)
{
	if (p.kind == Purchase::Kind::Build)
	{
		m_farmSearch = m_factorySearch = Search(); // the ground will not be what it was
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
	m_handsShort = from == AIPurses::Economy ? 0 : m_handsShort;
	return true;
}

AIQuartermaster::Purchase AIQuartermaster::wantForEconomy(const Scene &s)
{
	const Purchase worker = wantWorker(s);
	return worker.ready ? worker : wantFarm(s);
}

AIQuartermaster::Purchase AIQuartermaster::wantForUnits(const Scene &s)
{
	const Purchase unit = wantUnit();
	return unit.kind != Purchase::Kind::None ? unit : wantFactory(s);
}

AIQuartermaster::Purchase AIQuartermaster::wantWorker(const Scene &s)
{
	Purchase p;
	int workers = 0;
	for (size_t i = 0; i < m_catalog.items().size(); ++i)
	{
		workers += m_catalog.items()[i].worker ? m_have.owned[i] + m_have.coming[i] : 0;
	}
	if (workers >= plan.workers && m_handsShort < plan.patience)
	{
		return p;
	}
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
	if (!builder)
	{
		return false;
	}
	const AICatalog::Item &what = m_catalog.items()[(size_t)item];
	const int worker = m_catalog.find(*builder->getTemplate());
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

bool AIQuartermaster::isSafe(const Scene &s, const Coord3D &from, const Coord3D &place) const
{
	return std::none_of(s.dangers.begin(), s.dangers.end(), [&](const Disc &d) {
		// who is in a danger already gets out of it on any way
		return (distance(d.centre, from) < d.radius ? distance(d.centre, place) : distanceToWay(d.centre, from, place)) < d.radius;
	});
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
		return last.found;
	}
	last = Search{ nameOf(p.item), s.now, false, {} };
	const AIBuildSites map(s.logic, s.self, m_have.home, plan.reach);
	const std::vector<AIBuildSites::Site> sites = map.best(radius, step, SIZE_MAX, [&](const Coord3D &place, int ground) {
		int value = worth(place, ground);
		if (value > 0 && s.hasFoe)
		{
			const int here = distance(place, m_have.home), there = distance(place, s.foe);
			value = value * std::max(0, 1000 - plan.caution * 2 * here / std::max(1, here + there)) / 1000;
		}
		return value;
	});
	size_t tried = 0, built = 0, dangerous = 0;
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
		if (++tried > kSitesTried)
		{
			break;
		}
		if (s.act.siteIsLegal(p.seller, what, AIActuator::Target::at(site.place.x, site.place.y, p.angle)))
		{
			last.found = true;
			p.place = last.place = site.place;
			return true;
		}
	}
	if (m_journal)
	{
		note(s, "no place for " + what.getName() + ": " + std::to_string(sites.size()) + " worth it, " + std::to_string(built) + " built on, " + std::to_string(dangerous) + " dangerous, " + std::to_string(tried) + " tried");
	}
	return false;
}

AIQuartermaster::Purchase AIQuartermaster::wantFarm(const Scene &s)
{
	Purchase best;
	for (size_t i = 0; i < m_catalog.items().size(); ++i)
	{
		const AICatalog::Item &item = m_catalog.items()[i];
		Purchase p;
		if (!item.structure || item.income.empty() || !(item.claimRadius > 0.0f) || !offerToBuild(s, (int)i, p))
		{
			continue;
		}
		// what it earns within the horizon, the way and the work taken off
		const int wanted = p.cost * plan.farmGain / 1000;
		const int points = std::min(item.commandPointBonus, std::max(0, s.self.commandPoints().getCap() - s.self.commandPointLimit()));
		const int helps = (int)((long long)points * pointPrice(s) / 1000);
		const int working = plan.farmHorizon - item.seconds * 5;
		auto earns = [&](int ground, int far) { return (incomeWith(s, ground, 1) - s.income) * std::max(0, working - far / kWalk) / kMinute; };
		if (earns(1000, 0) + helps < wanted)
		{
			continue; // not even on the best ground
		}
		p.goal = item.tmpl->getName();
		if (!p.ready)
		{
			return p; // the money for it is kept; the place is looked for when a worker is free
		}
		std::vector<int> income(41);
		for (int g = 0; g <= 40; ++g)
		{
			income[(size_t)g] = incomeWith(s, g * 25, 1) - s.income;
		}
		const Coord3D from = *s.logic.findObjectByID(p.seller)->getPosition();
		auto worth = [&](const Coord3D &place, int ground) {
			const int earned = income[(size_t)(ground / 25)] * std::max(0, working - distance(place, from) / kWalk) / kMinute;
			return earned + helps >= wanted ? earned + helps : 0;
		};
		if (findSite(s, worth, item.claimRadius, 40, 0, p, m_farmSearch))
		{
			return p;
		}
	}
	return best;
}

AIQuartermaster::Purchase AIQuartermaster::wantFactory(const Scene &s)
{
	Purchase best;
	const int capacity = factoryCapacity(), toSpend = s.unitIncome;
	int standing = 0, rising = 0, idle = 0;
	for (const AIHoldings::Building &b : m_have.buildings)
	{
		if (!makesUnits(b.item))
		{
			continue;
		}
		++(b.finished ? standing : rising);
		const ProductionUpdateInterface *queue = b.obj->getProductionUpdate();
		idle += b.finished && queue && !queue->firstProduction() ? 1 : 0;
	}
	const bool full = m_purses.holds(AIPurses::Units) >= capacity * kSoon / 60 + 300; // more comes in than the buildings can spend
	if (rising > 0 || (standing > 0 && idle > 0))
	{
		return best;
	}
	long long bestWorth = 0;
	for (size_t i = 0; i < m_catalog.items().size(); ++i)
	{
		const AICatalog::Item &item = m_catalog.items()[i];
		Purchase p;
		const int busy = item.structure && item.factory ? unitsPerMinuteCost((int)i) : 0;
		const bool fed = (long long)toSpend * 1000 >= (long long)(capacity + busy) * plan.factoryLoad;
		if (busy == 0 || (standing > 0 && !full && !fed) || !offerToBuild(s, (int)i, p))
		{
			continue;
		}
		// what it makes of the money of its first minutes, its own price taken off
		const long long makes = std::max(50, std::min(busy, std::max(300, toSpend - capacity)) * kFirstMinutes - p.cost);
		const long long worth = m_army.factoryRate((int)i) * makes / (3 + m_have.owned[i]);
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
	for (const Search *last : { &m_farmSearch, &m_factorySearch })
	{
		h.addString(last->what);
		h.addU32(last->frame);
		h.addBool(last->found);
		h.addFloat(last->place.x);
		h.addFloat(last->place.y);
	}
	h.addI32(m_handsShort);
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
	x.xferVectorSize(m_sites, 21); // the place, the frame, an empty name (its length byte), the worker, the distance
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
	for (Search *last : { &m_farmSearch, &m_factorySearch })
	{
		x.xferAsciiString(&last->what);
		x.xferUnsignedInt(&last->frame);
		x.xferBool(&last->found);
		x.xferReal(&last->place.x);
		x.xferReal(&last->place.y);
	}
	std::int32_t handsShort = m_handsShort;
	x.xferInt(&handsShort);
	AIXfer::inRange(handsShort, 0, AIPlan::kMost, "commander: how long hands have been short");
	m_handsShort = handsShort;
	m_purses.xfer(x);
	m_catalogReady = false;
}
