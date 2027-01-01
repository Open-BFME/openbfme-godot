// OpenBFME. GPL-3.0.
// BFME2 missile state machine: constructor 0x004A75B9, update 0x004A7B48, xfer 0x004A796A.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/MissileUpdate.h"

#include "Common/AsciiString.h"
#include "Common/INI.h"
#include "Common/INIException.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Upgrade.h"
#include "Common/Xfer.h"
#include "GameClient/FXList.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SnapshotXfer.h"
#include "GameLogic/Weapon.h"

#include <cstddef>
#include <initializer_list>
#include <memory>
#include <stdexcept>

namespace
{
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

// Retail tables RW 0xC69EC0 / BFME2 0xC53470 also list GarrisonHitKillRequiredKindOf, GarrisonHitKillForbiddenKindOf,
// GarrisonHitKillCount and GarrisonHitKillFX after BezierProjectileBehaviorModuleData::buildFieldParse (RW 0x008AABC5 /
// BFME2 RVA 0x004A74EF), where MultiIniFieldParse matches the base BezierProjectileBehavior table first; omit the
// unreachable shadow rows here so those four fields live solely in BezierProjectileBehaviorModuleData.
const FieldParse kMissileFields[] = {
	{ "FuelLifetime", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(MissileUpdateModuleData, m_fuelLifetime) },
	{ "IgnitionDelay", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(MissileUpdateModuleData, m_ignitionDelay) },
	{ "DistanceToTravelBeforeTurning", INI::parseReal, nullptr, (int)offsetof(MissileUpdateModuleData, m_distanceToTravelBeforeTurning) },
	{ "DistanceToTargetBeforeDiving", INI::parseReal, nullptr, (int)offsetof(MissileUpdateModuleData, m_distanceToTargetBeforeDiving) },
	{ "IgnitionFX", parseFX, nullptr, (int)offsetof(MissileUpdateModuleData, m_ignitionFX) },
	{ "DetonateOnNoFuel", INI::parseBool, nullptr, (int)offsetof(MissileUpdateModuleData, m_detonateOnNoFuel) },
	{ "ExhaustTemplate", INI::parseAsciiString, nullptr, (int)offsetof(MissileUpdateModuleData, m_exhaustTemplate) },
	{ nullptr, nullptr, nullptr, 0 }
};

void emitFX(Object &obj, const std::string &fx)
{
	if (!fx.empty())
	{
		GameLogic &logic = obj.logic();
		const FXEvent event = FXEventLog::objectEvent(FXEvent::OBJECT_FX, "MissileUpdate::ignition", logic.getFrame(), fx, obj);
		logic.fxEvents().emit(event);
	}
}
} // namespace

void MissileUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	BezierProjectileBehaviorModuleData::buildFieldParse(p);
	p.add(kMissileFields);
}

void MissileUpdate::registerClass(ModuleFactory &modules)
{
	static const char kName[] = "MissileUpdate";
	modules.bindTypedData<MissileUpdateModuleData>(kName, MODULETYPE_BEHAVIOR);
	modules.bindModuleProc(kName, MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const MissileUpdateModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("MissileUpdate: the module data is not typed");
			}
			return std::make_unique<MissileUpdate>(thing, typed);
		});
}

MissileUpdate::MissileUpdate(Thing *thing, const MissileUpdateModuleData *data)
	: BezierProjectileBehavior(thing, data)
	, m_data(data)
	, m_stateTimestamp(getObject()->logic().getFrame())
	, m_noTurnDistanceLeft(data->m_distanceToTravelBeforeTurning)
	, m_previousPosition(*getObject()->getPosition())
{
	getObject()->logic().noteStop("[S-7791] MissileUpdate: attached exhaust particle lifetime is not connected to the client particle-system manager (BFME2 0x004A7512 / 0x004A78E1)");
	getObject()->logic().noteStop("[S-7795] MissileUpdate: bridge-layer tracking and collision detonation after the update (BFME2 0x004A7B48) are not represented by the object runtime's projectile layer API");
}

void MissileUpdate::onDelete()
{
	m_exhaustID = 0xffffffffu;
}

std::string MissileUpdate::stopLine()
{
	return "[S-7791] MissileUpdate: attached exhaust particle lifetime is not connected to the client particle-system manager (BFME2 0x004A7512 / 0x004A78E1)";
}

std::string MissileUpdate::bridgeStopLine()
{
	return "[S-7795] MissileUpdate: bridge-layer tracking and collision detonation after the update (BFME2 0x004A7B48) are not represented by the object runtime's projectile layer API";
}

void MissileUpdate::switchToState(State state)
{
	if (m_state != state)
	{
		m_state = state;
		m_stateTimestamp = getObject()->logic().getFrame();
	}
}

void MissileUpdate::projectileLaunchAtObjectOrPosition(const Object *victim, const Coord3D *victimPos, Object *launcher, int wslot, int barrel,
	const WeaponTemplate *weapon, const WeaponTemplate *warhead)
{
	if (victim)
	{
		m_targetID = victim->getID();
		m_originalTargetPos = *victim->getPosition();
	}
	else if (victimPos)
	{
		m_originalTargetPos = *victimPos;
	}
	if (launcher)
	{
		m_launcherID = launcher->getID();
	}
	// Dispatches virtually to MissileUpdate::projectileFireAtObjectOrPosition (BFME2 RVA 0x004A7551 -> 0x0045B936 -> 0x004A7732).
	BezierProjectileBehavior::projectileLaunchAtObjectOrPosition(victim, victimPos, launcher, wslot, barrel, weapon, warhead);
}

void MissileUpdate::projectileFireAtObjectOrPosition(const Object *victim, const Coord3D *victimPos)
{
	BezierProjectileBehavior::projectileFireAtObjectOrPosition(victim, victimPos);
	switchToState(LAUNCH);
	m_isTrackingTarget = false;
	m_previousPosition = *getObject()->getPosition();
}

// Non-virtual missile detonation helper (BFME2 RVA 0x004A7580; BezierProjectileBehavior::detonate at BFME2 RVA 0x0045C026 is non-virtual in retail).
void MissileUpdate::detonateMissile()
{
	if (!m_hasDetonated)
	{
		BezierProjectileBehavior::detonate();
		switchToState(KILL_SELF);
		m_hasDetonated = true;
	}
}

void MissileUpdate::airborneTargetGone()
{
	m_fuelExpirationFrame = getObject()->logic().getFrame();
	switchToState(KILL_SELF);
}

bool MissileUpdate::projectileHandleCollision(Object *other)
{
	if (!projectileIsArmed())
	{
		return true;
	}
	BezierProjectileBehavior::projectileHandleCollision(other);
	getObject()->setStatus((unsigned)CombatNames::status("NO_COLLISIONS"), true);
	return true;
}

// RW 0x008AB15C..0x008AB1C9 / BFME2 RVA 0x004A7A86..0x004A7AF3: in both retail binaries, DistanceToTargetBeforeDiving
// (+0xCC RotWK / +0xD0 BFME2) is parsed-only and never read here, and no caller ever calls switchToState(KILL) (state 6;
// all switchToState callers pass 1, 2, 3, 4, 5, or 7). killState (RW 0x008AB1CC / BFME2 RVA 0x004A7AF6) is therefore
// reachable only when restored from a save, matching retail 1:1.
void MissileUpdate::attackState()
{
	const UnsignedInt now = getObject()->logic().getFrame();
	if (now >= m_fuelExpirationFrame && m_fuelExpirationFrame != 0)
	{
		if (m_data->m_detonateOnNoFuel)
		{
			detonateMissile();
			return;
		}
		// RW 0x008AB182 -> 0x008AABE8 / BFME2 RVA 0x004A7AAC -> 0x004A7512: killExhaust clears exhaust ID.
		m_exhaustID = 0u;
	}
	// RW 0x008AB187..0x008AB1C8 / BFME2 RVA 0x004A7AB1..0x004A7AF2: both retail binaries unconditionally set
	// m_isTrackingTarget = true once m_noTurnDistanceLeft <= 0 and call airborneTargetGone() if findObjectByID(m_targetID) is null.
	if (m_noTurnDistanceLeft <= 0.0f)
	{
		switchToState(ATTACK);
		m_isTrackingTarget = true;
	}
	if (m_isTrackingTarget && !getObject()->logic().findObjectByID(m_targetID))
	{
		airborneTargetGone();
	}
}

// RW 0x008AB1CC..0x008AB21D / BFME2 RVA 0x004A7AF6..0x004A7B47 (reachable only from saved state KILL in both binaries).
void MissileUpdate::killState()
{
	const UnsignedInt now = getObject()->logic().getFrame();
	if (m_fuelExpirationFrame != 0 && now >= m_fuelExpirationFrame)
	{
		if (m_data->m_detonateOnNoFuel)
		{
			detonateMissile();
			return;
		}
		airborneTargetGone();
		return;
	}
	detonateMissile();
	if (m_isTrackingTarget && !getObject()->logic().findObjectByID(m_targetID))
	{
		airborneTargetGone();
	}
}

UpdateSleepTime MissileUpdate::update()
{
	Object *obj = getObject();
	GameLogic &logic = obj->logic();
	const Coord3D nowPosition = *obj->getPosition();
	if (m_noTurnDistanceLeft > 0.0f && m_state >= IGNITION)
	{
		const float dx = SimMath::subf32(nowPosition.x, m_previousPosition.x);
		const float dy = SimMath::subf32(nowPosition.y, m_previousPosition.y);
		const float dz = SimMath::subf32(nowPosition.z, m_previousPosition.z);
		m_noTurnDistanceLeft = SimMath::subf32(m_noTurnDistanceLeft, (float)SimMath::length3d(dx, dy, dz));
		m_previousPosition = nowPosition;
	}
	if (nowPosition.z < 0.0f)
	{
		logic.destroyObject(obj);
		return UPDATE_SLEEP_FOREVER;
	}

	const UnsignedInt now = logic.getFrame();
	switch (m_state)
	{
	case PRELAUNCH:
		break;
	case LAUNCH:
		if (now - m_stateTimestamp >= m_data->m_ignitionDelay)
		{
			switchToState(IGNITION);
			// Retail falls through and lights the motor on the ignition frame.
			emitFX(*obj, m_data->m_ignitionFX);
			m_isArmed = true;
			m_fuelExpirationFrame = m_data->m_fuelLifetime ? now + m_data->m_fuelLifetime : 0x7FFFFFFFu;
			switchToState(ATTACK_NOTURN);
		}
		break;
	case IGNITION:
		emitFX(*obj, m_data->m_ignitionFX);
		m_isArmed = true;
		m_fuelExpirationFrame = m_data->m_fuelLifetime ? now + m_data->m_fuelLifetime : 0x7FFFFFFFu;
		switchToState(ATTACK_NOTURN);
		break;
	case ATTACK_NOTURN:
	case ATTACK:
		attackState();
		break;
	case KILL:
		killState();
		break;
	case KILL_SELF:
		if (now - m_stateTimestamp >= 3u)
		{
			if (warhead())
			{
				logic.destroyObject(obj);
			}
			switchToState(DEAD);
		}
		break;
	case DEAD:
		break;
	}
	return BezierProjectileBehavior::update();
}

void MissileUpdate::crc(StateHasher &hasher) const
{
	BezierProjectileBehavior::crc(hasher);
	hasher.addU32(m_launcherID);
	hasher.addU32(m_targetID);
	for (float value : { m_originalTargetPos.x, m_originalTargetPos.y, m_originalTargetPos.z, m_discardedSnapshotPosition.x,
		 m_discardedSnapshotPosition.y, m_discardedSnapshotPosition.z, m_previousPosition.x, m_previousPosition.y, m_previousPosition.z })
	{
		hasher.addFloat(value);
	}
	hasher.addU32(m_stateTimestamp);
	hasher.addU32(m_fuelExpirationFrame);
	hasher.addFloat(m_noTurnDistanceLeft);
	hasher.addU32(m_extraBonusFlags);
	hasher.addI32((int)m_state);
	hasher.addBool(m_isArmed);
	hasher.addBool(m_isTrackingTarget);
	hasher.addBool(m_hasDetonated);
}

// Saves the missile's own IDs, target positions, timing, turn distance, bonus flags and phase after the Bezier projectile snapshot (retail version 1).
void MissileUpdate::xfer(Xfer &x)
{
	XferVersion version{ 1, 1 };
	x.xferVersion(version);
	BezierProjectileBehavior::xfer(x);
	for (Coord3D *position : { &m_originalTargetPos, &m_discardedSnapshotPosition })
	{
		x.xferReal(&position->x);
		x.xferReal(&position->y);
		x.xferReal(&position->z);
	}
	if (x.isLoading())
	{
		m_discardedSnapshotPosition = Coord3D{};
	}
	x.xferUnsignedInt(&m_stateTimestamp);
	x.xferObjectID(&m_launcherID);
	x.xferObjectID(&m_targetID);
	x.xferBool(&m_isArmed);
	x.xferUnsignedInt(&m_fuelExpirationFrame);
	x.xferReal(&m_noTurnDistanceLeft);
	x.xferBool(&m_hasDetonated);
	x.xferBool(&m_isTrackingTarget);
	for (float *value : { &m_previousPosition.x, &m_previousPosition.y, &m_previousPosition.z })
	{
		x.xferReal(value);
	}
	SnapshotXfer::maskWithin(x, m_extraBonusFlags, SnapshotXfer::lowBits(WEAPONBONUS_CONDITION_COUNT), "a missile's extra weapon bonus conditions",
		"the " + std::to_string(WEAPONBONUS_CONDITION_COUNT) + " conditions");
	int phase = (int)m_state;
	x.xferInt(&phase);
	if (phase < (int)PRELAUNCH || phase > (int)KILL_SELF)
	{
		throw XferException("MissileUpdate: invalid saved phase");
	}
	m_state = (State)phase;
	x.xferUnsignedInt(&m_exhaustID);
}
