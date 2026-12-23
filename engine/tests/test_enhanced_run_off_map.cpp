// OpenBFME unit tests. GPL-3.0.
// The run off the map in Enhanced (SimulationProfile::Uber): the unit keeps its full speed and is gone one step before its goal. Original keeps retail's
// braking and halt (RW 0x74BA18, RW 0x5E594A). See GameLogic/AI/AIRunOffMapState.h.

#include "doctest.h"

#include "CombatTestUtil.h"

#include "GameLogic/AI/AIRunOffMapState.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/Module/AIUpdate.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace
{
struct Run
{
	std::vector<long> speeds; ///< at every frame, in thousandths of a unit
	Coord3D last{ 0.0f, 0.0f, 0.0f };
	int frames = 0;
};

Run runOff(SimulationProfile profile, bool dies = false, bool saves = false)
{
	combattest::CombatWorld w;
	w.logic->setSimulationProfile(profile);
	const std::string error = w.w.load("Locomotor TestBrakingLoco\n Surfaces = GROUND\n TurnTime = 1500\n TurnTimeDamaged = 1500\n Acceleration = 1500\n Braking = 2000\n FastTurnRadius = 48\n"
		" MinTurnSpeed = 10%\n ZAxisBehavior = NO_Z_MOTIVE_FORCE\n Appearance = FOUR_WHEELS\n StickToGround = Yes\n CloseEnoughDist = 2\nEnd\n"
		"Object TestBrakingHorse\n KindOf = CAVALRY SELECTABLE\n Body = ActiveBody BodyTag\n  MaxHealth = 100\n End\n"
		" Behavior = AIUpdateInterface AITag\n End\n Behavior = RunOffMapBehavior RunTag\n  DieOnMap = " + std::string(dies ? "Yes" : "No") + "\n End\n"
		" Geometry = CYLINDER\n GeometryMajorRadius = 8\n GeometryMinorRadius = 8\n GeometryHeight = 20\n"
		" LocomotorSet\n  Locomotor = TestBrakingLoco\n  Condition = SET_NORMAL\n  Speed = 105\n End\nEnd\n");
	REQUIRE_MESSAGE(error.empty(), error);
	w.buildMap();
	const ObjectID id = w.unit("TestBrakingHorse", 'A', 300, 0)->getID();
	REQUIRE(w.byId(id)->getAIUpdateInterface()->stateMachine().currentState()->id() == (dies ? AI_MOVE_AND_DIE : AI_MOVE_AND_DELETE));
	Run r;
	for (; r.frames < 200; ++r.frames)
	{
		if (saves && r.frames == 8)
		{
			std::vector<std::uint8_t> saved;
			std::string why;
			REQUIRE_MESSAGE(w.logic->saveSnapshot(saved, &why), why);
			REQUIRE_MESSAGE(w.logic->loadSnapshot(saved, &why), why);
		}
		Object *o = w.byId(id);
		if (!o || o->isEffectivelyDead())
		{
			break;
		}
		r.last = *o->getPosition();
		r.speeds.push_back(std::lround(o->getAIUpdateInterface()->curLocomotor()->speed() * 1000.0f));
		w.frames(1);
	}
	return r;
}
} // namespace

TEST_CASE("enhanced run off map: the unit keeps its full speed to the end; in Original it brakes and creeps to its goal, as in retail")
{
	const Run original = runOff(SimulationProfile::Faithful);
	CHECK(original.frames == 24);
	CHECK(original.speeds == std::vector<long>{ 0, 0, 0, 2625, 5250, 7875, 10500, 13125, 15750, 18375, 21000, 18900, 16800, 14700, 12600, 10500, 8400, 6300, 4200, 4200, 2100, 2100, 2100, 2100 });

	const Run enhanced = runOff(SimulationProfile::Uber);
	CHECK(enhanced.frames == 16);
	CHECK(enhanced.speeds == std::vector<long>{ 0, 0, 0, 2625, 5250, 7875, 10500, 13125, 15750, 18375, 21000, 21000, 21000, 21000, 21000, 21000 });
	CHECK(enhanced.last.x == 499.5f); // the goal is (500, 0): less than the next step
	CHECK(enhanced.last.y == 0.0f);
}

TEST_CASE("enhanced run off map: a unit that dies on the map brakes in both modes")
{
	const Run original = runOff(SimulationProfile::Faithful, true);
	const Run enhanced = runOff(SimulationProfile::Uber, true);
	CHECK(original.frames == 26); // the kill lands two frames after the goal is reached
	CHECK(enhanced.frames == original.frames);
	CHECK(enhanced.speeds == original.speeds);
}

TEST_CASE("enhanced run off map: a game saved during the run ends as the unsaved one")
{
	const Run plain = runOff(SimulationProfile::Uber);
	const Run saved = runOff(SimulationProfile::Uber, false, true);
	CHECK(saved.frames == plain.frames);
	CHECK(saved.speeds == plain.speeds);
	CHECK(saved.last.x == plain.last.x);
	CHECK(saved.last.y == plain.last.y);
}
