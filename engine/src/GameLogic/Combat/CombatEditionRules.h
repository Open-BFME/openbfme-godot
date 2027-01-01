// OpenBFME. GPL-3.0.
//
// The edition rules of combat and weapons (AGENTS.md rule 4, docs/EDITIONS.md): the one place where weapons, their nuggets, deaths in battle and attack orders
// differ between BFME2 1.06 and RotWK 2.01. GameLogic::edition() picks the row (the mounted data decides it). Every row was read in both game.dat files and
// cites both. BFME1 data keeps RotWK's rules (docs/BFME1.md, S-5017): its edition is RotWK201, so no row below changes it.
//
// Two combat rows were ported before this header and stay with their code: BezierProjectileBehaviorModuleData::preLandingRelationshipMask and
// AIAttackState::leavesGroupSpeedNearTarget.
//
// Compared and the same in both games, so no row (only field offsets, vtable slots, __LINE__ arguments, register choice, inlining or the length of a name list
// differ): the damage amount and every other step of DamageNugget::generateDamageInfo (RW 0x90E28C, BFME2 0x908120), the armour (28 / 27 damage types: RW
// 0x5D86F1, 0x5D86AC, BFME2 0x5D8E99, 0x5D8F1F), DamageFX (36 / 30 types: RW 0x762237), MetaImpactNugget's damage and arc (RW 0x910380, 0x910179; BFME2
// 0x909F3A, and 0x90A4A2 with the arc inlined), the rate of fire, range and pre-attack of Weapon, WeaponSet's choice (RW 0x6C99E2, BFME2 0x6C8C97), FiringTracker,
// the projectiles, the fire weapon behaviours and WeaponChangeSpecialPowerModule's own object. Object::doCommandButton lets a disabled object with status 0x66
// (SUMMONING_REPLACEMENT) act in RotWK (RW 0x697061 .. 0x69706C, BFME2 0x6967D5): BFME2 has no such status, so that step is never reached there.
#pragma once

#include "Common/GameEdition.h"

namespace CombatEditionRules
{
// RadiusDamageAffects SUICIDE: a DamageNugget that hits its own shooter kills it in RotWK, whatever the damage (RW 0x90E603 .. 0x90E61A: source id == victim id,
// WeaponTemplate + 0x110 bit 4, DamageInfo + 0x24 = 1). BFME2 reads the word, but goes from the ForceKillObjectFilter (BFME2 0x908469 .. 0x908493) straight to
// the fields (BFME2 0x908497): the shooter takes the nugget's damage
constexpr bool suicideWeaponKillsItsShooter(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// What a nugget does to a battalion. RotWK added AffectHordes to MetaImpactNugget (+ 0x175: RW 0x9100A3, 0x910128; its members' step RW 0x9109A9 .. 0x9109EC)
// and AffectHordeMembers to AttributeModifierNugget (+ 0x160: RW 0x90EB15 .. 0x90EB66) and ParalyzeNugget (+ 0x159: RW 0x90F193 .. 0x90F1E4). BFME2 has none of
// the three: a shock wave never takes a HORDE object (BFME2 0x909E76 .. 0x909E81), and the other two touch the object they hit alone (BFME2 0x908987, 0x908FA8).
// In both games a battalion itself hands a modifier list that is not LEVEL to its men (RW 0x870EB5, BFME2 0x86DBD8), so in BFME2 the men miss a LEVEL list, the
// AntiCategories and the paralysis
constexpr bool nuggetsCanReachHordes(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// ParalyzeNugget refuses a victim with status 101, IGNORE_PARALYZE_NUGGET, in RotWK (RW 0x90F0F4 .. 0x90F0FF). BFME2's list of statuses ends at 100, and its test
// starts with the common one (BFME2 0x908F1E)
constexpr bool paralyzeHasAnImmunityStatus(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// ParalyzeNugget's FreezeAnimation (+ 0x158) disables with type 11, USER_FROZEN, instead of 1, USER_PARALYZED (RW 0x90F356 .. 0x90F364). BFME2 has neither: always 1
constexpr bool paralyzeCanFreezeTheAnimation(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// SlowDeathBehavior's DoNotRandomizeMidpoint (+ 0x18E) puts the middle of the death at half its length without a draw (RW 0x86107E .. 0x8610A2). BFME2 always
// draws it between 0.35 and 0.65 of the length (BFME2 0x85E04A .. 0x85E08B)
constexpr bool deathMidpointCanBeFixed(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// WeaponChangeSpecialPowerModule used by a battalion (template + 0x115 bit 5, HORDE): RotWK gives every man the weapon set flags, the modifier, the pause and the
// model condition too (RW 0x8C8420: the contain's slot 0x108). BFME2 changes the object that has the module alone (BFME2 0x8C40BA has no HORDE test); the men
// get the modifier there too, from the battalion itself (see above)
constexpr bool weaponChangeReachesHordeMembers(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// WeaponFireSpecialAbilityUpdate's model condition (WhichSpecialWeapon) is passed to the men of a battalion in RotWK, when it starts (RW 0x895F4A .. 0x895FBF) and
// ends (RW 0x8960B6 on). BFME2 sets and clears it on the object alone (BFME2 0x89288C .. 0x8928BF, 0x892971 .. 0x8929C9)
constexpr bool specialWeaponConditionReachesHordeMembers(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// The search for a target passes over a WALL_SEGMENT (KindOf 189) that cannot attack (KindOf 3) in RotWK (RW 0x700C55 .. 0x700C68). BFME2 goes from the open gate
// test straight to what the candidate holds (BFME2 0x6FF5F9): a plain wall piece is a target like any other
constexpr bool targetSearchPassesOverPlainWalls(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// A player's attack-move matches the speeds of the group (RW 0x77AAEB .. 0x77AAEE -> 0x77005F), and his next move, attack or weapon order frees them again (RW
// 0x76FD04, by 0x77A342). In BFME2 those orders end where the group has taken them, with neither step: attack-move BFME2 0x778584 / 0x778596, move 0x779693, force
// move 0x778608, attack and weapon 0x777EDB and 0x777F55, forced attack on the ground 0x778A65; it has no counterpart of RW 0x76FD04
constexpr bool ordersMatchAndFreeGroupSpeeds(GameEdition e)
{
	return e == GameEdition::RotWK201;
}
} // namespace CombatEditionRules
