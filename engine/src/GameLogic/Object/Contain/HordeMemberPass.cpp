// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
//
// HordeContain's member pass (lane MOVE-1): the per-member order and the move hub that put a horde's members on their slots, as horde-and-movement.md
// sections 2.2 and 2.3 describe them.
//
// TARGET FACTS (RotWK game.dat, caveat S-001). The member order is RW 0x877A7A (the twin of B1 HordeMemberOrder00245420.cpp), the move hub RW 0x87468B
// (the twin of B1 0x002417E0, read in full: targets/game/reverse/attempts/0x002417e0.cpp and analysis/0x002417e0.md). The AI vtable slots the hub
// calls were identified in the RotWK binary: +0x210 (RW 0x662916) sets the locomotor goal explicit (type 2), +0x214 (0x662934) sets it explicit with
// path (type 4; the old path is deleted unless the goal already was type 4), +0x21C (0x66297C) sets the goal angle (type 3), +0x220 (0x662997) clears
// it (type 0); RW doLocomotor (0x669932) moves a type 2 / 4 goal straight at the goal with a validity check and a fallback path (AIMover::doLocomotor).
// The members therefore walk STRAIGHT to their slots with their own locomotors (they are not pathfound individually: the horde object paths, spec 2.2
// claims otherwise); the horde-owner distances use the owner's path remaining length.
//   Hub constants: snap threshold t = min(maxAcceleration, 0.2 * maxSpeed) (RW 0xBDAD78 = 0.2); turn threshold 10 degrees (0.17453294, RW 0xC5B69C).
//   The slot is "behind" a member when (slot - member) . owner forward < 0 (B1 BfmeFacingDotProduct.cpp: the facing is the OWNER's).
//   The slot cell is clear when nothing but the owner, its members and other hordes occupies the cells around the member (B1 0x23BE60).
//
// WHAT IS INFERENCE (stop S-222, docs/STOPS.md): the orientation handed to the hub is the horde's angle plus the slot record's angle (0 in all data); the
// leash command (0, 2) of the order (B1 0x1F1370, "pull a member off its target") is AI command 0x31, busy (lane AI-2: RW 0x852E2A -> RW 0x66498A), counted only (S-892);
// the member pass re-arms itself while any member walked, turned or waited (the retail bookkeeping H+0xE8 / H+0xD8 is only partly known); the RotWK-only
// crowded-slot search of the near arm (RW 0x874C63-0x874EE9: it walks a probe point from the member towards a crowded slot cell and keeps it in its own locals;
// no write of the destination or of the member was found, so leaving it out changes nothing; lane BACKLOG-8: the BFME2 decomp's byte-matched
// HordeContain::_updatePosition confirms it: the candidate and its best cost are locals nothing reads after the loop) and the frozen / melee branches (H+0x1FC, H+0x204) are not
// ported; the slot's kind-1 reservation (RW 0x68B399 -> 0x8E2615, S-164) is not made. Lane SMOOTH-3: the near arm is RotWK's (RW 0x874F09 .. 0x8751C1), not
// BFME1's: turn first, snap only while the horde stands, no walk to a free cell (that walk is the BFME1 hub's block 22).

#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/Combat/CombatLineOfSight.h"
#include "GameLogic/Combat/CombatQueries.h"
#include "GameLogic/AI/AIStateMachine.h"
#include "GameLogic/AI/AIClosestEnemy.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/Weapon.h"
#include "GameLogic/WeaponSet.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/HordeAIUpdate.h"
#include "GameLogic/Object/Contain/HordeContainBehaviorData.h"
#include "GameLogic/Object/Contain/HordeContainCore.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Contain/FormationCrossing.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SimMath.h"

#include "GameLogic/AI/AIGuard.h"
#include "GameLogic/Object/PartitionManager.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace
{
const float kPi = 3.14159274f;
const float kTwoPi = 6.28318548f;
const float kTurnThreshold = 0.17453294f; // RW 0xC5B69C
const float kSpeedFraction = 0.2f;         // RW 0xBDAD78
const float kNearestMemberSearch = 99999.0f; // RW 0xBDF350 (RW 0x86FA87: the reach without a range and the start of the search)

// |a| of a binary32 (the sign bit cleared: no rounding, no libm)
float absF32(float a)
{
	return a < 0.0f ? SimMath::subf32(0.0f, a) : a;
}

float normalizeAngle(float a)
{
	if (a > kPi)
	{
		do
		{
			a = SimMath::subf32(a, kTwoPi);
		} while (a > kPi);
	}
	if (-kPi < a)
	{
		return a;
	}
	do
	{
		a = SimMath::addf32(a, kTwoPi);
	} while (-kPi >= a);
	return a;
}

struct Bits
{
	int machine = ObjectTemplateInfoBuilder::kindOfIndex("MACHINE");
	int dozer = ObjectTemplateInfoBuilder::kindOfIndex("DOZER");
	int horde = ObjectTemplateInfoBuilder::kindOfIndex("HORDE");
	int bannerCarrier = ObjectTemplateInfoBuilder::kindOfIndex("HORDE_BANNER_CARRIER");
	int moving = AIUpdateInterface::modelConditionBit("MOVING");
	int transportMoving = AIUpdateInterface::modelConditionBit("TRANSPORT_MOVING");
	int climbing = AIUpdateInterface::modelConditionBit("CLIMBING");               // condition 0x67
	int rappelling = AIUpdateInterface::modelConditionBit("RAPPELLING");           // condition 0x69
	int scalingWall = AIUpdateInterface::modelConditionBit("SCALING_WALL_HORDE");  // condition 0x1BB
	int runningDown = ObjectTemplateInfoBuilder::objectStatusIndex("RUNNING_DOWN_FROM_BEHIND"); // status 0x4B
};
const Bits &bits()
{
	static const Bits b;
	return b;
}
bool hasKind(const Object &o, int bit)
{
	return bit >= 0 && o.isKindOf((unsigned)bit);
}

// RW 0x693A1A(0): the object itself when it is a HORDE, else its container when that is a HORDE, else none
const Object *hordeOfObject(const Object *o)
{
	if (!o)
	{
		return nullptr;
	}
	if (hasKind(*o, bits().horde))
	{
		return o;
	}
	const Object *c = o->getContainedBy();
	return c && hasKind(*c, bits().horde) ? c : nullptr;
}

// RW 0x86BDD3 (member AI, target): the member attacks (AI vslot 0x1BC) and its machine's goal object (machine + 0x20, RW 0x8DBACE) is `target` or shares its horde
bool attacksTarget(AIUpdateInterface &ai, Object &member, Object *target)
{
	if (!target || !ai.isStateActive())
	{
		return false;
	}
	const AIStateMachine *machine = ai.stateMachineOrNull();
	Object *victim = machine ? machine->goalObject() : nullptr;
	if (!victim)
	{
		return false;
	}
	if (victim == target)
	{
		return true;
	}
	const Object *vh = hordeOfObject(victim);
	(void)member;
	return vh && vh == hordeOfObject(target);
}
} // namespace

// lane MOVE-2: slot 0x14, RW 0x87594C (read with Ghidra), called by HordeAIUpdate::aiDoCommand RW 0x89E169 before the horde's command runs
void HordeContain::prepareMembersForCommand(Object *target)
{
	Object *horde = getObject();
	// interface + 0x58 (members on their way into a garrison): slot 0x10 = RW 0x8759FF(0): they rejoin the horde (INFERENCE S-1501: as TransportContain's removal runs
	// RW 0x8759FF(1), through acceptMemberFromGarrison; RW's re-form without the snap of the argument 1)
	if (!m_garrisonEntering.empty())
	{
		const std::vector<ObjectID> entering(m_garrisonEntering.begin(), m_garrisonEntering.end());
		for (ObjectID id : entering)
		{
			if (Object *m = horde->logic().findObjectByID(id))
			{
				acceptMemberFromGarrison(m);
			}
		}
	}
	// interface + 0x184 (the melee): slot 0x138 = RW 0x86C0F9, the fight ends (HordeAIUpdate::commandAccepted calls the AI's endMelee before this)
	if (m_meleeEngaged)
	{
		setMeleeEngaged(false);
	}
	// the contain list (RW 0x865598 copy), in its order: a member with an AI that does not attack `target` and is not busy (AI vslot 0x1C4) gets RW 0x852E2A(0, 2)
	const std::vector<Object *> members(m_members.begin(), m_members.end());
	for (Object *m : members)
	{
		AIUpdateInterface *ai = m ? m->getAIUpdateInterface() : nullptr;
		if (!ai || attacksTarget(*ai, *m, target) || ai->isBusy())
		{
			continue;
		}
		ai->aiBusy(CMD_FROM_AI);
		++m_stats.handoffBusy;
	}
}

// ---- lane ARCHER-1: the HordeAttackNugget's fire -------------------------------------------------------------------------------------------------------------------
// TARGET FACTS (RotWK game.dat, caveat S-001; read with Ghidra and capstone). The nugget (RW ctor 0x911B39) fires through its slots 5 / 6 (RW 0x911A58 at an object,
// RW 0x911AC9 at a position: tier B same-shape to the BFME2 decomp's Made002CCBCA.cpp): the source's contain (Object + 0x258) gives its horde interface (slot 0x7C);
// unless LockWeaponSlot is 5 (unlocked) the source's slot is locked temporarily (RW 0x69121A), then the interface's slot 4 (RW 0x875221) gets (victim, ClosestMemberOnly)
// or its slot 0 (RW 0x875550) the position. RW 0x875221 is BFME1's HordeContain::attackTargetNow (Open-BFME-1 Rva00241F10MemberAttackTarget.cpp, the donor) with
// RotWK's changes: the ClosestMemberOnly argument, the member walking test, the melee-weapon branch and a pick that is no longer the plain nearest member.
// The spread of the fire over the target horde is RW 0x86FA87 (contain slot 0x48, the victim horde's): every member of the victim horde within the attacker's
// range has its distance multiplied by GameLogicRandomValueReal(0.66, 1.33) (RW 0xC0F1C4 / 0xC5B138; HordeContain.cpp line 0x1544), and the attacker takes the
// smallest product: a randomised nearest, so the archers' shots land on different men. No retail weapon sets ClosestMemberOnly (RotWK 2.01 INI.big).

// RW 0x86C6EB: a MELEE_HORDE (template + 0x116 bit 7) whose current weapon is a MeleeWeapon, or that has none, does not release its members (its Amoeba fights)
static bool meleeHordeRefusesRelease(Object &horde)
{
	static const int kMeleeHorde = ObjectTemplateInfoBuilder::kindOfIndex("MELEE_HORDE");
	if (!hasKind(horde, kMeleeHorde))
	{
		return false;
	}
	ObjectWeapons *w = horde.getWeapons();
	Weapon *cur = w ? w->currentWeapon() : nullptr;
	return !cur || !cur->getTemplate() || cur->getTemplate()->m_meleeWeapon; // RW 0x441B59
}

// RW 0x744AAA(attacker, candidate, weapon) (tier A: the BFME2 decomp's rva003430A3): a ranged weapon (not a MeleeWeapon RW 0x441B59, not a contact weapon: RotWK's
// RW 0x9188EB answers false) of an ATTACK_NEEDS_LINE_OF_SIGHT (template + 0x10F bit 3) or CAN_SHOOT_OVER_WALLS (+ 0x122 bit 6) attacker needs the line of sight
// filter RW 0x6616AC (vtable 0xC1D620 on the stack, + 8 the attacker; lane LOS-1: CombatLineOfSight::filterAllows, the terrain line and the pathfinder's view block)
static bool weaponFilterAllows(Object &attacker, Object &candidate, Weapon *weapon, HordeContain::AttackStats &stats)
{
	static const int kNeedsLos = ObjectTemplateInfoBuilder::kindOfIndex("ATTACK_NEEDS_LINE_OF_SIGHT");
	static const int kOverWalls = ObjectTemplateInfoBuilder::kindOfIndex("CAN_SHOOT_OVER_WALLS");
	if (!weapon || !weapon->getTemplate() || weapon->getTemplate()->m_meleeWeapon)
	{
		return true;
	}
	if (hasKind(attacker, kNeedsLos) || hasKind(attacker, kOverWalls))
	{
		++stats.losTests;
		if (!CombatLineOfSight::filterAllows(attacker, candidate))
		{
			++stats.losRefused;
			return false;
		}
	}
	return true;
}

// RW 0x87541E calls RW 0x6FF7FA(source, victim) (BFME2 0x8721F7 -> 0x6FE193): AI::canAttackFromHere, the same layer rule included (lane WALLMELEE-1)
static bool canReachFromHere(Object &source, Object *victim)
{
	return victim && AI::canAttackFromHere(source, *victim);
}

// a member's slot record is in the member map (RW 0x6B4E57 on interface + 0x60) and its rank is one of RanksToReleaseWhenAttacking (module data + 0x1B8; the rank is the
// first field of the slot record, interface + 0x6C, 0x1C bytes each)
static bool memberRankReleased(const HordeContainCore &core, const HordeContainModuleData &data, const Object &member, bool &hasSlot)
{
	const int slot = core.slotOf(member.getID());
	const std::vector<HordeContainCore::Slot> &slots = core.slots();
	hasSlot = slot >= 0 && (size_t)slot < slots.size();
	return hasSlot && data.m_ranksToReleaseWhenAttacking.count(slots[(size_t)slot].rank) != 0;
}

// RW 0x870C29
Object *HordeContain::closestMemberTo(const Object &victim) const
{
	GameLogic &logic = getObject()->logic();
	Object *best = nullptr;
	float bestD = 1000000.0f; // RW 0xBDCDC0
	auto consider = [&](Object *m) {
		if (!m || m == &victim)
		{
			return;
		}
		const float dx = SimMath::subf32(m->getPosition()->x, victim.getPosition()->x);
		const float dy = SimMath::subf32(m->getPosition()->y, victim.getPosition()->y);
		const float d = SimMath::addf32(SimMath::mulf32(dy, dy), SimMath::mulf32(dx, dx)); // RW 0x870CA8 .. 0x870CAC
		if (d < bestD)
		{
			best = m;
			bestD = d;
		}
	};
	for (Object *m : m_members)
	{
		consider(m);
	}
	for (ObjectID id : m_garrisonEntering) // interface + 0x54 (contain + 0x170), by id
	{
		consider(logic.findObjectByID(id));
	}
	return best;
}

// contain slot 0x110 (RW 0x87055D)
Object *HordeContain::firstMember() const
{
	if (!m_members.empty())
	{
		return m_members.front();
	}
	return m_garrisonEntering.empty() ? nullptr : getObject()->logic().findObjectByID(*m_garrisonEntering.begin());
}

// contain slot 0x48 (RW 0x86FA87, read in full; the last argument, 0 from every caller ported, picks the logic generator RW 0x6D332C over the client's RW 0x6D33AB).
// The reach is `range` when it is above 0 (RW 0xC1B594), else 99999 (RW 0xBDF350). Over the contain list (slot 0x118) in its order: a member (with the status 0x3F
// only when `skipTagged` is false) whose 3D distance to `pos` (RW 0x403111, compared unrounded) is below the reach; with a range its distance (stored as a float) is
// multiplied (SSE) by GameLogicRandomValueReal(0.66, 1.33, line 0x1544), drawn for every member within the reach; the smallest product strictly below the best so far
// wins when the attacker's current weapon (none: every member) passes RW 0x744AAA. With an empty contain list the members on their way into a garrison (the map at
// interface + 0x54, by id; effectively dead ones skipped: Object + 0x458 bit 0) are measured the same way (line 0x1501) without the weapon filter.
Object *HordeContain::pickMemberNear(bool skipTagged, const Coord3D &pos, float range, Object *attacker)
{
	GameLogic &logic = getObject()->logic();
	static const int kTagged = ObjectTemplateInfoBuilder::objectStatusIndex("TAGGED"); // status 0x3F
	const float reach = range > 0.0f ? range : kNearestMemberSearch;
	Weapon *weapon = nullptr;
	if (attacker)
	{
		ObjectWeapons *w = attacker->getWeapons();
		weapon = w ? w->currentWeapon() : nullptr; // RW 0x68B58C(0)
	}
	auto score = [&](Object &m, int line, float &out) {
		const double d = SimMath::length3d(SimMath::subf32(pos.x, m.getPosition()->x), SimMath::subf32(pos.y, m.getPosition()->y),
			SimMath::subf32(pos.z, m.getPosition()->z));
		if (!((double)reach > d))
		{
			return false;
		}
		out = (float)d; // RW 0x86FD10 fst dword
		if (range > 0.0f)
		{
			const float f = logic.random().getValueReal(0.66f, 1.33f, "HordeContain.cpp", line);
			out = SimMath::mulf32(f, out);
		}
		return true;
	};
	Object *best = nullptr;
	float bestD = kNearestMemberSearch;
	if (!m_members.empty())
	{
		const ContainedItemsList members = m_members; // the slot 0x118 copy
		for (Object *m : members)
		{
			if (!m || (kTagged >= 0 && m->testStatus((unsigned)kTagged) && skipTagged))
			{
				continue;
			}
			float d = 0.0f;
			if (!score(*m, 0x1544, d))
			{
				continue;
			}
			if (d < bestD && (!attacker || !weapon || weaponFilterAllows(*attacker, *m, weapon, m_attackStats)))
			{
				best = m;
				bestD = d;
			}
		}
		return best;
	}
	const std::vector<ObjectID> entering(m_garrisonEntering.begin(), m_garrisonEntering.end());
	for (ObjectID id : entering)
	{
		Object *m = logic.findObjectByID(id);
		if (!m || m->isEffectivelyDead() || (kTagged >= 0 && m->testStatus((unsigned)kTagged) && skipTagged))
		{
			continue;
		}
		float d = 0.0f;
		if (score(*m, 0x1501, d) && d < bestD)
		{
			best = m;
			bestD = d;
		}
	}
	return best;
}

// lane TARGET-1: RW 0x86FA87 with no position: over the contain list in its order the first entry (skipTagged: the first not TAGGED, status 0x3F), else over the
// members on their way in (the map at interface + 0x54, by id) the first one found (skipTagged: the first found and not TAGGED); no member: null
Object *HordeContain::pickMemberNoPosition(bool skipTagged) const
{
	static const int kTagged = ObjectTemplateInfoBuilder::objectStatusIndex("TAGGED"); // status 0x3F
	if (!m_members.empty())
	{
		if (skipTagged)
		{
			for (Object *m : m_members)
			{
				if (m && !(kTagged >= 0 && m->testStatus((unsigned)kTagged)))
				{
					return m;
				}
			}
		}
		return m_members.front(); // RW returns the list head's object when no untagged member was found (piVar5 still the head)
	}
	GameLogic &logic = getObject()->logic();
	if (m_garrisonEntering.empty())
	{
		return nullptr;
	}
	if (!skipTagged)
	{
		return logic.findObjectByID(*m_garrisonEntering.begin());
	}
	for (ObjectID id : m_garrisonEntering)
	{
		Object *m = logic.findObjectByID(id);
		if (m && !(kTagged >= 0 && m->testStatus((unsigned)kTagged)))
		{
			return m;
		}
	}
	return nullptr;
}

// HordeContainInterface slot 4 (RW 0x875221)
void HordeContain::attackTargetNow(Object *victim, bool closestMemberOnly)
{
	Object *horde = getObject();
	if (!victim || meleeHordeRefusesRelease(*horde))
	{
		return;
	}
	++m_attackStats.fires;
	// interface + 0x58: the members on their way into a garrison come back first (slot 0x10, RW 0x8759FF(0))
	if (!m_garrisonEntering.empty())
	{
		returnToFormation(false);
	}
	const ContainedItemsList members = m_members; // RW 0x865598
	// the victim's horde: the victim itself when it is a HORDE (template + 0x115 bit 5), else whatever contains it (Object + 0x27C)
	Object *victimHorde = hasKind(*victim, bits().horde) ? victim : victim->getContainedBy();
	Object *only = closestMemberOnly ? closestMemberTo(*victim) : nullptr; // RW 0x870C29: none found -> every member acts
	static const int kMeleeAttacking = ObjectTemplateInfoBuilder::objectStatusIndex("IS_MELEE_ATTACKING"); // status 0x1C
	const HordeContainModuleData &data = hordeData();
	for (Object *m : members)
	{
		if (!m || (only && m != only))
		{
			continue;
		}
		bool hasSlot = false;
		const bool released = memberRankReleased(*m_core, data, *m, hasSlot);
		AIUpdateInterface *ai = m->getAIUpdateInterface();
		if (!hasSlot || !ai || ai->isMoving()) // RW 0x8752D3 / + 0x260 / RW 0x664485
		{
			continue;
		}
		ObjectWeapons *w = m->getWeapons();
		Weapon *weapon = w ? w->currentWeapon() : nullptr;
		if (weapon && weapon->getTemplate() && weapon->getTemplate()->m_meleeWeapon)
		{
			// RW 0x875320: a busy member (AI slot 0x1C4) goes idle (RW 0x5E821A, CMD_FROM_AI); one that is not IS_MELEE_ATTACKING attacks what it touches (RW 0x69675C(0))
			++m_attackStats.meleeMembers;
			if (ai->isBusy())
			{
				ai->aiIdle(CMD_FROM_AI);
			}
			if (!(kMeleeAttacking >= 0 && m->testStatus((unsigned)kMeleeAttacking)))
			{
				if (HordeAIUpdate *h = dynamic_cast<HordeAIUpdate *>(horde->getAIUpdateInterface()))
				{
					h->touchAttack(*m, *victim);
				}
			}
			continue;
		}
		if (!released || attacksTarget(*ai, *m, victim)) // RW 0x87535A .. 0x8753A3 (RW 0x86BDD3)
		{
			continue;
		}
		Object *candidate = victim;
		if (victimHorde)
		{
			if (ContainModuleInterface *vc = victimHorde->getContain())
			{
				if (HordeContain *vh = dynamic_cast<HordeContain *>(vc))
				{
					// the reach: the current weapon's attack range (RW 0x6CA935, stored as a float) unless it is a MeleeWeapon or there is none: 0
					const float range = weapon ? w->currentAttackRangeNoTarget() : 0.0f;
					candidate = vh->pickMemberNear(false, *m->getPosition(), range, m);
					if (!candidate)
					{
						candidate = vh->firstMember(); // slot 0x110
					}
				}
				else
				{
					++m_attackStats.otherContainer; // the slot 0x48 of other contains is not ported: the victim stays the pick
				}
			}
		}
		if (canReachFromHere(*m, candidate))
		{
			if (ai->aiAttackObject(candidate, CMD_FROM_AI)) // RW 0x66C536(candidate, 0x7FFFFFFF shots, 2)
			{
				++m_attackStats.orders;
			}
		}
		else
		{
			++m_attackStats.outOfReach;
			markDirty(); // interface + 4 = 1
		}
	}
}

// HordeContainInterface slot 0 (RW 0x875550; BFME2 decomp HordeContainIface11CSlots.cpp:4218, byte-matched; BFME1 6b159dc07 adds an AI vslot 0x184 test RotWK
// lacks): the same guard; every member of a copy of the member map (RW 0x865598) with an AI (+ 0x260) and a released rank (+ 0x1B8) gets aiAttackPosition(pos,
// 0x7FFFFFFF shots, CMD_FROM_AI) (RW 0x6961F1, tier A to the BFME2 decomp's AICommandInterface::aiAttackPosition; lane HORDEPOS-1)
void HordeContain::attackPositionNow(const Coord3D &pos)
{
	if (meleeHordeRefusesRelease(*getObject()))
	{
		return;
	}
	const HordeContainModuleData &data = hordeData();
	const ContainedItemsList members = m_members;
	for (Object *m : members)
	{
		bool hasSlot = false;
		AIUpdateInterface *ai = m ? m->getAIUpdateInterface() : nullptr;
		if (ai && memberRankReleased(*m_core, data, *m, hasSlot))
		{
			ai->aiAttackPosition(pos, 0x7FFFFFFF, CMD_FROM_AI);
			++m_attackStats.positionOrders;
		}
	}
}

const char *HordeContain::attackStopLine()
{
	return "[S-2610] HordeAttackNugget fire (lane ARCHER-1): HordeContain::attackTargetNow is RotWK's RW 0x875221 and the member pick RW 0x86FA87 (a randomised nearest: "
	       "every enemy member in reach has its distance times GameLogicRandomValueReal(0.66, 1.33), the smallest product wins), read in full; INFERENCE / not ported: the "
	       "line of sight filter RW 0x6616AC of ATTACK_NEEDS_LINE_OF_SIGHT / CAN_SHOOT_OVER_WALLS attackers is ported (lane LOS-1), RW 0x6FF7FA's AI byte + 0x3CC is "
	       "taken as unset (its layer rule is ported, lane WALLMELEE-1), the melee member's touch attack RW 0x69675C uses the Amoeba reach rule (S-588), a victim held by a container that is "
	       "not a HordeContain stays the pick (that contain's slot 0x48 is not read); the position fire RW 0x875550 orders every released member to attack the position "
	       "(aiAttackPosition RW 0x6961F1, lane HORDEPOS-1)";
}

// TransportContain::update, the part BFME added (B1 TransportContainUpdate.cpp): the owner's MOVING (condition 60 in BFME1, 61 in RotWK's registry) is
// mirrored onto the passengers as TRANSPORT_MOVING (88 / 89) whenever the owner's flag changes
void HordeContain::mirrorMovingCondition()
{
	const bool owner = getObject()->testModelCondition(bits().moving);
	if (owner == m_propagatedMoving)
	{
		return;
	}
	m_propagatedMoving = owner;
	for (Object *m : m_members)
	{
		if (m)
		{
			m->setModelConditionState(bits().transportMoving, owner);
		}
	}
}

// B1 BfmeIsPositionAhead (the facing is the OWNER's): the slot lies behind the member along the horde's forward direction
bool HordeContain::isMemberAheadOfSlot(const Object &member, const Coord3D &slotPos) const
{
	const Object *horde = getObject();
	const float *b = horde->getBasis();
	const float dx = SimMath::subf32(slotPos.x, member.getPosition()->x);
	const float dy = SimMath::subf32(slotPos.y, member.getPosition()->y);
	return SimMath::addf32(SimMath::mulf32(*(volatile float *)&dx, b[0]), SimMath::mulf32(*(volatile float *)&dy, b[3])) < 0.0f;
}

// B1 Rva0023BE60NearbyObjectsCheck.cpp: nothing but the owner, its members and other hordes stands in the cells around the member
bool HordeContain::slotCellClear(Object &member) const
{
	Object *horde = getObject();
	AIUpdateInterface *ai = horde->getAIUpdateInterface();
	if (!ai || !ai->world().mapReady())
	{
		return true;
	}
	if (hasKind(member, bits().machine))
	{
		return true; // MACHINE members always pass
	}
	AIWorld &w = ai->world();
	Pathfinder &pf = w.pathfinder();
	ICoord2D cell;
	if (!pf.worldToCell(member.getPosition(), &cell))
	{
		// worldToCell clamps: the position is outside the grid, nothing can stand there
	}
	for (int dy = -1; dy <= 1; ++dy)
	{
		for (int dx = -1; dx <= 1; ++dx)
		{
			const PathfindCell *c = pf.cellAt(cell.x + dx, cell.y + dy);
			if (!c)
			{
				continue;
			}
			for (PathfindOccupantKind kind : { OCC_POSITION, OCC_HORDE_POSITION, OCC_GROUND_GOAL })
			{
				for (const PathfindOccupant *o = c->occupants(kind); o; o = o->next)
				{
					if (o->owner == horde->getID() || o->owner == member.getID())
					{
						continue;
					}
					Object *other = w.findObject(o->owner);
					if (!other)
					{
						return false; // B1: an id no object answers to is not clear
					}
					if (other->getContainedBy() == horde || hasKind(*other, bits().horde))
					{
						continue;
					}
					return false;
				}
			}
		}
	}
	return true;
}

// RW 0x871897 (the member order's destination step): unless the horde scales a wall (contain slot 0x238, RW 0x86BD54) and the member is KindOf
// CAN_CLIMB_WALLS (that branch is RW 0x86E214, lane BACKLOG-8: HordeWallScaling.cpp, S-4461) the pathfinder's RW 0x6F0889 (lane MOVE-2: Pathfinder::adjustHordeMemberDestination). Before MOVE-2 the port tested
// only the slot's own cell (trunc, not the footprint), slid toward the horde's centre and, when nothing passed, left the slot as it was: a member whose slot lay
// on a cliff or behind an obstacle walked into it, its straight steps refused, and stood at the end of a fallback path for good (a member of a
// MordorFighterHorde never left its spawn on "map mp fall back 4p", 1809 from its slot at the end of the march). RW also refuses a slot whose cell line to
// the horde's cell crosses a cliff / obstacle / pinched cell or whose footprint is not level, and falls back to the horde's own cell.
bool HordeContain::adjustMemberDestination(Object &member, Coord3D &dest) const
{
	AIUpdateInterface *ai = member.getAIUpdateInterface();
	AIUpdateInterface *hordeAi = getObject()->getAIUpdateInterface();
	// lane BACKLOG-8, RW 0x8718A5 .. 0x8718CC: a horde scaling a wall gives a KindOf CAN_CLIMB_WALLS member (template + 0x11F bit 0) the climb's position
	static const int canClimbWalls = ObjectTemplateInfoBuilder::kindOfIndex("CAN_CLIMB_WALLS");
	if (isScalingWall() && member.isKindOf((unsigned)canClimbWalls))
	{
		const_cast<HordeContain *>(this)->wallScalingMemberPosition(member, dest, *getObject());
		return true;
	}
	if (!ai || !hordeAi || !ai->world().mapReady())
	{
		return true;
	}
	const PathfindLocomotorInfo info = ai->locomotorInfo();
	return ai->world().pathfinder().adjustHordeMemberDestination(ai->adapter(), info, hordeAi->adapter(), &dest);
}

float HordeContain::worstMemberSlotError() const
{
	const Object *horde = getObject();
	HordeContainCore::Placement owner;
	owner.position = *horde->getPosition();
	owner.angle = horde->getOrientation();
	owner.computeTrig(); // lane UBER-2B: once for every member below
	float worst = 0.0f;
	for (const Object *m : m_members)
	{
		if (!m || m_core->slotOf(m->getID()) < 0)
		{
			continue;
		}
		float slotAngle = 0.0f;
		const Coord3D slot = m_core->getSlotWorldPos(m->getID(), owner, &slotAngle);
		const float d = SimMath::length2d(SimMath::subf32(slot.x, m->getPosition()->x), SimMath::subf32(slot.y, m->getPosition()->y));
		worst = d > worst ? d : worst;
	}
	return worst;
}

namespace
{
// Enhanced only. Project the original ranks onto the direction of relative travel. Their
// centre need not be the horde object (some formations have all ranks ahead of it).
struct PassageFootprint
{
	Coord3D centre;
	float width, depth; // half extents
};

float project(const Coord3D &p, const Coord3D &origin, float x, float y)
{
	using namespace SimMath;
	return addf32(mulf32(subf32(p.x, origin.x), x), mulf32(subf32(p.y, origin.y), y));
}

// A waiting soldier can move a short distance directly to its new slot,
// without a locomotor stride. Stop at the first shoulder along that step
// until the soldier ahead has made room. This also orders the return.
Coord3D stepInsideRank(const Coord3D &here, const Coord3D &goal, const ContainModuleInterface::ContainedItemsList &units)
{
	using namespace SimMath;
	const float x = subf32(goal.x, here.x), y = subf32(goal.y, here.y);
	const float len = length2d(x, y);
	if (len == 0.0f) return goal;
	const float ux = divf32(x, len), uy = divf32(y, len);
	float limit = len;
	const float gap = mulf32(2.0f, HordeContain::kMaxMemberRadius);
	const float gapSqr = mulf32(gap, gap);
	for (const auto *other : units)
	{
		if (!other || other->isEffectivelyDead()) continue;
		const Coord3D &p = *other->getPosition();
		const float along = project(p, here, ux, uy);
		if (along <= 0.0f || along >= addf32(limit, gap)) continue;
		const float across = absF32(project(p, here, uy, -ux));
		if (across >= gap) continue;
		const float keep = (float)sqrtd((double)subf32(gapSqr, mulf32(across, across)));
		if (along <= keep) return here;
		limit = std::min(limit, subf32(along, keep));
	}
	if (limit == len) return goal;
	return {addf32(here.x, mulf32(limit, ux)), addf32(here.y, mulf32(limit, uy)), goal.z};
}

constexpr float maxPassageRadius = HordeContainCore::maxPassageRadius;
constexpr float maxPassageTravel = 144.0f;

// The by-index slot coordinates include the per-soldier random offsets.
// A disc around the leader bounds the formation at every facing.
struct ClosingCourse
{
	static constexpr float minSpeed = 8.0f;
	float x, y, speed;

	ClosingCourse(const Coord3D &travel, const Coord3D &incoming)
	{
		using namespace SimMath;
		x = subf32(travel.x, incoming.x);
		y = subf32(travel.y, incoming.y);
		speed = length2d(x, y);
		if (speed >= minSpeed)
		{
			x = divf32(x, speed);
			y = divf32(y, speed);
		}
	}

	// The outer files of a column need one body diameter. Guards also
	// need time to turn and step aside. The full test uses the same gaps.
	static constexpr float fileStep = 10.0f, guardClearance = 18.0f;

	bool withinReach(const Coord3D &owner, const Coord3D &other, float radius, bool moving) const
	{
		using namespace SimMath;
		if (speed < minSpeed) return false;
		// At coordinates below 2^20 a world position rounds by at most
		// 1/16 per axis. Four extra units cover both rotations and the
		// projections. Beyond these bounds use the full slot test.
		constexpr float extent = 1048576.0f;
		if (!(radius < maxPassageRadius && absF32(owner.x) < extent && absF32(owner.y) < extent &&
			absF32(other.x) < extent && absF32(other.y) < extent)) return true;
		const float span = addf32(radius, 4.0f);
		if (absF32(project(other, owner, y, -x)) > addf32(span, moving ? fileStep : guardClearance)) return false;
		const float ahead = project(other, owner, x, y);
		if (ahead > addf32(span, addf32(speed, moving ? 16.0f : 32.0f))) return false;
		// A stationary guard may still need to wait for a trailing soldier.
		return !moving || ahead >= -addf32(span, 24.0f);
	}
};

PassageFootprint footprint(const HordeContainCore &core, const HordeContainCore::Placement &owner, float x, float y)
{
	using namespace SimMath;
	float low = 0, high = 0, rear = 0, front = 0;
	for (int i = 0; i < (int)core.slots().size(); ++i)
	{
		const Coord3D p = core.getSlotWorldPosByIndex(i, owner);
		const float dx = subf32(p.x, owner.position.x), dy = subf32(p.y, owner.position.y);
		const float side = addf32(mulf32(dx, y), mulf32(dy, -x));
		const float along = addf32(mulf32(dx, x), mulf32(dy, y));
		if (!i || side < low) low = side;
		if (!i || side > high) high = side;
		if (!i || along < rear) rear = along;
		if (!i || along > front) front = along;
	}
	const float s = mulf32(0.5f, addf32(low, high)), f = mulf32(0.5f, addf32(front, rear));
	Coord3D centre = owner.position;
	centre.x = addf32(centre.x, addf32(mulf32(x, f), mulf32(y, s)));
	centre.y = addf32(centre.y, subf32(mulf32(y, f), mulf32(x, s)));
	return { centre, mulf32(0.5f, subf32(high, low)), mulf32(0.5f, subf32(front, rear)) };
}

// Read the path without advancing the locomotor's cached point ahead. A turn or
// the end of a short order limits how far a formation needs to make room.
Coord3D predictedTravel(const Path *path, const Coord3D &origin, const HordeContainCore &core, float speed, bool longLookahead = false)
{
	using namespace SimMath;
	Coord3D delta{};
	if (!path || path->hasExplicitZ()) return delta;
	const PathNode *node = path->currentNode() ? path->currentNode() : path->getFirstNode();
	// Idle guards need time to turn. Crossing leaders also need the longer view to brake before contact.
	const float halfWidth = core.passageBounds().travelHalfWidth;
	const float horizon = mulf32(longLookahead ? 1.8f : 1.2f, sseFromInt32(LOGICFRAMES_PER_SECOND));
	float remaining = std::min(maxPassageTravel, addf32(mulf32(horizon, speed), mulf32(0.9f, halfWidth)));
	Coord3D pos = origin;
	bool firstLeg = true;
	while (node && remaining > 0 && node->getNextOptimized())
	{
		node = node->getNextOptimized();
		const Coord3D next = *node->getPosition();
		const float x = subf32(next.x, pos.x), y = subf32(next.y, pos.y);
		const float len = length2d(x, y);
		// A chord across a sharp bend predicts a collision on the inside of
		// the turn. Only project the straight stretch that troops are on.
		if (!firstLeg)
		{
			const float ax = subf32(pos.x, origin.x), ay = subf32(pos.y, origin.y);
			const float walked = length2d(ax, ay);
			if (walked >= 8.0f && addf32(mulf32(x, ax), mulf32(y, ay)) < mulf32(0.85f, mulf32(walked, len))) break;
		}
		if (len > remaining)
		{
			const float t = divf32(remaining, len);
			pos.x = addf32(pos.x, mulf32(x, t));
			pos.y = addf32(pos.y, mulf32(y, t));
			break;
		}
		pos = next;
		firstLeg = false;
		remaining = subf32(remaining, len);
	}
	delta.x = subf32(pos.x, origin.x);
	delta.y = subf32(pos.y, origin.y);
	return delta;
}

bool parallelTravel(const Coord3D &travel, float travelLength, const Coord3D &incoming)
{
	using namespace SimMath;
	const float dot = addf32(mulf32(travel.x, incoming.x), mulf32(travel.y, incoming.y));
	return dot > 0 && dot > mulf32(0.94f, mulf32(travelLength, length2d(incoming.x, incoming.y)));
}

// Enhanced-only: two columns with nearly the same heading can still
// converge. Split the overlap along their common lateral axis. Compress
// the inner files more than the outer ones, without swapping their order.
struct ParallelPassage
{
	bool alongside = false;
	float x = 0.0f, y = 0.0f, extent = 0.0f, shift = 0.0f;
	Coord3D centre{};
	ObjectID partner = INVALID_ID;

	// The wider front is gathered before issuing any member orders. Reuse
	// positive combat checks from this pass only. Ranks outside this small
	// buffer still get their full check, including every ranged member.
	std::array<ObjectID, 16> eligible;
	size_t eligibleCount = 0;
	void remember(ObjectID id)
	{
		if (eligibleCount < eligible.size()) eligible[eligibleCount++] = id;
	}
	bool checked(ObjectID id) const
	{
		for (size_t i = 0; i < eligibleCount; ++i) if (eligible[i] == id) return true;
		return false;
	}

	void consider(const HordeContainCore &own, const HordeContainCore::Placement &pose, const Coord3D &travel,
		const HordeContainCore &other, const HordeContainCore::Placement &next, const Coord3D &incoming, bool first, ObjectID id)
	{
		using namespace SimMath;
		const float tx = addf32(travel.x, incoming.x), ty = addf32(travel.y, incoming.y);
		const float length = length2d(tx, ty);
		if (length == 0.0f) return;
		const float dx = divf32(tx, length), dy = divf32(ty, length);
		const auto a = footprint(own, pose, dx, dy), b = footprint(other, next, dx, dy);
		const float front = absF32(project(b.centre, a.centre, dx, dy));
		const float gap = subf32(front, addf32(a.depth, b.depth));
		if (gap >= 40.0f) return;
		const float across = project(b.centre, a.centre, dy, -dx);
		if (absF32(across) > ClosingCourse::fileStep) alongside = true;
		const float side = across == 0.0f ? (first ? 1.0f : -1.0f) : (across < 0.0f ? -1.0f : 1.0f);
		const float closing = mulf32(side, project(travel, incoming, dy, -dx));
		// Ease in over the lookahead. A separating pair releases the gap
		// progressively as its own march restores the original spacing.
		const float room = addf32(addf32(a.width, b.width), ClosingCourse::fileStep);
		const float need = addf32(subf32(room, absF32(across)), mulf32(0.5f, std::max(0.0f, closing)));
		if (need <= 0.0f) return;
		const float ramp = subf32(1.0f, divf32(std::max(0.0f, gap), 40.0f));
		const float amount = mulf32(ramp, std::min(48.0f, mulf32(need, 0.35f)));
		if (amount < shift || (amount == shift && id >= partner)) return;
		partner = id;
		shift = amount;
		x = mulf32(side, dy);
		y = mulf32(side, -dx);
		centre = a.centre;
		extent = a.width;
	}

	Coord3D bent(Coord3D p) const
	{
		using namespace SimMath;
		// Preserve at least 60% of the spacing between adjacent files.
		const float inset = subf32(extent, project(p, centre, x, y));
		const float offset = std::max(0.0f, subf32(shift, mulf32(0.4f, inset)));
		p.x = subf32(p.x, mulf32(offset, x));
		p.y = subf32(p.y, mulf32(offset, y));
		return p;
	}
};

// A rank can describe several physical rows of a formation. Read the
// authored positions before the per-soldier random offset and recentering.
// buildSlots appends leaders and banners after the ranked soldiers.
template <typename F>
void formationRows(const HordeContain &horde, F row)
{
	const size_t count = horde.core().slots().size();
	size_t i = 0;
	for (const auto &rank : horde.hordeData().m_rankInfo)
	{
		const auto &p = rank.positions;
		for (size_t begin = 0; begin < p.size() && i < count;)
		{
			// A new depth on its own may just be a staggered line. A
			// second place in the same file starts the next physical row.
			size_t end = begin + 1;
			for (; end < p.size(); ++end)
			{
				if (p[end].x == p[end - 1].x) continue;
				if (std::any_of(p.begin() + begin, p.begin() + end,
					[&](const HordeRankPosition &slot) { return slot.y == p[end].y; })) break;
			}
			const size_t next = std::min(count, i + (end - begin));
			if (i < next) row(i, next, &p[begin]);
			i = next;
			begin = end;
		}
	}
	if (i < count) row(i, count, nullptr);
}

struct PassageFiles
{
	int count = 0;
	float pitch = 0;

	explicit PassageFiles(const HordeContain &horde)
	{
		using namespace SimMath;
		const auto &slots = horde.core().slots();
		formationRows(horde, [&](size_t first, size_t end, const HordeRankPosition *) {
			const int n = (int)(end - first);
			if (n <= count) return;
			count = n;
			if (n == 1) return;
			float low = slots[first].y, high = low;
			for (size_t i = first + 1; i < end; ++i)
			{
				low = std::min(low, slots[i].y);
				high = std::max(high, slots[i].y);
			}
			pitch = divf32(subf32(high, low), sseFromInt32(n - 1));
		});
	}
};

// Enhanced-only: use the straight line of the order as the reference for
// each file. The leader's bend would otherwise pull every file to its bank.
struct StructurePassage
{
	Coord3D centre{};
	float x = 0, y = 0, offset = 0, extent = 0, width = 0;
	bool positive = false;

	void plan(AIUpdateInterface &leader, const Coord3D &here, const HordeContainCore &core)
	{
		using namespace SimMath;
		const Path *path = leader.mover().path();
		if (!path || path->hasExplicitZ() || path->hasWaypointNodes() || !path->getFirstNode() || !path->getLastNode()) return;
		const auto *bend = path->getFirstNode()->getNextOptimized();
		if (!bend || bend == path->getLastNode()) return;
		const Coord3D from = *path->getFirstNode()->getPosition(), to = *path->getLastNode()->getPosition();
		const float dx = subf32(to.x, from.x), dy = subf32(to.y, from.y);
		const float length = length2d(dx, dy);
		if (length < 100.0f) return;
		x = divf32(dx, length);
		y = divf32(dy, length);
		const float at = project(here, from, x, y);
		auto &pf = leader.world().pathfinder();
		if (absF32(project(here, from, -y, x)) > 145.0f) return;
		const float behind = std::max(0.0f, subf32(at, 190.0f));
		const float ahead = std::min(length, addf32(at, 235.0f));
		// Probe once per formation, restricted to the nearby section of the
		// chord. A wall, a cliff or an occupied exit is not a short crossing.
		for (int i = 0; i <= 43; ++i)
		{
			const float d = addf32(behind, sseFromInt32(10 * i));
			if (d >= ahead) break;
			const Coord3D p{addf32(from.x, mulf32(d, x)), addf32(from.y, mulf32(d, y)), 0};
			const auto *cell = pf.getCell(LAYER_GROUND, &p);
			if (!cell || cell->getType() != PathfindCell::CELL_OBSTACLE) continue;
			const auto id = cell->getObstacleID();
			if (id == PATHFIND_INVALID_ID) return;
			const auto *block = leader.getObject()->logic().findObjectByID((ObjectID)id);
			static const int structure = ObjectTemplateInfoBuilder::kindOfIndex("STRUCTURE");
			if (!block || block->isEffectivelyDead() || !block->isKindOf((unsigned)structure)) return;
			centre = *block->getPosition();
			const auto &g = leader.world().movementInfo(*block->getTemplate()).geometry;
			const auto *basis = block->getBasis();
			const float c = absF32(addf32(mulf32(x, basis[0]), mulf32(y, basis[3])));
			const float s = absF32(subf32(mulf32(x, basis[3]), mulf32(y, basis[0])));
			const bool box = g.type == PATHFIND_GEOMETRY_BOX;
			extent = box ? addf32(mulf32(c, g.majorRadius), mulf32(s, g.minorRadius)) : g.majorRadius;
			const float side = box ? addf32(mulf32(s, g.majorRadius), mulf32(c, g.minorRadius)) : g.majorRadius;
			offset = project(from, centre, -y, x);
			if (side <= 0.0f || extent <= 0.0f || side > 80.0f || extent > 80.0f || absF32(offset) > side ||
				project(to, centre, x, y) < addf32(extent, 70.0f)) return;
			// If all files would prefer the same side, keep the leader's path.
			float low = 0, high = 0;
			for (const auto &slot : core.slots())
			{
				const float lateral = addf32(offset, slot.y);
				low = std::min(low, lateral);
				high = std::max(high, lateral);
			}
			if (low >= -1.0f || high <= 1.0f) return;
			const float edge = addf32(side, 20.0f);
			const float span = addf32(extent, 25.0f);
			const float outside = addf32(edge, 30.0f);
			for (float bank : {-edge, edge, -outside, outside})
			{
				const Coord3D a = point(-span, bank), b = point(span, bank);
				if (pf.isLineBlocked(&leader.adapter(), leader.locomotorInfo().validSurfaces, LAYER_GROUND, a, b)) return;
			}
			positive = project(*bend->getPosition(), centre, -y, x) >= 0.0f;
			width = edge;
			return;
		}
	}

	Coord3D point(float forward, float across) const
	{
		using namespace SimMath;
		return {subf32(addf32(centre.x, mulf32(x, forward)), mulf32(y, across)),
			addf32(addf32(centre.y, mulf32(y, forward)), mulf32(x, across)), centre.z};
	}

	Coord3D bent(const Coord3D &slot, const Coord3D &here, const HordeContainCore::Placement &owner) const
	{
		using namespace SimMath;
		const float file = addf32(offset, project(slot, owner.position, -y, x));
		// Turning the leader can exchange two slots. Keep a soldier already
		// outside the footprint on that side until the two lanes reunite.
		const float actual = project(here, centre, -y, x);
		const bool upper = absF32(actual) > subf32(width, 20.0f) ? actual > 0.0f : (absF32(file) < 1.0f ? positive : file > 0.0f);
		const float along = project(slot, centre, x, y);
		const float range = subf32(absF32(along), extent);
		const float ramp = 185.0f;
		const float weight = std::clamp(divf32(subf32(addf32(20.0f, ramp), range), ramp), 0.0f, 1.0f);
		const float edge = addf32(width, mulf32(absF32(file), 0.55f));
		const float lane = upper ? edge : -edge;
		const float shift = mulf32(weight, subf32(lane, project(slot, centre, -y, x)));
		return {subf32(slot.x, mulf32(y, shift)), addf32(slot.y, mulf32(x, shift)), slot.z};
	}
};

// Determine how much continuous ground remains outside each edge of
// the exchange at the meeting point. Passable ground across a stream
// is no help. Shift the midline by at most a few files if one edge is
// blocked and there is room on the other side.
void fitLanes(const HordeContain &a, const HordeContain &b, const Coord3D &one, const Coord3D &two,
	float x, float y, float low, float high, float &pitch, float &shift, int &pairs)
{
	using namespace SimMath;
	auto *left = a.getObject()->getAIUpdateInterface();
	auto *right = b.getObject()->getAIUpdateInterface();
	const auto &lm = left->adapter(), &rm = right->adapter();
	if (lm.getLayer() != LAYER_GROUND || rm.getLayer() != LAYER_GROUND) return;
	const auto first = Pathfinder::makeMovement(&lm, left->locomotorInfo());
	const auto second = Pathfinder::makeMovement(&rm, right->locomotorInfo());
	auto &pf = left->world().pathfinder();
	const Coord3D mid{mulf32(0.5f, addf32(one.x, two.x)), mulf32(0.5f, addf32(one.y, two.y)), 0};
	auto clear = [&](float side) {
		const Coord3D p{addf32(mid.x, mulf32(side, x)), addf32(mid.y, mulf32(side, y)), 0};
		const ICoord2D c = Pathfinder::worldToCellUnclamped(&p, true);
		const auto *cell = pf.getCell(LAYER_GROUND, c.x, c.y);
		return cell && !cell->getPinched() && pf.validMovementPosition(first, cell) && pf.validMovementPosition(second, cell);
	};
	if (!clear(0)) return;
	// Walk out from the shared centre in half-lanes, stopping at the
	// first obstacle on either side. Bound work even for oversized ranks.
	auto room = [&](float side, float width) {
		const float reach = addf32(width, addf32(HordeContain::kMaxMemberRadius, 30.0f));
		float last = 0.0f;
		for (int i = 1; i < 96; ++i)
		{
			const float distance = mulf32(6.0f, sseFromInt32(i));
			if (!clear(mulf32(side, distance))) break;
			last = distance;
			if (distance >= reach) break;
		}
		return std::max(0.0f, subf32(last, HordeContain::kMaxMemberRadius));
	};
	const float neg = room(-1.0f, low), pos = room(1.0f, high);
	if (neg >= low && pos >= high) return;
	const float need = addf32(low, high), have = addf32(neg, pos);
	const float gap = mulf32(2.0f, HordeContain::kMaxMemberRadius);
	if (have <= gap) return;
	if (have < need)
	{
		// When even one body diameter per lane would not fit, pair up
		// fewer lanes and put the excess soldiers behind the front files.
		if (have < divf32(mulf32(need, gap), pitch))
		{
			pairs = std::max(1, truncToInt32(divf32(addf32(have, gap), mulf32(2.0f, gap))));
			pitch = std::min(pitch, divf32(have, sseFromInt32(2 * pairs - 1)));
			shift = std::clamp(mulf32(0.5f, subf32(pos, neg)), -30.0f, 30.0f);
			return;
		}
		const float scale = divf32(have, need);
		// Both margins are tight. Find the middle directly so rounding
		// the scaled widths cannot invert the acceptable shift interval.
		pitch = mulf32(pitch, scale);
		const float centre = mulf32(0.5f, subf32(pos, neg));
		const float bias = mulf32(0.5f, mulf32(subf32(low, high), scale));
		shift = std::clamp(addf32(centre, bias), -30.0f, 30.0f);
		return;
	}
	const float before = subf32(low, neg), after = subf32(pos, high);
	if (before <= after) shift = std::clamp(std::clamp(0.0f, before, after), -30.0f, 30.0f);
}

struct FriendlyPassage
{
	const HordeContain *partnerRank = nullptr;
	Coord3D centre{};
	float x = 0, y = 0, weight = 0;
	float edge = 0, direction = 0, opening = 0;
	enum class Shape { Pass, Open, Narrow, Exchange } shape = Shape::Pass;
	ObjectID partner = INVALID_ID;
	bool parked = false, separating = false, bothMoving = false;
	float reach = 0, laneCentre = 0;
	int files = 0, pairs = 0, rows = 0;
	float rowPitch = 0;
	struct FileSlot { int first, end, row; float side; };
	std::vector<FileSlot> lateralOrder;
	// One file needs one body diameter between the two neighbouring lanes.
	static constexpr float fileStep = ClosingCourse::fileStep;
	static constexpr float guardClearance = ClosingCourse::guardClearance;
	struct Track { Coord3D position, slot; };
	std::vector<Track> tracks;

	void trackFiles(const HordeContainCore &core, const HordeContainCore::Placement &pose, const ContainModuleInterface::ContainedItemsList &members)
	{
		tracks.reserve(members.size());
		for (const Object *member : members)
		{
			if (!member || member->isEffectivelyDead()) continue;
			const int i = core.slotOf(member->getID());
			if (i >= 0) tracks.push_back({*member->getPosition(), core.getSlotWorldPosByIndex(i, pose)});
		}
	}

	// A soldier catching up can be several ranks behind his slot. Clear the
	// approach to that slot early, but release only when the soldier passes.
	Coord3D guardTarget(const Coord3D &slot, const Coord3D &here, float wanted) const
	{
		using namespace SimMath;
		const float side = project(here, slot, x, y);
		const bool waiting = absF32(side) >= 1.0f;
		float avoid = 0;
		float pressure = 0;
		bool occupied = false;
		for (const auto &track : tracks)
		{
			const float along = project(track.position, slot, -y, x);
			if (along < -32.0f) continue;
			const float ahead = project(track.slot, slot, -y, x);
			if (std::min(along, ahead) > reach) continue;
			const float current = project(track.position, slot, x, y);
			const float next = project(track.slot, slot, x, y);
			// A file going around another guard can be outside the nominal
			// frontage, especially on turns. Make room for that file locally.
			if (along > 0 && along <= 56.0f && absF32(current) < guardClearance)
			{
				const float ramp = std::min(1.0f, divf32(subf32(56.0f, along), 20.0f));
				const float room = mulf32(ramp, std::min(fileStep, subf32(guardClearance, absF32(current))));
				if (room > absF32(avoid)) avoid = current > 0 ? -room : room;
			}
			const float offset = side < 0 ? -current : current;
			if (waiting && along >= -16.0f && along <= 64.0f &&
				offset >= -14.0f && offset <= addf32(absF32(side), 12.0f)) occupied = true;
			const float gap = mulf32(current, next) <= 0 ? 0.0f : std::min(absF32(current), absF32(next));
			if (gap >= 24.0f) continue;
			const float proximity = std::min(1.0f, divf32(subf32(24.0f, gap), 8.0f));
			const float clear = std::min(1.0f, divf32(addf32(along, 32.0f), 20.0f));
			pressure = std::max(pressure, mulf32(proximity, clear));
			if (pressure == 1.0f && occupied && absF32(avoid) == fileStep) break;
		}
		float step = mulf32(pressure, wanted);
		const bool arriving = avoid != 0;
		if (absF32(avoid) > absF32(step))
		{
			if (waiting) step = side < 0 ? -absF32(avoid) : absF32(avoid);
			else step = avoid;
		}
		// A turn changes the direction of the lane. Judge a return
		// step against the current approach, so a guard can still
		// move outwards after a change of heading.
		const float lane = subf32(project(here, centre, x, y), laneCentre);
		if (waiting && mulf32(lane, subf32(step, side)) < 0 && (occupied || mulf32(side, step) < 0)) return here;
		// When just the tail remains, a new sidestep needs room for a
		// single file. Do not reopen the entire formation around it.
		if (separating)
		{
			if (!arriving && !waiting) return slot;
			const float limit = std::max(absF32(side), absF32(avoid));
			if (waiting && limit == absF32(side) && absF32(step) >= limit) return here;
			step = std::clamp(step, -limit, limit);
		}
		// A turn changes the axis of the lane. Keep the room already
		// made and move only the extra distance out, without swinging
		// round the original slot. Return along the actual displacement.
		// A smaller pull at the edge of a lane need not start a sidestep.
		// Keep the lower threshold for a guard already clearing that lane.
		if (absF32(step) < (waiting ? 1.0f : 2.0f)) return waiting && !separating ? here : slot;
		if (waiting && mulf32(side, step) > 0.0f)
		{
			if (absF32(step) >= absF32(side))
			{
				const float extra = subf32(step, side);
				return {addf32(here.x, mulf32(extra, x)), addf32(here.y, mulf32(extra, y)), slot.z};
			}
			if (!separating) return here;
			const float ratio = divf32(step, side);
			return {addf32(slot.x, mulf32(ratio, subf32(here.x, slot.x))), addf32(slot.y, mulf32(ratio, subf32(here.y, slot.y))), slot.z};
		}
		return {addf32(slot.x, mulf32(step, x)), addf32(slot.y, mulf32(step, y)), slot.z};
	}

	// Exchange a whole line of allied formations in a common frame.
	void shareFront(const HordeContain &own, const ParallelPassage &parallel)
	{
		using namespace SimMath;
		if (!partnerRank) return;
		const PassageFiles form(own);
		if (form.count < 2) return;
		const Object *leader = own.getObject();
		if (!leader->hasRecordedTransform() || !partnerRank->getObject()->hasRecordedTransform()) return;
		const Coord3D &from = leader->getRecordedPosition();
		const Coord3D &opposite = partnerRank->getObject()->getRecordedPosition();
		// Include the ranks abreast of the meeting and exclude trailing waves.
		struct March { const Object *obj; float ux, uy; int side; float axial; };
		bool ours = false, theirs = false;
		int count[2]{};
		std::vector<March> line;
		float dx = 0, dy = 0;
		const Coord3D middle{mulf32(0.5f, addf32(from.x, opposite.x)), mulf32(0.5f, addf32(from.y, opposite.y)), 0};
		const auto nearby = leader->logic().partition().formationNeighbors(middle, 600.0f, PartitionManager::FormationKind::Leaders);
		if (nearby.size() < 4) return;
		line.reserve(nearby.size());
		for (const auto &hit : nearby)
		{
			const Object *o = hit.object;
			if (!o->hasRecordedTransform()) continue;
			const auto *basis = o->getBasis();
			const float tx = basis[0], ty = basis[3];
			const float along = subf32(mulf32(ty, x), mulf32(tx, y));
			if (absF32(along) < 0.88f) continue;
			const int side = along < 0 ? 1 : 0;
			const auto &pos = o->getRecordedPosition();
			if (absF32(project(pos, side ? opposite : from, -y, x)) > 105.0f) continue;
			if (o != leader && (leader->getRelationship(*o) != ALLIES || o->getRelationship(*leader) != ALLIES)) continue;
			const auto *ai = o->getAIUpdateInterface();
			const auto *h = dynamic_cast<const HordeContain *>(o->getContain());
			if (!ai || !h || !ai->isMoving() || ai->adapter().getLayer() != LAYER_GROUND) continue;
			if (h != &own && h != partnerRank && !parallel.checked(o->getID()) && !h->canUseFriendlyPassage()) continue;
			// formationRows depends only on the authored ranks and number
			// of slots. Reuse the file count, never the randomised pitch.
			const bool sameRows = &h->hordeData() == &own.hordeData() && h->core().slots().size() == own.core().slots().size();
			if (!sameRows && PassageFiles(*h).count != form.count) continue;
			if (o == leader && !side) ours = true;
			if (h == partnerRank && side) theirs = true;
			++count[side];
			line.push_back({o, tx, ty, side, 0});
			dx = addf32(dx, side ? -tx : tx);
			dy = addf32(dy, side ? -ty : ty);
		}
		// Unmatched flanks use the ordinary pairwise exchange. No need
		// to project all the courses when the two sides cannot pair up.
		if (!ours || !theirs || count[0] < 2 || count[1] != count[0]) return;
		// Project the paths to a common cross section. This keeps the lanes
		// aligned when both groups converge on their own destinations.
		const float len = length2d(dx, dy);
		if (len == 0) return;
		dx = divf32(dx, len);
		dy = divf32(dy, len);
		float axial = 0;
		for (auto &m : line)
		{
			m.axial = project(m.obj->getRecordedPosition(), middle, dx, dy);
			axial = addf32(axial, m.axial);
		}
		axial = divf32(axial, sseFromInt32((int)line.size()));
		const auto at = [&](const March &m) {
			const auto &p = m.obj->getRecordedPosition();
			const float approach = addf32(mulf32(m.ux, dx), mulf32(m.uy, dy));
			const float travel = divf32(subf32(axial, m.axial), approach);
			const float drift = subf32(mulf32(m.ux, dy), mulf32(m.uy, dx));
			return addf32(project(p, middle, dy, -dx), mulf32(travel, drift));
		};
		float position = 0;
		for (const auto &m : line) if (m.obj == leader) position = at(m);
		int index = 0;
		bool seen[2]{};
		float sum[2]{}, low[2]{}, high[2]{};
		for (const auto &m : line)
		{
			const int s = m.side;
			const float p = m.obj == leader ? position : at(m);
			if (!s && (p < position || (p == position && m.obj->getID() < leader->getID()))) ++index;
			if (!seen[s] || p < low[s]) low[s] = p;
			if (!seen[s] || p > high[s]) high[s] = p;
			seen[s] = true;
			sum[s] = addf32(sum[s], p);
		}
		const float span = addf32(subf32(high[0], low[0]), subf32(high[1], low[1]));
		const float width = divf32(span, sseFromInt32(2 * (count[0] - 1)));
		const float nominal = std::max(12.0f, mulf32(0.5f, form.pitch));
		if (width > mulf32(nominal, sseFromInt32(2 * form.count + 1)) || width < mulf32(fileStep, sseFromInt32(form.count))) return;
		// Allow the flanks to open a little on clear ground before
		// queueing files. Each direction needs one soldier per lane.
		const int fit = truncToInt32(divf32(addf32(width, 25.0f), mulf32(2.0f, fileStep)));
		int used = std::min(fit, form.count);
		float pitch = std::clamp(divf32(width, sseFromInt32(2 * used)), fileStep, nominal);
		const float avg = divf32(sum[0], sseFromInt32(count[0]));
		const float across = subf32(divf32(sum[1], sseFromInt32(count[1])), avg);
		// Probe both edges of the combined front at the predicted crossing.
		// Every battalion uses the same number of file pairs. Additional
		// soldiers queue in depth instead of taking another group's lane.
		const float midpoint = mulf32(0.5f, addf32(avg, divf32(sum[1], sseFromInt32(count[1]))));
		const Coord3D meeting{addf32(middle.x, addf32(mulf32(axial, dx), mulf32(midpoint, dy))),
			addf32(middle.y, subf32(mulf32(axial, dy), mulf32(midpoint, dx))), 0};
		float shift = 0;
		int capacity = 0;
		const float half = addf32(mulf32(pitch, sseFromInt32(count[0] * used - 1)), mulf32(0.5f, std::max(pitch, absF32(across))));
		fitLanes(own, *partnerRank, meeting, meeting, dy, -dx, half, half, pitch, shift, capacity);
		if (capacity)
		{
			used = std::min(used, capacity / count[0]);
			if (!used) return;
			// Use the leftover width to give the queues more clearance.
			const float room = mulf32(pitch, sseFromInt32(2 * capacity - 1));
			pitch = std::min(nominal, divf32(room, sseFromInt32(2 * used * count[0] - 1)));
		}
		// Align each side with the nearest gap between the other side's
		// files. Resolve a tie by moving right on both sides. Ignore up
		// to one unit of drift to avoid flipping parity in a straight run.
		const float stride = mulf32(2.0f, pitch);
		const float cycles = divf32(subf32(across, 1.0f), stride);
		int whole = truncToInt32(cycles);
		if (cycles > sseFromInt32(whole)) ++whole;
		const float phase = mulf32(0.5f, subf32(across, mulf32(pitch, sseFromInt32(2 * whole - 1))));
		const float bank = mulf32(mulf32(pitch, sseFromInt32(used)), sseFromInt32(2 * index + 1 - count[0]));
		const float target = addf32(addf32(avg, bank), addf32(phase, shift));
		const float offset = subf32(target, project(centre, middle, dy, -dx));
		if (absF32(offset) > 80) return;
		shape = Shape::Exchange;
		x = dy;
		y = -dx;
		files = form.count;
		opening = pitch;
		pairs = used < form.count ? used : 0;
		edge = pairs ? subf32(offset, mulf32(0.5f, pitch)) : offset;
	}

	// Keep the physical left-to-right order even after an about-face. Take a
	// snapshot before issuing any member orders. Vacancies keep their place.
	void rankFiles(const HordeContain &horde, const ContainModuleInterface::ContainedItemsList &members)
	{
		if (shape != Shape::Exchange) return;
		const auto &core = horde.core();
		lateralOrder.resize(core.slots().size());
		float front = 0, rear = 0;
		formationRows(horde, [&](size_t first, size_t end, const HordeRankPosition *rank) {
			if (pairs && rank)
			{
				if (rows == 0 || rank->x > front) front = rank->x;
				if (rows == 0 || rank->x < rear) rear = rank->x;
			}
			for (size_t i = first; i < end; ++i)
				lateralOrder[i] = {(int)first, (int)end, rows, -core.slots()[i].y};
			if (rank) ++rows;
		});
		if (pairs && rows > 1) rowPitch = SimMath::divf32(SimMath::subf32(front, rear), SimMath::sseFromInt32(rows - 1));
		for (const auto *member : members)
		{
			if (!member || member->isEffectivelyDead()) continue;
			const int i = core.slotOf(member->getID());
			if (i >= 0) lateralOrder[i].side = project(*member->getPosition(), centre, x, y);
		}
	}

	// Each rank uses the same set of lanes. A short rank leaves outer lanes
	// vacant. Equal lateral coordinates break ties by permanent slot index.
	float column(int index, float &advance) const
	{
		using namespace SimMath;
		const auto &own = lateralOrder[index];
		const int width = own.end - own.first;
		int file = 0;
		for (int i = own.first; i < own.end; ++i)
		{
			if (lateralOrder[i].side < own.side || (lateralOrder[i].side == own.side && i < index)) ++file;
		}
		if (pairs)
		{
			// Consecutive files share a lane, with their order preserved.
			// Spread them along the march, keeping the centre of each row.
			const int used = std::min(pairs, width);
			const int group = (int)((size_t)file * used / width);
			const int begin = (int)(((size_t)group * width + used - 1) / used);
			const int end = (int)(((size_t)(group + 1) * width + used - 1) / used);
			const int count = end - begin;
			const float extra = std::max(0.0f, subf32(mulf32(sseFromInt32(count), fileStep), rowPitch));
			const float lead = mulf32(0.5f, sseFromInt32(count - 1 - 2 * (file - begin)));
			const float row = subf32(mulf32(0.5f, sseFromInt32(rows - 1)), sseFromInt32(own.row));
			advance = addf32(mulf32(lead, fileStep), mulf32(row, extra));
			const int lane = 2 * (group + (pairs - used) / 2) - (pairs - 1);
			return addf32(edge, mulf32(opening, addf32(0.5f, sseFromInt32(lane))));
		}
		const int lane = 2 * file - (width - 1) + (width % 2 != files % 2 ? 1 : 0);
		return addf32(edge, mulf32(opening, sseFromInt32(lane)));
	}

	Coord3D bent(const Coord3D &slot, const Coord3D &here, const HordeContainCore &core, ObjectID member,
		const HordeContainCore::Placement &owner) const
	{
		using namespace SimMath;
		const float lateral = project(slot, centre, x, y);
		float shift = 0, advance = 0;
		switch (shape)
		{
			case Shape::Pass:
				// Only the near files and their immediate neighbours make room.
				shift = mulf32(direction, std::max(0.0f, subf32(edge, mulf32(0.50f, mulf32(direction, lateral)))));
				break;
			case Shape::Open:
			{
				const float distance = subf32(lateral, edge);
				const float push = std::max(0.0f, subf32(opening, mulf32(0.50f, absF32(distance))));
				// A new gap opens consistently at the centre. After the column
				// passes, prefer the side picked for a lone trailing file.
				shift = (distance < 0 || (distance == 0 && !separating)) ? -push : push;
				break;
			}
			case Shape::Narrow:
			{
				const float push = mulf32(0.5f, std::max(0.0f, subf32(absF32(lateral), edge)));
				shift = lateral < 0 ? push : -push;
				break;
			}
			case Shape::Exchange:
			{
				const int index = core.slotOf(member);
				if (index < 0) return slot;
				shift = subf32(column(index, advance), lateral);
				break;
			}
		}
		const float step = mulf32(weight, shift);
		if (parked) return guardTarget(slot, here, step);
		Coord3D to{addf32(slot.x, mulf32(step, x)), addf32(slot.y, mulf32(step, y)), slot.z};
		if (advance != 0.0f)
		{
			const float along = mulf32(weight, advance);
			to.x = addf32(to.x, mulf32(owner.cosAngle, along));
			to.y = addf32(to.y, mulf32(owner.sinAngle, along));
		}
		if (bothMoving)
		{
			// On a crossing, spend at most half this soldier's forward progress
			// on shifting lanes. Keep the shift on the same line so an outside
			// file cannot pull the rest of the rank back as the leaders turn.
			const float push = project(to, slot, owner.cosAngle, owner.sinAngle);
			const float forward = std::max(0.0f, project(slot, here, owner.cosAngle, owner.sinAngle));
			const float limit = mulf32(-0.5f, forward);
			if (push < limit)
			{
				const float scale = divf32(limit, push);
				to.x = addf32(slot.x, mulf32(scale, subf32(to.x, slot.x)));
				to.y = addf32(slot.y, mulf32(scale, subf32(to.y, slot.y)));
			}
		}
		return to;
	}

	void consider(const HordeContain &ownHorde, const HordeContainCore::Placement &owner, const ClosingCourse &course, bool moving,
		const HordeContain &otherHorde, const HordeContainCore::Placement &other, bool approaching, ObjectID id,
		const ContainModuleInterface::ContainedItemsList *marchers = nullptr)
	{
		using namespace SimMath;
		const float dx = course.x, dy = course.y, speed = course.speed;
		const auto &ownCore = ownHorde.core(), &otherCore = otherHorde.core();
		const auto a = footprint(ownCore, owner, dx, dy), b = footprint(otherCore, other, dx, dy);
		const float across = project(b.centre, a.centre, dy, -dx);
		const float overlap = subf32(addf32(a.width, b.width), absF32(across));
		const float clearance = moving ? fileStep : guardClearance;
		if (overlap <= -clearance) return;
		// Release the passage as the rear rank clears the guard.
		const float ahead = project(b.centre, a.centre, dx, dy);
		const float span = addf32(a.depth, b.depth);
		const float margin = subf32(ahead, addf32(span, moving ? 16.0f : 32.0f));
		if (margin >= speed) return;
		// Guards returning after a wide column still need to take turns.
		// Keep checking their shoulders for the distance the outer file
		// can have moved aside. Each guard is free to return independently.
		const float tailRoom = moving ? 24.0f : addf32(24.0f, b.width);
		float rear = addf32(ahead, addf32(span, tailRoom));
		// Let actual trailing files keep the passage alive beyond the projected rear.
		if (marchers && rear < 24.0f)
		{
			for (const Object *member : *marchers)
			{
				if (!member || member->isEffectivelyDead()) continue;
				rear = std::max(rear, addf32(project(*member->getPosition(), a.centre, dx, dy), addf32(a.depth, tailRoom)));
				if (rear >= 24.0f) break;
			}
		}
		if (rear <= 0) return;
		const float ramp = margin > 0 ? subf32(1.0f, divf32(margin, speed)) : std::min(1.0f, divf32(rear, 24.0f));
		const float eased = mulf32(mulf32(ramp, ramp), subf32(3.0f, mulf32(2.0f, ramp)));
		float strength = mulf32(eased, overlap >= 0 ? 1.0f : divf32(addf32(clearance, overlap), clearance));
		if (moving && approaching)
		{
			// One projection for each formation. On an oblique crossing,
			// a shift across the closing axis can be almost straight back
			// along one horde's path. Its members would all wait for the
			// new slots. Limit both shifts by the less aligned formation.
			const float ours = addf32(mulf32(owner.cosAngle, dx), mulf32(owner.sinAngle, dy));
			const float theirs = addf32(mulf32(other.cosAngle, dx), mulf32(other.sinAngle, dy));
			const float alignment = std::min(1.0f, std::min(ours, -theirs));
			if (alignment <= 0) return;
			strength = mulf32(strength, mulf32(alignment, alignment));
		}
		if (strength < weight || (strength == weight && id >= partner)) return;
		partner = id;
		parked = !moving;
		bothMoving = moving && approaching;
		laneCentre = across;
		separating = ahead < 0 || project(other.position, owner.position, dx, dy) < 0;
		reach = addf32(speed, addf32(a.depth, 32.0f));
		weight = strength;
		centre = a.centre;
		x = dy;
		y = -dx;
		// Half a file inside the stationary formation is enough to open
		// both sides. Keep an outside file on its own side of the column.
		const float guardWidth = moving ? b.width : a.width;
		const float split = std::max(mulf32(guardWidth, 0.5f), subf32(guardWidth, mulf32(0.5f, fileStep)));
		// Near the boundary between exchanging and passing, follow the
		// files already in motion. A small turn of the leaders must not
		// send both ranks across each other to change lanes. Interpolating
		// the two sets of targets would put opposing files in the same lane.
		const float width = std::min(a.width, b.width);
		const float cut = mulf32(0.45f, width);
		const float band = std::min(fileStep, mulf32(0.25f, width));
		float separation = absF32(across);
		const bool facing = bothMoving &&
			addf32(mulf32(owner.cosAngle, other.cosAngle), mulf32(owner.sinAngle, other.sinAngle)) < -0.8f;
		partnerRank = facing ? &otherHorde : nullptr;
		if (facing && absF32(subf32(separation, cut)) < band)
		{
			// Measure each live member against its own slot, so missing
			// files do not pull the centre to one side. Bound the influence
			// of stragglers. No per-pair history or extra scan on clear paths.
			const auto displacement = [&](const HordeContain &rank, const HordeContainCore::Placement &pose) {
				float total = 0.0f;
				int count = 0;
				for (const auto *member : *rank.getContainedItemsList())
				{
					if (!member || member->isEffectivelyDead()) continue;
					const int index = rank.core().slotOf(member->getID());
					if (index < 0) continue;
					const Coord3D slot = rank.core().getSlotWorldPosByIndex(index, pose);
					const float offset = project(*member->getPosition(), slot, dy, -dx);
					total = addf32(total, std::clamp(offset, -width, width));
					++count;
				}
				return count ? divf32(total, sseFromInt32(count)) : 0.0f;
			};
			const float change = subf32(displacement(otherHorde, other), displacement(ownHorde, owner));
			separation = absF32(addf32(across, change));
		}
		if (facing && separation < cut)
		{
			// Interleave one file at a time about the shared midline. The two
			// right vectors are opposite. With equal parity, moving both half
			// a lane right staggers them. Odd against even already alternates.
			const PassageFiles own(ownHorde), theirs(otherHorde);
			shape = Shape::Exchange;
			files = own.count;
			opening = std::max(12.0f, mulf32(0.5f, std::max(own.pitch, theirs.pitch)));
			const bool sameParity = files % 2 == theirs.count % 2;
			const float stagger = sameParity ? mulf32(0.5f, opening) : 0.0f;
			const float nearHalf = mulf32(opening, sseFromInt32(files - 1));
			const float farHalf = mulf32(opening, sseFromInt32(theirs.count - 1));
			const float low = std::max(subf32(nearHalf, stagger), addf32(farHalf, stagger));
			const float high = std::max(addf32(nearHalf, stagger), subf32(farHalf, stagger));
			pairs = 0;
			float shift = 0.0f;
			fitLanes(ownHorde, otherHorde, a.centre, b.centre, x, y, low, high, opening, shift, pairs);
			edge = addf32(mulf32(0.5f, across), shift);
			if (sameParity && !pairs) edge = addf32(edge, mulf32(0.5f, opening));
		}
		else if (moving != approaching && absF32(across) <= split)
		{
			// Leave the inner third of the moving column alone. Open the stationary
			// files around its projected centre, with clearance for the outside file.
			shape = moving ? Shape::Narrow : Shape::Open;
			edge = moving ? divf32(a.width, 3.0f) : across;
			opening = addf32(20.0f, mulf32(b.width, divf32(2.0f, 3.0f)));
		}
		else
		{
			shape = Shape::Pass;
			direction = across > 0 ? -1.0f : 1.0f;
			const float share = moving && approaching ? 0.5f : moving ? 0.35f : 0.65f;
			edge = subf32(mulf32(share, addf32(overlap, 12.0f)), mulf32(0.5f, a.width));
		}
	}
};

// Use a straight stretch of the actual path. A turn or a short order
// ending before the intersection cannot reserve the road beyond it.
struct CrossingCourse
{
	float x, y, reach, speed;
	float front = 0, rear = 0, halfWidth = 0, width = 0;

	CrossingCourse(AIUpdateInterface &ai, const Object &leader, const HordeContainCore &core)
	{
		using namespace SimMath;
		speed = ai.curLocomotorSpeed();
		const Coord3D travel = predictedTravel(ai.mover().path(), leader.getRecordedPosition(), core, speed, true);
		reach = length2d(travel.x, travel.y);
		x = reach > 0 ? divf32(travel.x, reach) : 0;
		y = reach > 0 ? divf32(travel.y, reach) : 0;
		const auto &bounds = core.passageBounds();
		front = bounds.front;
		rear = bounds.rear;
		halfWidth = bounds.halfWidth;
		// Time the crossing for the central files. The existing lane
		// adjustment and step checks let the outside files pass sooner.
		width = std::max(HordeContain::kMaxMemberRadius, mulf32(halfWidth, 0.7f));
	}
};

// Enhanced-only: measure the closest approach over a whole leg in
// the passing column's frame of reference, including between ticks.
bool clearCrossingLeg(const Coord3D &from, const Coord3D &to, const Coord3D &other,
	float start, float length, float vx, float vy, float clearance)
{
	using namespace SimMath;
	const float x = subf32(subf32(from.x, other.x), mulf32(vx, start));
	const float y = subf32(subf32(from.y, other.y), mulf32(vy, start));
	const float dx = subf32(subf32(to.x, from.x), mulf32(vx, length));
	const float dy = subf32(subf32(to.y, from.y), mulf32(vy, length));
	const float d2 = sumSquares2(dx, dy);
	const float dot = addf32(mulf32(x, dx), mulf32(y, dy));
	const float t = d2 > 0 ? std::clamp(divf32(-dot, d2), 0.0f, 1.0f) : 0.0f;
	return sumSquares2(addf32(x, mulf32(dx, t)), addf32(y, mulf32(dy, t))) >= mulf32(clearance, clearance);
}

struct CrossingGap
{
	float distance, side, waitTicks;
};

// Compare arrival times in logic ticks, including the return to the goal.
// Evaluate candidates without moving the formation or changing its route.
bool passBehind(AIUpdateInterface &ai, const Coord3D &from, const CrossingCourse &a,
	const Coord3D &other, const CrossingCourse &b, const CrossingGap &gap)
{
	using namespace SimMath;
	Path *path = ai.mover().path();
	if (ai.currentStateId() != AI_MOVE_TO || !path || !path->getFirstNode() ||
		path->getFirstNode()->getNext() != path->getLastNode() ||
		path->getLastNode()->getLayer() != LAYER_GROUND || path->hasWaypointNodes()) return false;
	const Coord3D goal = *path->getLastNode()->getPosition();
	const float direct = length2d(subf32(goal.x, from.x), subf32(goal.y, from.y));
	const float clearance = addf32(addf32(a.width, b.width), ClosingCourse::fileStep);
	// Distance travelled by the other column per unit of our travel.
	const float ratio = divf32(b.speed, a.speed);
	const float vx = mulf32(b.x, ratio), vy = mulf32(b.y, ratio);
	const float viaWait = addf32(divf32(direct, a.speed), gap.waitTicks);
	const auto point = [&](float along, float across) {
		return Coord3D{addf32(from.x, addf32(mulf32(a.x, along), mulf32(a.y, across))),
			addf32(from.y, subf32(mulf32(a.y, along), mulf32(a.x, across))), from.z};
	};
	const auto clear = [&](const Coord3D &p, const Coord3D &q) {
		return !ai.world().pathfinder().isLineBlocked(&ai.adapter(), ai.locomotorInfo().validSurfaces, LAYER_GROUND, p, q);
	};
	float best = viaWait;
	Coord3D turn{};
	bool found = false;
	// The first leg veers towards the rear of the moving formation.
	// Sample further back when an earlier turn shortens the return leg.
	for (float fraction : {0.85f, 0.65f, 0.45f, 0.30f})
	{
		const float forward = mulf32(gap.distance, fraction);
		for (int i = 1; i <= 12; ++i)
		{
			const float offset = mulf32(ClosingCourse::fileStep, sseFromInt32(i));
			const float first = length2d(forward, offset);
			const float last = length2d(subf32(direct, forward), offset);
			const float viaBend = divf32(addf32(first, last), a.speed);
			if (viaBend > best || (found && viaBend == best)) break;
			const float bank = mulf32(gap.side, offset);
			const Coord3D bend = point(forward, bank);
			if (!clearCrossingLeg(from, bend, other, 0, first, vx, vy, clearance) ||
				!clearCrossingLeg(bend, goal, other, first, last, vx, vy, clearance)) continue;
			if (!clear(from, bend) || !clear(bend, goal)) continue;
			const float outside = mulf32(gap.side, a.halfWidth);
			const Coord3D edge = point(forward, addf32(bank, outside));
			if (!clear(point(0, outside), edge) || !clear(edge, point(direct, outside))) continue;
			best = viaBend;
			turn = bend;
			found = true;
			break;
		}
	}
	if (!found) return false;
	Path *patch = new Path(true);
	patch->markOptimized();
	patch->appendNode(&from, LAYER_GROUND);
	patch->appendNode(&turn, LAYER_GROUND);
	path->splicePatch(patch);
	return true;
}

// Enhanced-only: two allied battalions crossing at an angle. Let the
// earlier column finish passing. Both leaders use the poses recorded
// before AI updates, even if one has taken its step already.
float crossingLimit(const Object &leader, const CrossingCourse &a, const Object &other, const CrossingCourse &b, CrossingGap &gap)
{
	using namespace SimMath;
	const float det = subf32(mulf32(a.x, b.y), mulf32(a.y, b.x));
	const float sine = absF32(det);
	if (sine < 0.72f || b.speed <= 0) return a.speed; // head-on and parallel passages have their own lanes
	const Coord3D &p = leader.getRecordedPosition(), &q = other.getRecordedPosition();
	const float here = divf32(project(q, p, b.y, -b.x), det);
	const float there = divf32(project(q, p, a.y, -a.x), det);
	// Both paths must continue beyond the crossing. Two groups
	// converging on a common endpoint should still close together.
	if (here <= 0 || addf32(here, ClosingCourse::fileStep) > a.reach ||
		addf32(there, ClosingCourse::fileStep) > b.reach) return a.speed;
	// Compare arrival times at free speed. Once a column yields its
	// arrival slips later, so the choice reinforces itself without a
	// reservation surviving a Stop or turn. Break ties within 50 ms by ID.
	const float tie = mulf32(0.05f, sseFromInt32(LOGICFRAMES_PER_SECOND));
	const float lead = subf32(divf32(here, a.speed), divf32(there, b.speed));
	if (there > 0 && (lead < -tie || (lead <= tie && leader.getID() < other.getID()))) return a.speed;
	const float toClear = addf32(addf32(there, b.rear), divf32(a.width, sine));
	if (toClear <= 0.0f) return a.speed;
	// Time the front of our rank to reach the near edge as the other
	// rear clears. When that would require shuffling, brake to a
	// standstill. Wait only for a column making real forward progress.
	// Two leaders waiting on one another cannot both claim priority.
	const float room = subf32(subf32(here, a.front), divf32(b.width, sine));
	// Both columns can move until our front reaches the crossing.
	// Only the remaining clearance time delays our arrival.
	const float clearTicks = divf32(toClear, b.speed);
	const float approachTicks = divf32(std::max(0.0f, room), a.speed);
	gap = {here, det > 0 ? 1.0f : -1.0f, std::max(0.0f, subf32(clearTicks, approachTicks))};
	const float pace = divf32(mulf32(room, b.speed), toClear);
	const float stride = project(p, leader.getPreviousPosition(), a.x, a.y);
	const float passing = project(q, other.getPreviousPosition(), b.x, b.y);
	// Leave enough room to accelerate again before releasing a stopped
	// column. A blocked or turning partner releases it immediately.
	const bool stopped = stride <= mulf32(0.08f, a.speed);
	const float threshold = mulf32(stopped ? 0.75f : 0.28f, a.speed);
	if (pace >= threshold) return pace;
	return passing > mulf32(0.5f, b.speed) ? 0.0f : a.speed;
}
} // namespace

float friendlyCrossingSpeed(const Object &leader, const HordeContain &rank, float speed)
{
	using namespace SimMath;
	auto *ai = leader.getAIUpdateInterface();
	if (!ai || !leader.hasRecordedTransform() || !ai->isMoving() || !ai->world().mapReady()) return speed;
	const CrossingCourse a(*ai, leader, rank.core());
	if (a.speed <= 0 || a.reach <= ClosingCourse::fileStep) return speed;
	float cap = speed;
	// Bound the query by the two possible path projections.
	const float radius = addf32(a.reach, maxPassageTravel);
	const auto nearby = leader.logic().partition().formationNeighbors(leader.getRecordedPosition(), radius,
		PartitionManager::FormationKind::Leaders, &leader);
	for (const auto &hit : nearby)
	{
		const auto &other = *hit.object;
		auto *incoming = other.getAIUpdateInterface();
		if (!incoming || !other.hasRecordedTransform() || !incoming->isMoving() || incoming->adapter().getLayer() != LAYER_GROUND ||
			leader.getRelationship(other) != ALLIES || other.getRelationship(leader) != ALLIES) continue;
		const auto *rankB = dynamic_cast<const HordeContain *>(other.getContain());
		if (!rankB) continue;
		const CrossingCourse b(*incoming, other, rankB->core());
		CrossingGap gap{};
		const float limit = crossingLimit(leader, a, other, b, gap);
		if (limit < a.speed && limit < cap && rankB->canUseFriendlyPassage())
		{
			if (cap == speed && !rank.canUseFriendlyPassage()) return speed;
			// A two-body prediction cannot reserve space in a third column.
			if (nearby.size() == 1 && passBehind(*ai, leader.getRecordedPosition(), a, other.getRecordedPosition(), b, gap))
				return speed;
			cap = limit;
		}
	}
	return cap;
}

bool HordeContain::canUseFriendlyPassage() const
{
	const Object *horde = getObject();
	const auto *ai = horde->getAIUpdateInterface();
	if (!ai || !ai->world().pathfinder().uberLimits() || horde->isEffectivelyDead() || horde->getContainedBy() ||
		m_meleeEngaged || m_cowering || m_garrisoned || m_scarer != INVALID_ID || m_data->horde.m_isPorcupineFormation ||
		ai->isImmobile() || ai->isStatusImmobile() || !ai->isDoingGroundMovement() || isScalingWall() ||
		ai->isAttacking() || (ai->attackMoveActive() && !ai->isMoving())) return false;
	const unsigned state = ai->currentStateId();
	// Ordinary troops guard their position after finishing a move. Only the idle guard substate may yield.
	const bool available = (state == AI_GUARD && !ai->isMoving() && ai->isIdle()) || state == AI_IDLE || state == AI_MOVE_TO ||
		state == AI_FOLLOW_PATH || state == AI_MOVE_AND_TIGHTEN || state == AI_FOLLOW_PATH_AS_TEAM || state == AI_FOLLOW_PATH_AS_TEAM_ATTACK;
	if (!available) return false;
	// A ranged member may still be attacking while its controller is idle.
	for (const Object *member : m_members)
	{
		if (!member || member->isEffectivelyDead()) continue;
		const auto *a = member->getAIUpdateInterface();
		if (a && (a->attackMoveActive() || (!a->isBusy() && a->isAttacking()))) return false;
	}
	return true;
}

// Enhanced only. A moving rank can finish its last short strides. A
// waiting rank can reserve space while it reforms. Both use the same
// formation pose and eligibility decision for the whole pass.
//
// Terrain can pull several destinations onto a single
// soldier when an idle rank meets a cliff or a building. Protect the
// original slots first, then give displaced soldiers space in pass order.
// No persistent state. As soon as an obstacle clears, the rank reforms.
struct HordeContain::FormationSlots
{
	const HordeContainCore::Placement &owner;
	bool marching; // An ordinary move can slow to less than one snap threshold per tick.
	bool reforming; // A resting rank without a passing column may adjust blocked slots.
	struct Place { const Object *member; Coord3D position; };
	std::vector<Place> taken;
	const StructurePassage *split = nullptr;

	static float squared(const Coord3D &a, const Coord3D &b)
	{
		using namespace SimMath;
		const float x = subf32(a.x, b.x), y = subf32(a.y, b.y);
		return addf32(mulf32(x, x), mulf32(y, y));
	}

	bool available(const Object &member, const Coord3D &p) const
	{
		constexpr float step = FriendlyPassage::fileStep;
		using namespace SimMath;
		for (const Place &place : taken)
		{
			const float x = subf32(place.position.x, p.x);
			if (absF32(x) >= step || place.member == &member) continue;
			const float y = subf32(place.position.y, p.y);
			if (addf32(mulf32(x, x), mulf32(y, y)) < mulf32(step, step)) return false;
		}
		return true;
	}

	void reserve(const HordeContain &group, Object &member, const Coord3D &slot, Coord3D &dest,
		AIUpdateInterface &ai, const PathfindObject &leader)
	{
		using namespace SimMath;
		if (taken.empty())
		{
			taken.reserve(2 * group.m_members.size());
			for (const Object *other : group.m_members)
			{
				if (!other || other->isEffectivelyDead()) continue;
				float angle = 0;
				Coord3D pos;
				if (group.m_core->slotOf(other->getID()) >= 0)
					pos = group.m_core->getSlotWorldPos(other->getID(), owner, &angle);
				else
					continue;
				taken.push_back({other, pos});
			}
		}
		if (!available(member, dest))
		{
			// Prefer the point nearest the original slot on the first open
			// ring. Never expand the formation or accept a second slide.
			Pathfinder &pf = ai.world().pathfinder();
			const PathfindMovement mv = pf.makeMovement(&ai.adapter(), ai.locomotorInfo());
			int radius;
			bool centred;
			pf.getRadiusAndCenter(&leader, radius, centred);
			ICoord2D origin;
			if (pf.worldToCell(&owner.position, centred, &origin)) return;
			pf.getRadiusAndCenter(&ai.adapter(), radius, centred);
			const float reach = squared(slot, owner.position);
			// Test rings around the intended slot. Within a ring try the
			// shortest offsets first, then break ties by x and y.
			struct Offset { int x, y; };
			static constexpr auto offsets = [] {
				constexpr int limit = 5;
				std::array<Offset, (2 * limit + 1) * (2 * limit + 1) - 1> out{};
				size_t count = 0;
				for (int r = 1; r <= limit; ++r)
					for (int s = 0; s <= r; ++s)
						for (int x = -r; x <= r; ++x)
							for (int y = -r; y <= r; ++y)
							{
								const int a = x < 0 ? -x : x, b = y < 0 ? -y : y;
								if ((a == r && b == s) || (a == s && b == r)) out[count++] = {x, y};
							}
				return out;
			}();
			for (const Offset &off : offsets)
			{
				Coord3D p{addf32(slot.x, mulf32(sseFromInt32(off.x), FriendlyPassage::fileStep)),
					addf32(slot.y, mulf32(sseFromInt32(off.y), FriendlyPassage::fileStep)), slot.z};
				if (squared(p, owner.position) > reach || !available(member, p)) continue;
				ICoord2D cell;
				if (pf.worldToCell(&p, centred, &cell) ||
					!pf.memberFootprintFits(mv, LAYER_GROUND, LAYER_GROUND, origin, radius, centred, cell)) continue;
				dest = p;
				break;
			}
		}
		taken.push_back({&member, dest});
	}
};

// the member pass: B1 FormationRefresh0023FA80 slot080 over the contained list in list order (spec 2.2: "nothing sorts members by rank")
bool HordeContain::runMemberPass()
{
	Object *horde = getObject();
	if (AIUpdateInterface *hai = horde->getAIUpdateInterface(); hai && hai->world().mapReady())
	{
		// lane WALLHORDE-1: RW 0x873FE8 calls AdjustLayer on the horde itself before any member (RW 0x874015 -> RW 0x6F0741; BFME2 0x870DEE -> 0x6EF2A6)
		const PathfindLayerEnum l = hai->world().pathfinder().adjustLayer(hai->adapter(), hai->adapter().getLayer());
		if (l != hai->adapter().getLayer())
		{
			hai->setLayer(l);
		}
	}
	HordeContainCore::Placement owner;
	owner.position = *horde->getPosition();
	owner.angle = horde->getOrientation();
	owner.computeTrig(); // lane UBER-2B: once for every member below
	m_workDone = false;
	++m_stats.passes;
	m_leashedInLastPass.clear();
	m_lastPassFrame = horde->logic().getFrame();
	// lane HORDE-2: the RotWK member pass (RW 0x873FE8, read with Ghidra) calls the member order (vslot 0x90 = RW 0x877A7A) with force = 1 - isMoving(horde)
	// (`'\x01' - (cVar1 != '\0')` at RW 0x8744D0): a PARKED horde never lets a member wait ahead of its slot, so the survivors of a melee re-form; the wait of
	// UseSlowHordeMovement only applies while the horde moves
	AIUpdateInterface *hordeAi = horde->getAIUpdateInterface();
	const bool force = !(hordeAi && hordeAi->isMoving());
	// Enhanced only: a single passage for this entire member pass. Never change the
	// horde's path, roster, permanent slots, or an enemy's movement.
	FriendlyPassage passage;
	ParallelPassage parallel;
	bool clearing = false;
	bool resting = false, marching = false;
	Coord3D backstep{};
	std::vector<FriendlyPassage> arrivals;
	if (hordeAi && hordeAi->world().mapReady() && canUseFriendlyPassage())
	{
		// The first placement precedes the horde's first order. Only apply
		// the resting rules once HordeAIUpdate has refreshed the formation.
		const bool ground = hordeAi->adapter().getLayer() == LAYER_GROUND;
		resting = ground && force && m_formationRefreshFrame != 0 && hordeAi->isIdle();
		marching = ground && !force && hordeAi->currentStateId() == AI_MOVE_TO;
		// Reuse the leader's course only for this pass. Another order, a
		// path turn or a change of speed can arrive before its next pass.
		const Path *path = force ? nullptr : hordeAi->mover().path();
		const float speed = path ? hordeAi->curLocomotorSpeed() : 0.0f;
		const Coord3D travel = predictedTravel(path, owner.position, *m_core, speed);
		const float travelLength = force ? 0.0f : SimMath::length2d(travel.x, travel.y);
		// LocomotorMove keeps the old facing on short moves (the 20-unit
		// reform threshold). On a backward step the whole rank would wait
		// for a slot that is receding. Only release those trailing the move.
		if (!force && hordeAi->currentStateId() == AI_MOVE_TO && path && !path->hasExplicitZ() && path->getLastNode())
		{
			using namespace SimMath;
			const Coord3D &end = *path->getLastNode()->getPosition();
			const float dx = subf32(end.x, owner.position.x), dy = subf32(end.y, owner.position.y);
			const float *front = horde->getBasis();
			if (addf32(mulf32(dx, front[0]), mulf32(dy, front[3])) < 0.0f && length2d(dx, dy) <= 20.0f)
				backstep = {dx, dy, 0};
		}
		Coord3D approach{};
		bool projected = false;
		const float radius = m_core->passageBounds().radius;
		for (const PartitionHit &hit : horde->logic().partition().formationNeighbors(owner.position, 360.0f, PartitionManager::FormationKind::Leaders))
		{
			Object *o = hit.object;
			if (o == horde || o->isEffectivelyDead() || o->getContainedBy() ||
				horde->getRelationship(*o) != ALLIES || o->getRelationship(*horde) != ALLIES) continue;
			auto *ai = o->getAIUpdateInterface();
			auto *other = dynamic_cast<HordeContain *>(o->getContain());
			if (!ai || !other || ai->adapter().getLayer() != hordeAi->adapter().getLayer()) continue;
			const bool waiting = !ai->isMoving();
			if (force && waiting) continue;
			HordeContainCore::Placement pose;
			pose.position = *o->getPosition();
			const Coord3D incoming = waiting ? Coord3D{} :
				predictedTravel(ai->mover().path(), pose.position, *other->m_core, ai->curLocomotorSpeed(), force);
			if (!force && !waiting && parallelTravel(travel, travelLength, incoming))
			{
				const float reach = SimMath::addf32(SimMath::addf32(radius, other->m_core->passageBounds().radius), 48.0f);
				if (hit.distSqr > SimMath::mulf32(reach, reach) || !other->canUseFriendlyPassage()) continue;
				parallel.remember(o->getID());
				pose.angle = o->getOrientation();
				pose.computeTrig();
				parallel.consider(*m_core, owner, travel, *other->m_core, pose, incoming, horde->getID() < o->getID(), o->getID());
				continue;
			}
			if (waiting && !projected)
			{
				approach = predictedTravel(path, owner.position, *m_core, speed, true);
				projected = true;
			}
			// Check the waiting side independently. A guard has a longer
			// lookahead and can see several columns arriving at once.
			const float span = SimMath::addf32(radius, other->m_core->passageBounds().radius);
			const ClosingCourse march(travel, incoming);
			const ClosingCourse guard = waiting ? ClosingCourse(incoming, approach) : march;
			if (marching && !waiting && !clearing && march.speed > 0)
			{
				using namespace SimMath;
				const float ahead = project(pose.position, owner.position, march.x, march.y);
				if (ahead < 0 && ahead > -march.speed && absF32(project(pose.position, owner.position, march.y, -march.x)) < span &&
					addf32(mulf32(owner.cosAngle, march.x), mulf32(owner.sinAngle, march.y)) > 0.9f &&
					project(incoming, Coord3D{}, march.x, march.y) < 0 && other->canUseFriendlyPassage())
					clearing = true;
			}
			const bool checkMarch = !force && march.withinReach(owner.position, pose.position, span, true);
			const bool checkGuard = force ? guard.withinReach(owner.position, pose.position, span, false) :
				waiting && guard.withinReach(pose.position, owner.position, span, false);
			if ((!checkMarch && !checkGuard) || !other->canUseFriendlyPassage()) continue;
			if (checkMarch) parallel.remember(o->getID());
			pose.angle = o->getOrientation();
			pose.computeTrig();
			if (checkGuard)
			{
				FriendlyPassage gap;
				if (force)
				{
					gap.consider(*this, owner, guard, false, *other, pose, true, o->getID(), other->getContainedItemsList());
					if (gap.weight > 0)
					{
						gap.trackFiles(*other->m_core, pose, *other->getContainedItemsList());
						arrivals.push_back(std::move(gap));
					}
				}
				else
				{
					gap.consider(*other, pose, guard, false, *this, owner, true, horde->getID(), &m_members);
					if (gap.weight > 0) other->markDirty();
				}
			}
			if (checkMarch) passage.consider(*this, owner, march, true, *other, pose, !waiting, o->getID());
		}
		if (parallel.alongside) passage.shareFront(*this, parallel);
		passage.rankFiles(*this, m_members);
	}
	clearing = clearing && parallel.alongside && marching && (passage.weight == 0 || passage.partnerRank);

	// lane MODULES-3: the scarer of the back-up records (+ 0x2B0, RW 0x874043), looked up once per pass
	Object *scarer = m_scarer != INVALID_ID ? horde->logic().findObjectByID(m_scarer) : nullptr;
	const auto follow = [&](const Object &m, const Coord3D &slot) {
		if (force || (backstep.x == 0.0f && backstep.y == 0.0f)) return force;
		using namespace SimMath;
		const auto &pos = *m.getPosition();
		return addf32(mulf32(backstep.x, subf32(slot.x, pos.x)), mulf32(backstep.y, subf32(slot.y, pos.y))) > 0.0f;
	};
	// Decide once for the whole rank. In particular a slowing column
	// should not scan all its members for combat on each short stride.
	StructurePassage bypass;
	if (marching && passage.weight == 0.0f && arrivals.empty() && hordeAi->isMoving())
		bypass.plan(*hordeAi, owner.position, *m_core);
	FormationSlots places{owner, marching, resting && arrivals.empty() && passage.weight == 0.0f, {}};
	FormationSlots *slots = resting || marching ? &places : nullptr;
	places.split = bypass.width > 0.0f ? &bypass : nullptr;
	const std::vector<Object *> passMembers(m_members.begin(), m_members.end()); // endQuarrel (below) does not change the list; the copy keeps the walk independent of it
	const HordeAIUpdate *meleeHai = m_meleeEngaged ? dynamic_cast<const HordeAIUpdate *>(hordeAi) : nullptr;
	for (Object *m : passMembers)
	{
		if (!m || m->isDestroyed() || m_core->slotOf(m->getID()) < 0)
		{
			continue; // a member without a slot stands where creation put it (S-149)
		}
		float slotAngle = 0.0f;
		// lane BACKLOG-8 r2: the slot keeps the horde's height (RW 0x877D89 -> RW 0x875847: x / y the horde's position plus the turned offset, z the horde's
		// position + 0x40); the port put it on the ground, so the near arm's FLOATING_Z rule (RW 0x874F30: the slot as it is) never showed
		Coord3D slot = m_core->getSlotWorldPos(m->getID(), owner, &slotAngle);
		if (bypass.width > 0.0f) slot = bypass.bent(slot, *m->getPosition(), owner);
		else if (parallel.shift > 0.0f && passage.weight == 0.0f && arrivals.empty())
		{
			const Coord3D to = parallel.bent(slot);
			auto *ai = m->getAIUpdateInterface();
			if ((to.x != slot.x || to.y != slot.y) && ai && ai->mover().stepValid(slot, to)) slot = to;
		}
		if (!arrivals.empty() || passage.weight > 0 || clearing)
		{
			Coord3D to = passage.weight > 0 ? passage.bent(slot, *m->getPosition(), *m_core, m->getID(), owner) : slot;
			float best = 0;
			ObjectID partner = INVALID_ID;
			for (const auto &guard : arrivals)
			{
				const Coord3D p = guard.bent(slot, *m->getPosition(), *m_core, m->getID(), owner);
				const float shift = SimMath::length2d(SimMath::subf32(p.x, slot.x), SimMath::subf32(p.y, slot.y));
				if (shift > best || (shift == best && guard.partner < partner))
				{
					best = shift;
					partner = guard.partner;
					to = p;
				}
			}
			AIUpdateInterface *ai = m->getAIUpdateInterface();
			// Close a wide aisle over several strides as the last files pass.
			if (clearing)
			{
				using namespace SimMath;
				const float limit = mulf32(0.5f, hordeAi->curLocomotorSpeed());
				const float side = project(to, *m->getPosition(), owner.sinAngle, -owner.cosAngle);
				const float extra = subf32(side, std::clamp(side, -limit, limit));
				to.x = subf32(to.x, mulf32(extra, owner.sinAngle));
				to.y = addf32(to.y, mulf32(extra, owner.cosAngle));
			}
			if (!arrivals.empty()) to = stepInsideRank(*m->getPosition(), to, m_members);
			if ((to.x != slot.x || to.y != slot.y) && ai && ai->mover().stepValid(slot, to))
			{
				slot = to;
			}
		}
		// lane MOVE-2 r3: the pass's slot is the contain's slot 0x1C (RW 0x874080 -> 0x877D89): in a melee the member's melee destination (RW 0x98F819)
		if (meleeHai)
		{
			Coord3D dest;
			if (meleeHai->meleeDestination(m->getID(), dest))
			{
				slot = dest;
			}
		}
		float angle = SimMath::addf32(owner.angle, slotAngle);
		if (!m_data->horde.m_isPorcupineFormation)
		{
			// lane MODULES-3: the emotion branches (RW 0x874155 .. 0x874671, HordeEmotion.cpp)
			const int r = emotionMemberOrder(*m, scarer, slot, angle);
			if (r == 1)
			{
				continue; // a record still waiting: no order (the update reruns the pass while records exist)
			}
			if (r == 2)
			{
				break;
			}
		}
		memberOrder(*m, slot, angle, follow(*m, slot), slots);
	}
	if (!arrivals.empty() || passage.weight > 0) m_workDone = true;
	checkWallScalingDone(); // RW 0x874681 (lane BACKLOG-8)
	return m_workDone;
}

// B1 HordeMemberOrder00245420::apply (RW 0x877A7A); the frozen formation (H+0x1FC) and the engaged-target destination (H+0x204) are melee state (M2)
void HordeContain::memberOrder(Object &member, const Coord3D &slotPos, float orientation, bool force, FormationSlots *slots)
{
	Object *horde = getObject();
	AIUpdateInterface *a = member.getAIUpdateInterface();
	AIUpdateInterface *b = horde->getAIUpdateInterface();
	if (!a || !b)
	{
		return;
	}
	++m_stats.orders;
	const bool ownerMoving = b->isMoving();
	// the leash while marching (B1 245420 lines 0xCF..): the nearer of the horde and the slot beyond MeleeAttackLeashDistance gets the command (0, 2); RW 0x877AE3: only
	// while H + 0x2A0 (the melee target) is 0
	if (ownerMoving && !m_meleeEngaged && !a->isBusy())
	{
		const Coord3D &mp = *member.getPosition();
		// RW 0x877AF0: RW 0x66352C(horde, member) = RW 0x6634BF, the squared 2D distance of the two bounding circles' edges (lane MOVE-2 r2: the port took the
		// squared 3D centre distance)
		const float sx = SimMath::subf32(mp.x, slotPos.x), sy = SimMath::subf32(mp.y, slotPos.y);
		const float distSlot = SimMath::addf32(SimMath::mulf32(sx, sx), SimMath::mulf32(sy, sy));
		const float leash = m_data->horde.m_meleeAttackLeashDistance;
		const float limit = SimMath::mulf32(leash, leash);
		// If the slot is already within the leash, so is the nearer
		// of the slot and the horde edge. Avoid the geometry query.
		if (distSlot > limit && !(CombatQueries::edgeDistanceSquared2D(*horde, *horde->getPosition(), member, mp) <= limit))
		{
			// RW 0x877B4F: RW 0x852E2A(0, 2) = AI command 0x31 from the AI (busy, RW 0x66498A): a member that strayed beyond the leash while its horde marches drops
			// what it does. Lane AI-2 identified it and only counted it (S-892); lane MOVE-2 r2 applies it with its prerequisite, the horde's command hand-off (RW
			// 0x89E169 -> slot 0x14 RW 0x87594C: a horde order first makes the members busy, so they leave their attacks), and the active-member rule below
			a->aiBusy(CMD_FROM_AI);
			++m_stats.leashCommands;
			m_leashedInLastPass.push_back(member.getID());
		}
	}
	// lane MOVE-2 r2, RW 0x877B69 .. 0x877C32 (read with Ghidra): a member whose AI state is active (AI vslot 0x1BC: attacking, hunting, or no state) is not driven to
	// its slot unless the horde moves and the member is RUNNING_DOWN_FROM_BEHIND (status 0x4B): its walk ends (RW 0x6627CB), MOVING is cleared, its locomotor goal
	// is cleared (vslot 0x220) and nothing else is ordered; a member still SCALING_WALL_HORDE (condition 0x1BB) also loses CLIMBING / RAPPELLING /
	// SCALING_WALL_HORDE (RW 0x665074 + 0x5E3B79) and is put on the ground (RW 0x70C0AD with the terrain's height; the port sets the position, INFERENCE S-1501).
	// Before, the hub walked an attacking member to its slot while its attack state moved it to its target: the two fought every frame (F4's jerk)
	if (a->isStateActive())
	{
		const bool chase = bits().runningDown >= 0 && member.testStatus((unsigned)bits().runningDown);
		if (!ownerMoving || !chase)
		{
			if (a->isMoving())
			{
				a->mover().endingMove();
			}
			member.setModelConditionState(bits().moving, false);
			a->setLocomotorGoalNone();
			++m_stats.attackHolds;
			if (bits().scalingWall >= 0 && member.testModelCondition(bits().scalingWall))
			{
				member.setModelConditionState(bits().climbing, false);
				member.setModelConditionState(bits().rappelling, false);
				member.setModelConditionState(bits().scalingWall, false);
				Coord3D p = *member.getPosition();
				p.z = horde->logic().getGroundHeight(p.x, p.y);
				member.setPosition(&p);
			}
			return;
		}
	}
	// lane MOVE-2 r3, RW 0x877C37 .. 0x877C72 (H + 0x2A0, the melee target, set): no destination adjustment, no wait: unless the member follows a path whose current
	// node is a waypoint (RW 0x5E2DF4, a portal's: lane WALL-2) the hub walks it to the destination it was given (its melee destination)
	if (m_meleeEngaged)
	{
		if (a->mover().goalType() == AIGOAL_EXPLICIT_WITH_PATH && a->mover().path() && a->mover().path()->hasExplicitZ())
		{
			m_workDone = true;
			return;
		}
		moveHub(member, slotPos, orientation);
		return;
	}
	// MACHINE members ride on the horde object: position and facing copied, the goal refreshed when the horde is parked (B1 lines 0x122..)
	if (hasKind(member, bits().machine))
	{
		member.setPosition(horde->getPosition());
		member.setOrientation(horde->getOrientation());
		if (!ownerMoving && b->world().mapReady())
		{
			b->world().pathfinder().updateGoal(a->adapter(), member.getPosition(), a->adapter().getLayer());
		}
		return;
	}
	// a member that follows an explicit goal with a path (the fallback path of a blocked straight walk) keeps going
	if (a->mover().goalType() == AIGOAL_EXPLICIT_WITH_PATH && a->mover().path())
	{
		// Enhanced-only: the current slot can turn back or clear a corner
		// before the path to the previous slot ends. Resume normal placement
		// as soon as the direct approach is clear.
		auto &pf = b->world().pathfinder();
		if (!pf.uberLimits() || !pf.isMapReady() || a->adapter().getLayer() != LAYER_GROUND || a->mover().path()->hasWaypointNodes() ||
			pf.isLineBlocked(&a->adapter(), a->locomotorInfo().validSurfaces, LAYER_GROUND, *member.getPosition(), slotPos))
		{
			m_workDone = true;
			return;
		}
		a->mover().destroyPath();
	}
	// UseSlowHordeMovement: a member ahead of its slot waits for the formation instead of overshooting (spec 2.2 step 6)
	// Enhanced-only: the leader can turn away from the opposite lane.
	// Its facing no longer tells us whether that soldier should wait.
	if (!force && !(slots && slots->split) && isMemberAheadOfSlot(member, slotPos) && m_data->horde.m_useSlowHordeMovement && (ownerMoving || slotCellClear(member)))
	{
		// Enhanced-only: on a change of course, a running soldier can
		// suddenly be ahead of the new slot. Brake into the new file
		// while the formation catches up, without running back to it.
		if (slots && slots->marching && ownerMoving && member.hasRecordedTransform() &&
			a->adapter().getLayer() == LAYER_GROUND && a->mover().goalType() == AIGOAL_EXPLICIT_WITH_PATH && !a->mover().path())
		{
			using namespace SimMath;
			const auto &p = *member.getPosition();
			const auto &prev = member.getPreviousPosition(), &now = member.getRecordedPosition();
			const float vx = subf32(now.x, prev.x), vy = subf32(now.y, prev.y);
			const float speed = length2d(vx, vy);
			const float *face = horde->getBasis();
			const float side = project(slotPos, p, -face[3], face[0]);
			const float carry = 0.38f;
			const float limit = mulf32(carry, speed);
			const float adjust = std::clamp(side, -limit, limit);
			const float x = subf32(mulf32(carry, vx), mulf32(adjust, face[3]));
			const float y = addf32(mulf32(carry, vy), mulf32(adjust, face[0]));
			const Coord3D to{addf32(p.x, x), addf32(p.y, y), p.z};
			if (speed > 0.0f && speed <= mulf32(a->curLocomotorSpeed(), 2.0f) &&
				a->mover().stepValid(p, to, AIMover::StepUse::Formation))
			{
				moveHub(member, to, orientation, slots);
				return;
			}
		}
		if (a->mover().isMoving())
		{
			a->mover().endingMove();
		}
		member.setModelConditionState(bits().moving, false);
		a->setLocomotorGoalNone();
		++m_stats.waits; // B1 sets H+0xE8 here; the port does not count a waiting member as work (S-222): it would re-run the pass every frame for a member
		                 // that stays ahead of its slot until the next once-a-second refresh
		return;
	}
	Coord3D dest = slotPos;
	// The normal slot check draws a line back to the leader. Across the
	// building that snaps the soldier onto the leader's route. Test the
	// same footprint and terrain from the soldier's own bank instead.
	const auto *split = slots && a->adapter().getLayer() == LAYER_GROUND ? slots->split : nullptr;
	bool fits = false;
	if (split)
	{
		auto fromMember = [&]() {
			return a->world().pathfinder().adjustHordeMemberDestination(a->adapter(), a->locomotorInfo(), a->adapter(), &dest);
		};
		fits = fromMember();
		// A corner can obscure the inside of this lane. Try one file
		// farther out before switching sides, only while advancing.
		if (!fits && project(slotPos, *member.getPosition(), split->x, split->y) > 1.0f)
		{
			const float along = project(slotPos, split->centre, split->x, split->y);
			const float side = project(slotPos, split->centre, -split->y, split->x);
			constexpr float step = FriendlyPassage::fileStep;
			dest = split->point(along, SimMath::addf32(side, side < 0.0f ? -step : step));
			dest.z = slotPos.z;
			fits = fromMember();
		}
	}
	// Failure returns the anchor's own cell. Repeating that order
	// strands the soldier, so retry the original lane from the leader.
	if (!fits)
	{
		dest = slotPos;
		fits = adjustMemberDestination(member, dest);
	}
	// With no valid slide, the pathfinder returns the horde's cell. If
	// even the leader cannot stand there, keep the original order to
	// get out. A resting formation needs a traversable centre.
	if (slots && !slots->marching && !fits && !b->world().pathfinder().validMovementPosition(&b->adapter(), b->locomotorInfo(), LAYER_GROUND, horde->getPosition()))
		slots = nullptr;
	if (slots && slots->reforming && (dest.x != slotPos.x || dest.y != slotPos.y) && a->adapter().getLayer() == LAYER_GROUND && !a->isStateActive())
		slots->reserve(*this, member, slotPos, dest, *a, b->adapter());
	moveHub(member, dest, orientation, slots);
}

// B1 0x002417E0 / RW 0x87468B
void HordeContain::moveHub(Object &member, const Coord3D &destIn, float orientation, const FormationSlots *slots)
{
	Object *horde = getObject();
	AIUpdateInterface *a = member.getAIUpdateInterface();
	AIUpdateInterface *b = horde->getAIUpdateInterface();
	if (!a || !b)
	{
		return;
	}
	Locomotor *l = a->curLocomotor();
	Locomotor *k = b->curLocomotor();
	if (!l || !k)
	{
		return; // block 1: no locomotor on either side
	}
	// lane IDLE-1 r2, RW 0x874724 .. 0x874747 (read with the disassembly): a member whose physics motion is disabled (RW 0x5E3A1B: its PhysicsBehavior + 0x5C, a
	// shockwave's throw or a stun) loses MOVING (+ 0x113 bit 0x20) and gets no order: no goal, no busy command, no work flag. The port gave it its walk: the hub
	// set MOVING every frame while the member update (RW 0x66C8DE, the same test) left it standing: a stunned soldier ran on the spot for the whole stun
	if (a->locomotorHost().physicsMotionDisabled())
	{
		if (member.testModelCondition(bits().moving))
		{
			member.setModelConditionState(bits().moving, false); // RW 0x874731 .. 0x87473F
		}
		return;
	}
	// lane AI-2, RW 0x87471B .. 0x874772 (the H + 0x2A0 == 0 branch): a moving or idle member (isIdle first follows an idle containing horde), unless both its state and the horde's
	// are active (AIUpdate vslot 0x1BC) or it is already busy (vslot 0x1C4 -> machine slot 0x30 RW 0x741724: the state's slot 0x28, true only for AIBusyState), gets
	// AI command 0x31 from the AI (RW 0x852E2A(0, 2) -> aiDoCommand case 0x31 -> vslot 0x140 RW 0x66498A: clear the machine, state 0x2A busy): the hub alone drives it
	// to its slot from then on. Before, a member produced into a horde that had already left kept its stale AI_FOLLOW_EXITPRODUCTION_PATH goal and fought the hub's
	// goal every frame, so it never caught up (the displaced archers of S-420). INFERENCE (S-892): H + 0x2A0 is taken as the melee freeze (meleeEngaged()); its
	// other branch (RW 0x87478C: aiIdle for a non-idle, inactive member) is not ported. PARTIAL (S-892): RW also makes an IDLE member busy ((moving || idle)); the port
	// applies only the moving, non-idle half: the full rule exposes unresolved attack / member lifecycle differences (combat / projectile tests). Idle hordes do
	// acquire targets at horde level; HORDE_MEMBER mood scans are disabled. Reconcile the attack idle / exit behaviour and memberOrder's active-member guard.
	// lane MOVE-2 r2 (RW 0x874749 .. 0x8747A3, read again): the isMoving is the HORDE's (RW 0x664485 with ECX = the horde's AI), the second test the member's
	// isIdle (vslot 0x1B8): a member is made busy unless both it and its horde are active, when its horde moves or it is idle, unless it is busy already. The port
	// tested the member's own isMoving and !isIdle (the half S-892 called partial). The other branch (H + 0x2A0 set, RW 0x874967: a member neither idle nor active
	// gets aiIdle) is the melee freeze, where the port runs no member pass
	if (!m_meleeEngaged && (!a->isStateActive() || !b->isStateActive()) && (b->isMoving() || a->isIdle()) && !a->isBusy())
	{
		a->aiBusy(CMD_FROM_AI);
		++m_stats.busyOrders;
	}
	else if (m_meleeEngaged && !a->isIdle() && !a->isStateActive())
	{
		a->aiIdle(CMD_FROM_AI); // lane MOVE-2 r3: RW 0x874967 .. 0x87498C, the H + 0x2A0 branch: a member neither idle nor active goes idle (RW 0x5E821A)
	}
	// lane BACKLOG-8, RW 0x8747AE .. 0x874B1A: a SCALING_WALLS member of a horde that scales a wall is put on its position (HordeWallScaling.cpp)
	if (wallScalingHub(member, destIn, orientation))
	{
		return;
	}
	AIWorld &world = a->world();
	Pathfinder &pf = world.pathfinder();
	LocomotorHost &host = a->locomotorHost();
	Coord3D dest = destIn;
	const Coord3D oldPosition = *member.getPosition();
	const bool ownerMoving = b->isMoving();
	// (lane HORDE-2) B1's block 3 (a parked horde and a member standing on its own goal cell keep the member where it stands, unless H+0x1AC) is NOT in the RotWK hub:
	// RW 0x87468B goes from the locomotor checks straight to the planar distance and never reads H+0x1AC (an embedded object in RotWK, ctor RW 0x8728E5). So the members of a parked horde
	// walk back to their slots, the survivors of a melee included (the COMBAT-1 finding); a member AHEAD of its slot still waits (the member order RW 0x877A7A).
	// block 4: the planar distance to the destination
	const float dx = SimMath::subf32(dest.x, oldPosition.x), dy = SimMath::subf32(dest.y, oldPosition.y);
	const float distance = SimMath::length2d(dx, dy);
	// block 5 (RW 0x874BF7 .. 0x874C2E): the extra distance handed to the member's locomotor: the horde's remaining path from its point ahead plus the distance,
	// less the horde locomotor's current speed (RW 0x5E36F7 reads locomotor + 0x40, the speed; lane MOVE-2: the port subtracted the preferred height, 0 on the
	// ground). The point ahead is RW 0x766173 with the horde's locomotor: its speed, which RW 0x765F31 raises to 0.1 (the port used 40 for a standing horde: RW
	// takes 40 only without a locomotor). The sum is x87: (remaining + distance) rounded to float, then less the speed
	float adjusted = distance;
	if (b->mover().path())
	{
		LocomotorPath *path = b->mover().path();
		const LocomotorPathPoint ahead = path->computePointAhead(k->speed());
		const float remaining = path->remainingDistanceFrom(ahead);
		adjusted = SimMath::subf32(SimMath::addf32(remaining, distance), k->speed());
	}
	// block 8: the snap threshold
	// performance (the same values): the locomotor's speed for the condition is computed once for both (getMaxAcceleration computed it again)
	const float maxSpeed = l->getMaxSpeedForCondition(host);
	float t = l->getMaxAccelerationForSpeed(maxSpeed);
	const float speedLimit = SimMath::mulf32(maxSpeed, kSpeedFraction);
	if (speedLimit < t)
	{
		t = speedLimit;
	}
	// Enhanced only. At the end of a move, the leader can advance less
	// than the snap threshold for several ticks. Clearing an ongoing walk
	// would make the rank stand still, then take a double step. Keep the
	// normal checked stride while the slot is advancing straight ahead.
	const float *front = horde->getBasis();
	const bool following = distance < t && slots && slots->marching && ownerMoving && k->speed() > 0.0f && k->speed() < t &&
		a->mover().goalType() == AIGOAL_EXPLICIT_WITH_PATH &&
		a->adapter().getLayer() == LAYER_GROUND &&
		SimMath::addf32(SimMath::mulf32(dx, front[0]), SimMath::mulf32(dy, front[3])) >
			SimMath::mulf32(distance, SimMath::cosf32(kTurnThreshold)) &&
		absF32(normalizeAngle(SimMath::subf32(orientation, member.getOrientation()))) <= kTurnThreshold;
	if (distance < t && !following)
	{
		// ---- the near arm (RotWK RW 0x874F09 .. 0x8751C1; lane SMOOTH-3 replaced the BFME1 form) ----
		// q: the slot at the member's height, on the ground where the member may stand there (RW 0x874F30 .. 0x874F9C)
		Coord3D q = dest;
		// lane BACKLOG-8: RW 0x874F30 tests the locomotor template's + 0x70, the ZAxisBehavior, against 8 (FLOATING_Z); the port read it as the Appearance
		// (+ 0x74) TREADS, so a member on treads kept the slot's own height and a floating one lost it
		if (l->getTemplate().m_zAxisBehavior != Z_FLOATING_Z)
		{
			q.z = oldPosition.z;
			if (world.mapReady() && pf.validMovementPosition(&a->adapter(), a->locomotorInfo(), a->adapter().getLayer(), &q))
			{
				q.z = a->layerHeightAt(q.x, q.y); // TheTerrainLogic at the member's layer (lane WALL-1: a wall top's or a ramp's height; the terrain on the ground)
			}
		}
		// the turn comes first (RW 0x874FA6 .. 0x8750E1): a member more than 10 degrees off the slot's facing turns where it stands; nothing moves it this frame
		const float angle = absF32(normalizeAngle(SimMath::subf32(orientation, member.getOrientation())));
		// lane MOVE-2 r3: in a melee the melee behaviour decides (RW 0x874FBC .. 0x87505F, its slots 0x1C / 0x20 / 0x24): the Amoeba always turns the member
		const HordeAIUpdate *meleeHai = m_meleeEngaged ? dynamic_cast<const HordeAIUpdate *>(b) : nullptr;
		const bool meleeTurn = meleeHai && meleeHai->meleeAlwaysTurns();
		if (meleeTurn || angle > kTurnThreshold)
		{
			if (hasKind(member, bits().dozer))
			{
				member.setOrientation(orientation); // RW 0x875093 (0x70C31E) for the kind the template flag names (B1 kind 14), then the goal cleared (vslot 0x220)
				a->setLocomotorGoalNone();
			}
			else
			{
				member.setModelConditionState(bits().moving, false); // RW 0x8750B5 .. 0x8750C1: +0x113 bit 0x20 (MOVING) cleared
				a->setLocomotorGoalOrientation(orientation);         // vslot 0x21C; then RW 0x8750DC = 0x662552 (the scheduler wake) only: NOT startingMove (0x6627AF, review r1)
				a->wakeUpNow();
			}
			m_workDone = true; // RW 0x8750A3: +0x120 = 1
			++m_stats.turns;
			return;
		}
		// no turn (RW 0x8750E3 .. 0x8751C1): the walk ends, MOVING is cleared, the goal is cleared
		if (a->mover().isMoving())
		{
			a->mover().endingMove(); // RW 0x6627CB
		}
		member.setModelConditionState(bits().moving, false);
		if (hordeData().m_isPorcupineFormation)
		{
			// lane BACKLOG-8, RW 0x87510F .. 0x875130: a porcupine formation (contain slot 0xF0, RW 0x872BB8) sets the member's PORCUPINE (model condition
			// 0x71, RW 0x5E3BA5) once it stands on its slot
			static const int porcupine = AIUpdateInterface::modelConditionBit("PORCUPINE");
			member.setModelConditionState(porcupine, true);
		}
		a->setLocomotorGoalNone(); // vslot 0x220
		++m_stats.snaps;
		// RW 0x875183: only while the horde stands is the member put on its slot (0x70C201), its pending position set (+0x198 / +0x1A6) and its pathfinder goal
		// updated where it now stands (RW 0x68B3BD); the pass then does not count as work. While the horde moves the member is left where it is (work done).
		// RotWK has no "slot cell not clear: walk to the nearest free cell" step here (the BFME1 hub's block 22): with it a member whose slot cell another unit
		// shared was snapped onto the slot and sent 1 .. 5 units away again every few frames (the cavalry's melee jitter, lane SMOOTH-3).
		if (!ownerMoving)
		{
			member.setPosition(&q); // lane WALL-4: RotWK's near arm sets no layer (its pass runs AdjustLayer on the horde, RW 0x874015: lane WALLHORDE-1)
			q = *member.getPosition();
			host.setPendingPosition(q);
			if (world.mapReady())
			{
				pf.updateGoal(a->adapter(), member.getPosition(), a->adapter().getLayer());
			}
			return;
		}
		m_workDone = true;
		return;
	}
	// ---- the far arm: walk ----
	m_workDone = true;
	// lane MOVE-3: the BFME1 hub removed the member's goal reservation here while the horde moves (B1 0x3E3D20); RotWK's hub (RW 0x87468B .. 0x8751C3) calls no
	// removeGoal (RW 0x68B401): the member keeps the goal its horde's updateGoal reserved at its slot around the horde's goal (RW 0x8E24D3 -> 0x86EF13), which is
	// what a second horde's destination adjustment meets. The hub only releases and sets the member's kind-1 slot record (RW 0x68B3F1 at 0x8747D3, RW 0x68B399
	// at 0x874EF5; S-163: that record is not ported)
	// Enhanced only: avoidance clears MOVING on a refused step. Reissuing the
	// same explicit goal must not put a stationary soldier back in its walk
	// cycle. Keep the goal live so the next free step can resume immediately.
	const bool retry = slots && !slots->marching && a->mover().goalType() == AIGOAL_EXPLICIT_WITH_PATH &&
		!member.testModelCondition(bits().moving) &&
		a->mover().goalPosition().x == dest.x && a->mover().goalPosition().y == dest.y;
	a->mover().ignoreObstacle(horde->getProducerID()); // a member made by a factory walks out of its footprint (inference, S-224)
	if (m_meleeEngaged)
	{
		a->hordeMemberMoveExplicit(dest); // RW vslot 0x210 (H + 0x2A0 set: an explicit goal without a path)
	}
	else
	{
		a->hordeMemberMoveTo(dest); // RW vslot 0x214
	}
	a->setPathExtraDistance(adjusted); // RW 0x6631AE
	if (!retry) member.setModelConditionState(bits().moving, true);
	++m_stats.walks;
}
