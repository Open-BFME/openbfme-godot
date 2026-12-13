// OpenBFME. GPL-3.0.
// PartTheHeavensUpdate + FunctionCurve + ProjectedShadowManager tests (both editions; RW 0x8B022E / BFME2 0x4ACBB3).
#include "doctest.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/SnapshotXfer.h"
#include "CombatTestUtil.h"
#include "HudTestUtil.h"
#include "GameClient/LiveFX.h"
#include "IniTestUtil.h"
#include "GameClient/FXPlayback.h"
#include "Common/FunctionCurve.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameClient/ProjectedShadowManager.h"
#include "GameLogic/Module/PartTheHeavensUpdate.h"
#include "GameLogic/Object/Object.h"

namespace
{
const char kPartHeavensIni[] =
	"Object TestPartHeavens\n"
	"  KindOf = INERT IMMOBILE\n"
	"  Behavior = PartTheHeavensUpdate HeavensTag\n"
	"    Texture = EXSunRay\n"
	"    Color = R:255 G:200 B:100\n"
	"    Radius = FCurve\n"
	"      InPadding = HOLD\n"
	"      OutPadding = HOLD\n"
	"      Key = T:0 V:10\n"
	"      Key = T:4 V:50\n"
	"    End\n"
	"    Opacity = FCurve\n"
	"      InPadding = HOLD\n"
	"      OutPadding = HOLD\n"
	"      Key = T:0 V:1.0\n"
	"      Key = T:4 V:0.0\n"
	"    End\n"
	"    Angle = 90\n"
	"  End\n"
	"End\n";
} // namespace

TEST_CASE("part the heavens: samples FunctionCurve radius/angle/opacity, updates ProjectedShadowManager, and round-trips xfer in both editions")
{
	for (GameEdition edition : { GameEdition::RotWK201, GameEdition::BFME2_106 })
	{
		combattest::CombatWorld w(kPartHeavensIni);
		w.logic->setEdition(edition);
		CAPTURE(gameEditionName(edition));

		Object *obj = w.unit("TestPartHeavens", 'A', 200.0f, 200.0f);
		REQUIRE(obj != nullptr);
		auto *mod = dynamic_cast<PartTheHeavensUpdate *>(obj->findModule("PartTheHeavensUpdate"));
		REQUIRE(mod != nullptr);

		// Frame 0 (elapsed == 0): creates emitter and samples t = 0
		mod->update();
		REQUIRE(mod->shadow() != nullptr);
		CHECK(w.logic->projectedShadows().shadows().size() == 1);
		CHECK(mod->currentRadius() == doctest::Approx(20.0f)); // tolerance: Hermite curve float evaluation
		CHECK(mod->currentOpacity() == 255);
		CHECK(mod->shadow()->m_58->m_sizeX == doctest::Approx(20.0f)); // tolerance: float decal size
		CHECK(mod->shadow()->m_58->m_angle == doctest::Approx(1.5707963f).epsilon(1e-4f)); // tolerance: deg-to-rad conversion
		CHECK(mod->shadow()->m_5c->m_angle == doctest::Approx(-1.5707963f).epsilon(1e-4f)); // tolerance: negated child angle

		initest::Fixture files;
		FXPlayback playback(files.fsys, RandomAlgorithm::RotWK_GameDat_LCG);
		const Shadow &shadow = *mod->shadow();
		playback.addProjectedShadow(shadow);
		REQUIRE(playback.decals().size() == 2);
		CHECK(playback.decals()[0].desc.name == "EXSunRay");
		CHECK(playback.decals()[0].desc.shader == 1);
		CHECK(playback.decals()[0].desc.yaw == -playback.decals()[1].desc.yaw);
		CHECK(playback.decals()[0].opacityAt(17) == 255);
		playback.clearProjectedDecals();
		CHECK(playback.decals().empty());

		// Advance to t = 4: radius = 2 * 50 = 100, opacity = 0
		w.frames(4);
		CHECK(mod->currentRadius() == doctest::Approx(100.0f)); // tolerance: Hermite curve float evaluation
		CHECK(mod->currentOpacity() == 0);

		// xfer round-trip
		const std::uint32_t expectedStart = mod->startFrame();
		XferSave save;
		mod->xfer(save);
		REQUIRE(!save.data().empty());
		XferLoad load(save.data());
		mod->xfer(load);
		CHECK(mod->startFrame() == expectedStart);
		Object *other = w.unit("TestPartHeavens", 'A', 300.0f, 300.0f);
		REQUIRE(other);
		auto *fresh = dynamic_cast<PartTheHeavensUpdate *>(other->findModule("PartTheHeavensUpdate"));
		REQUIRE(fresh);
		REQUIRE(fresh->shadow() == nullptr);
		XferLoad reload(save.data());
		fresh->xfer(reload);
		REQUIRE(fresh->shadow());
		CHECK(fresh->shadow()->m_child1.m_sizeX == mod->currentRadius());
		CHECK(fresh->shadow()->m_opacity == 0);
		CHECK(w.logic->projectedShadows().shadows().size() == 2);
	}
}

TEST_CASE("PartTheHeavensUpdate xfer legacy v1: loads a real UnportedUpdateModule payload and rejects v3")
{
	combattest::CombatWorld w(kPartHeavensIni);
	Object *obj = w.unit("TestPartHeavens", 'A', 100.0f, 100.0f);
	REQUIRE(obj != nullptr);
	auto *mod = dynamic_cast<PartTheHeavensUpdate *>(obj->findModule("PartTheHeavensUpdate"));
	REQUIRE(mod != nullptr);

	UnportedUpdateModule legacy(obj, nullptr, MODULEINTERFACE_UPDATE);
	legacy.update();
	XferSave v1Save;
	legacy.xfer(v1Save);
	REQUIRE(!v1Save.data().empty());
	CHECK(v1Save.data().front() == 1);

	XferLoad v1Load(v1Save.data());
	mod->xfer(v1Load);
	CHECK(v1Load.atEnd());
	CHECK(mod->startFrame() == 0u);

	XferSave v2Save;
	mod->xfer(v2Save);
	std::vector<std::uint8_t> future = v2Save.data();
	REQUIRE(!future.empty());
	CHECK(future.front() == 2);
	future.front() = 3;
	XferLoad bad(future);
	CHECK_THROWS_AS(mod->xfer(bad), XferException);
}

TEST_CASE("FunctionCurve preserves explicit tangents and uses the same scalar and keyed INI conversion")
{
	FunctionCurve curve;
	const float flat = 0.0f;
	curve.addKey(0, 0, &flat, &flat);
	curve.addKey(1, 1);
	CHECK(curve.m_keys[0].m_inTangent == 0.0f);
	CHECK(curve.m_keys[0].m_outTangent == 0.0f);
	CHECK(curve(0.5f) == 0.375f);

	initest::Fixture files;
	const FieldParse fields[] = {
		{ "Value", FunctionCurve::parseFunctionCurve, nullptr, 0 },
		{ nullptr, nullptr, nullptr, 0 }
	};
	files.env.blocks.registerBlock("Curve", [&](INI *ini) { ini->initFromINI(&curve, fields); });
	REQUIRE(initest::loadError(files.env, "scalar.ini", "Curve\n Value = 16777219\nEnd\n").empty());
	const float scalar = curve(0);
	CHECK(scalar == 16777218.0f);
	REQUIRE(initest::loadError(files.env, "key.ini", "Curve\n Value = FCurve\n Key = T:0 V:16777219\n End\nEnd\n").empty());
	CHECK(curve(0) == scalar);
}

TEST_CASE("PartTheHeavensUpdate retail: live playback submits the two children once per presented frame")
{
	if (!hudtest::haveWorld("PartTheHeavensUpdate live decals"))
	{
		return;
	}
	auto &shared = hudtest::shared();
	hudtest::Rig rig(shared);
	FXPlayback playback(*shared.mount->fs, RandomAlgorithm::RotWK_GameDat_LCG);
	REQUIRE(playback.loadRetailData().empty());
	LiveFX fx(*rig.game, playback);
	const auto context = shared.world->enterContext();
	const ThingTemplate *source = nullptr;
	for (const auto *tt : shared.world->things().templates())
	{
		if (hudtest::hasNugget(*tt, "PartTheHeavensUpdate"))
		{
			source = tt;
			break;
		}
	}
	REQUIRE(source);
	CAPTURE(source->getName());
	Object *owner = rig.make(source->getName(), 1500, 1500);
	const auto id = owner->getID();
	rig.game->advance(0.2);
	owner = rig.logic().findObjectByID(id);
	REQUIRE(owner);
	auto *mod = dynamic_cast<PartTheHeavensUpdate *>(owner->findModule("PartTheHeavensUpdate"));
	REQUIRE(mod);
	REQUIRE(mod->shadow());
	for (int frame = 0; frame < 2; ++frame)
	{
		fx.updateAttachedSystems();
		int count = 0;
		for (const auto &decal : playback.decals())
		{
			if (decal.projected && decal.desc.name == mod->shadow()->m_texture)
			{
				CHECK(decal.desc.size == mod->currentRadius());
				CHECK(decal.opacityAt(playback.clientFrame()) == mod->currentOpacity());
				++count;
			}
		}
		CHECK(count == 2);
	}
}

TEST_CASE("FunctionCurve cycle offsets wrap negative time and reject unrepresentable indices")
{
	FunctionCurve c;
	c.addKey(0, 1);
	c.addKey(1, 3);
	c.m_inPadding = c.m_outPadding = CurvePadding::CYCLE_OFFSET;
	CHECK(c(-0.5f) == 0.0f);
	CHECK(c(1.5f) == 4.0f);
	CHECK_THROWS_WITH(c(1.0e30f), "FunctionCurve cycle index out of range");
}
