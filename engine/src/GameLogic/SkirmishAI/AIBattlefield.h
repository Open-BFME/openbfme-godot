// OpenBFME. GPL-3.0.
//
// AIBattlefield (Commander v2, phase 4; OpenBFME, not a port): one look at the war as the commander knows it, sorted by what it means for a plan. The strategist and the
// tactician read the same one.
//
//   own      its squads (a horde, a hero, a single fighter) and buildings, read from the world
//   foes     the enemies' squads: in sight, or lost from sight and remembered with their age. How long a lost one still counts is for the reader to say
//   targets  the enemies' buildings that stand as far as the player knows
//   lairs, flags, prizes   what the map itself offers: creep lairs, buildings a squad can capture, crates
//   mates, friends, mateHouses   the allies, their squads and their buildings: allies share their sight, so all of it is known
//
// Everything about others comes from AIKnowledge, so the fog of war holds. What a thing is good for is read from its template: no name of a unit, faction or map here.
// No simulation state: it is made anew for every turn, in object id order.

#pragma once

#include "GameLogic/ObjectTypes.h"
#include "GameLogic/SkirmishAI/AICombatModel.h"

#include <cstdint>
#include <vector>

class AIKnowledge;
class GameLogic;
class Object;
class Player;
class ThingTemplate;

class AIBattlefield
{
public:
	struct Own
	{
		const Object *obj = nullptr;
		AICombatModel::Squad squad;
		int worth = 0;         ///< resources, at least kLeastWorth
		bool siege = false;    ///< made to break buildings
		bool captures = false; ///< has the button that takes a flag
	};
	struct House
	{
		ObjectID id = INVALID_ID;
		int x = 0, y = 0;
		int cost = 0;
		bool farm = false, factory = false;
		bool armed = false;    ///< it shoots
		bool finished = false;
		bool fortress = false;
		bool counts = false;   ///< see Target::counts
		int earning = 1000;    ///< its PRODUCTION per mille: what its level and a power add to what a farm pays
		AICombatModel::Squad squad;
	};
	struct Foe
	{
		ObjectID id = INVALID_ID;
		int owner = -1;        ///< player index
		AICombatModel::Squad squad;
		int worth = 0;         ///< resources, at least kLeastWorth
		bool visible = false;
		std::uint32_t age = 0; ///< frames since it was seen
		bool placeEmpty = false; ///< lost, and its last place has been looked at since
	};
	struct Target
	{
		ObjectID id = INVALID_ID;
		int owner = -1;        ///< player index
		int x = 0, y = 0;
		int cost = 0;
		int permille = 1000;   ///< its health when last seen
		int earning = 1000;    ///< its PRODUCTION per mille when last seen
		bool visible = false;
		bool farm = false, factory = false;
		bool fortress = false;
		bool gate = false;     ///< closed, as far as the player knows
		bool wall = false;
		bool hole = false;     ///< what a building left: it grows out of it again for nothing
		bool counts = false;   ///< who has none of these left has lost the game (the data's own rule: a farm or a wall does not count)
		bool armed = false;
		AICombatModel::Squad squad;
	};
	struct Lair
	{
		ObjectID id = INVALID_ID;
		int x = 0, y = 0;
		AICombatModel::Squad squad;
	};
	struct Flag
	{
		ObjectID id = INVALID_ID;
		int x = 0, y = 0;
		bool visible = false;
		int income = 0;        ///< a minute: what it pays its owner, or the building beside it does
		bool hostile = false;  ///< an enemy holds it
	};
	struct Mate
	{
		int player = -1; ///< player index
		bool hasHome = false;
		int homeX = 0, homeY = 0; ///< as our own
	};
	struct Prize
	{
		ObjectID id = INVALID_ID;
		int x = 0, y = 0;
	};

	struct Blast ///< a spell that an enemy cast in sight and that has not come down yet
	{
		int x = 0, y = 0;
		int radius = 0;
		int frames = 0; ///< until it comes down
	};

	static constexpr int kLeastWorth = 100; ///< a summon costs nothing and still fights

	AIBattlefield(const GameLogic &logic, const Player &self, const AIKnowledge &known);

	std::vector<Own> own;
	std::vector<House> houses;
	std::vector<Foe> foes;       ///< of the other players
	std::vector<Foe> creeps;     ///< of nobody's side, in sight only
	std::vector<Target> targets; ///< walls and gates included
	std::vector<Lair> lairs;
	std::vector<Flag> flags;
	std::vector<Prize> prizes;
	std::vector<Blast> blasts;
	std::vector<Mate> mates; ///< in the order of their player indices
	std::vector<Own> friends;
	std::vector<House> mateHouses;
	bool hasHome = false;
	int homeX = 0, homeY = 0;    ///< the fortress; without one the dearest building that keeps us in the game
	int minX = 0, minY = 0, maxX = 0, maxY = 0; ///< where an order may point to

	void clamp(int &x, int &y) const;

	// ---- what a template is ----
	static bool swimsOnly(const GameLogic &logic, const ThingTemplate &tt);
	static bool isWall(const GameLogic &logic, const ThingTemplate &tt);
	static bool isGate(const GameLogic &logic, const ThingTemplate &tt);
	static bool earns(const ThingTemplate &tt);
	static bool isFortress(const GameLogic &logic, const ThingTemplate &tt);
	static bool isFixture(const ThingTemplate &tt); ///< a part of a building though it has a body of its own: the engine on a fortress. It goes nowhere and falls with it
	// GameData VictoryConditionStructureObjectFilter
	static bool countsForVictory(const GameLogic &logic, const ThingTemplate &tt);

private:
	void readSide(GameLogic &logic, const Player &self);
	void readBlasts(const GameLogic &logic, const Player &self, const Object &o);
	void readKnown(GameLogic &logic, const Player &self, const AIKnowledge &known);
	void readBounds(const GameLogic &logic);
};
