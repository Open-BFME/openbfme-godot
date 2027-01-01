// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (BridgeBehavior.h).
//
// BridgeBehavior: the bridge object. It shares its damage and healing with its four towers, plays the effects of its roads.ini Bridge block when it gets worse
// or is repaired, takes its towers with it when it dies and then plays its own timed death effects, and puts up and takes down the repair scaffolding.
//
// TARGET FACTS (RotWK 2.01 / BFME2 1.06 game.dat, caveat S-001; the code is the same in both, only the addresses differ):
//   * registration mask 0x07 (UPDATE | DIE | DAMAGE), create RW 0x64A8ED (BFME2 0x64AC00), createData RW 0x64A928 (0x64AC3B).
//   * field table RW 0xC57338 (BFME2 0xC40B20), read by buildFieldParse RW 0x85B2DA (0x858268); the data's constructor RW 0x85B063 (0x857FF1):
//     LateralScaffoldSpeed / VerticalScaffoldSpeed (parseVelocityReal RW 0x73A4B6, 1.0 world unit a frame each), BridgeDieFX (RW 0x85B11B / 0x8580A9) and
//     BridgeDieOCL (RW 0x85B1C5 / 0x858153), one entry a row: FX:<name> or OCL:<name>, Delay:<msec>, then optionally Bone:<name> (RW 0x8597FF / 0x85679B).
//   * onDamage RW 0x85A256 (0x8571FB), onHealing RW 0x85A30C (0x8572B1), onBodyDamageStateChange RW 0x859C83 (0x856C1F), onDie RW 0x85B26F (0x8581FD: no
//     DieMux), update RW 0x859EF1 (0x856E8D: SLEEP_NONE), destructor RW 0x85A16E (0x857113: the towers are destroyed with it), onDelete RW 0x859AA2 (0x856A3E).
//   * getRandomSurfacePosition RW 0x859621 (0x8565BD): three logic draws, BridgeBehavior.cpp lines 502, 511 and 525. doAreaEffects RW 0x8598C1 (0x85685D):
//     NumFXPerType times, a place for the FXList and one for the OCL.
//   * createScaffolding RW 0x85A7A9 (0x857737), setScaffoldData RW 0x859950 (0x8568EC), removeScaffolding RW 0x85A399 (0x85733E), isScaffoldInMotion
//     RW 0x85A42F (0x8573D4).
//   * xfer RW 0x85AEE4 (0x857E72): the UpdateModule, version, the four tower ids, scaffolding present, the scaffold ids, the death frame, effects resolved.
// DIFFERENCES: retail keeps the effect lists it looked up (RW 0x859AAD) and a load does not look them up again, so a loaded bridge that had played an effect
// plays none after. The names come from the Bridge block each time here, so a loaded game goes on like the one that was saved.
// NOT PORTED: the pathfinder's bridge layer, which scaffolding closes and opens (RW 0x6E8676) and by which onDie finds who stands on the bridge and kills
// them (RW 0x85A5E9 / BFME2 0x857577): S-161. The radar's terrain refresh is the client's. No ported unit calls for scaffolding yet: the workers' bridge
// repair (S-7223).

#pragma once

#include "Common/BridgeTowerType.h"
#include "Common/INI.h"
#include "GameLogic/Module/DamageModule.h"
#include "GameLogic/Module/DieModule.h"
#include "GameLogic/Module/UpdateModule.h"

#include <list>
#include <string>
#include <vector>

class ModuleFactory;
class StateHasher;
struct LogicBridge;
struct RoadType;

class BridgeBehaviorModuleData : public ModuleData
{
public:
	struct TimedEffect
	{
		std::string name;     ///< the FXList or ObjectCreationList; empty for None
		unsigned delay = 0;   ///< frames after the death
		std::string boneName; ///< empty: anywhere on the bridge
	};
	float m_lateralScaffoldSpeed = 1.0f;
	float m_verticalScaffoldSpeed = 1.0f;
	std::vector<TimedEffect> m_dieFX;
	std::vector<TimedEffect> m_dieOCL;
	static void buildFieldParse(MultiIniFieldParse &p);
};

class BridgeBehavior : public UpdateModule, public DieModuleInterface, public DamageModuleInterface
{
public:
	OBFME_MODULE_XFER(BridgeBehavior)
	BridgeBehavior(Thing *thing, const BridgeBehaviorModuleData *data);

	DieModuleInterface *getDie() override { return this; }
	DamageModuleInterface *getDamage() override { return this; }
	void onDelete() override { m_scaffoldIDs.clear(); }
	UpdateSleepTime update() override;
	void onDamage(const DamageInfo &info) override;
	void onHealing(const DamageInfo &info) override;
	void onBodyDamageStateChange(const DamageInfo *info, BodyDamageType oldState, BodyDamageType newState) override;
	void onDie(const DieModuleInterface::Event &event) override;
	void crc(StateHasher &hasher) const override;

	void setTower(BridgeTowerType type, const Object *tower); ///< RW 0x8595E3 (BFME2 0x85657F)
	ObjectID getTowerID(BridgeTowerType type) const;          ///< RW 0x859609 (BFME2 0x8565A5)
	void createScaffolding();
	void removeScaffolding();
	bool isScaffoldInMotion() const;
	bool isScaffoldPresent() const { return m_scaffoldPresent; }
	const std::list<ObjectID> &scaffoldIDs() const { return m_scaffoldIDs; }
	UnsignedInt deathFrame() const { return m_deathFrame; }
	/// the destructor's work (RW 0x85A16E), done when the object leaves the game (GameLogic::processDestroyList)
	void destroyTowersOnDelete();

	/// RW 0x8595BA (BFME2 0x856556): the module of an object, or null
	static BridgeBehavior *of(const Object *obj);
	static void registerClass(ModuleFactory &factory);

private:
	LogicBridge *findBridge() const; ///< the terrain's bridge at the object's position
	Coord3D randomSurfacePosition(const RoadType &type, const LogicBridge &bridge);
	void doAreaEffects(const RoadType &type, const LogicBridge &bridge, const std::string &ocl, const std::string &fx);
	Coord3D effectPosition(const BridgeBehaviorModuleData::TimedEffect &effect, const RoadType *type, const LogicBridge *bridge);
	void playFX(const char *site, const std::string &fx, const Coord3D &pos);
	bool setScaffoldData(Object &obj, float angle, float sunkenHeight, const Coord3D &riseTo, const Coord3D &build, const Coord3D &bridgeCenter);

	const BridgeBehaviorModuleData *m_data;
	ObjectID m_towerID[BRIDGE_MAX_TOWERS] = { INVALID_ID, INVALID_ID, INVALID_ID, INVALID_ID };
	bool m_fxResolved = false; ///< the bridge and its Bridge block were found once
	bool m_scaffoldPresent = false;
	std::list<ObjectID> m_scaffoldIDs;
	UnsignedInt m_deathFrame = 0;
};
