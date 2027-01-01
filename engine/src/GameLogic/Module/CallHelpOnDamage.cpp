// OpenBFME. GPL-3.0.
// Both editions' onDamage paths: RW 0x008BF690 / BFME2 0x008BB547. BFME2 parse table: 0x004BB41B.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/CallHelpOnDamage.h"

#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/AI/AICommandSink.h"
#include "GameLogic/Damage.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectFilterMatch.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SnapshotXfer.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
const INITypeFlagListSpec kDamageFlags{ TheDamageNames, 1 };
const FieldParse kFields[] = {
	{ "DamageTypes", INI::parseTypeFlagList, &kDamageFlags, (int)offsetof(CallHelpOnDamageModuleData, m_damageTypes) },
	{ "CallRadius", INI::parseReal, nullptr, (int)offsetof(CallHelpOnDamageModuleData, m_radius) },
	{ "CallDelay", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(CallHelpOnDamageModuleData, m_delay) },
	{ "MoveToAttacker", INI::parseBool, nullptr, (int)offsetof(CallHelpOnDamageModuleData, m_moveToAttacker) },
	{ "ValidObjects", ParseObjectFilter, nullptr, (int)offsetof(CallHelpOnDamageModuleData, m_filter) },
	{ nullptr, nullptr, nullptr, 0 }
};
}

void CallHelpOnDamageModuleData::buildFieldParse(MultiIniFieldParse &parse)
{
	parse.add(kFields);
}

CallHelpOnDamageModuleData::CallHelpOnDamageModuleData()
	: m_filter(ObjectFilter::all(KindOfMaskType{}))
{
}

CallHelpOnDamage::CallHelpOnDamage(Thing *thing, const CallHelpOnDamageModuleData *data)
	: BehaviorModule(thing, data), m_data(data)
{
}

void CallHelpOnDamage::onDamage(const DamageInfo &info)
{
	Object *owner = getObject();
	const unsigned damageBit = (unsigned)(info.m_input.m_damageType - 1) & 31u;
	if (!owner || !(m_data->m_damageTypes & (1u << damageBit)))
	{
		return;
	}
	GameLogic &logic = owner->logic();
	const UnsignedInt now = logic.getFrame();
	if (now <= m_nextCallFrame)
	{
		return;
	}
	Object *target = m_data->m_moveToAttacker ? logic.findObjectByID(info.m_input.m_sourceID) : nullptr;
	if (!target)
	{
		target = owner;
	}
	const Player *player = owner->getControllingPlayer();
	PartitionFilterFn allowed([&](Object &other) {
		if (other.getControllingPlayer() != player || !ObjectFilterMatch::allows(logic, m_data->m_filter, other, player))
		{
			return false;
		}
		AIUpdateInterface *ai = other.getAIUpdateInterface();
		return ai && ai->isIdle();
	});
	for (const PartitionHit &hit : logic.partition().iterateObjectsInRange(*owner->getPosition(), m_data->m_radius, FROM_BOUNDINGSPHERE_2D, { &allowed }, ITER_FASTEST))
	{
		if (AIUpdateInterface *ai = hit.object->getAIUpdateInterface())
		{
			ai->aiAttackMoveToObject(target, CMD_FROM_SCRIPT);
		}
	}
	m_nextCallFrame = now + m_data->m_delay;
}

void CallHelpOnDamage::crc(StateHasher &hasher) const
{
	BehaviorModule::crc(hasher);
	hasher.addU32(m_nextCallFrame);
}

void CallHelpOnDamage::xfer(Xfer &x)
{
	// Saves the next eligible call frame after BehaviorModule state.
	SnapshotXfer::version(x, 1, 1);
	xferBehaviorModule(x);
	x.xferUnsignedInt(&m_nextCallFrame);
}

void CallHelpOnDamage::registerClass(ModuleFactory &factory)
{
	factory.bindTypedData<CallHelpOnDamageModuleData>("CallHelpOnDamage", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("CallHelpOnDamage", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const CallHelpOnDamageModuleData *>(data);
			if (!typed) throw std::logic_error("CallHelpOnDamage: the module data is not typed");
			return std::make_unique<CallHelpOnDamage>(thing, typed);
		});
}
