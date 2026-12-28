// OpenBFME. GPL-3.0.
//
// AODCrushCollide: the Army of the Dead crush-on-collide module (RohanOathbreaker1/2/3, RohanOathbreakersCavalry).
//
// TARGET FACTS (RotWK 2.01 game.dat; engine/data/rotwk-201/module-registry.json & field-tables.json):
//   * Registered as Behavior module "AODCrushCollide" (type 0, interface mask 17 / 0x11 =
//     MODULEINTERFACE_UPDATE | MODULEINTERFACE_COLLIDE, create RW 0x650dbc, createData RW 0x650df4,
//     vtable RW 0xc70f50, registration site RW 0x65af0e).
//   * Field table 0xc710a8 (16 rows): SmallFXList, SmallObjectCreationList, MediumFXList,
//     MediumObjectCreationList, LargeFXList, LargeObjectCreationList, Damage, DamageType, DeathType,
//     SpecialDamage, SpecialDamageType, SpecialDeathType, SelfDamage, SelfDamageType, SelfDeathType,
//     SpecialObject.
//   * DeadCollideSize on ThingTemplate (field-tables.json line 17012): index list SMALL (0), MEDIUM (1), LARGE (2).
//     A template without the row is SMALL (the ThingTemplate constructor, RW 0x73FFAF).
//   * onCollide RW 0x8C0201 has the same instructions as the donor's below; its horde call (slot 0x130) is HordeContainInterface::memberCollided, which
//     HordeContain ignores (RW 0x8F8014) and AODHordeContain takes (RW 0x87E894).
//   * Model conditions: 0xD7 (215) = OATH_FULLFILLED, 41 (1*32 + 9) = FIRING_A.
//
// DONOR FACTS (Open-BFME/BFME2-Rebuild: include/GameLogic/Module/AODCrushCollide{,ModuleData}.h,
//   src/unk/O004BBEDD.cpp, src/unk/G004BC0B8.cpp):
//   * ModuleData defaults (BFME2 0x004BBF89): FX/OCL pointers null, DamageType / SpecialDamageType /
//     SelfDamageType = DAMAGE_CRUSH, DeathType / SpecialDeathType / SelfDeathType = DEATH_NORMAL,
//     Damage / SpecialDamage / SelfDamage = 0.0f.
//   * onCollide (BFME2 0x004BC0B8): ignores null other, stunned other/self (PhysicsBehavior +0x5C),
//     dead self/other, OATH_FULLFILLED self, allied other, and targets without PhysicsBehavior; notifies
//     horde contain slot 76 if contained; sets m_crushing = true, model condition FIRING_A, wakes update
//     for 2 seconds (LOGICFRAMES_PER_SECOND * 2), refreshes m_crushEndFrame = frame + LOGICFRAMES_PER_SECOND * 2;
//     tests SpecialObject filter: applies SpecialDamage/Type/DeathType (plus SelfDamage to self) if matched,
//     else Damage/Type/DeathType; stores m_lastVictim = other->getID(); selects Small/Medium/Large FXList
//     and OCL by other's DeadCollideSize (0=SMALL, 1=MEDIUM, default=LARGE) and triggers them.
//   * update (BFME2 0x004BC2E6): while m_crushing, clears FIRING_A and m_crushing once m_crushEndFrame < frame
//     and returns UPDATE_SLEEP_NONE; otherwise returns UPDATE_SLEEP_FOREVER.
//   * xfer (BFME2 0x004BBF03): transfers UpdateModule, m_crushEndFrame (UnsignedInt), m_lastVictim (ObjectID),
//     and m_crushing (Bool).
//
// UNPORTED / INFERENCE:
//   * INFERENCE: native save version 2 stores UpdateModule + m_crushEndFrame + m_lastVictim + m_crushing;
//     version 1 loads pre-port saves that stored an UnportedUpdateModule shell (xferUpdateModule + legacy
//     uint32 call count).

#pragma once

#include "Common/Module.h"
#include "GameLogic/Damage.h"
#include "GameLogic/Module/CollideModule.h"
#include "GameLogic/Module/UpdateModule.h"
#include "GameLogic/ObjectFilter.h"

#include <string>

class ModuleFactory;
class MultiIniFieldParse;

class AODCrushCollideModuleData : public ModuleData
{
public:
	std::string m_smallFXList;
	std::string m_smallObjectCreationList;
	std::string m_mediumFXList;
	std::string m_mediumObjectCreationList;
	std::string m_largeFXList;
	std::string m_largeObjectCreationList;
	int m_damageType = DAMAGE_CRUSH;
	int m_deathType = DEATH_NORMAL;
	float m_damage = 0.0f;
	ObjectFilter m_specialObject;
	int m_specialDamageType = DAMAGE_CRUSH;
	int m_specialDeathType = DEATH_NORMAL;
	float m_specialDamage = 0.0f;
	int m_selfDamageType = DAMAGE_CRUSH;
	int m_selfDeathType = DEATH_NORMAL;
	float m_selfDamage = 0.0f;

	static void buildFieldParse(MultiIniFieldParse &p);
};

class AODCrushCollide : public UpdateModule, public CollideModuleInterface
{
public:
	OBFME_MODULE_XFER(AODCrushCollide)
	AODCrushCollide(Thing *thing, const AODCrushCollideModuleData *data);
	~AODCrushCollide() override = default;

	static void registerClass(ModuleFactory &modules);
	static int deadCollideSizeOf(const Object &obj); ///< template + 0x605: 0 SMALL, 1 MEDIUM, 2 LARGE; AODHordeContain asks it too

	CollideModuleInterface *getCollide() override { return this; }
	void onCollide(Object *other, const Coord3D *loc, const Coord3D *normal) override;
	bool wouldLikeToCollideWith(const Object &) const override { return false; } // RW 0xC70EF4 -> RW 0x7FEAC1
	UpdateSleepTime update() override;
	void crc(StateHasher &hasher) const override;

	const AODCrushCollideModuleData *crushData() const { return m_data; }
	UnsignedInt crushEndFrame() const { return m_crushEndFrame; }
	ObjectID lastVictim() const { return m_lastVictim; }
	bool isCrushing() const { return m_crushing; }

private:
	const AODCrushCollideModuleData *m_data = nullptr;
	UnsignedInt m_crushEndFrame = 0;  ///< BFME2 +0x24
	ObjectID m_lastVictim = INVALID_ID; ///< BFME2 +0x28
	bool m_crushing = false;          ///< BFME2 +0x2C
};
