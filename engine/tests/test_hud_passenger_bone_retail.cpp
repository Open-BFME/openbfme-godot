// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "HudTestUtil.h"
#include "GameClient/LogicSnapshot.h"
#include "GameLogic/Object/Contain/TransportContainRuntime.h"

TEST_CASE("Passenger snapshot uses the mumak cargo bone assigned to each nested archer")
{
	if (!hudtest::haveWorld("horde passenger bones")) return;
	hudtest::Rig rig(hudtest::shared());
	const Coord3D spot = rig.freeSpot(1000, 1000, 200);
	Object *carrier = rig.make("MordorMumakil", spot.x, spot.y);
	rig.frame(2);
	const auto *transport = dynamic_cast<HordeTransportContain *>(carrier->getContain());
	REQUIRE(transport);
	const auto *cargo = transport->getContainedItemsList();
	REQUIRE(cargo);
	REQUIRE(cargo->size() == 1);
	Object *horde = cargo->front();
	REQUIRE(horde->getContain());
	const auto *members = horde->getContain()->getContainedItemsList();
	REQUIRE(members);
	REQUIRE_FALSE(members->empty());
	const auto snapshot = LogicSnapshot::build(rig.logic(), nullptr, false, 0);
	for (Object *member : *members)
	{
		REQUIRE(member->getContainedBy() == horde);
		const auto expected = transport->riderBone(member->getID());
		REQUIRE_FALSE(expected.empty());
		int matches = 0;
		for (const auto &link : snapshot->riderAttachments)
		{
			if (link.rider != member->getID()) continue;
			CHECK(link.carrier == carrier->getID());
			CHECK(link.bone == expected);
			++matches;
		}
		CHECK(matches == 1);
	}
}
