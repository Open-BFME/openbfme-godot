// OpenBFME. GPL-3.0.
// BFME2 update: 0x00495ABA, detonation: 0x00495A2B. RotWK field table: 0xC65580.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/DemoTrapUpdate.h"

#include "Common/AsciiString.h"
#include "Common/INI.h"
#include "Common/INIException.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Xfer.h"
#include "GameLogic/AI/AIGarrisonStates.h"
#include "GameLogic/BitFlags.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/Damage.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/Weapon.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
const LookupListRec kWeaponSlots[] = {
	{ "PRIMARY", 0 }, { "SECONDARY", 1 }, { "TERTIARY", 2 }, { "QUATERNARY", 3 }, { "QUINARY", 4 }, { nullptr, 0 }
};

// RW 0x73AE79 -> 0x6CC5DF (WeaponSet.h): "None" (case-insensitive) and unknown weapon names store nullptr without throwing.
void parseDetonationWeapon(INI *ini, void *, void *store, const void *)
{
	const std::string name = ini->getNextToken();
	if (AsciiStringUtil::compareNoCase(name, "None") == 0)
	{
		*static_cast<const WeaponTemplate **>(store) = nullptr;
		return;
	}
	*static_cast<const WeaponTemplate **>(store) = TheWeaponStore ? TheWeaponStore->findWeaponTemplate(name) : nullptr;
}

const FieldParse kDemoTrapFields[] = {
	{ "DefaultProximityMode", INI::parseBool, nullptr, (int)offsetof(DemoTrapUpdateModuleData, m_defaultProximityMode) },
	{ "DetonationWeaponSlot", INI::parseLookupList, kWeaponSlots, (int)offsetof(DemoTrapUpdateModuleData, m_detonationWeaponSlot) },
	{ "ProximityModeWeaponSlot", INI::parseLookupList, kWeaponSlots, (int)offsetof(DemoTrapUpdateModuleData, m_proximityModeWeaponSlot) },
	{ "ManualModeWeaponSlot", INI::parseLookupList, kWeaponSlots, (int)offsetof(DemoTrapUpdateModuleData, m_manualModeWeaponSlot) },
	{ "TriggerDetonationRange", INI::parseReal, nullptr, (int)offsetof(DemoTrapUpdateModuleData, m_triggerDetonationRange) },
	{ "IgnoreTargetTypes", ParseKindOfMask, nullptr, (int)offsetof(DemoTrapUpdateModuleData, m_ignoreTargetTypes) },
	{ "ScanRate", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(DemoTrapUpdateModuleData, m_scanRate) },
	{ "AutoDetonationWithFriendsInvolved", INI::parseBool, nullptr, (int)offsetof(DemoTrapUpdateModuleData, m_autoDetonationWithFriendsInvolved) },
	{ "DetonationWeapon", parseDetonationWeapon, nullptr, (int)offsetof(DemoTrapUpdateModuleData, m_detonationWeapon) },
	{ "DetonateWhenKilled", INI::parseBool, nullptr, (int)offsetof(DemoTrapUpdateModuleData, m_detonateWhenKilled) },
	{ nullptr, nullptr, nullptr, 0 }
};

bool hasAnyKind(const Object &obj, const KindOfMaskType &mask)
{
	const KindOfMaskType &kinds = obj.getKindOf();
	for (size_t i = 0; i < kinds.size(); ++i)
	{
		if ((kinds[i] & mask[i]) != 0)
		{
			return true;
		}
	}
	return false;
}
} // namespace

void DemoTrapUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kDemoTrapFields);
}

void DemoTrapUpdate::registerClass(ModuleFactory &modules)
{
	static const char kName[] = "DemoTrapUpdate";
	modules.bindTypedData<DemoTrapUpdateModuleData>(kName, MODULETYPE_BEHAVIOR);
	modules.bindModuleProc(kName, MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const DemoTrapUpdateModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("DemoTrapUpdate: the module data is not typed");
			}
			return std::make_unique<DemoTrapUpdate>(thing, typed);
		});
}

DemoTrapUpdate::DemoTrapUpdate(Thing *thing, const DemoTrapUpdateModuleData *data)
	: UpdateModule(thing, data)
	, m_data(data)
{
}

void DemoTrapUpdate::onObjectCreated()
{
	Object *obj = getObject();
	obj->setWeaponSetFlag(0, true);
	if (ObjectWeapons *weapons = obj->getWeapons())
	{
		const int slot = m_data->m_defaultProximityMode ? m_data->m_proximityModeWeaponSlot : m_data->m_manualModeWeaponSlot;
		weapons->setWeaponLock(slot, LOCKED_TEMPORARILY);
	}
}

void DemoTrapUpdate::detonate()
{
	Object *trap = getObject();
	if (!trap->testStatus((unsigned)CombatNames::status("UNDER_CONSTRUCTION")) && !trap->testStatus((unsigned)CombatNames::status("SOLD")))
	{
		if (m_data->m_detonationWeapon)
		{
			ObjectWeapons::createAndFireTempWeapon(m_data->m_detonationWeapon, trap, *trap->getPosition());
		}
		else
		{
			trap->logic().reportError("DemoTrapUpdate: DetonationWeapon is missing");
		}
	}
	trap->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	m_detonated = true;
}

UpdateSleepTime DemoTrapUpdate::update()
{
	if (m_detonated)
	{
		return UPDATE_SLEEP_NONE;
	}

	Object *me = getObject();
	if (me->testStatus((unsigned)CombatNames::status("UNDER_CONSTRUCTION")) || me->testStatus((unsigned)CombatNames::status("SOLD")))
	{
		return UPDATE_SLEEP_NONE;
	}
	if (me->isEffectivelyDead())
	{
		if (m_data->m_detonateWhenKilled)
		{
			detonate();
		}
		return UPDATE_SLEEP_NONE;
	}

	ObjectWeapons *weapons = me->getWeapons();
	Weapon *current = weapons ? weapons->currentWeapon() : nullptr;
	if (!current)
	{
		return UPDATE_SLEEP_NONE;
	}
	const int weaponSlot = current->getSlot();
	if (weaponSlot == m_data->m_detonationWeaponSlot)
	{
		detonate();
		return UPDATE_SLEEP_NONE;
	}
	if (m_nextScanFrames > 0)
	{
		--m_nextScanFrames;
		return UPDATE_SLEEP_NONE;
	}
	if (weaponSlot == m_data->m_manualModeWeaponSlot)
	{
		return UPDATE_SLEEP_NONE;
	}

	m_nextScanFrames = m_data->m_scanRate;
	bool shallDetonate = false;
	const PartitionHits hits = me->logic().partition().iterateObjectsInRange(
		*me->getPosition(), m_data->m_triggerDetonationRange, FROM_CENTER_2D, {}, ITER_FASTEST);
	for (const PartitionHit &hit : hits)
	{
		Object *other = hit.object;
		if (other == me || hasAnyKind(*other, m_data->m_ignoreTargetTypes) || other->isEffectivelyDead())
		{
			continue;
		}
		if (me->getRelationship(*other) != ENEMIES)
		{
			if (!m_data->m_autoDetonationWithFriendsInvolved)
			{
				return UPDATE_SLEEP_NONE;
			}
			continue;
		}
		if (GarrisonRules::isAboveTerrain(*other))
		{
			continue;
		}
		const Coord3D &a = *me->getPosition();
		const Coord3D &b = *other->getPosition();
		const float dx = SimMath::subf32(a.x, b.x);
		const float dy = SimMath::subf32(a.y, b.y);
		const float distanceSquared = SimMath::addf32(SimMath::mulf32(dx, dx), SimMath::mulf32(dy, dy));
		const float rangeSquared = SimMath::mulf32(m_data->m_triggerDetonationRange, m_data->m_triggerDetonationRange);
		if (distanceSquared <= rangeSquared)
		{
			shallDetonate = true;
			if (m_data->m_autoDetonationWithFriendsInvolved)
			{
				detonate();
				return UPDATE_SLEEP_NONE;
			}
		}
	}
	if (shallDetonate)
	{
		detonate();
	}
	return UPDATE_SLEEP_NONE;
}

void DemoTrapUpdate::crc(StateHasher &hasher) const
{
	UpdateModule::crc(hasher);
	hasher.addU32(m_nextScanFrames);
	hasher.addBool(m_detonated);
}

// Saves the update scheduler state, proximity scan countdown and detonation state (retail version 1).
void DemoTrapUpdate::xfer(Xfer &x)
{
	XferVersion version{ 1, 1 };
	x.xferVersion(version);
	xferUpdateModule(x);
	x.xferUnsignedInt(&m_nextScanFrames);
	x.xferBool(&m_detonated);
}
