// OpenBFME unit tests: the four sounds of GateOpenAndCloseBehavior are heard (stop S-1942 closed).
//
// RotWK 2.01, read in game.dat (md5 daed3668):
//   RW 0x89C261 (setOpenCloseState): OPENING adds SoundOpeningGateLoop for the gate object (event RW 0x6DB5B3, TheAudio's vslot 0x64) and keeps the handle at
//     module + 0x44, CLOSING the same with SoundClosingGateLoop; both set + 0x48 = 0; OPEN / CLOSED call RW 0x89C1A4 while + 0x48 is 0
//   RW 0x89C1A4: the handle is removed (vslot 0x6C, RW 0x89C1BD), then SoundFinishedOpeningGate (states 0 / 1) or SoundFinishedClosingGate (2 / 3) is added,
//     + 0x48 = 1; the update calls it once elapsed > TimeBeforePlayingOpenSound / TimeBeforePlayingClosedSound
//   RW 0x89CD3F .. 0x89CD4A: a dead gate removes the handle and plays no finished sound
// GPL-3.0.

#include "doctest.h"

#include "CombatTestUtil.h"
#include "IniTestUtil.h"

#include "Common/Audio/AudioEntryPoints.h"
#include "Common/Audio/AudioRequests.h"
#include "Common/Audio/GameAudio.h"
#include "Common/Audio/SimulatedAudioDevice.h"
#include "GameLogic/ContainParseHooks.h"
#include "GameLogic/Module/GateModules.h"
#include "GameLogic/Object/Object.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace
{
// a silent PCM16 mono 22.05 kHz WAV
std::string wavMs(double ms)
{
	const std::uint32_t rate = 22050, bytes = (std::uint32_t)(ms * rate / 1000.0) * 2;
	std::string out;
	auto num = [&out](std::uint32_t v, int n) {
		for (int i = 0; i < n; ++i)
		{
			out.push_back((char)(v >> (8 * i)));
		}
	};
	out += "RIFF";
	num(36 + bytes, 4);
	out += "WAVEfmt ";
	num(16, 4);
	num(1, 2);
	num(1, 2);
	num(rate, 4);
	num(rate * 2, 4);
	num(2, 2);
	num(16, 2);
	out += "data";
	num(bytes, 4);
	out.append(bytes, '\0');
	return out;
}

// the shape of retail's gate events: "Type = world shrouded everyone", not looping
const char kAudio[] =
	"AudioSettings\n  AudioRoot = Data\\Audio\n  SoundsFolder = Sounds\n  MusicFolder = Tracks\n  StreamingFolder = Speech\n  AmbientStreamFolder = AmbientStreams\n"
	"  SoundsExtension = wav\n  SampleCount2D = 2\n  SampleCount3D = 6\n  StreamCount = 3\n  MinSampleVolume = 2%\n  GlobalMinRange = 5000\n"
	"  GlobalMaxRange = 5000000\n  TimeToFadeAudio = 300\n  AmbientStreamHysteresisVolume = 10\n  DefaultSoundVolume = 100%\n  DefaultVoiceVolume = 100%\n"
	"  DefaultMusicVolume = 100%\n  DefaultAmbientVolume = 100%\n  DefaultMovieVolume = 100%\nEnd\n"
	"AudioEvent DefaultSoundEffect\n  Volume = 100\n  Priority = high\n  Limit = 4\n  MinRange = 160\n  MaxRange = 640\n  PitchShift = 0 0\n  PlayPercent = 100\n"
	"  Type = ui everyone\n  Type = +DEFAULT\nEnd\n"
	"MusicTrack DefaultMusicTrack\n  Filename = NoFilename\n  Volume = 100\n  Type = DEFAULT\n  SubmixSlider = music\nEnd\n"
	"DialogEvent DefaultDialog\n  Volume = 100\n  Type = ui everyone\n  Type = +DEFAULT\nEnd\n"
	"AmbientStream DefaultAmbientStream\n  Filename = NoFilename\n  Volume = 100\n  Type = DEFAULT\n  MinRange = 100\n  MaxRange = 1000\n  SubmixSlider = ambient\nEnd\n"
	"AudioEvent TestFirst\n  Sounds = first\n  Type = world everyone\n  MaxRange = 5000\n  Limit = 0\nEnd\n"
	"AudioEvent TestGateOpenStart\n  Sounds = openstart\n  Type = world everyone\n  MaxRange = 5000\n  Limit = 0\nEnd\n"
	"AudioEvent TestGateOpenEnd\n  Sounds = openend\n  Type = world everyone\n  MaxRange = 5000\n  Limit = 0\nEnd\n"
	"AudioEvent TestGateCloseStart\n  Sounds = closestart\n  Type = world everyone\n  MaxRange = 5000\n  Limit = 0\nEnd\n"
	"AudioEvent TestGateCloseEnd\n  Sounds = closeend\n  Type = world everyone\n  MaxRange = 5000\n  Limit = 0\nEnd\n";

std::string gateObject(const char *name, const char *sounds)
{
	return std::string("Object ") + name +
		"\n  KindOf = STRUCTURE SELECTABLE IMMOBILE\n  Geometry = BOX\n  GeometryMajorRadius = 15\n  GeometryMinorRadius = 5\n  GeometryHeight = 20\n"
		"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 2000\n  End\n"
		"  Behavior = GateOpenAndCloseBehavior ModuleTag_Gate\n    OpenByDefault = No\n    ResetTimeInMilliseconds = 2000\n    PercentOpenForPathing = 50\n" +
		sounds + "  End\nEnd\n";
}

// every object stands at one spot for as long as the test asks, so a sound that ends early was ended by the gate and not by its owner's disappearance
struct FixedOwners : AudioOwnerResolver
{
	bool objectPosition(std::uint32_t, Coord3D *pos) const override
	{
		*pos = Coord3D{ 50.0f, 0.0f, 0.0f };
		return true;
	}
	bool drawablePosition(std::uint32_t, Coord3D *) const override { return false; }
};

struct GateSoundWorld
{
	FixedOwners owners;
	initest::Fixture fx;
	AudioIniState ini;
	std::unique_ptr<AudioAssetCache> cache;
	std::unique_ptr<SimulatedAudioDevice> device;
	std::unique_ptr<AudioManager> mgr;
	std::unique_ptr<combattest::CombatWorld> world;
	ContainParseHooks savedHooks = TheContainParseHooks();
	double t = 0.0;

	// `gateType`: the Type row of the four gate events
	explicit GateSoundWorld(const std::string &gateType = "world everyone")
	{
		initest::FileList list;
		for (const char *n : { "first", "openstart", "openend", "closestart", "closeend" })
		{
			list.push_back({ std::string("data\\audio\\sounds\\") + n + ".wav", wavMs(10000.0) }); // longer than the gate's move: only the gate can end it
		}
		list.push_back({ "data\\ini\\none.txt", "x" });
		fx.mount(list);
		ini.registerBlocks(fx.env.blocks);
		std::string audio = kAudio;
		const std::string everyone = "Type = world everyone";
		for (size_t gate = audio.find("AudioEvent TestGate"); gate != std::string::npos; gate = audio.find("AudioEvent TestGate", gate + 1))
		{
			audio.replace(audio.find(everyone, gate), everyone.size(), "Type = " + gateType);
		}
		std::string err = initest::loadError(fx.env, "audio.ini", audio);
		REQUIRE_MESSAGE(err.empty(), err);
		cache = std::make_unique<AudioAssetCache>(&fx.fsys, 64u * 1024u * 1024u);
		device = std::make_unique<SimulatedAudioDevice>(cache.get());
		mgr = std::make_unique<AudioManager>(ini, *cache, *device, RandomAlgorithm::ZH_CarryChain, 1234u);
		mgr->setOwnerResolver(&owners);
		mgr->setListenerPosition({ 0, 0, 0 }, { 0, 1, 0 });
		mgr->update(0.0);
		AudioApi::install(mgr.get());
		mgr->playSoundForObject("TestFirst", 1); // the port's first handle is one of ZH's special values (S-240); the gates' sounds come later

		world = std::make_unique<combattest::CombatWorld>("");
		GateModules::registerAll(world->w.modules);
		TheContainParseHooks().audioEventExists = [](const std::string &name) { return name.rfind("TestGate", 0) == 0; };
		const std::string all = "    SoundOpeningGateLoop = TestGateOpenStart\n    SoundFinishedOpeningGate = TestGateOpenEnd\n"
								"    SoundClosingGateLoop = TestGateCloseStart\n    SoundFinishedClosingGate = TestGateCloseEnd\n";
		err = world->w.load((gateObject("TestSoundGate", all.c_str()) +
								gateObject("TestEarlyGate", (all + "    TimeBeforePlayingOpenSound = 1000\n").c_str()) + gateObject("TestSilentGate", ""))
								.c_str(),
			INI_LOAD_OVERWRITE, "gatesounds.ini");
		REQUIRE_MESSAGE(err.empty(), err);
	}
	~GateSoundWorld()
	{
		world.reset();
		AudioApi::install(nullptr);
		TheContainParseHooks() = savedHooks;
	}

	Object *spawn(const char *name)
	{
		Object *o = world->spawn(name, 100.0f, 100.0f, 0.0f, world->teamA());
		REQUIRE(o);
		frames(1);
		return o;
	}
	static GateOpenAndCloseBehavior &gateOf(Object *o)
	{
		auto *g = dynamic_cast<GateOpenAndCloseBehavior *>(o->findModule("GateOpenAndCloseBehavior"));
		REQUIRE(g);
		return *g;
	}
	// logic frames, each followed by the audio side's time
	void frames(int n)
	{
		for (int i = 0; i < n; ++i)
		{
			world->frames(1);
			hear();
		}
	}
	void hear()
	{
		for (int i = 0; i < 5; ++i) // a new event reaches the device an update after it was added
		{
			t += 10.0;
			device->setTime(t);
			mgr->update(t);
		}
	}
	// frames until the gate has reached the end of its move
	void settle(const GateOpenAndCloseBehavior &g)
	{
		for (int i = 0; i < 200 && !g.isSettled(); ++i)
		{
			frames(1);
		}
		REQUIRE(g.isSettled());
	}
	size_t starts(const char *sound) const
	{
		size_t n = 0;
		for (const auto &e : device->log())
		{
			n += e.kind == SimulatedAudioDevice::LogEntry::Start && e.file.find(std::string(sound) + ".wav") != std::string::npos ? 1u : 0u;
		}
		return n;
	}
	size_t gateStarts() const { return starts("openstart") + starts("openend") + starts("closestart") + starts("closeend"); }
	static AudioHandle held(const Object *o) { return AudioApi::heldSound(AudioApi::HELD_GATE_LOOP, o->getID()); }
};
} // namespace

// RW 0x89C261 / 0x89C1A4
TEST_CASE("S-1942 gate sounds: opening and closing each start their sound, the end of the move removes it and plays the finished sound once")
{
	GateSoundWorld f;
	Object *o = f.spawn("TestSoundGate");
	GateOpenAndCloseBehavior &g = f.gateOf(o);
	CHECK(f.gateStarts() == 0); // a gate at rest is silent

	g.open();
	f.hear();
	const AudioHandle opening = f.held(o);
	REQUIRE(opening != 0); // tolerance: non-zero held sound handle
	CHECK(f.mgr->isCurrentlyPlaying(opening));
	CHECK(f.starts("openstart") == 1);
	CHECK(f.starts("openend") == 0);

	f.settle(g);
	f.hear();
	CHECK(g.state() == GateOpenAndCloseBehavior::OPEN);
	CHECK(f.held(o) == 0);
	CHECK_FALSE(f.mgr->isCurrentlyPlaying(opening)); // the 10 s sound was cut by the gate
	CHECK(f.starts("openend") == 1);
	f.frames(5);
	CHECK(f.starts("openstart") == 1);
	CHECK(f.starts("openend") == 1);
	CHECK(f.starts("closestart") == 0);

	g.close();
	f.hear();
	const AudioHandle closing = f.held(o);
	REQUIRE(closing != 0); // tolerance: non-zero held sound handle
	CHECK(f.mgr->isCurrentlyPlaying(closing));
	CHECK(f.starts("closestart") == 1);
	CHECK(f.starts("closeend") == 0);
	f.settle(g);
	f.hear();
	CHECK(g.state() == GateOpenAndCloseBehavior::CLOSED);
	CHECK(f.held(o) == 0);
	CHECK_FALSE(f.mgr->isCurrentlyPlaying(closing));
	CHECK(f.starts("closeend") == 1);
	CHECK(f.starts("openend") == 1);
}

// RW 0x89BEC2 and the update's "elapsed > time && + 0x48 == 0"
TEST_CASE("S-1942 gate sounds: TimeBeforePlayingOpenSound plays the finished sound while the gate still moves, and not again at the end")
{
	GateSoundWorld f;
	Object *o = f.spawn("TestEarlyGate");
	GateOpenAndCloseBehavior &g = f.gateOf(o);
	g.open();
	f.hear();
	REQUIRE(f.held(o) != 0); // tolerance: non-zero held sound handle
	for (int i = 0; i < 200 && f.starts("openend") == 0; ++i)
	{
		f.frames(1);
	}
	CHECK(f.starts("openend") == 1);
	CHECK(g.state() == GateOpenAndCloseBehavior::OPENING);
	CHECK(f.held(o) == 0);
	f.settle(g);
	f.frames(2);
	CHECK(f.starts("openend") == 1);
}

// RW 0x89CD3F .. 0x89CD4A
TEST_CASE("S-1942 gate sounds: a gate that dies in mid-move ends its sound and plays no finished one")
{
	GateSoundWorld f;
	Object *o = f.spawn("TestSoundGate");
	GateOpenAndCloseBehavior &g = f.gateOf(o);
	g.open();
	f.frames(2);
	const AudioHandle opening = f.held(o);
	REQUIRE(opening != 0); // tolerance: non-zero held sound handle
	REQUIRE(f.mgr->isCurrentlyPlaying(opening));
	o->friend_setEffectivelyDead(true);
	f.frames(1);
	f.hear();
	CHECK_FALSE(f.mgr->isCurrentlyPlaying(opening));
	CHECK(f.starts("openend") == 0);
}

TEST_CASE("S-1942 gate sounds: a gate without sound names moves without a sound")
{
	GateSoundWorld f;
	Object *o = f.spawn("TestSilentGate");
	GateOpenAndCloseBehavior &g = f.gateOf(o);
	g.open();
	f.settle(g);
	g.close();
	f.settle(g);
	CHECK(f.held(o) == 0);
	CHECK(f.gateStarts() == 0);
}

// RW 0x6DB566: the event of an object belongs to the object's controlling player, whom the manager's filter (RW 0x4533A9) compares with the local player
TEST_CASE("S-1942 gate sounds: an event for the player or the allies is heard by the gate's owner or an ally only")
{
	struct Listener
	{
		const char *type;
		char side;
		AudioRelationship toOwner;
		size_t heard;
	};
	for (const Listener &l : { Listener{ "world player", 'A', AR_ALLIES, 1 }, Listener{ "world player", 'B', AR_ENEMIES, 0 }, Listener{ "world allies", 'B', AR_ALLIES, 1 },
			 Listener{ "world allies", 'B', AR_ENEMIES, 0 }, Listener{ "world enemies", 'B', AR_ENEMIES, 1 } })
	{
		CAPTURE(l.type);
		CAPTURE(l.side);
		GateSoundWorld f(l.type);
		const int local = f.world->playerOf(l.side)->getPlayerIndex(), owner = f.world->playerOf('A')->getPlayerIndex();
		AudioWorldQueries q;
		q.localPlayerIndex = [local] { return local; };
		q.playerExists = [](int) { return true; };
		q.relationship = [&l, owner](int of, int) { return of == owner ? l.toOwner : AR_NEUTRAL; };
		f.mgr->setWorldQueries(q);
		GateOpenAndCloseBehavior &g = f.gateOf(f.spawn("TestSoundGate"));
		g.open();
		f.settle(g);
		f.hear();
		g.close();
		f.settle(g);
		f.hear();
		CHECK(f.starts("openstart") == l.heard);
		CHECK(f.starts("openend") == l.heard);
		CHECK(f.starts("closestart") == l.heard);
		CHECK(f.starts("closeend") == l.heard);
	}
}
