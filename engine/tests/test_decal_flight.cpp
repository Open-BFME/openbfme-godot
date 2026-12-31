// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "GameClient/BlobShadow.h"
#include "GameLogic/Locomotor.h"

TEST_CASE("Grounded spawn coordinates cannot project a high flying swarm's dynamic decal")
{
	BlobShadow::Spec spec;
	LocomotorTemplate flight;
	flight.m_surfaces = LOCOMOTORSURFACE_AIR;
	flight.m_zAxisBehavior = Z_SURFACE_RELATIVE_HEIGHT;
	flight.m_preferredHeight = 50;
	flight.m_preferredAttackHeight = 25;
	CHECK_FALSE(BlobShadow::belowFlightDecalHeight(spec, 100, 100, &flight));
	flight.m_zAxisBehavior = Z_NO_Z_MOTIVE_FORCE;
	CHECK(BlobShadow::belowFlightDecalHeight(spec, 100, 100, &flight));
	CHECK_FALSE(BlobShadow::belowFlightDecalHeight(spec, 120, 100, nullptr));
}
