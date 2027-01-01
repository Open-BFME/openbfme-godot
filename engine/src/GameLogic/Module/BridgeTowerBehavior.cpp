// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (BridgeTowerBehavior.cpp).
// See GameLogic/Module/BridgeTowerBehavior.h for the target facts.

#include "GameLogic/Module/BridgeTowerBehavior.h"

#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/Damage.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/BridgeBehavior.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SnapshotXfer.h"

#include <memory>

BridgeTowerBehavior *BridgeTowerBehavior::of(const Object *obj)
{
	if (obj && obj->isKindOfName("BRIDGE_TOWER"))
	{
		for (const auto &m : obj->modules())
		{
			if (auto *tower = dynamic_cast<BridgeTowerBehavior *>(m.get()))
			{
				return tower;
			}
		}
	}
	return nullptr;
}

void BridgeTowerBehavior::setBridge(const Object *bridge)
{
	m_bridgeID = bridge ? bridge->getID() : (ObjectID)INVALID_ID;
}

bool BridgeTowerBehavior::shareOf(const DamageInfo &info, Object *&bridge, float &share) const
{
	Object *us = getObject();
	BodyModuleInterface *ourBody = us->getBodyModule();
	GameLogic &logic = us->logic();
	bridge = logic.findObjectByID(m_bridgeID);
	if (!ourBody || !bridge || !bridge->getBodyModule() || !BridgeBehavior::of(bridge))
	{
		return false;
	}
	share = SimMath::pc24Div(info.m_input.m_amount, ourBody->getMaxHealth());
	const Object *source = logic.findObjectByID(info.m_input.m_sourceID);
	return !source || (!source->isKindOfName("BRIDGE") && !source->isKindOfName("BRIDGE_TOWER"));
}

void BridgeTowerBehavior::onDamage(const DamageInfo &info)
{
	Object *us = getObject();
	Object *bridge = nullptr;
	float share = 0.0f;
	if (!shareOf(info, bridge, share))
	{
		return;
	}
	auto hit = [&](Object &other) {
		BodyModuleInterface *otherBody = other.getBodyModule();
		if (!otherBody)
		{
			us->logic().reportError("BridgeTowerBehavior of " + us->getTemplate()->getName() + ": linked object " + std::to_string(other.getID()) + " has no Body");
			return;
		}
		DamageInfo passed;
		passed.m_input.m_amount = SimMath::pc24Mul(otherBody->getMaxHealth(), share);
		passed.m_input.m_sourceID = us->getID();
		passed.m_input.m_damageType = info.m_input.m_damageType;
		passed.m_input.m_deathType = info.m_input.m_deathType;
		other.attemptDamage(passed);
	};
	const BridgeBehavior &span = *BridgeBehavior::of(bridge);
	for (int i = 0; i < BRIDGE_MAX_TOWERS; ++i)
	{
		Object *tower = us->logic().findObjectByID(span.getTowerID((BridgeTowerType)i));
		if (tower && tower != us)
		{
			hit(*tower);
		}
	}
	hit(*bridge);
}

void BridgeTowerBehavior::onHealing(const DamageInfo &info)
{
	Object *us = getObject();
	Object *bridge = nullptr;
	float share = 0.0f;
	if (!shareOf(info, bridge, share))
	{
		return;
	}
	auto heal = [&](Object &other) {
		BodyModuleInterface *otherBody = other.getBodyModule();
		if (!otherBody)
		{
			us->logic().reportError("BridgeTowerBehavior of " + us->getTemplate()->getName() + ": linked object " + std::to_string(other.getID()) + " has no Body");
			return;
		}
		other.attemptHealing(SimMath::pc24Mul(otherBody->getMaxHealth(), share), us);
	};
	const BridgeBehavior &span = *BridgeBehavior::of(bridge);
	for (int i = 0; i < BRIDGE_MAX_TOWERS; ++i)
	{
		Object *tower = us->logic().findObjectByID(span.getTowerID((BridgeTowerType)i));
		if (tower && tower != us)
		{
			heal(*tower);
		}
	}
	heal(*bridge);
}

void BridgeTowerBehavior::onDie(const DieModuleInterface::Event &)
{
	if (Object *bridge = getObject()->logic().findObjectByID(m_bridgeID))
	{
		bridge->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	}
}

void BridgeTowerBehavior::crc(StateHasher &hasher) const
{
	hasher.addU32(m_bridgeID);
	hasher.addU32((std::uint32_t)m_type);
}

// RW 0x85B836 (BFME2 0x8587CD), OpenBFME native framing (S-4190): the BehaviorModule's part, the bridge, which tower
void BridgeTowerBehavior::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	xferBehaviorModule(x);
	ObjectID bridgeID = m_bridgeID;
	x.xferObjectID(&bridgeID);
	if (x.isLoading() && bridgeID != INVALID_ID)
	{
		if (const Object *bridge = getObject()->logic().findObjectByID(bridgeID); bridge && !bridge->getBodyModule())
		{
			throw XferException("BridgeTowerBehavior::xfer: bridge object " + std::to_string(bridgeID) + " has no Body");
		}
	}
	m_bridgeID = bridgeID;
	SnapshotXfer::enumIn(x, m_type, BRIDGE_TOWER_FROM_LEFT, BRIDGE_TOWER_TO_RIGHT, "BridgeTowerBehavior tower type");
}

void BridgeTowerBehavior::registerClass(ModuleFactory &factory)
{
	factory.bindModuleProc("BridgeTowerBehavior", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			return std::make_unique<BridgeTowerBehavior>(thing, data);
		});
}
