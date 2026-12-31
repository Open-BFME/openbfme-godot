// OpenBFME. GPL-3.0.
//
// S-2452: a hidden object was revealed; what the logic hands the client for its notification (GameClient/RadarStealthReveals.cpp shows and says it).
//
// TARGET (RotWK game.dat, disassembled): the two reveals call the same code at their end,
//   * RW 0x81ACD7(object, outcome, mode) (BFME2 0x8389DB) for InvisibilityManager: after RW 0x81BCBD's periodic look (mode 2 with a detector, else 1:
//     RW 0x81BD05 .. 0x81BD16) and RW 0x81C32C's markDetected (the caller's mode, RW 0x81C439), when the object became visible (RW 0x81B376 true). The Eva
//     events are the template's EvaEventDetectedEnemy (+ 0x5D8) / Ally (+ 0x5DC) / Owner (+ 0x5E0);
//   * RW 0x7767A9's tail (RW 0x77690D .. 0x776B2E, BFME2 0x77446E) for StealthUpdate, when the object was not DETECTED yet. The Eva events are the module's own
//     (+ 0xA4 / + 0xA8 / + 0xAC).
// Both compare the local player (ThePlayerList + 0x10) with the object's controlling player, else take its relationship to the object (RW 0x6ADC43).
//
// The simulation never touches a drawable: the logic records the reveal (reads only; not hashed, not saved), the client's radar applies it between frames.

#pragma once

#include "Common/GameCommon.h"
#include "Common/INIDataTypes.h"
#include "GameLogic/ObjectTypes.h"

#include <cstdint>
#include <string>

class GameLogic;
class Object;

struct StealthRevealNotice
{
	enum Viewer : std::uint8_t
	{
		OWNER = 0, ///< the local player controls the object
		ALLY = 1,  ///< its relationship to the object is ALLIES (2)
		OTHER = 2  ///< anything else
	};
	std::uint32_t seq = 0; ///< counts every notice of the game
	UnsignedInt frame = 0;
	int mode = 0;          ///< 0 no notification, 1 the object revealed itself, 2 a detector found it
	Viewer viewer = OTHER;
	ObjectID object = INVALID_ID;
	Coord3D position{ 0.0f, 0.0f, 0.0f };
	bool hasDetector = false;
	Coord3D detectorPosition{ 0.0f, 0.0f, 0.0f };
	std::string evaEvent; ///< the viewer's Eva event ("" none)
};

// the Eva events of a reveal, by viewer
struct StealthRevealEvents
{
	std::string enemy, ally, owner;
};

namespace StealthReveal
{
// the template's three events (RW 0x81ACD7)
StealthRevealEvents templateEvents(const Object &object);
// records the reveal for the local player; without one, or with mode 0, nothing
void note(GameLogic &logic, const Object &object, const Object *detector, int mode, const StealthRevealEvents &events);
} // namespace StealthReveal
