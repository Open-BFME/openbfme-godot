// OpenBFME. GPL-3.0.
//
// MineshaftPortalNetworkManager: joins the portals of one player's mineshafts (MineshaftPortalBehaviour), so that the pathfinder leads a unit in at one mineshaft
// and out at another. Every object that owns such a portal has one waypoint of type 8; the network links the waypoints with each other and enters them into the
// pathfinder.
//
// TARGET FACTS, read in RotWK 2.01 and BFME2 1.06 (the same instructions in both, addresses aside); TheMineshaftPortalNetworkManager is RW [0xDE7924] / BFME2
// [0xE01EDC], a subsystem whose update runs right after TheSkirmishAIManager's (RW 0x62EBFA):
//   * a map (+ 0x10) from the player's index (player + 0x54) to a network: the waypoint ids in the order they came, and a dirty byte;
//   * addPortal RW 0x775BD1 / BFME2 0x773871: the id is appended, dirty;
//   * removePortal RW 0x7754F2 / BFME2 0x7731CB: every other waypoint of the player loses its link to this one when this one is in the pathfinder; the id is
//     erased, dirty; then the portal leaves the pathfinder (RW 0x6EA48A) and the paths over removed portals are dropped (RW 0x6E8454);
//   * disconnectPortal RW 0x77547F / BFME2 0x773158: the links with every other waypoint of the player go in both directions, then the pathfinder as above;
//   * hasMultiplePortals RW 0x77559F / BFME2 0x773278: the player's network has more than one waypoint;
//   * update RW 0x77585D / BFME2 0x7734FD, for each dirty network: every waypoint gets the mean of its squared distances to the others in the plane, (dy * dy +
//     dx * dx) + sum in single precision, divided (x87, 24 bit) by the count less one. The three waypoints with the largest mean stay: with three kept
//     already, a strictly larger one replaces the smallest, which is disconnected, any other is disconnected itself. The kept ones are linked pairwise in
//     both directions where the link is missing and enter the pathfinder. A single waypoint is therefore in no path;
//   * reset RW 0x775820 / BFME2 0x7734C0; DoXfer RW 0x7755E6 / BFME2 0x7732BF: only a version. A load marks every network dirty and disconnects it; the
//     modules' own load added their waypoints before.
// PORT NOTES: the networks are saved with their order and dirty byte and the links with the pathfinder's waypoints, so a loaded game goes on (and hashes) exactly
// as the saved one; retail builds them anew. Stop S-7781: a mineshaft that changed its owner still has its waypoint in the first owner's network when it is
// destroyed. Retail searches the new owner's network only and reads the deleted waypoint at the next update; here it leaves the network it is in.

#pragma once

#include <map>
#include <vector>

class GameLogic;
class Pathfinder;
class Player;
class StateHasher;
class Xfer;

class MineshaftPortalNetworkManager
{
public:
	explicit MineshaftPortalNetworkManager(GameLogic &logic) : m_logic(logic) {}

	struct Network
	{
		std::vector<int> portals; // waypoint ids
		bool dirty = false;       // RW + 0xC
	};

	void reset() { m_networks.clear(); }
	void addPortal(int waypoint, const Player &player);
	void removePortal(int waypoint, const Player *player);
	bool hasMultiplePortals(const Player *player) const;
	void update();

	bool empty() const { return m_networks.empty(); }
	const std::map<int, Network> &networks() const { return m_networks; }
	void crc(StateHasher &hasher) const;
	void xfer(Xfer &x);
	/// post-load check (after obfme:AIWorld loads the pathfinder): every saved waypoint must exist and be a mineshaft waypoint
	void validateLoadedNetworks() const;

private:
	static constexpr size_t kMaxConnected = 3; // RW 0x775959
	Pathfinder *pathfinder() const;
	void disconnectPortal(Pathfinder &pf, int waypoint, const Network &network);

	GameLogic &m_logic;
	std::map<int, Network> m_networks; // RW + 0x10, by player index
};
