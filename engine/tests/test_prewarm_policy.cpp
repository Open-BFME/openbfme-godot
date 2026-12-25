// OpenBFME unit tests: PERF-4's prewarm wave cap (OPENBFME_PREWARM_WAVES_MAX).
// GPL-3.0.

#include "doctest.h"

#include "GodotDevice/GodotPrewarmPolicy.h"

TEST_CASE("prewarm waves: no speculative model builds during live play or a network pause")
{
	CHECK_FALSE(prewarm::mayWarmPaused(false, false, 0.1));
	CHECK_FALSE(prewarm::mayWarmPaused(true, true, 0.1));
	CHECK_FALSE(prewarm::mayWarmPaused(true, false, 8.1));
	CHECK(prewarm::mayWarmPaused(true, false, 8.0));
	CHECK(prewarm::mayWarmExtra(199.0, 7, false));
	CHECK_FALSE(prewarm::mayWarmExtra(200.0, 0, false));
	CHECK_FALSE(prewarm::mayWarmExtra(0.0, 8, false));
	CHECK_FALSE(prewarm::mayWarmExtra(0.0, 0, true));
}

TEST_CASE("prewarm waves: OPENBFME_PREWARM_WAVES_MAX unset or malformed keeps 120, 0 queues every remaining state, N caps at N")
{
	CHECK(prewarm::waveLimit(nullptr, 500) == 120);
	CHECK(prewarm::waveLimit("", 500) == 120);
	CHECK(prewarm::waveLimit("abc", 500) == 120);
	CHECK(prewarm::waveLimit("12x", 500) == 120);
	CHECK(prewarm::waveLimit("-1", 500) == 120);
	CHECK(prewarm::waveLimit("0", 500) == 500);
	CHECK(prewarm::waveLimit("0", 0) == 0);
	CHECK(prewarm::waveLimit("30", 500) == 30);
}
