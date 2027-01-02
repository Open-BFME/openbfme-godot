// OpenBFME. GPL-3.0. Update: RW 0x0079393E / BFME2 0x0079157B.

#include "GameLogic/Module/RadiusDecalUpdate.h"

#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SnapshotXfer.h"

#include <memory>
#include <stdexcept>

namespace
{
}

RadiusDecalUpdate::RadiusDecalUpdate(Thing *thing, const ModuleData *data) : UpdateModule(thing, data)
{
	setWakeFrame(getObject(), UPDATE_SLEEP_FOREVER);
}

void RadiusDecalUpdate::createRadiusDecal(const std::string &templateName, float radius, const Coord3D &position)
{
	m_templateName = templateName;
	m_radius = radius;
	m_position = position;
	m_active = !m_templateName.empty() && radius > 0.0f && getObject()->getControllingPlayer() != nullptr;
	if (!m_active)
	{
		m_templateName.clear();
		m_radius = 0.0f;
		m_position = Coord3D{};
	}
	setWakeFrame(getObject(), m_active ? UPDATE_SLEEP_NONE : UPDATE_SLEEP_FOREVER);
	if (m_active)
	{
		getObject()->logic().noteStop("[S-7796] RadiusDecalUpdate: the attached radius decal has no presentation hook");
	}
}

UpdateSleepTime RadiusDecalUpdate::update()
{
	Object *object = getObject();
	if (m_killWhenNoLongerAttacking && !object->testStatus((unsigned)CombatNames::statuses().isAttacking))
	{
		m_active = false;
		m_templateName.clear();
		m_radius = 0.0f;
		m_position = Coord3D{};
		return UPDATE_SLEEP_FOREVER;
	}
	if (m_active)
	{
		m_position = *object->getPosition();
		object->logic().noteStop("[S-7796] RadiusDecalUpdate: the attached radius decal has no presentation hook");
	}
	return UPDATE_SLEEP_NONE;
}

void RadiusDecalUpdate::crc(StateHasher &hasher) const
{
	UpdateModule::crc(hasher);
	hasher.addBool(m_killWhenNoLongerAttacking);
	hasher.addBool(m_active);
	hasher.addString(m_templateName);
	hasher.addFloat(m_radius);
	hasher.addFloat(m_position.x);
	hasher.addFloat(m_position.y);
	hasher.addFloat(m_position.z);
}

void RadiusDecalUpdate::xfer(Xfer &x)
{
	// Saves whether a decal is active, its radius and last position, the attack-end flag, and UpdateModule scheduler state.
	SnapshotXfer::version(x, 1, 1);
	xferUpdateModule(x);
	x.xferBool(&m_active);
	x.xferAsciiString(&m_templateName);
	x.xferReal(&m_radius);
	SnapshotXfer::coord3D(x, m_position);
	x.xferBool(&m_killWhenNoLongerAttacking);
}

void RadiusDecalUpdate::registerClass(ModuleFactory &factory)
{
	factory.bindModuleProc("RadiusDecalUpdate", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			return std::make_unique<RadiusDecalUpdate>(thing, data);
		});
}
