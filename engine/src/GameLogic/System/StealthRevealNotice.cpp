// OpenBFME. GPL-3.0. See StealthRevealNotice.h (S-2452).

#include "GameLogic/System/StealthRevealNotice.h"

#include "Common/AsciiString.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/EvaDamageNotice.h"
#include "GameLogic/Object/Object.h"

StealthRevealEvents StealthReveal::templateEvents(const Object &object)
{
	const ThingTemplate &tt = *object.getTemplate();
	return { EvaDamage::templateEvent(tt, "EvaEventDetectedEnemy"), EvaDamage::templateEvent(tt, "EvaEventDetectedAlly"),
		EvaDamage::templateEvent(tt, "EvaEventDetectedOwner") };
}

void StealthReveal::note(GameLogic &logic, const Object &object, const Object *detector, int mode, const StealthRevealEvents &events)
{
	const Player *local = logic.players().getLocalPlayer();
	if (!local || mode == 0) // RW 0x81AD43
	{
		return;
	}
	StealthRevealNotice n;
	n.mode = mode;
	n.object = object.getID();
	n.position = *object.getPosition();
	if (object.getControllingPlayer() == local) // RW 0x81AD5C
	{
		n.viewer = StealthRevealNotice::OWNER;
		n.evaEvent = events.owner;
	}
	else if (local->getRelationship(object.getTeam()) == ALLIES) // RW 0x81AE07
	{
		n.viewer = StealthRevealNotice::ALLY;
		n.evaEvent = events.ally;
	}
	else
	{
		n.viewer = StealthRevealNotice::OTHER;
		n.evaEvent = events.enemy;
	}
	if (detector)
	{
		n.hasDetector = true;
		n.detectorPosition = *detector->getPosition();
	}
	if (AsciiStringUtil::compareNoCase(n.evaEvent, "None") == 0) // a module row keeps the word (RW 0x5DE588: -1)
	{
		n.evaEvent.clear();
	}
	logic.noteStealthReveal(std::move(n));
}
