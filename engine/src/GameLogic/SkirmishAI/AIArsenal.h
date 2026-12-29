// OpenBFME. GPL-3.0.
//
// AIArsenal (Commander v2; OpenBFME, not a port): what a unit is good for in a fight, from its templates alone: how many men, how much each can take of every kind of
// damage, how hard, how far and how often he strikes. With it the commander compares units it could buy, before one of them exists, against units it has seen.
//
// Read from the data: the horde's payload, the bodies' health, the armour and weapon sets that the held upgrades switch on (WeaponSetUpgrade, ArmorUpgrade,
// MaxHealthUpgrade), the weapons' nuggets with their warheads, scalars and timing, the locomotor's speed and the crush levels; all of it as a rider's for a man
// who is mounted when he is made. Left out: abilities (also getting on a horse), who leads them, knock-back, terrain, formations.
//
// The four numbers the data cannot tell (how many men a blast hits, how many reach the enemy in a melee, how often a rider tramples) are in AIArsenalTuning, fitted by
// tools/ai_v2/duel against fights the engine played; the game uses the defaults.
//
// No simulation state. Integers: a pure function of the data.

#pragma once

#include "Common/Upgrade.h"
#include "GameLogic/BitFlags.h"
#include "GameLogic/Damage.h"

#include <array>
#include <vector>

class AICatalog;
class ArmorTemplate;
class DamageNugget;
class GameLogic;
class ThingTemplate;
class UpgradeModuleData;
class WeaponTemplate;

// what the data cannot tell
struct AIArsenalTuning
{
	int menApart = 32;       ///< world units between two men a blast can hit
	int meleeShare = 600;    ///< per mille of a horde's men who reach the enemy in a melee, however many they are
	int trampleFrames = 50;  ///< between two men a rider runs over
	int freeShots = 600;     ///< per mille of the enemy's way through the range that counts as unanswered
	int burstsAt = 350;      ///< per mille of a building's radius: how far from its middle a projectile bursts on its walls
};

class AIArsenal
{
public:
	typedef AIArsenalTuning Tuning;

	struct Hurt
	{
		const DamageNugget *nugget = nullptr;
		int milli = 0;      ///< a thousandth of a hit point, each blow
		bool flies = false; ///< a projectile brings it
	};
	// what levels and upgrades add (AttributeModifier)
	struct Bonus
	{
		std::array<int, DAMAGE_NUM_TYPES> armor{}; ///< per mille taken off each kind of damage
		int damageAdd = 0;                         ///< thousandths of a hit point, each blow
		int damage = 1000, rate = 1000;            ///< per mille
		int healthAdd = 0, health = 1000;
	};
	struct Weapon
	{
		std::vector<Hurt> hurts;
		int cycle = 1; ///< tenths of a frame from one blow to the next
		int range = 0;
		int minRange = 0; ///< MinimumAttackRange (0 if none)
		int scatter = 0;  ///< ScatterRadius (0 if pinpoint)
		bool melee = false, ground = true, structures = false, airborne = false;
		KindOfMaskType onlyAgainst{}, preferred{};
		bool choosy = false; ///< onlyAgainst counts
	};
	struct Man
	{
		const ThingTemplate *tmpl = nullptr;
		int count = 0;
		int health = 0;
		int radius = 0; ///< of a building
		const ArmorTemplate *armor = nullptr;
		Bonus bonus;
		std::vector<Weapon> weapons;
		std::vector<Hurt> trample;      ///< his CrushWeapon
		std::vector<Hurt> crushRevenge; ///< his CrushRevengeWeapon
		int crusher = 0, crushable = 0;
		bool crushOnlyWhileCharging = false;
		bool hasCrushRevenge = false;
	};
	struct Fighter
	{
		bool evil = false; ///< its player's side, for the warheads that ask
		std::vector<Man> men;
		int cost = 0;
		int speed = 0; ///< world units in 100 frames
		int range = 0; ///< of most of its men
		bool structure = false;
		int health() const;
	};

	// `held`: the upgrades it has, its player's included; `evil`: its player's side; `rank`: its experience level
	static Fighter read(GameLogic &logic, const ThingTemplate &tt, const UpgradeMaskType &held, bool evil, int rank = 1);
	static bool switchedOn(const UpgradeModuleData &module, const UpgradeMaskType &held); ///< by the upgrades it waits for
	// The two are always enemies.
	// hit points (thousandths) all men of `a` take from `b` in a frame, `b`'s numbers not limited by its size
	static long long damagePerFrame(GameLogic &logic, const Fighter &a, const Fighter &b, const Tuning &tuning = {});
	// weapon-only damage per frame (thousandths of HP), respecting MinimumAttackRange when `dist >= 0` and excluding trample
	static long long weaponDamagePerFrame(GameLogic &logic, const Fighter &a, const Fighter &b, int dist = -1, const Tuning &tuning = {});
	// one clean crush pass of `a` through `b` (whole HP; 0 if `a` cannot safely crush `b` or `b` has CrushRevenge)
	static long long tramplePassDamage(GameLogic &logic, const Fighter &a, const Fighter &b, const Tuning &tuning = {});
	// crush-revenge damage (whole HP) inflicted by `victim` onto `crusher` when `crusher` collides frontally with `victim`
	static long long crushRevengeDamage(GameLogic &logic, const Fighter &victim, const Fighter &crusher, const Tuning &tuning = {});
	// how `a` does against `b` when equal money meets: 1000 even, more is better, kLeast .. kMost
	static int trade(GameLogic &logic, const Fighter &a, const Fighter &b, const Tuning &tuning = {});
	static constexpr int kLeast = 50, kMost = 20000;
	// Per mille: what a unit does in a battle against what it does in a duel. In a battle the men with long weapons strike over the others, and those who shoot do so all
	// the time and are hardly reached. The harm done for each resource in 900 filmed matches (47 templates on one side, 67 on the other) is what the duel says times
	// 1 + range / 100 (`worth` = 1000 for every 100 world units): without the range the duel explains nothing of it, with it 70 %.
	static int fromAfar(const Fighter &fighter, int worth);
	static constexpr int kFarthest = 500; ///< world units: more range than that is worth no more
};
