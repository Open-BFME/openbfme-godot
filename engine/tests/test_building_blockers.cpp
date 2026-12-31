// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "CombatTestUtil.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/WeaponState.h"

#include <set>
#include <vector>

using namespace combattest;

namespace
{
constexpr char kGate[] = R"(Object GateHall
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

TEST_CASE("building blockers: only trapped swordsmen fight through a screen and resume the ordered attack")
{
	enum Lane { Open, Gap, Sealed, Protected };
	for (const auto scene : {Open, Gap, Sealed, Protected})
	{
		CAPTURE(static_cast<int>(scene));
		CombatWorld w(kGate);
		w.logic->setSimulationProfile(SimulationProfile::Uber);
		auto *hall = w.unit("GateHall", 'B', 625, 505);
		auto *line = w.unit("ArcherHorde", 'B', 505, 505);
		// Give the defenders two open flanks, just a narrow gap, or a
		// pass they seal completely. Keep the same ranks in each case.
		const int width = scene == Gap ? 6 : 4;
		if (scene != Open)
		{
			for (int x = 0; x <= 98; ++x)
				for (int dy : {-width - 1, -width, width, width + 1}) w.terrain.cliff.insert({x, 50 + dy});
		}
		const std::vector<Object *> ranks{w.unit("SwordHorde", 'A', 225, 505), w.unit("SwordHorde", 'A', 325, 505)};
		w.buildMap();
		w.frames(5);
		REQUIRE(w.membersOf(line).size() == 6u);
		if (scene == Protected)
			for (auto *m : w.membersOf(line)) m->setStatus((unsigned)CombatNames::statuses().noAttackFromAI, true);
		for (auto *h : ranks)
		{
			REQUIRE(w.membersOf(h).size() == 6u);
			for (auto *m : w.membersOf(h)) m->getBodyModule()->setMaxHealth(10000.0f, 1);
			REQUIRE(w.aiOf(h)->aiAttackObject(hall, CMD_FROM_PLAYER));
		}
		int ordersLost = 0, wrongVictim = 0, firstHit = 0, attacks = 0;
		std::set<ObjectID> struck, resumed, reached;
		for (int tick = 1; tick <= 120; ++tick)
		{
			w.frames(1);
			for (auto *h : ranks)
			{
				if (w.aiOf(h)->currentVictim() != hall) ++ordersLost;
				for (auto *m : w.membersOf(h))
				{
					auto *ai = w.aiOf(m);
					Object *victim = ai->currentVictim();
					if (victim && victim != hall)
					{
						++attacks;
						if (victim->getContainedBy() != line) ++wrongVictim;
					}
					const auto *weapon = m->getWeapons()->currentWeapon();
					if (victim && weapon && weapon->lastFireFrame() == w.logic->getFrame())
					{
						if (victim == hall)
						{
							reached.insert(m->getID());
							if (struck.count(m->getID())) resumed.insert(m->getID());
						}
						else
						{
							// An order alone does not prove this soldier dealt damage.
							const auto *body = dynamic_cast<ActiveBody *>(victim->getBodyModule());
							if (body && body->lastDamager() == m->getID() && body->lastDamageFrame() == w.logic->getFrame())
							{
								struck.insert(m->getID());
								if (!firstHit) firstHit = tick;
							}
						}
					}
				}
			}
		}
		CHECK(ordersLost == 0);
		CHECK(wrongVictim == 0);
		if (scene == Gap)
		{
			CHECK(firstHit == 20);
			CHECK(struck.size() == 9u);
			CHECK(resumed.size() == 3u);
			CHECK(w.health(hall) == 99790.0f);
		}
		else if (scene == Sealed)
		{
			CHECK(firstHit == 30);
			// Two distinct swordsmen land blows in the sealed pass.
			// Neither those soldiers nor the reserves can reach the building.
			CHECK(struck.size() == 2u);
			CHECK(reached.empty());
			CHECK(resumed.empty());
			CHECK(attacks == 140);
			CHECK(w.health(hall) == 100000.0f);
		}
		else
		{
			CHECK(attacks == 0);
			CHECK(reached.size() == (scene == Open ? 12u : 0u));
		}
	}
}
