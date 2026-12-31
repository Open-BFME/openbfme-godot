// OpenBFME. GPL-3.0.
// See GameLogic/Module/CrushDie.h for target facts (RotWK 2.01) and donor facts (BFME2 1.06 / Zero Hour).

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/CrushDie.h"
#include "GameLogic/SnapshotXfer.h"

#include "Common/AsciiString.h"
#include "Common/RandomValue.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Combat/CombatQueries.h"
#include "GameLogic/ContainParseHooks.h"
#include "GameLogic/Damage.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/ObjectGeometry.h"
#include "GameLogic/SimMath.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
// RW 0x73AA94 (parseAudioEventRTS): "NoSound" (any case) clears; otherwise TheAudio must know the event, else INIException 3 "Invalid Sound '%s'"
// (RW 0xC2500C). Without an audio lookup installed the name cannot be resolved: an error, never a silent accept (PLAN rule 10).
std::string audioEventName(const std::string &name)
{
	if (AsciiStringUtil::compareNoCase(name, "NoSound") == 0)
	{
		return std::string();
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
	return name;
}

void parseCrushSound(INI *ini, void *, void *store, const void *) // RW 0x73B217
{
	*static_cast<std::string *>(store) = audioEventName(ini->getNextToken());
}

#define CD_OFF(m) (int)offsetof(CrushDieModuleData, m)
const FieldParse kCrushDieParse[] = { // RW 0xC76BD8 + RW 0xC06B00
	{ "DeathTypes", ParseDeathTypeFlags, nullptr, CD_OFF(m_dieMux.m_deathTypes) },
	{ "ExemptStatus", ParseObjectStatusMask, nullptr, CD_OFF(m_dieMux.m_exemptStatus) },
	{ "RequiredStatus", ParseObjectStatusMask, nullptr, CD_OFF(m_dieMux.m_requiredStatus) },
	{ "DamageAmountRequired", INI::parseReal, nullptr, CD_OFF(m_dieMux.m_damageAmountRequired) },
	{ "MinKillerAngle", INI::parseAngleReal, nullptr, CD_OFF(m_dieMux.m_minKillerAngle) },
	{ "MaxKillerAngle", INI::parseAngleReal, nullptr, CD_OFF(m_dieMux.m_maxKillerAngle) },
	{ "TotalCrushSound", parseCrushSound, nullptr, CD_OFF(m_crushSounds[CRUSH_TOTAL]) },
	{ "BackEndCrushSound", parseCrushSound, nullptr, CD_OFF(m_crushSounds[CRUSH_BACK_END]) },
	{ "FrontEndCrushSound", parseCrushSound, nullptr, CD_OFF(m_crushSounds[CRUSH_FRONT_END]) },
	{ "TotalCrushSoundPercent", INI::parseInt, nullptr, CD_OFF(m_crushSoundPercent[CRUSH_TOTAL]) },
	{ "BackEndCrushSoundPercent", INI::parseInt, nullptr, CD_OFF(m_crushSoundPercent[CRUSH_BACK_END]) },
	{ "FrontEndCrushSoundPercent", INI::parseInt, nullptr, CD_OFF(m_crushSoundPercent[CRUSH_FRONT_END]) },
	{ nullptr, nullptr, nullptr, 0 }
};
#undef CD_OFF

int frontCrushedBit()
{
	static const int kBit = CombatNames::modelCondition("FRONTCRUSHED"); // 1
	return kBit;
}

int backCrushedBit()
{
	static const int kBit = CombatNames::modelCondition("BACKCRUSHED"); // 2
	return kBit;
}

// RW 0x88944B (BFME2 0x88619A): crushLocationCheck
CrushType crushLocationCheck(const Object *crusherObject, const Object *victimObject)
{
	if (!crusherObject || !victimObject)
	{
		return CRUSH_NONE;
	}

	const bool frontCrushed = victimObject->testModelCondition(frontCrushedBit());
	const bool backCrushed = victimObject->testModelCondition(backCrushedBit());

	const float orientation = victimObject->getOrientation();
	const float dirX = SimMath::cosf32(orientation);
	const float dirY = SimMath::sinf32(orientation);
	const Coord3D *pos = crusherObject->getPosition();
	const Coord3D *otherPos = victimObject->getPosition();

	// RW 0x889486: Object + 0xB8, the bounding circle of all the victim's shapes (RW 0xAD2860); a GeometryInfo without a shape has 0.01 (RW 0xAD2874)
	const float circle = victimObject->geometryShapes().empty() ? 0.01f : CombatQueries::boundingCircleRadius(*victimObject);
	const float offsetDist = SimMath::mulf32(circle, 0.5f);
	const float offsetX = SimMath::mulf32(dirX, offsetDist);
	const float offsetY = SimMath::mulf32(dirY, offsetDist);

	CrushType retval = CRUSH_NONE;
	float bestDist = 99999.0f;

	if (!frontCrushed && !backCrushed)
	{
		const float dx = SimMath::subf32(otherPos->x, pos->x);
		const float dy = SimMath::subf32(otherPos->y, pos->y);
		const float dist = SimMath::addf32(SimMath::mulf32(dx, dx), SimMath::mulf32(dy, dy));
		retval = CRUSH_TOTAL;
		bestDist = dist;
	}

	if (!frontCrushed)
	{
		const float cx = SimMath::addf32(otherPos->x, offsetX);
		const float cy = SimMath::addf32(otherPos->y, offsetY);
		const float dx = SimMath::subf32(cx, pos->x);
		const float dy = SimMath::subf32(cy, pos->y);
		const float dist = SimMath::addf32(SimMath::mulf32(dx, dx), SimMath::mulf32(dy, dy));
		if (dist < bestDist)
		{
			retval = backCrushed ? CRUSH_TOTAL : CRUSH_FRONT_END;
			bestDist = dist;
		}
	}

	if (!backCrushed)
	{
		const float cx = SimMath::subf32(otherPos->x, offsetX);
		const float cy = SimMath::subf32(otherPos->y, offsetY);
		const float dx = SimMath::subf32(cx, pos->x);
		const float dy = SimMath::subf32(cy, pos->y);
		const float dist = SimMath::addf32(SimMath::mulf32(dx, dx), SimMath::mulf32(dy, dy));
		if (dist < bestDist)
		{
			retval = frontCrushed ? CRUSH_TOTAL : CRUSH_BACK_END;
		}
	}

	return retval;
}
} // namespace

void CrushDieModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kCrushDieParse);
}

void CrushDie::onDie(const DieModuleInterface::Event &event)
{
	// RW 0x8895D8 (BFME2 0x886327)
	Object *me = getObject();
	if (!me || !m_data->m_dieMux.isDieApplicable(*me, event))
	{
		return;
	}
	if (event.damageType != DAMAGE_CRUSH)
	{
		return;
	}

	GameLogic &logic = me->logic();
	const Object *damageDealer = logic.findObjectByID(event.sourceId);
	const CrushType crushType = damageDealer ? crushLocationCheck(damageDealer, me) : CRUSH_TOTAL;
	if (crushType == CRUSH_NONE)
	{
		return;
	}

	const std::string &sound = m_data->m_crushSounds[crushType];
	if (!sound.empty())
	{
		const int roll = logic.random().getValue(0, 99, "CrushDie.cpp", 167);
		if (roll < m_data->m_crushSoundPercent[crushType])
		{
			FXEvent e = FXEventLog::objectEvent(FXEvent::OBJECT_SOUND, "CrushDie", logic.getFrame(), sound, *me);
			logic.fxEvents().emit(e);
		}
	}

	const bool setFront = (crushType == CRUSH_TOTAL || crushType == CRUSH_FRONT_END);
	const bool setBack = (crushType == CRUSH_TOTAL || crushType == CRUSH_BACK_END);
	me->setModelConditionState(frontCrushedBit(), setFront);
	me->setModelConditionState(backCrushedBit(), setBack);
}

void CrushDie::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	xferBehaviorModule(x);
}

void CrushDie::registerClass(ModuleFactory &factory)
{
	// RW 0x65888F / create RW 0x64C711 / createData RW 0x65378A
	factory.bindTypedData<CrushDieModuleData>("CrushDie", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("CrushDie", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const CrushDieModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("CrushDie: the module data is not typed");
			}
			return std::make_unique<CrushDie>(thing, typed);
		});
}
