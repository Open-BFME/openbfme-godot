// OpenBFME. GPL-3.0.
// See GameClient/TerrainResourceClientBehavior.h for the target facts. Client presentation: no simulation state.

#include "GameClient/TerrainResourceClientBehavior.h"

#include "Common/INI.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameClient/Drawable.h"
#include "GameClient/DrawableManager.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Object/Object.h"

#include <algorithm>
#include <memory>
#include <stdexcept>

void TerrainResourceClientBehaviorModuleData::buildFieldParse(MultiIniFieldParse &) {} // no field table

TerrainResourceClientBehavior::TerrainResourceClientBehavior(Thing *thing, const TerrainResourceClientBehaviorModuleData *data)
	: DrawableModule(thing, data)
	, m_users(getDrawable() ? getDrawable()->drawServices().resourceClaimUsers : nullptr)
{
}

TerrainResourceClientBehavior::~TerrainResourceClientBehavior()
{
	removeSelectionFeedback();
}

void TerrainResourceClientBehavior::createSelectionFeedback()
{
	if (!m_shown && m_users)
	{
		m_shown = true;
		m_users->add(this);
	}
}

void TerrainResourceClientBehavior::removeSelectionFeedback()
{
	if (m_shown)
	{
		m_shown = false;
		m_users->remove(this);
	}
}

void TerrainResourceClientBehavior::selectionChanged(const DrawableManager &drawables, const Object *object, const Player *local, bool selected)
{
	if (!object || !local || object->getControllingPlayer() != local)
	{
		return; // RW 0x68B749
	}
	if (ContainModuleInterface *contain = object->getContain(); contain && contain->getHordeContainInterface())
	{
		return; // RW 0x68C866: the horde's own feedback
	}
	if (Drawable *d = drawables.findByObject(object->getID()))
	{
		selected ? d->createSelectionFeedback() : d->removeSelectionFeedback();
	}
}

void TerrainResourceClientBehavior::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<TerrainResourceClientBehaviorModuleData>("TerrainResourceClientBehavior", MODULETYPE_CLIENT_BEHAVIOR);
	modules.bindModuleProc("TerrainResourceClientBehavior", MODULETYPE_CLIENT_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const TerrainResourceClientBehaviorModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("TerrainResourceClientBehavior: the module data is not typed");
			}
			return std::make_unique<TerrainResourceClientBehavior>(thing, typed);
		});
}

void TerrainResourceClaimUsers::add(TerrainResourceClientBehavior *m)
{
	m_shown.push_back(m);
	if (m_shown.size() == 1 && m_changed)
	{
		m_changed(true);
	}
}

void TerrainResourceClaimUsers::remove(TerrainResourceClientBehavior *m)
{
	m_shown.erase(std::remove(m_shown.begin(), m_shown.end(), m), m_shown.end());
	if (m_shown.empty() && m_changed)
	{
		m_changed(false);
	}
}

bool TerrainResourceClaimUsers::shows(ObjectID object) const
{
	return std::any_of(m_shown.begin(), m_shown.end(), [object](TerrainResourceClientBehavior *m) { return m->getDrawable()->getObjectID() == object; });
}

void TerrainResourceClaimUsers::releaseWhere(const std::function<bool(ObjectID)> &gone)
{
	const std::vector<TerrainResourceClientBehavior *> shown = m_shown; // a release takes its module off the list
	for (TerrainResourceClientBehavior *m : shown)
	{
		if (gone(m->getDrawable()->getObjectID()))
		{
			m->getDrawable()->removeSelectionFeedback();
		}
	}
}
