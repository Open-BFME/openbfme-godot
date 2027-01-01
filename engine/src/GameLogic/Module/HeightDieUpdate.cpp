// OpenBFME. GPL-3.0. Update: RW 0x008933B0 / BFME2 0x0088FD1B.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/HeightDieUpdate.h"

#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/Damage.h"
#include "GameLogic/Combat/CombatQueries.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/ObjectGeometry.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SnapshotXfer.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
const FieldParse kFields[] = {
	{ "TargetHeight", INI::parseReal, nullptr, (int)offsetof(HeightDieUpdateModuleData, m_targetHeight) },
	{ "TargetHeightIncludesStructures", INI::parseBool, nullptr, (int)offsetof(HeightDieUpdateModuleData, m_targetHeightIncludesStructures) },
	{ "OnlyWhenMovingDown", INI::parseBool, nullptr, (int)offsetof(HeightDieUpdateModuleData, m_onlyWhenMovingDown) },
	{ "DestroyAttachedParticlesAtHeight", INI::parseReal, nullptr, (int)offsetof(HeightDieUpdateModuleData, m_destroyAttachedParticlesAtHeight) },
	{ "SnapToGroundOnDeath", INI::parseBool, nullptr, (int)offsetof(HeightDieUpdateModuleData, m_snapToGroundOnDeath) },
	{ "InitialDelay", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(HeightDieUpdateModuleData, m_initialDelay) },
	{ nullptr, nullptr, nullptr, 0 }
};
}

void HeightDieUpdateModuleData::buildFieldParse(MultiIniFieldParse &parse) { parse.add(kFields); }

HeightDieUpdate::HeightDieUpdate(Thing *thing, const HeightDieUpdateModuleData *data)
	: UpdateModule(thing, data), m_data(data)
{
}

UpdateSleepTime HeightDieUpdate::update()
{
	Object *object = getObject();
	GameLogic &logic = object->logic();
	const UnsignedInt now = logic.getFrame();
	if (m_earliestDeathFrame == 0xFFFFFFFFu)
	{
		m_earliestDeathFrame = now + m_data->m_initialDelay;
	}
	if (m_earliestDeathFrame > now)
	{
		return UPDATE_SLEEP_NONE;
	}
	if (object->getContainedBy())
	{
		m_lastPosition = *object->getPosition();
		return UPDATE_SLEEP_NONE;
	}

	const Coord3D *position = object->getPosition();
	bool directionOK = !m_data->m_onlyWhenMovingDown || position->z < m_lastPosition.z;
	float terrainHeight = logic.getGroundHeight(position->x, position->y);
	if (m_data->m_targetHeightIncludesStructures)
	{
		terrainHeight = logic.getLayerHeightForDestination(position->x, position->y, position->z);
	}
	float targetHeight = SimMath::addf32(terrainHeight, m_data->m_targetHeight);
	if (m_data->m_targetHeightIncludesStructures)
	{
		const float range = CombatQueries::boundingCircleRadius(*object);
		float tallest = 0.0f;
		static const int structureKind = ObjectTemplateInfoBuilder::kindOfIndex("STRUCTURE");
		PartitionFilterFn structures([](Object &other) { return structureKind >= 0 && other.isKindOf((unsigned)structureKind); });
		for (const PartitionHit &hit : logic.partition().iterateObjectsInRange(*position, range, FROM_BOUNDINGSPHERE_3D, { &structures }, ITER_FASTEST))
		{
			if (hit.object == object)
			{
				continue;
			}
			const float height = ObjectGeometry::maxHeightAbovePosition(hit.object->geometryShapes());
			if (height > tallest)
			{
				tallest = height;
			}
		}
		if (tallest > m_data->m_targetHeight)
		{
			targetHeight = SimMath::addf32(terrainHeight, tallest);
		}
	}

	if (!m_hasDied && position->z < targetHeight && directionOK)
	{
		if (m_data->m_snapToGroundOnDeath || position->z < terrainHeight)
		{
			Coord3D ground{ position->x, position->y, terrainHeight };
			object->setPosition(&ground);
		}
		object->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
		m_hasDied = true;
	}

	if (!m_particlesDestroyed && position->z < m_data->m_destroyAttachedParticlesAtHeight && (m_hasDied || directionOK))
	{
		logic.noteStop("[S-7796] HeightDieUpdate: attached particle systems are not destroyed through a client hook");
		m_particlesDestroyed = true;
	}
	m_lastPosition = *position;
	return UPDATE_SLEEP_NONE;
}

void HeightDieUpdate::crc(StateHasher &hasher) const
{
	UpdateModule::crc(hasher);
	hasher.addBool(m_hasDied);
	hasher.addBool(m_particlesDestroyed);
	hasher.addFloat(m_lastPosition.x);
	hasher.addFloat(m_lastPosition.y);
	hasher.addFloat(m_lastPosition.z);
	hasher.addU32(m_earliestDeathFrame);
}

void HeightDieUpdate::xfer(Xfer &x)
{
	// Saves the death/particle flags, last observed position, earliest death frame, and UpdateModule scheduler state.
	SnapshotXfer::version(x, 1, 1);
	xferUpdateModule(x);
	x.xferBool(&m_hasDied);
	x.xferBool(&m_particlesDestroyed);
	SnapshotXfer::coord3D(x, m_lastPosition);
	x.xferUnsignedInt(&m_earliestDeathFrame);
}

void HeightDieUpdate::registerClass(ModuleFactory &factory)
{
	factory.bindTypedData<HeightDieUpdateModuleData>("HeightDieUpdate", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("HeightDieUpdate", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const HeightDieUpdateModuleData *>(data);
			if (!typed) throw std::logic_error("HeightDieUpdate: the module data is not typed");
			return std::make_unique<HeightDieUpdate>(thing, typed);
		});
}
