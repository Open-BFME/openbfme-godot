// OpenBFME unit tests. GPL-3.0.
// W3DTornadoDraw (RotWK RW 0x4D102E; W3DTornadoDraw.h): the data, the rings' start and step, and who sees them.

#include "doctest.h"

#include "CombatTestUtil.h"

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "GameClient/ClientEvents.h"
#include "GameClient/Drawable.h"
#include "GameClient/DrawableManager.h"
#include "GameClient/LogicSnapshot.h"
#include "GameClient/SelectionDecals.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DDrawModules.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DTornadoDraw.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"

#include <memory>
#include <string>
#include <vector>

namespace
{
#define TORNADO_OBJECT(name, extra)                                                                                                             \
	"Object " name "\n  KindOf = INFANTRY\n  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n"                                       \
	"  Draw = W3DTornadoDraw ModuleTag_TornadoDraw\n    DecalTemplate\n      Texture = TestWhirlwind\n      Style = SHADOW_ALPHA_DECAL\n"          \
	"      OpacityMin = 0%\n      OpacityMax = 100%\n      MaxRadius = 160.0\n      Color = R:10 G:20 B:30 A:255\n" extra                            \
	"    End\n    DecalCount = 4\n    DecalMaxRadius = 50.0\n  End\nEnd\n"

const char kObjects[] =
	TORNADO_OBJECT("TestTornado", "      RotationsPerMinute = 0.5\n      SpiralAcceleration = 8.0\n")
	TORNADO_OBJECT("TestOpenTornado", "      RotationsPerMinute = 0.5\n      SpiralAcceleration = 8.0\n      OnlyVisibleToOwningPlayer = No\n")
	TORNADO_OBJECT("TestStillTornado", "      OpacityThrobTime = 400\n")
	TORNADO_OBJECT("TestTurningTornado", "      RotationsPerMinute = 0.5\n")
	TORNADO_OBJECT("TestAdditiveTornado", "      Style = SHADOW_ADDITIVE_DECAL\n      RotationsPerMinute = 0.5\n      SpiralAcceleration = 8.0\n")
	"Object TestPlain\n  KindOf = INFANTRY\n  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\nEnd\n";

struct TornadoWorld : combattest::CombatWorld
{
	std::unique_ptr<ArchiveW3DFileSource> source;
	std::unique_ptr<WW3DAssetManager> assets;
	std::unique_ptr<DrawableManager> drawables;
	std::unique_ptr<ClientEventRecorder> recorder;

	TornadoWorld()
	{
		W3DDrawModules::registerTypedDrawModuleData(w.modules);
		const std::string err = w.load(kObjects, INI_LOAD_OVERWRITE, "tornado.ini");
		REQUIRE_MESSAGE(err.empty(), err);
		source = std::make_unique<ArchiveW3DFileSource>(w.fx.fsys);
		assets = std::make_unique<WW3DAssetManager>(*source);
		drawables = std::make_unique<DrawableManager>(*assets, *logic);
		recorder = std::make_unique<ClientEventRecorder>(*logic);
		logic->setClientHooks(recorder.get());
	}
	~TornadoWorld() { logic->setClientHooks(nullptr); }

	std::vector<SelectionDecal> decals(char viewer, unsigned clientFrame)
	{
		drawables->applyEvents(recorder->take());
		drawables->syncTransforms(*LogicSnapshot::build(*logic, nullptr, false, 0u), 1.0, false);
		std::vector<SelectionDecal> out;
		BuildTornadoDecals(*drawables, *logic, playerOf(viewer), clientFrame, true, out);
		return out;
	}
	const W3DTornadoDrawModuleData &data(const char *name)
	{
		const ThingTemplate *tt = w.things.findTemplate(name);
		REQUIRE(tt != nullptr);
		REQUIRE(tt->drawModules().nuggets().size() == 1u);
		const auto *d = dynamic_cast<const W3DTornadoDrawModuleData *>(tt->drawModules().nuggets()[0].data.get());
		REQUIRE(d != nullptr);
		return *d;
	}
};
} // namespace

TEST_CASE("W3DTornadoDraw: the data's defaults and its nested decal template (RW 0x4D0EC5, RW 0xBE4130)")
{
	const W3DTornadoDrawModuleData none;
	CHECK(none.m_decalCount == 0u);
	CHECK(none.m_decalMaxRadius == 200.0f);
	CHECK(none.m_decalTemplate.style == 0x20u);
	CHECK(none.m_decalTemplate.onlyVisibleToOwningPlayer == true);

	TornadoWorld f;
	const W3DTornadoDrawModuleData &d = f.data("TestTornado");
	CHECK(d.m_decalCount == 4u);
	CHECK(d.m_decalMaxRadius == 50.0f);
	CHECK(d.m_decalTemplate.texture == "TestWhirlwind");
	CHECK(d.m_decalTemplate.maxRadius == 160.0f);
	CHECK(d.m_decalTemplate.rotationsPerMinute == 0.5f);
	CHECK(d.m_decalTemplate.spiralAcceleration == 8.0f);
}

TEST_CASE("W3DTornadoDraw: the rings start by MaxRadius, shrink, turn and fade in, and start again from the outside (RW 0x4D1109, RW 0x732A97)")
{
	TornadoWorld f;
	W3DTornadoDraw t(f.data("TestTornado"), 0u);
	// DecalMaxRadius (50) is not read; the ring without a radius is not made
	REQUIRE(t.rings().size() == 3u);
	CHECK(t.rings()[0].size == 80.0f);
	CHECK(t.rings()[1].size == 160.0f);
	CHECK(t.rings()[2].size == 240.0f);
	CHECK(t.rings()[1].terrainOnly == false);
	CHECK(t.rings()[2].terrainOnly == true); // 120 > 110
	t.update(7u, true);
	t.update(7u, true); // once per client frame
	CHECK(t.rings()[0].size == 72.0f);
	CHECK(t.rings()[1].size == 152.0f);
	CHECK(t.rings()[2].size == 232.0f);
	// fade = (1 - 72 / 320)^2 = 0.600625
	CHECK(t.rings()[0].opacity == 153);
	CHECK(t.rings()[0].rgb == 0x999999u); // the template's Color is not used
	const float inner = 1.0f - 72.0f / 320.0f;
	CHECK(t.rings()[0].angle == inner * inner * 0.5f);
	for (unsigned frame = 8; frame < 17; ++frame)
	{
		t.update(frame, true);
	}
	CHECK(t.rings()[0].size == 0.0f);
	CHECK(t.rings()[0].opacity == 255);
	std::vector<SelectionDecal> out;
	t.append(5u, 6u, Coord3D{ 1.0f, 2.0f, 3.0f }, out);
	REQUIRE(out.size() == 2u); // a ring without a size is not drawn
	CHECK(out[0].texture == "TestWhirlwind");
	CHECK(out[0].position.x == 1.0f);
	CHECK(out[0].drawZ == 3.0f);
	CHECK(out[0].style == 0x20u);
	t.update(17u, true);
	CHECK(t.rings()[0].size == 312.0f); // 0 - 8 + 320
	CHECK(t.rings()[0].opacity == 0);
}

TEST_CASE("W3DTornadoDraw: a ring's decal carries its opacity apart from its colour, for an additive style too")
{
	TornadoWorld f;
	for (const char *name : { "TestTornado", "TestAdditiveTornado" })
	{
		CAPTURE(name);
		W3DTornadoDraw t(f.data(name), 0u);
		t.update(1u, true);
		std::vector<SelectionDecal> out;
		t.append(5u, 6u, Coord3D{ 1.0f, 2.0f, 3.0f }, out);
		REQUIRE(out.size() == 3u);
		CHECK(out[0].color == 0x99999999u);
		CHECK(out[2].terrainOnly == true);
	}
	CHECK(f.data("TestAdditiveTornado").m_decalTemplate.style == 0x40u);
}

TEST_CASE("W3DTornadoDraw: client frames passed between two pictures are all stepped")
{
	TornadoWorld f;
	W3DTornadoDraw each(f.data("TestTornado"), 0u), late(f.data("TestTornado"), 0u);
	each.update(100u, true);
	late.update(100u, true); // the first picture is one step, whatever the clock says
	CHECK(late.rings()[0].size == 72.0f);
	for (unsigned frame = 101; frame <= 115; ++frame)
	{
		each.update(frame, true);
	}
	late.update(115u, true);
	REQUIRE(late.rings().size() == 3u);
	for (size_t i = 0; i < 3u; ++i)
	{
		CAPTURE(i);
		CHECK(late.rings()[i].size == each.rings()[i].size);
		CHECK(late.rings()[i].angle == each.rings()[i].angle);
		CHECK(late.rings()[i].opacity == each.rings()[i].opacity);
	}
	CHECK(late.rings()[1].size == 32.0f); // 160 - 16 * 8
}

TEST_CASE("W3DTornadoDraw: a decal template without a Texture makes no ring (RW 0x732E0E)")
{
	W3DTornadoDrawModuleData d;
	d.m_decalCount = 4u;
	d.m_decalTemplate.maxRadius = 160.0f;
	CHECK(W3DTornadoDraw(d, 0u).rings().empty());
	d.m_decalTemplate.texture = "TestWhirlwind";
	CHECK(W3DTornadoDraw(d, 0u).rings().size() == 3u);
}

TEST_CASE("W3DTornadoDraw: on a wall top the wide rings stay on the terrain, without a height test (RW 0x50C792), the others lie on the wall alone")
{
	TornadoWorld f;
	W3DTornadoDraw t(f.data("TestTornado"), 0u);
	t.update(1u, true);
	std::vector<SelectionDecal> out;
	t.append(5u, 6u, Coord3D{ 1.0f, 2.0f, 60.0f }, out);
	REQUIRE(out.size() == 3u);
	MarkRaisedSelectionDecals(out, [](float, float) { return 0.0f; });
	CHECK(out[0].terrainOnly == false);
	CHECK(out[0].raised == true);
	CHECK(out[2].terrainOnly == true);
	CHECK(out[2].raised == false);
}

TEST_CASE("W3DTornadoDraw: without a spiral the rings keep their size and colour and throb (RW 0x732B41)")
{
	TornadoWorld f;
	W3DTornadoDraw t(f.data("TestStillTornado"), 0u);
	REQUIRE(t.rings().size() == 3u);
	t.update(3u, true); // a quarter of the 12 frames of 400 ms: the peak
	CHECK(t.rings()[0].size == 80.0f);
	CHECK(t.rings()[0].angle == 0.0f);
	CHECK(t.rings()[0].rgb == 0x0A141Eu);
	CHECK(t.rings()[0].opacity == 255);
	t.update(9u, true);
	CHECK(t.rings()[0].opacity == 0);
	t.update(15u, false);
	CHECK(t.rings()[0].opacity == 0);
	// one degree a client frame for RotationsPerMinute 0.5 (RW 0x732B4F)
	W3DTornadoDraw turning(f.data("TestTurningTornado"), 0u);
	turning.update(10u, true);
	CHECK(turning.rings()[0].size == 80.0f);
	CHECK(turning.rings()[0].angle == 10.0f * ((1.0f / 30.0f) * 0.0174532924f * 0.5f * 60.0f));
}

TEST_CASE("W3DTornadoDraw: the owner alone sees the rings, everybody with OnlyVisibleToOwningPlayer = No; they follow and leave with the drawable (RW 0x732E2D)")
{
	TornadoWorld f;
	f.unit("TestPlain", 'A', 100.0f, 100.0f);
	Object *mine = f.unit("TestTornado", 'A', 200.0f, 300.0f);
	CHECK(f.decals('B', 1u).empty());
	std::vector<SelectionDecal> seen = f.decals('A', 2u);
	REQUIRE(seen.size() == 3u);
	CHECK(seen[0].object == mine->getID());
	CHECK(seen[0].position.x == 200.0f);
	CHECK(seen[0].position.y == 300.0f);
	CHECK(seen[0].size == 72.0f);
	const Coord3D to{ 240.0f, 310.0f, 0.0f };
	mine->setPosition(&to);
	seen = f.decals('A', 3u);
	REQUIRE(seen.size() == 3u);
	CHECK(seen[0].position.x == 240.0f);
	CHECK(seen[0].size == 64.0f);
	f.unit("TestOpenTornado", 'A', 400.0f, 300.0f);
	CHECK(f.decals('B', 4u).size() == 3u);
	CHECK(f.decals('A', 5u).size() == 6u);
	f.logic->destroyObject(mine);
	f.frames(2);
	CHECK(f.decals('A', 6u).size() == 3u);
}
