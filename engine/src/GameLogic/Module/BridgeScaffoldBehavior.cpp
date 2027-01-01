// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (BridgeScaffoldBehavior.cpp).
// See GameLogic/Module/BridgeScaffoldBehavior.h for the target facts.

#include "GameLogic/Module/BridgeScaffoldBehavior.h"

#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SnapshotXfer.h"

#include <memory>

namespace
{
Coord3D minus(const Coord3D &a, const Coord3D &b)
{
	return Coord3D{ SimMath::subf32(a.x, b.x), SimMath::subf32(a.y, b.y), SimMath::subf32(a.z, b.z) };
}

double lengthOf(const Coord3D &v)
{
	return SimMath::length3d(v.x, v.y, v.z); // RW 0x403111
}

// RW 0x403175: nothing for the zero vector, else three products with the reciprocal of the stored length
Coord3D normalized(Coord3D v)
{
	const float len = (float)lengthOf(v);
	if (len != 0.0f)
	{
		const float inv = SimMath::divf32(1.0f, len);
		v.x = SimMath::mulf32(v.x, inv);
		v.y = SimMath::mulf32(v.y, inv);
		v.z = SimMath::mulf32(v.z, inv);
	}
	return v;
}

void addCoord(StateHasher &h, const Coord3D &c)
{
	h.addFloat(c.x);
	h.addFloat(c.y);
	h.addFloat(c.z);
}
} // namespace

BridgeScaffoldBehavior *BridgeScaffoldBehavior::of(const Object *obj)
{
	if (obj)
	{
		for (const auto &m : obj->modules())
		{
			if (auto *scaffold = dynamic_cast<BridgeScaffoldBehavior *>(m.get()))
			{
				return scaffold;
			}
		}
	}
	return nullptr;
}

void BridgeScaffoldBehavior::setPositions(const Coord3D &createPos, const Coord3D &riseToPos, const Coord3D &buildPos)
{
	m_createPos = createPos;
	m_riseToPos = riseToPos;
	m_buildPos = buildPos;
}

void BridgeScaffoldBehavior::setMotion(ScaffoldTargetMotion motion)
{
	m_targetMotion = motion;
	switch (motion)
	{
	case STM_RISE:
	case STM_TEAR_DOWN_ACROSS:
		m_targetPos = m_riseToPos;
		break;
	case STM_BUILD_ACROSS:
		m_targetPos = m_buildPos;
		break;
	case STM_SINK:
		m_targetPos = m_createPos;
		break;
	default:
		break; // STILL keeps the last target
	}
}

void BridgeScaffoldBehavior::reverseMotion()
{
	switch (m_targetMotion)
	{
	case STM_STILL:
	case STM_BUILD_ACROSS:
		setMotion(STM_TEAR_DOWN_ACROSS);
		break;
	case STM_RISE:
		setMotion(STM_SINK);
		break;
	case STM_TEAR_DOWN_ACROSS:
		setMotion(STM_BUILD_ACROSS);
		break;
	case STM_SINK:
		setMotion(STM_RISE);
		break;
	}
}

UpdateSleepTime BridgeScaffoldBehavior::update()
{
	const Coord3D *start = nullptr;
	const Coord3D *end = nullptr;
	float topSpeed = 0.0f;
	switch (m_targetMotion)
	{
	case STM_RISE:
		start = &m_createPos;
		end = &m_riseToPos;
		topSpeed = m_verticalSpeed;
		break;
	case STM_BUILD_ACROSS:
		start = &m_riseToPos;
		end = &m_buildPos;
		topSpeed = m_lateralSpeed;
		break;
	case STM_TEAR_DOWN_ACROSS:
		start = &m_buildPos;
		end = &m_riseToPos;
		topSpeed = m_lateralSpeed;
		break;
	case STM_SINK:
		start = &m_riseToPos;
		end = &m_createPos;
		topSpeed = m_verticalSpeed;
		break;
	default:
		return UPDATE_SLEEP_NONE; // RW 0x85B498
	}

	Object *us = getObject();
	const Coord3D pos = *us->getPosition();
	const Coord3D toTarget = minus(m_targetPos, pos);
	const Coord3D dir = normalized(toTarget);

	// full speed until the last quarter of the way, then slower with the distance left, never under 8% of it (RW 0x85B561 .. 0x85B5DE)
	const float slowDist = SimMath::fstpDword(SimMath::pc24MulW(lengthOf(minus(*end, *start)), 0.25));
	const float minSpeed = SimMath::mulf32(topSpeed, 0.08f);
	float speed = SimMath::fstpDword(SimMath::pc24MulW(SimMath::pc24DivW(lengthOf(minus(*end, pos)), (double)slowDist), (double)topSpeed));
	if (minSpeed > speed)
	{
		speed = minSpeed;
	}
	if (speed > topSpeed)
	{
		speed = topSpeed;
	}
	if (0.001f > speed)
	{
		speed = 0.001f;
	}

	Coord3D newPos{ SimMath::addf32(SimMath::mulf32(dir.x, speed), pos.x), SimMath::addf32(SimMath::mulf32(dir.y, speed), pos.y),
		SimMath::addf32(SimMath::mulf32(dir.z, speed), pos.z) };

	// at the target or past it when the way left no longer points the way it did (RW 0x85B649: the sum z, y, x)
	const Coord3D left = minus(m_targetPos, newPos);
	const float dot = SimMath::addf32(SimMath::addf32(SimMath::mulf32(left.z, toTarget.z), SimMath::mulf32(left.y, toTarget.y)),
		SimMath::mulf32(left.x, toTarget.x));
	if (dot <= 0.0f)
	{
		newPos = m_targetPos;
		switch (m_targetMotion)
		{
		case STM_RISE:
			setMotion(STM_BUILD_ACROSS);
			break;
		case STM_BUILD_ACROSS:
			setMotion(STM_STILL);
			break;
		case STM_TEAR_DOWN_ACROSS:
			setMotion(STM_SINK);
			break;
		default: // SINK
			us->logic().destroyObject(us);
			break;
		}
	}
	us->setPosition(&newPos);
	return UPDATE_SLEEP_NONE;
}

void BridgeScaffoldBehavior::crc(StateHasher &hasher) const
{
	UpdateModule::crc(hasher);
	hasher.addU32((std::uint32_t)m_targetMotion);
	addCoord(hasher, m_createPos);
	addCoord(hasher, m_riseToPos);
	addCoord(hasher, m_buildPos);
	hasher.addFloat(m_lateralSpeed);
	hasher.addFloat(m_verticalSpeed);
	addCoord(hasher, m_targetPos);
}

// RW 0x85B6A5 (BFME2 0x858638), OpenBFME native framing (S-4190): the UpdateModule's part, the motion, the three positions, the two speeds, the target
void BridgeScaffoldBehavior::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	xferUpdateModule(x);
	SnapshotXfer::enumIn(x, m_targetMotion, STM_STILL, STM_SINK, "BridgeScaffoldBehavior motion");
	SnapshotXfer::coord3D(x, m_createPos);
	SnapshotXfer::coord3D(x, m_riseToPos);
	SnapshotXfer::coord3D(x, m_buildPos);
	x.xferReal(&m_lateralSpeed);
	x.xferReal(&m_verticalSpeed);
	SnapshotXfer::coord3D(x, m_targetPos);
}

void BridgeScaffoldBehavior::registerClass(ModuleFactory &factory)
{
	factory.bindModuleProc("BridgeScaffoldBehavior", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			return std::make_unique<BridgeScaffoldBehavior>(thing, data);
		});
}
