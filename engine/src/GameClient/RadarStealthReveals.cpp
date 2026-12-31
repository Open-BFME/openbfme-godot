// OpenBFME. GPL-3.0.
//
// S-2452: the client half of a reveal's notification (RW 0x81ACD7 / RW 0x7767A9's tail; GameLogic/System/StealthRevealNotice.h has the sources). By viewer:
//   * the object's owner, only when a detector found it (mode 2): radar event 9, StealthNeutralizedSound, MESSAGE:StealthNeutralized, the owner's Eva event at
//     the object;
//   * an ally, mode 2 only: StealthDiscoveredSound and the ally's Eva event at the object (no radar event, no message);
//   * anyone else, in either mode, unless the object's drawable is fully obscured by the shroud (+ 0x440): radar event 8; with a detector also
//     StealthDiscoveredSound, MESSAGE:StealthDiscovered and the enemy's Eva event, heard from the detector.
// Both sounds are NoSound in the retail MiscAudio.ini; NeutralGollum is the only retail object with Eva events here (GollumSeen).
// Not ported: retail hands the Eva the object's position as well, the one its Space jump would take (TheEva's own positions are not in the list yet: S-1674),
// and marks the local player on the two sounds (RW 0x66ECE1).

#include "GameClient/Radar.h"

#include "Common/Audio/AudioEntryPoints.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "GameClient/Drawable.h"
#include "GameClient/DrawableManager.h"
#include "GameClient/HudContext.h"
#include "GameClient/InGameUI.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/System/StealthRevealNotice.h"

void Radar::noteStealthReveals(const GameLogic &logic, const DrawableManager &drawables)
{
	const Player *const local = logic.players().getLocalPlayer(); // ThePlayerList + 0x10
	for (const StealthRevealNotice &n : logic.stealthRevealNotices())
	{
		if (n.seq <= m_stealthRevealSeq)
		{
			continue;
		}
		m_stealthRevealSeq = n.seq;
		if (logic.getFrame() - n.frame > kNoticeLifeLogicFrames) // as noteLogicEvents: a HUD made again does not replay old notices
		{
			continue;
		}
		// no drawable: nothing for any viewer, the owner included (RW 0x81AD33 .. 0x81AD3D and RW 0x7767D0 / 0x77690D, before the owner's test)
		const Drawable *d = drawables.findByObject(n.object); // RW 0x70E013
		if (!d || !local)
		{
			continue;
		}
		const StealthRevealNotice::Viewer viewer = n.viewer(local->getPlayerIndex());
		const std::string &evaEvent = n.evaEvent(local->getPlayerIndex());
		const Coord3D *evaAt = &n.position;
		if (viewer == StealthRevealNotice::OTHER)
		{
			if (d->shroudLook().fullyObscured) // RW 0x81AE18
			{
				continue;
			}
			createEvent(n.position, RADAR_EVENT_STEALTH_DISCOVERED, 4.0f); // RW 0x81AE3E
			if (!n.hasDetector)                                              // RW 0x81AE47
			{
				continue;
			}
			m_ctx.ui.requestMiscSound("StealthDiscoveredSound");
			m_ctx.ui.message("MESSAGE:StealthDiscovered");
			evaAt = &n.detectorPosition;
		}
		else if (n.mode != 2) // RW 0x81AD68 / 0x81AEE4
		{
			continue;
		}
		else if (viewer == StealthRevealNotice::OWNER)
		{
			createEvent(n.position, RADAR_EVENT_STEALTH_NEUTRALIZED, 4.0f); // RW 0x81AD84
			m_ctx.ui.requestMiscSound("StealthNeutralizedSound");
			m_ctx.ui.message("MESSAGE:StealthNeutralized");
		}
		else
		{
			m_ctx.ui.requestMiscSound("StealthDiscoveredSound");
		}
		if (!evaEvent.empty())
		{
			AudioApi::reportEva(evaEvent, evaAt); // RW 0x5DD9EE
		}
	}
}
