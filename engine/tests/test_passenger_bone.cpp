// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "CombatTestUtil.h"
#include "W3DDrawTestUtil.h"
#include "W3dSynth.h"
#include "GameClient/ClientEvents.h"
#include "GameClient/DrawableManager.h"
#include "GameClient/LogicSnapshot.h"
#include "GameLogic/Locomotor.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DDrawServices.h"

namespace
{
class PassengerRandom : public W3DDrawRandom
{
public:
	int value(int lo, int) override { return lo; }
	float real(float lo, float) override { return lo; }
};
} // namespace

TEST_CASE("Passenger follows the animated bone even when its drawable was created first")
{
	using namespace w3dsynth;
	MemoryFileSource fs;
	fs.Add("art\\w3d\\tb\\tbunit_skl.w3d",
		hierarchyChunk("TBUNIT_SKL", { pivot("ROOTTRANSFORM", 0xFFFFFFFFu, 0, 0, 0), pivot("SEAT", 0, 0, 2, 3) }));
	SynthMesh body;
	body.Container = "TBUNIT_SKN";
	body.Name = "BODY";
	body.Vertices = { { 0, 0, 0 }, { 1, 0, 0 }, { 1, 1, 0 } };
	body.Triangles = { 0, 1, 2 };
	auto bytes = meshChunk(body);
	append(bytes, hlodChunk("TBUNIT_SKN", "TBUNIT_SKL", { { "TBUNIT_SKN.BODY", 1 } }));
	fs.Add("art\\w3d\\tb\\tbunit_skn.w3d", bytes);
	fs.Add("art\\w3d\\tb\\tbunit_walk.w3d",
		rawAnimChunk("TBUNIT_WALK", "TBUNIT_SKL", 4, 30, { SynthChannel{ ANIM_CHANNEL_Z, 1, 0, 1, { 0, 2, 4, 6 } } }));

	combattest::CombatWorld world;
	WW3DAssetManager assets(fs);
	WW3DDrawAssets models(assets);
	PassengerRandom random;
	drawtest::Harness harness;
	auto *data = harness.parse(R"ini(DefaultModelConditionState
 Model = TBUNIT_SKN
 Skeleton = TBUNIT_SKL
End
IdleAnimationState
 Animation = WALK
  AnimationName = TBUNIT_WALK
  AnimationMode = LOOP
 End
End
End
)ini");
	REQUIRE_MESSAGE(data, harness.error);
	DrawableManager manager(assets, *world.logic);
	ClientEventRecorder recorder(*world.logic);
	world.logic->setClientHooks(&recorder);
	Object *rider = world.unit("Swordsman", 'A', 100, 100);
	Object *carrier = world.unit("Swordsman", 'A', 200, 300);
	world.logic->setClientHooks(nullptr);
	REQUIRE(rider);
	REQUIRE(carrier);
	manager.applyEvents(recorder.take());
	Drawable *passenger = manager.findByObject(rider->getID());
	Drawable *host = manager.findByObject(carrier->getID());
	REQUIRE(passenger);
	REQUIRE(host);
	DrawEntry entry;
	entry.kind = W3D_DRAWKIND_MODEL;
	entry.className = "W3DScriptedModelDraw";
	entry.draw = std::make_unique<W3DScriptedModelDraw>(*data, models, random, nullptr, W3DScriptedModelDraw::Options{});
	REQUIRE(entry.draw->errors().empty());
	host->entries().push_back(std::move(entry));
	LogicSnapshot snap = *LogicSnapshot::build(*world.logic, nullptr, false, 0);
	// The static carrier has no locomotor. Only the ship below steps
	// physics on this client frame.
	for (auto &record : snap.objects)
	{
		if (record.id == carrier->getID()) record.locomotorTemplate = nullptr;
	}
	snap.riderAttachments.push_back({ rider->getID(), carrier->getID(), "SEAT" });
	SUBCASE("Serial sync") { manager.setParallelSync(false); }
	SUBCASE("Parallel preparation") { manager.setParallelSync(true); }
	for (int frame = 0; frame < 2; ++frame)
	{
		if (frame) host->entries().back().draw->advance(34.0);
		manager.syncTransforms(snap, 0.0, false);
		Coord3D bone{};
		REQUIRE(host->boneWorldPosition("SEAT", bone));
		CHECK(bone.z == 3.0f + 2.0f * frame);
		const auto pos = passenger->getPresentationPosition();
		CHECK(pos.x == bone.x);
		CHECK(pos.y == bone.y);
		CHECK(pos.z == bone.z);
		CHECK(rider->getPosition()->x == 100.0f);
	}
	// A ship has its own roll, pitch and height. Add a local sway to make
	// the difference from the orientation-only query explicit as well.
	LocomotorTemplate ship;
	ship.m_appearance = LOCO_SHIP;
	for (auto &record : snap.objects)
	{
		if (record.id == carrier->getID()) record.locomotorTemplate = &ship;
	}
	host->swayMatrix().Rotate_X(0.5f);
	host->setHasSwayXform(true);
	manager.syncTransforms(snap, 0.0, false);
	REQUIRE(host->hasPhysicsXform());
	float basis[9];
	Coord3D origin;
	host->getPresentationPose(basis, origin);
	const auto shown = passenger->getPresentationPosition();
	// The animated seat is at (0, 2, 5) on the second frame.
	CHECK(shown.x == origin.x + (2.0f * basis[1] + 5.0f * basis[2]));
	CHECK(shown.y == origin.y + (2.0f * basis[4] + 5.0f * basis[5]));
	CHECK(shown.z == origin.z + (2.0f * basis[7] + 5.0f * basis[8]));
	CHECK(rider->getPosition()->x == 100.0f);
	// The client may receive a tick with PASSENGER but no flail before
	// SPLATTED. Do not blend to idle. A cancelled throw must still flush.
	snap.riderAttachments.front().releaseGravity = 64.0f;
	manager.syncTransforms(snap, 0.0, false);
	recorder.modelConditionChanged(*rider, ModelCondition::indexOf("PASSENGER"), true);
	recorder.modelConditionChanged(*rider, ModelCondition::indexOf("STUNNED_FLAILING"), true);
	recorder.flushModelConditions(*rider);
	manager.applyEvents(recorder.take());
	CHECK_FALSE(passenger->modelConditionsDirty());
	recorder.modelConditionChanged(*rider, ModelCondition::indexOf("STUNNED_FLAILING"), false);
	recorder.flushModelConditions(*rider);
	manager.applyEvents(recorder.take());
	CHECK(passenger->modelConditionsDirty());
	manager.syncTransforms(snap, 0.0, false);
	CHECK(passenger->modelConditionsDirty());
	snap.riderAttachments.front().bone = "NO_SEAT";
	manager.syncTransforms(snap, 0.0, false);
	CHECK_FALSE(passenger->modelConditionsDirty());
	manager.syncTransforms(snap, 0.0, false);
	CHECK(passenger->getPresentationPosition().x == 100.0f);
	const auto defects = manager.report().dataDefects;
	const auto missing = defects.find(std::string("unverified passenger bone NO_SEAT on ") + host->getTemplate()->getName());
	REQUIRE(missing != defects.end());
	CHECK(missing->second == 1);
	snap.riderAttachments.clear();
	manager.syncTransforms(snap, 0.0, false);
	CHECK(passenger->getPresentationPosition().x == 100.0f);
}
