// OpenBFME. GPL-3.0. Die callback: RW 0x00889DE9 / BFME2 0x00886B38; BFME2 completion notification 0x00886B01.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/SpecialPowerCompletionDie.h"

#include "Common/SpecialPower.h"
#include "Common/Player.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ScriptEngine/ScriptEngine.h"
#include "GameLogic/SnapshotXfer.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
void parseSpecialPower(INI *ini, void *instance, void *, const void *)
{
	auto *data = static_cast<SpecialPowerCompletionDieModuleData *>(instance);
	data->m_specialPowerName = ini->getNextToken();
	data->m_specialPower = TheSpecialPowerStore ? TheSpecialPowerStore->findSpecialPowerTemplate(data->m_specialPowerName) : nullptr;
}

#define SPD_OFF(member) (int)offsetof(SpecialPowerCompletionDieModuleData, member)
const FieldParse kFields[] = {
	{ "DeathTypes", ParseDeathTypeFlags, nullptr, SPD_OFF(m_dieMux.m_deathTypes) },
	{ "ExemptStatus", ParseObjectStatusMask, nullptr, SPD_OFF(m_dieMux.m_exemptStatus) },
	{ "RequiredStatus", ParseObjectStatusMask, nullptr, SPD_OFF(m_dieMux.m_requiredStatus) },
	{ "DamageAmountRequired", INI::parseReal, nullptr, SPD_OFF(m_dieMux.m_damageAmountRequired) },
	{ "MinKillerAngle", INI::parseAngleReal, nullptr, SPD_OFF(m_dieMux.m_minKillerAngle) },
	{ "MaxKillerAngle", INI::parseAngleReal, nullptr, SPD_OFF(m_dieMux.m_maxKillerAngle) },
	{ "SpecialPowerTemplate", parseSpecialPower, nullptr, 0 },
	{ nullptr, nullptr, nullptr, 0 }
};
#undef SPD_OFF
}

void SpecialPowerCompletionDieModuleData::buildFieldParse(MultiIniFieldParse &parse)
{
	parse.add(kFields);
}

void SpecialPowerCompletionDie::onDie(const Event &event)
{
	Object *object = getObject();
	const Player *player = object ? object->getControllingPlayer() : nullptr;
	if (!object || !player || !m_data->m_dieMux.isDieApplicable(*object, event) || m_creator == INVALID_ID || !m_data->m_specialPower)
	{
		return;
	}
	object->logic().scriptEngine().notifyOfCompletedSpecialPower(player->getPlayerIndex(), m_data->m_specialPower->getName(), m_creator);
}

void SpecialPowerCompletionDie::crc(StateHasher &hasher) const
{
	BehaviorModule::crc(hasher);
	hasher.addU32(m_creator);
	hasher.addBool(m_creatorSet);
}

void SpecialPowerCompletionDie::xfer(Xfer &x)
{
	// Saves the creator object id and whether it has already been installed, after the die module's BehaviorModule base.
	SnapshotXfer::version(x, 1, 1);
	xferBehaviorModule(x);
	x.xferObjectID(&m_creator);
	x.xferBool(&m_creatorSet);
}

void SpecialPowerCompletionDie::registerClass(ModuleFactory &factory)
{
	factory.bindTypedData<SpecialPowerCompletionDieModuleData>("SpecialPowerCompletionDie", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("SpecialPowerCompletionDie", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const SpecialPowerCompletionDieModuleData *>(data);
			if (!typed) throw std::logic_error("SpecialPowerCompletionDie: the module data is not typed");
			return std::make_unique<SpecialPowerCompletionDie>(thing, typed);
		});
}
