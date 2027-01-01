// OpenBFME unit tests. GPL-3.0.
// GameLogic::deselectObject (RW 0x625759) at the start of a death: SlowDeathBehavior (RW 0x861767), StructureCollapseUpdate (RW 0x8A7D08) and
// StructureToppleUpdate (RW 0x8A94F5) call it for every player with affectClient set, so a dying object leaves the logic's selections and the client's at
// once, not when it is destroyed at the end of its death. The retail test SKIPs when ROTWK_INSTALL / BFME2_INSTALL are unset.
#include "doctest.h"
#include "CombatTestUtil.h"
#include "FactATestUtil.h"

#include "GameClient/ClientEvents.h"
#include "GameClient/DrawableManager.h"
#include "GameClient/InGameUI.h"
#include "GameLogic/Module/StructureModules.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"

#include <algorithm>
#include <string>
#include <vector>

using namespace combattest;

namespace
{
const char kBuildings[] =
	"Object DyingKeep\n"
	"  KindOf = STRUCTURE IMMOBILE SELECTABLE\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"  Behavior = StructureCollapseUpdate ModuleTag_Collapse\n"
	"    MinCollapseDelay = 1000\n"
	"    MaxCollapseDelay = 1000\n"
	"  End\n"
	"  Geometry = BOX\n"
	"  GeometryMajorRadius = 20\n"
	"  GeometryMinorRadius = 20\n"
	"  GeometryHeight = 20\n"
	"End\n"
	"Object DyingTower\n"
	"  KindOf = STRUCTURE IMMOBILE SELECTABLE\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"  Behavior = StructureToppleUpdate ModuleTag_Topple\n"
	"    MinToppleDelay = 1000\n"
	"    MaxToppleDelay = 1000\n"
	"  End\n"
	"  Geometry = BOX\n"
	"  GeometryMajorRadius = 15\n"
	"  GeometryMinorRadius = 15\n"
	"  GeometryHeight = 100\n"
	"End\n";

struct Hooks : ObjectClientHooks
{
	std::vector<ObjectID> deselected;
	void objectCreated(Object &obj) override { obj.friend_bindToClient(this); }
	void objectDestroyed(Object &) override {}
	void deselectDrawable(Object &obj) override { deselected.push_back(obj.getID()); }
};
} // namespace

TEST_CASE("deselect dying: a slow death, a collapse and a topple take the object out of every player's selection when they begin, and tell the client once")
{
	for (const char *name : { "Swordsman", "DyingKeep", "DyingTower" })
	{
		CAPTURE(name);
		CombatWorld w(kBuildings);
		Hooks hooks;
		ObjectClientHooks *before = w.logic->clientHooks();
		w.logic->setClientHooks(&hooks);
		Object *dying = w.unit(name, 'A', 300, 300);
		Object *other = w.unit("Swordsman", 'A', 600, 600);
		const ObjectID id = dying->getID(), otherId = other->getID();
		std::vector<ObjectID> &alice = w.playerOf('A')->selection();
		std::vector<ObjectID> &bob = w.playerOf('B')->selection();
		alice = { otherId, id };
		bob = { id };
		w.logic->runLogicFrame();
		CHECK(alice == std::vector<ObjectID>{ otherId, id });
		CHECK(hooks.deselected.empty());

		dying->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
		REQUIRE(w.logic->findObjectByID(id) == dying); // the death has only begun
		CHECK_FALSE(dying->isDestroyed());
		CHECK(alice == std::vector<ObjectID>{ otherId });
		CHECK(bob.empty());
		CHECK(hooks.deselected == std::vector<ObjectID>{ id });

		w.logic->reset(); // the objects bound to `hooks` go before it does
		w.logic->setClientHooks(before);
	}
}

TEST_CASE("deselect dying: GameLogic::deselectObject leaves the players outside the mask and, without affectClient, the client alone")
{
	CombatWorld w;
	Hooks hooks;
	ObjectClientHooks *before = w.logic->clientHooks();
	w.logic->setClientHooks(&hooks);
	Object *o = w.unit("Swordsman", 'A', 300, 300);
	std::vector<ObjectID> &alice = w.playerOf('A')->selection();
	std::vector<ObjectID> &bob = w.playerOf('B')->selection();
	alice = bob = { o->getID() };
	w.logic->deselectObject(*o, 1u << w.playerOf('A')->getPlayerIndex(), false);
	CHECK(alice.empty());
	CHECK(bob.size() == 1);
	CHECK(hooks.deselected.empty());
	w.logic->deselectObject(*o, 0u, true);
	CHECK(bob.size() == 1);
	CHECK(hooks.deselected.empty());
	w.logic->reset();
	w.logic->setClientHooks(before);
}

TEST_CASE("deselect dying: the client event DESELECT names the object")
{
	CombatWorld w;
	ClientEventRecorder rec(*w.logic);
	Object *o = w.unit("Swordsman", 'A', 300, 300);
	(void)rec.take(false);
	rec.deselectDrawable(*o);
	const std::vector<ClientEvent> events = rec.take(false);
	REQUIRE(events.size() == 1);
	CHECK(events[0].kind == ClientEvent::DESELECT);
	CHECK(events[0].object == o->getID());
}

TEST_CASE("deselect dying: the client's selection change carries the event's frame, not the frame the logic has reached meanwhile")
{
	CombatWorld w;
	ClientEventRecorder rec(*w.logic);
	Object *o = w.unit("Swordsman", 'A', 300, 300);
	Object *second = w.unit("Swordsman", 'A', 340, 300);
	const ObjectID id = o->getID(), secondId = second->getID();
	(void)rec.take(false);
	InGameUI ui;
	ui.setLogic(w.logic.get());
	ui.selectObject(id);
	ui.selectObject(secondId);
	w.logic->runLogicFrame();
	const UnsignedInt died = w.logic->getFrame();
	REQUIRE(died == ui.getFrameSelectionChanged() + 1);
	rec.deselectDrawable(*o);
	rec.deselectLocal(*second);
	std::vector<ClientEvent> events = rec.take(false);
	REQUIRE(events.size() == 2);
	for (std::size_t i = 0; i < events.size(); ++i)
	{
		events[i].seq = (decltype(events[i].seq))i; // the manager below is new: it expects the first number
	}
	// the logic worker may be frames ahead when the render thread applies the events
	w.logic->runLogicFrame();
	w.logic->runLogicFrame();
	REQUIRE(w.logic->getFrame() == died + 2);
	std::vector<ObjectID> told; // the selection's listener (the claim outlines) hears of it as of any other deselection
	ui.setSelectionHandler([&](ObjectID object, bool selected) {
		if (!selected)
		{
			told.push_back(object);
		}
	});

	ArchiveW3DFileSource source(w.w.fx.fsys);
	WW3DAssetManager assets(source);
	DrawableManager dm(assets, *w.logic);
	std::vector<UnsignedInt> frames;
	dm.setDeselectHandler([&](ObjectID object, UnsignedInt frame) {
		frames.push_back(frame);
		ui.deselectObject(object, frame);
	});
	dm.setDeselectLocalHandler([&](ObjectID object, int, UnsignedInt frame) {
		frames.push_back(frame);
		ui.deselectObject(object, frame);
	});
	dm.applyEvents(events);
	CHECK(frames == std::vector<UnsignedInt>{ died, died });
	CHECK(ui.selected().empty());
	CHECK(told == std::vector<ObjectID>{ id, secondId });
	CHECK(ui.getFrameSelectionChanged() == died);

	// a selection made after the event's frame stays the last change; an object that was not selected changes nothing
	ui.selectObject(id);
	const unsigned later = ui.getFrameSelectionChanged();
	REQUIRE(later == died + 2);
	ui.deselectObject(id, died);
	CHECK(ui.selected().empty());
	CHECK(ui.getFrameSelectionChanged() == later);
	REQUIRE(told.size() == 3);
	ui.deselectObject(id, later + 5);
	CHECK(ui.getFrameSelectionChanged() == later);
	CHECK(told.size() == 3);
}

TEST_CASE("deselect dying retail: a selected barracks that begins to collapse leaves the HUD's selection and its buttons go, while it still stands")
{
	if (!hudtest::haveWorld("deselect dying retail"))
	{
		return;
	}
	facta::FactRig r(hudtest::shared(), "FactionMen");
	const Coord3D at = r.spot(1500.0f, 1500.0f, 150.0f);
	Object *barracks = r.make("GondorBarracks", at);
	REQUIRE(barracks != nullptr);
	REQUIRE(barracks->findModule("StructureCollapseUpdate") != nullptr);
	r.frames(3);
	REQUIRE(r.select(barracks));
	const ObjectID id = barracks->getID();
	const bool hadButtons = !r.bar().palantirButtons().empty() || !r.bar().sideButtons().empty();
	CHECK(hadButtons);

	barracks->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	r.frames(1);
	Object *still = r.logic().findObjectByID(id);
	REQUIRE(still != nullptr); // it collapses for some seconds
	CHECK_FALSE(still->isDestroyed());
	CHECK(r.local()->selection().empty());
	CHECK(r.hud->input().ui().selected().empty());
	std::string names;
	for (const ControlBarButton &b : r.shown())
	{
		names += b.button ? " " + b.button->m_name : std::string();
	}
	CHECK_MESSAGE(names.empty(), "still shown:" << names);
}
