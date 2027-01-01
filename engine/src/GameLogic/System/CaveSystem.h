// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (CaveSystem.h).
//
// CaveSystem: the networks of the cave containers (CaveContain). Every cave of one index shares one TunnelTracker: a rider goes in at one cave and out at any
// other of the same index. Unlike the tunnels' tracker it belongs to no player.
//
// TARGET FACTS, read in RotWK 2.01 and BFME2 1.06 (the same instructions in both, addresses aside); TheCaveSystem is RW [0xDE8AD0]:
//   * constructor RW 0x8217CB / BFME2 0x8275D4, reset RW 0x821876 / BFME2 0x82767F (every tracker deleted, the list emptied);
//   * getTunnelTrackerForCaveIndex RW 0x8217AD / BFME2 0x8275B6: the list's entry, null beyond its end;
//   * registerNewCave RW 0x8218AD / BFME2 0x8276B6: the list grows with null entries up to the index, which gets a tracker when it has none; unregisterCave
//     is empty (RW 0x9F3A3C): a tracker lives until the reset;
//   * canSwitchIndexToIndex RW 0x821754 / BFME2 0x82755D: neither index's tracker holds anybody;
//   * DoXfer RW 0x82192F / BFME2 0x827738: version, a 16 bit count, every tracker.
// PORT NOTES: the index is unsigned in retail, so a negative CaveIndex makes registerNewCave append entries until the memory is gone, and an index beyond the
// saved count's 16 bits cannot be saved: both are reported as an error here and the cave gets no network. An occupant whose last cave is gone keeps a pointer
// to the freed cave in retail; here it has no container, stays in its network (the next cave of the index lets it out) and leaves it when it is destroyed.

#pragma once

#include <cstddef>
#include <memory>
#include <vector>

class GameLogic;
class Object;
class StateHasher;
class TunnelTracker;
class Xfer;

class CaveSystem
{
public:
	CaveSystem();
	~CaveSystem();
	static constexpr unsigned kMaxIndex = 0xFFFE; // the saved count is 16 bits wide

	void reset();
	bool canSwitchIndexToIndex(unsigned oldIndex, unsigned newIndex) const;
	TunnelTracker *trackerForCaveIndex(unsigned index) const;
	// false when the index cannot have a network (see above); the caller reports it
	bool registerNewCave(unsigned index);
	// GameLogic::destroyObject: a destroyed occupant that no cave lets out leaves its network
	void forget(const Object &obj);

	bool empty() const { return m_trackers.empty(); }
	size_t size() const { return m_trackers.size(); }
	void crc(StateHasher &hasher) const;
	void xfer(Xfer &x, GameLogic &logic);

private:
	std::vector<std::unique_ptr<TunnelTracker>> m_trackers; // RW + 0x10 (by cave index, null where no cave registered)
};
