// OpenBFME. GPL-3.0.
// See GameLogic/Module/AODCrushCollide.h.

#include "GameLogic/Module/AODCrushCollide.h"

#include "Common/AsciiString.h"
#include "Common/INI.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameClient/FXList.h"
#include "GameLogic/Construction.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/PhysicsBehavior.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectCreationList.h"
#include "GameLogic/ObjectFilterMatch.h"
#include "GameLogic/SnapshotXfer.h"

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <variant>

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

namespace
{
// RW 0x73A302: "None" (any case) stores none; any other name must be an FXList of TheFXListStore
void parseFX(INI *ini, void *, void *store, const void *)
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

// RW 0x73A368: an ObjectCreationList name; an unknown one stores NULL there, so it is kept by name and resolved at the crush
void parseOptionalRefName(INI *ini, void *, void *store, const void *)
{
	const std::string name = ini->getNextToken();
	if (AsciiStringUtil::compareNoCase(name, "None") == 0)
	{
		static_cast<std::string *>(store)->clear();
		return;
	}
	*static_cast<std::string *>(store) = name;
}

int oathFulfilledConditionBit()
{
	// RotWK model condition 0xD7 (215): OATH_FULLFILLED.
	static const int bit = Construction::modelConditionIndex("OATH_FULLFILLED");
	return bit;
}

int firingAConditionBit()
{
	// RotWK model condition 41 (1 * 32 + 9): FIRING_A.
	static const int bit = Construction::modelConditionIndex("FIRING_A");
	return bit;
}
} // namespace

// The victim's DeadCollideSize (RW ThingTemplate + 0x605: SMALL = 0, MEDIUM = 1, LARGE = 2). A template without the row is SMALL: the constructor's value
// (RW 0x73FFAF). The INI load refuses any other name (RW 0x42E976), so a value of another kind here is an error of the port, never a size.
int AODCrushCollide::deadCollideSizeOf(const Object &obj)
{
	const FieldValue *v = obj.getTemplate()->getFinalOverride()->findField("DeadCollideSize"); // a map.ini may override the size
	if (!v)
	{
		return 0;
	}
	const long long *i = std::get_if<long long>(v);
	if (!i)
	{
		throw std::logic_error("AODCrushCollide: DeadCollideSize of " + obj.getTemplate()->getName() + " is not a parsed SMALL / MEDIUM / LARGE");
	}
	return (int)*i;
}

void AODCrushCollideModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	// RotWK table 0xc710a8 (engine/data/rotwk-201/field-tables.json) and BFME2 s_crushFields (O004BBEDD.cpp).
	static const FieldParse dataFieldParse[] = {
		{ "SmallFXList", parseFX, nullptr, offsetof(AODCrushCollideModuleData, m_smallFXList) },
		{ "SmallObjectCreationList", parseOptionalRefName, nullptr, offsetof(AODCrushCollideModuleData, m_smallObjectCreationList) },
		{ "MediumFXList", parseFX, nullptr, offsetof(AODCrushCollideModuleData, m_mediumFXList) },
		{ "MediumObjectCreationList", parseOptionalRefName, nullptr, offsetof(AODCrushCollideModuleData, m_mediumObjectCreationList) },
		{ "LargeFXList", parseFX, nullptr, offsetof(AODCrushCollideModuleData, m_largeFXList) },
		{ "LargeObjectCreationList", parseOptionalRefName, nullptr, offsetof(AODCrushCollideModuleData, m_largeObjectCreationList) },
		{ "Damage", INI::parseReal, nullptr, offsetof(AODCrushCollideModuleData, m_damage) },
		{ "DamageType", INI::parseIndexList, TheDamageNames, offsetof(AODCrushCollideModuleData, m_damageType) },
		{ "DeathType", INI::parseIndexList, TheWeaponDeathNames, offsetof(AODCrushCollideModuleData, m_deathType) },
		{ "SpecialDamage", INI::parseReal, nullptr, offsetof(AODCrushCollideModuleData, m_specialDamage) },
		{ "SpecialDamageType", INI::parseIndexList, TheDamageNames, offsetof(AODCrushCollideModuleData, m_specialDamageType) },
		{ "SpecialDeathType", INI::parseIndexList, TheWeaponDeathNames, offsetof(AODCrushCollideModuleData, m_specialDeathType) },
		{ "SelfDamage", INI::parseReal, nullptr, offsetof(AODCrushCollideModuleData, m_selfDamage) },
		{ "SelfDamageType", INI::parseIndexList, TheDamageNames, offsetof(AODCrushCollideModuleData, m_selfDamageType) },
		{ "SelfDeathType", INI::parseIndexList, TheWeaponDeathNames, offsetof(AODCrushCollideModuleData, m_selfDeathType) },
		{ "SpecialObject", ParseObjectFilter, nullptr, offsetof(AODCrushCollideModuleData, m_specialObject) },
		{ nullptr, nullptr, nullptr, 0 }
	};
	p.add(dataFieldParse, 0);
}

#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

AODCrushCollide::AODCrushCollide(Thing *thing, const AODCrushCollideModuleData *data)
	: UpdateModule(thing, data)
	, m_data(data)
{
	if (!m_data)
	{
		throw std::logic_error("AODCrushCollide: the module data is not typed (AODCrushCollideModuleData)");
	}
	friend_setNextCallFrame((UnsignedInt)UPDATE_SLEEP_FOREVER);
}

void AODCrushCollide::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<AODCrushCollideModuleData>("AODCrushCollide", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("AODCrushCollide", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			return std::make_unique<AODCrushCollide>(thing, dynamic_cast<const AODCrushCollideModuleData *>(data));
		});
}

// RW 0x8C0201 (BFME2 0x8BC0B8, the same instructions): guards on null/stunned/dead/OATH_FULLFILLED/allied/no-physics; sets FIRING_A
// for 2 seconds; applies SpecialDamage (+ SelfDamage) when SpecialObject matches, else Damage; triggers
// Small/Medium/Large FXList and OCL according to other's DeadCollideSize.
void AODCrushCollide::onCollide(Object *other, const Coord3D *, const Coord3D *)
{
	if (!other)
	{
		return;
	}
	Object *self = getObject();
	if (!self)
	{
		return;
	}
	const PhysicsBehavior *otherPhysics = PhysicsBehavior::find(*other);
	if (otherPhysics && otherPhysics->isStunned())
	{
		return;
	}
	if (self->isEffectivelyDead())
	{
		return;
	}
	const int oathBit = oathFulfilledConditionBit();
	if (oathBit >= 0 && self->testModelCondition((unsigned)oathBit))
	{
		return;
	}
	const PhysicsBehavior *selfPhysics = PhysicsBehavior::find(*self);
	if (selfPhysics && selfPhysics->isStunned())
	{
		return;
	}
	if (other->getRelationship(*self) == ALLIES)
	{
		return;
	}
	// RW 0x8C0279 .. 0x8C029C: the horde of a member hears of the collision (slot 0x130), before the tests of the victim's life and physics
	if (Object *container = self->getContainedBy())
	{
		if (ContainModuleInterface *contain = container->getContain())
		{
			if (HordeContainInterface *horde = contain->getHordeContainInterface())
			{
				horde->memberCollided(*self, *other);
			}
		}
	}
	if (other->isEffectivelyDead())
	{
		return;
	}
	if (!otherPhysics || otherPhysics->isStunned())
	{
		return;
	}

	GameLogic &logic = self->logic();
	const UnsignedInt duration = LOGICFRAMES_PER_SECOND * 2u;
	if (!m_crushing)
	{
		m_crushing = true;
		const int firingBit = firingAConditionBit();
		if (firingBit >= 0)
		{
			self->setModelConditionState(firingBit, true);
		}
		setWakeFrame(self, (UpdateSleepTime)duration);
	}
	m_crushEndFrame = logic.getFrame() + duration;

	const bool special = ObjectFilterMatch::allows(logic, m_data->m_specialObject, *other, self->getControllingPlayer());
	DamageInfo info;
	if (special)
	{
		info.m_input.m_damageType = m_data->m_specialDamageType;
		info.m_input.m_deathType = m_data->m_specialDeathType;
		info.m_input.m_amount = m_data->m_specialDamage;
	}
	else
	{
		info.m_input.m_damageType = m_data->m_damageType;
		info.m_input.m_deathType = m_data->m_deathType;
		info.m_input.m_amount = m_data->m_damage;
	}
	info.m_input.m_sourceID = self->getID();
	other->attemptDamage(info);
	m_lastVictim = other->getID();

	if (special)
	{
		DamageInfo selfInfo;
		selfInfo.m_input.m_damageType = m_data->m_selfDamageType;
		selfInfo.m_input.m_deathType = m_data->m_selfDeathType;
		selfInfo.m_input.m_sourceID = other->getID();
		selfInfo.m_input.m_amount = m_data->m_selfDamage;
		self->attemptDamage(selfInfo);
	}

	const std::string *fxName = nullptr;
	const std::string *oclName = nullptr;
	switch (deadCollideSizeOf(*other))
	{
	case 0:
		fxName = &m_data->m_smallFXList;
		oclName = &m_data->m_smallObjectCreationList;
		break;
	case 1:
		fxName = &m_data->m_mediumFXList;
		oclName = &m_data->m_mediumObjectCreationList;
		break;
	default:
		fxName = &m_data->m_largeFXList;
		oclName = &m_data->m_largeObjectCreationList;
		break;
	}
	if (fxName && FXEventLog::isFXName(*fxName))
	{
		logic.fxEvents().emit(FXEventLog::objectEvent(FXEvent::OBJECT_FX, "AODCrushCollide", logic.getFrame(), *fxName, *other));
	}
	if (oclName && !oclName->empty())
	{
		if (const ObjectCreationList *ocl = TheObjectCreationListStore ? TheObjectCreationListStore->findObjectCreationList(*oclName) : nullptr)
		{
			ocl->create(logic, other, *other->getPosition());
		}
		else
		{
			// RW 0x73A368 stores NULL for an unknown name and the create does nothing; reported, never silent
			logic.reportError("AODCrushCollide of " + self->getTemplate()->getName() + ": the ObjectCreationList '" + *oclName + "' is not defined: nothing is made");
		}
	}
}

// Donor fact (BFME2 0x004BC2E6): clears FIRING_A and m_crushing once m_crushEndFrame < frame.
UpdateSleepTime AODCrushCollide::update()
{
	if (m_crushing)
	{
		Object *self = getObject();
		if (self && m_crushEndFrame < self->logic().getFrame())
		{
			const int firingBit = firingAConditionBit();
			if (firingBit >= 0)
			{
				self->setModelConditionState(firingBit, false);
			}
			m_crushing = false;
		}
		return UPDATE_SLEEP_NONE;
	}
	return UPDATE_SLEEP_FOREVER;
}

void AODCrushCollide::crc(StateHasher &h) const
{
	UpdateModule::crc(h);
	h.addU32(m_crushEndFrame);
	h.addU32(m_lastVictim);
	h.addBool(m_crushing);
}

// OpenBFME native snapshot (version 2).
// Version 1 is the pre-port UnportedUpdateModule shell (interface mask 17 / 0x11 includes MODULEINTERFACE_UPDATE):
// xferUpdateModule + uint32 m_calls.
// Version 2 follows donor BFME2 0x004BBF03: xferUpdateModule, m_crushEndFrame, m_lastVictim, m_crushing.
void AODCrushCollide::xfer(Xfer &x)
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
			m_crushEndFrame = 0;
			m_lastVictim = INVALID_ID;
			m_crushing = false;
		}
		return;
	}
	xferUpdateModule(x);
	x.xferUnsignedInt(&m_crushEndFrame);
	x.xferObjectID(&m_lastVictim);
	x.xferBool(&m_crushing);
}
