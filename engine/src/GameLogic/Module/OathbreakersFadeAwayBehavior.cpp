// OpenBFME. GPL-3.0.
// See GameLogic/Module/OathbreakersFadeAwayBehavior.h.

#include "GameLogic/Module/OathbreakersFadeAwayBehavior.h"

#include "Common/INI.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/Construction.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SnapshotXfer.h"

#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace
{
int oathFulfilledConditionBit()
{
	// RotWK model condition 0xD7 (215): OATH_FULLFILLED (retail spelling).
	static const int bit = Construction::modelConditionIndex("OATH_FULLFILLED");
	return bit;
}

int hordeMemberStatusBit()
{
	static const int bit = ObjectTemplateInfoBuilder::objectStatusIndex("HORDE_MEMBER");
	return bit;
}

int unselectableStatusBit()
{
	static const int bit = ObjectTemplateInfoBuilder::objectStatusIndex("UNSELECTABLE");
	return bit;
}

int hordeKindOfBit()
{
	static const int bit = ObjectTemplateInfoBuilder::kindOfIndex("HORDE");
	return bit;
}
} // namespace

void OathbreakersFadeAwayBehaviorModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	// RotWK table 0xc6ff84 and BFME2 0x00C592CC.
	static const FieldParse dataFieldParse[] = {
		{ "FadeOutTime", INI::parseDurationUnsignedInt, nullptr, offsetof(OathbreakersFadeAwayBehaviorModuleData, m_fadeOutTime) },
		{ nullptr, nullptr, nullptr, 0 }
	};
	p.add(dataFieldParse, 0);
}

OathbreakersFadeAwayBehavior::OathbreakersFadeAwayBehavior(Thing *thing, const OathbreakersFadeAwayBehaviorModuleData *data)
	: UpdateModule(thing, data)
	, m_data(data)
{
	if (!m_data)
	{
		throw std::logic_error("OathbreakersFadeAwayBehavior: the module data is not typed (OathbreakersFadeAwayBehaviorModuleData)");
	}
}

void OathbreakersFadeAwayBehavior::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<OathbreakersFadeAwayBehaviorModuleData>("OathbreakersFadeAwayBehavior", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("OathbreakersFadeAwayBehavior", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			return std::make_unique<OathbreakersFadeAwayBehavior>(thing, dynamic_cast<const OathbreakersFadeAwayBehaviorModuleData *>(data));
		});
}

// Donor fact (BFME2 0x004B8AE1): sleep forever when dead, wake every frame while OATH_FULLFILLED is active,
// else poll once per second (LOGICFRAMES_PER_SECOND = 5 frames).
UpdateSleepTime OathbreakersFadeAwayBehavior::calcSleepTime() const
{
	const Object *obj = getObject();
	if (!obj || obj->isEffectivelyDead())
	{
		return UPDATE_SLEEP_FOREVER;
	}
	const int condBit = oathFulfilledConditionBit();
	if (condBit >= 0 && obj->testModelCondition((unsigned)condBit))
	{
		return UPDATE_SLEEP_NONE;
	}
	return (UpdateSleepTime)LOGICFRAMES_PER_SECOND;
}

// Donor fact (BFME2 0x004B8B0F): for non-horde-member objects with an AIUpdateInterface, issue command 0x31
// (aiBusy(CMD_FROM_AI), BFME2 0x0045003E) and mark unselectable.
// Inference: mark unselectable via OBJECT_STATUS_UNSELECTABLE (bit 3).
void OathbreakersFadeAwayBehavior::beginFadeAway()
{
	Object *obj = getObject();
	if (!obj)
	{
		return;
	}
	const int memberBit = hordeMemberStatusBit();
	if (memberBit >= 0 && obj->testStatus((unsigned)memberBit))
	{
		return;
	}
	if (AIUpdateInterface *ai = obj->getAIUpdateInterface())
	{
		ai->aiBusy(CMD_FROM_AI);
		const int unselBit = unselectableStatusBit();
		if (unselBit >= 0)
		{
			obj->setStatus((unsigned)unselBit, true);
		}
	}
}

// Donor fact (BFME2 0x004B8B41): while OATH_FULLFILLED is set, run beginFadeAway once, decrement m_opacity by
// 1.0f / max(FadeOutTime, 1), and when m_opacity < 0.0f notify producer horde contain (if HORDE) and destroy
// the object. Client drawable opacity update (draw->m_unk0xb0 = m_opacity) is omitted in headless simulation.
UpdateSleepTime OathbreakersFadeAwayBehavior::update()
{
	Object *obj = getObject();
	if (!obj)
	{
		return UPDATE_SLEEP_FOREVER;
	}
	const int condBit = oathFulfilledConditionBit();
	if (condBit >= 0 && obj->testModelCondition((unsigned)condBit))
	{
		if (!m_fading)
		{
			beginFadeAway();
			m_fading = true;
		}
		const UnsignedInt fadeTime = m_data->m_fadeOutTime > 0u ? m_data->m_fadeOutTime : 1u;
		const float step = SimMath::divf32(1.0f, SimMath::fstpDword(SimMath::fildU32(fadeTime)));
		m_opacity = SimMath::subf32(m_opacity, step);
		if (m_opacity < 0.0f)
		{
			m_opacity = 0.0f;
			GameLogic &logic = obj->logic();
			Object *producer = logic.findObjectByID(obj->getProducerID());
			const int hordeBit = hordeKindOfBit();
			if (producer && hordeBit >= 0 && producer->isKindOf((unsigned)hordeBit))
			{
				if (ContainModuleInterface *contain = producer->getContain())
				{
					if (contain->getHordeContainInterface())
					{
						contain->removeFromContain(obj);
					}
				}
			}
			logic.destroyObject(obj);
		}
	}
	return calcSleepTime();
}

void OathbreakersFadeAwayBehavior::crc(StateHasher &h) const
{
	UpdateModule::crc(h);
	h.addBool(m_fading);
	h.addFloat(m_opacity);
}

// OpenBFME native snapshot (version 2).
// Version 1 is the pre-port UnportedUpdateModule shell (interface mask 1 = MODULEINTERFACE_UPDATE):
// xferUpdateModule + uint32 m_calls.
// Version 2 follows donor BFME2 0x004B8A28: xferUpdateModule, m_opacity (Real), m_fading (Bool).
void OathbreakersFadeAwayBehavior::xfer(Xfer &x)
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
			m_fading = false;
			m_opacity = 1.0f;
		}
		return;
	}
	xferUpdateModule(x);
	x.xferReal(&m_opacity);
	x.xferBool(&m_fading);
}
