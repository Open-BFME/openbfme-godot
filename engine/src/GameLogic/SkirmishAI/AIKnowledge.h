// OpenBFME. GPL-3.0.
//
// AIKnowledge (Commander v2; OpenBFME, not a port): what one player has SEEN of the others, kept as an attentive human keeps it. It is filled only through AIFair, so
// nothing is in it that the player's screen did not show, and it forgets only what the player saw end.
//
//   Visible     in sight now; the record is this frame's
//   Remembered  a building (or a neutral thing) that stands in the fog. Its record is what was last seen of it, its health included
//   Lost        a unit that left sight. Where it was, when, and in what state; where it is now, or whether it still lives, is not known
//
// A record goes when the player sees that the thing is gone: it died in sight, or the place where a building stood is looked at and empty. A building razed in the
// fog by somebody else therefore stays Remembered until someone looks, and a unit that died out of sight stays Lost: the commander must live with that doubt, as a
// human does. Nobody may ask the world whether a record's object still exists; that answer is the leak this class is for.
//
// Not recorded: the player's own and allied objects (they are always in sight: read them directly) and the men of a horde (the horde is one record).
//
// Simulation state: hashed and saved with the commander. The records are in object id order.

#pragma once

#include "Common/INIDataTypes.h"
#include "Common/Upgrade.h"
#include "GameLogic/ObjectTypes.h"

#include <algorithm>
#include <cstdint>
#include <map>

class GameLogic;
class Object;
class Player;
class StateHasher;
class ThingTemplate;
class Xfer;

class AIKnowledge
{
public:
	enum class State
	{
		Visible,
		Remembered,
		Lost
	};
	enum class Kind
	{
		Unit, ///< a horde or a single unit
		Hero,
		Structure,
		Pickup ///< a crate, a ring
	};
	struct Record
	{
		const ThingTemplate *tmpl = nullptr;
		int owner = -1; ///< player index, -1 none
		Kind kind = Kind::Unit;
		State state = State::Lost;
		Coord3D position{};
		float angle = 0.0f;
		bool underConstruction = false;
		int men = 0;              ///< living men of a horde, 1 for a single object; 0: never seen from near (a neutral building of the explored map)
		int permille = 0;         ///< its strength when last seen (ArmyValue::Strength::permille); 0: never seen from near
		long long milliValue = 0; ///< its worth when last seen, thousandths of a resource
		int hitPoints = 0;        ///< a building's when it is whole, as last seen; 0: never. What a fallen goblin cave leaves has 500, and by its own data millions
		int earning = 1000;       ///< a building's PRODUCTION per mille, as last seen: a level and a power show on it
		int rank = 0;
		UpgradeMaskType upgrades{}; ///< as last seen: a barracks with arrows on its towers goes on shooting in the fog
		std::uint32_t firstSeen = 0, lastSeen = 0; ///< frames; lastSeen 0: never in sight
		bool placeEmpty = false;  ///< Lost only: its last place has been looked at since, and it was not there

		// per mille, to reckon with: what was seen; a building that is only drawn in the fog counts as whole, as it looks there
		int strength() const { return permille > 0 ? std::min(permille, 1000) : 1000; }
	};
	typedef std::map<ObjectID, Record> Records;
	static constexpr int kMostEarning = 100000; ///< per mille

	// one logic frame's look at the world with `viewer`'s eyes
	void update(const GameLogic &logic, const Player &viewer);

	const Records &records() const { return m_records; }
	// null: `viewer` never saw it, or saw it end
	const Record *find(ObjectID id) const;

	void crc(StateHasher &h) const;
	void xfer(Xfer &x, const GameLogic &logic);

private:
	Records m_records;
};
