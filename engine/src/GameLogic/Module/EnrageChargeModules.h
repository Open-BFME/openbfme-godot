// OpenBFME. GPL-3.0.
// Combat, enrage and charge behavior modules from BFME2 1.06 / RotWK 2.01.

#pragma once

#include "Common/GameCommon.h"
#include "Common/INI.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Module/SpecialAbilityModules.h"
#include "GameLogic/Module/UpdateModule.h"
#include "GameLogic/ObjectFilter.h"

#include <cstdint>
#include <list>
#include <string>
#include <vector>

class ModuleFactory;

class EntEnragedUpdateModuleData : public ModuleData
{
public:
	unsigned m_scanDelayTime = LOGICFRAMES_PER_SECOND;
	unsigned m_enragedTime = 0;
	unsigned m_timeUntilCanRageAgain = 0;
	float m_scanDistance = 300.0f;
	ObjectFilter m_friendlyDeadFilter;
	ObjectFilter m_hatedObjectFilter;
	unsigned m_enragedTransitionTime = 0;
	std::string m_enragedTransitionFX;
	std::string m_enragedOnBuffFX;
	std::string m_enragedOffBuffFX;
	static void buildFieldParse(MultiIniFieldParse &p);
};

class EntEnragedUpdate : public UpdateModule
{
public:
	OBFME_MODULE_XFER(EntEnragedUpdate)
	EntEnragedUpdate(Thing *thing, const EntEnragedUpdateModuleData *data);
	UpdateSleepTime update() override;
	void crc(StateHasher &h) const override;
	void setForceEnraged(bool force, bool temporary);
	void setForceCalm(bool force);
	bool hasNearbyDeadFriend() const;
	bool hasNearbyHatedObject() const;
	bool isEnraged() const { return m_isEnraged; }
	unsigned enragedEndFrame() const { return m_enragedEndFrame; }
	static void registerClass(ModuleFactory &modules);

private:
	const EntEnragedUpdateModuleData *m_data;
	unsigned m_nextScanFrame = 0;
	unsigned m_enragedEndFrame = (unsigned)UPDATE_SLEEP_FOREVER;
	unsigned m_rageAllowedFrame = 0;
	bool m_isEnraged = false;
	bool m_forceCalm = false;
	bool m_wasAflame = false;
	bool m_forceEnraged = false;
	bool m_forceEnragedExpires = false;
};

class EnragedBehaviorModuleData : public ModuleData
{
public:
	float m_enragedLifeTimer = 0.0f;
	static void buildFieldParse(MultiIniFieldParse &p);
};

class EnragedBehavior : public UpdateModule
{
public:
	OBFME_MODULE_XFER(EnragedBehavior)
	EnragedBehavior(Thing *thing, const EnragedBehaviorModuleData *data);
	UpdateSleepTime update() override;
	void crc(StateHasher &h) const override;
	void setEnraged(bool enable);
	void startEnraged();
	void stopEnraged();
	float enragedFramesLeft() const { return m_enragedFramesLeft; }
	static void registerClass(ModuleFactory &modules);

private:
	const EnragedBehaviorModuleData *m_data;
	float m_enragedFramesLeft = 0.0f;
};

class RampageBehaviorModuleData : public ModuleData
{
public:
	RampageBehaviorModuleData();
	float m_rampageHealthThreshold = 0.0f;
	bool m_rampageHealthThresholdWasParsed = false;
	int m_rampageLifeTimer = 0;
	int m_rampageAngryLifeTimer = 0;
	int m_rampageResetTimer = 0;
	float m_rampageEnemyCheckRange = 0.0f;
	int m_rampageEnemyThreshold = 0;
	std::vector<std::string> m_requiredUpgrade;
	static void buildFieldParse(MultiIniFieldParse &p);
};

class RampageBehavior : public UpdateModule
{
public:
	OBFME_MODULE_XFER(RampageBehavior)
	RampageBehavior(Thing *thing, const RampageBehaviorModuleData *data);
	UpdateSleepTime update() override;
	void crc(StateHasher &h) const override;
	bool isEnemyThresholdReached() const;
	int rampageFramesLeft() const { return m_rampageFramesLeft; }
	int resetFramesLeft() const { return m_resetFramesLeft; }
	float healthAfterReset() const { return m_healthAfterReset; }
	static void registerClass(ModuleFactory &modules);

private:
	const RampageBehaviorModuleData *m_data;
	float m_healthAfterReset = 99999.0f;
	int m_rampageFramesLeft = 0;
	int m_resetFramesLeft = 0;
};

class WargBehaviorModuleData : public ModuleData
{
public:
	static void buildFieldParse(MultiIniFieldParse &p);
};

class WargBehavior : public BehaviorModule
{
public:
	OBFME_MODULE_XFER(WargBehavior)
	WargBehavior(Thing *thing, const WargBehaviorModuleData *data);
	void crc(StateHasher &h) const override;
	static void registerClass(ModuleFactory &modules);
};

class GloriousChargeUpdateModuleData : public SpecialAbilityUpdateModuleData
{
public:
	float m_bonusRadius = 0.0f;
	unsigned m_speechDuration = 0;
	unsigned m_updateInterval = 0;
	static void buildFieldParse(MultiIniFieldParse &p);
};

class GloriousChargeUpdate : public SpecialAbilityUpdate
{
public:
	OBFME_MODULE_XFER(GloriousChargeUpdate)
	GloriousChargeUpdate(Thing *thing, const GloriousChargeUpdateModuleData *data);
	~GloriousChargeUpdate() override;
	UpdateSleepTime update() override;
	void crc(StateHasher &h) const override;
	void startPreparation() override;
	void triggerAbilityEffect() override;
	const std::list<ObjectID> &objectsInRange() const { return m_objectsInRange; }
	bool speechActive() const { return m_isSpeechActive; }
	unsigned speechEndFrame() const { return m_speechEndFrame; }
	static void registerClass(ModuleFactory &modules);

private:
	void clearAffectedObjects();
	void findObjectsInRange();
	const GloriousChargeUpdateModuleData *m_chargeData;
	std::list<ObjectID> m_objectsInRange;
	unsigned m_speechEndFrame = 0;
	bool m_isSpeechActive = false;
};

class WoundArrowUpdateModuleData : public SpecialAbilityUpdateModuleData
{
public:
	float m_fleeDistance = 100.0f;
	std::uint32_t m_forbiddenConditions = 0;
	static void buildFieldParse(MultiIniFieldParse &p);
};

class WoundArrowUpdate : public SpecialAbilityUpdate
{
public:
	OBFME_MODULE_XFER(WoundArrowUpdate)
	WoundArrowUpdate(Thing *thing, const WoundArrowUpdateModuleData *data);
	UpdateSleepTime update() override;
	void triggerAbilityEffect() override;
	bool canUseAtPosition(const Coord3D *position) const;
	bool allowsSpecialPowerUse() const override;
	void crc(StateHasher &h) const override;
	bool triggered() const { return m_triggered; }
	static void registerClass(ModuleFactory &modules);

private:
	const WoundArrowUpdateModuleData *m_arrowData;
	bool m_triggered = false;
};
