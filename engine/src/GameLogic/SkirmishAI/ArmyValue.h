// OpenBFME. GPL-3.0.
//
// ArmyValue (Commander v2; OpenBFME, not a port): what an object is worth in resources, the one value every measurement and decision of the commander uses.
//
//   a single object   build cost x health / max health
//   a HORDE           build cost x (sum over the LIVING members of health / max health) / (members of a full horde)
//
// The horde rule is a sum of one term per living member, none negative, over a constant: a dead or wounded man can only lower it. (The mean health of the
// living men, which it replaces, went UP when a wounded man died and hardly moved when 14 of 15 did.) A banner carrier beyond the payload counts as one more man.
//
// An object without a build cost is worth 0, never a made-up default, and so is a summon whose time is running out, whatever its template costs: nobody paid for it
// and its end is no loss (what it can do in a fight is another question than what it is worth). Those who live in a building that sends out others when they fall share
// its price: the data gives each of them the price of a whole battalion. A horde's members are counted through their horde. Not counted: money spent on upgrades,
// experience.
//
// Integers only, in thousandths of a resource, so the sums are exact and the same on every peer.

#pragma once

class GameLogic;
class Object;
class Player;

namespace ArmyValue
{
enum class Kind
{
	None,     ///< dead, a member counted through its horde, or worth nothing
	Unit,
	Hero,
	Structure ///< the engines on a fortress and on walls included
};

struct Strength
{
	int living = 0; ///< living members (1 for a living single object)
	int full = 0;   ///< members of a full horde (1 for a single object)
	int healthPermille = 0; ///< the sum of the living members' health in per mille (0 .. 1000 x living)
	// what is left of the whole: 1000 is full, 0 is dead
	int permille() const { return full > 0 ? healthPermille / full : 0; }
};

Strength strengthOf(const Object &obj);
Kind kindOf(const Object &obj);

// the build cost of a living member's share of its horde, or of a single object, at full health; thousandths of a resource
long long milliPerMember(const Object &obj);
long long milliValue(const Object &obj);

struct Totals
{
	long long unitMilli = 0, heroMilli = 0, structureMilli = 0;
	int units = 0, heroes = 0, structures = 0;
	long long armyMilli() const { return unitMilli + heroMilli; }
};
// everything `player` owns. This reads the world without the fog of war: for measurement, and for the player's own forces
Totals totalsOf(const GameLogic &logic, const Player &player);
} // namespace ArmyValue
