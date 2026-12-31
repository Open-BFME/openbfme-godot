// OpenBFME. GPL-3.0.
//
// S-561: a building in the fog is drawn as the player last saw it, also after it died (ShroudManagerGhosts.cpp, GameClient/DrawableGhost.h).
#include "CreepTestUtil.h"
#include "doctest.h"
#include "HudTestUtil.h"
#include "LogicTestUtil.h"

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameClient/DrawableGhost.h"
#include "GameClient/DrawableManager.h"
#include "GameClient/LogicSnapshot.h"
#include "GameClient/StealthLook.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/System/ShroudManager.h"

#include <vector>

using namespace logictest;

namespace
{
const char kObjects[] =
	"Object Scout\n  KindOf = INFANTRY SELECTABLE\n  ShroudClearingRange = 100\n  VisionRange = 100\n  Geometry = CYLINDER\n  GeometryMajorRadius = 5\nEnd\n"
	"Object Tower\n  KindOf = STRUCTURE IMMOBILE\n  ShroudClearingRange = 40\n  Geometry = CYLINDER\n  GeometryMajorRadius = 5\nEnd\n"
	"Object PlainTower\n  Draw = W3DDefaultDraw ModuleTag_01\n  End\n  KindOf = STRUCTURE IMMOBILE\n  ShroudClearingRange = 40\n  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 5\nEnd\n"
	"Object Wagon\n  KindOf = STRUCTURE\n  ShroudClearingRange = 40\n  Geometry = CYLINDER\n  GeometryMajorRadius = 5\nEnd\n";

struct Fx : LogicWorld
{
	ShroudManager shroud;
	Object *scout = nullptr;
	Fx()
		: shroud(*logic)
	{
		REQUIRE_MESSAGE(loadError.empty(), loadError);
		const std::string err = w.load(kObjects);
		REQUIRE_MESSAGE(err.empty(), err);
		shroud.init(40.0f, 1);
		shroud.setExtent(0.0f, 0.0f, 1000.0f, 800.0f);
		shroud.attach();
	}
	int idx(const char *name) { return players.findPlayerWithName(name)->getPlayerIndex(); }
	Object *place(const char *tmpl, const char *owner, float x, float y)
	{
		Object *o = make(tmpl, teamOf(owner));
		Coord3D p{ x, y, 0.0f };
		o->setPosition(&p);
		return o;
	}
	void frames(int n)
	{
		for (int i = 0; i < n; ++i)
		{
			shroud.update();
		}
	}
	void scoutTo(float x, float y)
	{
		Coord3D p{ x, y, 0.0f };
		scout->setPosition(&p);
		frames(3);
	}
	void destroy(Object *o)
	{
		logic->destroyObject(o);
		logic->processDestroyList();
	}
	// Alice's scout sees Bob's building at (540, 420), then walks away
	Object *seenThenFogged(const char *tmpl)
	{
		scout = place("Scout", "Alice", 420.0f, 420.0f);
		Object *b = place(tmpl, "Bob", 540.0f, 420.0f);
		frames(1);
		REQUIRE(shroud.getObjectStatus(*b, idx("Alice")) == OBJECTSHROUD_CLEAR);
		scoutTo(100.0f, 100.0f);
		return b;
	}
	std::uint32_t hash()
	{
		StateHasher h;
		shroud.hash(h);
		return h.value();
	}
};
} // namespace

TEST_CASE("shroud ghosts: a building that dies in the fog is remembered by the player that saw it until its place is seen again (RW 0xB4E190, 0xB4E890)")
{
	Fx f;
	const int alice = f.idx("Alice"), bob = f.idx("Bob");
	Object *tower = f.seenThenFogged("Tower");
	const ObjectID id = tower->getID();
	REQUIRE(f.shroud.getObjectStatus(*tower, alice) == OBJECTSHROUD_FOGGED);
	CHECK(f.shroud.ghosts().empty()); // it lives: the client's drawable stands still by itself
	f.destroy(tower);
	REQUIRE(f.shroud.ghosts().size() == 1u);
	CHECK(f.shroud.ghosts()[0].id == id);
	CHECK(f.shroud.ghosts()[0].players == (1u << alice)); // not its owner, who saw it die
	CHECK(f.shroud.ghostStands(f.shroud.ghosts()[0], { alice }));
	CHECK_FALSE(f.shroud.ghostStands(f.shroud.ghosts()[0], { bob }));
	f.frames(50);
	CHECK(f.shroud.ghosts().size() == 1u);
	f.scoutTo(420.0f, 420.0f);
	CHECK(f.shroud.ghosts().empty());
	f.scoutTo(100.0f, 100.0f); // fogged again: there is nothing to remember any more
	CHECK(f.shroud.ghosts().empty());
}

TEST_CASE("shroud ghosts: no ghost for a building in sight, one never seen, a mobile object or a W3DDefaultDraw (RW 0x691602, 0xB4E1B0 .. 0xB4E21F)")
{
	{
		Fx f;
		f.scout = f.place("Scout", "Alice", 420.0f, 420.0f);
		Object *tower = f.place("Tower", "Bob", 540.0f, 420.0f);
		f.frames(1);
		f.destroy(tower);
		CHECK(f.shroud.ghosts().empty()); // Alice watched it die
	}
	{
		Fx f;
		f.shroud.revealMapForPlayer(f.idx("Alice")); // explored, as a skirmish starts
		Object *tower = f.place("Tower", "Bob", 540.0f, 420.0f);
		f.frames(1);
		f.destroy(tower);
		CHECK(f.shroud.ghosts().empty()); // Alice never saw it
	}
	for (const char *tmpl : { "Wagon", "PlainTower" })
	{
		Fx f;
		Object *o = f.seenThenFogged(tmpl);
		CHECK_FALSE(ShroudManager::makesGhost(*o));
		f.destroy(o);
		CHECK_MESSAGE(f.shroud.ghosts().empty(), tmpl);
	}
}

TEST_CASE("shroud ghosts: they are the client's: the state hash is the same with a ghost and without one; a map shrouded again forgets")
{
	Fx with, without;
	with.destroy(with.seenThenFogged("Tower"));
	without.destroy(without.seenThenFogged("PlainTower"));
	REQUIRE(with.shroud.ghosts().size() == 1u);
	REQUIRE(without.shroud.ghosts().empty());
	CHECK(with.hash() == without.hash());
	with.shroud.shroudMapForPlayer(with.idx("Alice"));
	with.frames(1);
	CHECK(with.shroud.ghosts().empty());
}

TEST_CASE("shroud ghosts: a load over a manager with ghosts forgets them (S-561)")
{
	Fx f;
	f.destroy(f.seenThenFogged("Tower"));
	f.frames(3);
	REQUIRE(f.shroud.ghosts().size() == 1u);
	XferSave save;
	f.shroud.xfer(save);
	CHECK(f.shroud.ghosts().size() == 1u); // saving changes nothing
	XferLoad load(save.data());
	f.shroud.xfer(load);
	f.shroud.loadPostProcess();
	CHECK(f.shroud.ghosts().empty());
	f.frames(3);
	CHECK(f.shroud.ghosts().empty());
}

TEST_CASE("drawable ghost: the picture is taken when the status becomes FOGGED and let go when the object is seen (RW 0xB4E968 .. 0xB4E9F1)")
{
	const int clear = OBJECTSHROUD_CLEAR, partial = OBJECTSHROUD_PARTIAL_CLEAR, fogged = OBJECTSHROUD_FOGGED, shrouded = OBJECTSHROUD_SHROUDED;
	DrawableGhost g;
	g.update(true, clear, false, 1);
	CHECK_FALSE(g.active);
	g.update(true, fogged, false, 1);
	CHECK(g.active);
	g.update(true, fogged, true, 1); // hidden meanwhile: the picture stays
	CHECK(g.active);
	g.update(true, partial, false, 1);
	CHECK_FALSE(g.active);
	g.update(true, fogged, false, 1);
	CHECK(g.active);
	g.update(true, shrouded, false, 1);
	CHECK_FALSE(g.active);

	DrawableGhost start; // an explored map: fogged from the first frame, its picture is taken at once
	start.update(true, fogged, false, 1);
	CHECK(start.active);

	DrawableGhost hidden; // hidden when it went into the fog: no picture, also not when it shows later (record + 0x74 is FOGGED by then)
	hidden.update(true, fogged, true, 1);
	hidden.update(true, fogged, false, 1);
	CHECK_FALSE(hidden.active);

	DrawableGhost unit;
	unit.update(false, fogged, false, 1);
	CHECK_FALSE(unit.active);

	DrawableGhost observer; // another player's view: no picture of what that player already had in the fog
	observer.update(true, clear, false, 1);
	observer.update(true, fogged, false, 1);
	observer.update(true, fogged, false, 2);
	CHECK_FALSE(observer.active);
	observer.update(true, clear, false, 2);
	observer.update(true, fogged, false, 2);
	CHECK(observer.active);

	// the object dies: its picture stands, one last presented in sight may still be taken, one fogged without a picture gets none
	CHECK(observer.mayOutlive());
	CHECK_FALSE(hidden.mayOutlive());
	DrawableGhost seen;
	CHECK_FALSE(seen.mayOutlive()); // never presented
	seen.update(true, clear, false, 1);
	CHECK(seen.mayOutlive());
}

TEST_CASE("shroud ghosts retail: an orc pit destroyed in the fog keeps its picture until the player sees the place again; in sight it goes at once")
{
	if (!hudtest::haveWorld("shroud ghosts retail"))
	{
		return;
	}
	for (const bool inFog : { true, false })
	{
		CAPTURE(inFog);
		hudtest::Rig rig(hudtest::shared(), "map mp fall back 4p", "FactionMen");
		creeptest::removeCreeps(rig.logic());
		ShroudManager *sm = rig.logic().shroud();
		REQUIRE(sm != nullptr);
		sm->setDisplayed(true); // the rig loads the map without a game setup
		const int me = rig.index();
		sm->revealMapForPlayerPermanently(me);
		const float midX = sm->originX() + sm->cellSize() * (float)sm->cellCountX() * 0.5f, midY = sm->originY() + sm->cellSize() * (float)sm->cellCountY() * 0.5f;
		std::string err;
		Object *pit = rig.game->createObject("MordorOrcPit", rig.game->players().findPlayerWithName("Player_2")->getPlayerIndex(), Coord3D{ midX, midY, 0.0f }, 0.0f, &err);
		REQUIRE_MESSAGE(pit != nullptr, err);
		const ObjectID id = pit->getID();
		rig.frame(3);
		DrawableManager &dm = rig.game->drawables();
		const Drawable *d = dm.findByObject(id);
		REQUIRE(d != nullptr);
		const DrawableID drawable = d->getID();
		CHECK_FALSE(d->isGhost());
		if (inFog)
		{
			sm->undoRevealMapForPlayerPermanently(me);
			rig.frame(4);
			REQUIRE(sm->clientObjectStatus(*rig.logic().findObjectByID(id), me) == OBJECTSHROUD_FOGGED);
			CHECK(dm.findByObject(id)->isGhost());
		}
		dm.takeEvents();
		const auto gone = [&]() {
			for (const DrawableManager::Event &e : dm.takeEvents())
			{
				if (!e.created && e.id == drawable)
				{
					return true;
				}
			}
			return false;
		};
		rig.logic().destroyObject(rig.logic().findObjectByID(id));
		rig.frame(20);
		CHECK(rig.logic().findObjectByID(id) == nullptr);
		CHECK(dm.findByObject(id) == nullptr);
		CHECK(dm.isOrphanGhost(drawable) == inFog);
		CHECK(gone() == !inFog); // the device layer removes the models on this event
		if (inFog)
		{
			sm->revealMapForPlayerPermanently(me);
			rig.frame(4);
			CHECK_FALSE(dm.isOrphanGhost(drawable));
			CHECK(gone());
		}
	}
}

TEST_CASE("shroud ghosts retail: a building fogged and destroyed between two presented snapshots is remembered; the picture is judged with its own snapshot's stealth look")
{
	if (!hudtest::haveWorld("shroud ghosts retail between snapshots"))
	{
		return;
	}
	hudtest::Rig rig(hudtest::shared(), "map mp fall back 4p", "FactionMen");
	creeptest::removeCreeps(rig.logic());
	ShroudManager *sm = rig.logic().shroud();
	REQUIRE(sm != nullptr);
	sm->setDisplayed(true);
	const int me = rig.index(), foe = rig.game->players().findPlayerWithName("Player_2")->getPlayerIndex();
	sm->revealMapForPlayerPermanently(me);
	const Coord3D mid{ sm->originX() + sm->cellSize() * (float)sm->cellCountX() * 0.5f, sm->originY() + sm->cellSize() * (float)sm->cellCountY() * 0.5f, 0.0f };
	std::string err;
	Object *pit = rig.game->createObject("MordorOrcPit", foe, mid, 0.0f, &err);
	REQUIRE_MESSAGE(pit != nullptr, err);
	const ObjectID id = pit->getID();
	rig.frame(3);
	DrawableManager &dm = rig.game->drawables();
	const DrawableID drawable = dm.findByObject(id)->getID();

	// a snapshot in which the object becomes fogged and hidden (or shown) at once: that snapshot's look decides
	for (const bool parallel : { false, true })
	{
		CAPTURE(parallel);
		dm.setParallelSync(parallel);
		for (const bool hidden : { true, false })
		{
			CAPTURE(hidden);
			const auto present = [&](int status, int look) {
				LogicSnapshot snap = *rig.game->presentedSnapshot();
				for (ObjectSnapshot &o : snap.objects)
				{
					if (o.id == id)
					{
						o.objectShroud = status;
						o.stealthLook = look;
					}
				}
				dm.syncTransforms(snap, 1.0, true);
				return dm.findByObject(id)->isGhost();
			};
			CHECK_FALSE(present(OBJECTSHROUD_CLEAR, hidden ? StealthLook::LOOK_NONE : StealthLook::LOOK_INVISIBLE));
			CHECK(present(OBJECTSHROUD_FOGGED, hidden ? StealthLook::LOOK_INVISIBLE : StealthLook::LOOK_NONE) == !hidden);
			CHECK_FALSE(present(OBJECTSHROUD_CLEAR, StealthLook::LOOK_NONE));
		}
	}

	sm->undoRevealMapForPlayerPermanently(me);
	for (int i = 0; i < 3; ++i)
	{
		sm->update(); // nothing is presented meanwhile
	}
	REQUIRE(sm->getObjectStatus(*rig.logic().findObjectByID(id), me) == OBJECTSHROUD_FOGGED);
	REQUIRE_FALSE(dm.findByObject(id)->isGhost());
	rig.logic().destroyObject(rig.logic().findObjectByID(id));
	rig.frame(5);
	CHECK(dm.findByObject(id) == nullptr);
	CHECK(dm.isOrphanGhost(drawable));
	sm->revealMapForPlayerPermanently(me);
	rig.frame(4);
	CHECK_FALSE(dm.isOrphanGhost(drawable));
}
