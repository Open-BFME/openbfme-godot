// OpenBFME. GPL-3.0.
//
// ScriptActions, lane CAMP-1: the actions the Angmar campaign missions need that SCRIPT-1..3 did not port (RW 0x7CAFA5's cases). See ScriptActions.h.
//
// TARGET FACTS (rotwk201_game.exe, caveat S-001):
//   * GIVE_PLAYER_UPGRADE (player, upgrade) RW 0x7CB41A -> RW 0x7BBC00: every player of the mask (RW 0x758F7C); the upgrade (RW 0x66F5E5) when it is a player
//     upgrade (+ 4 == 0) is added complete (RW 0x6AEE22(upgrade, 2, 0));
//   * NAMED_RECEIVE_UPGRADE (unit, upgrade) RW 0x7CDE4F -> RW 0x7BECF6: the unit; not a HORDE: Object::giveUpgrade (RW 0x69388B); a HORDE: its contain's
//     slot 0xB4 (has it) / 0xB8 (give it) - not ported (S-1363): the horde object gets it through giveUpgrade;
//   * SET_PLAYER_COMMAND_POINTS_USED_TO_COUNTER (player, counter) RW 0x7CECA0 -> RW 0x7C376D: the first player of the mask (RW 0x6A85B6); the counter (RW
//     0x60817A, made when missing) = the command points in use (RW 0x6A7AC7: CommandPoints + 8);
//   * UNIT_CHANGE_OBJECT_STATUS (unit, status, on) RW 0x7CF52C -> RW 0x7C4360: the unit's status bit (the parser's index) set or cleared (RW 0x62684D);
//   * lane CAMP-1H: OBJECT_ALLOW_BONUSES (bool) RW 0x7BD718: every object's difficulty bonus flag (RW 0x68B907) and the script engine's + 0x1A5D5.
//   * lane OWNERFIX-1: PLAYER_SET_MAX_SPELLPOINTS (player, points) RW 0x7BD15B: every player of the mask (RW 0x758F7C, RW 0x6A85EE) gets Player + 0x30
//     (RW 0x70EB9A) = RW 0x6AA8EC (Player + 8 -> RW 0x782942: the rank whose cumulative SciencePurchasePointsGranted reaches the points). Player + 0x30 is
//     the rank sub-object's + 0x28, the rank cap addSkillPoints (RW 0x782AA4) stops at (PlayerScience.h); MAP ANG Angmar caps the power points at 15.
//   * UPGRADE_NEAREST_WALL (castle, upgrade, wall type, castle piece, reference) case RW 0x7CF1A7 -> RW 0x7C7E39: the castle (RW 0x75A3D8) with a
//     CastleBehavior (RW 0x68BDA5, the key RW 0x797AC1); the piece (RW 0x79993D): of every object of TheGameLogic's list (RW 0x97338F, next + 0x8C) whose
//     template name (template + 0x64, RW 0x4065AA: case kept) is the piece's, the one with the smallest Coord3D::GetLengthEstimate (RW 0x4035AC) of its
//     offset to the castle (a strict <: the first of a tie); the upgrade (RW 0x66F5E5); the wall type: an object list (RW 0x759158), else a template (RW
//     0x6D1305), neither: nothing. Then the objects within 1000 (RW 0xBD4388) of the piece (RW 0xA39340: KindOf STRUCTURE (7), then alive (RW 0xC10E20),
//     from the centre in 2D, near to far): the first that the upgrade affects (RW 0x694914), that lacks it (RW 0x691421) and whose template the wall type's
//     (or one of the list's, RW 0x6D1305 each) is equivalent to (RW 0x73D5C2) gets it (Object::giveUpgrade RW 0x69388B) and, for a non-empty reference,
//     is named by it in the script engine's references (RW 0x608397); the rest are passed over.
// NOT PORTED (S-1363): SET_PLAYER_KILLS_OF_TYPE_TO_COUNTER (RW 0x7C38F6: ScoreKeeper + 0x1FC, the per-player kills by template map, RW 0x79E4D8, is not
// ported) stays unported (counted).

#include "GameLogic/ScriptEngine/ScriptActions.h"

#include "Common/CommandPoints.h"
#include "Common/Player.h"
#include "Common/Thing/ThingFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/Upgrade.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/CastleModules.h"
#include "GameLogic/Module/GateModules.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/ScriptEngine/ScriptConditions.h"
#include "GameLogic/ScriptEngine/ScriptEngine.h"

#include <algorithm>

namespace
{
const ScriptParameter &param(const ScriptActionRec &a, size_t i)
{
	static const ScriptParameter kEmpty;
	return i < a.params.size() ? a.params[i] : kEmpty;
}

// Coord3D::GetLengthEstimate, RW 0x4035AC: |the larger of x, y| + 0.25 * |the smaller|, then the same with that result and |z| (every step a float32)
float lengthEstimate3D(float x, float y, float z)
{
	const auto absf = [](float v) { return v < 0.0f ? SimMath::subf32(0.0f, v) : v; };
	const auto estimate = [](float a, float b) { return a > b ? SimMath::addf32(a, SimMath::mulf32(b, 0.25f)) : SimMath::addf32(b, SimMath::mulf32(a, 0.25f)); };
	return estimate(estimate(absf(x), absf(y)), absf(z));
}

// RW 0x79993D (CastleBehavior): of every object whose template is named `pieceName`, the one nearest to the castle by the length estimate (the first of a tie)
Object *nearestCastlePiece(GameLogic &logic, const Object &castle, const std::string &pieceName)
{
	Object *best = nullptr;
	float bestLength = 0.0f;
	const Coord3D &c = *castle.getPosition();
	for (Object *o = logic.getFirstObject(); o; o = o->getNextObject())
	{
		if (!o->getTemplate() || o->getTemplate()->getName() != pieceName)
		{
			continue; // RW 0x79996F
		}
		const Coord3D &p = *o->getPosition();
		const float d = lengthEstimate3D(SimMath::subf32(p.x, c.x), SimMath::subf32(p.y, c.y), SimMath::subf32(p.z, c.z));
		if (!best || bestLength > d) // RW 0x7999B5 .. 0x7999C6
		{
			best = o;
			bestLength = d;
		}
	}
	return best;
}
} // namespace

bool ScriptActions::executeCampaignAction(ScriptEngine &engine, const ScriptActionRec &a, const std::string &name)
{
	if (name == "GATE_OPEN" || name == "GATE_CLOSE") // RW 0x7BD8B8 / 0x7BD826
	{
		Object *o = engine.getUnitNamed(param(a, 0).stringValue);
		auto *gate = o ? dynamic_cast<GateOpenAndCloseBehavior *>(o->findModule("GateOpenAndCloseBehavior")) : nullptr;
		const bool open = name == "GATE_OPEN";
		if (gate && gate->isOpen() != open && gate->isSettled())
		{
			if (open)
				gate->open();
			else
				gate->close();
		}
		return true;
	}
	if (name == "OBJECT_ALLOW_BONUSES") // lane CAMP-1H: RW 0x7BD718 (ScriptActions vtable entry RW 0xC360D8)
	{
		// every object of TheGameLogic's list (RW 0x97338F, next + 0x8C) gets the flag (RW 0x68B907), then the script engine's + 0x1A5D5 for new objects
		const bool allow = param(a, 0).intValue != 0;
		for (Object *o = engine.logic().getFirstObject(); o; o = o->getNextObject())
		{
			o->setReceivingDifficultyBonus(allow);
		}
		engine.setObjectsReceiveDifficultyBonus(allow);
		return true;
	}
	if (name == "PLAYER_SET_MAX_SPELLPOINTS") // lane OWNERFIX-1: RW 0x7BD15B
	{
		for (Player *p : ScriptConditions::players(engine, param(a, 0).stringValue))
		{
			p->science().setRankLevelCap(p->science().rankForPurchasePoints(param(a, 1).intValue)); // RW 0x6AA8EC, RW 0x70EB9A
		}
		return true;
	}
	if (name == "GIVE_PLAYER_UPGRADE") // RW 0x7BBC00
	{
		const UpgradeTemplate *u = Player::resolveUpgrade(param(a, 1).stringValue, false); // RW 0x66F5E5
		if (!u || u->getUpgradeType() != UPGRADE_TYPE_PLAYER)
		{
			return true;
		}
		for (Player *p : ScriptConditions::players(engine, param(a, 0).stringValue))
		{
			p->addUpgrade(u, Player::UPGRADE_STATUS_COMPLETE, false); // RW 0x6AEE22(u, 2, 0)
		}
		return true;
	}
	if (name == "NAMED_RECEIVE_UPGRADE") // RW 0x7BECF6
	{
		Object *o = engine.getUnitNamed(param(a, 0).stringValue);
		const UpgradeTemplate *u = Player::resolveUpgrade(param(a, 1).stringValue, false);
		if (!o || !u)
		{
			return true;
		}
		const int horde = ObjectTemplateInfoBuilder::kindOfIndex("HORDE");
		if (horde >= 0 && o->isKindOf((unsigned)horde))
		{
			engine.note("[S-1363] NAMED_RECEIVE_UPGRADE on a horde: the contain's slots 0xB4 / 0xB8 run as Object::giveUpgrade");
		}
		o->giveUpgrade(u); // RW 0x69388B
		return true;
	}
	if (name == "UPGRADE_NEAREST_WALL") // RW 0x7C7E39
	{
		GameLogic &logic = engine.logic();
		Object *castle = engine.getUnitNamed(param(a, 0).stringValue);
		const bool hasCastle = castle && std::any_of(castle->modules().begin(), castle->modules().end(), [](const std::unique_ptr<BehaviorModule> &m) {
			return dynamic_cast<const CastleBehavior *>(m.get()) != nullptr; // RW 0x68BDA5 with the CastleBehavior key (RW 0x797AC1)
		});
		Object *piece = hasCastle ? nearestCastlePiece(logic, *castle, param(a, 3).stringValue) : nullptr;
		const UpgradeTemplate *u = piece ? Player::resolveUpgrade(param(a, 1).stringValue, false) : nullptr; // RW 0x66F5E5
		if (!u)
		{
			return true;
		}
		const std::vector<std::string> *list = engine.findObjectList(param(a, 2).stringValue); // RW 0x759158
		const ThingTemplate *single = list ? nullptr : logic.things().findTemplate(param(a, 2).stringValue); // RW 0x6D1305
		if (!list && !single)
		{
			return true;
		}
		static const int kStructure = CombatNames::kindOf("STRUCTURE");
		PartitionFilterFn structures([](Object &o) { return o.isKindOf((unsigned)kStructure); });
		PartitionFilterFn alive([](Object &o) { return !o.isEffectivelyDead(); }); // RW 0xC10E20
		const PartitionHits hits =
			logic.partition().iterateObjectsInRange(*piece->getPosition(), 1000.0f, FROM_CENTER_2D, { &structures, &alive }, ITER_SORTED_NEAR_TO_FAR);
		for (const PartitionHit &h : hits)
		{
			Object *o = h.object;
			if (!o || !o->affectedByUpgrade(u) || o->hasUpgrade(u)) // RW 0x694914 / 0x691421
			{
				continue;
			}
			bool typed = false;
			if (single)
			{
				typed = ScriptConditions::equivalentTemplates(single, o->getTemplate()); // RW 0x73D5C2
			}
			else
			{
				for (const std::string &typeName : *list)
				{
					const ThingTemplate *tt = logic.things().findTemplate(typeName); // RW 0x6D1305
					if (tt && ScriptConditions::equivalentTemplates(tt, o->getTemplate()))
					{
						typed = true;
						break;
					}
				}
			}
			if (!typed)
			{
				continue;
			}
			o->giveUpgrade(u); // RW 0x69388B
			if (!param(a, 4).stringValue.empty())
			{
				engine.setReference(param(a, 4).stringValue, *o); // RW 0x608397
			}
			break;
		}
		return true;
	}
	if (name == "SET_PLAYER_COMMAND_POINTS_USED_TO_COUNTER") // RW 0x7C376D
	{
		if (Player *p = ScriptConditions::firstPlayer(engine, param(a, 0).stringValue))
		{
			engine.counter(param(a, 1).stringValue).value = p->commandPoints().getUsage(); // RW 0x6A7AC7
		}
		return true;
	}
	if (name == "UNIT_CHANGE_OBJECT_STATUS") // RW 0x7C4360
	{
		Object *o = engine.getUnitNamed(param(a, 0).stringValue);
		const int bit = param(a, 1).intValue;
		if (o && bit >= 0 && bit < 128)
		{
			o->setStatus((unsigned)bit, param(a, 2).intValue != 0); // RW 0x62684D
		}
		return true;
	}
	return false;
}

std::vector<std::string> ScriptActions::campaignStopLines()
{
	return {
		"[S-1363] SET_PLAYER_KILLS_OF_TYPE_TO_COUNTER (RW 0x7C38F6: ScoreKeeper + 0x1FC, the kills by template) stays unported (counted); NAMED_RECEIVE_UPGRADE on a horde runs Object::giveUpgrade instead of the "
		"contain's slots 0xB4 / 0xB8 (noted)",
		"[S-1365] Team::updateState (RW 0x7A208C, lane CAMP-1H) runs the team scripts and flags except: the entered / exited flag + 0x5C (computed from the "
		"members' enter / exit frames, RW 0x68DD46), teamEventsList (RW 0x7396E8 -> the members' AI RW 0x662597), the attacker records' expiry (RW "
		"0x7A1FB1 / 0x7A2004), the team's vslot 0x14 (RW 0x7A59CB), the AIPlayer's team building (+ 0x112 / + 0x113) and the enemy scan's off-map filter",
		"[S-1712] Object::initObject's player object modifiers (RW 0x6AD3E6 -> RW 0x6AD2B5 when Player + 0xAC + 0xB0 + 0xB4 > 0: health scale, body vslot "
		"0x6C, Object + 0x39D bits) are not ported; their writers are not located",
	};
}
