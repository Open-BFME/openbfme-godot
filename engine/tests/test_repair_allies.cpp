// OpenBFME. GPL-3.0.
// ActionManager::canRepairObject (RW 0x82D7F2 / BFME2 0x81CE99): what a builder or a battalion of peasants may repair. Retail data on a retail map; Player_3 is
// the local player's ally, Player_2 the enemy.

#include "doctest.h"
#include "HudTestUtil.h"

#include "Common/Player.h"
#include "GameLogic/ActionManager.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Combat/CombatState.h"
#include "GameLogic/Damage.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Module/DozerAIUpdate.h"
#include "GameLogic/Module/HordeWorkerAIUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SkirmishAI/AIActuator.h"
#include "GameLogic/SkirmishAI/AIKnowledge.h"
#include "GameLogic/System/ShroudManager.h"

#include <algorithm>
#include <set>
#include <vector>

namespace
{
struct Scene
{
	hudtest::Rig rig;
	decltype(hudtest::shared().world->enterContext()) context;
	Player *ally = nullptr, *enemy = nullptr;
	Coord3D at{};

	Scene()
		: rig(hudtest::shared(), "map mp fall back 4p", "FactionMen", "FactionMen")
		, context(hudtest::shared().world->enterContext())
	{
		rig.game->shroud().setDisplayed(false);
		rig.logic().combat().setAutoAcquireEnabled(false);
		ally = rig.game->players().findPlayerWithName("Player_3");
		enemy = rig.game->players().findPlayerWithName("Player_2");
		REQUIRE(ally);
		REQUIRE(enemy);
		at = rig.freeSpot(2800.0f, 1400.0f, 260.0f);
	}
	Object *structure(const char *name, Player *owner, float ratio)
	{
		Object *o = rig.make(name, at.x, at.y, owner);
		o->friend_onBuildComplete();
		auto *body = dynamic_cast<ActiveBody *>(o->getBodyModule());
		REQUIRE(body);
		body->internalChangeHealth(body->getMaxHealth() * ratio - body->getHealth());
		return o;
	}
	// runs until `o` is whole; the ids of everything that healed it as its sole healer. A barracks also heals itself, which names no healer.
	std::set<ObjectID> healersUntilWhole(Object &o, int frames)
	{
		std::set<ObjectID> healers;
		const BodyModuleInterface &body = *o.getBodyModule();
		for (int i = 0; i < frames && body.getHealth() != body.getMaxHealth(); ++i)
		{
			rig.frame(1);
			if (o.soleHealingBenefactor() != INVALID_ID)
			{
				healers.insert(o.soleHealingBenefactor());
			}
		}
		CHECK(body.getHealth() == body.getMaxHealth());
		return healers;
	}
};

// asked as a script does, so that a structure the player does not see yet cannot be the reason of a refusal
bool may(const Object *repairer, const Object *structure)
{
	return ActionManager::canRepairObject(*repairer, *structure, CMD_FROM_SCRIPT);
}
} // namespace

TEST_CASE("repair allies retail: a click with a builder on an ally's damaged barracks repairs it")
{
	if (!hudtest::haveWorld("repair an ally's barracks"))
	{
		return;
	}
	Scene s;
	Object *barracks = s.structure("GondorBarracks", s.ally, 0.95f);
	Object *porter = s.rig.make("MenPorter", s.at.x + 150.0f, s.at.y);
	s.rig.frame(3);
	s.rig.lookAt(*porter->getPosition());
	const ICoord2D from = s.rig.screenOf(*porter->getPosition());
	s.rig.leftClick(from.x, from.y);
	s.rig.frame(1);
	REQUIRE(s.rig.input->ui().selected() == std::vector<ObjectID>{ porter->getID() });
	const size_t before = s.rig.input->messageLog().size();
	const ICoord2D to = s.rig.screenOf(*barracks->getPosition());
	s.rig.leftClick(to.x, to.y);
	int orders = 0;
	for (size_t i = before; i < s.rig.input->messageLog().size(); ++i)
	{
		orders += s.rig.input->messageLog()[i].rfind("MSG_DO_REPAIR", 0) == 0 ? 1 : 0;
	}
	CHECK(orders == 1);
	s.rig.frame(2);
	auto *builder = dynamic_cast<DozerAIUpdate *>(porter->getAIUpdateInterface());
	REQUIRE(builder);
	CHECK(builder->repairing());
	CHECK(s.healersUntilWhole(*barracks, 3000) == std::set<ObjectID>{ porter->getID() });
	CHECK(barracks->getControllingPlayer() == s.ally);
	s.rig.frame(2);
	CHECK_FALSE(builder->repairing());
}

TEST_CASE("repair allies retail: a peasant battalion repairs an ally's barracks and returns")
{
	if (!hudtest::haveWorld("peasants repair an ally's barracks"))
	{
		return;
	}
	Scene s;
	Object *barracks = s.structure("GondorBarracks", s.ally, 0.5f);
	Object *horde = s.rig.make("RohanPeasantHorde", s.at.x + 180.0f, s.at.y);
	s.rig.frame(5);
	auto *workers = dynamic_cast<HordeWorkerAIUpdate *>(horde->getAIUpdateInterface());
	REQUIRE(workers);
	REQUIRE(workers->aiRepair(*barracks, CMD_FROM_PLAYER));
	const auto *list = horde->getContain()->getContainedItemsList();
	const std::vector<Object *> peasants(list->begin(), list->end());
	REQUIRE(peasants.size() == 10u);
	// the barracks heals itself too, so the peasants at work are counted, not only its health
	const auto atWork = [&] {
		return std::count_if(peasants.begin(), peasants.end(), [](Object *o) {
			const auto *worker = dynamic_cast<DozerAIUpdate *>(o->getAIUpdateInterface());
			return worker && worker->repairing() && worker->working();
		});
	};
	std::ptrdiff_t most = 0;
	const BodyModuleInterface &body = *barracks->getBodyModule();
	for (int i = 0; i < 1000 && body.getHealth() != body.getMaxHealth(); ++i)
	{
		s.rig.frame(1);
		most = std::max(most, atWork());
	}
	CHECK(most == 10);
	CHECK(body.getHealth() == body.getMaxHealth());
	s.rig.frame(3);
	CHECK(workers->repairTarget() == INVALID_ID);
	CHECK(horde->getContain()->getContainedItemsList()->size() == 10u);
}

TEST_CASE("repair allies retail: the refusals of canRepairObject")
{
	if (!hudtest::haveWorld("repair refusals"))
	{
		return;
	}
	Scene s;
	const Object *porter = s.rig.make("MenPorter", s.at.x + 200.0f, s.at.y);
	const Object *soldier = s.rig.make("GondorBoromir", s.at.x + 200.0f, s.at.y + 60.0f);
	const Object *worker = s.rig.make("MordorWorker", s.at.x + 200.0f, s.at.y - 60.0f);
	Object *own = s.structure("GondorBarracks", s.rig.local, 0.5f);
	CHECK(may(porter, own));
	CHECK_FALSE(may(soldier, own));  // not a DOZER
	CHECK_FALSE(may(worker, own));   // named MordorWorker (RW 0x82D815)
	CHECK_FALSE(may(porter, porter)); // not a STRUCTURE
	CHECK_FALSE(may(porter, s.structure("GondorBarracks", s.enemy, 0.5f)));
	CHECK_FALSE(may(porter, s.structure("GondorBarracks", s.rig.local, 1.0f)));
	CHECK_FALSE(may(porter, s.structure("MenWallHubSmall", s.rig.local, 0.5f)));     // a WALL_UPGRADE
	CHECK_FALSE(may(porter, s.structure("MenWallSegmentSmall", s.rig.local, 0.5f))); // no WorkerName
	own->setStatus(OBJECT_STATUS_UNDER_CONSTRUCTION, true);
	CHECK_FALSE(may(porter, own));
	own->setStatus(OBJECT_STATUS_UNDER_CONSTRUCTION, false);
	CHECK(may(porter, own));
}

TEST_CASE("repair allies retail: a builder brings a destroyed Shire farm back (KeepSelectableWhenDead, RW 0x690629), a destroyed barracks not")
{
	if (!hudtest::haveWorld("repair a ruin"))
	{
		return;
	}
	Scene s;
	Object *farm = s.structure("ShireLongbottomFarm", s.rig.local, 1.0f);
	Object *porter = s.rig.make("MenPorter", s.at.x + 200.0f, s.at.y);
	s.rig.frame(3);
	farm->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	s.rig.frame(3);
	const int rubble = CombatNames::modelCondition("RUBBLE"), reallyDamaged = CombatNames::modelCondition("REALLYDAMAGED");
	CHECK(rubble == 5); // Object + 0x10C bit 5 (RW 0x690632)
	CHECK(reallyDamaged == 4);
	REQUIRE(farm->isEffectivelyDead());
	REQUIRE(farm->testModelCondition(rubble));

	s.rig.lookAt(*porter->getPosition());
	const ICoord2D from = s.rig.screenOf(*porter->getPosition());
	s.rig.leftClick(from.x, from.y);
	s.rig.frame(1);
	REQUIRE(s.rig.input->ui().selected() == std::vector<ObjectID>{ porter->getID() });
	const ICoord2D to = s.rig.screenOf(*farm->getPosition());
	s.rig.leftClick(to.x, to.y);
	s.rig.frame(2);
	auto *builder = dynamic_cast<DozerAIUpdate *>(porter->getAIUpdateInterface());
	REQUIRE(builder);
	REQUIRE(builder->repairing());
	const ObjectID farmID = farm->getID();
	for (int i = 0; i < 1000 && farm && farm->isEffectivelyDead(); ++i)
	{
		s.rig.frame(1);
		farm = s.rig.logic().findObjectByID(farmID);
	}
	REQUIRE(farm);
	CHECK_FALSE(farm->isEffectivelyDead());
	CHECK_FALSE(farm->testModelCondition(rubble));
	CHECK(farm->testModelCondition(reallyDamaged));
	CHECK(s.healersUntilWhole(*farm, 3000) == std::set<ObjectID>{ porter->getID() });
	CHECK_FALSE(farm->testModelCondition(reallyDamaged));

	Object *barracks = s.structure("GondorBarracks", s.rig.local, 1.0f);
	barracks->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	CHECK(barracks->isEffectivelyDead());
	CHECK_FALSE(may(porter, barracks));
}

TEST_CASE("repair allies retail: the commander's hands send a builder to an ally's damaged barracks, not to a whole one or an enemy's")
{
	if (!hudtest::haveWorld("the commander repairs an ally's barracks"))
	{
		return;
	}
	Scene s;
	GameLogic &logic = s.rig.logic();
	logic.shroud()->revealMapForPlayerPermanently(s.rig.index());
	const ObjectID porter = s.rig.make("MenPorter", s.at.x + 200.0f, s.at.y)->getID();
	std::vector<GameMessage> sent;
	const auto work = [&](Object *structure) {
		s.rig.frame(3);
		AIKnowledge known;
		known.update(logic, *s.rig.local);
		sent.clear();
		const AIActuator::Result result = AIActuator(logic, *s.rig.local, known, [&](const GameMessage &m) { sent.push_back(m); }).work({ porter }, structure->getID());
		const ObjectID id = structure->getID();
		logic.destroyObject(structure);
		s.rig.frame(1);
		if (result == AIActuator::Result::Sent)
		{
			REQUIRE_FALSE(sent.empty());
			CHECK(sent.back().getType() == MSG_DO_REPAIR);
			CHECK(sent.back().getArgument(0)->objectID == id);
		}
		return result;
	};
	CHECK(work(s.structure("GondorBarracks", s.ally, 0.5f)) == AIActuator::Result::Sent);
	CHECK(work(s.structure("GondorBarracks", s.ally, 1.0f)) == AIActuator::Result::NotNow);
	CHECK(work(s.structure("GondorBarracks", s.enemy, 0.5f)) == AIActuator::Result::BadTarget);
}
