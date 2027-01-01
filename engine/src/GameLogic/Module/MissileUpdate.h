// OpenBFME. GPL-3.0.
// MissileUpdate adds the timed ignition / fuel phases to BezierProjectileBehavior.
// Missile fields: RW 0xC69EC0 / BFME2 0xC53470 (after BezierProjectileBehavior's tables).

#pragma once

#include "GameLogic/Module/ProjectileModules.h"

#include <string>

class ModuleFactory;

class MissileUpdateModuleData : public BezierProjectileBehaviorModuleData
{
public:
	UnsignedInt m_fuelLifetime = 0;
	UnsignedInt m_ignitionDelay = 0;
	float m_distanceToTravelBeforeTurning = 0.0f;
	float m_distanceToTargetBeforeDiving = 0.0f;
	std::string m_ignitionFX;
	bool m_detonateOnNoFuel = false;
	UnsignedInt m_garrisonHitKillCount = 0;
	KindOfMaskType m_garrisonHitKillRequiredKindOf{};
	KindOfMaskType m_garrisonHitKillForbiddenKindOf{};
	std::string m_garrisonHitKillFX;
	std::string m_exhaustTemplate;
	static void buildFieldParse(MultiIniFieldParse &p);
};

class MissileUpdate : public BezierProjectileBehavior
{
public:
	OBFME_MODULE_XFER(MissileUpdate)
	MissileUpdate(Thing *thing, const MissileUpdateModuleData *data);
	static void registerClass(ModuleFactory &modules);

	void onDelete() override;
	UpdateSleepTime update() override;
	void projectileLaunchAtObjectOrPosition(const Object *victim, const Coord3D *victimPos, Object *launcher, int wslot, int barrel,
		const WeaponTemplate *weapon, const WeaponTemplate *warhead) override;
	bool projectileIsArmed() const override { return m_isArmed; }
	ObjectID projectileGetLauncherID() const override { return m_launcherID; }
	bool projectileHandleCollision(Object *other) override;
	void projectileFireAtObjectOrPosition(const Object *victim, const Coord3D *victimPos);
	void detonate();
	void crc(StateHasher &hasher) const override;

	bool trackingTarget() const { return m_isTrackingTarget; }
	UnsignedInt fuelExpirationFrame() const { return m_fuelExpirationFrame; }
	int state() const { return m_state; }
	static std::string stopLine();
	static std::string bridgeStopLine();

private:
	enum State
	{
		PRELAUNCH,
		LAUNCH,
		IGNITION,
		ATTACK_NOTURN,
		ATTACK,
		DEAD,
		KILL,
		KILL_SELF
	};

	void switchToState(State state);
	void airborneTargetGone();
	void attackState();
	void killState();

	const MissileUpdateModuleData *m_data;
	ObjectID m_launcherID = INVALID_ID;
	ObjectID m_targetID = INVALID_ID;
	Coord3D m_originalTargetPos{ 0.0f, 0.0f, 0.0f };
	Coord3D m_discardedSnapshotPosition{ 0.0f, 0.0f, 0.0f };
	Coord3D m_previousPosition{ 0.0f, 0.0f, 0.0f };
	UnsignedInt m_stateTimestamp = 0;
	UnsignedInt m_fuelExpirationFrame = 0;
	float m_noTurnDistanceLeft = 0.0f;
	unsigned m_extraBonusFlags = 0;
	State m_state = PRELAUNCH;
	bool m_isArmed = false;
	bool m_isTrackingTarget = false;
	bool m_hasDetonated = false;
	unsigned m_exhaustID = 0xffffffffu;
};
