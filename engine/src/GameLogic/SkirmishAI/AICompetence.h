// OpenBFME. GPL-3.0.
//
// AICompetence (Commander v2; OpenBFME, not a port): how well one unit's weapon hurts another, from the game's own damage pipeline. The counter table of the
// commander is computed from the loaded data here, so a mod's units need no entry anywhere.
//
// Taken over from the v1 commander's layer: the effect percentage and its tiers. NOT taken over: v1's rules that corrected the retail AI's orders (target search,
// power aiming, withdrawal, weak shots). They hook into the retail AI's own files, which Commander v2 does not drive.

#pragma once

class Object;

namespace AICompetence
{
constexpr int kWeakPercent = 35;    ///< a shot doing less than this of its nominal damage is weak (arrows against stone)
constexpr int kStrongPercent = 150; ///< this much or more is a counter

enum class Tier
{
	Weak,
	Normal,
	Strong
};

// the percentage of one shot's nominal damage `victim` takes from the best of `attacker`'s weapons that can hurt it: the victim's current armour
// (BodyModuleInterface::estimateDamage) times the first DamageScalar of the weapon's first damage nugget whose filter lets the victim through. -1: no weapon of the
// attacker applies. A HORDE is represented by its first living member. Flank, height and other nuggets of the same weapon are left out
int effectPercent(Object &attacker, Object &victim);

inline Tier tierOf(int percent)
{
	return percent < kWeakPercent ? Tier::Weak : (percent < kStrongPercent ? Tier::Normal : Tier::Strong);
}
} // namespace AICompetence
