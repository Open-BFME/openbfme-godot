// OpenBFME. GPL-3.0.
//
// The start of a skirmish in the logic (lane START-1): the consumer of the NewGameMessage the lobby's StartGame queued (closes the consumer half of S-178).
//
// WHEN: the message is consumed at logic frame 0, before any logic frame ran: prepareNewGame is called with the message and seeds the logic RNG from GameInfo::seed
// (RotWK InitGameLogicRandom at the lobby's StartGame, RW 0x928736; the generator is the caller's), resolves every random choice in retail's order (SkirmishRandom)
// and returns the resolved GameInfo and the RNG with its state after the draws; LiveGame::load then builds the sides, the players, the map's objects and every
// player's starting base from that (it takes the RNG over, so the draws of the resolution and of the object creation are one stream).  The load screen of the host is
// initialised from the resolved info between the two calls, as retail does (RW 0x62DC3E: resolve, then the load screen).

#pragma once

#include "Common/PlayerTemplate.h"
#include "Common/RandomValue.h"
#include "GameClient/MapCache.h"
#include "GameLogic/GameLogic.h"
#include "GameNetwork/GameInfo.h"

#include <string>
#include <vector>

namespace LivingWorld
{
class LivingWorldStores;
}

struct NewGameStart
{
	NewGameMessage message;      ///< the message with every random choice resolved
	GameLogicRandom random;      ///< seeded from message.game.seed, advanced by the resolution
	int localSlot = 0;           ///< GameInfo::getLocalSlotNum: the first human slot
	bool observer = false;       ///< lane ONLINE-3: a spectator (no slot; localSlot -1): the ReplayObserver side is the local player, as in retail's replay mode
	std::string mapName;         ///< LiveGame's map name ("map mp evendim") of the cache key
	std::string mapsFolder = "maps"; ///< the folder the map's own folder is in: "maps", or for a user map "userdata\\maps" (issue #627, UserMapCache.h)
	int mapPlayerCount = 0;      ///< validated cache count, checked against the loaded map before creating players
	std::vector<std::string> notes;
	explicit NewGameStart(RandomAlgorithm algorithm) : random(algorithm) {}
};

namespace NewGame
{
// The map name of a map cache key ("maps/map mp evendim/map mp evendim.map" -> "map mp evendim"); false when the key is not that shape. A user map's key,
// "userdata/maps/<..>/<name>/<name>.map", is one too. *mapsFolder: the folder MapClassification::mapDirectory takes with the name.
bool mapNameOfKey(const std::string &key, std::string &out, std::string *mapsFolder = nullptr);
// Consumes `in`: false + *error when the mode is not a skirmish, the map is not in the cache, the game has no player, or the random choices cannot be resolved.
bool prepareNewGame(const NewGameMessage &in, const PlayerTemplateStore &templates, const GameLogicSettings &settings, const std::vector<MapCacheEntry> &maps,
	RandomAlgorithm algorithm, NewGameStart &out, std::string *error);
// RW 0x975D3F, for a LAN host (LANAPI::Options::startPositionValid): a start position the lobby's game offers. War of the Ring: a region its scenario starts
// players in (LivingWorldStores::startRegionValid); else one of the map's. No position of a map that is not in the cache: prepareNewGame refuses that game
bool startPositionOffered(const SkirmishGameInfo &info, const std::vector<MapCacheEntry> &maps, const LivingWorld::LivingWorldStores &war, int position);
std::vector<std::string> stopLines();
} // namespace NewGame
