// OpenBFME. GPL-3.0.
// See GameLogic/Module/SpecialAbilityModules.h. DONOR: ZH GameLogic/Object/Update/SpecialAbilityUpdate.cpp (the state machine: update :192,
// initiateIntentToDoSpecialPower, startPreparation, triggerAbilityEffect, onExit); every step below is RotWK's, from the addresses named.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/SpecialAbilityModules.h"
#include "Common/Audio/AudioRequests.h"
#include "GameLogic/Combat/CombatLineOfSight.h"
#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/SnapshotXfer.h"
#include "GameLogic/Module/GiantBirdAIUpdate.h"
#include "GameLogic/Module/EmotionModules.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Contain/OpenContainRuntime.h"

#include "Common/Audio/AudioRequests.h"
#include "Common/GameCommon.h"
#include "Common/INIException.h"
#include "Common/LightPointSystem.h"
#include "Common/Player.h"
#include "Common/PlayerScience.h"
#include "Common/SpecialPower.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingFactory.h"
#include "GameClient/FXList.h"
#include <atomic>
#include "GameLogic/BitFlags.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Combat/CombatQueries.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Map/TerrainTrees.h"
#include "GameLogic/SkirmishAI/SkirmishAIManager.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/AI/AIGroup.h"
#include "GameLogic/Module/HeroModules.h"
#include "GameLogic/Module/HeroAbilityModules.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Construction.h"
#include "Common/ScoreKeeper.h"
#include "GameLogic/Module/InvisibilityModules.h"
#include "GameLogic/Object/ExperienceTracker.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectFilter.h"
#include "GameLogic/ObjectFilterMatch.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/ScriptEngine/LuaScriptEvents.h"
#include "GameLogic/Weapon.h"
#include "GameLogic/WeaponState.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <initializer_list>
#include <stdexcept>

// lane PORT-46: RW 0x8B1142 (ToggleMountedSpecialAbilityUpdate vtable 0xC6BDA0 slot 0x50) and its twin RW 0x8B4455 (SpecialDisguiseUpdate vtable
// 0xC6CF88 slot 0x50): while the base handler RW 0x851E9F still has packing frames, UNPACKING (state 2) goes 1.0 -> OpacityTarget over UnpackTime
// (data + 0x88) and PACKING goes OpacityTarget -> 1.0 over PackTime (data + 0x84). The fraction is 1 - framesLeft / total under x87 PC24
// (RW 0x8B119F .. 0x8B11D7 / RW 0x8B44B2 .. 0x8B44EA), then (to - from) * fraction + from, rounded by fstp dword. Only the drawable's opacity is
// written (RW 0x8B11F0 / RW 0x8B4513: drawable + 0xB0); no module-side float state belongs to RW 0x8B1142
static float packingFadeOpacity(float opacityTarget, int packingState, unsigned framesLeft, unsigned unpackFrames, unsigned packFrames)
{
	float from, to;
	unsigned total;
	if (packingState == 2) // RW 0x8B115B / 0x8B4461: state 2 = UNPACKING
	{
		from = 1.0f;          // RW 0x8B1164 / 0x8B4477: DAT 0xBD1908
		to = opacityTarget;   // RW 0x8B1177 / 0x8B448A: data + 0xD0 / + 0xD4
		total = unpackFrames; // RW 0x8B116C / 0x8B447F: data + 0x88
	}
	else // RW 0x8B1181 / 0x8B4494: PACKING
	{
		from = opacityTarget; // RW 0x8B1181 / 0x8B4494
		to = 1.0f;            // RW 0x8B1194 / 0x8B44A7
		total = packFrames;   // RW 0x8B1189 / 0x8B449C: data + 0x84
	}
	const double q = SimMath::pc24SubW(1.0, SimMath::pc24DivW(SimMath::fildU32(framesLeft), SimMath::fildU32(total)));
	return SimMath::fstpDword(SimMath::pc24AddW(SimMath::pc24MulW(SimMath::pc24SubW((double)to, (double)from), q), (double)from));
}

namespace
{
// the indices the binary pushes (names: GameLogic/BitFlagNames.cpp)
constexpr unsigned kStatusNoAutoAcquire = 0x17;   // NO_AUTO_ACQUIRE
constexpr unsigned kStatusUsingAbility = 0x18;    // USING_ABILITY
constexpr unsigned kStatusPackingUsing = 0x46;    // SPECIAL_ABILITY_PACKING_UNPACKING_OR_USING
constexpr unsigned kStatusIgnoreAI = 0x4A;        // IGNORE_AI_COMMAND
constexpr int kMcMoving = 0x3D;
constexpr int kMcPacking = 0x5E;
constexpr int kMcPreparing = 0x5F;
constexpr int kMcUnpacking = 0x60;
constexpr int kMcPackingType1 = 0x61, kMcPackingType2 = 0x62, kMcPackingType3 = 0x63;
constexpr int kMcPackingType4 = 0x249, kMcPackingType5 = 0x24A, kMcPackingType6 = 0x24B;
constexpr int kMcRaisingFlag = 0x76;
constexpr int kMcStartCapture = 0x6E;  // lane HERO-2: START_CAPTURE (+ 0x119 bit 6)
constexpr int kMcCancelCapture = 0x6F; // CANCEL_CAPTURE
constexpr int kMcCapturing = 0x70;     // CAPTURING
constexpr int kMcCaptured = 0x77;      // CAPTURED
constexpr int kMcPostCollapse = 60;    // POST_COLLAPSE (+ 0x110 bit 28)
constexpr int kMcUser3 = 0xBA;
constexpr int kMcMounted = 0xD6;
constexpr int kMcHero = 0xDC;
constexpr int kMcWeaponsetToggle1 = 0x12D;
constexpr unsigned kDisabledHeld = 3;
constexpr int kWeaponSetMounted = 0x15;           // RW 0x691059(0x15): WeaponSet MOUNTED
constexpr int kWeaponSetHeroMode = 0x1B;          // WEAPONSET_HERO_MODE
constexpr int kArmorSetMounted = 6;               // RW 0x68BE59(6): ArmorSet MOUNTED
constexpr int kLocomotorSetMounted = 7;           // AI vslot 0x238(7)

// RW 0xDAE0E0: the names of RequiredConditions / RejectedConditions and the model condition each bit tests (RW 0x851551)
const char *const kConditionNames[] = { "MOUNTED", "WEAPON_TOGGLE", "MOVING", nullptr };
const int kConditionBits[] = { kMcMounted, kMcWeaponsetToggle1, kMcMoving };

void parseSpecialPowerTemplate(INI *ini, void *instance, void *, const void *)
{
	SpecialAbilityUpdateModuleData *d = static_cast<SpecialAbilityUpdateModuleData *>(instance);
	d->m_specialPowerTemplateName = ini->getNextToken(); // RW 0x73B22F
	d->m_specialPowerTemplate = TheSpecialPowerStore ? TheSpecialPowerStore->findSpecialPowerTemplate(d->m_specialPowerTemplateName) : nullptr;
}

int modelConditionByName(const char *name)
{
	for (int i = 0; TheModelConditionNames[i]; ++i)
	{
		if (std::strcmp(TheModelConditionNames[i], name) == 0)
		{
			return i;
		}
	}
	throw INIException(3, "unknown model condition %s", name); // RW 0x4B3B5B
}

// RW 0x851412: AnimState:<model condition> AnimTime:<duration> [TriggerTime:<duration>] into (+0, +4, +8)
template <int Which>
void parseAnimAndDuration(INI *ini, void *instance, void *, const void *)
{
	SpecialAbilityUpdateModuleData *d = static_cast<SpecialAbilityUpdateModuleData *>(instance);
	int &cond = Which == 0 ? d->m_customAnimCondition : d->m_grabAnimCondition;
	unsigned &anim = Which == 0 ? d->m_customAnimFrames : d->m_grabAnimFrames;
	unsigned &trig = Which == 0 ? d->m_customAnimTriggerFrames : d->m_grabTriggerFrames;
	const char *t = ini->getNextTokenOrNull(" \t=:");
	if (!t || std::strcmp(t, "AnimState") != 0)
	{
		throw INIException(3, "AnimState expected for SpecialAbilityUpdate::CustomAnimAndDuration");
	}
	cond = modelConditionByName(ini->getNextToken(" \t=:"));
	t = ini->getNextTokenOrNull(" \t=:");
	if (!t || std::strcmp(t, "AnimTime") != 0)
	{
		throw INIException(3, "AnimTime expected for SpecialAbilityUpdate::CustomAnimAndDuration");
	}
	INI::parseDurationUnsignedInt(ini, instance, &anim, nullptr); // RW 0x73A429
	t = ini->getNextTokenOrNull(" \t=:");
	if (t && std::strcmp(t, "TriggerTime") == 0)
	{
		INI::parseDurationUnsignedInt(ini, instance, &trig, nullptr);
	}
}

// RW 0x8514ED: ModelConditionState:<name>
void parseTriggerModelCondition(INI *ini, void *, void *store, const void *)
{
	const char *t = ini->getNextTokenOrNull(" \t=:");
	if (!t || std::strcmp(t, "ModelConditionState") != 0)
	{
		throw INIException(3, "AnimState expected for SpecialAbilityUpdate::TriggerModelCondition");
	}
	*static_cast<int *>(store) = modelConditionByName(ini->getNextToken(" \t=:"));
}

void parseFilter(INI *ini, void *instance, void *store, const void *)
{
	ObjectFilter f;
	ParseObjectFilter(ini, instance, &f, nullptr); // RW 0x76392F
	*static_cast<std::shared_ptr<const ObjectFilter> *>(store) = std::make_shared<const ObjectFilter>(std::move(f));
}

// RW 0x73A302: "None" stores none, any other name must be an FXList
void parseFX(INI *ini, void *, void *store, const void *)
{
	const std::string name = ini->getNextToken();
	if (name == "None" || name == "NONE" || name == "none")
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

#define SA_OFF(m) (int)offsetof(SpecialAbilityUpdateModuleData, m)
const FieldParse kSpecialAbility[] = { // RW 0xC55F40
	{ "SpecialPowerTemplate", parseSpecialPowerTemplate, nullptr, 0 },
	{ "StartAbilityRange", INI::parseReal, nullptr, SA_OFF(m_startAbilityRange) },
	{ "AbilityAbortRange", INI::parseReal, nullptr, SA_OFF(m_abilityAbortRange) },
	{ "PreparationTime", INI::parseDurationUnsignedInt, nullptr, SA_OFF(m_preparationFrames) },
	{ "PersistentPrepTime", INI::parseDurationUnsignedInt, nullptr, SA_OFF(m_persistentPrepFrames) },
	{ "PersistentCount", INI::parseInt, nullptr, SA_OFF(m_persistentCount) },
	{ "PackTime", INI::parseDurationUnsignedInt, nullptr, SA_OFF(m_packFrames) },
	{ "UnpackTime", INI::parseDurationUnsignedInt, nullptr, SA_OFF(m_unpackFrames) },
	{ "PreTriggerUnstealthTime", INI::parseDurationUnsignedInt, nullptr, SA_OFF(m_preTriggerUnstealthFrames) },
	{ "SkipPackingWithNoTarget", INI::parseBool, nullptr, SA_OFF(m_skipPackingWithNoTarget) },
	{ "PackUnpackVariationFactor", INI::parseReal, nullptr, SA_OFF(m_packUnpackVariationFactor) },
	{ "ParalyzeDurationWhenCompleted", INI::parseDurationUnsignedInt, nullptr, SA_OFF(m_paralyzeWhenCompleted) },
	{ "ParalyzeDurationWhenAborted", INI::parseDurationUnsignedInt, nullptr, SA_OFF(m_paralyzeWhenAborted) },
	{ "SpecialObject", INI::parseAsciiString, nullptr, SA_OFF(m_specialObject) },
	{ "SpecialObjectAttachToBone", INI::parseAsciiString, nullptr, SA_OFF(m_specialObjectAttachToBone) },
	{ "MaxSpecialObjects", INI::parseUnsignedInt, nullptr, SA_OFF(m_maxSpecialObjects) },
	{ "SpecialObjectsPersistent", INI::parseBool, nullptr, SA_OFF(m_specialObjectsPersistent) },
	{ "EffectDuration", INI::parseDurationUnsignedInt, nullptr, SA_OFF(m_effectDuration) },
	{ "EffectValue", INI::parseInt, nullptr, SA_OFF(m_effectValue) },
	{ "EffectRange", INI::parseReal, nullptr, SA_OFF(m_effectRange) },
	{ "UniqueSpecialObjectTargets", INI::parseBool, nullptr, SA_OFF(m_uniqueSpecialObjectTargets) },
	{ "SpecialObjectsPersistWhenOwnerDies", INI::parseBool, nullptr, SA_OFF(m_specialObjectsPersistWhenOwnerDies) },
	{ "AlwaysValidateSpecialObjects", INI::parseBool, nullptr, SA_OFF(m_alwaysValidateSpecialObjects) },
	{ "FlipOwnerAfterPacking", INI::parseBool, nullptr, SA_OFF(m_flipOwnerAfterPacking) },
	{ "FlipOwnerAfterUnpacking", INI::parseBool, nullptr, SA_OFF(m_flipOwnerAfterUnpacking) },
	{ "FleeRangeAfterCompletion", INI::parseReal, nullptr, SA_OFF(m_fleeRangeAfterCompletion) },
	{ "DisableFXParticleSystem", INI::parseAsciiString, nullptr, SA_OFF(m_disableFXParticleSystem) },
	{ "DoCaptureFX", INI::parseBool, nullptr, SA_OFF(m_doCaptureFX) },
	{ "PackSound", INI::parseAsciiString, nullptr, SA_OFF(m_packSound) },
	{ "UnpackSound", INI::parseAsciiString, nullptr, SA_OFF(m_unpackSound) },
	{ "PrepSoundLoop", INI::parseAsciiString, nullptr, SA_OFF(m_prepSoundLoop) },
	{ "TriggerSound", INI::parseAsciiString, nullptr, SA_OFF(m_triggerSound) },
	{ "ActiveLoopSound", INI::parseAsciiString, nullptr, SA_OFF(m_activeLoopSound) },
	{ "LoseStealthOnTrigger", INI::parseBool, nullptr, SA_OFF(m_loseStealthOnTrigger) },
	{ "AwardXPForTriggering", INI::parseInt, nullptr, SA_OFF(m_awardXPForTriggering) },
	{ "SkillPointsForTriggering", INI::parseInt, nullptr, SA_OFF(m_skillPointsForTriggering) },
	{ "ApproachRequiresLOS", INI::parseBool, nullptr, SA_OFF(m_approachRequiresLOS) },
	{ "ChargeAttackSpeedBoost", INI::parseBool, nullptr, SA_OFF(m_chargeAttackSpeedBoost) },
	{ "CustomAnimAndDuration", parseAnimAndDuration<0>, nullptr, 0 },
	{ "GrabPassengerAnimAndDuration", parseAnimAndDuration<1>, nullptr, 0 },
	{ "GrabPassengerHealGainPercent", INI::parsePercentToReal, nullptr, SA_OFF(m_grabPassengerHealGainPercent) },
	{ "UnpackingVariation", INI::parseInt, nullptr, SA_OFF(m_unpackingVariation) },
	{ "MustFinishAbility", INI::parseBool, nullptr, SA_OFF(m_mustFinishAbility) },
	{ "FreezeAfterTriggerDuration", INI::parseDurationUnsignedInt, nullptr, SA_OFF(m_freezeAfterTriggerFrames) },
	{ "DisableWhenWearingTheRing", INI::parseBool, nullptr, SA_OFF(m_disableWhenWearingTheRing) },
	{ "RequiredConditions", INI::parseBitString32, kConditionNames, SA_OFF(m_requiredConditions) },
	{ "RejectedConditions", INI::parseBitString32, kConditionNames, SA_OFF(m_rejectedConditions) },
	{ "ContactPointOverride", INI::parseAsciiString, nullptr, SA_OFF(m_contactPointOverride) },
	{ "TriggerAttributeModifier", INI::parseAsciiString, nullptr, SA_OFF(m_triggerAttributeModifier) },
	{ "AttributeModifierDuration", INI::parseDurationUnsignedInt, nullptr, SA_OFF(m_attributeModifierDuration) },
	{ "KillAttributeModifierOnExit", INI::parseBool, nullptr, SA_OFF(m_killAttributeModifierOnExit) },
	{ "KillAttributeModifierOnRejected", INI::parseBool, nullptr, SA_OFF(m_killAttributeModifierOnRejected) },
	{ "Instant", INI::parseBool, nullptr, SA_OFF(m_instant) },
	{ "NeedCollisionBeforeTrigger", INI::parseBool, nullptr, SA_OFF(m_needCollisionBeforeTrigger) },
	{ "ChainedButton", INI::parseAsciiString, nullptr, SA_OFF(m_chainedButton) },
	{ "SuppressForHordes", INI::parseBool, nullptr, SA_OFF(m_suppressForHordes) },
	{ "ApproachUntilMembersInRange", INI::parseBool, nullptr, SA_OFF(m_approachUntilMembersInRange) },
	{ "IgnoreFacingCheck", INI::parseBool, nullptr, SA_OFF(m_ignoreFacingCheck) },
	{ "TriggerModelCondition", parseTriggerModelCondition, nullptr, SA_OFF(m_triggerModelCondition) },
	{ "TriggerModelConditionDuration", INI::parseReal, nullptr, SA_OFF(m_triggerModelConditionDuration) },
	{ nullptr, nullptr, nullptr, 0 },
};
#undef SA_OFF

#define WF_OFF(m) (int)offsetof(WeaponFireSpecialAbilityUpdateModuleData, m)
const FieldParse kWeaponFire[] = { // RW 0xC05408
	{ "SpecialWeapon", INI::parseAsciiString, nullptr, WF_OFF(m_specialWeapon) },
	{ "WhichSpecialWeapon", INI::parseInt, nullptr, WF_OFF(m_whichSpecialWeapon) },
	{ "SkipContinue", INI::parseBool, nullptr, WF_OFF(m_skipContinue) },
	{ "BusyForDuration", INI::parseDurationUnsignedInt, nullptr, WF_OFF(m_busyForFrames) },
	{ "NeedLivingTargets", INI::parseBool, nullptr, WF_OFF(m_needLivingTargets) },
	{ "PlayWeaponPreFireFX", INI::parseBool, nullptr, WF_OFF(m_playWeaponPreFireFX) },
	{ nullptr, nullptr, nullptr, 0 },
};
#undef WF_OFF

#define TM_OFF(m) (int)offsetof(ToggleMountedSpecialAbilityUpdateModuleData, m)
const FieldParse kToggleMounted[] = { // RW 0xC05A18
	{ "OpacityTarget", INI::parseReal, nullptr, TM_OFF(m_opacityTarget) },
	{ "TriggerInstantlyOnCreate", INI::parseBool, nullptr, TM_OFF(m_triggerInstantlyOnCreate) },
	{ "CancelDisguiseWhenDismounting", INI::parseBool, nullptr, TM_OFF(m_cancelDisguiseWhenDismounting) },
	{ "MountedTemplate", INI::parseAsciiString, nullptr, TM_OFF(m_mountedTemplate) },
	{ "SynchronizeTimerOnSpecialPower", INI::parseAsciiStringVector, nullptr, TM_OFF(m_synchronizeTimerOnSpecialPower) },
	{ nullptr, nullptr, nullptr, 0 },
};
#undef TM_OFF

#define HM_OFF(m) (int)offsetof(HeroModeSpecialAbilityUpdateModuleData, m)
const FieldParse kHeroMode[] = { // RW 0xC052F0
	{ "HeroAttributeModifier", INI::parseAsciiString, nullptr, HM_OFF(m_heroAttributeModifier) },
	{ "HeroEffectDuration", INI::parseDurationUnsignedInt, nullptr, HM_OFF(m_heroEffectFrames) },
	{ "UseUSERModelcondition", INI::parseBool, nullptr, HM_OFF(m_useUserModelCondition) },
	{ "StopUnitBeforeActivating", INI::parseBool, nullptr, HM_OFF(m_stopUnitBeforeActivating) },
	{ nullptr, nullptr, nullptr, 0 },
};
#undef HM_OFF

#define LG_OFF(m) (int)offsetof(LevelGrantSpecialPowerModuleData, m)
void parseLegacyUseKindOf(INI *ini, void *, void *store, const void *)
{
	ObjectFilter filter;
	filter.rule = ObjectFilter::RULE_ANY;
	ParseKindOfMask(ini, nullptr, &filter.includeKindOf, nullptr);
	*static_cast<std::shared_ptr<const ObjectFilter> *>(store) = std::make_shared<const ObjectFilter>(std::move(filter));
}
const FieldParse kLevelGrant[] = { // RW 0xC73550
	{ "Experience", INI::parseInt, nullptr, LG_OFF(m_experience) },
	{ "RadiusEffect", INI::parseReal, nullptr, LG_OFF(m_radiusEffect) },
	{ "LevelFX", parseFX, nullptr, LG_OFF(m_levelFX) },
	{ "AcceptanceFilter", parseFilter, nullptr, LG_OFF(m_acceptanceFilter) },
	{ nullptr, nullptr, nullptr, 0 },
};
// community PR fork issue 36: BFME1's LevelGrantSpecialPower rows (UseKindOf, AffectsKindOf as an ANY + KindOf filter) (BFME1 data only, Common/BfmeGame.h); RotWK's table stays the binary's
const FieldParse kBfme1LevelGrant[] = {
	{ "UseKindOf", INI::parseBool, nullptr, LG_OFF(m_useKindOf) },
	{ "AffectsKindOf", parseLegacyUseKindOf, nullptr, LG_OFF(m_acceptanceFilter) },
	{ nullptr, nullptr, nullptr, 0 },
};
const Bfme1FieldRowsRegistration kBfme1LevelGrantRegistration(kLevelGrant, kBfme1LevelGrant);

#undef LG_OFF

#define MC_OFF(m) (int)offsetof(ModelConditionSpecialAbilityUpdateModuleData, m)
// lane HERO-2: RW 0xC05230 (the data constructor RW 0x894467, its factory RW 0x64D384 / 0x64D32E); HERO-1 had read RW 0xC05AF8, which is
// SummonReplacementSpecialAbilityUpdate's table (these five rows and its own five)
const FieldParse kModelCondition[] = { // RW 0xC05230
	{ "WhichSpecialPower", INI::parseInt, nullptr, MC_OFF(m_whichSpecialPower) },
	{ "GenerateTerror", INI::parseBool, nullptr, MC_OFF(m_generateTerror) },
	{ "GenerateUncontrollableFear", INI::parseBool, nullptr, MC_OFF(m_generateUncontrollableFear) },
	{ "EmotionPulseRadius", INI::parseReal, nullptr, MC_OFF(m_emotionPulseRadius) },
	{ "ObjectFilter", parseFilter, nullptr, MC_OFF(m_objectFilter) },
	{ nullptr, nullptr, nullptr, 0 },
};
#undef MC_OFF

#define SR_OFF(m) (int)offsetof(SummonReplacementSpecialAbilityUpdateModuleData, m)
// lane SUMMON-1: RW 0xC05AF8 (SummonReplacementSpecialAbilityUpdate's ten rows: ModelCondition's five at + 0xD0 .. + 0xDC, ToggleMounted's five at + 0xE0 ..)
const FieldParse kSummonReplacement[] = {
	{ "WhichSpecialPower", INI::parseInt, nullptr, SR_OFF(m_whichSpecialPower) },
	{ "GenerateTerror", INI::parseBool, nullptr, SR_OFF(m_generateTerror) },
	{ "GenerateUncontrollableFear", INI::parseBool, nullptr, SR_OFF(m_generateUncontrollableFear) },
	{ "EmotionPulseRadius", INI::parseReal, nullptr, SR_OFF(m_emotionPulseRadius) },
	{ "ObjectFilter", parseFilter, nullptr, SR_OFF(m_objectFilter) },
	{ "OpacityTarget", INI::parseReal, nullptr, SR_OFF(m_opacityTarget) },
	{ "TriggerInstantlyOnCreate", INI::parseBool, nullptr, SR_OFF(m_triggerInstantlyOnCreate) },
	{ "CancelDisguiseWhenDismounting", INI::parseBool, nullptr, SR_OFF(m_cancelDisguiseWhenDismounting) },
	{ "MountedTemplate", INI::parseAsciiString, nullptr, SR_OFF(m_mountedTemplate) },
	{ "SynchronizeTimerOnSpecialPower", INI::parseAsciiStringVector, nullptr, SR_OFF(m_synchronizeTimerOnSpecialPower) },
	{ nullptr, nullptr, nullptr, 0 },
};
#undef SR_OFF

#define SD_OFF(m) (int)offsetof(SpecialDisguiseUpdateModuleData, m)
const FieldParse kSpecialDisguise[] = { // RW 0xC05C10 (lane HERO-2)
	{ "OpacityTarget", INI::parseReal, nullptr, SD_OFF(m_opacityTarget) },
	{ "TriggerInstantlyOnCreate", INI::parseBool, nullptr, SD_OFF(m_triggerInstantlyOnCreate) },
	{ "DisguiseAsTemplate", INI::parseAsciiString, nullptr, SD_OFF(m_disguiseAsTemplate) },
	{ "DisguisedAsTemplate_EnemyPerspective", INI::parseAsciiString, nullptr, SD_OFF(m_disguisedAsTemplateEnemy) },
	{ "DisguiseFX", parseFX, nullptr, SD_OFF(m_disguiseFX) },
	{ "ForceMountedWhenDisguising", INI::parseBool, nullptr, SD_OFF(m_forceMountedWhenDisguising) },
	{ nullptr, nullptr, nullptr, 0 },
};
#undef SD_OFF

template <class Runtime, class Data>
void bindRuntime(ModuleFactory &modules, const char *name)
{
	modules.bindTypedData<Data>(name, MODULETYPE_BEHAVIOR);
	modules.bindModuleProc(name, MODULETYPE_BEHAVIOR, [name](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
		const Data *typed = dynamic_cast<const Data *>(data);
		if (!typed)
		{
			throw std::logic_error(std::string(name) + ": the module data is not typed");
		}
		return std::make_unique<Runtime>(thing, typed);
	});
}

bool isHorde(const Object &o)
{
	static const int kHorde = ObjectTemplateInfoBuilder::kindOfIndex("HORDE");
	return kHorde >= 0 && o.isKindOf((unsigned)kHorde);
}

bool isZero(const Coord3D &c)
{
	return c.x == 0.0f && c.y == 0.0f && c.z == 0.0f;
}

// the model condition of UnpackingVariation (RW 0x853C64: 1 .. 3 PACKING_TYPE_1 .. 3, 4 .. 6 PACKING_TYPE_4 .. 6)
int unpackingVariationCondition(int v)
{
	switch (v)
	{
	case 1: return kMcPackingType1;
	case 2: return kMcPackingType2;
	case 3: return kMcPackingType3;
	case 4: return kMcPackingType4;
	case 5: return kMcPackingType5;
	case 6: return kMcPackingType6;
	default: return -1;
	}
}

// RW 0x68D607 Object::clearAndSetModelConditionFlags with the named bits
struct ModelConditionBitsHelper
{
	static void clearAndSet(Object &o, std::initializer_list<int> clear, std::initializer_list<int> set)
	{
		Object::ModelConditionBits c{}, s{};
		for (int b : clear)
		{
			c[(size_t)b >> 5] |= 1u << (b & 31);
		}
		for (int b : set)
		{
			s[(size_t)b >> 5] |= 1u << (b & 31);
		}
		o.clearAndSetModelConditionFlags(c, s);
	}
};

void setCondition(Object &o, int bit, bool on)
{
	if (bit >= 0 && o.testModelCondition(bit) != on)
	{
		o.setModelConditionState(bit, on);
	}
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------------------
// data
// ---------------------------------------------------------------------------------------------------------------------------------
void SpecialAbilityUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kSpecialAbility);
}

void WeaponFireSpecialAbilityUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	SpecialAbilityUpdateModuleData::buildFieldParse(p);
	p.add(kWeaponFire);
}

void ToggleMountedSpecialAbilityUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	SpecialAbilityUpdateModuleData::buildFieldParse(p);
	p.add(kToggleMounted);
}

void HeroModeSpecialAbilityUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	SpecialAbilityUpdateModuleData::buildFieldParse(p);
	p.add(kHeroMode);
}

void LevelGrantSpecialPowerModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	SpecialAbilityUpdateModuleData::buildFieldParse(p);
	p.add(kLevelGrant);
}

void ModelConditionSpecialAbilityUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	SpecialAbilityUpdateModuleData::buildFieldParse(p);
	p.add(kModelCondition);
}

void SummonReplacementSpecialAbilityUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	SpecialAbilityUpdateModuleData::buildFieldParse(p);
	p.add(kSummonReplacement); // RW 0xC05AF8
}

void SpecialDisguiseUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	SpecialAbilityUpdateModuleData::buildFieldParse(p);
	p.add(kSpecialDisguise);
}

// ---------------------------------------------------------------------------------------------------------------------------------
// SpecialAbilityUpdate
// ---------------------------------------------------------------------------------------------------------------------------------
namespace
{
// the audio side's holder keys of the ability loops (lane PORT-93): one per module instance, as AudioLoopUpgrade::soundKey
std::uint32_t nextAbilityLoopKey()
{
	static std::atomic<std::uint32_t> next{ 1 };
	return next.fetch_add(1, std::memory_order_relaxed);
}
} // namespace

SpecialAbilityUpdate::SpecialAbilityUpdate(Thing *thing, const SpecialAbilityUpdateModuleData *data)
	: UpdateModule(thing, data)
	, m_data(data)
	, m_activeLoopKey(nextAbilityLoopKey())
{
	friend_setNextCallFrame((UnsignedInt)UPDATE_SLEEP_FOREVER); // RW 0x851D42: RW 0x850C32(object, 0x3FFFFFFF)
}

unsigned SpecialAbilityUpdate::now() const
{
	return getObject()->logic().getFrame();
}

Object *SpecialAbilityUpdate::target() const
{
	return m_targetID != INVALID_ID ? getObject()->logic().findObjectByID(m_targetID) : nullptr;
}

// RW 0x851362: the special power module of the object for the data's template
SpecialPowerModule *SpecialAbilityUpdate::mySpecialPowerModule() const
{
	return dynamic_cast<SpecialPowerModule *>(SpecialPowerModules::findModule(*getObject(), m_data->m_specialPowerTemplate));
}

void SpecialAbilityUpdate::aiIdleFromAI()
{
	if (AIUpdateInterface *ai = getObject()->getAIUpdateInterface())
	{
		ai->aiIdle(CMD_FROM_AI); // RW 0x5E821A(2)
	}
}

// RW 0x852E8F
void SpecialAbilityUpdate::initiateIntentToDoSpecialPower(const SpecialPowerTemplate *t, Object *targetObj, const Coord3D *loc, unsigned options, int extra)
{
	if (t != m_data->m_specialPowerTemplate)
	{
		return;
	}
	Object *obj = getObject();
	m_targetID = INVALID_ID;
	m_targetPos = Coord3D{};
	m_effectExpiry = 0;
	m_prepFrames = 0;
	m_triggerCount = 0;
	m_packFramesLeft = 0;
	m_packingState = 3; // PACKED
	m_facingIssued = m_facingDone = m_withinRange = m_chargeSpeed = m_chargeMove = false;
	m_options = options;
	m_persistentLeft = m_data->m_persistentCount;
	if (m_persistentLeft > 0)
	{
		m_persistentLeft -= 1;
	}
	// RW 0x851BCF: the special objects are validated (none are made: S-860)
	if (!targetObj)
	{
		if (!loc)
		{
			if (m_data->m_instant)
			{
				// RW 0x852EEA: an instant ability triggers here, the power module's trigger (vslot 0x38) runs and the ability ends
				triggerAbilityEffect();
				if (SpecialPowerModule *spm = mySpecialPowerModule())
				{
					spm->triggerFromUpdate();
				}
				finishAbility(false, true);
				return;
			}
		}
		else
		{
			m_targetPos = *loc;
			m_extra = extra;
		}
	}
	else
	{
		m_targetID = targetObj->getID();
	}
	AIUpdateInterface *ai = obj->getAIUpdateInterface();
	if (!ai)
	{
		return;
	}
	obj->setStatus(kStatusNoAutoAcquire, true); // RW 0x62684D(0x17, 1)
	// RW 0x852F48 .. 0x852FB6: the AI's current goal is dropped (vslot 0x188, RW 0x76A252), AI + 0x3CA = 1, and the AI goes idle by the AI (twice when the last
	// command came from a player who controls a computer player: the same effect here)
	ai->aiIdle(CMD_FROM_AI);
	m_noTarget = !targetObj && !loc;
	if (m_data->m_unpackFrames == 0 || (m_noTarget && m_data->m_skipPackingWithNoTarget))
	{
		m_packingState = 4; // UNPACKED
	}
	m_active = true;
	m_approachCounter = 0;
	// RW 0x852FF9: every other active special power update of the object is finished
	for (const std::unique_ptr<BehaviorModule> &m : obj->modules())
	{
		SpecialAbilityUpdate *other = dynamic_cast<SpecialAbilityUpdate *>(m.get());
		if (other && other != this && other->isActive())
		{
			other->finishAbility(false, true);
		}
	}
	setWakeFrame(obj, (UpdateSleepTime)1); // RW 0x850C32(object, 1)
}

// RW 0x851B6E (the special power update interface's slot 0x20)
bool SpecialAbilityUpdate::allowsSpecialPowerUse() const
{
	if (!m_data->m_specialPowerTemplate || !conditionsAllow())
	{
		return false; // RW 0x851B75: no power (+ 0x4 of the data) answers no
	}
	const int type = m_data->m_specialPowerTemplate->getSpecialPowerType();
	if (type != 0x27 && type != 0x28)
	{
		return true;
	}
	// RW 0x851BA2 (lane MODCOMPAT-MOD1): the grab enums need room: the object's contain (+ 0x258) holds fewer (slot 0x114(0)) than its maximum (slot 0x70);
	// no contain answers no. Slot 0x70 is OpenContain's getContainMax (RW 0x86584C, TransportContain RW 0x869F86): another contain class is a stop (no retail
	// grab object has one), refused
	ContainModuleInterface *c = getObject()->getContain();
	if (!c)
	{
		return false;
	}
	const OpenContain *open = dynamic_cast<const OpenContain *>(c);
	if (!open)
	{
		getObject()->logic().noteStop("[S-1043] SpecialAbilityUpdate: the grab enums' room test (RW 0x851BA2) of a contain that is not an OpenContain is not ported; the power is refused");
		return false;
	}
	return (int)c->getContainCount() < open->getContainMax();
}

// RW 0x851551
bool SpecialAbilityUpdate::conditionsAllow() const
{
	const Object *obj = getObject();
	for (int i = 0; i < 3; ++i)
	{
		const bool set = obj->testModelCondition(kConditionBits[i]);
		if ((m_data->m_requiredConditions >> i) & 1u)
		{
			if (!set)
			{
				return false;
			}
		}
	}
	for (int i = 0; i < 3; ++i)
	{
		if (((m_data->m_rejectedConditions >> i) & 1u) && obj->testModelCondition(kConditionBits[i]))
		{
			return false;
		}
	}
	// RW 0x8515E4: DisableWhenWearingTheRing (+ 0xB6) with the object's StealthUpdate (RW 0x68FBD3) wearing the One Ring (+ 0x31, lane STEALTH-2)
	if (m_data->m_disableWhenWearingTheRing)
	{
		if (const StealthUpdate *st = StealthUpdate::of(*obj))
		{
			if (st->ringWorn())
			{
				return false;
			}
		}
	}
	return true;
}

// RW 0x85266D
UpdateSleepTime SpecialAbilityUpdate::calcSleep()
{
	if (m_active || m_data->m_alwaysValidateSpecialObjects || m_effectExpiry != 0) // RW 0x85266D tests the effect expiry (+ 0x2C)
	{
		return (UpdateSleepTime)1;
	}
	releaseCapture();
	if (m_data->m_requiredConditions == 0 && m_data->m_rejectedConditions == 0)
	{
		return UPDATE_SLEEP_FOREVER;
	}
	return (UpdateSleepTime)1;
}

// RW 0x85266D, the sleep calculation: in an ability that is no longer active (no effect running, not AlwaysValidateSpecialObjects): a
// capture ability (special power type 0x1D) whose capturer and target (+ 0x40, kept after finishAbility) both exist releases the capture. The target on
// the capturer's controlling player (RW 0x68B678 on both) takes CAPTURED (RW 0x5E3BA5(0x77)); else a target still recording this capturer (+ 0x80) shows
// CANCEL_CAPTURE for LOGICFRAMES_PER_SECOND frames (RW 0x68B581(0x6F, RW 0xDE8E0C)). The capturer loses CAPTURING (RW 0x5E3B79(0x70)) either way, and in
// both cases the target loses START_CAPTURE (RW 0x5E3B79(0x6E)) and its capturer (+ 0x80 = 0). The port set CAPTURING when the capture began (RW 0x851F39 .. 0x851FE7)
// and never cleared it: the skirmish AI's capture squad (AITacticalAI.cpp updateIdleCounters, RW 0x8F135E) saw a capturing member for ever, its team never
// idle, and gave it no further order after its first capture, completed or interrupted.
void SpecialAbilityUpdate::releaseCapture()
{
	const SpecialPowerTemplate *spt = m_data->m_specialPowerTemplate; // RW 0x688D3C(module data + 0x38), the template's type at + 0x1C
	if (!spt || spt->m_type != 0x1D)
	{
		return;
	}
	Object *obj = getObject();
	Object *t = target(); // RW 0x449681(+ 0x40)
	if (!t)
	{
		return;
	}
	bool release = false;
	if (t->getControllingPlayer() == obj->getControllingPlayer())
	{
		setCondition(*t, kMcCaptured, true);
		release = true;
	}
	else if (t->getCapturerID() == obj->getID())
	{
		t->setSpecialModelConditionState(kMcCancelCapture, 5); // LOGICFRAMES_PER_SECOND frames (RW 0xDE8E0C = RW 0xD9F608)
		release = true;
	}
	setCondition(*obj, kMcCapturing, false);
	if (release)
	{
		setCondition(*t, kMcStartCapture, false);
		t->setCapturerID(INVALID_ID);
	}
}

bool SpecialAbilityUpdate::needToUnpack() const // RW 0x85133C
{
	return m_packingState == 3 && (!m_data->m_skipPackingWithNoTarget || !m_noTarget) && m_data->m_unpackFrames != 0;
}

bool SpecialAbilityUpdate::needToPack() const // RW 0x851316
{
	return m_packingState == 4 && (!m_data->m_skipPackingWithNoTarget || !m_noTarget) && m_data->m_packFrames != 0;
}

// RW 0x852465: none left; SPECIAL_GRAB_PASSENGER (0x27) with a target that is not SHRUBBERY (template + 0x108 bit 6), or after the first trigger, stops
// (lane MODCOMPAT-MOD1: a tree is whacked once more, PersistentPrepTime later); else PersistentPrepTime is set
bool SpecialAbilityUpdate::persistentTrigger() const
{
	if (m_persistentLeft == 0)
	{
		return false;
	}
	if (m_data->m_specialPowerTemplate && m_data->m_specialPowerTemplate->m_type == 0x27)
	{
		static const int kShrubbery = ObjectTemplateInfoBuilder::kindOfIndex("SHRUBBERY");
		const Object *t = target();
		if ((t && !(kShrubbery >= 0 && t->isKindOf((unsigned)kShrubbery))) || m_triggerCount > 1)
		{
			return false;
		}
	}
	return m_data->m_persistentPrepFrames != 0;
}

void SpecialAbilityUpdate::restartPersistent() // RW 0x8524BC
{
	if (m_persistentLeft > 0)
	{
		--m_persistentLeft;
	}
	m_prepFrames = m_data->m_persistentPrepFrames;
}

// lane PORT-93: RW 0x854008 .. 0x85405B (the tail of SpecialAbilityUpdate::triggerAbilityEffect). The data's ActiveLoopSound (+ 0x34) empty: nothing (RW 0x854008
// tests module + 0x34). Else the manager (RW 0xDE42FC) is asked whether the kept handle at module + 0x38 still sounds (vslot 0xD0 = isCurrentlyPlaying, RW 0x854014
// / 0x854019): it does, so the loop is not added a second time (RW 0x854021), else the event is built for the object's player (RW 0x853FD0 .. 0x853FF6: the
// TriggerSound's construction, the same block) with the object's id (RW 0x854023 / 0x854026, RW 0x6DB5B3) and added through the manager's vslot 0x64 (RW 0x85404B);
// its result is stored at + 0x38 (RW 0x854054). The port keeps that handle on the audio side, keyed by this module (AudioApi::resumeHeldSound).
void SpecialAbilityUpdate::startActiveLoopSound()
{
	if (m_data->m_activeLoopSound.empty())
	{
		return;
	}
	const Object *obj = getObject();
	const Player *p = obj->getControllingPlayer();
	AudioApi::resumeHeldSound(AudioApi::HELD_ABILITY_LOOP, m_data->m_activeLoopSound, m_activeLoopKey, obj->getID(), p ? p->getPlayerIndex() : -1);
	m_activeLoopHeld = true;
}

// lane PORT-93: RW 0x85311B pushes module + 0x38 to the manager's vslot 0x6C (removeAudioEvent) and RW 0x853131 stores 1 back into + 0x38 (the value the
// constructor's RW 0x851D42 leaves); both run before the preparation's end (RW 0x853134 -> 0x85260A). Removal of a handle that does not sound is a no-op (RW 0x45CEE9).
SpecialAbilityUpdate::~SpecialAbilityUpdate()
{
	// a module that goes while its loop sounds (the object destroyed, a load replacing the world) takes its loop with it: the audio side's entry is
	// this module's key, which nothing else would ever remove
	if (m_activeLoopHeld)
	{
		stopActiveLoopSound();
	}
}

void SpecialAbilityUpdate::stopActiveLoopSound()
{
	AudioApi::stopHeldSound(AudioApi::HELD_ABILITY_LOOP, m_activeLoopKey);
	m_activeLoopHeld = false;
}

// RW 0x85260A
void SpecialAbilityUpdate::endPreparation()
{
	Object *obj = getObject();
	obj->setStatus(kStatusUsingAbility, false);
	// RW 0x852617: the PrepSoundLoop stops (client)
	setCondition(*obj, kMcPreparing, false); // RW 0x5E3B79(PREPARING)
}

void SpecialAbilityUpdate::setUnpackingVariation()
{
	setCondition(*getObject(), unpackingVariationCondition(m_data->m_unpackingVariation), true);
}

// RW 0x851C48
void SpecialAbilityUpdate::applyCustomAnim()
{
	if (m_data->m_customAnimCondition < 0)
	{
		return;
	}
	if (m_data->m_customAnimFrames == 0)
	{
		setCondition(*getObject(), m_data->m_customAnimCondition, true);
	}
	else
	{
		getObject()->setSpecialModelConditionState(m_data->m_customAnimCondition, m_data->m_customAnimFrames); // RW 0x68B581
	}
}

// RW 0x85207A
bool SpecialAbilityUpdate::withinStartAbilityRange()
{
	if (m_withinRange)
	{
		return true;
	}
	const Object *obj = getObject();
	float dist2 = 0.0f;
	if (m_targetID == INVALID_ID)
	{
		if (isZero(m_targetPos))
		{
			return m_data->m_specialPowerTemplate == nullptr || m_data->m_specialPowerTemplate->m_type != 0x88; // RW 0x852170
		}
		// RW 0x6CA525: max(0, dist2D - own radius)^2 (the enum 0x5B / 0x38 branches use the AI's distance: S-860)
		dist2 = CircleDistanceSquaredToPoint(*obj->getPosition(), CombatQueries::boundingCircleRadius(*obj), m_targetPos);
		// lane STARTRANGE-1: RW 0x85221D .. 0x852233: SPECIAL_GRAB_PASSENGER (0x27) takes 400.0 (RW 0xC55874) off the squared distance (subss) whichever
		// distance was taken. BFME2 1.06: the same rule (decomp SpecialAbilityUpdateIsWithinStartAbilityRange.cpp, retail 0x44F28E)
		if (m_data->m_specialPowerTemplate && m_data->m_specialPowerTemplate->m_type == 0x27)
		{
			dist2 = SimMath::sseSub(dist2, 400.0f);
		}
	}
	else
	{
		const Object *t = target();
		if (!t)
		{
			m_targetID = INVALID_ID; // RW 0x852175
			return false;
		}
		// RW 0x852127: ContactPointOverride (RW 0x690BD2, the bone position: S-860) falls back to the edge distance below.
		// lane STARTRANGE-1: RW 0x85212D tests the TARGET's template + 0x118 bit 4, KindOf CHUNK_VENDOR (132; not a structure test): that target answers
		// with its box distance to the source (RW 0x852137 -> RW 0x8513FD -> RW 0x68F430, thiscall on the target). BFME2 1.06: the same (m_kindof[4] bit 4,
		// retail 0x44F28E)
		static const int kChunkVendor = ObjectTemplateInfoBuilder::kindOfIndex("CHUNK_VENDOR");
		if (kChunkVendor >= 0 && t->isKindOf((unsigned)kChunkVendor))
		{
			dist2 = CombatQueries::boxDistanceSquared2D(*t, *obj);
		}
		else if (isHorde(*obj) && m_data->m_approachUntilMembersInRange)
		{
			// PORT-58: RW 0x85213E .. 0x852171 (tier A to BFME2 1.06 SpecialAbilityUpdateIsWithinStartAbilityRange.cpp, retail 0x44F28E):
			// a HORDE caster (+ 0x115 bit 5) with ApproachUntilMembersInRange (+ 0xC5) takes its 2D center distance squared to the target (RW 0x66137C,
			// x87 PC24 in register) plus its own bounding circle radius (Object + 0xB8 = GeometryInfo::m_boundingCircleRadius, un-squared, RW 0x852168 fadd
			// -> RW 0x85216E fstp dword), NOT edge distance and NOT subtracting target radius.
			const Coord3D &tp = *t->getPosition();
			const Coord3D &op = *obj->getPosition();
			const double dx = SimMath::pc24SubW((double)tp.x, (double)op.x);
			const double dy = SimMath::pc24SubW((double)tp.y, (double)op.y);
			const double sumSq = SimMath::pc24AddW(SimMath::pc24MulW(dy, dy), SimMath::pc24MulW(dx, dx));
			dist2 = SimMath::fstpDword(SimMath::pc24AddW(sumSq, (double)CombatQueries::boundingCircleRadius(*obj)));
		}
		else
		{
			dist2 = CombatQueries::edgeDistanceSquared2D(*obj, *obj->getPosition(), *t, *t->getPosition());
		}
	}
	if (dist2 > SimMath::mulf32(m_data->m_startAbilityRange, m_data->m_startAbilityRange))
	{
		return false;
	}
	// RW 0x852244 .. 0x8522D7: NeedCollisionBeforeTrigger (no retail use; its branch, a zero distance to a target object, is not ported) and ApproachRequiresLOS
	// (+ 0xB1): the line of sight filter (vtable 0xC1D620, + 8 the owner) on the target object (RW 0x6616AC), else on the target position (RW 0x6613D3); lane LOS-1
	if (m_data->m_approachRequiresLOS)
	{
		const Object *t = m_targetID != INVALID_ID ? target() : nullptr;
		return t ? CombatLineOfSight::filterAllows(*obj, *t) : CombatLineOfSight::filterAllowsPosition(*obj, m_targetPos);
	}
	return true;
}

// RW 0x854DF7
UpdateSleepTime SpecialAbilityUpdate::update()
{
	Object *obj = getObject();
	const unsigned frame = now();
	if (obj->isEffectivelyDead()) // RW 0x854E0C: Object + 0x458 bit 0
	{
		finishAbility(true, true);
		return calcSleep();
	}
	if (m_effectExpiry != 0 && m_effectExpiry < frame)
	{
		onEffectExpired(); // slot 0x48
	}
	if (m_customAnimFrame != 0 && m_customAnimFrame < frame)
	{
		applyCustomAnim();
		m_customAnimFrame = 0;
	}
	if (!conditionsAllow())
	{
		finishAbility(false, true);
		if (m_data->m_killAttributeModifierOnRejected && !m_data->m_triggerAttributeModifier.empty())
		{
			obj->removeAttributeModifier(m_data->m_triggerAttributeModifier); // RW 0x68F259
		}
		calcSleep();
		return UPDATE_SLEEP_FOREVER;
	}
	if (!m_active)
	{
		return calcSleep();
	}
	AIUpdateInterface *ai = obj->getAIUpdateInterface();
	if (!ai)
	{
		finishAbility(false, true);
		return calcSleep();
	}
	if (Object *t = target())
	{
		m_targetPos = *t->getPosition();
	}
	// RW 0x854EAA: a command that did not come from the AI ends the ability (Object + 0xA0 bit 6 also keeps it: not identified, S-859)
	if (ai->lastCommandSource() != CMD_FROM_AI)
	{
		finishAbility(false, true);
		return calcSleep();
	}
	// RW 0x854EE0 .. 0x854F2F: the enum 0x2A (charge) branch: S-860
	if (handlePackingProcessing())
	{
		return calcSleep();
	}
	const Object *t = m_targetID != INVALID_ID ? target() : nullptr;
	// RW 0x854FB8 .. 0x855005 (the capture enums, lane HERO-2): a target of the object's team is captured: done; a dead one too unless it is a CAPTURABLE
	// in POST_COLLAPSE (ruins stay capturable); the other abilities end at a dead target. INFERENCE (S-1225): a target that is gone ends it too (HERO-1)
	const int updType = m_data->m_specialPowerTemplate ? m_data->m_specialPowerTemplate->m_type : 0;
	bool targetDone = m_targetID != INVALID_ID && !t;
	if (t)
	{
		if (updType == 0x1D || updType == 0x1A)
		{
			static const int kCapturable = ObjectTemplateInfoBuilder::kindOfIndex("CAPTURABLE");
			targetDone = t->getTeam() == obj->getTeam() ||
				(t->isEffectivelyDead() && !(kCapturable >= 0 && t->isKindOf((unsigned)kCapturable) && t->testModelCondition(kMcPostCollapse)));
		}
		else
		{
			targetDone = t->isEffectivelyDead();
		}
	}
	if (targetDone && !m_data->m_mustFinishAbility)
	{
		// RW 0x854FA0 .. 0x855011: the target is gone or dead (the capture enums' own tests: S-860)
		ai->aiIdle(CMD_FROM_AI);
		finishAbility(false, true);
		return calcSleep();
	}
	if (m_prepFrames == 0)
	{
		if (!withinStartAbilityRange())
		{
			if (ai->isIdle()) // AI vslot 0x1B8
			{
				approachTarget();
			}
			return calcSleep();
		}
		m_withinRange = true;
		if (!m_data->m_ignoreFacingCheck)
		{
			// TARGET RW 0x851384 / 0x8513B8 / 0x854D01: idle, issue the face
			// command, then wait for its non-idle face state to finish. The turn
			// uses the locomotor's rate; an object target is followed while turning.
			if (!m_facingIssued)
			{
				ai->aiIdle(CMD_FROM_AI);
				m_facingIssued = true;
				if (Object *victim = target())
				{
					ai->aiFaceObject(victim, CMD_FROM_AI);
				}
				else if (!isZero(m_targetPos))
				{
					ai->aiFacePosition(m_targetPos, CMD_FROM_AI);
				}
				return calcSleep();
			}
			if (!m_facingDone && !ai->isIdle())
			{
				return calcSleep();
			}
			m_facingDone = true;
		}
		if (needToUnpack())
		{
			startUnpacking();
			return calcSleep();
		}
		if (m_packingState != 4)
		{
			return calcSleep();
		}
		startPreparation();
		if (m_prepFrames != 0)
		{
			return calcSleep();
		}
		if (!payUnitCost()) // RW 0x85521F .. 0x855321
		{
			finishAbility(true, true); // RW 0x85527D: slot 0x34(1, 1)
			return calcSleep();
		}
		triggerAbilityEffect();
		endPreparation();
		if (needToPack())
		{
			startPacking(true);
		}
		else
		{
			finishAfterPacking();
		}
		return calcSleep();
	}
	if (--m_prepFrames != 0)
	{
		if (continuePreparation())
		{
			return calcSleep();
		}
		endPreparation();
		if (needToPack())
		{
			startPacking(false);
		}
		else
		{
			finishAfterPacking();
		}
		return calcSleep();
	}
	if (!payUnitCost()) // RW 0x85507A .. 0x85513F
	{
		finishAbility(true, true); // RW 0x85527D: slot 0x34(1, 1)
		return calcSleep();
	}
	triggerAbilityEffect();
	if (persistentTrigger())
	{
		restartPersistent();
		return calcSleep();
	}
	endPreparation();
	if (needToPack())
	{
		startPacking(true);
	}
	else
	{
		finishAfterPacking();
	}
	return calcSleep();
}

// RW 0x85521F .. 0x855321 (lane NECRODIE-1; RotWK only: BFME2's SpecialPowerTemplate has no UnitCost, the field + 0x80 is RotWK's). A power with a UnitCost
// (+ 0x80: the Necromancer's Black Ice 1, Fell Strength 2, Soul Freeze 3, Well of Souls and Corpse Rain 4) on an object with a horde interface (contain + 0x258
// slot 0x7C): fewer members than the cost (slot 0x188, the members without the banner carrier) refuse it; else the cost is paid one member at a time: slot
// 0x114(BANNER) picks the member, which is skipped (the count still drops) when it is the banner carrier (slot 0x118, interface + 0x150) or none; the member
// leaves the horde (slot 0x38, RW 0x87393E), gets status UPDATING_AI (0x48), model condition BURNINGDEATH (+ 0x150 bit 0, RW 0x68B53C), is killed with
// UNRESISTABLE damage and the power's UnitCostDeathType (+ 0x84, RW 0x698EC3(8, type)), then gets the statuses UNSELECTABLE (3) and IGNORE_PARALYZE_NUGGET
// (0x65) (RW 0x62684D)
bool SpecialAbilityUpdate::payUnitCost()
{
	const SpecialPowerTemplate *power = m_data->m_specialPowerTemplate ? m_data->m_specialPowerTemplate->getFinalOverride() : nullptr; // RW 0x688D3C
	if (!power || power->m_unitCost == 0)
	{
		return true;
	}
	Object *obj = getObject();
	ContainModuleInterface *c = obj->getContain();
	HordeContain *horde = c && c->getHordeContainInterface() ? dynamic_cast<HordeContain *>(c) : nullptr;
	if (!horde)
	{
		return true;
	}
	if (horde->payloadCount() < (unsigned)power->m_unitCost) // RW 0x855273 .. 0x85527B
	{
		return false;
	}
	static const unsigned kBanner = (unsigned)ObjectTemplateInfoBuilder::kindOfIndex("BANNER");                       // 0xA4
	static const unsigned kUpdatingAI = (unsigned)CombatNames::status("UPDATING_AI");                                   // 0x48
	static const unsigned kUnselectable = (unsigned)CombatNames::status("UNSELECTABLE");                                // 3
	static const unsigned kIgnoreParalyze = (unsigned)CombatNames::status("IGNORE_PARALYZE_NUGGET");                    // 0x65
	static const int kBurningDeath = CombatNames::modelCondition("BURNINGDEATH");                                        // 544
	GameLogic &logic = obj->logic();
	const ObjectID banner = horde->bannerCarrier(); // RW 0x855298: slot 0x118, read once
	for (int n = power->m_unitCost; n != 0; --n)
	{
		Object *member = horde->firstMemberNotKindOf(kBanner); // RW 0x8552B4
		if (!member || (banner != INVALID_ID && member == logic.findObjectByID(banner)))
		{
			continue;
		}
		horde->removeFromContain(member);         // RW 0x8552CC
		member->setStatus(kUpdatingAI, true);     // RW 0x8552D5
		if (!member->testModelCondition(kBurningDeath))
		{
			member->setModelConditionState(kBurningDeath, true); // RW 0x8552E3 .. 0x8552EC
		}
		member->kill(DAMAGE_UNRESISTABLE, power->m_unitCostDeathType); // RW 0x855302
		member->setStatus(kUnselectable, true);   // RW 0x85530D
		member->setStatus(kIgnoreParalyze, true); // RW 0x855318
	}
	return true;
}

// RW 0x85393B
void SpecialAbilityUpdate::approachTarget()
{
	Object *obj = getObject();
	if (m_approachCounter > (unsigned)LOGICFRAMES_PER_SECOND * 2u)
	{
		// RW 0x853956: after 2 s of approaches a target that moved less than 5.0 (RW 0xBDAE58) since the last one ends the ability
		Coord3D cur = m_targetPos;
		if (const Object *t = target())
		{
			cur = *t->getPosition();
		}
		const float moved = (float)SimMath::length3d(SimMath::subf32(m_lastTargetPos.x, cur.x), SimMath::subf32(m_lastTargetPos.y, cur.y), SimMath::subf32(m_lastTargetPos.z, cur.z));
		if (moved < 5.0f)
		{
			finishAbility(false, true);
			return;
		}
	}
	++m_approachCounter;
	m_lastTargetPos = m_targetPos;
	AIUpdateInterface *ai = obj->getAIUpdateInterface();
	// lane FLY-1: a GiantBirdAIUpdate takes AI commands 0x47 / 0x48 itself (RW 0x76D995 -> RW 0x76A04A: GiantBirdNormalFlightState 0x400 to the point / the
	// object's position)
	GiantBirdAIUpdate *bird = dynamic_cast<GiantBirdAIUpdate *>(ai);
	if (m_targetID == INVALID_ID)
	{
		if (isZero(m_targetPos) || !ai)
		{
			return;
		}
		// RW 0x853B9E .. 0x853BC6 (lane FLY-1): a SPECIAL_TOGGLE_MOUNTED power (0x38) of a giant bird (AI vslot 0x168) sets MOVING_TO_DISMOUNT (status 0x5B): its flight
		// to the point is not raised over the ground (GiantBirdNormalFlightState RW 0x76AD1D), the fell beast lands
		static const int kToggleMounted = 0x38;
		if (bird && m_data->m_specialPowerTemplate && m_data->m_specialPowerTemplate->m_type == kToggleMounted)
		{
			obj->setStatus((unsigned)CombatNames::status("MOVING_TO_DISMOUNT"), true);
		}
		if (bird)
		{
			bird->aiAbilityMoveTo(m_targetPos, CMD_FROM_AI);
			return;
		}
		ai->aiMoveToPosition(m_targetPos, CMD_FROM_AI); // RW 0x852D59(pos, 2): AI command 0x47
		return;
	}
	Object *t = target();
	if (!t || !ai)
	{
		return;
	}
	m_lastTargetPos = *t->getPosition();
	// lane APPROACH-859, RW 0x853AEE .. 0x853B58 (BFME2 1.06: the same body, SpecialAbilityUpdate::rva00450AE9 / retail 0x450AE9 in Open-BFME-2).
	// RW 0x853AF3: retail makes the AI ignore the target as an obstacle (RW 0x66831A, AI + 0x164) before the move. NOT PORTED (S-859): retail's commands
	// 0x47 / 0x48 run their own move state (BFME2 AIMoveToStateSA, vtable 0xC11F00, onEnter 0x34C8C5 / update 0x347A51: a frame limit and an AI slot 136
	// call the port's AI_MOVE_TO lacks), and with only the ignore the port's plain move goes to the target's centre unadjusted: the BFME2 tutorial's
	// outpost capture and skirmish AI attacks stall (test_bfme2camp1 Beginner Tutorial objective 5, test_skirmish_ai_attack Isengard arrival)
	++m_unported;
	// RW 0x853AFB .. 0x853B15: a STRUCTURE target (template + 0x108 bit 7), a target on the ground layer (RW 0x68BBE0 == 1) or StartAbilityRange (+ 0x4C)
	// not above 50 (RW 0xBD88C4, comiss / ja, read at RW 0x853A2E) moves to the object (RW 0x852DC5(target, 2): AI command 0x48)
	static const int kStructure = ObjectTemplateInfoBuilder::kindOfIndex("STRUCTURE");
	const bool structure = kStructure >= 0 && t->isKindOf((unsigned)kStructure);
	const float range = m_data->m_startAbilityRange;
	if (!structure && AIWorld::objectLayer(*t) != LAYER_GROUND && range > 50.0f)
	{
		// RW 0x853B17 .. 0x853B49: the target's position, moved to the approach point (RW 0x851607; its answer is not read), then RW 0x853ADB:
		// RW 0x852D59(point, 2), AI command 0x47
		Coord3D pos = *t->getPosition();
		(void)approachPoint(pos, range);
		if (bird)
		{
			bird->aiAbilityMoveTo(pos, CMD_FROM_AI); // lane FLY-1: the bird takes command 0x47 itself (RW 0x76D995)
			return;
		}
		ai->aiMoveToPosition(pos, CMD_FROM_AI);
		return;
	}
	if (bird)
	{
		bird->aiAbilityMoveToObject(t, CMD_FROM_AI); // RW 0x852DC5(target, 2): command 0x48 keeps the ID until RW 0x76DAEE executes it
		return;
	}
	ai->aiMoveToObject(t, CMD_FROM_AI); // RW 0x853B53: RW 0x852DC5(target, 2)
}

// lane APPROACH-859: RW 0x851607 (thiscall, ret 8; BFME2 1.06 retail 0x44E85E, Open-BFME-2 SpecialAbilityUpdate::rva0044E85E, the same body).
// TARGET facts: the caster's layer (RW 0x68BBE0) above 1 answers true with `pos` unchanged; no AI (+ 0x260) answers false. dir = pos - caster (SSE subss,
// z = 0), the step count = -1 - cvttss2si(range mulss -0.1f) (RW 0xBDBC70), dir normalised by RW 0x405553 (x87 length (z*z + y*y) + x*x, CRT sqrt, then
// 1.0f divss the stored length and mulss each component), times 10.0f (RW 0xBD83D8). Each step subtracts dir from the point (SSE); the first point
// whose layer for the caster (TerrainLogic::getLayerForDestination RW 0x680A75) is the ground (1) and that the pathfinder reaches quickly from the
// caster's position (RW 0x6F5BB0(caster, its position, point, 0)) is written back (true). None: false, `pos` unchanged.
bool SpecialAbilityUpdate::approachPoint(Coord3D &pos, float range) const
{
	const Object *obj = getObject();
	if (AIWorld::objectLayer(*obj) > LAYER_GROUND)
	{
		return true; // RW 0x85161B
	}
	const AIUpdateInterface *ai = obj->getAIUpdateInterface();
	AIWorld *world = obj->logic().aiWorld();
	if (!ai || !world)
	{
		return false; // RW 0x851627 (the port's AI world exists whenever an AI does)
	}
	const Coord3D &from = *obj->getPosition();
	Coord3D dir = { SimMath::subf32(pos.x, from.x), SimMath::subf32(pos.y, from.y), 0.0f };
	// RW 0x85168C .. 0x8516A3: or edi, -1; sub edi, eax (32-bit: -1 - 0x80000000 wraps to 0x7FFFFFFF, the value the 64-bit difference gives)
	const long long steps = -1LL - (long long)SimMath::cvttss2si(SimMath::mulf32(range, -0.1f));
	// RW 0x405553
	const double sumSq = SimMath::pc24AddW(SimMath::pc24AddW(SimMath::pc24MulW(dir.z, dir.z), SimMath::pc24MulW(dir.y, dir.y)), SimMath::pc24MulW(dir.x, dir.x));
	const float length = SimMath::fstpDword(SimMath::sqrtPC24(sumSq));
	if (!(length > 0.0f))
	{
		// INFERENCE: retail has no zero test (1 / 0 makes every step NaN and no NaN point passes the layer / path tests in retail's cell lookups); the
		// port's cell lookup is not specified for NaN, so a caster standing on the target's position finds no point
		return false;
	}
	const float inv = SimMath::divf32(1.0f, length);
	dir.x = SimMath::mulf32(SimMath::mulf32(dir.x, inv), 10.0f); // RW 0x8516C9 .. 0x8516D1
	dir.y = SimMath::mulf32(SimMath::mulf32(dir.y, inv), 10.0f);
	dir.z = SimMath::mulf32(SimMath::mulf32(dir.z, inv), 10.0f);
	Coord3D point = pos;
	const Pathfinder &pf = world->pathfinder();
	for (long long i = 0; i < steps; ++i)
	{
		point.x = SimMath::subf32(point.x, dir.x); // RW 0x851702 .. 0x851725
		point.y = SimMath::subf32(point.y, dir.y);
		point.z = SimMath::subf32(point.z, dir.z);
		if (pf.getLayerAt(ai->adapter(), point) != LAYER_GROUND) // RW 0x85172E
		{
			continue;
		}
		if (world->pathfinder().quickDoesPathExist(ai->adapter(), &from, &point, nullptr)) // RW 0x85174A
		{
			pos = point; // RW 0x85175F
			return true;
		}
	}
	return false;
}

// RW 0x85241F (lane MODCOMPAT-MOD1): SPECIAL_GRAB_PASSENGER (0x27) with a target that is neither SHRUBBERY (template + 0x108 bit 6) nor GRAB_AND_KILL
// (+ 0x114 bit 3) prepares 0 frames (it triggers at once); else PreparationTime
unsigned SpecialAbilityUpdate::preparationFrames() const
{
	if (m_data->m_specialPowerTemplate && m_data->m_specialPowerTemplate->m_type == 0x27)
	{
		static const int kShrubbery = ObjectTemplateInfoBuilder::kindOfIndex("SHRUBBERY");
		static const int kGrabAndKill = ObjectTemplateInfoBuilder::kindOfIndex("GRAB_AND_KILL");
		const Object *t = target();
		if (t && !(kShrubbery >= 0 && t->isKindOf((unsigned)kShrubbery)) && !(kGrabAndKill >= 0 && t->isKindOf((unsigned)kGrabAndKill)))
		{
			return 0;
		}
	}
	return m_data->m_preparationFrames;
}

// RW 0x853BEC
void SpecialAbilityUpdate::startPreparation()
{
	Object *obj = getObject();
	m_prepFrames = preparationFrames(); // RW 0x85241F
	if (m_prepFrames != 0)
	{
		// RW 0x853C1B: the AI faces the target (vslot 0xEC: S-859); PREPARING on, UNPACKING / RAISING_FLAG off, the unpacking variation
		ModelConditionBitsHelper::clearAndSet(*obj, { kMcUnpacking, kMcRaisingFlag }, { kMcPreparing });
		setUnpackingVariation();
	}
	// RW 0x853CE5 .. 0x853E1B: the capture enums (0x15 and 0x1A: S-860)
	const int prepType = m_data->m_specialPowerTemplate ? m_data->m_specialPowerTemplate->m_type : 0;
	if (prepType == 0x1D)
	{
		// lane HERO-2, RW 0x853D31 .. 0x853D9F: SPECIAL_INFANTRY_CAPTURE_BUILDING: a target of the object's own team ends the preparation here (no trigger, no
		// statuses: RW 0x853D59 -> 0x853ED0); else UNPACKING off, RAISING_FLAG on (RW 0x68D607); the drawable's capture colour (RW 0x6726E6) and the radar
		// event of a local target (RW 0x853E1D) are the client's
		Object *t = target();
		if (t && t->getTeam() == obj->getTeam())
		{
			return;
		}
		ModelConditionBitsHelper::clearAndSet(*obj, { kMcUnpacking }, { kMcRaisingFlag });
	}
	else if (prepType == 0x15 || prepType == 0x1A)
	{
		++m_unported; // RW 0x853CF4 / 0x853DB2 (S-860)
	}
	if (SpecialPowerModule *spm = mySpecialPowerModule())
	{
		spm->triggerFromUpdate(); // RW 0x853E4A: the power module's vslot 0x38 (RW 0x897D25 -> 0x897987(null))
	}
	aiIdleFromAI();
	obj->setStatus(kStatusUsingAbility, true);  // RW 0x68D440(USING_ABILITY | SPECIAL_ABILITY_PACKING_UNPACKING_OR_USING, 1)
	obj->setStatus(kStatusPackingUsing, true);
	// RW 0x853E6F: PrepSoundLoop (client)
}

// RW 0x8522E3: within AbilityAbortRange of the target (the edge distance) or the location (RW 0x6CA525)
bool SpecialAbilityUpdate::withinAbortRange() const
{
	const Object *obj = getObject();
	float dist2 = 0.0f;
	if (m_targetID == INVALID_ID)
	{
		if (isZero(m_targetPos))
		{
			return true;
		}
		dist2 = CircleDistanceSquaredToPoint(*obj->getPosition(), CombatQueries::boundingCircleRadius(*obj), m_targetPos);
		// lane STARTRANGE-1: RW 0x8523FC .. 0x85240B: SPECIAL_GRAB_PASSENGER (0x27) takes 400.0 (RW 0xC55874) off it here too (subss)
		if (m_data->m_specialPowerTemplate && m_data->m_specialPowerTemplate->m_type == 0x27)
		{
			dist2 = SimMath::sseSub(dist2, 400.0f);
		}
	}
	else if (const Object *t = target())
	{
		dist2 = CombatQueries::edgeDistanceSquared2D(*obj, *obj->getPosition(), *t, *t->getPosition());
	}
	return dist2 <= SimMath::mulf32(m_data->m_abilityAbortRange, m_data->m_abilityAbortRange);
}

// RW 0x852A3E: out of AbilityAbortRange ends it; the capture enums (lane HERO-2: 0x1D / 0x1A) end it without a target or with an ALLIED one (RW 0x68D7AB
// == 2); DoCaptureFX's flash of the target's drawable (the + 0x70 accumulator, RW 0x852B21 ..) is the client's; SPECIAL_MISSILE_DEFENDER 0x15: S-860
bool SpecialAbilityUpdate::continuePreparation()
{
	if (m_data->m_abilityAbortRange < 10000000.0f && !withinAbortRange()) // RW 0x852A5E: comiss 1e7, AbilityAbortRange
	{
		return false;
	}
	const int type = m_data->m_specialPowerTemplate ? m_data->m_specialPowerTemplate->m_type : 0;
	if (type == 0x15)
	{
		++m_unported;
	}
	else if (type == 0x1D || type == 0x1A)
	{
		const Object *t = target();
		if (!t || getObject()->getRelationship(*t) == ALLIES)
		{
			return false;
		}
	}
	return true;
}

// RW 0x853EDF
void SpecialAbilityUpdate::triggerAbilityEffect()
{
	Object *obj = getObject();
	GameLogic &logic = obj->logic();
	++m_abilitiesTriggered;
	SpecialPowerModule *spm = mySpecialPowerModule();
	if (spm && m_data->m_chainedButton.empty())
	{
		spm->startPowerRecharge(1.0f); // RW 0x853F2A: vslot 0x3C(1.0)
	}
	++m_triggerCount;
	if (m_data->m_awardXPForTriggering != 0)
	{
		if (ExperienceTracker *xp = obj->getExperienceTracker())
		{
			xp->addExperiencePoints((float)m_data->m_awardXPForTriggering, true, true, true, false); // RW 0x79D833(xp, 1, 1, 1, 0)
		}
	}
	const int skill = m_data->m_skillPointsForTriggering == -1 ? m_data->m_awardXPForTriggering : m_data->m_skillPointsForTriggering;
	if (skill > 0)
	{
		if (Player *p = obj->getControllingPlayer())
		{
			p->science().addSkillPoints((float)skill, false); // RW 0x782AA4(points, 0)
		}
	}
	// PORT-113, RW 0x853FA5 .. 0x853FCB: with TheLightPointSystem (RW 0xDE8C04; retail always has one) and an owner, the owner pays the
	// LightPointCost of the data's special power template (data + 0x38, its final override + 0x30) through RW 0x6AA91D
	if (TheLightPointSystem && m_data->m_specialPowerTemplate)
	{
		if (Player *p = obj->getControllingPlayer())
		{
			p->spendLightPoints(m_data->m_specialPowerTemplate->getFinalOverride()->m_lightPointCost);
		}
	}
	// RW 0x853FC0: TriggerSound (client; added for the object before the loop below,
	// BFME2 0x85116E the same order); RW 0x854008: ActiveLoopSound
	if (!m_data->m_triggerSound.empty())
	{
		const Player *p = obj->getControllingPlayer();
		AudioApi::playSoundForObject(m_data->m_triggerSound, obj->getID(), p ? p->getPlayerIndex() : -1);
	}
	startActiveLoopSound(); // RW 0x854008
	const SpecialPowerTemplate *t = m_data->m_specialPowerTemplate;
	const int type = t ? t->m_type : 0;
	if (type == 0x80 || type == 0x8F)
	{
		// RW 0x854841: the object's AutoHealBehavior is triggered by the button (Aragorn's Athelas, RW 0x855431)
		if (AutoHealBehavior *heal = dynamic_cast<AutoHealBehavior *>(obj->findModule("AutoHealBehavior")))
		{
			heal->triggerByButton();
		}
	}
	else if (type == 0x20)
	{
		// RW 0x8544CD .. 0x8544E8 (lane STEALTH-2): SPECIAL_DISGUISE_AS_VEHICLE: the object's StealthUpdate (RW 0x68FBD3) disguises it as the target (RW 0x776117)
		Object *victim = target();
		StealthUpdate *st = victim ? StealthUpdate::of(*obj) : nullptr;
		if (st)
		{
			st->disguiseAsObject(victim);
		}
	}
	else if (type == 0x89)
	{
		// RW 0x85491F .. 0x854977 (lane HERO-2): SPECIAL_SCREECH dispatches the script event BeScary (slot 8 of RW 0x73449A) to the object through RW 0x7379CB
		// with the arguments (the object: kind 3 at args + 0x18, its id at + 0x10; EffectRange: kind 1 at + 0x30, the float at + 0x20); retail's handler
		// RadiateTerrorEx (Scripts.lua) broadcasts BeTerrified to the enemies within it
		LuaEventArgs args;
		args.arg[0] = LuaEventArg::makeObject((int)obj->getID());
		args.arg[1] = LuaEventArg::makeReal(m_data->m_effectRange);
		logic.dispatchScriptEvent(LUAEVENT_BeScary, *obj, args);
	}
	else if (type == 0x85)
	{
		// RW 0x854981 .. 0x8549DD (lane HERO-2): SPECIAL_ATTRIBUTEMOD_CANCELDISGUISE: a DISGUISED object's SpecialDisguiseUpdate ends the disguise (RW 0x8B4702(0))
		if (obj->testModelCondition(300))
		{
			if (SpecialDisguiseUpdate *sd = SpecialDisguiseUpdate::of(*obj))
			{
				sd->cancelDisguise(false);
			}
		}
	}
	else if (type == 0x1A || type == 0x1D)
	{
		if (!captureTarget(spm))
		{
			return; // RW 0x854901: a capture that does not happen skips the common end (stealth, freeze, modifier)
		}
	}
	else if (type == 0x27 || type == 0x28)
	{
		grabTrigger(type);
	}
	else if (type == 0x15 || type == 0x2A)
	{
		++m_unported; // the laser-guided missiles / charge enums of the switch: S-860
	}
	if (m_data->m_loseStealthOnTrigger)
	{
		// RW 0x85488A .. 0x8548C0 (lane STEALTH-2): the object's StealthUpdate marks it detected (RW 0x7767A9(0, 1, null, horde)) and the InvisibilityManager
		// too (RW 0x81C32C(object, null, 0, 1))
		if (StealthUpdate *st = StealthUpdate::of(*obj))
		{
			st->markAsDetected(0, 1, nullptr, true);
		}
		logic.invisibility().markDetected(obj, nullptr, 0, 1);
	}
	if (m_data->m_freezeAfterTriggerFrames != 0)
	{
		obj->setDisabled(kDisabledHeld, now() + m_data->m_freezeAfterTriggerFrames); // RW 0x6907F1(3, now + frames)
	}
	if (!m_data->m_triggerAttributeModifier.empty())
	{
		obj->addAttributeModifier(m_data->m_triggerAttributeModifier, (int)m_data->m_attributeModifierDuration); // RW 0x68F1A8
	}
	(void)logic;
}

// lane MODCOMPAT-MOD1: RW 0x8540A1 .. 0x8544C8, the grab enums of the trigger (SPECIAL_GRAB_PASSENGER 0x27, SPECIAL_GRAB_CHUNK 0x28; the trigger count was
// raised before). The first trigger, with the object's contain (+ 0x258; none: nothing): without a target object the tree at the target location within
// 5.0 (RW 0xBDAE58, TheTerrainLogic RW 0x67F52B(loc, 5, 1, 1)) becomes a tree object (RW 0x68449B, TerrainTrees::makeTreeObject) that is the target. A
// CHUNK_VENDOR target of 0x28 or a ROCK_VENDOR target of 0x27 hands out its GrabObject (the body's slot 0x74, made by RW 0x6D165E, produced by the object
// and contained) and is hurt (RW 0x697E50): ported in PORT-78. Any other target the contain accepts (slot 0x98(target, 1, 0)) leaves the horde
// that holds it (the holder's horde interface slot 0x38) and is contained (slot 0x9C); a GRAB_AND_KILL target (template + 0x114 bit 3) shows PREPARING
// (Object + 0x114 bit 31). The second trigger with a target: a SHRUBBERY target shows CLUB (+ 0x114 bit 27); a GRAB_AND_KILL one is let go (slot 0xA4(target,
// 0)), PREPARING clears on the object and the target, the object shows the UnpackingVariation's PACKING_TYPE and the ability has no target (+ 0x7D)
void SpecialAbilityUpdate::grabTrigger(int type)
{
	Object *obj = getObject();
	Object *t = target();
	static const int kShrubbery = ObjectTemplateInfoBuilder::kindOfIndex("SHRUBBERY");
	static const int kGrabAndKill = ObjectTemplateInfoBuilder::kindOfIndex("GRAB_AND_KILL");
	static const int kChunkVendor = ObjectTemplateInfoBuilder::kindOfIndex("CHUNK_VENDOR");
	static const int kRockVendor = ObjectTemplateInfoBuilder::kindOfIndex("ROCK_VENDOR");
	static const int kClub = CombatNames::modelCondition("CLUB"); // 91
	auto kind = [](const Object &o, int bit) { return bit >= 0 && o.isKindOf((unsigned)bit); };
	if (m_triggerCount == 1)
	{
		ContainModuleInterface *contain = obj->getContain();
		if (!contain)
		{
			return;
		}
		if (!t)
		{
			// RW 0x8540D4 .. 0x854112: the tree at the location becomes an object, which is the target from now on (+ 0x40)
			TerrainTrees &trees = obj->logic().trees();
			t = trees.findClosestTree(m_targetPos, 5.0f, true, 1) ? trees.makeTreeObject(m_targetPos) : nullptr; // RW 0xBDAE58
			if (!t)
			{
				return;
			}
			m_targetID = t->getID();
		}
		const bool vendor = (kind(*t, kChunkVendor) && type == 0x28) || (kind(*t, kRockVendor) && type == 0x27);
		if (vendor)
		{
			// RW 0x85415C: missing body ends the ability; an empty name skips only the creation. A name that is no object template (RW 0x8541A8 finds
			// none, and retail would make an object of no template) is reported by name and ends the grab here: no object, no hurt, no FX
			BodyModuleInterface *body = t->getBodyModule();
			if (!body)
			{
				return;
			}
			GameLogic &logic = obj->logic();
			const std::string name = body->getGrabObjectName();
			if (!name.empty())
			{
				const ThingTemplate *tt = logic.things().findTemplate(name); // RW 0x8541A8
				if (!tt)
				{
					++m_unported;
					logic.noteStop("[S-860] SpecialAbilityUpdate: the vendor " + t->getTemplate()->getName() + "'s GrabObject '" + name +
						"' is no object template (RW 0x8541A8): the grab stops, nothing is made or hurt");
					return;
				}
				if (Object *created = logic.newObject(tt, nullptr, ObjectStatusMaskType{})) // RW 0x8541DC
				{
					created->setProducer(obj); // RW 0x8541EC
					contain->addToContain(created); // RW 0x8541F7
				}
			}
			DamageInfo hit; // RW 0x8541FD .. 0x854247
			hit.m_input.m_sourceID = 0;
			hit.m_input.m_damageType = DAMAGE_STRUCTURAL;
			constexpr int kClubbingFX = 7; // RW 0x85423D, DamageFXTypeNames index CLUBBING
			hit.m_input.m_damageFXOverride = kClubbingFX;
			hit.m_input.m_deathType = DEATH_NONE;
			hit.m_input.m_amount = body->getGrabDamage();
			t->doAttemptDamage(hit); // RW 0x697E50, not the delayed attemptDamage path
			body = t->getBodyModule(); // RW 0x854254, 0x8542CE
			const Coord2D offset = body->getGrabOffset();
			const float *basis = obj->getBasis();
			const float a = (float)SimMath::atan2d(basis[3], basis[0]); // RW 0x854285 -> 0xB261F0: fpatan on the transform, then fstp float (S-081)
			const float sn = SimMath::sinf32(a), cs = SimMath::cosf32(a); // RW 0x8542A9, 0x8542B7; S-081
			Coord3D pos = *obj->getPosition();
			pos.x = SimMath::addf32(pos.x, SimMath::subf32(SimMath::mulf32(cs, offset.x), SimMath::mulf32(sn, offset.y)));
			pos.y = SimMath::addf32(pos.y, SimMath::addf32(SimMath::mulf32(cs, offset.y), SimMath::mulf32(sn, offset.x)));
			if (const std::string *fx = body->getGrabFXName())
			{
				FXEvent e = FXEventLog::objectEvent(FXEvent::POSITION_FX, "GrabFX", logic.getFrame(), *fx, *obj);
				e.position = pos; // RW 0x8542BC .. 0x854346
				e.secondaryPosition = pos; // RW 0x85430B: same position as the fifth argument
				e.hasSecondaryPosition = true;
				e.weaponSpeed = 100.0f; // RW 0x8542DC: constant 0xBD88D8
				e.drawableMatrix = true; // RW 0x85432D -> 0x6765B9: the grabber drawable's transform
				logic.fxEvents().emit(e);
			}
			return;
		}
		if (!contain->isValidContainerFor(*t, true, false)) // slot 0x98(target, 1, 0)
		{
			return;
		}
		if (Object *holder = t->getContainedBy()) // + 0x27C
		{
			ContainModuleInterface *hc = holder->getContain();
			if (hc && hc->getHordeContainInterface())
			{
				hc->removeFromContain(t); // the horde interface's slot 0x38 (RW 0x87393E removeMemberFromHorde), as GiantBirdAIUpdate's grab
			}
		}
		contain->addToContain(t); // slot 0x9C
		if (kind(*t, kGrabAndKill))
		{
			setCondition(*t, kMcPreparing, true); // + 0x114 |= 0x80000000
		}
		return;
	}
	if (m_triggerCount != 2 || !t)
	{
		return;
	}
	if (kind(*t, kShrubbery))
	{
		setCondition(*t, kClub, true); // + 0x114 |= 0x8000000
		return;
	}
	if (!kind(*t, kGrabAndKill))
	{
		return;
	}
	if (ContainModuleInterface *contain = obj->getContain())
	{
		contain->removeFromContain(t); // slot 0xA4(target, 0)
	}
	setCondition(*obj, kMcPreparing, false);
	setCondition(*t, kMcPreparing, false);
	setUnpackingVariation(); // RW 0x85444A .. 0x8544BD: the data's UnpackingVariation (+ 0x6C) as at RW 0x853C64
	m_noTarget = true;       // + 0x7D
}

// lane HERO-2: RW 0x8544F2 .. 0x854772, the capture of SpecialAbilityUpdate's trigger (SPECIAL_INFANTRY_CAPTURE_BUILDING 0x1D, SPECIAL_BLACKLOTUS 0x1A). The
// building is the target when the special power template has an ObjectFilter that allows it (RW 0x762977 / 0x7640C1(target, null)), else the closest
// LINKED_TO_FLAG object within 150 (RW 0xC041F8) of the target (ThePartitionManager RW 0xA39090, distance type 1, the KindOf filter RW 0x445139): the capture
// flag's structure. Nothing happens when there is none or when both are already the object's team's. Then the target (when it is not the building:
// START_CAPTURE off, CAPTURED on) and the building take the default team of the object's player (RW 0x6996DC), the building gets CAPTURED, the target's
// capturer (+ 0x80) clears, and the 0x1A enum restarts the power's recharge. Not ported (S-1225, noted): a garrisonable contain's passengers (vslots 0xA8 /
// 0x54), an UNDER_CONSTRUCTION building's production cancel and score counts (RW 0x85463E .. 0x8546B5), the upgrades reset RW 0x68E083 (S-952); the radar /
// EVA / drawable calls are the client's. Lane DECOMP-3: the skirmish AI's object events RW 0x6A99CB / 0x6A9D9C around the building's capture. Returns false when nothing was captured
bool SpecialAbilityUpdate::captureTarget(SpecialPowerModule *spm)
{
	Object *obj = getObject();
	GameLogic &logic = obj->logic();
	Object *t = target();
	if (!t || !spm)
	{
		return false;
	}
	const SpecialPowerTemplate *spt = spm->getSpecialPowerTemplate();
	Object *building = nullptr;
	if (spt && spt->m_objectFilter && ObjectFilterMatch::isValid(spt->m_objectFilter.get()))
	{
		if (!ObjectFilterMatch::allows(logic, *spt->m_objectFilter, *t, nullptr))
		{
			return false;
		}
		building = t;
	}
	else
	{
		static const int kLinked = ObjectTemplateInfoBuilder::kindOfIndex("LINKED_TO_FLAG"); // KindOf 0x32
		PartitionFilterFn linked([](Object &o) { return kLinked >= 0 && o.isKindOf((unsigned)kLinked); });
		building = logic.partition().getClosestObject(*t->getPosition(), 150.0f, FROM_BOUNDINGSPHERE_2D, { &linked });
		if (!building)
		{
			return false;
		}
	}
	if (t->getTeam() == obj->getTeam() && building->getTeam() == obj->getTeam())
	{
		return false;
	}
	Player *owner = obj->getControllingPlayer();
	Team *team = owner ? owner->getDefaultTeam() : nullptr; // Player + 0x30C
	ContainModuleInterface *contain = building->getContain() ? building->getContain() : t->getContain();
	if (contain && contain->isGarrisonable())
	{
		logic.noteStop("[S-1225] capture: a garrisonable contain's vslots 0xA8 / 0x54 (its passengers) are not called");
	}
	if (t != building)
	{
		if (building->testStatus((unsigned)ObjectTemplateInfoBuilder::objectStatusIndex("UNDER_CONSTRUCTION")) && building->getControllingPlayer())
		{
			logic.noteStop("[S-1225] capture: an UNDER_CONSTRUCTION building's production cancel and score counts (RW 0x85463E .. 0x8546B5) are not ported");
		}
		ModelConditionBitsHelper::clearAndSet(*t, { kMcStartCapture }, { kMcCaptured }); // RW 0x8546DC
		t->setCapturedTeam(team);                                                       // RW 0x8546F6 / 0x854702
	}
	logic.skirmishAI().objectRemoved(*building); // RW 0x854712 (lane DECOMP-3): the skirmish AI manager's removal with the old owner
	building->setCapturedTeam(team); // RW 0x854719 / 0x854725
	setCondition(*building, kMcCaptured, true); // RW 0x85473B
	t->setCapturerID(INVALID_ID);    // RW 0x854740
	logic.skirmishAI().objectAdded(*building); // RW 0x85474D: and the add with the new one (the team change's own pair ran too: a building that changed owner is
	                                           // registered twice, RW's plain push_back)
	if (spt && spt->m_type == 0x1A)
	{
		spm->startPowerRecharge(1.0f); // RW 0x854764
	}
	++m_captures;
	return true;
}

// RW 0x8549E7
void SpecialAbilityUpdate::finishAfterPacking()
{
	m_withinRange = false;
	m_packingState = 0;
	const bool hasTarget = !isZero(m_targetPos) || m_targetID != INVALID_ID;
	if (m_data->m_fleeRangeAfterCompletion == 0.0f || !hasTarget)
	{
		if (m_data->m_chainedButton.empty())
		{
			aiIdleFromAI();
		}
		else
		{
			++m_unported; // RW 0x854A6B: the ChainedButton command (S-859)
		}
	}
	else
	{
		++m_unported; // RW 0x854AD8: the flee move (S-859)
	}
	finishAbility(false, false);
}

// RW 0x851E9F
bool SpecialAbilityUpdate::handlePackingProcessing()
{
	if (m_packFramesLeft == 0)
	{
		return false;
	}
	if (--m_packFramesLeft != 0)
	{
		// RW 0x851EC1: LoseStealthOnTrigger's unstealth PreTriggerUnstealthTime before the end (S-859)
		return true;
	}
	Object *obj = getObject();
	ModelConditionBitsHelper::clearAndSet(*obj, { kMcUnpacking, kMcPackingType1, kMcPackingType2, kMcPackingType3, kMcPackingType4, kMcPackingType5, kMcPackingType6, kMcPacking }, {});
	if (m_packingState == 2)
	{
		if (m_data->m_flipOwnerAfterUnpacking)
		{
			obj->setOrientation(SimMath::addf32(obj->getOrientation(), 3.14159274f)); // lane HERO-2, RW 0x851F05: addss PI (RW 0xBDD388), RW 0x70C31E
		}
		m_packingState = 4;
		const int type = m_data->m_specialPowerTemplate ? m_data->m_specialPowerTemplate->m_type : 0;
		if (type == 0x1D)
		{
			// lane HERO-2, RW 0x851F39 .. 0x851FE7: the target no other object is capturing (+ 0x80) loses CANCEL_CAPTURE, records the capturer and plays
			// START_CAPTURE (off first when the teams differ, so the animation restarts); the capturer gets CAPTURING
			Object *t = target();
			if (t && (t->getCapturerID() == INVALID_ID || t->getCapturerID() == obj->getID()))
			{
				setCondition(*t, kMcCancelCapture, false);
				t->setCapturerID(obj->getID());
				if (obj->getTeam() != t->getTeam())
				{
					setCondition(*t, kMcStartCapture, false);
				}
				setCondition(*t, kMcStartCapture, true);
				setCondition(*obj, kMcCapturing, true);
			}
		}
		return false;
	}
	if (m_packingState == 1)
	{
		if (m_data->m_flipOwnerAfterPacking)
		{
			obj->setOrientation(SimMath::addf32(obj->getOrientation(), 3.14159274f)); // lane HERO-2, RW 0x852005
		}
		m_packingState = 3;
		finishAfterPacking();
		return true;
	}
	return false;
}

// RW 0x853468
void SpecialAbilityUpdate::startPacking(bool success)
{
	Object *obj = getObject();
	m_packingState = 1;
	const float f = m_data->m_packUnpackVariationFactor;
	const float r = obj->logic().random().getValueReal(SimMath::subf32(1.0f, f), SimMath::addf32(f, 1.0f), "SpecialAbilityUpdate.cpp", 0x581); // RW 0x6D332C
	m_packFramesLeft = (unsigned)SimMath::ftol2(SimMath::pc24MulW((double)m_data->m_packFrames, (double)r)); // fild PackTime; fmul st(1); RW 0xA3CFA4
	ModelConditionBitsHelper::clearAndSet(*obj, { kMcUnpacking, kMcRaisingFlag }, { kMcPacking });
	obj->setStatus(kStatusPackingUsing, true);
	setUnpackingVariation();
	// RW 0x853596: PackSound (client)
	const SpecialPowerTemplate *t = m_data->m_specialPowerTemplate;
	if ((!t || t->m_type != 0x2A) && obj->getAIUpdateInterface())
	{
		obj->getAIUpdateInterface()->aiBusy(CMD_FROM_AI); // RW 0x852E2A(0, 2): AI command 0x31
	}
	if (success && t)
	{
		const int type = t->getFinalOverride()->m_type; // RW 0x85365C / 0x85366A -> 0x688D3C, + 0x1C
		if (type == 0x1A || type == 0x1D)
		{
			// RW 0x853661 .. 0x85368D: SPECIAL_BLACKLOTUS_CAPTURE_BUILDING (0x1A) / SPECIAL_INFANTRY_CAPTURE_BUILDING (0x1D) -> 0x7DD (VoiceCaptureBuildingComplete)
			AudioApi::postUnitVoice(0x7DD, obj->getID());
		}
		// RW 0x853679 (0x7DE VoiceTaskComplete on other powers) and RW 0x8536BD (EvaEventToPlayOnSuccess) remain outside Port 86
	}
}

// RW 0x8536EA
void SpecialAbilityUpdate::startUnpacking()
{
	Object *obj = getObject();
	m_packingState = 2;
	const float f = m_data->m_packUnpackVariationFactor;
	const float r = obj->logic().random().getValueReal(SimMath::subf32(1.0f, f), SimMath::addf32(f, 1.0f), "SpecialAbilityUpdate.cpp", 0x5DA); // RW 0x6D332C
	m_packFramesLeft = (unsigned)SimMath::ftol2(SimMath::pc24MulW((double)m_data->m_unpackFrames, (double)r));
	ModelConditionBitsHelper::clearAndSet(*obj, { kMcPacking }, { kMcUnpacking });
	obj->setStatus(kStatusPackingUsing, true);
	setUnpackingVariation();
	if (m_data->m_customAnimCondition >= 0)
	{
		if (m_data->m_customAnimTriggerFrames == 0)
		{
			applyCustomAnim();
		}
		else
		{
			m_customAnimFrame = m_data->m_customAnimTriggerFrames + now();
		}
	}
	// RW 0x85383E .. 0x8538B6: SPECIAL_GRAB_CHUNK (0x28) and SPECIAL_SMITE_CANCELDISGUISE (0x84); UnpackSound (client)
	const int unpackType = m_data->m_specialPowerTemplate ? m_data->m_specialPowerTemplate->m_type : 0;
	if (unpackType == 0x28)
	{
		++m_unported; // RW 0x85384C: the grab enum's model condition (S-860)
	}
	else if (unpackType == 0x84 && obj->testModelCondition(300))
	{
		// RW 0x853884 .. 0x8538DD (lane HERO-2): a DISGUISED object's SpecialDisguiseUpdate ends the disguise (RW 0x8B4702(0))
		if (SpecialDisguiseUpdate *sd = SpecialDisguiseUpdate::of(*obj))
		{
			sd->cancelDisguise(false);
		}
	}
	if (obj->getAIUpdateInterface())
	{
		obj->getAIUpdateInterface()->aiBusy(CMD_FROM_AI); // RW 0x852E2A(0, 2)
	}
	if (m_data->m_triggerModelCondition != -1)
	{
		// RW 0x8538D9: the special model condition for _ftol(TriggerModelConditionDuration) frames
		obj->setSpecialModelConditionState(m_data->m_triggerModelCondition, (UnsignedInt)SimMath::ftol2((double)m_data->m_triggerModelConditionDuration));
	}
}

// RW 0x8530BA
// lane MODCOMPAT-MOD1: RW 0x85321E .. 0x853367, finishAbility's grab enums. Object + 0x4A4 is cleared (a field this engine does not read: unidentified). The
// target loses TAGGED (status 0x3F). After exactly one trigger: a SHRUBBERY target shows CLUB; else a CHUNK_VENDOR target clears the object's model condition
// 176 (+ 0x122 bit 0). Then, when the command options (+ 0x6C) have 0x4000 (the eat), the object's contain eats the target after the grab's TriggerTime
// (contain slot 0xAC, RW 0x865853: GrabPassengerAnimAndDuration + 8), the body's health becomes min(100, health / max * 100 + GrabPassengerHealGainPercent)
// percent (body slots 0x14 / 0x58(percent, 0)), the object and the target show the grab's AnimState for its AnimTime (RW 0x68B581) and the object's AI is
// busy for AnimTime (RW 0x852E2A(frames, 2))
void SpecialAbilityUpdate::grabFinish()
{
	Object *obj = getObject();
	Object *t = target();
	if (!t)
	{
		return;
	}
	static const int kTagged = ObjectTemplateInfoBuilder::objectStatusIndex("TAGGED"); // 0x3F
	if (kTagged < 0)
	{
		throw std::logic_error("SpecialAbilityUpdate RW 0x85324A: no TAGGED object status");
	}
	t->setStatus((unsigned)kTagged, false);
	if (m_triggerCount != 1)
	{
		return;
	}
	static const int kShrubbery = ObjectTemplateInfoBuilder::kindOfIndex("SHRUBBERY");
	static const int kChunkVendor = ObjectTemplateInfoBuilder::kindOfIndex("CHUNK_VENDOR");
	static const int kClub = CombatNames::modelCondition("CLUB"); // 91: + 0x114 bit 27
	if (kShrubbery >= 0 && t->isKindOf((unsigned)kShrubbery))
	{
		setCondition(*t, kClub, true);
	}
	else if (kChunkVendor >= 0 && t->isKindOf((unsigned)kChunkVendor))
	{
		setCondition(*obj, 176, false); // + 0x122 bit 0
	}
	if ((m_options & 0x4000u) == 0) // byte + 0x6D bit 6
	{
		return;
	}
	ContainModuleInterface *contain = obj->getContain();
	if (!contain)
	{
		return;
	}
	OpenContain *open = dynamic_cast<OpenContain *>(contain);
	if (!open)
	{
		throw std::logic_error("SpecialAbilityUpdate RW 0x8532EF: the grab's eat on a contain that is not an OpenContain (contain slot 0xAC is OpenContain's RW 0x865853)");
	}
	open->eatPassengerAfter(*t, (int)m_data->m_grabTriggerFrames, *obj);
	if (BodyModuleInterface *body = obj->getBodyModule())
	{
		// RW 0x8532F9 .. 0x853324: body slot 0x14 (ActiveBody RW 0x8C1D75: health / max in the FPU, 0 without a positive max), fmul 100.0f (RW 0xBD88D8),
		// fadd the heal gain (data + 0x30), fstp float [EBP - 0x14]; fcomip against 100.0f: above it, 100 (Sol review: the x87 24-bit precision control the
		// game runs at, as ConstructionModules' percentOfHealth)
		const float maxHealth = body->getMaxHealth();
		const double fraction = maxHealth > 0.0f ? SimMath::pc24DivW((double)body->getHealth(), (double)maxHealth) : 0.0;
		float percent = SimMath::fstpDword(SimMath::pc24AddW(SimMath::pc24MulW(fraction, 100.0), (double)m_data->m_grabPassengerHealGainPercent));
		if (100.0f < percent)
		{
			percent = 100.0f;
		}
		body->setInitialHealthPercent(percent); // slot 0x58(percent, 0)
	}
	if (m_data->m_grabAnimCondition >= 0)
	{
		obj->setSpecialModelConditionState(m_data->m_grabAnimCondition, m_data->m_grabAnimFrames); // RW 0x68B581(+ 0x24, + 0x28)
		t->setSpecialModelConditionState(m_data->m_grabAnimCondition, m_data->m_grabAnimFrames);
	}
	if (AIUpdateInterface *ai = obj->getAIUpdateInterface())
	{
		ai->aiBusyFor(m_data->m_grabAnimFrames, CMD_FROM_AI); // RW 0x852E2A(+ 0x28, 2)
	}
}

void SpecialAbilityUpdate::finishAbility(bool ownerDying, bool aborted)
{
	Object *obj = getObject();
	obj->setStatus(kStatusUsingAbility, false); // RW 0x68D440(USING_ABILITY | SPECIAL_ABILITY_PACKING_UNPACKING_OR_USING | NO_AUTO_ACQUIRE, 0)
	obj->setStatus(kStatusPackingUsing, false);
	obj->setStatus(kStatusNoAutoAcquire, false);
	if (AIUpdateInterface *ai = obj->getAIUpdateInterface())
	{
		(void)ai; // RW 0x853105: AI + 0x3CA = 0 and RW 0x6630D7 (the AI's goal flag: S-859)
	}
	// RW 0x85311B .. 0x853131: the active loop's handle (+ 0x38) is removed and set to 1 before the preparation ends (RW 0x85310D removes the prep
	// loop's + 0x34 inside endPreparation, RW 0x85260A)
	stopActiveLoopSound();
	endPreparation();
	if (SpecialPowerModule *spm = mySpecialPowerModule())
	{
		(void)spm; // RW 0x853148: the power module's vslot 0x4C (the "update finished" notice, RW 0x896F8E: S-859)
	}
	const SpecialPowerTemplate *t = m_data->m_specialPowerTemplate;
	const int type = t ? t->m_type : 0;
	if (type == 0x80 || type == 0x8F)
	{
		// RW 0x8531C9: the AutoHealBehavior goes back to waiting for its button (RW 0x85541B)
		if (AutoHealBehavior *heal = dynamic_cast<AutoHealBehavior *>(obj->findModule("AutoHealBehavior")))
		{
			heal->waitForButton();
		}
	}
	if (type == 0x27 || type == 0x28)
	{
		grabFinish();
	}
	if (type == 0x1D || type == 0x1A)
	{
		// lane HERO-2, RW 0x85318F .. 0x8531F0: a target still showing START_CAPTURE for this capturer loses it and the capturer, and shows CANCEL_CAPTURE for
		// LOGICFRAMES_PER_SECOND frames (RW 0xDE8E0C = RW 0xD9F608, RW 0x68B581)
		Object *t = target();
		if (t && t->testModelCondition(kMcStartCapture) && t->getCapturerID() == obj->getID())
		{
			t->setCapturerID(INVALID_ID);
			setCondition(*t, kMcStartCapture, false);
			t->setSpecialModelConditionState(kMcCancelCapture, 5);
		}
	}
	const unsigned paralyze = aborted ? m_data->m_paralyzeWhenAborted : m_data->m_paralyzeWhenCompleted;
	if (paralyze != 0)
	{
		++m_unported; // RW 0x852E2A(frames, 2): the AI's paralysis command 0x31 with a duration (S-859)
	}
	(void)ownerDying; // RW 0x85251A: the special objects (S-860)
	if (m_chargeSpeed)
	{
		aiIdleFromAI();
		m_chargeSpeed = false;
	}
	if (!m_keepActive)
	{
		m_active = false;
	}
	m_packingState = 0;
	m_withinRange = false;
	m_chargeMove = false;
	if (m_data->m_killAttributeModifierOnExit && !m_data->m_triggerAttributeModifier.empty())
	{
		obj->removeAttributeModifier(m_data->m_triggerAttributeModifier); // RW 0x68F259
	}
	// RW 0x8533C2: a player's object reports the ability's EffectDuration to the player (RW 0x7A1C0D, the special power timer display: S-850's HUD)
}

void SpecialAbilityUpdate::crc(StateHasher &h) const
{
	h.addI32(m_triggerCount);
	h.addU32(m_packFramesLeft);
	h.addU32(m_effectExpiry);
	h.addI32(m_packingState);
	h.addU32(m_prepFrames);
	h.addU32(m_targetID);
	h.addFloat(m_targetPos.x);
	h.addFloat(m_targetPos.y);
	h.addFloat(m_targetPos.z);
	h.addI32(m_persistentLeft);
	h.addU32(m_options);
	h.addBool(m_active);
	h.addU32(m_approachCounter);
	h.addBool(m_noTarget);
	h.addBool(m_facingIssued);
	h.addBool(m_facingDone);
	h.addBool(m_withinRange);
	h.addU32(m_customAnimFrame);
	h.addU32(m_abilitiesTriggered);
	h.addU32(m_captures); // lane HERO-2
}

// ---------------------------------------------------------------------------------------------------------------------------------
// WeaponFireSpecialAbilityUpdate
// ---------------------------------------------------------------------------------------------------------------------------------
namespace
{
// RW 0x6CEE0F (Weapon::loadAmmoNow) takes Object *source and reads only the owner's weapon bonus condition mask (+0x39C), GameData's global
// WeaponBonusSet ([0xDE4364]+0xAD0) and TheGameLogic->getFrame() ([0xDE412C]+0x40), without touching ObjectWeapons (Object::m_weapons is built
// after buildModules() at Object.cpp:454). Using a lightweight WeaponHost over Object avoids constructing a premature m_ownHost (ObjectWeapons) on
// objects that have a WeaponSet.
class ConstructorWeaponHost final : public WeaponHost
{
public:
	explicit ConstructorWeaponHost(Object &obj)
		: m_obj(obj)
	{
	}
	std::uint32_t currentFrame() override { return m_obj.logic().getFrame(); }
	GameLogicRandom &logicRandom() override { return m_obj.logic().random(); }
	std::uint32_t weaponBonusConditionMask() override { return m_obj.weaponBonusConditionMask(); }
	// GameData's global WeaponBonus set is the existing S-320 gap (the normal weapon host answers null as well); the constructor's ammo load
	// (Weapon::reloadAmmo) does not read the bonus
	const WeaponBonusSet *globalWeaponBonusSet() override { return nullptr; }
	float rateOfFireAttributeProduct() override { return 1.0f; }
	bool containedAmmo(const ObjectFilter &, unsigned &count) override
	{
		count = 0;
		return false;
	}
	bool ownerHasContainAmmo(const ObjectFilter &) override { return false; }
	int barrelCount(int) override { return 1; }
	int firingTrackerShotsAtTarget(bool, unsigned, const Coord3D &) override { return 0; }
	bool ownerPositionMatchesLastShot() override { return false; }
	void setOwnerDisabledUntil(std::uint32_t frame) override { m_obj.setDisabled(8, frame); }
	float groundHeightAt(float x, float y) override { return m_obj.logic().getGroundHeight(x, y); }
	Coord3D linearTargetPosition(float, float) override { return *m_obj.getPosition(); }

private:
	Object &m_obj;
};
} // namespace

// RW 0x895D98 (DONOR BFME2 0x00492708 WeaponFireSpecialAbilityUpdateCtor.cpp): look up SpecialWeapon (moduleData + 0xD0) via TheWeaponStore
// (RW 0x6CC5DF); a missing template leaves m_weapon (+0x88) null without an error, else allocate slot-0 weapon (RW 0x68B150), clear its owner id
// (RW 0x895E16: weapon + 8 = 0) and load its ammo now (RW 0x6CEE0F(m_object)).
WeaponFireSpecialAbilityUpdate::WeaponFireSpecialAbilityUpdate(Thing *thing, const WeaponFireSpecialAbilityUpdateModuleData *data)
	: SpecialAbilityUpdate(thing, data)
	, m_wf(data)
{
	const WeaponTemplate *wt = (!m_wf->m_specialWeapon.empty() && TheWeaponStore) ? TheWeaponStore->findWeaponTemplate(m_wf->m_specialWeapon) : nullptr;
	if (wt)
	{
		Object *obj = getObject();
		m_weapon = std::make_unique<Weapon>(wt, PRIMARY_WEAPON, obj->logic().getFrame()); // RW 0x68B150(template, 0)
		m_weapon->setOwnerID(0);                                                          // RW 0x895E16
		ConstructorWeaponHost loadHost(*obj);
		m_weapon->loadAmmoNow(loadHost); // RW 0x6CEE0F(m_object)
	}
}

ObjectWeapons *WeaponFireSpecialAbilityUpdate::weaponHost()
{
	if (ObjectWeapons *w = getObject()->getWeapons())
	{
		return w;
	}
	if (!m_ownHost)
	{
		m_ownHost = std::make_unique<ObjectWeapons>(*getObject()); // lane WALL-1: an object without a weapon set (see m_ownHost)
	}
	return m_ownHost.get();
}

WeaponFireSpecialAbilityUpdate::~WeaponFireSpecialAbilityUpdate() = default;

// the model condition of WhichSpecialWeapon (RW 0x895F10: 1 .. 3 SPECIAL_WEAPON_ONE .. THREE at Object + 0x128, 4 .. 6 FOUR .. SIX at + 0x154)
int WeaponFireSpecialAbilityUpdate::specialWeaponCondition() const
{
	switch (m_wf->m_whichSpecialWeapon)
	{
	case 1: return 244;
	case 2: return 245;
	case 3: return 246;
	case 4: return 588;
	case 5: return 589;
	case 6: return 590;
	default: return -1;
	}
}

// RW 0x895E60
bool WeaponFireSpecialAbilityUpdate::continuePreparation()
{
	if (m_wf->m_skipContinue && m_triggerCount == 2)
	{
		return false;
	}
	return SpecialAbilityUpdate::continuePreparation();
}

// RW 0x895ECE
void WeaponFireSpecialAbilityUpdate::startUnpacking()
{
	SpecialAbilityUpdate::startUnpacking();
	if (!(m_wf->m_skipContinue && m_triggerCount != 0))
	{
		setCondition(*getObject(), specialWeaponCondition(), true);
		if (isHorde(*getObject()))
		{
			++m_unported; // RW 0x6944A5: the horde passes the condition to its members (S-859)
		}
	}
	if (m_wf->m_playWeaponPreFireFX)
	{
		++m_unported; // RW 0x895FC4: the weapon's PreAttackFX at the target (client)
	}
}

// RW 0x8961F7
void WeaponFireSpecialAbilityUpdate::triggerAbilityEffect()
{
	Object *obj = getObject();
	ObjectWeapons *weapons = m_weapon ? weaponHost() : obj->getWeapons();
	// RW 0x896210: the FiringTracker's RW 0x8E302A(1) (the object's + 0x248) is COMBAT-1's: not called here
	if (!(isHorde(*obj) && m_data->m_suppressForHordes))
	{
		Object *victim = target();
		if (victim && isHorde(*victim))
		{
			// RW 0x896263: a horde target is shot through one of its members (HordeContain vslot 0x110)
			if (ContainModuleInterface *c = victim->getContain())
			{
				const ContainModuleInterface::ContainedItemsList *items = c->getContainedItemsList();
				if (items && !items->empty())
				{
					victim = items->front();
				}
			}
		}
		if (m_weapon && weapons && weapons->extraWeaponStatus(*m_weapon) == 0) // RW 0x6CDCE7 == READY_TO_FIRE
		{
			m_weapon->setOwnerID(obj->getID());
			if (!victim)
			{
				const Coord3D at = (isZero(m_targetPos) || m_wf->m_needLivingTargets) ? *obj->getPosition() : m_targetPos;
				weapons->fireExtraWeaponAt(*m_weapon, at); // RW 0x6CF3D2
			}
			else
			{
				weapons->fireExtraWeapon(*m_weapon, *victim); // RW 0x6CF328
			}
			++m_shots;
			obj->setStatus(kStatusIgnoreAI, true); // RW 0x6907BD(now + BusyForDuration): IGNORE_AI_COMMAND and its expiry (Object + 0x448)
			obj->setIgnoreAICommandUntil(now() + m_wf->m_busyForFrames);
		}
	}
	SpecialAbilityUpdate::triggerAbilityEffect();
	if (SpecialPowerModule *spm = mySpecialPowerModule())
	{
		spm->startPowerRecharge(1.0f); // RW 0x896354
	}
}

// RW 0x896033
void WeaponFireSpecialAbilityUpdate::finishAbility(bool ownerDying, bool aborted)
{
	SpecialAbilityUpdate::finishAbility(ownerDying, aborted);
	setCondition(*getObject(), specialWeaponCondition(), false);
}

void WeaponFireSpecialAbilityUpdate::crc(StateHasher &h) const
{
	SpecialAbilityUpdate::crc(h);
	h.addBool(m_weapon != nullptr);
	if (m_weapon)
	{
		m_weapon->crc(h); // the owned special weapon's ammo and timers (RW module + 0x88)
	}
	h.addU32(m_shots);
}

// ---------------------------------------------------------------------------------------------------------------------------------
// the mount toggle, the replacement and the emotion pulse (ToggleMounted, ModelCondition and SummonReplacement share them; lane SUMMON-1 split them out)
// ---------------------------------------------------------------------------------------------------------------------------------
namespace
{
// RW 0x8B1690 / RW 0x8B2584, the branch with no MountedTemplate: MOUNTED on (locomotor set 7, weapon set MOUNTED, armor set MOUNTED) or off
void toggleMount(Object &obj, AIUpdateInterface &ai, bool cancelDisguiseWhenDismounting, unsigned long long &unported)
{
	ObjectWeapons *weapons = obj.getWeapons();
	if (!obj.testModelCondition(kMcMounted))
	{
		setCondition(obj, kMcMounted, true);           // Object + 0x124 bit 22
		ai.chooseLocomotorSet(kLocomotorSetMounted);   // AI vslot 0x238(7)
		if (weapons)
		{
			weapons->setWeaponSetFlag(kWeaponSetMounted, true); // RW 0x691059(0x15)
		}
		obj.setArmorSetFlag(kArmorSetMounted, true);   // RW 0x68BE59(6)
		return;
	}
	if (ContainModuleInterface *c = obj.getContain())
	{
		if (c->getContainCount() != 0)
		{
			++unported; // RW 0x8B1722: the contain ejects its riders (vslot 0xA8: S-861)
		}
	}
	setCondition(obj, kMcMounted, false);
	ai.chooseLocomotorSet(0);
	if (weapons)
	{
		weapons->setWeaponSetFlag(kWeaponSetMounted, false); // RW 0x691106(0x15)
	}
	obj.setArmorSetFlag(kArmorSetMounted, false);  // RW 0x68BE6B(6)
	if (cancelDisguiseWhenDismounting && obj.testModelCondition(300))
	{
		// RW 0x8B175F .. 0x8B17C2 (lane HERO-2): a DISGUISED object's SpecialDisguiseUpdate ends the disguise, keeping the look (RW 0x8B4702(1))
		if (SpecialDisguiseUpdate *sd = SpecialDisguiseUpdate::of(obj))
		{
			sd->cancelDisguise(true);
		}
	}
}

// lane HERO-2: RW 0x8B140D (ToggleMounted) and lane SUMMON-1: RW 0x8B228C (SummonReplacement), the same instructions over each data's MountedTemplate /
// SynchronizeTimerOnSpecialPower. MountedTemplate (RW 0x6D1305) is built now by the build assistant (vslot 0x38, RW 0x7978A1: Construction::buildObjectNow)
// at the object's position and angle for its controlling player; the old object's score count goes (RW 0x79F0E1(old, -1)); the new one takes the name
// (+ 0x88), the experience (setExperienceAndLevel with the tracker's +0x3C cleared around it, RW 0x8B14C2 .. 0x8B14EC), the health (body vslot 0xAC with
// the old body's vslot 0x10), the team (RW 0x69954A) and the synchronised power timers (SynchronizeTimerOnSpecialPower, RW 0x8B12BF / 0x8B2135 ->
// 0x897368); the old one is removed after its packing (RW 0x8B1E9A). Not ported (S-861): + 0x488 (RW 0x5EA74E), the AI's group (RW 0x68B36F ->
// 0x6682B1), the script engine's name record (RW 0x60A1D5), the last AI command given again (RW 0x66D7C9 / 0x66B4DF); the selection, the hotkey group and
// the drawable are the client's. The new object, null when none was made.
Object *replaceWithTemplate(Object &old, const std::string &mountedTemplate, const std::vector<std::string> &synchronize, const char *module)
{
	GameLogic &logic = old.logic();
	const ThingTemplate *tmpl = logic.things().findTemplate(mountedTemplate);
	Player *owner = old.getControllingPlayer();
	if (!tmpl || !owner)
	{
		if (!tmpl)
		{
			logic.reportError(std::string(module) + ": MountedTemplate '" + mountedTemplate + "' is not a template (RW 0x6D1305)");
		}
		return nullptr;
	}
	Object *n = Construction::buildObjectNow(logic, &old, *tmpl, *old.getPosition(), old.getOrientation(), *owner);
	if (!n)
	{
		return nullptr;
	}
	owner->getScoreKeeper().addObjectBuilt(logic, old, -1); // RW 0x8B1499
	n->setName(old.getName());                              // RW 0x8B14AB
	if (ExperienceTracker *nt = n->getExperienceTracker())
	{
		if (const ExperienceTracker *ot = old.getExperienceTracker())
		{
			nt->setDefaultFeedback(false);
			nt->setExperienceAndLevel(ot->getExperience(), true); // RW 0x79D8EF(experience, 1)
			nt->setDefaultFeedback(true);
		}
	}
	ActiveBody *nb = dynamic_cast<ActiveBody *>(n->getBodyModule());
	if (nb && old.getBodyModule())
	{
		nb->friend_setHealthRaw(old.getBodyModule()->getHealth()); // body vslot 0xAC (vslot 0x10 of the old body)
	}
	if (n->getAIUpdateInterface())
	{
		n->setTeam(old.getTeam()); // RW 0x8B156D
	}
	n->setName(old.getName());     // RW 0x8B157F
	// RW 0x8B12BF / 0x8B2135: SynchronizeTimerOnSpecialPower
	for (const std::string &name : synchronize)
	{
		const SpecialPowerTemplate *t = TheSpecialPowerStore ? TheSpecialPowerStore->findSpecialPowerTemplate(name) : nullptr; // RW 0x69C146
		SpecialPowerModule *src = t ? dynamic_cast<SpecialPowerModule *>(SpecialPowerModules::findModule(old, t)) : nullptr; // RW 0x68C26D
		SpecialPowerModule *dst = t ? dynamic_cast<SpecialPowerModule *>(SpecialPowerModules::findModule(*n, t)) : nullptr;
		if (src && dst)
		{
			dst->copyTimerFrom(*src); // RW 0x897368
		}
	}
	return n;
}

// RW 0x8B1FDA (lane SUMMON-1): an object whose current locomotor (AI + 0x1F0, RW 0x68B31D) has a max speed of 0 for its condition (RW 0x5E3F49) refuses the
// initiate (no IGNORE_AI_COMMAND either); an object without AI or locomotor does not
bool mountInitiateRefused(const Object &obj)
{
	const AIUpdateInterface *ai = obj.getAIUpdateInterface();
	return ai && ai->curLocomotor() && ai->curLocomotorSpeed() == 0.0f;
}

// WhichSpecialPower (RW 0x89455B / 0x8945C1 / 0x8B208A: 0 USER_... at Object + 0x134 bit 10, 1 .. 3 SPECIAL_POWER_1 .. 3 at + 0x124 bits 19 .. 21)
int whichSpecialPowerCondition(int which)
{
	switch (which)
	{
	case 0: return (0x134 - 0x10C) * 8 + 10;
	case 1: return (0x124 - 0x10C) * 8 + 19;
	case 2: return (0x124 - 0x10C) * 8 + 20;
	case 3: return (0x124 - 0x10C) * 8 + 21;
	default: return -1;
	}
}

// RW 0x894701 (ModelCondition) / RW 0x8B2614 .. (SummonReplacement): ThePartitionManager within EmotionPulseRadius, distance type 0, unsorted, with the
// filters RW 0xC1676C (the owner's ENEMIES: mask 4, flag 1; RW 0x66110A), RW 0xC0F374 (the same Object + 0x458 bit 3: never set) and the ObjectFilter for
// the owner (RW 0xBE4CC8); every hit gets TERROR then UNCONTROLLABLE_FEAR from the object with delay 1 (RW 0x68F37F / 0x68F383; lane MODULES-2:
// EmotionTrackerUpdate::requestEmotion). The emotion requests made.
unsigned emotionPulse(Object &obj, const ModelConditionSpecialAbilityUpdateModuleData &d)
{
	if (!d.m_generateTerror && !d.m_generateUncontrollableFear)
	{
		return 0;
	}
	GameLogic &logic = obj.logic();
	const Player *owner = obj.getControllingPlayer();
	PartitionFilterFn victims([&](Object &o) {
		if (!owner || owner->getRelationship(o.getTeam()) != ENEMIES)
		{
			return false;
		}
		return !d.m_objectFilter || ObjectFilterMatch::allows(logic, *d.m_objectFilter, o, owner);
	});
	unsigned made = 0;
	for (const PartitionHit &hit : logic.partition().iterateObjectsInRange(*obj.getPosition(), d.m_emotionPulseRadius, FROM_CENTER_2D, { &victims }, ITER_FASTEST))
	{
		if (d.m_generateTerror)
		{
			EmotionTrackerUpdate::requestEmotion(*hit.object, EMOTION_TERROR, &obj, 1);
			++made;
		}
		if (d.m_generateUncontrollableFear)
		{
			EmotionTrackerUpdate::requestEmotion(*hit.object, EMOTION_UNCONTROLLABLE_FEAR, &obj, 1);
			++made;
		}
	}
	return made;
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------------------
// ToggleMountedSpecialAbilityUpdate
// ---------------------------------------------------------------------------------------------------------------------------------
ToggleMountedSpecialAbilityUpdate::ToggleMountedSpecialAbilityUpdate(Thing *thing, const ToggleMountedSpecialAbilityUpdateModuleData *data)
	: SpecialAbilityUpdate(thing, data)
	, m_tm(data)
{
}

// lane PORT-46: RW 0x8B1142 (vtable 0xC6BDA0 slot 0x50, called by SpecialAbilityUpdate::update at RW 0x854F7E): while the base handler RW 0x851E9F
// still has packing frames, the drawable + 0xB0 is set to the PC24 interpolation between 1.0 and OpacityTarget (data + 0xD0). RW 0x8B1155: on the last
// unpacking frame the base returns false and there is no opacity write. RW 0x8B11E3 / 0x8B11F0: the value goes straight to the object's drawable
bool ToggleMountedSpecialAbilityUpdate::handlePackingProcessing()
{
	const bool busy = SpecialAbilityUpdate::handlePackingProcessing();
	if (!busy)
	{
		return busy; // RW 0x8B1153 .. 0x8B1155
	}
	const float opacity = packingFadeOpacity(m_tm->m_opacityTarget, m_packingState, m_packFramesLeft, m_tm->m_unpackFrames, m_tm->m_packFrames);
	if (ObjectClientHooks *client = getObject()->clientHooks())
	{
		client->setDrawableOpacity(*getObject(), opacity); // RW 0x8B11F0
	}
	return busy; // RW 0x8B11F8: the base busy flag is returned unchanged
}

// RW 0x8B11FE
void ToggleMountedSpecialAbilityUpdate::onBuildComplete()
{
	if (m_tm->m_triggerInstantlyOnCreate)
	{
		triggerAbilityEffect();
	}
}

// RW 0x8B42F3
bool ToggleMountedSpecialAbilityUpdate::continuePreparation()
{
	if (m_triggerCount == 2)
	{
		return false;
	}
	return SpecialAbilityUpdate::continuePreparation();
}

// RW 0x8B1690
void ToggleMountedSpecialAbilityUpdate::triggerAbilityEffect()
{
	SpecialAbilityUpdate::triggerAbilityEffect();
	Object *obj = getObject();
	AIUpdateInterface *ai = obj->getAIUpdateInterface();
	m_replaceAfterPacking = false;
	if (!ai || !ai->isIdle() || m_triggerCount != 1) // AI vslot 0x1B8
	{
		return;
	}
	if (!m_tm->m_mountedTemplate.empty())
	{
		replaceWithMounted(); // RW 0x8B16D1 .. : the object is replaced by MountedTemplate (lane HERO-2)
		return;
	}
	toggleMount(*obj, *ai, m_tm->m_cancelDisguiseWhenDismounting, m_unported);
	++m_toggles;
	// RW 0x8B1803: the control bar of the selected object is marked dirty (client)
}

// RW 0x8B140D (see replaceWithTemplate)
void ToggleMountedSpecialAbilityUpdate::replaceWithMounted()
{
	Object *n = replaceWithTemplate(*getObject(), m_tm->m_mountedTemplate, m_tm->m_synchronizeTimerOnSpecialPower, "ToggleMountedSpecialAbilityUpdate");
	if (!n)
	{
		return;
	}
	++m_unported; // + 0x488, the AI group, the script name record and the last command (S-861)
	m_replaceAfterPacking = true; // + 0x8C
	m_replacement = n->getID();
	++m_toggles;
}

// RW 0x8B1FDA (lane SUMMON-1)
void ToggleMountedSpecialAbilityUpdate::initiateIntentToDoSpecialPower(const SpecialPowerTemplate *t, Object *targetObj, const Coord3D *loc, unsigned options, int extra)
{
	if (mountInitiateRefused(*getObject()))
	{
		return;
	}
	SpecialAbilityUpdate::initiateIntentToDoSpecialPower(t, targetObj, loc, options, extra);
	getObject()->setStatus(kStatusIgnoreAI, true); // RW 0x8B201F: RW 0x62684D(0x4A, 1)
}

// RW 0x8B125F
void ToggleMountedSpecialAbilityUpdate::finishAfterPacking()
{
	SpecialAbilityUpdate::finishAfterPacking();
	if (ObjectClientHooks *client = getObject()->clientHooks())
	{
		client->setDrawableOpacity(*getObject(), 1.0f); // lane PORT-46, RW 0x8B126B .. 0x8B1287: drawable + 0xB0 = 1.0
	}
	getObject()->setStatus(kStatusIgnoreAI, false); // RW 0x62684D(0x4A, 0)
	if (m_replaceAfterPacking && !m_tm->m_mountedTemplate.empty())
	{
		// lane HERO-2, RW 0x8B1E9A: the replaced object leaves the world (RW 0x68C18F), its drawable hides (client), the pathfinder forgets it (RW 0x6E85FB)
		// and TheGameLogic destroys it (RW 0x62BBAB): GameLogic::destroyObject does the three
		Object *obj = getObject();
		obj->logic().destroyObject(obj);
	}
}

// RW 0x8B1219
void ToggleMountedSpecialAbilityUpdate::finishAbility(bool ownerDying, bool aborted)
{
	if (ObjectClientHooks *client = getObject()->clientHooks())
	{
		client->setDrawableOpacity(*getObject(), 1.0f); // lane PORT-46, RW 0x8B121C .. 0x8B1238: drawable + 0xB0 = 1.0
	}
	getObject()->setStatus(kStatusIgnoreAI, false);
	SpecialAbilityUpdate::finishAbility(ownerDying, aborted); // RW 0x8B1240: base 0x8530BA
}

void ToggleMountedSpecialAbilityUpdate::crc(StateHasher &h) const
{
	SpecialAbilityUpdate::crc(h);
	h.addU32(m_toggles);
	h.addBool(m_replaceAfterPacking); // lane HERO-2
	h.addU32(m_replacement);
}

// ---------------------------------------------------------------------------------------------------------------------------------
// HeroModeSpecialAbilityUpdate
// ---------------------------------------------------------------------------------------------------------------------------------
HeroModeSpecialAbilityUpdate::HeroModeSpecialAbilityUpdate(Thing *thing, const HeroModeSpecialAbilityUpdateModuleData *data)
	: SpecialAbilityUpdate(thing, data)
	, m_hm(data)
{
}

// Enhanced only. A direct move replaces the previous destination, without
// replacing the AI busy command that keeps the activation running.
bool HeroModeSpecialAbilityUpdate::deferMove(const Coord3D &goal)
{
	if (!getObject()->logic().uber() || getObject()->getTemplate()->bfme1Data() || !isActive()) return false;
	// Preparation with a nonzero duration runs in UNPACKED between the two animation phases.
	const int phase = packingState();
	if (phase != 1 && phase != 2 && phase != 4) return false;
	m_moveGoal = goal;
	m_movePending = true;
	return true;
}

void HeroModeSpecialAbilityUpdate::finishAbility(bool ownerDying, bool aborted)
{
	const bool move = m_movePending && !ownerDying && !aborted;
	m_movePending = false;
	SpecialAbilityUpdate::finishAbility(ownerDying, aborted);
	Object *obj = getObject();
	if (move && obj->logic().uber() && !obj->isDestroyed() && !obj->isEffectivelyDead())
	{
		AIGroup group(obj->logic(), { obj->getID() });
		AIWorld *world = obj->logic().aiWorld();
		if (world && world->config().pathfind.planningModeEnabled)
			group.planningMoveToPosition(m_moveGoal, false, CMD_FROM_PLAYER);
		else
			group.groupMoveToPosition(m_moveGoal, false, CMD_FROM_PLAYER);
	}
}

void HeroModeSpecialAbilityUpdate::crc(StateHasher &h) const
{
	SpecialAbilityUpdate::crc(h);
	if (m_movePending)
	{
		h.addBool(true);
		h.addFloat(m_moveGoal.x);
		h.addFloat(m_moveGoal.y);
		h.addFloat(m_moveGoal.z);
	}
}

// RW 0x8959B5
void HeroModeSpecialAbilityUpdate::triggerAbilityEffect()
{
	SpecialAbilityUpdate::triggerAbilityEffect();
	Object *obj = getObject();
	if (m_hm->m_stopUnitBeforeActivating)
	{
		aiIdleFromAI();
	}
	if (!m_hm->m_heroAttributeModifier.empty())
	{
		obj->addAttributeModifier(m_hm->m_heroAttributeModifier, -1); // RW 0x68F1A8(name, -1)
	}
	const int cond = m_hm->m_useUserModelCondition ? kMcUser3 : kMcHero;
	if (!obj->testModelCondition(cond))
	{
		obj->setSpecialModelConditionState(cond, m_hm->m_heroEffectFrames); // RW 0x68B581
	}
}

// RW 0x8958F8
void HeroModeSpecialAbilityUpdate::onEffectExpired()
{
	m_effectExpiry = 0;
	if (ObjectWeapons *w = getObject()->getWeapons())
	{
		w->setWeaponSetFlag(kWeaponSetHeroMode, false); // RW 0x691106(0x1B)
	}
}

// RW 0x8958BD
void HeroModeSpecialAbilityUpdate::startUnpacking()
{
	SpecialAbilityUpdate::startUnpacking();
	if (ObjectWeapons *w = getObject()->getWeapons())
	{
		// RW 0x8958CD -> 0x691014 -> 0x73F6B9 -> 0x73EE52 -> 0x73D89F;
		// BFME2 0x892241 -> 0x69091E -> 0x73DCD1 -> 0x73D46A -> 0x73BDF8.
		// Keep explicit matches. A neutral best match also enables the model
		// condition during unpacking without changing weapons. Do not treat
		// unrelated-only sets as a default, even if best match returns one.
		// BFME1 [S-5017]: lookup unverified, retain its explicit-only check.
		const auto *tt = getObject()->getTemplate();
		bool eligible = w->hasWeaponSetFor(kWeaponSetHeroMode);
		if (!eligible && !tt->bfme1Data())
		{
			const WeaponTemplateSet *fallback = FindWeaponTemplateSet(tt->weaponTemplateSets(), WeaponSetFlags{});
			eligible = fallback && fallback->m_types == WeaponSetFlags{};
		}
		if (eligible)
		{
			w->setWeaponSetFlag(kWeaponSetHeroMode, true);
		}
	}
	m_effectExpiry = now() + m_hm->m_heroEffectFrames;
}

// ---------------------------------------------------------------------------------------------------------------------------------
// LevelGrantSpecialPower
// ---------------------------------------------------------------------------------------------------------------------------------
LevelGrantSpecialPower::LevelGrantSpecialPower(Thing *thing, const LevelGrantSpecialPowerModuleData *data)
	: SpecialAbilityUpdate(thing, data)
	, m_lg(data)
{
}

// RW 0x8C6E82 -> RW 0x8C6D43 (the per-object grant: it is the routine the partition walk of RW 0x8C6FA4 hands each hit to, as
// RW 0x8C6F97 push esi; mov ecx, ebx; call 0x8c6e82): with a source object (grant + 0x08 == the object's contain interface, set only on the
// horde branch below) the points go to that interface's vslot 0xC0 with the object and the amount (RW 0x8C6D4F .. 0x8C6D5E: fld [esi];
// mov ecx,[esi+8]; call [eax+0xC0]); otherwise to the object's own tracker (RW 0x8C6D6A: Object + 0x26C) when it still accepts experience
// (RW 0x8C6D76 -> RW 0x79D322) — addExperiencePoints(amount, 1, 1, 1, 0) (RW 0x8C6D8F -> RW 0x79D833). LevelFX on that object after either
// path (RW 0x8C6D94 .. 0x8C6DA2 -> RW 0x4B1B5A). The horde branch of the grant itself (RW 0x8C6E9F .. 0x8C6F07): the object's template has
// KindOf HORDE (template + 0x114 bit 13, RW 0x8C6EA2 test byte ptr [ecx+0x115], 0x20), its contain interface (RW 0x8C6EAD -> RW 0x694BF8 ->
// RW 0x68C866: Object + 0x258, vslot 0x7C) answers a member count (vslot 0x180, RW 0x8C6EBD; 0 -> nothing granted), and the pool takes
// Experience / count with a guard for a negative count (RW 0x8C6EC9 .. 0x8C6EFC -> vslot 0x110 with the routine above), not Experience to each
// member: HordeContain::addExperience (RW 0x873A02) keeps one pool per member template (a new pool starts at amount + 1.0, RW 0x873A49), sets
// every member of that template and the horde itself to the pool (RW 0x86BC09 -> RW 0x79D8EF), and a rank the pool raised runs the banner
// check (RW 0x873ACF -> RW 0x8719E4). So a King's Favor on a Lindon horde (Experience 100 per 6-member horde: L2 needs 100) fills the bar as
// retail does; dividing the 100 six ways left every member below the next level
void LevelGrantSpecialPower::grant(Object &o)
{
	if (m_lg->m_experience <= 0)
	{
		return; // RW 0x8C6E92: jle 0x8C6F2C
	}
	const int experience = m_lg->m_experience;
	// the per-object grant of RW 0x8C6D43, the routine the iteration (contain vslot 0x110) and the single-object branch both call
	auto one = [this](Object &victim, HordeContainInterface *source, float amount) {
		if (source)
		{
			source->addExperience(&victim, amount); // RW 0x8C6D4F .. 0x8C6D5E: mov ecx,[esi+8]; call [eax+0xC0]
		}
		else
		{
			ExperienceTracker *t = victim.getExperienceTracker(); // RW 0x8C6D6A: Object + 0x26C
			if (!t || !t->isAcceptingExperiencePoints())          // RW 0x8C6D76 -> RW 0x79D322
			{
				return; // RW 0x8C6D7D: je 0x8C6DAA, and no LevelFX either
			}
			t->addExperiencePoints(amount, true, true, true, false); // RW 0x8C6D8F -> RW 0x79D833(amount, 1, 1, 1, 0)
		}
		++m_granted;
		// RW 0x8C6D94 .. 0x8C6DA2: the LevelFX of the context (grant + 0xDC, the module data's LevelFX) on the object just granted
		if (FXEventLog::isFXName(m_lg->m_levelFX))
		{
			GameLogic &logic = victim.logic();
			logic.fxEvents().emit(FXEventLog::objectEvent(FXEvent::OBJECT_FX, "LevelGrantSpecialPower LevelFX", logic.getFrame(), m_lg->m_levelFX, victim)); // RW 0x4B1B5A
		}
	};
	// RW 0x8C6EA2: the object's template has KindOf HORDE (template + 0x115 bit 5)
	HordeContainInterface *source = nullptr;
	ContainModuleInterface *contain = nullptr;
	float amount = (float)experience;
	if (isHorde(o))
	{
		contain = o.getContain();                                                                // RW 0x8C6EAD: RW 0x694BF8 -> RW 0x68C866 (Object + 0x258, vslot 0x7C)
		HordeContainInterface *horde = contain ? contain->getHordeContainInterface() : nullptr;
		const unsigned count = horde ? horde->countWithEntering() : 0;                            // RW 0x8C6EBD: vslot 0x180(0)
		if (count == 0)
		{
			return; // RW 0x8C6EC7: je 0x8C6F2B
		}
		source = horde;
		amount = SimMath::divf32((float)experience, (float)count);                                // RW 0x8C6EC9 .. 0x8C6EDD: fild amount; fild count; fdivp
	}
	if (!source)
	{
		one(o, nullptr, amount); // RW 0x8C6F09 .. 0x8C6F24: source null, cvtsi2ss Experience, call 0x8C6D43
		return;
	}
	// RW 0x8C6EE5 .. 0x8C6F01: the object's contain vslot 0x110 iterates the members with RW 0x8C6D43 and the context
	// { amount, LevelFX, source } — so the pool is fed once per member and the LevelFX lands on the members
	const ContainModuleInterface::ContainedItemsList *items = contain->getContainedItemsList();
	if (!items)
	{
		return;
	}
	const std::vector<Object *> members(items->begin(), items->end());
	for (Object *m : members)
	{
		if (m)
		{
			one(*m, source, amount);
		}
	}
}

// RW 0x8C6FA4
void LevelGrantSpecialPower::triggerAbilityEffect()
{
	SpecialAbilityUpdate::triggerAbilityEffect();
	Object *obj = getObject();
	GameLogic &logic = obj->logic();
	const Player *owner = obj->getControllingPlayer();
	const Coord3D center = m_targetPos; // RW 0x8C6FF8: the module's location (+ 0x44)
	const float r2 = SimMath::mulf32(m_lg->m_radiusEffect, m_lg->m_radiusEffect);
	// RW 0xA39340 with the filters AcceptanceFilter (owner), RW 0xC0F374 (not the object itself), RW 0xC10E20 (the partition's map status, S-856), RW 0xC11DC0
	// relationship ALLIES (4) and RW 0xC1D660 (alive); the partition's order is the object list here
	std::vector<Object *> hits;
	for (Object *o = logic.getFirstObject(); o; o = o->getNextObject())
	{
		if (o == obj || o->isDestroyed() || o->isEffectivelyDead() || !o->isInWorld())
		{
			continue; // lane GARRISON-1: a contain's rider out of the world (RW 0x68C18F) is not in the partition
		}
		if (CombatQueries::centerDistanceSquared2D(*o->getPosition(), center) > r2)
		{
			continue;
		}
		if (obj->getRelationship(*o) != ALLIES)
		{
			continue;
		}
		if (m_lg->m_acceptanceFilter && !ObjectFilterMatch::allows(logic, *m_lg->m_acceptanceFilter, *o, owner))
		{
			continue;
		}
		hits.push_back(o);
	}
	CombatQueries::sortByCenterDistance2D(hits, center); // RW 0xA39340 with sort mode 1 (RW 0x8C7068: push 1; equal distances: S-856)
	std::vector<ObjectID> hordesDone;
	for (Object *o : hits)
	{
		// RW 0x8C6F32: a horde member grants through its horde, once per horde
		Object *who = o;
		if (Object *by = o->getContainedBy())
		{
			if (isHorde(*by))
			{
				who = by;
			}
		}
		if (isHorde(*who))
		{
			if (std::find(hordesDone.begin(), hordesDone.end(), who->getID()) != hordesDone.end())
			{
				continue;
			}
			hordesDone.push_back(who->getID());
		}
		grant(*who);
	}
}

void LevelGrantSpecialPower::crc(StateHasher &h) const
{
	SpecialAbilityUpdate::crc(h);
	h.addU32(m_granted);
}

// ---------------------------------------------------------------------------------------------------------------------------------
// ModelConditionSpecialAbilityUpdate
// ---------------------------------------------------------------------------------------------------------------------------------
ModelConditionSpecialAbilityUpdate::ModelConditionSpecialAbilityUpdate(Thing *thing, const ModelConditionSpecialAbilityUpdateModuleData *data)
	: SpecialAbilityUpdate(thing, data)
	, m_mc(data)
{
}

int ModelConditionSpecialAbilityUpdate::specialPowerCondition() const
{
	return whichSpecialPowerCondition(m_mc->m_whichSpecialPower);
}

bool ModelConditionSpecialAbilityUpdate::continuePreparation()
{
	if (m_triggerCount == 2)
	{
		return false; // RW 0x8B42F3 (the same slot as ToggleMounted's)
	}
	return SpecialAbilityUpdate::continuePreparation();
}

// RW 0x89455B
void ModelConditionSpecialAbilityUpdate::startUnpacking()
{
	SpecialAbilityUpdate::startUnpacking();
	if (m_triggerCount != 0)
	{
		return;
	}
	setCondition(*getObject(), specialPowerCondition(), true);
}

// RW 0x8945C1
void ModelConditionSpecialAbilityUpdate::finishAbility(bool ownerDying, bool aborted)
{
	SpecialAbilityUpdate::finishAbility(ownerDying, aborted);
	setCondition(*getObject(), specialPowerCondition(), false);
}

// RW 0x89463A
void ModelConditionSpecialAbilityUpdate::triggerAbilityEffect()
{
	SpecialAbilityUpdate::triggerAbilityEffect();
	m_emotions += emotionPulse(*getObject(), *m_mc); // RW 0x894701 (see emotionPulse)
}

void ModelConditionSpecialAbilityUpdate::crc(StateHasher &h) const
{
	SpecialAbilityUpdate::crc(h);
	h.addU32(m_emotions);
}

// ---------------------------------------------------------------------------------------------------------------------------------
// SummonReplacementSpecialAbilityUpdate (lane SUMMON-1)
// ---------------------------------------------------------------------------------------------------------------------------------
SummonReplacementSpecialAbilityUpdate::SummonReplacementSpecialAbilityUpdate(Thing *thing, const SummonReplacementSpecialAbilityUpdateModuleData *data)
	: SpecialAbilityUpdate(thing, data)
	, m_sr(data)
{
}

// RW 0x8B1FBF: TriggerInstantlyOnCreate (+ 0xE4) jumps to the trigger (vslot 0x44)
void SummonReplacementSpecialAbilityUpdate::onBuildComplete()
{
	if (m_sr->m_triggerInstantlyOnCreate)
	{
		triggerAbilityEffect();
	}
}

// RW 0x8B1FDA (the slot ToggleMounted shares)
void SummonReplacementSpecialAbilityUpdate::initiateIntentToDoSpecialPower(const SpecialPowerTemplate *t, Object *targetObj, const Coord3D *loc, unsigned options, int extra)
{
	if (mountInitiateRefused(*getObject()))
	{
		return;
	}
	SpecialAbilityUpdate::initiateIntentToDoSpecialPower(t, targetObj, loc, options, extra);
	getObject()->setStatus(kStatusIgnoreAI, true); // RW 0x8B201F: RW 0x62684D(0x4A, 1)
}

// RW 0x89455B (ModelCondition's slot): the WhichSpecialPower condition on at the first unpack
void SummonReplacementSpecialAbilityUpdate::startUnpacking()
{
	SpecialAbilityUpdate::startUnpacking();
	if (m_triggerCount != 0)
	{
		return;
	}
	setCondition(*getObject(), whichSpecialPowerCondition(m_sr->m_whichSpecialPower), true);
}

// RW 0x8B2584: ToggleMounted's trigger (RW 0x8B1690) over + 0xE5 / + 0xE8 with the replacement RW 0x8B228C, then, still inside the AI's idle test,
// ModelCondition's emotion pulse (RW 0x89463A's) for GenerateTerror / GenerateUncontrollableFear at any trigger count
void SummonReplacementSpecialAbilityUpdate::triggerAbilityEffect()
{
	SpecialAbilityUpdate::triggerAbilityEffect();
	Object *obj = getObject();
	AIUpdateInterface *ai = obj->getAIUpdateInterface();
	m_replaceAfterPacking = false; // RW 0x8B259D
	if (!ai || !ai->isIdle()) // AI vslot 0x1B8 (retail reads the AI without a null test: an object with this module has one)
	{
		return;
	}
	if (m_triggerCount == 1)
	{
		if (m_sr->m_mountedTemplate.empty())
		{
			toggleMount(*obj, *ai, m_sr->m_cancelDisguiseWhenDismounting, m_unported);
			++m_summons;
		}
		else if (Object *n = replaceWithTemplate(*obj, m_sr->m_mountedTemplate, m_sr->m_synchronizeTimerOnSpecialPower, "SummonReplacementSpecialAbilityUpdate"))
		{
			++m_unported; // + 0x488, the AI group, the script name record and the last command (S-861)
			m_replaceAfterPacking = true; // RW 0x8B2502: + 0x8C
			m_replacement = n->getID();
			++m_summons;
		}
		// RW 0x8B25FB: the control bar of the selected object is marked dirty (client)
	}
	m_emotions += emotionPulse(*obj, *m_sr);
}

// RW 0x8B202A (ToggleMounted's RW 0x8B125F over + 0xE8)
void SummonReplacementSpecialAbilityUpdate::finishAfterPacking()
{
	SpecialAbilityUpdate::finishAfterPacking();
	if (ObjectClientHooks *client = getObject()->clientHooks())
	{
		client->setDrawableOpacity(*getObject(), 1.0f); // lane PORT-46, RW 0x8B2036 .. 0x8B2052: drawable + 0xB0 = 1.0 (0xBD1908)
	}
	getObject()->setStatus(kStatusIgnoreAI, false); // RW 0x62684D(0x4A, 0)
	if (m_replaceAfterPacking && !m_sr->m_mountedTemplate.empty())
	{
		Object *obj = getObject();
		obj->logic().destroyObject(obj); // RW 0x8B1E9A (see ToggleMountedSpecialAbilityUpdate::finishAfterPacking)
	}
}

// RW 0x8B208A: ToggleMounted's (RW 0x8B1219) then ModelCondition's WhichSpecialPower condition off (RW 0x8945C1's)
void SummonReplacementSpecialAbilityUpdate::finishAbility(bool ownerDying, bool aborted)
{
	if (ObjectClientHooks *client = getObject()->clientHooks())
	{
		client->setDrawableOpacity(*getObject(), 1.0f); // lane PORT-46, RW 0x8B208D .. 0x8B20A9: drawable + 0xB0 = 1.0
	}
	getObject()->setStatus(kStatusIgnoreAI, false);
	SpecialAbilityUpdate::finishAbility(ownerDying, aborted);
	setCondition(*getObject(), whichSpecialPowerCondition(m_sr->m_whichSpecialPower), false);
}

void SummonReplacementSpecialAbilityUpdate::crc(StateHasher &h) const
{
	SpecialAbilityUpdate::crc(h);
	h.addBool(m_replaceAfterPacking);
	h.addU32(m_summons);
	h.addU32(m_replacement);
	h.addU32(m_emotions);
}

// ---------------------------------------------------------------------------------------------------------------------------------
// SpecialDisguiseUpdate (lane HERO-2)
// ---------------------------------------------------------------------------------------------------------------------------------
namespace
{
constexpr int kMcDisguised = 300; // Object + 0x130 bit 12 (RW 0x46E918(300))
}

SpecialDisguiseUpdate::SpecialDisguiseUpdate(Thing *thing, const SpecialDisguiseUpdateModuleData *data)
	: SpecialAbilityUpdate(thing, data)
	, m_sd(data)
{
}

SpecialDisguiseUpdate *SpecialDisguiseUpdate::of(Object &obj)
{
	return dynamic_cast<SpecialDisguiseUpdate *>(obj.findModule("SpecialDisguiseUpdate")); // RW 0x68BDA5(NameKey "SpecialDisguiseUpdate")
}

// RW 0x8B4410
void SpecialDisguiseUpdate::onBuildComplete()
{
	if (m_sd->m_triggerInstantlyOnCreate)
	{
		triggerAbilityEffect();
	}
}

// RW 0x8B42F3 (the slot ToggleMounted / ModelCondition share)
bool SpecialDisguiseUpdate::continuePreparation()
{
	if (m_triggerCount == 2)
	{
		return false;
	}
	return SpecialAbilityUpdate::continuePreparation();
}

// RW 0x8B4760
void SpecialDisguiseUpdate::triggerAbilityEffect()
{
	SpecialAbilityUpdate::triggerAbilityEffect();
	Object *obj = getObject();
	AIUpdateInterface *ai = obj->getAIUpdateInterface();
	if (!ai || !ai->isIdle() || m_triggerCount != 1) // AI vslot 0x1B8 (HERO-1's reading, S-854)
	{
		return;
	}
	if (!obj->testModelCondition(kMcDisguised))
	{
		if (ContainModuleInterface *c = obj->getContain())
		{
			if (c->getContainCount() != 0)
			{
				++m_unported; // RW 0x8B478F: the contain's vslot 0x114(0) / 0xA8(0) (its riders: S-1221)
			}
		}
		// RW 0x8B47A7: the drawable's fade (RW 0x6760F9, client)
		setCondition(*obj, kMcDisguised, true); // Object + 0x130 bit 12
		// RW 0x8B47CE: the drawable is the object's own for its local owner (ThePlayerList + 0x10 is the controlling player), DisguiseAsTemplate's for the
		// others; the owner's EVA DisguiseStarted (RW 0x8B4808 ..) is the client's
		const Player *local = obj->logic().players().getLocalPlayer();
		applyLook(local != nullptr && local == obj->getControllingPlayer());
		++m_disguises;
	}
	else
	{
		setCondition(*obj, kMcDisguised, false); // RW 0x8B486F
		applyLook(true);
	}
}

// RW 0x8B45BF: ForceMountedWhenDisguising mounts a DISGUISED object (MOUNTED, locomotor set 7, weapon set MOUNTED, armor set MOUNTED: the ToggleMounted
// mount of RW 0x8B1690); then, when DisguiseAsTemplate names a template (RW 0x8B442B -> 0x6D1305), the drawable is replaced (TheGameClient vslot 0x74,
// RW 0x6CFE8C, RW 0x625AA4) by one of the object's own template (`ownLook`) or of DisguiseAsTemplate, at the object's position and orientation, with its
// model conditions, the old drawable's colour (+ 0x44C, RW 0x672C32) and the module's opacity (+ 0x8C): a client event here (ObjectClientHooks)
void SpecialDisguiseUpdate::applyLook(bool ownLook)
{
	Object *obj = getObject();
	if (m_sd->m_forceMountedWhenDisguising && obj->testModelCondition(kMcDisguised))
	{
		AIUpdateInterface *ai = obj->getAIUpdateInterface();
		setCondition(*obj, kMcMounted, true);         // Object + 0x124 bit 22
		if (ai)
		{
			ai->chooseLocomotorSet(kLocomotorSetMounted); // AI vslot 0x238(7)
		}
		if (ObjectWeapons *weapons = obj->getWeapons())
		{
			weapons->setWeaponSetFlag(kWeaponSetMounted, true); // RW 0x691059(0x15)
		}
		obj->setArmorSetFlag(kArmorSetMounted, true); // RW 0x68BE59(6)
	}
	const ThingTemplate *disguise = m_sd->m_disguiseAsTemplate.empty() ? nullptr : obj->logic().things().findTemplate(m_sd->m_disguiseAsTemplate);
	if (!disguise)
	{
		return;
	}
	if (ObjectClientHooks *client = obj->clientHooks())
	{
		const Player *own = obj->getControllingPlayer();
		client->replaceDrawable(*obj, ownLook ? obj->getTemplate() : disguise, own && own->hasTeamColor(), own ? own->getPlayerColor() : 0u);
	}
}

// RW 0x8B4702
void SpecialDisguiseUpdate::cancelDisguise(bool keepLook)
{
	Object *obj = getObject();
	if (!obj->testModelCondition(kMcDisguised))
	{
		return;
	}
	setCondition(*obj, kMcDisguised, false);
	if (!keepLook)
	{
		applyLook(true);
		if (FXEventLog::isFXName(m_sd->m_disguiseFX))
		{
			GameLogic &logic = obj->logic();
			logic.fxEvents().emit(FXEventLog::objectEvent(FXEvent::OBJECT_FX, "SpecialDisguiseUpdate", logic.getFrame(), m_sd->m_disguiseFX, *obj)); // RW 0x494615
		}
	}
}

// RW 0x8B4455: the packing frames also fade the drawable (+ 0x8C): unpacking from 1.0 to OpacityTarget over UnpackTime, packing back over PackTime, in the
// x87 chain fild left / fild total, 1.0 - q, (to - from) * that + from under PC24
bool SpecialDisguiseUpdate::handlePackingProcessing()
{
	const bool busy = SpecialAbilityUpdate::handlePackingProcessing();
	if (!busy)
	{
		return busy;
	}
	m_opacity = packingFadeOpacity(m_sd->m_opacityTarget, m_packingState, m_packFramesLeft, m_sd->m_unpackFrames, m_sd->m_packFrames);
	// RW 0x8B44F0: the drawable's opacity (+ 0xB0) follows (client): the delivery is its own lane, not this one
	return busy;
}

// RW 0x8B4521
void SpecialDisguiseUpdate::finishAbility(bool ownerDying, bool aborted)
{
	SpecialAbilityUpdate::finishAbility(ownerDying, aborted);
	m_opacity = 1.0f; // RW 0x8B4545: the drawable's opacity back to 1.0 (client: its own lane)
}

void SpecialDisguiseUpdate::crc(StateHasher &h) const
{
	SpecialAbilityUpdate::crc(h);
	h.addFloat(m_opacity);
	h.addU32(m_disguises);
}

// ---------------------------------------------------------------------------------------------------------------------------------
// lane BACKLOG4 (S-1222): RW 0x851C92 with a null command button
bool SpecialAbilityUpdate::isPowerCurrentlyInUse() const
{
	if (m_packingState == 0)
	{
		return false; // RW 0x851CC3
	}
	if (const SpecialPowerTemplate *t = m_data->m_specialPowerTemplate)
	{
		const int type = t->m_type;
		if (type == 0x1D || type == 0x1A) // RW 0x851CF5 / 0x851CFA: the capture types (finishAbility's RW 0x85318F)
		{
			return true;
		}
	}
	return m_withinRange; // RW 0x851CFF: + 0x80
}

SpecialPowerUpdateInterface *SpecialAbilityModules::findUpdate(const Object &obj, const SpecialPowerTemplate *t)
{
	for (const std::unique_ptr<BehaviorModule> &m : obj.modules())
	{
		SpecialPowerUpdateInterface *u = dynamic_cast<SpecialPowerUpdateInterface *>(m.get());
		if (u && u->drivesSpecialPower(t))
		{
			return u;
		}
	}
	return nullptr;
}

void SpecialAbilityModules::registerAll(ModuleFactory &modules)
{
	bindRuntime<SpecialAbilityUpdate, SpecialAbilityUpdateModuleData>(modules, "SpecialAbilityUpdate");
	bindRuntime<WeaponFireSpecialAbilityUpdate, WeaponFireSpecialAbilityUpdateModuleData>(modules, "WeaponFireSpecialAbilityUpdate");
	bindRuntime<ToggleMountedSpecialAbilityUpdate, ToggleMountedSpecialAbilityUpdateModuleData>(modules, "ToggleMountedSpecialAbilityUpdate");
	bindRuntime<HeroModeSpecialAbilityUpdate, HeroModeSpecialAbilityUpdateModuleData>(modules, "HeroModeSpecialAbilityUpdate");
	bindRuntime<LevelGrantSpecialPower, LevelGrantSpecialPowerModuleData>(modules, "LevelGrantSpecialPower");
	bindRuntime<ModelConditionSpecialAbilityUpdate, ModelConditionSpecialAbilityUpdateModuleData>(modules, "ModelConditionSpecialAbilityUpdate");
	bindRuntime<SpecialDisguiseUpdate, SpecialDisguiseUpdateModuleData>(modules, "SpecialDisguiseUpdate"); // lane HERO-2
	bindRuntime<SummonReplacementSpecialAbilityUpdate, SummonReplacementSpecialAbilityUpdateModuleData>(modules, "SummonReplacementSpecialAbilityUpdate"); // lane SUMMON-1: RW 0x659991
	HeroAbilityModules::registerAll(modules);                                                              // lane HERO-2
}

std::vector<std::string> SpecialAbilityModules::stopLines()
{
	return {
		"[S-859] SpecialAbilityUpdate details not ported (the approach point RW 0x851607 runs since lane APPROACH-859): the target ignored as an obstacle "
		"before the approach move (RW 0x853AF3: needs retail's ability move state, BFME2 AIMoveToStateSA), "
		"Object + 0xA0 bit 6 in the command source test, PreTriggerUnstealthTime (DisableWhenWearingTheRing and LoseStealthOnTrigger: lane STEALTH-2), the paralysis "
		"commands, FlipOwnerAfterPacking / Unpacking, FleeRangeAfterCompletion, ChainedButton, a horde's SPECIAL_WEAPON condition to its members, the power "
		"module's finish notice (vslot 0x4C), sounds and voices (client): each counted (unported())",
		"[S-860] SpecialAbilityUpdate ability enums not ported: SPECIAL_MISSILE_DEFENDER_LASER_GUIDED_MISSILES (0x15), the black lotus capture's special objects "
		"(0x1A; SPECIAL_INFANTRY_CAPTURE_BUILDING 0x1D runs: lane HERO-2, S-1225), "
		"SPECIAL_CHARGE_ATTACK (0x2A) in the trigger / preparation / packing (the 0x20 disguise trigger RW 0x8544CD runs: lane STEALTH-2; SPECIAL_SCREECH 0x89, the "
		"disguise cancels 0x84 / 0x85: lane HERO-2; the grab enums SPECIAL_GRAB_PASSENGER / SPECIAL_GRAB_CHUNK 0x27 / 0x28 run since lane MODCOMPAT-MOD1: the "
		"object grab, its hold, release and eat; ROCK_VENDOR / CHUNK_VENDOR runs since PORT-78, RW 0x85415C), "
		"the 0x28 unpack model condition (RW 0x85384C), the special objects (SpecialObject: no retail use), ContactPointOverride: counted (the "
		"unit cost + 0x80 is paid since lane NECRODIE-1, RW 0x85521F; ApproachUntilMembersInRange + 0xC5 runs since PORT-58, RW 0x85213E .. 0x852171)",
		"[S-861] ToggleMountedSpecialAbilityUpdate: the toggle, CancelDisguiseWhenDismounting and MountedTemplate (the replacement RW 0x8B140D: Construction::"
		"buildObjectNow, name, experience, health, team, SynchronizeTimerOnSpecialPower; the old object destroyed after its packing, RW 0x8B1E9A) run (lane "
		"HERO-2); lane SUMMON-1: the initiate RW 0x8B1FDA (a current locomotor of speed 0 refuses, else IGNORE_AI_COMMAND) and SummonReplacementSpecialAbilityUpdate "
		"(the Thrall Master: RW 0x8B228C, the same replacement over its own data) run; not ported: the replacement's + 0x488 (RW 0x5EA74E), the AI group (RW "
		"0x68B36F -> 0x6682B1), the script engine's name record (RW 0x60A1D5) and the last AI command given again (RW 0x66D7C9), the riders' eject on dismount, the "
		"opacity fade (client): counted",
		"[S-863] the retail ability run (test_hero_retail.cpp checkAbilities) reports, per faction, the abilities whose effect it cannot see; Screech, the fell beasts' landing and the Horn of Gondor are measured since lane HERO-2. Explained by the run's conditions: Train Archers (LevelGrantSpecialPower: none of its AcceptanceFilter's archers is near), Glorfindel's Wind Rider and the Goblin King's Poisoned Stinger (RequiredConditions MOUNTED: cast unmounted, refused as retail refuses them), Thranduil's Move Unseen (no ally in its radius), Gandalf's Part the Heavens (OCLSpecialPower: the OCL's objects are not measured), the passive / fake leadership buttons, the level attack (S-1223), ActivateModuleSpecialPower's dummy power, Sharku's Man-Eater Drop (FlingPassengerSpecialAbilityUpdate with TransportContain: lane GARRISON-2). Explained too: Faramir's mount toggle in the faction run (he is attacking at both triggers and the retail idle gate, RW 0x8B1690, the AI's isIdle, refuses the mount; alone and idle he mounts)",
	};
}

void SpecialAbilityModules::parseFXField(INI *ini, void *instance, void *store, const void *userData)
{
	parseFX(ini, instance, store, userData);
}

void SpecialAbilityModules::parseObjectFilterField(INI *ini, void *instance, void *store, const void *userData)
{
	parseFilter(ini, instance, store, userData);
}

std::vector<std::string> SpecialAbilityModules::hero2StopLines()
{
	std::vector<std::string> lines = {
		"[S-1221] SpecialDisguiseUpdate (lane HERO-2): the disguise toggle (DISGUISED, ForceMountedWhenDisguising's mount), the drawable swap (a client event: the "
		"local owner's client keeps the own look, RW 0x8B47CE), DisguiseFX and the five cancels run; not ported: the riders of a contain at the disguise (RW "
		"0x8B478F: contain vslots 0x114 / 0xA8, no retail disguiser has one: counted), the drawable fade and opacity (+ 0x8C is kept, the drawable's + 0xB0 is the "
		"client's), the owner's EVA DisguiseStarted and the enemy-perspective portrait / name (DisguisedAsTemplate_EnemyPerspective, RW 0x8B4440 from RW 0x69194E: "
		"client)",
		"[S-1225] the capture (lane HERO-2): SPECIAL_INFANTRY_CAPTURE_BUILDING's preparation, unpack, trigger (RW 0x8544F2: the closest LINKED_TO_FLAG within 150, "
		"RW 0x6996DC setCapturedTeam with RW 0x8A1666 production cancel/release, lane LOCAL-62), end and the update's captured / ruined target tests run; not ported (noted): a garrisonable contain's passengers (vslots "
		"0xA8 / 0x54), an UNDER_CONSTRUCTION building's production cancel and score counts, the upgrades reset RW 0x68E083 (S-952), the skirmish AI's object "
		"events RW 0x6A99CB / 0x6A9D9C, RW 0x6996DC's score counts, RW 0x68B303 / 0x8E3ABB and a captured container's passengers; "
		"SPECIAL_BLACKLOTUS_CAPTURE_BUILDING (0x1A)'s special objects; DoCaptureFX's flash (client); INFERENCE: a target that is gone ends any ability (HERO-1's "
		"reading; retail only tests a live target)",
	};
	for (const std::string &l : HeroAbilityModules::stopLines())
	{
		lines.push_back(l);
	}
	return lines;
}

// ---- lane SAVE-4b: the snapshots (OpenBFME native, S-4190) ------------------------------------------------------------------------------------------------
// Retail's SpecialAbilityUpdate::xfer is not identified by name in SAVES-RETAIL.md's inventory; the port's fields (RW + 0x24 .. + 0x84 as the header lists
// them) follow in declaration order, then the counters the crc hashes.
void SpecialAbilityUpdate::xfer(Xfer &x)
{
	// lane PORT-93: version 2 adds whether the ActiveLoopSound's handle is held (RW 0x8528C8 / 0x8528DB transfer the two handles; here the audio side keeps
	// them, so what is saved is the fact, then startActiveLoopSound / stopActiveLoopSound re-post or drop it on load)
	XferVersion version{ 1, 2 };
	x.xferVersion(version);
	xferUpdateModule(x);
	x.xferInt(&m_triggerCount);
	x.xferUnsignedInt(&m_packFramesLeft);
	x.xferUnsignedInt(&m_effectExpiry);
	SnapshotXfer::enumIn(x, m_packingState, 0, 4, "a special ability's packing state"); // none, packing, unpacking, packed, unpacked
	x.xferUnsignedInt(&m_prepFrames);
	x.xferObjectID(&m_targetID);
	SnapshotXfer::coord3D(x, m_targetPos);
	SnapshotXfer::coord3D(x, m_lastTargetPos);
	x.xferInt(&m_extra);
	x.xferInt(&m_persistentLeft);
	x.xferUnsignedInt(&m_options);
	x.xferReal(&m_captureAccumulator);
	x.xferBool(&m_active);
	x.xferUnsignedInt(&m_approachCounter);
	x.xferBool(&m_keepActive);
	x.xferBool(&m_noTarget);
	x.xferBool(&m_facingIssued);
	x.xferBool(&m_facingDone);
	x.xferBool(&m_withinRange);
	x.xferBool(&m_chargeSpeed);
	x.xferBool(&m_chargeMove);
	x.xferUnsignedInt(&m_customAnimFrame);
	x.xferUnsignedInt(&m_abilitiesTriggered);
	x.xferUnsignedInt(&m_captures);
	SnapshotXfer::u64(x, m_unported);
	if (version.current >= 2)
	{
		bool held = m_activeLoopHeld;
		x.xferBool(&held);
		if (x.isLoading())
		{
			if (held)
			{
				startActiveLoopSound(); // the loaded game hears the loop the save heard
			}
			else if (m_activeLoopHeld)
			{
				stopActiveLoopSound();
			}
		}
	}
	else if (x.isLoading() && m_activeLoopHeld)
	{
		stopActiveLoopSound(); // a version 1 snapshot predates the loop: none sounds after the load
	}
}

// the special weapon is made on first use (specialWeapon): a load makes it when the snapshot's was made, then loads its state
// RW 0x895C75 (DONOR BFME2 0x004925E5): m_weapon (+0x88) is made and loaded in the constructor, not lazily; version 2 drops the port's
// m_weaponMade flag. RW 0x895C9F returns immediately on XferCRC after SpecialAbilityUpdate::xfer.
// Version 1 (the port's lazy weapon: `made`, then `has`, the weapon, the shot count) still loads, so older saves keep working:
// made && has restores the saved weapon onto the constructor's; !has keeps the weapon the constructor made (a save from before the first use, or
// one whose template is missing: then m_weapon stays null), and the shot count is read either way so the stream stays aligned.
void WeaponFireSpecialAbilityUpdate::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	SpecialAbilityUpdate::xfer(x);
	if (v.current < 2)
	{
		bool made = false;
		x.xferBool(&made); // version 1's lazy-weapon flag: it only told whether `has` could be true
		bool has = false;
		x.xferBool(&has);
		if (has)
		{
			if (!m_weapon)
			{
				throw XferException("the version 1 snapshot's special ability weapon of object " + std::to_string(getObject()->getID()) +
					" exists, this one's template has none");
			}
			m_weapon->xfer(x);
		}
		x.xferUnsignedInt(&m_shots);
		return;
	}
	if (x.getXferMode() == XFER_CRC)
	{
		return; // RW 0x895C9F .. 0x895CA4
	}
	bool has = !x.isLoading() && m_weapon != nullptr;
	x.xferBool(&has);
	if (has != (m_weapon != nullptr))
	{
		throw XferException("the snapshot's special ability weapon of object " + std::to_string(getObject()->getID()) + (has ? " exists" : " does not exist")
			+ ", this one's " + (m_weapon ? "does" : "does not"));
	}
	if (m_weapon)
	{
		m_weapon->xfer(x);
	}
	x.xferUnsignedInt(&m_shots);
}

// RW 0x008B1054 (slot 3): version window (1, 2), delegates to SpecialAbilityUpdate::xfer (RW 0x00852782), then
// when version >= 2 transfers m_replaceAfterPacking (+0x8C, RW 0x008B107A .. 0x008B108B).
// Also cited here: getModuleName RW 0x008B104E ("ToggleMountedSpecialAbilityUpdate"), getModuleNameKey RW 0x008B1097,
// deleting dtor RW 0x008B1126 -> ~ToggleMountedSpecialAbilityUpdate RW 0x008B1024 -> ~SpecialAbilityUpdate RW 0x00854D9A.
void ToggleMountedSpecialAbilityUpdate::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	SpecialAbilityUpdate::xfer(x);
	if (v.current >= 2)
	{
		x.xferBool(&m_replaceAfterPacking);
	}
	else if (x.isLoading())
	{
		m_replaceAfterPacking = false;
	}
	x.xferUnsignedInt(&m_toggles);
	x.xferObjectID(&m_replacement);
}

void HeroModeSpecialAbilityUpdate::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	SpecialAbilityUpdate::xfer(x);
	if (v.current >= 2)
	{
		x.xferBool(&m_movePending);
		if (m_movePending) SnapshotXfer::coord3D(x, m_moveGoal);
	}
	else if (x.isLoading()) m_movePending = false;
}

void LevelGrantSpecialPower::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	SpecialAbilityUpdate::xfer(x);
	x.xferUnsignedInt(&m_granted);
}

void ModelConditionSpecialAbilityUpdate::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	SpecialAbilityUpdate::xfer(x);
	x.xferUnsignedInt(&m_emotions);
}

void SummonReplacementSpecialAbilityUpdate::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1); // lane SUMMON-1
	SpecialAbilityUpdate::xfer(x);
	x.xferBool(&m_replaceAfterPacking);
	x.xferUnsignedInt(&m_summons);
	x.xferObjectID(&m_replacement);
	x.xferUnsignedInt(&m_emotions);
}

void SpecialDisguiseUpdate::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	SpecialAbilityUpdate::xfer(x);
	x.xferReal(&m_opacity);
	x.xferUnsignedInt(&m_disguises);
}
