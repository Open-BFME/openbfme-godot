// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
// See GameLogic/AI/AIRepulsors.h.
#include "GameLogic/AI/AIRepulsors.h"

#include "Common/Player.h"
#include "Common/Xfer.h"
#include "GameLogic/Combat/CombatQueries.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/EmotionModules.h"
#include "GameLogic/Module/RepulsorHelper.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/System/InvisibilityManager.h"

namespace
{
bool hasKind(const Object &o, int bit)
{
	return bit >= 0 && o.isKindOf((unsigned)bit);
}
} // namespace

Object *findClosestRepulsor(Object &me, float range)
{
	GameLogic &logic = me.logic();
	if (!logic.settings().enableRepulsors)
	{
		return nullptr;
	}
	PartitionFilterFn repulsor([&me](Object &o) {
		// RW 0x66195E
		static const int kStructure = ObjectTemplateInfoBuilder::kindOfIndex("STRUCTURE"), kInert = ObjectTemplateInfoBuilder::kindOfIndex("INERT");
		if (&o == &me)
		{
			return false;
		}
		if (o.testStatus(OBJECT_STATUS_REPULSOR))
		{
			return true;
		}
		if (o.isEffectivelyDead() || me.getRelationship(o) != ENEMIES || (!hasKind(o, kStructure) && hasKind(o, kInert)))
		{
			return false;
		}
		return CombatQueries::isAbleToAttack(o);
	});
	const Player *player = me.getControllingPlayer(); // RW 0x660D2C(me, 0) -> RW 0x68B678
	PartitionFilterFn visible([player](Object &o) {
		// RW 0x660D71: visible, or a computer player's and firing
		return EmotionModules::visibleToScans(o) || (player && player->getPlayerType() == PLAYER_COMPUTER && InvisibilityManager::isFiring(o));
	});
	return logic.partition().getClosestObject(*me.getPosition(), range, FROM_CENTER_3D, { &repulsor, &visible });
}

bool seesRepulsor(AIUpdateInterface &ai)
{
	static const int kCanBeRepulsed = ObjectTemplateInfoBuilder::kindOfIndex("CAN_BE_REPULSED");
	Object &me = *ai.getObject();
	return hasKind(me, kCanBeRepulsed) && findClosestRepulsor(me, ai.objectVisionRange()) != nullptr;
}

StateReturnType AIMoveAwayFromRepulsorsState::onEnter()
{
	m_entered = true;
	return AIPanicState::onEnter();
}

Object *AIMoveAwayFromRepulsorsState::panicSource()
{
	return findClosestRepulsor(owner(), ai().objectVisionRange()); // RW 0x74E4AF .. 0x74E4D4
}

void AIMoveAwayFromRepulsorsState::crcPersistent(StateHasher &hasher) const
{
	if (m_entered)
	{
		AIPanicState::crcPersistent(hasher);
	}
}

void RepulsorHelper::xfer(Xfer &x)
{
	ObjectHelperShell::xfer(x); // nothing of its own and no version: the block of saves from before this class
}

void AIMoveAwayFromRepulsorsState::xfer(Xfer &x)
{
	XferVersion v{ 1, (std::uint8_t)(x.isLoading() || m_entered ? 2 : 1) };
	x.xferVersion(v);
	m_entered = v.current >= 2;
	if (m_entered)
	{
		AIPanicState::xfer(x);
	}
}
