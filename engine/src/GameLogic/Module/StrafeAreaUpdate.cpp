// OpenBFME. GPL-3.0.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/StrafeAreaUpdate.h"

#include "Common/Thing/ModuleFactory.h"
#include "Common/Xfer.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/Damage.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Module/GiantBirdAIUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SnapshotXfer.h"
#include "Common/StateHash.h"
#include "GameLogic/Weapon.h"

#include <cstddef>
#include <stdexcept>

namespace
{
#define SAU_OFF(f) ((int)offsetof(StrafeAreaUpdateModuleData, f))
// RW 0x00C31968 / BFME2 0x00C1B1F8
const FieldParse kStrafeAreaUpdateFieldParse[] = {
	{ "WeaponName", INI::parseAsciiString, nullptr, SAU_OFF(m_weaponName) },
	{ "StrafeAreaRadius", INI::parseReal, nullptr, SAU_OFF(m_strafeAreaRadius) },
	{ "Sweepfrequency", INI::parseReal, nullptr, SAU_OFF(m_sweepFrequency) },
	{ "SweepAmplitude", INI::parseReal, nullptr, SAU_OFF(m_sweepAmplitude) },
	{ "Slope", INI::parseReal, nullptr, SAU_OFF(m_slope) },
	{ "InitialSweepPhase", INI::parseReal, nullptr, SAU_OFF(m_initialSweepPhase) },
	{ nullptr, nullptr, nullptr, 0 }
};
#undef SAU_OFF

// RW 0x00403175 Coord3D::normalize: length via RW 0x00403111 (x87 PC24 root of float32 sum of squares);
// leaves vector unchanged when length == 0.0f (or NaN).
void normalizeCoord3D(Coord3D &v)
{
	const float len = SimMath::fstpDword(SimMath::sqrtPC24((double)SimMath::sumSquares3(v.x, v.y, v.z)));
	if (len > 0.0f)
	{
		const float inv = SimMath::divf32(1.0f, len);
		v.x = SimMath::mulf32(v.x, inv);
		v.y = SimMath::mulf32(v.y, inv);
		v.z = SimMath::mulf32(v.z, inv);
	}
}
} // namespace

void StrafeAreaUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kStrafeAreaUpdateFieldParse);
}

StrafeAreaUpdate::StrafeAreaUpdate(Thing *thing, const StrafeAreaUpdateModuleData *data)
	: UpdateModule(thing, data)
	, m_data(data)
{
}

// RW 0x007A82AF / BFME2 0x007A4F21
bool StrafeAreaUpdate::startStrafe(const Coord3D &startPos, const Coord3D &targetPos)
{
	Object *obj = getObject();
	if (!obj || !m_data)
	{
		return false;
	}
	GiantBirdAIUpdate *bird = dynamic_cast<GiantBirdAIUpdate *>(obj->getAIUpdateInterface());
	if (!bird)
	{
		return false; // AI vslot 0x188 (aircraft interface) is null
	}
	// RW 0x007A82AF leaves m_fireStartFrame untouched; the state 0 -> 1 transition sets it to logic.getFrame() + 12u.
	m_targetPos = targetPos;
	m_startPos = startPos;
	m_sweepPhase = m_data->m_initialSweepPhase;
	m_state = 0;
	m_exiting = false;

	// RW 0x007A830A .. 0x007A834F: atan2(target.y - start.y, target.x - start.x) via RW 0x00441BF4 -> 0x00441BD2 -> 0x00A3D68C
	const float dx = SimMath::subf32(m_targetPos.x, m_startPos.x);
	const float dy = SimMath::subf32(m_targetPos.y, m_startPos.y);
	obj->setOrientation(SimMath::fstpDword(SimMath::atan2d(dy, dx)));
	bird->aiMoveToPosition(m_targetPos, CMD_FROM_AI); // RW 0x007A8352: push 2; call 0x0066C4CA
	return true;
}

// RW 0x007A8368 .. 0x007A871B / BFME2 0x007A4FDA
UpdateSleepTime StrafeAreaUpdate::update()
{
	Object *obj = getObject();
	if (!obj || !m_data)
	{
		return UPDATE_SLEEP_FOREVER;
	}
	GiantBirdAIUpdate *bird = dynamic_cast<GiantBirdAIUpdate *>(obj->getAIUpdateInterface());
	if (!bird)
	{
		return UPDATE_SLEEP_FOREVER; // RW 0x007A8392
	}
	GameLogic &logic = obj->logic();
	const Coord3D &pos = *obj->getPosition();
	// RW 0x007A839C .. 0x007A83CA: 2D distance from obj to m_targetPos (Coord3D::length RW 0x00403111 with z = 0)
	const float dist = SimMath::fstpDword(
		SimMath::sqrtPC24((double)SimMath::sumSquares3(SimMath::subf32(m_targetPos.x, pos.x), SimMath::subf32(m_targetPos.y, pos.y), 0.0f)));
	static const int kAttacking = CombatNames::modelCondition("ATTACKING"); // Object + 0x110 bit 0x20 (index 37 = 0x25)

	if (m_state == 0)
	{
		// RW 0x007A86A6 .. 0x007A8714: approach at LOCOMOTORSET_SUPERSONIC (6)
		bird->chooseLocomotorSet(LOCOMOTORSET_SUPERSONIC);
		const float preAttackDist = SimMath::addf32(SimMath::mulf32(m_data->m_slope, 2.0f), m_data->m_strafeAreaRadius); // RW 0x00BD889C = 2.0f
		if (!(preAttackDist < dist) && !obj->testModelCondition(kAttacking))
		{
			obj->setModelConditionState(kAttacking, true);
		}
		const float strafeEntryDist = SimMath::addf32(m_data->m_slope, m_data->m_strafeAreaRadius);
		if (!(strafeEntryDist < dist))
		{
			bird->chooseLocomotorSet(LOCOMOTORSET_NORMAL); // push 0
			m_state = 1;
			m_fireStartFrame = logic.getFrame() + 12u; // RW 0x007A870E: add eax, 0xC
		}
	}
	else if (m_state == 1)
	{
		// RW 0x007A8422 .. 0x007A856D: fire WeaponName along a sine wave perpendicular to the flyer's heading
		// (RW 0x007A8436 skips weapon firing quietly when WeaponName is empty or not found in TheWeaponStore).
		const WeaponTemplate *wt = TheWeaponStore && !m_data->m_weaponName.empty() ? TheWeaponStore->findWeaponTemplate(m_data->m_weaponName) : nullptr;
		if (wt && logic.getFrame() >= m_fireStartFrame)
		{
			// RW 0x007A846D: getUnitDirectionVector2D (RW 0x0070B9E0: cos/sin of orientation, z = 0) then Coord3D::normalize (RW 0x00403175)
			const float angle = obj->getOrientation();
			Coord3D dir{ SimMath::cosf32(angle), SimMath::sinf32(angle), 0.0f };
			normalizeCoord3D(dir);
			m_sweepPhase = SimMath::addf32(m_data->m_sweepFrequency, m_sweepPhase);
			// RW 0x007A84B3 .. 0x007A84DF: sin(double m_sweepPhase) * SweepAmplitude (x87 PC24), fstp float
			const float sweep = SimMath::fstpDword(SimMath::pc24MulW(SimMath::sind(m_sweepPhase), (double)m_data->m_sweepAmplitude));
			const float negDirX = SimMath::subf32(0.0f, dir.x);
			Coord3D firePos;
			firePos.x = SimMath::addf32(SimMath::mulf32(sweep, dir.y), SimMath::addf32(pos.x, SimMath::mulf32(m_data->m_slope, dir.x)));
			firePos.y = SimMath::addf32(SimMath::mulf32(negDirX, sweep), SimMath::addf32(pos.y, SimMath::mulf32(m_data->m_slope, dir.y)));
			firePos.z = logic.getGroundHeight(firePos.x, firePos.y); // RW 0x007A8554: TheTerrainLogic vslot 0x18
			ObjectWeapons::createAndFireTempWeapon(wt, obj, firePos); // RW 0x007A8568 -> 0x006CF530
		}
		if (!obj->testModelCondition(kAttacking))
		{
			obj->setModelConditionState(kAttacking, true);
		}
		const float exitStrafeDist = SimMath::subf32(m_data->m_strafeAreaRadius, m_data->m_slope);
		if (m_exiting && dist > exitStrafeDist)
		{
			// RW 0x007A859E .. 0x007A85CD: past exit threshold -> transition to state 2 (exiting)
			m_state = 2;
			bird->chooseLocomotorSet(LOCOMOTORSET_SUPERSONIC);
			if (obj->testModelCondition(kAttacking))
			{
				obj->setModelConditionState(kAttacking, false);
			}
		}
		else
		{
			// RW 0x007A85D2 .. 0x007A86A4: within StrafeAreaRadius * (1/12) (RW 0x00BD88C8 = 0x3DAAAAAB) and idle -> fly to opposite edge
			const float centerRadius = SimMath::mulf32(m_data->m_strafeAreaRadius, 0.0833333358168602f);
			if (centerRadius > dist && bird->isIdle())
			{
				Coord3D delta{
					SimMath::subf32(m_targetPos.x, m_startPos.x),
					SimMath::subf32(m_targetPos.y, m_startPos.y),
					SimMath::subf32(m_targetPos.z, m_startPos.z)
				};
				normalizeCoord3D(delta);
				const Coord3D farPos{
					SimMath::addf32(m_targetPos.x, SimMath::mulf32(delta.x, 500.0f)), // RW 0x00BDD97C = 500.0f
					SimMath::addf32(m_targetPos.y, SimMath::mulf32(delta.y, 500.0f)),
					SimMath::addf32(m_targetPos.z, SimMath::mulf32(delta.z, 500.0f))
				};
				Coord3D exitEdge = farPos;
				const TerrainLogic *terrain = logic.terrain();
				if (!terrain || !terrain->findClosestEdgePoint((size_t)logic.activeBoundary(), farPos, exitEdge))
				{
					logic.reportError("StrafeAreaUpdate RW 0x007A868F: no active map boundary or non-finite target for exit edge point");
					exitEdge = farPos;
				}
				bird->aiMoveToPosition(exitEdge, CMD_FROM_AI);
				m_exiting = true;
			}
		}
	}
	else if (m_state == 2)
	{
		// RW 0x007A83E3 .. 0x007A841D: once beyond StrafeAreaRadius and idle at edge, fade out (DAMAGE_UNRESISTABLE, DEATH_FADED)
		if (dist > m_data->m_strafeAreaRadius && bird->isIdle() && !obj->isEffectivelyDead())
		{
			obj->kill(DAMAGE_UNRESISTABLE, DEATH_FADED); // RW 0x007A8412: push 0x16; push 8; call 0x00698EC3
		}
	}
	return UPDATE_SLEEP_NONE;
}

// Saves UpdateModule state + m_targetPos, m_startPos, m_sweepPhase, m_state, m_exiting, m_fireStartFrame (RW 0x007A814E;
// version 2 is the native layout, version 1 is the pre-port UnportedUpdateModule shell which resets state to defaults).
void StrafeAreaUpdate::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		xferUpdateModule(x);
		std::uint32_t legacyCalls = 0; // UnportedUpdateModule::m_calls
		x.xferUnsignedInt(&legacyCalls);
		m_targetPos = { 0.0f, 0.0f, 0.0f };
		m_startPos = { 0.0f, 0.0f, 0.0f };
		m_sweepPhase = 0.0f;
		m_state = 0;
		m_exiting = false;
		m_fireStartFrame = 0;
		return;
	}
	xferUpdateModule(x);
	x.xferReal(&m_targetPos.x);
	x.xferReal(&m_targetPos.y);
	x.xferReal(&m_targetPos.z);
	x.xferReal(&m_startPos.x);
	x.xferReal(&m_startPos.y);
	x.xferReal(&m_startPos.z);
	x.xferReal(&m_sweepPhase);
	std::int32_t state = m_state;
	x.xferInt(&state);
	SnapshotXfer::checkRange(state, 0, 2, "StrafeAreaUpdate m_state");
	m_state = state;
	x.xferBool(&m_exiting);
	x.xferUnsignedInt(&m_fireStartFrame);
}

void StrafeAreaUpdate::crc(StateHasher &h) const
{
	h.addFloat(m_targetPos.x);
	h.addFloat(m_targetPos.y);
	h.addFloat(m_targetPos.z);
	h.addFloat(m_startPos.x);
	h.addFloat(m_startPos.y);
	h.addFloat(m_startPos.z);
	h.addFloat(m_sweepPhase);
	h.addI32(m_state);
	h.addBool(m_exiting);
	h.addU32(m_fireStartFrame);
	UpdateModule::crc(h);
}

StrafeAreaUpdate *StrafeAreaUpdate::findOn(Object &obj)
{
	for (const std::unique_ptr<BehaviorModule> &m : obj.modules())
	{
		if (auto *s = dynamic_cast<StrafeAreaUpdate *>(m.get()))
		{
			return s;
		}
	}
	return nullptr;
}

// RW 0x00659666 / BFME2 0x00659934
void StrafeAreaUpdate::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<StrafeAreaUpdateModuleData>("StrafeAreaUpdate", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc(
		"StrafeAreaUpdate",
		MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const StrafeAreaUpdateModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("StrafeAreaUpdate: the module data is not typed");
			}
			return std::make_unique<StrafeAreaUpdate>(thing, typed);
		});
}
