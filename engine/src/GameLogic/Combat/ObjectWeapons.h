// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
//
// ObjectWeapons (lane COMBAT-1): the live weapon set of an object (ZH GameLogic/WeaponSet.h WeaponSet, the Weapon instances of the chosen WeaponTemplateSet) and the
// FiringTracker of the object, over WEAPON-1's pure weapon code (Weapon / WeaponState / FiringTracker). It owns the hosts those functions ask (WeaponHost,
// WeaponRangeHost, FiringTrackerHost) and the deliverer that turns a shot into damage (GameLogic/Combat/WeaponDelivery.h).
//
// TARGET FACTS (RotWK game.dat, caveat S-001; the derivations are in workspace/rebuild/specs/weapons-and-damage.md and scratch/weapon1/timing.md):
//   * WeaponSet::updateWeaponSet RW 0x6C99E2: the template set is the best match for the object's weapon set flags (RW 0x73D89F / 0x73D917, FindWeaponTemplateSet), a
//     fresh Weapon per slot (owner id set), then reloadAmmo, or loadAmmoNow when the template says InstantLoadClipOnActivate (RW 0x6CEE89 restore: a saved record is
//     restored only when BOTH sets have ShareWeaponReloadTime);
//   * Object::preFireCurrentWeapon RW 0x69213E (the weapon's preFire only when frame + 1 >= whenWeCanFireAgain, the FIRING_OR_PREATTACK model conditions cleared
//     first), fireCurrentWeapon RW 0x69200A / 0x6920AD (privateFire, FiringTracker::shotFired, the LockWhenUsing lock), updateWeaponStatusConditions RW 0x68E197 (the
//     per slot model conditions of the weapon status);
//   * the weapon lock: RW 0x6C97F9 / 0x6C98E6 (type 2 permanent sets, type 1 temporary does not override 2; WEAPONLOCK_x model conditions).
// DONOR: ZH WeaponSet.cpp chooseBestWeaponForTarget (the choice by damage or range, readiness before criteria, PreferredAgainst) and getAbleToUseWeaponAgainstTarget.
//
// WHAT IS INFERENCE / NOT PORTED (stop S-320, docs/STOPS.md): see WeaponDelivery.h and the stop lines below; in short the weapon bonus attribute modifiers, the
// drawable's barrel count, the garrison scale, the box distance and the pitch test (RW 0x68F430, 0xAD2620) are not available and answer as the code says.

#pragma once

#include "GameLogic/AI/AICommandSink.h"
#include "GameLogic/Combat/WeaponDelivery.h"
#include "GameLogic/ObjectTypes.h"
#include "GameLogic/WeaponSet.h"
#include "GameLogic/WeaponState.h"

#include <array>
#include <memory>
#include <vector>

class Object;
class StateHasher;
class Xfer;
class WeaponTemplateSet;

// RotWK's WeaponChoiceCriteria (the names WeaponNames.cpp lists for DefaultWeaponChoiceCritera, + 5 = the template set's default, RW 0x6C8A57)
enum WeaponChoiceCriteria
{
	PREFER_MOST_DAMAGE = 0,
	PREFER_LONGEST_RANGE = 1,
	PREFER_GRAB_OVER_DAMAGE = 2,
	PREFER_LEAST_MOVEMENT = 3,
	SELECT_AT_RANDOM = 4,
	PREFER_TEMPLATE_DEFAULT = 5
};

// ZH WeaponLockType
enum WeaponLockType
{
	NOT_LOCKED = 0,
	LOCKED_TEMPORARILY = 1,
	LOCKED_PERMANENTLY = 2
};

// RW 0x73D89F: the best WeaponTemplateSet for the weapon set flags (the most set conditions met, then the fewest unmet), null when the template has none
const WeaponTemplateSet *FindWeaponTemplateSet(const std::vector<WeaponTemplateSet> &sets, const WeaponSetFlags &flags);

// lane ANIM-1: RW 0xC16958, the model condition a WeaponSetFlags bit mirrors (Object::setWeaponSetFlag RW 0x691059); -1 for none or a bit beyond the table
int WeaponSetModelCondition(int weaponSetBit);

// lane PLAY-4 r1: stop S-3806, noted when a melee reach test (RW 0x6ED843) meets a SIEGE_TOWER target outside the footprint boxes
const char *meleeReachStopLine();

// The answers of RW 0x68D6A6 / 0x6C9147 / 0x6C8652 (Combat/AttackAbility.cpp)
enum CanAttackResult
{
	ATTACKRESULT_NOT_POSSIBLE = 0,
	ATTACKRESULT_INVALID_SHOT = 1,
	ATTACKRESULT_POSSIBLE_AFTER_MOVING = 2,
	ATTACKRESULT_POSSIBLE = 3
};

// the bits of their attack type (a new target: 0)
enum AttackTypeBits : unsigned
{
	ATTACK_NEW_TARGET = 0,
	ATTACK_FORCED = 1,
	ATTACK_CONTINUED = 2,             // RW 0xC29DBC / 0xC29DD4 / 0xC29E04 / 0x8DD243; BFME2 0xC1375C / 0xC1378C / 0xC137B0 / 0x8D8F49 (ZH _ATTACK_CONTINUED)
	ATTACK_TUNNEL_NETWORK_GUARD = 4,  // RW 0x94CBA7 (ZH _ATTACK_TUNNELNETWORK_GUARD)
	ATTACK_SKIP_CONTESTING_CHECK = 8, // RW 0x6C86AB / BFME2 0x6C7960: testb $0x8 skips the CONTESTING_BUILDING container check
	ATTACK_BY_THE_HORDE_ITSELF = 0x10 // RW 0x68D719 / BFME2 0x68D0C4: testb $0x10 (ActionManager::bfmeGetCanAttackContained)
};

class ObjectWeapons
{
public:
	explicit ObjectWeapons(Object &owner); ///< no weapon yet
	void initWeapons();                    ///< the owner's weapon set and crush weapons are made (Object::initObject, RW 0x693E0D .. 0x693E79)
	static std::unique_ptr<ObjectWeapons> makeStandalone(Object &owner); ///< for a module that fires on its own: made with its weapons
	~ObjectWeapons();
	ObjectWeapons(const ObjectWeapons &) = delete;
	ObjectWeapons &operator=(const ObjectWeapons &) = delete;

	Object &owner() const { return *m_owner; }

	// ---- the set -------------------------------------------------------------------------------------------------------------------
	// the object's WeaponSet conditions (WeaponSetFlags, RW Object + 0x3xx; ZH Object::m_weaponSetFlags): a change re-selects the set
	const WeaponSetFlags &weaponSetFlags() const { return m_flags; }
	void setWeaponSetFlag(int bit, bool on);
	// lane UPGRADE-1: RW 0x68DECA / 0x6911B7 Object::setWeaponSetFlags / clearWeaponSetFlags: every bit of the mask, then ONE weapon set update (RW 0x6C99E2)
	void setWeaponSetFlags(const WeaponSetFlags &mask, bool on);
	// RW 0x6C99E2
	void updateWeaponSet();
	const WeaponTemplateSet *templateSet() const { return m_set; }

	// ---- the weapons ---------------------------------------------------------------------------------------------------------------
	Weapon *weaponInSlot(int slot) const { return slot >= 0 && slot < WEAPONSLOT_COUNT ? m_weapons[(size_t)slot].get() : nullptr; }
	Weapon *currentWeapon(int *slot = nullptr) const
	{
		if (slot)
		{
			*slot = m_curSlot;
		}
		return weaponInSlot(m_curSlot);
	}
	int curSlot() const { return m_curSlot; }
	bool hasAnyWeapon() const;
	bool hasAnyDamageWeapon() const;
	// ZH WeaponSet::isOutOfAmmo: every weapon is out of ammo (and none reloads)
	bool isOutOfAmmo() const;
	bool isCurWeaponLocked() const { return m_lockType != NOT_LOCKED; }
	// RW 0x6C97F9 / 0x6C98E6
	bool setWeaponLock(int slot, WeaponLockType type);
	// lane ARCHER-1 r2: RW 0x69121A Object::setWeaponLock(slot, type): the object's contain first forwards the lock (contain slot 0x168; OpenContain's RW 0x8656D6,
	// HordeContain's too: RW 0x69121A on every contained object, contain list order, through slot 0x110), then SWITCHED_WEAPONS (status 0x51) = (type is
	// LOCKED_PERMANENTLY and slot is not PRIMARY) (RW 0x62684D), then the object's own set (RW 0x6C97F9). Its result; false without an ObjectWeapons
	static bool setObjectWeaponLock(Object &obj, int slot, WeaponLockType type);
	void releaseWeaponLock(WeaponLockType type);
	// RW 0x68DF11 Object::releaseWeaponLock(type), the twin of setObjectWeaponLock: a destroyed object (Object + 0x94 bit 0) returns at
	// once (RW 0x68DF14); the object's contain (+ 0x258) first releases the passengers through contain slot 0x16C (OpenContain's RW 0x86570B with the callback
	// RW 0x8656C5: Object::releaseWeaponLock on every contained object, contain list order, through slot 0x110), then the object's own set (RW 0x6C98E6).
	// The same helper as open PR #371 (AIGroup's group release), name, signature and body identical so the second to land keeps one copy
	static void releaseObjectWeaponLock(Object &obj, WeaponLockType type);
	// RW 0x6C80E5 (reloadAmmo on every weapon of the set, instantly when `now`)
	void reloadAllAmmo(bool now);
	// lane FLY-1: RW 0x6CEE4C (Weapon::reloadAmmo) on the current weapon (RW 0x68B58C(0)); nothing without one
	void reloadCurrentWeaponAmmo();

	// ---- choosing ------------------------------------------------------------------------------------------------------------------
	// RotWK WeaponSet::chooseBestWeaponForTarget (RW 0x6C8A4E, lane DECOMP-1): sets the current slot; false when no weapon can be used against the victim
	bool chooseBestWeaponForTarget(const Object *victim, WeaponChoiceCriteria criteria, CommandSourceType source);
	// ZH Weapon::estimateWeaponDamage: what one shot of `weapon` does to the victim after its armour (the first damage nugget, the projectile's warhead included); 0 = none
	float estimateWeaponDamage(const Weapon &weapon, const Object &victim) const;
	// RW 0x6CDBF3 Weapon::canDamage(owner, victim): the weapon has a template, is not out of ammo with AutoReloadsClip, and one of its nuggets applies (RW 0x6CB779)
	bool canDamage(const Weapon &weapon, Object &victim) const;
	static const char *choiceStopLine(); // S-1582
	// ZH WeaponSet::getVictimAntiMask: the WEAPON_ANTI_* class of a target (ground infantry / vehicle, structure, airborne, ...)
	static unsigned victimAntiMask(const Object &victim);
	// ZH Object::getAbleToAttackSpecificObject, the part that does not depend on the AI: the victim can be shot at by SOME weapon of this set
	bool canAttackObject(const Object &victim, CommandSourceType source, bool forced) const;
	// RW 0x68D6A6 Object::getAbleToAttackSpecificObject: a HORDE answers through one of its members
	static CanAttackResult ableToAttackObject(const Object &self, unsigned attackType, const Object *target, CommandSourceType source);
	// RW 0x660CA4, the filter "possible to attack" (vtable 0xC0F368): possible, or possible after moving
	static bool possibleToAttack(const Object &self, unsigned attackType, const Object *target, CommandSourceType source)
	{
		return ableToAttackObject(self, attackType, target, source) >= ATTACKRESULT_POSSIBLE_AFTER_MOVING;
	}
	// RW 0x6C9147 WeaponSet::getAbleToAttackSpecificObject
	CanAttackResult ableToAttack(unsigned attackType, const Object &victim, CommandSourceType source) const;
	// RW 0x6C8652 WeaponSet::getAbleToUseWeaponAgainstTarget (RW 0x68B5FA): `pos` without a victim
	CanAttackResult ableToUseWeaponAgainst(unsigned attackType, const Object *victim, const Coord3D *pos, CommandSourceType source) const;

	// ---- range ---------------------------------------------------------------------------------------------------------------------
	// RW 0x6CC653: Weapon::isWithinAttackRange(source, victim, extra, checkMinRange) for the current weapon; the AI passes extra 0 and checkMin true
	bool isWithinAttackRange(const Object &victim, float extra = 0.0f, bool checkMin = true) const;
	bool isWithinAttackRange(const Coord3D &pos) const;
	// lane GARRISON-2: RW 0x6CC653 for the weapon in `slot` (TurretAI::isAnyWeaponInRangeOf, RW 0x8DC626)
	bool isSlotWithinAttackRange(int slot, const Object &victim, float extra = 0.0f, bool checkMin = true) const;
	bool isSlotWithinAttackRange(int slot, const Coord3D &pos) const; // RW 0x6CC622
	// RW 0x6CBFF1 for the weapon in `slot`: from `firePoint` (a garrison point) at the victim, or at the point without one
	bool isSlotWithinAttackRangeFromPoint(int slot, const Coord3D &firePoint, const Object *victim, const Coord3D &targetPos) const;
	// isWithinAttackRange with the current weapon's bonus computed by the caller (currentWeaponBonus): the bonus is the attacker's alone, so a loop over many
	// victims computes it once (performance, the same answers and the same melee reach left in the range host). False without a current weapon
	bool currentWeaponBonus(WeaponBonus &out) const;
	bool isWithinAttackRangeWithBonus(const Object &victim, const WeaponBonus &bonus) const;
	// lane PHYS-1: RW 0x6CC07C(source, sourcePos, victim, victimPos, extra, checkMin) for the current weapon with the source standing at `sourcePos` (findAttackPath's
	// candidate cells); `victim` may be null (a position target)
	bool isWithinAttackRangeFrom(const Coord3D &sourcePos, const Object *victim, const Coord3D &victimPos, float extra, bool checkMin) const;
	// lane PHYS-1: RW 0x6CC07C with the victim object placed at `victimPos` (RW 0x6F37B3's test from the unit to a candidate point)
	bool isWithinAttackRangeFromTo(const Coord3D &sourcePos, const Object &victim, const Coord3D &victimPos, float extra, bool checkMin) const;
	// RW 0x6CCA2C .. 0x6CCAA1: the distance and range tests of fireWeaponTemplate's gate for template `t` with `bonus` (true: the shot is delivered)
	bool deliveryRangeAllows(const WeaponTemplate &t, const WeaponBonus &bonus, const Object *victim, const Coord3D &victimPos) const;
	// RW 0x6CA974: getAttackDistance(source, victim): the reach of the current weapon plus both bounding spheres (the approach asks it)
	float attackDistance(const Object &victim) const;
	// lane ATTACKPATH-1: RW 0x6CA974 with all three branches: a victim object (the reach plus both bounding spheres), else a position (the reach at its height),
	// else neither; 0 without a current weapon
	float attackDistanceTo(const Object *victim, const Coord3D *position) const;
	// lane PHYS-1: RW 0x6CA8BD(source, 0): the current weapon's attack range (0 without a weapon)
	float currentAttackRange() const;
	// lane ARCHER-1: RW 0x6CA935(source): the current weapon's attack range with no target (the scale applied twice, WeaponGetAttackRangeNoTarget); 0 without one
	float currentAttackRangeNoTarget() const;
	// RW 0x6CA935(source) on `weapon` (one of this object's): its attack range with no target for another source object, the bonus and the
	// range host taken from that source as RW 0x6ED8AB's call does (ObjectWeapons.cpp); 0 for a weapon without a template
	float attackRangeNoTargetFor(const Weapon &weapon, const Object &source) const;
	// RW 0x6CA83B
	bool isTooClose(const Object &victim) const;
	// the weapon's AcceptableAimDelta (radians) of the current weapon
	float aimDelta() const;

	// ---- firing --------------------------------------------------------------------------------------------------------------------
	// RW 0x69213E: starts the pre-attack of the current weapon (no-op when the weapon has none or is not due)
	void preFireCurrentWeapon(const Object *victim, const Coord3D *pos);
	// lane FX-3: the target record RW 0x69213E writes before its weapon test (Object +0x3A8 .. +0x3B0 the victim's position or the given position, +0x3B4
	// the victim's id or 0; zeroed by the Object constructor, RW 0x699BB6). Read by the client, the draw scripts' CurDrawableIsCurrentTargetKindof
	// (RW 0x73667D) and CurDrawableGetCurrentTargetBearing (RW 0x734A75), and in the logic by AimWeaponBehavior (RW 0x85E38F) only, whose crc hashes the position.
	const Coord3D &drawTargetPosition() const { return m_drawTargetPos; }
	ObjectID drawTargetID() const { return m_drawTargetID; }
	// RW 0x69200A (victim) / 0x6920AD (position): fires the current weapon; true when the clip emptied and reloaded at once
	bool fireCurrentWeapon(Object *victim, const Coord3D *pos);
	// lane HORDE-2: the object's CrushWeapon / CrushRevengeWeapon (RW Object + 0x3B8 / + 0x3BC, made in initObject RW 0x693E19-0x693E79: allocateNewWeapon RW 0x68B150 slot 0,
	// owner id, loadAmmoNow RW 0x6CEE0F); null when the template names none or the name is not in the WeaponStore (RW stores null silently)
	Weapon *crushWeapon() const { return m_crushWeapon.get(); }
	Weapon *crushRevengeWeapon() const { return m_crushRevengeWeapon.get(); }
	// RW 0x6CF328 Weapon::fireWeapon(source, victim): privateFireWeapon at an object, no lock, no tracker
	void fireExtraWeapon(Weapon &w, Object &victim);
	void forceFireExtraWeapon(Weapon &w, Object &victim); // RW 0x006CF407
	// lane SPELL-2 / HERO-1: RW 0x6CF3D2 Weapon::forceFireWeapon(source, pos): privateFireWeapon at a position (ZH: no victim, ranges ignored), no lock, no tracker
	void fireExtraWeaponAt(Weapon &w, const Coord3D &pos);
	// lane HERO-1: a weapon of its own (WeaponFireSpecialAbilityUpdate RW 0x895E1A: RW 0x68B150(template, slot 0), owner 0, RW 0x6CEE0F loadAmmoNow)
	std::unique_ptr<Weapon> makeExtraWeapon(const WeaponTemplate *t);
	// lane DECOMP-1: RW 0x6CF530 WeaponStore::createAndFireTempWeapon(template, source, position) (BFME2 decomp WeaponStoreCreateAndFireTempWeapon.cpp, tier A):
	// a new PRIMARY Weapon (RW 0x68AA81) owned by the source, loadAmmoNow (RW 0x6CE1AC), its leech-range deadline (+ 0x50) = frame + 1, then Weapon::fireWeapon
	// (source, position) (RW 0x6CE6E8 -> privateFireWeapon RW 0x6CEF6D: the full fire path, FX, rolls, projectiles), then deleted. RW 0x6CF590 (the decomp's
	// rva002CE964) is the same at a victim (RW 0x6CE6C5). A source without an ObjectWeapons fires through a temporary one (the weapon host of the shot: its
	// bonus conditions and attribute modifiers are the source's). No template or no source: nothing (RW dereferences the source: no retail caller passes null)
	static void createAndFireTempWeapon(const WeaponTemplate *t, Object *source, const Coord3D &pos);
	static void createAndFireTempWeaponAt(const WeaponTemplate *t, Object *source, Object &victim);
	// lane HERO-1: RW 0x6CDCE7 on an extra weapon (0 = READY_TO_FIRE); FireWeaponUpdate's too (lane SPELL-2)
	int extraWeaponStatus(Weapon &w);
	// lane SPELL-2: an extra weapon's immediate load (RW 0x6CEE0F)
	void loadExtraWeapon(Weapon &w) { w.loadAmmoNow(host()); }
	// lane MODS-3: an extra weapon's reload (RW 0x6CEE4C Weapon::reloadAmmo; FireWeaponWhenDamagedBehavior's constructor RW 0x885A6F)
	void reloadExtraWeapon(Weapon &w) { w.reloadAmmo(host()); }
	// lane MODS-3: RW 0x6CF3AE (source, victim): privateFireWeapon RW 0x6CEF6D at the victim with argument 6 (ignore the ranges) = 1 and argument 7 (a projectile
	// detonation, RW 0x6CB7BD: the nuggets delivered at the victim at once) = 1; no lock, no tracker (Edain Unchained's FireAtAttacker shot)
	void fireExtraWeaponDetonationAt(Weapon &w, Object &victim);
	// lane HERO-1: RW 0x691014 Object::hasWeaponSetFor(bit): the template has a weapon set naming the condition (RW 0x73F6B9; INFERENCE: any set with the bit)
	bool hasWeaponSetFor(int bit) const;
	// the status of the current weapon (RW 0x6CD142), WEAPON_OUT_OF_AMMO when there is none
	int currentStatus() const;
	// lane PLAY-2: RW 0x6CD142 (Weapon::computeStatus, no write-back) of one weapon of this set
	int weaponStatus(const Weapon &w) { return w.getStatus(host()); }
	// lane ATKRESET-1: RW 0x6CDCE7 (Weapon::getStatus with the write-back to + 0x10) of one weapon of this set
	int weaponStatusWriteBack(Weapon &w) { return w.getStatusWriteBack(host()); }
	// lane FACT-A: the status of the weapon in `slot` (RW 0x6CD142; the control bar's FIRE_WEAPON availability, RW 0x942733 case 0x17), WEAPON_OUT_OF_AMMO when none
	int slotStatus(int slot) const;
	// lane ANIM-1, RW 0x4BEE31 .. 0x4BEE91 (the draw's UseWeaponTiming, W3DScriptedModelDraw::apply): the current weapon's cycle in logic frames, the number
	// an animation's natural length is divided by. RELOADING_CLIP: whenWeCanFireAgain - the timer start (RW 0x6CA241); otherwise the pre-attack delay
	// (RW 0x6CDD10 with no victim and no position) plus FiringDuration (RW 0x6CAA78, template + 0x144). False without a current weapon (RW 0x68B58C(0) null:
	// the speed factor is left alone). Read-only: the client asks it when the drawable's flags are flushed.
	bool drawWeaponTimingFrames(int &frames) const;

	// ---- every frame ---------------------------------------------------------------------------------------------------------------
	// RW 0x68E197: the per slot weapon status model conditions (the WeaponStatusHelper calls it every frame, PHASE_FINAL; lane PROJ-2); and the FiringTracker (RW 0x8E30DD)
	void updateWeaponStatusConditions();
	// lane PERF-WS: its two halves. compute reads the object alone (its statuses, its weapons' timers and ammo) into `cond`, one per slot (-1: no
	// weapon); the scheduler runs it on the logic job pool for every WeaponStatusHelper of the final list before the pass. apply writes the
	// slots whose condition changed (the model conditions: ordered client events), in the pass, in list order. update is compute then apply
	void computeWeaponStatusConditions(std::array<int, WEAPONSLOT_COUNT> &cond);
	void applyWeaponStatusConditions(const std::array<int, WEAPONSLOT_COUNT> &cond);
	bool weaponStatusConditionsChange(const std::array<int, WEAPONSLOT_COUNT> &cond) const; ///< lane UBER-MT: applyWeaponStatusConditions would do something
	// RW 0x69036C Object::setFiringConditionForCurrentWeapon (lane PROJ-2): the current slot's FIRING conditions (RW 0x6C83FD(slot, 1), the slot's other weapon
	// conditions cleared, RW 0x6C84C9) set at once, without touching the cached condition of RW 0x68E197; the fire state calls it right before the shot
	void setFiringConditionForCurrentWeapon();
	// the sleep the FiringTracker asks for (RW 0x3FFFFFFF when nothing is pending)
	std::uint32_t updateFiringTracker(); // the FiringTrackerHelper's update (RW 0x8E30DD)
	// lane FIRINGTRACKER-1: true when the tracker's update ran in `frame` (the final pass: GameLogic::runModules recomputes a pooled WeaponStatusHelper entry)
	bool firingTrackerRanOn(std::uint32_t frame) const { return m_trackerRanFrame == frame; }
	FiringTracker &firingTracker() { return m_tracker; }
	// lane HUD-4: RW 0x8E302A on the object's FiringTracker (Object + 0x248) with this set as its host
	void resetFiringTracker(bool hard);
	const FiringTracker &firingTracker() const { return m_tracker; }

	// ---- the projectile hook (PROJ-1) and the report -------------------------------------------------------------------------------
	// the shots whose delivery PROJ-1 owns, counted by the stand-in
	struct Stats
	{
		unsigned long long shotsFired = 0;
		unsigned long long shotsAtVictim = 0;
		unsigned long long projectilesLaunched = 0; ///< shots whose weapon has a ProjectileNugget (the projectile hook)
		unsigned long long unportedNuggets = 0;     ///< nuggets the delivery does not execute (FX, OCL, meta impact ...)
		unsigned long long shotsOutOfRange = 0;     ///< shots RW 0x6CC915's range gate dropped (spent, nothing delivered)
	};
	const Stats &stats() const { return m_stats; }
	Stats &statsMutable() { return m_stats; }

	// the OpenBFME state hash: the set flags, the slot, the lock and every weapon's timing state, the tracker
	void crc(StateHasher &hasher) const;
	void xfer(Xfer &x); // lane SAVE-4b (OpenBFME native, S-4190)

private:
	void applySlotCondition(int slot, int cond);
	class Host;
	class RangeHost;
	class TrackerHost;
	struct BonusRange
	{
		float range = 0.0f;
	};
	BonusRange bonusRangeOf(const Weapon &w, const Object &victim) const;
	void rebuildWeapons(const WeaponTemplateSet *set);
	void clearSlotConditions();
	WeaponHost &host();
	WeaponRangeHost &rangeHost();
	static void fireTempWeapon(const WeaponTemplate *t, Object *source, const WeaponShotTarget &target); // lane DECOMP-1
	RangeSubject subjectOf(const Object &obj) const;

	Object *m_owner;
	WeaponSetFlags m_flags{};
	const WeaponTemplateSet *m_set = nullptr;
	std::array<std::unique_ptr<Weapon>, WEAPONSLOT_COUNT> m_weapons;
	std::unique_ptr<Weapon> m_crushWeapon;         ///< RW Object + 0x3B8 (HORDE-2)
	std::unique_ptr<Weapon> m_crushRevengeWeapon;  ///< RW Object + 0x3BC (HORDE-2)
	void makeCrushWeapons();
	int m_curSlot = PRIMARY_WEAPON;
	Coord3D m_drawTargetPos{ 0.0f, 0.0f, 0.0f }; ///< RW Object +0x3A8 (lane FX-3)
	ObjectID m_drawTargetID = INVALID_ID;        ///< RW Object +0x3B4
	WeaponLockType m_lockType = NOT_LOCKED;
	int m_lockedSlot = PRIMARY_WEAPON;
	std::array<int, WEAPONSLOT_COUNT> m_slotCondition{}; ///< the last status condition applied per slot (RW 0x68E197)
	FiringTracker m_tracker;
	std::uint32_t m_trackerRanFrame = 0xFFFFFFFFu; ///< the frame of the tracker's last update (not state: only compared with the frame being run)
	Stats m_stats;
	std::unique_ptr<Host> m_host;
	std::unique_ptr<RangeHost> m_rangeHost;
	std::unique_ptr<TrackerHost> m_trackerHost;
	friend class ObjectWeaponDelivery;
};
