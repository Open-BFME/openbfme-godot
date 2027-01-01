// OpenBFME. GPL-3.0.
//
// Can an object attack another? Object::getAbleToAttackSpecificObject (RW 0x68D6A6 / BFME2 0x68D051), WeaponSet::getAbleToAttackSpecificObject (RW 0x6C9147 /
// BFME2 0x6C83FC) and WeaponSet::getAbleToUseWeaponAgainstTarget (RW 0x6C8652 / BFME2 0x6C7907), read from RotWK 2.01's game.dat; the BFME2 1.06 functions have the
// same code with other field offsets, so the rules hold in both games.
// Every search for a target, the attack machines' conditions, the turrets and the guards ask them.
//
// Not ported, reported once per game: the target pitch of a pitch-limited weapon (RW 0x6CA9BF, S-1582; no retail weapon limits its pitch) and the firing
// member an enclosing container picks for a unit that contests a building (contain slot 0xDC). INFERENCE (S-1100): a garrison's apparent controlling player
// (contain slot 0x4C, RW 0x87B392) is its owner, so its test (RW 0x6C9438 .. 0x6C947C) repeats the relationship test before it and is left out.

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/Team.h"
#include "GameLogic/AI/AIEmotionStates.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/Combat/WeaponDelivery.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Module/InvisibilityModules.h"
#include "GameLogic/Module/SpawnBehavior.h"
#include "GameLogic/Module/WallUpgradeUpdate.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/System/InvisibilityManager.h"
#include "GameLogic/Weapon.h"
#include "GameLogic/WeaponSet.h"

namespace
{
struct AbilityNames
{
	int machine = CombatNames::kindOf("MACHINE");
	int wallUpgrade = CombatNames::kindOf("WALL_UPGRADE");
	int comboHorde = CombatNames::kindOf("COMBO_HORDE");
	int banner = CombatNames::kindOf("BANNER");
	int wallSegment = CombatNames::kindOf("WALL_SEGMENT");
	int disguiser = CombatNames::kindOf("DISGUISER");
	int mineTrigger = CombatNames::kindOf("MINE_TRIGGER");
	int linkedToFlag = CombatNames::kindOf("LINKED_TO_FLAG");
	int tree = CombatNames::kindOf("TREE");
	int spawnsAreTheWeapons = CombatNames::kindOf("SPAWNS_ARE_THE_WEAPONS");
	int notInWorld = CombatNames::status("NOT_IN_WORLD");
	int contesting = CombatNames::status("CONTESTING_BUILDING");
	int ignoringStealth = CombatNames::status("IGNORING_STEALTH");
	int unselectable = CombatNames::status("UNSELECTABLE");
	int scalingWall = CombatNames::modelCondition("SCALING_WALL");
	int toggle1 = CombatNames::modelCondition("WEAPONSET_TOGGLE_1");
};

const AbilityNames &names()
{
	static const AbilityNames n;
	return n;
}

bool isKind(const Object &o, int kind)
{
	return o.isKindOf((unsigned)kind);
}

bool hasStatus(const Object &o, int status)
{
	return o.testStatus((unsigned)status);
}

// RW 0x68B58C(0) on the object's weapon set
const Weapon *currentWeaponOf(const Object &o)
{
	const ObjectWeapons *w = o.getWeapons();
	return w ? w->currentWeapon() : nullptr;
}

// Object + 0x459: bit 0, set as it is enclosed (Object::onContainedBy RW 0x6901E8 .. 0x690204: no HORDE, and its container's status mask for it has
// UNSELECTABLE), and bit 1, Object::maskObject (RW 0x68BEB1). A victim with bit 1, or with bit 0 while the attacker does not contest a building, is no target
bool isHiddenFromAttack(const Object &victim, bool attackerContests)
{
	if (victim.isMasked())
	{
		return true;
	}
	const Object *container = attackerContests || isKind(victim, CombatNames::kinds().horde) ? nullptr : victim.getContainedBy();
	const ContainModuleInterface *contain = container ? container->getContain() : nullptr;
	const ObjectStatusMaskType *mask = contain ? contain->getObjectStatusOfContainedFor(&victim) : nullptr;
	const unsigned bit = (unsigned)names().unselectable;
	return mask && (((*mask)[bit >> 5] >> (bit & 31u)) & 1u) != 0;
}

// the member that answers for a HORDE (RW 0x68D72B .. 0x68D77E): of a COMBO_HORDE the member with the longest attack range (horde slot 0x50, RW 0x86FEEC), else
// the first that is no BANNER (horde slot 0x114, RW 0x8705A6)
const Object *answeringMember(const Object &self, const HordeContain &horde)
{
	if (!isKind(self, names().comboHorde))
	{
		return horde.firstMemberNotKindOf((unsigned)names().banner);
	}
	const Object *best = nullptr;
	float bestRange = 0.0f;
	for (const Object *member : *horde.getContainedItemsList())
	{
		const ObjectWeapons *w = member->getWeapons();
		const float range = w && w->currentWeapon() ? w->currentAttackRange() : 0.0f; // RW 0x6CA8BD
		if (range > bestRange)
		{
			bestRange = range;
			best = member;
		}
	}
	return best;
}
} // namespace

CanAttackResult ObjectWeapons::ableToAttackObject(const Object &self, unsigned attackType, const Object *target, CommandSourceType source)
{
	if (!target)
	{
		return ATTACKRESULT_NOT_POSSIBLE;
	}
	const AbilityNames &n = names();
	// RW 0x68D6B9 .. 0x68D6F1: a siege machine that does not path through gates needs a way to a structure
	if (isKind(self, n.machine) && isKind(*target, CombatNames::kinds().structure))
	{
		if (AIWorld *world = self.logic().aiWorld(); world && world->mapReady())
		{
			const ObjectPathfindAdapter &unit = world->adapterFor(const_cast<Object &>(self));
			PathfindLocomotorInfo loco; // the AI's own locomotor set; without one there is no way
			if (!unit.canPathThroughGates() &&
				!(unit.getAILocomotorInfo(loco) &&
					world->pathfinder().pathToObject(unit, loco, *self.getPosition(), world->adapterFor(const_cast<Object &>(*target))))) // RW 0x6F5F65
			{
				return ATTACKRESULT_NOT_POSSIBLE;
			}
		}
	}
	if (isKind(*target, n.wallUpgrade)) // RW 0x68D6F7 .. 0x68D717
	{
		for (const std::unique_ptr<BehaviorModule> &m : target->modules())
		{
			if (const WallUpgradeUpdate *wall = dynamic_cast<const WallUpgradeUpdate *>(m.get()))
			{
				if (!wall->isWallUpgradeKind())
				{
					return ATTACKRESULT_NOT_POSSIBLE;
				}
				break;
			}
		}
	}
	const Object *attacker = &self;
	if ((attackType & ATTACK_BY_THE_HORDE_ITSELF) == 0 && isKind(self, CombatNames::kinds().horde)) // RW 0x68D719 .. 0x68D77E
	{
		const ContainModuleInterface *contain = self.getContain();
		const HordeContain *horde = dynamic_cast<const HordeContain *>(contain);
		if (!horde || (self.testModelCondition(n.scalingWall) && isKind(*target, n.wallSegment)))
		{
			return ATTACKRESULT_NOT_POSSIBLE;
		}
		attacker = answeringMember(self, *horde);
	}
	const ObjectWeapons *w = attacker ? attacker->getWeapons() : nullptr;
	return w ? w->ableToAttack(attackType, *target, source) : ATTACKRESULT_NOT_POSSIBLE;
}

CanAttackResult ObjectWeapons::ableToAttack(unsigned attackType, const Object &victim, CommandSourceType source) const
{
	const Object &self = *m_owner;
	const AbilityNames &n = names();
	const CombatNames::Kind &k = CombatNames::kinds();
	const CombatNames::Status &st = CombatNames::statuses();
	if (self.isEffectivelyDead() || victim.isEffectivelyDead() || self.isDestroyed() || victim.isDestroyed() || &victim == &self || hasStatus(victim, n.notInWorld))
	{
		return ATTACKRESULT_NOT_POSSIBLE;
	}
	const bool forced = (attackType & ATTACK_FORCED) != 0;
	const Player *const player = self.getControllingPlayer();
	const bool contesting = hasStatus(self, n.contesting);
	if (isHiddenFromAttack(victim, contesting)) // RW 0x6C91D7 .. 0x6C91F1
	{
		return ATTACKRESULT_NOT_POSSIBLE;
	}
	if (isKind(victim, k.unattackable) || hasStatus(victim, st.unattackable) || (hasStatus(victim, st.noAttackFromAI) && source == CMD_FROM_AI))
	{
		return ATTACKRESULT_NOT_POSSIBLE;
	}
	// RW 0x6C922F .. 0x6C92E8: the victim's stealth, unless the attacker ignores it, it is a forced attack on its own player's object or one on a disguised DISGUISER
	const StealthUpdate *disguise = isKind(victim, n.disguiser) ? StealthUpdate::of(victim) : nullptr;
	if (disguise && !disguise->disguiseTemplate())
	{
		disguise = nullptr;
	}
	const bool ignoresStealth = hasStatus(self, n.ignoringStealth) || (forced && (player == victim.getControllingPlayer() || disguise));
	if (!ignoresStealth && InvisibilityManager::isStealthedAndUndetected(victim, player))
	{
		if (!isKind(victim, n.disguiser))
		{
			return ATTACKRESULT_NOT_POSSIBLE;
		}
		if (disguise)
		{
			const Player *as = victim.logic().players().getNthPlayer(disguise->disguisePlayerIndex());
			if (player && as && player->getRelationship(as->getDefaultTeam()) != ENEMIES)
			{
				return ATTACKRESULT_NOT_POSSIBLE;
			}
		}
	}
	// RW 0x6C92EB .. 0x6C9352: a mine on the ground is everybody's enemy for one who can set it off: a MINE_TRIGGER with its weapon out, or a flame weapon
	bool setsOff = false;
	if (isKind(victim, k.mine) && isKind(victim, k.immobile))
	{
		const Weapon *w = currentWeapon();
		setsOff = (isKind(self, n.mineTrigger) && self.testModelCondition(n.toggle1)) || (w && w->getTemplate() && WeaponTemplateDealsDamageType(*w->getTemplate(), DAMAGE_FLAME, &self));
	}
	Relationship r = setsOff ? ENEMIES : self.getRelationship(victim);
	if (isKind(self, k.mine) && (r == ALLIES || !isKind(victim, k.structure))) // RW 0x6C9357 .. 0x6C9375
	{
		return ATTACKRESULT_NOT_POSSIBLE;
	}
	if (!isKind(victim, n.linkedToFlag) || r != NEUTRAL) // RW 0x6C937B .. 0x6C93C6: a player's order needs an enemy (or a target the map script opened)
	{
		if (isKind(victim, n.tree) && self.logic().settings().allowForestFires)
		{
			r = ENEMIES;
		}
		static constexpr std::uint8_t kScriptTargetable = 0x10; // Object + 0x457
		if (r != ENEMIES && !forced && !setsOff && source == CMD_FROM_PLAYER && (victim.scriptStatus() & kScriptTargetable) == 0)
		{
			return ATTACKRESULT_NOT_POSSIBLE;
		}
	}
	return ableToUseWeaponAgainst(attackType, &victim, victim.getPosition(), source);
}

CanAttackResult ObjectWeapons::ableToUseWeaponAgainst(unsigned attackType, const Object *victim, const Coord3D *pos, CommandSourceType source) const
{
	const Object &self = *m_owner;
	const AbilityNames &n = names();
	const CombatNames::Kind &k = CombatNames::kinds();
	const unsigned targetMask = victim ? victimAntiMask(*victim) : (unsigned)WEAPON_ANTI_GROUND;
	if (victim)
	{
		pos = victim->getPosition();
	}
	const Object *const container = self.getContainedBy();
	const ContainModuleInterface *const around = container ? container->getContain() : nullptr;
	const bool contesting = hasStatus(self, n.contesting);
	if (contesting && (attackType & ATTACK_SKIP_CONTESTING_CHECK) == 0) // RW 0x6C869E .. 0x6C86F9 (testb $0x8 at 0x6C86AB; BFME2 0x6C7960)
	{
		if (!container)
		{
			return ATTACKRESULT_INVALID_SHOT;
		}
		self.logic().noteStop("[S-325] getAbleToUseWeaponAgainstTarget: the member a contested building picks to fire (contain slot 0xDC, RW 0x6C86CA) is not ported");
	}
	unsigned setMask = 0; // WeaponSet + 0x2C: every weapon's anti mask
	for (const std::unique_ptr<Weapon> &w : m_weapons)
	{
		setMask |= w && w->getTemplate() ? (unsigned)w->getTemplate()->m_antiMask : 0u;
	}
	const bool canHit = (setMask & targetMask) != 0;
	AIUpdateInterface *const ai = m_owner->getAIUpdateInterface();
	const Locomotor *const loco = ai ? ai->curLocomotor() : nullptr;
	bool within = false, anyWithin = false, hasWeapon = false;
	for (int slot = 0; slot < WEAPONSLOT_COUNT; ++slot) // RW 0x6C8714 .. 0x6C8874
	{
		const Weapon *w = weaponInSlot(slot);
		if (!w || !w->getTemplate())
		{
			continue;
		}
		hasWeapon = true;
		const WeaponTemplate &t = *w->getTemplate();
		if (!canHit || (victim && t.m_bombardType))
		{
			continue;
		}
		Coord3D firePoint;
		if (contesting)
		{
			within = true;
		}
		else if (around && around->isGarrisonable() && !isKind(self, k.horde) && pos && around->calcBestGarrisonPosition(firePoint, *pos)) // RW 0x6C8764 .. 0x6C87C3
		{
			within = isSlotWithinAttackRangeFromPoint(slot, firePoint, victim, *pos); // RW 0x6CBFF1
		}
		else if (victim)
		{
			within = isSlotWithinAttackRange(slot, *victim, 0.0f, true); // RW 0x6CC653
		}
		else if (pos && !(around && around->isGarrisonable()))
		{
			within = isSlotWithinAttackRange(slot, *pos); // RW 0x6CC622
		}
		// RW 0x6C8804 .. 0x6C8860: what cannot turn reaches only what it already faces
		if (within && isKind(self, k.immobile) && !loco && t.m_aimDelta > 0.0f && pos)
		{
			within = !(SimMath::absD((double)emotionRelAngle(self, *pos)) > (double)t.m_aimDelta);
		}
		if (within)
		{
			anyWithin = true;
			break;
		}
	}
	// RW 0x6C8880 .. 0x6C88DC: what cannot come nearer has to reach the target from where it is
	const bool stays = isKind(self, k.immobile) || isKind(self, n.spawnsAreTheWeapons) || (container && !isKind(*container, k.horde)) ||
	                   (loco && loco->getMaxAcceleration(ai->locomotorHost()) <= 0.0f);
	if (stays && hasWeapon && !anyWithin && attackType != ATTACK_TUNNEL_NETWORK_GUARD)
	{
		return ATTACKRESULT_INVALID_SHOT;
	}
	CanAttackResult ok = within ? ATTACKRESULT_POSSIBLE : ATTACKRESULT_POSSIBLE_AFTER_MOVING;
	if (!canHit)
	{
		return ATTACKRESULT_INVALID_SHOT;
	}
	if (!victim)
	{
		return ok;
	}
	// RW 0x6C891B .. 0x6C8993: the locked weapon alone, or slots 5 .. 0: one that does something to the victim and is not kept for other kinds
	const int first = isCurWeaponLocked() ? m_curSlot : WEAPONSLOT_COUNT - 1;
	const int last = isCurWeaponLocked() ? m_curSlot : (int)PRIMARY_WEAPON;
	for (int slot = first; slot >= last; --slot)
	{
		const Weapon *w = weaponInSlot(slot);
		if (!w || !canDamage(*w, *const_cast<Object *>(victim)))
		{
			continue;
		}
		bool restricted = false, matches = false;
		for (size_t word = 0; m_set && word < m_set->m_onlyAgainst[slot].size(); ++word)
		{
			restricted = restricted || m_set->m_onlyAgainst[slot][word] != 0;
			matches = matches || (m_set->m_onlyAgainst[slot][word] & victim->getKindOf()[word]) != 0;
		}
		if (!restricted || matches)
		{
			return ok;
		}
	}
	// RW 0x6C8995 .. 0x6C89FA: its riders that may fire
	if (ContainModuleInterface *mine = self.getContain(); mine && mine->isPassengerAllowedToFire())
	{
		if (const ContainModuleInterface::ContainedItemsList *riders = mine->getContainedItemsList())
		{
			for (const Object *rider : *riders)
			{
				const ObjectWeapons *w = rider && rider->isAbleToAttack() ? rider->getWeapons() : nullptr;
				const CanAttackResult r = w ? w->ableToUseWeaponAgainst(attackType, victim, pos, source) : ATTACKRESULT_NOT_POSSIBLE;
				if (r == ATTACKRESULT_POSSIBLE || r == ATTACKRESULT_POSSIBLE_AFTER_MOVING)
				{
					return r;
				}
			}
		}
	}
	// RW 0x6C89FC .. 0x6C8A3F: its slaves
	const SpawnBehaviorInterface *slaves = SpawnBehaviorInterface::of(*m_owner);
	if (slaves && slaves->canAnySlavesUseWeaponAgainstTarget((int)attackType, victim, pos, source) == SPAWN_ATTACKRESULT_POSSIBLE)
	{
		if (isKind(self, k.immobile) && isKind(self, n.spawnsAreTheWeapons) && ok == ATTACKRESULT_POSSIBLE_AFTER_MOVING)
		{
			ok = ATTACKRESULT_POSSIBLE;
		}
		return ok;
	}
	return ATTACKRESULT_INVALID_SHOT;
}
