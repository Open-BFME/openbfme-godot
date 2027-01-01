// OpenBFME. GPL-3.0.
// Unit tests for EvaAnnounceClientCreate (RotWK RW 0x6527F1 / 0xC758E8; BFME2 0x004C999D / 0x004C9A82).

#include "doctest.h"

#include "CombatTestUtil.h"
#include "LogicTestUtil.h"
#include "Common/Player.h"
#include "GameClient/ClientEvents.h"
#include "GameClient/Drawable.h"
#include "GameClient/DrawableManager.h"
#include "GameClient/EvaAnnounceClientCreate.h"
#include "GameClient/LogicSnapshot.h"
#include "GameLogic/ContainParseHooks.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"

#include <memory>
#include <string>
#include <vector>

namespace
{
const char *kEvaAnnounceIni = R"(
Object TestEvaBeaconImmediate
  KindOf = STRUCTURE SELECTABLE
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 500
  End
  ClientUpdate = EvaAnnounceClientCreate ModuleTag_EvaCreate
    AnnouncementEventOwner = EvaOwnerCreated
    AnnouncementEventAlly = EvaAllyCreated
    AnnouncementEventEnemy = EvaEnemyCreated
    DelayBeforeAnnouncementMS = 0
    OnlyIfVisible = No
    CountAsFirstSightedAnnoucement = Yes
    UseObjectsPosition = Yes
    CreateFakeRadarEvent = Yes
  End
End

Object TestEvaDelayedVisibleOnly
  KindOf = STRUCTURE SELECTABLE
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 500
  End
  ClientUpdate = EvaAnnounceClientCreate ModuleTag_EvaCreate
    AnnouncementEventOwner = None
    AnnouncementEventAlly = EvaDelayedAlly
    AnnouncementEventEnemy = EvaDelayedEnemy
    DelayBeforeAnnouncementMS = 600
    OnlyIfVisible = Yes
    UseObjectsPosition = No
  End
End
)";

struct RecordedEva
{
	std::string name;
	bool hasPosition = false;
	Coord3D position{};
};

// the INI's Eva lookup for the synthetic world (restored at the end)
struct EvaTable
{
	std::function<int(const std::string &)> saved = TheContainParseHooks().evaEventIndex;
	EvaTable()
	{
		TheContainParseHooks().evaEventIndex = [](const std::string &n) {
			const std::vector<std::string> known = { "EvaOwnerCreated", "EvaAllyCreated", "EvaEnemyCreated", "EvaDelayedAlly", "EvaDelayedEnemy" };
			for (size_t i = 0; i < known.size(); ++i)
			{
				if (known[i] == n)
				{
					return (int)i;
				}
			}
			return -1;
		};
	}
	~EvaTable() { TheContainParseHooks().evaEventIndex = saved; }
};

EvaAnnounceClientCreate *findEvaModule(Drawable &d)
{
	for (const std::unique_ptr<DrawableModule> &m : d.clientModules())
	{
		if (auto *eva = dynamic_cast<EvaAnnounceClientCreate *>(m.get()))
		{
			return eva;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("EvaAnnounceClientCreate: parses all 8 RotWK fields and dispatches Owner/Ally/Enemy events with position")
{
	EvaTable evaTable;
	combattest::CombatWorld world("");
	EvaAnnounceClientCreate::registerClass(world.w.modules);
	REQUIRE(world.w.load(kEvaAnnounceIni, INI_LOAD_OVERWRITE, "eva_announce.ini").empty());

	ArchiveW3DFileSource source(world.w.fx.fsys);
	WW3DAssetManager assets(source);
	DrawableManager drawables(assets, *world.logic);
	ClientEventRecorder recorder(*world.logic);
	world.logic->setClientHooks(&recorder);

	Object *objA = world.unit("TestEvaBeaconImmediate", 'A', 120.0f, 140.0f);
	Object *objB = world.unit("TestEvaBeaconImmediate", 'B', 220.0f, 240.0f);
	REQUIRE(objA != nullptr);
	REQUIRE(objB != nullptr);

	drawables.applyEvents(recorder.take());
	Drawable *drawA = drawables.findByObject(objA->getID());
	Drawable *drawB = drawables.findByObject(objB->getID());
	REQUIRE(drawA != nullptr);
	REQUIRE(drawB != nullptr);

	EvaAnnounceClientCreate *modA = findEvaModule(*drawA);
	EvaAnnounceClientCreate *modB = findEvaModule(*drawB);
	REQUIRE(modA != nullptr);
	REQUIRE(modB != nullptr);

	CHECK(modA->data()->m_announcementEventOwner == "EvaOwnerCreated");
	CHECK(modA->data()->m_announcementEventAlly == "EvaAllyCreated");
	CHECK(modA->data()->m_announcementEventEnemy == "EvaEnemyCreated");
	CHECK(modA->data()->m_delayBeforeAnnouncementFrames == 0u);
	CHECK(modA->data()->m_onlyIfVisible == false);
	CHECK(modA->data()->m_countAsFirstSightedAnnouncement == true);
	CHECK(modA->data()->m_useObjectsPosition == true);
	CHECK(modA->data()->m_createFakeRadarEvent == true);

	std::vector<RecordedEva> events;
	auto sink = [&](const std::string &name, const Coord3D *pos) {
		RecordedEva e;
		e.name = name;
		if (pos)
		{
			e.hasPosition = true;
			e.position = *pos;
		}
		events.push_back(e);
	};

	Player *alice = world.playerOf('A');
	REQUIRE(alice != nullptr);

	// the announcement waits for frame 7 (RW 0x8CDEF9)
	drawables.updateEvaAnnouncements(*world.logic, alice, nullptr, sink);
	while (world.logic->getFrame() < 6u)
	{
		world.logic->runLogicFrame();
		drawables.updateEvaAnnouncements(*world.logic, alice, nullptr, sink);
	}
	REQUIRE(world.logic->getFrame() == 6u);
	CHECK(events.empty());
	world.logic->runLogicFrame();
	drawables.updateEvaAnnouncements(*world.logic, alice, nullptr, sink);

	REQUIRE(events.size() == 2u);
	CHECK(events[0].name == "EvaOwnerCreated");
	CHECK(events[0].hasPosition == true);
	CHECK(events[0].position.x == 120.0f);
	CHECK(events[0].position.y == 140.0f);
	CHECK(modA->hasFired() == true);
	CHECK(modA->isPending() == false);
	CHECK(modA->markedFirstSighted() == true);

	CHECK(events[1].name == "EvaEnemyCreated");
	CHECK(events[1].hasPosition == true);
	CHECK(events[1].position.x == 220.0f);
	CHECK(events[1].position.y == 240.0f);
	CHECK(modB->hasFired() == true);

	// Subsequent ticks do not re-fire.
	drawables.updateEvaAnnouncements(*world.logic, alice, nullptr, sink);
	CHECK(events.size() == 2u);

	// the first sighting mark has no reader yet: noted once
	int stopLines = 0;
	for (const std::string &line : world.logic->report().stops)
	{
		if (line.rfind("[S-7774]", 0) == 0)
		{
			++stopLines;
		}
	}
	CHECK(stopLines == 1);

	// a later one without a delay waits 2 frames (RW 0x8CDEDF); its team's own relation to the local player does not count (RW 0x6ACEAF)
	alice->setTeamRelationship(world.teamB(), ALLIES);
	REQUIRE(alice->getRelationship(world.teamB()) == ALLIES);
	REQUIRE(world.unit("TestEvaBeaconImmediate", 'B', 320.0f, 340.0f) != nullptr);
	drawables.applyEvents(recorder.take());
	drawables.updateEvaAnnouncements(*world.logic, alice, nullptr, sink);
	world.logic->runLogicFrame();
	drawables.updateEvaAnnouncements(*world.logic, alice, nullptr, sink);
	CHECK(events.size() == 2u);
	world.logic->runLogicFrame();
	drawables.updateEvaAnnouncements(*world.logic, alice, nullptr, sink);
	REQUIRE(events.size() == 3u);
	CHECK(events[2].name == "EvaEnemyCreated");
	world.logic->setClientHooks(nullptr);
}

TEST_CASE("EvaAnnounceClientCreate: honors DelayBeforeAnnouncementMS, OnlyIfVisible, None, and UseObjectsPosition=No")
{
	EvaTable evaTable;
	combattest::CombatWorld world("");
	EvaAnnounceClientCreate::registerClass(world.w.modules);
	REQUIRE(world.w.load(kEvaAnnounceIni, INI_LOAD_OVERWRITE, "eva_announce.ini").empty());

	ArchiveW3DFileSource source(world.w.fx.fsys);
	WW3DAssetManager assets(source);
	DrawableManager drawables(assets, *world.logic);
	ClientEventRecorder recorder(*world.logic);
	world.logic->setClientHooks(&recorder);

	while (world.logic->getFrame() < 7u) // past the first frame an announcement may be made in
	{
		world.logic->runLogicFrame();
	}
	// DelayBeforeAnnouncementMS = 600 -> ceil(600 * 0.005) = 3 logic frames.
	Object *enemyVisible = world.unit("TestEvaDelayedVisibleOnly", 'B', 150.0f, 150.0f);
	Object *enemyHidden = world.unit("TestEvaDelayedVisibleOnly", 'B', 180.0f, 180.0f);
	Object *ownerNone = world.unit("TestEvaDelayedVisibleOnly", 'A', 100.0f, 100.0f);
	REQUIRE(enemyVisible != nullptr);
	REQUIRE(enemyHidden != nullptr);
	REQUIRE(ownerNone != nullptr);

	drawables.applyEvents(recorder.take());
	Drawable *drawVisible = drawables.findByObject(enemyVisible->getID());
	Drawable *drawHidden = drawables.findByObject(enemyHidden->getID());
	Drawable *drawOwner = drawables.findByObject(ownerNone->getID());
	REQUIRE(drawVisible != nullptr);
	REQUIRE(drawHidden != nullptr);
	REQUIRE(drawOwner != nullptr);
	drawHidden->setClientHidden(true);

	EvaAnnounceClientCreate *modVisible = findEvaModule(*drawVisible);
	REQUIRE(modVisible != nullptr);
	CHECK(modVisible->data()->m_announcementEventOwner.empty());
	CHECK(modVisible->data()->m_delayBeforeAnnouncementFrames == 3u);
	CHECK(modVisible->data()->m_onlyIfVisible == true);
	CHECK(modVisible->data()->m_useObjectsPosition == false);

	std::vector<RecordedEva> events;
	auto sink = [&](const std::string &name, const Coord3D *pos) {
		RecordedEva e;
		e.name = name;
		e.hasPosition = (pos != nullptr);
		if (pos)
		{
			e.position = *pos;
		}
		events.push_back(e);
	};

	Player *alice = world.playerOf('A');
	REQUIRE(alice != nullptr);

	// First tick schedules announcement at startFrame + 3.
	drawables.updateEvaAnnouncements(*world.logic, alice, nullptr, sink);
	CHECK(events.empty());

	world.logic->runLogicFrame();
	drawables.updateEvaAnnouncements(*world.logic, alice, nullptr, sink);
	CHECK(events.empty());

	world.logic->runLogicFrame();
	drawables.updateEvaAnnouncements(*world.logic, alice, nullptr, sink);
	CHECK(events.empty());

	// Frame +3: enemyVisible fires with nullptr position; enemyHidden suppressed by OnlyIfVisible; ownerNone is "None".
	world.logic->runLogicFrame();
	drawables.updateEvaAnnouncements(*world.logic, alice, nullptr, sink);
	REQUIRE(events.size() == 1u);
	CHECK(events[0].name == "EvaDelayedEnemy");
	CHECK(events[0].hasPosition == false);
	world.logic->setClientHooks(nullptr);
}

TEST_CASE("EvaAnnounceClientCreate: OnlyIfVisible follows the displayed shroud: an object it hides is not announced, and is when no shroud is drawn")
{
	for (const bool displayed : { true, false })
	{
		CAPTURE(displayed);
		EvaTable evaTable;
		combattest::CombatWorld world("");
		EvaAnnounceClientCreate::registerClass(world.w.modules);
		REQUIRE(world.w.load(kEvaAnnounceIni, INI_LOAD_OVERWRITE, "eva_announce.ini").empty());
		ArchiveW3DFileSource source(world.w.fx.fsys);
		WW3DAssetManager assets(source);
		DrawableManager drawables(assets, *world.logic);
		ClientEventRecorder recorder(*world.logic);
		world.logic->setClientHooks(&recorder);
		while (world.logic->getFrame() < 7u)
		{
			world.logic->runLogicFrame();
		}
		Object *enemy = world.unit("TestEvaDelayedVisibleOnly", 'B', 150.0f, 150.0f);
		REQUIRE(enemy != nullptr);
		drawables.applyEvents(recorder.take());

		auto shroud = std::make_shared<ShroudView>();
		shroud->displayed = displayed;
		LogicSnapshot presented;
		presented.shroud = shroud;
		presented.objects.resize(1);
		presented.objects[0].id = enemy->getID();
		presented.objects[0].shroudedForLocal = true;
		presented.idToIndex.assign((size_t)enemy->getID() + 1, -1);
		presented.idToIndex[(size_t)enemy->getID()] = 0;
		REQUIRE(presented.find(enemy->getID()) == &presented.objects[0]);

		std::vector<std::string> events;
		for (int i = 0; i < 4; ++i) // DelayBeforeAnnouncementMS: 3 frames after the first update
		{
			drawables.updateEvaAnnouncements(*world.logic, world.playerOf('A'), &presented, [&](const std::string &name, const Coord3D *) { events.push_back(name); });
			world.logic->runLogicFrame();
		}
		CHECK(events == (displayed ? std::vector<std::string>{} : std::vector<std::string>{ "EvaDelayedEnemy" }));
		world.logic->setClientHooks(nullptr);
	}
}

TEST_CASE("EvaAnnounceClientCreate: an Eva event name TheEva does not know fails the load (RW 0x5DE588)")
{
	EvaTable evaTable;
	combattest::CombatWorld world("");
	EvaAnnounceClientCreate::registerClass(world.w.modules);
	const std::string err = world.w.load("Object TestEvaMisspelled\n  KindOf = STRUCTURE\n  ClientUpdate = EvaAnnounceClientCreate ModuleTag_EvaCreate\n"
										 "    AnnouncementEventOwner = EvaOwnerCreatedd\n  End\nEnd\n",
		INI_LOAD_OVERWRITE, "eva_announce.ini");
	CHECK_MESSAGE(err.find("Expected a recognized Eva event name or 'None'; got 'EvaOwnerCreatedd'") != std::string::npos, err);
}

TEST_CASE("EvaAnnounceClientCreate: a loaded save does not announce its objects again (RW 0x8CDDD7); an object made after the load is announced")
{
	EvaTable evaTable;
	combattest::CombatWorld world("");
	EvaAnnounceClientCreate::registerClass(world.w.modules);
	REQUIRE(world.w.load(kEvaAnnounceIni, INI_LOAD_OVERWRITE, "eva_announce.ini").empty());
	ArchiveW3DFileSource source(world.w.fx.fsys);
	WW3DAssetManager assets(source);
	DrawableManager drawables(assets, *world.logic);
	ClientEventRecorder recorder(*world.logic);
	world.logic->setClientHooks(&recorder);
	std::vector<std::string> events;
	auto frames = [&]() {
		for (int i = 0; i < 10; ++i)
		{
			drawables.applyEvents(recorder.take());
			drawables.updateEvaAnnouncements(*world.logic, world.playerOf('A'), nullptr, [&](const std::string &name, const Coord3D *) { events.push_back(name); });
			world.logic->runLogicFrame();
		}
	};
	auto notes = [&]() {
		int n = 0;
		for (const std::string &line : world.logic->report().stops)
		{
			n += line.rfind("[S-7780]", 0) == 0 ? 1 : 0;
		}
		return n;
	};
	Object *made = world.unit("TestEvaBeaconImmediate", 'A', 120.0f, 140.0f);
	REQUIRE(made != nullptr);
	const ObjectID id = made->getID();
	frames();
	CHECK(events == std::vector<std::string>{ "EvaOwnerCreated" });
	CHECK(notes() == 0);

	std::vector<std::uint8_t> bytes;
	std::string error;
	REQUIRE_MESSAGE(world.logic->saveSnapshot(bytes, &error), error);
	REQUIRE_MESSAGE(world.logic->loadSnapshot(bytes, &error), error);
	frames();
	REQUIRE(world.logic->findObjectByID(id) != nullptr);
	REQUIRE(drawables.findByObject(id) != nullptr);
	CHECK(events == std::vector<std::string>{ "EvaOwnerCreated" });
	CHECK(notes() == 1);

	REQUIRE(world.unit("TestEvaBeaconImmediate", 'B', 220.0f, 240.0f) != nullptr);
	frames();
	CHECK(events == std::vector<std::string>{ "EvaOwnerCreated", "EvaEnemyCreated" });
	world.logic->setClientHooks(nullptr);
}
