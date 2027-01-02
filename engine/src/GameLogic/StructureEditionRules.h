// OpenBFME. GPL-3.0.
//
// The edition rules of castles and structures (AGENTS.md rule 4, docs/EDITIONS.md): the one place where building, production exits and gates differ between
// BFME2 1.06 and RotWK 2.01. GameLogic::edition() picks the row (the mounted data decides it). Every row was read in both game.dat files and cites both.
// BFME1 data keeps RotWK's rules (docs/BFME1.md, S-5017): its edition is RotWK201, so no row below changes it.
//
// Compared and the same in both games, so no row (only field offsets, vtable slots, __LINE__ arguments and register choice differ):
//   CastleBehavior (RW 0x79A901 / 0x79C265 / 0x79CF2A / 0x7987EE, BFME2 0x7983D4 / 0x799D54 / 0x79AA0E / 0x796311), CastleMemberBehavior, CastleUpgrade (RW 0x8BA9EC / 0x8BAAC0,
//   BFME2 0x8B68B6 / 0x8B698A), FoundationAIUpdate, GettingBuiltBehavior, RebuildHoleBehavior (RW 0x8868BC, BFME2 0x883645), StructureBody, StructureToppleUpdate,
//   StructureCollapseUpdate, GateOpenAndCloseBehavior (RW 0x89BF53, BFME2 0x898798), WallUpgradeUpdate (RW 0x8AE941, BFME2 0x8AB246) and
//   BuildAssistant::moveObjectsForConstruction (RW 0x797465, BFME2 0x794FA7: line numbers only).
// Different, in code the port does not have yet: the wall span between two standing hubs (S-7910).
#pragma once

#include "Common/GameEdition.h"

#include <algorithm>

namespace StructureEditionRules
{
// The last horde member has left a building with a rally point (QueueProductionExitUpdate::releaseLastExit). Both games store the rally point in the horde
// (slot 0x244: RW 0x8A3D1D, BFME2 0x8A0665). RotWK then also orders the horde there at once (RW 0x8A3D23 .. 0x8A3D32). BFME2 gives no order: the horde stands
// until its men have walked out to their places, and HordeAIUpdate::update then takes the stored point and gives the order (BFME2 0x89ABEB .. 0x89AC28). Where the
// building returns the men to formation itself (UseReturnToFormation, BFME2 0x8A0547 as RW 0x8A3C4A), it only waits for the last man to be out of the door
constexpr bool hordeMarchesToRallyAtOnce(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// BuildAssistant::buildObjectNow completes a KindOf HORDE object without its producer, so that the horde makes its InitialPayload in the call
// (RW 0x7979D4 .. 0x797A02). BFME2 goes from the end of the placement (BFME2 0x795511) straight to onBuildComplete: its horde keeps the producer
constexpr bool buildCompletesHordeWithoutProducer(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// The command set slots that BuildAssistant scans: for a Sell button (RW 0x793D8E `cmp edi, 0x21`, BFME2 0x7919CB `cmp edi, 0x20`) and for a button that
// offers a template or a revival (isPossibleToMakeUnit, one loop: RW 0x7950E2 0x21, BFME2 0x792C81 0x20). `rotwkSlots` is RotWK's bound at the site
constexpr int kCommandSetSlotsBfme2 = 32;
constexpr int commandSetSlots(GameEdition e, int rotwkSlots)
{
	return e == GameEdition::BFME2_106 ? std::min(rotwkSlots, kCommandSetSlotsBfme2) : rotwkSlots;
}

// AIGateUpdate::update, an open gate with none of its allies in the trigger box: RotWK closes it (RW 0x8B4DA6 .. 0x8B4DB6); BFME2 only closes it on an enemy in
// the box (module + 0x2C: BFME2 0x8B0C9E `cmp [esi + 0x1C], ebx` / 0x8B0CA1 `jle`)
constexpr bool aiGateClosesWithoutEnemy(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// Object::teleportTo(pos, keepAI = 0), which foundations and production exits place objects with, idles the AI. RotWK: as the AI's order (source 2) only while the
// object IS_LEAVING_FACTORY, else as a player's (source 0) (RW 0x696EE3 .. 0x696EF7). BFME2: always the AI's (BFME2 0x69668B `push 2`)
constexpr bool teleportIdleIsAlwaysTheAIs(GameEdition e)
{
	return e == GameEdition::BFME2_106;
}
} // namespace StructureEditionRules
