// OpenBFME. GPL-3.0.
// See GameLogic/SkirmishAI/AIUpgradeHeuristicSummon.h for the RW facts and what is inference.

#include "GameLogic/SkirmishAI/AIUpgradeHeuristicSummon.h"

#include "Common/Player.h"
#include "Common/Team.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/System/InvisibilityManager.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SkirmishAI/AIStatCollector.h"
#include "GameLogic/SkirmishAI/AITacticalAI.h"
#include "GameLogic/SkirmishAI/AIThreatFinder.h"
#include "GameLogic/SkirmishAI/SkirmishAIData.h"
#include "GameLogic/SkirmishAI/SkirmishAIManager.h"

namespace
{
constexpr int kBuy = 2, kWait = 3;
constexpr float kOwnShare = 0.25f;         // RW 0xC8E7E8
constexpr float kAttackedNear2 = 360000.0f; // RW 0xC8E7E0
constexpr float kScanRange = 400.0f;       // RW 0xC8E7E4
constexpr float kChance = 0.0005f;         // RW 0xC8E7EC

struct Kinds
{
	int structure, infantry, cavalry, monster, archer, pike;
	Kinds()
	{
		auto of = [](const char *name) { return ObjectTemplateInfoBuilder::kindOfIndex(name); };
		structure = of("STRUCTURE"); // 7
		infantry = of("INFANTRY");   // 8
		cavalry = of("CAVALRY");     // 9
		monster = of("MONSTER");     // 10
		archer = of("ARCHER");       // 133
		pike = of("PIKE");           // 198
	}
};

struct Rule
{
	int adds, beats, alsoNear; ///< KindOf bits; -1: none
	int category;              ///< AI_KINDOF
	const char *file;
	int line;
};

bool is(const Object &o, int kind)
{
	return kind >= 0 && o.isKindOf((unsigned)kind);
}

const Rule &ruleOf(int type)
{
	static const Kinds k;
	static const Rule rules[] = {
		{ k.pike, k.cavalry, -1, 3, "AIUpgradeHeuristicSummonAntiCavalry.cpp", 0xA1 },
		{ k.cavalry, k.archer, k.monster, 1, "AIUpgradeHeuristicSummonAntiArcher.cpp", 0x97 },
		{ k.infantry, k.pike, -1, 2, "AIUpgradeHeuristicSummonAntiSpecial.cpp", 0x98 },
		{ k.archer, k.infantry, -1, 0, "AIUpgradeHeuristicSummonAntiInfantry.cpp", 0x97 },
	};
	return rules[type - AIUpgradeHeuristicSummon::kFirstType];
}

// the Rush: is less than a quarter of the army what the battalion adds?
int byOwnArmy(GameLogic &logic, const Player &player, const Rule &rule)
{
	const AIStatCollector *record = logic.skirmishAI().record(player.getPlayerIndex()); // RW 0x6A9999
	if (!record)
	{
		return kWait;
	}
	if (record->army().empty())
	{
		return kBuy;
	}
	float have = 0.0f;
	for (ObjectID id : record->army())
	{
		const Object *o = logic.findObjectByID(id);
		have = o && is(*o, rule.adds) ? SimMath::addf32(have, 1.0f) : have;
	}
	return kOwnShare > SimMath::divf32(have, (float)record->army().size()) ? kBuy : kWait;
}

// the nearest attacked-at record, by RW's walk (the position it measures from moves with every record it has measured)
const AIAttackedAt *attackedNear(const Object &obj, const Object *goal, const AIBrainState &brain)
{
	const AIAttackedAt *nearest = nullptr;
	float best = kAttackedNear2;
	float x = obj.getPosition()->x, y = obj.getPosition()->y;
	for (const AIAttackedAt &a : brain.attackedAt)
	{
		if (goal)
		{
			const Coord3D &g = *goal->getPosition();
			const float dot = SimMath::addf32(SimMath::addf32(SimMath::mulf32(a.position.z, g.z), SimMath::mulf32(a.position.y, g.y)), SimMath::mulf32(a.position.x, g.x));
			if (0.0f > dot)
			{
				continue;
			}
		}
		x = SimMath::subf32(x, a.position.x);
		y = SimMath::subf32(y, a.position.y);
		const float d = SimMath::addf32(SimMath::mulf32(y, y), SimMath::mulf32(x, x));
		if (best > d)
		{
			best = d;
			nearest = &a;
		}
	}
	return nearest;
}

// the filters of RW 0xA39340's query: alive (RW 0xC10E20), and the player's ENEMIES or NEUTRAL by the object's team (RW 0xC1676C, mask 0xC)
const Object *nearestStranger(GameLogic &logic, const Object &obj, const Player &player)
{
	PartitionFilterFn filter([&player](Object &o) {
		if (o.isEffectivelyDead())
		{
			return false;
		}
		const Relationship r = player.getRelationship(o.getTeam());
		return r == ENEMIES || r == NEUTRAL;
	});
	for (const PartitionHit &h : logic.partition().iterateObjectsInRange(*obj.getPosition(), kScanRange, FROM_CENTER_2D, { &filter }, ITER_SORTED_NEAR_TO_FAR))
	{
		return h.object; // RW 0x444F19: the first
	}
	return nullptr;
}

// RW 0x7A3E9B: the team's target as RW 0x7A3E36 (AIHuntState::teamTarget) gives it, but a target that is gone stays stored
const Object *teamTargetOf(GameLogic &logic, const Object &obj)
{
	const Team *team = obj.getTeam();
	const Object *o = team && team->teamTargetId() != 0 ? logic.findObjectByID(team->teamTargetId()) : nullptr;
	if (!o || InvisibilityManager::isStealthedAndUndetected(*o, team->getControllingPlayer()) || o->isEffectivelyDead() || o->getContainedBy())
	{
		return nullptr;
	}
	return o;
}

// RW 0x9ED277 .. 0x9ED2F2, ANTICAVALRY only
bool razesNear(GameLogic &logic, const Object &obj, const Object *goal, int structure)
{
	const Object *target = teamTargetOf(logic, obj);
	if (!target || !is(*target, structure) || !goal)
	{
		return false;
	}
	const float dx = SimMath::subf32(obj.getPosition()->x, goal->getPosition()->x), dy = SimMath::subf32(obj.getPosition()->y, goal->getPosition()->y);
	return kAttackedNear2 > SimMath::addf32(SimMath::mulf32(dy, dy), SimMath::mulf32(dx, dx));
}
} // namespace

int AIUpgradeHeuristicSummon::evaluate(GameLogic &logic, int type, ObjectID summoner)
{
	static const int structure = ObjectTemplateInfoBuilder::kindOfIndex("STRUCTURE");
	static const int summoning = ObjectTemplateInfoBuilder::objectStatusIndex("SUMMONING_REPLACEMENT"); // 0x66
	static const int leaving = ObjectTemplateInfoBuilder::objectStatusIndex("IS_LEAVING_FACTORY");      // 0x5A
	const Rule &rule = ruleOf(type);
	const Object *obj = logic.findObjectByID(summoner);
	if (!obj || obj->testStatus((unsigned)summoning) || obj->testStatus((unsigned)leaving))
	{
		return kWait;
	}
	const Player *player = obj->getControllingPlayer();
	const AISkirmishPlayer *ai = player ? logic.skirmishAI().findAI(player->getPlayerIndex()) : nullptr; // RW 0x6A950B
	if (!ai)
	{
		return kWait;
	}
	if (ai->build.phase == 0)
	{
		return byOwnArmy(logic, *player, rule);
	}
	const Object *goal = AITacticalAI::activeGoalOf(logic, *obj); // RW 0x68B36F
	if (goal && !is(*goal, structure) && is(*goal, rule.beats))
	{
		return kBuy;
	}
	if (const AIAttackedAt *at = attackedNear(*obj, goal, ai->brain))
	{
		return AIThreatFinder::strongestCategory(at->enemies) == rule.category ? kBuy : kWait;
	}
	if (const Object *near = nearestStranger(logic, *obj, *player); near && (is(*near, rule.beats) || is(*near, rule.alsoNear)))
	{
		return kBuy;
	}
	if (type == kFirstType && razesNear(logic, *obj, goal, structure))
	{
		return kBuy;
	}
	return kChance > logic.random().getValueReal(0.0f, 1.0f, rule.file, rule.line) ? kBuy : kWait;
}
