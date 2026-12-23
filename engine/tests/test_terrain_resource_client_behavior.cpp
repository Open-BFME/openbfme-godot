// OpenBFME unit tests. GPL-3.0.
// TerrainResourceClientBehavior (#642): the selection feedback of the resource buildings (vslots 17 / 18, RW 0x8D0A58 / 0x8D0A78, BFME2 0x8CC5FA / 0x8CC61A),
// the claim outlines its first user collects (RW 0x8EC1D6 / BFME2 0x8E7A85), and who calls it: the drawable's select and deselect (RW 0x67580E / 0x675870).

#include "doctest.h"

#include "EconTestUtil.h"
#include "HudTestUtil.h"

#include "GameClient/ClientEvents.h"
#include "GameClient/DrawableManager.h"
#include "GameClient/GUI/ShellServices.h"
#include "GameClient/HudObjects.h"
#include "GameClient/InGameHud.h"
#include "GameClient/InGameUI.h"
#include "GameClient/TerrainResourceClientBehavior.h"
#include "GameClient/TerrainResourceFeedback.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace
{
const char kObjects[] =
	"Object Farm\n"
	"  KindOf = SELECTABLE STRUCTURE\n"
	"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n"
	"  Behavior = TerrainResourceBehavior ModuleTag_Money\n    Radius = 60\n    MaxIncome = 100\n    IncomeInterval = 15000\n  End\n"
	"  ClientBehavior = TerrainResourceClientBehavior ModuleTag_Client\n  End\n"
	"End\n"
	"Object Keep\n" // a resource building without the client module, its claim not Visible
	"  KindOf = SELECTABLE STRUCTURE\n"
	"  Behavior = TerrainResourceBehavior ModuleTag_Money\n    Radius = 60\n    MaxIncome = 0\n    IncomeInterval = 15000\n    Visible = No\n  End\n"
	"End\n";

// a farm world with drawables; the selection and the users wired to the feedback as InGameHud wires them
struct Scene : econtest::Fx
{
	econtest::FlatTerrain terrain{ 1000.0f, 1000.0f };
	std::unique_ptr<ArchiveW3DFileSource> source;
	std::unique_ptr<WW3DAssetManager> assets;
	std::unique_ptr<DrawableManager> dm;
	std::unique_ptr<ClientEventRecorder> rec;
	InGameUI ui;
	TerrainResourceFeedback fb;
	Player *alice = nullptr, *bob = nullptr;
	int collected = 0, cleared = 0;

	Scene()
		: Fx(kObjects)
	{
		economy().resources().init(terrain, 20.0f);
		alice = player("Alice");
		bob = player("Bob");
		players.setLocalPlayer(alice);
		source = std::make_unique<ArchiveW3DFileSource>(w.fx.fsys);
		assets = std::make_unique<WW3DAssetManager>(*source);
		dm = std::make_unique<DrawableManager>(*assets, *logic);
		rec = std::make_unique<ClientEventRecorder>(*logic);
		logic->setClientHooks(rec.get());
		ui.setSelectionHandler([this](ObjectID id, bool selected) {
			TerrainResourceClientBehavior::selectionChanged(*dm, logic->findObjectByID(id), players.getLocalPlayer(), selected);
		});
		dm->resourceClaimUsers().setHandler([this](bool shown) {
			++(shown ? collected : cleared);
			shown ? fb.collectSelection(*logic, alice->getPlayerIndex()) : fb.clearSelection();
		});
	}
	~Scene()
	{
		logic->setClientHooks(nullptr);
		dm->resourceClaimUsers().setHandler(nullptr);
	}
	Object *build(const char *name, const char *owner, float x, float y)
	{
		Object *o = makeAt(name, owner, x, y);
		o->friend_onBuildComplete();
		sync();
		return o;
	}
	void sync() { dm->applyEvents(rec->take()); }
	void update() { fb.updateSelection(*logic, alice->getPlayerIndex(), dm->resourceClaimUsers().count()); }
	int users() { return dm->resourceClaimUsers().count(); }
	TerrainResourceClientBehavior *module(const Object *o)
	{
		const Drawable *d = dm->findByObject(o->getID());
		REQUIRE(d);
		REQUIRE(d->clientModules().size() == 1);
		auto *m = dynamic_cast<TerrainResourceClientBehavior *>(d->clientModules()[0].get());
		REQUIRE(m);
		return m;
	}
	std::vector<ObjectID> circles() const
	{
		std::vector<ObjectID> out;
		for (const ResourceClaimCircle &c : fb.selectionCircles())
		{
			out.push_back(c.id);
		}
		std::sort(out.begin(), out.end());
		return out;
	}
};
typedef std::vector<ObjectID> Ids;
} // namespace

TEST_CASE("resource selection: the module counts once per show and once per hide (RW 0x8D0A58 / 0x8D0A78), its destructor gives the user back (RW 0x8D0A08)")
{
	Scene s;
	Object *a = s.build("Farm", "Alice", 200, 200);
	Object *b = s.build("Farm", "Alice", 600, 200);
	TerrainResourceClientBehavior *ma = s.module(a), *mb = s.module(b);
	CHECK_FALSE(ma->isUnported());
	CHECK(s.users() == 0);
	ma->removeSelectionFeedback(); // nothing shown: no user less
	CHECK(s.users() == 0);
	CHECK(s.cleared == 0);
	ma->createSelectionFeedback();
	ma->createSelectionFeedback();
	CHECK(ma->feedbackShown());
	CHECK(s.users() == 1);
	CHECK(s.collected == 1);
	mb->createSelectionFeedback(); // a further user only counts
	CHECK(s.users() == 2);
	CHECK(s.collected == 1);
	CHECK(s.dm->resourceClaimUsers().shows(a->getID()));
	ma->removeSelectionFeedback();
	ma->removeSelectionFeedback();
	CHECK_FALSE(ma->feedbackShown());
	CHECK_FALSE(s.dm->resourceClaimUsers().shows(a->getID()));
	CHECK(s.dm->resourceClaimUsers().shows(b->getID()));
	CHECK(s.users() == 1);
	CHECK(s.cleared == 0);
	CHECK(s.circles() == Ids{ a->getID(), b->getID() });
	const ObjectID gone = b->getID();
	s.logic->destroyObject(b);
	s.frames(1);
	s.sync();
	REQUIRE(s.dm->findByObject(gone) == nullptr);
	CHECK(s.users() == 0);
	CHECK(s.cleared == 1);
	CHECK(s.circles().empty());
}

TEST_CASE("resource selection: the first user collects the own and allied Visible claims once (RW 0x8EC1D6); a later claim shows after the next selection")
{
	Scene s;
	Object *mine = s.build("Farm", "Alice", 200, 200);
	Object *other = s.build("Farm", "Bob", 600, 200);
	s.build("Keep", "Alice", 200, 600);
	s.ui.selectObject(mine->getID());
	s.update();
	CHECK(s.circles() == Ids{ mine->getID() }); // Bob is an enemy, the keep's claim is not Visible
	REQUIRE(s.fb.selectionCircles().size() == 1);
	CHECK(s.fb.selectionCircles()[0].radius == 60.0f);
	CHECK(s.fb.selectionCircles()[0].color == (0xFF000000u | (s.alice->getPlayerColor() & 0xFFFFFFu)));
	CHECK(s.fb.selectionArcs().size() == 18); // RW 0x8E9744: circumference 376.99 / 20, cut off
	// an ally's farm and an own one built meanwhile: not until the selection is made anew
	s.alice->setPlayerRelationship(s.bob, ALLIES);
	Object *later = s.build("Farm", "Alice", 600, 600);
	s.update();
	CHECK(s.circles() == Ids{ mine->getID() });
	CHECK(s.fb.selectionArcs().size() == 18);
	s.ui.deselectAll(false);
	s.update();
	CHECK(s.fb.selectionCircles().empty());
	CHECK(s.fb.selectionArcs().empty());
	CHECK(s.fb.claimedDecals().empty());
	s.ui.selectObject(mine->getID());
	s.update();
	CHECK(s.circles() == Ids{ mine->getID(), other->getID(), later->getID() });
	CHECK(s.fb.selectionArcs().size() == 54);
	// a claimant that goes while the selection stays keeps its outline
	const ObjectID gone = later->getID();
	s.logic->destroyObject(later);
	s.frames(1);
	s.sync();
	s.update();
	CHECK(s.circles() == Ids{ mine->getID(), other->getID(), gone });
	CHECK(s.fb.claimedDecals().size() == 2);
}

TEST_CASE("resource selection: only the local player's own building shows it (RW 0x68B749), at the deselect too; a dead building's feedback goes")
{
	Scene s;
	Object *mine = s.build("Farm", "Alice", 200, 200);
	Object *second = s.build("Farm", "Alice", 600, 600);
	Object *other = s.build("Farm", "Bob", 600, 200);
	s.ui.selectObject(other->getID());
	CHECK(s.users() == 0);
	s.alice->setPlayerRelationship(s.bob, ALLIES); // an ally's is not locally controlled either
	const std::uint32_t hash = s.hash();
	s.ui.deselectAll(false);
	s.ui.selectObject(other->getID());
	CHECK(s.users() == 0);
	s.ui.deselectObject(other->getID());
	s.ui.selectObject(mine->getID());
	s.ui.selectObject(mine->getID()); // already selected
	CHECK(s.users() == 1);
	s.ui.mirrorSelection({ mine->getID(), second->getID() }); // the one that stays is not renewed
	CHECK(s.users() == 2);
	CHECK(s.collected == 1);
	s.ui.mirrorSelection({ second->getID() });
	CHECK(s.users() == 1);
	CHECK_FALSE(s.module(mine)->feedbackShown());
	CHECK(s.hash() == hash); // client only
	// the building changes hands while selected: its deselect does nothing (RW 0x675870 returns), its death ends it
	second->setTeam(s.teamOf("Bob"));
	s.ui.deselectObject(second->getID());
	CHECK(s.users() == 1);
	auto dead = [&](ObjectID id) {
		const Object *o = s.logic->findObjectByID(id);
		return !o || HudObjects::isEffectivelyDead(*o);
	};
	s.dm->resourceClaimUsers().releaseWhere(dead);
	CHECK(s.users() == 1); // alive
	second->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	s.dm->resourceClaimUsers().releaseWhere(dead);
	CHECK(s.users() == 0);
	CHECK(s.cleared == 1);
	CHECK_FALSE(s.module(second)->feedbackShown());
}

TEST_CASE("resource selection: the outlines of the selection and of a placement are two sets (InGameUI + 0x58C and RW 0xDE483C)")
{
	Scene s;
	Object *mine = s.build("Farm", "Alice", 200, 200);
	s.ui.selectObject(mine->getID());
	s.build("Farm", "Alice", 600, 600);
	s.update();
	const int me = s.alice->getPlayerIndex();
	s.fb.updatePlacement(*s.logic, me, s.w.get("Farm"), Coord3D{ 600, 200, 0 }, u"%d%%");
	CHECK(s.fb.claimCircles().size() == 2); // the placement sees the farm built since
	CHECK(s.fb.selectionCircles().size() == 1);
	std::vector<SelectionDecal> decals;
	const TerrainResourceDecalCounts counts = s.fb.appendDecals("claim", "place", decals);
	CHECK(counts.arcs == 54);
	CHECK(counts.place == 1);
	CHECK(counts.claims == 2);
	REQUIRE(decals.size() == 57);
	for (std::size_t i = 0; i < counts.arcs; ++i)
	{
		CHECK(decals[i].texture == TerrainResourceFeedback::kClaimArcTexture);
		CHECK(decals[i].style == 0x40u);
		CHECK(decals[i].terrainOnly);
	}
	s.fb.updatePlacement(*s.logic, me, nullptr, Coord3D{ 600, 200, 0 }, u"%d%%");
	CHECK(s.fb.claimArcs().empty());
	CHECK(s.fb.selectionArcs().size() == 18);
}

TEST_CASE("resource selection retail: InGameHud shows a selected farm's outlines and drops them at the deselect, the death and with the HUD")
{
	if (!hudtest::haveWorld("resource selection: InGameHud"))
	{
		return;
	}
	hudtest::SharedWorld &sh = hudtest::shared();
	auto scope = sh.world->enterContext();
	hudtest::Rig r(sh);
	RecordingShellServices services;
	InGameHud::Config cfg{ *r.game, *sh.world, *sh.mount->fs, services, r.view, sh.mouse, sh.meta, nullptr };
	auto hud = std::make_unique<InGameHud>(cfg);
	std::string err;
	REQUIRE_MESSAGE(hud->boot(&err), err);
	auto frames = [&](int n) {
		for (int i = 0; i < n; ++i)
		{
			r.game->advance(0.2);
			hud->update(0.2);
		}
	};
	frames(2);
	const ThingTemplate *farmT = r.logic().things().findTemplate("GondorFarm");
	REQUIRE(farmT);
	auto make = [&](float x, float y) {
		Object *o = r.logic().newObject(farmT, r.local->getDefaultTeam(), ObjectStatusMaskType{});
		const Coord3D p{ x, y, 0.0f };
		o->setPosition(&p);
		o->friend_onBuildComplete();
		return o;
	};
	Object *a = make(1500.0f, 1500.0f), *b = make(2300.0f, 1500.0f);
	frames(2);
	TerrainResourceClaimUsers &users = r.game->drawables().resourceClaimUsers();
	auto shows = [&](const Object *o) {
		for (const ResourceClaimCircle &c : hud->resourceFeedback().selectionCircles())
		{
			if (c.id == o->getID())
			{
				return c.radius == 300.0f; // farm.ini: Radius = GONDOR_FARM_MONEY_RANGE
			}
		}
		return false;
	};
	CHECK(users.count() == 0);
	hud->input().ui().selectObject(a->getID());
	frames(1);
	CHECK(users.count() == 1);
	CHECK(shows(a));
	CHECK(shows(b));
	CHECK_FALSE(hud->resourceFeedback().selectionArcs().empty());
	hud->input().ui().deselectAll(false);
	frames(1);
	CHECK(users.count() == 0);
	CHECK(hud->resourceFeedback().selectionArcs().empty());
	hud->input().ui().selectObject(b->getID());
	REQUIRE(users.count() == 1);
	b->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	frames(1);
	CHECK(users.count() == 0);
	CHECK(hud->resourceFeedback().selectionArcs().empty());
	hud->input().ui().selectObject(a->getID());
	REQUIRE(users.count() == 1);
	hud.reset();
	CHECK(users.count() == 0);
}
