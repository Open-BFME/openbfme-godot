// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "GameClient/FXDecalGrid.h"
#include "GameClient/FXDecalMeshCache.h"

TEST_CASE("Terrain decal mesh reuse tracks an interior height change and both ends of a fade")
{
	DecalFx decal;
	decal.desc.position = { 0, 0, 0 };
	decal.desc.size = 400;
	decal.desc.fadeOneFrames = 2;
	decal.desc.opacityPeak = 200;
	decal.desc.peakFrames = 8655;
	decal.desc.fadeTwoFrames = 2;
	decal.desc.lifetimeFrames = 9000;
	const FXDecalMeshCache::Group group{ &decal };
	FXDecalMeshCache cache;
	float ridge = 0;
	auto height = [&](float x, float y) { return x == 25 && y == 50 ? ridge : 0.0f; };
	int builds = 0, vertices = 0, triangles = 0;
	auto update = [&](std::uint32_t frame) {
		if (cache.matches(group, frame, height)) return;
		++builds;
		cache.beginMesh(group, frame);
		BuildFXDecalGrid(decal.desc, [&](float x, float y) { return cache.recordHeight(x, y, height(x, y)); },
			[&](const Coord3D &, float, float) { ++vertices; },
			[&](int, int, int) { ++triangles; });
	};
	update(1);
	CHECK(builds == 1);
	for (std::uint32_t i = 2; i < 8657; ++i) update(i);
	CHECK(builds == 2);
	CHECK(vertices == 2 * 289);
	CHECK(triangles == 2 * 512);
	ridge = 5;
	update(8657);
	CHECK(builds == 3);
	update(8657);
	CHECK(builds == 3);
	update(8658);
	CHECK(builds == 4);
	CHECK_FALSE(cache.matches({}, 8659, height));
}

TEST_CASE("Overlapping terrain decals retain draw order and compare each visible member by value")
{
	DecalFx a;
	a.desc.position = { 0, 0, 0 };
	a.desc.size = 80;
	a.desc.opacityPeak = 100;
	a.desc.peakFrames = 60;
	a.desc.lifetimeFrames = 60;
	DecalFx b = a;
	b.desc.position.x = 10;
	FXDecalMeshCache cache;
	const auto flat = [](float, float) { return 0.0f; };
	cache.beginMesh({ &a, &b }, 0);
	DecalFx replacement = b;
	CHECK(cache.matches({ &a, &replacement }, 1, flat));
	CHECK_FALSE(cache.matches({ &b, &a }, 1, flat));
	CHECK_FALSE(cache.matches({ &a }, 1, flat));
	replacement.desc.position.y += 1;
	CHECK_FALSE(cache.matches({ &a, &replacement }, 1, flat));
	replacement = b;
	replacement.desc.yaw = 0.5f;
	CHECK_FALSE(cache.matches({ &a, &replacement }, 1, flat));
	replacement = b;
	replacement.desc.size += 1;
	CHECK_FALSE(cache.matches({ &a, &replacement }, 1, flat));
	replacement = b;
	replacement.desc.color = 0x00ff00;
	CHECK_FALSE(cache.matches({ &a, &replacement }, 1, flat));
	replacement = b;
	replacement.desc.opacityPeak = 99;
	CHECK_FALSE(cache.matches({ &a, &replacement }, 1, flat));
}
