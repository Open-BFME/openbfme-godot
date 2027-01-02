// OpenBFME unit tests. GPL-3.0.
// A hidden object is revealed (S-2452; RW 0x81ACD7 for the InvisibilityManager, RW 0x7767A9's tail for StealthUpdate): who gets which radar event, message,
// sound and Eva line, on a running retail game with the HUD and TheEva. NeutralGollum is the retail object with the Eva events (GollumSeen). SKIP loudly
// without the retail installs.

#include "doctest.h"

#include "HudTestUtil.h"
#include "LogicTestUtil.h"

#include "Common/Audio/AudioAssetCache.h"
#include "Common/Audio/AudioEntryPoints.h"
#include "Common/Audio/AudioIni.h"
#include "Common/Audio/GameAudio.h"
#include "Common/Audio/SimulatedAudioDevice.h"
#include "Common/INI.h"
#include "GameClient/Drawable.h"
#include "GameClient/DrawableManager.h"
#include "GameClient/Eva.h"
#include "GameClient/GUI/ShellServices.h"
#include "GameClient/InGameHud.h"
#include "GameClient/InGameUI.h"
#include "GameClient/Radar.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/System/InvisibilityManager.h"
#include "GameLogic/System/ShroudManager.h"
#include "GameLogic/System/StealthRevealNotice.h"

#include <algorithm>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

using namespace hudtest;

namespace
{
using Labels = std::vector<std::string>;

struct Scene
{
	Rig rig;
	RecordingShellServices services;
	std::unique_ptr<InGameHud> hud;
	INIEnvironment env;
	AudioIniState ini;
	std::unique_ptr<AudioAssetCache> cache;
	std::unique_ptr<SimulatedAudioDevice> device;
	std::unique_ptr<AudioManager> manager;
	std::unique_ptr<Eva> eva;
	Player *enemy = nullptr;
	Coord3D at;
	double now = 0.0;

	explicit Scene(SharedWorld &s) : rig(s)
	{
		InGameHud::Config cfg{ *rig.game, *s.world, *s.mount->fs, services, rig.view, s.mouse, s.meta, nullptr };
		hud = std::make_unique<InGameHud>(cfg);
		std::string error;
		REQUIRE_MESSAGE(hud->boot(&error), error);
		hud->setWindowSize(1024, 768);
		rig.view.setScreen(1024, 768);
		hud->radar().setPicture(40, 500, 200, 200);
		env.fileSystem = s.mount->fs.get();
		ini.registerBlocks(env.blocks);
		INI parser(env);
		ini.loadAll(parser);
		ini.loadEva(parser);
		cache = std::make_unique<AudioAssetCache>(s.mount->fs.get(), 16u * 1024u * 1024u);
		device = std::make_unique<SimulatedAudioDevice>(cache.get());
		manager = std::make_unique<AudioManager>(ini, *cache, *device, RandomAlgorithm::RotWK_GameDat_LCG, 1u);
		AudioApi::install(manager.get());
		eva = std::make_unique<Eva>(ini, *manager);
		eva->setLocalSide(rig.local->getSide());
		eva->setLocalPlayerIndex(rig.index());
		AudioApi::installEva(eva.get());
		enemy = rig.game->players().findPlayerWithName("Player_2");
		REQUIRE(enemy != nullptr);
		at = rig.freeSpot(1500, 1500, 250.0f);
		rig.logic().shroud()->setDisplayed(true); // as a game started from a game setup shows it (RW 0x62F91A)
	}
	~Scene()
	{
		AudioApi::installEva(nullptr);
		AudioApi::install(nullptr);
		hud.reset();
	}
	void frames(int n)
	{
		for (int i = 0; i < n; ++i)
		{
			hud->update(0.033);
			rig.game->advance(0.033);
		}
	}
	// NeutralGollum of `owner`, hidden (his InvisibilityUpdate's CAMOUFLAGE), and nothing said or shown so far
	Object *hiddenGollum(Player *owner)
	{
		Object *g = rig.make("NeutralGollum", at.x, at.y, owner);
		for (int i = 0; i < 200 && InvisibilityManager::invisibilityType(*g) != InvisibilityNugget::CAMOUFLAGE; ++i)
		{
			frames(1);
		}
		REQUIRE(InvisibilityManager::invisibilityType(*g) == InvisibilityNugget::CAMOUFLAGE);
		frames(10);
		clear();
		return g;
	}
	void clear()
	{
		eva->reset();
		messages();
		sounds();
		for (int i = 0; i < Radar::kMaxEvents; ++i)
		{
			seen[i] = hud->radar().radarEvent(i).createFrame;
		}
	}
	// until the logic has recorded a reveal, then until the HUD has read it
	void untilRevealed(size_t notices = 1)
	{
		for (int i = 0; i < 300 && rig.logic().stealthRevealNotices().size() < notices; ++i)
		{
			frames(1);
		}
		REQUIRE(rig.logic().stealthRevealNotices().size() == notices);
		frames(2);
	}
	std::vector<const Radar::RadarEventRecord *> events(int type)
	{
		std::vector<const Radar::RadarEventRecord *> out;
		for (int i = 0; i < Radar::kMaxEvents; ++i)
		{
			const Radar::RadarEventRecord &e = hud->radar().radarEvent(i);
			if (e.active && e.type == type && e.createFrame != seen[i])
			{
				out.push_back(&e);
			}
		}
		return out;
	}
	static Labels only(const Labels &all, const char *part)
	{
		Labels out;
		std::copy_if(all.begin(), all.end(), std::back_inserter(out), [&](const std::string &s) { return s.find(part) != std::string::npos; });
		return out;
	}
	Labels messages() { return only(hud->input().ui().takeMessages(), "MESSAGE:Stealth"); }
	Labels sounds() { return only(hud->input().ui().takeMiscSounds(), "Stealth"); }
	// where TheEva said GollumSeen; false: not at all
	bool said(Coord3D &where)
	{
		for (int i = 0; i < 40; ++i)
		{
			now += 50.0;
			device->setTime(now);
			manager->update(now);
			eva->update(now);
		}
		return eva->lastPlayedPosition(eva->findEvent("GollumSeen"), &where);
	}
	unsigned seen[Radar::kMaxEvents] = {};
};

void checkAt(const Coord3D &a, const Coord3D &b)
{
	CHECK(a.x == b.x);
	CHECK(a.y == b.y);
}

// a unit for the cases without the game's data
void loadSpy(logictest::LogicWorld &w)
{
	const std::string err = w.w.load("Object Spy\n  KindOf = SELECTABLE INFANTRY\nEnd\n", INI_LOAD_OVERWRITE, "spy.ini");
	REQUIRE_MESSAGE(err.empty(), err);
}
} // namespace

TEST_CASE("stealth reveal retail: our soldier finds the enemy's Gollum: radar event 8 at him, the message, the sound, and Eva heard from the soldier")
{
	if (!haveWorld("stealth reveal"))
	{
		return;
	}
	Scene s(shared());
	Object *gollum = s.hiddenGollum(s.enemy);
	REQUIRE(s.rig.logic().stealthRevealNotices().empty());
	Object *soldier = s.rig.make("GondorFighter", s.at.x + 60.0f, s.at.y); // inside his DetectionRange of 120
	s.untilRevealed();
	const StealthRevealNotice &n = s.rig.logic().stealthRevealNotices().back();
	CHECK(n.mode == 2);
	CHECK(n.viewer(s.rig.index()) == StealthRevealNotice::OTHER);
	CHECK(n.object == gollum->getID());
	CHECK(n.evaEvent(s.rig.index()) == "GollumSeen");
	REQUIRE(n.hasDetector);
	checkAt(n.detectorPosition, *soldier->getPosition());
	REQUIRE(s.events(Radar::RADAR_EVENT_STEALTH_DISCOVERED).size() == 1);
	checkAt(s.events(Radar::RADAR_EVENT_STEALTH_DISCOVERED)[0]->worldLoc, n.position);
	CHECK(s.events(Radar::RADAR_EVENT_STEALTH_NEUTRALIZED).empty());
	CHECK(s.messages() == Labels{ "MESSAGE:StealthDiscovered" });
	CHECK(s.sounds() == Labels{ "StealthDiscoveredSound" });
	Coord3D where;
	REQUIRE(s.said(where));
	checkAt(where, n.detectorPosition);
}

TEST_CASE("stealth reveal retail: the enemy finds our Gollum: event 9 and StealthNeutralized; an ally's: the sound and Eva alone")
{
	if (!haveWorld("stealth reveal"))
	{
		return;
	}
	Scene s(shared());
	Coord3D where;
	SUBCASE("ours")
	{
		Object *gollum = s.hiddenGollum(s.rig.local);
		s.rig.make("MordorFighter", s.at.x + 60.0f, s.at.y, s.enemy);
		s.untilRevealed();
		const StealthRevealNotice &n = s.rig.logic().stealthRevealNotices().back();
		CHECK(n.viewer(s.rig.index()) == StealthRevealNotice::OWNER);
		CHECK(n.object == gollum->getID());
		REQUIRE(s.events(Radar::RADAR_EVENT_STEALTH_NEUTRALIZED).size() == 1);
		CHECK(s.events(Radar::RADAR_EVENT_STEALTH_DISCOVERED).empty());
		CHECK(s.messages() == Labels{ "MESSAGE:StealthNeutralized" });
		CHECK(s.sounds() == Labels{ "StealthNeutralizedSound" });
		REQUIRE(s.said(where));
		checkAt(where, n.position);
	}
	SUBCASE("an ally's")
	{
		Object *gollum = s.hiddenGollum(s.enemy);
		s.rig.local->setPlayerRelationship(s.enemy, ALLIES);
		REQUIRE(s.rig.logic().invisibility().markDetected(gollum, gollum, 100, 2));
		s.untilRevealed();
		const StealthRevealNotice &n = s.rig.logic().stealthRevealNotices().back();
		CHECK(n.viewer(s.rig.index()) == StealthRevealNotice::ALLY);
		CHECK(s.events(Radar::RADAR_EVENT_STEALTH_NEUTRALIZED).empty());
		CHECK(s.events(Radar::RADAR_EVENT_STEALTH_DISCOVERED).empty());
		CHECK(s.messages().empty());
		CHECK(s.sounds() == Labels{ "StealthDiscoveredSound" });
		REQUIRE(s.said(where));
		checkAt(where, n.position);
	}
}

TEST_CASE("stealth reveal retail: an object that shows itself (mode 1) is a radar event for the others only; in the shroud, or with mode 0, nothing")
{
	if (!haveWorld("stealth reveal"))
	{
		return;
	}
	Scene s(shared());
	Coord3D where;
	int expectedEvents = 0;
	SUBCASE("the enemy's, in our sight")
	{
		s.rig.make("GondorGandalf", s.at.x + 200.0f, s.at.y); // his 500 clears the place from outside the DetectionRange (a soldier clears 25)
		Object *gollum = s.hiddenGollum(s.enemy);
		REQUIRE(s.rig.logic().invisibility().markDetected(gollum, nullptr, 100, 1));
		s.untilRevealed();
		REQUIRE_FALSE(s.rig.game->drawables().findByObject(gollum->getID())->shroudLook().fullyObscured);
		expectedEvents = 1;
	}
	SUBCASE("the enemy's, in the shroud, found by its enemy")
	{
		Object *gollum = s.hiddenGollum(s.enemy);
		REQUIRE(s.rig.game->drawables().findByObject(gollum->getID())->shroudLook().fullyObscured);
		REQUIRE(s.rig.logic().invisibility().markDetected(gollum, gollum, 100, 2));
		s.untilRevealed();
	}
	SUBCASE("ours")
	{
		Object *gollum = s.hiddenGollum(s.rig.local);
		REQUIRE(s.rig.logic().invisibility().markDetected(gollum, nullptr, 100, 1));
		s.untilRevealed();
	}
	SUBCASE("mode 0")
	{
		Object *gollum = s.hiddenGollum(s.rig.local);
		REQUIRE(s.rig.logic().invisibility().markDetected(gollum, gollum, 100, 0));
		s.untilRevealed(0);
	}
	CHECK((int)s.events(Radar::RADAR_EVENT_STEALTH_DISCOVERED).size() == expectedEvents);
	CHECK(s.events(Radar::RADAR_EVENT_STEALTH_NEUTRALIZED).empty());
	CHECK(s.messages().empty());
	CHECK(s.sounds().empty());
	CHECK_FALSE(s.said(where));
}

TEST_CASE("stealth reveal: the notices are the client's: outside the state hash, the last 64, gone with a reset")
{
	if (!haveWorld("stealth reveal"))
	{
		return;
	}
	Rig rig(shared());
	GameLogic &logic = rig.logic();
	const std::uint32_t before = logic.computeStateHash();
	Object *o = rig.logic().getFirstObject();
	REQUIRE(o != nullptr);
	for (int i = 0; i < 65; ++i)
	{
		StealthReveal::note(logic, *o, nullptr, 1, { "a", "None", "None" });
	}
	CHECK(logic.computeStateHash() == before);
	REQUIRE(logic.stealthRevealNotices().size() == 64);
	CHECK(logic.stealthRevealNotices().front().seq == 2);
	CHECK(logic.stealthRevealNotices().back().seq == 65);
}

TEST_CASE("stealth reveal: the logic records the same notice whoever plays on this machine; every player finds its own view in it")
{
	logictest::LogicWorld w;
	loadSpy(w);
	Player *alice = w.players.findPlayerWithName("Alice"), *bob = w.players.findPlayerWithName("Bob");
	REQUIRE(alice != nullptr);
	REQUIRE(bob != nullptr);
	Object *spy = w.make("Spy", alice->getDefaultTeam());
	REQUIRE(spy != nullptr);
	for (Player *local : { alice, bob })
	{
		w.players.setLocalPlayer(local);
		StealthReveal::note(*w.logic, *spy, nullptr, 2, { "Seen", "None", "Lost" });
		REQUIRE_FALSE(w.logic->stealthRevealNotices().empty());
		const StealthRevealNotice &n = w.logic->stealthRevealNotices().back();
		CHECK(n.ownerIndex == alice->getPlayerIndex());
		CHECK(n.viewer(alice->getPlayerIndex()) == StealthRevealNotice::OWNER);
		CHECK(n.evaEvent(alice->getPlayerIndex()) == "Lost");
		CHECK(n.viewer(bob->getPlayerIndex()) == StealthRevealNotice::OTHER);
		CHECK(n.evaEvent(bob->getPlayerIndex()) == "Seen");
	}
	REQUIRE(w.logic->stealthRevealNotices().size() == 2);
	bob->setPlayerRelationship(alice, ALLIES);
	StealthReveal::note(*w.logic, *spy, nullptr, 2, { "Seen", "None", "Lost" });
	const StealthRevealNotice &n = w.logic->stealthRevealNotices().back();
	CHECK(n.viewer(bob->getPlayerIndex()) == StealthRevealNotice::ALLY);
	CHECK(n.evaEvent(bob->getPlayerIndex()) == ""); // "None" is no event
}

TEST_CASE("stealth reveal: BFME1's data records none (its engine was not read for a notification, S-2452)")
{
	logictest::LogicWorld w(RandomAlgorithm::ZH_CarryChain, nullptr, true);
	loadSpy(w);
	Object *spy = w.make("Spy", w.players.findPlayerWithName("Alice")->getDefaultTeam());
	REQUIRE(spy != nullptr);
	REQUIRE(spy->getTemplate()->bfme1Data());
	StealthReveal::note(*w.logic, *spy, nullptr, 2, { "Seen", "None", "Lost" });
	CHECK(w.logic->stealthRevealNotices().empty());
}
