// OpenBFME. ATTACKMOVE-2 tests: RotWK's AIAttackMoveToState retry tail (RW 0x755798 .. 0x755A18, BFME2 0x753C8B; onEnter RW 0x75060F sets 5 retries):
// a march whose move ends at least 80 from its path goal (6400.0 <= dy^2 + dx^2, RW 0xC2B3B0) uses one retry, sleeps 3 x LOGICFRAMES_PER_SECOND frames
// (RW 0xD9F608 = 5) and repaths; with no retry left, or within 80, the attack-move ends. Synthetic data, no retail files.
#include "doctest.h"

#include "CombatTestUtil.h"

#include "GameLogic/AI/AIStateMachine.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Module/AIUpdate.h"

#include <string>
#include <vector>

using namespace combattest;

namespace
{
// the object status the move state refuses to walk with (AIMoveToState::update: isStatusImmobile -> failure): a march that keeps failing far from its goal
unsigned immobileStatus() { return (unsigned)CombatNames::status("IMMOBILE"); }
} // namespace

TEST_CASE("attackmove2: a march that keeps failing far from its goal retries 5 times, 15 frames apart, then the attack-move ends")
{
	CombatWorld w;
	w.combat().setAutoAcquireEnabled(false);
	Object *a = w.unit("Slasher", 'A', 100, 300);
	w.frames(2);
	AIUpdateInterface *ai = a->getAIUpdateInterface();
	REQUIRE(ai->aiAttackMoveToPosition(Coord3D{ 900.0f, 300.0f, 0.0f }, CMD_FROM_PLAYER));
	CHECK(ai->attackMoveRetries() == AIUpdateInterface::kAttackMoveRetries);
	w.frames(4); // the path is in, the unit walks
	REQUIRE(ai->attackMoveActive());
	REQUIRE(ai->currentStateId() == (unsigned)AI_MOVE_TO);
	a->setStatus(immobileStatus(), true);
	std::vector<unsigned> retryFrames;
	unsigned endFrame = 0;
	int retries = ai->attackMoveRetries();
	for (int f = 0; f < 200 && endFrame == 0; ++f)
	{
		w.frames(1);
		if (ai->attackMoveRetries() != retries)
		{
			CHECK(ai->attackMoveRetries() == retries - 1);
			retries = ai->attackMoveRetries();
			retryFrames.push_back(w.logic->getFrame());
			CHECK(ai->attackMoveSleepUntil() == w.logic->getFrame() + 15u);
		}
		if (!ai->attackMoveActive())
		{
			endFrame = w.logic->getFrame();
		}
	}
	REQUIRE(retryFrames.size() == 5u);
	for (size_t i = 1; i < retryFrames.size(); ++i)
	{
		CHECK(retryFrames[i] - retryFrames[i - 1] == 15u); // each repath on the sleep's last frame fails at once and takes the next retry
	}
	CHECK(endFrame == retryFrames.back() + 15u); // the sixth failure finds no retry left: the attack-move is over
	CHECK(ai->attackMoveRetries() == 0);
	w.frames(10);
	CHECK_FALSE(ai->attackMoveActive());
	CHECK(ai->currentStateId() != (unsigned)AI_MOVE_TO);
}

TEST_CASE("attackmove2: a march whose move ends within 80 of its path goal ends the attack-move at once, with no retry")
{
	CombatWorld w;
	w.combat().setAutoAcquireEnabled(false);
	Object *a = w.unit("Slasher", 'A', 100, 300);
	w.frames(2);
	AIUpdateInterface *ai = a->getAIUpdateInterface();
	REQUIRE(ai->aiAttackMoveToPosition(Coord3D{ 160.0f, 300.0f, 0.0f }, CMD_FROM_PLAYER));
	w.frames(2); // the path is in; the unit is still about 60 from the goal
	REQUIRE(ai->attackMoveActive());
	a->setStatus(immobileStatus(), true);
	w.frames(3);
	CHECK_FALSE(ai->attackMoveActive());
	CHECK(ai->attackMoveRetries() == AIUpdateInterface::kAttackMoveRetries);
	CHECK(ai->attackMoveSleepUntil() == 0u);
}

TEST_CASE("attackmove2: an arrived march ends the attack-move; a new attack-move starts with 5 retries again (RW 0x75060F)")
{
	CombatWorld w;
	w.combat().setAutoAcquireEnabled(false);
	Object *a = w.unit("Slasher", 'A', 100, 300);
	w.frames(2);
	AIUpdateInterface *ai = a->getAIUpdateInterface();
	REQUIRE(ai->aiAttackMoveToPosition(Coord3D{ 900.0f, 300.0f, 0.0f }, CMD_FROM_PLAYER));
	w.frames(4);
	a->setStatus(immobileStatus(), true);
	w.runUntil([&] { return ai->attackMoveRetries() == 3; }, 100);
	REQUIRE(ai->attackMoveRetries() == 3);
	a->setStatus(immobileStatus(), false);
	REQUIRE(ai->aiAttackMoveToPosition(Coord3D{ 300.0f, 300.0f, 0.0f }, CMD_FROM_PLAYER));
	CHECK(ai->attackMoveRetries() == AIUpdateInterface::kAttackMoveRetries);
	CHECK(ai->attackMoveSleepUntil() == 0u);
	w.runUntil([&] { return !ai->attackMoveActive(); }, 400);
	CHECK_FALSE(ai->attackMoveActive());
	CHECK(a->getPosition()->x > 220.0f); // tolerance: the walk's end point is the move's arrival rule; the tail only needs it within 80 of x = 300
}

TEST_CASE("attackmove2 save: the retry count and the sleep frame travel in the AI snapshot (version 7, written only once a retry was used)")
{
	std::vector<std::uint8_t> before, bytes;
	std::uint32_t saved = 0;
	ObjectID id = INVALID_ID;
	UnsignedInt sleepUntil = 0;
	std::vector<std::uint32_t> continuous;
	{
		CombatWorld w;
		w.combat().setAutoAcquireEnabled(false);
		Object *a = w.unit("Slasher", 'A', 100, 300);
		w.frames(2);
		AIUpdateInterface *ai = a->getAIUpdateInterface();
		REQUIRE(ai->aiAttackMoveToPosition(Coord3D{ 900.0f, 300.0f, 0.0f }, CMD_FROM_PLAYER));
		w.frames(4);
		std::string error;
		REQUIRE_MESSAGE(w.logic->saveSnapshot(before, &error), error); // no retry used yet: the AI block is the version 6 rule's
		a->setStatus(immobileStatus(), true);
		w.runUntil([&] { return ai->attackMoveRetries() == 4; }, 100);
		w.frames(5); // inside the 15-frame sleep
		REQUIRE(ai->attackMoveSleepUntil() > w.logic->getFrame()); // tolerance: only that the save falls inside the sleep; its exact frame is compared after the load
		sleepUntil = ai->attackMoveSleepUntil();
		id = a->getID();
		REQUIRE_MESSAGE(w.logic->saveSnapshot(bytes, &error), error);
		saved = w.hash();
		// the continuous run: its hash each frame through the sleep's end, the repaths and the remaining retries
		for (int f = 0; f < 80; ++f)
		{
			w.frames(1);
			continuous.push_back(w.hash());
		}
	}
	{
		// the snapshot taken before any retry loads with the defaults (5, no sleep)
		CombatWorld w;
		w.frames(1);
		std::string error;
		REQUIRE_MESSAGE(w.logic->loadSnapshot(before, &error), error);
		Object *a = w.byId(id);
		REQUIRE(a != nullptr);
		CHECK(a->getAIUpdateInterface()->attackMoveRetries() == AIUpdateInterface::kAttackMoveRetries);
		CHECK(a->getAIUpdateInterface()->attackMoveSleepUntil() == 0u);
	}
	CombatWorld w;
	w.frames(1);
	std::string error;
	REQUIRE_MESSAGE(w.logic->loadSnapshot(bytes, &error), error);
	CHECK(w.hash() == saved);
	Object *a = w.byId(id);
	REQUIRE(a != nullptr);
	AIUpdateInterface *ai = a->getAIUpdateInterface();
	CHECK(ai->attackMoveRetries() == 4);
	CHECK(ai->attackMoveSleepUntil() == sleepUntil);
	// the loaded game hashes as the continuous one on every frame of the same span
	for (size_t f = 0; f < continuous.size(); ++f)
	{
		w.frames(1);
		CAPTURE(f);
		REQUIRE(w.hash() == continuous[f]);
	}
	// the loaded march goes on: the remaining 4 retries, then the end
	w.runUntil([&] { return !ai->attackMoveActive(); }, 200);
	CHECK_FALSE(ai->attackMoveActive());
	CHECK(ai->attackMoveRetries() == 0);
}
