// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
//
// CommandAvailability: may this object's command button be pressed now, and why not (ZH ControlBarCommand.cpp getCommandAvailability, RotWK RW 0x942733). The
// rules moved here unchanged from ControlBar.cpp (lanes HUD-1 .. HUD-7, FACT-A / FACT-B, HERO-1, PORT-212, BACKLOG2, see there for their target facts), because
// the control bar is no longer their only reader: the commander (GameLogic/SkirmishAI/AIActuator.h) presses the same buttons as a human and must be refused in
// the same cases. A pure function of the button and the simulation state: no selection, no local player, nothing of the user interface.
//
// NOT PORTED: see ControlBar.h (stop S-290).

#pragma once

#include "Common/BuildAssistant.h"
#include "GameClient/ControlBarCommands.h"
#include "GameLogic/ObjectTypes.h"

#include <vector>

class Object;
class Player;
class SpecialPowerTemplate;

enum class ButtonState
{
	Hidden,     ///< no button in the slot, or not offered (Buildable = No)
	Enabled,
	Restricted, ///< shown, cannot be used now (prerequisites, queue full, maxed out, factory disabled, not ported)
	CantAfford,
	NotReady,   ///< cooling down (not ported: special powers)
	Active,     ///< a toggle that is on
	// lane HUD-7: RotWK's availability 8 (RW 0x9431A6): an upgrade the player or object has or is researching (PLAYER_UPGRADE, OBJECT_UPGRADE, CASTLE_UPGRADE).
	// updateContextCommand (RW 0x943C1F .. 0x943C46) disables the window and sets the status 0x80000000 and 0x01000000, which the command button clip shows as
	// "_cantAfford" (RW 0x9D2C31: a disabled window with 0x01000000 -> state 3 of the table RW 0xC8CAF8). Unlike availability 0 it is never hidden by
	// HIDE_WHILE_DISABLED (RW 0x943B39 tests 0 only), and a press reaches processCommandUI as for a _cantAfford clip
	Purchased
};

namespace CommandAvailability
{
enum
{
	OPTION_HIDE_WHILE_DISABLED = 0x400000 ///< lane HUD-6: option bit 22 of RW 0xDA4C88 (CommandButton + 0x1E & 0x40)
};

const SpecialPowerTemplate *specialPowerOf(const CommandButton &b);

// canMakeUnit's answer as a button state; `commandPointsShort` is RotWK's availability 7 (RW 0x942F47)
ButtonState buildAvailability(CanMakeType make, bool &commandPointsShort);

// RW 0x942733 for the object's controlling player. A REVIVE button only passes the common gates here; its record decides in reviveAvailability
ButtonState evaluate(const CommandButton &b, Object &obj, bool &commandPointsShort, bool ignoreDisabled = false);

// RW 0x71EE67 .. 0x71EF1E: the object's GettingBuiltBehavior (behavior slot 0x80, RW 0x68C3E6) rebuilds it (+ 0x35, slot 14 RW 0x71C2EA) or has + 0x36 set
// (slot 11 RW 0x8227A4) while it is UNDER_CONSTRUCTION, or has + 0x36 set when it is not; or the object has the model condition BASE_BUILD (RW 0x46E918(0xDB)).
// Such an object shows only its cancel button, not its command set
bool isUnderConstructionContext(const Object &obj);

// the slots [first, end) of `set` on the bar: the initial range (`root`) or a range a PUSH_VISIBLE_COMMAND_RANGE button opened (RW 0x7205B9)
struct SlotRange
{
	int first = 0, end = 0;
};
SlotRange visibleSlots(const CommandSet &set, int start, int count, bool root);

// the hero record (PlayerHeroList index) the REVIVE button in `slot` of the producer's command set stands for, -1 when it has none and shows nothing
int reviveIndexOf(const CommandSet &set, int slot, const Object &producer);

struct Revive
{
	ButtonState state = ButtonState::Hidden;
	bool commandPointsShort = false;
	bool queued = false;    ///< the hero is being made
	float progress = -1.0f; ///< 0 .. 1 (RW 0x780D22); -1: not asked, an earlier rule already decided
};
Revive reviveAvailability(const CommandButton &b, int n, Player &player, Object &producer);

// ---- what a click on an object means before it becomes a message (CommandTranslator::evaluateContextCommand, RW 0x81E60B): the logic does not ask again ----
// RW 0x82D0A1. `unportedFilter`: refused because the power has an ObjectFilter (S-2002)
bool canCapture(const Object &capturer, const Object &target, bool *unportedFilter = nullptr);
// RW 0x69D674: some of `units` can put its ladder or tower to the walkable wall `target`
bool canSiegeDeploy(const std::vector<ObjectID> &units, const Object &target);
// the object, or a man of the horde, can have a weapon at all
bool canAttackAnything(const Object &obj);
// RW 0x6C8652: some weapon of the object, a man of the horde or a spawned slave damages `victim`
bool canDamage(Object &obj, Object &victim, bool forced = false);
} // namespace CommandAvailability
