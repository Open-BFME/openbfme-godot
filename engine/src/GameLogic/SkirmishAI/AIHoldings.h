// OpenBFME. GPL-3.0.
//
// AIHoldings (Commander v2; OpenBFME, not a port): what the player owns right now, sorted by what it is for (AICatalog). Read anew whenever it is needed; no simulation
// state. Only the player's own objects are looked at.

#pragma once

#include "Common/INIDataTypes.h"
#include "GameLogic/ObjectTypes.h"

#include <string>
#include <vector>

class AICatalog;
class GameLogic;
class Object;
class Player;

class AIHoldings
{
public:
	struct Worker
	{
		const Object *obj = nullptr;
		bool free = false;          ///< nothing ordered, nothing being built
		ObjectID builds = INVALID_ID;
	};
	struct Building
	{
		const Object *obj = nullptr;
		int item = -1;
		bool finished = false;
		bool planned = false; ///< paid, its worker is on the way
	};
	struct Unit ///< a horde, a single unit, a hero
	{
		const Object *obj = nullptr;
		int item = -1;
	};
	std::vector<Worker> workers;
	std::vector<Building> buildings;
	std::vector<Unit> units;
	std::vector<int> owned;  ///< per item: finished buildings, living units
	std::vector<int> coming; ///< per item: rising buildings, units in a queue
	std::vector<std::string> unknown; ///< templates the catalog does not have (captured, given), in the order met
	bool hasHome = false;
	Coord3D home{}; ///< the fortress, or the dearest building when none stands

	void scan(const GameLogic &logic, const Player &self, const AICatalog &catalog);
};
