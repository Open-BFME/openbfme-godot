// OpenBFME unit tests. GPL-3.0.
// Space (VIEW_LAST_RADAR_EVENT) and TheEva's events (S-1674): the position of an event that plays joins the list the key walks (RW 0x5DD826 -> 0x5DD1F3), under
// the retail Eva.ini's MiscEvaData: 60 s kept, 2 s between presses to go on, 400 apart. SKIP loudly without the retail installs.

#include "doctest.h"

#include "HudTestUtil.h"

#include "Common/Audio/AudioAssetCache.h"
#include "Common/Audio/AudioEntryPoints.h"
#include "Common/Audio/AudioIni.h"
#include "Common/Audio/GameAudio.h"
#include "Common/Audio/SimulatedAudioDevice.h"
#include "Common/INI.h"
#include "GameClient/Eva.h"
#include "GameClient/GUI/ShellServices.h"
#include "GameClient/InGameHud.h"
#include "GameClient/Radar.h"
#include "GameLogic/Damage.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"

#include <memory>
#include <string>
#include <vector>

using namespace hudtest;

namespace
{
struct Scene
{
	Rig rig;
	RecordingShellServices services;
	INIEnvironment env;
	AudioIniState ini;
	std::unique_ptr<AudioAssetCache> cache;
	std::unique_ptr<SimulatedAudioDevice> device;
	std::unique_ptr<AudioManager> manager;
	std::unique_ptr<Eva> eva;
	std::unique_ptr<InGameHud> hud;
	double now = 0.0;

	explicit Scene(SharedWorld &s) : rig(s)
	{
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
		InGameHud::Config cfg{ *rig.game, *s.world, *s.mount->fs, services, rig.view, s.mouse, s.meta, nullptr };
		hud = std::make_unique<InGameHud>(cfg);
		std::string error;
		REQUIRE_MESSAGE(hud->boot(&error), error);
		hud->setWindowSize(1024, 768);
		rig.view.setScreen(1024, 768);
	}
	~Scene()
	{
		hud.reset();
		AudioApi::installEva(nullptr);
		AudioApi::install(nullptr);
	}
	void frames(int n)
	{
		for (int i = 0; i < n; ++i)
		{
			now += 33.0;
			device->setTime(now);
			manager->update(now);
			eva->update(now);
			hud->update(0.033);
			rig.game->advance(0.033);
		}
	}
};
} // namespace

TEST_CASE("space jump retail: a hit on our building is announced and Space goes there; a minute later it is forgotten")
{
	if (!haveWorld("space jump"))
	{
		return;
	}
	Scene s(shared());
	Player *enemy = s.rig.game->players().findPlayerWithName("Player_2");
	REQUIRE(enemy != nullptr);
	const Coord3D at = s.rig.freeSpot(1500, 1500, 250.0f);
	Object *barracks = s.rig.make("GondorBarracks", at.x, at.y);
	s.frames(60);
	Radar &radar = s.hud->radar();
	REQUIRE(radar.events().empty());
	DamageInfo d;
	d.m_input.m_sourcePlayerMask = 1u << enemy->getPlayerIndex();
	d.m_input.m_damageType = DAMAGE_SLASH;
	d.m_input.m_amount = 50.0f;
	barracks->attemptDamage(d);
	for (int i = 0; i < 120 && radar.events().empty(); ++i)
	{
		s.frames(1);
	}
	REQUIRE(radar.events().size() == 1);
	CHECK(radar.events()[0].position.x == barracks->getPosition()->x);
	CHECK(radar.events()[0].position.y == barracks->getPosition()->y);
	s.rig.lookAt({ 2600, 2600, 0 });
	radar.tryJumpToNextEvent(s.rig.view);
	CHECK(s.rig.view.position().x == barracks->getPosition()->x);
	CHECK(s.rig.view.position().y == barracks->getPosition()->y);
	// Eva.ini: MaxMillisecondsToKeepJumpToEvents = 60000: 300 logic frames
	const UnsignedInt added = radar.events()[0].frame;
	radar.updateEvaPositions(added + 300, s.eva.get());
	CHECK(radar.events().size() == 1);
	radar.updateEvaPositions(added + 301, s.eva.get());
	CHECK(radar.events().empty());
}

TEST_CASE("space jump retail: presses within two seconds walk back through the events, a later one starts from the newest; close events merge")
{
	if (!haveWorld("space jump"))
	{
		return;
	}
	Scene s(shared());
	Radar &r = s.hud->radar();
	s.frames(2);
	REQUIRE(r.events().empty());
	r.noteEvaPosition(Coord3D{ 1000.0f, 1000.0f, 0.0f });
	r.noteEvaPosition(Coord3D{ 1400.0f, 1000.0f, 0.0f }); // 400 away: not below the radius, both stay
	REQUIRE(r.events().size() == 2);
	r.noteEvaPosition(Coord3D{ 1799.0f, 1000.0f, 0.0f }); // 399 from the newest: it takes its place
	REQUIRE(r.events().size() == 2);
	CHECK(r.events()[0].position.x == 1799.0f);
	CHECK(r.events()[1].position.x == 1000.0f);
	r.setClientFrame(1000);
	r.tryJumpToNextEvent(s.rig.view);
	CHECK(r.eventCursor() == 0);
	r.setClientFrame(1060); // 2000 ms: 60 client frames
	r.tryJumpToNextEvent(s.rig.view);
	CHECK(r.eventCursor() == 1);
	CHECK(s.rig.view.position().x == 1000.0f);
	r.setClientFrame(1121);
	r.tryJumpToNextEvent(s.rig.view);
	CHECK(r.eventCursor() == 0);
	CHECK(s.rig.view.position().x == 1799.0f);
}

TEST_CASE("space jump retail: an Eva.ini without the jump rules (BFME1's) forgets nothing, and its events do not join the list")
{
	if (!haveWorld("space jump"))
	{
		return;
	}
	Scene s(shared());
	const std::string text = "MiscEvaData\n  MaxMillisecondsToKeepJumpToEvents = 0\n  MaxMillisecondsBeforeResettingLastJumpTo = 0\n  MinDistanceBetweenJumpToEvents = 0\nEnd\n";
	INI parser(s.env);
	parser.loadMemory("eva.ini", { text.begin(), text.end() }, INI_LOAD_OVERWRITE);
	REQUIRE(s.eva->rules().maxMillisecondsToKeepJumpToEventsFrames == 0u);
	Radar &r = s.hud->radar();
	s.frames(2);
	r.noteEvaPosition(Coord3D{ 1000.0f, 1000.0f, 0.0f }); // a script's ping
	Player *enemy = s.rig.game->players().findPlayerWithName("Player_2");
	REQUIRE(enemy != nullptr);
	const Coord3D at = s.rig.freeSpot(1500, 1500, 250.0f);
	Object *barracks = s.rig.make("GondorBarracks", at.x, at.y);
	s.frames(60);
	DamageInfo d;
	d.m_input.m_sourcePlayerMask = 1u << enemy->getPlayerIndex();
	d.m_input.m_damageType = DAMAGE_SLASH;
	d.m_input.m_amount = 50.0f;
	const unsigned played = s.eva->counters().played;
	barracks->attemptDamage(d);
	for (int i = 0; i < 120 && s.eva->counters().played == played; ++i)
	{
		s.frames(1);
	}
	REQUIRE(s.eva->counters().played == played + 1);
	r.updateEvaPositions(100000, s.eva.get());
	REQUIRE(r.events().size() == 1);
	CHECK(r.events()[0].position.x == 1000.0f);
}
