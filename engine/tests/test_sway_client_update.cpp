// OpenBFME. GPL-3.0.
// Unit tests for SwayClientUpdate (RotWK RW 0x652730 / 0x65BA63; BFME2 Tier-A 0x004C908B / 0x004C9125 / 0x004C923B).

#include "doctest.h"

#include "GameLogic/Locomotor.h"
#include "ObjectTestUtil.h"

#include "CombatTestUtil.h"
#include "LogicTestUtil.h"
#include "GameClient/ClientEvents.h"
#include "GameClient/Drawable.h"
#include "GameClient/DrawableManager.h"
#include "GameClient/LogicSnapshot.h"
#include "GameClient/SwayClientUpdate.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DDrawServices.h"
#include "GameLogic/Module/StructureToppleUpdate.h"
#include "GameLogic/ScriptEngine/ScriptEngine.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"
#include "Libraries/WWVegas/WWMath/matrix3d.h"

#include <cmath>

namespace
{
const char *kSwayIni = R"(
Object TestSwayTree
  KindOf = IMMOBILE SHRUBBERY
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 100
  End
  ClientUpdate = SwayClientUpdate ModuleTag_Sway
  End
End
)";

struct StubClientRandom : W3DDrawRandom
{
	int value(int lo, int) override { return lo; }
	float real(float lo, float hi) override { return 0.5f * (lo + hi); }
};

SwayClientUpdate *findSway(Drawable &d)
{
	for (const std::unique_ptr<DrawableModule> &m : d.clientModules())
	{
		if (auto *s = dynamic_cast<SwayClientUpdate *>(m.get()))
		{
			return s;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("SwayClientUpdate: registers, computes deterministic zero-randomness sway, rotates instanceMatrix, and stops on dead/burned or stopSway")
{
	combattest::CombatWorld world("");
	SwayClientUpdate::registerClass(world.w.modules);
	REQUIRE(world.w.load(kSwayIni, INI_LOAD_OVERWRITE, "sway.ini").empty());

	ArchiveW3DFileSource source(world.w.fx.fsys);
	WW3DAssetManager assets(source);
	DrawableManager drawables(assets, *world.logic);
	ClientEventRecorder recorder(*world.logic);
	world.logic->setClientHooks(&recorder);

	Object *tree = world.unit("TestSwayTree", 'A', 100.0f, 100.0f);
	REQUIRE(tree != nullptr);
	drawables.applyEvents(recorder.take());
	Drawable *draw = drawables.findByObject(tree->getID());
	REQUIRE(draw != nullptr);

	SwayClientUpdate *sway = findSway(*draw);
	REQUIRE(sway != nullptr);
	CHECK(sway->isSwaying() == true);
	CHECK(sway->curVersion() == -1);

	ScriptEngine::BreezeInfo breeze;
	breeze.direction = 0.0f;
	breeze.intensity = 0.25f;
	breeze.lean = 0.125f;
	breeze.breezePeriod = 2;
	breeze.randomness = 0.0f;
	breeze.breezeVersion = 1;

	StubClientRandom clientRng;
	Matrix3D instance;

	// First update initializes sway (version 1) and applies step 1 even if visible is false.
	CHECK(sway->clientUpdate(breeze, 0.0f, false, false, instance, clientRng, 2) == true);
	CHECK(sway->curVersion() == 1);
	CHECK(sway->directionX() == 0.0f);
	CHECK(sway->directionY() == 1.0f);
	CHECK(sway->curAngleLimit() == 0.25f);
	CHECK(sway->leanAngle() == 0.125f);
	const float expectedDelta = (1.0f / 4.0f) * SwayClientUpdate::kTwoPi;
	CHECK(sway->curDelta() == expectedDelta);
	CHECK(sway->curValue() == expectedDelta);
	const float expectedAngle1 = std::sin(expectedDelta) * 0.25f + 0.125f;
	CHECK(sway->curAngle() == expectedAngle1);
	// Pure Y rotation (directionX == 0, directionY == 1): Row[0][0] == cos(expectedAngle1), Row[0][2] == sin(expectedAngle1).
	CHECK(instance.Row[0][0] == std::cos(expectedAngle1));
	CHECK(instance.Row[0][2] == std::sin(expectedAngle1));

	// Invisible on subsequent frame with unchanged breeze version -> skipped.
	const float prevAngle = sway->curAngle();
	CHECK(sway->clientUpdate(breeze, 0.0f, false, false, instance, clientRng, 2) == false);
	CHECK(sway->curAngle() == prevAngle);

	// Visible on next frame with stopOnDeadOrBurned == true -> updates once and stops swaying.
	CHECK(sway->clientUpdate(breeze, 0.0f, true, true, instance, clientRng, 2) == true);
	CHECK(sway->isSwaying() == false);
	CHECK(sway->clientUpdate(breeze, 0.0f, true, false, instance, clientRng, 2) == false);
	world.logic->setClientHooks(nullptr);
}

TEST_CASE("SwayClientUpdate: breeze version change resets phase when randomness is 0 and stopSway halts immediately")
{
	SwayClientUpdateModuleData data;
	SwayClientUpdate sway(nullptr, &data);
	StubClientRandom clientRng;
	Matrix3D instance;

	ScriptEngine::BreezeInfo breeze;
	breeze.direction = 0.0f;
	breeze.intensity = 0.25f;
	breeze.lean = 0.0f;
	breeze.breezePeriod = 1;
	breeze.randomness = 0.0f;
	breeze.breezeVersion = 1;

	CHECK(sway.clientUpdate(breeze, 0.0f, true, false, instance, clientRng, 4) == true);
	CHECK(sway.curValue() == (1.0f / 4.0f) * SwayClientUpdate::kTwoPi);

	// Advance version with randomness == 0: phase resets to 0 before advancing by one step.
	breeze.breezeVersion = 2;
	CHECK(sway.clientUpdate(breeze, 0.0f, true, false, instance, clientRng, 4) == true);
	CHECK(sway.curVersion() == 2);
	CHECK(sway.curValue() == (1.0f / 4.0f) * SwayClientUpdate::kTwoPi);

	sway.stopSway();
	CHECK(sway.isSwaying() == false);
	CHECK(sway.clientUpdate(breeze, 0.0f, true, false, instance, clientRng, 4) == false);

	// Non-positive breezePeriod does not advance m_curVersion or freeze sway.
	SwayClientUpdate fresh(nullptr, &data);
	ScriptEngine::BreezeInfo badBreeze = breeze;
	badBreeze.breezePeriod = 0;
	badBreeze.breezeVersion = 5;
	CHECK(fresh.clientUpdate(badBreeze, 0.0f, true, false, instance, clientRng, 4) == false);
	CHECK(fresh.curVersion() == -1);
}

TEST_CASE("SwayClientUpdate: Drawable::getPresentationPose composes swayMatrix and ToppleUpdate stops swaying via STOP_SWAY")
{
	const char *kToppleSwayIni = R"(
Object TestToppleSwayTree
  KindOf = IMMOBILE SHRUBBERY
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 100
  End
  Behavior = ToppleUpdate ModuleTag_Topple
    ToppleFX = None
  End
  ClientUpdate = SwayClientUpdate ModuleTag_Sway
  End
End
)";
	combattest::CombatWorld world("");
	SwayClientUpdate::registerClass(world.w.modules);
	REQUIRE(world.w.load(kToppleSwayIni, INI_LOAD_OVERWRITE, "topple_sway.ini").empty());

	ArchiveW3DFileSource source(world.w.fx.fsys);
	WW3DAssetManager assets(source);
	DrawableManager drawables(assets, *world.logic);
	ClientEventRecorder recorder(*world.logic);
	world.logic->setClientHooks(&recorder);

	Object *tree = world.unit("TestToppleSwayTree", 'A', 100.0f, 100.0f);
	REQUIRE(tree != nullptr);
	drawables.applyEvents(recorder.take());
	Drawable *draw = drawables.findByObject(tree->getID());
	REQUIRE(draw != nullptr);
	SwayClientUpdate *sway = findSway(*draw);
	REQUIRE(sway != nullptr);
	CHECK(sway->isSwaying() == true);

	// Apply a known sway step and verify Drawable::getPresentationPose reflects swayMatrix().
	ScriptEngine::BreezeInfo breeze;
	breeze.direction = 0.0f;
	breeze.intensity = 0.25f;
	breeze.lean = 0.125f;
	breeze.breezePeriod = 2;
	breeze.randomness = 0.0f;
	breeze.breezeVersion = 1;
	StubClientRandom clientRng;
	REQUIRE(sway->clientUpdate(breeze, draw->getOrientation(), true, false, draw->swayMatrix(), clientRng, 2) == true);
	draw->setHasSwayXform(true);

	float poseBasis[9]{};
	Coord3D posePos{};
	draw->getPresentationPose(poseBasis, posePos);
	CHECK(poseBasis[0] == draw->swayMatrix().Row[0][0]);
	CHECK(poseBasis[2] == draw->swayMatrix().Row[0][2]);
	CHECK(poseBasis[8] == draw->swayMatrix().Row[2][2]);

	// Trigger ToppleUpdate::applyTopplingForce and verify STOP_SWAY halts swaying on the drawable.
	ToppleUpdate *topple = nullptr;
	for (const std::unique_ptr<BehaviorModule> &m : tree->modules())
	{
		if (auto *t = dynamic_cast<ToppleUpdate *>(m.get()))
		{
			topple = t;
			break;
		}
	}
	REQUIRE(topple != nullptr);
	const Coord3D dir{ 1.0f, 0.0f, 0.0f };
	topple->applyTopplingForce(&dir, 1.0f, 0u);

	const std::vector<ClientEvent> evs = recorder.take();
	int stopCount = 0;
	for (const ClientEvent &ev : evs)
	{
		if (ev.kind == ClientEvent::STOP_SWAY && ev.object == tree->getID())
		{
			++stopCount;
		}
	}
	CHECK(stopCount == 1);

	drawables.applyEvents(evs);
	CHECK(sway->isSwaying() == false);

	world.logic->setClientHooks(nullptr);
}

TEST_CASE("SwayClientUpdate: with a physics part the pose is interpolated x sway x physics (docs/MAINLOOP.md 6.5)")
{
	objtest::World w;
	REQUIRE(w.load("Object TestSwayingVehicle\n  Geometry = BOX\n  GeometryMajorRadius = 15.0\n  GeometryMinorRadius = 8.0\n  GeometryHeight = 8.0\nEnd\n").empty());
	const ThingTemplate *tt = w.get("TestSwayingVehicle");
	REQUIRE(tt != nullptr);
	ArchiveW3DFileSource source(w.fx.fsys);
	WW3DAssetManager assets(source);
	W3DLuaDrawScriptHost::Options hostOptions;
	DrawServices services(assets, w.modules, hostOptions);
	// a slope along both axes, so that the vehicle pitches and rolls
	services.groundHeight = [](float x, float y, Coord3D *normal) -> float {
		if (normal)
		{
			*normal = Coord3D{ -0.36f, -0.48f, 0.8f };
		}
		return 0.45f * x + 0.6f * y;
	};
	std::vector<std::string> problems;
	Drawable d(services, tt, (DrawableID)2, (ObjectID)20, {}, problems);
	REQUIRE(problems.empty());
	LocomotorTemplate loco;
	loco.m_appearance = LOCO_WHEELS_FOUR;
	loco.m_hasSuspension = true;
	loco.m_pitchStiffness = 0.2f;
	loco.m_rollStiffness = 0.2f;
	loco.m_pitchDamping = 0.1f;
	loco.m_rollDamping = 0.1f;
	loco.m_uniformAxialDamping = 0.8f;
	loco.m_accelerationPitchLimit = 0.35f;
	loco.m_maximumWheelExtension = -5.0f;
	loco.m_bounceAmount = 0.1f;
	loco.m_maxSpeed = 50.0f;
	ObjectSnapshot snap;
	snap.id = 20;
	snap.tmpl = tt;
	snap.position = Coord3D{ 50.0f, 50.0f, 52.5f };
	snap.previousPos = Coord3D{ 45.0f, 50.0f, 50.25f };
	snap.moveSpeed = 30.0f;
	snap.locomotorTemplate = &loco;
	Drawable::SyncPrep prep;
	d.prepareSync(snap, 1, 0.0, false, prep);
	d.commitSync(prep);
	for (int i = 0; i < 5; ++i)
	{
		d.applyPhysicsXform(snap, prep.pose);
	}
	REQUIRE(d.hasPhysicsXform());
	const PhysicsXformInfo info = d.lastPhysicsInfo();
	REQUIRE(info.m_totalPitch != 0.0f); // tolerance: a precondition only, a zero angle would commute with the sway; the pose itself is compared exactly below
	REQUIRE(info.m_totalRoll != 0.0f); // tolerance: a precondition only, a zero angle would commute with the sway; the pose itself is compared exactly below

	// a quarter turn about X as the sway: exact, and it commutes with neither the pitch nor the yaw
	Matrix3D &sway = d.swayMatrix();
	sway.Row[1][1] = 0.0f;
	sway.Row[1][2] = -1.0f;
	sway.Row[2][1] = 1.0f;
	sway.Row[2][2] = 0.0f;
	d.setHasSwayXform(true); // no new physics step is needed for the pose to take the sway

	Matrix3D expected; // the object faces +X: its interpolated basis is the identity, so interpolated x sway = sway
	for (int r = 0; r < 3; ++r)
	{
		for (int c = 0; c < 3; ++c)
		{
			expected.Row[r][c] = sway.Row[r][c];
		}
	}
	expected.Row[0][3] = d.getPosition()->x;
	expected.Row[1][3] = d.getPosition()->y;
	expected.Row[2][3] = d.getPosition()->z;
	expected.Translate(Vector3(0.0f, 0.0f, info.m_totalZ));
	expected.Rotate_Y(info.m_totalPitch);
	expected.Rotate_X(-info.m_totalRoll);
	expected.Rotate_Z(info.m_totalYaw);

	float basis[9]{};
	Coord3D position{};
	d.getPresentationPose(basis, position);
	for (int r = 0; r < 3; ++r)
	{
		for (int c = 0; c < 3; ++c)
		{
			CHECK(basis[r * 3 + c] == expected.Row[r][c]);
		}
	}
	CHECK(position.x == expected.Row[0][3]);
	CHECK(position.y == expected.Row[1][3]);
	CHECK(position.z == expected.Row[2][3]);
}

TEST_CASE("SwayClientUpdate: the sway steps once per 30 Hz client frame, however often the picture is drawn")
{
	combattest::CombatWorld world("");
	SwayClientUpdate::registerClass(world.w.modules);
	REQUIRE(world.w.load(kSwayIni, INI_LOAD_OVERWRITE, "sway.ini").empty());
	ArchiveW3DFileSource source(world.w.fx.fsys);
	WW3DAssetManager assets(source);
	DrawableManager drawables(assets, *world.logic);
	ClientEventRecorder recorder(*world.logic);
	world.logic->setClientHooks(&recorder);
	Object *tree = world.unit("TestSwayTree", 'A', 100.0f, 100.0f);
	REQUIRE(tree != nullptr);
	drawables.applyEvents(recorder.take());
	Drawable *draw = drawables.findByObject(tree->getID());
	REQUIRE(draw != nullptr);
	SwayClientUpdate *sway = findSway(*draw);
	REQUIRE(sway != nullptr);
	world.logic->scriptEngine().setSway(0.0f, 0.25f, 0.0f, 10, 0.0f); // no randomness
	const std::shared_ptr<const LogicSnapshot> snap = LogicSnapshot::build(*world.logic, nullptr, false, 0);
	REQUIRE(snap.get() != nullptr);

	// the first picture takes the breeze and makes the first step
	drawables.syncTransforms(*snap, 0.0, false);
	const float step = sway->curDelta();
	CHECK(step == (1.0f / (30.0f * 10.0f)) * 6.28318530718f); // a period of 10 s at 30 steps a second
	float expected = step;
	CHECK(sway->curValue() == expected);

	// pictures without time between them, and three of a 120 Hz display (25 ms, under a client frame), make none
	drawables.advance(0.0);
	drawables.syncTransforms(*snap, 0.0, false);
	const float angle = sway->curAngle();
	for (int i = 0; i < 3; ++i)
	{
		drawables.advance(1000.0 / 120.0);
		drawables.syncTransforms(*snap, 0.0, false);
	}
	CHECK(sway->curValue() == expected);
	CHECK(sway->curAngle() == angle);

	// the fourth ends the client frame: one step; a further second at 120 Hz makes 30
	drawables.advance(1000.0 / 120.0);
	drawables.syncTransforms(*snap, 0.0, false);
	expected += step;
	CHECK(sway->curValue() == expected);
	for (int i = 0; i < 120; ++i)
	{
		drawables.advance(1000.0 / 120.0);
		drawables.syncTransforms(*snap, 0.0, false);
	}
	for (int i = 0; i < 30; ++i)
	{
		expected += step;
	}
	CHECK(sway->curValue() == expected);
	world.logic->setClientHooks(nullptr);
}
