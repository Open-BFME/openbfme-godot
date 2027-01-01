// OpenBFME. GPL-3.0.
//
// S-561: a building is not placed on one the player remembers in the fog (BuildPlacementGhosts.cpp; RW 0x707141, BFME2 0x70596C).
#include "CreepTestUtil.h"
#include "HudTestUtil.h"
#include "LogicTestUtil.h"
#include "doctest.h"

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameClient/MessageStream/PlaceEventTranslator.h"
#include "GameClient/PlacementIcons.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DDrawModules.h"
#include "GameLogic/BuildPlacement.h"
#include "GameLogic/Map/CastleTemplates.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/System/ShroudManager.h"

#include <functional>
#include <string>
#include <vector>

using namespace logictest;

namespace
{
const char kObjects[] =
	"Object Scout\n  KindOf = INFANTRY SELECTABLE\n  ShroudClearingRange = 100\n  VisionRange = 100\n  Geometry = CYLINDER\n  GeometryMajorRadius = 5\nEnd\n"
	"Object Tower\n  Draw = W3DScriptedModelDraw ModuleTag_01\n    DefaultModelConditionState\n      Model = Tower\n    End\n  End\n  KindOf = STRUCTURE IMMOBILE\n  ShroudClearingRange = 40\n  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 10\n  GeometryHeight = 20\nEnd\n"
	// a map marker: retail's FarmTemplate has no model outside World Builder
	"Object Marker\n  Draw = W3DScriptedModelDraw ModuleTag_01\n    DefaultModelConditionState\n      Model = None\n    End\n"
	"    ModelConditionState = WORLD_BUILDER\n      Model = Tower\n    End\n  End\n"
	"  KindOf = STRUCTURE IMMOBILE\n  ShroudClearingRange = 40\n  Geometry = CYLINDER\n  GeometryMajorRadius = 10\n  GeometryHeight = 20\nEnd\n"
	// one part that stealth does not touch keeps the whole drawable visible
	"Object HalfTower\n  Draw = W3DScriptedModelDraw ModuleTag_01\n    AffectedByStealth = No\n    DefaultModelConditionState\n      Model = Tower\n    End\n  End\n"
	"  KindOf = STRUCTURE IMMOBILE\n  ShroudClearingRange = 40\n  Geometry = CYLINDER\n  GeometryMajorRadius = 10\n  GeometryHeight = 20\nEnd\n"
	"Object PropTower\n  Draw = W3DPropDraw ModuleTag_01\n  End\n  KindOf = STRUCTURE IMMOBILE\n  ShroudClearingRange = 40\n  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 10\n  GeometryHeight = 20\nEnd\n"
	"Object Hall\n  KindOf = STRUCTURE IMMOBILE\n  Geometry = CYLINDER\n  GeometryMajorRadius = 10\n  GeometryHeight = 20\nEnd\n";

struct Fx : LogicWorld
{
	ShroudManager shroud;
	Object *scout = nullptr;
	Object *stranger = nullptr; // Bob's builder
	Fx()
		: shroud(*logic)
	{
		REQUIRE_MESSAGE(loadError.empty(), loadError);
		W3DDrawModules::registerTypedDrawModuleData(w.modules);
		const std::string err = w.load(kObjects);
		REQUIRE_MESSAGE(err.empty(), err);
		shroud.init(40.0f, 1);
		shroud.setExtent(0.0f, 0.0f, 1000.0f, 800.0f);
		shroud.setLocalPlayer(idx("Alice"), {});
		shroud.attach();
		scout = place("Scout", "Alice", 420.0f, 420.0f);
		stranger = place("Scout", "Bob", 900.0f, 700.0f);
	}
	~Fx() { shroud.detach(); }
	int idx(const char *name) { return players.findPlayerWithName(name)->getPlayerIndex(); }
	Object *place(const char *tmpl, const char *owner, float x, float y)
	{
		Object *o = make(tmpl, teamOf(owner));
		Coord3D p{ x, y, 0.0f };
		o->setPosition(&p);
		return o;
	}
	void scoutTo(float x, float y)
	{
		Coord3D p{ x, y, 0.0f };
		scout->setPosition(&p);
		for (int i = 0; i < 3; ++i)
		{
			shroud.update();
		}
	}
	void destroy(Object *o)
	{
		logic->destroyObject(o);
		logic->processDestroyList();
	}
	// Alice's scout sees Bob's building at (540, 420), then walks away
	Object *seenThenFogged(const char *tmpl, const std::function<void(Object &)> &prepare = nullptr)
	{
		Object *b = place(tmpl, "Bob", 540.0f, 420.0f);
		if (prepare)
		{
			prepare(*b);
		}
		shroud.update();
		REQUIRE(shroud.getObjectStatus(*b, idx("Alice")) == OBJECTSHROUD_CLEAR);
		CHECK_FALSE(blocked(540.0f));
		scoutTo(100.0f, 100.0f);
		REQUIRE(shroud.getObjectStatus(*b, idx("Alice")) == OBJECTSHROUD_FOGGED);
		return b;
	}
	// a Hall (radius 10) at (x, 420): it touches the Tower (radius 10) at (540, 420) up to 20 away
	bool blocked(float x, bool byStranger = false)
	{
		const ThingTemplate *hall = w.things.findTemplate("Hall");
		REQUIRE(hall != nullptr);
		return BuildPlacement::ghostInTheWay(*logic, Coord3D{ x, 420.0f, 0.0f }, *hall, 0.0f, byStranger ? *stranger : *scout);
	}
	std::uint32_t hash()
	{
		StateHasher h;
		shroud.hash(h);
		return h.value();
	}
};
} // namespace

TEST_CASE("ghost placement: a building remembered in the fog refuses a site that touches it, for the local player's builder only (RW 0x707141, 0x6A3A18)")
{
	Fx f;
	Object *tower = f.seenThenFogged("Tower");
	CHECK(f.blocked(540.0f));
	CHECK(f.blocked(559.0f));
	CHECK_FALSE(f.blocked(561.0f));
	CHECK_FALSE(f.blocked(540.0f, true)); // Bob's builder
	// it dies unseen: Alice still refuses, until she sees that it is gone
	f.destroy(tower);
	f.scoutTo(100.0f, 100.0f);
	CHECK(f.blocked(540.0f));
	f.scoutTo(420.0f, 420.0f);
	CHECK_FALSE(f.blocked(540.0f));
	f.scoutTo(100.0f, 100.0f);
	CHECK_FALSE(f.blocked(540.0f));
}

TEST_CASE("ghost placement: the place stays while the object lives, also when it is seen again (RW 0x4631B0 frees the pictures only), and goes when it dies in sight")
{
	Fx f;
	Object *tower = f.seenThenFogged("Tower");
	f.scoutTo(420.0f, 420.0f);
	REQUIRE(f.shroud.getObjectStatus(*tower, f.idx("Alice")) == OBJECTSHROUD_CLEAR);
	CHECK(f.blocked(540.0f));
	f.destroy(tower);
	CHECK_FALSE(f.blocked(540.0f));
	CHECK(f.shroud.ghostPlaces().empty());
}

TEST_CASE("ghost placement: what another player still remembers does not keep the local player's place (RW 0x462D20)")
{
	bool inSight = false;
	SUBCASE("it dies in Alice's sight, in Bob's fog") { inSight = true; }
	SUBCASE("it dies unseen, and Alice comes to look") {}
	Fx f;
	const auto bobTo = [&f](float x, float y) {
		Coord3D p{ x, y, 0.0f };
		f.stranger->setPosition(&p);
	};
	// a building of neither: both see it, both walk away
	Object *tower = f.make("Tower", f.players.getNeutralPlayer()->getDefaultTeam());
	Coord3D at{ 540.0f, 420.0f, 0.0f };
	tower->setPosition(&at);
	bobTo(420.0f, 420.0f);
	f.scoutTo(420.0f, 420.0f);
	bobTo(900.0f, 700.0f);
	f.scoutTo(100.0f, 100.0f);
	REQUIRE(f.shroud.getObjectStatus(*tower, f.idx("Alice")) == OBJECTSHROUD_FOGGED);
	REQUIRE(f.shroud.getObjectStatus(*tower, f.idx("Bob")) == OBJECTSHROUD_FOGGED);
	REQUIRE(f.blocked(540.0f));
	if (inSight)
	{
		f.scoutTo(420.0f, 420.0f);
	}
	f.destroy(tower);
	CHECK(f.blocked(540.0f) == !inSight);
	f.scoutTo(420.0f, 420.0f);
	CHECK_FALSE(f.blocked(540.0f));
	f.scoutTo(100.0f, 100.0f);
	CHECK_FALSE(f.blocked(540.0f));
	REQUIRE(f.shroud.ghosts().size() == 1u);
	CHECK(f.shroud.ghosts()[0].players == 1u << f.idx("Bob"));
}

TEST_CASE("ghost placement: no place without a render object to clone (RW 0x463F74) and none for another player's fog; the state hash does not know")
{
	Fx prop, model, marker;
	prop.seenThenFogged("PropTower");
	model.seenThenFogged("Tower");
	marker.seenThenFogged("Marker");
	CHECK_FALSE(prop.blocked(540.0f));
	CHECK_FALSE(marker.blocked(540.0f));
	CHECK(model.blocked(540.0f));
	CHECK(prop.hash() == model.hash());

	Fx bob; // Bob's client: his own tower is never in his fog
	bob.shroud.setLocalPlayer(bob.idx("Bob"), {});
	bob.seenThenFogged("Tower");
	CHECK(bob.shroud.ghostPlaces().empty());
}

TEST_CASE("ghost placement: a building that is hidden from the player when the fog closes is not remembered (RW 0x463E9D)")
{
	const auto status = [](const char *name) {
		return [name](Object &o) { o.setStatus((unsigned)ObjectTemplateInfoBuilder::objectStatusIndex(name), true); };
	};
	Fx hidden, stealthed, half, phantom;
	Object *tower = hidden.seenThenFogged("Tower", [](Object &o) { o.setDrawableHidden(true); });
	stealthed.seenThenFogged("Tower", status("STEALTHED"));
	half.seenThenFogged("HalfTower", status("STEALTHED"));
	phantom.seenThenFogged("Tower", status("PHANTOM_STRUCTURE"));
	CHECK(hidden.shroud.ghostPlaces().empty());
	CHECK_FALSE(hidden.blocked(540.0f));
	CHECK(stealthed.shroud.ghostPlaces().empty());
	CHECK(half.shroud.ghostPlaces().size() == 1u); // AffectedByStealth = No: it stays drawn
	CHECK(phantom.shroud.ghostPlaces().empty());

	// shown when it is seen again, it is remembered the next time; hidden again, that place stays
	tower->setDrawableHidden(false);
	hidden.scoutTo(420.0f, 420.0f);
	hidden.scoutTo(100.0f, 100.0f);
	CHECK(hidden.blocked(540.0f));
	hidden.scoutTo(420.0f, 420.0f);
	tower->setDrawableHidden(true);
	hidden.scoutTo(100.0f, 100.0f);
	CHECK(hidden.blocked(540.0f));
}

TEST_CASE("ghost placement: after a load the buildings that stand in the fog are remembered, the gone ones are not (S-561)")
{
	Fx f;
	Object *tower = f.seenThenFogged("Tower");
	const auto reload = [&f]() {
		XferSave save;
		f.shroud.xfer(save);
		XferLoad load(save.data());
		f.shroud.xfer(load);
		f.shroud.loadPostProcess();
	};
	reload();
	CHECK(f.blocked(540.0f));
	f.destroy(tower);
	f.scoutTo(100.0f, 100.0f);
	REQUIRE(f.blocked(540.0f));
	reload();
	CHECK_FALSE(f.blocked(540.0f));
}

namespace
{
// the angle a new placement has: a site near a creep lair can be free at one angle and not at another
float placementViewAngle(const ThingTemplate &tt)
{
	if (const FieldValue *v = tt.findField("PlacementViewAngle"))
	{
		if (const float *f = std::get_if<float>(v))
		{
			return *f;
		}
	}
	return 0.0f;
}

// a retail game (Men against Mordor) in which Mordor's pit stands where the player's builder may build
struct RetailFx
{
	hudtest::Rig rig;
	ShroudManager &sm;
	Object *porter = nullptr;
	Coord3D site;
	ObjectID pit = INVALID_ID;
	explicit RetailFx(const char *building)
		: rig(hudtest::shared(), "map mp fall back 4p", "FactionMen")
		, sm(*rig.logic().shroud())
	{
		creeptest::removeCreeps(rig.logic());
		sm.setDisplayed(true); // the rig loads the map without a game setup
		sm.setLocalPlayer(rig.index(), {}); // the rig picks its side after the load
		sm.revealMapForPlayerPermanently(rig.index());
		const Coord3D start = rig.logic().terrain()->findWaypointByName("Player_1_Start")->location;
		std::string err;
		porter = rig.game->createObject("MenPorter", rig.index(), Coord3D{ start.x + 150.0f, start.y - 150.0f, 0.0f }, 0.0f, &err);
		REQUIRE_MESSAGE(porter != nullptr, err);
		rig.frame(3);
		const ThingTemplate *tt = rig.logic().things().findTemplate(building);
		REQUIRE(tt != nullptr);
		bool found = false;
		for (int k = 0; k < 400 && !found; ++k)
		{
			site = Coord3D{ start.x + 1500.0f + 100.0f * (float)(k % 20), start.y - 1000.0f + 100.0f * (float)(k / 20), 0.0f };
			site.z = rig.logic().getGroundHeight(site.x, site.y);
			found = BuildPlacement::isLocationLegalToBuild(rig.logic(), site, *tt->getFinalOverride(), placementViewAngle(*tt->getFinalOverride()), PlaceEventTranslator::ghostOptions(), porter, nullptr) == LBC_OK;
		}
		REQUIRE(found);
	}
	void putPit(const Coord3D &where)
	{
		std::string err;
		Object *o = rig.game->createObject("MordorOrcPit", rig.game->players().findPlayerWithName("Player_2")->getPlayerIndex(), where, 0.0f, &err);
		REQUIRE_MESSAGE(o != nullptr, err);
		pit = o->getID();
		rig.frame(3);
		REQUIRE(sm.getObjectStatus(*o, rig.index()) == OBJECTSHROUD_CLEAR);
	}
	void fog()
	{
		sm.undoRevealMapForPlayerPermanently(rig.index());
		rig.frame(4);
	}
	void kill()
	{
		rig.logic().destroyObject(rig.logic().findObjectByID(pit));
		rig.frame(4);
		REQUIRE(rig.logic().findObjectByID(pit) == nullptr);
	}
};
} // namespace

TEST_CASE("ghost placement retail: a barracks on an orc pit in the fog is refused with 'objects in the way', standing or gone; where the pit died in sight it is placed")
{
	if (!hudtest::haveWorld("ghost placement retail"))
	{
		return;
	}
	enum Scene { STANDS_IN_FOG, DIED_IN_FOG, DIED_IN_SIGHT };
	for (const Scene scene : { STANDS_IN_FOG, DIED_IN_FOG, DIED_IN_SIGHT })
	{
		CAPTURE((int)scene);
		RetailFx f("GondorBarracks");
		hudtest::Rig &rig = f.rig;
		f.putPit(f.site);
		if (scene == DIED_IN_SIGHT)
		{
			f.kill();
			f.fog();
		}
		else
		{
			f.fog();
			REQUIRE(f.sm.getObjectStatus(*rig.logic().findObjectByID(f.pit), rig.index()) == OBJECTSHROUD_FOGGED);
			if (scene == DIED_IN_FOG)
			{
				f.kill();
			}
		}
		rig.lookAt(f.site);
		InGameUI &ui = rig.input->ui();
		ui.placeBuildAvailable("GondorBarracks", f.porter->getID());
		REQUIRE(ui.isPlacing());
		const ICoord2D px = rig.screenOf(f.site);
		rig.move(px.x, px.y);
		rig.input->update(); // two client frames: one of them is odd, the legality's (RW 0x6A3939)
		const bool refused = scene != DIED_IN_SIGHT;
		CHECK(ui.placeLegalCode() == (refused ? LBC_OBJECTS_IN_THE_WAY : LBC_OK));
		ui.takeMessages();
		rig.button(HudInput::Button::Left, true, px.x, px.y);
		rig.button(HudInput::Button::Left, false, px.x, px.y);
		const PlaceEventTranslator::Stats &stats = rig.input->placeTranslator().stats();
		CHECK(stats.refused == (refused ? 1u : 0u));
		CHECK(stats.placed == (refused ? 0u : 1u));
		CHECK(ui.isPlacing() == refused);
		const std::vector<std::string> messages = ui.takeMessages();
		CHECK(messages == (refused ? std::vector<std::string>{ "GUI:CantBuildObjectsInTheWay" } : std::vector<std::string>{}));
	}
}

TEST_CASE("ghost placement retail: every slot of a fortress' preview asks, the walls and pads too (RW 0x6A3991 -> 0x6A3A08)")
{
	if (!hudtest::haveWorld("ghost placement retail castle"))
	{
		return;
	}
	RetailFx f("MenFortress");
	hudtest::Rig &rig = f.rig;
	rig.lookAt(f.site);
	InGameUI &ui = rig.input->ui();
	ui.placeBuildAvailable("MenFortress", f.porter->getID());
	CastleTemplateStore castles;
	castles.setLoader(CastleTemplateStore::fileSystemLoader(*hudtest::shared().mount->fs));
	PlacementIcons icons(rig.game->drawables().services(), rig.logic());
	icons.setCastleStore(&castles);
	const ICoord2D px = rig.screenOf(f.site);
	const auto judge = [&]() {
		rig.move(px.x, px.y);
		if ((ui.clientFrame() & 1) == 0)
		{
			rig.input->update();
		}
		REQUIRE((ui.clientFrame() & 1) == 1u);
		icons.update(ui, 33.0, PlaceEventTranslator::ghostOptions());
	};
	judge();
	REQUIRE(icons.castle());
	size_t slot = 0; // the member farthest from the middle
	float best = 0.0f;
	for (size_t i = 0; i < icons.icons().size(); ++i)
	{
		const PlacementIcons::Icon &ic = icons.icons()[i];
		const Coord3D &p = *ic.drawable->getPosition();
		const float d = (p.x - f.site.x) * (p.x - f.site.x) + (p.y - f.site.y) * (p.y - f.site.y);
		if (!ic.baseSite && d > best)
		{
			best = d;
			slot = i;
		}
	}
	REQUIRE(slot != 0u);
	CHECK(icons.icons()[slot].code == 0);
	f.putPit(*icons.icons()[slot].drawable->getPosition());
	judge();
	CHECK(icons.icons()[slot].code == 0); // in sight: only the BASE_SITE slots ask for objects
	f.fog();
	judge();
	CHECK(icons.icons()[slot].code == (int)LBC_OBJECTS_IN_THE_WAY);
	CHECK(icons.icons()[slot].tint == PlacementIcons::TINT_ILLEGAL);
	CHECK(icons.icons()[slot].bib == PlacementIcons::BIB_HIGHLIGHT);
}
