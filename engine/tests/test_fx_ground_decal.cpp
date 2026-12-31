// OpenBFME. GPL-3.0.
#include "doctest.h"

#include "GameClient/FXDecalGrid.h"
#include "Libraries/WWVegas/WW3D2/fxshadergen.h"

TEST_CASE("FX additive projected decals apply the effect fade once and ignore texture alpha")
{
	const auto add = FXShaderGen::DecalShader(true);
	CHECK(add.find("render_mode blend_add, depth_draw_never") != std::string::npos);
	CHECK(add.find("ALBEDO = t.rgb * COLOR.rgb * COLOR.a;") != std::string::npos);
	CHECK(add.find("ALPHA = 1.0;") != std::string::npos);
	CHECK(add.find("t.a") == std::string::npos);

	const auto alpha = FXShaderGen::DecalShader(false);
	CHECK(alpha.find("render_mode blend_mix, depth_draw_never") != std::string::npos);
	CHECK(alpha.find("ALBEDO = t.rgb * COLOR.rgb;") != std::string::npos);
	CHECK(alpha.find("ALPHA = t.a * COLOR.a;") != std::string::npos);
}

TEST_CASE("FX ground decal follows an interior rise while preserving the full impact footprint")
{
	FXDecalDesc d;
	d.position = { 111, 222, 0 };
	d.size = 90;
	int vertices = 0, triangles = 0, centre = 0;
	BuildFXDecalGrid(d, [](float x, float y) { return x == 111 && y == 222 ? 10.0f : 0.0f; },
		[&](const Coord3D &p, float u, float v) {
			if (vertices == 0)
			{
				CHECK(p.x == 66);
				CHECK(p.y == 177);
				CHECK(p.z == 1);
				CHECK(u == 0);
				CHECK(v == 0);
			}
			if (u == 0.5f && v == 0.5f)
			{
				++centre;
				CHECK(p.x == 111);
				CHECK(p.y == 222);
				CHECK(p.z == 11);
			}
			++vertices;
		},
		[&](int a, int b, int c) {
			const int first = (triangles / 20) * 11 + (triangles % 20) / 2;
			CHECK(a == first);
			CHECK(b == first + (triangles % 2 ? 12 : 1));
			CHECK(c == first + (triangles % 2 ? 11 : 12));
			++triangles;
		});
	CHECK(vertices == 121);
	CHECK(triangles == 200);
	CHECK(centre == 1);
}
