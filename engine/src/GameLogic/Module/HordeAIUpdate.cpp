// OpenBFME. GPL-3.0.
// See GameLogic/Module/HordeAIUpdate.h.

#include "GameLogic/Module/HordeAIUpdate.h"

#include "Common/GameCommon.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"

#include <stdexcept>

void HordeAIUpdate::updateBeforeBase()
{
	Object *horde = getObject();
	ContainModuleInterface *contain = horde->getContain();
	HordeContainInterface *hc = contain ? contain->getHordeContainInterface() : nullptr;
	if (!hc)
	{
		return;
	}
	if (m_hasStoredRally && marchToStoredRally(*contain, *hc))
	{
		return; // the formation refresh is skipped this time (BFME2 0x89AC28 clears bl, 0x89AC38 tests it)
	}
	// B1: `if (!isMoving() && refreshFrame < frame - 5) updateFormation(1)`
	if (!isMoving())
	{
		const unsigned frame = horde->logic().getFrame();
		const unsigned last = hc->formationRefreshFrame();
		if (frame > (unsigned)LOGICFRAMES_PER_SECOND && last < frame - (unsigned)LOGICFRAMES_PER_SECOND)
		{
			// RW 0x89E38A..0x89E3B4, BFME2 HordeAIUpdate::update RVA 0x49AB10: do not release an empty horde or one whose members are still exiting.
			if (!hc->isGarrisoned() && horde->testStatus(0x5A))
			{
				const auto *members = contain->getContainedItemsList();
				if (!members)
				{
					throw std::logic_error("HordeAIUpdate: horde has no contained-items list");
				}
				bool any = false;
				bool leaving = false;
				// RW 0x86FA01, BFME2 RVA 0x46C71E: the contained list only; the donor's second loop has begin() as both bounds.
				for (const Object *member : *members)
				{
					if (member)
					{
						any = true;
						leaving = leaving || member->testStatus(0x5A);
					}
				}
				if (any && !leaving)
				{
					horde->setStatus(0x5A, false);
				}
			}
			hc->updateFormation();
		}
	}
}

// BFME2 0x89ABA3 .. 0x89AC28 (RW 0x89E363 .. 0x89E3E8 is the same code, but RotWK's building never leaves a point to take, StructureEditionRules.h):
// a horde that is not garrisoned, does not move and has not shot for a second waits until its men are out, then takes the stored point (slot 0x248, BFME2 0x868C7B),
// has its men rejoin (slot 0x10 with 0) and moves there, source 2.
// "Out": BFME2 keeps a produced man in the set of interface + 0x54 and only contains him once every man of the set stands still (slot 0x9C, BFME2 0x86C65C: the state idle, or
// MOVE_TO without the condition MOVING); the horde is IS_LEAVING_FACTORY until the contained men are not (slot 0xA0, BFME2 0x86C71E). INFERENCE (S-222): the port
// contains a man at the door and its member pass walks him to the place his exit path ends at, which takes IS_LEAVING_FACTORY off him, and then off the horde, at once.
// So the men are asked themselves: none IS_LEAVING_FACTORY, and while they walk to their places none MOVING
bool HordeAIUpdate::marchToStoredRally(ContainModuleInterface &contain, HordeContainInterface &horde)
{
	Object *self = getObject();
	const ObjectWeapons *weapons = self->getWeapons();
	const unsigned lastShot = weapons ? weapons->firingTracker().lastShotFrame() : 0u; // BFME2 0x68AF76
	if (horde.isGarrisoned() || isMoving() || lastShot + (unsigned)LOGICFRAMES_PER_SECOND >= self->logic().getFrame())
	{
		return false;
	}
	static const int kMoving = AIUpdateInterface::modelConditionBit("MOVING");
	const auto *members = contain.getContainedItemsList();
	bool any = false;
	if (members)
	{
		for (const Object *member : *members)
		{
			if (!member)
			{
				continue;
			}
			any = true;
			if (member->testStatus(0x5A) || (m_rallyAfterWalk && member->testModelCondition(kMoving)))
			{
				return false;
			}
		}
	}
	if (!any)
	{
		return false; // BFME2 0x86C794: without a man the horde goes on waiting
	}
	self->setStatus(0x5A, false);
	m_hasStoredRally = false;
	horde.returnToFormation(false);
	aiMoveToPosition(m_storedRally, CMD_FROM_AI);
	return true;
}

// ---- lane MOVE-2 r2: the command hand-off (RW 0x89E169, read with Ghidra) ----
bool HordeAIUpdate::commandEndsMemberOrders(int command)
{
	switch (command)
	{
	case 0x00: case 0x01: case 0x03: case 0x04: case 0x06: case 0x07: case 0x08: case 0x09: case 0x0B: case 0x0C: case 0x0E: case 0x0F: case 0x17: case 0x18:
	case 0x24: case 0x32: case 0x33: case 0x34: case 0x36: case 0x38: case 0x41: case 0x42: case 0x4E:
	case AIUpdateInterface::kCommandUnidentifiedMove:
		return true;
	default:
		return false;
	}
}

void HordeAIUpdate::commandAccepted(CommandSourceType source, int command, Object *target)
{
	(void)source;
	// RW 0x89E185 .. 0x89E205: the gate (vslot 0x250) has passed (acceptCommand). The porcupine / stance branch before the switch (contain vslots 0xF0 / 0x5C / 0x60,
	// RW 0x89DE81 / 0x89DF11) is not read here (S-1501). Then for the hand-off commands: unless the horde stands in a container whose contain answers vslot 0x10
	// (RW 0x89E19E; INFERENCE S-1501: taken as "the horde is contained"), IS_LEAVING_FACTORY (status 0x5A) is cleared on the horde and the contain's slot 0x14 runs
	// with the command's object (commands 0xB / 0xC: cmd + 0x14) or null
	if (!commandEndsMemberOrders(command))
	{
		return;
	}
	Object *horde = getObject();
	if (horde->getContainedBy())
	{
		return;
	}
	ContainModuleInterface *contain = horde->getContain();
	HordeContainInterface *hc = contain ? contain->getHordeContainInterface() : nullptr;
	if (!hc)
	{
		return;
	}
	static const int leavingFactory = ObjectTemplateInfoBuilder::objectStatusIndex("IS_LEAVING_FACTORY");
	if (leavingFactory >= 0 && horde->testStatus((unsigned)leavingFactory))
	{
		horde->setStatus((unsigned)leavingFactory, false); // RW 0x62684D(0x5A, 0)
	}
	m_hasStoredRally = false; // BFME2 0x89AA83 .. 0x89AA96: a horde that is not IS_LEAVING_FACTORY never takes the point; the port drops it here (marchToStoredRally)
	endMelee(); // slot 0x14 starts with slot 0x138 (RW 0x86C0F9) when the horde melees: the port keeps the melee runtime in this AI
	hc->prepareMembersForCommand(command == 0x0B || command == 0x0C ? target : nullptr);
}
