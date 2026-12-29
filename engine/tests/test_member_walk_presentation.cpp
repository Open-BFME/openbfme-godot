// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "GameClient/ClientEvents.h"
#include "GameClient/LogicSnapshot.h"
#include "GameLogic/Module/AIUpdate.h"
#include "MoveTestUtil.h"
#include "CombatTestUtil.h"

namespace
{
std::vector<int> walkEvents(ClientEventRecorder &recorder, ObjectID id)
{
	std::vector<int> events;
	for (const ClientEvent &e : recorder.take())
	{
		if (e.object == id && e.kind == ClientEvent::MODEL_CONDITION && e.bit == AIUpdateInterface::modelConditionBit("MOVING"))
		{
			events.push_back(e.on ? 1 : 0);
		}
	}
	return events;
}
} // namespace

TEST_CASE("member walk: an idle soldier waits on the client and resumes without a second order")
{
	for (bool enhanced : {false, true})
	{
		CAPTURE(enhanced);
		movetest::MoveWorld w;
		w.logic->setSimulationProfile(enhanced ? SimulationProfile::Uber : SimulationProfile::Faithful);
		w.buildMap();
		Object *h = w.spawn("Horde", 405, 505);
		w.frames(10);
		auto members = w.membersOf(h);
		REQUIRE(members.size() == 15);
		Object *m = members[0];
		const int moving = AIUpdateInterface::modelConditionBit("MOVING");
		const ObjectID id = m->getID();
		ClientEventRecorder recorder(*w.logic);
		auto initial = LogicSnapshot::build(*w.logic, nullptr, false, 0);
		w.frames(1);
		w.aiOf(m)->mover().setGoalTypeRaw(AIGOAL_EXPLICIT_WITH_PATH);
		m->setModelConditionState(moving, true);
		recorder.modelConditionChanged(*m, moving, true);
		const auto snapshot = LogicSnapshot::build(*w.logic, initial.get(), false, 0);
		const auto hash = w.logic->computeStateHash();
		recorder.resolveMemberWalks(*snapshot);
		CHECK(walkEvents(recorder, id) == std::vector<int>{enhanced ? 0 : 1});
		CHECK(m->testModelCondition(moving));
		CHECK(w.logic->computeStateHash() == hash);
		recorder.resolveMemberWalks(*snapshot);
		CHECK(walkEvents(recorder, id).empty());

		// A cancelled order never resumes, even if another goal moves the soldier.
		m->setModelConditionState(moving, false);
		recorder.modelConditionChanged(*m, moving, false);
		recorder.resolveMemberWalks(*snapshot);
		CHECK(walkEvents(recorder, id) == std::vector<int>{0});
		recorder.resolveMemberWalks(*snapshot);
		CHECK(walkEvents(recorder, id).empty());

		// Explicit and angle goals keep their own animations while stationary.
		m->setModelConditionState(moving, true);
		for (const AIGoalType type : {AIGOAL_EXPLICIT, AIGOAL_ANGLE})
		{
			w.aiOf(m)->mover().setGoalTypeRaw(type);
			recorder.modelConditionChanged(*m, moving, true);
			recorder.resolveMemberWalks(*snapshot);
			CHECK(walkEvents(recorder, id) == std::vector<int>{1});
		}
		w.aiOf(m)->mover().setGoalTypeRaw(AIGOAL_EXPLICIT_WITH_PATH);
		recorder.modelConditionChanged(*m, moving, true);
		recorder.resolveMemberWalks(*snapshot);
		CHECK(walkEvents(recorder, id) == std::vector<int>{enhanced ? 0 : 1});

		// The first changed transform resumes the walk even if the order stayed live.
		Coord3D p = *m->getPosition();
		p.x = 419.0f;
		m->setPosition(&p);
		const auto moved = LogicSnapshot::build(*w.logic, snapshot.get(), false, 0);
		recorder.resolveMemberWalks(*moved);
		const auto expected = enhanced ? std::vector<int>{1} : std::vector<int>{};
		CHECK(walkEvents(recorder, id) == expected);
		recorder.resolveMemberWalks(*moved);
		CHECK(walkEvents(recorder, id).empty());

		recorder.modelConditionChanged(*m, moving, true);
		recorder.resolveMemberWalks(*moved);
		CHECK(walkEvents(recorder, id) == std::vector<int>{1});
	}
}

TEST_CASE("member walk: a new attack order releases the client hold without waiting for translation")
{
	movetest::MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	Object *h = w.spawn("Horde", 405, 505);
	w.frames(10);
	auto members = w.membersOf(h);
	REQUIRE(members.size() == 15);
	Object *m = members[0];
	const int moving = AIUpdateInterface::modelConditionBit("MOVING");
	ClientEventRecorder recorder(*w.logic);
	const auto initial = LogicSnapshot::build(*w.logic, nullptr, false, 0);
	w.frames(1);
	w.aiOf(m)->mover().setGoalTypeRaw(AIGOAL_EXPLICIT_WITH_PATH);
	m->setModelConditionState(moving, true);
	recorder.modelConditionChanged(*m, moving, true);
	const auto snapshot = LogicSnapshot::build(*w.logic, initial.get(), false, 0);
	recorder.resolveMemberWalks(*snapshot);
	CHECK(walkEvents(recorder, m->getID()) == std::vector<int>{0});
	REQUIRE(w.aiOf(h)->aiAttackMoveToPosition({705.0f, 505.0f, 0.0f}, CMD_FROM_PLAYER));
	REQUIRE(w.aiOf(h)->attackMoveActive());
	recorder.resolveMemberWalks(*snapshot);
	CHECK(walkEvents(recorder, m->getID()) == std::vector<int>{1});
	recorder.resolveMemberWalks(*snapshot);
	CHECK(walkEvents(recorder, m->getID()).empty());
}

TEST_CASE("member walk: a live formation order waits through an in-place turn and resumes on translation")
{
	for (const auto profile : {SimulationProfile::Faithful, SimulationProfile::Uber})
	{
		movetest::MoveWorld w;
		w.logic->setSimulationProfile(profile);
		w.buildMap();
		auto *h = w.spawn("Horde", 405, 505);
		w.frames(10);
		auto *m = w.membersOf(h).at(0);
		const int moving = AIUpdateInterface::modelConditionBit("MOVING");
		ClientEventRecorder recorder(*w.logic);
		auto prev = LogicSnapshot::build(*w.logic, nullptr, false, 0);
		w.frames(1);
		auto &mover = w.aiOf(m)->mover();
		mover.startingMove();
		mover.setGoalTypeRaw(AIGOAL_EXPLICIT_WITH_PATH);
		m->setOrientation(1.0f);
		m->setModelConditionState(moving, true);
		recorder.modelConditionChanged(*m, moving, true);
		const auto turn = LogicSnapshot::build(*w.logic, prev.get(), false, 0);
		REQUIRE(mover.isMoving());
		REQUIRE(turn->find(m->getID())->lastMovedFrame == turn->frame);
		const auto hash = w.logic->computeStateHash();
		recorder.resolveMemberWalks(*turn);
		const bool enhanced = profile == SimulationProfile::Uber;
		CHECK(walkEvents(recorder, m->getID()) == std::vector<int>{enhanced ? 0 : 1});
		CHECK(w.logic->computeStateHash() == hash);
		recorder.resolveMemberWalks(*turn);
		CHECK(walkEvents(recorder, m->getID()).empty());

		Coord3D p = *m->getPosition();
		p.y = 512.0f;
		m->setPosition(&p);
		const auto step = LogicSnapshot::build(*w.logic, turn.get(), false, 0);
		recorder.resolveMemberWalks(*step);
		const auto expected = enhanced ? std::vector<int>{1} : std::vector<int>{};
		CHECK(walkEvents(recorder, m->getID()) == expected);
		recorder.resolveMemberWalks(*step);
		CHECK(walkEvents(recorder, m->getID()).empty());
	}
}

TEST_CASE("member walk: loading a waiting soldier holds only the drawable until the next step")
{
	for (bool enhanced : {false, true})
	{
		CAPTURE(enhanced);
		movetest::MoveWorld w;
		w.logic->setSimulationProfile(enhanced ? SimulationProfile::Uber : SimulationProfile::Faithful);
		w.buildMap();
		Object *h = w.spawn("Horde", 405, 505);
		w.frames(11);
		auto members = w.membersOf(h);
		REQUIRE(members.size() == 15);
		Object *m = members[0];
		const int moving = AIUpdateInterface::modelConditionBit("MOVING");
		w.aiOf(m)->mover().setGoalTypeRaw(AIGOAL_EXPLICIT_WITH_PATH);
		m->setModelConditionState(moving, true);
		ClientEventRecorder recorder(*w.logic);
		ObjectClientHooks *prior = m->clientHooks();
		m->friend_bindToClient(&recorder);
		recorder.loadedObject(*m);
		m->friend_bindToClient(prior);

		// LiveGame drops snapshot history on load. No new MOVING edge follows.
		const auto snapshot = LogicSnapshot::build(*w.logic, nullptr, false, 0);
		const auto hash = w.logic->computeStateHash();
		recorder.resolveMemberWalks(*snapshot);
		std::vector<int> restored;
		for (const auto &event : recorder.take())
		{
			if (event.object == m->getID() && event.kind == ClientEvent::MODEL_CONDITIONS)
				restored.push_back(event.flags.test(moving) ? 1 : 0);
		}
		CHECK(restored == std::vector<int>{enhanced ? 0 : 1});
		CHECK(m->testModelCondition(moving));
		CHECK(w.logic->computeStateHash() == hash);
		recorder.resolveMemberWalks(*snapshot);
		CHECK(walkEvents(recorder, m->getID()).empty());

		Coord3D pos = *m->getPosition();
		pos.x = 419.0f;
		m->setPosition(&pos);
		const auto step = LogicSnapshot::build(*w.logic, snapshot.get(), false, 0);
		recorder.resolveMemberWalks(*step);
		const auto expected = enhanced ? std::vector<int>{1} : std::vector<int>{};
		CHECK(walkEvents(recorder, m->getID()) == expected);
		recorder.resolveMemberWalks(*step);
		CHECK(walkEvents(recorder, m->getID()).empty());
	}
}

TEST_CASE("member walk: a stalled melee order stops the walk on the client only")
{
	combattest::CombatWorld w(R"(Object CliffHall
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
)");
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	auto *hall = w.unit("CliffHall", 'B', 795, 505);
	auto *rank = w.unit("SwordHorde", 'A', 205, 505);
	w.buildMap();
	w.frames(5);
	const auto initial = LogicSnapshot::build(*w.logic, nullptr, false, 0);
	w.frames(1);
	REQUIRE(w.aiOf(rank)->aiAttackObject(hall, CMD_FROM_PLAYER));
	REQUIRE(w.aiOf(rank)->isAttacking());
	Object *m = w.membersOf(rank).front();
	auto *ai = w.aiOf(m);
	ai->hordeMemberMoveExplicit({305, 505, 0});
	const int moving = AIUpdateInterface::modelConditionBit("MOVING");
	m->setModelConditionState(moving, true);
	ClientEventRecorder recorder(*w.logic);
	recorder.modelConditionChanged(*m, moving, true);
	const auto snapshot = LogicSnapshot::build(*w.logic, initial.get(), false, 0);
	const auto hash = w.logic->computeStateHash();
	recorder.resolveMemberWalks(*snapshot);
	std::vector<int> walks;
	for (const auto &e : recorder.take())
		if (e.kind == ClientEvent::MODEL_CONDITION && e.object == m->getID() && e.bit == moving)
			walks.push_back(e.on ? 1 : 0);
	CHECK(walks == std::vector<int>{0});
	CHECK(m->testModelCondition(moving));
	CHECK(w.logic->computeStateHash() == hash);
}
