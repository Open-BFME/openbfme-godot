// OpenBFME unit tests (lane FWCOLLIDE-1): FireWeaponCollide (data RW 0x65479C / table RW 0xC70E48, constructor RW 0x8BF8E3, onCollide RW 0x8BF96B,
// shouldFireWeapon RW 0x8BFA03, xfer RW 0x8BF9A5). The synthetic cases need no retail files; the retail case SKIPs when ROTWK_INSTALL / BFME2_INSTALL
// are unset. GPL-3.0.

#include "doctest.h"

#include "CombatTestUtil.h"
#include "RetailTestMount.h"

#include "Common/SimulationProfile.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Module/FireWeaponCollide.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/RetailObjectWorld.h"
#include "GameLogic/Weapon.h"
#include "GameLogic/WeaponState.h"

#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace combattest;

namespace
{
const char kFwcData[] =
	"Armor FwcNoArmor\n  Armor = DEFAULT 100%\nEnd\n"
	"Weapon FwcBurn\n  AttackRange = 50\n  DelayBetweenShots = 1000\n"
	"  DamageNugget\n    Damage = 7\n    Radius = 0.0\n    DelayTime = 0\n    DamageType = MAGIC\n    DeathType = NORMAL\n  End\nEnd\n";

// a burning camp fire as Edain 4.8.5.4's TarkunCampFire declares it (an AI, a WeaponSet, the collide module), with the given module fields
std::string fire(const std::string &name, const std::string &fields, bool weaponSet = true)
{
	return "Object " + name + "\n  KindOf = STRUCTURE SELECTABLE\n  ArmorSet\n    Conditions = None\n    Armor = FwcNoArmor\n  End\n" +
		(weaponSet ? "  WeaponSet\n    Conditions = None\n    Weapon = PRIMARY FwcBurn\n  End\n" : "") +
		"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 1000\n  End\n"
		"  Behavior = AIUpdateInterface ModuleTag_AI\n  End\n"
		"  Behavior = FireWeaponCollide ModuleTag_03\n" + fields + "  End\n"
		"  Geometry = CYLINDER\n  GeometryMajorRadius = 12\n  GeometryMinorRadius = 12\n  GeometryHeight = 19.2\nEnd\n";
}

// CombatTestUtil's Dummy without armor
const char kVictim[] =
	"Object FwcVictim\n  KindOf = INFANTRY SELECTABLE\n"
	"  Geometry = CYLINDER\n  GeometryMajorRadius = 8\n  GeometryMinorRadius = 8\n  GeometryHeight = 20\n"
	"  ArmorSet\n    Conditions = None\n    Armor = FwcNoArmor\n  End\n"
	"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n  End\n"
	"  Behavior = PhysicsBehavior ModuleTag_Physics\n  End\n"
	"  Behavior = DestroyDie ModuleTag_Destroy\n  End\n"
	"  LocomotorSet\n    Locomotor = WalkerLoco\n    Condition = SET_NORMAL\n    Speed = 55\n  End\nEnd\n";

const std::string kRequired = "    CollideWeapon = FwcBurn\n    RequiredStatus = AFLAME USER_DEFINED_2\n    ForbiddenStatus = SOLD BURNED\n";

struct FwcWorld : CombatWorld
{
	explicit FwcWorld(const std::string &objects)
	{
		// FireWeaponCollide is bound by LogicModules::registerAll (MoveWorld)
		std::string err = w.load(kFwcData, INI_LOAD_OVERWRITE, "fwcweapon.ini");
		REQUIRE_MESSAGE(err.empty(), err);
		err = w.load(std::string(kVictim) + objects, INI_LOAD_OVERWRITE, "fwc.ini");
		REQUIRE_MESSAGE(err.empty(), err);
		combat().setAutoAcquireEnabled(false); // only the collide module shoots
	}
};

FireWeaponCollide *fwcOf(Object *o)
{
	for (const auto &m : o->modules())
	{
		if (FireWeaponCollide *x = dynamic_cast<FireWeaponCollide *>(m.get()))
		{
			return x;
		}
	}
	return nullptr;
}

const FireWeaponCollideModuleData *fwcData(const ThingTemplate *t)
{
	for (const ThingTemplate::Nugget &n : t->getFinalOverride()->behaviorModules().nuggets())
	{
		if (const auto *d = dynamic_cast<const FireWeaponCollideModuleData *>(n.data.get()))
		{
			return d;
		}
	}
	return nullptr;
}

unsigned statusBit(const char *name)
{
	for (unsigned i = 0; TheObjectStatusNames[i]; ++i)
	{
		if (std::strcmp(TheObjectStatusNames[i], name) == 0)
		{
			return i;
		}
	}
	FAIL("no object status " << name);
	return 0;
}

ObjectStatusMaskType maskOf(std::initializer_list<const char *> names)
{
	ObjectStatusMaskType m{};
	for (const char *n : names)
	{
		BitFlagsSet(m, statusBit(n));
	}
	return m;
}
} // namespace

// RW 0x65479C / table RW 0xC70E48: the defaults (no weapon, empty masks, FireOnce false) and the four fields (RW 0x73AE79, 0x42E558, 0x7B1E5C twice)
TEST_CASE("fire weapon collide: the data is RW 0xC70E48 (CollideWeapon, FireOnce, RequiredStatus, ForbiddenStatus) over RW 0x65479C's defaults")
{
	FwcWorld f(fire("FwcDefaults", "") + fire("FwcParsed", kRequired + "    FireOnce = Yes\n") + fire("FwcNone", "    CollideWeapon = None\n"));
	const FireWeaponCollideModuleData *d0 = fwcData(f.w.get("FwcDefaults"));
	REQUIRE(d0);
	CHECK(d0->m_collideWeapon.empty());
	CHECK(d0->m_fireOnce == false);
	CHECK(d0->m_requiredStatus == ObjectStatusMaskType{});
	CHECK(d0->m_forbiddenStatus == ObjectStatusMaskType{});
	const FireWeaponCollideModuleData *d1 = fwcData(f.w.get("FwcParsed"));
	REQUIRE(d1);
	CHECK(d1->m_collideWeapon == "FwcBurn");
	CHECK(d1->m_fireOnce == true);
	CHECK(d1->m_requiredStatus == maskOf({ "AFLAME", "USER_DEFINED_2" }));
	CHECK(d1->m_forbiddenStatus == maskOf({ "SOLD", "BURNED" }));
	CHECK(fwcData(f.w.get("FwcNone"))->m_collideWeapon.empty());

	// RW 0x8BF8E3: the module always has a weapon (a null template too), owned by its object, not loaded
	Object *p = f.unit("FwcParsed", 'B', 400, 300);
	FireWeaponCollide *fw = fwcOf(p);
	REQUIRE(fw);
	REQUIRE(fw->collideWeapon());
	REQUIRE(fw->collideWeapon()->getTemplate());
	CHECK(fw->collideWeapon()->getTemplate()->getName() == "FwcBurn");
	CHECK(fw->collideWeapon()->getOwnerID() == p->getID());
	CHECK(fw->everFired() == false);
	CHECK(fw->wouldLikeToCollideWith(*p) == false); // collide slot 1: RW 0x7FEAC1
	FireWeaponCollide *none = fwcOf(f.unit("FwcDefaults", 'B', 600, 300));
	REQUIRE(none);
	REQUIRE(none->collideWeapon());
	CHECK(none->collideWeapon()->getTemplate() == nullptr);
}

// RW 0x8BF96B / 0x8BFA03: no other -> nothing; every RequiredStatus bit needed, any ForbiddenStatus bit refuses; the weapon is loaded at every contact
// (RW 0x6CEE0F), so each call fires (DelayBetweenShots does not hold it), and the damage reaches `other`
TEST_CASE("fire weapon collide: it fires at the other object only with every required and no forbidden status, at every contact")
{
	FwcWorld f(fire("FwcFire", kRequired));
	Object *p = f.unit("FwcFire", 'B', 400, 300);
	Object *v = f.unit("FwcVictim", 'A', 440, 300); // in FwcBurn's range (50), not touching (12 + 8 < 40): only the direct calls reach it
	f.frames(2);
	FireWeaponCollide *fw = fwcOf(p);
	REQUIRE(fw);
	const unsigned aflame = statusBit("AFLAME"), user2 = statusBit("USER_DEFINED_2"), sold = statusBit("SOLD"), burned = statusBit("BURNED");

	fw->onCollide(nullptr, nullptr, nullptr);
	CHECK(fw->shots() == 0);
	CHECK(fw->shouldFireWeapon() == false); // no status
	fw->onCollide(v, nullptr, nullptr);
	CHECK(fw->shots() == 0);
	CHECK(f.health(v) == 100.0f);

	p->setStatus(aflame, true); // one of the two required bits
	CHECK(fw->shouldFireWeapon() == false);
	fw->onCollide(v, nullptr, nullptr);
	CHECK(fw->shots() == 0);
	CHECK(f.health(v) == 100.0f);

	p->setStatus(user2, true); // both
	CHECK(fw->shouldFireWeapon() == true);
	fw->onCollide(nullptr, nullptr, nullptr); // still nothing for a null other (RW 0x8BF970)
	CHECK(fw->shots() == 0);
	fw->onCollide(v, nullptr, nullptr);
	CHECK(fw->shots() == 1);
	CHECK(f.health(v) == 93.0f); // FwcBurn: 7
	fw->onCollide(v, nullptr, nullptr); // the same frame: loadAmmoNow made it ready again
	CHECK(fw->shots() == 2);
	CHECK(f.health(v) == 86.0f);
	CHECK(fw->everFired() == false); // RW never sets + 0x18

	p->setStatus(burned, true); // a forbidden bit
	CHECK(fw->shouldFireWeapon() == false);
	fw->onCollide(v, nullptr, nullptr);
	CHECK(fw->shots() == 2);
	p->setStatus(burned, false);
	p->setStatus(sold, true); // the other forbidden bit
	fw->onCollide(v, nullptr, nullptr);
	CHECK(fw->shots() == 2);
	CHECK(f.health(v) == 86.0f);
	p->setStatus(sold, false);
	fw->onCollide(v, nullptr, nullptr);
	CHECK(fw->shots() == 3);
	CHECK(f.health(v) == 79.0f);

	// RW 0x6CF328 does not ignore the ranges (privateFireWeapon's argument 6 = 0): a victim beyond AttackRange 50 is fired at and not hit
	Object *far = f.unit("FwcVictim", 'A', 600, 300);
	fw->onCollide(far, nullptr, nullptr);
	CHECK(fw->shots() == 4);
	CHECK(f.health(far) == 100.0f);

	// the fire notes the stop
	bool noted = false;
	for (const std::string &line : f.logic->report().stops)
	{
		noted = noted || line.rfind("[S-7591] FireWeaponCollide", 0) == 0;
	}
	CHECK(noted);
}

// RW 0x8BFA4D: FireOnce refuses only once ever-fired is set, and RotWK never sets it (RW 0x8BF96B writes no + 0x18): FireOnce fires at every contact,
// as without it (Zero Hour's quirk, kept in RotWK)
TEST_CASE("fire weapon collide: FireOnce does not stop the weapon because RotWK never sets ever-fired")
{
	FwcWorld f(fire("FwcOnce", "    CollideWeapon = FwcBurn\n    FireOnce = Yes\n"));
	Object *p = f.unit("FwcOnce", 'B', 400, 300);
	Object *v = f.unit("FwcVictim", 'A', 440, 300); // in range, not touching
	f.frames(2);
	FireWeaponCollide *fw = fwcOf(p);
	REQUIRE(fw);
	for (int i = 0; i < 3; ++i)
	{
		fw->onCollide(v, nullptr, nullptr);
		f.frames(1);
	}
	CHECK(fw->shots() == 3);
	CHECK(fw->everFired() == false);
	CHECK(fw->shouldFireWeapon() == true);
	CHECK(f.health(v) == 79.0f);
}

// RW 0x6CA7E8 (computeBonus, the first call of loadAmmoNow RW 0x6CEE0F): without a template retail crashes at the first contact that passes shouldFireWeapon; the port names the error and fires nothing
TEST_CASE("fire weapon collide: a missing CollideWeapon is a named error at the contact, not a shot")
{
	FwcWorld f(fire("FwcNoWeapon", "") + fire("FwcUnknown", "    CollideWeapon = FwcNoSuchWeapon\n"));
	Object *v = f.unit("FwcVictim", 'A', 440, 300); // in range, not touching
	for (const char *name : { "FwcNoWeapon", "FwcUnknown" })
	{
		Object *p = f.unit(name, 'B', 400, 300);
		FireWeaponCollide *fw = fwcOf(p);
		REQUIRE(fw);
		fw->onCollide(v, nullptr, nullptr);
		CHECK(fw->shots() == 0);
		CHECK(fw->missingTemplateContacts() == 1);
	}
	CHECK(f.health(v) == 100.0f);
	int errors = 0;
	for (const std::string &e : f.logic->report().errors)
	{
		errors += e.rfind("FireWeaponCollide of FwcNoWeapon: CollideWeapon names no weapon (unset or None)", 0) == 0;
		errors += e.rfind("FireWeaponCollide of FwcUnknown: CollideWeapon 'FwcNoSuchWeapon' is not a weapon", 0) == 0;
	}
	CHECK(errors == 2);
}

// S-924: an object without a WeaponSet loads and fires through a weapon host of its own
TEST_CASE("fire weapon collide: an object without a WeaponSet fires through its own weapon host")
{
	FwcWorld f(fire("FwcBare", "    CollideWeapon = FwcBurn\n", false));
	Object *p = f.unit("FwcBare", 'B', 400, 300);
	Object *v = f.unit("FwcVictim", 'A', 440, 300); // in range, not touching
	REQUIRE(p->getWeapons() == nullptr);
	FireWeaponCollide *fw = fwcOf(p);
	REQUIRE(fw);
	fw->onCollide(v, nullptr, nullptr);
	CHECK(fw->shots() == 1);
	CHECK(f.health(v) == 93.0f);
}

// RW 0x8BF9A5's fields: the weapon and ever-fired round-trip mid-state; a crafted ever-fired byte loads and FireOnce then refuses (RW 0x8BFA4D);
// version 1 (the pre-port UnportedBehaviorModule shell) loads and resets; a newer version and a truncated snapshot are refused
TEST_CASE("fire weapon collide: the snapshot round-trips mid-state, ever-fired included; version 1 is the unported shell")
{
	FwcWorld f(fire("FwcOnce", "    CollideWeapon = FwcBurn\n    FireOnce = Yes\n"));
	Object *p = f.unit("FwcOnce", 'B', 400, 300);
	Object *v = f.unit("FwcVictim", 'A', 440, 300); // in range, not touching
	f.frames(2);
	FireWeaponCollide *fw = fwcOf(p);
	REQUIRE(fw);
	fw->onCollide(v, nullptr, nullptr);
	fw->onCollide(v, nullptr, nullptr);
	REQUIRE(fw->shots() == 2);

	StateHasher before;
	fw->crc(before);
	XferSave saved;
	fw->xfer(saved);
	fw->onCollide(v, nullptr, nullptr);
	StateHasher afterShot; // the shot is in the hash (the weapon's state and the shot counter)
	fw->crc(afterShot);
	CHECK(afterShot.value() != before.value());
	f.frames(3);
	CHECK(fw->shots() == 3);
	{
		XferLoad load(saved.data());
		fw->xfer(load);
	}
	StateHasher after;
	fw->crc(after);
	CHECK(after.value() == before.value());
	CHECK(fw->shots() == 2);

	// the layout's tail: ever-fired, the two counters (8 bytes each), the own-host flag (this object has a WeaponSet: no host follows)
	std::vector<std::uint8_t> bytes = saved.data();
	REQUIRE(bytes.size() > 18); // tolerance: a guard before indexing the tail (the weapon snapshot's length is Weapon::xfer's); the tail bytes are checked exactly below
	CHECK(bytes[0] == 2);                // the version
	CHECK(bytes[bytes.size() - 18] == 0); // ever-fired
	CHECK(bytes[bytes.size() - 1] == 0);  // no own host
	bytes[bytes.size() - 18] = 1;
	{
		XferLoad load(bytes);
		fw->xfer(load);
	}
	CHECK(fw->everFired() == true);
	StateHasher fired; // ever-fired is in the hash: the same snapshot but that byte
	fw->crc(fired);
	CHECK(fired.value() != before.value());
	CHECK(fw->shouldFireWeapon() == false); // FireOnce with ever-fired (RW 0x8BFA4D / 0x8BFA52)
	fw->onCollide(v, nullptr, nullptr);
	CHECK(fw->shots() == 2);
	XferSave resaved;
	fw->xfer(resaved);
	CHECK(resaved.data() == bytes);

	// version 1: the UnportedBehaviorModule shell's snapshot (BehaviorModule's only) loads and resets the module to its constructor's state
	UnportedBehaviorModule shell(p, fwcData(f.w.get("FwcOnce")), 16);
	XferSave shellSaved;
	shell.xfer(shellSaved);
	REQUIRE(shellSaved.data()[0] == 1);
	{
		std::vector<std::uint8_t> absent = saved.data();
		const size_t flag = shellSaved.data().size(); // the version byte, then BehaviorModule's block (the shell's bytes after its version byte)
		REQUIRE(absent.size() > flag); // tolerance: a guard before indexing; the flag's value is checked exactly
		CHECK(absent[flag] == 1);
		absent[flag] = 0;
		XferLoad la(absent);
		CHECK_THROWS_AS(fw->xfer(la), XferException); // the native snapshot always writes the weapon (retail's load would skip the block)
		XferLoad back(saved.data());
		fw->xfer(back);
	}
	{
		XferLoad load(shellSaved.data());
		fw->xfer(load);
	}
	CHECK(fw->everFired() == false);
	CHECK(fw->shots() == 0);
	REQUIRE(fw->collideWeapon());
	CHECK(fw->collideWeapon()->getTemplate()->getName() == "FwcBurn");
	CHECK(fw->collideWeapon()->getOwnerID() == p->getID());
	fw->onCollide(v, nullptr, nullptr);
	CHECK(fw->shots() == 1);

	std::vector<std::uint8_t> newer = saved.data();
	newer[0] = 3;
	XferLoad ln(newer);
	CHECK_THROWS_AS(fw->xfer(ln), XferException);
	std::vector<std::uint8_t> truncated = saved.data();
	truncated.pop_back();
	XferLoad lt(truncated);
	CHECK_THROWS_AS(fw->xfer(lt), XferException);
}

// the contact path: the CollisionManager meets the overlapping fire and unit and calls the module (Original mode, CombatWorld's); not burning: the pair is
// met and nothing fires
TEST_CASE("fire weapon collide: a unit standing in a burning fire is hit every frame of the contact")
{
	for (const bool burning : { false, true })
	{
		FwcWorld f(fire("FwcCampFire", "    CollideWeapon = FwcBurn\n    RequiredStatus = AFLAME\n"));
		Object *p = f.unit("FwcCampFire", 'B', 400, 300);
		Object *v = f.unit("FwcVictim", 'A', 410, 300); // radii 12 + 8 > 10: the circles overlap
		FireWeaponCollide *fw = fwcOf(p);
		REQUIRE(fw);
		if (burning)
		{
			p->setStatus(statusBit("AFLAME"), true);
		}
		f.frames(1);
		CHECK(f.ai->collisionPairsLastFrame() == 1);
		CHECK(fw->shots() == (burning ? 1u : 0u));
		CHECK(f.health(v) == (burning ? 93.0f : 100.0f));
		f.frames(2);
		CHECK(fw->shots() == (burning ? 3u : 0u));
		CHECK(f.health(v) == (burning ? 79.0f : 100.0f));
	}
}

// S-924 and the snapshot: an object without a WeaponSet keeps the weapon host made at its first shot; the host is saved after the own-host flag and a
// load into a module that has none makes one
TEST_CASE("fire weapon collide: the own weapon host of an object without a WeaponSet round-trips in the snapshot")
{
	FwcWorld f(fire("FwcBare", "    CollideWeapon = FwcBurn\n", false));
	Object *p = f.unit("FwcBare", 'B', 400, 300);
	Object *q = f.unit("FwcBare", 'B', 400, 500);
	Object *v = f.unit("FwcVictim", 'A', 440, 300); // in range of p, not touching
	f.frames(2);
	FireWeaponCollide *fw = fwcOf(p);
	FireWeaponCollide *fresh = fwcOf(q);
	REQUIRE(fw);
	REQUIRE(fresh);
	CHECK(fw->hasOwnWeaponHost() == false);
	fw->onCollide(v, nullptr, nullptr);
	CHECK(fw->hasOwnWeaponHost() == true);
	CHECK(fw->shots() == 1);

	StateHasher before;
	fw->crc(before);
	XferSave saved;
	fw->xfer(saved);
	XferSave freshSaved; // the same module without a host: its snapshot ends with the own-host flag 0
	fresh->xfer(freshSaved);
	CHECK(freshSaved.data().back() == 0);
	CHECK(saved.data().size() != freshSaved.data().size()); // the host block follows the flag

	f.frames(6); // FwcBurn reloads (DelayBetweenShots 1000 = 5 frames): a later state to load over
	fw->onCollide(v, nullptr, nullptr);
	CHECK(fw->shots() == 2);
	{
		XferLoad load(saved.data());
		fw->xfer(load);
	}
	StateHasher after;
	fw->crc(after);
	CHECK(after.value() == before.value());
	CHECK(fw->shots() == 1);
	CHECK(fw->hasOwnWeaponHost() == true);

	CHECK(fresh->hasOwnWeaponHost() == false);
	{
		XferLoad load(saved.data());
		fresh->xfer(load);
	}
	CHECK(fresh->hasOwnWeaponHost() == true);
	CHECK(fresh->shots() == 1);
	XferSave resaved; // the loaded host saves the same bytes
	fresh->xfer(resaved);
	CHECK(resaved.data() == saved.data());
}

// RW 0x68E31F registers every object without INERT / NO_COLLIDE with the collision manager, with or without an AI, and RW 0xB6D730 leaves out only the pairs of
// two IMMOBILE objects: a fire without an AI, or an IMMOBILE one, hits who stands in it at every contact. The Enhanced mode keeps the port's own passes, in
// which neither is in a pair (S-7591 / S-780)
TEST_CASE("fire weapon collide: a fire without an AI or with IMMOBILE hits who stands in it, and meets nothing in Enhanced mode's own pass (S-7591)")
{
	const std::string withAi = fire("FwcImmobile", "    CollideWeapon = FwcBurn\n");
	std::string immobile = withAi;
	immobile.replace(immobile.find("KindOf = STRUCTURE SELECTABLE"), std::strlen("KindOf = STRUCTURE SELECTABLE"), "KindOf = STRUCTURE SELECTABLE IMMOBILE");
	std::string noAi = fire("FwcNoAi", "    CollideWeapon = FwcBurn\n");
	noAi.erase(noAi.find("  Behavior = AIUpdateInterface ModuleTag_AI\n  End\n"), std::strlen("  Behavior = AIUpdateInterface ModuleTag_AI\n  End\n"));
	for (const bool uber : { false, true })
	for (const char *name : { "FwcImmobile", "FwcNoAi" })
	{
		CAPTURE(uber);
		CAPTURE(std::string(name));
		FwcWorld f(immobile + noAi);
		if (uber)
		{
			f.logic->setSimulationProfile(SimulationProfile::Uber);
		}
		Object *p = f.unit(name, 'B', 400, 300);
		Object *v = f.unit("FwcVictim", 'A', 410, 300); // overlapping
		FireWeaponCollide *fw = fwcOf(p);
		REQUIRE(fw);
		CHECK((p->getAIUpdateInterface() != nullptr) == (std::string(name) == "FwcImmobile"));
		f.frames(3);
		CHECK(f.ai->collisionPairsLastFrame() == (uber ? 0u : 1u));
		CHECK(fw->shots() == (uber ? 0u : 3u));
		CHECK(f.health(v) == (uber ? 100.0f : 79.0f)); // FwcBurn: 7 a hit
	}
}

// lane UBER-2B: FireWeaponCollide does not describe its tests to ObjectCollide::pairIsInert (pairFactsKnown false), so the Uber filter never skips its
// pairs: the same hits as the Faithful pass
TEST_CASE("fire weapon collide: under the Uber profile the contact pair is not skipped")
{
	FwcWorld f(fire("FwcCampFire", "    CollideWeapon = FwcBurn\n    RequiredStatus = AFLAME\n"));
	f.logic->setSimulationProfile(SimulationProfile::Uber);
	Object *p = f.unit("FwcCampFire", 'B', 400, 300);
	Object *v = f.unit("FwcVictim", 'A', 410, 300);
	FireWeaponCollide *fw = fwcOf(p);
	REQUIRE(fw);
	CHECK(fw->pairFactsKnown() == false);
	p->setStatus(statusBit("AFLAME"), true);
	f.frames(3);
	CHECK(f.ai->collisionPairsLastFrame() == 1);
	CHECK(f.ai->collisionPairsSkippedLastFrame() == 0);
	CHECK(fw->shots() == 3);
	CHECK(f.health(v) == 79.0f);
}

// RW 0x8BF96B asks shouldFireWeapon before loadAmmoNow: a missing weapon is met (retail: the crash) only by a contact that passes the status test
TEST_CASE("fire weapon collide: a missing CollideWeapon is reported only for a contact that passes shouldFireWeapon")
{
	FwcWorld f(fire("FwcNoWeaponGated", "    RequiredStatus = AFLAME\n"));
	Object *p = f.unit("FwcNoWeaponGated", 'B', 400, 300);
	Object *v = f.unit("FwcVictim", 'A', 440, 300);
	FireWeaponCollide *fw = fwcOf(p);
	REQUIRE(fw);
	auto errorLines = [&] {
		int n = 0;
		for (const std::string &e : f.logic->report().errors)
		{
			n += e.rfind("FireWeaponCollide of FwcNoWeaponGated:", 0) == 0;
		}
		return n;
	};
	fw->onCollide(v, nullptr, nullptr);
	CHECK(fw->missingTemplateContacts() == 0);
	CHECK(errorLines() == 0);
	p->setStatus(statusBit("AFLAME"), true);
	fw->onCollide(v, nullptr, nullptr);
	CHECK(fw->missingTemplateContacts() == 1);
	CHECK(errorLines() == 1);
}

// RW 0x8BF937 / 0x8BF99A: the weapon's owner is the fire object, so the victim's last damager is the fire; RW 0x8BF96B tests no relationship, so an ally
// standing in the fire is burnt too
TEST_CASE("fire weapon collide: the damage comes from the fire object, and an ally is hit as well")
{
	FwcWorld f(fire("FwcFire", "    CollideWeapon = FwcBurn\n"));
	Object *p = f.unit("FwcFire", 'B', 400, 300);
	Object *enemy = f.unit("FwcVictim", 'A', 440, 300);
	Object *ally = f.unit("FwcVictim", 'B', 360, 300); // the fire's own side
	FireWeaponCollide *fw = fwcOf(p);
	REQUIRE(fw);
	REQUIRE(p->getRelationship(*ally) == ALLIES);
	fw->onCollide(enemy, nullptr, nullptr);
	fw->onCollide(ally, nullptr, nullptr);
	CHECK(fw->shots() == 2);
	CHECK(f.health(enemy) == 93.0f);
	CHECK(f.health(ally) == 93.0f);
	const ActiveBody *body = dynamic_cast<const ActiveBody *>(enemy->getBodyModule());
	REQUIRE(body);
	CHECK(body->lastDamager() == p->getID());
	const ActiveBody *allyBody = dynamic_cast<const ActiveBody *>(ally->getBodyModule());
	REQUIRE(allyBody);
	CHECK(allyBody->lastDamager() == p->getID());
}

// ---- retail data ---------------------------------------------------------------------------------------------------------------------------------------
// RotWK 2.01's data declares the module on no template (the class is in the registry, RW 0x65AEA4); Edain 4.8.5.4 declares it once (TarkunCampFire)
TEST_CASE("fire weapon collide retail: no 2.01 template uses the module")
{
	retailtest::Mount *mount = retailtest::pureMount();
	if (!mount || !mount->fs)
	{
		MESSAGE("SKIP: ROTWK_INSTALL / BFME2_INSTALL not set (retail FireWeaponCollide test)");
		return;
	}
	RetailObjectWorld world(*mount->fs);
	std::string error;
	REQUIRE_MESSAGE(world.load(&error), error);
	auto contextScope = world.enterContext();
	int uses = 0;
	for (const ThingTemplate *t : world.things().templates())
	{
		for (const auto &m : t->moduleList())
		{
			uses += m.first == "FireWeaponCollide";
		}
	}
	CHECK(uses == 0);
}
