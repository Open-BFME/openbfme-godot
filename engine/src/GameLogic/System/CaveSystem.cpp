// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (CaveSystem.cpp).
// See GameLogic/System/CaveSystem.h for the target facts.

#include "GameLogic/System/CaveSystem.h"

#include "Common/StateHash.h"
#include "GameLogic/Object/Contain/TunnelContainRuntime.h"
#include "GameLogic/SnapshotXfer.h"

#include <string>
#include <utility>

CaveSystem::CaveSystem() = default;
CaveSystem::~CaveSystem() = default;

void CaveSystem::reset()
{
	m_trackers.clear();
}

bool CaveSystem::canSwitchIndexToIndex(unsigned oldIndex, unsigned newIndex) const
{
	for (const unsigned index : { oldIndex, newIndex })
	{
		const TunnelTracker *tracker = trackerForCaveIndex(index);
		if (tracker && tracker->containCount() > 0)
		{
			return false;
		}
	}
	return true;
}

TunnelTracker *CaveSystem::trackerForCaveIndex(unsigned index) const
{
	return index < m_trackers.size() ? m_trackers[index].get() : nullptr;
}

bool CaveSystem::registerNewCave(unsigned index)
{
	if (index > kMaxIndex)
	{
		return false;
	}
	if (index >= m_trackers.size())
	{
		m_trackers.resize((size_t)index + 1);
	}
	if (!m_trackers[index])
	{
		m_trackers[index] = std::make_unique<TunnelTracker>();
	}
	return true;
}

void CaveSystem::forget(const Object &obj)
{
	for (const std::unique_ptr<TunnelTracker> &tracker : m_trackers)
	{
		if (tracker)
		{
			tracker->riders().remove(const_cast<Object *>(&obj));
		}
	}
}

void CaveSystem::crc(StateHasher &h) const
{
	h.addU32((std::uint32_t)m_trackers.size());
	for (const std::unique_ptr<TunnelTracker> &tracker : m_trackers)
	{
		h.addBool(tracker != nullptr);
		if (tracker)
		{
			tracker->crc(h);
		}
	}
}

// retail's shape (version, a 16 bit count, the trackers) with a byte per entry for the indices no cave uses: retail reads those null entries
void CaveSystem::xfer(Xfer &x, GameLogic &logic)
{
	SnapshotXfer::version(x, 1, 1);
	std::uint16_t count = x.isLoading() ? 0 : (std::uint16_t)m_trackers.size();
	x.xferUnsignedShort(&count);
	if (x.isLoading())
	{
		x.checkLoadedCount(count, 1, sizeof(std::unique_ptr<TunnelTracker>) + sizeof(TunnelTracker));
		m_trackers.clear();
		m_trackers.resize(count);
	}
	for (std::unique_ptr<TunnelTracker> &tracker : m_trackers)
	{
		bool present = !x.isLoading() && tracker != nullptr;
		x.xferBool(&present);
		if (!present)
		{
			continue;
		}
		if (x.isLoading())
		{
			tracker = std::make_unique<TunnelTracker>();
		}
		tracker->xfer(x, logic);
	}
}
