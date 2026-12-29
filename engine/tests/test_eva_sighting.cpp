// OpenBFME. GPL-3.0.
// Unit tests for the sighting announcements (RotWK RW 0x678C69; GameClient/EvaSighting.h): a synthetic world with a hand-set presented shroud status, and one
// retail world.

#include "doctest.h"

#include "CombatTestUtil.h"
#include "HudTestUtil.h"
#include "LogicTestUtil.h"

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "GameClient/ClientEvents.h"
#include "GameClient/Drawable.h"
#include "GameClient/DrawableManager.h"
#include "GameClient/EvaSighting.h"
#include "GameClient/LiveGame.h"
#include "GameClient/LogicSnapshot.h"
#include "GameLogic/Damage.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/CastleModules.h"
#include "GameLogic/Module/ProductionExitModules.h"
#include "GameLogic/Module/SlavedUpdate.h"
#include "GameLogic/Module/SpawnBehavior.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/System/ShroudManager.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"

#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace
{
#define SIGHT_OBJECT(name, kind, extra)                                                                                                          \
	"Object " name "\n  KindOf = " kind "\n  VisionRange = 300\n  ShroudClearingRange = 300\n"                                                   \
	"  Geometry = CYLINDER\n  GeometryMajorRadius = 8\n  GeometryMinorRadius = 8\n  GeometryHeight = 20\n"                                       \
	"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n" extra "End\n"

const char kObjects[] =
	SIGHT_OBJECT("SightScout", "INFANTRY SELECTABLE", "")
	SIGHT_OBJECT("SightGhost", "INFANTRY SELECTABLE IGNORE_FOR_EVA_SPEECH_POSITION", "")
	SIGHT_OBJECT("SightOrc", "INFANTRY SELECTABLE", "  EvaEnemyObjectSightedEvent = OrcSighted\n")
	SIGHT_OBJECT("SightHiddenOrc", "INFANTRY SELECTABLE IGNORED_IN_GUI", "  EvaEnemyObjectSightedEvent = OrcSighted\n")
	SIGHT_OBJECT("SightInn", "STRUCTURE SELECTABLE",
		"  EvaOnFirstSightingEventEnemy = SawEnemyInn\n  EvaOnFirstSightingEventNonEnemy = SawInn\n  EvaEnemyObjectSightedEvent = None\n")
	SIGHT_OBJECT("SightCreep", "INFANTRY SELECTABLE",
		"  EvaEnemyObjectSightedEvent = CreepSighted\n  EvaEnemyObjectSightedAfterRespawnEvent = CreepSightedAgain\n"
		"  Behavior = SlavedUpdate ModuleTag_Slave\n    GuardMaxRange = 50\n    UseSlaverAsControlForEvaObjectSightedEvents = Yes\n  End\n")
	SIGHT_OBJECT("SightLair", "STRUCTURE SELECTABLE",
		"  Behavior = SpawnBehavior ModuleTag_Spawn\n    SpawnNumber = 2\n    SpawnReplaceDelay = 600000\n    SpawnTemplateName = SightCreep\n  End\n"
		"  Behavior = DefaultProductionExitUpdate ModuleTag_Exit\n    UnitCreatePoint = X:20.0 Y:0.0 Z:0.0\n    NaturalRallyPoint = X:40.0 Y:0.0 Z:0.0\n  End\n")
	SIGHT_OBJECT("SightCastle", "STRUCTURE IMMOBILE SELECTABLE",
		"  Behavior = CastleBehavior ModuleTag_Castle\n    MaxCastleRadius = 120.0\n    EvaEnemyCastleSightedEvent = FortressSighted\n  End\n")
	SIGHT_OBJECT("SightTower", "STRUCTURE IMMOBILE SELECTABLE", "  Behavior = CastleMemberBehavior ModuleTag_Member\n  End\n");

struct Said
{
	std::string event;
	Coord3D voice{}, where{};
};

struct SightWorld : combattest::CombatWorld
{
	std::unique_ptr<ShroudManager> shroud;
	std::unique_ptr<ArchiveW3DFileSource> source;
	std::unique_ptr<WW3DAssetManager> assets;
	std::unique_ptr<DrawableManager> drawables;
	std::unique_ptr<ClientEventRecorder> recorder;
	std::map<ObjectID, int> status; ///< the presented ObjectShroudStatus; not listed: FOGGED
	std::vector<Said> said;
	bool taken = true; ///< what TheEva answers

	SightWorld()
	{
		SpawnBehavior::registerClass(w.modules);
		SlavedUpdate::registerClass(w.modules);
		CastleModules::registerAll(w.modules);
		DefaultProductionExitUpdate::registerClass(w.modules);
		const std::string err = w.load(kObjects, INI_LOAD_OVERWRITE, "sighting.ini");
		REQUIRE_MESSAGE(err.empty(), err);
		shroud = std::make_unique<ShroudManager>(*logic);
		shroud->init(10.0f, 0u);
		shroud->setExtent(0.0f, 0.0f, 1000.0f, 1000.0f, 10.0f);
		shroud->attach();
		logic->setShroud(shroud.get());
		source = std::make_unique<ArchiveW3DFileSource>(w.fx.fsys);
		assets = std::make_unique<WW3DAssetManager>(*source);
		drawables = std::make_unique<DrawableManager>(*assets, *logic);
		recorder = std::make_unique<ClientEventRecorder>(*logic);
		logic->setClientHooks(recorder.get());
		frames(6); // RW 0x678CC0: nothing is announced up to frame 5
	}
	~SightWorld()
	{
		logic->setClientHooks(nullptr);
		logic->setShroud(nullptr);
		shroud->detach();
	}
	void present(float scanRange = 1100.0f)
	{
		drawables->applyEvents(recorder->take());
		LogicSnapshot snap = *LogicSnapshot::build(*logic, nullptr, false, 0u);
		snap.frame = (m_frame += 100u); // past the grace of the last CLEAR frame (DrawableShroud.h)
		for (ObjectSnapshot &o : snap.objects)
		{
			const auto it = status.find(o.id);
			o.objectShroud = it == status.end() ? (int)OBJECTSHROUD_FOGGED : it->second;
		}
		drawables->syncTransforms(snap, 1.0, false);
		drawables->updateEvaSightings(*logic, playerOf('A'), &snap, scanRange, [this](const std::string &e, const Coord3D &voice, const Coord3D &where) {
			said.push_back({ e, voice, where });
			return taken;
		});
	}
	void show(Object *o) { status[o->getID()] = (int)OBJECTSHROUD_CLEAR; }
	void hide(Object *o) { status[o->getID()] = (int)OBJECTSHROUD_FOGGED; }
	const EvaSightingMarks &marks(Object *o)
	{
		const Drawable *d = drawables->findByObject(o->getID());
		REQUIRE(d != nullptr);
		return d->evaSighting();
	}
	UnsignedInt m_frame = 100u;
};
} // namespace

TEST_CASE("EvaSighting: an enemy the shroud uncovers is announced from the closest own object that sees it, at the enemy's place (RW 0x678C69)")
{
	SightWorld f;
	Object *far = f.unit("SightScout", 'A', 300.0f, 500.0f);
	Object *near = f.unit("SightScout", 'A', 400.0f, 500.0f);
	Object *ghost = f.unit("SightGhost", 'A', 480.0f, 500.0f); // closer, but it never speaks
	Object *orc = f.unit("SightOrc", 'B', 500.0f, 500.0f);
	for (Object *o : { far, near, ghost })
	{
		f.show(o);
	}
	f.present();
	CHECK(f.said.empty()); // the fog covers the orc; the own ones were never covered
	f.show(orc);
	f.present();
	REQUIRE(f.said.size() == 1u);
	CHECK(f.said[0].event == "OrcSighted");
	CHECK(f.said[0].voice.x == 400.0f);
	CHECK(f.said[0].where.x == 500.0f);
	f.present();
	CHECK(f.said.size() == 1u); // it stays in sight
	const auto &stops = f.logic->report().stops;
	CHECK(std::count_if(stops.begin(), stops.end(), [](const std::string &l) { return l.rfind("[S-7774]", 0) == 0; }) == 1);
	// covered and uncovered again: an object outside a group is not marked, TheEva's own timeouts limit it
	f.hide(orc);
	f.present();
	f.show(orc);
	f.present();
	CHECK(f.said.size() == 2u);
	CHECK(f.marks(orc).announced == false);
	// a second one comes into sight while the first is: nothing (RW 0x672D90)
	Object *second = f.unit("SightOrc", 'B', 520.0f, 500.0f);
	f.present();
	f.show(second);
	f.present();
	CHECK(f.said.size() == 2u);
}

TEST_CASE("EvaSighting: nobody near, an ally's object, an IGNORED_IN_GUI object and an object created in sight are not announced")
{
	SightWorld f;
	Object *scout = f.unit("SightScout", 'A', 100.0f, 100.0f);
	f.show(scout);
	Object *orc = f.unit("SightOrc", 'B', 800.0f, 800.0f);
	f.present();
	f.show(orc);
	f.present();
	CHECK(f.said.empty()); // the scout's vision (300 + both circles) does not reach it
	f.hide(orc);
	const Coord3D nearer{ 700.0f, 800.0f, 0.0f };
	scout->setPosition(&nearer);
	f.present();
	f.show(orc);
	f.present(50.0f);
	CHECK(f.said.empty()); // outside EnemySightedMaxVoicePositionScanRange
	Object *own = f.unit("SightOrc", 'A', 720.0f, 800.0f);
	Object *hidden = f.unit("SightHiddenOrc", 'B', 740.0f, 800.0f);
	f.hide(orc);
	f.present();
	f.show(own);
	f.show(hidden);
	f.present();
	CHECK(f.said.empty());
	Object *born = f.unit("SightOrc", 'B', 760.0f, 800.0f);
	f.show(born);
	f.present();
	CHECK(f.said.empty()); // RW 0x679E24: a drawable starts uncovered
}

TEST_CASE("EvaSighting: of two enemies with the same event uncovered at once the first is announced, a third one later is not (RW 0x678F54, RW 0x672D90)")
{
	SightWorld f;
	f.show(f.unit("SightScout", 'A', 400.0f, 500.0f));
	Object *one = f.unit("SightOrc", 'B', 450.0f, 500.0f);
	Object *two = f.unit("SightOrc", 'B', 470.0f, 500.0f);
	Object *three = f.unit("SightOrc", 'B', 490.0f, 500.0f);
	f.present();
	REQUIRE(f.said.empty());
	f.show(one);
	f.show(two);
	f.present();
	REQUIRE(f.said.size() == 1u);
	CHECK(f.said[0].event == "OrcSighted");
	CHECK(f.said[0].where.x == 450.0f);
	f.show(three);
	f.present();
	CHECK(f.said.size() == 1u);
}

TEST_CASE("EvaSighting: the first sighting event is said once per object, by the relationship (RW 0x678EC8, RW 0x678EF7)")
{
	SightWorld f;
	f.show(f.unit("SightScout", 'A', 400.0f, 500.0f));
	Object *enemyInn = f.unit("SightInn", 'B', 500.0f, 500.0f);
	Object *ownInn = f.unit("SightInn", 'A', 450.0f, 500.0f);
	f.present();
	f.show(enemyInn);
	f.present();
	REQUIRE(f.said.size() == 1u);
	CHECK(f.said[0].event == "SawEnemyInn");
	f.show(ownInn);
	f.present();
	REQUIRE(f.said.size() == 2u);
	CHECK(f.said[1].event == "SawInn");
	f.hide(enemyInn);
	f.hide(ownInn);
	f.present();
	f.show(enemyInn);
	f.show(ownInn);
	f.present();
	CHECK(f.said.size() == 2u);
}

TEST_CASE("EvaSighting: the slaves of a lair are announced once as a group; after a death the respawn event replaces the first (RW 0x6709A2, RW 0x67563E)")
{
	SightWorld f;
	f.show(f.unit("SightScout", 'A', 400.0f, 500.0f));
	Object *lair = f.unit("SightLair", 'B', 500.0f, 500.0f);
	f.frames(40); // both have left the lair
	SpawnBehavior *spawn = nullptr;
	for (const std::unique_ptr<BehaviorModule> &m : lair->modules())
	{
		spawn = spawn ? spawn : dynamic_cast<SpawnBehavior *>(m.get());
	}
	REQUIRE(spawn != nullptr);
	REQUIRE(spawn->spawns().size() == 2u);
	Object *first = f.logic->findObjectByID(spawn->spawns().front());
	Object *second = f.logic->findObjectByID(spawn->spawns().back());
	REQUIRE(first != nullptr);
	REQUIRE(second != nullptr);
	f.present();
	// TheEva refuses it: the group is not marked
	f.taken = false;
	f.show(first);
	f.present();
	REQUIRE(f.said.size() == 1u);
	CHECK(f.said[0].event == "CreepSighted");
	CHECK(f.marks(first).announced == false);
	f.taken = true;
	f.show(second);
	f.present();
	CHECK(f.said.size() == 2u); // the other one in sight does not silence a slave
	for (Object *o : { lair, first, second })
	{
		CHECK(f.marks(o).announced == true);
	}
	f.hide(first);
	f.present();
	f.show(first);
	f.present();
	CHECK(f.said.size() == 2u);
	// a slave's death changes its own marks only (RW 0x699077 -> 0x67561E): the slaver's, which a replacement copies (RW 0x6713A8), stay announced
	second->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	REQUIRE(second->isEffectivelyDead());
	f.present();
	CHECK(f.marks(second).announced == false);
	CHECK(f.marks(second).announcedBefore == true);
	CHECK(f.marks(lair).announced == true);
	CHECK(f.marks(lair).announcedBefore == false);
	// a death turns "announced" into "announced before"
	EvaSightingMarks m;
	m.onDeath();
	CHECK(m.announcedBefore == false);
	m.announced = true;
	m.onDeath();
	CHECK(m.announced == false);
	CHECK(m.announcedBefore == true);
	Drawable *d = f.drawables->findByObject(first->getID());
	f.drawables->findByObject(lair->getID())->evaSighting() = m;
	d->evaSighting() = EvaSightingMarks();
	f.hide(first);
	f.present();
	f.show(first);
	f.present();
	REQUIRE(f.said.size() == 3u);
	CHECK(f.said[2].event == "CreepSightedAgain");
}

TEST_CASE("EvaSighting: a castle is announced once, whichever part is seen first (RW 0x678DEC, RW 0x6709EA)")
{
	SightWorld f;
	f.show(f.unit("SightScout", 'A', 400.0f, 500.0f));
	Object *castle = f.unit("SightCastle", 'B', 550.0f, 500.0f);
	Object *tower = f.unit("SightTower", 'B', 500.0f, 500.0f);
	Object *other = f.unit("SightTower", 'B', 500.0f, 550.0f);
	CastleBehavior *cb = dynamic_cast<CastleBehavior *>(castle->findModule("CastleBehavior"));
	REQUIRE(cb != nullptr);
	cb->registerOwnedObject(*tower);
	cb->registerOwnedObject(*other);
	f.present();
	f.show(tower);
	f.present();
	REQUIRE(f.said.size() == 1u);
	CHECK(f.said[0].event == "FortressSighted");
	CHECK(f.said[0].where.x == 500.0f);
	for (Object *o : { castle, tower, other })
	{
		CHECK(f.marks(o).castleSighted == true);
	}
	f.show(other);
	f.show(castle);
	f.present();
	CHECK(f.said.size() == 1u);
}

TEST_CASE("EvaSighting retail: an enemy soldier in the fog that a scout uncovers says GenericEnemyUnitSighted")
{
	if (!hudtest::haveWorld("eva sighting"))
	{
		return;
	}
	hudtest::Rig rig(hudtest::shared());
	GameLogic &logic = rig.game->logic();
	ShroudManager *sm = logic.shroud();
	REQUIRE(sm != nullptr);
	sm->setDisplayed(true);
	const Coord3D centre{ sm->originX() + sm->cellSize() * (float)sm->cellCountX() * 0.5f, sm->originY() + sm->cellSize() * (float)sm->cellCountY() * 0.5f, 0.0f };
	std::string err;
	Object *orc = rig.game->createObject("MordorFighter", rig.game->players().findPlayerWithName("Player_2")->getPlayerIndex(), centre, 0.0f, &err);
	REQUIRE_MESSAGE(orc != nullptr, err);
	const ObjectID orcId = orc->getID();
	rig.frame(8);
	std::vector<Said> said;
	const auto pass = [&]() {
		rig.game->drawables().updateEvaSightings(logic, rig.local, rig.game->presentedSnapshot().get(), 1100.0f,
			[&](const std::string &e, const Coord3D &voice, const Coord3D &where) {
				said.push_back({ e, voice, where });
				return true;
			});
	};
	const auto orcSaid = [&]() {
		return std::count_if(said.begin(), said.end(), [](const Said &s) { return s.event == "GenericEnemyUnitSighted"; });
	};
	const Drawable *d = rig.game->drawables().findByObject(orcId);
	REQUIRE(d != nullptr);
	REQUIRE(d->shroudLook().fullyObscured);
	pass();
	CHECK(orcSaid() == 0);
	Coord3D beside = centre; // a horde: a lone GondorFighter sees 25
	beside.x += 80.0f;
	Object *scout = rig.game->createObject("GondorFighterHorde", rig.local->getPlayerIndex(), beside, 0.0f, &err);
	REQUIRE_MESSAGE(scout != nullptr, err);
	rig.frame(4);
	REQUIRE_FALSE(d->shroudLook().fullyObscured);
	pass();
	CHECK(orcSaid() == 1);
}

TEST_CASE("EvaSighting: BFME1's own unit event is not read, and that is noted (S-7774)")
{
	for (const bool named : { true, false })
	{
		CAPTURE(named);
		logictest::LogicWorld lw(RandomAlgorithm::ZH_CarryChain, nullptr, true);
		REQUIRE_MESSAGE(lw.loadError.empty(), lw.loadError);
		const std::string err = lw.w.load(std::string("Object Bfme1Orc\n  KindOf = INFANTRY SELECTABLE\n  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n") +
				(named ? "  EvaEnemyUnitSightedEvent = OrcSighted\n" : "") + "End\n", INI_LOAD_OVERWRITE, "bfme1_orc.ini");
		REQUIRE_MESSAGE(err.empty(), err);
		ArchiveW3DFileSource source(lw.w.fx.fsys);
		WW3DAssetManager assets(source);
		DrawableManager drawables(assets, *lw.logic);
		ClientEventRecorder recorder(*lw.logic);
		lw.logic->setClientHooks(&recorder);
		while (lw.logic->getFrame() < 6u) // RW 0x678CC0
		{
			lw.logic->runLogicFrame();
		}
		Object *orc = lw.make("Bfme1Orc", lw.teamOf("Bob"));
		REQUIRE(orc != nullptr);
		drawables.applyEvents(recorder.take());
		Drawable *d = drawables.findByObject(orc->getID());
		REQUIRE(d != nullptr);
		int said = 0;
		const EvaSighting::Context ctx{ *lw.logic, drawables, lw.players.findPlayerWithName("Alice"), nullptr, 1100.0f,
			[&said](const std::string &, const Coord3D &, const Coord3D &) { ++said; return true; } };
		EvaSighting::onUncovered(ctx, *d);
		CHECK(said == 0);
		const auto &stops = lw.logic->report().stops;
		CHECK(std::count_if(stops.begin(), stops.end(), [](const std::string &l) { return l.rfind("[S-7774] BFME1", 0) == 0; }) == (named ? 1 : 0));
		lw.logic->setClientHooks(nullptr);
	}
}
