// OpenBFME. GPL-3.0.
// RadarMarkerClientUpdate (RW 0x8CE116) and the radar's marker list (RW 0x44F0FA, 0x44EDAE): a drawable that has its own ping on the radar.

#include "HudTestUtil.h"
#include "CombatTestUtil.h"
#include "LogicTestUtil.h"

#include "GameClient/ClientEvents.h"
#include "GameClient/Drawable.h"
#include "GameClient/DrawableManager.h"
#include "GameClient/InGameHud.h"
#include "GameClient/Radar.h"
#include "GameClient/RadarMarkerClientUpdate.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Object/Object.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"

using namespace hudtest;

TEST_CASE("radar marker: the drawables with the module are listed in creation order with their type and position until they are gone")
{
	combattest::CombatWorld world("");
	RadarMarkerClientUpdate::registerClass(world.w.modules);
	REQUIRE(world.w.load(R"(
Object TestMarkedRing
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 1
  End
  ClientUpdate = RadarMarkerClientUpdate ModuleTag_RadarMarker
    MarkerType = PingOneRing
  End
End
Object TestMarkedShard
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 1
  End
  ClientUpdate = RadarMarkerClientUpdate ModuleTag_RadarMarker
    MarkerType = PingBeacon
  End
End
Object TestUnmarked
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 1
  End
End
)", INI_LOAD_OVERWRITE, "radar_marker.ini").empty());
	ArchiveW3DFileSource source(world.w.fx.fsys);
	WW3DAssetManager assets(source);
	DrawableManager drawables(assets, *world.logic);
	ClientEventRecorder recorder(*world.logic);
	world.logic->setClientHooks(&recorder);
	Object *ring = world.unit("TestMarkedRing", 'A', 120.0f, 140.0f);
	REQUIRE(world.unit("TestUnmarked", 'A', 160.0f, 140.0f) != nullptr);
	REQUIRE(world.unit("TestMarkedShard", 'B', 220.0f, 240.0f) != nullptr);
	world.logic->runLogicFrame();
	drawables.applyEvents(recorder.take());
	drawables.syncTransforms(*LogicSnapshot::build(*world.logic, nullptr, false, 0), 0.0, false);

	std::vector<RadarMarker> m = drawables.radarMarkers();
	REQUIRE(m.size() == 2u);
	CHECK(m[0].name == "PingOneRing");
	CHECK(m[0].position.x == 120.0f);
	CHECK(m[0].position.y == 140.0f);
	CHECK(m[1].name == "PingBeacon"); // an enemy's too: no owner test (RW 0x8CE116)
	CHECK(m[1].position.x == 220.0f);
	CHECK(m[1].position.y == 240.0f);

	world.logic->destroyObject(ring);
	world.logic->runLogicFrame();
	drawables.applyEvents(recorder.take());
	m = drawables.radarMarkers();
	REQUIRE(m.size() == 1u);
	CHECK(m[0].name == "PingBeacon");
	world.logic->setClientHooks(nullptr);
}

TEST_CASE("radar marker retail: the dropped Ring has its PingOneRing on the radar, which follows it and fades when it is gone")
{
	if (!haveWorld("radar marker retail"))
	{
		return;
	}
	SharedWorld &s = shared();
	Rig rig(s);
	RecordingShellServices services;
	InGameHud::Config cfg{ *rig.game, *s.world, *s.mount->fs, services, rig.view, s.mouse, s.meta, nullptr };
	InGameHud hud(cfg);
	std::string error;
	REQUIRE_MESSAGE(hud.boot(&error), error);
	hud.setWindowSize(1024, 768);
	rig.view.setScreen(1024, 768);
	Radar &radar = hud.radar();
	REQUIRE(radar.ready());
	radar.setPicture(40, 500, 200, 200);
	const auto frames = [&](int n) {
		for (int i = 0; i < n; ++i)
		{
			hud.update(0.033);
			rig.game->advance(0.033);
		}
	};
	const auto rings = [&] {
		std::vector<Radar::Ping> out;
		for (const Radar::Ping &p : radar.pings())
		{
			if (p.name == "PingOneRing")
			{
				out.push_back(p);
			}
		}
		return out;
	};
	float maxX = 0, maxY = 0;
	REQUIRE(rig.logic().terrain()->getExtent(0, maxX, maxY));
	// RW 0x6D8882 then RW 0x44D41B, over a picture of 200 x 200 pixels at (40, 500)
	const auto pixelX = [&](float x) { return 200.0f * (x / (maxX / 128.0f)) * 0.0078125f + 40.0f; };
	const auto pixelY = [&](float y) { return (127.0f - y / (maxY / 128.0f)) * 200.0f * 0.0078125f + 500.0f; };

	frames(3);
	CHECK(rings().empty());
	const Coord3D b = rig.freeSpot(1900, 1500, 250.0f);
	Object *ring = rig.make("TheDroppedRing", b.x, b.y);
	REQUIRE(ring != nullptr);
	frames(20); // past the next logic frame: one made between two frames has no place yet
	std::vector<Radar::Ping> p = rings();
	REQUIRE(p.size() == 1u);
	CHECK(p[0].created);
	CHECK(p[0].x == pixelX(b.x));
	CHECK(p[0].y == pixelY(b.y));
	const int id = p[0].id;

	// it is no event: nothing ends it (an attack's ping lives 4 seconds)
	frames(200);
	p = rings();
	REQUIRE(p.size() == 1u);
	CHECK(p[0].id == id);
	CHECK_FALSE(p[0].faded);

	Coord3D to = *ring->getPosition();
	to.x += 200.0f;
	ring->setPosition(&to);
	frames(20);
	p = rings();
	REQUIRE(p.size() == 1u);
	CHECK(p[0].id == id);
	CHECK(p[0].x == pixelX(to.x));

	rig.logic().destroyObject(ring);
	frames(20);
	CHECK(rings().empty());
	REQUIRE(hud.palantir() != nullptr);
	for (const std::string &e : hud.palantir()->callErrors())
	{
		CHECK_MESSAGE(e.find("RadarPing") == std::string::npos, e);
	}
}
