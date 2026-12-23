// OpenBFME. GPL-3.0.
// See GameLogic/Module/FlingPassengerSpecialAbilityUpdate.h.

#include "GameLogic/Module/FlingPassengerSpecialAbilityUpdate.h"

#include "Common/AsciiString.h"
#include "Common/INI.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/Construction.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/PhysicsBehavior.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SnapshotXfer.h"
#include "GameLogic/Weapon.h"

#include <cstddef>
#include <cstdint>
#include <stdexcept>

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

namespace
{
void parseOptionalWeaponName(INI *ini, void *, void *store, const void *)
{
	const std::string name = ini->getNextToken();
	if (AsciiStringUtil::compareNoCase(name, "None") == 0)
	{
		static_cast<std::string *>(store)->clear();
		return;
	}
	*static_cast<std::string *>(store) = name;
}

int dyingConditionBit()
{
	// RotWK / BFME2 model condition 62 (1 * 32 + 30): DYING.
	static const int bit = Construction::modelConditionIndex("DYING");
	return bit;
}

int splattedConditionBit()
{
	// RotWK / BFME2 model condition 122 (3 * 32 + 26): SPLATTED.
	static const int bit = Construction::modelConditionIndex("SPLATTED");
	return bit;
}
} // namespace

void FlingPassengerSpecialAbilityUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	SpecialAbilityUpdateModuleData::buildFieldParse(p);
	// RotWK table 0xc0556c (engine/data/rotwk-201/field-tables.json) and BFME2 0x00BEF20C (O0024DE1C.cpp).
	static const FieldParse dataFieldParse[] = {
		{ "FlingPassengerVelocity", INI::parseCoord3D, nullptr, offsetof(FlingPassengerSpecialAbilityUpdateModuleData, m_flingPassengerVelocity) },
		{ "FlingPassengerLandingWarhead", parseOptionalWeaponName, nullptr, offsetof(FlingPassengerSpecialAbilityUpdateModuleData, m_flingPassengerLandingWarhead) },
		{ nullptr, nullptr, nullptr, 0 }
	};
	p.add(dataFieldParse, 0);
}

#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

FlingPassengerSpecialAbilityUpdate::FlingPassengerSpecialAbilityUpdate(Thing *thing, const FlingPassengerSpecialAbilityUpdateModuleData *data)
	: SpecialAbilityUpdate(thing, data)
	, m_flingData(data)
{
	if (!m_flingData)
	{
		throw std::logic_error("FlingPassengerSpecialAbilityUpdate: the module data is not typed (FlingPassengerSpecialAbilityUpdateModuleData)");
	}
}

void FlingPassengerSpecialAbilityUpdate::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<FlingPassengerSpecialAbilityUpdateModuleData>("FlingPassengerSpecialAbilityUpdate", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("FlingPassengerSpecialAbilityUpdate", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			return std::make_unique<FlingPassengerSpecialAbilityUpdate>(thing, dynamic_cast<const FlingPassengerSpecialAbilityUpdateModuleData *>(data));
		});
}

// Donor fact (BFME2 0x00494FCC): delegates to SpecialAbilityUpdate::triggerAbilityEffect(), retrieves passenger
// when contained count > 0, fires FlingPassengerLandingWarhead onto passenger via createAndFireTempWeaponAt
// (BFME2 0x002CE964 / RW 0x6CF590), then sets DYING + SPLATTED if effectively dead else calls
// PhysicsBehavior::standUp() (BFME2 0x003906BF / RW 0x792AFF).
// Inference: guard null contain/list and remove the passenger from contain via removeFromContain(passenger).
void FlingPassengerSpecialAbilityUpdate::triggerAbilityEffect()
{
	SpecialAbilityUpdate::triggerAbilityEffect();

	Object *object = getObject();
	if (!object)
	{
		return;
	}
	ContainModuleInterface *contain = object->getContain();
	if (!contain || contain->getContainCount() == 0u)
	{
		return;
	}
	const ContainModuleInterface::ContainedItemsList *items = contain->getContainedItemsList();
	if (!items || items->empty())
	{
		return;
	}
	Object *passenger = const_cast<Object *>(items->front());
	if (!passenger)
	{
		return;
	}
	contain->removeFromContain(passenger);

	if (!m_flingData->m_flingPassengerLandingWarhead.empty() && TheWeaponStore)
	{
		if (const WeaponTemplate *wt = TheWeaponStore->findWeaponTemplate(m_flingData->m_flingPassengerLandingWarhead))
		{
			ObjectWeapons::createAndFireTempWeaponAt(wt, object, *passenger);
		}
	}

	if (passenger->isEffectivelyDead())
	{
		const int dyingBit = dyingConditionBit();
		if (dyingBit >= 0)
		{
			passenger->setModelConditionState(dyingBit, true);
		}
		const int splatBit = splattedConditionBit();
		if (splatBit >= 0)
		{
			passenger->setModelConditionState(splatBit, true);
		}
	}
	else if (PhysicsBehavior *phys = PhysicsBehavior::find(*passenger))
	{
		phys->standUp();
	}
}

// OpenBFME native snapshot (version 2).
// Version 1 is the pre-port UnportedUpdateModule shell (interface mask 1 = MODULEINTERFACE_UPDATE):
// xferUpdateModule + uint32 m_calls, resetting SpecialAbilityUpdate base fields to defaults.
// Version 2 follows donor BFME2 0x004CE0BE: delegates directly to SpecialAbilityUpdate::xfer.
void FlingPassengerSpecialAbilityUpdate::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		xferUpdateModule(x);
		std::uint32_t legacyCalls = 0;
		x.xferUnsignedInt(&legacyCalls);
		if (x.isLoading())
		{
			m_triggerCount = 0;
			m_packFramesLeft = 0;
			m_effectExpiry = 0;
			m_packingState = 0;
			m_prepFrames = 0;
			m_targetID = INVALID_ID;
			m_targetPos = Coord3D{};
			m_lastTargetPos = Coord3D{};
			m_extra = 0;
			m_persistentLeft = 0;
			m_options = 0;
			m_captureAccumulator = 0.0f;
			m_active = false;
			m_approachCounter = 0;
			m_keepActive = false;
			m_noTarget = false;
			m_facingIssued = false;
			m_facingDone = false;
			m_withinRange = false;
			m_chargeSpeed = false;
			m_chargeMove = false;
			m_customAnimFrame = 0;
			m_abilitiesTriggered = 0;
			m_captures = 0;
			m_unported = 0;
		}
		return;
	}
	SpecialAbilityUpdate::xfer(x);
}
