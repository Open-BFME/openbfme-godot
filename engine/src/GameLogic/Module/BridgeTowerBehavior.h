// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (BridgeTowerBehavior.h).
//
// BridgeTowerBehavior: one of the four corner towers of a bridge, the part of it that can be attacked. Damage and healing done to a tower go, as the same
// share of their own health, to the bridge and the other three towers; a tower that dies kills the bridge.
//
// TARGET FACTS (RotWK 2.01 / BFME2 1.06 game.dat, caveat S-001; the code is the same in both, only the addresses differ):
//   * registration mask 0x06 (DIE | DAMAGE), create RW 0x64A9B5 (BFME2 0x64ACC8), no data of its own (an empty ModuleData).
//   * constructor RW 0x85B77A (BFME2 0x858704): no bridge, tower type FROM_LEFT. setBridge RW 0x85B764 (0x8586EE).
//   * the lookup on an object RW 0x85B874 (0x85880B): only an object with KindOf BRIDGE_TOWER has one.
//   * onDamage RW 0x85B8AA (0x858841), onHealing RW 0x85BA00 (0x858997), onDie RW 0x85BAF1 (0x858A88: no DieMux test), onBodyDamageStateChange empty.
//   * xfer RW 0x85B836 (0x8587CD): version (1, 1), the BehaviorModule, the bridge's id, the tower type.

#pragma once

#include "Common/BridgeTowerType.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Module/DamageModule.h"
#include "GameLogic/Module/DieModule.h"

class ModuleFactory;
class StateHasher;

class BridgeTowerBehavior : public BehaviorModule, public DieModuleInterface, public DamageModuleInterface
{
public:
	OBFME_MODULE_XFER(BridgeTowerBehavior)
	using BehaviorModule::BehaviorModule;

	DieModuleInterface *getDie() override { return this; }
	DamageModuleInterface *getDamage() override { return this; }

	void onDamage(const DamageInfo &info) override;                ///< RW 0x85B8AA (BFME2 0x858841)
	void onHealing(const DamageInfo &info) override;               ///< RW 0x85BA00 (BFME2 0x858997)
	void onBodyDamageStateChange(const DamageInfo *, BodyDamageType, BodyDamageType) override {}
	void onDie(const DieModuleInterface::Event &event) override;   ///< RW 0x85BAF1 (BFME2 0x858A88)
	void crc(StateHasher &hasher) const override;

	void setBridge(const Object *bridge);                          ///< RW 0x85B764 (BFME2 0x8586EE)
	ObjectID getBridgeID() const { return m_bridgeID; }
	void setTowerType(BridgeTowerType type) { m_type = type; }
	BridgeTowerType towerType() const { return m_type; }

	/// RW 0x85B874 (BFME2 0x85880B): the module of an object with KindOf BRIDGE_TOWER, or null
	static BridgeTowerBehavior *of(const Object *obj);
	static void registerClass(ModuleFactory &factory);

private:
	/// the start both hooks share: the share of this tower's health (false: no bridge, or the hit already came from the bridge or a tower)
	bool shareOf(const DamageInfo &info, Object *&bridge, float &share) const;

	ObjectID m_bridgeID = INVALID_ID;
	BridgeTowerType m_type = BRIDGE_TOWER_FROM_LEFT;
};
