// OpenBFME. GPL-3.0.
//
// AIPlan (Commander v2; OpenBFME, not a port): the numbers of the commander's economy that are tuned, not computed. Everything else it knows about a faction comes from
// the loaded data. State of the brain: hashed and saved with it, so two commanders with different plans can play each other.

#pragma once

#include <vector>

struct AIPlan
{
	// the economy
	int openingFarms = 8;        ///< before the army gets more than its guard
	int guardShare = 200;        ///< per mille of all it earned: soldiers worth that much come before everything else. An enemy nobody has seen may have as many
	int guardFrom = 800;         ///< the first resources earned that nobody has soldiers from yet
	int guardHaste = 600;        ///< per mille of the income that goes to units while the guard is not complete
	int armyShare = 600;         ///< per mille of the income after the opening
	int laterShare = 400;        ///< per mille of the army's part that is saved for upgrades, heroes and better buildings while they are worth more than units
	int farmHorizon = 2800;      ///< frames in which a farm must have paid off
	int farmGain = 1500;         ///< per mille of its price that it must earn in them
	int pointHorizon = 1700;     ///< frames of army money that the free command points should last for; when they do not, they have a price
	int commandPointWorth = 1200; ///< per mille of that price
	int workers = 3;
	int patience = 20;           ///< seconds a building that could be paid waits for a free worker before another is hired
	int caution = 120;           ///< per mille of a site's worth that is lost halfway to the enemy
	int reach = 2000;            ///< how far from home it builds
	int danger = 250;            ///< no worker goes nearer to a known enemy
	int gap = 50;                ///< the way left open around a production building
	// the army
	int factoryLoad = 1100;      ///< per mille: the part of its production buildings' capacity that the army's income may fill before another is built
	int armyHorizon = 1800;      ///< frames of army money that a purchase for later is weighed over
	int heroReserve = 200;       ///< frames before a hero can be paid the barracks begin to leave him room
	int heroWorth = 1300;        ///< per mille: a hero's abilities, levels and return from death, which the fight model does not see
	int coverBase = 1500;        ///< resources of an average army that are taken as there: how fast variety starts to matter
	int priorWorth = 3000;       ///< resources of seen enemies that count as much as the guess about the unseen
	int structureShare = 150;    ///< per mille of the army's worth that is measured against buildings
	// the spell book: per mille, what a spell point is worth in a power of each class
	int spellHeal = 900;
	int spellRebuild = 400;
	int spellBuff = 1000;
	int spellStrike = 900;       ///< summoned fighters and volleys
	int spellSiege = 950;
	int spellSky = 800;          ///< whole-map weather
	int spellGround = 500;
	int spellEconomy = 1000;
	int spellHarm = 700;         ///< against the enemy's buildings' work
	int spellSight = 200;
	int spellOther = 500;
	int healWorth = 500;         ///< resources of damage within its circle that a healing power is cast for

	static constexpr int kMost = 100000; ///< every number is 0 .. this
	struct Field
	{
		const char *name;
		int AIPlan::*value;
	};
	static const std::vector<Field> &fields();
};
