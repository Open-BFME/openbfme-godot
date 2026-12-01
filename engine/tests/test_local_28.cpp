// OpenBFME. GPL-3.0.
//
// Narrow tests for lane LOCAL-28 (issue #190): W3DLightDraw as retail:
// object lights (Radius, Ambient, Diffuse, AttachToBoneInAnotherModule).
//
// Target facts:
//   RotWK 2.01:
//     - parse table:            RW 0x00BE3638 (the class name string is RW 0x00BDBB08)
//     - friend_newModuleInstance: RW 0x004645EE
//     - friend_newModuleData:     RW 0x00464626
//     - ModuleData ctor:          RW 0x004CF515 (Radius 20.0f, Intensity 1.0f)
//     - W3DLightDraw ctor:        RW 0x004CF121 (the phase Random_Float * 30, Ambient, Diffuse, Radius, FrameFade 0,0)
//     - ~W3DLightDraw:            RW 0x004CF5B6 (disables light and releases ref)
//     - setHidden:                RW 0x004CF29D (the light's setEnabled(!hidden))
//     - doDrawModule:             RW 0x004CF2B5 (steps flicker/pulse in draws, writes Intensity at +0xD0, the light at the drawable)
//     - reactToTransformChange:   RW 0x004CF5EE (reads AttachToBoneInAnotherModule +0x44, calls Drawable::0x672B5B)
//     - light fields:             RW 0x004CF18E keeps Ambient (+0xD4) and Diffuse (+0xE0) apart; the light this module
//                                 contributes is the diffuse one (Diffuse * Intensity, +0xD0). Retail's separate use of
//                                 Ambient (RW 0x004CF1A0 -> LightEnvironmentClass Init_From_Point RW 0x0053F90C) is lane
//                                 LOCAL-38 and is NOT ported here: Ambient is parsed and kept, never used as a fallback.
//   BFME2 1.06:
//     - parse table:            BFME2 0x00BCD918
//     - friend_newModuleInstance: BFME2 0x00464DF8
//     - friend_newModuleData:     BFME2 0x00464E2F
//     - ModuleData ctor:          BFME2 0x000CFB3E
//     - W3DLightDraw ctor:        BFME2 0x004CEF80
//     - ~W3DLightDraw:            BFME2 0x000CFA42
//     - doDrawModule:             BFME2 0x000CFC0C
//     - reactToTransformChange:   BFME2 0x000CFDFB

#include "doctest.h"
#include "ObjectTestUtil.h"
#include "W3DDrawTestUtil.h"
#include "W3dSynth.h"

#include "Common/GameCommon.h"
#include "Common/GameEdition.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/Thing.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameClient/ClientEffects.h"
#include "GameClient/Drawable.h"
#include "GameClient/FXLightCull.h"
#include "GameClient/FXPlayback.h"
#include "GameClient/LogicSnapshot.h"
#include "GameClient/StealthLook.h"
#include "GameClient/SnowManager.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DDrawModules.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DDrawServices.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DLightDraw.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DLuaDrawScriptHost.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DScriptedModelDraw.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"

#include <cmath>
#include <memory>
#include <string>
#include <vector>

using namespace drawtest;
using namespace w3dsynth;

namespace
{
const char *const kLightObjectIni =
	"Object TorchTestObj\n"
	"  KindOf = SELECTABLE\n"
	"  Draw = W3DLightDraw ModuleTag_LightDraw\n"
	"    Ambient = R:10 G:5 B:0\n"
	"    Diffuse = R:255 G:128 B:32\n"
	"    Radius = 45.0\n"
	"    Intensity = 2.0\n"
	"    FlickerAmplitude = 0.5\n"
	"    FlickerFrequency = 10.0\n"
	"    PulseAmplitude = 0.2\n"
	"    PulseFrequency = 1.5\n"
	"    AttachToBoneInAnotherModule = TorchBone\n"
	"  End\n"
	"End\n";

const char *const kAmbientOnlyObjectIni =
	"Object AmbientLightObj\n"
	"  KindOf = SELECTABLE\n"
	"  Draw = W3DLightDraw ModuleTag_LightDraw\n"
	"    Ambient = R:50 G:100 B:200\n"
	"    Diffuse = R:0 G:0 B:0\n"
	"    Radius = 30.0\n"
	"    Intensity = 1.5\n"
	"  End\n"
	"End\n";

const char *const kSlowFlickerObjectIni =
	"Object SlowFlickerObj\n"
	"  KindOf = SELECTABLE\n"
	"  Draw = W3DLightDraw ModuleTag_LightDraw\n"
	"    Diffuse = R:255 G:255 B:255\n"
	"    Intensity = 1.0\n"
	"    FlickerAmplitude = 0.4\n"
	"    FlickerFrequency = 2.5\n"
	"    PulseAmplitude = 0.3\n"
	"    PulseFrequency = 1.0\n"
	"  End\n"
	"End\n";

const char *const kSteadyObjectIni =
	"Object SteadyLightObj\n"
	"  KindOf = SELECTABLE\n"
	"  Draw = W3DLightDraw ModuleTag_LightDraw\n"
	"    Diffuse = R:255 G:255 B:255\n"
	"    Intensity = 1.5\n"
	"  End\n"
	"End\n";

// A fixed scripted random: the middle of every range (the synthetic torch bearer has no random draw of its own).
class FixedRandom : public W3DDrawRandom
{
public:
	int value(int lo, int hi) override { return lo == hi ? lo : (lo + hi) / 2; }
	float real(float lo, float hi) override { return (lo + hi) * 0.5f; }
};

// A synthetic soldier whose skeleton carries a torch bone and whose walk animation moves that bone: the drawable-side
// bone query (RW 0x672B5B) must answer from the animated pose, not from the pristine (base) one.
struct SyntheticAnimatedTorchBearer
{
	MemoryFileSource fs;
	std::unique_ptr<WW3DAssetManager> assets;
	std::unique_ptr<WW3DDrawAssets> drawAssets;
	Harness harness;
	FixedRandom random;
	std::unique_ptr<W3DScriptedModelDraw> draw;

	SyntheticAnimatedTorchBearer()
	{
		// Skeleton: ROOTTRANSFORM (0) -> HIP (1, base (0,0,1)) -> TORCHBONE (2, base (0,2,0))
		fs.Add("art\\w3d\\tb\\tbunit_skl.w3d",
			hierarchyChunk("TBUNIT_SKL", { pivot("ROOTTRANSFORM", 0xFFFFFFFFu, 0, 0, 0), pivot("HIP", 0, 0, 0, 1), pivot("TORCHBONE", 1, 0, 2, 0) }));
		std::vector<std::uint8_t> bytes;
		SynthMesh body;
		body.Vertices = { { 0, 0, 0 }, { 1, 0, 0 }, { 1, 1, 0 }, { 0, 1, 0 } };
		body.Triangles = { 0, 1, 2, 0, 2, 3 };
		body.Container = "TBUNIT_SKN";
		body.Name = "BODY";
		append(bytes, meshChunk(body));
		append(bytes, hlodChunk("TBUNIT_SKN", "TBUNIT_SKL", { { "TBUNIT_SKN.BODY", 1 } }));
		fs.Add("art\\w3d\\tb\\tbunit_skn.w3d", bytes);

		// TBUNIT_WALK: 11 frames, 30 fps. TORCHBONE (pivot 2) moves along Z: frame 0 -> 0.0f, frame 5 -> 10.0f
		std::vector<float> zVals(11, 0.0f);
		for (int f = 0; f < 11; ++f)
		{
			zVals[(size_t)f] = (float)f * 2.0f;
		}
		std::vector<SynthChannel> channels;
		channels.push_back(SynthChannel{ ANIM_CHANNEL_Z, 2, 0, 1, zVals });
		std::vector<std::uint8_t> anim = rawAnimChunk("TBUNIT_WALK", "TBUNIT_SKL", 11, 30, channels);
		fs.Add("art\\w3d\\tb\\tbunit_walk.w3d", anim);

		assets.reset(new WW3DAssetManager(fs));
		drawAssets.reset(new WW3DDrawAssets(*assets));

		std::string ini =
			"DefaultModelConditionState\n  Model = TBUNIT_SKN\n  Skeleton = TBUNIT_SKL\nEnd\n"
			"IdleAnimationState\n"
			"  StateName = STATE_Idle\n"
			"  Animation = WALK\n"
			"    AnimationName = TBUNIT_WALK\n"
			"    AnimationMode = LOOP\n"
			"  End\n"
			"End\n"
			"End\n";
		W3DModelDrawModuleData *data = harness.parse(ini);
		REQUIRE(data != nullptr);
		W3DScriptedModelDraw::Options o;
		o.buildBones = false;
		draw.reset(new W3DScriptedModelDraw(*data, *drawAssets, random, nullptr, o));
		REQUIRE(draw->errors().empty());
	}
};
} // namespace

TEST_CASE("LOCAL-28: W3DLightDrawModuleData field defaults and parsing (Radius, Ambient, Diffuse, AttachToBoneInAnotherModule)")
{
	W3DLightDrawModuleData d;
	CHECK(d.m_ambient.red == 0.0f);
	CHECK(d.m_ambient.green == 0.0f);
	CHECK(d.m_ambient.blue == 0.0f);
	CHECK(d.m_diffuse.red == 0.0f);
	CHECK(d.m_diffuse.green == 0.0f);
	CHECK(d.m_diffuse.blue == 0.0f);
	CHECK(d.m_radius == 20.0f);
	CHECK(d.m_intensity == 1.0f);
	CHECK(d.m_attachToBone == "");

	objtest::World w;
	W3DLightDraw::registerClass(w.modules);
	REQUIRE(w.load(kLightObjectIni).empty());

	const ThingTemplate *tt = w.get("TorchTestObj");
	REQUIRE(tt != nullptr);

	const auto &nuggets = tt->drawModules().nuggets();
	REQUIRE(nuggets.size() == 1u);
	const auto *data = dynamic_cast<const W3DLightDrawModuleData *>(nuggets[0].data.get());
	REQUIRE(data != nullptr);

	CHECK(data->m_ambient.red == doctest::Approx(10.0f / 255.0f)); // tolerance: floating-point evaluation
	CHECK(data->m_ambient.green == doctest::Approx(5.0f / 255.0f)); // tolerance: floating-point evaluation
	CHECK(data->m_diffuse.red == doctest::Approx(255.0f / 255.0f)); // tolerance: floating-point evaluation
	CHECK(data->m_diffuse.green == doctest::Approx(128.0f / 255.0f)); // tolerance: floating-point evaluation
	CHECK(data->m_diffuse.blue == doctest::Approx(32.0f / 255.0f)); // tolerance: floating-point evaluation
	CHECK(data->m_radius == 45.0f);
	CHECK(data->m_intensity == 2.0f);
	CHECK(data->m_flickerAmplitude == 0.5f);
	CHECK(data->m_flickerFrequency == 10.0f);
	CHECK(data->m_pulseAmplitude == 0.2f);
	CHECK(data->m_pulseFrequency == 1.5f);
	CHECK(data->m_attachToBone == "TorchBone");
}

TEST_CASE("LOCAL-28: persistent dynamic lights in LightPulsePool (RW 0x004CF121 / DONOR BFME2 0x004CEF80)")
{
	LightPulsePool pool;

	// Retail ctor sets FarAttenStart = 1.0f, FarAttenEnd = radius.
	// Default radius is 20.0f: unlike transient pulses (which require radius >= 21.0f),
	// persistent lights allow 20.0f without being refused.
	int handle0 = pool.addPersistent(Coord3D{ 100.0f, 200.0f, 10.0f }, RGBColor{ 1.0f, 0.5f, 0.2f }, 20.0f);
	REQUIRE(handle0 == 0);
	CHECK(pool.lights().size() == 1u);
	CHECK(pool.lights()[0].enabled);
	CHECK(pool.lights()[0].farAttenStart == 1.0f);
	CHECK(pool.lights()[0].farAttenEnd == 20.0f);
	CHECK(pool.lights()[0].range() == 20.0f);
	CHECK(pool.lights()[0].colorNow().red == 1.0f);
	CHECK(pool.lights()[0].colorNow().green == 0.5f);

	// Step 50 times: persistent lights have increaseFrames = 0, decreaseFrames = 0
	// so they never decay or expire over time.
	for (int i = 0; i < 50; ++i)
	{
		pool.step();
	}
	CHECK(pool.lights()[0].enabled);
	CHECK(pool.lights()[0].scale() == 1.0f);
	CHECK(pool.lights()[0].range() == 20.0f);
	CHECK(pool.enabledCount() == 1u);

	// Update persistent light position, color, radius
	pool.updatePersistent(handle0, Coord3D{ 150.0f, 250.0f, 15.0f }, RGBColor{ 0.8f, 0.4f, 0.1f }, 35.0f, true);
	CHECK(pool.lights()[0].position.x == 150.0f);
	CHECK(pool.lights()[0].position.y == 250.0f);
	CHECK(pool.lights()[0].position.z == 15.0f);
	CHECK(pool.lights()[0].range() == 35.0f);
	CHECK(pool.lights()[0].colorNow().red == 0.8f);

	// Remove persistent light disables the slot
	pool.removePersistent(handle0);
	CHECK_FALSE(pool.lights()[0].enabled);
	CHECK(pool.enabledCount() == 0u);

	// Reusing slot on new addPersistent
	int handle1 = pool.addPersistent(Coord3D{ 0.0f, 0.0f, 0.0f }, RGBColor{ 0.0f, 1.0f, 0.0f }, 50.0f);
	CHECK(handle1 == handle0); // slot 0 reused
	CHECK(pool.lights()[0].enabled);
	CHECK(pool.lights()[0].range() == 50.0f);
}

TEST_CASE("LOCAL-28: slot isolation prevents aliasing between persistent lights and transient pulses")
{
	LightPulsePool pool;
	int persistentHandle = pool.addPersistent(Coord3D{ 10.0f, 20.0f, 30.0f }, RGBColor{ 1.0f, 0.5f, 0.2f }, 40.0f);
	REQUIRE(persistentHandle == 0);
	CHECK(pool.lights()[0].enabled);
	CHECK(pool.lights()[0].isPersistent);

	// Disable persistent light: enabled becomes false, but isPersistent remains true
	pool.updatePersistent(persistentHandle, Coord3D{ 10.0f, 20.0f, 30.0f }, RGBColor{ 1.0f, 0.5f, 0.2f }, 40.0f, false);
	CHECK_FALSE(pool.lights()[0].enabled);
	CHECK(pool.lights()[0].isPersistent);

	// Add transient FX pulse: must NOT reuse slot 0 because isPersistent == true
	REQUIRE(pool.add(Coord3D{ 50.0f, 60.0f, 70.0f }, RGBColor{ 0.1f, 0.2f, 0.9f }, 30.0f, 2, 4));
	REQUIRE(pool.lights().size() == 2u);
	CHECK(pool.lights()[1].enabled);
	CHECK_FALSE(pool.lights()[1].isPersistent);
	CHECK(pool.lights()[1].position.x == 50.0f);

	// Re-enable persistent light: slot 1 (transient pulse) is untouched
	pool.updatePersistent(persistentHandle, Coord3D{ 15.0f, 25.0f, 35.0f }, RGBColor{ 1.0f, 0.5f, 0.2f }, 40.0f, true);
	CHECK(pool.lights()[0].enabled);
	CHECK(pool.lights()[0].position.x == 15.0f);
	CHECK(pool.lights()[1].enabled);
	CHECK(pool.lights()[1].position.x == 50.0f);
	CHECK(pool.lights()[1].color.blue == 0.9f);
}

TEST_CASE("LOCAL-28: W3DLightDraw registers, flickers, and updates dynamic light pool")
{
	LightPulsePool pool;

	objtest::World w;
	W3DLightDraw::registerClass(w.modules);
	REQUIRE(w.load(kLightObjectIni).empty());

	const ThingTemplate *tt = w.get("TorchTestObj");
	REQUIRE(tt != nullptr);
	const auto *data = dynamic_cast<const W3DLightDrawModuleData *>(tt->drawModules().nuggets()[0].data.get());
	REQUIRE(data != nullptr);

	Thing thing(tt);
	Coord3D pos{ 10.0f, 20.0f, 5.0f };
	thing.setPosition(&pos);

	W3DLightDraw light(&thing, data);
	light.setLightPool(&pool);

	// Light registered into pool
	REQUIRE(light.lightHandle() == 0);
	CHECK(pool.enabledCount() == 1u);
	CHECK(pool.lights()[0].position.x == 10.0f);
	CHECK(pool.lights()[0].position.y == 20.0f);
	CHECK(pool.lights()[0].position.z == 5.0f);
	CHECK(pool.lights()[0].range() == 45.0f);

	// Effective color: Diffuse * the light's Intensity, LightClass's 1.0 until the first draw (RW 0x4CF121 leaves + 0xD0 alone)
	const RGBColor initialCol = light.lightColor();
	CHECK(initialCol.red == 1.0f);
	CHECK(initialCol.green == doctest::Approx(128.0f / 255.0f)); // tolerance: floating-point evaluation

	// One draw (RW 0x4CF2B5): the phase steps by 1 / LOGICFRAMES_PER_SECOND and the pool light takes the new Intensity
	const float phase0 = light.phase();
	light.doDrawModule();
	CHECK(light.phase() == phase0 + 1.0f / (float)LOGICFRAMES_PER_SECOND);
	const RGBColor flickeredCol = pool.lights()[0].colorNow();
	CHECK(flickeredCol.red == light.lightColor().red);

	// Position change. The template names AttachToBoneInAnotherModule = TorchBone, but the draw gives the light the drawable's position (RW 0x4CF2B5)
	Coord3D pos2{ 30.0f, 40.0f, 15.0f };
	thing.setPosition(&pos2);
	light.reactToTransformChange(nullptr, 0.0f);
	CHECK(pool.lights()[0].position.x == 30.0f);
	CHECK(pool.lights()[0].position.y == 40.0f);

	// Disabling light
	light.setEnabled(false);
	CHECK_FALSE(pool.lights()[0].enabled);
	CHECK(pool.enabledCount() == 0u);

	light.setEnabled(true);
	CHECK(pool.lights()[0].enabled);
	CHECK(pool.enabledCount() == 1u);
}

TEST_CASE("LOCAL-28: Ambient is kept apart from Diffuse, no fallback for a black Diffuse (RW 0x4CF18E)")
{
	LightPulsePool pool;

	objtest::World w;
	W3DLightDraw::registerClass(w.modules);
	REQUIRE(w.load(kAmbientOnlyObjectIni).empty());

	const ThingTemplate *tt = w.get("AmbientLightObj");
	REQUIRE(tt != nullptr);
	const auto *data = dynamic_cast<const W3DLightDrawModuleData *>(tt->drawModules().nuggets()[0].data.get());
	REQUIRE(data != nullptr);
	// Ambient is stored as the INI wrote it (RW 0x4CF1A0 writes module data +0xD4): 50/255
	CHECK(data->m_ambient.red == doctest::Approx(50.0f / 255.0f)); // tolerance: floating-point evaluation
	CHECK(data->m_ambient.green == doctest::Approx(100.0f / 255.0f)); // tolerance: floating-point evaluation
	CHECK(data->m_ambient.blue == doctest::Approx(200.0f / 255.0f)); // tolerance: floating-point evaluation

	Thing thing(tt);
	Coord3D pos{ 5.0f, 5.0f, 0.0f };
	thing.setPosition(&pos);

	W3DLightDraw light(&thing, data);
	light.setLightPool(&pool);

	REQUIRE(light.lightHandle() == 0);
	CHECK(light.lightRadius() == 30.0f);
	// RW 0x4CF18E keeps Ambient (+0xD4) and Diffuse (+0xE0) apart: the light the module contributes is the diffuse one, so a black
	// Diffuse is a black light - the port does not substitute Ambient for it. Retail uses Ambient too (RW 0x4CF1A0 -> Init_From_Point
	// RW 0x53F90C); that is lane LOCAL-38's rule and is not part of this port, so it is reported, never guessed.
	const RGBColor c = light.lightColor();
	CHECK(c.red == 0.0f);
	CHECK(c.green == 0.0f);
	CHECK(c.blue == 0.0f);
	CHECK(pool.lights()[0].colorNow().red == 0.0f);
	CHECK(pool.lights()[0].colorNow().green == 0.0f);
	CHECK(pool.lights()[0].colorNow().blue == 0.0f);
}

TEST_CASE("LOCAL-28: W3DLightDraw with no module data creates no light (RW 0x004CF2EC)")
{
	LightPulsePool pool;
	Thing thing(nullptr);

	W3DLightDraw lightNoData(&thing, nullptr);
	lightNoData.setLightPool(&pool);

	CHECK(lightNoData.lightRadius() == 0.0f);
	CHECK(lightNoData.lightHandle() == -1);
	CHECK(pool.lights().empty());
	CHECK(pool.enabledCount() == 0u);
}

TEST_CASE("LOCAL-28: animated bone tracking for AttachToBoneInAnotherModule (RW 0x004CF5EE -> RW 0x00672B5B -> RW 0x004B2F19)")
{
	SyntheticAnimatedTorchBearer soldier;

	objtest::World w;
	DrawServices services(*soldier.assets, w.modules, W3DLuaDrawScriptHost::Options{});
	ThingTemplate tmpl;
	tmpl.friend_setTemplateName("TorchBearerTemplate");
	std::vector<std::string> problems;
	auto d = std::make_unique<Drawable>(services, &tmpl, 1, 1, std::vector<ClientEvent::ClientModule>{}, problems);
	Coord3D thingPos{ 100.0f, 200.0f, 50.0f };
	d->setPosition(&thingPos);

	DrawEntry entry;
	entry.className = "W3DScriptedModelDraw";
	entry.kind = W3D_DRAWKIND_MODEL;
	entry.draw = std::move(soldier.draw);
	d->entries().push_back(std::move(entry));

	// Frame 0: TORCHBONE is at root(50) + HIP(1) + TORCHBONE base(0) + anim(0) = 51.0f
	Coord3D bonePos0;
	REQUIRE(d->boneWorldPosition("TORCHBONE", bonePos0));
	CHECK(bonePos0.x == doctest::Approx(100.0f)); // tolerance: floating-point evaluation
	CHECK(bonePos0.y == doctest::Approx(202.0f)); // tolerance: floating-point evaluation
	CHECK(bonePos0.z == doctest::Approx(51.0f)); // tolerance: floating-point evaluation

	// Advance animation by 5 frames (5 * 33.34 ms ~ 166.7 ms)
	// TBUNIT_WALK moves TORCHBONE by +10.0f in Z at frame 5
	d->entries()[0].draw->advance(166.7);

	Coord3D bonePos5;
	REQUIRE(d->boneWorldPosition("TORCHBONE", bonePos5));
	CHECK(bonePos5.x == doctest::Approx(100.0f)); // tolerance: floating-point evaluation
	CHECK(bonePos5.y == doctest::Approx(202.0f)); // tolerance: floating-point evaluation
	CHECK(bonePos5.z == doctest::Approx(61.0f)); // tolerance: floating-point evaluation
}

TEST_CASE("LOCAL-28: neighbouring behaviour (transient pulses from bldfx1 and draw modules notDrawnClasses)")
{
	LightPulsePool pool;
	// bldfx1 transient pulse: radius 12 < 21 is refused
	CHECK_FALSE(pool.add(Coord3D{ 0, 0, 0 }, RGBColor{ 1.0f, 0.5f, 0.0f }, 12.0f, 1, 5));
	CHECK(pool.refusedRange() == 1);

	// Valid transient pulse
	REQUIRE(pool.add(Coord3D{ 10.0f, 20.0f, 30.0f }, RGBColor{ 0.5f, 0.25f, 0.0f }, 40.0f, 1, 2));
	REQUIRE(pool.lights().size() == 1u);
	pool.step(); // increase frame
	CHECK(pool.lights()[0].enabled);
	pool.step(); // decrease frame 1
	pool.step(); // decrease frame 2 (expires)
	CHECK_FALSE(pool.lights()[0].enabled);

	// W3DDrawModules classification: W3DLightDraw is classified and listed in notDrawnClasses
	const W3DDrawClassInfo *ci = W3DDrawModules::find("W3DLightDraw");
	REQUIRE(ci != nullptr);
	CHECK(ci->kind == W3D_DRAWKIND_NOT_DRAWN);

	const auto notDrawn = W3DDrawModules::notDrawnClasses();
	CHECK(notDrawn.size() == 10u);
	bool foundLight = false;
	for (const std::string &line : notDrawn)
	{
		if (line.rfind("W3DLightDraw:", 0) == 0)
		{
			foundLight = true;
		}
	}
	CHECK(foundLight);
}

// #331 port fit: the light pulses' view cull (RW 0x0046FCF9, Spheres_Intersect; GodotFXPlayer::updateLightPulseUniforms -> fxSphereVisible). The planes
// are built the way Godot's Camera3D::get_frustum gives them (normals pointing out of the frustum, distance = n . p - d): a camera at the origin
// looking down -Z with a 90 degree field of view, near 1, far 100. A light in view is drawn; the port's first version culled it (it tested
// distance < -radius, the inward-normal convention).
TEST_CASE("LOCAL-28: a light pulse in the camera's view is drawn, one outside it is culled (Godot's outward frustum planes)")
{
	const float h = std::sqrt(0.5f);
	auto frustum = [h](float zs) {
		// zs = -1: looking down -Z; zs = +1: the mirrored camera looking down +Z
		return std::vector<FXCullPlane>{
			{ 0.0f, 0.0f, -zs, -1.0f },  // near (z = zs * 1)
			{ 0.0f, 0.0f, zs, 100.0f },  // far (z = zs * 100)
			{ -h, 0.0f, -zs * h, 0.0f }, // left
			{ h, 0.0f, -zs * h, 0.0f },  // right
			{ 0.0f, h, -zs * h, 0.0f },  // top
			{ 0.0f, -h, -zs * h, 0.0f }, // bottom
		};
	};
	const std::vector<FXCullPlane> main = frustum(-1.0f);

	CHECK(fxSphereVisible(main, 0.0f, 0.0f, -10.0f, 5.0f));   // straight ahead: drawn
	CHECK(fxSphereVisible(main, 3.0f, -2.0f, -50.0f, 1.0f));  // well inside: drawn
	CHECK(fxSphereVisible(main, -12.0f, 0.0f, -10.0f, 5.0f)); // centre just outside the left plane, the sphere reaches in: drawn
	CHECK_FALSE(fxSphereVisible(main, -30.0f, 0.0f, -10.0f, 5.0f)); // far left: culled
	CHECK_FALSE(fxSphereVisible(main, 0.0f, 0.0f, 20.0f, 5.0f));    // behind the camera: culled
	CHECK_FALSE(fxSphereVisible(main, 0.0f, 0.0f, -120.0f, 5.0f));  // past the far plane: culled
	CHECK(fxSphereVisible({}, 0.0f, 0.0f, 20.0f, 5.0f));            // no camera: nothing is culled

	// the extra frustum (set_extra_pose_frustum, planes 6..11): inside either frustum is drawn
	std::vector<FXCullPlane> both = main;
	for (const FXCullPlane &pl : frustum(1.0f))
	{
		both.push_back(pl);
	}
	CHECK(fxSphereVisible(both, 0.0f, 0.0f, 20.0f, 5.0f));  // behind the main camera, in front of the extra one
	CHECK(fxSphereVisible(both, 0.0f, 0.0f, -10.0f, 5.0f)); // in the main view
	CHECK_FALSE(fxSphereVisible(both, 0.0f, 200.0f, 0.0f, 5.0f));
}

TEST_CASE("LOCAL-28: the constructor's phase is Random_Float * 30 (RW 0x4CF15D); a draw's flicker aims at Intensity +- FlickerAmplitude from the next draw (RW 0x4CF3CF .. 0x4CF420) and the pulse adds on top (RW 0x4CF43E)")
{
	LightPulsePool pool;
	objtest::World w;
	W3DLightDraw::registerClass(w.modules);
	REQUIRE(w.load(kLightObjectIni).empty());
	const ThingTemplate *tt = w.get("TorchTestObj");
	REQUIRE(tt != nullptr);
	const auto *data = dynamic_cast<const W3DLightDrawModuleData *>(tt->drawModules().nuggets()[0].data.get());
	REQUIRE(data != nullptr);
	Thing thing(tt);
	Coord3D pos{ 10.0f, 20.0f, 5.0f };
	thing.setPosition(&pos);

	W3DLightDraw::clientRandom() = CrtRand(1); // MSVCR71's rand() from its first seed
	CrtRand mirror(1);
	W3DLightDraw light(&thing, data);
	light.setLightPool(&pool);

	const float r1 = mirror.randomFloat();
	CHECK(light.phase() == (float)((double)r1 * 30.0));
	CHECK(light.flickerCountdown() == 0.0f); // RW 0x4CF121 zeroes +0x14 / +0x18 / +0x1C
	CHECK(light.flickerStep() == 0.0f);
	CHECK(light.flickerHeight() == 0.0f);
	CHECK(light.lightIntensity() == 1.0f);

	light.doDrawModule();
	const float phase1 = (float)((double)r1 * 30.0) + 1.0f / (float)LOGICFRAMES_PER_SECOND;
	CHECK(light.phase() == phase1);
	// the countdown restarts at LOGICFRAMES_PER_SECOND / FlickerFrequency = 0.5 draws; the step covers the way from +0x1C (0) to the target in it
	const float countdown = (float)LOGICFRAMES_PER_SECOND / data->m_flickerFrequency;
	const float r2 = mirror.randomFloat();
	const double target = ((double)data->m_flickerAmplitude - (double)-data->m_flickerAmplitude) * (double)r2 + (double)-data->m_flickerAmplitude +
						  (double)data->m_intensity;
	const float step = (float)(target / (double)countdown);
	CHECK(light.flickerStep() == step);
	CHECK(light.flickerCountdown() == countdown - 1.0f);
	CHECK(light.flickerHeight() == step);
	const float pulse = data->m_pulseAmplitude * (float)std::sin((double)(data->m_pulseFrequency * phase1 * 6.2831855f));
	CHECK(light.lightIntensity() == pulse + step);
	CHECK(pool.lights()[0].colorNow().red == pulse + step); // Diffuse red 255 / 255
}

TEST_CASE("LOCAL-28: the flicker runs over LOGICFRAMES_PER_SECOND / FlickerFrequency draws and restarts; the pulse never reaches the flicker's level (+0x1C, RW 0x4CF413 / 0x4CF420)")
{
	LightPulsePool pool;
	objtest::World w;
	W3DLightDraw::registerClass(w.modules);
	REQUIRE(w.load(kSlowFlickerObjectIni).empty());
	const ThingTemplate *tt = w.get("SlowFlickerObj");
	REQUIRE(tt != nullptr);
	const auto *data = dynamic_cast<const W3DLightDrawModuleData *>(tt->drawModules().nuggets()[0].data.get());
	REQUIRE(data != nullptr);
	Thing thing(tt);

	W3DLightDraw::clientRandom() = CrtRand(1);
	CrtRand mirror(1);
	W3DLightDraw light(&thing, data);
	light.setLightPool(&pool);
	(void)mirror.randomFloat(); // the constructor's phase

	const float amp = data->m_flickerAmplitude;
	auto stepTo = [&](float from, float countdown) {
		const double target = ((double)amp - (double)-amp) * (double)mirror.randomFloat() + (double)-amp + (double)data->m_intensity - (double)from;
		return (float)(target / (double)countdown);
	};
	CHECK((float)LOGICFRAMES_PER_SECOND / data->m_flickerFrequency == 2.0f); // two draws per run

	light.doDrawModule(); // a restart: countdown 2, then 1
	const float step1 = stepTo(0.0f, 2.0f);
	CHECK(light.flickerCountdown() == 1.0f);
	CHECK(light.flickerHeight() == step1);
	CHECK(light.lightIntensity() != light.flickerHeight()); // the pulse is on the light only

	light.doDrawModule(); // no restart: the same step again, countdown 0
	const float height2 = step1 + step1;
	CHECK(light.flickerCountdown() == 0.0f);
	CHECK(light.flickerStep() == step1);
	CHECK(light.flickerHeight() == height2);

	light.doDrawModule(); // a countdown of 0 restarts (RW 0x4CF3C9: only a countdown above 0 runs on), from the level the pulse did not move
	const float step3 = stepTo(height2, 2.0f);
	CHECK(light.flickerStep() == step3);
	CHECK(light.flickerHeight() == step3 + height2);
	const float pulse3 = data->m_pulseAmplitude * (float)std::sin((double)(data->m_pulseFrequency * light.phase() * 6.2831855f));
	CHECK(light.lightIntensity() == pulse3 + (step3 + height2));
}

TEST_CASE("LOCAL-28: the module draws on the 30 Hz client step, at most once per client frame (inference S-113)")
{
	LightPulsePool pool;
	objtest::World w;
	W3DLightDraw::registerClass(w.modules);
	REQUIRE(w.load(kSteadyObjectIni).empty());
	const ThingTemplate *tt = w.get("SteadyLightObj");
	REQUIRE(tt != nullptr);
	const auto *data = dynamic_cast<const W3DLightDrawModuleData *>(tt->drawModules().nuggets()[0].data.get());
	REQUIRE(data != nullptr);
	Thing thing(tt);
	W3DLightDraw light(&thing, data);
	light.setLightPool(&pool);
	const float phase0 = light.phase();
	const float tick = 1.0f / (float)LOGICFRAMES_PER_SECOND;

	light.advance(20.0); // 20 ms: no draw yet
	CHECK(light.phase() == phase0);
	CHECK(light.lightIntensity() == 1.0f);
	light.advance(20.0); // 40 ms: one draw, Intensity 1.5 without flicker or pulse
	CHECK(light.phase() == phase0 + tick);
	CHECK(light.lightIntensity() == 1.5f);
	light.advance(500.0); // a long frame draws once
	CHECK(light.phase() == phase0 + tick + tick);
	light.advance(0.0); // and carries one step, no more
	CHECK(light.phase() == phase0 + tick + tick + tick);
	light.advance(0.0);
	CHECK(light.phase() == phase0 + tick + tick + tick);
}

TEST_CASE("LOCAL-28: a drawable this client hides hides its light and draws no module (RW 0x4CF29D)")
{
	LightPulsePool pool;
	objtest::World w;
	W3DLightDraw::registerClass(w.modules);
	REQUIRE(w.load(kSteadyObjectIni).empty());
	const ThingTemplate *tt = w.get("SteadyLightObj");
	REQUIRE(tt != nullptr);

	MemoryFileSource fs;
	WW3DAssetManager assets(fs);
	DrawServices services(assets, w.modules, W3DLuaDrawScriptHost::Options{});
	services.lightPulses = &pool;
	std::vector<std::string> problems;
	auto d = std::make_unique<Drawable>(services, tt, 1, 1, std::vector<ClientEvent::ClientModule>{}, problems);
	Coord3D at{ 40.0f, 50.0f, 6.0f };
	d->setPosition(&at);
	W3DLightDraw *light = nullptr;
	for (DrawEntry &e : d->entries())
	{
		if (e.lightDraw)
		{
			light = e.lightDraw.get();
		}
	}
	REQUIRE(light != nullptr);
	REQUIRE(light->lightHandle() == 0);
	CHECK(pool.enabledCount() == 1u);

	d->advanceAnimation(40.0);
	const float drawnPhase = light->phase();
	CHECK(light->lightIntensity() == 1.5f);
	CHECK(pool.lights()[0].position.x == 40.0f);

	d->setClientHidden(true); // this client hides the drawable (an enemy's beacon, lane CHAT-1)
	d->advanceAnimation(40.0);
	CHECK(light->isHidden());
	CHECK_FALSE(pool.lights()[0].enabled);
	CHECK(light->phase() == drawnPhase); // not drawn

	d->setClientHidden(false);
	d->advanceAnimation(40.0);
	CHECK_FALSE(light->isHidden());
	CHECK(pool.lights()[0].enabled);
	CHECK(light->phase() == drawnPhase + 1.0f / (float)LOGICFRAMES_PER_SECOND);
}

namespace
{
// a SteadyLightObj drawable (object id `id`) on the pool; `light` is its W3DLightDraw
std::unique_ptr<Drawable> steadyLightDrawable(DrawServices &services, const ThingTemplate *tt, ObjectID id, W3DLightDraw *&light)
{
	std::vector<std::string> problems;
	auto d = std::make_unique<Drawable>(services, tt, (DrawableID)id, id, std::vector<ClientEvent::ClientModule>{}, problems);
	Coord3D at{ 40.0f, 50.0f, 6.0f };
	d->setPosition(&at);
	light = nullptr;
	for (DrawEntry &e : d->entries())
	{
		if (e.lightDraw)
		{
			light = e.lightDraw.get();
		}
	}
	return d;
}
}

TEST_CASE("LOCAL-28: the presented record's stealth look and drawableHidden switch the light at once, not a client frame later (RW 0x4CF29D)")
{
	// DrawableManager::advance steps the lights before syncTransforms sets the record's look; syncStealthLook ends with the light's hidden state
	LightPulsePool pool;
	objtest::World w;
	W3DLightDraw::registerClass(w.modules);
	REQUIRE(w.load(kSteadyObjectIni).empty());
	const ThingTemplate *tt = w.get("SteadyLightObj");
	REQUIRE(tt != nullptr);

	MemoryFileSource fs;
	WW3DAssetManager assets(fs);
	DrawServices services(assets, w.modules, W3DLuaDrawScriptHost::Options{});
	services.lightPulses = &pool;
	W3DLightDraw *light = nullptr;
	auto d = steadyLightDrawable(services, tt, 1, light);
	REQUIRE(light != nullptr);
	REQUIRE(light->lightHandle() == 0);
	d->advanceAnimation(40.0);
	REQUIRE(pool.lights()[0].enabled);

	ObjectSnapshot rec;
	rec.id = 1;
	rec.stealthLook = StealthLook::LOOK_INVISIBLE; // an enemy's stealthed unit
	d->syncStealthLook(rec);
	REQUIRE(d->stealthHidden());
	CHECK(light->isHidden()); // in the same sync, before the next advance
	CHECK_FALSE(pool.lights()[0].enabled);

	rec.stealthLook = StealthLook::LOOK_VISIBLE_DETECTED; // revealed
	d->syncStealthLook(rec);
	CHECK_FALSE(light->isHidden());
	CHECK(pool.lights()[0].enabled);

	rec.stealthLook = StealthLook::LOOK_NONE;
	rec.drawableHidden = true; // in a garrison (Object::isDrawableHidden)
	d->syncStealthLook(rec);
	CHECK(light->isHidden());
	CHECK_FALSE(pool.lights()[0].enabled);
	const float phase = light->phase();
	d->advanceAnimation(40.0); // the step keeps it hidden and does not draw
	CHECK(light->isHidden());
	CHECK(light->phase() == phase);

	rec.drawableHidden = false;
	d->syncStealthLook(rec);
	CHECK_FALSE(light->isHidden());
	CHECK(pool.lights()[0].enabled);
}

TEST_CASE("LOCAL-28: a horde member's light follows the parent look it imitated this frame (RW 0x673114, RW 0x4CF29D)")
{
	LightPulsePool pool;
	objtest::World w;
	W3DLightDraw::registerClass(w.modules);
	REQUIRE(w.load(kSteadyObjectIni).empty());
	const ThingTemplate *tt = w.get("SteadyLightObj");
	REQUIRE(tt != nullptr);

	MemoryFileSource fs;
	WW3DAssetManager assets(fs);
	DrawServices services(assets, w.modules, W3DLuaDrawScriptHost::Options{});
	services.lightPulses = &pool;
	W3DLightDraw *parentLight = nullptr;
	W3DLightDraw *light = nullptr;
	auto parent = steadyLightDrawable(services, tt, 1, parentLight);
	auto member = steadyLightDrawable(services, tt, 2, light);
	REQUIRE(light != nullptr);

	ObjectSnapshot parentRec;
	parentRec.id = 1;
	parentRec.stealthLook = StealthLook::LOOK_INVISIBLE;
	ObjectSnapshot memberRec;
	memberRec.id = 2;
	memberRec.stealthParent = 1;
	memberRec.stealthLook = StealthLook::LOOK_INVISIBLE;

	// a frame as DrawableManager runs it: advance (the member's light step, then its imitation of the parent), then syncTransforms
	member->advanceAnimation(40.0);
	member->updateStealthLook(parent.get()); // the parent is still visible
	parent->syncStealthLook(parentRec);
	member->syncStealthLook(memberRec);
	CHECK_FALSE(member->stealthHidden());
	CHECK_FALSE(light->isHidden());

	member->advanceAnimation(40.0);
	member->updateStealthLook(parent.get()); // takes the parent's hidden flag
	REQUIRE(member->stealthHidden());
	member->syncStealthLook(memberRec);
	CHECK(light->isHidden()); // in this frame's sync, not at the next step
}
