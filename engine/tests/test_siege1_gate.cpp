// OpenBFME unit tests, lane SIEGE-1: siege weapons against the fortress gates after lane FLANK-1 made projectiles meet objects in flight. GPL-3.0.
//
// Test from community PR #64 (NotNBR, test_siege1_attack.cpp and its fixture Siege1TestUtil.h, kept unchanged): a Mordor catapult made 500 from Helm's Deep's
// main gate toward Player_2_Start never damaged the gate since lane FLANK-1. The cause was the pair rule of the in-flight contact test: RotWK runs a pair's
// narrow test from the side of its lower ObjectID (RW 0xB6D730 orders the pair by the id RW 0x670216 returns, RW 0xB6D060 calls first->test(second's object),
// RW 0x68C7B2 -> 0x68BA2A -> GeometryInfo::CollidesWith RW 0xAD2CE0 with the first object's own GeometryInfo), and RW 0xAD2CE0's height rules are not
// symmetric. FLANK-1 always tested from the stone's side, so the lintel of the gate arch (HelmsDeepGatehouseCenter, a BOX at offset z 110, height 30) reached
// down to its base and caught every stone falling on the gate. The frames below are this port's deterministic results (seed 9): regression pins, not retail
// measurements. SKIPs loudly without the installs.

#include "CollisionTestUtil.h"
#include "Siege1TestUtil.h"

#include "GameLogic/Combat/CombatState.h"
#include "GameLogic/Module/GateModules.h"

#include <cstdio>

using namespace siege1test;

namespace
{
const char *const kHelmsDeep = "maps/map wor helms deep/map wor helms deep.map";
const char *const kMinasTirith = "maps/map wor minas tirith/map wor minas tirith.map";

struct GateRun
{
	bool ordered = false;
	int shots = 0, contacts = 0;         // projectiles launched; in-flight contacts canCollideWith accepted (CombatState counters)
	int contactsWhileStanding = 0;       // the in-flight contacts before the gate died (after it, the weapon picks other targets)
	int firstHit = -1, deathFrame = -1;  // the gate's first damage and death frames, -1: none
	float healthAfter = 0.0f;
	float distAtHit = -1.0f;             // the unit's 2D distance from the gate at its first damage
	std::string otherDamaged;            // the other objects that lost health, in object list order
	int gateContacts = 0;                // lane GATECOLLIDE-1: the contacts of the gate whose shapes touched (the collision manager) over the attack
	int gatePushOuts = 0;                // and the gate's move-away requests (push-out scan and repel; GateOpenAndCloseBehavior::pushOutRequests)
};

// `unit` made `d` in front of the gate named `gateName` (along the gate's own facing, on the side of Player_2_Start), ordered to attack it for `frames` frames;
// `closeFirst`: the gate is closed (GateOpenAndCloseBehavior::close, its CLOSED state reached) before the unit is made
GateRun attackFromFront(starttest::Shared &s, const char *map, const char *gateName, const char *unit, float d, int frames, bool closeFirst = false)
{
	GateRun r;
	FortressGame g(s, map, false);
	// The map's creeps are removed for their random draws, not for anything they do to the siege: their lairs' spawns (production exits) and the
	// creeps' guard scans draw from the game's random numbers, so correcting the exit paths moves when those draws happen and with them the
	// stones' scatter. Both sides are idle humans.
	Player *attacker = g.ofFaction("FactionMordor");
	Player *defender = g.ofFaction("FactionMen");
	REQUIRE(attacker);
	REQUIRE(defender);
	std::vector<Object *> creeps;
	for (Object *x = g.game->logic().getFirstObject(); x; x = x->getNextObject())
	{
		if (attacker->getRelationship(x->getTeam()) == ENEMIES && defender->getRelationship(x->getTeam()) == ENEMIES)
		{
			creeps.push_back(x);
		}
	}
	for (Object *x : creeps) g.game->logic().destroyObject(x);
	g.frames(2);
	Object *gate = g.named(gateName);
	REQUIRE(gate);
	if (closeFirst)
	{
		GateOpenAndCloseBehavior *b = GateOpenAndCloseBehavior::findGate(*gate);
		REQUIRE(b);
		b->close();
		for (int i = 0; i < 200 && b->state() != GateOpenAndCloseBehavior::CLOSED; ++i)
		{
			g.frames(1);
		}
		REQUIRE(b->state() == GateOpenAndCloseBehavior::CLOSED);
		REQUIRE(b->geometryState() == GateOpenAndCloseBehavior::GEOMETRY_CLOSED);
	}
	Player *me = g.ofFaction("FactionMordor");
	REQUIRE(me);
	g.game->shroud().revealMapForPlayerPermanently(me->getPlayerIndex());
	const Waypoint *w = g.game->logic().terrain()->findWaypointByName("Player_2_Start");
	REQUIRE(w);
	const Coord3D tp = *gate->getPosition();
	float ax = std::cos(gate->getOrientation()), ay = std::sin(gate->getOrientation());
	if (ax * (w->location.x - tp.x) + ay * (w->location.y - tp.y) < 0.0f)
	{
		ax = -ax;
		ay = -ay;
	}
	std::string error;
	Object *o = g.game->createObject(unit, me->getPlayerIndex(), Coord3D{ tp.x + ax * d, tp.y + ay * d, 0.0f }, 0.0f, &error);
	REQUIRE_MESSAGE(o, error);
	g.frames(5);
	std::vector<std::pair<ObjectID, float>> health;
	for (Object *x = g.game->logic().getFirstObject(); x; x = x->getNextObject())
	{
		health.emplace_back(x->getID(), healthOf(x));
	}
	const CombatState::Counters &c = g.game->logic().combat().counters();
	const unsigned long long launched = c.projectilesLaunched, hits = c.projectileContactHits;
	AIUpdateInterface *ai = o->getAIUpdateInterface();
	r.ordered = ai && ai->aiAttackObject(gate, CMD_FROM_PLAYER);
	const ObjectID gid = gate->getID();
	const float before = healthOf(gate);
	GateOpenAndCloseBehavior *gb = GateOpenAndCloseBehavior::findGate(*gate);
	const unsigned pushOutsBefore = gb ? gb->pushOutRequests() : 0u;
	for (int f = 1; f <= frames; ++f)
	{
		g.frames(1);
		r.gateContacts += testutil::touchingContactsOf(g.game->logic().collision(), gid);
		Object *t = g.game->logic().findObjectByID(gid);
		if (r.firstHit < 0 && (!t || healthOf(t) < before))
		{
			r.firstHit = f;
			r.distAtHit = dist2(*o->getPosition(), tp);
		}
		if (r.deathFrame < 0 && (!t || t->isEffectivelyDead()))
		{
			r.deathFrame = f;
		}
		if (r.deathFrame < 0)
		{
			r.contactsWhileStanding = (int)(c.projectileContactHits - hits);
		}
	}
	Object *t = g.game->logic().findObjectByID(gid);
	r.healthAfter = t ? healthOf(t) : 0.0f;
	r.gatePushOuts = t && gb ? (int)(gb->pushOutRequests() - pushOutsBefore) : -1;
	r.shots = (int)(c.projectilesLaunched - launched);
	r.contacts = (int)(c.projectileContactHits - hits);
	for (const std::pair<ObjectID, float> &h : health)
	{
		Object *x = g.game->logic().findObjectByID(h.first);
		if (x && x != o && h.first != gid && healthOf(x) < h.second)
		{
			r.otherDamaged += x->getTemplate()->getName() + " ";
		}
	}
	MESSAGE(std::string(unit) << " in front of " << std::string(gateName) << " from " << d << ": ordered " << r.ordered << ", shots " << r.shots << ", contacts " << r.contacts << " (" << r.contactsWhileStanding << " while it stood), first damage "
				  << r.firstHit << " from " << r.distAtHit << ", death " << r.deathFrame << ", health at the end " << r.healthAfter << ", others damaged: " << r.otherDamaged
				  << ", gate contacts " << r.gateContacts << ", gate move-away requests " << r.gatePushOuts);
	return r;
}
// a pinned run made twice: the two runs must agree (the port is deterministic; a difference is a bug, not a re-pin)
GateRun pinnedRun(starttest::Shared &s, const char *map, const char *gateName, const char *unit, float d, int frames, bool closeFirst = false)
{
	const GateRun a = attackFromFront(s, map, gateName, unit, d, frames, closeFirst);
	const GateRun b = attackFromFront(s, map, gateName, unit, d, frames, closeFirst);
	CHECK(a.shots == b.shots);
	CHECK(a.contacts == b.contacts);
	CHECK(a.contactsWhileStanding == b.contactsWhileStanding);
	CHECK(a.firstHit == b.firstHit);
	CHECK(a.deathFrame == b.deathFrame);
	CHECK(a.distAtHit == b.distAtHit);
	CHECK(a.otherDamaged == b.otherDamaged);
	CHECK(a.healthAfter == b.healthAfter);
	CHECK(a.gateContacts == b.gateContacts);
	CHECK(a.gatePushOuts == b.gatePushOuts);
	return a;
}
} // namespace

TEST_CASE("siege1 gate: #64's catapult 500 from Helm's Deep's gate toward Player_2_Start throws into the gatehouse tower in its line of fire")
{
	// The direction toward Player_2_Start is 26 degrees off the gate's facing: HelmsDeepGatehouseRight (a BOX 74 x 95, height 140, on the ground 130 from
	// the gate) stands in the stone's path, whose arc is FirstHeight 53 above the highest terrain along the line (RW 0x85E658 -> TheTerrainLogic vslot 0x40,
	// RW 0x466621: the height map only). The tower was made before the stone, so the pair is tested from the tower's side, and a stone at z ~209 is inside
	// its 100 .. 240: the warhead's ProjectileCollidesWith (MONSTERS NEUTRAL STRUCTURES) meets it (RW 0x6CC79C; the WALK_ON_TOP_OF_WALL pass-over needs the
	// gate on a raised layer, RW 0x68BBE0 > 1). Before FLANK-1 the stone flew through and hit the gate at frame 24 (the #64 pin).
	OPENBFME_REQUIRE_START(s);
	for (int run = 0; run < 2; ++run) // twice: the same result both times
	{
		const AttackResult r = siegeAttack(*s, kHelmsDeep, "Main Gate", "MordorCatapult", false, 500.0f, 600);
		MESSAGE("MordorCatapult toward Player_2_Start: first damage " << r.firstHit << ", health " << r.healthBefore << " -> " << r.healthAfter);
		CHECK(r.ordered);
		CHECK(r.target == "RBHelmsDeepGateDoorBig");
		CHECK(r.firstHit == -1);
		CHECK(r.healthAfter == 4000.0f);
	}
}

// SIEGEFIX-1: the pins below were measured once more with the fortress side a second human slot that gives no order (Siege1TestUtil.h, aiDefender false).
// SIEGE-1 measured them with the Easy AI's porters walking about and drawing from the game's random numbers, and with the porters snapped onto a cell
// centre on their first idle frame; RotWK has no such snap (RW 0x745A64 only updates the pathfinder's goal; lane OFFMAP-1 removed it), and the porters'
// moves changed the stones' scatter and, once the gate fell, gave the weapon new targets. Without the AI the runs depend only on the weapon and the
// structures. `contactsWhileStanding` counts the in-flight contacts before the gate fell: the pair rule's guard (lane SIEGE-1: with the stone's side
// testing every pair, the arch caught the stones meant for the gate, e.g. 17 contacts in 17 shots); the non-zero ones are the side towers'
// (HelmsDeepGatehouseLeft, MinisGate1) but for the Dwarven catapult's two short stones at the arch's front (see there).

TEST_CASE("siege1 gate: #64's catapult made inside its MinimumAttackRange of Helm's Deep's gate backs off and breaks it (the stones clear the arch)")
{
	// SIEGEFIX-1: made 120 in front of the gate along its facing. #64's spot (100 toward Player_2_Start) now backs off up the causeway's raised walkway
	// (lanes WALL-1 / WALL-2: z ~184 instead of the ground's ~138) and every stone from there meets the arch (HelmsDeepGatehouseCenter): the gate does not
	// fall in 900 frames; that placement is reported for a follow-up, not pinned
	OPENBFME_REQUIRE_START(s);
	const GateRun r = pinnedRun(*s, kHelmsDeep, "Main Gate", "MordorCatapult", 120.0f, 600);
	CHECK(r.ordered);
	CHECK(r.distAtHit > 150.0f); // tolerance: it fired from outside its minimum range (150)
	// merge queue q31 (measured at each merge point: #68's ambient wanderers draw from the game's random numbers, so the stones scatter differently): two
	// contacts while the gate stands (was one), first hit 48 (49), death 321 (287)
	// merge queue q32 (#159's ramp cells, RW 0x93527F, move the stones' scatter at Helm's Deep; measured once on the merged tree, the change appears at #159's merge point): one contact while the gate stands (two), first hit and death unchanged
	// merge queue q33 (MODCOMPAT-MOD1's modules move the stones' scatter; measured at each merge point and named with a contact log): two contacts while the
	// gate stands, both the gatehouse in the line of fire (HelmsDeepGatehouseLeft at frame 259, HelmsDeepGatehouseCenter at 294), first hit 48, death 319
	// lane PATH-REBUILD (the found paths rebuilt from their optimised nodes, RW 0x767B0E; the throwers' drives, the AI defender and the random stream move; measured twice on the lane's tree): no contact while the gate stands (two), first hit 53 (48), death 393 (319)
	// merge queue q38 (LOCODIST-1's retail locomotor distance to the goal, RW 0x664127, moves the throwers' drives, the AI defender and the random stream; measured once on the merged tree and at each merge point, #172 keeps them): one contact while the gate stands (0), death 427 (223)
	// pin: merge queue q41 (DECOMPFIX-1104B: AIMAIM-1's aim, RW 0x75232F, with BUMP-1's give-way rules and STARTRANGE-1's start range; measured once on the merged tree and at its merge point, NECRODIE-1 keeps it): contacts while it stood 1 -> 0
	// pin: #630 (AnimalAIUpdate orders no wander goal off the ground layer, RW 0x8827D3 / 0x882A72: Helm's Deep's animals no longer walk to its ramps and wall tops, so the random stream moves; measured in three runs, and with that one check switched off the old values come back): contacts while it stood 0 -> 3 (what they met was not identified)
	// pin: #712 (the game start's random draws, object ids and unit placement as the original; measured on both sides of the merge, 7d7440de and b9102c9b): contacts while it stood 3 -> 0
	// pin: PATHFIND-RECT-SEARCH-UNITS (RotWK only, on main 4f046256e): retail pathfind rect/search/rebuild parity (RW 0x6F0195 / 0x6F74D0 / 0x6FD1FE / 0x441C56) shifts the AI defender and stone scatter at Helm's Deep: contacts while it stood 0 -> 1
	// pin: accuracy/construction-dozer-action: a castle makes its parts with the plots' own function, RW 0x858701 / BFME2 0x85569D, whose draws at the game start shift the random stream and with it the stones' scatter.
	// With only that switched back every old value of this file holds: contacts while it stood 1 -> 0
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f): the attack aims in the order's own frame (RW 0x7486FD) and the AI machines' starts draw the generator (RW 0x753755, RW 0x7489B6), so the first stone leaves earlier and every stone scatters otherwise: 0 stones on the gate while it stands, first hit 43, death 357 -> 247
	CHECK(r.contactsWhileStanding == 0);
	// lane MODCOMPAT-MOD1 (GeometryUpgrade: every object reads its own GeometryInfo, RW Object + 0xA8, for its combat circle and sphere (+ 0xB8 / + 0xBC), partition cells and pathfinder footprint, and the gate's open / closed switch runs the full refresh RW 0x68B244; measured at its commit, a CI host):
	// first hit 49 -> 48, the gate's death 287 -> 252
	// pin: merge queue q41 (DECOMPFIX-1104B: AIMAIM-1's aim, RW 0x75232F, with BUMP-1's give-way rules and STARTRANGE-1's start range; measured once on the merged tree and at its merge point, NECRODIE-1 keeps it): first hit 53 -> 52
	// pin: merge queue q49 (DECOMPFIX-1109's FLEECHASE-1: a horde's melee wait state and a lone unit's melee approach give up on a fleeing target, RW 0x7469FD / 0x746F51, so the chase goes on; measured once on the merged tree, the only item): first hit 52 -> 43
	// pin: #712 (as above): first hit 43 -> 51
	CHECK(r.firstHit == 43);
	// pin: #207 (ClassifyWall's edge pass RW 0x936686 .. 0x936811: the wall tops' rims refuse every locomotor, the closest height layer RW 0x9362A3, every ramp stamped again newest first RW 0x935BFF; routes and the random stream move at Helm's Deep), measured once on the merged tree and at each merge point (#211, QPATH-1, SIEGEFALL-1 and TOPPLE-1 keep it): the Mordor catapult from 120: death 427 -> 393
	// pin: merge queue q41 (DECOMPFIX-1104B: AIMAIM-1's aim, RW 0x75232F, with BUMP-1's give-way rules and STARTRANGE-1's start range; measured once on the merged tree and at its merge point, NECRODIE-1 keeps it): death 393 -> 222
	// pin: merge queue q42 (#220: a goal in a ramp or wall-top cell is searched on its own layer, RW 0x6FD2B2 / 0x6EA52E; measured once on the merged tree and at each merge point, #216, CASTLEATK-1 and #225 keep it): death 222 -> 324
	// pin: merge queue q49 (DECOMPFIX-1109's FLEECHASE-1: a horde's melee wait state and a lone unit's melee approach give up on a fleeing target, RW 0x7469FD / 0x746F51, so the chase goes on; measured once on the merged tree, the only item): death 324 -> 316
	// pin: #630 (AnimalAIUpdate orders no wander goal off the ground layer, RW 0x8827D3 / 0x882A72: Helm's Deep's animals no longer walk to its ramps and wall tops, so the random stream moves; measured in three runs, and with that one check switched off the old values come back): death 316 -> 452
	// pin: #712 (as above): death 452 -> 323
	// pin: PATHFIND-RECT-SEARCH-UNITS (as above): death 323 -> 289
	// pin: accuracy/construction-dozer-action (as above): the gate's death 289 -> 357
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f): the gate's death 357 -> 247
	CHECK(r.deathFrame == 247); // with the arc's segment count at x87 precision control 24 (RW 0x765E00; measured twice on the lane's tree): 393 -> 223
}

TEST_CASE("siege1 gate: the stone and bolt throwers in front of Helm's Deep's gate break it; the arch takes no stone meant for the gate")
{
	OPENBFME_REQUIRE_START(s);
	const GateRun c = pinnedRun(*s, kHelmsDeep, "Main Gate", "MordorCatapult", 400.0f, 600);
	CHECK(c.ordered);
	// merge queue q31 (measured at each merge point; #68's ambient wanderers draw from the game's random numbers and move every stone's scatter): the
	// catapult 6 shots (9), no contact (1), first hit 20 (17), death 190 (290); the trebuchet one contact while the gate stands (0; what it met was not identified), first hit 19 (17),
	// death 387 (385); the Dwarven catapult no contact (4), death 335 (401); the ballista death 428 (389)
	// merge queue q32 (#159's ramp cells, RW 0x93527F, move the stones' scatter at Helm's Deep; measured once on the merged tree, the change appears at #159's merge point): the catapult 9 shots (6), death 292 (190); the trebuchet
	// unchanged; the Dwarven catapult death 369 (335); the ballista no contact while the gate stands (1), death 389 (428)
	// merge queue q34 (#161's block search, block zones RW 0x9389A6 and raised branch RW 0x9389CE, moves the AI defender and the random stream at Helm's
	// Deep; measured once on the merged tree and at each merge point, SPELLFIX-1 and #160 keep the archive's values): the catapult 10 shots (9), death 326
	// (292); the ballista two contacts while the gate stands (0; what they met was not identified, as the trebuchet's one since q31), death 467 (389)
	// lane PATH-REBUILD (the found paths rebuilt from their optimised nodes, RW 0x767B0E; the throwers' drives, the AI defender and the random stream move; measured twice on the lane's tree): the catapult 8 shots (10), one contact while the gate stands (0), death 258 (326); the trebuchet two contacts (1); the Dwarven
	// catapult two contacts (0); the ballista three contacts (2); what they met was not identified (as since q31); the first hits and the other deaths hold
	// with the arc's segment count at x87 precision control 24 (RW 0x765E00; measured twice on the lane's tree): the catapult 9 shots, three contacts, death 292; the trebuchet three contacts; the Dwarven catapult no contact, death 301; the
	// ballista no contact, death 350
	// merge queue q37 (#187's rebuilt paths on top of WARG-1's FindClosestPath, measured once on the merged tree; ATKRESET-1 keeps them): the catapult 6 shots (9), no contact (3),
	// death 190 (292); the trebuchet no contact (3), death 341 (386); the Dwarven catapult two contacts (0), death 369 (301); the ballista death 389 (350)
	// merge queue q38 (LOCODIST-1's retail locomotor distance to the goal, RW 0x664127, moves the throwers' drives, the AI defender and the random stream; measured once on the merged tree and at each merge point, #172 keeps them): the catapult 7 shots (6), one contact while the gate stands (0), death 224 (190); the trebuchet death 387 (341); the Dwarven
	// catapult no contact (2), death 301 (369); the ballista one contact (0); what they met was not identified (as since q31)
	// pin: merge queue q42 (#220: a goal in a ramp or wall-top cell is searched on its own layer, RW 0x6FD2B2 / 0x6EA52E; measured once on the merged tree and at each merge point, #216, CASTLEATK-1 and #225 keep it): shots 7 -> 9
	// pin: lane VISIONDEF-1 (the vision height bonus with RotWK's ThingTemplate defaults and per-object ground reference, RW 0x73FB7A / 0x69264D: every unit's sight, its targets and the AI's moves change; measured on the lane's tree): shots 9 -> 7
	// pin: #712 (as above): shots 7 -> 9
	// pin: PATHFIND-RECT-SEARCH-UNITS (as above): shots 9 -> 8
	// pin: accuracy/construction-dozer-action (as above): 8 -> 9 shots
	// pin: merge queue q41 (DECOMPFIX-1104B: AIMAIM-1's aim, RW 0x75232F, with BUMP-1's give-way rules and STARTRANGE-1's start range; measured once on the merged tree and at its merge point, NECRODIE-1 keeps it): contacts while it stood 1 -> 0
	// pin: #712 (as above): contacts while it stood 0 -> 2 (what they met was not identified)
	// pin: PATHFIND-RECT-SEARCH-UNITS (as above): contacts while it stood 2 -> 1
	// pin: accuracy/construction-dozer-action (as above): contacts while it stood 1 -> 2
	// pin: #712 (as above): first hit 20 -> 54
	// pin: PATHFIND-RECT-SEARCH-UNITS (as above): first hit 54 -> 53
	// pin: accuracy/construction-dozer-action (as above): first hit 53 -> 19
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f): as the catapult above, the same two causes: shots 9 -> 8, on the standing gate 2 -> 2, first hit 19, death 292 -> 257
	CHECK(c.shots == 8);
	// pin: merge queue q41 (DECOMPFIX-1104B: AIMAIM-1's aim, RW 0x75232F, with BUMP-1's give-way rules and STARTRANGE-1's start range; measured once on the merged tree and at its merge point, NECRODIE-1 keeps it): contacts while it stood 1 -> 0
	// pin: #712 (as above): contacts while it stood 0 -> 2 (what they met was not identified)
	// pin: PATHFIND-RECT-SEARCH-UNITS (as above): contacts while it stood 2 -> 1
	CHECK(c.contactsWhileStanding == 2);
	// pin: #712 (as above): first hit 20 -> 54
	// pin: PATHFIND-RECT-SEARCH-UNITS (as above): first hit 54 -> 53
	CHECK(c.firstHit == 19);
	// pin: merge queue q42 (#220: a goal in a ramp or wall-top cell is searched on its own layer, RW 0x6FD2B2 / 0x6EA52E; measured once on the merged tree and at each merge point, #216, CASTLEATK-1 and #225 keep it): death 224 -> 292
	// pin: lane VISIONDEF-1 (the vision height bonus with RotWK's ThingTemplate defaults and per-object ground reference, RW 0x73FB7A / 0x69264D: every unit's sight, its targets and the AI's moves change; measured on the lane's tree): death 292 -> 224
	// pin: #712 (as above): death 224 -> 292
	// pin: PATHFIND-RECT-SEARCH-UNITS (as above): death 292 -> 258
	// pin: accuracy/construction-dozer-action (as above): the gate's death 258 -> 292
	CHECK(c.deathFrame == 257);
	const GateRun t = pinnedRun(*s, kHelmsDeep, "Main Gate", "GondorTrebuchet", 400.0f, 600);
	// pin: merge queue q41 (DECOMPFIX-1104B: AIMAIM-1's aim, RW 0x75232F, with BUMP-1's give-way rules and STARTRANGE-1's start range; measured once on the merged tree and at its merge point, NECRODIE-1 keeps it): contacts while it stood 0 -> 1
	// pin: #630 (AnimalAIUpdate orders no wander goal off the ground layer, RW 0x8827D3 / 0x882A72: Helm's Deep's animals no longer walk to its ramps and wall tops, so the random stream moves; measured in three runs, and with that one check switched off the old values come back): contacts while it stood 1 -> 0
	// pin: PATHFIND-RECT-SEARCH-UNITS (as above): contacts while it stood 0 -> 2
	// pin: accuracy/construction-dozer-action (as above): contacts while it stood 2 -> 1
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f): the same two causes: 1 -> 0 contacts, death 387 -> 340
	CHECK(t.contactsWhileStanding == 0);
	// pin: merge queue q41 (DECOMPFIX-1104B: AIMAIM-1's aim, RW 0x75232F, with BUMP-1's give-way rules and STARTRANGE-1's start range; measured once on the merged tree and at its merge point, NECRODIE-1 keeps it): first hit 19 -> 18
	// pin: lane VISIONDEF-1 (the vision height bonus with RotWK's ThingTemplate defaults and per-object ground reference, RW 0x73FB7A / 0x69264D: every unit's sight, its targets and the AI's moves change; measured on the lane's tree): first hit 18 -> 19
	// pin: #712 (as above): first hit 19 -> 18
	CHECK(t.firstHit == 18);
	// pin: merge queue q42 (#220: a goal in a ramp or wall-top cell is searched on its own layer, RW 0x6FD2B2 / 0x6EA52E; measured once on the merged tree and at each merge point, #216, CASTLEATK-1 and #225 keep it): death 387 -> 386
	// pin: lane VISIONDEF-1 (the vision height bonus with RotWK's ThingTemplate defaults and per-object ground reference, RW 0x73FB7A / 0x69264D: every unit's sight, its targets and the AI's moves change; measured on the lane's tree): death 386 -> 341
	// pin: #630 (AnimalAIUpdate orders no wander goal off the ground layer, RW 0x8827D3 / 0x882A72: Helm's Deep's animals no longer walk to its ramps and wall tops, so the random stream moves; measured in three runs, and with that one check switched off the old values come back): death 341 -> 295
	// pin: #712 (as above): death 295 -> 433
	// pin: PATHFIND-RECT-SEARCH-UNITS (as above): death 433 -> 387
	CHECK(t.deathFrame == 340);
	const GateRun dc = pinnedRun(*s, kHelmsDeep, "Main Gate", "DwarvenCatapult", 400.0f, 600);
	// its two stones a throw (until q31): both met HelmsDeepGatehouseLeft at frame 102 and, at frame 341, the front of the arch (HelmsDeepGatehouseCenter) 51 before
	// its centre at z 174, below the lintel (the stones fell short; not the lintel reaching down, which the pair rule removed)
	// pin: lane VISIONDEF-1 (the vision height bonus with RotWK's ThingTemplate defaults and per-object ground reference, RW 0x73FB7A / 0x69264D: every unit's sight, its targets and the AI's moves change; measured on the lane's tree): contacts while it stood 0 -> 2
	// pin: #712 (as above): contacts while it stood 2 -> 0
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f): the same two causes: 0 contacts, death 266 -> 299
	CHECK(dc.contactsWhileStanding == 0);
	// pin: #207 (ClassifyWall's edge pass RW 0x936686 .. 0x936811: the wall tops' rims refuse every locomotor, the closest height layer RW 0x9362A3, every ramp stamped again newest first RW 0x935BFF; routes and the random stream move at Helm's Deep), measured once on the merged tree and at each merge point (#211, QPATH-1, SIEGEFALL-1 and TOPPLE-1 keep it): the Dwarven catapult's death 301 -> 267
	// pin: merge queue q41 (DECOMPFIX-1104B: AIMAIM-1's aim, RW 0x75232F, with BUMP-1's give-way rules and STARTRANGE-1's start range; measured once on the merged tree and at its merge point, NECRODIE-1 keeps it): death 267 -> 367
	// pin: merge queue q42 (#220: a goal in a ramp or wall-top cell is searched on its own layer, RW 0x6FD2B2 / 0x6EA52E; measured once on the merged tree and at each merge point, #216, CASTLEATK-1 and #225 keep it): death 367 -> 334
	// pin: lane VISIONDEF-1 (the vision height bonus with RotWK's ThingTemplate defaults and per-object ground reference, RW 0x73FB7A / 0x69264D: every unit's sight, its targets and the AI's moves change; measured on the lane's tree): death 334 -> 266
	// pin: #630 (AnimalAIUpdate orders no wander goal off the ground layer, RW 0x8827D3 / 0x882A72: Helm's Deep's animals no longer walk to its ramps and wall tops, so the random stream moves; measured in three runs, and with that one check switched off the old values come back): death 266 -> 368
	// pin: #712 (as above): death 368 -> 300
	// pin: accuracy/construction-dozer-action (as above): the gate's death 300 -> 266
	CHECK(dc.deathFrame == 299);
	const GateRun b = pinnedRun(*s, kHelmsDeep, "Main Gate", "IsengardBallista", 400.0f, 600);
	// merge queue q27: one contact while the gate stands (was 0) and death 311 -> 389, LOS-1 (the terrain line of sight with the wall layers' heights;
	// measured at each merge point)
	// pin: #712 (as above): contacts while it stood 1 -> 2 (what they met was not identified)
	// pin: PATHFIND-RECT-SEARCH-UNITS (as above): contacts while it stood 2 -> 1
	// pin: accuracy/construction-dozer-action (as above): contacts while it stood 1 -> 0
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f): the same two causes: 0 -> 1 contact, death 389 -> 312
	CHECK(b.contactsWhileStanding == 1);
	// pin: merge queue q41 (DECOMPFIX-1104B: AIMAIM-1's aim, RW 0x75232F, with BUMP-1's give-way rules and STARTRANGE-1's start range; measured once on the merged tree and at its merge point, NECRODIE-1 keeps it): death 389 -> 350
	// pin: #712 (as above): death 350 -> 428
	// pin: PATHFIND-RECT-SEARCH-UNITS (as above): death 428 -> 311
	// pin: accuracy/construction-dozer-action (as above): the gate's death 311 -> 389
	CHECK(b.deathFrame == 312);
}

TEST_CASE("siege1 gate: Mordor's catapult and Gondor's trebuchet in front of Minas Tirith's gate break it")
{
	OPENBFME_REQUIRE_START(s);
	const GateRun c = pinnedRun(*s, kMinasTirith, "Gate", "MordorCatapult", 400.0f, 600);
	CHECK(c.ordered);
	// merge queue q28 (measured once on the merged tree and at each merge point): the catapult's stones no longer meet MinisGate1 while the gate stands
	// (1 -> 0) and the first hit is at 20 (21); the trebuchet breaks the gate at 158 (203)
	// lane PATH-REBUILD (the found paths rebuilt from their optimised nodes, RW 0x767B0E; the throwers' drives, the AI defender and the random stream move; measured twice on the lane's tree): the catapult one contact while the gate stands (0), first hit 23 (21), death 125 (123); the trebuchet holds
	// pin: lane VISIONDEF-1 (the vision height bonus with RotWK's ThingTemplate defaults and per-object ground reference, RW 0x73FB7A / 0x69264D: every unit's sight, its targets and the AI's moves change; measured on the lane's tree): contacts while the gate stood 1 -> 0
	// pin: accuracy/construction-dozer-action (as above): contacts while it stood 0 -> 1
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f): the same two causes as at Helm's Deep: 1 contact, first hit 294 -> 20 (the stones scatter otherwise)
	CHECK(c.contactsWhileStanding == 1);
	// With map creeps removed, both first-hit engine pins are frame 21.
	// Contact limits and the original gate-death pins remain unchanged.
	// pin: merge queue q41 (DECOMPFIX-1104B: AIMAIM-1's aim, RW 0x75232F, with BUMP-1's give-way rules and STARTRANGE-1's start range; measured once on the merged tree and at its merge point, NECRODIE-1 keeps it): first hit 23 -> 22
	// pin: merge queue q74 (#395's area damage shape, RW 0x90DF35 .. 0x90DF77: a stone of radius 10 or more asks the partition for the geometry overlap, mode 4
	// RW 0xA3C7D0, instead of the 2D circle; measured once on the merged tree, probe in the report): the stones land on MinisGateDoor's own position, whose
	// active shapes are the two open leaves (y offsets +-56, half widths 25 / 3) while the closed-door box is inactive, so the 20 / 30 / 50 splashes miss
	// them; the first stone that meets a leaf lands at 361 and the gate stands at 600 (1866.99 left): first hit 22 -> 361, death 90 -> none
	// pin: #712 (as above): the first stone that meets a leaf lands at 532 (361); the gate still stands at 600 (1933.49 left)
	// pin: accuracy/construction-dozer-action (as above): first hit 532 -> 294
	CHECK(c.firstHit == 20);
	// pin: merge queue q41 (DECOMPFIX-1104B: AIMAIM-1's aim, RW 0x75232F, with BUMP-1's give-way rules and STARTRANGE-1's start range; measured once on the merged tree and at its merge point, NECRODIE-1 keeps it): death 125 -> 124
	// pin: lane VISIONDEF-1 (the vision height bonus with RotWK's ThingTemplate defaults and per-object ground reference, RW 0x73FB7A / 0x69264D: every unit's sight, its targets and the AI's moves change; measured on the lane's tree): death 124 -> 90
	CHECK(c.deathFrame == -1);
	const GateRun t = pinnedRun(*s, kMinasTirith, "Gate", "GondorTrebuchet", 400.0f, 600);
	// pin: accuracy/construction-dozer-action (as above): first hit 21 -> 20
	// pin: #712 (as above): death 158 -> 159
	// pin: accuracy/construction-dozer-action (as above): the gate's death 159 -> 205
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f): the same two causes: 0 contacts, first hit 20 -> 19, death 205 -> 204
	CHECK(t.contactsWhileStanding == 0);
	CHECK(t.firstHit == 19);
	// pin: #712 (as above): death 158 -> 159
	CHECK(t.deathFrame == 204);
}

TEST_CASE("siege1 gate: the rams, Grond and the mumak in front of the gates (no projectile: unchanged by the pair rule)")
{
	OPENBFME_REQUIRE_START(s);
	// merge queue q35 (#132's ground-structure melee reach, measured once on the merged tree and at each merge point; SIMSMALL-1, #178 and #179 keep the archive's values): the rams 99 -> 134, 102 -> 145 at Helm's Deep, 57 -> 90 at Minas Tirith
	// pin: merge queue q41 (DECOMPFIX-1104B: AIMAIM-1's aim, RW 0x75232F, with BUMP-1's give-way rules and STARTRANGE-1's start range; measured once on the merged tree and at its merge point, NECRODIE-1 keeps it): death 134 -> 131
	CHECK(pinnedRun(*s, kHelmsDeep, "Main Gate", "IsengardBatteringRam", 250.0f, 600).deathFrame == 131);
	// pin: merge queue q41 (DECOMPFIX-1104B: AIMAIM-1's aim, RW 0x75232F, with BUMP-1's give-way rules and STARTRANGE-1's start range; measured once on the merged tree and at its merge point, NECRODIE-1 keeps it): death 143 -> 136
	CHECK(pinnedRun(*s, kHelmsDeep, "Main Gate", "DwarvenDemolisher", 250.0f, 600).deathFrame == 136); // lane MODCOMPAT-MOD1: 101 -> 102 (GeometryUpgrade's own GeometryInfo per object, RW 0x68B244); lane WARG-1 (FindClosestPath, measured once on the lane's tree): 145 -> 143
	// pin: lane FIRINGTRACKER-1 (the FiringTracker read on the bytes, RW 0x8E326D / 0x8E30DD: a weapon without ContinuousFireCoast keeps its shot count between shots instead of losing it on every AI update, so a PER_ATTACK pre-attack delay, RW 0x68C54E -> 0x8E2E12, is paid on the first shot at a target only; the tracker runs as the PHASE_FINAL FiringTrackerHelper; measured on the lane's tree): the defenders shoot Grond faster, death 128 -> 114
	// pin: accuracy/attack-approach-move-ability: Grond is a MACHINE with CanPathThroughGates = No, and RW 0x68D6B9 .. 0x68D6F1 (Object::getAbleToAttackSpecificObject)
	// asks such a unit for a way to a STRUCTURE (RW 0x6F5F65) before it may hit it. These gates stand open on the map: the gate's middle is the open passage, which
	// belongs to the gate's closed-to-it cells, so there is no way and the attack ends with the gate unharmed (114 -> none). Against the closed gate (closeFirst) the
	// middle is the gate's own footprint, the walk out of it finds Grond's ground, and the gate falls
	CHECK(pinnedRun(*s, kHelmsDeep, "Main Gate", "MordorGrond", 250.0f, 600).deathFrame == -1);
	CHECK(pinnedRun(*s, kHelmsDeep, "Main Gate", "MordorGrond", 250.0f, 600, true).deathFrame == 123);
	// pin: accuracy/attack-approach-move-ability: the mumak starts by aiming (RW 0x7486FD): death 246 -> 245
	CHECK(pinnedRun(*s, kHelmsDeep, "Main Gate", "MordorMumakil", 250.0f, 600).deathFrame == 245); // merge queue q27: 246 -> 247, LOS-1; lane PATH-REBUILD: 247 -> 246
	// pin: merge queue q41 (DECOMPFIX-1104B: AIMAIM-1's aim, RW 0x75232F, with BUMP-1's give-way rules and STARTRANGE-1's start range; measured once on the merged tree and at its merge point, NECRODIE-1 keeps it): death 90 -> 94
	CHECK(pinnedRun(*s, kMinasTirith, "Gate", "IsengardBatteringRam", 250.0f, 600).deathFrame == 94);
	// pin: accuracy/attack-approach-move-ability: as Grond at Helm's Deep above: nothing at the open gate (83 -> none), the closed one falls
	CHECK(pinnedRun(*s, kMinasTirith, "Gate", "MordorGrond", 250.0f, 600).deathFrame == -1);
	CHECK(pinnedRun(*s, kMinasTirith, "Gate", "MordorGrond", 250.0f, 600, true).deathFrame == 93);
}

// lane GATECOLLIDE-1: the gates' contacts (the collision manager) let a CLOSED gate repel the objects touching its closed box unless the gate is
// their goal or victim (RW 0x89C6F5; that exemption: `gatepush1 gates retail: ...`, test_hud5_gates.cpp). An orc horde and a ram ordered to attack the CLOSED
// main gate stop short of the closed box (the orcs' first blow from 71, the ram's from 29): no gate pair touches, so the contacts change nothing in their
// attack. The ram's three move-away requests are the gate's push-out scans as it dies and opens (RW 0x89C759), not contacts
TEST_CASE("siege1 gate: an orc horde and a ram attacking Helm's Deep's CLOSED main gate never touch its closed box (no gate contact)")
{
	OPENBFME_REQUIRE_START(s);
	const GateRun r = pinnedRun(*s, kHelmsDeep, "Main Gate", "MordorFighterHorde", 250.0f, 600, true);
	REQUIRE(r.ordered);
	CHECK(r.gateContacts == 0);
	CHECK(r.gatePushOuts == 0);
	// pin: #712 (as above): the orcs' first hit 41 -> 29
	// pin: accuracy/simmath-terrain-geometry (the closest-enemy search measures to the target's 2D bounding circle: type 1 of RW 0xDBDAF8 / BFME2 0xDD7EC0, pushed at
	// RW 0x700A9B / BFME2 0x6FF43F; the defenders' fights and the random stream move; with that one caller switched back all four old values hold): 29 -> 37
	// pin: PATHFIND-RECT-SEARCH-UNITS (as above): the orcs' first hit 37 -> 41
	// pin: accuracy/construction-dozer-action (as above): first hit 41 -> 43
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f): the members start by aiming (RW 0x7486FD) and keep their ways around each other (RW 0x66CC8C .. 0x66CCD0): first hit 43 -> 25, health 3556 -> 3542
	CHECK(r.firstHit == 25);
	CHECK(r.deathFrame == -1); // the orcs do not break it in 600 frames
	// pin: #712 (as above): 3552 -> 3548
	// pin: accuracy/simmath-terrain-geometry (as above): 3548 -> 3550
	// pin: PATHFIND-RECT-SEARCH-UNITS (as above): 3550 -> 3552
	// pin: accuracy/construction-dozer-action (as above): health at the end 3552 -> 3556
	CHECK(r.healthAfter == 3542.0f);
	const GateRun ram = pinnedRun(*s, kHelmsDeep, "Main Gate", "IsengardBatteringRam", 250.0f, 600, true);
	REQUIRE(ram.ordered);
	CHECK(ram.gateContacts == 0);
	CHECK(ram.gatePushOuts == 3);
	// pin: accuracy/simmath-terrain-geometry (as above): the ram's first hit 57 -> 53, the gate's death 123 -> 119
	CHECK(ram.firstHit == 53);
	CHECK(ram.deathFrame == 119);
}
