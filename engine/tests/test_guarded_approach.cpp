// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "CombatTestUtil.h"
#include "GameLogic/AI/AIStateMachine.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/WeaponState.h"

#include <cmath>

using namespace combattest;

namespace
{
constexpr char kGuardedHall[] = R"(Object Marchers
 KindOf = HORDE MELEE_HORDE LARGE_RECTANGLE_PATHFIND SELECTABLE CAN_ATTACK
 VisionRange = 200
 WeaponSet
  Conditions = None
  Weapon = PRIMARY SwordWeapon
 End
 Geometry = BOX
 GeometryMajorRadius = 30
 GeometryMinorRadius = 45
 GeometryHeight = 20
 Body = ImmortalBody ModuleTag_Body
  MaxHealth = 1
 End
 Behavior = HordeAIUpdate ModuleTag_AI
  AutoAcquireEnemiesWhenIdle = Yes
  MoodAttackCheckRate = 400
 End
 Behavior = HordeContain ModuleTag_Contain
  RankInfo = RankNumber:1 UnitType:Swordsman Position:X:50 Y:0 Position:X:50 Y:20 Position:X:50 Y:-20 Position:X:50 Y:40 Position:X:50 Y:-40
  RankInfo = RankNumber:2 UnitType:Swordsman Position:X:30 Y:0 Position:X:30 Y:20 Position:X:30 Y:-20 Position:X:30 Y:40 Position:X:30 Y:-40
  RankInfo = RankNumber:3 UnitType:Swordsman Position:X:10 Y:0 Position:X:10 Y:20 Position:X:10 Y:-20 Position:X:10 Y:40 Position:X:10 Y:-40
  InitialPayload = Swordsman 15
  MeleeBehavior = Amoeba
  End
  FlankedDelay = 2000
 End
 LocomotorSet
  Locomotor = HordeLoco
  Condition = SET_NORMAL
  Speed = 50
 End
End
Object GuardedHall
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

TEST_CASE("guarded approach: melee soldiers reach the open sides of a defended building")
{
	CombatWorld w(kGuardedHall);
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	Object *hall = w.unit("GuardedHall", 'B', 635, 505);
	Object *rank = w.unit("SwordHorde", 'A', 215, 505);
	std::vector<Object *> guards;
	for (int i = 0; i < 5; ++i) guards.push_back(w.unit("Dummy", 'B', 565, 473 + 16 * i));
	w.buildMap();
	w.frames(6);
	const auto soldiers = w.membersOf(rank);
	REQUIRE(soldiers.size() == 6);
	REQUIRE(w.aiOf(rank)->aiAttackObject(hall, CMD_FROM_PLAYER));
	w.frames(105);
	for (auto *m : soldiers)
	{
		CHECK(w.aiOf(m)->isAttacking());
		const auto *machine = w.aiOf(m)->stateMachineOrNull();
		REQUIRE(machine);
		CHECK(machine->goalObject() == hall);
	}
	for (int i = 0; i < 5; ++i)
	{
		CHECK(guards[i]->getPosition()->x == 565.0f);
		CHECK(guards[i]->getPosition()->y == float(473 + 16 * i));
		CHECK(w.health(guards[i]) == 100.0f);
	}
}

TEST_CASE("guarded approach: march through open files without moving the enemy")
{
	movetest::MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	Object *a = w.spawn("Horde", 145, 505);
	Object *b = w.spawn("Horde", 505, 505, 3.14159265f, w.teamOf("Bob"));
	w.frames(9);
	const auto row = w.membersOf(a), guards = w.membersOf(b);
	REQUIRE(row.size() == 15);
	REQUIRE(guards.size() == 15);
	std::vector<Coord3D> posts;
	for (auto *guard : guards) posts.push_back(*guard->getPosition());
	w.aiOf(a)->aiMoveToPosition({875, 505, 0}, CMD_FROM_PLAYER);
	int overlaps = 0, displaced = 0;
	for (int tick = 0; tick < 118; ++tick)
	{
		w.frames(1);
		for (size_t i = 0; i < guards.size(); ++i)
		{
			const auto &g = *guards[i]->getPosition();
			if (g.x != posts[i].x || g.y != posts[i].y) ++displaced;
			for (auto *m : row)
			{
				const float x = SimMath::subf32(m->getPosition()->x, g.x), y = SimMath::subf32(m->getPosition()->y, g.y);
				// Even the centre of a single radius-eight soldier must stay outside the other soldier.
				if (SimMath::sumSquares3(x, y, 0.0f) < 64.0f) ++overlaps;
			}
		}
	}
	CHECK(overlaps == 0);
	CHECK(displaced == 0);
	CHECK(w.aiOf(a)->isIdle());
	CHECK(std::lround(a->getPosition()->x) == 875);
	for (auto *m : row)
	{
		const auto slot = w.hordeOf(a)->getMemberFormationPosition(m);
		CHECK(std::lround(m->getPosition()->x) == std::lround(slot.x));
		CHECK(std::lround(m->getPosition()->y) == std::lround(slot.y));
	}
}

TEST_CASE("guarded approach: files take both clear banks of a structure and rejoin in rank")
{
	for (bool closed : {false, true})
	{
		CAPTURE(closed);
		movetest::MoveWorld w;
		w.logic->setSimulationProfile(SimulationProfile::Uber);
		w.spawn("Block", 505, 505);
		if (closed) w.spawn("Block", 505, 405);
		Object *h = w.spawn("Horde", 195, 505);
		w.buildMap();
		w.frames(8);
		const auto row = w.membersOf(h);
		REQUIRE(row.size() == 15);
		w.aiOf(h)->aiMoveToPosition({825, 505, 0}, CMD_FROM_PLAYER);
		int upper = 0, lower = 0, blocked = 0, clipped = 0, cleared = 0, next = 0;
		bool crossed[15] = {};
		for (int tick = 1; tick <= 90; ++tick)
		{
			w.frames(1);
			for (size_t i = 0; i < row.size(); ++i)
			{
				const auto &pos = *row[i]->getPosition();
				const auto *ai = w.aiOf(row[i]);
				if (!w.ai->pathfinder().validMovementPosition(&ai->adapter(), ai->locomotorInfo(), LAYER_GROUND, &pos)) ++blocked;
				// Both endpoints can be clear when a file cuts through the corner.
				const auto &prev = row[i]->getRecordedPosition();
				for (float t : {0.25f, 0.5f, 0.75f})
				{
					const Coord3D sample{prev.x + t * (pos.x - prev.x), prev.y + t * (pos.y - prev.y), pos.z};
					if (!w.ai->pathfinder().validMovementPosition(&ai->adapter(), ai->locomotorInfo(), LAYER_GROUND, &sample)) ++clipped;
				}
				if (!crossed[i] && pos.x >= 505)
				{
					crossed[i] = true;
					if (pos.y < 465) ++upper;
					if (pos.y > 545) ++lower;
				}
				if (tick == 47 && pos.x >= 610) ++cleared;
				if (tick == 48 && pos.x >= 610) ++next;
			}
		}
		CHECK(blocked == 0);
		CHECK(clipped == 0);
		// On the closed bank the tenth soldier needs one more tick to
		// clear the corner now that the entire stride must stay outside.
		CHECK(cleared == (closed ? 9 : 15));
		CHECK(next == (closed ? 10 : 15));
		CHECK(upper == (closed ? 0 : 6));
		CHECK(lower == (closed ? 15 : 9));
		for (Object *m : row)
		{
			const auto home = w.hordeOf(h)->getMemberFormationPosition(m);
			CHECK(std::lround(m->getPosition()->x) == std::lround(home.x));
			CHECK(std::lround(m->getPosition()->y) == std::lround(home.y));
		}
	}
}

TEST_CASE("guarded approach: three melee ranks fill the front and both sides of a structure")
{
	for (bool defended : {false, true})
	{
		CAPTURE(defended);
		CombatWorld w(kGuardedHall);
		w.logic->setSimulationProfile(SimulationProfile::Uber);
		auto *hall = w.unit("GuardedHall", 'B', 505, 505);
		if (defended)
		{
			for (int i = 0; i < 5; ++i) w.unit("Dummy", 'B', 435, 473 + 16 * i);
		}
		auto *h = w.unit("Marchers", 'A', 195, 505);
		w.buildMap();
		w.frames(8);
		const auto row = w.membersOf(h);
		REQUIRE(row.size() == 15);
		REQUIRE(w.aiOf(h)->aiAttackObject(hall, CMD_FROM_PLAYER));
		w.frames(120);
		int attacking = 0, north = 0, south = 0, overlaps = 0;
		for (size_t i = 0; i < row.size(); ++i)
		{
			const auto &p = *row[i]->getPosition();
			for (size_t j = 0; j < i; ++j)
			{
				const auto &q = *row[j]->getPosition();
				if (SimMath::sumSquares2(SimMath::subf32(p.x, q.x), SimMath::subf32(p.y, q.y)) < 81.0f) ++overlaps;
			}
			auto *ai = w.aiOf(row[i]);
			if (!ai->isAttacking()) continue;
			REQUIRE(ai->stateMachineOrNull());
			CHECK(ai->stateMachineOrNull()->goalObject() == hall);
			if (p.y < 465) ++north;
			if (p.y > 545) ++south;
			++attacking;
		}
		CHECK(attacking == (defended ? 14 : 15));
		CHECK(north == 6);
		CHECK(south == (defended ? 8 : 4));
		CHECK(overlaps == 0);
	}
}

TEST_CASE("guarded approach: four battalions flank firing archers to strike one building")
{
	CombatWorld w(kGuardedHall);
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	auto *hall = w.unit("GuardedHall", 'B', 625, 505);
	auto *body = dynamic_cast<ActiveBody *>(hall->getBodyModule());
	REQUIRE(body);
	std::vector<Object *> bows, ranks;
	for (int i = -2; i <= 2; ++i) bows.push_back(w.unit("Archer", 'B', 515, 505 + i * 20));
	for (int i = 0; i < 4; ++i) ranks.push_back(w.unit("SwordHorde", 'A', 225 + (i / 2) * 100, 455 + (i % 2) * 100));
	w.buildMap();
	w.frames(5);
	for (auto *rank : ranks) REQUIRE(w.aiOf(rank)->aiAttackObject(hall, CMD_FROM_PLAYER));

	unsigned hit = 0;
	// A sword can land its blow and die to an arrow in the same tick.
	// Remember its rank before the dead member is detached from its horde.
	std::vector<std::pair<ObjectID, size_t>> roster;
	for (size_t i = 0; i < ranks.size(); ++i)
		for (auto *m : w.membersOf(ranks[i])) roster.emplace_back(m->getID(), i);
	int finalBlows = 0;
	int strikes = 0;
	int firstTen = 0;
	int overlaps = 0;
	bool underFire = false;
	for (int tick = 0; tick < 105; ++tick)
	{
		w.frames(1);
		for (auto *bow : bows) underFire |= w.aiOf(bow)->isAttacking();
		int attackers = 0;
		bool lastHit = false;
		const int before = strikes;
		for (size_t i = 0; i < ranks.size(); ++i)
		{
			for (auto *m : w.membersOf(ranks[i]))
			{
				if (w.aiOf(m)->currentVictim() == hall && w.aiOf(m)->isAttacking()) ++attackers;
				const Coord3D &p = *m->getPosition();
				for (auto *bow : bows)
				{
					const Coord3D &q = *bow->getPosition();
					if (SimMath::sumSquares2(SimMath::subf32(p.x, q.x), SimMath::subf32(p.y, q.y)) < 64.0f) ++overlaps;
				}
			}
		}
		// The body remembers only the last damager of a simultaneous volley.
		// Count every firing sword, including one detached on its last swing.
		for (const auto &[id, rank] : roster)
		{
			auto *m = w.byId(id);
			if (!m) continue;
			const auto *weapon = m->getWeapons()->currentWeapon();
			if (!weapon || weapon->lastFireFrame() != w.logic->getFrame()) continue;
			if (w.health(m) == 0.0f)
				++finalBlows;
			else
				CHECK(w.aiOf(m)->currentVictim() == hall);
			hit |= 1u << rank;
			++strikes;
			if (body->lastDamager() == id) lastHit = true;
		}
		if (attackers >= 10 && !firstTen) firstTen = tick + 1;
		if (strikes != before) CHECK(lastHit);
		CHECK(w.health(hall) == float(100000 - 5 * strikes));
	}
	CHECK(firstTen == 41);
	CHECK(finalBlows == 2);
	CHECK(strikes == 131);
	CHECK(underFire);
	CHECK(hit == 0xFu);
	CHECK(overlaps == 0);
	for (int i = 0; i < 5; ++i)
	{
		CHECK(bows[i]->getPosition()->x == 515.0f);
		CHECK(bows[i]->getPosition()->y == float(465 + 20 * i));
		CHECK(w.health(bows[i]) == 60.0f);
	}
}
