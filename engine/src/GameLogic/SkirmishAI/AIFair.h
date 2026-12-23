// OpenBFME. GPL-3.0.
//
// AIFair (Commander v2; OpenBFME, not a port): what a player's AI may know about an object, which is what a HUMAN in that seat is shown and nothing more.
// The retail skirmish AI reads the world without the fog of war and never comes here; its play and its state hash are unchanged.
//
//   Visible     the player sees the object now: its cells are clear for the player and it is not stealthed against a human viewer. Position, health and orders
//               in sight may be read.
//   Remembered  the client still draws the object in the fog (a building the player saw before, a neutral building of the explored map). Only that it stands
//               there may be used: its health, queue, garrison and upgrades are not shown to a human either.
//   Hidden      everything else. The caller must behave as if the object did not exist.
//
// Stricter than the engine queries it is built on, on purpose:
//   * ShroudManager::clientObjectStatus answers CLEAR for an object without a shroud record; an object that is out of the world (inside a building or a
//     transport) or whose drawable is hidden is Hidden here;
//   * InvisibilityManager::isStealthedAndUndetected shows a FIRING stealthed unit to a computer player (RW 0x694C75) but not to a human, and answers "detected"
//     for some men whose horde the client does not draw: here the client's own rule hides them;
//   * a neutral or creep unit in the fog is hidden like an enemy's;
//   * nothing is known because of when it was made: the start positions are public in the lobby and come from the map, not from the enemy's objects.
//
// Every read is const simulation state (the status cache, which is hashed, is never written), so asking changes no peer's hash.

#pragma once

class GameLogic;
class Object;
class Player;

namespace AIFair
{
enum class Knowledge
{
	Hidden,
	Remembered,
	Visible
};

// a HORDE is as visible as its most visible living member (the horde object itself is never drawn). A dead object is Hidden
Knowledge knowledgeOf(const GameLogic &logic, const Player &viewer, const Object &obj);

inline bool isVisibleTo(const GameLogic &logic, const Player &viewer, const Object &obj)
{
	return knowledgeOf(logic, viewer, obj) == Knowledge::Visible;
}

// the cell at (x, y) is being looked at by `viewer` now
bool isCellClear(const GameLogic &logic, const Player &viewer, float x, float y);
} // namespace AIFair
