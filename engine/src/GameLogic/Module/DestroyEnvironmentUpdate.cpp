// OpenBFME. GPL-3.0.
// See GameLogic/Module/DestroyEnvironmentUpdate.h for the target facts (RotWK 2.01, BFME2 1.06).

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/DestroyEnvironmentUpdate.h"

#include "Common/INI.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Xfer.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/SimMath.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
#define DEU_OFF(m) (int)offsetof(DestroyEnvironmentUpdateModuleData, m)
const FieldParse kDestroyEnvironmentUpdateFields[] = { // RW 0xC6B844
	{ "StartTime", INI::parseDurationUnsignedInt, nullptr, DEU_OFF(m_startTime) },
	{ "DestructionTime", INI::parseDurationUnsignedInt, nullptr, DEU_OFF(m_destructionTime) },
	{ nullptr, nullptr, nullptr, 0 }
};
#undef DEU_OFF

// RW 0x8AFC5F: the first behaviour whose slot 31 answers
RainOfFireUpdateInterface *rainOf(Object *obj)
{
	if (!obj)
	{
		return nullptr;
	}
	for (const std::unique_ptr<BehaviorModule> &m : obj->modules())
	{
		if (RainOfFireUpdateInterface *rain = dynamic_cast<RainOfFireUpdateInterface *>(m.get()))
		{
			return rain;
		}
	}
	return nullptr;
}
} // namespace

void DestroyEnvironmentUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kDestroyEnvironmentUpdateFields);
}

DestroyEnvironmentUpdate::DestroyEnvironmentUpdate(Thing *thing, const DestroyEnvironmentUpdateModuleData *data)
	: UpdateModule(thing, data)
	, m_data(data)
{
	if (m_data && getObject()) // RW 0x8AFCD7: without data the start frame stays 0x3FFFFFFF
	{
		m_startFrame = getObject()->logic().getFrame();
	}
}

ObjectID DestroyEnvironmentUpdate::findRain() const
{
	static const int kEnvironment = ObjectTemplateInfoBuilder::kindOfIndex("ENVIRONMENT");
	PartitionFilterFn environment([](Object &o) { return kEnvironment >= 0 && o.isKindOf((unsigned)kEnvironment); });
	for (const PartitionHit &hit : getObject()->logic().partition().iterateAllObjects({ &environment }))
	{
		if (rainOf(hit.object))
		{
			return hit.object->getID();
		}
	}
	return INVALID_ID;
}

void DestroyEnvironmentUpdate::endRain()
{
	if (m_rain == INVALID_ID)
	{
		return;
	}
	GameLogic &logic = getObject()->logic();
	Object *obj = logic.findObjectByID(m_rain);
	if (RainOfFireUpdateInterface *rain = rainOf(obj))
	{
		rain->setScale(0.0f);
		logic.destroyObject(obj); // RW 0x62BBAB
	}
	m_rain = INVALID_ID;
}

// RW 0x8AFEB5
UpdateSleepTime DestroyEnvironmentUpdate::update()
{
	if (!m_data)
	{
		return UPDATE_SLEEP_FOREVER;
	}
	if (m_rain == INVALID_ID)
	{
		m_rain = findRain();
		if (m_rain == INVALID_ID)
		{
			return UPDATE_SLEEP_FOREVER; // RW 0x8AFEC1
		}
	}
	GameLogic &logic = getObject()->logic();
	std::uint32_t elapsed = (std::uint32_t)logic.getFrame() - m_startFrame;
	if (elapsed < m_data->m_startTime)
	{
		return UPDATE_SLEEP(m_data->m_startTime - elapsed);
	}
	elapsed -= m_data->m_startTime;
	if (elapsed >= m_data->m_destructionTime)
	{
		endRain();
	}
	else if (RainOfFireUpdateInterface *rain = rainOf(logic.findObjectByID(m_rain)))
	{
		rain->addScale(SimMath::pc24DivD(-1.0, (double)m_data->m_destructionTime)); // RW 0x8AFF1E .. 0x8AFF36: fild (unsigned) / fdivr / fstp
	}
	return UPDATE_SLEEP(1);
}

void DestroyEnvironmentUpdate::onDelete()
{
	endRain();
}

void DestroyEnvironmentUpdate::crc(StateHasher &h) const
{
	UpdateModule::crc(h);
	h.addU32(m_startFrame);
	h.addU32((std::uint32_t)m_rain);
}

// OpenBFME native snapshot (S-4190). Version 2: the UpdateModule block, the start frame, the id of the rain it has found. Version 1 is the block an OpenBFME build wrote while the class was an unported shell (UnportedUpdateModule::xfer: the
// UpdateModule block, asleep for good, and the shell's call count, a report counter that is dropped): it knew no rain and keeps the shell's sleep
void DestroyEnvironmentUpdate::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	xferUpdateModule(x);
	if (v.current < 2)
	{
		std::uint32_t shellCalls = 0;
		x.xferUnsignedInt(&shellCalls);
		m_startFrame = 0;
		m_rain = INVALID_ID;
		return;
	}
	x.xferUnsignedInt(&m_startFrame);
	x.xferObjectID(&m_rain);
}

void DestroyEnvironmentUpdate::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<DestroyEnvironmentUpdateModuleData>("DestroyEnvironmentUpdate", MODULETYPE_BEHAVIOR); // RW 0x658F5A
	modules.bindModuleProc("DestroyEnvironmentUpdate", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const DestroyEnvironmentUpdateModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("DestroyEnvironmentUpdate: the module data is not typed");
			}
			return std::make_unique<DestroyEnvironmentUpdate>(thing, typed);
		});
}
