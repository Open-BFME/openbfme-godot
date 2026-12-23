// OpenBFME. GPL-3.0.
// See GameLogic/Module/ProjectileStreamUpdate.h.

#include "GameLogic/Module/ProjectileStreamUpdate.h"

#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SnapshotXfer.h"

#include <cstdint>
#include <memory>

ProjectileStreamUpdate::ProjectileStreamUpdate(Thing *thing, const ModuleData *data)
	: UpdateModule(thing, data)
{
	m_projectileIDs.fill(INVALID_ID);
}

void ProjectileStreamUpdate::registerClass(ModuleFactory &modules)
{
	modules.bindModuleProc("ProjectileStreamUpdate", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			return std::make_unique<ProjectileStreamUpdate>(thing, data);
		});
}

// Donor fact (BFME2 0x0033EEE2): records owner once, inserts an INVALID_ID break slot when the target
// object or target position changes, then stores newID and advances m_nextFreeIndex % 20.
void ProjectileStreamUpdate::addProjectile(ObjectID sourceID, ObjectID newID, ObjectID victimID, const Coord3D *victimPos)
{
	if (m_owningObject == INVALID_ID)
	{
		m_owningObject = sourceID;
	}

	if (victimID != INVALID_ID)
	{
		if (victimID != m_targetObject)
		{
			m_projectileIDs[(size_t)m_nextFreeIndex] = INVALID_ID;
			m_nextFreeIndex = (m_nextFreeIndex + 1) % MAX_PROJECTILE_STREAM;
			m_targetObject = victimID;
		}
		m_targetPosition = { 0.0f, 0.0f, 0.0f };
	}
	else if (victimPos)
	{
		if (m_targetPosition.x != victimPos->x || m_targetPosition.y != victimPos->y || m_targetPosition.z != victimPos->z)
		{
			m_projectileIDs[(size_t)m_nextFreeIndex] = INVALID_ID;
			m_nextFreeIndex = (m_nextFreeIndex + 1) % MAX_PROJECTILE_STREAM;
			m_targetPosition = *victimPos;
		}
		m_targetObject = INVALID_ID;
	}

	m_projectileIDs[(size_t)m_nextFreeIndex] = newID;
	m_nextFreeIndex = (m_nextFreeIndex + 1) % MAX_PROJECTILE_STREAM;
}

// Donor fact (BFME2 0x0033EF86): repositions this stream's owning object.
void ProjectileStreamUpdate::setPosition(const Coord3D *newPosition)
{
	if (Object *me = getObject(); me && newPosition)
	{
		me->setPosition(newPosition);
	}
}

// Donor fact (BFME2 0x0033F033): drops dead/missing projectile IDs from the front of the ring.
void ProjectileStreamUpdate::cullFrontOfList()
{
	Object *me = getObject();
	if (!me)
	{
		return;
	}
	GameLogic &logic = me->logic();
	while (m_firstValidIndex != m_nextFreeIndex)
	{
		if (logic.findObjectByID(m_projectileIDs[(size_t)m_firstValidIndex]) != nullptr)
		{
			break;
		}
		m_firstValidIndex = (m_firstValidIndex + 1) % MAX_PROJECTILE_STREAM;
	}
}

// Donor fact (BFME2 0x0033F06B): stream dies once its ring is empty and its owning object is gone.
bool ProjectileStreamUpdate::considerDying() const
{
	const Object *me = getObject();
	if (!me)
	{
		return false;
	}
	return m_firstValidIndex == m_nextFreeIndex
		&& m_owningObject != INVALID_ID
		&& me->logic().findObjectByID(m_owningObject) == nullptr;
}

// Donor fact (BFME2 0x0033F090): unrolls [m_firstValidIndex, m_nextFreeIndex) into a flat points buffer;
// holes (INVALID_ID or destroyed projectiles) produce {0, 0, 0}.
// Inference: reads Object::getPosition() in headless simulation (retail reads Drawable::getPosition()).
void ProjectileStreamUpdate::getAllPoints(Coord3D *points, int *count) const
{
	if (!count)
	{
		return;
	}
	int pointCount = 0;
	const Object *me = getObject();
	if (!me || !points)
	{
		*count = 0;
		return;
	}
	GameLogic &logic = me->logic();
	int pointIndex = m_firstValidIndex;
	while (pointIndex != m_nextFreeIndex)
	{
		const Object *projectile = logic.findObjectByID(m_projectileIDs[(size_t)pointIndex]);
		if (projectile)
		{
			points[pointCount] = *projectile->getPosition();
		}
		else
		{
			points[pointCount] = { 0.0f, 0.0f, 0.0f };
		}
		pointIndex = (pointIndex + 1) % MAX_PROJECTILE_STREAM;
		++pointCount;
	}
	*count = pointCount;
}

// Donor fact (BFME2 0x0033F11F): culls front, destroys stream object if considerDying(), sleeps none.
UpdateSleepTime ProjectileStreamUpdate::update()
{
	cullFrontOfList();
	if (considerDying())
	{
		if (Object *me = getObject())
		{
			me->logic().destroyObject(me);
		}
	}
	return UPDATE_SLEEP_NONE;
}

void ProjectileStreamUpdate::crc(StateHasher &h) const
{
	UpdateModule::crc(h);
	for (ObjectID id : m_projectileIDs)
	{
		h.addU32(id);
	}
	h.addI32(m_nextFreeIndex);
	h.addI32(m_firstValidIndex);
	h.addU32(m_owningObject);
	h.addU32(m_targetObject);
	h.addFloat(m_targetPosition.x);
	h.addFloat(m_targetPosition.y);
	h.addFloat(m_targetPosition.z);
}

// OpenBFME native snapshot (version 2).
// Version 1 is the pre-port UnportedUpdateModule shell (interface mask 1 = MODULEINTERFACE_UPDATE):
// xferUpdateModule + uint32 m_calls.
// Version 2 follows donor BFME2 0x0033EF8E: xferUpdateModule, 20 projectile IDs, m_nextFreeIndex,
// m_firstValidIndex, m_owningObject, m_targetObject, m_targetPosition.
void ProjectileStreamUpdate::xfer(Xfer &x)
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
			m_projectileIDs.fill(INVALID_ID);
			m_nextFreeIndex = 0;
			m_firstValidIndex = 0;
			m_owningObject = INVALID_ID;
			m_targetObject = INVALID_ID;
			m_targetPosition = { 0.0f, 0.0f, 0.0f };
		}
		return;
	}
	xferUpdateModule(x);
	for (ObjectID &id : m_projectileIDs)
	{
		x.xferObjectID(&id);
	}
	x.xferInt(&m_nextFreeIndex);
	SnapshotXfer::checkRange(m_nextFreeIndex, 0, MAX_PROJECTILE_STREAM - 1, "a projectile stream's next-free index");
	x.xferInt(&m_firstValidIndex);
	SnapshotXfer::checkRange(m_firstValidIndex, 0, MAX_PROJECTILE_STREAM - 1, "a projectile stream's first-valid index");
	x.xferObjectID(&m_owningObject);
	x.xferObjectID(&m_targetObject);
	SnapshotXfer::coord3D(x, m_targetPosition);
}
