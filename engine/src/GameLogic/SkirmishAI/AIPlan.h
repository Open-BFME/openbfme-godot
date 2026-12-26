// OpenBFME. GPL-3.0.
//
// AIPlan (Commander v2; OpenBFME, not a port): the numbers of the commander that are tuned, not computed. Everything else it knows about a faction comes from
// the loaded data. State of the brain: hashed and saved with it, so two commanders with different plans can play each other.

#pragma once

#include <vector>

struct AIPlan
{
	// the economy
	int firstFarms = 0;          ///< so many before the first production building, which then comes at once
	int buildAhead = 120;        ///< seconds that AIBuildOrder plays in its head
	int buildFuture = 1500;      ///< thousandths of a minute after them whose income counts
	int buildRisk = 10000;       ///< per mille: what enemies whom no soldier meets burn in a minute, for each resource they are worth
	int buildFight = 300;        ///< per mille: what a soldier is worth in a minute in which there is somebody to fight
	int farmFear = 1000;         ///< per mille: how much a farm that was burned in the last minutes takes from what the next one is taken to earn
	int mostFarms = 30;          ///< no more than that
	int turnover = 0;            ///< per mille: how much of the room that our fallen soldiers left in the last minutes is taken to come again, for what more production buildings are worth, which are then counted only if they have something to make; 0: only the room there is
	int shooters = 450;          ///< per mille of the worth of those who fight hand to hand: with fewer who shoot than that these are worth more, with half as many again and more the others are
	int shootMore = 1150;        ///< per mille: so much more
	int callShooters = 0;        ///< 1: a battalion that a unit of ours can call counts as one that shoots when it does; 0: as the unit
	int lineShare = 0;           ///< per mille of the income that the production buildings have to be able to use before another farm is built
	int towers = 0;              ///< on the fortress, when the base is in danger; no run has shown that they pay
	int guardFrom = 800;         ///< the first resources earned that nobody has soldiers from yet
	int armyShare = 600;         ///< per mille of the income that the army is taken to get
	int laterShare = 400;        ///< per mille of the army's part that is saved for upgrades, heroes and better buildings while they are worth more than units
	int pointHorizon = 1700;     ///< frames of army money that the free command points should last for; when they do not, they have a price
	int commandPointWorth = 1200; ///< per mille of that price
	int workers = 5;             ///< no more than that
	int caution = 280;           ///< per mille of a site's worth that is lost halfway to the enemy
	int reach = 2400;            ///< how far from home it builds
	int danger = 500;            ///< no worker goes nearer to a known enemy
	int workerFear = 250;        ///< an enemy this near sends a worker home
	int payThere = 1;            ///< 1: a worker goes to the place first, and the building is paid when he is there; 0: it is paid when he sets out
	int gap = 50;                ///< the way left open around a production building
	// the army
	int variety = 1000;          ///< per mille: how much less another production building of the same kind is worth
	int armyHorizon = 1800;      ///< frames of army money that a purchase for later is weighed over
	int heroReserve = 200;       ///< frames before a hero can be paid the barracks begin to leave him room
	int heroWorth = 1300;        ///< per mille: a hero's abilities, levels and return from death, which the fight model does not see
	int heroNext = 550;          ///< per mille: a hero's worth when we have one already
	int heroFade = 400;          ///< per mille: how much less for each one more
	int heroWait = 0;            ///< frames until battle has made room for one command point of a hero when no farm will; 0: he is not waited for
	int overflow = 0;            ///< per mille of what the production buildings can use in a minute: money beyond that goes into whatever makes the army better, and room is made for a hero; 0: only into what is worth more than soldiers
	int fullFrom = 0;            ///< fewer free command points than that: no more soldiers fit, so money is saved even when the enemy presses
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
	int spellIndustry = 3000;       ///< a power that raises for good what the farms in its circle pay: it is cast where that is most, as soon as it can be; 0: spellEconomy, and cast on any farm
	int healWorth = 500;         ///< resources of damage within its circle that a healing power is cast for
	// the war
	int foeMemory = 300;         ///< frames a squad that left sight still counts in full
	int foeFade = 2700;          ///< and those after which it does not count any more
	int foeFar = 500;            ///< per mille of the enemies across the map who come to a fight
	int foeShare = 650;          ///< per mille of what we earned that an enemy is taken to have spent on soldiers
	int foeEarns = 1000;            ///< per mille: how far his income is taken to follow the farms that he has or can have, instead of being ours
	int foeMost = 8000;          ///< resources: more soldiers than that nobody has
	int attackLeft = 350;        ///< per mille of the host that must be left of a fight it looks for
	int fullEase = 700;          ///< per mille of attackLeft that is enough when no more soldiers fit into the command points
	int nerve = 400;            ///< per mille of the enemies nobody has seen that count while the host is on its way: only what it meets turns it round, not a guess that was there when it set out
	int patience = 1500;            ///< per mille: what a fight at the heart of the base that will be lost has to cost the enemy of what it costs us; else everybody waits at the fortress for more. 0: they always fight
	int retireLeft = 250;        ///< per mille: a fight that leaves less is given up, unless it costs the enemy more
	int lossWorth = 1200;        ///< per mille: our own soldiers against his
	int parity = 2000;           ///< per mille of the army the enemy is taken to have: so many soldiers are needed when he can be here
	int finish = 0;              ///< per mille of the soldiers the enemy is taken to have: with so many the army goes for the buildings that keep him in the game before anything else, and takes greater losses for them; 0: never
	int razeFast = 0;            ///< seconds: engines are bought until the whole army razes those buildings in that time; 0: two or three engines are enough
	int killWorth = 400;         ///< per mille: soldiers against buildings, when places to attack are compared
	int countWorth = 2000;       ///< per mille of its price: a building that keeps the enemy in the game
	int farmWorth = 1500;        ///< per mille of its price
	int unknownWorth = 4000;     ///< resources: a start position nobody has looked at
	int flagFuture = 4000;       ///< thousandths of a minute whose income a flag that pays is worth
	int flagDares = 800;         ///< per mille of its own worth: the enemies and creeps near it that a squad on its way to such a flag risks
	int flagParty = 1;           ///< squads that go for the same flag that pays at most: as many as win the fight with those who are known to be there; 1: one goes when hardly anybody is
	int grab = 0;                ///< 1: when the army is at the flag it went for, one of its squads takes it, whatever goes on at home; 0: only while no enemy is at a building of ours
	int lairWorth = 300;         ///< resources
	int lairGuards = 500;        ///< resources: who is taken to live in one
	int creepWorth = 1000;       ///< per mille of killWorth: those who live there, against soldiers of the enemy
	int raidShare = 350;         ///< per mille of the army that is out alone, a squad each, to burn farms
	int raiders = 4;             ///< and no more squads than that
	int raidParty = 1;           ///< squads that go for the same farm at most
	int raidSum = 0;             ///< 1: a raid goes on while the farm is worth more than what the squads are taken to lose until it has fallen; 0: raidDares alone decides
	int raidDares = 1600;        ///< per mille of its own worth: the enemies beside its way that such a squad risks. The farm is worth more than the squad
	int guardReach = 600;        ///< an enemy this near to a building of ours is a threat to it
	int guardLeft = 600;         ///< per mille of the squads sent to meet some of them that must be left of the fight; more go until it is so
	int guardMost = 500;         ///< per mille of the army: when that much is enough against those at home, the rest goes on
	int crowd = 0;               ///< 1: a fight at buildings is thought through with the room there is around them; 0: as if everybody found some
	int regret = 0;              ///< seconds: so long nobody goes back to a place where the fight was lost or given up, unless with many more; 0: at once
	int steady = 0;              ///< 1: a defence outside the heart of the base goes on while it costs the enemy enough, and once given up it takes a clear win to begin it again; 0: every look decides anew
	int swap = 1;                ///< 1: when what waits at home is twice the host, it is the host, and those outside come home; 0: it waits for them
	int mass = 600;              ///< per mille of all the soldiers (but raiders and scouts) that must be with the host before it goes for anything; the others are waited for
	int fightShare = 2000;       ///< per mille of the enemies' worth: with so many against them the others go on razing
	int razeHold = 1400;         ///< per mille: the building a squad razes against the others it could go for; with more than 1400 nobody takes its place there either
	int razeCrew = 3;            ///< squads with swords at one building; the others look for another
	int fightHold = 0;           ///< world units: so much nearer to the enemies than the others are they who raze before they are called to the fight
	int kept = 0;                ///< resources for the next squads: when soldiers are wanted and no building is free to make them, what is above this buys another building, a farm or a worker; 0: it all waits
	int tempo = 0;               ///< 1: soldiers who are cheap for what they do but keep their building busy for long are worth only what it can make of them; 0: money alone counts
	int together = 0;            ///< 1: squads that beat a raid only side by side meet in front of it before they strike; 0: each goes for it by itself, or nobody does
	int marginal = 0;            ///< 1: squads that are sent to a farm cost what the others gain less without them; 0: their share of what all could win elsewhere
	int homeWorth = 1000;        ///< per mille: what the enemy razes outside the base while the host could win something elsewhere
	int workerWorth = 0;         ///< per mille of its price: one of his workers, for squads that raze or raid near it; 0: they are let alone
	int doubt = 60;               ///< seconds since his base was in sight after which somebody has a look at it when the host finds nothing to win; 0: nobody does
	int revisit = 30;             ///< seconds since the place where he lived was in sight after which the host goes there again while no building that keeps him in the game is known; 0: never
	int columnWorth = 1800;       ///< resources: reinforcements go out together
	int engineColumn = 0;         ///< and fewer with an engine made to break buildings, while the army has none; 0: as many

	static constexpr int kMost = 100000; ///< every number is 0 .. this
	struct Field
	{
		const char *name;
		int AIPlan::*value;
	};
	static const std::vector<Field> &fields();
};
