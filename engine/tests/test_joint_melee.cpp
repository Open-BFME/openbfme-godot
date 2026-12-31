// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "CombatTestUtil.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Combat/CombatState.h"
#include "GameLogic/WeaponState.h"
#include "GameLogic/SimMath.h"

using namespace combattest;

TEST_CASE("joint melee: ten battalions flank one durable enemy formation")
{
	CombatWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	Object *target = w.unit("SwordHorde", 'B', 605, 505);
	std::vector<Object *> ranks;
	for (int i = 0; i < 10; ++i)
		ranks.push_back(w.unit("SwordHorde", 'A', 205 + (i / 5) * 110, 305 + (i % 5) * 100));
	w.buildMap();
	w.frames(5);
	const auto defenders = w.membersOf(target);
	REQUIRE(defenders.size() == 6);
	for (Object *enemy : defenders) enemy->getBodyModule()->setMaxHealth(10000.0f, 1);
	for (Object *h : ranks)
	{
		for (Object *m : w.membersOf(h)) m->getBodyModule()->setMaxHealth(10000.0f, 1);
		REQUIRE(w.aiOf(h)->aiAttackObject(target, CMD_FROM_PLAYER));
	}
	// Use each defender's last damager to witness actual blows from
	// all sides. A raised sword or an attack order does not prove a hit.
	// Count blows beyond each outermost defender. The attackers start to the left.
	int rear = 0, north = 0, south = 0, overlaps = 0;
	// Multiple blows in one frame overwrite lastDamager. Trace actual
	// health losses as well so every attacking battalion is accounted for.
	unsigned hit = 0, dealt = 0;
	w.logic->combat().setDamageTrace([&](const Object &victim, std::uint32_t id, float, float taken) {
		if (victim.getContainedBy() != target || taken <= 0.0f) return;
		for (size_t i = 0; i < ranks.size(); ++i)
			for (auto *member : w.membersOf(ranks[i]))
				if (member->getID() == id) dealt |= 1u << i;
	});
	for (int tick = 1; tick <= 100; ++tick)
	{
		w.frames(1);
		for (size_t i = 0; i < ranks.size(); ++i)
		{
			for (Object *m : w.membersOf(ranks[i]))
			{
				const auto &pos = *m->getPosition();
				for (Object *e : defenders)
				{
					const auto &p = *e->getPosition();
					if (SimMath::sumSquares2(SimMath::subf32(p.x, pos.x), SimMath::subf32(p.y, pos.y)) < 64.0f) ++overlaps;
				}
				auto *victim = w.aiOf(m)->currentVictim();
				if (!victim || victim->getContainedBy() != target) continue;
				const auto *weapon = m->getWeapons()->currentWeapon();
				if (!weapon || weapon->lastFireFrame() != w.logic->getFrame()) continue;
				const auto *body = dynamic_cast<const ActiveBody *>(victim->getBodyModule());
				if (!body || body->lastDamager() != m->getID()) continue;
				hit |= 1u << i;
				bool beyond = true, above = true, below = true;
				for (Object *e : defenders)
				{
					beyond &= pos.x > e->getPosition()->x;
					above &= pos.y > e->getPosition()->y;
					below &= pos.y < e->getPosition()->y;
				}
				if (beyond) ++rear;
				if (above) ++north;
				if (below) ++south;
			}
		}
	}
	int damage = 0;
	for (Object *enemy : defenders) damage += SimMath::fistp32(SimMath::subf32(10000.0f, w.health(enemy)));
	w.logic->combat().setDamageTrace({});
	CHECK(dealt == 0x3ffu);
	CHECK(hit == 0x3feu);
	CHECK(rear == 15);
	CHECK(north == 43);
	CHECK(south == 44);
	CHECK(damage == 1415);
	CHECK(overlaps == 0);
}
