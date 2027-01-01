// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (RiderChangeContain.cpp).
// See GameLogic/Object/Contain/RiderChangeContain.h for the target facts.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Object/Contain/RiderChangeContain.h"

#include "Common/BuildAssistant.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/BitFlags.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Damage.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/InvisibilityModules.h"
#include "GameLogic/Object/ExperienceTracker.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SnapshotXfer.h"
#include "GameLogic/System/InvisibilityManager.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
#define RCC_OFF(m) (int)offsetof(RiderChangeContainModuleData, m)
#define RCC_RIDER(i) (int)(offsetof(RiderChangeContainModuleData, m_riders) + (i) * sizeof(RiderInfo))
const FieldParse kRiderChangeContainParse[] = { // RW 0xDAEE78 (BFME2 0xDC9CA0)
	{ "Rider1", RiderChangeContainModuleData::parseRiderInfo, nullptr, RCC_RIDER(0) },
	{ "Rider2", RiderChangeContainModuleData::parseRiderInfo, nullptr, RCC_RIDER(1) },
	{ "Rider3", RiderChangeContainModuleData::parseRiderInfo, nullptr, RCC_RIDER(2) },
	{ "Rider4", RiderChangeContainModuleData::parseRiderInfo, nullptr, RCC_RIDER(3) },
	{ "Rider5", RiderChangeContainModuleData::parseRiderInfo, nullptr, RCC_RIDER(4) },
	{ "Rider6", RiderChangeContainModuleData::parseRiderInfo, nullptr, RCC_RIDER(5) },
	{ "Rider7", RiderChangeContainModuleData::parseRiderInfo, nullptr, RCC_RIDER(6) },
	{ "Rider8", RiderChangeContainModuleData::parseRiderInfo, nullptr, RCC_RIDER(7) },
	{ "ScuttleDelay", INI::parseDurationUnsignedInt, nullptr, RCC_OFF(m_scuttleFrames) },
	{ "ScuttleStatus", INI::parseIndexList, TheModelConditionNames, RCC_OFF(m_scuttleState) },
	{ "KillRiderWhenVehicleDies", INI::parseBool, nullptr, RCC_OFF(m_killRiderWhenVehicleDies) },
	{ nullptr, nullptr, nullptr, 0 }
};
#undef RCC_RIDER
#undef RCC_OFF

void setCondition(Object &obj, int bit, bool on)
{
	if (obj.testModelCondition(bit) != on)
	{
		obj.setModelConditionState(bit, on);
	}
}
} // namespace

void RiderChangeContainModuleData::parseRiderInfo(INI *ini, void *, void *store, const void *)
{
	RiderInfo *rider = static_cast<RiderInfo *>(store);
	rider->m_templateName = ini->getNextToken();
	rider->m_modelCondition = INI::scanIndexList(ini->getNextToken(), TheModelConditionNames);
	rider->m_weaponSetFlag = INI::scanIndexList(ini->getNextToken(), TheWeaponConditionNames);
	rider->m_objectStatus = INI::scanIndexList(ini->getNextToken(), TheObjectStatusNames);
	rider->m_commandSet = ini->getNextToken();
	rider->m_locomotorSet = INI::scanIndexList(ini->getNextToken(), TheLocomotorSetNames);
}

void RiderChangeContainModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	SiegeEngineContainBehaviorData::buildFieldParse(p); // RW 0x87EC53
	p.add(kRiderChangeContainParse);
}

RiderChangeContain::RiderChangeContain(Thing *thing, const RiderChangeContainModuleData *data)
	: SiegeEngineContain(thing, data, data->siege, data->m_dieMux)
	, m_data(data)
{
}

const RiderInfo *RiderChangeContain::rowOf(const Object &rider) const
{
	GameLogic &logic = getObject()->logic();
	const ThingTemplate *riderTemplate = static_cast<const ThingTemplate *>(rider.getTemplate());
	for (const RiderInfo &row : m_data->m_riders)
	{
		if (row.m_templateName.empty())
		{
			continue; // isValidContainerFor skips it (RW 0x8817F2); the other two loops look the empty name up and find nothing
		}
		const ThingTemplate *t = logic.things().findTemplate(row.m_templateName);
		if (!t)
		{
			logic.reportError("RiderChangeContain of " + getObject()->getTemplate()->getName() + ": the rider " + row.m_templateName + " is not a template");
			continue;
		}
		if (BuildAssistant::isEquivalentTo(t, riderTemplate)) // RW 0x73D5C2
		{
			return &row;
		}
	}
	return nullptr;
}

bool RiderChangeContain::isValidContainerFor(const Object &obj, bool, bool checkPath) const
{
	const bool valid = SiegeEngineContain::isValidContainerFor(obj, false, checkPath);
	if (getObject()->getRelationship(obj) != ALLIES)
	{
		return valid;
	}
	return valid && m_scuttledOnFrame == 0 && rowOf(obj) != nullptr;
}

UpdateSleepTime RiderChangeContain::update()
{
	Object *self = getObject();
	if (m_scuttledOnFrame != 0 && m_scuttledOnFrame + m_data->m_scuttleFrames <= self->logic().getFrame()) // unsigned, the sum may wrap
	{
		self->kill(DAMAGE_UNRESISTABLE, DEATH_TOPPLED);
	}
	return TransportContain::update();
}

void RiderChangeContain::onContaining(Object *rider, bool wasSelected)
{
	Object *self = getObject();
	if (self->getRelationship(*rider) != ALLIES)
	{
		SiegeEngineContain::onContaining(rider, wasSelected);
		return;
	}
	m_containing = true;
	if (const RiderInfo *row = rowOf(*rider))
	{
		static const int riderIsPilot = CombatNames::status("RIDER_IS_PILOT"); // 0x28
		GameLogic &logic = self->logic();
		setCondition(*self, row->m_modelCondition, true);
		self->setWeaponSetFlag(row->m_weaponSetFlag, true);
		self->setStatus((unsigned)row->m_objectStatus, true);
		rider->setStatus((unsigned)riderIsPilot, true);
		self->setCommandSetOverride(row->m_commandSet);
		if (AIUpdateInterface *ai = self->getAIUpdateInterface())
		{
			ai->chooseLocomotorSet(row->m_locomotorSet);
		}
		if (InvisibilityManager::isStealthedAndUndetected(*self, nullptr)) // RW 0x694C0D
		{
			if (StealthUpdate *stealth = StealthUpdate::of(*self))
			{
				stealth->markAsDetected(0, 1, nullptr, true);
			}
		}
		logic.invisibility().markDetected(self, nullptr, 0, 1); // RW 0x81C32C
		ExperienceTracker *riderTracker = rider->getExperienceTracker();
		ExperienceTracker *ownTracker = self->getExperienceTracker();
		if (riderTracker && ownTracker)
		{
			ownTracker->copyExperienceFrom(*riderTracker);
			riderTracker->setExperienceAndLevel(0.0f, true);
		}
	}
	SiegeEngineContain::onContaining(rider, wasSelected);
	m_containing = false;
}

void RiderChangeContain::onRemoving(Object *rider)
{
	Object *self = getObject();
	GameLogic &logic = self->logic();
	if (self->getRelationship(*rider) != ALLIES)
	{
		SiegeEngineContain::onRemoving(rider);
		return;
	}
	if (m_data->m_killRiderWhenVehicleDies && self->isEffectivelyDead())
	{
		logic.destroyObject(rider);
		return;
	}
	SiegeEngineContain::onRemoving(rider);
	if (const RiderInfo *row = rowOf(*rider))
	{
		static const int doorClosing = CombatNames::modelCondition("DOOR_1_CLOSING"); // 0x16
		setCondition(*self, row->m_modelCondition, false);
		setCondition(*self, doorClosing, false);
		self->setWeaponSetFlag(row->m_weaponSetFlag, false);
		self->setStatus((unsigned)row->m_objectStatus, false);
		ExperienceTracker *ownTracker = self->getExperienceTracker();
		if (rider->getControllingPlayer() && ownTracker)
		{
			// RW 0x881B55: the rider's tracker copies from the rider itself, which changes nothing: the vehicle's experience goes to nobody
			ownTracker->setExperienceAndLevel(0.0f, true);
		}
	}
	if (m_containing)
	{
		return;
	}
	static const int unselectable = CombatNames::status("UNSELECTABLE"); // 3
	static const int immobile = CombatNames::status("IMMOBILE");         // 0x31
	m_scuttledOnFrame = logic.getFrame();
	self->setStatus((unsigned)unselectable, true);
	setCondition(*self, m_data->m_scuttleState, true);
	const AIUpdateInterface *ai = self->getAIUpdateInterface();
	if (!ai || !ai->isMoving()) // retail reads the AI without a test
	{
		self->setStatus((unsigned)immobile, true);
	}
}

Object *RiderChangeContain::friend_getRider() const
{
	return m_contained.empty() ? nullptr : m_contained.front();
}

Object *RiderChangeContain::removeFirstCrewMember()
{
	Object *member = m_crew.empty() ? nullptr : m_crew.front();
	if (member)
	{
		removeFromContain(member);
	}
	return member;
}

void RiderChangeContain::crc(StateHasher &h) const
{
	SiegeEngineContain::crc(h);
	h.addU32(m_scuttledOnFrame);
}

// OpenBFME native (S-4190): retail's + 0x138 / + 0x13C are 0 for the module's whole life and not kept here; + 0x144 is set only inside onContaining
void RiderChangeContain::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	SiegeEngineContain::xfer(x);
	x.xferUnsignedInt(&m_scuttledOnFrame);
}

void RiderChangeContain::registerClass(ModuleFactory &factory)
{
	factory.bindTypedData<RiderChangeContainModuleData>("RiderChangeContain", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("RiderChangeContain", MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
		const auto *typed = dynamic_cast<const RiderChangeContainModuleData *>(data);
		if (!typed)
		{
			throw std::logic_error("RiderChangeContain: the module data is not typed");
		}
		return std::make_unique<RiderChangeContain>(thing, typed);
	});
}
