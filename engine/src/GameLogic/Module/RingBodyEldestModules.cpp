// OpenBFME. GPL-3.0.
// Ring, body, weather, stealth broadcast, creation and eldest-module behavior for both retail editions.

#include "GameLogic/Module/RingBodyEldestModules.h"

#include "Common/INIException.h"
#include "Common/AsciiString.h"
#include "Common/Player.h"
#include "Common/StateHash.h"
#include "Common/Team.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/Damage.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/ContainParseHooks.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/EmotionModules.h"
#include "GameLogic/Module/ExtraDieModules.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectCreationList.h"
#include "GameLogic/ObjectFilterMatch.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SnapshotXfer.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace
{
constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kHalfPi = 1.57079632679489661923f;

template <class Runtime, class Data>
void bindRuntime(ModuleFactory &modules, const char *name)
{
	modules.bindTypedData<Data>(name, MODULETYPE_BEHAVIOR);
	modules.bindModuleProc(name, MODULETYPE_BEHAVIOR, [name](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
		const auto *typed = dynamic_cast<const Data *>(data);
		if (!typed)
		{
			throw std::logic_error(std::string(name) + ": module data is not typed");
		}
		return std::make_unique<Runtime>(thing, typed);
	});
}

template <class Data>
void parseAnimAndDuration(INI *ini, void *instance, void *, const void *)
{
	const char *token = ini->getNextTokenOrNull(ini->getSepsColon());
	if (!token || std::string_view(token) != "AnimState")
	{
		throw INIException(3, "AnimState expected for FreeLifeBody");
	}
	Data *data = static_cast<Data *>(instance);
	data->m_freeLifeAnimCondition = ModelCondition::indexOf(ini->getNextToken(ini->getSepsColon()));
	token = ini->getNextTokenOrNull(ini->getSepsColon());
	if (!token || std::string_view(token) != "AnimTime")
	{
		throw INIException(3, "AnimTime expected for FreeLifeBody");
	}
	INI::parseDurationUnsignedInt(ini, nullptr, &data->m_freeLifeAnimFrames, nullptr);
	token = ini->getNextTokenOrNull(ini->getSepsColon());
	if (token && std::string_view(token) == "TriggerTime")
	{
		INI::parseDurationUnsignedInt(ini, nullptr, &data->m_freeLifeTriggerFrames, nullptr);
	}
}

void parseDiscoveredSound(INI *ini, void *, void *store, const void *)
{
	const std::string name = ini->getNextToken();
	std::string &out = *static_cast<std::string *>(store);
	if (AsciiStringUtil::compareNoCase(name, "NoSound") == 0)
	{
		out.clear();
		return;
	}
	const ContainParseHooks &hooks = TheContainParseHooks();
	if (!hooks.audioEventExists)
	{
		throw INIException(8, "audio event '%s' cannot be resolved: no TheAudio lookup is installed (acceptance stop S-083)", name.c_str());
	}
	if (!hooks.audioEventExists(name))
	{
		throw INIException(3, "Invalid Sound '%s'", name.c_str());
	}
	out = name;
}

void parseModelConditionText(const char *text, std::array<std::uint32_t, 19> &out)
{
	std::istringstream stream(text ? text : "");
	std::string token;
	bool sawPlain = false;
	bool sawEdit = false;
	while (stream >> token)
	{
		if (token == "NONE")
		{
			if (sawPlain || sawEdit)
			{
				throw INIException(2, "you may not mix normal and +- ops in bitstring lists");
			}
			out.fill(0);
			return;
		}
		bool set = true;
		if (token[0] == '+' || token[0] == '-')
		{
			if (sawPlain)
			{
				throw INIException(2, "you may not mix normal and +- ops in bitstring lists");
			}
			sawEdit = true;
			set = token[0] == '+';
			token.erase(token.begin());
		}
		else
		{
			if (sawEdit)
			{
				throw INIException(2, "you may not mix normal and +- ops in bitstring lists");
			}
			if (!sawPlain)
			{
				out.fill(0);
			}
			sawPlain = true;
		}
		const int bit = ModelCondition::indexOf(token);
		if (bit < 0)
		{
			throw INIException(2, "unknown model condition %s", token.c_str());
		}
		const std::uint32_t mask = std::uint32_t(1) << (bit & 31);
		if (set)
		{
			out[(size_t)bit >> 5] |= mask;
		}
		else
		{
			out[(size_t)bit >> 5] &= ~mask;
		}
	}
}

bool anyBits(const std::array<std::uint32_t, 19> &bits)
{
	for (std::uint32_t word : bits)
	{
		if (word)
		{
			return true;
		}
	}
	return false;
}

bool anyKindOf(const KindOfMaskType &a, const KindOfMaskType &b)
{
	for (size_t i = 0; i < a.size(); ++i)
	{
		if (a[i] & b[i])
		{
			return true;
		}
	}
	return false;
}

void parseSpawnerTriggerField(INI *ini, void *instance, void *, const void *)
{
	auto &triggers = static_cast<SpawnedModelConditionCreateModuleData *>(instance)->m_spawnerTriggers;
	if (triggers.size() >= 75)
	{
		throw INIException(1, "parseUpgradeCreation: Too many triggers, can only have %d.", 75);
	}
	SpawnerModelConditionTrigger trigger;
	while (const char *key = ini->getNextTokenOrNull(ini->getSepsColon()))
	{
		const char *value = ini->getNextTokenOrNull(ini->getSepsColon());
		if (!value)
		{
			break;
		}
		if (std::string_view(key) == "UNIT")
		{
			trigger.unit = value;
		}
		else if (std::string_view(key) == "NEWMODELCONDITION")
		{
			parseModelConditionText(value, trigger.newModelCondition);
		}
		else if (std::string_view(key) == "FX")
		{
			trigger.fx = value;
		}
		else if (std::string_view(key) == "SPAWNERMODELCONDITION")
		{
			parseModelConditionText(value, trigger.spawnerModelCondition);
		}
	}
	if (!trigger.unit.empty() && anyBits(trigger.newModelCondition))
	{
		triggers.push_back(std::move(trigger));
	}
}

template <class T>
void addFlags(StateHasher &hasher, const T &words)
{
	for (std::uint32_t word : words)
	{
		hasher.addU32(word);
	}
}

const char *const *stealthConditionNames()
{
	return StealthUpdateModuleData::forbiddenConditionNames();
}

const FieldParse kOneRingFields[] = {
	{ "SpecialObjectName", INI::parseAsciiString, nullptr, (int)offsetof(OneRingPenaltyUpdateModuleData, m_specialObjectName) },
	{ "RingTimeBeforeSpawning", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(OneRingPenaltyUpdateModuleData, m_ringTimeBeforeSpawning) },
	{ "TimeSpentRoamingAround", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(OneRingPenaltyUpdateModuleData, m_timeSpentRoamingAround) },
	{ "TimeRingPowerSuppressed", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(OneRingPenaltyUpdateModuleData, m_timeRingPowerSuppressed) },
	{ "StartingDistanceFromMe", INI::parseReal, nullptr, (int)offsetof(OneRingPenaltyUpdateModuleData, m_startingDistanceFromMe) },
	{ "TimeFrozenFromPenalty", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(OneRingPenaltyUpdateModuleData, m_timeFrozenFromPenalty) },
	{ "DiscoveredSound", parseDiscoveredSound, nullptr, (int)offsetof(OneRingPenaltyUpdateModuleData, m_discoveredSound) },
	{ nullptr, nullptr, nullptr, 0 }
};

const FieldParse kFreeLifeFields[] = {
	// RW 0xC727F8 (fn 0x42EEFA) / BFME2 0x004C184B: INI::parsePercentToReal stores percent-form values (e.g. 25% / 25) as 0.25.
	{ "FreeLifeHealthPercent", INI::parsePercentToReal, nullptr, (int)offsetof(FreeLifeBodyModuleData, m_freeLifeHealthPercent) },
	{ "FreeLifeTime", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(FreeLifeBodyModuleData, m_freeLifeTime) },
	{ "FreeLifeInvincible", INI::parseBool, nullptr, (int)offsetof(FreeLifeBodyModuleData, m_freeLifeInvincible) },
	{ "FreeLifeAnimAndDuration", parseAnimAndDuration<FreeLifeBodyModuleData>, nullptr, 0 },
	{ "FreeLifePrerequisiteUpgrade", INI::parseAsciiString, nullptr, (int)offsetof(FreeLifeBodyModuleData, m_freeLifePrerequisiteUpgrade) },
	{ nullptr, nullptr, nullptr, 0 }
};

const FieldParse kRainFields[] = {
	{ "StartRainTime", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(RainOfFireUpdateModuleData, m_startRainTime) },
	{ "DarknessFadeTime", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(RainOfFireUpdateModuleData, m_darknessFadeTime) },
	{ "RainEmitterHeight", INI::parsePositiveNonZeroReal, nullptr, (int)offsetof(RainOfFireUpdateModuleData, m_rainEmitterHeight) },
	{ "DarknessLevel", INI::parsePositiveNonZeroReal, nullptr, (int)offsetof(RainOfFireUpdateModuleData, m_darknessLevel) },
	{ "JitterRadius", INI::parseReal, nullptr, (int)offsetof(RainOfFireUpdateModuleData, m_jitterRadius) },
	{ "DPSMin", INI::parsePositiveNonZeroReal, nullptr, (int)offsetof(RainOfFireUpdateModuleData, m_dpsMin) },
	{ "DPSMax", INI::parsePositiveNonZeroReal, nullptr, (int)offsetof(RainOfFireUpdateModuleData, m_dpsMax) },
	{ "DPSRampupTime", INI::parseDurationReal, nullptr, (int)offsetof(RainOfFireUpdateModuleData, m_dpsRampupTime) },
	{ "RainOffset", INI::parseCoord2D, nullptr, (int)offsetof(RainOfFireUpdateModuleData, m_rainOffset) },
	{ nullptr, nullptr, nullptr, 0 }
};

const FieldParse kBroadcastFields[] = {
	{ "AllowKindOf", ParseKindOfMask, nullptr, (int)offsetof(BroadcastStealthUpdateModuleData, m_allowKindOf) },
	{ "Radius", INI::parseReal, nullptr, (int)offsetof(BroadcastStealthUpdateModuleData, m_radius) },
	{ "DelayBetweenUpdates", INI::parseInt, nullptr, (int)offsetof(BroadcastStealthUpdateModuleData, m_delayBetweenUpdates) },
	{ "PersistantConditions", INI::parseBitString32, stealthConditionNames(), (int)offsetof(BroadcastStealthUpdateModuleData, m_persistantConditions) },
	{ nullptr, nullptr, nullptr, 0 }
};

const FieldParse kSpawnerFields[] = {
	{ "SpawnerTrigger", parseSpawnerTriggerField, nullptr, 0 },
	{ nullptr, nullptr, nullptr, 0 }
};

const FieldParse kCreateObjectDieEldestFields[] = {
	{ "ObjectFilter", ParseObjectFilter, nullptr, (int)offsetof(CreateObjectDieIfEldestKindofModuleData, m_objectFilter) },
	{ nullptr, nullptr, nullptr, 0 }
};

const FieldParse kStatusBitsEldestFields[] = {
	{ "ObjectFilter", ParseObjectFilter, nullptr, (int)offsetof(StatusBitsUpgradeIfEldestKindofModuleData, m_objectFilter) },
	{ nullptr, nullptr, nullptr, 0 }
};
} // namespace

void OneRingPenaltyUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kOneRingFields);
}
void FreeLifeBodyModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	RespawnBodyModuleData::buildFieldParse(p);
	p.add(kFreeLifeFields);
}
void RainOfFireUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kRainFields);
}
void BroadcastStealthUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	UpgradeModuleData::buildBaseFieldParse(p);
	p.add(kBroadcastFields);
}
void SpawnedModelConditionCreateModuleData::buildFieldParse(MultiIniFieldParse &p) { p.add(kSpawnerFields); }
void SpawnedModelConditionCreateModuleData::parseSpawnerTrigger(INI *ini, void *instance, void *store, const void *userData)
{
	parseSpawnerTriggerField(ini, instance, store, userData);
}
void CreateObjectDieIfEldestKindofModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	CreateObjectDieModuleData::buildFieldParse(p);
	p.add(kCreateObjectDieEldestFields);
}
void StatusBitsUpgradeIfEldestKindofModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	StatusBitsUpgradeModuleData::buildFieldParse(p);
	p.add(kStatusBitsEldestFields);
}

OneRingPenaltyUpdate::OneRingPenaltyUpdate(Thing *thing, const OneRingPenaltyUpdateModuleData *data)
	: UpdateModule(thing, data)
	, m_data(data)
{
	setWakeFrame(getObject(), UPDATE_SLEEP_NONE);
}

void OneRingPenaltyUpdate::spawnSpecialObject()
{
	Object *owner = getObject();
	GameLogic &logic = owner->logic();
	const ThingTemplate *tmpl = logic.things().findTemplate(m_data->m_specialObjectName);
	Player *neutral = logic.players().getNeutralPlayer();
	if (!tmpl)
	{
		logic.reportError("OneRingPenaltyUpdate of " + owner->getTemplate()->getName() + ": SpecialObjectName '" + m_data->m_specialObjectName
		                  + "' is not a template: ring penalty object cannot spawn");
		return;
	}
	Team *team = neutral ? neutral->getDefaultTeam() : owner->getTeam();
	Object *made = logic.newObject(tmpl, team, ObjectStatusMaskType{});
	if (!made)
	{
		return;
	}
	m_specialObject = made->getID();
	const float angle = logic.random().getValueReal(-kPi, kPi, "OneRingPenaltyUpdate.cpp", 0xDA);
	const float dx = SimMath::mulf32(SimMath::cosf32(angle), m_data->m_startingDistanceFromMe);
	const float dy = SimMath::mulf32(SimMath::sinf32(angle), m_data->m_startingDistanceFromMe);
	Coord3D pos = *owner->getPosition();
	pos.x = SimMath::addf32(pos.x, dx);
	pos.y = SimMath::addf32(pos.y, dy);
	pos.z = logic.getGroundHeight(pos.x, pos.y);
	made->setPosition(&pos);
	m_roamAngle = angle;
}

void OneRingPenaltyUpdate::killSpecialObject()
{
	// RW 0x0089D3F5..0x0089D41A / BFME2 RVA 0x00499C46..0x00499C6B: retail clears m_specialObject (+0x24)
	// only when findObjectByID finds a live object (je skips `and [esi+0x24], 0`).
	Object *object = getObject()->logic().findObjectByID(m_specialObject);
	if (object)
	{
		object->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
		m_specialObject = INVALID_ID;
	}
}

void OneRingPenaltyUpdate::startPenalty()
{
	// RW 0x0089D41B..0x0089D4C6 / BFME2 RVA 0x00499C6C: m_timeFrozenFromPenalty (+0x1C) is parsed from INI
	// but never read here or in update/updateSpecialObject in either retail binary.
	Object *owner = getObject();
	GameLogic &logic = owner->logic();
	m_ringActiveFrame = 0;
	m_penaltyStartFrame = logic.getFrame();
	if (StealthUpdate *stealth = StealthUpdate::of(*owner); stealth && stealth->ringWorn())
	{
		stealth->toggleRing();
		owner->setStatus((unsigned)CombatNames::status("CAN_STEALTH"), false);
		EmotionTrackerUpdate::requestEmotion(*owner, 5, nullptr, 1);
		if (!m_data->m_discoveredSound.empty())
		{
			logic.fxEvents().emit(FXEventLog::objectEvent(FXEvent::OBJECT_SOUND, "OneRingPenaltyUpdate", logic.getFrame(), m_data->m_discoveredSound, *owner));
		}
	}
	killSpecialObject();
}

void OneRingPenaltyUpdate::endPenalty()
{
	m_penaltyStartFrame = 0;
	getObject()->setStatus((unsigned)CombatNames::status("CAN_STEALTH"), true);
}

void OneRingPenaltyUpdate::updateSpecialObject()
{
	Object *owner = getObject();
	GameLogic &logic = owner->logic();
	Object *special = logic.findObjectByID(m_specialObject);
	const std::uint32_t frame = logic.getFrame();
	const std::uint32_t start = m_ringActiveFrame + m_data->m_ringTimeBeforeSpawning;
	const std::uint32_t end = start + m_data->m_timeSpentRoamingAround;
	if (frame >= end)
	{
		if (special)
		{
			special->setPosition(owner->getPosition());
		}
		startPenalty();
		return;
	}
	AIUpdateInterface *ai = special ? special->getAIUpdateInterface() : nullptr;
	if (!special || !ai || !ai->isIdle())
	{
		return;
	}
	const float turn = logic.random().getValueReal(-kHalfPi, kHalfPi, "OneRingPenaltyUpdate.cpp", 0xBD);
	m_roamAngle = SimMath::addf32(m_roamAngle, turn);
	const std::uint32_t elapsed = frame - start;
	float distance = m_data->m_startingDistanceFromMe;
	if (elapsed != 0)
	{
		const float span = SimMath::sseFromInt32(end - start);
		const float elapsedF = SimMath::sseFromInt32(elapsed);
		const float startDistance = m_data->m_startingDistanceFromMe;
		const float finishDistance = SimMath::mulf32(startDistance, 0.5f);
		const float ratio = SimMath::divf32(elapsedF, span);
		distance = SimMath::addf32(startDistance, SimMath::mulf32(ratio, SimMath::subf32(finishDistance, startDistance)));
	}
	Coord3D pos = *owner->getPosition();
	pos.x = SimMath::addf32(pos.x, SimMath::mulf32(SimMath::cosf32(m_roamAngle), distance));
	pos.y = SimMath::addf32(pos.y, SimMath::mulf32(SimMath::sinf32(m_roamAngle), distance));
	pos.z = logic.getGroundHeight(pos.x, pos.y);
	ai->aiMoveToPosition(pos, CMD_FROM_AI);
}

UpdateSleepTime OneRingPenaltyUpdate::update()
{
	Object *owner = getObject();
	StealthUpdate *stealth = StealthUpdate::of(*owner);
	const bool active = owner->testStatus((unsigned)CombatNames::status("STEALTHED")) && stealth && stealth->ringWorn();
	const std::uint32_t frame = owner->logic().getFrame();
	if (m_penaltyStartFrame != 0 && frame > m_penaltyStartFrame + m_data->m_timeRingPowerSuppressed)
	{
		endPenalty();
	}
	else if (m_ringActiveFrame == 0)
	{
		if (active)
		{
			m_ringActiveFrame = frame;
		}
	}
	else if (!active)
	{
		m_ringActiveFrame = 0;
		if (m_specialObject != INVALID_ID)
		{
			killSpecialObject();
		}
	}
	else if (m_specialObject != INVALID_ID)
	{
		updateSpecialObject();
	}
	else if (frame > m_ringActiveFrame + m_data->m_ringTimeBeforeSpawning)
	{
		spawnSpecialObject();
	}
	return UPDATE_SLEEP(LOGICFRAMES_PER_SECOND);
}

void OneRingPenaltyUpdate::onDie(const DieModuleInterface::Event &) { killSpecialObject(); }

void OneRingPenaltyUpdate::crc(StateHasher &hasher) const
{
	UpdateModule::crc(hasher);
	hasher.addU32(m_specialObject);
	hasher.addU32(m_ringActiveFrame);
	hasher.addFloat(m_roamAngle);
	hasher.addU32(m_penaltyStartFrame);
}

// OpenBFME native snapshot (S-4190). Version 2: UpdateModule block, tracked ring object, ring activation frame, roam angle and penalty start frame.
// Version 1 is the pre-port UnportedUpdateModule shell (UpdateModule block + dropped call count): resets ring penalty fields to constructor defaults.
void OneRingPenaltyUpdate::xfer(Xfer &x)
{
	XferVersion version{ 1, 2 };
	x.xferVersion(version);
	xferUpdateModule(x);
	if (version.current < 2)
	{
		std::uint32_t shellCalls = 0;
		x.xferUnsignedInt(&shellCalls);
		m_specialObject = INVALID_ID;
		m_ringActiveFrame = 0;
		m_roamAngle = 0.0f;
		m_penaltyStartFrame = 0;
		return;
	}
	x.xferObjectID(&m_specialObject);
	x.xferUnsignedInt(&m_ringActiveFrame);
	x.xferReal(&m_roamAngle);
	x.xferUnsignedInt(&m_penaltyStartFrame);
}

void OneRingPenaltyUpdate::registerClass(ModuleFactory &modules) { bindRuntime<OneRingPenaltyUpdate, OneRingPenaltyUpdateModuleData>(modules, "OneRingPenaltyUpdate"); }

void OathbreakerBody::attemptDamage(DamageInfo &info)
{
	Object *source = getObject()->logic().findObjectByID(info.m_input.m_sourceID);
	if (!source)
	{
		return;
	}
	const int hero = CombatNames::kindOf("HERO");
	const int projectile = CombatNames::kindOf("PROJECTILE");
	if (source->isKindOf(projectile))
	{
		Object *producer = getObject()->logic().findObjectByID(source->getProducerID());
		if (!producer || !producer->isKindOf(hero))
		{
			return;
		}
	}
	else if (!source->isKindOf(hero))
	{
		return;
	}
	ActiveBody::attemptDamage(info);
}

// OpenBFME native snapshot (S-4190). Version 2: ActiveBody's health, damage and body state.
// Version 1 is the pre-port UnportedBehaviorModule shell (BehaviorModule block only): resets ActiveBody state to defaults.
void OathbreakerBody::xfer(Xfer &x)
{
	XferVersion version{ 1, 2 };
	x.xferVersion(version);
	if (version.current < 2)
	{
		xferBehaviorModule(x);
		resetActiveBody();
		return;
	}
	ActiveBody::xfer(x);
}

void OathbreakerBody::registerClass(ModuleFactory &modules) { bindRuntime<OathbreakerBody, ActiveBodyModuleData>(modules, "OathbreakerBody"); }

FreeLifeBody::FreeLifeBody(Thing *thing, const FreeLifeBodyModuleData *data)
	: RespawnBody(thing, data)
	, m_data(data)
	, m_ignoreDamageWithModelCondition(data->m_freeLifeInvincible)
	, m_freeLifeHealthRatio(data->m_freeLifeHealthPercent)
	, m_freeLifeCooldownFrames(data->m_freeLifeTime)
{
}

// RW 0x008C5AE6 / BFME2 RVA 0x004C193C: ignore incoming damage while FreeLifeInvincible is set and the free-life anim condition is active.
void FreeLifeBody::attemptDamage(DamageInfo &info)
{
	if (m_ignoreDamageWithModelCondition && m_data->m_freeLifeAnimCondition >= 0 &&
		getObject()->testModelCondition(m_data->m_freeLifeAnimCondition))
	{
		return;
	}
	RespawnBody::attemptDamage(info);
}

void FreeLifeBody::internalChangeHealth(float delta)
{
	Object *obj = getObject();
	Player *player = obj->getControllingPlayer();
	if (!wouldDie(delta) || !(m_freeLifeHealthRatio > 0.0f))
	{
		RespawnBody::internalChangeHealth(delta);
		return;
	}
	if (!m_data->m_freeLifePrerequisiteUpgrade.empty() &&
		!(player && player->hasUpgradeComplete(m_data->m_freeLifePrerequisiteUpgrade)) && !obj->hasUpgrade(m_data->m_freeLifePrerequisiteUpgrade))
	{
		RespawnBody::internalChangeHealth(delta);
		return;
	}
	const std::uint32_t now = obj->logic().getFrame();
	if (m_hasUsedFreeLife && !(now - m_lastFreeLifeFrame > m_freeLifeCooldownFrames))
	{
		RespawnBody::internalChangeHealth(delta);
		return;
	}
	m_hasUsedFreeLife = true;
	m_lastFreeLifeFrame = now;
	if (m_data->m_freeLifeAnimCondition != -1)
	{
		obj->setSpecialModelConditionState(m_data->m_freeLifeAnimCondition, m_data->m_freeLifeAnimFrames);
	}
	setInitialHealthPercent(SimMath::mulf32(m_freeLifeHealthRatio, 100.0f));
	if (DamageInfo *damage = currentDamageInfo())
	{
		if (Object *killer = obj->logic().findObjectByID(damage->m_input.m_sourceID))
		{
			killer->scoreTheKill(*obj, 3);
		}
	}
}

void FreeLifeBody::crc(StateHasher &hasher) const
{
	RespawnBody::crc(hasher);
	hasher.addBool(m_ignoreDamageWithModelCondition);
	hasher.addFloat(m_freeLifeHealthRatio);
	hasher.addBool(m_hasUsedFreeLife);
	hasher.addU32(m_lastFreeLifeFrame);
	hasher.addU32(m_freeLifeCooldownFrames);
}

// OpenBFME native snapshot (S-4190). Version 2: RespawnBody's state and free-life gate/cooldown.
// Version 1 is the pre-port UnportedBehaviorModule shell (BehaviorModule block only): resets body and free-life state to constructor defaults.
void FreeLifeBody::xfer(Xfer &x)
{
	XferVersion version{ 1, 2 };
	x.xferVersion(version);
	if (version.current < 2)
	{
		xferBehaviorModule(x);
		resetActiveBody();
		m_ignoreDamageWithModelCondition = m_data->m_freeLifeInvincible;
		m_freeLifeHealthRatio = m_data->m_freeLifeHealthPercent;
		m_hasUsedFreeLife = false;
		m_lastFreeLifeFrame = 0xFFFFFFFFu;
		m_freeLifeCooldownFrames = m_data->m_freeLifeTime;
		return;
	}
	RespawnBody::xfer(x);
	x.xferBool(&m_ignoreDamageWithModelCondition);
	x.xferReal(&m_freeLifeHealthRatio);
	x.xferBool(&m_hasUsedFreeLife);
	x.xferUnsignedInt(&m_lastFreeLifeFrame);
	x.xferUnsignedInt(&m_freeLifeCooldownFrames);
}

void FreeLifeBody::registerClass(ModuleFactory &modules) { bindRuntime<FreeLifeBody, FreeLifeBodyModuleData>(modules, "FreeLifeBody"); }

RainOfFireUpdate::RainOfFireUpdate(Thing *thing, const RainOfFireUpdateModuleData *data)
	: UpdateModule(thing, data)
	, m_data(data)
	, m_startFrame(thing && thing->asObject() ? thing->asObject()->logic().getFrame() : UPDATE_SLEEP_FOREVER)
	, m_rampup(data->m_dpsRampupTime == 0.0f ? 1.0f : 0.0f)
{
}

void RainOfFireUpdate::setDarkness(float level) { m_darkness = level; }
void RainOfFireUpdate::setScale(float scale) { m_intensity = scale; }
void RainOfFireUpdate::addScale(float delta) { m_intensity = SimMath::addf32(m_intensity, delta); }
float RainOfFireUpdate::lightScale() const
{
	const float strength = SimMath::mulf32(SimMath::mulf32(m_data->m_darknessLevel, m_intensity), m_darkness);
	return SimMath::subf32(1.0f, strength);
}

UpdateSleepTime RainOfFireUpdate::update()
{
	if (!m_data || !getObject())
	{
		return UPDATE_SLEEP_FOREVER;
	}
	GameLogic &logic = getObject()->logic();
	const std::uint32_t elapsed = logic.getFrame() - m_startFrame;
	if (elapsed <= m_data->m_darknessFadeTime)
	{
		const float ratio = m_data->m_darknessFadeTime ? SimMath::divf32(SimMath::sseFromInt32(elapsed), SimMath::sseFromInt32(m_data->m_darknessFadeTime)) : 1.0f;
		setDarkness(ratio);
	}
	if (elapsed < m_data->m_startRainTime)
	{
		return UPDATE_SLEEP_NONE;
	}
	if (m_rampup < 1.0f)
	{
		m_rampup = SimMath::addf32(m_rampup, SimMath::divf32(1.0f, m_data->m_dpsRampupTime));
		if (m_rampup > 1.0f)
		{
			m_rampup = 1.0f;
		}
	}
	// RW 0x008AF9C6 / BFME2 RVA 0x004AC35C: line 125 (0x7d).
	const float rate = logic.random().getValueReal(m_data->m_dpsMin, m_data->m_dpsMax, "RainOfFireUpdate.cpp", 125);
	float pending = SimMath::mulf32(rate, m_intensity);
	pending = SimMath::mulf32(pending, m_rampup);
	pending = SimMath::divf32(pending, (float)LOGICFRAMES_PER_SECOND);
	m_pendingDrops = SimMath::addf32(m_pendingDrops, pending);
	ObjectWeapons *weapons = getObject()->getWeapons();
	const bool hasWeapon = weapons && weapons->weaponInSlot(PRIMARY_WEAPON);
	if (!hasWeapon)
	{
		m_pendingDrops = 0.0f;
	}
	else
	{
		while (m_pendingDrops >= 1.0f)
		{
			// RW 0x008AFA5B..0x008AFAD3 / BFME2 RVA 0x004AC3F1..0x004AC469: retail checks `if (m_jitterRadius > 0.0f)`
			// (`comiss xmm0, 0.0f; jbe +0x6a`) around BOTH jitter draws (lines 142 = 0x8e and 143 = 0x8f), skipping both when JitterRadius <= 0.
			if (m_data->m_jitterRadius > 0.0f)
			{
				logic.random().getValueReal(0.0f, kTwoPi, "RainOfFireUpdate.cpp", 142);
				logic.random().getValueReal(0.0f, m_data->m_jitterRadius, "RainOfFireUpdate.cpp", 143);
			}
			m_pendingDrops = SimMath::subf32(m_pendingDrops, 1.0f);
		}
	}
	return UPDATE_SLEEP_NONE;
}

void RainOfFireUpdate::crc(StateHasher &hasher) const
{
	UpdateModule::crc(hasher);
	hasher.addU32(m_startFrame);
	hasher.addFloat(m_darkness);
	hasher.addFloat(m_intensity);
	hasher.addFloat(m_pendingDrops);
	hasher.addFloat(m_rampup);
}

// OpenBFME native snapshot (S-4190). Version 2: UpdateModule block, start frame and deterministic weather state.
// Version 1 is the pre-port UnportedUpdateModule shell (UpdateModule block + dropped call count): resets weather state to constructor defaults.
void RainOfFireUpdate::xfer(Xfer &x)
{
	XferVersion version{ 1, 2 };
	x.xferVersion(version);
	xferUpdateModule(x);
	if (version.current < 2)
	{
		std::uint32_t shellCalls = 0;
		x.xferUnsignedInt(&shellCalls);
		m_startFrame = getObject() ? getObject()->logic().getFrame() : UPDATE_SLEEP_FOREVER;
		m_darkness = 0.0f;
		m_intensity = 1.0f;
		m_pendingDrops = 0.0f;
		m_rampup = m_data->m_dpsRampupTime == 0.0f ? 1.0f : 0.0f;
		return;
	}
	x.xferUnsignedInt(&m_startFrame);
	x.xferReal(&m_darkness);
	x.xferReal(&m_intensity);
	x.xferReal(&m_pendingDrops);
	x.xferReal(&m_rampup);
}

std::vector<std::string> RainOfFireUpdate::stopLines()
{
	return { "[S-7782] RainOfFireUpdate: retail strike origins read TheTacticalView and the module fires its weapon there (BFME2 entry 0x004AC296 / RW 0x008AF912); simulation does not read camera state, so DPS, ramp-up, pending drops, scale and darkness run deterministically while camera-centered strike placement and weapon impacts are skipped" };
}

void RainOfFireUpdate::registerClass(ModuleFactory &modules) { bindRuntime<RainOfFireUpdate, RainOfFireUpdateModuleData>(modules, "RainOfFireUpdate"); }

BroadcastStealthUpdate::BroadcastStealthUpdate(Thing *thing, const BroadcastStealthUpdateModuleData *data)
	: UpdateModule(thing, data)
	, UpgradeMux(thing ? thing->asObject() : nullptr, data)
	, m_data(data)
{
	// RW 0x008A6AF8 / BFME2 RVA 0x004A347F: wait for upgrade activation when TriggeredBy is configured, otherwise run immediately.
	setWakeFrame(getObject(), m_data->m_activationMask.any() ? UPDATE_SLEEP_FOREVER : UPDATE_SLEEP_NONE);
}

BroadcastStealthUpdate::~BroadcastStealthUpdate() { clearStealthOverrides(); }
void BroadcastStealthUpdate::onDelete() { clearStealthOverrides(); }
void BroadcastStealthUpdate::upgradeImplementation() { setWakeFrame(getObject(), UPDATE_SLEEP_NONE); }
void BroadcastStealthUpdate::processUpgradeRemoval()
{
	clearStealthOverrides();
	setWakeFrame(getObject(), UPDATE_SLEEP_FOREVER);
}

void BroadcastStealthUpdate::clearStealthOverrides()
{
	GameLogic &logic = getObject()->logic();
	for (ObjectID id : m_stealthedObjects)
	{
		if (Object *obj = logic.findObjectByID(id))
		{
			if (StealthUpdate *stealth = StealthUpdate::of(*obj))
			{
				if (stealth->data()->m_stealthForbiddenConditions & 0x400u)
				{
					if (Object *horde = obj->getHordeObject(false))
					{
						if (StealthUpdate *hordeStealth = StealthUpdate::of(*horde))
						{
							stealth = hordeStealth;
						}
					}
				}
				stealth->clearStealthLevelOverride();
			}
		}
	}
	m_stealthedObjects.clear();
}

void BroadcastStealthUpdate::applyStealthOverride(Object &obj)
{
	StealthUpdate *stealth = StealthUpdate::of(obj);
	if (!stealth)
	{
		return;
	}
	unsigned level = stealth->data()->m_stealthForbiddenConditions;
	if (level & 0x400u)
	{
		if (Object *horde = obj.getHordeObject(false))
		{
			if (StealthUpdate *hordeStealth = StealthUpdate::of(*horde))
			{
				stealth = hordeStealth;
				level = stealth->data()->m_stealthForbiddenConditions;
			}
		}
	}
	stealth->setStealthLevelOverride(level & m_data->m_persistantConditions);
}

UpdateSleepTime BroadcastStealthUpdate::update()
{
	clearStealthOverrides();
	if (m_data->m_activationMask.any() && !isAlreadyUpgraded())
	{
		return UPDATE_SLEEP_FOREVER;
	}
	Object *self = getObject();
	GameLogic &logic = self->logic();
	PartitionFilterFn allowed([&](Object &candidate) {
		return &candidate != self && !candidate.isEffectivelyDead() && candidate.isOffMap() == self->isOffMap() &&
			self->getRelationship(candidate) == ALLIES && anyKindOf(candidate.getKindOf(), m_data->m_allowKindOf);
	});
	for (const PartitionHit &hit : logic.partition().iterateObjectsInRange(*self->getPosition(), m_data->m_radius, FROM_CENTER_2D, { &allowed }, ITER_FASTEST))
	{
		m_stealthedObjects.push_back(hit.object->getID());
	}
	for (ObjectID id : m_stealthedObjects)
	{
		if (Object *obj = logic.findObjectByID(id))
		{
			applyStealthOverride(*obj);
		}
	}
	return UPDATE_SLEEP(m_data->m_delayBetweenUpdates);
}

void BroadcastStealthUpdate::crc(StateHasher &hasher) const
{
	UpdateModule::crc(hasher);
	crcMux(hasher);
	for (ObjectID id : m_stealthedObjects)
	{
		hasher.addU32(id);
	}
}

// OpenBFME native snapshot (S-4190). Version 2: UpdateModule block, upgrade mux state and affected object IDs.
// Version 1 is the pre-port UnportedUpdateModule shell (UpdateModule block + dropped call count): clears overrides and leaves upgrade unexecuted.
void BroadcastStealthUpdate::xfer(Xfer &x)
{
	XferVersion version{ 1, 2 };
	x.xferVersion(version);
	xferUpdateModule(x);
	if (x.isLoading())
	{
		clearStealthOverrides();
	}
	if (version.current < 2)
	{
		std::uint32_t shellCalls = 0;
		x.xferUnsignedInt(&shellCalls);
		setUpgradeExecuted(false);
		return;
	}
	xferMux(x);
	SnapshotXfer::ids(x, m_stealthedObjects);
	if (x.isLoading())
	{
		for (ObjectID id : m_stealthedObjects)
		{
			if (Object *obj = getObject()->logic().findObjectByID(id))
			{
				applyStealthOverride(*obj);
			}
		}
	}
}

void BroadcastStealthUpdate::registerClass(ModuleFactory &modules) { bindRuntime<BroadcastStealthUpdate, BroadcastStealthUpdateModuleData>(modules, "BroadcastStealthUpdate"); }

SpawnedModelConditionCreate::SpawnedModelConditionCreate(Thing *thing, const SpawnedModelConditionCreateModuleData *data)
	: BehaviorModule(thing, data)
{
}

// OpenBFME native snapshot (S-4190): version 1 + BehaviorModule block, matching the pre-port UnportedBehaviorModule shell verbatim.
void SpawnedModelConditionCreate::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	xferBehaviorModule(x);
}

void SpawnedModelConditionCreate::applySpawnerTrigger(const Object *spawner)
{
	if (!spawner)
	{
		return;
	}
	Object *created = getObject();
	const UpgradeMaskType upgrades = spawner->getUpgradeMask();
	for (const SpawnerModelConditionTrigger &trigger : static_cast<const SpawnedModelConditionCreateModuleData *>(getModuleData())->m_spawnerTriggers)
	{
		if (trigger.unit != spawner->getTemplate()->getName())
		{
			continue;
		}
		if (anyBits(trigger.spawnerModelCondition))
		{
			bool found = false;
			for (size_t i = 0; i < trigger.spawnerModelCondition.size(); ++i)
			{
				if (spawner->getModelConditionBits()[i] & trigger.spawnerModelCondition[i])
				{
					found = true;
					break;
				}
			}
			if (!found)
			{
				// Retail early return on the first UNIT match whose SPAWNERMODELCONDITION is unsatisfied (RW 0x007A79FB -> 0x007A7A63 / BFME2 RVA 0x003A466D -> 0x003A46D4).
				return;
			}
		}
		created->clearAndSetModelConditionFlags(Object::ModelConditionBits{}, trigger.newModelCondition);
		if (!trigger.fx.empty())
		{
			created->logic().fxEvents().emit(FXEventLog::objectEvent(FXEvent::OBJECT_FX, "SpawnedModelConditionCreate", created->logic().getFrame(), trigger.fx, *created));
		}
		created->flushDrawableModelConditions();
		if (upgrades.any())
		{
			created->friend_orUpgradeMask(upgrades);
			created->updateUpgradeModules();
		}
		return;
	}
}

void SpawnedModelConditionCreate::registerClass(ModuleFactory &modules) { bindRuntime<SpawnedModelConditionCreate, SpawnedModelConditionCreateModuleData>(modules, "SpawnedModelConditionCreate"); }

// Matches retail verbatim in both editions (BFME2 addresses are RVAs from ImageBase 0x00400000):
//   * RW 0x00888E97..0x00888EE5 / BFME2 RVA 0x00485C19..0x00485C67: iterates only self's controlling player's team prototypes (player + 0x34C / + 0x32C) in team order.
//   * RW 0x00888C2D..0x00888C30 / BFME2 RVA 0x004859AF..0x004859B2: callback passes NULL as the second argument to ObjectFilter::test(candidate, NULL).
//   * RW 0x00888C39..0x00888C52 / BFME2 RVA 0x004859BB..0x004859D4: looks up only the caller's concrete module class via Object::findModule(key) -> getEldestKindofCheck().
bool EldestKindofCheck::isEldest(const Object &selfObject, const EldestKindofCheckData &data, const char *moduleClassName) const
{
	const Object *self = &selfObject;
	GameLogic &logic = self->logic();
	const Player *owner = self->getControllingPlayer();
	if (!owner)
	{
		return false;
	}
	const Object *eldest = nullptr;
	std::uint32_t earliest = 0xFFFFFFFFu;
	for (const auto &prototype : logic.players().teams().prototypes())
	{
		if (prototype->getControllingPlayer() != owner)
		{
			continue;
		}
		for (Team *team : prototype->teams())
		{
			for (Object *candidate = team->getFirstMember(); candidate; candidate = candidate->friend_teamNext())
			{
				if (!ObjectFilterMatch::allows(logic, data.m_objectFilter, *candidate, nullptr))
				{
					continue;
				}
				auto *module = dynamic_cast<EldestKindofCheck *>(candidate->findModule(moduleClassName));
				if (module && module->m_creationFrame < earliest)
				{
					earliest = module->m_creationFrame;
					eldest = candidate;
				}
			}
		}
	}
	return eldest && eldest->getID() == self->getID();
}

EldestKindofCheckData::EldestKindofCheckData()
	: m_objectFilter(ObjectFilter::none(KindOfMaskType{}, KindOfMaskType{}))
{
}

// Saves the shared eldest-comparison creation frame (RW 0x00888E36 / BFME2 RVA 0x00485BB8: version 1 + creation frame).
void EldestKindofCheck::xferCreationFrame(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	x.xferUnsignedInt(&m_creationFrame);
}

CreateObjectDieIfEldestKindof::CreateObjectDieIfEldestKindof(Thing *thing, const CreateObjectDieIfEldestKindofModuleData *data)
	: CreateObjectDie(thing, data)
	, EldestKindofCheck(thing && thing->asObject() ? thing->asObject()->logic().getFrame() : 0u)
{
}

void CreateObjectDieIfEldestKindof::onDie(const DieModuleInterface::Event &event)
{
	const auto *data = static_cast<const CreateObjectDieIfEldestKindofModuleData *>(getModuleData());
	if (isEldest(*getObject(), *data, "CreateObjectDieIfEldestKindof"))
	{
		CreateObjectDie::onDie(event);
	}
}

void CreateObjectDieIfEldestKindof::crc(StateHasher &hasher) const
{
	CreateObjectDie::crc(hasher);
	hasher.addU32(m_creationFrame);
}

// OpenBFME native snapshot (S-4190). Version 2: CreateObjectDie's state and the eldest comparison's creation frame.
// Version 1 is the pre-port UnportedBehaviorModule shell (BehaviorModule block only): resets created count and creation frame.
void CreateObjectDieIfEldestKindof::xfer(Xfer &x)
{
	XferVersion version{ 1, 2 };
	x.xferVersion(version);
	if (version.current < 2)
	{
		xferBehaviorModule(x);
		resetCreatedCount();
		m_creationFrame = getObject() ? getObject()->logic().getFrame() : 0u;
		return;
	}
	CreateObjectDie::xfer(x);
	xferCreationFrame(x);
}

void CreateObjectDieIfEldestKindof::registerClass(ModuleFactory &modules)
{
	bindRuntime<CreateObjectDieIfEldestKindof, CreateObjectDieIfEldestKindofModuleData>(modules, "CreateObjectDieIfEldestKindof");
}

StatusBitsUpgradeIfEldestKindof::StatusBitsUpgradeIfEldestKindof(Thing *thing, const StatusBitsUpgradeIfEldestKindofModuleData *data)
	: StatusBitsUpgrade(thing, data)
	, EldestKindofCheck(thing && thing->asObject() ? thing->asObject()->logic().getFrame() : 0u)
{
}

bool StatusBitsUpgradeIfEldestKindof::wouldUpgrade(const UpgradeMaskType &mask) const
{
	return isEldest(*getObject(), *static_cast<const StatusBitsUpgradeIfEldestKindofModuleData *>(getModuleData()), "StatusBitsUpgradeIfEldestKindof") &&
		UpgradeMux::wouldUpgrade(mask);
}

void StatusBitsUpgradeIfEldestKindof::crc(StateHasher &hasher) const
{
	StatusBitsUpgrade::crc(hasher);
	hasher.addU32(m_creationFrame);
}

// OpenBFME native snapshot (S-4190). Version 2: StatusBitsUpgrade's state and the eldest comparison's creation frame.
// Version 1 is the pre-port UnportedBehaviorModule shell (BehaviorModule block only): loads unexecuted and marks for UpgradeModule::finishShellLoad.
void StatusBitsUpgradeIfEldestKindof::xfer(Xfer &x)
{
	XferVersion version{ 1, 2 };
	x.xferVersion(version);
	if (version.current < 2)
	{
		xferBehaviorModule(x);
		loadedFromShell();
		m_creationFrame = getObject() ? getObject()->logic().getFrame() : 0u;
		return;
	}
	StatusBitsUpgrade::xfer(x);
	xferCreationFrame(x);
}

void StatusBitsUpgradeIfEldestKindof::registerClass(ModuleFactory &modules)
{
	bindRuntime<StatusBitsUpgradeIfEldestKindof, StatusBitsUpgradeIfEldestKindofModuleData>(modules, "StatusBitsUpgradeIfEldestKindof");
}
