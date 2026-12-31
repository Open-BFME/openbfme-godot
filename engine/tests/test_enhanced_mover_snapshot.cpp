// OpenBFME unit tests. GPL-3.0.
// Both editions. Original keeps the v2 mover layout. Enhanced owns the held state.

#include "doctest.h"
#include "MoveTestUtil.h"

#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"

namespace
{
auto moverHash(AIMover &mover)
{
	StateHasher h;
	mover.crc(h);
	return h.value();
}

void loadMover(AIMover &mover, const XferSave &save)
{
	XferLoad load(save.data());
	mover.xfer(load);
	CHECK(load.position() == load.size());
}
} // namespace

TEST_CASE("mover snapshot: Original writes v2 and older snapshots clear an Enhanced hold in place")
{
	movetest::MoveWorld world;
	world.buildMap();
	Object *horde = world.spawn("Horde", 305, 305, 0);
	AIMover &mover = world.aiOf(horde)->mover();
	Pathfinder &pf = world.ai->pathfinder();
	pf.setUberLimits(false);
	XferSave original;
	mover.xfer(original);
	REQUIRE_FALSE(original.data().empty());
	CHECK(original.data().front() == 2);
	const auto fresh = moverHash(mover);

	pf.setUberLimits(true);
	XferSave pristine;
	mover.xfer(pristine);
	REQUIRE(pristine.data().front() == 3);
	CHECK(pristine.data().size() == original.data().size() + 8);

	auto *path = new Path(true);
	const Coord3D start{ 305, 305, 0 }, end{ 505, 305, 0 };
	path->appendNode(&start, LAYER_GROUND);
	path->appendNode(&end, LAYER_GROUND);
	mover.setPath(path);
	mover.startingMove();
	mover.countBlockedFrame();
	REQUIRE(mover.countHeldFrames() == 0);
	REQUIRE(mover.countHeldFrames() == 1);
	XferSave held;
	mover.xfer(held);
	const auto blocked = moverHash(mover);

	SUBCASE("Enhanced v3 round-trips both the counter and the nearest distance")
	{
		mover.startingMove();
		loadMover(mover, held);
		CHECK(moverHash(mover) == blocked);
		CHECK(mover.countHeldFrames() == 2);
	}
	SUBCASE("older Enhanced snapshots have no hold state")
	{
		// A pathless v2 ends before the counter and distance. A v1 also lacks the portal flag.
		for (int version : { 2, 1 })
		{
			CAPTURE(version);
			loadMover(mover, held);
			XferSave legacy;
			legacy.data() = pristine.data();
			legacy.data().resize(pristine.data().size() - (version == 2 ? 8 : 9));
			legacy.data().front() = (std::uint8_t)version;
			loadMover(mover, legacy);
			CHECK(moverHash(mover) == fresh);
			XferSave restored;
			mover.xfer(restored);
			CHECK(restored.data() == pristine.data());
		}
	}
	SUBCASE("Original consumes an existing v3 tail without carrying its Enhanced state")
	{
		pf.setUberLimits(false);
		// Older builds wrote the v3 extension even for Original. The same
		// pathless mover with a stale tail must load as a fresh Original mover.
		XferSave old;
		old.data() = pristine.data();
		old.data().resize(old.data().size() - 8);
		old.data().insert(old.data().end(), held.data().end() - 8, held.data().end());
		loadMover(mover, old);
		CHECK(moverHash(mover) == fresh);
		XferSave restored;
		mover.xfer(restored);
		CHECK(restored.data() == original.data());
	}
}
