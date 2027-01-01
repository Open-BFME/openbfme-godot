// OpenBFME. GPL-3.0.
// BFME2 behavior: 0x00481C0C / 0x00481DA4; field table BFME2 0xC49368.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/PropagandaTowerBehavior.h"

#include "Common/AsciiString.h"
#include "Common/GameCommon.h"
#include "Common/INI.h"
#include "Common/INIException.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Upgrade.h"
#include "Common/Xfer.h"
#include "GameClient/FXList.h"
#include "GameLogic/BitFlags.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/Damage.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SimMath.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>

namespace
{
const int kEnthusiastic = INI::scanIndexList("ENTHUSIASTIC", TheWeaponBonusConditionNames);
const int kSubliminal = INI::scanIndexList("SUBLIMINAL", TheWeaponBonusConditionNames);

void parseFX(INI *ini, void *, void *store, const void *)
{
	const std::string name = ini->getNextToken();
	if (AsciiStringUtil::compareNoCase(name, "None") == 0)
	{
		static_cast<std::string *>(store)->clear();
		return;
	}
	if (!TheFXListStore)
	{
		throw INIException(3, "TheFXListStore==NULL");
	}
	TheFXListStore->parseFXListRef(name);
	*static_cast<std::string *>(store) = name;
}

const FieldParse kPropagandaFields[] = {
	{ "Radius", INI::parseReal, nullptr, (int)offsetof(PropagandaTowerBehaviorModuleData, m_radius) },
	{ "DelayBetweenUpdates", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(PropagandaTowerBehaviorModuleData, m_delayBetweenUpdates) },
	{ "HealPercentEachSecond", INI::parsePercentToReal, nullptr, (int)offsetof(PropagandaTowerBehaviorModuleData, m_healPercentEachSecond) },
	{ "UpgradedHealPercentEachSecond", INI::parsePercentToReal, nullptr, (int)offsetof(PropagandaTowerBehaviorModuleData, m_upgradedHealPercentEachSecond) },
	{ "PulseFX", parseFX, nullptr, (int)offsetof(PropagandaTowerBehaviorModuleData, m_pulseFX) },
	{ "UpgradeRequired", INI::parseAsciiString, nullptr, (int)offsetof(PropagandaTowerBehaviorModuleData, m_upgradeRequired) },
	{ "UpgradedPulseFX", parseFX, nullptr, (int)offsetof(PropagandaTowerBehaviorModuleData, m_upgradedPulseFX) },
	{ nullptr, nullptr, nullptr, 0 }
};

bool kind(const Object &obj, const char *name)
{
	const int bit = ObjectTemplateInfoBuilder::kindOfIndex(name);
	return bit >= 0 && obj.isKindOf((unsigned)bit);
}

void emitFX(Object &obj, const std::string &fx)
{
	if (fx.empty())
	{
		return;
	}
	GameLogic &logic = obj.logic();
	const FXEvent e = FXEventLog::objectEvent(FXEvent::OBJECT_FX, "PropagandaTowerBehavior::doScan", logic.getFrame(), fx, obj);
	logic.fxEvents().emit(e);
}
} // namespace

void PropagandaTowerBehaviorModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kPropagandaFields);
}

void PropagandaTowerBehavior::registerClass(ModuleFactory &modules)
{
	static const char kName[] = "PropagandaTowerBehavior";
	modules.bindTypedData<PropagandaTowerBehaviorModuleData>(kName, MODULETYPE_BEHAVIOR);
	modules.bindModuleProc(kName, MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const PropagandaTowerBehaviorModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("PropagandaTowerBehavior: the module data is not typed");
			}
			return std::make_unique<PropagandaTowerBehavior>(thing, typed);
		});
}

PropagandaTowerBehavior::PropagandaTowerBehavior(Thing *thing, const PropagandaTowerBehaviorModuleData *data)
	: UpdateModule(thing, data)
	, m_data(data)
{
	setWakeFrame(getObject(), UPDATE_SLEEP_NONE);
}

void PropagandaTowerBehavior::onObjectCreated()
{
	if (!m_data->m_upgradeRequired.empty() && !TheUpgradeCenter)
	{
		throw std::logic_error("PropagandaTowerBehavior: TheUpgradeCenter is not installed");
	}
	if (!m_data->m_upgradeRequired.empty() && !TheUpgradeCenter->findUpgrade(m_data->m_upgradeRequired))
	{
		getObject()->logic().reportError("PropagandaTowerBehavior: UpgradeRequired '" + m_data->m_upgradeRequired + "' is unknown");
	}
}

// RW 0x00884FF5..0x0088501C / BFME2 RVA 0x00481DCE..0x00481DF5 (doScan): switches on UpgradeType, checking
// Player::hasUpgradeComplete for UPGRADE_TYPE_PLAYER (0) and Object::hasUpgrade for UPGRADE_TYPE_OBJECT (1).
bool PropagandaTowerBehavior::upgraded() const
{
	if (m_data->m_upgradeRequired.empty())
	{
		return false;
	}
	const UpgradeTemplate *upgrade = TheUpgradeCenter ? TheUpgradeCenter->findUpgrade(m_data->m_upgradeRequired) : nullptr;
	if (!upgrade)
	{
		return false;
	}
	const Object *tower = getObject();
	if (upgrade->getUpgradeType() == UPGRADE_TYPE_PLAYER)
	{
		const Player *player = tower->getControllingPlayer();
		return player && player->hasUpgradeComplete(upgrade);
	}
	if (upgrade->getUpgradeType() == UPGRADE_TYPE_OBJECT)
	{
		return tower->hasUpgrade(upgrade);
	}
	return false;
}

// RW 0x00884D11..0x00884D25 / BFME2 RVA 0x00481ABE..0x00481AD2 (effectLogic): unlike doScan, both retail binaries
// call Player::hasUpgradeComplete(m_upgradeTemplate) directly (RW 0x6AC2AF / BFME2 0x6AB87D) without checking
// Object::hasUpgrade, so OBJECT-type UpgradeRequired only switches doScan's PulseFX, not SUBLIMINAL or heal rate.
bool PropagandaTowerBehavior::upgradedForEffects() const
{
	if (m_data->m_upgradeRequired.empty())
	{
		return false;
	}
	const UpgradeTemplate *upgrade = TheUpgradeCenter ? TheUpgradeCenter->findUpgrade(m_data->m_upgradeRequired) : nullptr;
	const Player *player = getObject()->getControllingPlayer();
	return upgrade && upgrade->getUpgradeType() == UPGRADE_TYPE_PLAYER && player && player->hasUpgradeComplete(upgrade);
}

bool PropagandaTowerBehavior::targetKindAllowed(const Object &obj) const
{
	return !kind(obj, "STRUCTURE") && (kind(obj, "SCORE") || kind(obj, "SCORE_CREATE") || kind(obj, "SCORE_DESTROY") || kind(obj, "MP_COUNT_FOR_VICTORY"));
}

void PropagandaTowerBehavior::effectLogic(Object &obj, bool giving)
{
	Object *tower = getObject();
	if (!tower || !tower->getControllingPlayer())
	{
		return;
	}

	if (giving)
	{
		const bool effectUpgraded = upgradedForEffects();
		ObjectWeapons *weapons = obj.getWeapons();
		if (weapons && weapons->hasAnyDamageWeapon())
		{
			obj.setWeaponBonusCondition(kEnthusiastic, true);
			if (effectUpgraded)
			{
				obj.setWeaponBonusCondition(kSubliminal, true);
			}
		}
		if (BodyModuleInterface *body = obj.getBodyModule())
		{
			const float perSecond = effectUpgraded ? m_data->m_upgradedHealPercentEachSecond : m_data->m_healPercentEachSecond;
			const float amount = SimMath::mulf32(SimMath::divf32(perSecond, (float)LOGICFRAMES_PER_SECOND), body->getMaxHealth());
			obj.attemptHealingFromSoleBenefactor(amount, tower, m_data->m_delayBetweenUpdates);
		}
	}
	else
	{
		obj.setWeaponBonusCondition(kEnthusiastic, false);
		obj.setWeaponBonusCondition(kSubliminal, false);
	}
}

void PropagandaTowerBehavior::doScan()
{
	Object *tower = getObject();
	const bool hasUpgrade = upgraded();
	emitFX(*tower, hasUpgrade ? m_data->m_upgradedPulseFX : m_data->m_pulseFX);

	std::list<ObjectID> nextInside;
	const PartitionHits hits = tower->logic().partition().iterateObjectsInRange(*tower->getPosition(), m_data->m_radius, FROM_CENTER_2D, {}, ITER_FASTEST);
	for (const PartitionHit &hit : hits)
	{
		Object *obj = hit.object;
		if (!obj || obj == tower || obj->isEffectivelyDead() || obj->isOffMap() != tower->isOffMap() ||
			tower->getRelationship(*obj) != ALLIES || !targetKindAllowed(*obj))
		{
			continue;
		}
		nextInside.push_front(obj->getID());
	}

	for (ObjectID id : m_insideObjects)
	{
		if (std::find(nextInside.begin(), nextInside.end(), id) == nextInside.end())
		{
			if (Object *obj = tower->logic().findObjectByID(id))
			{
				effectLogic(*obj, false);
			}
		}
	}
	m_insideObjects.swap(nextInside);
}

void PropagandaTowerBehavior::removeAllInfluence()
{
	for (ObjectID id : m_insideObjects)
	{
		if (Object *obj = getObject()->logic().findObjectByID(id))
		{
			effectLogic(*obj, false);
		}
	}
	m_insideObjects.clear();
}

// BFME2 RVA 0x00481A6E..0x00481A9B: capture to neutral clears influence and sleeps forever; capture to any other player wakes the tower.
void PropagandaTowerBehavior::onCapture(Player *, Player *newOwner)
{
	if (newOwner && newOwner == getObject()->logic().players().getNeutralPlayer())
	{
		removeAllInfluence();
		setWakeFrame(getObject(), UPDATE_SLEEP_FOREVER);
	}
	else
	{
		setWakeFrame(getObject(), UPDATE_SLEEP_NONE);
	}
}

void PropagandaTowerBehavior::onDelete()
{
	removeAllInfluence();
}

void PropagandaTowerBehavior::onDie(const DieModuleInterface::Event &)
{
	removeAllInfluence();
}

UpdateSleepTime PropagandaTowerBehavior::update()
{
	Object *tower = getObject();
	if (tower->isUnderConstruction())
	{
		return UPDATE_SLEEP_NONE;
	}
	if (tower->testStatus((unsigned)CombatNames::status("SOLD")))
	{
		removeAllInfluence();
		return UPDATE_SLEEP_FOREVER;
	}
	if (tower->isEffectivelyDead())
	{
		return UPDATE_SLEEP_FOREVER;
	}
	const unsigned heldMask = 1u << DISABLED_HELD;
	if ((tower->getDisabledMask() & ~heldMask) != 0)
	{
		removeAllInfluence();
		return UPDATE_SLEEP_NONE;
	}
	if (Object *container = tower->getContainedBy(); container && container->getContainedBy())
	{
		removeAllInfluence();
		return UPDATE_SLEEP_NONE;
	}

	const UnsignedInt now = tower->logic().getFrame();
	if (now - m_lastScanFrame >= m_data->m_delayBetweenUpdates)
	{
		doScan();
		m_lastScanFrame = now;
	}
	for (auto it = m_insideObjects.begin(); it != m_insideObjects.end();)
	{
		Object *obj = tower->logic().findObjectByID(*it);
		if (obj && targetKindAllowed(*obj))
		{
			effectLogic(*obj, true);
			++it;
		}
		else
		{
			it = m_insideObjects.erase(it);
		}
	}
	return UPDATE_SLEEP_NONE;
}

void PropagandaTowerBehavior::crc(StateHasher &hasher) const
{
	UpdateModule::crc(hasher);
	hasher.addU32(m_lastScanFrame);
	hasher.addU32((std::uint32_t)m_insideObjects.size());
	for (ObjectID id : m_insideObjects)
	{
		hasher.addU32(id);
	}
}

// Saves the update schedule, last scan frame and ordered influenced object ids (retail version 1).
void PropagandaTowerBehavior::xfer(Xfer &x)
{
	XferVersion version{ 1, 1 };
	x.xferVersion(version);
	xferUpdateModule(x);
	x.xferUnsignedInt(&m_lastScanFrame);
	std::uint16_t count = (std::uint16_t)m_insideObjects.size();
	x.xferUnsignedShort(&count);
	if (x.isLoading())
	{
		x.checkLoadedCount(count, sizeof(ObjectID), sizeof(ObjectID));
		m_insideObjects.clear();
		for (std::uint16_t i = 0; i < count; ++i)
		{
			ObjectID id = INVALID_ID;
			x.xferObjectID(&id);
			m_insideObjects.push_back(id);
		}
	}
	else
	{
		for (ObjectID id : m_insideObjects)
		{
			x.xferObjectID(&id);
		}
	}
}
