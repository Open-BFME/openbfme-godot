// OpenBFME unit tests. GPL-3.0.
// Lane TINT-1: the drawable's colour tint (GameClient/TintEnvelope.h; RW 0x674818 play, 0x6748B7 update, 0x672F9A colour) and the FXList's TintDrawable that
// starts it (RW 0x5E0108). The expected values follow from the disassembly's steps, worked out by hand. The retail case SKIPs without ROTWK_INSTALL / BFME2_INSTALL.

#include "HudTestUtil.h"
#include "LogicTestUtil.h"
#include "ObjectTestUtil.h"
#include "W3dSynth.h"

#include "Common/Player.h"
#include "GameClient/ClientEvents.h"
#include "GameClient/Drawable.h"
#include "GameClient/DrawableManager.h"
#include "GameClient/FXPlayback.h"
#include "GameClient/LiveFX.h"
#include "GameClient/TintEnvelope.h"
#include "GameLogic/Object/Object.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"
#include "Libraries/WWVegas/WW3D2/w3dshadergen.h"

#include <cmath>
#include <string>
#include <vector>

namespace
{
const RGBColor kRed{ 1.0f, 0.0f, 0.0f };

// the red channel after each of `frames` updates
std::vector<float> run(TintEnvelope &t, int frames)
{
	std::vector<float> out;
	for (int i = 0; i < frames; ++i)
	{
		t.update();
		out.push_back(t.color(0).red);
	}
	return out;
}
} // namespace

TEST_CASE("tint1: the envelope rises in the attack frames, holds the sustain frames and falls in the decay frames (RW 0x674818, 0x6748B7)")
{
	TintEnvelope t;
	CHECK_FALSE(t.affects());
	t.play(kRed, 4, 2, 3);
	CHECK(t.affects());
	CHECK(t.state() == TintEnvelope::ATTACK);
	CHECK(t.color(0).red == 0.0f); // play does not move the colour
	// 4 attack steps; one frame finds the peak reached; the counter 3 -> 0 takes three, one more leaves the sustain; two decay steps; black: rest; rest clears affect
	const std::vector<float> want = { 0.25f, 0.5f, 0.75f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.5f, 0.0f, 0.0f };
	CHECK(run(t, 12) == want);
	CHECK(t.state() == TintEnvelope::REST);
	CHECK(t.affects()); // RW 0x6749DB only sets the state; the next frame (state 0) clears + 0x39
	t.update();
	CHECK_FALSE(t.affects());
}

TEST_CASE("tint1: no sustain goes straight to the decay, zero frame counts act as one, and a second play starts from the colour of the moment")
{
	TintEnvelope t;
	t.play(kRed, 0, 0, 0);
	CHECK(run(t, 4) == std::vector<float>{ 1.0f, 1.0f, 0.0f, 0.0f }); // one attack step, the peak found, one decay step, rest
	t = TintEnvelope();
	t.play(kRed, 2, 2, 0);
	t.update(); // 0.5
	t.play(kRed, 2, 2, 0); // rate (1 - 0.5) / 2
	CHECK(run(t, 2) == std::vector<float>{ 0.75f, 1.0f });
	// a play at the colour already shown holds at once (RW 0x6748AF)
	t = TintEnvelope();
	t.play(kRed, 1, 1, 5);
	t.update();
	t.play(kRed, 1, 1, 5);
	CHECK(t.state() == TintEnvelope::SUSTAIN);
}

TEST_CASE("tint1: a tint may darken a channel, and Amplitude / Frequency pulse it on the logic frame (RW 0x671B92)")
{
	TintEnvelope t;
	t.play(RGBColor{ 0.5f, 0.5f, -0.5f }, 1, 1, 100); // Gimli's Slayer: R:128 G:128 B:-128
	t.update();
	CHECK(t.color(7).blue == -0.5f);
	t.setPulse(0.5f, 0.0f); // one of the two at 0: no pulse
	CHECK(t.color(7).red == 0.5f);
	t.setPulse(0.0f, 0.5f);
	CHECK(t.color(7).red == 0.5f);
	t.setPulse(0.5f, 0.25f);
	CHECK(t.color(0).red == 0.25f); // sin 0 = 0: half the colour
	CHECK(t.color(3).red == doctest::Approx(0.5 * (0.5 + 0.5 * 0.25 * std::sin(1.5)))); // tolerance: the sine's last bits
}

TEST_CASE("tint1: a script's flash lights the drawable on every 15th client frame and fades in four; the count ends it (RW 0x675D46, 0x675749)")
{
	objtest::World w;
	REQUIRE(w.load("Object TintGate\n  Geometry = BOX\n  GeometryMajorRadius = 20.0\n  GeometryMinorRadius = 10.0\n  GeometryHeight = 10.0\nEnd\n").empty());
	w3dsynth::MemoryFileSource fs;
	WW3DAssetManager assets(fs);
	W3DLuaDrawScriptHost::Options hostOpt;
	DrawServices services(assets, w.modules, hostOpt);
	std::vector<std::string> problems;
	Drawable d(services, w.get("TintGate"), (DrawableID)1, (ObjectID)10, {}, problems);
	REQUIRE(problems.empty());
	CHECK_FALSE(d.stepTint(15)); // no flash, nothing to step
	d.setFlash(0, 0x00FFFFFFu);
	CHECK_FALSE(d.stepTint(15));

	const auto redOver = [&](unsigned from, unsigned to) {
		std::vector<float> out;
		for (unsigned frame = from; frame <= to; ++frame)
		{
			d.stepTint(frame);
			out.push_back(d.tintColor(0).red);
		}
		return out;
	};
	d.setFlash(2, 0x00FFFFFFu);
	CHECK(redOver(13, 14) == std::vector<float>{ 0.0f, 0.0f });
	// frame 15 plays (attack 0 acts as 1), 16 finds the peak, then four decay steps
	const std::vector<float> flash = { 1.0f, 1.0f, 0.75f, 0.5f, 0.25f, 0.0f, 0.0f };
	CHECK(redOver(15, 21) == flash);
	CHECK(redOver(22, 29) == std::vector<float>(8, 0.0f));
	CHECK(redOver(30, 36) == flash);
	CHECK(redOver(37, 60) == std::vector<float>(24, 0.0f)); // two flashes counted: 45 and 60 stay dark
	// the colour's channels (RW 0x4049FB), and a count of 0 ends a running flash (RW 0x7BC068)
	d.setFlash(3, 0x00FF0000u);
	d.stepTint(75);
	CHECK(d.tintColor(0).red == 1.0f);
	CHECK(d.tintColor(0).green == 0.0f);
	d.setFlash(0, 0x00FF0000u);
	redOver(76, 89);
	CHECK_FALSE(d.stepTint(90));
	CHECK(d.tintColor(0).red == 0.0f);
}

TEST_CASE("tint1: a flash after a pulsed tint has come to rest keeps the pulse; only the next tint sets it anew (RW 0x675749, 0x675EE2 .. 0x675EED)")
{
	objtest::World w;
	REQUIRE(w.load("Object TintGate\n  Geometry = BOX\n  GeometryMajorRadius = 20.0\n  GeometryMinorRadius = 10.0\n  GeometryHeight = 10.0\nEnd\n").empty());
	w3dsynth::MemoryFileSource fs;
	WW3DAssetManager assets(fs);
	W3DLuaDrawScriptHost::Options hostOpt;
	DrawServices services(assets, w.modules, hostOpt);
	std::vector<std::string> problems;
	Drawable d(services, w.get("TintGate"), (DrawableID)1, (ObjectID)10, {}, problems);
	REQUIRE(problems.empty());

	const auto rest = [&](unsigned frame) {
		int steps = 0;
		while (steps < 20 && d.stepTint(frame))
		{
			++steps;
		}
		return steps < 20;
	};
	d.requestTint(kRed, 1, 1, 0, 0.5f, 0.25f);
	REQUIRE(d.stepTint(1));
	CHECK(d.tintColor(0).red == 0.5f); // sin 0 = 0: half the colour
	REQUIRE(rest(2));
	CHECK(d.tintColor(3).red == 0.0f);

	d.setFlash(1, 0x00FFFFFFu);
	REQUIRE(d.stepTint(15));
	CHECK(d.tintColor(0).red == 0.5f);
	CHECK(d.tintColor(3).red == (float)(std::sin(1.5) * 0.25 * 0.5 + 0.5));
	REQUIRE(rest(16));

	d.requestTint(kRed, 1, 1, 0, 0.0f, 0.0f); // no pulse
	REQUIRE(d.stepTint(17));
	CHECK(d.tintColor(0).red == 1.0f);
	REQUIRE(rest(18));
	d.setFlash(1, 0x00FFFFFFu);
	REQUIRE(d.stepTint(30));
	CHECK(d.tintColor(0).red == 1.0f);
}

TEST_CASE("tint1: a unit made and lit in one logic frame is lit once its drawable is there: the flash follows the creation event, an effect's tint waits")
{
	logictest::LogicWorld w(RandomAlgorithm::ZH_CarryChain,
		"Object TintGate\n  Geometry = BOX\n  GeometryMajorRadius = 20.0\n  GeometryMinorRadius = 10.0\n  GeometryHeight = 10.0\nEnd\n");
	REQUIRE_MESSAGE(w.loadError.empty(), w.loadError);
	w3dsynth::MemoryFileSource fs;
	WW3DAssetManager assets(fs);
	DrawableManager drawables(assets, *w.logic);
	ClientEventRecorder events(*w.logic);
	w.logic->setClientHooks(&events);
	struct Unhook
	{
		GameLogic &logic;
		~Unhook()
		{
			logic.reset();
			logic.setClientHooks(nullptr);
		}
	} unhook{ *w.logic };
	const auto make = [&]() {
		Object *o = w.make("TintGate", w.teamOf("Alice"));
		REQUIRE(o);
		return o;
	};
	const auto redOf = [&](ObjectID id) {
		const Drawable *d = drawables.findByObject(id);
		REQUIRE(d);
		return d->tintColor(0).red;
	};
	const double clientFrameMs = 1000.0 / 30.0;

	Object *flashed = make(), *tinted = make();
	const ObjectID flashedId = flashed->getID(), tintedId = tinted->getID();
	events.flashDrawable(*flashed, 1, 0x00FFFFFFu);
	drawables.requestTint(tintedId, kRed, 1, 1, 100, 0.0f, 0.0f); // the effects of the frame play first
	CHECK(drawables.findByObject(tintedId) == nullptr);
	drawables.advance(clientFrameMs);
	drawables.applyEvents(events.take());
	bool lit = false;
	for (int i = 0; i < 15; ++i)
	{
		drawables.advance(clientFrameMs + 0.001);
		lit = lit || redOf(flashedId) == 1.0f;
		CHECK(redOf(tintedId) == 1.0f);
	}
	CHECK(lit);

	const ObjectID late = make()->getID(), inTime = make()->getID();
	std::vector<ClientEvent> creations = events.take();
	// the tint of an object that never comes to the screen is dropped, and a loaded snapshot drops them all
	drawables.requestTint(late, kRed, 1, 1, 100, 0.0f, 0.0f);
	drawables.advance(clientFrameMs * 5);
	drawables.requestTint(inTime, kRed, 1, 1, 100, 0.0f, 0.0f);
	for (int i = 0; i < 28; ++i)
	{
		drawables.advance(clientFrameMs + 0.001);
	}
	drawables.applyEvents(creations);
	drawables.advance(clientFrameMs + 0.001);
	CHECK(redOf(late) == 0.0f);
	CHECK(redOf(inTime) == 1.0f);
	const ObjectID loaded = make()->getID();
	drawables.requestTint(loaded, kRed, 1, 1, 100, 0.0f, 0.0f);
	drawables.dropWaitingTints();
	drawables.applyEvents(events.take());
	drawables.advance(clientFrameMs + 0.001);
	CHECK(redOf(loaded) == 0.0f);
}

TEST_CASE("tint1: the W3D shaders read the instance's tint and keep one flat varying")
{
	for (const bool fx : { false, true })
	{
		W3DShaderKey key;
		key.Fx = fx;
		key.Tex[0] = key.Texturing = true;
		const std::string code = Generate_W3D_Shader_Code(key);
		CAPTURE(fx);
		CHECK(code.find("v_fade = INSTANCE_CUSTOM.y - 2.0 * float(tint_slot);") != std::string::npos);
		CHECK(code.find("lc[0] += tint; lc[1] += tint; lc[2] += tint; amb += tint;") != std::string::npos);
		CHECK((code.find("v_instance.w = tq.r * 65536.0 + tq.g * 256.0 + tq.b;") != std::string::npos) == fx); // lit per pixel: handed on packed
	}
	// the fade survives the packing exactly in a float: the largest slot with a full and a small fade
	for (const float fade : { 1.0f, 0.5f, 0.0f })
	{
		const float packed = fade + 2.0f * (float)(W3D_TINT_SLOTS - 1);
		const int slot = (int)(packed * 0.5f);
		CHECK(slot == W3D_TINT_SLOTS - 1);
		CHECK(packed - 2.0f * (float)slot == fade);
	}
}

TEST_CASE("tint1 retail: Lurtz's Carnage tints his drawable red for 10 + 600 + 10 client frames; the Uruk beside him stays as he is")
{
	if (!hudtest::haveWorld("tint1 blood rage"))
	{
		return;
	}
	hudtest::Rig rig(hudtest::shared(), "map mp fall back 4p", "FactionIsengard");
	FXPlayback playback(*hudtest::shared().mount->fs, RandomAlgorithm::RotWK_GameDat_LCG);
	const std::vector<std::string> errors = playback.loadRetailData();
	REQUIRE(errors.empty());
	LiveFX fx(*rig.game, playback);
	const auto context = hudtest::shared().world->enterContext();
	std::string err;
	Object *lurtz = rig.game->createObject("IsengardLurtz", rig.index(), Coord3D{ 600.0f, 600.0f, 0.0f }, 0.0f, &err);
	REQUIRE_MESSAGE(lurtz, err);
	Object *uruk = rig.game->createObject("IsengardFighter", rig.index(), Coord3D{ 650.0f, 600.0f, 0.0f }, 0.0f, &err);
	REQUIRE_MESSAGE(uruk, err);
	const ObjectID lurtzId = lurtz->getID(), urukId = uruk->getID();
	const auto drawn = [&]() {
		rig.game->advance(1000.0 / 30.0 / 1000.0);
		fx.flushPending();
	};
	const auto tintOf = [&](ObjectID id) {
		const Drawable *d = rig.game->drawables().findByObject(id);
		REQUIRE(d);
		return d->tintColor(rig.logic().getFrame());
	};
	for (int i = 0; i < 12; ++i)
	{
		drawn();
	}
	CHECK(tintOf(lurtzId).red == 0.0f);
	REQUIRE(lurtz->addAttributeModifier("LurtzCarnage", -1)); // attributemodifier.ini: FX = FX_LurtzBloodRage
	int waited = 0;
	while (tintOf(lurtzId).red == 0.0f)
	{
		drawn();
		REQUIRE(++waited < 60); // tolerance: a loop guard only
	}
	const float peak = 180.0f / 255.0f;
	CHECK(tintOf(lurtzId).red == doctest::Approx(peak / 10.0f)); // tolerance: float steps
	for (int i = 0; i < 9; ++i)
	{
		drawn();
	}
	// nine of the ten steps: before the last one the single-precision distance left is a hair below the rate, which ends the attack (RW 0x674A54 ff.: rate > left)
	const float held9 = peak * 0.9f;
	CHECK(tintOf(lurtzId).red == doctest::Approx(held9)); // tolerance: float steps
	CHECK(tintOf(lurtzId).green == 0.0f);
	CHECK(tintOf(urukId).red == 0.0f);
	int held = 0;
	while (tintOf(lurtzId).red > peak * 0.85f)
	{
		drawn();
		REQUIRE(++held < 700); // tolerance: a loop guard only
	}
	CHECK(held == 602); // 600 counted down, the sustain left, the first decay step
	for (int i = 0; i < 12; ++i)
	{
		drawn();
	}
	CHECK(tintOf(lurtzId).red == 0.0f);
	for (const FXPlayback::Event &e : playback.events())
	{
		CHECK(e.kind != "tint"); // presented, not noted
	}
}
