// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (CaveContain.cpp).
// See GameLogic/Object/Contain/CaveContain.h for the target facts.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Object/Contain/CaveContain.h"

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/TransportContainBehavior.h" // DieMuxContainFieldParse
#include "GameLogic/Object/Contain/TunnelContainRuntime.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SnapshotXfer.h"
#include "GameLogic/System/CaveSystem.h"

#include <algorithm>
#include <cstddef>
#include <list>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
const FieldParse kCaveContainParse[] = { // RW 0xC04E28 (BFME2 0xBEEAC8)
	{ "CaveIndex", INI::parseInt, nullptr, 0 },
	{ nullptr, nullptr, nullptr, 0 }
};
constexpr unsigned kDisabledHeld = 3;
} // namespace

void CaveContainModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	OpenContainModuleData::buildFieldParse(p, (unsigned)offsetof(CaveContainModuleData, m_open));
	p.add(DieMuxContainFieldParse(), (unsigned)offsetof(CaveContainModuleData, m_dieMux));
	p.add(kCaveContainParse, (unsigned)offsetof(CaveContainModuleData, m_caveIndex));
}

CaveContain::CaveContain(Thing *thing, const CaveContainModuleData *data)
	: OpenContain(thing, data, data->m_open, data->m_dieMux)
	, m_data(data)
{
}

CaveContain *CaveContain::of(const Object &obj)
{
	for (const std::unique_ptr<BehaviorModule> &m : obj.modules())
	{
		if (CaveContain *cave = dynamic_cast<CaveContain *>(m.get()))
		{
			return cave;
		}
	}
	return nullptr;
}

TunnelTracker *CaveContain::tracker() const
{
	return getObject()->logic().caves().trackerForCaveIndex((unsigned)m_caveIndex);
}

Team *CaveContain::originalTeam() const
{
	return m_originalTeamID != TEAM_ID_INVALID ? getObject()->logic().players().teams().findTeamByID(m_originalTeamID) : nullptr;
}

TeamID CaveContain::liveOriginalTeamID() const
{
	return originalTeam() ? m_originalTeamID : (TeamID)TEAM_ID_INVALID;
}

void CaveContain::onCreate()
{
	m_caveIndex = m_data->m_caveIndex;
}

void CaveContain::joinNetwork()
{
	Object *self = getObject();
	if (!self->logic().caves().registerNewCave((unsigned)m_caveIndex))
	{
		self->logic().reportError("CaveContain of " + self->getTemplate()->getName() + ": the cave index " + std::to_string(m_caveIndex) + " is not 0 .. " +
			std::to_string(CaveSystem::kMaxIndex) + ": the cave has no network (retail runs out of memory)");
		return;
	}
	tracker()->onTunnelCreated(*self);
}

void CaveContain::onBuildComplete()
{
	if (!m_needToRunOnBuildComplete)
	{
		return;
	}
	m_needToRunOnBuildComplete = false;
	joinNetwork();
}

void CaveContain::tryToSetCaveIndex(int newIndex)
{
	Object *self = getObject();
	CaveSystem &caves = self->logic().caves();
	if ((unsigned)newIndex > CaveSystem::kMaxIndex)
	{
		self->logic().reportError("CaveContain of " + self->getTemplate()->getName() + ": the cave index " + std::to_string(newIndex) + " is not 0 .. " +
			std::to_string(CaveSystem::kMaxIndex) + ": keeping cave index " + std::to_string(m_caveIndex));
		return;
	}
	if (!caves.canSwitchIndexToIndex((unsigned)m_caveIndex, (unsigned)newIndex))
	{
		return;
	}
	if (TunnelTracker *old = tracker())
	{
		const std::list<ObjectID> &ids = old->tunnelIds();
		if (std::find(ids.begin(), ids.end(), self->getID()) != ids.end())
		{
			old->onTunnelDestroyed(*self, self->logic());
		}
	}
	m_caveIndex = newIndex;
	m_needToRunOnBuildComplete = false;
	joinNetwork();
}

const ContainModuleInterface::ContainedItemsList *CaveContain::getContainedItemsList() const
{
	const TunnelTracker *t = tracker();
	return t ? &t->riders() : &m_contained;
}

unsigned CaveContain::getContainCount() const
{
	const TunnelTracker *t = tracker();
	return t ? (unsigned)t->containCount() : 0u;
}

int CaveContain::getContainMax() const
{
	return TunnelTracker::containMax(getObject()->logic());
}

bool CaveContain::isValidContainerFor(const Object &obj, bool checkCapacity, bool) const
{
	const TunnelTracker *t = tracker();
	return t && t->isValidContainerFor(&obj, checkCapacity, getObject()->logic());
}

bool CaveContain::addToContain(Object *obj)
{
	if (!tracker())
	{
		return false;
	}
	return OpenContain::addToContain(obj);
}

void CaveContain::addToContainList(Object *obj)
{
	if (TunnelTracker *t = tracker())
	{
		t->addToContainList(obj);
	}
}

bool CaveContain::isEntryListed(const Object &obj) const
{
	const TunnelTracker *t = tracker();
	return t && t->isInContainer(&obj);
}

void CaveContain::onContaining(Object *obj, bool wasSelected)
{
	if (!isEntryListed(*obj))
	{
		return;
	}
	OpenContain::onContaining(obj, wasSelected);
	obj->setDisabled(kDisabledHeld, (UnsignedInt)UPDATE_SLEEP_FOREVER); // RW 0x8695CF
	recalcNetworkOwner();
}

void CaveContain::recalcNetworkOwner()
{
	Object *self = getObject();
	if (!originalTeam())
	{
		m_originalTeamID = self->getTeam() ? self->getTeam()->getID() : (TeamID)TEAM_ID_INVALID;
	}
	if (!self->getTeam())
	{
		m_originalTeamID = TEAM_ID_INVALID; // the game is being torn down
	}
	const unsigned count = getContainCount();
	if (count == 1)
	{
		if (Player *p = getContainedItemsList()->front()->getControllingPlayer())
		{
			changeTeamOnAllConnectedCaves(p->getDefaultTeam(), true);
		}
	}
	else if (count == 0)
	{
		changeTeamOnAllConnectedCaves(originalTeam(), false);
	}
}

void CaveContain::changeTeamOnAllConnectedCaves(Team *newTeam, bool noteOriginals)
{
	const TunnelTracker *t = tracker();
	if (!t)
	{
		return;
	}
	GameLogic &logic = getObject()->logic();
	const std::list<ObjectID> caves = t->tunnelIds();
	for (const ObjectID id : caves)
	{
		Object *cave = logic.findObjectByID(id);
		CaveContain *module = cave ? of(*cave) : nullptr;
		if (!module)
		{
			continue;
		}
		module->m_originalTeamID = noteOriginals && cave->getTeam() ? cave->getTeam()->getID() : (TeamID)TEAM_ID_INVALID;
		cave->setCapturedTeam(newTeam); // RW 0x8699AA: RW 0x6996DC(team, 0)
	}
}

void CaveContain::removeFromContain(Object *obj)
{
	TunnelTracker *t = tracker();
	if (!obj || !t || !t->isInContainer(obj))
	{
		return;
	}
	t->removeFromContain(obj); // before onRemoving, which acts on the count reaching 0
	onRemoving(obj);
	objectOnRemovedFrom(obj);
	++openStatsMutable().left;
}

void CaveContain::onRemoving(Object *obj)
{
	OpenContain::onRemoving(obj);
	obj->clearDisabled(kDisabledHeld);
	if (!obj->isInWorld() && !obj->isDestroyed())
	{
		obj->logic().friend_containEnterWorld(*obj); // RW 0x68E31F
	}
	obj->setPosition(getObject()->getPosition());
	obj->setDrawableHidden(false);
	if (getContainCount() == 0)
	{
		if (obj->getTeam())
		{
			changeTeamOnAllConnectedCaves(originalTeam(), false);
			m_originalTeamID = TEAM_ID_INVALID;
		}
		static const int garrisoned = CombatNames::modelCondition("GARRISONED"); // RW 0x869A42: + 0x10D bit 2
		if (obj->testModelCondition(garrisoned))
		{
			obj->setModelConditionState(garrisoned, false);
		}
	}
}

void CaveContain::removeAllContained()
{
	const TunnelTracker *t = tracker();
	if (!t)
	{
		return;
	}
	const std::vector<Object *> riders(t->riders().begin(), t->riders().end());
	for (Object *r : riders)
	{
		removeFromContain(r);
	}
}

void CaveContain::leaveNetwork()
{
	Object *self = getObject();
	TunnelTracker *t = tracker();
	if (!t)
	{
		return;
	}
	const std::list<ObjectID> &ids = t->tunnelIds();
	if (std::find(ids.begin(), ids.end(), self->getID()) == ids.end())
	{
		return;
	}
	if (!t->onTunnelDestroyed(*self, self->logic()) && !t->tunnelIds().empty())
	{
		// RW 0x8FA512 .. 0x8FA558: the occupants that entered by this cave count as entered by the first cave left (Object::onContainedBy RW 0x6901AE)
		Object *first = self->logic().findObjectByID(t->tunnelIds().front());
		if (CaveContain *valid = first ? of(*first) : nullptr)
		{
			const std::vector<Object *> riders(t->riders().begin(), t->riders().end());
			for (Object *r : riders)
			{
				if (r->getContainedBy() == self)
				{
					valid->objectOnContainedBy(r);
				}
			}
			return;
		}
	}
	// Last cave (or no remaining live cave): occupants stay in the network, without pointing at a cave no longer listed
	for (Object *r : t->riders())
	{
		if (r->getContainedBy() == self)
		{
			r->friend_setContainedBy(nullptr);
		}
	}
}

void CaveContain::onDie(const DieModuleInterface::Event &event)
{
	Object *self = getObject();
	if (!dieMux().isDieApplicable(*self, event) || self->isUnderConstruction())
	{
		return;
	}
	leaveNetwork();
}

void CaveContain::onDelete()
{
	OpenContain::onDelete(); // RW 0x86708F: this module's own list, always empty
	leaveNetwork();          // also unregister a cave removed without dying (NAMED_DELETE / TEAM_DELETE -> destroyObject)
	// the port's part (see GameLogic/System/CaveSystem.h): an occupant must not point at the freed cave
	if (const TunnelTracker *t = tracker())
	{
		for (Object *r : t->riders())
		{
			if (r->getContainedBy() == getObject())
			{
				r->friend_setContainedBy(nullptr);
			}
		}
	}
}

void CaveContain::crc(StateHasher &h) const
{
	OpenContain::crc(h);
	h.addBool(m_needToRunOnBuildComplete);
	h.addI32(m_caveIndex);
	h.addU32(liveOriginalTeamID());
}

// OpenBFME native (S-4190), in retail's order: OpenContain's, version, the flag, the index, the original team
void CaveContain::xfer(Xfer &x)
{
	OpenContain::xfer(x);
	SnapshotXfer::version(x, 1, 1);
	x.xferBool(&m_needToRunOnBuildComplete);
	x.xferInt(&m_caveIndex);
	TeamID team = x.isLoading() ? (TeamID)TEAM_ID_INVALID : liveOriginalTeamID();
	x.xferUnsignedInt(&team);
	if (x.isLoading() && team != TEAM_ID_INVALID && !getObject()->logic().players().teams().findTeamByID(team))
	{
		throw XferException("the snapshot's cave " + std::to_string(getObject()->getID()) + " had team " + std::to_string(team) + ", which this game lacks");
	}
	m_originalTeamID = team;
}

void CaveContain::registerClass(ModuleFactory &factory)
{
	factory.bindTypedData<CaveContainModuleData>("CaveContain", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("CaveContain", MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
		const auto *typed = dynamic_cast<const CaveContainModuleData *>(data);
		if (!typed)
		{
			throw std::logic_error("CaveContain: the module data is not typed");
		}
		return std::make_unique<CaveContain>(thing, typed);
	});
}
