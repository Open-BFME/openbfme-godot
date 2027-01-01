// OpenBFME. GPL-3.0.
//
// The economy's edition variant (docs/EDITIONS.md): the one place where the rules for money, command points, costs and production differ between
// BFME2 1.06 and RotWK 2.01. GameLogic::edition() picks the row (the mounted data decides it). Every row was read in both game.dat files; the addresses
// are virtual addresses (ImageBase 0x00400000) of the differing instructions. Economy code that is the same in both games has no row here.
#pragma once

#include "Common/GameEdition.h"

namespace EconomyEditionRules
{
// Command points, the solo or the multiplayer numbers. RotWK (RW 0x6A7C86) asks its own test (RW 0x6254A1, no in a Living World battle) and then splits by
// the game kind (RW 0x6A7CD6: kind 3 takes the MP2 .. MP8 pair of the live player count, any other kind the MP2 pair). BFME2 (0x6A71BC) has neither: the
// plain multiplayer test (BFME2 0x63C6FD at 0x6A71F9, the twin of RW 0x625456) alone picks the pair of the live player count
constexpr bool commandPointsSplitByGameKind(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// AutoDepositUpdate's income. RotWK (RW 0x89DC9C .. 0x89DCE5) keeps amount * bonus * the multiplayer multiplier as a float and truncates once. BFME2
// (0x89A4E3 .. 0x89A53A) truncates amount * bonus to a whole number first and truncates again after the multiplier, so it can pay 1 less
constexpr bool autoDepositTruncatesBeforeMultiplier(GameEdition e)
{
	return e == GameEdition::BFME2_106;
}

// A CREATE_A_HERO built at its own cost also costs its powers in RotWK (RW 0x73C28F .. 0x73C2DA in ThingTemplate::calcCostToBuild). BFME2's function
// (0x73A69A) has no such block: the hero costs its template's BuildCost
constexpr bool createAHeroCostsItsPowers(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// A dead CREATE_A_HERO's revival costs its build cost * HeroRevivalDiscount / 100 in RotWK (RW 0x780F21 .. 0x780F5E). BFME2 (0x77EA7B .. 0x77EA82, the
// same function 0x77E94A) keeps the cost of the RespawnUpdate's rule, as for every other hero
constexpr bool createAHeroRevivalIsDiscounted(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// What a PRODUCTION attribute modifier does to a producer's queue. RotWK adds the modifier to the entry's progress every frame (RW 0x8A1EBC .. 0x8A1EE9).
// BFME2 counts whole frames (0x89E6D8) and divides the entry's total time by the modifier, truncated (0x89CDBC .. 0x89CDE8)
constexpr bool productionModifierDividesTotalTime(GameEdition e)
{
	return e == GameEdition::BFME2_106;
}

// Which entry of a queue runs. RotWK looks first for one that has already produced a part of its units (RW 0x8A0732 .. 0x8A0752). BFME2 (0x89CFEB) has no
// such pass: a dozer, or a hero that is ready, goes in front of a half finished entry
constexpr bool startedQueueEntryGoesFirst(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// RotWK keeps the money spent on a producer's OBJECT upgrades on the object (RW 0x8A1106 .. 0x8A111D, Object + 0x340). BFME2's queueUpgrade
// (0x89D867) stores nothing for them
constexpr bool objectRemembersUpgradeCost(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// An object's command points when its owner changes. RotWK moves them in every change (Object::onCapture, RW 0x696F2D .. 0x696F47: not for a temporarily
// defected object, and not what it contains). BFME2's onCapture (0x6966A0) leaves them with the old owner. Only three places move them there, each with all the
// object contains (0x690DE1 .. 0x690E1B): transferAssetsFromThat (0x6AEBE7 .. 0x6AEBF8), a team given to a player (0x79D9AE .. 0x79D9C9) and the script action
// that gives a unit to a player (0x7BD8E6 .. 0x7BD8F9)
constexpr bool ownerChangeMovesCommandPoints(GameEdition e)
{
	return e == GameEdition::RotWK201;
}
} // namespace EconomyEditionRules
