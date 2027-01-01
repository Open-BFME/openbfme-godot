// OpenBFME. GPL-3.0.
// BFME2 action and lifecycle: 0x004A14A6, 0x004A159E, 0x004A1610, 0x004A1659, 0x004A17C1.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/MonsterDockUpdate.h"

#include "Common/INI.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Xfer.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Damage.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectFilterMatch.h"

#include <cstddef>
#include <initializer_list>
#include <memory>
#include <stdexcept>

namespace
{
const FieldParse kMonsterDockFields[] = { { "DockableObjectFilter", ParseObjectFilter, nullptr, (int)offsetof(MonsterDockUpdateModuleData, m_dockableObjectFilter) },
	{ "DockedAnimationTime", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(MonsterDockUpdateModuleData, m_dockedAnimationTime) },
	{ nullptr, nullptr, nullptr, 0 } };

void setModelCondition(Object &obj, const char *name, bool on)
{
	obj.setModelConditionState(CombatNames::modelCondition(name), on);
}
} // namespace

void MonsterDockUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	DockUpdateModuleData::buildFieldParse(p);
	p.add(kMonsterDockFields);
}

void MonsterDockUpdate::registerClass(ModuleFactory &modules)
{
	static const char kName[] = "MonsterDockUpdate";
	modules.bindTypedData<MonsterDockUpdateModuleData>(kName, MODULETYPE_BEHAVIOR);
	modules.bindModuleProc(kName, MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const MonsterDockUpdateModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("MonsterDockUpdate: the module data is not typed");
			}
			return std::make_unique<MonsterDockUpdate>(thing, typed);
		});
}

MonsterDockUpdate::MonsterDockUpdate(Thing *thing, const MonsterDockUpdateModuleData *data)
	: DockUpdate(thing, data)
	, m_data(data)
{
	if (Object *obj = getObject())
	{
		obj->logic().noteStop("[S-7790] MonsterDockUpdate: retail selection clearing and the client drawable shadow toggle during dock entry and exit (BFME2 0x004A159E / 0x004A1610 / 0x004A17C1) are not represented in the simulation module");
	}
}

bool MonsterDockUpdate::isClearToApproach(const Object &docker) const
{
	return !m_dockedAnimationStarted && ObjectFilterMatch::allows(getObject()->logic(), m_data->m_dockableObjectFilter, docker,
		getObject()->getControllingPlayer()) && DockUpdate::isClearToApproach(docker);
}

void MonsterDockUpdate::onApproachReached(Object &docker)
{
	DockUpdate::onApproachReached(docker);
	const int unselectable = CombatNames::status("UNSELECTABLE");
	const int unattackable = CombatNames::status("UNATTACKABLE");
	getObject()->setStatus((unsigned)unselectable, true);
	getObject()->setStatus((unsigned)unattackable, true);
	docker.setStatus((unsigned)unselectable, true);
	docker.setStatus((unsigned)unattackable, true);
	setModelCondition(*getObject(), "DOCKING_PRE_DOCK", true);
}

void MonsterDockUpdate::onEnterReached(Object &docker)
{
	getObject()->setDisabled(DISABLED_HELD, (UnsignedInt)UPDATE_SLEEP_FOREVER);
	DockUpdate::onEnterReached(docker);
}

void MonsterDockUpdate::onDockReached(Object &docker)
{
	setModelCondition(docker, "DOCKING_PRE_DOCK", true);
}

bool MonsterDockUpdate::action(Object &docker, Object *)
{
	if (!m_dockedAnimationStarted)
	{
		m_dockedAnimationStarted = true;
		m_dockedAnimationEndFrame = getObject()->logic().getFrame() + m_data->m_dockedAnimationTime;
		setModelCondition(*getObject(), "DOCKING_PRE_DOCK", false);
		setModelCondition(*getObject(), "DOCKING_BEGINNING", false);
		setModelCondition(*getObject(), "DOCKING_ACTIVE", true);
		setModelCondition(docker, "DOCKING_PRE_DOCK", false);
		setModelCondition(docker, "DOCKING_BEGINNING", false);
		setModelCondition(docker, "DOCKING_ACTIVE", true);
		return true;
	}

	if (getObject()->logic().getFrame() >= m_dockedAnimationEndFrame)
	{
		Coord3D position{};
		getExitPosition(docker, &position);
		position.z = getObject()->logic().getLayerHeightForDestination(position.x, position.y, position.z);
		docker.setPosition(&position);
		for (const char *condition : { "DOCKING", "DOCKING_BEGINNING", "DOCKING_ACTIVE", "DOCKING_ENDING" })
		{
			setModelCondition(docker, condition, false);
		}
		docker.setDrawableHidden(false);
		return false;
	}

	return true;
}

void MonsterDockUpdate::onExitReached(Object &docker)
{
	DockUpdate::cancelDock(docker);
	Coord3D ignored{};
	getExitPosition(docker, &ignored);
	const int unselectable = CombatNames::status("UNSELECTABLE");
	const int unattackable = CombatNames::status("UNATTACKABLE");
	getObject()->setStatus((unsigned)unselectable, false);
	getObject()->clearDisabled(DISABLED_HELD);
	docker.setStatus((unsigned)unselectable, false);
	docker.setStatus((unsigned)unattackable, false);
	getObject()->kill(DAMAGE_UNRESISTABLE, DEATH_LASERED);
}

void MonsterDockUpdate::crc(StateHasher &hasher) const
{
	DockUpdate::crc(hasher);
	hasher.addBool(m_isDockOpen);
	hasher.addBool(m_dockedAnimationStarted);
	hasher.addU32(m_dockedAnimationEndFrame);
}

// Saves the dock queue, the open flag, the animation end frame and the animation-started flag (retail version 1).
void MonsterDockUpdate::xfer(Xfer &x)
{
	xferDockUpdate(x);
	x.xferBool(&m_isDockOpen);
	x.xferUnsignedInt(&m_dockedAnimationEndFrame);
	x.xferBool(&m_dockedAnimationStarted);
	XferVersion version{ 1, 1 };
	x.xferVersion(version);
}

std::string MonsterDockUpdate::stopLine()
{
	return "[S-7790] MonsterDockUpdate: retail selection clearing and the client drawable shadow toggle during dock entry and exit (BFME2 0x004A159E / 0x004A1610 / 0x004A17C1) are not represented in the simulation module";
}
