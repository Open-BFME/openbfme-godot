// OpenBFME. GPL-3.0.
// See GameLogic/Module/ProneUpdate.h for target facts (RotWK 2.01) and donor facts (BFME2 1.06 / Zero Hour).

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/ProneUpdate.h"
#include "GameLogic/SnapshotXfer.h"

#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Xfer.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Damage.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
#define PU_OFF(m) (int)offsetof(ProneUpdateModuleData, m)
const FieldParse kProneUpdateParse[] = { // RW 0xC6829C
	{ "DamageToFramesRatio", INI::parseReal, nullptr, PU_OFF(m_damageToFramesRatio) },
	{ nullptr, nullptr, nullptr, 0 }
};
#undef PU_OFF

int proneConditionBit()
{
	static const int kProne = CombatNames::modelCondition("PRONE");
	return kProne;
}

unsigned noAttackStatusBit()
{
	static const int kNoAttack = CombatNames::status("NO_ATTACK");
	return static_cast<unsigned>(kNoAttack);
}
} // namespace

void ProneUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kProneUpdateParse);
}

void ProneUpdate::startProneEffects()
{
	// BFME2 0x0049FF50 (ProneUpdate.cpp)
	Object *obj = getObject();
	obj->setModelConditionState(proneConditionBit(), true);
	obj->setStatus(noAttackStatusBit(), true);
}

void ProneUpdate::stopProneEffects()
{
	// BFME2 0x0049FF78 (ProneUpdate.cpp)
	Object *obj = getObject();
	obj->setModelConditionState(proneConditionBit(), false);
	obj->setStatus(noAttackStatusBit(), false);
}

UpdateSleepTime ProneUpdate::update()
{
	// BFME2 0x0049FFA0 (ProneUpdate.cpp)
	if (m_proneFrames > 0)
	{
		--m_proneFrames;
		if (m_proneFrames == 0)
		{
			stopProneEffects();
		}
	}
	return UPDATE_SLEEP_NONE;
}

void ProneUpdate::goProne(const DamageInfo &damageInfo)
{
	// BFME2 0x0049FFB9 (ProneUpdate.cpp)
	const bool wasProne = (m_proneFrames > 0);
	const int damageTaken = SimMath::cvttss2si(damageInfo.m_output.m_actualDamageDealt);
	const int added = SimMath::ftol2(SimMath::pc24MulW(static_cast<double>(damageTaken), static_cast<double>(m_data->m_damageToFramesRatio)));
	m_proneFrames += added;
	if (!wasProne && m_proneFrames > 0)
	{
		startProneEffects();
	}
}

void ProneUpdate::crc(StateHasher &hasher) const
{
	UpdateModule::crc(hasher);
	hasher.addI32(m_proneFrames);
}

void ProneUpdate::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	xferUpdateModule(x);
	x.xferInt(&m_proneFrames);
}

void ProneUpdate::registerClass(ModuleFactory &factory)
{
	// RW 0x659D0C / create RW 0x64E5C8 / createData RW 0x64E600
	factory.bindTypedData<ProneUpdateModuleData>("ProneUpdate", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("ProneUpdate", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const ProneUpdateModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("ProneUpdate: the module data is not typed");
			}
			return std::make_unique<ProneUpdate>(thing, typed);
		});
}
