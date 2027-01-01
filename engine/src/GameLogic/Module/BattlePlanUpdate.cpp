// OpenBFME. GPL-3.0.
// BFME2 update state transitions: 0x0049862B.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/BattlePlanUpdate.h"

#include "Common/AsciiString.h"
#include "Common/INI.h"
#include "Common/INIException.h"
#include "Common/SpecialPower.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Xfer.h"
#include "GameLogic/Module/SpecialPowerModules.h"
#include "GameLogic/ContainParseHooks.h"
#include "GameLogic/BitFlags.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SnapshotXfer.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
// Exact 31-entry null-terminated list read by parseIndexList in both binaries (RW 0x00DB05EC / BFME2 0x00DCB3FC;
// EA omitted the terminator after ADD_CURRENT_HEALTH_TOO so the array runs through INVULNERABLE).
const char *const kMaxHealthChangeNames[] = {
	"SAME_CURRENTHEALTH", "PRESERVE_RATIO", "ADD_CURRENT_HEALTH_TOO",
	"ATTRIBUTE_NONE", "ARMOR", "DAMAGE_ADD", "DAMAGE_MULT", "RESIST_FEAR", "RESIST_TERROR",
	"EXPERIENCE", "RANGE", "SPEED", "CRUSH_DECELERATE", "RESIST_KNOCKBACK", "SPELL_DAMAGE",
	"RECHARGE_TIME", "PRODUCTION", "HEALTH", "HEALTH_MULT", "VISION", "BOUNTY_PERCENTAGE",
	"MINIMUM_CRUSH_VELOCITY", "AUTO_HEAL", "SHROUD_CLEARING", "RATE_OF_FIRE",
	"DAMAGE_STRUCTURE_BOUNTY_ADD", "CRUSHER_LEVEL", "COMMAND_POINT_BONUS",
	"CRUSHABLE_LEVEL", "CRUSHED_DECELERATE", "INVULNERABLE", nullptr
};
void parseAudioEventRTS(INI *ini, void *, void *store, const void *)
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
void parseSpecialPowerTemplate(INI *ini, void *instance, void *, const void *)
{
	BattlePlanUpdateModuleData *data = static_cast<BattlePlanUpdateModuleData *>(instance);
	data->m_specialPowerTemplateName = ini->getNextToken();
	data->m_specialPowerTemplate = TheSpecialPowerStore ? TheSpecialPowerStore->findSpecialPowerTemplate(data->m_specialPowerTemplateName) : nullptr;
}
const FieldParse kBattlePlanFields[] = {
	{ "SpecialPowerTemplate", parseSpecialPowerTemplate, nullptr, 0 },
	{ "BombardmentPlanAnimationTime", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(BattlePlanUpdateModuleData, m_bombardmentPlanAnimationFrames) },
	{ "HoldTheLinePlanAnimationTime", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(BattlePlanUpdateModuleData, m_holdTheLinePlanAnimationFrames) },
	{ "SearchAndDestroyPlanAnimationTime", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(BattlePlanUpdateModuleData, m_searchAndDestroyPlanAnimationFrames) },
	{ "TransitionIdleTime", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(BattlePlanUpdateModuleData, m_transitionIdleFrames) },
	{ "BombardmentPlanUnpackSoundName", parseAudioEventRTS, nullptr, (int)offsetof(BattlePlanUpdateModuleData, m_bombardmentSounds) },
	{ "BombardmentPlanPackSoundName", parseAudioEventRTS, nullptr, (int)(offsetof(BattlePlanUpdateModuleData, m_bombardmentSounds) + sizeof(std::string)) },
	{ "BombardmentMessageLabel", INI::parseAsciiString, nullptr, (int)offsetof(BattlePlanUpdateModuleData, m_bombardmentMessageLabel) },
	{ "BombardmentAnnouncementName", parseAudioEventRTS, nullptr, (int)(offsetof(BattlePlanUpdateModuleData, m_bombardmentSounds) + sizeof(std::string) * 2) },
	{ "SearchAndDestroyPlanUnpackSoundName", parseAudioEventRTS, nullptr, (int)offsetof(BattlePlanUpdateModuleData, m_searchAndDestroySounds) },
	{ "SearchAndDestroyPlanIdleLoopSoundName", parseAudioEventRTS, nullptr, (int)(offsetof(BattlePlanUpdateModuleData, m_searchAndDestroySounds) + sizeof(std::string)) },
	{ "SearchAndDestroyPlanPackSoundName", parseAudioEventRTS, nullptr, (int)(offsetof(BattlePlanUpdateModuleData, m_searchAndDestroySounds) + sizeof(std::string) * 2) },
	{ "SearchAndDestroyMessageLabel", INI::parseAsciiString, nullptr, (int)offsetof(BattlePlanUpdateModuleData, m_searchAndDestroyMessageLabel) },
	{ "SearchAndDestroyAnnouncementName", parseAudioEventRTS, nullptr, (int)(offsetof(BattlePlanUpdateModuleData, m_searchAndDestroySounds) + sizeof(std::string) * 3) },
	{ "HoldTheLinePlanUnpackSoundName", parseAudioEventRTS, nullptr, (int)offsetof(BattlePlanUpdateModuleData, m_holdTheLineSounds) },
	{ "HoldTheLinePlanPackSoundName", parseAudioEventRTS, nullptr, (int)(offsetof(BattlePlanUpdateModuleData, m_holdTheLineSounds) + sizeof(std::string)) },
	{ "HoldTheLineMessageLabel", INI::parseAsciiString, nullptr, (int)offsetof(BattlePlanUpdateModuleData, m_holdTheLineMessageLabel) },
	{ "HoldTheLineAnnouncementName", parseAudioEventRTS, nullptr, (int)(offsetof(BattlePlanUpdateModuleData, m_holdTheLineSounds) + sizeof(std::string) * 2) },
	{ "ValidMemberKindOf", ParseKindOfMask, nullptr, (int)offsetof(BattlePlanUpdateModuleData, m_validMemberKindOf) },
	{ "InvalidMemberKindOf", ParseKindOfMask, nullptr, (int)offsetof(BattlePlanUpdateModuleData, m_invalidMemberKindOf) },
	{ "BattlePlanChangeParalyzeTime", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(BattlePlanUpdateModuleData, m_battlePlanParalyzeFrames) },
	{ "HoldTheLinePlanArmorDamageScalar", INI::parseReal, nullptr, (int)offsetof(BattlePlanUpdateModuleData, m_holdTheLineArmorDamageScalar) },
	{ "SearchAndDestroyPlanSightRangeScalar", INI::parseReal, nullptr, (int)offsetof(BattlePlanUpdateModuleData, m_searchAndDestroySightRangeScalar) },
	{ "StrategyCenterSearchAndDestroySightRangeScalar", INI::parseReal, nullptr, (int)offsetof(BattlePlanUpdateModuleData, m_strategyCenterSearchAndDestroySightRangeScalar) },
	{ "StrategyCenterSearchAndDestroyDetectsStealth", INI::parseBool, nullptr, (int)offsetof(BattlePlanUpdateModuleData, m_strategyCenterSearchAndDestroyDetectsStealth) },
	{ "StrategyCenterHoldTheLineMaxHealthScalar", INI::parseReal, nullptr, (int)offsetof(BattlePlanUpdateModuleData, m_strategyCenterHoldTheLineMaxHealthScalar) },
	{ "StrategyCenterHoldTheLineMaxHealthChangeType", INI::parseIndexList, kMaxHealthChangeNames, (int)offsetof(BattlePlanUpdateModuleData, m_strategyCenterHoldTheLineMaxHealthChangeType) },
	{ "VisionObjectName", INI::parseAsciiString, nullptr, (int)offsetof(BattlePlanUpdateModuleData, m_visionObjectName) },
	{ nullptr, nullptr, nullptr, 0 }
};
}

void BattlePlanUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kBattlePlanFields);
}

void BattlePlanUpdate::registerClass(ModuleFactory &modules)
{
	static const char kName[] = "BattlePlanUpdate";
	modules.bindTypedData<BattlePlanUpdateModuleData>(kName, MODULETYPE_BEHAVIOR);
	modules.bindModuleProc(kName, MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const BattlePlanUpdateModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("BattlePlanUpdate: the module data is not typed");
			}
			return std::make_unique<BattlePlanUpdate>(thing, typed);
		});
}

BattlePlanUpdate::BattlePlanUpdate(Thing *thing, const BattlePlanUpdateModuleData *data)
	: UpdateModule(thing, data)
	, m_data(data)
{
	m_bonuses.validKindOf = data->m_validMemberKindOf;
	m_bonuses.invalidKindOf = data->m_invalidMemberKindOf;
	getObject()->logic().noteStop("[S-7793] BattlePlanUpdate: player-wide army bonuses, troop paralysis, turret control, vision object, radar/audio/message presentation are not applied (BFME2 0x00497AE8 / 0x00497FF3 / 0x00497A4B)");
}

bool BattlePlanUpdate::drivesSpecialPower(const SpecialPowerTemplate *t) const
{
	return t && t == m_data->m_specialPowerTemplate;
}

void BattlePlanUpdate::onObjectCreated()
{
	m_invalidSettings = m_data->m_specialPowerTemplate == nullptr;
	if (m_invalidSettings)
	{
		getObject()->logic().reportError("BattlePlanUpdate: SpecialPowerTemplate is missing or unknown");
	}
}

void BattlePlanUpdate::initiateIntentToDoSpecialPower(const SpecialPowerTemplate *t, Object *, const Coord3D *, unsigned options, int)
{
	if (!drivesSpecialPower(t))
	{
		return;
	}
	if (options & 0x2000u)
	{
		m_desiredPlan = BattlePlanStatus::Bombardment;
	}
	else if (options & 0x4000u)
	{
		m_desiredPlan = BattlePlanStatus::HoldTheLine;
	}
	else if (options & 0x8000u)
	{
		m_desiredPlan = BattlePlanStatus::SearchAndDestroy;
	}
}

UpdateSleepTime BattlePlanUpdate::update()
{
	if (m_invalidSettings)
	{
		return UPDATE_SLEEP_NONE;
	}
	const UnsignedInt now = getObject()->logic().getFrame();
	if (m_nextReadyFrame > now)
	{
		return UPDATE_SLEEP_NONE;
	}
	switch (m_status)
	{
	case BattlePlanTransition::Idle:
		if (m_desiredPlan != BattlePlanStatus::None)
		{
			m_currentPlan = m_desiredPlan;
			m_status = BattlePlanTransition::Unpacking;
			m_nextReadyFrame = now + (m_currentPlan == BattlePlanStatus::Bombardment ? m_data->m_bombardmentPlanAnimationFrames :
				m_currentPlan == BattlePlanStatus::HoldTheLine ? m_data->m_holdTheLinePlanAnimationFrames : m_data->m_searchAndDestroyPlanAnimationFrames);
		}
		break;
	case BattlePlanTransition::Unpacking:
		m_planAffectingArmy = m_currentPlan;
		m_status = BattlePlanTransition::Active;
		break;
	case BattlePlanTransition::Active:
		if (m_currentPlan != m_desiredPlan)
		{
			m_planAffectingArmy = BattlePlanStatus::None;
			m_status = BattlePlanTransition::Packing;
			m_nextReadyFrame = now + (m_currentPlan == BattlePlanStatus::Bombardment ? m_data->m_bombardmentPlanAnimationFrames :
				m_currentPlan == BattlePlanStatus::HoldTheLine ? m_data->m_holdTheLinePlanAnimationFrames : m_data->m_searchAndDestroyPlanAnimationFrames);
		}
		break;
	case BattlePlanTransition::Packing:
		m_currentPlan = BattlePlanStatus::None;
		m_status = BattlePlanTransition::Idle;
		m_nextReadyFrame = now + m_data->m_transitionIdleFrames;
		break;
	}
	return UPDATE_SLEEP_NONE;
}

void BattlePlanUpdate::crc(StateHasher &hasher) const
{
	UpdateModule::crc(hasher);
	hasher.addI32((int)m_currentPlan);
	hasher.addI32((int)m_desiredPlan);
	hasher.addI32((int)m_planAffectingArmy);
	hasher.addI32((int)m_status);
	hasher.addU32(m_nextReadyFrame);
	hasher.addBool(m_invalidSettings);
	hasher.addBool(m_centeringTurret);
	hasher.addFloat(m_bonuses.armorScalar);
	hasher.addI32(m_bonuses.bombardment);
	hasher.addI32(m_bonuses.searchAndDestroy);
	hasher.addI32(m_bonuses.holdTheLine);
	hasher.addFloat(m_bonuses.sightRangeScalar);
	for (std::uint32_t word : m_bonuses.validKindOf) hasher.addU32(word);
	for (std::uint32_t word : m_bonuses.invalidKindOf) hasher.addU32(word);
	hasher.addU32(m_visionObjectID);
}

// Saves the chosen and active plans, transition, deadline and local settings flags after the update scheduler state.
void BattlePlanUpdate::xfer(Xfer &x)
{
	xferUpdateModule(x);
	XferVersion version{ 1, 1 };
	x.xferVersion(version);
	int current = (int)m_currentPlan;
	int desired = (int)m_desiredPlan;
	int affecting = (int)m_planAffectingArmy;
	int status = (int)m_status;
	x.xferInt(&current);
	x.xferInt(&desired);
	x.xferInt(&affecting);
	x.xferInt(&status);
	x.xferUnsignedInt(&m_nextReadyFrame);
	x.xferBool(&m_invalidSettings);
	x.xferBool(&m_centeringTurret);
	x.xferReal(&m_bonuses.armorScalar);
	x.xferInt(&m_bonuses.bombardment);
	x.xferInt(&m_bonuses.searchAndDestroy);
	x.xferInt(&m_bonuses.holdTheLine);
	x.xferReal(&m_bonuses.sightRangeScalar);
	SnapshotXfer::maskWords(x, m_bonuses.validKindOf, SnapshotXfer::kindOfCount(), "BattlePlanUpdate validKindOf", "the KindOf names");
	SnapshotXfer::maskWords(x, m_bonuses.invalidKindOf, SnapshotXfer::kindOfCount(), "BattlePlanUpdate invalidKindOf", "the KindOf names");
	x.xferObjectID(&m_visionObjectID);
	if (current < 0 || current > (int)BattlePlanStatus::SearchAndDestroy || desired < 0 || desired > (int)BattlePlanStatus::SearchAndDestroy ||
		affecting < 0 || affecting > (int)BattlePlanStatus::SearchAndDestroy || status < 0 || status > (int)BattlePlanTransition::Packing)
	{
		throw XferException("BattlePlanUpdate: invalid saved transition state");
	}
	m_currentPlan = (BattlePlanStatus)current;
	m_desiredPlan = (BattlePlanStatus)desired;
	m_planAffectingArmy = (BattlePlanStatus)affecting;
	m_status = (BattlePlanTransition)status;
}

std::string BattlePlanUpdate::stopLine()
{
	return "[S-7793] BattlePlanUpdate: player-wide army bonuses, troop paralysis, turret control, vision object, radar/audio/message presentation are not applied (BFME2 0x00497AE8 / 0x00497FF3 / 0x00497A4B)";
}
