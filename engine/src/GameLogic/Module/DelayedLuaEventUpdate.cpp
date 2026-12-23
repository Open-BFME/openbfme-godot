// OpenBFME. GPL-3.0.
// See GameLogic/Module/DelayedLuaEventUpdate.h for sources, donor facts, and inference notes.

#include "GameLogic/Module/DelayedLuaEventUpdate.h"

#include "Common/Player.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/SnapshotXfer.h"

#include <cstdint>
#include <memory>
#include <stdexcept>
#include <vector>

void DelayedLuaEventUpdateModuleData::buildFieldParse(MultiIniFieldParse &)
{
}

DelayedLuaEventUpdate::DelayedLuaEventUpdate(Thing *thing, const DelayedLuaEventUpdateModuleData *data)
	: UpdateModule(thing, data)
{
	setWakeFrame(getObject(), UPDATE_SLEEP_FOREVER);
}

void DelayedLuaEventUpdate::setEvents(const std::string &eventName, const LuaEventArgs &args, unsigned sleepFrames, float radius, bool affectAllies,
	bool affectEnemies)
{
	m_eventName = eventName;
	m_args = args;
	m_affectAllies = affectAllies;
	m_affectEnemies = affectEnemies;
	m_radius = radius;
	setWakeFrame(getObject(), sleepFrames > 0u ? UPDATE_SLEEP(sleepFrames) : UPDATE_SLEEP(1));
}

UpdateSleepTime DelayedLuaEventUpdate::update()
{
	Object *me = getObject();
	if (!me)
	{
		return UPDATE_SLEEP_NONE;
	}
	GameLogic &logic = me->logic();

	int relationships = 1 << (int)NEUTRAL;
	if (m_affectAllies)
	{
		relationships |= 1 << (int)ALLIES;
	}
	if (m_affectEnemies)
	{
		relationships |= 1 << (int)ENEMIES;
	}

	PartitionFilterFn filter([me, relationships](Object &o) {
		if (o.isEffectivelyDead())
		{
			return false;
		}
		if (o.isOffMap() != me->isOffMap())
		{
			return false;
		}
		return (relationships & (1 << (int)me->getRelationship(o))) != 0;
	});

	std::vector<ObjectID> targets;
	const ObjectID selfID = me->getID();
	const PartitionHits hits = logic.partition().iterateObjectsInRange(*me->getPosition(), m_radius, FROM_CENTER_3D, { &filter }, ITER_SORTED_NEAR_TO_FAR);
	for (const PartitionHit &hit : hits)
	{
		if (hit.object && hit.object->getID() != selfID)
		{
			targets.push_back(hit.object->getID());
		}
	}

	if (!m_eventName.empty())
	{
		for (ObjectID id : targets)
		{
			Object *obj = logic.findObjectByID(id);
			if (obj && !obj->isEffectivelyDead())
			{
				logic.dispatchNamedScriptEvent(m_eventName, *obj, m_args);
			}
		}
	}

	logic.destroyObject(me);
	return UPDATE_SLEEP_NONE;
}

void DelayedLuaEventUpdate::crc(StateHasher &h) const
{
	UpdateModule::crc(h);
	h.addFloat(m_radius);
	h.addBool(m_affectAllies);
	h.addBool(m_affectEnemies);
	h.addString(m_eventName);
	for (int i = 0; i < 3; ++i)
	{
		const LuaEventArg &a = m_args.arg[i];
		h.addI32((std::int32_t)a.kind);
		h.addFloat(a.real);
		h.addBool(a.boolean);
		h.addI32((std::int32_t)a.objectId);
		h.addString(a.text);
	}
}

void DelayedLuaEventUpdate::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		xferUpdateModule(x);
		std::uint32_t legacyCalls = 0;
		x.xferUnsignedInt(&legacyCalls);
		m_eventName.clear();
		m_args = LuaEventArgs{};
		m_radius = 0.0f;
		m_affectAllies = false;
		m_affectEnemies = false;
		return;
	}
	xferUpdateModule(x);
	x.xferReal(&m_radius);
	x.xferBool(&m_affectAllies);
	x.xferBool(&m_affectEnemies);
	x.xferAsciiString(&m_eventName);
	for (int i = 0; i < 3; ++i)
	{
		LuaEventArg &a = m_args.arg[i];
		std::int32_t kind = (std::int32_t)a.kind;
		x.xferInt(&kind);
		SnapshotXfer::checkRange(kind, (std::int32_t)LuaEventArg::NONE, (std::int32_t)LuaEventArg::STRING, "DelayedLuaEventUpdate::m_args.kind");
		a.kind = (LuaEventArg::Kind)kind;
		x.xferReal(&a.real);
		x.xferBool(&a.boolean);
		ObjectID objId = (ObjectID)a.objectId;
		x.xferObjectID(&objId);
		a.objectId = (int)objId;
		x.xferAsciiString(&a.text);
	}
}

void DelayedLuaEventUpdate::registerClass(ModuleFactory &modules)
{
	static const char kName[] = "DelayedLuaEventUpdate"; // registration RW 0x658E0A
	modules.bindTypedData<DelayedLuaEventUpdateModuleData>(kName, MODULETYPE_BEHAVIOR);
	modules.bindModuleProc(kName, MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
		const DelayedLuaEventUpdateModuleData *typed = dynamic_cast<const DelayedLuaEventUpdateModuleData *>(data);
		if (!typed)
		{
			throw std::logic_error(std::string(kName) + ": the module data is not typed");
		}
		return std::make_unique<DelayedLuaEventUpdate>(thing, typed);
	});
}
