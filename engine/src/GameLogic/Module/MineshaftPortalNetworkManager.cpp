// OpenBFME. GPL-3.0.
// See GameLogic/Module/MineshaftPortalNetworkManager.h for the target facts.

#include "GameLogic/Module/MineshaftPortalNetworkManager.h"

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/StateHash.h"
#include "Common/Xfer.h"
#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SnapshotXfer.h"

#include <algorithm>
#include <set>
#include <string>

namespace
{
const char *const kStopCapturedMineshaft =
	"[S-7781] a mineshaft was destroyed after it changed its owner: its waypoint left the first owner's network (the original game reads the deleted waypoint)";

bool inPathfinder(const Pathfinder &pf, int id)
{
	const PathfindWaypoint *w = pf.findWaypoint(id);
	return w && Pathfinder::isPortalWaypoint(*w); // RW 0x6E82FD
}
} // namespace

Pathfinder *MineshaftPortalNetworkManager::pathfinder() const
{
	AIWorld *world = m_logic.aiWorld();
	return world ? &world->pathfinder() : nullptr;
}

void MineshaftPortalNetworkManager::addPortal(int waypoint, const Player &player)
{
	Network &network = m_networks[player.getPlayerIndex()];
	network.portals.push_back(waypoint);
	network.dirty = true;
}

void MineshaftPortalNetworkManager::removePortal(int waypoint, const Player *player)
{
	auto holds = [&](const Network &n) { return std::find(n.portals.begin(), n.portals.end(), waypoint) != n.portals.end(); };
	auto it = player ? m_networks.find(player->getPlayerIndex()) : m_networks.end();
	if (it == m_networks.end() || !holds(it->second))
	{
		it = std::find_if(m_networks.begin(), m_networks.end(), [&](const auto &entry) { return holds(entry.second); });
		if (it != m_networks.end())
		{
			m_logic.noteStop(kStopCapturedMineshaft);
		}
	}
	Pathfinder *pf = pathfinder();
	const bool connected = pf && inPathfinder(*pf, waypoint);
	if (it != m_networks.end())
	{
		Network &network = it->second;
		network.portals.erase(std::find(network.portals.begin(), network.portals.end(), waypoint));
		network.dirty = true;
		if (connected)
		{
			for (const int other : network.portals)
			{
				pf->removeWaypointLink(other, waypoint);
			}
		}
	}
	if (connected)
	{
		pf->removePortal(waypoint);
		pf->pathsLostPortals();
	}
}

void MineshaftPortalNetworkManager::disconnectPortal(Pathfinder &pf, int waypoint, const Network &network)
{
	for (const int other : network.portals)
	{
		if (other != waypoint)
		{
			pf.removeWaypointLink(other, waypoint);
			pf.removeWaypointLink(waypoint, other);
		}
	}
	pf.removePortal(waypoint);
	pf.pathsLostPortals();
}

bool MineshaftPortalNetworkManager::hasMultiplePortals(const Player *player) const
{
	const auto it = player ? m_networks.find(player->getPlayerIndex()) : m_networks.end();
	return it != m_networks.end() && it->second.portals.size() > 1;
}

void MineshaftPortalNetworkManager::update()
{
	Pathfinder *pf = pathfinder();
	if (!pf)
	{
		return; // no waypoint exists without one
	}
	for (auto &entry : m_networks)
	{
		Network &network = entry.second;
		if (!network.dirty)
		{
			continue;
		}
		network.dirty = false;
		std::multimap<float, int> kept; // mean squared distance -> waypoint; equal means keep their order
		for (const int id : network.portals)
		{
			const PathfindWaypoint *here = pf->findWaypoint(id);
			if (!here)
			{
				m_logic.reportError("MineshaftPortalNetworkManager: player " + std::to_string(entry.first) + "'s mineshaft waypoint " + std::to_string(id)
				                    + " is not in the pathfinder: skipped");
				continue;
			}
			float mean = 0.0f;
			for (const int other : network.portals)
			{
				const PathfindWaypoint *there = other != id ? pf->findWaypoint(other) : nullptr;
				if (!there)
				{
					continue;
				}
				const float dy = SimMath::subf32(here->pos.y, there->pos.y), dx = SimMath::subf32(here->pos.x, there->pos.x);
				mean = SimMath::addf32(SimMath::addf32(SimMath::mulf32(dy, dy), SimMath::mulf32(dx, dx)), mean); // RW 0x7758E8 .. 0x775913
			}
			if (network.portals.size() > 1)
			{
				mean = SimMath::divf32(mean, (float)(network.portals.size() - 1)); // RW 0x77593E .. 0x77594C
			}
			if (kept.size() >= kMaxConnected)
			{
				const auto nearest = kept.begin();
				const bool replaces = mean > nearest->first; // RW 0x77596A
				const int loser = replaces ? nearest->second : id;
				if (inPathfinder(*pf, loser))
				{
					disconnectPortal(*pf, loser, network);
				}
				if (!replaces)
				{
					continue;
				}
				kept.erase(nearest);
			}
			kept.emplace(mean, id);
		}
		for (const auto &a : kept)
		{
			for (const auto &b : kept)
			{
				if (a.second == b.second)
				{
					continue;
				}
				if (!pf->waypointLinksTo(a.second, b.second))
				{
					pf->addWaypointLink(a.second, b.second);
					pf->addWaypointLink(b.second, a.second);
				}
				for (const int id : { a.second, b.second })
				{
					if (!inPathfinder(*pf, id))
					{
						pf->addPortal(id);
					}
				}
			}
		}
	}
}

void MineshaftPortalNetworkManager::crc(StateHasher &h) const
{
	h.addU32((std::uint32_t)m_networks.size());
	for (const auto &entry : m_networks)
	{
		h.addI32(entry.first);
		h.addBool(entry.second.dirty);
		h.addU32((std::uint32_t)entry.second.portals.size());
		for (const int id : entry.second.portals)
		{
			h.addI32(id);
		}
	}
}

// retail's block is a version only (see the header)
void MineshaftPortalNetworkManager::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	std::map<int, Network> loaded;
	std::map<int, Network> &target = x.isLoading() ? loaded : m_networks;
	SnapshotXfer::map(
		x, target, 9, "mineshaft network of player", [&](int &player) { x.xferInt(&player); },
		[&](Network &network) {
			x.xferBool(&network.dirty);
			SnapshotXfer::ints(x, network.portals);
		});
	if (x.isLoading())
	{
		const int playerCount = m_logic.players().getPlayerCount();
		std::set<int> seenWaypoints;
		for (const auto &entry : loaded)
		{
			if (entry.first < 0 || entry.first >= playerCount)
			{
				throw XferException("the snapshot's mineshaft network names player " + std::to_string(entry.first) + ", this game has "
				                    + std::to_string(playerCount) + " players");
			}
			for (const int id : entry.second.portals)
			{
				if (id == PathfindWaypoint::NO_ID)
				{
					throw XferException("player " + std::to_string(entry.first) + "'s mineshaft network lists invalid waypoint " + std::to_string(id));
				}
				if (!seenWaypoints.insert(id).second)
				{
					throw XferException("waypoint " + std::to_string(id) + " is listed twice by the mineshaft networks");
				}
			}
		}
		m_networks.swap(loaded);
	}
}

void MineshaftPortalNetworkManager::validateLoadedNetworks() const
{
	bool hasPortals = false;
	for (const auto &entry : m_networks)
	{
		if (!entry.second.portals.empty())
		{
			hasPortals = true;
			break;
		}
	}
	if (!hasPortals)
	{
		return;
	}
	const Pathfinder *pf = pathfinder();
	if (!pf)
	{
		throw XferException("the snapshot has mineshaft networks, but this game has no pathfinder");
	}
	for (const auto &entry : m_networks)
	{
		for (const int id : entry.second.portals)
		{
			const PathfindWaypoint *w = pf->findWaypoint(id);
			if (!w || w->type != PWAYPOINT_MINESHAFT)
			{
				throw XferException("player " + std::to_string(entry.first) + "'s mineshaft network lists waypoint " + std::to_string(id)
				                    + ", which is not a mineshaft waypoint of the snapshot");
			}
		}
	}
}
