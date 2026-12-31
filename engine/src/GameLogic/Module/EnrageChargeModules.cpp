// OpenBFME. GPL-3.0.
// Retail source shape cross-checked against the BFME2 1.06 and RotWK 2.01 binaries.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/EnrageChargeModules.h"

#include "Common/GameCommon.h"
#include "Common/INIException.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Xfer.h"
#include "GameClient/FXList.h"
#include "GameLogic/AI/AIClosestEnemy.h"
#include "GameLogic/BitFlags.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Combat/CombatQueries.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/ClickReactionBehavior.h"
#include "GameLogic/Module/EmotionModules.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ObjectFilterMatch.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SnapshotXfer.h"
#include "GameLogic/System/InvisibilityManager.h"
#include "GameLogic/System/ShroudManager.h"

#include <algorithm>
#include <cstddef>
#include <stdexcept>

namespace
{
void parseObjectFilter(INI *ini, void *instance, void *store, const void *)
{
	ObjectFilter filter;
	ParseObjectFilter(ini, instance, &filter, nullptr);
	*static_cast<ObjectFilter *>(store) = std::move(filter);
}

void parseFXName(INI *ini, void *, void *store, const void *)
{
	const std::string name = ini->getNextToken();
	if (AsciiStringUtil::compareNoCase(name, "None") == 0)
	{
		static_cast<std::string *>(store)->clear();
		return;
	}
	if (!TheFXListStore)
	{
		throw INIException(3, "TheFXListStore==NULL");
	}
	TheFXListStore->parseFXListRef(name);
	*static_cast<std::string *>(store) = name;
}

void parseRampageHealthThreshold(INI *ini, void *instance, void *store, const void *userData)
{
	INI::parseReal(ini, instance, store, userData);
	static_cast<RampageBehaviorModuleData *>(instance)->m_rampageHealthThresholdWasParsed = true;
}

void emitObjectFX(Object &obj, const char *site, const std::string &fx)
{
	if (fx.empty())
	{
		return;
	}
	GameLogic &logic = obj.logic();
	logic.fxEvents().emit(FXEventLog::objectEvent(FXEvent::OBJECT_FX, site, logic.getFrame(), fx, obj));
}

int weaponSetBit(const char *name)
{
	return CombatNames::weaponSetBit(name);
}

int modelCondition(const char *name)
{
	return CombatNames::modelCondition(name);
}

bool visibleTo(const Object &candidate, const Player *viewer)
{
	return !InvisibilityManager::isStealthedAndUndetected(candidate, viewer);
}

const FieldParse kEntEnragedFields[] = {
	{ "ScanDelayTime", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(EntEnragedUpdateModuleData, m_scanDelayTime) },
	{ "EnragedTime", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(EntEnragedUpdateModuleData, m_enragedTime) },
	{ "TimeUntilCanRageAgain", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(EntEnragedUpdateModuleData, m_timeUntilCanRageAgain) },
	{ "ScanDistance", INI::parseReal, nullptr, (int)offsetof(EntEnragedUpdateModuleData, m_scanDistance) },
	{ "HatedObjectFilter", parseObjectFilter, nullptr, (int)offsetof(EntEnragedUpdateModuleData, m_hatedObjectFilter) },
	{ "FriendlyDeadFilter", parseObjectFilter, nullptr, (int)offsetof(EntEnragedUpdateModuleData, m_friendlyDeadFilter) },
	{ "EnragedTransitionTime", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(EntEnragedUpdateModuleData, m_enragedTransitionTime) },
	{ "EnragedTransitionFX", parseFXName, nullptr, (int)offsetof(EntEnragedUpdateModuleData, m_enragedTransitionFX) },
	{ "EnragedOnBuffFX", parseFXName, nullptr, (int)offsetof(EntEnragedUpdateModuleData, m_enragedOnBuffFX) },
	{ "EnragedOffBuffFX", parseFXName, nullptr, (int)offsetof(EntEnragedUpdateModuleData, m_enragedOffBuffFX) },
	{ nullptr, nullptr, nullptr, 0 }
};

const FieldParse kEnragedFields[] = {
	{ "EnragedLifeTimer", INI::parseReal, nullptr, (int)offsetof(EnragedBehaviorModuleData, m_enragedLifeTimer) },
	{ nullptr, nullptr, nullptr, 0 }
};

const FieldParse kRampageFields[] = {
	{ "RampageHealthThreshold", parseRampageHealthThreshold, nullptr, (int)offsetof(RampageBehaviorModuleData, m_rampageHealthThreshold) },
	{ "RampageLifeTimer", INI::parseInt, nullptr, (int)offsetof(RampageBehaviorModuleData, m_rampageLifeTimer) },
	{ "RampageAngryLifeTimer", INI::parseInt, nullptr, (int)offsetof(RampageBehaviorModuleData, m_rampageAngryLifeTimer) },
	{ "RampageResetTimer", INI::parseInt, nullptr, (int)offsetof(RampageBehaviorModuleData, m_rampageResetTimer) },
	{ "RampageEnemyCheckRange", INI::parseReal, nullptr, (int)offsetof(RampageBehaviorModuleData, m_rampageEnemyCheckRange) },
	{ "RampageEnemyThreshold", INI::parseInt, nullptr, (int)offsetof(RampageBehaviorModuleData, m_rampageEnemyThreshold) },
	{ "RequiredUpgrade", INI::parseAsciiStringVector, nullptr, (int)offsetof(RampageBehaviorModuleData, m_requiredUpgrade) },
	{ nullptr, nullptr, nullptr, 0 }
};

const FieldParse kGloriousChargeFields[] = {
	{ "BonusRadius", INI::parseReal, nullptr, (int)offsetof(GloriousChargeUpdateModuleData, m_bonusRadius) },
	{ "SpeechDuration", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(GloriousChargeUpdateModuleData, m_speechDuration) },
	{ "UpdateInterval", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(GloriousChargeUpdateModuleData, m_updateInterval) },
	{ nullptr, nullptr, nullptr, 0 }
};

const char *const kWoundArrowConditionNames[] = { "MOUNTED", nullptr };
const FieldParse kWoundArrowFields[] = {
	{ "FleeDistance", INI::parseReal, nullptr, (int)offsetof(WoundArrowUpdateModuleData, m_fleeDistance) },
	{ "ForbiddenConditions", INI::parseBitString32, kWoundArrowConditionNames, (int)offsetof(WoundArrowUpdateModuleData, m_forbiddenConditions) },
	{ nullptr, nullptr, nullptr, 0 }
};
} // namespace

// RW 0x008B660A / BFME2 0x004B2505: ScanDelayTime through the three FX lists.
void EntEnragedUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kEntEnragedFields);
}

EntEnragedUpdate::EntEnragedUpdate(Thing *thing, const EntEnragedUpdateModuleData *data)
	: UpdateModule(thing, data)
	, m_data(data)
{
	const int delay = getObject()->logic().random().getValue(0, (int)data->m_scanDelayTime, "EntEnraged.cpp", 76);
	m_nextScanFrame = (unsigned)delay;
}

// RW 0x008B649F / BFME2 0x004B239A.
void EntEnragedUpdate::setForceEnraged(bool force, bool temporary)
{
	m_forceEnraged = force;
	if (force)
	{
		m_forceCalm = false;
	}
	m_forceEnragedExpires = temporary;
}

// RW 0x008B64B8 / BFME2 0x004B23B3.
void EntEnragedUpdate::setForceCalm(bool force)
{
	m_forceCalm = force;
	if (force)
	{
		m_forceEnraged = false;
	}
}

bool EntEnragedUpdate::hasNearbyDeadFriend() const
{
	Object *self = getObject();
	if (!self || !m_data)
	{
		return false;
	}
	GameLogic &logic = self->logic();
	const Player *owner = self->getControllingPlayer();
	for (const PartitionHit &hit : logic.partition().iterateObjectsInRange(*self->getPosition(), m_data->m_scanDistance,
			FROM_BOUNDINGSPHERE_2D, {}, ITER_FASTEST))
	{
		Object *candidate = hit.object;
		if (candidate && candidate != self && candidate->isEffectivelyDead() &&
			self->getRelationship(*candidate) == ALLIES && ObjectFilterMatch::allows(logic, m_data->m_friendlyDeadFilter, *candidate, owner))
		{
			return true;
		}
	}
	return false;
}

bool EntEnragedUpdate::hasNearbyHatedObject() const
{
	Object *self = getObject();
	if (!self || !m_data)
	{
		return false;
	}
	GameLogic &logic = self->logic();
	const Player *owner = self->getControllingPlayer();
	for (const PartitionHit &hit : logic.partition().iterateObjectsInRange(*self->getPosition(), m_data->m_scanDistance,
			FROM_BOUNDINGSPHERE_2D, {}, ITER_FASTEST))
	{
		Object *candidate = hit.object;
		if (candidate && candidate != self && CombatQueries::isAlive(*candidate) && visibleTo(*candidate, owner) &&
			ObjectFilterMatch::allows(logic, m_data->m_hatedObjectFilter, *candidate, owner))
		{
			return true;
		}
	}
	return false;
}

// RW 0x008B6866..0x008B6A8B / BFME2 0x008B2761..0x008B2986: flame suppression, forced rage, scan triggers, transition and end effects.
// Note: neither retail binary reads m_nextScanFrame (+0x20, [esi+0x10]) in update(); it is only drawn in the ctor and transferred in xfer,
// and update() returns UPDATE_SLEEP_NONE (1) unconditionally at RW 0x8B6A83 / BFME2 0x8B297E.
UpdateSleepTime EntEnragedUpdate::update()
{
	Object *obj = getObject();
	if (!obj || !m_data || obj->isEffectivelyDead())
	{
		return UPDATE_SLEEP_FOREVER;
	}
	GameLogic &logic = obj->logic();
	const unsigned now = logic.getFrame();
	bool expired = m_enragedEndFrame <= now && !obj->testStatus((unsigned)CombatNames::status("AFLAME"));
	if (m_forceCalm)
	{
		expired = true;
	}
	if (m_isEnraged && expired)
	{
		if (m_forceEnragedExpires)
		{
			m_forceEnraged = false;
		}
		if (!m_forceEnraged)
		{
			obj->setStatus((unsigned)CombatNames::status("ENRAGED"), false);
			obj->setWeaponSetFlag(weaponSetBit("ENRAGED"), false);
			if (AIUpdateInterface *ai = obj->getAIUpdateInterface())
			{
				ai->chooseLocomotorSet(LOCOMOTORSET_NORMAL);
			}
			m_enragedEndFrame = (unsigned)UPDATE_SLEEP_FOREVER;
			m_rageAllowedFrame = now + m_data->m_timeUntilCanRageAgain;
			m_isEnraged = false;
			m_wasAflame = false;
			emitObjectFX(*obj, "EntEnragedUpdate EnragedOffBuffFX", m_data->m_enragedOffBuffFX);
		}
	}

	if (!m_isEnraged && (m_rageAllowedFrame < now || m_forceEnraged))
	{
		bool trigger = hasNearbyDeadFriend() || hasNearbyHatedObject();
		if (BodyModuleInterface *body = obj->getBodyModule())
		{
			const float maxHealth = std::max(body->getMaxHealth(), 1.0f);
			trigger = trigger || SimMath::divf32(body->getHealth(), maxHealth) < 0.5f;
		}
		const int aflameModel = modelCondition("AFLAME");
		if (m_wasAflame)
		{
			if (!obj->testModelCondition(aflameModel))
			{
				trigger = true;
			}
		}
		else if (obj->testModelCondition(aflameModel))
		{
			m_wasAflame = true;
		}
		if (obj->testStatus((unsigned)CombatNames::status("AFLAME")))
		{
			trigger = false;
		}
		if (m_forceEnraged)
		{
			trigger = true;
		}
		if (m_forceCalm)
		{
			trigger = false;
		}
		if (trigger)
		{
			if (!obj->testModelCondition(modelCondition("WEAPONSET_ENRAGED")) &&
				!obj->testStatus((unsigned)CombatNames::status("AFLAME")))
			{
				obj->setSpecialModelConditionState(modelCondition("INITIAL_ENRAGED"), m_data->m_enragedTransitionTime);
				obj->setDisabled(DISABLED_PARALYZED, now + m_data->m_enragedTransitionTime);
				emitObjectFX(*obj, "EntEnragedUpdate EnragedTransitionFX", m_data->m_enragedTransitionFX);
			}
			obj->setStatus((unsigned)CombatNames::status("ENRAGED"), true);
			obj->setWeaponSetFlag(weaponSetBit("ENRAGED"), true);
			if (AIUpdateInterface *ai = obj->getAIUpdateInterface())
			{
				ai->chooseLocomotorSet(LOCOMOTORSET_ENRAGED);
			}
			m_isEnraged = true;
			m_enragedEndFrame = now + m_data->m_enragedTime;
			emitObjectFX(*obj, "EntEnragedUpdate EnragedOnBuffFX", m_data->m_enragedOnBuffFX);
		}
	}
	return UPDATE_SLEEP_NONE;
}

// RW 0x008B64CA / BFME2 0x004B23C5: version, UpdateModule, then scan and rage/aflame state.
void EntEnragedUpdate::xfer(Xfer &x)
{
	XferVersion version{ 1, 1 };
	x.xferVersion(version);
	xferUpdateModule(x);
	x.xferUnsignedInt(&m_nextScanFrame);
	x.xferBool(&m_isEnraged);
	x.xferUnsignedInt(&m_enragedEndFrame);
	x.xferBool(&m_forceEnraged);
	x.xferBool(&m_forceCalm);
	x.xferBool(&m_forceEnragedExpires);
	x.xferUnsignedInt(&m_rageAllowedFrame);
	x.xferBool(&m_wasAflame);
}

void EntEnragedUpdate::crc(StateHasher &h) const
{
	UpdateModule::crc(h);
	h.addU32(m_nextScanFrame);
	h.addBool(m_isEnraged);
	h.addU32(m_enragedEndFrame);
	h.addBool(m_forceEnraged);
	h.addBool(m_forceCalm);
	h.addBool(m_forceEnragedExpires);
	h.addU32(m_rageAllowedFrame);
	h.addBool(m_wasAflame);
}

// RW 0x0085BFFB / BFME2 0x00458F92: EnragedLifeTimer.
void EnragedBehaviorModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kEnragedFields);
}

EnragedBehavior::EnragedBehavior(Thing *thing, const EnragedBehaviorModuleData *data)
	: UpdateModule(thing, data)
	, m_data(data)
{
	setWakeFrame(getObject(), UPDATE_SLEEP_NONE);
}

void EnragedBehavior::setEnraged(bool enable)
{
	Object *obj = getObject();
	if (!obj)
	{
		return;
	}
	obj->setStatus((unsigned)CombatNames::status("ENRAGED"), enable);
	obj->setWeaponSetFlag(weaponSetBit("ENRAGED"), enable);
	if (AIUpdateInterface *ai = obj->getAIUpdateInterface())
	{
		ai->chooseLocomotorSet(enable ? LOCOMOTORSET_ENRAGED : LOCOMOTORSET_NORMAL);
	}
}

void EnragedBehavior::startEnraged()
{
	if (!m_data)
	{
		return;
	}
	m_enragedFramesLeft = m_data->m_enragedLifeTimer;
	setEnraged(true);
	setWakeFrame(getObject(), UPDATE_SLEEP_NONE);
}

void EnragedBehavior::stopEnraged()
{
	m_enragedFramesLeft = 0.0f;
	setEnraged(false);
	setWakeFrame(getObject(), UPDATE_SLEEP_FOREVER);
}

// RW 0x0085C177 / BFME2 0x00459109: decrement the timer and clear ENRAGED at expiry.
UpdateSleepTime EnragedBehavior::update()
{
	if (m_enragedFramesLeft > 0.0f)
	{
		m_enragedFramesLeft = SimMath::subf32(m_enragedFramesLeft, 1.0f);
		if (m_enragedFramesLeft <= 0.0f)
		{
			m_enragedFramesLeft = 0.0f;
			setEnraged(false);
			return UPDATE_SLEEP_FOREVER;
		}
	}
	return UPDATE_SLEEP(LOGICFRAMES_PER_SECOND);
}

// RW 0x0085C0B5 / BFME2 0x00459047: version, UpdateModule, then the remaining enrage timer.
void EnragedBehavior::xfer(Xfer &x)
{
	XferVersion version{ 1, 1 };
	x.xferVersion(version);
	xferUpdateModule(x);
	x.xferReal(&m_enragedFramesLeft);
}

void EnragedBehavior::crc(StateHasher &h) const
{
	UpdateModule::crc(h);
	h.addFloat(m_enragedFramesLeft);
}

RampageBehaviorModuleData::RampageBehaviorModuleData()
{
	m_rampageHealthThreshold = 0.0f;
	m_rampageHealthThresholdWasParsed = false;
	m_rampageLifeTimer = 0;
	m_rampageAngryLifeTimer = 0;
	m_rampageResetTimer = 0;
	m_rampageEnemyCheckRange = 0.0f;
	m_rampageEnemyThreshold = 0;
}

// RW 0x0085BBB8 / BFME2 0x00458B4F: threshold, timers, enemy range/count and RequiredUpgrade.
void RampageBehaviorModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kRampageFields);
}

RampageBehavior::RampageBehavior(Thing *thing, const RampageBehaviorModuleData *data)
	: UpdateModule(thing, data)
	, m_data(data)
{
	setWakeFrame(getObject(), UPDATE_SLEEP_NONE);
}

// RW 0x0085BC4A / BFME2 0x00458BE1: AI::countEnemiesInRange with UNFOGGED.
bool RampageBehavior::isEnemyThresholdReached() const
{
	if (!m_data || m_data->m_rampageEnemyThreshold == 0)
	{
		return true;
	}
	Object *self = getObject();
	if (!self)
	{
		return false;
	}
	GameLogic &logic = self->logic();
	const Player *owner = self->getControllingPlayer();
	if (!owner)
	{
		return false;
	}
	const int unattackable = CombatNames::kindOf("UNATTACKABLE");
	const int horde = CombatNames::kindOf("HORDE");
	const int stunnedFlailing = CombatNames::modelCondition("STUNNED_FLAILING");
	const int freefall = CombatNames::modelCondition("FREEFALL");
	PartitionFilterFn enemies([&](Object &candidate) {
		if (candidate.isEffectivelyDead() || candidate.isOffMap() ||
			((candidate.testModelCondition(stunnedFlailing) || candidate.testModelCondition(freefall)) && candidate.findModule("PhysicsBehavior")) ||
			candidate.isKindOf((unsigned)unattackable) || candidate.isKindOf((unsigned)horde) || self->getRelationship(candidate) != ENEMIES)
		{
			return false;
		}
		if (!AI::allowsBuildingTarget(*self, candidate))
		{
			return false;
		}
		if (logic.shroud() && logic.shroud()->getObjectStatus(candidate, owner->getPlayerIndex()) != OBJECTSHROUD_CLEAR)
		{
			return false;
		}
		return EmotionModules::visibleToScans(candidate) ||
			(owner->getPlayerType() == PLAYER_COMPUTER && InvisibilityManager::isFiring(candidate));
	});
	int count = 0;
	for (const PartitionHit &hit : logic.partition().iterateObjectsInRange(*self->getPosition(), m_data->m_rampageEnemyCheckRange,
			FROM_BOUNDINGSPHERE_2D, PartitionFilterList{ &enemies }, ITER_FASTEST))
	{
		++count;
	}
	return count >= m_data->m_rampageEnemyThreshold;
}

// RW 0x0085BD34 / BFME2 0x00458CCB: required upgrades, health threshold, rampage and reset timers.
UpdateSleepTime RampageBehavior::update()
{
	Object *obj = getObject();
	if (!obj || !m_data)
	{
		return UPDATE_SLEEP_FOREVER;
	}
	AIUpdateInterface *ai = obj->getAIUpdateInterface();
	BodyModuleInterface *body = obj->getBodyModule();
	if (!body || !ai)
	{
		return UPDATE_SLEEP_FOREVER;
	}
	for (const std::string &upgrade : m_data->m_requiredUpgrade)
	{
		if (!obj->hasUpgrade(upgrade))
		{
			return UPDATE_SLEEP_NONE;
		}
	}
	const float health = body->getHealth();
	const float maxHealth = std::max(body->getMaxHealth(), 1.0f);
	const float healthRatio = SimMath::divf32(health, maxHealth);
	const float rampageHealthThreshold = m_data->m_rampageHealthThresholdWasParsed
		? m_data->m_rampageHealthThreshold
		: obj->logic().settings().unitReallyDamagedThreshold;
	const int rampageFlag = weaponSetBit("RAMPAGE");
	const int animationOnly = modelCondition("RAMPAGE_ANIMATION_ONLY");
	if (m_rampageFramesLeft > 0)
	{
		--m_rampageFramesLeft;
		if (m_rampageFramesLeft <= 0 || obj->isEffectivelyDead() || ai->isMoving())
		{
			if (BitFlagsTest(obj->getWeaponSetFlags(), (unsigned)rampageFlag))
			{
				obj->setWeaponSetFlag(rampageFlag, false);
			}
			if (!obj->isEffectivelyDead() && !ai->isMoving())
			{
				ai->aiIdle(CMD_FROM_AI);
			}
			m_resetFramesLeft = m_data->m_rampageResetTimer;
			m_rampageFramesLeft = 0;
			obj->setModelConditionState(animationOnly, false);
			obj->flushDrawableModelConditions();
		}
	}
	else if (healthRatio < rampageHealthThreshold && !obj->isEffectivelyDead() &&
		!BitFlagsTest(obj->getWeaponSetFlags(), (unsigned)rampageFlag) && health < m_healthAfterReset && m_resetFramesLeft == 0)
	{
		if (isEnemyThresholdReached())
		{
			obj->setWeaponSetFlag(weaponSetBit("CLOSE_RANGE"), false);
			obj->setWeaponSetFlag(rampageFlag, true);
			ai->aiAttackPosition(*obj->getPosition(), 0x0FFFFFFE, CMD_FROM_AI);
			m_rampageFramesLeft = m_data->m_rampageLifeTimer;
		}
		else
		{
			obj->setModelConditionState(animationOnly, true);
			ai->aiBusy(CMD_FROM_AI);
			m_rampageFramesLeft = m_data->m_rampageAngryLifeTimer;
		}
		obj->setModelConditionState(modelCondition("WEAPONSTATE_CLOSE_RANGE"), false);
		obj->setModelConditionState(modelCondition("HIT_REACTION"), false);
		obj->setModelConditionState(modelCondition("HIT_LEVEL_1"), false);
		obj->setModelConditionState(modelCondition("HIT_LEVEL_2"), false);
		obj->setModelConditionState(modelCondition("HIT_LEVEL_3"), false);
		if (ClickReactionBehavior *click = ClickReactionBehavior::find(*obj))
		{
			click->clearReaction(true);
		}
		obj->flushDrawableModelConditions();
	}
	if (m_resetFramesLeft > 0)
	{
		--m_resetFramesLeft;
		if (m_resetFramesLeft <= 0)
		{
			m_healthAfterReset = health;
		}
	}
	return UPDATE_SLEEP_NONE;
}

// RW 0x0085BB36 / BFME2 0x00458ACD: version, UpdateModule, then health and rampage/reset timers.
void RampageBehavior::xfer(Xfer &x)
{
	XferVersion version{ 1, 1 };
	x.xferVersion(version);
	xferUpdateModule(x);
	x.xferReal(&m_healthAfterReset);
	x.xferInt((std::int32_t *)&m_rampageFramesLeft);
	x.xferInt((std::int32_t *)&m_resetFramesLeft);
}

void RampageBehavior::crc(StateHasher &h) const
{
	UpdateModule::crc(h);
	h.addFloat(m_healthAfterReset);
	h.addI32(m_rampageFramesLeft);
	h.addI32(m_resetFramesLeft);
}

// RW 0x00863891 / BFME2 0x004607F3: an empty data-field table.
void WargBehaviorModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	static const FieldParse kNoFields[] = { { nullptr, nullptr, nullptr, 0 } };
	p.add(kNoFields);
}

// RW 0x008638A2 / BFME2 0x00460804.
WargBehavior::WargBehavior(Thing *thing, const WargBehaviorModuleData *data)
	: BehaviorModule(thing, data)
{
}

// RW 0x009933FE / BFME2 0x004CE56D: version and BehaviorModule state.
void WargBehavior::xfer(Xfer &x)
{
	XferVersion version{ 1, 1 };
	x.xferVersion(version);
	xferBehaviorModule(x);
}

void WargBehavior::crc(StateHasher &h) const
{
	BehaviorModule::crc(h);
}

// RW 0x008B0B91 / BFME2 0x004AD51D: inherited special-ability fields, radius and speech timers.
void GloriousChargeUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	SpecialAbilityUpdateModuleData::buildFieldParse(p);
	p.add(kGloriousChargeFields);
}

GloriousChargeUpdate::GloriousChargeUpdate(Thing *thing, const GloriousChargeUpdateModuleData *data)
	: SpecialAbilityUpdate(thing, data)
	, m_chargeData(data)
{
}

GloriousChargeUpdate::~GloriousChargeUpdate()
{
	m_objectsInRange.clear();
}

// RW 0x008B0BD2 / BFME2 0x004AD554: start preparation and apply the frenzy tint.
void GloriousChargeUpdate::startPreparation()
{
	SpecialAbilityUpdate::startPreparation();
	Object *obj = getObject();
	obj->setModelConditionState(modelCondition("USING_SPECIAL_ABILITY"), true);
	if (ObjectClientHooks *client = obj->logic().clientHooks())
	{
		client->setDrawableTintStatus(*obj, 0x10u);
	}
}

// RW 0x008B0E34 / BFME2 0x004AD7B6: ordered allies in radius on the same map state.
void GloriousChargeUpdate::findObjectsInRange()
{
	Object *self = getObject();
	if (!self || !m_chargeData)
	{
		return;
	}
	for (const PartitionHit &hit : self->logic().partition().iterateObjectsInRange(*self->getPosition(), m_chargeData->m_bonusRadius,
			FROM_CENTER_2D, {}, ITER_SORTED_NEAR_TO_FAR))
	{
		Object *other = hit.object;
		if (other && other != self && CombatQueries::isAlive(*other) && other->isOffMap() == self->isOffMap() &&
			self->getRelationship(*other) == ALLIES)
		{
			m_objectsInRange.push_back(other->getID());
		}
	}
}

// RW 0x008B0C91 / BFME2 0x004AD613: remove the previous celebration, leader and tint state.
void GloriousChargeUpdate::clearAffectedObjects()
{
	Object *self = getObject();
	if (!self)
	{
		m_objectsInRange.clear();
		return;
	}
	GameLogic &logic = self->logic();
	for (ObjectID id : m_objectsInRange)
	{
		if (Object *obj = logic.findObjectByID(id))
		{
			obj->setModelConditionState(modelCondition("EMOTION_CELEBRATING"), false);
			obj->setSpeechLeader(INVALID_ID);
			if (ObjectClientHooks *client = logic.clientHooks())
			{
				client->clearDrawableTintStatus(*obj, 0x08u);
			}
		}
	}
	m_objectsInRange.clear();
}

// RW 0x008B0F61 / BFME2 0x004AD8E3: charge each alive ally in radius.
void GloriousChargeUpdate::triggerAbilityEffect()
{
	SpecialAbilityUpdate::triggerAbilityEffect();
	findObjectsInRange();
	Object *self = getObject();
	if (!self)
	{
		return;
	}
	for (ObjectID id : m_objectsInRange)
	{
		if (Object *obj = self->logic().findObjectByID(id))
		{
			obj->addAttributeModifier("RohanCharge", -1);
			obj->setModelConditionState(modelCondition("EMOTION_CELEBRATING"), true);
			obj->setSpeechLeader(self->getID());
			if (ObjectClientHooks *client = self->logic().clientHooks())
			{
				client->setDrawableTintStatus(*obj, 0x08u);
			}
		}
	}
}

// RW 0x008B0D8E / BFME2 0x004AD710: mounted speech window and repeated ally charge effect.
UpdateSleepTime GloriousChargeUpdate::update()
{
	Object *obj = getObject();
	if (!obj || !m_chargeData)
	{
		return UPDATE_SLEEP_FOREVER;
	}
	clearAffectedObjects();
	if (!m_isSpeechActive)
	{
		if (!obj->testModelCondition(modelCondition("MOUNTED")))
		{
			return (UpdateSleepTime)m_chargeData->m_updateInterval;
		}
		startPreparation();
		m_speechEndFrame = m_chargeData->m_speechDuration + obj->logic().getFrame();
		m_isSpeechActive = true;
	}
	if (obj->logic().getFrame() >= m_speechEndFrame)
	{
		m_isSpeechActive = false;
		obj->setModelConditionState(modelCondition("USING_SPECIAL_ABILITY"), false);
		if (ObjectClientHooks *client = obj->logic().clientHooks())
		{
			client->clearDrawableTintStatus(*obj, 0x10u);
		}
		return UPDATE_SLEEP_FOREVER;
	}
	triggerAbilityEffect();
	return (UpdateSleepTime)m_chargeData->m_updateInterval;
}

// RW 0x008B0F0E / BFME2 0x004AD890: base special ability state, then affected IDs and speech timer state.
void GloriousChargeUpdate::xfer(Xfer &x)
{
	SpecialAbilityUpdate::xfer(x);
	if (x.getXferMode() == XFER_CRC)
	{
		return;
	}
	XferVersion version{ 1, 1 };
	x.xferVersion(version);
	SnapshotXfer::stlObjectIDList(x, m_objectsInRange);
	x.xferBool(&m_isSpeechActive);
	x.xferUnsignedInt(&m_speechEndFrame);
}

void GloriousChargeUpdate::crc(StateHasher &h) const
{
	SpecialAbilityUpdate::crc(h);
	h.addU32((std::uint32_t)m_objectsInRange.size());
	for (ObjectID id : m_objectsInRange)
	{
		h.addU32(id);
	}
	h.addBool(m_isSpeechActive);
	h.addU32(m_speechEndFrame);
}

// RW 0x008CAD74 / BFME2 0x004C68EA: inherited special-ability fields, flee distance and forbidden conditions.
void WoundArrowUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	SpecialAbilityUpdateModuleData::buildFieldParse(p);
	p.add(kWoundArrowFields);
}

WoundArrowUpdate::WoundArrowUpdate(Thing *thing, const WoundArrowUpdateModuleData *data)
	: SpecialAbilityUpdate(thing, data)
	, m_arrowData(data)
{
}

bool WoundArrowUpdate::canUseAtPosition(const Coord3D *) const
{
	return !m_arrowData || !(m_arrowData->m_forbiddenConditions & 1u) ||
		!getObject()->testModelCondition(modelCondition("MOUNTED"));
}

bool WoundArrowUpdate::allowsSpecialPowerUse() const
{
	return SpecialAbilityUpdate::allowsSpecialPowerUse() && canUseAtPosition(nullptr);
}

// RW 0x008CB005 / BFME2 0x004C6B7B: issue the attack and arm the wound state.
void WoundArrowUpdate::triggerAbilityEffect()
{
	m_triggered = true;
	SpecialAbilityUpdate::triggerAbilityEffect();
	Object *self = getObject();
	Object *victim = self->logic().findObjectByID(m_targetID);
	if (!victim || victim->isEffectivelyDead())
	{
		return;
	}
	AIUpdateInterface *ai = self->getAIUpdateInterface();
	if (!ai)
	{
		return;
	}
	self->setModelConditionState(modelCondition("USING_SPECIAL_ABILITY"), true);
	ObjectWeapons *weapons = self->getWeapons();
	if (weapons && weapons->currentWeapon() && BitFlagsTest(self->getWeaponSetFlags(), (unsigned)weaponSetBit("CLOSE_RANGE")))
	{
		self->setWeaponSetFlag(weaponSetBit("CLOSE_RANGE"), false);
		self->setModelConditionState(modelCondition("WEAPONSTATE_CLOSE_RANGE"), false);
	}
	ai->aiAttackObject(victim, CMD_FROM_AI, 1);
}

// RW 0x008CAEAA / BFME2 0x004C6A20: command the shot, then panic and move the wounded target.
UpdateSleepTime WoundArrowUpdate::update()
{
	Object *self = getObject();
	if (!self)
	{
		return UPDATE_SLEEP_FOREVER;
	}
	if (!m_triggered)
	{
		triggerAbilityEffect();
		return UPDATE_SLEEP_NONE;
	}
	AIUpdateInterface *selfAI = self->getAIUpdateInterface();
	if (selfAI && selfAI->isIdle())
	{
		m_triggered = false;
		Object *victim = self->logic().findObjectByID(m_targetID);
		if (victim)
		{
			AIUpdateInterface *victimAI = victim->getAIUpdateInterface();
			if (!victimAI)
			{
				// Verbatim retail early return (RW 0x8CAF0A -> 0x8CAFFB / BFME2 0x8C6A80 -> 0x8C6B71): jumps past
				// releaseWeaponLock, USING_SPECIAL_ABILITY clear, and finishAbility directly to UPDATE_SLEEP_FOREVER.
				return UPDATE_SLEEP_FOREVER;
			}
			const float dx = SimMath::subf32(victim->getPosition()->x, self->getPosition()->x);
			const float dy = SimMath::subf32(victim->getPosition()->y, self->getPosition()->y);
			const float length = SimMath::length2d(dx, dy);
			Coord3D destination = *victim->getPosition();
			destination.x = SimMath::addf32(destination.x, SimMath::mulf32(SimMath::divf32(dx, length), m_arrowData->m_fleeDistance));
			destination.y = SimMath::addf32(destination.y, SimMath::mulf32(SimMath::divf32(dy, length), m_arrowData->m_fleeDistance));
			victimAI->chooseLocomotorSet(LOCOMOTORSET_PANIC);
			victimAI->aiMoveToPosition(destination, CMD_FROM_AI);
			victim->setModelConditionState(modelCondition("PANICKING"), true);
		}
		ObjectWeapons::releaseObjectWeaponLock(*self, LOCKED_PERMANENTLY);
		self->setModelConditionState(modelCondition("USING_SPECIAL_ABILITY"), false);
		finishAbility(false, false);
		return UPDATE_SLEEP_FOREVER;
	}
	return UPDATE_SLEEP_NONE;
}

// RW 0x008CADED / BFME2 0x004C6963: base special ability state, then the triggered flag outside light CRC.
void WoundArrowUpdate::xfer(Xfer &x)
{
	SpecialAbilityUpdate::xfer(x);
	if (x.getXferMode() != XFER_CRC)
	{
		XferVersion version{ 1, 1 };
		x.xferVersion(version);
		x.xferBool(&m_triggered);
	}
}

void WoundArrowUpdate::crc(StateHasher &h) const
{
	SpecialAbilityUpdate::crc(h);
	h.addBool(m_triggered);
}

void EntEnragedUpdate::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<EntEnragedUpdateModuleData>("EntEnragedUpdate", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("EntEnragedUpdate", MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) {
		const auto *typed = dynamic_cast<const EntEnragedUpdateModuleData *>(data);
		if (!typed) throw std::logic_error("EntEnragedUpdate: the module data is not typed");
		return std::make_unique<EntEnragedUpdate>(thing, typed);
	});
}

void EnragedBehavior::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<EnragedBehaviorModuleData>("EnragedBehavior", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("EnragedBehavior", MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) {
		const auto *typed = dynamic_cast<const EnragedBehaviorModuleData *>(data);
		if (!typed) throw std::logic_error("EnragedBehavior: the module data is not typed");
		return std::make_unique<EnragedBehavior>(thing, typed);
	});
}

void RampageBehavior::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<RampageBehaviorModuleData>("RampageBehavior", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("RampageBehavior", MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) {
		const auto *typed = dynamic_cast<const RampageBehaviorModuleData *>(data);
		if (!typed) throw std::logic_error("RampageBehavior: the module data is not typed");
		return std::make_unique<RampageBehavior>(thing, typed);
	});
}

void WargBehavior::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<WargBehaviorModuleData>("WargBehavior", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("WargBehavior", MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) {
		const auto *typed = dynamic_cast<const WargBehaviorModuleData *>(data);
		if (!typed) throw std::logic_error("WargBehavior: the module data is not typed");
		return std::make_unique<WargBehavior>(thing, typed);
	});
}

void GloriousChargeUpdate::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<GloriousChargeUpdateModuleData>("GloriousChargeUpdate", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("GloriousChargeUpdate", MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) {
		const auto *typed = dynamic_cast<const GloriousChargeUpdateModuleData *>(data);
		if (!typed) throw std::logic_error("GloriousChargeUpdate: the module data is not typed");
		return std::make_unique<GloriousChargeUpdate>(thing, typed);
	});
}

void WoundArrowUpdate::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<WoundArrowUpdateModuleData>("WoundArrowUpdate", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("WoundArrowUpdate", MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) {
		const auto *typed = dynamic_cast<const WoundArrowUpdateModuleData *>(data);
		if (!typed) throw std::logic_error("WoundArrowUpdate: the module data is not typed");
		return std::make_unique<WoundArrowUpdate>(thing, typed);
	});
}
