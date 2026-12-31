// OpenBFME. GPL-3.0.
#include "FxTestUtil.h"

using namespace fxtest;

namespace
{
// The second draw of a filled cylinder is the radius. Inspect its upper
// bound directly, without trying to recover it from rounded sin/cos values.
float burstRadius(Sim &sim)
{
	sim.env.rng.calls.clear();
	sim.step();
	const auto &calls = sim.env.rng.calls;
	REQUIRE(calls.size() == 9u);
	CHECK(calls[1].hi == 6.2831855f); // angle after BurstCount
	CHECK(calls[2].real);
	CHECK(calls[2].lo == 0.0f);
	return calls[2].hi;
}
}

TEST_CASE("cylinder emission: advance after emission, including burst gaps but excluding initial delay")
{
	Sim sim(systemText("Spread", "    Lifetime = 30 30\n    BurstCount = 1 1\n    InitialDelay = 2 2\n    BurstDelay = 1 1\n",
		"  EmissionVolume = CylinderEmissionVolume\n    RadiusRate = 5\n  End\n  EmissionVelocity = OrthoEmissionVelocity\n  End\n"));
	const auto first = sim.spawn("Spread");
	sim.step();
	sim.step();
	CHECK(sim.particles(first).empty());
	CHECK(burstRadius(sim) == 0.0f);
	sim.step();
	CHECK(burstRadius(sim) == 10.0f);
	sim.spawn("Spread");
	sim.step();
	CHECK(burstRadius(sim) == 20.0f);
	CHECK(burstRadius(sim) == 0.0f);
}

TEST_CASE("cylinder emission: negative radius rates stop at the retail minimum")
{
	Sim sim(systemText("Contract", "    Lifetime = 30 30\n    BurstCount = 1 1\n    BurstDelay = 0 0\n",
		"  EmissionVolume = CylinderEmissionVolume\n    Radius = 3\n    RadiusRate = -2\n  End\n  EmissionVelocity = OrthoEmissionVelocity\n  End\n"));
	sim.spawn("Contract");
	CHECK(burstRadius(sim) == 3.0f);
	CHECK(burstRadius(sim) == 1.0f);
	CHECK(burstRadius(sim) == 0.1f);
	CHECK(burstRadius(sim) == 0.1f);
}

TEST_CASE("hollow cylinder: the second burst reaches the same ring as a fixed-radius emitter")
{
	const auto ring = [](const char *radius) {
		Sim sim(systemText("Ring", "    Lifetime = 30 30\n    BurstCount = 2 2\n    BurstDelay = 0 0\n",
			std::string("  EmissionVolume = CylinderEmissionVolume\n    IsHollow = Yes\n") + radius +
			"  End\n  EmissionVelocity = OrthoEmissionVelocity\n  End\n"));
		const auto id = sim.spawn("Ring");
		sim.step();
		sim.step();
		const auto particles = sim.particles(id);
		REQUIRE(particles.size() == 4u);
		std::vector<Coord3D> positions;
		for (const auto *p : particles) positions.push_back(p->pos);
		return positions;
	};
	const auto expanding = ring("    RadiusRate = 5\n");
	const auto fixed = ring("    Radius = 5\n");
	int centre = 0;
	for (size_t i = 0; i < expanding.size(); ++i)
	{
		if (expanding[i].x == 0.0f && expanding[i].y == 0.0f)
		{
			++centre;
			continue;
		}
		CHECK(expanding[i].x == fixed[i].x);
		CHECK(expanding[i].y == fixed[i].y);
	}
	CHECK(centre == 2);
}
