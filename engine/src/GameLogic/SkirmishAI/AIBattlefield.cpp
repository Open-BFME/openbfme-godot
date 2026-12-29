// OpenBFME. GPL-3.0. See AIBattlefield.h (Commander v2, phase 4; not a port).

#include "GameLogic/SkirmishAI/AIBattlefield.h"

#include "Common/BuildAssistant.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/PlayerTemplate.h"
#include "Common/SpecialPower.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameClient/ControlBarCommands.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/CommandAvailability.h"
#include "GameLogic/Economy.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/AutoDepositUpdate.h"
#include "GameLogic/Module/GateModules.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/Module/SlavedUpdate.h"
#include "GameLogic/Module/SpellEffectModules.h"
#include "GameLogic/Module/TerrainResourceBehavior.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectFilterMatch.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SkirmishAI/AIArsenal.h"
#include "GameLogic/SkirmishAI/AIFair.h"
#include "GameLogic/SkirmishAI/AIKnowledge.h"

#include <algorithm>
#include <iterator>
#include <map>
#include <tuple>

namespace
{
constexpr int kMapBorder = 80;       // no order nearer to the edge of the map
constexpr int kFlagToHouse = 180;    // a flag belongs to the building within this distance
constexpr int kFoundation = 60;      // and a fortress to the foundation
constexpr int kHoleWorth = 300;      // the cheapest building that comes back
constexpr int kMinute = 300;         // frames
constexpr int kCaptureTypes[2] = { 0x1A, 0x1D }; // SpecialPowerType: the capture powers

bool is(const GameLogic &logic, const ThingTemplate &tt, const char *kind)
{
	return logic.economy().templateKindOf(tt, kind);
}

int resources(long long milli)
{
	return std::max(AIBattlefield::kLeastWorth, (int)(milli / 1000));
}

template <class Data>
const Data *moduleOf(const ThingTemplate &tt)
{
	for (const ThingTemplate::Nugget &n : tt.getFinalOverride()->behaviorModules().nuggets())
	{
		if (const Data *data = dynamic_cast<const Data *>(n.data.get()))
		{
			return data;
		}
	}
	return nullptr;
}

const CommandSet *buttonsOf(const std::string &name)
{
	return TheCommandStore && !name.empty() ? TheCommandStore->findCommandSet(name) : nullptr;
}

bool cannotBeAttacked(const Object *o)
{
	static const int status = ObjectTemplateInfoBuilder::objectStatusIndex("UNATTACKABLE");
	return o && status >= 0 && o->testStatus((unsigned)status);
}

// Some factions' data give the price of a fortress to the foundation it stands on, and none to the fortress
struct Foundation
{
	int x, y, cost;
};

int withFoundation(const std::vector<Foundation> &foundations, int x, int y, int cost)
{
	for (const Foundation &f : foundations)
	{
		cost = AICombatModel::dist2d(x, y, f.x, f.y) <= kFoundation ? std::max(cost, f.cost) : cost;
	}
	return cost;
}

bool offersCapture(const Object &obj)
{
	const CommandSet *set = buttonsOf(obj.getCommandSetName());
	for (int i = 0; set && i < CommandSet::MAX_BUTTONS; ++i)
	{
		const CommandButton *b = set->getCommandButton(i);
		const SpecialPowerTemplate *power = b && b->m_command == GUI_COMMAND_SPECIAL_POWER ? CommandAvailability::specialPowerOf(*b) : nullptr;
		if (power && std::find(std::begin(kCaptureTypes), std::end(kCaptureTypes), power->getSpecialPowerType()) != std::end(kCaptureTypes))
		{
			return true;
		}
	}
	return false;
}

// a building whose only use is to make ships
bool onlyMakesShips(const GameLogic &logic, const ThingTemplate &tt)
{
	const FieldValue *field = tt.getFinalOverride()->findField("CommandSet");
	const std::string *name = field ? std::get_if<std::string>(field) : nullptr;
	const CommandSet *set = name ? buttonsOf(*name) : nullptr;
	bool ships = false;
	for (int i = 0; set && i < CommandSet::MAX_BUTTONS; ++i)
	{
		const CommandButton *b = set->getCommandButton(i);
		if (b && b->m_command == GUI_COMMAND_UNIT_BUILD && b->getThingTemplate())
		{
			if (!AIBattlefield::swimsOnly(logic, *b->getThingTemplate()))
			{
				return false;
			}
			ships = true;
		}
	}
	return ships;
}

// a minute, without the ground a farm needs
int incomeOf(const ThingTemplate &tt)
{
	const auto *deposit = moduleOf<AutoDepositUpdateModuleData>(tt);
	return deposit && deposit->m_depositTiming > 0 ? (int)std::clamp((long long)deposit->m_depositAmount * kMinute / deposit->m_depositTiming, 0LL, 100000LL) : 0;
}

bool shoots(const AICombatModel::Squad &s)
{
	return std::any_of(s.fighter.men.begin(), s.fighter.men.end(), [](const AIArsenal::Man &m) {
		return std::any_of(m.weapons.begin(), m.weapons.end(), [](const AIArsenal::Weapon &w) { return w.ground && !w.hurts.empty(); });
	});
}
} // namespace

bool AIBattlefield::swimsOnly(const GameLogic &logic, const ThingTemplate &tt)
{
	if (is(logic, tt, "SHIP"))
	{
		return true;
	}
	const AIWorld *world = logic.aiWorld();
	if (!world)
	{
		return false;
	}
	unsigned surfaces = 0;
	for (const auto &[condition, slot] : const_cast<AIWorld *>(world)->movementInfo(tt).locomotorSets.slots())
	{
		for (const LocomotorTemplate *way : slot.locomotors)
		{
			surfaces |= way ? (unsigned)way->m_surfaces : 0u;
		}
	}
	return (surfaces & (LOCOMOTORSURFACE_WATER | LOCOMOTORSURFACE_DEEP_WATER)) != 0 && (surfaces & (LOCOMOTORSURFACE_GROUND | LOCOMOTORSURFACE_AIR)) == 0;
}

bool AIBattlefield::isWall(const GameLogic &logic, const ThingTemplate &tt)
{
	return is(logic, tt, "WALL_HUB") || is(logic, tt, "WALL_SEGMENT") || is(logic, tt, "DEFENSIVE_WALL") || is(logic, tt, "WALL_UPGRADE");
}

bool AIBattlefield::isGate(const GameLogic &logic, const ThingTemplate &tt)
{
	return is(logic, tt, "WALL_GATE") || is(logic, tt, "BLOCKING_GATE");
}

bool AIBattlefield::isFortress(const GameLogic &logic, const ThingTemplate &tt)
{
	return is(logic, tt, "COMMANDCENTER"); // CASTLE_KEEP says nothing: the data gives it to farms and lumber mills too
}

bool AIBattlefield::isFixture(const GameLogic &logic, const ThingTemplate &tt)
{
	const auto *slave = moduleOf<SlavedUpdateModuleData>(tt);
	if (slave && slave->m_dieOnMastersDeath && slave->m_leashRange <= 0 && slave->m_guardMaxRange <= 0)
	{
		return true;
	}
	// the engines on a fortress and on the walls are the ones of the field with a LocomotorSet whose Speed is 0
	if (!logic.aiWorld() || is(logic, tt, "STRUCTURE"))
	{
		return false;
	}
	const auto &sets = logic.aiWorld()->movementInfo(tt).locomotorSets.slots();
	return !sets.empty() && std::all_of(sets.begin(), sets.end(), [](const auto &set) { return !(set.second.speed > 0.0f); });
}

bool AIBattlefield::earns(const ThingTemplate &tt)
{
	const auto *ground = moduleOf<TerrainResourceBehaviorModuleData>(tt);
	return ground && ground->m_maxIncome > 0;
}

bool AIBattlefield::countsForVictory(const GameLogic &logic, const ThingTemplate &tt)
{
	const GameLogicSettings &rules = logic.settings();
	if (!rules.victoryRulesLoaded || !rules.victoryStructureFilter)
	{
		return is(logic, tt, "STRUCTURE");
	}
	return ObjectFilterMatch::allowsTemplate(const_cast<GameLogic &>(logic), *rules.victoryStructureFilter, tt);
}

AIBattlefield::AIBattlefield(const GameLogic &logic, const Player &self, const AIKnowledge &known)
{
	GameLogic &reads = const_cast<GameLogic &>(logic); // the data's caches are filled on the way; no state of the game changes
	readBounds(logic);
	readSide(reads, self);
	readKnown(reads, self, known);
}

void AIBattlefield::clamp(int &x, int &y) const
{
	x = std::clamp(x, minX, std::max(minX, maxX));
	y = std::clamp(y, minY, std::max(minY, maxY));
}

void AIBattlefield::readBounds(const GameLogic &logic)
{
	float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
	if (!logic.terrain() || !logic.getActiveExtent(x1, y1))
	{
		const PathfindTerrain *ground = logic.aiWorld() ? logic.aiWorld()->pathfinder().terrainView() : nullptr;
		if (ground)
		{
			ground->getExtent(x0, y0, x1, y1);
		}
	}
	minX = SimMath::truncToInt32(x0) + kMapBorder;
	minY = SimMath::truncToInt32(y0) + kMapBorder;
	maxX = SimMath::truncToInt32(x1) - kMapBorder;
	maxY = SimMath::truncToInt32(y1) - kMapBorder;
}

void AIBattlefield::readSide(GameLogic &logic, const Player &self)
{
	std::vector<Foundation> foundations;
	std::map<const Player *, std::vector<House>> theirs; // the allies' buildings
	for (int i = 0; i < logic.players().getPlayerCount(); ++i)
	{
		const Player *p = logic.players().getNthPlayer(i);
		if (p && p != &self && !p->isDefeated() && p->getPlayerTemplate() && p->getPlayerTemplate()->m_playableSide && self.getRelationship(p) == ALLIES)
		{
			mates.emplace_back().player = i;
			theirs[p];
		}
	}
	for (const Object *o = logic.getFirstObject(); o; o = o->getNextObject())
	{
		if (o->isEffectivelyDead() || !o->getPosition() || !o->getTemplate())
		{
			continue;
		}
		const Player *owner = o->getControllingPlayer();
		const auto mate = owner && owner != &self ? theirs.find(owner) : theirs.end();
		if (owner != &self && mate == theirs.end())
		{
			continue;
		}
		const bool mine = owner == &self;
		std::vector<House> &to = mine ? houses : mate->second;
		const ThingTemplate &tt = *o->getTemplate();
		if (!o->isUnderConstruction())
		{
			UpgradeMaskType held = o->getUpgradeMask();
			held.orWith(owner->getCompletedUpgradeMask());
		}
		if (is(logic, tt, "STRUCTURE"))
		{
			if (is(logic, tt, "EXPANSION_PAD") || is(logic, tt, "BASE_FOUNDATION"))
			{
				foundations.push_back(Foundation{ SimMath::truncToInt32(o->getPosition()->x), SimMath::truncToInt32(o->getPosition()->y), (int)BuildAssistant::buildCost(tt) });
				continue;
			}
			House h;
			h.id = o->getID();
			h.squad = AICombatModel::fromOwnObject(logic, *owner, *o);
			h.x = h.squad.x;
			h.y = h.squad.y;
			h.cost = (int)BuildAssistant::buildCost(tt);
			h.farm = earns(tt);
			h.fortress = isFortress(logic, tt);
			h.factory = o->getProductionUpdate() != nullptr;
			h.finished = !o->isUnderConstruction();
			if (!h.finished)
			{
				h.risen = std::clamp(SimMath::truncToInt32(SimMath::mulf32(o->getConstructionPercent(), 10.0f)), 0, 1000);
				h.refund = std::max(0, SimMath::truncToInt32(o->getBuildCostPaid()));
			}
			h.counts = countsForVictory(logic, tt);
			h.earning = std::clamp(SimMath::truncToInt32(SimMath::mulf32(logic.economy().productionMoneyProduct(*o), 1000.0f)), 0, AIKnowledge::kMostEarning);
			h.armed = h.finished && shoots(h.squad);
			to.push_back(std::move(h));
			continue;
		}
		const bool fights = is(logic, tt, "HORDE") || is(logic, tt, "HERO") || is(logic, tt, "CAN_ATTACK");
		if (!fights || !o->getAIUpdateInterface() || o->getContainedBy() || is(logic, tt, "DOZER") || is(logic, tt, "HORDE_MEMBER") || is(logic, tt, "IMMOBILE")
			|| is(logic, tt, "UNATTACKABLE") || swimsOnly(logic, tt))
		{
			continue;
		}
		if (isFixture(logic, tt))
		{
			House h;
			h.id = o->getID();
			h.squad = AICombatModel::fromOwnObject(logic, *owner, *o);
			h.squad.isStructure = true;
			h.x = h.squad.x;
			h.y = h.squad.y;
			h.cost = kLeastWorth;
			h.finished = true;
			h.armed = shoots(h.squad);
			to.push_back(std::move(h));
			continue;
		}
		Own u;
		u.obj = o;
		u.squad = AICombatModel::fromOwnObject(logic, *owner, *o);
		u.worth = resources(u.squad.value);
		u.siege = is(logic, tt, "SIEGEENGINE") || u.squad.minRange > 0;
		u.captures = mine && !u.siege && !u.squad.isHero && offersCapture(*o);
		(mine ? own : friends).push_back(std::move(u));
	}
	std::sort(own.begin(), own.end(), [](const Own &a, const Own &b) { return a.squad.id < b.squad.id; });
	std::sort(friends.begin(), friends.end(), [](const Own &a, const Own &b) { return a.squad.id < b.squad.id; });
	// home is the fortress; when there is none, the dearest of the buildings that keep us in the game: a captured inn at the enemy's door is no home
	auto settle = [&](std::vector<House> &all, bool &has, int &x, int &y) {
		std::sort(all.begin(), all.end(), [](const House &a, const House &b) { return a.id < b.id; });
		const House *home = nullptr;
		auto rank = [](const House &h) { return std::make_tuple(h.finished && h.fortress, h.finished && h.counts, h.finished, h.cost); };
		for (House &h : all)
		{
			h.cost = h.fortress ? withFoundation(foundations, h.x, h.y, h.cost) : h.cost;
			home = !home || rank(h) > rank(*home) ? &h : home;
		}
		if (home)
		{
			has = true;
			x = home->x;
			y = home->y;
		}
	};
	settle(houses, hasHome, homeX, homeY);
	for (Mate &m : mates)
	{
		std::vector<House> &his = theirs[logic.players().getNthPlayer(m.player)];
		settle(his, m.hasHome, m.homeX, m.homeY);
		std::move(his.begin(), his.end(), std::back_inserter(mateHouses));
	}
}

void AIBattlefield::readKnown(GameLogic &logic, const Player &self, const AIKnowledge &known)
{
	const std::uint32_t now = logic.getFrame();
	std::vector<Foundation> foundations;
	for (const auto &[id, r] : known.records())
	{
		if (!r.tmpl)
		{
			continue;
		}
		const ThingTemplate &tt = *r.tmpl;
		const bool visible = r.state == AIKnowledge::State::Visible;
		const int x = SimMath::truncToInt32(r.position.x), y = SimMath::truncToInt32(r.position.y);
		if (r.kind == AIKnowledge::Kind::Pickup)
		{
			prizes.push_back(Prize{ id, x, y });
			continue;
		}
		const Player *owner = r.owner >= 0 && r.owner < logic.players().getPlayerCount() ? logic.players().getNthPlayer(r.owner) : nullptr;
		const bool hostile = owner && self.getRelationship(owner->getDefaultTeam()) == ENEMIES;
		if (hostile && owner->isDefeated())
		{
			continue; // the game tells everybody, and all he had fell with him
		}
		const bool plays = hostile && owner->getPlayerTemplate() && owner->getPlayerTemplate()->m_playableSide;
		if (plays && !r.underConstruction && (visible || r.kind == AIKnowledge::Kind::Structure))
		{
		}
		if (r.kind == AIKnowledge::Kind::Structure)
		{
			if (is(logic, tt, "CAPTURABLE") && !is(logic, tt, "IMMUNE_TO_CAPTURE"))
			{
				if (!onlyMakesShips(logic, tt))
				{
					flags.push_back(Flag{ id, x, y, visible, incomeOf(tt), hostile });
				}
				continue;
			}
			if (!hostile || is(logic, tt, "UNATTACKABLE") || is(logic, tt, "EXPANSION_PAD") || is(logic, tt, "BASE_FOUNDATION"))
			{
				if (hostile && is(logic, tt, "BASE_FOUNDATION"))
				{
					foundations.push_back(Foundation{ x, y, (int)BuildAssistant::buildCost(tt) });
				}
				continue;
			}
			const bool hole = is(logic, tt, "REBUILD_HOLE");
			if (hole && (!plays || (visible && cannotBeAttacked(logic.findObjectByID(id)))))
			{
				continue; // a lair gives its prize once; and while the building grows, that is what can be hit
			}
			if (!plays)
			{
				lairs.push_back(Lair{ id, x, y, AICombatModel::fromKnownEnemy(logic, self, id, r) });
				continue;
			}
			Target t;
			t.gate = isGate(logic, tt);
			if (t.gate && visible)
			{
				const Object *o = logic.findObjectByID(id);
				const GateOpenAndCloseBehavior *door = o ? GateOpenAndCloseBehavior::findGate(*o) : nullptr;
				if (door && door->isOpen())
				{
					continue; // no obstacle, and nobody loses the game with it
				}
			}
			t.id = id;
			t.owner = r.owner;
			t.x = x;
			t.y = y;
			t.hole = hole;
			t.cost = std::max(hole ? kHoleWorth : kLeastWorth, (int)BuildAssistant::buildCost(tt));
			t.permille = std::clamp(r.permille > 0 ? r.permille : 1000, 1, 1000);
			t.earning = r.earning;
			t.visible = visible;
			t.farm = earns(tt);
			t.factory = moduleOf<ProductionUpdateModuleData>(tt) != nullptr;
			t.fortress = isFortress(logic, tt);
			t.wall = isWall(logic, tt);
			t.counts = countsForVictory(logic, tt);
			t.squad = AICombatModel::fromKnownEnemy(logic, self, id, r);
			t.armed = !r.underConstruction && shoots(t.squad);
			targets.push_back(std::move(t));
			continue;
		}
		if (!hostile || is(logic, tt, "HORDE_MEMBER") || is(logic, tt, "UNATTACKABLE") || is(logic, tt, "DOZER") || (!plays && !visible))
		{
			continue;
		}
		if (plays && isFixture(logic, tt))
		{
			if (r.placeEmpty)
			{
				continue; // it cannot have gone anywhere
			}
			Target t;
			t.id = id;
			t.owner = r.owner;
			t.x = x;
			t.y = y;
			t.cost = kLeastWorth; // it goes with its building, and that is worth more
			t.visible = visible;
			t.squad = AICombatModel::fromKnownEnemy(logic, self, id, r);
			t.squad.isStructure = true;
			t.armed = shoots(t.squad);
			targets.push_back(std::move(t));
			continue;
		}
		Foe f;
		f.id = id;
		f.owner = r.owner;
		f.squad = AICombatModel::fromKnownEnemy(logic, self, id, r);
		f.worth = resources(f.squad.value);
		f.visible = visible;
		f.age = visible ? 0 : now - std::min(now, r.lastSeen);
		f.placeEmpty = r.placeEmpty;
		(plays ? foes : creeps).push_back(std::move(f));
	}
	for (Target &t : targets)
	{
		t.cost = t.fortress ? withFoundation(foundations, t.x, t.y, t.cost) : t.cost;
	}
	for (Flag &flag : flags) // a flag has no income of its own: the building beside it has
	{
		for (const auto &[id, r] : known.records())
		{
			const int x = SimMath::truncToInt32(r.position.x), y = SimMath::truncToInt32(r.position.y);
			if (r.tmpl && r.kind == AIKnowledge::Kind::Structure && AICombatModel::dist2d(flag.x, flag.y, x, y) <= kFlagToHouse)
			{
				flag.income = std::max(flag.income, incomeOf(*r.tmpl));
			}
		}
	}
}
