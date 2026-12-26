// OpenBFME. GPL-3.0.
// GameClient/CameraDistanceFade (RW 0x4B52C8): a mountain over a cave fades out while the camera is close to it.

#include "doctest.h"

#include "GameClient/CameraDistanceFade.h"

using CameraDistanceFade::opacityAt;
using CameraDistanceFade::Settings;

namespace
{

constexpr int kEffectsHigh = 3, kEffectsMedium = 2, kEffectsLow = 1;

float at(const Settings &s, float distance, int effectsLOD = kEffectsHigh)
{
	return opacityAt(s, distance * distance, effectsLOD);
}

} // namespace

TEST_CASE("camfade1: a module fades linearly from its outer to its inner radius")
{
	const Settings mountain{ 600.0f, 250.0f, 0.0f }; // BlueMtnMountainOpen, both editions
	CHECK(mountain.active());
	CHECK(at(mountain, 601.0f) == 1.0f);
	CHECK(at(mountain, 600.0f) == 1.0f); // RW 0x4B535E: at the radius itself, shown
	CHECK(at(mountain, 425.0f) == 0.5f);
	CHECK(at(mountain, 337.5f) == 0.25f);
	CHECK(at(mountain, 250.0f) == 0.0f); // RW 0x4B53BA: at the radius itself, the inner opacity
	CHECK(at(mountain, 0.0f) == 0.0f);

	const Settings half{ 200.0f, 100.0f, 0.5f };
	CHECK(at(half, 200.0f) == 1.0f);
	CHECK(at(half, 150.0f) == 0.75f);
	CHECK(at(half, 100.0f) == 0.5f);
	CHECK(at(half, 10.0f) == 0.5f);
}

TEST_CASE("camfade1: a module whose inner opacity is not below 1 has no fade; Low effects hide the model at the outer radius")
{
	const Settings none;
	CHECK(!none.active());
	CHECK(at(none, 0.0f) == 1.0f);
	const Settings full{ 200.0f, 100.0f, 1.0f }; // RW 0x4B52F4
	CHECK(at(full, 50.0f, kEffectsLow) == 1.0f);

	const Settings half{ 200.0f, 100.0f, 0.5f };
	CHECK(at(half, 199.0f, kEffectsMedium) == 99.5f / 100.0f);
	CHECK(at(half, 199.0f, kEffectsLow) == 0.0f); // RW 0x4B5413
	CHECK(at(half, 200.0f, kEffectsLow) == 1.0f);
}
