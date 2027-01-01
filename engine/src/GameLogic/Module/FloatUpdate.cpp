// OpenBFME. GPL-3.0. Update: RW 0x00890E8D / BFME2 0x0088D813.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/FloatUpdate.h"

#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SnapshotXfer.h"
#include "GameLogic/Map/TerrainLogic.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
const FieldParse kFields[] = {
	{ "Enabled", INI::parseBool, nullptr, (int)offsetof(FloatUpdateModuleData, m_enabled) },
	{ nullptr, nullptr, nullptr, 0 }
};
}

void FloatUpdateModuleData::buildFieldParse(MultiIniFieldParse &parse) { parse.add(kFields); }

FloatUpdate::FloatUpdate(Thing *thing, const FloatUpdateModuleData *data)
	: UpdateModule(thing, data), m_enabled(data->m_enabled)
{
}

UpdateSleepTime FloatUpdate::update()
{
	Object *object = getObject();
	const Coord3D *position = object->getPosition();
	if (m_enabled)
	{
		Coord3D moved = *position;
		moved.z = object->logic().getGroundHeight(position->x, position->y);
		float waterHeight = moved.z;
		if (object->logic().terrain() && object->logic().terrain()->getStandingWaterHeight(position->x, position->y, waterHeight))
		{
			moved.z = waterHeight;
		}
		object->setPosition(&moved);
	}
	// RW 0x00890E97..0x00890EED / BFME2 0x0088D81D..0x0088D873: m_enabled gates only the water-height setPosition above;
	// retail runs the drawable sinusoidal roll/pitch pass unconditionally on every update even when m_enabled is false.
	object->logic().noteStop("[S-7796] FloatUpdate: the client drawable's sinusoidal roll and pitch are not rendered");
	return UPDATE_SLEEP_NONE;
}

void FloatUpdate::crc(StateHasher &hasher) const
{
	UpdateModule::crc(hasher);
	hasher.addBool(m_enabled);
}

void FloatUpdate::xfer(Xfer &x)
{
	// Saves the enabled flag and UpdateModule scheduler state.
	SnapshotXfer::version(x, 1, 1);
	xferUpdateModule(x);
	x.xferBool(&m_enabled);
}

void FloatUpdate::registerClass(ModuleFactory &factory)
{
	factory.bindTypedData<FloatUpdateModuleData>("FloatUpdate", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("FloatUpdate", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const FloatUpdateModuleData *>(data);
			if (!typed) throw std::logic_error("FloatUpdate: the module data is not typed");
			return std::make_unique<FloatUpdate>(thing, typed);
		});
}
