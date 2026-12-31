// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "CombatTestUtil.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/Module/HordeAIUpdate.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Module/StancesBehavior.h"
#include "GameLogic/WeaponState.h"

#include <cmath>
#include <vector>

using namespace combattest;

namespace
{
constexpr char kCliffHall[] = R"(Object CliffHall
 KindOf = STRUCTURE SELECTABLE SCORE IMMOBILE
 Geometry = BOX
 GeometryMajorRadius = 40
 GeometryMinorRadius = 40
 GeometryHeight = 25
 ArmorSet
  Conditions = None
  Armor = PlainArmor
 End
 Body = ActiveBody ModuleTag_Body
  MaxHealth = 100000
 End
End
)";
}

TEST_CASE("building envelopment: four battalions strike the open faces of a hall backed by a cliff")
{
	CombatWorld w(kCliffHall);
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	// The east face ends at x = 665. A cliff spans the map from x = 670 to 690.
	auto *hall = w.unit("CliffHall", 'B', 625, 505);
	for (int y = 0; y < 100; ++y)
	{
		w.terrain.cliff.insert({67, y});
		w.terrain.cliff.insert({68, y});
	}
	std::vector<Object *> ranks;
	for (int i = 0; i < 4; ++i) ranks.push_back(w.unit("SwordHorde", 'A', 275, 355 + i * 100));
	w.buildMap();
	w.frames(5);
	for (auto *rank : ranks)
	{
		REQUIRE(w.membersOf(rank).size() == 6);
		REQUIRE(w.aiOf(rank)->aiAttackObject(hall, CMD_FROM_PLAYER));
	}

	int blocked = 0, crossed = 0, strikes = 0;
	unsigned hit = 0;
	bool front = false;
	auto advance = [&]() {
		w.frames(1);
		for (size_t i = 0; i < ranks.size(); ++i)
		{
			for (auto *m : w.membersOf(ranks[i]))
			{
				const auto &p = *m->getPosition();
				const auto *ai = w.aiOf(m);
				if (!w.ai->pathfinder().validMovementPosition(&ai->adapter(), ai->locomotorInfo(), LAYER_GROUND, &p)) ++blocked;
				if (p.x >= 670.0f) ++crossed;
				const auto *weapon = m->getWeapons()->currentWeapon();
				if (!weapon || weapon->lastFireFrame() != w.logic->getFrame() || ai->currentVictim() != hall) continue;
				++strikes;
				hit |= 1u << i;
				if (p.x < 585.0f && p.y >= 465.0f && p.y <= 545.0f) front = true;
			}
		}
	};
	for (int tick = 0; tick < 100; ++tick) advance();
	CHECK(front);
	CHECK(hit == 0xfu);
	CHECK(w.health(hall) == float(100000 - 5 * strikes));
	CHECK(blocked == 0);
	CHECK(crossed == 0);

	// Pull every file back beyond automatic acquisition range. Stay there
	// through the idle scans that would reacquire a remembered melee target.
	const auto withdraw = [&](bool orient) {
		const float health = w.health(hall);
		for (size_t i = 0; i < ranks.size(); ++i)
		{
			auto *ai = w.aiOf(ranks[i]);
			const Coord3D retreat{185, float(355 + i * 100), 0};
			if (orient)
				REQUIRE(ai->aiMoveToPositionAndOrientate(retreat, 3.14159265f, CMD_FROM_PLAYER));
			else
				ai->aiMoveToPosition(retreat, CMD_FROM_PLAYER);
			CHECK_FALSE(ai->isAttacking());
			CHECK_FALSE(w.hordeOf(ranks[i])->meleeEngaged());
		}
		for (int tick = 0; tick < 120; ++tick) advance();
		CHECK(w.health(hall) == health);
		CHECK(blocked == 0);
		CHECK(crossed == 0);
		for (size_t i = 0; i < ranks.size(); ++i)
		{
			auto *rank = ranks[i];
			CHECK(w.aiOf(rank)->isIdle());
			CHECK_FALSE(w.hordeOf(rank)->meleeEngaged());
			// Check the destination cell because the last stride can end short of its centre.
			const auto cell = Pathfinder::worldToCellUnclamped(rank->getPosition(), true);
			CHECK(cell.x == 18);
			CHECK(cell.y == 35 + int(i) * 10);
			for (auto *m : w.membersOf(rank))
			{
				const auto slot = w.hordeOf(rank)->getMemberFormationPosition(m);
				CHECK_FALSE(w.aiOf(m)->isAttacking());
				CHECK(std::lround(m->getPosition()->x) == std::lround(slot.x));
				CHECK(std::lround(m->getPosition()->y) == std::lround(slot.y));
			}
		}
	};
	SUBCASE("a player move cancels the assault") { withdraw(false); }
	SUBCASE("a player move with a final facing cancels the assault") { withdraw(true); }
}

TEST_CASE("building envelopment: one attack order sends the outside files around the hall")
{
	CombatWorld w(kCliffHall);
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	auto *hall = w.unit("CliffHall", 'B', 625, 505);
	std::vector<Object *> ranks;
	for (int i = 0; i < 6; ++i)
		ranks.push_back(w.unit("SwordHorde", 'A', 225 + 100 * (i / 3), 405 + 100 * (i % 3)));
	w.buildMap();
	w.frames(5);
	const int player = w.playerIndex("Alice");
	w.select(player, ranks);
	w.attackMessage(player, hall);

	int firstHit = 0, firstRearHit = 0, firstAllFaces = 0;
	int strikes = 0, intrusions = 0;
	for (int tick = 1; tick <= 125; ++tick)
	{
		w.frames(1);
		unsigned faces = 0;
		for (auto *rank : ranks)
		{
			for (auto *m : w.membersOf(rank))
			{
				const auto &p = *m->getPosition();
				const bool withinX = p.x >= 585 && p.x <= 665;
				const bool withinY = p.y >= 465 && p.y <= 545;
				if (p.x > 585 && p.x < 665 && p.y > 465 && p.y < 545) ++intrusions;
				if (w.aiOf(m)->currentVictim() != hall) continue;
				// Corners count on neither face. Confirm the first rear strike
				// with the weapon as well as checking simultaneous coverage.
				if (w.aiOf(m)->isAttacking())
				{
					if (withinY && !withinX) faces |= p.x < 585 ? 1u : 2u;
					if (withinX && !withinY) faces |= p.y < 465 ? 4u : 8u;
				}
				const auto *weapon = m->getWeapons()->currentWeapon();
				if (!weapon || weapon->lastFireFrame() != w.logic->getFrame()) continue;
				++strikes;
				if (!firstHit) firstHit = tick;
				if (withinY && p.x > 665 && !firstRearHit) firstRearHit = tick;
			}
		}
		if (faces == 15 && !firstAllFaces) firstAllFaces = tick;
		CHECK(w.health(hall) == float(100000 - 5 * strikes));
	}
	CHECK(intrusions == 0);
	CHECK(firstHit == 36);
	CHECK(firstAllFaces == 53);
	CHECK(firstRearHit == 58);
	CHECK(strikes == 264);
}

namespace
{
struct AssaultStances
{
	StanceTemplateStore store;
	StanceTemplateStore *previous = TheStanceTemplateStore;

	explicit AssaultStances(CombatWorld &w)
	{
		store.registerBlock(w.w.fx.env.blocks);
		StancesBehavior::registerClass(w.w.modules);
		TheStanceTemplateStore = &store;
	}
	~AssaultStances() { TheStanceTemplateStore = previous; }
};

constexpr char kAssaultStances[] = R"(StanceTemplate Assault
  Stance Battle
  End
  Stance Aggressive
  End
  Stance HoldGround
  End
  Stance HoldGroundMoving
  End
End
ChildObject NarrowHall CliffHall
  GeometryMajorRadius = 15
  GeometryMinorRadius = 70
End
ChildObject AssaultHorde SwordHorde
  Behavior = StancesBehavior ModuleTag_Stance
    StanceTemplate = Assault
  End
End
)";
}

TEST_CASE("building envelopment: a direct order respects each battalion's current stance")
{
	CombatWorld w(kCliffHall);
	AssaultStances stances(w);
	const auto error = w.w.load(kAssaultStances);
	REQUIRE_MESSAGE(error.empty(), error);
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	auto *hall = w.unit("CliffHall", 'B', 625, 505);
	std::vector<Object *> ranks;
	for (int i = 0; i < 6; ++i)
		ranks.push_back(w.unit("AssaultHorde", 'A', 225 + 100 * (i / 3), 405 + 100 * (i % 3)));
	w.buildMap();
	w.frames(5);

	StanceType initial = STANCE_BATTLE, change = STANCE_UNINITIALIZED;
	bool aggressiveFront = false, aggressiveReserves = false;
	int firstRear = 0;
	SUBCASE("Battle takes the nearest available openings") { firstRear = 80; }
	SUBCASE("Aggressive sends the outer files past the near wall")
	{
		initial = STANCE_AGGRESSIVE;
		firstRear = 58;
	}
	SUBCASE("Hold Ground stays on the approach side") { initial = STANCE_HOLD_GROUND; }
	SUBCASE("aggressive front ranks can wrap while defensive reserves stay near")
	{
		initial = STANCE_HOLD_GROUND;
		aggressiveFront = true;
	}
	SUBCASE("aggressive reserves reach the rear face past a defensive front")
	{
		initial = STANCE_HOLD_GROUND;
		aggressiveReserves = true;
		firstRear = 68;
	}
	SUBCASE("changing to Hold Ground while marching keeps the attack order")
	{
		initial = STANCE_AGGRESSIVE;
		change = STANCE_HOLD_GROUND;
	}
	SUBCASE("changing to Aggressive while marching releases the outside files")
	{
		initial = STANCE_HOLD_GROUND;
		change = STANCE_AGGRESSIVE;
		firstRear = 60;
	}
	for (size_t i = 0; i < ranks.size(); ++i)
	{
		auto *sb = StancesBehavior::of(*ranks[i]);
		REQUIRE(sb);
		REQUIRE(sb->getStance() == STANCE_BATTLE);
		const bool wrap = i >= 3 ? aggressiveFront : aggressiveReserves;
		const StanceType desired = wrap ? STANCE_AGGRESSIVE : initial;
		if (desired != STANCE_BATTLE) REQUIRE(sb->setStance(desired));
	}
	const int player = w.playerIndex("Alice");
	w.select(player, ranks);
	w.attackMessage(player, hall);
	int firstRearStrike = 0, crossings = 0, strikes = 0;
	int firstLowCorner = 0, firstHighCorner = 0;
	unsigned hit = 0;
	for (int tick = 1; tick <= 125; ++tick)
	{
		if (tick == 17 && change != STANCE_UNINITIALIZED)
		{
			for (auto *rank : ranks)
			{
				REQUIRE(StancesBehavior::of(*rank)->setStance(change));
				CHECK(w.aiOf(rank)->currentVictim() == hall);
			}
		}
		w.frames(1);
		for (size_t i = 0; i < ranks.size(); ++i)
		{
			// The two hold stances share a class throughout the approach.
			const bool hold = StancesBehavior::stanceClass(StancesBehavior::of(*ranks[i])->getStance()) ==
				StancesBehavior::stanceClass(STANCE_HOLD_GROUND);
			for (auto *m : w.membersOf(ranks[i]))
			{
				const Coord3D &p = *m->getPosition();
				if (hold && p.x > 665) ++crossings;
				const auto *weapon = m->getWeapons()->currentWeapon();
				if (w.aiOf(m)->currentVictim() != hall || !weapon || weapon->lastFireFrame() != w.logic->getFrame()) continue;
				++strikes;
				hit |= i < 3 ? 1u : 2u;
				if (p.x > 665 && p.y >= 465 && p.y <= 545 && !firstRearStrike) firstRearStrike = tick;
				// Keep rear-face and corner strikes distinct. With defensive
				// reserves the front files now settle at both rear corners.
				if (aggressiveFront && !hold && p.x > 665)
				{
					CHECK(m->getWeapons()->isWithinAttackRange(*hall));
					if (p.y < 465 && !firstLowCorner) firstLowCorner = tick;
					if (p.y > 545 && !firstHighCorner) firstHighCorner = tick;
				}
			}
		}
	}
	CHECK(w.health(hall) == float(100000 - 5 * strikes));
	// Even the defensive reserves find a near-side opening.
	CHECK(hit == 3u);
	if (aggressiveFront)
	{
		CHECK(firstLowCorner == 48);
		CHECK(firstHighCorner == 52);
	}
	CHECK(firstRearStrike == firstRear);
	CHECK(crossings == 0);
}

TEST_CASE("building envelopment: defensive ranks on opposite sides of a narrow building keep their own front")
{
	CombatWorld w(kCliffHall);
	AssaultStances stances(w);
	const auto error = w.w.load(kAssaultStances);
	REQUIRE_MESSAGE(error.empty(), error);
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	auto *hall = w.unit("NarrowHall", 'B', 505, 505);
	auto *west = w.unit("AssaultHorde", 'A', 205, 505);
	auto *east = w.unit("AssaultHorde", 'A', 805, 505);
	w.buildMap();
	w.frames(5);
	for (auto *rank : {west, east})
	{
		REQUIRE(StancesBehavior::of(*rank)->setStance(STANCE_HOLD_GROUND));
		REQUIRE(w.aiOf(rank)->aiAttackObject(hall, CMD_FROM_PLAYER));
	}

	int crossed = 0;
	unsigned hit = 0;
	for (int tick = 0; tick < 125; ++tick)
	{
		w.frames(1);
		for (auto *rank : {west, east})
		{
			for (auto *m : w.membersOf(rank))
			{
				if (rank == west ? m->getPosition()->x > 505 : m->getPosition()->x < 505) ++crossed;
				const auto *weapon = m->getWeapons()->currentWeapon();
				if (w.aiOf(m)->currentVictim() == hall && weapon && weapon->lastFireFrame() == w.logic->getFrame())
					hit |= rank == west ? 1u : 2u;
			}
		}
	}
	CHECK(hit == 3u);
	CHECK(crossed == 0);
}

TEST_CASE("building envelopment: an accepted direct attack replaces attack-move only in Enhanced")
{
	for (const auto profile : {SimulationProfile::Faithful, SimulationProfile::Uber})
	{
		CAPTURE(profile);
		for (const bool force : {false, true})
		{
			CAPTURE(force);
			CombatWorld w(kCliffHall);
			w.logic->setSimulationProfile(profile);
			auto *hall = w.unit("CliffHall", 'B', 625, 505);
			auto *rank = w.unit("SwordHorde", 'A', 225, 505);
			w.buildMap();
			w.frames(5);
			auto *ai = w.aiOf(rank);
			REQUIRE(ai->aiAttackMoveToPosition({905, 505, 0}, CMD_FROM_PLAYER));
			w.frames(3);
			REQUIRE(ai->attackMoveActive());
			REQUIRE_FALSE(ai->aiAttackObject(nullptr, CMD_FROM_PLAYER));
			CHECK(ai->attackMoveActive());
			const bool accepted = force ? ai->aiForceAttackObject(hall, CMD_FROM_PLAYER) : ai->aiAttackObject(hall, CMD_FROM_PLAYER);
			REQUIRE(accepted);
			CHECK(ai->currentVictim() == hall);
			CHECK(ai->attackMoveActive() == (profile == SimulationProfile::Faithful));
		}
	}
}

TEST_CASE("building envelopment: a building acquired on the march leaves the destination intact")
{
	CombatWorld w(kCliffHall);
	AssaultStances stances(w);
	REQUIRE(w.w.load(kAssaultStances).empty());
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	auto *hall = w.unit("CliffHall", 'B', 625, 505);
	auto *rank = w.unit("AssaultHorde", 'A', 225, 505);
	w.buildMap();
	w.frames(5);
	auto *ai = w.aiOf(rank);
	REQUIRE(ai->aiAttackMoveToPosition({905, 505, 0}, CMD_FROM_PLAYER));
	w.frames(3);
	auto *stance = StancesBehavior::of(*rank);
	REQUIRE(stance->setStance(STANCE_HOLD_GROUND));
	CHECK(ai->attackMoveActive());
	REQUIRE(stance->setStance(STANCE_AGGRESSIVE));
	REQUIRE(ai->aiAttackObject(hall, CMD_FROM_AI));
	ai->setVictimAutoAcquired();
	REQUIRE(StancesBehavior::of(*rank)->setStance(STANCE_HOLD_GROUND));
	CHECK(ai->attackMoveActive());
	CHECK(ai->currentVictim() == hall);
	w.frames(60);
	CHECK(ai->currentVictim() == hall);
	CHECK(ai->attackMoveActive());
	CHECK(w.health(hall) == 99925.0f);
	w.logic->destroyObject(hall);
	w.frames(100);
	CHECK_FALSE(ai->attackMoveActive());
	CHECK(rank->getPosition()->x == 905.0f);
	CHECK(rank->getPosition()->y == 505.0f);
}

TEST_CASE("building envelopment: Hold recalls only the unengaged files after an attack-move handoff")
{
	CombatWorld w(kCliffHall);
	AssaultStances stances(w);
	REQUIRE(w.w.load(kAssaultStances).empty());
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	auto *hall = w.unit("CliffHall", 'B', 625, 505);
	std::vector<Object *> ranks;
	for (int i = 0; i < 6; ++i)
		ranks.push_back(w.unit("AssaultHorde", 'A', 225 + 100 * (i / 3), 405 + 100 * (i % 3)));
	w.buildMap();
	w.frames(5);
	const int player = w.playerIndex("Alice");
	w.select(player, ranks);
	for (auto *h : ranks) REQUIRE(StancesBehavior::of(*h)->setStance(STANCE_AGGRESSIVE));
	w.moveTo(player, 905, 505, MSG_DO_ATTACKMOVETO);
	w.frames(3);
	for (auto *h : ranks) REQUIRE(w.aiOf(h)->attackMoveActive());
	w.attackMessage(player, hall);
	w.frames(1); // The dispatcher accepts the attack on the next simulation frame.
	for (auto *h : ranks) CHECK_FALSE(w.aiOf(h)->attackMoveActive());
	w.frames(53);
	std::vector<Object *> fighters, reserves;
	const auto engaged = [&](Object *m) { return w.aiOf(m)->isAttacking() && w.aiOf(m)->currentVictim() == hall; };
	for (auto *h : ranks)
	{
		for (auto *m : w.membersOf(h))
			if (m->getPosition()->x > 625) (engaged(m) ? fighters : reserves).push_back(m);
		REQUIRE(StancesBehavior::of(*h)->setStance(STANCE_HOLD_GROUND));
		CHECK(w.aiOf(h)->currentVictim() == hall);
	}
	w.frames(45);
	int stillFighting = 0, returned = 0;
	for (auto *m : fighters) if (engaged(m)) ++stillFighting;
	for (auto *m : reserves) if (m->getPosition()->x <= 625) ++returned;
	CHECK(fighters.size() == 11u);
	CHECK(reserves.size() == 12u);
	CHECK(stillFighting == 11);
	CHECK(returned == 12);
}

TEST_CASE("building envelopment: a lone Aggressive battalion flanks where Battle takes close openings")
{
	for (bool wrap : {false, true})
	{
		CAPTURE(wrap);
		CombatWorld w(kCliffHall);
		AssaultStances stances(w);
		REQUIRE(w.w.load(kAssaultStances).empty());
		w.logic->setSimulationProfile(SimulationProfile::Uber);
		auto *hall = w.unit("CliffHall", 'B', 625, 505);
		auto *rank = w.unit("AssaultHorde", 'A', 225, 505);
		w.buildMap();
		w.frames(5);
		if (wrap) REQUIRE(StancesBehavior::of(*rank)->setStance(STANCE_AGGRESSIVE));
		w.select(w.playerIndex("Alice"), {rank});
		w.attackMessage(w.playerIndex("Alice"), hall);
		w.frames(100);
		int far = 0, striking = 0;
		for (auto *m : w.membersOf(rank))
		{
			if (w.aiOf(m)->currentVictim() != hall || !w.aiOf(m)->isAttacking()) continue;
			++striking;
			if (m->getPosition()->x > 625) ++far;
		}
		CHECK(striking == 6);
		CHECK(far == (wrap ? 3 : 0));
	}
}

TEST_CASE("building envelopment: an individual attack-move releases the previous building")
{
	CombatWorld w(kCliffHall);
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	auto *hall = w.unit("CliffHall", 'B', 625, 505);
	auto *rank = w.unit("SwordHorde", 'A', 225, 505);
	w.buildMap();
	w.frames(5);
	auto *ai = w.aiOf(rank);
	REQUIRE(ai->aiAttackObject(hall, CMD_FROM_PLAYER));
	REQUIRE(ai->orderedMeleeTarget() == hall->getID());
	REQUIRE(ai->aiAttackMoveToPosition({105, 505, 0}, CMD_FROM_PLAYER));
	CHECK(ai->orderedMeleeTarget() == INVALID_ID);
	w.frames(40);
	CHECK_FALSE(ai->attackMoveActive());
	CHECK(ai->currentVictim() == nullptr);
	CHECK(w.health(hall) == 100000.0f);
}

TEST_CASE("building envelopment: a saved approach survives a change in the leader's position")
{
	CombatWorld w(kCliffHall);
	AssaultStances stances(w);
	REQUIRE(w.w.load(kAssaultStances).empty());
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	auto *hall = w.unit("CliffHall", 'B', 625, 505);
	auto *rank = w.unit("AssaultHorde", 'A', 225, 505);
	w.buildMap();
	w.frames(5);
	auto *ai = dynamic_cast<HordeAIUpdate *>(w.aiOf(rank));
	REQUIRE(ai);
	XferSave idle;
	ai->xferAIState(idle);
	REQUIRE(ai->aiAttackObject(hall, CMD_FROM_PLAYER));
	w.frames(60);
	REQUIRE(ai->hasBuildingApproach());
	const auto from = ai->buildingApproachOrigin();
	CHECK(from.x != rank->getPosition()->x);
	XferSave engaged;
	ai->xferAIState(engaged);
	XferLoad loadIdle(idle.data());
	ai->xferAIState(loadIdle);
	CHECK_FALSE(ai->hasBuildingApproach());
	XferLoad loadEngaged(engaged.data());
	ai->xferAIState(loadEngaged);
	REQUIRE(ai->hasBuildingApproach());
	CHECK(ai->buildingApproachOrigin().x == from.x);
	CHECK(ai->buildingApproachOrigin().y == from.y);
	CHECK(ai->engagedTarget() == hall->getID());
}
