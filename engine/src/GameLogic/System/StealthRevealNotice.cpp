// OpenBFME. GPL-3.0. See StealthRevealNotice.h (S-2452).

#include "GameLogic/System/StealthRevealNotice.h"

#include "Common/AsciiString.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/EvaDamageNotice.h"
#include "GameLogic/Object/Object.h"

#include <algorithm>
#include <utility>

StealthRevealEvents StealthReveal::templateEvents(const Object &object)
{
	const ThingTemplate &tt = *object.getTemplate();
	return { EvaDamage::templateEvent(tt, "EvaEventDetectedEnemy"), EvaDamage::templateEvent(tt, "EvaEventDetectedAlly"),
		EvaDamage::templateEvent(tt, "EvaEventDetectedOwner") };
}

StealthRevealNotice::Viewer StealthRevealNotice::viewer(int playerIndex) const
{
	if (playerIndex == ownerIndex) // RW 0x81AD5C
	{
		return OWNER;
	}
	return std::find(allies.begin(), allies.end(), playerIndex) != allies.end() ? ALLY : OTHER; // RW 0x81AE07
}

const std::string &StealthRevealNotice::evaEvent(int playerIndex) const
{
	const Viewer v = viewer(playerIndex);
	return v == OWNER ? events.owner : (v == ALLY ? events.ally : events.enemy);
}

void StealthReveal::note(GameLogic &logic, const Object &object, const Object *detector, int mode, const StealthRevealEvents &events)
{
	if (mode == 0 || object.getTemplate()->bfme1Data()) // RW 0x81AD43
	{
		return;
	}
	StealthRevealNotice n;
	n.mode = mode;
	n.object = object.getID();
	n.position = *object.getPosition();
	if (const Player *owner = object.getControllingPlayer())
	{
		n.ownerIndex = owner->getPlayerIndex();
	}
	const PlayerList &players = logic.players();
	for (int i = 0; i < players.getPlayerCount(); ++i)
	{
		if (players.getNthPlayer(i)->getRelationship(object.getTeam()) == ALLIES)
		{
			n.allies.push_back(i);
		}
	}
	if (detector)
	{
		n.hasDetector = true;
		n.detectorPosition = *detector->getPosition();
	}
	n.events = events;
	for (std::string *e : { &n.events.enemy, &n.events.ally, &n.events.owner })
	{
		if (AsciiStringUtil::compareNoCase(*e, "None") == 0) // a module row keeps the word (RW 0x5DE588: -1)
		{
			e->clear();
		}
	}
	logic.noteStealthReveal(std::move(n));
}
