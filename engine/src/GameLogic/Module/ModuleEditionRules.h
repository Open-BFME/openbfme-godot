// OpenBFME. GPL-3.0.
//
// The edition rules of the special power, special ability, upgrade, body, die, create, damage and aura modules (AGENTS.md rule 4, docs/EDITIONS.md): the one
// place where they differ between BFME2 1.06 and RotWK 2.01. GameLogic::edition() picks the row (the mounted data decides it). Every row was read in both
// game.dat files and cites both. BFME1 data keeps RotWK's rules (docs/BFME1.md, S-5017): its edition is RotWK201, so no row below changes it.
//
// Three more rows from this audit were ported in earlier commits and stay with their own headers: AttributeModifierPool::restoreMapConditions (SNOW / NIGHT,
// RW 0x8058F9, BFME2 0x803CA8), CoreEditionRules::instantDeathRemovesBodyWithoutKiller (DamageFilteredCreateObjectDie, RW 0x889307, BFME2 0x886066), and
// CoreEditionRules::powerAvoidsCellsImpassableToPlayers (ActionManager landing cells, RW 0x82E1BB, BFME2 0x81D7AB).
//
// Compared and the same in both games, so no row (only field offsets, vtable slots, __LINE__ arguments, register choice, and the sizes of the upgrade mask, 36 /
// 32 words, and of the command sets, 33 / 32 slots, differ): every other function of the 172 module classes of these families, among them
//   SpecialAbilityUpdate's initiate (RW 0x852E8F, BFME2 0x8500A3), its data's defaults (RW 0x851909, BFME2 0x84EB54) and ToggleMounted's trigger
//   (RW 0x8B1690, BFME2 0x8ADF0B); SpecialPowerModule (RW 0x8980A3, 0x896E31; BFME2 0x89490F); RemoveUpgradeUpgrade (RW 0x8BC1B3, BFME2 0x8B8095: RotWK only
//   formats an error text for an unknown upgrade and drops it); ObjectCreationUpgrade (RW 0x8B82AB, BFME2 0x8B4130), GeometryUpgrade, the bodies, the auras,
//   RadiateFearUpdate, AutoHealBehavior's scan (RW 0x85589B, BFME2 0x8527E5) and the other die, create and damage modules.
// RotWK alone, with no row because no BFME2 game can reach it or the port does not have it: the 5 frame limit of BECOME_UNDEAD_ONCE (RW 0x889141, a damage sub
// type BFME2 does not know), the status SUMMONING_REPLACEMENT (RW 0x854F10), an ability's end reported to the record of its team (RW 0x853413 .. 0x853452 ->
// 0x7A1C0D; BFME2 0x8502CE has no such step), the special power interface's slot 0x5C (RW 0x654F8E, a text) and the body interface's slot 0x18 (RW 0x8C1D91).
#pragma once

#include "Common/GameEdition.h"

namespace ModuleEditionRules
{
// A special ability of the two capture types (0x1D, 0x1A) counts as in use from the start of its packing in RotWK (RW 0x851CE3 .. 0x851CFD), so an object that
// defects or gets a new power order breaks it off on the way. BFME2 has no such test: as any ability, it is in use once the object is within range (BFME2
// 0x84EF1B)
constexpr bool captureIsInUseOnTheWay(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// AutoHealBehavior's HealOnlyIfNotUnderAttack for a battalion that heals: RotWK asks the battalion for the newest hit on its men (RW 0x855571 .. 0x85559E, horde
// interface slot 0x26C). BFME2 reads the body of the healing object, battalion or not (BFME2 0x852519 .. 0x852551); hits on the men do not count
constexpr bool healerHordeCountsHitsOnItsMen(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// PlayerHealSpecialPower used without a target recharges once more after its heal in RotWK, whatever the power's gate said (RW 0x8CC5D2 .. 0x8CC5DC, interface
// slot 0x3C). BFME2 returns after the heal (BFME2 0x8C81AE .. 0x8C81B4): a paused or disabled power keeps its timer
constexpr bool healWithoutTargetRechargesAgain(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// ToggleMountedSpecialAbilityUpdate's MountedTemplate: the new object gets the team of the old one in RotWK (RW 0x8B1565 .. 0x8B156D), with its target, script
// name and last order (RW 0x8B1556 .. 0x8B1560, 0x8B1584 .. 0x8B158E, 0x8B1608 .. 0x8B165F; not ported, S-861). BFME2 goes from the health (BFME2 0x8ADE7D) to
// the selection and the timers (BFME2 0x8ADEFA): the new object stays in the default team of its player, where BuildAssistant made it
constexpr bool mountSwapKeepsTheTeam(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// UnitCost (SpecialPower + 0x80): RotWK refuses a power whose battalion has too few men (RW 0x82D622 .. 0x82D661, 0x82DA19 .. 0x82DA5C, 0x82E001 .. 0x82E041) and
// kills the men it costs when it triggers (RW 0x855042 .. 0x85513F, 0x85521F .. 0x855321). BFME2's template has no such field and its code no such step (BFME2
// 0x81CD14, 0x81D0D1, 0x81D654; 0x8521E3, 0x8522A4)
constexpr bool powersCanCostMen(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// TriggerModelCondition (SpecialAbilityUpdate + 0xC8): shown when the unpacking starts in RotWK (RW 0x853913 .. 0x853927). BFME2's startUnpacking has no such step
// (BFME2 0x8508B7)
constexpr bool unpackingShowsTriggerCondition(GameEdition e)
{
	return e == GameEdition::RotWK201;
}
} // namespace ModuleEditionRules
