// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
//
// ActiveBody (ZH Include/GameLogic/Module/ActiveBody.h, Source/GameLogic/Object/Body/ActiveBody.cpp), lane LOGIC-1: the health state of an
// object. Damage handling (attemptDamage, healing, the damage states' side effects) belongs to the combat lane; this port has the data, the
// constructor and the damage state calculation.
//
// TARGET FACTS (RotWK game.dat, caveat S-001):
//   * ActiveBodyModuleData: constructor RW 0x8C373F, field table RW 0xC71D68 (21 rows, below). Defaults: MaxHealth 0, InitialHealth -1.0
//     (RW 0xBD19DC), MaxHealthDamaged 0, MaxHealthReallyDamaged 0, DodgePercent 0, the three transition / recovery times 0,
//     UseDefaultDamageSettings true, GrabDamage 200.0 and CheerRadius 200.0 (RW 0xBE4170), flags false. The createData proc is RW 0x651186,
//     the create proc RW 0x65114B (an object of 0x100 bytes built by RW 0x8C3841).
//   * ActiveBody::ActiveBody (RW 0x8C3841): the initial health (+0x1C) and the max health (+0x20) are copied from the data; the damaged
//     fraction (+0x24) is MaxHealthDamaged * (1.0 / maxHealth) and the really damaged fraction (+0x28) MaxHealthReallyDamaged * (1.0 /
//     maxHealth) (SSE: the reciprocal first, then the products); the current health (+0x18) is the max health when InitialHealth == -1.0,
//     else the initial health, and the previous health (+0x2C) the same; with UseDefaultDamageSettings a fraction of 0 takes the
//     GlobalData value (RW 0xDE4364 + 0xB4 / + 0xB8 = UnitDamagedThreshold / UnitReallyDamagedThreshold, gamedata.ini); then the damage
//     state is set from the health (RW 0x8C2A5D).
//   * the damage state (RW 0x8C1B79, a function of the current health): 0 health = RUBBLE (3); reallyDamagedFraction * maxHealth >= health =
//     REALLYDAMAGED (2); damagedFraction * maxHealth >= health = DAMAGED (1); else PRISTINE (0).
//   * which GlobalData fields +0xB4 / +0xB8 are is INFERENCE (the INI names UnitDamagedThreshold / UnitReallyDamagedThreshold; the offsets
//     are not tied to the names): stop S-149.
// Not ported: the transition times and RecoveryTime consumers, DodgePercent, the attribute modifiers, the burning death behaviour, CheerRadius: the
// fields are parsed and kept (the FX names unresolved: stop S-149); nothing acts on them yet. PORT-78 (community #401) reads the Grab* fields on
// SpecialAbilityUpdate's vendor grab (RW 0x85415C, the getters below). The damage
// creation list and the siege side damage run since lane BLDGDEBRIS-1 (see ActiveBody.cpp).

#pragma once

#include "Common/INI.h"
#include "Common/INIDataTypes.h"
#include "GameLogic/Damage.h"
#include "GameLogic/Module/BehaviorModule.h"

#include <memory>
#include <string>
#include <vector>

class ObjectCreationList;

class ArmorTemplate;
class ThingTemplate;

class ActiveBodyModuleData : public ModuleData
{
public:
	ActiveBodyModuleData() = default;

	// RW 0xC71D68, in the binary's order
	float m_maxHealth = 0.0f;
	float m_initialHealth = -1.0f;
	float m_maxHealthDamaged = 0.0f;
	float m_maxHealthReallyDamaged = 0.0f;
	unsigned m_recoveryTime = 0;
	float m_dodgePercent = 0.0f;
	unsigned m_enteringDamagedTransitionTime = 0;
	unsigned m_enteringReallyDamagedTransitionTime = 0;
	std::string m_grabObject;
	std::string m_grabFX;
	float m_grabDamage = 200.0f;
	Coord2D m_grabOffset;
	bool m_useDefaultDamageSettings = true;
	// lane BLDGDEBRIS-1: RW 0x8C3F1F (BFME2 0x4BFD83, decomp ActiveBody.cpp:2477 Rva004BFD83Parse): one 12-byte entry { ocl, rock, stage } per
	// `DamageCreationList = <OCL> [<rock>] [<side>]` row (data + 0x58). PORT-45 (community #397): the OCL is bound when the row is parsed, as RW 0x8C3F37 ->
	// RW 0x73A368 stores the list's pointer (a name the store lacks at that moment, "None" included, is NULL, which the creating loops skip; a list defined
	// after the object is not seen); the name is kept for the report; rock is TheFXTriggerNames' index (RW 0xDB2AF4: NONE / CATAPULT_ROCK / TREBUCHET_ROCK), stage
	// TheDamageSideNames' (RW 0xDB2B04: NONE / FRONT_DESTROYED / RIGHT_DESTROYED / BACK_DESTROYED / LEFT_DESTROYED); a missing token is 0
	struct DamageCreation
	{
		std::string ocl;
		std::shared_ptr<const ObjectCreationList> bound; ///< record + 0x00: the list RW 0x73A368 found at parse time (null: none)
		int rock = 0;
		int stage = 0;
	};
	std::vector<DamageCreation> m_damageCreationList;
	std::string m_healingBuffFx;
	bool m_healingBuffFxSet = false; ///< lane OWNERFIX-1: a HealingBuffFx row was read (else the GameData default, RW 0x8C373F)
	std::string m_damagedAttributeModifier;
	std::string m_reallyDamagedAttributeModifier;
	float m_cheerRadius = 200.0f;
	bool m_removeUpgradesOnDeath = false;
	bool m_burningDeathBehavior = false;
	std::string m_burningDeathFX;

	static void buildFieldParse(MultiIniFieldParse &p);
};

class ActiveBody : public BehaviorModule, public BodyModuleInterface
{
public:
	ActiveBody(Thing *thing, const ActiveBodyModuleData *data);

	BodyModuleInterface *getBody() override { return this; }
	float getHealth() const override { return m_currentHealth; }
	float getMaxHealth() const override { return m_maxHealth; }
	float getInitialHealth() const override { return m_initialHealth; }
	float getPreviousHealth() const { return m_previousHealth; }
	// lane HERO-1 (Sol review): the reference the revive scales (RW 0x8C47DE reads body interface + 0x1C = module + 0x2C; RW 0x8C1CD5 setMaxHealth stores newMax
	// there). Distinct from the previous health internalChangeHealth keeps (RW 0x8C31A5 writes interface + 0x0C); it starts at the actual initial health
	float getReviveReference() const { return m_reviveReference; }
	BodyDamageType getDamageState() const override { return calcDamageState(); }
	void applyInitialDamageState() override { updateDamageState(true); }
	// Body interface RW 0x8C1D53: apply the stored damage state even when health did not change (e.g. construction completion).
	void evaluateVisualCondition();
	void resetDamageState(int state = 0) override; // RW 0x008C1BF9 / BFME2 0x004BDAA9
	void setInitialHealth(int initialPercent) override;
	// lane SUMMON-1: RW 0x8C47DE (vt[0x58]) with its second argument 0 (the ObjectCreationList's health)
	void setInitialHealthPercent(float percent) override;
	const ActiveBodyModuleData *data() const { return m_data; }

	// ---- lane COMBAT-1: the damage pipeline (RW 0x8C3FA3; scratch/weapon1/damage.md 2.7) ----
	void attemptDamage(DamageInfo &info) override;
	void setIndestructible(bool on) override { m_indestructible = on; } // lane SCRIPT-2 (RW 0x8C3326)
	bool isIndestructible() const override { return m_indestructible; }
	void attemptHealing(DamageInfo &info) override;
	// TOP20 #21 (ActiveBody.cpp): the burning death's cap test (RW 0x8C4169 .. 0x8C41DD) and the capped hit's tail (RW 0x8C476C .. 0x8C47BD)
	bool burningDeathCaps(const Object &obj, int damageType, const Object *container, const class ContainModuleInterface *hordeHelper) const;
	void startBurningDeath(class ContainModuleInterface *hordeHelper);
	float estimateDamage(const DamageInfoInput &input) const override;
	float getDodgePercent() const override { return m_data->m_dodgePercent; }
	std::string getGrabObjectName() const override { return m_data->m_grabObject; } // RW 0x8C281E (lane BACKLOG-1)
	const std::string *getGrabFXName() const override { return &m_data->m_grabFX; } // RW 0x8C1DB4
	float getGrabDamage() const override { return m_data->m_grabDamage; } // RW 0x8C1DBB
	Coord2D getGrabOffset() const override { return m_data->m_grabOffset; } // RW 0x8C1DC2
	// lane XP-1: RW 0x8C1CD5
	void setMaxHealth(float newMax, int changeType) override;
	// RW 0x8C31A5 internalChangeHealth (Immortal overrides it, RW 0x8C4AB4)
	virtual void internalChangeHealth(float delta);
	// lane BUILD-2: RW body vslot 0xAC (RW 0x5015C6): stores the current health, nothing else (GettingBuiltBehavior::startConstruction puts the health back with it)
	void friend_setHealthRaw(float health) { m_currentHealth = health; }
	// the armour of the object's current armor set: the ArmorTemplate named by the best ArmorTemplateSet (RW 0x5D893C looks the name up per hit); null when the template has
	// no ArmorSet; an armour name the store lacks is reported once (a logic error, PLAN rule 10) and counts as no armour
	const ArmorTemplate *currentArmor() const;
	// ZH BodyModuleInterface::setDamageStateIgnoringBodyScalar: the body scalar (RW this + 4, multiplied in by body slot 0x6C): 1.0 by default
	float bodyDamageScalar() const { return m_damageScalar; }
	void setBodyDamageScalar(float s) { m_damageScalar = s; }
	// the last frame the body took a damaging hit and from whom (RW + 0xAC, the last damage record); 0xFFFFFFFF / INVALID_ID when never
	UnsignedInt lastDamageFrame() const override { return m_lastDamageFrame; }
	ObjectID lastDamager() const { return m_lastDamager; }
	UnsignedInt lastHealFrame() const override { return m_lastHealFrame; } // RW 0x5DC48C
	// lane PLAY-4: body interface vslot 0x4C (RW 0x8C3A33): the last damage record's source once per record (+ 0xB6 set by the first call, cleared by the
	// next damaging hit, RW 0x8C42FA); INVALID_ID when already taken (ZH getClearableLastAttacker + clearLastAttacker in one call). The guard machine's
	// "attacked me" condition (RW 0x949994) asks it
	ObjectID takeLastAttacker()
	{
		if (m_lastAttackerTaken)
		{
			return INVALID_ID;
		}
		m_lastAttackerTaken = true;
		return m_lastDamager;
	}
	// lane CAMP-1: the last damage record's source player mask (RW body vslot 0x40 record + 0xC, DamageInfo::m_sourcePlayerMask; TEAM_ATTACKED_BY_PLAYER RW 0x7E7361)
	std::uint32_t lastDamagerPlayerMask() const { return m_lastDamagerPlayerMask; }
	// lane FX-4: body interface slot 0x40 (RW 0x715914: the last damage record, ActiveBody + 0x40, never null) and its damage type (+ 0x10; the record's
	// constructor RW 0x66341C: 0x16 = UNDEFINED)
	bool lastDamageRecordType(int &type) const override
	{
		type = m_lastDamageType;
		return true;
	}
	bool lastDamageRecordNoEffect(bool &noEffect) const override
	{
		noEffect = m_lastDamageNoEffect;
		return true;
	}
	bool lastDamageNoEffect() const { return m_lastDamageNoEffect; }
	// lane COMBAT-2: the damage state the body last applied (RW + 0x30, written by setCorrectDamageState RW 0x8C2A5D)
	BodyDamageType appliedDamageState() const { return m_curDamageState; }
	// lane BLDGDEBRIS-1: the destroyed side stage (RW + 0x34) and the side values / flags (RW + 0xCC / + 0xDC), for tests and reports
	int sideStage() const { return m_sideStage; }
	float sideDamage(int side) const { return m_sideDamage[side]; }
	bool sideDestroyed(int side) const { return m_sideDestroyed[side]; }
	void crc(StateHasher &hasher) const override;
	OBFME_MODULE_XFER(ActiveBody) // lane SAVE-4b (OpenBFME native, S-4190)
	// lane OBJSOUND-1 (S-707): the sound attemptDamage plays for a hit that changed the damage state to `state` (RW 0x8C4436 .. 0x8C4480): DAMAGED the
	// template's SoundOnDamaged (RW 0x8C22C0, row 45), REALLY_DAMAGED its SoundOnReallyDamaged (RW 0x8C22D9, row 46), any other state none; "" = none
	static std::string damageStateSound(const ThingTemplate &tt, BodyDamageType state);
	static const char *damageStateRow(BodyDamageType state); ///< its row, null for a state without one

protected:
	// the DamageInfo attemptDamage is processing (RW passes it down to internalChangeHealth, RW 0x8C553F / 0x8C5828 read and change it); null outside a hit
	DamageInfo *currentDamageInfo() const { return m_currentInfo; }
	// RW 0x8C2A5D setCorrectDamageState (called by internalChangeHealth RW 0x8C31A5 through vslot 0x54): recompute the damage state from the health; when it changed apply what the
	// state means to the object: the model conditions DAMAGED / REALLYDAMAGED / RUBBLE and, for a STRUCTURE entering or leaving RUBBLE, the rubble effects (see ActiveBody.cpp)
	// `initial`: the first application after the object was built (no position yet: the pathfinder footprint is registered later by whoever places the object, and sees the state)
	void updateDamageState(bool initial = false);
	// lane FX-4: the damage modules hear of a damage state change (RW 0x8C4395 / 0x8C3139)
	void notifyDamageStateChange(const DamageInfo *info, BodyDamageType oldState, BodyDamageType newState);
	float m_currentHealth = 0.0f;  // RW +0x18
	float m_previousHealth = 0.0f; // the previous health of internalChangeHealth (damage accounting)
	float m_reviveReference = 0.0f; // lane HERO-1: RW module + 0x2C (see getReviveReference)

protected:
	void resetActiveBody();

private:
	class DamageHost;
	BodyDamageType calcDamageState() const;
	void doDamageFX(const DamageInfo &info); // RW 0x8C2F02 (lane FX-2; the DamageCreationList loop: lane BLDGDEBRIS-1)
	void playDamageFX(const DamageInfo &info); // its throttled DamageFX part (lane FX-2)
	// lane BLDGDEBRIS-1: RW 0x8C3E70 -> 0x8C3CB8 (BFME2 0x4BFCD4 -> 0x4BFB1C): SIEGE damage poured into the four side values, the sides facing `from` first
	void distributeSideDamage(float amount, const Coord3D &from);
	// lane BLDGDEBRIS-1: the side stage part of setCorrectDamageState (RW 0x8C2C5D .. 0x8C2EF1)
	void updateSideStage(BodyDamageType oldState, bool arg);
	// lane BLDGDEBRIS-1: create the OCL of every DamageCreationList entry that matches (RW 0x5F0126(object, 0, 0))
	void createDamageOCL(const ObjectCreationList *ocl);

	const ActiveBodyModuleData *m_data;
	float m_initialHealth = 0.0f;  // RW +0x1C
	float m_maxHealth = 0.0f;      // RW +0x20
	float m_damagedFraction = 0.0f;        // RW +0x24
	float m_reallyDamagedFraction = 0.0f;  // RW +0x28
	float m_damageScalar = 1.0f;   // RW this + 4 (the body's damage scalar)
	bool m_indestructible = false; // RW + 0xC7 (lane SCRIPT-2: the map's objectIndestructible, UNIT_AFFECT_OBJECT_PANEL_FLAGS)
	BodyDamageType m_curDamageState = BODY_PRISTINE; // RW + 0x30
	DamageInfo *m_currentInfo = nullptr;
	UnsignedInt m_lastDamageFrame = 0xFFFFFFFFu; // RW + 0xAC (RW 0x8C3841: -1 = never; BUILD-2)
	UnsignedInt m_lastHealFrame = 0xFFFFFFFFu; // RW + 0xB0 (RW 0x8C3897: -1 = never)
	ObjectID m_lastDamager = INVALID_ID;
	bool m_lastAttackerTaken = false; // RW + 0xB6 of the body interface (lane PLAY-4)
	std::uint32_t m_lastDamagerPlayerMask = 0; // lane CAMP-1: the record's + 0xC
	int m_lastDamageType = DAMAGE_UNDEFINED;   // lane FX-4: the record's + 0x10
	bool m_lastDamageNoEffect = false;         // RW 0x744203: DamageInfo + 0x78
	mutable bool m_armorReported = false;
	// lane FX-2: the damage FX throttle of RW 0x8C2F02 (+0x3C the last DamageFX type played, +0x38 the frame until which that type stays throttled). Only the
	// client output depends on them; not hashed (the event queue boundary of FXEvents.h)
	int m_lastDamageFXType = 0;           // RW + 0x3C
	UnsignedInt m_damageFXThrottleUntil = 0; // RW + 0x38
	// lane BLDGDEBRIS-1: the destroyed side (RW + 0x34: 0 none, 1..4 FRONT / RIGHT / BACK / LEFT, XferBodySideDestroyedType), the four side damage values
	// (RW + 0xCC) and their "side destroyed" flags (RW + 0xDC)
	int m_sideStage = 0;
	float m_sideDamage[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	bool m_sideDestroyed[4] = { false, false, false, false };
};

// RW vtable 0xC71FE0: health never drops below 1 (internalChangeHealth delta = max(delta, 1 - health), RW 0x8C4AB4)
class ImmortalBody : public ActiveBody
{
public:
	using ActiveBody::ActiveBody;
	void internalChangeHealth(float delta) override;
	OBFME_MODULE_XFER(ImmortalBody) // lane SAVE-4b: ActiveBody's (no state of its own)
};

// RW vtable 0xC71ED0, attemptDamage RW 0x8C49C7: a hit never takes more than health - 1 unless UNRESISTABLE
class HighlanderBody : public ActiveBody
{
public:
	using ActiveBody::ActiveBody;
	void attemptDamage(DamageInfo &info) override;
	OBFME_MODULE_XFER(HighlanderBody) // lane SAVE-4b: ActiveBody's (no state of its own)
};
