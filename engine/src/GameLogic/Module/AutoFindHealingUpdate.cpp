// OpenBFME. GPL-3.0. Update: RW 0x00898999 / BFME2 0x0089520B. BFME2 data parse: 0x00895128.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/AutoFindHealingUpdate.h"

#include "Common/Player.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SnapshotXfer.h"

#include <cstddef>
#include <limits>
#include <memory>
#include <stdexcept>

namespace
{
#define AFH_OFF(member) (int)offsetof(AutoFindHealingUpdateModuleData, member)
const FieldParse kFields[] = {
	{ "ScanRate", INI::parseDurationUnsignedInt, nullptr, AFH_OFF(m_scanFrames) },
	{ "ScanRange", INI::parseReal, nullptr, AFH_OFF(m_scanRange) },
	{ "NeverHeal", INI::parseReal, nullptr, AFH_OFF(m_neverHeal) },
	{ "AlwaysHeal", INI::parseReal, nullptr, AFH_OFF(m_alwaysHeal) },
	{ nullptr, nullptr, nullptr, 0 }
};
#undef AFH_OFF

float distanceSquared(const Coord3D &a, const Coord3D &b)
{
	const float dx = SimMath::subf32(a.x, b.x);
	const float dy = SimMath::subf32(a.y, b.y);
	const float dz = SimMath::subf32(a.z, b.z);
	return SimMath::addf32(SimMath::addf32(SimMath::mulf32(dx, dx), SimMath::mulf32(dy, dy)), SimMath::mulf32(dz, dz));
}
}

void AutoFindHealingUpdateModuleData::buildFieldParse(MultiIniFieldParse &parse)
{
	parse.add(kFields);
}

AutoFindHealingUpdate::AutoFindHealingUpdate(Thing *thing, const AutoFindHealingUpdateModuleData *data)
	: UpdateModule(thing, data), m_data(data)
{
}

UpdateSleepTime AutoFindHealingUpdate::update()
{
	Object *object = getObject();
	const Player *player = object ? object->getControllingPlayer() : nullptr;
	if (!object || (player && player->getPlayerType() == PLAYER_HUMAN))
	{
		return UPDATE_SLEEP_NONE;
	}
	if (m_nextScanFrames > 0)
	{
		--m_nextScanFrames;
		return UPDATE_SLEEP_NONE;
	}
	m_nextScanFrames = m_data->m_scanFrames;

	AIUpdateInterface *ai = object->getAIUpdateInterface();
	BodyModuleInterface *body = object->getBodyModule();
	// RW 0x00898999..0x00898A2C / BFME2 0x0089520B..0x0089529F: retail parses AlwaysHeal (+0x14, BFME2 field table 0x00C4EC68)
	// for INI compatibility, but update() intentionally tests only body->getHealth() > body->getMaxHealth() * m_neverHeal (+0x10)
	// and ai->isIdle() (vtable +0x1B8); m_alwaysHeal is never read in either retail binary.
	if (!ai || !body || body->getHealth() > SimMath::mulf32(body->getMaxHealth(), m_data->m_neverHeal) || !ai->isIdle())
	{
		return UPDATE_SLEEP_NONE;
	}

	static const int healPad = ObjectTemplateInfoBuilder::kindOfIndex("HEAL_PAD");
	Object *closest = nullptr;
	float closestDistance = std::numeric_limits<float>::max();
	for (const PartitionHit &hit : object->logic().partition().iterateObjectsInRange(*object->getPosition(), m_data->m_scanRange, FROM_CENTER_2D, {}, ITER_FASTEST))
	{
		Object *candidate = hit.object;
		if (healPad < 0 || !MaskTest(object->logic().templateInfo(candidate->getTemplate()).kindOf, (unsigned)healPad))
		{
			continue;
		}
		const float distance = distanceSquared(*object->getPosition(), *candidate->getPosition());
		if (!closest || distance < closestDistance)
		{
			closest = candidate;
			closestDistance = distance;
		}
	}
	if (closest)
	{
		ai->aiGetHealed(closest, CMD_FROM_AI);
	}
	return UPDATE_SLEEP_NONE;
}

void AutoFindHealingUpdate::crc(StateHasher &hasher) const
{
	UpdateModule::crc(hasher);
	hasher.addU32(m_nextScanFrames);
}

void AutoFindHealingUpdate::xfer(Xfer &x)
{
	// Saves the next scan countdown and UpdateModule scheduler state.
	SnapshotXfer::version(x, 1, 1);
	xferUpdateModule(x);
	x.xferUnsignedInt(&m_nextScanFrames);
}

void AutoFindHealingUpdate::registerClass(ModuleFactory &factory)
{
	factory.bindTypedData<AutoFindHealingUpdateModuleData>("AutoFindHealingUpdate", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("AutoFindHealingUpdate", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const AutoFindHealingUpdateModuleData *>(data);
			if (!typed) throw std::logic_error("AutoFindHealingUpdate: the module data is not typed");
			return std::make_unique<AutoFindHealingUpdate>(thing, typed);
		});
}
