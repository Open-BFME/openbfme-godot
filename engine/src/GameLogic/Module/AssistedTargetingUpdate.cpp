// OpenBFME. GPL-3.0. Assistance attack: RW 0x0088A2C1 / BFME2 0x00887010. BFME2 data parse: 0x00886E7C.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/AssistedTargetingUpdate.h"

#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/AsciiString.h"
#include "GameLogic/AI/AICommandSink.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ObjectFilterMatch.h"
#include "GameLogic/WeaponSet.h"
#include "GameLogic/WeaponNugget.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SnapshotXfer.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
void parseThingTemplateName(INI *ini, void *, void *store, const void *)
{
	const char *name = ini->getNextToken();
	auto *target = static_cast<std::string *>(store);
	*target = AsciiStringUtil::compareNoCase(name, "None") == 0 ? std::string() : name;
}

const FieldParse kFields[] = {
	{ "AssistingClipSize", INI::parseInt, nullptr, (int)offsetof(AssistedTargetingUpdateModuleData, m_clipSize) },
	{ "AssistingWeaponSlot", INI::parseLookupList, TheWeaponSlotLookup, (int)offsetof(AssistedTargetingUpdateModuleData, m_weaponSlot) },
	{ "LaserFromAssisted", parseThingTemplateName, nullptr, (int)offsetof(AssistedTargetingUpdateModuleData, m_laserFromAssisted) },
	{ "LaserToTarget", parseThingTemplateName, nullptr, (int)offsetof(AssistedTargetingUpdateModuleData, m_laserToTarget) },
	{ nullptr, nullptr, nullptr, 0 }
};
}

void AssistedTargetingUpdateModuleData::buildFieldParse(MultiIniFieldParse &parse) { parse.add(kFields); }

AssistedTargetingUpdate::AssistedTargetingUpdate(Thing *thing, const AssistedTargetingUpdateModuleData *data)
	: UpdateModule(thing, data), m_data(data)
{
	setWakeFrame(getObject(), UPDATE_SLEEP_FOREVER);
}

bool AssistedTargetingUpdate::isFreeToAssist() const
{
	// RW 0x0088A1AE / BFME2 0x00886EFD: retail checks only isAbleToAttack() (RW 0x691269 / BFME2 0x690B73),
	// getCurrentWeapon() != nullptr (RW 0x68B58C / BFME2 0x68AEBD), and Weapon::getStatusWriteBack (RW 0x6CDCE7 / BFME2 0x6CCFC7)
	// == WEAPON_READY_TO_FIRE (0). It does not fetch AIUpdateInterface or test isIdle(); assistAttack
	// (RW 0x0088A2C1 / BFME2 0x00887010) gates on getAIUpdateInterface() != nullptr before issuing the attack order.
	Object *object = getObject();
	ObjectWeapons *weapons = object ? object->getWeapons() : nullptr;
	Weapon *weapon = weapons ? weapons->currentWeapon() : nullptr;
	return object && object->isAbleToAttack() && weapon && weapons->weaponStatusWriteBack(*weapon) == WEAPON_READY_TO_FIRE;
}

void AssistedTargetingUpdate::assistAttack(Object *requester, Object *victim)
{
	Object *object = getObject();
	AIUpdateInterface *ai = object ? object->getAIUpdateInterface() : nullptr;
	if (!ai || !victim || !isFreeToAssist())
	{
		return;
	}
	ObjectWeapons::setObjectWeaponLock(*object, m_data->m_weaponSlot, LOCKED_TEMPORARILY);
	ai->aiAttackObject(victim, CMD_FROM_AI, m_data->m_clipSize);
	if (!m_data->m_laserFromAssisted.empty() || !m_data->m_laserToTarget.empty())
	{
		object->logic().noteStop("[S-7796] AssistedTargetingUpdate: its client laser feedback templates are not rendered");
	}
	(void)requester;
}

void AssistedTargetingUpdate::crc(StateHasher &hasher) const { UpdateModule::crc(hasher); }

void AssistedTargetingUpdate::xfer(Xfer &x)
{
	// Saves only UpdateModule scheduler state; module configuration comes from the template.
	SnapshotXfer::version(x, 1, 1);
	xferUpdateModule(x);
}

void AssistedTargetingUpdate::registerClass(ModuleFactory &factory)
{
	factory.bindTypedData<AssistedTargetingUpdateModuleData>("AssistedTargetingUpdate", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("AssistedTargetingUpdate", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const AssistedTargetingUpdateModuleData *>(data);
			if (!typed) throw std::logic_error("AssistedTargetingUpdate: the module data is not typed");
			return std::make_unique<AssistedTargetingUpdate>(thing, typed);
		});
}
