// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (Include/GameLogic/Module/FireWeaponCollide.h,
// Source/GameLogic/Object/Collide/FireWeaponCollide.cpp: the shape; every field and step below is RotWK's).
//
// FireWeaponCollide (lane FWCOLLIDE-1): a collide module that fires a weapon at whatever touches its object while the object's status allows it.
// RotWK 2.01's data declares it on no template; Edain 4.8.5.4's TarkunCampFire burns what walks into it (CollideWeapon CampFireBurning, RequiredStatus
// AFLAME).
//
// TARGET FACTS (RotWK game.dat, caveat S-001; registry golden engine/data/rotwk-201/module-registry.json: registration site RW 0x65AEA4, mask 16 (collide),
// create RW 0x650D4C, createData RW 0x6547E0, table RW 0xC70E48):
//   * data: RW 0x6547E0 allocates 0x30 bytes, constructor RW 0x65479C: the weapon template (+8) null, the two object status masks (+0xC, +0x1C, 16 bytes
//     each, RW 0xA3CF28 zero fill) empty, FireOnce (+0x2C) false. buildFieldParse RW 0x8BFA61: table RW 0xC70E48 at offset 0:
//     CollideWeapon (+8, RW 0x73AE79: TheWeaponStore's template by name, RW 0x6CC5DF, null for an unknown name or "None"), FireOnce (+0x2C, parseBool
//     RW 0x42E558), RequiredStatus (+0xC) and ForbiddenStatus (+0x1C) (RW 0x7B1E5C -> 0x7B1B4C: object status masks, the names of RW 0xD8AFF0).
//   * module: create RW 0x650D4C allocates 0x1C bytes; constructor RW 0x8BF8E3 (the collide base RW 0x8BF84B -> BehaviorModule RW 0x6530B4; vtables
//     RW 0xC70DB4 (+0), 0xC70CF8 (+0xC, the behaviour interface), 0xC70CDC (+0x10, the collide interface)): the weapon (+0x14) =
//     TheWeaponStore (RW 0xDE4A1C)->allocateNewWeapon(data + 8, slot 0) (RW 0x68B150: a Weapon of 0x60 bytes, RW 0x6CCF5D, which takes a null template
//     too, so the module always has a weapon), the weapon's owner (+8) = the object's id (+0x74), ever-fired (+0x18) = false. No load or reload here.
//     The destructor RW 0x8BF7F0 deletes the weapon (its vslot 0).
//   * onCollide RW 0x8BF96B (collide vtable slot 0, `ret 0xC`: other, location, normal; the location and the normal are never read): nothing for a null
//     other; else when shouldFireWeapon (vslot 0x30 of the primary vtable) says yes: Weapon::loadAmmoNow(object) (RW 0x6CEE0F) then
//     Weapon::fireWeapon(object, other's id, other, 0) (RW 0x6CF328 -> privateFireWeapon RW 0x6CEF6D at the victim from the object's position, the
//     ranges not ignored: a victim beyond the weapon's AttackRange is fired at and not hit, the template's range gate). The load makes the weapon
//     ready every time (RW 0x6CE8B9 with loadInstantly: the reload ends this frame), so a contact that lasts fires every frame the collide is
//     called, whatever DelayBetweenShots says.
//   * shouldFireWeapon RW 0x8BFA03: a copy of the object's status (+0x94, RW 0x6CFD47); any ForbiddenStatus bit in it (RW 0x75CDC4: testForAny) -> no;
//     the copy inverted (four dwords), any RequiredStatus bit in the inverse (some required bit missing) -> no; ever-fired (+0x18) and FireOnce
//     (data + 0x2C) both set -> no; else yes.
//   * ever-fired is never set to true: its only writers are the constructor (RW 0x8BF93D: 0) and xfer's load (RW 0x8BF9F7); onCollide (RW 0x8BF96B ..
//     0x8BF9A2) does not write it, and no other slot of the three vtables touches + 0x18: the primary RW 0xC70DB4 (13 slots) holds the deleting
//     dtor 0x8BF94F (-> 0x8BF7F0), 0x8B88B0 (-> 0x4D0EAF -> 0x63F3BF `ret`), 0x8BF845, xfer 0x8BF9A5, 0x8BF89E, 0x63F3BF (four times), 0x8851E4
//     (`ret 8`), 0x851E97 (twice, `xor eax, eax`) and shouldFireWeapon 0x8BFA03; the behaviour interface RW 0xC70CF8 holds 0x851E97 and getCollide
//     0x863BF3; the collide interface RW 0xC70CDC holds 0x8BF96B, 0x7FEAC1 and 0x9188EB (four times). (RW 0x8BF882 / 0x8BF87C belong to the
//     CollideModule base vtable RW 0xC70DE8, live only inside the base constructor / destructor.) So FireOnce never stops a shot: Zero Hour's
//     quirk is kept in RotWK.
//   * collide slot 1 wouldLikeToCollideWith RW 0x7FEAC1 (false); slots 2 .. 5 RW 0x9188EB (false).
//   * xfer RW 0x8BF9A5 (primary vslot 3): BehaviorModule's xfer (RW 0x9933FE: version (1, 1), the module base RW 0x8CD4AA), then (not a light CRC, Xfer
//     vslot 0x10) version (1, 1) (RW 0x404F15), a present flag (weapon != null, Xfer vslot 0x90), the weapon's snapshot when present (vslot 0x30), then
//     ever-fired (vslot 0x90).
//   * BFME2 1.06 cross-check (Open-BFME-2 decomp FireWeaponCollide.cpp, its rows: constructor 0x4BB79A, onCollide 0x4BB822, xfer 0x4BB85C,
//     shouldFireWeapon): the same data layout (+8, +0xC, +0x1C, +0x2C), the same module layout (+0x14, +0x18) and the same steps; both editions
//     behave alike (no edition variant).
//   * ZH (donor): the same fields, the same steps and the same never-set m_everFired.
// WHAT IS INFERENCE (OpenBFME, stop S-7591):
//   * the contacts, Enhanced mode only: the port calls onCollide from its own contact passes (AIWorld::processCollisions for the AI units, S-581 / S-780),
//     so a FireWeaponCollide object without an AI (or inside the AI pass's exclusions: IMMOBILE) meets nothing there. In Original mode they are the
//     collision manager's (CollisionManager.h, RW 0xB6D060: every registered object without INERT / NO_COLLIDE), as retail's;
//   * the weapon template is looked up by name in the constructor (RW resolves it at the parse: the same template unless a later INI replaces it);
//   * a missing template (no CollideWeapon, or a name the store lacks): RW's loadAmmoNow (RW 0x6CEE0F) first calls computeBonus RW 0x6CA7AC, which
//     reads the null template's + 0xE0 (RW 0x6CA7E8) and crashes at the first contact that passes shouldFireWeapon; the port reports a named
//     error (GameLogic::reportError) and fires nothing;
//   * an object without a WeaponSet loads and fires through an ObjectWeapons host made for it (as FireWeaponUpdate / FireWeaponWhenDamagedBehavior, S-924);
//   * the snapshot is OpenBFME native (S-4190): RW's fields (the present flag, the weapon, ever-fired) after the version, then the shot counter and the
//     own weapon host; version 1 is the pre-port UnportedBehaviorModule shell.

#pragma once

#include "Common/INI.h"
#include "GameLogic/BitFlags.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Module/CollideModule.h"

#include <memory>
#include <string>

class ModuleFactory;
class ObjectWeapons;
class StateHasher;
class Weapon;

class FireWeaponCollideModuleData : public ModuleData
{
public:
	std::string m_collideWeapon;              ///< + 0x08 (the template's name; empty: "None")
	ObjectStatusMaskType m_requiredStatus{};  ///< + 0x0C
	ObjectStatusMaskType m_forbiddenStatus{}; ///< + 0x1C
	bool m_fireOnce = false;                  ///< + 0x2C
	static void buildFieldParse(MultiIniFieldParse &p); // RW 0x8BFA61
};

class FireWeaponCollide : public BehaviorModule, public CollideModuleInterface
{
public:
	OBFME_MODULE_XFER(FireWeaponCollide)
	FireWeaponCollide(Thing *thing, const FireWeaponCollideModuleData *data); // RW 0x8BF8E3
	~FireWeaponCollide() override;
	static void registerClass(ModuleFactory &modules);

	CollideModuleInterface *getCollide() override { return this; }
	void onCollide(Object *other, const Coord3D *loc, const Coord3D *normal) override; // RW 0x8BF96B
	bool wouldLikeToCollideWith(const Object &) const override { return false; }        // collide slot 1: RW 0x7FEAC1
	void crc(StateHasher &hasher) const override;

	// RW 0x8BFA03 (primary vslot 0x30)
	bool shouldFireWeapon() const;

	// tests: the module's weapon (+ 0x14, never null), ever-fired (+ 0x18), the shots fired and the contacts refused for a missing template (OpenBFME counters)
	Weapon *collideWeapon() const { return m_collideWeapon.get(); }
	bool everFired() const { return m_everFired; }
	unsigned long long shots() const { return m_shots; }
	unsigned long long missingTemplateContacts() const { return m_missingTemplate; }
	bool hasOwnWeaponHost() const { return m_ownHost != nullptr; } ///< S-924 (tests)

private:
	void makeWeapon(); // RW 0x8BF91E .. 0x8BF937
	ObjectWeapons &weaponHost();

	const FireWeaponCollideModuleData *m_data;
	std::unique_ptr<Weapon> m_collideWeapon; ///< + 0x14
	bool m_everFired = false;                ///< + 0x18
	std::unique_ptr<ObjectWeapons> m_ownHost; ///< S-924: the weapon host of an object without a WeaponSet
	unsigned long long m_shots = 0;
	unsigned long long m_missingTemplate = 0;
};
