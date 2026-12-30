// OpenBFME. GPL-3.0.
//
// A building in the fog is drawn as the local player last saw it (S-561, S-4970): whether a drawable's picture stands still.
//
// TARGET FACTS (RotWK 2.01; the snapshot's class is BFME2 1.06's W3DGhostObject, byte-matched in the decomp):
// - RW 0xB4E890: an object whose status for a player becomes FOGGED and was not FOGGED before (record + 0x74) has its ghost take a snapshot
//   (RW 0xB4E968 .. 0xB4E978); CLEAR and PARTIAL_CLEAR, and a place that is only shrouded, free it (RW 0xB4E995 .. 0xB4E9F1).
// - BFME2 0x464675 snapShot: for the local player only, not of a drawable that is effectively hidden; every draw module with a render object is cloned
//   with its pose and leaves the scene. A floor has none (W3DFloorDraw keeps the base class's answer), so it stays the live one.
// - RW 0x46F519 .. 0x46F520 (renderOneObject): a ghost has no drawable, its status is FOGGED as it stands: the fogged light at once, without the
//   2 s grace of a drawable (GameClient/DrawableShroud.h).
// The port keeps the live drawable up to date underneath and lets the device layer leave the instances alone while `active` is set.
#pragma once

#include "GameLogic/System/ShroudManager.h"

struct DrawableGhost
{
	bool active = false; ///< the drawable's models are its ghost's

	// one presented snapshot. `makes`: the object has a ghost at all (ShroudManager::makesGhost); `status`: its ObjectShroudStatus for the viewer
	// (OBJECTSHROUD_INVALID: no shroud is displayed); `hidden`: hidden by something other than the shroud; `viewer`: DrawableShroudLook::viewerKeyOf
	void update(bool makes, int status, bool hidden, unsigned long long viewer)
	{
		if (m_started && viewer != m_viewer)
		{
			// another player's view (an observer): its snapshots were never taken (BFME2 0x463537), and what it has fogged was fogged before
			active = false;
			m_previous = status;
		}
		m_started = true;
		m_viewer = viewer;
		if (status != (int)OBJECTSHROUD_FOGGED)
		{
			active = false;
		}
		else if (m_previous != (int)OBJECTSHROUD_FOGGED)
		{
			active = makes && !hidden;
		}
		m_previous = status;
	}

	// the drawable's object died: its picture stands, or can still be taken when it was not fogged yet in the last presented snapshot (the death's snapshot
	// says whether the player remembers it, LogicSnapshot::ghosts). Fogged without a picture stays without one
	bool mayOutlive() const { return active || (m_started && m_previous != (int)OBJECTSHROUD_FOGGED); }

private:
	bool m_started = false;
	int m_previous = (int)OBJECTSHROUD_INVALID;
	unsigned long long m_viewer = 0;
};
