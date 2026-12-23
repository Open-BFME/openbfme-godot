// OpenBFME unit tests. GPL-3.0.
// ProjectileStreamUpdate (RW 0x64f9f3 / 0x654ad2; BFME2 0x0033EE25 / 0x0033EEE2 / 0x0033EF8E / 0x0033F033 /
// 0x0033F06B / 0x0033F090 / 0x0033F11F): ring-buffer projectile tracking, target-switch gap insertion,
// getAllPoints unrolling, front culling and self-destruction when owner is gone, crc sensitivity, v2 xfer
// round-trip, and v1 pre-port UnportedUpdateModule save-migration load.

#include "doctest.h"

#include "CombatTestUtil.h"

#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/ProjectileStreamUpdate.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/Object/Object.h"

#include <string>

namespace
{
const char kStreamINI[] =
	"Object TestStreamHost\n"
	"  KindOf = IMMOBILE\n"
	"  Behavior = ProjectileStreamUpdate ModuleTag_Stream\n"
	"  End\n"
	"End\n"
	"Object TestStreamActor\n"
	"  KindOf = INFANTRY SELECTABLE\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"End\n";

struct StreamWorld : combattest::CombatWorld
{
	StreamWorld()
	{
		const std::string err = w.load(kStreamINI);
		REQUIRE_MESSAGE(err.empty(), err);
	}
};

ProjectileStreamUpdate *findStreamModule(Object &o)
{
	for (const std::unique_ptr<BehaviorModule> &m : o.modules())
	{
		if (auto *s = dynamic_cast<ProjectileStreamUpdate *>(m.get()))
		{
			return s;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("ProjectileStreamUpdate: tracks projectiles, inserts target-switch gaps, unrolls points, culls front, and dies when empty without owner")
{
	StreamWorld world;
	Object *streamObj = world.unit("TestStreamHost", 'A', 50.0f, 50.0f);
	Object *owner = world.unit("TestStreamActor", 'A', 60.0f, 50.0f);
	Object *proj1 = world.unit("TestStreamActor", 'A', 70.0f, 50.0f);
	Object *proj2 = world.unit("TestStreamActor", 'A', 80.0f, 50.0f);
	Object *victimA = world.unit("TestStreamActor", 'B', 90.0f, 50.0f);
	Object *victimB = world.unit("TestStreamActor", 'B', 100.0f, 50.0f);
	REQUIRE(streamObj != nullptr);
	REQUIRE(owner != nullptr);
	REQUIRE(proj1 != nullptr);
	REQUIRE(proj2 != nullptr);
	REQUIRE(victimA != nullptr);
	REQUIRE(victimB != nullptr);

	ProjectileStreamUpdate *stream = findStreamModule(*streamObj);
	REQUIRE(stream != nullptr);

	// First projectile toward victimA: inserts initial gap at 0 (since victimA != INVALID_ID), stores proj1 at 1.
	stream->addProjectile(owner->getID(), proj1->getID(), victimA->getID(), nullptr);
	CHECK(stream->owningObject() == owner->getID());
	CHECK(stream->targetObject() == victimA->getID());
	CHECK(stream->nextFreeIndex() == 2);

	// Second projectile toward victimB: inserts break slot at 2, stores proj2 at 3.
	stream->addProjectile(owner->getID(), proj2->getID(), victimB->getID(), nullptr);
	CHECK(stream->targetObject() == victimB->getID());
	CHECK(stream->nextFreeIndex() == 4);

	// Unroll points: [0] = gap (0,0,0), [1] = proj1 (70,50,0), [2] = gap (0,0,0), [3] = proj2 (80,50,0).
	Coord3D pts[ProjectileStreamUpdate::MAX_PROJECTILE_STREAM]{};
	int count = -1;
	stream->getAllPoints(pts, &count);
	REQUIRE(count == 4);
	CHECK(pts[0].x == 0.0f);
	CHECK(pts[1].x == 70.0f);
	CHECK(pts[2].x == 0.0f);
	CHECK(pts[3].x == 80.0f);

	// update() culls leading gap at 0, stops at live proj1 (index 1); stream stays alive.
	CHECK(stream->update() == UPDATE_SLEEP_NONE);
	CHECK(stream->firstValidIndex() == 1);
	CHECK(streamObj->isDestroyed() == false);

	// Destroy proj1 and proj2: first frame deletes them at end of frame, second frame culls them; owner is still alive -> stream stays alive.
	world.logic->destroyObject(proj1);
	world.logic->destroyObject(proj2);
	world.logic->runLogicFrame();
	world.logic->runLogicFrame();
	CHECK(stream->firstValidIndex() == stream->nextFreeIndex());
	CHECK(streamObj->isDestroyed() == false);

	// Destroy owner: next frame considerDying() is true -> streamObj is destroyed and deleted.
	const ObjectID streamID = streamObj->getID();
	world.logic->destroyObject(owner);
	world.logic->runLogicFrame();
	world.logic->runLogicFrame();
	CHECK(world.logic->findObjectByID(streamID) == nullptr);
}

TEST_CASE("ProjectileStreamUpdate: setPosition, crc sensitivity, v2 xfer round-trip, and v1 legacy UnportedUpdateModule load")
{
	StreamWorld world;
	Object *streamObj = world.unit("TestStreamHost", 'A', 50.0f, 50.0f);
	Object *owner = world.unit("TestStreamActor", 'A', 60.0f, 50.0f);
	Object *proj = world.unit("TestStreamActor", 'A', 75.0f, 50.0f);
	REQUIRE(streamObj != nullptr);
	REQUIRE(owner != nullptr);
	REQUIRE(proj != nullptr);

	ProjectileStreamUpdate *stream = findStreamModule(*streamObj);
	REQUIRE(stream != nullptr);

	const Coord3D newPos{ 125.0f, 135.0f, 0.0f };
	stream->setPosition(&newPos);
	CHECK(streamObj->getPosition()->x == 125.0f);
	CHECK(streamObj->getPosition()->y == 135.0f);

	StateHasher hBefore;
	stream->crc(hBefore);

	const Coord3D targetPos{ 200.0f, 210.0f, 5.0f };
	stream->addProjectile(owner->getID(), proj->getID(), INVALID_ID, &targetPos);
	CHECK(stream->targetPosition().x == 200.0f);
	CHECK(stream->targetPosition().y == 210.0f);
	CHECK(stream->targetPosition().z == 5.0f);

	StateHasher hAfter;
	stream->crc(hAfter);
	CHECK(hBefore.value() != hAfter.value());

	// Save v2, reset via v1 legacy load, then restore v2.
	XferSave saver;
	stream->xfer(saver);

	XferSave legacy;
	UnportedUpdateModule legacyShell(streamObj, nullptr, 1);
	legacyShell.xfer(legacy);

	XferLoad legacyLoader(legacy.data());
	CHECK_NOTHROW(stream->xfer(legacyLoader));
	CHECK(legacyLoader.atEnd());
	CHECK(stream->owningObject() == INVALID_ID);
	CHECK(stream->nextFreeIndex() == 0);
	CHECK(stream->firstValidIndex() == 0);

	XferLoad loader(saver.data());
	stream->xfer(loader);
	CHECK(loader.atEnd());
	CHECK(stream->owningObject() == owner->getID());
	CHECK(stream->nextFreeIndex() == 2);
	CHECK(stream->targetPosition().x == 200.0f);
	CHECK(stream->targetPosition().y == 210.0f);
	CHECK(stream->targetPosition().z == 5.0f);
}
