// OpenBFME unit tests. GPL-3.0.
// ModelConditionAudioLoopClientBehavior (#640): the ModelCondition line (RW 0x8D07CF / BFME2 0x8CC371), the first passing entry (RW 0x8D02D9), and the
// sound that starts, stays and stops with the drawable's model conditions (RW 0x8D0425 / 0x8D03F8).

#include "doctest.h"

#include "HudTestUtil.h"
#include "IniTestUtil.h"
#include "LogicTestUtil.h"

#include "Common/Audio/AudioAssetCache.h"
#include "Common/Audio/AudioIni.h"
#include "Common/Audio/GameAudio.h"
#include "Common/Audio/SimulatedAudioDevice.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameClient/ClientEvents.h"
#include "GameClient/DrawableManager.h"
#include "GameClient/LiveGameAudio.h"
#include "GameClient/ModelConditionAudioLoopClientBehavior.h"
#include "GameLogic/ContainParseHooks.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace
{
typedef ModelConditionAudioLoopClientBehavior Loop;
typedef ModelConditionAudioLoopClientBehaviorModuleData LoopData;

const char kAudio[] =
	"AudioSettings\n  AudioRoot = Data\\Audio\n  SoundsFolder = Sounds\n  MusicFolder = Tracks\n  StreamingFolder = Speech\n  AmbientStreamFolder = AmbientStreams\n  SoundsExtension = wav\n"
	"  SampleCount2D = 4\n  SampleCount3D = 8\n  StreamCount = 3\n  MinSampleVolume = 2%\n  GlobalMinRange = 5000\n  GlobalMaxRange = 5000000\n  TimeToFadeAudio = 300\n"
	"  AmbientStreamHysteresisVolume = 10\n  DefaultSoundVolume = 100%\n  DefaultVoiceVolume = 100%\n  DefaultMusicVolume = 100%\n  DefaultAmbientVolume = 100%\n  DefaultMovieVolume = 100%\nEnd\n"
	"AudioEvent DefaultSoundEffect\n  Volume = 100\n  Priority = high\n  Limit = 4\n  MinRange = 160\n  MaxRange = 640\n  PitchShift = 0 0\n  PlayPercent = 100\n  Type = ui everyone\n  Type = +DEFAULT\nEnd\n"
	"MusicTrack DefaultMusicTrack\n  Filename = NoFilename\n  Volume = 100\n  Type = DEFAULT\n  SubmixSlider = music\nEnd\n"
	"DialogEvent DefaultDialog\n  Volume = 100\n  Type = ui everyone\n  Type = +DEFAULT\nEnd\n"
	"AmbientStream DefaultAmbientStream\n  Filename = NoFilename\n  Volume = 100\n  Type = DEFAULT\n  MinRange = 100\n  MaxRange = 1000\n  SubmixSlider = ambient\nEnd\n"
	"AudioEvent LoopA\n  Sounds = a\n  Control = loop\n  Type = ui everyone\nEnd\n"
	"AudioEvent LoopB\n  Sounds = a\n  Control = loop\n  Type = ui everyone\nEnd\n";

std::string wavBytes(double ms)
{
	const std::uint32_t rate = 22050, frames = (std::uint32_t)(ms * rate / 1000.0);
	std::string out;
	auto u32 = [&](std::uint32_t v) {
		for (int i = 0; i < 4; ++i)
		{
			out.push_back((char)(std::uint8_t)(v >> (8 * i)));
		}
	};
	auto u16 = [&](std::uint16_t v) {
		out.push_back((char)(std::uint8_t)v);
		out.push_back((char)(std::uint8_t)(v >> 8));
	};
	out += "RIFF";
	u32(36 + frames * 2);
	out += "WAVEfmt ";
	u32(16);
	u16(1);
	u16(1);
	u32(rate);
	u32(rate * 2);
	u16(2);
	u16(16);
	out += "data";
	u32(frames * 2);
	out.append(frames * 2, '\0');
	return out;
}

struct Audio
{
	initest::Fixture fx;
	AudioIniState ini;
	std::unique_ptr<AudioAssetCache> cache;
	std::unique_ptr<SimulatedAudioDevice> device;
	std::unique_ptr<AudioManager> mgr;
	double now = 0.0;
	Audio()
	{
		fx.mount({ { "data\\audio\\sounds\\a.wav", wavBytes(500.0) } });
		ini.registerBlocks(fx.env.blocks);
		const std::string err = initest::loadError(fx.env, "audio.ini", kAudio);
		REQUIRE_MESSAGE(err.empty(), err);
		cache = std::make_unique<AudioAssetCache>(&fx.fsys, 1u << 20);
		device = std::make_unique<SimulatedAudioDevice>(cache.get());
		mgr = std::make_unique<AudioManager>(ini, *cache, *device, RandomAlgorithm::ZH_CarryChain, 7);
		mgr->playSoundForPlayer("LoopA", 0); // the first handle is 5, which removeAudioEvent takes for AHSV_StopTheMusicFade (S-240)
		mgr->enableEventLog(true);
	}
	// the manager works off its queued plays and stops, then: the sound is audible
	bool playing(std::uint32_t handle)
	{
		mgr->update(now += 33.0);
		return mgr->isCurrentlyPlaying(handle);
	}
	std::vector<std::string> added()
	{
		std::vector<std::string> out;
		for (const AudioLogEntry &e : mgr->takeEventLog())
		{
			if (!e.play) // the requests, not the starts
			{
				out.push_back(e.event);
			}
		}
		return out;
	}
};

// TheAudio's event table of the parse
struct EventTable
{
	std::function<bool(const std::string &)> saved = TheContainParseHooks().audioEventExists;
	EventTable()
	{
		TheContainParseHooks().audioEventExists = [](const std::string &n) { return n == "LoopA" || n == "LoopB"; };
	}
	~EventTable() { TheContainParseHooks().audioEventExists = saved; }
};

// LogicWorld binds no module class
struct LoopWorld : logictest::LogicWorld
{
	LoopWorld() { Loop::registerClass(w.modules); }
};

std::string loadLoop(logictest::LogicWorld &f, const std::string &name, const std::string &lines)
{
	return f.w.load("Object " + name + "\n  ClientBehavior = ModelConditionAudioLoopClientBehavior ModuleTag_Loop\n" + lines + "  End\nEnd\n", INI_LOAD_OVERWRITE, name + ".ini");
}

const LoopData *loopData(const ThingTemplate &tt)
{
	for (const ThingTemplate::Nugget &n : tt.clientBehaviorModules().nuggets())
	{
		if (const LoopData *d = dynamic_cast<const LoopData *>(n.data.get()))
		{
			return d;
		}
	}
	return nullptr;
}

Loop *loopOf(const Drawable *d)
{
	for (const auto &m : d->clientModules())
	{
		if (Loop *l = dynamic_cast<Loop *>(m.get()))
		{
			return l;
		}
	}
	return nullptr;
}

ModelConditionFlags flagsOf(const std::vector<const char *> &names)
{
	ModelConditionFlags f;
	for (const char *n : names)
	{
		f.set(ModelCondition::indexOf(n));
	}
	return f;
}

const char kLines[] =
	"    ModelCondition = REQUIRED:MOVING ATTACKING Excluded:DYING Sound:LoopB\n"
	"    ModelCondition = Required:MOVING Excluded:DYING Sound:LoopA\n"
	"    ModelCondition = Required:RUBBLE\n"
	"    ModelCondition = Sound:LoopA Excluded:MOVING ATTACKING DYING\n";

struct Scene
{
	EventTable table;
	LoopWorld lw;
	std::unique_ptr<ArchiveW3DFileSource> source;
	std::unique_ptr<WW3DAssetManager> assets;
	std::unique_ptr<DrawableManager> dm;
	std::unique_ptr<ClientEventRecorder> rec;
	explicit Scene(const std::string &lines)
	{
		REQUIRE(lw.loadError.empty());
		const std::string err = loadLoop(lw, "Looper", lines);
		REQUIRE_MESSAGE(err.empty(), err);
		source = std::make_unique<ArchiveW3DFileSource>(lw.w.fx.fsys);
		assets = std::make_unique<WW3DAssetManager>(*source);
		dm = std::make_unique<DrawableManager>(*assets, *lw.logic);
		rec = std::make_unique<ClientEventRecorder>(*lw.logic);
		lw.logic->setClientHooks(rec.get());
	}
	~Scene() { lw.logic->setClientHooks(nullptr); }
	Object *make()
	{
		Object *o = lw.make("Looper");
		dm->applyEvents(rec->take());
		return o;
	}
	Drawable *drawable(Object *o) { return dm->findByObject(o->getID()); }
};
} // namespace

TEST_CASE("audio loop: the ModelCondition line (RW 0x8D07CF): labels in any order and case, an entry without a sound, the retail errors")
{
	EventTable table;
	LoopWorld f;
	REQUIRE(loadLoop(f, "Good", kLines).empty());
	const LoopData *d = loopData(*f.w.get("Good"));
	REQUIRE(d);
	REQUIRE(d->m_entries.size() == 4);
	CHECK(d->m_entries[0].sound == "LoopB");
	CHECK(d->m_entries[0].required == flagsOf({ "MOVING", "ATTACKING" }));
	CHECK(d->m_entries[0].excluded == flagsOf({ "DYING" }));
	CHECK(d->m_entries[2].sound == "");
	CHECK(d->m_entries[2].required == flagsOf({ "RUBBLE" }));
	CHECK(d->m_entries[3].sound == "LoopA");
	CHECK_FALSE(d->m_entries[3].required.any());
	CHECK(d->m_entries[3].excluded == flagsOf({ "MOVING", "ATTACKING", "DYING" }));

	auto err = [&](const char *line) { return loadLoop(f, "Bad", std::string("    ModelCondition = ") + line + "\n"); };
	const std::string expected = "Expected one of Required, Excluded, or Sound next";
	CHECK(err("Required:MOVING Sound:Nope").find("Unknown sound Nope") != std::string::npos);
	CHECK(err("Required:MOVING NOT_A_CONDITION Sound:LoopA").find(expected) != std::string::npos); // RW 0x8D0864: tested as the next label
	CHECK(err("Required:MOVING Sound:NoSound").find(expected) != std::string::npos);               // RW 0x8D08FB
	CHECK(err("MOVING Sound:LoopA").find(expected) != std::string::npos);
	TheContainParseHooks().audioEventExists = nullptr;
	CHECK(err("Required:MOVING Sound:LoopA").find("event table is not installed") != std::string::npos);
}

TEST_CASE("audio loop: the first entry whose required flags are all set and excluded flags all clear gives the event (RW 0x8D02D9)")
{
	EventTable table;
	LoopWorld f;
	REQUIRE(loadLoop(f, "Looper", kLines).empty());
	const LoopData *d = loopData(*f.w.get("Looper"));
	REQUIRE(d);
	CHECK(d->eventFor(flagsOf({ "MOVING", "ATTACKING" })) == "LoopB");
	CHECK(d->eventFor(flagsOf({ "MOVING" })) == "LoopA");
	CHECK(d->eventFor(flagsOf({ "MOVING", "DYING" })) == "");
	CHECK(d->eventFor(flagsOf({ "RUBBLE" })) == ""); // the entry without a sound wins over the last one
	CHECK(d->eventFor(ModelConditionFlags()) == "LoopA");
}

TEST_CASE("audio loop: the sound follows the drawable's flushed model conditions (RW 0x8D0425) and stops with the drawable (RW 0x8D055C)")
{
	Audio a;
	Scene s(kLines);
	s.dm->audioLoops().attach(*a.mgr, &a, [](ObjectID) { return 0; });
	Object *o = s.make();
	Drawable *d = s.drawable(o);
	REQUIRE(d);
	Loop *loop = loopOf(d);
	REQUIRE(loop);
	CHECK_FALSE(loop->isUnported());
	// a new drawable asks once with the flags it was made with (RW 0x679E31), none here
	CHECK(loop->currentEvent() == "LoopA");
	const std::uint32_t first = loop->handle();
	REQUIRE(first != (std::uint32_t)AHSV_NoSound);
	CHECK(a.playing(first));
	CHECK(a.added() == std::vector<std::string>{ "LoopA" });

	// stored flags do nothing until the flush (RW 0x67961F / 0x67449C); the same event goes on with its handle (RW 0x8D0451)
	const int moving = ModelCondition::indexOf("MOVING"), attacking = ModelCondition::indexOf("ATTACKING"), dying = ModelCondition::indexOf("DYING");
	d->storeModelCondition(moving, true);
	d->flushModelConditions(false, 0);
	CHECK(loop->handle() == first);
	CHECK(a.added().empty());
	d->storeModelCondition(attacking, true);
	CHECK(loop->currentEvent() == "LoopA");
	d->flushModelConditions(false, 0);
	CHECK(loop->currentEvent() == "LoopB");
	const std::uint32_t second = loop->handle();
	CHECK(second != first);
	CHECK_FALSE(a.playing(first));
	CHECK(a.playing(second));
	CHECK(a.added() == std::vector<std::string>{ "LoopB" });

	// no entry passes: the sound stops
	d->storeModelCondition(dying, true);
	d->flushModelConditions(false, 0);
	CHECK(loop->currentEvent() == "");
	CHECK(loop->handle() == (std::uint32_t)AHSV_NoSound);
	CHECK_FALSE(a.playing(second));

	// the second interface (S-1463: no caller in the port): inaudible stops, audible asks again
	d->storeModelCondition(dying, false);
	d->flushModelConditions(false, 0);
	loop->becameInaudible();
	CHECK(loop->currentEvent() == "");
	loop->becameAudible();
	CHECK(loop->currentEvent() == "LoopB");
	const std::uint32_t last = loop->handle();
	CHECK(a.playing(last));

	const ObjectID id = o->getID();
	s.lw.logic->destroyObject(o); // frees `o` at the end of the frame
	s.lw.logic->runLogicFrame();
	s.dm->applyEvents(s.rec->take());
	REQUIRE(s.dm->findByObject(id) == nullptr);
	CHECK_FALSE(a.playing(last));
}

TEST_CASE("audio loop: a drawable made before the audio attached plays its event when the audio arrives; detaching stops it")
{
	Audio a;
	Scene s(kLines);
	Object *o = s.make();
	Loop *loop = loopOf(s.drawable(o));
	REQUIRE(loop);
	CHECK(loop->currentEvent() == "LoopA");
	CHECK(loop->handle() == (std::uint32_t)AHSV_NoSound);
	s.dm->audioLoops().attach(*a.mgr, &a, [](ObjectID) { return 0; });
	const std::uint32_t h = loop->handle();
	CHECK(a.playing(h));
	CHECK(a.added() == std::vector<std::string>{ "LoopA" });
	s.dm->audioLoops().detach(&a);
	CHECK_FALSE(a.playing(h));
	CHECK(loop->currentEvent() == "LoopA");
	CHECK(loop->handle() == (std::uint32_t)AHSV_NoSound);
}

TEST_CASE("audio loop: a second attachment takes over from the first, whose end leaves it alone; a destroyed manager is not touched")
{
	Audio a;
	std::unique_ptr<Audio> b = std::make_unique<Audio>();
	Scene s(kLines);
	Object *o = s.make();
	Drawable *d = s.drawable(o);
	Loop *loop = loopOf(d);
	REQUIRE(loop);
	ModelConditionAudioLoops &loops = s.dm->audioLoops();
	loops.attach(*a.mgr, &a, [](ObjectID) { return 0; });
	const std::uint32_t first = loop->handle();
	CHECK(a.playing(first));
	loops.attach(*b->mgr, b.get(), [](ObjectID) { return 0; });
	CHECK_FALSE(a.playing(first));
	CHECK(b->playing(loop->handle()));
	loops.detach(&a);
	CHECK(loops.audio() == b->mgr.get());
	CHECK(b->playing(loop->handle()));

	// the manager goes first: a change of the conditions keeps the event, and the next attachment plays it
	b->mgr.reset();
	CHECK(loops.audio() == nullptr);
	d->setModelCondition(ModelCondition::indexOf("MOVING"), true);
	d->setModelCondition(ModelCondition::indexOf("ATTACKING"), true);
	CHECK(loop->currentEvent() == "LoopB");
	a.added();
	loops.attach(*a.mgr, &a, [](ObjectID) { return 0; });
	CHECK(a.added() == std::vector<std::string>{ "LoopB" });
	CHECK(a.playing(loop->handle()));
}

TEST_CASE("audio loop retail: a Gondor soldier's flag raising plays through the live game's audio and stops with the condition")
{
	if (!hudtest::haveWorld("audio loop retail"))
	{
		return;
	}
	hudtest::Rig game(hudtest::shared());
	const Coord3D p{ 1200.0f, 1200.0f, 0.0f };
	std::string error;
	Object *soldier = game.game->createObject("GondorFighter", game.index(), p, 0.0f, &error);
	REQUIRE_MESSAGE(soldier != nullptr, error);
	game.logic().runLogicFrame();
	game.game->refreshClient(1000.0 / 30.0, 0.0);
	INIEnvironment env;
	env.fileSystem = hudtest::shared().mount->fs.get();
	AudioIniState ini;
	ini.registerBlocks(env.blocks);
	INI reader(env);
	ini.loadAll(reader);
	AudioAssetCache cache(env.fileSystem, 32u << 20);
	SimulatedAudioDevice device(&cache);
	AudioManager mgr(ini, cache, device, RandomAlgorithm::ZH_CarryChain, 3);
	LiveGameAudio att(*game.game, mgr);
	mgr.setListenerPosition(p, Coord3D{ 0.0f, 1.0f, 0.0f });
	Drawable *d = game.game->drawables().findByObject(soldier->getID());
	REQUIRE(d);
	Loop *loop = loopOf(d);
	REQUIRE(loop);
	CHECK(loop->currentEvent() == "");
	const int raising = ModelCondition::indexOf("RAISING_FLAG");
	d->setModelCondition(raising, true);
	const LoopData *data = loopData(*soldier->getTemplate());
	REQUIRE(data);
	CHECK(loop->currentEvent() == data->eventFor(flagsOf({ "RAISING_FLAG" })));
	CHECK(loop->currentEvent() != "");
	CHECK(mgr.isCurrentlyPlaying(loop->handle()));
	d->setModelCondition(raising, false);
	CHECK(loop->currentEvent() == "");
	CHECK(loop->handle() == (std::uint32_t)AHSV_NoSound);
}
