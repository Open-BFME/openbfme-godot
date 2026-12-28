// OpenBFME. GPL-3.0.
// See AIBuildTactics.h for the binary facts; each function cites the RW / BFME2 function it ports.

#include "GameLogic/SkirmishAI/AIBuildTactics.h"

#include "Common/BuildAssistant.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/StateHash.h"
#include "Common/Thing/KindOfTokens.h"
#include "Common/Thing/ThingFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameClient/ControlBarCommands.h"
#include "GameLogic/BuildPlacement.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Map/TerrainTrees.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SkirmishAI/AIBaseBuilder.h"
#include "GameLogic/SkirmishAI/AIStatCollector.h"
#include "GameLogic/SkirmishAI/AITacticalAI.h"
#include "GameLogic/SkirmishAI/SkirmishAIData.h"
#include "GameLogic/SkirmishAI/SkirmishAIEditionRules.h"
#include "GameLogic/SkirmishAI/SkirmishAIManager.h"
#include "Libraries/WWVegas/WWMath/quat.h"

#include <algorithm>
#include <set>
#include <string>

namespace
{
using AIBuildTactics::Kind;
using AIBuildTactics::Outcome;

constexpr std::uint32_t kNow = 0xFFFFFFFFu;
constexpr std::uint32_t kFps = 5;                   // RW 0xD9F608
constexpr std::uint32_t kStartFrames = kFps * 30;   // RW 0xDEBE94 / 0xDEBEC0 / 0xDEBED8, BFME2 0xE0641C
constexpr std::uint32_t kPrototypeDelay = kFps * 2; // RW 0x9B5489 / 0x9BA46F: lea eax, [eax + ecx * 2]
constexpr std::uint32_t kScanFrames = kFps * 2;     // BFME2 0xE06420
constexpr std::uint32_t kMoveFrames = kFps;         // BFME2 0xE06424
constexpr int kTargetlessType = 4;                  // team + 0x2CC (AITARGET TARGETLESS)
constexpr int kDefensiveTarget = 1;                 // AITARGET DEFENSIVE
constexpr unsigned kLegalOptions = 0x85;            // terrain, object overlap, fogged objects ignored
constexpr float kTwoPi = 6.28318548202514648f;      // RW 0xBDD38C

// one row per tactic: the counter (RW 0xDEBED4 / 0xDEBEBC / 0xDEBE88) and the source file of the draws
struct Names
{
	const char *running;
	const char *file;
};
const Names kNames[AIBuildTactics::KIND_COUNT] = { { "AIStructureCreep_IsRunning", "AIStructureCreepTactic.cpp" },
	{ "AILumberMillBuild_IsRunning", "AILumberMillBuildTactic.cpp" }, { "AIFarmBuilder_IsRunning", "AIFarmBuilderTactic.cpp" } };

struct Kinds
{
	int canAttack = KindOfTokens::indexOf("CAN_ATTACK"), structure = KindOfTokens::indexOf("STRUCTURE"), hero = KindOfTokens::indexOf("HERO"),
		garrison = KindOfTokens::indexOf("GARRISON"), linkedToFlag = KindOfTokens::indexOf("LINKED_TO_FLAG"),
		supplyCenter = KindOfTokens::indexOf("SUPPLY_GATHERING_CENTER");
};

const Kinds &kinds()
{
	static const Kinds k;
	return k;
}

bool is(const Object &o, int kind)
{
	return kind >= 0 && o.isKindOf((unsigned)kind);
}

Player *playerOf(GameLogic &logic, const AISkirmishPlayer &ai)
{
	return logic.players().getNthPlayer(ai.playerIndex);
}

Coord3D minus(const Coord3D &a, const Coord3D &b)
{
	return Coord3D{ SimMath::subf32(a.x, b.x), SimMath::subf32(a.y, b.y), SimMath::subf32(a.z, b.z) };
}

Coord3D plus(const Coord3D &a, const Coord3D &b)
{
	return Coord3D{ SimMath::addf32(a.x, b.x), SimMath::addf32(a.y, b.y), SimMath::addf32(a.z, b.z) };
}

Coord3D times(const Coord3D &v, float f)
{
	return Coord3D{ SimMath::mulf32(v.x, f), SimMath::mulf32(v.y, f), SimMath::mulf32(v.z, f) };
}

// the squared length, summed (z + y) + x or (x + y) + z: the order decides the last bit
float squaredZyx(const Coord3D &v)
{
	return SimMath::addf32(SimMath::addf32(SimMath::mulf32(v.z, v.z), SimMath::mulf32(v.y, v.y)), SimMath::mulf32(v.x, v.x));
}

float squaredXyz(const Coord3D &v)
{
	return SimMath::addf32(SimMath::addf32(SimMath::mulf32(v.x, v.x), SimMath::mulf32(v.y, v.y)), SimMath::mulf32(v.z, v.z));
}

// WWMath's Vector3::Normalize with the squared length already summed: each component times RW 0x441C56 (x87, 24 bits); a zero vector stays
void normalizeBy(Coord3D &v, float squared)
{
	if (squared != 0.0f)
	{
		const float r = BFME2_Inverse_Sqrt(squared);
		v = Coord3D{ BFME2_Mul24(v.x, r), BFME2_Mul24(v.y, r), BFME2_Mul24(v.z, r) };
	}
}

bool due(std::uint32_t at, std::uint32_t frame)
{
	return at == kNow || at <= frame;
}

const ThingTemplate *templateOf(GameLogic &logic, const std::string &name)
{
	const ThingTemplate *tt = logic.things().findTemplate(name);
	return tt ? tt->getFinalOverride() : nullptr;
}

bool templateCanAttack(GameLogic &logic, const std::string &name) // template + 0x108 bit 3
{
	const ThingTemplate *tt = templateOf(logic, name);
	return tt && kinds().canAttack >= 0 && MaskTest(logic.templateInfo(tt).kindOf, (unsigned)kinds().canAttack);
}

// BuildAssistant vslot 0x44 (RW 0x796810) as the three site searches call it, at angle 0 with the tactic's dozer. RW passes a missing template on; here no site
// fits it, so the tactic gives its structure up
bool legal(GameLogic &logic, AISkirmishPlayer &ai, const AITactic &tac, const std::string &name, const Coord3D &pos, unsigned options)
{
	const ThingTemplate *tt = templateOf(logic, name);
	return tt && BuildPlacement::isLocationLegalToBuild(logic, pos, *tt, 0.0f, options, logic.findObjectByID(tac.build.dozer), playerOf(logic, ai)) == LBC_OK;
}

// the living objects within `radius` (2D, from the centre) whose team the player is allied to (RW 0xC1676C flag 2, RW 0xC10E20), in the partition's order
template <typename Accept>
std::vector<Object *> alliesNear(GameLogic &logic, const Player &me, const Coord3D &pos, float radius, Accept accept)
{
	PartitionFilterFn living([](Object &c) { return !c.isEffectivelyDead(); });
	PartitionFilterFn allied([&](Object &c) { return me.getRelationship(c.getTeam()) == ALLIES; });
	PartitionFilterFn wanted([&](Object &c) { return accept(c); });
	std::vector<Object *> out;
	const PartitionHits hits = logic.partition().iterateObjectsInRange(pos, radius, FROM_CENTER_2D, { &living, &allied, &wanted }, ITER_FASTEST);
	for (const PartitionHit &hit : hits)
	{
		out.push_back(hit.object);
	}
	return out;
}

bool offensive(const AISkirmishPlayer &ai, const Object &o)
{
	const std::vector<std::string> &names = ai.army->offensiveBuildings; // RW 0x9BA484: an exact name compare
	return o.getTemplate() && std::find(names.begin(), names.end(), o.getTemplate()->getName()) != names.end();
}

// ---- StructureCreep ------------------------------------------------------------------------------------------------------------------------------------

// BFME2 0x6C5FE8: the first attacked-at record of that id
AIAttackedAt *zoneOf(AIBrainState &b, std::uint32_t id)
{
	auto it = std::find_if(b.attackedAt.begin(), b.attackedAt.end(), [&](const AIAttackedAt &e) { return e.id == id; });
	return it == b.attackedAt.end() ? nullptr : &*it;
}

std::vector<Object *> zoneFighters(GameLogic &logic, const Player &me, const AIAttackedAt &zone)
{
	const Kinds &k = kinds();
	return alliesNear(logic, me, zone.position, zone.radius, [&](const Object &c) { return (is(c, k.canAttack) || is(c, k.hero)) && !is(c, k.structure); });
}

// RW 0x9BA2EA / BFME2 0x9ABEA2
bool findCreepZone(GameLogic &logic, AISkirmishPlayer &ai, AIBuildPrototype &proto)
{
	if (SkirmishAIEditionRules::structureCreepAtFights(logic.edition()))
	{
		std::vector<AIAttackedAt> &zones = ai.brain.attackedAt;
		for (auto zone = zones.rbegin(); zone != zones.rend(); ++zone)
		{
			if (zone->structures < 2 && zoneFighters(logic, *playerOf(logic, ai), *zone).size() > 15)
			{
				proto.zone = zone->id;
				return true;
			}
		}
		return false;
	}
	for (const AITarget &t : ai.brain.targets) // empty for every AI but the group's first (its chooser RW 0x6C6C8A)
	{
		if (t.type == kDefensiveTarget && t.teams > 0)
		{
			if (squaredZyx(minus(ai.build.startPosition, t.position)) > 2250000.0f) // RW 0xC795A4; no later target is looked at
			{
				return false;
			}
			proto.site = t.position;
			return true;
		}
	}
	return false;
}

// RW 0x9BA8DD
bool creepWants(GameLogic &logic, AISkirmishPlayer &ai, const AITactic &tac, const std::string &name)
{
	if (!templateCanAttack(logic, name))
	{
		return false;
	}
	const std::vector<Object *> near = alliesNear(logic, *playerOf(logic, ai), tac.build.site, 600.0f, [](const Object &c) { return is(c, kinds().structure); }); // RW 0xBF24F8
	return std::count_if(near.begin(), near.end(), [&](const Object *o) { return offensive(ai, *o); }) < 2;
}

// BFME2 0x9AC0B5
bool creepWantsBfme2(GameLogic &logic, AISkirmishPlayer &ai, const AIAttackedAt &zone, const std::string &name)
{
	const std::vector<Object *> near = alliesNear(logic, *playerOf(logic, ai), zone.position, SimMath::mulf32(zone.radius, 2.0f), [](const Object &c) { return is(c, kinds().structure); });
	if (near.empty())
	{
		return true;
	}
	int count = 0;
	std::set<std::string> names;
	for (const Object *o : near)
	{
		if (offensive(ai, *o))
		{
			++count;
			names.insert(o->getTemplate()->getName());
		}
	}
	return count < 3 && (templateCanAttack(logic, name) || names.count(name) == 0);
}

// RW 0x9BA6D5: 200 from the zone toward the base. The two draws of a try are made and dropped (their angle's cos and sin too), so every try tests one place
bool creepSite(GameLogic &logic, AISkirmishPlayer &ai, const AITactic &tac, const std::string &name, Coord3D &out)
{
	Coord3D d = minus(ai.build.startPosition, tac.build.site);
	normalizeBy(d, squaredXyz(d));
	d = times(d, 200.0f); // RW 0xBE4170
	for (int i = 0; i < 5; ++i)
	{
		(void)logic.random().getValueReal(0.0f, kTwoPi, kNames[AIBuildTactics::STRUCTURE_CREEP].file, 0x19B);
		(void)logic.random().getValueReal(25.0f, 100.0f, kNames[AIBuildTactics::STRUCTURE_CREEP].file, 0x19C);
		Coord3D pos = plus(tac.build.site, d);
		pos.z = logic.getGroundHeight(pos.x, pos.y);
		if (legal(logic, ai, tac, name, pos, kLegalOptions))
		{
			out = pos;
			return true;
		}
	}
	return false;
}

// BFME2 0x9ABCFE: half the zone's radius from it toward the base, one try
bool creepSiteBfme2(GameLogic &logic, AISkirmishPlayer &ai, const AITactic &tac, const AIAttackedAt &zone, const std::string &name, Coord3D &out)
{
	Coord3D d = minus(ai.build.startPosition, zone.position);
	normalizeBy(d, squaredZyx(d));
	Coord3D pos = plus(zone.position, times(d, SimMath::mulf32(zone.radius, 0.5f)));
	pos.z = logic.getGroundHeight(pos.x, pos.y);
	if (!legal(logic, ai, tac, name, pos, kLegalOptions))
	{
		return false;
	}
	out = pos;
	return true;
}

// ---- FarmBuilder ---------------------------------------------------------------------------------------------------------------------------------------

// RW 0x9B59A5 with the direction RW 0x9B5914: from the enemy's first DOZER_FACTORY to the AI's first base (RW 0x6635F4: 2D), zero without either
bool farmSite(GameLogic &logic, AISkirmishPlayer &ai, const AITactic &tac, const std::string &name, Coord3D &out)
{
	const char *file = kNames[AIBuildTactics::FARM_BUILDER].file;
	Coord3D d{ 0.0f, 0.0f, 0.0f };
	const int enemy = AITacticalAI::enemyOfGroup(ai);
	const Object *fortress = !ai.build.bases.empty() && enemy >= 0 ? AITacticalAI::firstDozerFactory(logic, enemy) : nullptr;
	if (fortress)
	{
		d = minus(ai.build.bases[0].position, *fortress->getPosition());
		d.z = 0.0f;
		AITacticalAI::normalize(d);
	}
	const Coord3D &base = ai.build.startPosition;
	for (int i = 0; i < 5; ++i)
	{
		const float angle = logic.random().getValueReal(-1.25663709640502930f, 1.25663709640502930f, file, 0x121); // RW 0xC89A14 / 0xC89AB0: 72 degrees
		const float dist = logic.random().getValueReal(460.0f, 800.0f, file, 0x122);                                // RW 0xC899C8 / 0xC899CC
		// x87 at 24 bits: the first product of each row is stored, the rest stays in the register (RW 0x9B5A58 .. 0x9B5AC6)
		const double c = SimMath::cosd(angle), s = SimMath::sind(angle);
		const float cx = SimMath::fstpDword(SimMath::pc24MulW(c, (double)d.x)), cy = SimMath::fstpDword(SimMath::pc24MulW(c, (double)d.y));
		const float ox = SimMath::fstpDword(SimMath::pc24MulW(SimMath::pc24SubW((double)cx, SimMath::pc24MulW(s, (double)d.y)), (double)dist));
		const double oy = SimMath::pc24MulW(SimMath::pc24AddW(SimMath::pc24MulW(s, (double)d.x), (double)cy), (double)dist);
		Coord3D pos{ SimMath::fstpDword(SimMath::pc24AddW((double)base.x, (double)ox)), SimMath::fstpDword(SimMath::pc24AddW((double)base.y, oy)), 0.0f };
		pos.z = logic.getGroundHeight(pos.x, pos.y);
		if (legal(logic, ai, tac, name, pos, kLegalOptions))
		{
			out = pos;
			return true;
		}
	}
	return false;
}

// ---- LumberMillBuild -----------------------------------------------------------------------------------------------------------------------------------

// the AI's standing economy structures (record + 0xC -> + 4) but those of a flag (RW 0x9B9D5B .. 0x9B9D79): the mills (SUPPLY_GATHERING_CENTER) or the others
std::vector<Object *> economyOf(GameLogic &logic, const AISkirmishPlayer &ai, bool mills)
{
	const Kinds &k = kinds();
	std::vector<Object *> out;
	for (ObjectID id : AITacticalAI::recordOf(logic, ai.playerIndex).economy())
	{
		Object *o = logic.findObjectByID(id);
		if (o && !is(*o, k.linkedToFlag) && !o->isDestroyed() && !o->isEffectivelyDead() && is(*o, k.supplyCenter) == mills)
		{
			out.push_back(o);
		}
	}
	return out;
}

// RW 0x9B9569 / 0x9B9203: one of the AI's mills stands within 300 (2D) of `pos`
bool millNear(const std::vector<Object *> &mills, const Coord3D &pos)
{
	return std::any_of(mills.begin(), mills.end(), [&](const Object *o) {
		const float dx = SimMath::subf32(pos.x, o->getPosition()->x), dy = SimMath::subf32(pos.y, o->getPosition()->y);
		return 90000.0f > SimMath::addf32(SimMath::mulf32(dx, dx), SimMath::mulf32(dy, dy)); // RW 0xC89FFC
	});
}

// RW 0x9B92F6: trees 500 east, west, north or south of the first own DOZER_FACTORY (`fortress`), when the map has no farm site within 900 of it
bool treesAtFortress(GameLogic &logic, const AISkirmishPlayer &ai, const std::vector<Object *> &mills, Coord3D &tree, Coord3D &probe, const Object *&fortress)
{
	fortress = AITacticalAI::firstDozerFactory(logic, ai.playerIndex);
	if (!fortress)
	{
		return false;
	}
	const Coord3D &centre = *fortress->getPosition();
	for (const auto &site : logic.skirmishAI().farmSites()) // RW 0x8EE994
	{
		if (squaredZyx(minus(site->sitePosition(logic), centre)) < 810000.0f)
		{
			return false;
		}
	}
	const float offsets[4][2] = { { 500.0f, 0.0f }, { -500.0f, 0.0f }, { 0.0f, 500.0f }, { 0.0f, -500.0f } };
	for (const auto &o : offsets)
	{
		const Coord3D at{ SimMath::addf32(o[0], centre.x), SimMath::addf32(centre.y, o[1]), centre.z };
		const TerrainTrees::Record *t = logic.trees().findClosestTree(at, 400.0f, false, 2);
		if (t && logic.trees().countTrees(t->position, 300.0f, false, 0) >= 3 && !millNear(mills, t->position))
		{
			probe = at;
			tree = t->position;
			return true;
		}
	}
	return false;
}

// RW 0x9B90D6: the first farm without a mill that has trees near it
const Object *treesAtFarm(GameLogic &logic, const AISkirmishPlayer &ai, const std::vector<Object *> &mills, Coord3D &tree)
{
	for (const Object *farm : economyOf(logic, ai, false))
	{
		if (millNear(mills, *farm->getPosition()))
		{
			continue;
		}
		const TerrainTrees::Record *t = logic.trees().findClosestTree(*farm->getPosition(), 400.0f, false, 2);
		if (t && logic.trees().countTrees(t->position, 300.0f, false, 0) > 3)
		{
			tree = t->position;
			return farm;
		}
	}
	return nullptr;
}

// RW 0x9B9D04: at most 4 mills, more farms than mills + 1, and trees for one more
bool wantsLumberMill(GameLogic &logic, const AISkirmishPlayer &ai, Coord3D &tree)
{
	const std::vector<Object *> mills = economyOf(logic, ai, true);
	if (mills.size() > 4 || !(economyOf(logic, ai, false).size() > mills.size() + 1))
	{
		return false;
	}
	Coord3D probe{};
	const Object *fortress = nullptr;
	return treesAtFortress(logic, ai, mills, tree, probe, fortress) || treesAtFarm(logic, ai, mills, tree);
}

// RW 0x9B95EC. The place starts at the tree (at most 300 from where the search started, moved 50 toward it; outside 550 of the fortress) and goes on in steps
// of 45: one row of 7 (turned round once when both ways are within 500 of the fortress), then 7 drawn places 40 .. 200 around it
bool lumberSite(GameLogic &logic, AISkirmishPlayer &ai, AITactic &tac, const std::string &name, Coord3D &out)
{
	const char *file = kNames[AIBuildTactics::LUMBER_MILL].file;
	const std::vector<Object *> mills = economyOf(logic, ai, true);
	Coord3D &tree = tac.build.site;
	Coord3D from{};
	const Object *fortress = nullptr;
	if (!treesAtFortress(logic, ai, mills, tree, from, fortress))
	{
		const Object *farm = treesAtFarm(logic, ai, mills, tree);
		if (!farm)
		{
			return false;
		}
		from = *farm->getPosition();
	}
	Coord3D d = minus(from, tree);
	const float far2 = squaredXyz(d);
	normalizeBy(d, far2);
	if (far2 > 90000.0f)
	{
		tree = plus(times(d, -300.0f), from); // RW 0xC23F50
	}
	tree = plus(tree, times(d, 50.0f));
	d = times(d, 45.0f); // RW 0xC8A008
	const float keepAway2 = 250000.0f; // RW 0xC798D0
	if (fortress)
	{
		Coord3D v = minus(tree, *fortress->getPosition());
		const float v2 = squaredXyz(v);
		if (keepAway2 > v2)
		{
			normalizeBy(v, v2);
			tree = plus(times(v, 550.0f), *fortress->getPosition()); // RW 0xC8A004
			d = times(v, 45.0f);
		}
	}
	bool turned = false;
	for (int row = 0; row < 2; ++row)
	{
		for (int k = 0; k < 7; ++k)
		{
			Coord3D step{};
			Coord3D pos{};
			if (row == 0)
			{
				const float n = (float)(k + 1);
				step = Coord3D{ SimMath::mulf32(n, d.x), SimMath::mulf32(n, d.y), d.z };
				pos = plus(step, tree);
			}
			else
			{
				const float angle = logic.random().getValueReal(0.0f, kTwoPi, file, 0x298);
				const float r = logic.random().getValueReal(40.0f, 200.0f, file, 0x299);
				step.x = SimMath::fstpDword(SimMath::pc24MulW(SimMath::cosd(angle), (double)r));
				step.y = SimMath::fstpDword(SimMath::pc24MulW(SimMath::sind(angle), (double)r));
				pos = Coord3D{ SimMath::pc24Add(step.x, tree.x), SimMath::pc24Add(step.y, tree.y), tree.z };
			}
			if (fortress && keepAway2 > squaredZyx(minus(pos, *fortress->getPosition())))
			{
				pos = plus(tree, times(step, -1.0f));
				if (keepAway2 > squaredZyx(minus(pos, *fortress->getPosition())))
				{
					continue;
				}
				if (!turned && row == 0)
				{
					k = -1; // the row starts again the other way, after this place's own test
					d = times(d, -1.0f);
					turned = true;
				}
			}
			pos.z = logic.getGroundHeight(pos.x, pos.y);
			if (legal(logic, ai, tac, name, pos, kLegalOptions | LLF_PENDING_STRUCTURES))
			{
				out = pos;
				return true;
			}
		}
	}
	return false;
}

// RW 0x9B8F84: three of every unit the finished mill's command set offers, until one cannot be built
void queueWorkers(GameLogic &logic, AISkirmishPlayer &ai, const AITactic &tac)
{
	Object *mill = logic.findObjectByID(tac.request->built);
	const std::string setName = mill ? mill->getCommandSetName() : std::string();
	const CommandSet *set = TheCommandStore && !setName.empty() ? TheCommandStore->findCommandSet(setName) : nullptr;
	for (int slot = 0; set && slot < CommandSet::MAX_BUTTONS; ++slot)
	{
		const CommandButton *b = set->getCommandButton(slot);
		if (!b || b->m_command != GUI_COMMAND_UNIT_BUILD)
		{
			continue;
		}
		for (int i = 0; i < 3; ++i)
		{
			const ThingTemplate *unit = b->getThingTemplate();
			ProductionUpdateInterface *production = mill->getProductionUpdate();
			if (!BuildAssistant::playerCanBuild(*playerOf(logic, ai), unit, logic) || !production)
			{
				return;
			}
			const ProductionID id = production->requestUniqueUnitID();
			production->queueCreateUnit(unit, -1, id, -1, false, std::string(), false);
		}
	}
}

// ---- the shared steps ----------------------------------------------------------------------------------------------------------------------------------

// the round robin of BFME2 0x9ABA59 / RW 0x9B8D81: a drawn start, then one after the other
const std::string &nextName(GameLogic &logic, AITactic &tac, const std::vector<std::string> &names, Kind kind, int line)
{
	int &next = tac.build.nextName;
	if (next == -1)
	{
		next = logic.random().getValue(0, (int)names.size() - 1, kNames[kind].file, line);
	}
	else if ((size_t)++next >= names.size())
	{
		next = 0;
	}
	return names[(size_t)next];
}

// the structure's name and its place: RW 0x9BAA0E / BFME2 0x9AC294, RW 0x9B5B59, RW 0x9B9B9B
bool chooseSite(GameLogic &logic, AISkirmishPlayer &ai, Kind kind, AITactic &tac, std::string &name, Coord3D &pos)
{
	if (kind == AIBuildTactics::FARM_BUILDER)
	{
		name = ai.army->economyTemplate;
		return !name.empty() && farmSite(logic, ai, tac, name, pos);
	}
	if (kind == AIBuildTactics::LUMBER_MILL)
	{
		const std::vector<std::string> &names = ai.army->scavangedResourceBuildings;
		for (size_t i = 0; i < names.size() && name.empty(); ++i)
		{
			name = nextName(logic, tac, names, kind, 0x141);
		}
		return !name.empty() && lumberSite(logic, ai, tac, name, pos);
	}
	const std::vector<std::string> &names = ai.army->offensiveBuildings;
	if (SkirmishAIEditionRules::structureCreepAtFights(logic.edition()))
	{
		const AIAttackedAt &zone = *zoneOf(ai.brain, tac.build.zone); // the update has just found it
		for (size_t i = 0; i < names.size() && name.empty(); ++i)
		{
			const std::string &candidate = nextName(logic, tac, names, kind, 0x170);
			name = creepWantsBfme2(logic, ai, zone, candidate) ? candidate : std::string();
		}
		return !name.empty() && creepSiteBfme2(logic, ai, tac, zone, name, pos);
	}
	for (size_t i = 0; i < names.size() && name.empty(); ++i)
	{
		if (creepWants(logic, ai, tac, names[i]) && 75.0f > logic.random().getValueReal(0.0f, 100.0f, kNames[kind].file, 0x135))
		{
			name = names[i];
		}
	}
	return !name.empty() && creepSite(logic, ai, tac, name, pos);
}

// the dozer stops (RW 0x5E821A(0)) and the request for its structure is started; false: no structure or no place
bool order(GameLogic &logic, AISkirmishPlayer &ai, Kind kind, AITactic &tac, Object &dozer)
{
	if (AIUpdateInterface *u = dozer.getAIUpdateInterface())
	{
		u->aiIdle(CMD_FROM_PLAYER);
	}
	std::string name;
	Coord3D pos{};
	if (!chooseSite(logic, ai, kind, tac, name, pos))
	{
		return false;
	}
	auto r = std::make_shared<AIBuildRequest>(); // RW 0x97DA21
	r->plain = true;
	r->serial = ai.build.nextSerial++;
	r->templateName = name;
	r->priority = -1.0f; // RW 0xBD19DC: ahead of every other request (RW 0x8F0A53)
	r->reserveMoney = true;
	r->requeueOnProducerDeath = false;
	r->producer = tac.build.dozer;
	r->picksDozer = false;
	r->offset = pos; // RW 0x97D986
	r->offset.z = logic.getGroundHeight(pos.x, pos.y);
	AIBaseBuilder::startPlainRequest(ai.build, r);
	tac.request = r;
	return true;
}

// the request is over or never started (state 0 past the deadline)
bool over(const AIBuildRequest &r, const AITactic &tac, std::uint32_t frame)
{
	return r.finished() || (r.state == 0 && frame > tac.build.deadline);
}

// RW 0x9BABBF past the order: a finished GARRISON structure takes the dozer in (RW 0x9B57D9) and the tactic ends once it is inside
Outcome updateGarrison(GameLogic &logic, AITactic &tac, Object &dozer)
{
	if (tac.build.garrisoning)
	{
		if (!dozer.testStatus((unsigned)CombatNames::statuses().insideGarrison))
		{
			return Outcome::RUNNING;
		}
		tac.build.garrisoning = false;
		return Outcome::SUCCEEDED;
	}
	if (tac.request->state == 1)
	{
		return Outcome::RUNNING;
	}
	Object *built = logic.findObjectByID(tac.request->built);
	if (!built || !is(*built, kinds().garrison))
	{
		return Outcome::SUCCEEDED;
	}
	const bool hordeMember = dozer.testStatus((unsigned)CombatNames::statuses().hordeMember) && dozer.getContainedBy(); // RW 0x6939DF
	AIUpdateInterface *u = dozer.getAIUpdateInterface();
	if (u && !hordeMember && !dozer.isUnderConstruction() && built->getContain()) // RW 0x774EEC: no contain, no order
	{
		u->aiEnter(built, CMD_FROM_PLAYER);
	}
	tac.build.garrisoning = true;
	return Outcome::RUNNING;
}

void addPlace(StateHasher &h, const Coord3D &c)
{
	h.addFloat(c.x);
	h.addFloat(c.y);
	h.addFloat(c.z);
}

// BFME2 0x9AC549
Outcome updateCreepBfme2(GameLogic &logic, AISkirmishPlayer &ai, AITactic &tac)
{
	AIBuildTacticState &s = tac.build;
	const std::uint32_t frame = logic.getFrame();
	if (s.done)
	{
		return tac.request && tac.request->state == 1 ? Outcome::RUNNING : Outcome::SUCCEEDED_MOVE_AWAY;
	}
	AIAttackedAt *zone = zoneOf(ai.brain, s.zone);
	Object *dozer = logic.findObjectByID(s.dozer);
	if (!zone)
	{
		s.done = true;
	}
	else if (!dozer)
	{
		std::vector<AIAttackedAt> &zones = ai.brain.attackedAt; // BFME2 0x6C60A9
		zones.erase(std::remove_if(zones.begin(), zones.end(), [&](const AIAttackedAt &e) { return e.id == s.zone; }), zones.end());
		return Outcome::FAILED;
	}
	else if (!tac.request)
	{
		if (!(squaredZyx(minus(zone->position, *dozer->getPosition())) > 62500.0f))
		{
			s.done = !order(logic, ai, AIBuildTactics::STRUCTURE_CREEP, tac, *dozer);
		}
		else if (due(s.nextMoveFrame, frame))
		{
			if (AIUpdateInterface *u = dozer->getAIUpdateInterface())
			{
				u->aiMoveToPosition(zone->position, CMD_FROM_PLAYER);
			}
			s.nextMoveFrame = frame + kMoveFrames;
		}
	}
	else if (over(*tac.request, tac, frame))
	{
		zone->structures += tac.request->state == 2 ? 1 : 0;
		s.done = true;
	}
	else if (due(s.nextScanFrame, frame))
	{
		s.nextScanFrame = frame + kScanFrames;
		s.done = zoneFighters(logic, *playerOf(logic, ai), *zone).empty();
	}
	return Outcome::RUNNING;
}
} // namespace

bool AIBuildTactics::exists(GameEdition edition, Kind kind)
{
	return kind == STRUCTURE_CREEP || SkirmishAIEditionRules::economyBuildTactics(edition);
}

bool AIBuildTactics::applies(GameLogic &logic, AISkirmishPlayer &ai, Kind kind)
{
	const Player *me = playerOf(logic, ai);
	AIBuildPrototype &proto = ai.brain.buildPrototypes[kind];
	if (!me || !ai.army || !exists(logic.edition(), kind) || !due(proto.nextRun, logic.getFrame()) || AITacticalAI::namedCounter(ai.brain, kNames[kind].running) != 0)
	{
		return false;
	}
	const auto dozerFree = [&]() { return AIBaseBuilder::pickFreeDozer(logic, ai.build, ai.build.startPosition) != INVALID_ID; };
	const auto money = [&](std::uint32_t floor) { return (std::uint32_t)AIBaseBuilder::moneyPlusReserve(logic, *me) >= floor; };
	bool ok = false;
	if (kind == STRUCTURE_CREEP)
	{
		ok = !ai.army->offensiveBuildings.empty() && dozerFree() && money(SkirmishAIEditionRules::structureCreepMoney(logic.edition())) && findCreepZone(logic, ai, proto);
	}
	else if (kind == LUMBER_MILL)
	{
		ok = !ai.army->scavangedResourceBuildings.empty() && dozerFree() && money(600) && wantsLumberMill(logic, ai, proto.site);
	}
	else
	{
		const int limit = me->commandPointLimit();
		ok = limit < me->commandPoints().getCap() && (std::uint32_t)me->commandPoints().getAvailable(limit) < 100u && (std::uint32_t)ai.build.economy.built >= 4u &&
			money(600) && dozerFree();
	}
	if (ok && !(kind == STRUCTURE_CREEP && SkirmishAIEditionRules::structureCreepAtFights(logic.edition()))) // BFME2 0x9AC011 writes no next run
	{
		proto.nextRun = logic.getFrame() + kPrototypeDelay;
	}
	return ok;
}

void AIBuildTactics::clonePrototype(const AIBrainState &b, Kind kind, AITactic &tac)
{
	tac.build.site = b.buildPrototypes[kind].site;
	tac.build.zone = b.buildPrototypes[kind].zone;
}

bool AIBuildTactics::launch(GameLogic &logic, AISkirmishPlayer &ai, Kind kind, AITactic &tac)
{
	AIBuildTacticState &s = tac.build;
	if (AITacticalAI::namedCounter(ai.brain, kNames[kind].running) != 0)
	{
		return false;
	}
	// the dozer nearest to: the zone or the trees (+ 0x6C), the base for a farm (RW 0x9B56A7)
	Coord3D where = kind == FARM_BUILDER ? ai.build.startPosition : s.site;
	if (kind == STRUCTURE_CREEP && SkirmishAIEditionRules::structureCreepAtFights(logic.edition()))
	{
		const AIAttackedAt *zone = zoneOf(ai.brain, s.zone);
		if (!zone)
		{
			return false;
		}
		where = zone->position;
	}
	s.dozer = AIBaseBuilder::pickFreeDozer(logic, ai.build, where);
	const Object *dozer = logic.findObjectByID(s.dozer);
	if (!dozer)
	{
		return false;
	}
	AITacticTeam team;
	team.name = "TARGETLESS_" + tac.kind + "_" + std::to_string(tac.id) + "_0";
	team.type = kTargetlessType;
	team.wantsMembers = false; // + 0x31C
	team.handedOver = true;    // the active team (+ 0x14 list, RW 0x8F1F90)
	team.members.push_back(s.dozer);
	tac.teams.push_back(team);
	AIBaseBuilder::takeFreeDozer(ai, *dozer);
	s.deadline = logic.getFrame() + kStartFrames;
	ai.brain.namedCounters[kNames[kind].running] = 1;
	s.running = true;
	return true;
}

Outcome AIBuildTactics::update(GameLogic &logic, AISkirmishPlayer &ai, Kind kind, AITactic &tac)
{
	if (kind == STRUCTURE_CREEP && SkirmishAIEditionRules::structureCreepAtFights(logic.edition()))
	{
		return updateCreepBfme2(logic, ai, tac);
	}
	AIBuildTacticState &s = tac.build;
	Object *dozer = logic.findObjectByID(s.dozer);
	if (!dozer || (s.done && !tac.request))
	{
		return Outcome::FAILED;
	}
	if (s.done)
	{
		if (kind == STRUCTURE_CREEP)
		{
			return updateGarrison(logic, tac, *dozer);
		}
		if (tac.request->state == 1)
		{
			return Outcome::RUNNING;
		}
		if (kind == FARM_BUILDER)
		{
			return Outcome::SUCCEEDED;
		}
		queueWorkers(logic, ai, tac);
		return Outcome::SUCCEEDED_MOVE_AWAY;
	}
	if (!tac.request)
	{
		s.done = !order(logic, ai, kind, tac, *dozer);
		return Outcome::RUNNING;
	}
	if (over(*tac.request, tac, logic.getFrame()))
	{
		s.done = true;
		// a request that never started ends the tactic at once (RW 0x9BACA2 / 0x9B5CDD); LumberMillBuild goes through its end like a finished one (RW 0x9BA099)
		return !tac.request->finished() && kind != LUMBER_MILL ? Outcome::FAILED : Outcome::RUNNING;
	}
	return Outcome::RUNNING;
}

void AIBuildTactics::cleanup(GameLogic &logic, AISkirmishPlayer &ai, Kind kind, AITactic &tac)
{
	if (tac.build.running)
	{
		ai.brain.namedCounters[kNames[kind].running] = 0;
	}
	const Object *dozer = logic.findObjectByID(tac.build.dozer);
	const Player *me = playerOf(logic, ai);
	if (dozer && me && !dozer->isEffectivelyDead())
	{
		for (AITacticTeam &team : tac.teams) // RW 0x69954A: back to the default team
		{
			team.members.erase(std::remove(team.members.begin(), team.members.end(), tac.build.dozer), team.members.end());
		}
		AIBaseBuilder::returnFreeDozer(ai, *dozer, *me);
	}
}

void AIBuildTactics::moveDozerAway(GameLogic &logic, AISkirmishPlayer &ai, const AITactic &tac)
{
	Object *dozer = logic.findObjectByID(tac.build.dozer);
	AIUpdateInterface *u = dozer ? dozer->getAIUpdateInterface() : nullptr;
	if (!u)
	{
		return;
	}
	u->aiIdle(CMD_FROM_PLAYER);
	Coord3D d = minus(ai.build.startPosition, *dozer->getPosition());
	normalizeBy(d, squaredZyx(d));
	u->aiMoveToPosition(plus(times(d, 500.0f), *dozer->getPosition()), CMD_FROM_PLAYER); // RW 0xBDD97C
}

void AIBuildTactics::crcTactic(const AITactic &tac, StateHasher &h)
{
	const AIBuildTacticState &s = tac.build;
	h.addU32((std::uint32_t)s.dozer);
	h.addU32(s.deadline);
	addPlace(h, s.site);
	h.addU32(s.zone);
	h.addI32(s.nextName);
	h.addU32(s.nextScanFrame);
	h.addU32(s.nextMoveFrame);
	h.addU32((s.done ? 1u : 0u) | (s.running ? 2u : 0u) | (s.garrisoning ? 4u : 0u));
	h.addU32(tac.request ? tac.request->serial : 0xFFFFFFFFu);
}

void AIBuildTactics::crcPrototypes(const AIBrainState &b, StateHasher &h)
{
	for (int kind = 0; kind < KIND_COUNT; ++kind)
	{
		const AIBuildPrototype &p = b.buildPrototypes[kind];
		if (p.used())
		{
			h.addI32(kind);
			h.addU32(p.nextRun);
			addPlace(h, p.site);
			h.addU32(p.zone);
		}
	}
}

bool AIBuildTactics::farmSiteForTest(GameLogic &logic, AISkirmishPlayer &ai, AITactic &tac, Coord3D &out)
{
	return farmSite(logic, ai, tac, ai.army->economyTemplate, out);
}

bool AIBuildTactics::lumberSiteForTest(GameLogic &logic, AISkirmishPlayer &ai, AITactic &tac, const char *templateName, Coord3D &out)
{
	return lumberSite(logic, ai, tac, templateName, out);
}
