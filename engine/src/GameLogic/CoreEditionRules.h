// OpenBFME. GPL-3.0.
//
// The edition rules of the engine core (AGENTS.md rule 4, docs/EDITIONS.md): the one place where objects, scores, the logic random numbers and Create-a-Hero
// powers differ between BFME2 1.06 and RotWK 2.01. GameLogic::edition() picks the row (the mounted data decides it). Every row was read in both
// game.dat files and cites both. BFME1 data keeps RotWK's rules (docs/BFME1.md, S-5017): its edition is RotWK201, so no row below changes it.
//
// docs/EDITIONS.md, "Engine core", lists what was compared and behaves the same, and the differences that no BFME2 game can reach.
// Different, in code the port does not have or that other files own: the size of the computer's team pool (S-7960) and the fifth War of the Ring lobby rule (S-7961).
#pragma once

#include "Common/GameEdition.h"
#include "Common/RandomValue.h"

#include <string>
#include <vector>

namespace CoreEditionRules
{
// Object::defect (RW 0x699368, BFME2 0x698979), after the new owner's upgrades are applied. RotWK then clears the three ATTACKING model conditions
// (RW 0x69948B .. 0x6994CB) and five attack statuses (RW 0x6994D0 .. 0x6994FD). BFME2 returns right after the upgrades (0x698A97, 0x698A9C): a unit that changes
// sides in the middle of an attack keeps them until its own AI clears them
constexpr bool defectClearsAttackState(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// Object::initObject (RW 0x693D0C, BFME2 0x6934E7): the kinds that take a player's "HandicapPercent<n>" modifier. RotWK added SHIP (RW 0x6940D2 .. 0x6940D9);
// BFME2's last test is HERO (0x6938A4 .. 0x6938AB)
constexpr bool handicapAppliesToShips(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// The favourite unit of the score screen. RotWK counts mines: in the caller's mask (RW 0x9CE112 -> RW 0x9CD60C) and in the kind test (RW 0x79E30C), and leaves
// out laid mines and monster hordes (RW 0x79E315, RW 0x79E31E). BFME2 has none of the three (the mask 0x9BECC1 -> 0x6618FA, the test 0x79BE0F .. 0x79BE18)
constexpr bool favoriteUnitCountsMines(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// The 15 power slots of a Create-a-Hero. BFME2 reads them up to the first empty one, in the level chain (CreateAHeroHero::RegisterExperienceLevels, BFME2
// 0x8082F5 .. 0x8082FC) and in the rank command set (UpdateCommandSet, BFME2 0x807833 .. 0x80783A): a power after a gap is neither unlocked nor shown.
// RotWK reads all 15 and skips the empty ones (RW 0x80AB3F .. 0x80AB50, RW 0x80A0D5 .. 0x80A0E8).
// The chain's order differs with it: BFME2 lists the levels that unlock a power first and the plain ones after them (0x808302 .. 0x8083C4), RotWK goes level by
// level (RW 0x80ABEC .. 0x80ACA8). The last entry is the one a hero's bounty is measured against (RW 0x689045, BFME2 0x688940)
constexpr bool heroPowersEndAtFirstEmptySlot(GameEdition e)
{
	return e == GameEdition::BFME2_106;
}

// ActionManager::canDoSpecialPowerAtLocation for SPECIAL_TOGGLE_MOUNTED, SPECIAL_BALROG_WINGS and SPECIAL_GIMLI_LEAP: both games refuse a cliff (TheTerrainLogic
// vslot 0x50: RW 0x82E19A, BFME2 0x81D7A0). RotWK also refuses a cell the map marks as impassable to players (vslot 0x58, RW 0x82E1BB); BFME2 goes on (0x81D7AB)
constexpr bool powerAvoidsCellsImpassableToPlayers(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// DamageFilteredCreateObjectDie::onDie, a death by the instant damage type whose killer no longer exists. RotWK still removes the body
// (RW 0x889307 -> RW 0x88932F); BFME2 leaves it to die as usual (0x886066 -> 0x8860E2)
constexpr bool instantDeathRemovesBodyWithoutKiller(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// Is `a` the generator a clean game of this edition draws its logic numbers from? BFME2 1.06's is the six word carry chain: randomValue 0x633EC3, seedRandom
// 0x633F3A, read in the clean 1.06 game.dat. RotWK's stays open (S-080): the RotWK game.dat at hand is a patched one (S-001), and RW 0x6D315D holds another generator
constexpr bool logicRandomIsProven(GameEdition e, RandomAlgorithm a)
{
	return e == GameEdition::BFME2_106 && a == RandomAlgorithm::ZH_CarryChain;
}

// The core differences that are not ported, for a game's stop list (GameLogic::report)
inline std::vector<std::string> stopLines(GameEdition e)
{
	std::vector<std::string> out = {
		"[S-7960] teams: the computer's pool of team prototypes has no size limit here. RotWK's holds 80 (RW 0x7A62C9, RW 0x7A643D), BFME2 1.06's 40 (BFME2 0x7A3008, 0x7A317C); with no free one "
		"a tactic does not start (RW 0x8F22A7 -> RW 0x8F230E)",
	};
	if (e == GameEdition::BFME2_106)
	{
		out.push_back("[S-7961] War of the Ring lobby: BFME2 1.06 has four combo rules (BFME2 0x959F8D), RotWK added the victory type as a fifth (RW 0x960A55); the rules tables here are RotWK's, so a "
					  "BFME2 game shows and sends that row too");
	}
	return out;
}
} // namespace CoreEditionRules
