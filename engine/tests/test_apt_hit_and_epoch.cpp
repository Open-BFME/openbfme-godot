// OpenBFME unit tests. GPL-3.0.
// Presentation-only APT hit-test AABB/cache and visualEpoch invalidation tests (zero retail files required).
// Covers:
// 1. AptButtonInst::hitTest pre-resolved HitRecord AABB fast-reject + exact triangle parity (including concave L-shape mesh
//    where a point lies inside the AABB but outside every triangle).
// 2. AptInput::hitTestButtons button/query cache invalidation on Apt::visualEpoch(), setInputFloor, setProperty, and unloadLevel.
// 3. Apt::visualEpoch() and WindowManager::visualEpoch() stay stable across zero-step sub-frame updates and advance on mutations.
// 4. Apt::buildRenderList O(1) per-file export index matches component placeholder detection.

#include "doctest.h"
#include "AptPlayerTestUtil.h"

#include "GameClient/GUI/AptGadgetLayer.h"
#include "GameClient/GUI/ShellServices.h"
#include "GameClient/GUI/WindowManager.h"
#include "Libraries/Source/Apt/AptButtonInst.h"
#include "Libraries/Source/Apt/AptRenderList.h"

#include <limits>

using namespace apttest;

namespace
{
// Movie with a concave L-shaped button mesh (vertices in [0, 20] x [0, 20], missing the upper-right [10, 20] x [0, 10] quadrant)
// placed at (50, 50) -> stage AABB [50, 70] x [50, 70], concave notch at stage [60, 70] x [50, 60].
TestMovie makeConcaveButtonMovie()
{
	TestMovie m;
	const std::uint32_t shape = m.addShape(0, 0, 20, 20, 1);
	m.addCharacter(0);
	const std::uint32_t shapeId = m.addCharacter(shape);
	// L-shape made of 4 triangles covering [0,10]x[0,20] and [10,20]x[10,20]:
	const std::vector<float> verts = {
		0.0f, 0.0f,   // 0
		10.0f, 0.0f,  // 1
		10.0f, 10.0f, // 2
		20.0f, 10.0f, // 3
		20.0f, 20.0f, // 4
		0.0f, 20.0f,  // 5
	};
	const std::vector<std::uint16_t> tris = {
		0, 1, 2,
		0, 2, 5,
		2, 4, 5,
		2, 3, 4,
	};
	const std::uint32_t button = m.addButtonMesh({ { 1, shapeId }, { 8, shapeId } }, {}, verts, tris);
	const std::uint32_t buttonId = m.addCharacter(button);
	TestMovie::Place p = placeChar(buttonId, 1, "lbtn");
	p.flags |= APT_PLACE_HASMATRIX;
	p.translation[0] = 50.0f;
	p.translation[1] = 50.0f;
	m.setRootFrames({ { m.addPlaceItem(p) } });
	return m;
}
} // namespace

TEST_CASE("apt hitTest: pre-resolved AABB reject and exact concave triangle hit parity")
{
	TestMovie movie = makeConcaveButtonMovie();
	PlayerFx fx;
	REQUIRE(fx.load(0, "Concave", movie));
	fx.step();
	AptButtonInst *btn = fx.at("lbtn")->asButton();
	REQUIRE(btn != nullptr);

	// Inside vertical leg [50, 60] x [50, 70] -> hit
	CHECK(btn->hitTest(55.0f, 55.0f));
	CHECK(fx.apt->input().hitTestButtons(55.0f, 55.0f) == btn);
	// Inside horizontal leg [60, 70] x [60, 70] -> hit
	CHECK(btn->hitTest(65.0f, 65.0f));
	CHECK(fx.apt->input().hitTestButtons(65.0f, 65.0f) == btn);
	// Inside local AABB [50, 70] x [50, 70], but inside the concave cutout [60, 70] x [50, 60] -> miss
	CHECK_FALSE(btn->hitTest(65.0f, 55.0f));
	CHECK(fx.apt->input().hitTestButtons(65.0f, 55.0f) == nullptr);
	// Outside AABB -> miss
	CHECK_FALSE(btn->hitTest(49.0f, 55.0f));
	CHECK_FALSE(btn->hitTest(71.0f, 65.0f));
	CHECK(fx.apt->input().hitTestButtons(10.0f, 10.0f) == nullptr);

	// Repeat query hits cache with identical result, then setProperty("_visible", false) invalidates cache cleanly.
	CHECK(fx.apt->input().hitTestButtons(55.0f, 55.0f) == btn);
	const std::uint64_t epochBeforeHide = fx.apt->visualEpoch();
	CHECK(btn->setProperty("_visible", AptValue::boolean(false)));
	CHECK(fx.apt->visualEpoch() == epochBeforeHide + 1);
	CHECK(fx.apt->input().hitTestButtons(55.0f, 55.0f) == nullptr);

	// Re-show and test inputFloor cache invalidation.
	CHECK(btn->setProperty("_visible", AptValue::boolean(true)));
	CHECK(fx.apt->input().hitTestButtons(55.0f, 55.0f) == btn);
	fx.apt->input().setInputFloor(1);
	CHECK(fx.apt->input().hitTestButtons(55.0f, 55.0f) == nullptr);
	fx.apt->input().setInputFloor(-1);
	CHECK(fx.apt->input().hitTestButtons(55.0f, 55.0f) == btn);

	// Unloading level invalidates cache and drops button pointers safely.
	CHECK(fx.apt->unloadLevel(0));
	CHECK(fx.apt->input().hitTestButtons(55.0f, 55.0f) == nullptr);
}

TEST_CASE("apt visualEpoch: stays unchanged on sub-frame updates and advances on steps and WindowManager mutations")
{
	MemorySource src;
	TestMovie level0;
	level0.addCharacter(0);
	level0.setRootFrames({ {} });
	src.add("AptLevel0", level0);
	TestMovie idle = makeConcaveButtonMovie();
	src.add("Idle", idle);
	RecordingShellServices svc;
	WindowManager wm(src, svc);
	wm.init();
	const int slot = wm.loadAptWindow("Apt\\", "Idle.apt", true, -1, 1);
	REQUIRE(slot == 1);
	wm.update(34);
	REQUIRE(wm.isAptWindowLoaded(slot));

	const std::uint64_t aptE0 = wm.apt().visualEpoch();
	const std::uint64_t wmE0 = wm.visualEpoch();
	// Sub-frame update (4 ms < 33 ms per frame): 0 APT steps, neither epoch advances.
	wm.update(4);
	CHECK(wm.lastAptSteps() == 0);
	CHECK(wm.apt().visualEpoch() == aptE0);
	CHECK(wm.visualEpoch() == wmE0);

	// Another sub-frame update still stays below 33 ms.
	wm.update(4);
	CHECK(wm.lastAptSteps() == 0);
	CHECK(wm.apt().visualEpoch() == aptE0);
	CHECK(wm.visualEpoch() == wmE0);

	// Stepping past 33 ms advances both epochs by exactly one frame step.
	wm.update(30);
	CHECK(wm.lastAptSteps() == 1);
	CHECK(wm.apt().visualEpoch() == aptE0 + 1);
	CHECK(wm.visualEpoch() == wmE0 + 1);

	// WindowManager text/bind/visibility mutations bump visualEpoch; identical text does not.
	const std::uint64_t wmE1 = wm.visualEpoch();
	wm.setAptText("Status", "Ready");
	CHECK(wm.visualEpoch() == wmE1 + 1);
	wm.setAptText("Status", "Ready");
	CHECK(wm.visualEpoch() == wmE1 + 1);
	wm.setAptText("Status", "Updated");
	CHECK(wm.visualEpoch() == wmE1 + 2);
	wm.bindAptText("DefaultBound", "Hello", [](const std::string &) {});
	CHECK(wm.visualEpoch() == wmE1 + 3);

	const std::uint64_t aptE2 = wm.apt().visualEpoch();
	REQUIRE(wm.setAptVisible(slot, "lbtn", false));
	CHECK(wm.apt().visualEpoch() == aptE2 + 1);
	CHECK(wm.apt().input().hitTestButtons(55.0f, 55.0f) == nullptr);
}

TEST_CASE("apt hitTest: NaN triangle vertex does not poison AABB of valid triangles")
{
	TestMovie m;
	const std::uint32_t shape = m.addShape(0, 0, 20, 20, 1);
	m.addCharacter(0);
	const std::uint32_t shapeId = m.addCharacter(shape);
	const std::vector<float> verts = {
		0.0f, 0.0f,   // 0 (will be set to NaN in-memory after AptFile parse)
		5.0f, 0.0f,   // 1
		5.0f, 5.0f,   // 2
		10.0f, 10.0f, // 3 (valid triangle second)
		30.0f, 10.0f, // 4
		10.0f, 30.0f, // 5
	};
	const std::vector<std::uint16_t> tris = { 0, 1, 2, 3, 4, 5 };
	const std::uint32_t button = m.addButtonMesh({ { 1, shapeId }, { 8, shapeId } }, {}, verts, tris);
	const std::uint32_t buttonId = m.addCharacter(button);
	m.setRootFrames({ { m.addPlaceItem(placeChar(buttonId, 1, "nanbtn")) } });

	PlayerFx fx;
	REQUIRE(fx.load(0, "NanBtn", m));
	fx.step();
	AptButtonInst *btn = fx.at("nanbtn")->asButton();
	REQUIRE(btn != nullptr);

	// Inject a NaN first vertex into a copy of the parsed button character and re-run setup().
	const float nanVal = std::numeric_limits<float>::quiet_NaN();
	auto mutatedFile = std::make_shared<AptFile>(*btn->charRef().file);
	REQUIRE(buttonId == 2u);
	REQUIRE(mutatedFile->characters.size() == 3u);
	REQUIRE(mutatedFile->characters[buttonId].button != nullptr);
	auto mutatedBtn = std::make_shared<AptButtonInfo>(*mutatedFile->characters[buttonId].button);
	mutatedBtn->vertices[0] = nanVal;
	mutatedFile->characters[buttonId].button = mutatedBtn;
	btn->setup(AptCharRef{ mutatedFile, &mutatedFile->characters[buttonId] });

	CHECK(btn->hitTest(15.0f, 15.0f));
	CHECK_FALSE(btn->hitTest(25.0f, 25.0f));
	CHECK_FALSE(btn->hitTest(nanVal, 15.0f));
}

TEST_CASE("apt visualEpoch: AptTextInst setOwn and AptSpriteInst reorderChild bump epoch")
{
	TestMovie m;
	const std::uint32_t font = m.addFont("Arial", {});
	m.addCharacter(0);
	const std::uint32_t fontId = m.addCharacter(font);
	const std::uint32_t text = m.addEditText("Initial", "", 0, 14.0f, fontId);
	const std::uint32_t shape = m.addShape(0, 0, 10, 10, 1);
	const std::uint32_t textId = m.addCharacter(text);
	const std::uint32_t shapeId = m.addCharacter(shape);
	m.setRootFrames({ {
		m.addPlaceItem(placeChar(textId, 1, "label")),
		m.addPlaceItem(placeChar(shapeId, 2, "box")),
	} });

	PlayerFx fx;
	REQUIRE(fx.load(0, "TextEpoch", m));
	fx.step();
	AptCharacterInst *label = fx.at("label");
	AptCharacterInst *box = fx.at("box");
	REQUIRE(label != nullptr);
	REQUIRE(box != nullptr);

	const std::uint64_t e0 = fx.apt->visualEpoch();
	label->setOwn("text", AptValue::string("Changed"));
	CHECK(fx.apt->visualEpoch() == e0 + 1);
	label->setOwn("textColor", AptValue::integer(0x112233));
	CHECK(fx.apt->visualEpoch() == e0 + 2);
	label->setOwn("variable", AptValue::string("v"));
	CHECK(fx.apt->visualEpoch() == e0 + 3);

	fx.apt->level(0)->reorderChild(box, 5);
	CHECK(fx.apt->visualEpoch() == e0 + 4);
}

TEST_CASE("apt findNativePlaceholder: matches buildRenderList exactly and respects visibility")
{
	TestMovie m;
	const std::uint32_t shape = m.addShape(4.0f, 6.0f, 104.0f, 86.0f, 1);
	m.addCharacter(0);
	const std::uint32_t shapeId = m.addCharacter(shape);
	const std::uint32_t sprite = m.addSprite({ { m.addPlaceItem(placeChar(shapeId, 1)) } });
	const std::uint32_t spriteId = m.addCharacter(sprite);

	TestMovie::Place p = placeChar(spriteId, 1, "radarClip");
	p.flags |= APT_PLACE_HASMATRIX;
	p.translation[0] = 30.0f;
	p.translation[1] = 40.0f;
	m.setRootFrames({ { m.addPlaceItem(p) } });

	PlayerFx fx;
	REQUIRE(fx.load(0, "RadarClip", m));
	fx.step();
	AptCharacterInst *clip = fx.at("radarClip");
	REQUIRE(clip != nullptr);
	clip->setOwn("_type", AptValue::string("AptPalantir::RenderRadar"));

	AptRenderList list;
	fx.apt->buildRenderList(list);
	const AptRenderCommand *ref = nullptr;
	for (const AptRenderCommand &c : list.commands)
	{
		if (c.kind == AptRenderCommand::Kind::Placeholder && c.nativeTag && c.symbolName == "AptPalantir::RenderRadar")
		{
			ref = &c;
			break;
		}
	}
	REQUIRE(ref != nullptr);

	AptMatrix foundM;
	float foundBounds[4] = {};
	REQUIRE(fx.apt->findNativePlaceholder("AptPalantir::RenderRadar", foundM, foundBounds));
	CHECK(foundM.a == ref->matrix.a);
	CHECK(foundM.b == ref->matrix.b);
	CHECK(foundM.c == ref->matrix.c);
	CHECK(foundM.d == ref->matrix.d);
	CHECK(foundM.tx == ref->matrix.tx);
	CHECK(foundM.ty == ref->matrix.ty);
	CHECK(foundBounds[0] == ref->bounds[0]);
	CHECK(foundBounds[1] == ref->bounds[1]);
	CHECK(foundBounds[2] == ref->bounds[2]);
	CHECK(foundBounds[3] == ref->bounds[3]);

	// Hiding the clip makes both buildRenderList and findNativePlaceholder skip it.
	CHECK(clip->setProperty("_visible", AptValue::boolean(false)));
	CHECK_FALSE(fx.apt->findNativePlaceholder("AptPalantir::RenderRadar", foundM, foundBounds));
	CHECK_FALSE(fx.apt->findNativePlaceholder("Missing::Symbol", foundM, foundBounds));
}

TEST_CASE("apt gadget layer: hidden screen owner windows do not mark gadgets active")
{
	MemorySource src;
	TestMovie level0;
	level0.addCharacter(0);
	level0.setRootFrames({ {} });
	src.add("AptLevel0", level0);
	RecordingShellServices svc;
	WindowManager wm(src, svc);
	GadgetSkinData skins;
	AptGadgetLayer layer(wm, src, skins);
	wm.init();

	CHECK_FALSE(layer.hasActiveContent());
	CHECK_FALSE(wm.hasActiveGadgets());

	// Creating a hidden screen owner window (as AptScreen does for Palantir.apt) must keep hasActiveContent() false.
	GameWindow *owner = layer.createOwnerWindow(nullptr, "Palantir.apt");
	REQUIRE(owner != nullptr);
	CHECK(owner->winIsHidden());
	CHECK_FALSE(layer.hasActiveContent());
	CHECK_FALSE(wm.hasActiveGadgets());

	// Showing a window marks gadgets active; hiding it returns to false.
	owner->winHide(false);
	CHECK(layer.hasActiveContent());
	CHECK(wm.hasActiveGadgets());
	owner->winHide(true);
	CHECK_FALSE(layer.hasActiveContent());
	CHECK_FALSE(wm.hasActiveGadgets());

	layer.destroyOwnerWindow(owner);
}
