// Presentation Draw modules that had no implementation at the time of this port. Direct retail facts:
// RotWK table VAs 0xBE3EC4 (BoatWake), 0xBE1798 (Laser), 0xBE3F90 (ProjectileStream); BFME2 RVAs 0x7CDEE4, 0x7CB840, 0x7CDFB0.
// Debris and Rope have no ModuleData field table in either registry. Their runtime constructors and state transitions are cited in their headers.

#include "doctest.h"

#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DBoatWakeModelDraw.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DDebrisDraw.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DDrawModules.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DLaserDraw.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DProjectileStreamDraw.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DRopeDraw.h"
#include "GameEngineDevice/Win32Device/Common/Win32BIGFileSystem.h"
#include "GameLogic/Object/RetailObjectWorld.h"
#include "ObjectTestUtil.h"
#include "RetailTestMount.h"

#include <algorithm>
#include <cmath>
#include <array>
#include <cstddef>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace
{
struct World : objtest::World
{
	World() { W3DDrawModules::registerTypedDrawModuleData(modules); }
};

struct ExpectedField
{
	const char *name;
	INIFieldParseProc parse;
	int offset;
};

void compare(const FieldParse *actual, const std::vector<ExpectedField> &expected)
{
	size_t i = 0;
	for (; i < expected.size(); ++i)
	{
		REQUIRE(actual[i].token != nullptr);
		CHECK(actual[i].token == std::string(expected[i].name));
		CHECK(actual[i].parse == expected[i].parse);
		CHECK(actual[i].userData == nullptr);
		CHECK(actual[i].offset == expected[i].offset);
	}
	CHECK(actual[i].token == nullptr);
}

template <class T>
const T *data(const ThingTemplate *t)
{
	REQUIRE(t != nullptr);
	REQUIRE(t->drawModules().nuggets().size() == 1);
	return dynamic_cast<const T *>(t->drawModules().nuggets()[0].data.get());
}
} // namespace

TEST_CASE("DRAW missing5: field tables match both retail editions' names/order/parser functions")
{
	const std::array<const char *, 5> drawNames = { "W3DBoatWakeModelDraw", "W3DDebrisDraw", "W3DLaserDraw", "W3DProjectileStreamDraw", "W3DRopeDraw" };
	for (const char *name : drawNames)
	{
		const W3DDrawClassInfo *info = W3DDrawModules::find(name);
		REQUIRE(info != nullptr);
		CHECK(info->kind == W3D_DRAWKIND_NOT_DRAWN);
	}
	const std::vector<std::string> notDrawn = W3DDrawModules::notDrawnClasses();
	CHECK(std::find(notDrawn.begin(), notDrawn.end(), "W3DLaserDraw: client endpoint and width state is ported; beam mesh is not drawn (S-7800)") != notDrawn.end());
	CHECK(std::find(notDrawn.begin(), notDrawn.end(), "W3DBoatWakeModelDraw: typed data and partial client helper state are not drawn (S-7860)") != notDrawn.end());
	CHECK(std::find(notDrawn.begin(), notDrawn.end(), "W3DDebrisDraw: typed data and partial client helper state are not drawn (S-7860)") != notDrawn.end());
	CHECK(std::find(notDrawn.begin(), notDrawn.end(), "W3DProjectileStreamDraw: typed data and partial client helper state are not drawn (S-7860)") != notDrawn.end());
	CHECK(std::find(notDrawn.begin(), notDrawn.end(), "W3DRopeDraw: typed data and partial client helper state are not drawn (S-7860)") != notDrawn.end());
	// RW 0xBE3EC4 / BFME2 RVA 0x7CDEE4, parser VAs RW 0x42EE5E / 0x42F247 and BFME2 0x42F11E / 0x42F507.
	compare(W3DBoatWakeModelDrawTables::boatWake(), {
		{ "ModelName", INI::parseAsciiString, (int)offsetof(W3DBoatWakeModelDrawModuleData, m_modelName) },
		{ "Offset", INI::parseCoord3D, (int)offsetof(W3DBoatWakeModelDrawModuleData, m_offset) }
	});
	// RW 0xBE1798 / BFME2 RVA 0x7CB840. Both direct tables have 16 rows, with no edition differences.
	const std::vector<ExpectedField> laserFields = {
		{ "NumBeams", INI::parseUnsignedInt, (int)offsetof(W3DLaserDrawModuleData, m_numBeams) },
		{ "InnerBeamWidth", INI::parseReal, (int)offsetof(W3DLaserDrawModuleData, m_innerBeamWidth) },
		{ "OuterBeamWidth", INI::parseReal, (int)offsetof(W3DLaserDrawModuleData, m_outerBeamWidth) },
		{ "InnerColor", INI::parseColorInt, (int)offsetof(W3DLaserDrawModuleData, m_innerColor) },
		{ "OuterColor", INI::parseColorInt, (int)offsetof(W3DLaserDrawModuleData, m_outerColor) },
		{ "MaxIntensityLifetime", INI::parseDurationUnsignedInt, (int)offsetof(W3DLaserDrawModuleData, m_maxIntensityLifetime) },
		{ "FadeLifetime", INI::parseDurationUnsignedInt, (int)offsetof(W3DLaserDrawModuleData, m_fadeLifetime) },
		{ "Texture", INI::parseAsciiStringVectorAppend, (int)offsetof(W3DLaserDrawModuleData, m_textures) },
		{ "ScrollRate", INI::parseReal, (int)offsetof(W3DLaserDrawModuleData, m_scrollRate) }, { "Tile", INI::parseBool, (int)offsetof(W3DLaserDrawModuleData, m_tile) },
		{ "Segments", INI::parseUnsignedInt, (int)offsetof(W3DLaserDrawModuleData, m_segments) }, { "ArcHeight", INI::parseReal, (int)offsetof(W3DLaserDrawModuleData, m_arcHeight) },
		{ "SegmentOverlapRatio", INI::parseReal, (int)offsetof(W3DLaserDrawModuleData, m_segmentOverlapRatio) },
		{ "TilingScalar", INI::parseReal, (int)offsetof(W3DLaserDrawModuleData, m_tilingScalar) },
		{ "FanWidth", INI::parseReal, (int)offsetof(W3DLaserDrawModuleData, m_fanWidth) },
		{ "Envelope", W3DLaserDrawTables::envelopeParser(), (int)offsetof(W3DLaserDrawModuleData, m_envelope) }
	};
	compare(W3DLaserDrawTables::laser(), laserFields);
	// RW 0xBE3F90 / BFME2 RVA 0x7CDFB0; parser rows are parseAsciiString, parseReal x3, parseInt.
	compare(W3DProjectileStreamDrawTables::projectileStream(), {
		{ "Texture", INI::parseAsciiString, (int)offsetof(W3DProjectileStreamDrawModuleData, m_texture) },
		{ "Width", INI::parseReal, (int)offsetof(W3DProjectileStreamDrawModuleData, m_width) },
		{ "TileFactor", INI::parseReal, (int)offsetof(W3DProjectileStreamDrawModuleData, m_tileFactor) },
		{ "ScrollRate", INI::parseReal, (int)offsetof(W3DProjectileStreamDrawModuleData, m_scrollRate) },
		{ "MaxSegments", INI::parseInt, (int)offsetof(W3DProjectileStreamDrawModuleData, m_maxSegments) }
	});
	CHECK(W3DLaserDrawTables::envelopeParser() != nullptr);
	std::ifstream bfme1(retailtest::dataDir() + "/bfme1/ini_fields.txt");
	REQUIRE(bfme1.good());
	bool foundLaser = false;
	for (std::string line; std::getline(bfme1, line);)
	{
		if (line.rfind("module Draw W3DLaserDraw ", 0) != 0)
		{
			continue;
		}
		std::istringstream tokens(line);
		std::string word;
		for (int i = 0; i < 3; ++i) tokens >> word;
		for (const ExpectedField &field : laserFields)
		{
			REQUIRE(static_cast<bool>(tokens >> word));
			CHECK(word == field.name);
		}
		CHECK_FALSE(static_cast<bool>(tokens >> word));
		foundLaser = true;
		break;
	}
	CHECK(foundLaser);
}

TEST_CASE("DRAW missing5: retail defaults, complete INI parse, and empty Debris/Rope tables")
{
	W3DBoatWakeModelDrawModuleData boatDefault;
	CHECK(boatDefault.m_modelName.empty());
	CHECK(boatDefault.m_offset.x == 0.0f);
	CHECK(boatDefault.m_offset.y == 0.0f);
	CHECK(boatDefault.m_offset.z == 0.0f);

	W3DLaserDrawModuleData laserDefault;
	CHECK(laserDefault.m_numBeams == 1u);
	CHECK(laserDefault.m_innerBeamWidth == 0.0f);
	CHECK(laserDefault.m_outerBeamWidth == 1.0f);
	CHECK(laserDefault.m_innerColor == -1);
	CHECK(laserDefault.m_outerColor == -1);
	CHECK(laserDefault.m_maxIntensityLifetime == 0u);
	CHECK(laserDefault.m_fadeLifetime == 0u);
	CHECK(laserDefault.m_textures.empty());
	CHECK(laserDefault.m_scrollRate == 0.0f);
	CHECK_FALSE(laserDefault.m_tile);
	CHECK(laserDefault.m_segments == 1u);
	CHECK(laserDefault.m_arcHeight == 0.0f);
	CHECK(laserDefault.m_segmentOverlapRatio == 0.0f);
	CHECK(laserDefault.m_tilingScalar == 1.0f);
	CHECK(laserDefault.m_fanWidth == 0.0f);
	CHECK(laserDefault.m_envelope.initialOpacity == 1.0f);
	CHECK(laserDefault.m_envelope.peakOpacity == 1.0f);
	CHECK(laserDefault.m_envelope.sustainOpacity == 1.0f);
	CHECK(laserDefault.m_envelope.elapsedFrames == 0u);
	CHECK(laserDefault.m_envelope.initialDelay == 1u);
	CHECK(laserDefault.m_envelope.attackTime == 1u);
	CHECK(laserDefault.m_envelope.decayTime == 1u);
	CHECK(laserDefault.m_envelope.sustainTime == 0xFFFFFFFFu);
	CHECK(laserDefault.m_envelope.releaseTime == 0xFFFFFFFFu);
	CHECK(laserDefault.m_envelope.state == OrnamentEnvelopeData::STATE_INITIAL_DELAY);

	W3DProjectileStreamDrawModuleData streamDefault;
	CHECK(streamDefault.m_texture.empty());
	CHECK(streamDefault.m_width == 0.0f);
	CHECK(streamDefault.m_tileFactor == 0.0f);
	CHECK(streamDefault.m_scrollRate == 0.0f);
	CHECK(streamDefault.m_maxSegments == 0);
	W3DDebrisDraw debrisDefault;
	CHECK(debrisDefault.modelColor() == -1);
	CHECK(debrisDefault.state() == W3DDebrisDraw::INITIAL);
	CHECK(debrisDefault.frames() == 0u);
	CHECK_FALSE(debrisDefault.finalStop());
	CHECK(debrisDefault.animations() == std::array<std::string, 3>{ "", "", "" });
	W3DRopeDraw ropeDefault;
	CHECK(ropeDefault.currentLength() == 0.0f);
	CHECK(ropeDefault.maxLength() == 1.0f);
	CHECK(ropeDefault.width() == 0.5f);
	CHECK(ropeDefault.color().red == 0.0f);
	CHECK(ropeDefault.color().green == 0.0f);
	CHECK(ropeDefault.color().blue == 0.0f);
	CHECK(ropeDefault.currentSpeed() == 0.0f);
	CHECK(ropeDefault.maxSpeed() == 0.0f);
	CHECK(ropeDefault.acceleration() == 0.0f);
	CHECK(ropeDefault.wobbleLength() == 1.0f);
	CHECK(ropeDefault.wobbleAmplitude() == 0.0f);
	CHECK(ropeDefault.wobbleRate() == 0.0f);
	CHECK(ropeDefault.wobblePhase() == 0.0f);
	CHECK(ropeDefault.zOffset() == 0.0f);
	CHECK(ropeDefault.segmentCount() == 0u);

	World w;
	const std::string ini =
		"Object Wake\n  Draw = W3DBoatWakeModelDraw WakeTag\n    ModelName = WakeModel\n    Offset = X:1 Y:2 Z:3\n  End\nEnd\n"
		"Object Laser\n  Draw = W3DLaserDraw LaserTag\n"
		"    NumBeams = 2\n    InnerBeamWidth = 0.25\n    OuterBeamWidth = 1.5\n"
		"    InnerColor = R:1 G:2 B:3 A:4\n    OuterColor = R:5 G:6 B:7 A:8\n"
		"    MaxIntensityLifetime = 200\n    FadeLifetime = 400\n"
		"    Texture = LaserA LaserB\n    ScrollRate = 0.5\n    Tile = Yes\n    Segments = 4\n"
		"    ArcHeight = 2\n    SegmentOverlapRatio = 0.25\n    TilingScalar = 3\n    FanWidth = 4\n"
		"    Envelope InitialOpacity = 0.0 PeakOpacity = 1.0 SustainOpacity = 0.5 InitialDelay = 200 AttackTime = 400 DecayTime = 600 SustainTime = 800 ReleaseTime = 1000\n"
		"  End\nEnd\n"
		"Object Stream\n  Draw = W3DProjectileStreamDraw StreamTag\n    Texture = StreamTex\n    Width = 2\n    TileFactor = 3\n    ScrollRate = 4\n    MaxSegments = 5\n  End\nEnd\n"
		"Object Debris\n  Draw = W3DDebrisDraw DebrisTag\n  End\nEnd\n"
		"Object Rope\n  Draw = W3DRopeDraw RopeTag\n  End\nEnd\n";
	REQUIRE(w.load(ini).empty());
	const auto *boat = data<W3DBoatWakeModelDrawModuleData>(w.get("Wake"));
	REQUIRE(boat != nullptr);
	CHECK(boat->m_modelName == "WakeModel");
	CHECK(boat->m_offset.x == 1.0f);
	CHECK(boat->m_offset.y == 2.0f);
	CHECK(boat->m_offset.z == 3.0f);
	const auto *laser = data<W3DLaserDrawModuleData>(w.get("Laser"));
	REQUIRE(laser != nullptr);
	CHECK(laser->m_numBeams == 2u);
	CHECK(laser->m_innerBeamWidth == 0.25f);
	CHECK(laser->m_outerBeamWidth == 1.5f);
	CHECK(laser->m_innerColor == static_cast<int>(GameMakeColor(1, 2, 3, 4)));
	CHECK(laser->m_outerColor == static_cast<int>(GameMakeColor(5, 6, 7, 8)));
	CHECK(laser->m_maxIntensityLifetime == 1u);
	CHECK(laser->m_fadeLifetime == 2u);
	CHECK(laser->m_textures == std::vector<std::string>{ "LaserA", "LaserB" });
	CHECK(laser->m_scrollRate == 0.5f);
	CHECK(laser->m_tile);
	CHECK(laser->m_segments == 4u);
	CHECK(laser->m_arcHeight == 2.0f);
	CHECK(laser->m_segmentOverlapRatio == 0.25f);
	CHECK(laser->m_tilingScalar == 3.0f);
	CHECK(laser->m_fanWidth == 4.0f);
	CHECK(laser->m_envelope.initialOpacity == 0.0f);
	CHECK(laser->m_envelope.peakOpacity == 1.0f);
	CHECK(laser->m_envelope.sustainOpacity == 0.5f);
	CHECK(laser->m_envelope.initialDelay == 1u);
	CHECK(laser->m_envelope.attackTime == 2u);
	CHECK(laser->m_envelope.decayTime == 3u);
	CHECK(laser->m_envelope.sustainTime == 4u);
	CHECK(laser->m_envelope.releaseTime == 5u);
	const auto *stream = data<W3DProjectileStreamDrawModuleData>(w.get("Stream"));
	REQUIRE(stream != nullptr);
	CHECK(stream->m_texture == "StreamTex");
	CHECK(stream->m_width == 2.0f);
	CHECK(stream->m_tileFactor == 3.0f);
	CHECK(stream->m_scrollRate == 4.0f);
	CHECK(stream->m_maxSegments == 5);
	CHECK(data<W3DDebrisDrawModuleData>(w.get("Debris")) != nullptr);
	CHECK(data<W3DRopeDrawModuleData>(w.get("Rope")) != nullptr);
	CHECK_FALSE(w.load("Object BadBoat\n  Draw = W3DBoatWakeModelDraw T\n    NotARetailField = 1\n  End\nEnd\n").empty());
	CHECK_FALSE(w.load("Object BadLaser\n  Draw = W3DLaserDraw T\n    NotARetailField = 1\n  End\nEnd\n").empty());
	CHECK_FALSE(w.load("Object BadDebris\n  Draw = W3DDebrisDraw T\n    NotARetailField = 1\n  End\nEnd\n").empty());
	CHECK_FALSE(w.load("Object BadStream\n  Draw = W3DProjectileStreamDraw T\n    NotARetailField = 1\n  End\nEnd\n").empty());
	CHECK_FALSE(w.load("Object BadRope\n  Draw = W3DRopeDraw T\n    NotARetailField = 1\n  End\nEnd\n").empty());
	World caseSensitive;
	REQUIRE(caseSensitive.load("Object Lowercase\n  Draw = W3DLaserDraw T\n    Envelope initialopacity = 0 End\n  End\nEnd\n").empty());
	const auto *caseData = data<W3DLaserDrawModuleData>(caseSensitive.get("Lowercase"));
	REQUIRE(caseData != nullptr);
	CHECK(caseData->m_envelope.initialOpacity == 1.0f); // BFME2 RVA 0x338E52 uses case-sensitive strcmp; unknown nested tokens are ignored.
}

TEST_CASE("DRAW missing5: client wake, debris, projectile stream, and rope state")
{
	W3DBoatWakeModelDrawModuleData boatData;
	boatData.m_offset = { 4.0f, 5.0f, 6.0f };
	W3DBoatWakeModelDraw wake(boatData);
	const float identity[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
	const Coord3D anchor = wake.wakeAnchor({ 10.0f, 20.0f, 30.0f }, identity);
	CHECK(anchor.x == 14.0f);
	CHECK(anchor.y == 25.0f);
	CHECK(anchor.z == 36.0f);
	const float quarterTurn[9] = { 0.0f, -1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f };
	const Coord3D rotatedAnchor = wake.wakeAnchor({ 10.0f, 20.0f, 30.0f }, quarterTurn);
	CHECK(rotatedAnchor.x == 5.0f);
	CHECK(rotatedAnchor.y == 24.0f);
	CHECK(rotatedAnchor.z == 36.0f);

	W3DDebrisDraw debris;
	debris.setModelName("DebrisModel", 7);
	debris.setAnimNames("Initial", "Flying", "Final");
	CHECK(debris.modelName() == "DebrisModel");
	CHECK(debris.modelColor() == 7);
	CHECK(debris.animations() == std::array<std::string, 3>{ "Initial", "Flying", "Final" });
	debris.advance(true, true);
	CHECK(debris.state() == W3DDebrisDraw::FLYING);
	CHECK(debris.animationMode() == W3DDebrisDraw::LOOP);
	debris.advance(true, false);
	debris.advance(true, false);
	debris.advance(true, false);
	CHECK(debris.frames() == 4u);
	debris.advance(false, false);
	CHECK(debris.state() == W3DDebrisDraw::FINAL);
	CHECK(debris.animationMode() == W3DDebrisDraw::ONCE);
	debris.setFinalStop(true);
	CHECK(debris.animationMode() == W3DDebrisDraw::MANUAL);

	W3DProjectileStreamDrawModuleData streamData;
	streamData.m_maxSegments = 5;
	W3DProjectileStreamDraw stream(streamData);
	const Coord3D zero{};
	const auto lines = stream.update({ { 1.0f, 0.0f, 0.0f }, { 2.0f, 0.0f, 0.0f }, { 3.0f, 0.0f, 0.0f }, zero,
		{ 4.0f, 0.0f, 0.0f }, { 5.0f, 0.0f, 0.0f }, { 6.0f, 0.0f, 0.0f } });
	REQUIRE(lines.size() == 1u);
	REQUIRE(lines[0].size() == 3u);
	CHECK(lines[0][0].x == 4.0f);
	CHECK(lines[0][1].x == 5.0f);
	CHECK(lines[0][2].x == 6.0f);
	CHECK(stream.update({ { 1.0f, 0.0f, 0.0f } }).empty());
	streamData.m_maxSegments = -1;
	W3DProjectileStreamDraw negativeMaxStream(streamData);
	CHECK(negativeMaxStream.update({ { 1.0f, 0.0f, 0.0f }, { 2.0f, 0.0f, 0.0f } }).empty());

	W3DRopeDraw rope;
	const RGBColor color{ 0.25f, 0.5f, 0.75f };
	CHECK_THROWS_AS(rope.initRopeParms(20.0f, 2.0f, color, 0.0f, 2.0f, 0.5f, {}), std::invalid_argument);
	CHECK_THROWS_AS(rope.initRopeParms(20.0f, 2.0f, color, 10.0f, 2.0f, 0.5f, { { 1.0f, 0.0f } }), std::invalid_argument);
	rope.initRopeParms(20.0f, 2.0f, color, 10.0f, 2.0f, 0.5f, { { 1.0f, 0.0f }, { 0.0f, 1.0f } });
	rope.setRopeCurLen(10.0f);
	rope.setRopeSpeed(1.0f, 2.0f, 1.0f);
	const auto first = rope.drawStep({ 10.0f, 20.0f, 30.0f });
	REQUIRE(first.size() == 2u);
	CHECK(first[0].start.x == 10.0f);
	CHECK(first[0].start.y == 20.0f);
	CHECK(first[0].start.z == 30.0f);
	CHECK(first[0].end.x == 10.0f);
	CHECK(first[0].end.y == 20.0f);
	CHECK(first[0].end.z == 25.0f);
	CHECK(first[1].end.z == 20.0f);
	CHECK(rope.wobblePhase() == 0.5f);
	CHECK(rope.zOffset() == 1.0f);
	const auto second = rope.drawStep({ 10.0f, 20.0f, 30.0f });
	REQUIRE(second.size() == 2u);
	const float deflection = 2.0f * std::sin(0.5f);
	CHECK(second[0].end.x == 10.0f + deflection);
	CHECK(second[0].end.y == 20.0f);
	CHECK(second[0].start.z == 31.0f);
	CHECK(rope.zOffset() == 3.0f);
	CHECK(rope.segmentCount() == 2u);
	// Throwing initRopeParms must not partially mutate prior valid parameters.
	CHECK_THROWS_AS(rope.initRopeParms(50.0f, 9.0f, { 1.0f, 0.0f, 0.0f }, 0.0f, 8.0f, 0.25f, {}), std::invalid_argument);
	CHECK_THROWS_AS(rope.initRopeParms(50.0f, 9.0f, { 1.0f, 0.0f, 0.0f }, 10.0f, 8.0f, 0.25f, { { 1.0f, 0.0f } }), std::invalid_argument);
	CHECK(rope.segmentCount() == 2u);
	CHECK(rope.zOffset() == 3.0f);
	const auto third = rope.drawStep({ 10.0f, 20.0f, 30.0f });
	REQUIRE(third.size() == 2u);
	CHECK(third[0].start.z == 33.0f);
	CHECK(third[0].end.z == 28.0f);
}

TEST_CASE("DRAW missing5: BFME1 data parses matching draw module tables and Envelope uses retail case-sensitive strcmp")
{
	objtest::World bfme1(true);
	W3DDrawModules::registerTypedDrawModuleData(bfme1.modules);
	const std::string err = bfme1.load(
		"Object Bfme1DrawProbe\n"
		"  Draw = W3DDebrisDraw ModuleTag_Debris\n"
		"  End\n"
		"  Draw = W3DRopeDraw ModuleTag_Rope\n"
		"  End\n"
		"  Draw = W3DProjectileStreamDraw ModuleTag_Stream\n"
		"    Texture = StreamTex.tga\n"
		"    Width = 4.0\n"
		"    TileFactor = 2.0\n"
		"    ScrollRate = 1.5\n"
		"    MaxSegments = 6\n"
		"  End\n"
		"  Draw = W3DLaserDraw ModuleTag_Laser\n"
		"    NumBeams = 2\n"
		"    Envelope = InitialOpacity 0.75 peakopacity 0.99\n"
		"  End\n"
		"End\n");
	REQUIRE_MESSAGE(err.empty(), err);
	const ThingTemplate *tmpl = bfme1.get("Bfme1DrawProbe");
	REQUIRE(tmpl != nullptr);
	CHECK(tmpl->bfme1Data());
	const W3DLaserDrawModuleData *laser = nullptr;
	for (const ThingTemplate::Nugget &n : tmpl->drawModules().nuggets())
	{
		if (n.name == "W3DLaserDraw")
		{
			laser = dynamic_cast<const W3DLaserDrawModuleData *>(n.data.get());
		}
	}
	REQUIRE(laser != nullptr);
	CHECK(laser->m_numBeams == 2u);
	CHECK(laser->m_envelope.initialOpacity == 0.75f);
	CHECK(laser->m_envelope.peakOpacity == 1.0f); // RW 0x0073A74B / BFME2 0x00738E52 use case-sensitive strcmp
}

TEST_CASE("DRAW missing5: retail templates parse in RotWK 2.01 and BFME2 1.06 when installs are available")
{
	retailtest::Mount *rotwk = retailtest::pureMount();
	retailtest::Mount *bfme2 = retailtest::bfme2Mount();
	if (!rotwk || !bfme2)
	{
		retailtest::printSkip("DRAW missing5 retail templates");
		return;
	}
	REQUIRE_MESSAGE(rotwk->fs != nullptr, rotwk->error);
	REQUIRE_MESSAGE(bfme2->fs != nullptr, bfme2->error);
	auto checkWorld = [](Win32BIGFileSystem &fs) {
		RetailObjectWorld world(fs);
		std::string error;
		REQUIRE_MESSAGE(world.load(&error), error);
			const std::array<const char *, 5> targetClasses = { "W3DBoatWakeModelDraw", "W3DDebrisDraw", "W3DLaserDraw", "W3DProjectileStreamDraw", "W3DRopeDraw" };
			for (const char *name : targetClasses)
			{
				CHECK(std::none_of(world.report().errors.begin(), world.report().errors.end(), [name](const SubsystemLoadReport::FileError &reportError) {
					return reportError.file.find(name) != std::string::npos || reportError.message.find(name) != std::string::npos;
				}));
			}
		const ModuleFactory::ModuleTemplate *boat = world.modules().findModuleTemplate("W3DBoatWakeModelDraw", MODULETYPE_DRAW);
		const ModuleFactory::ModuleTemplate *debris = world.modules().findModuleTemplate("W3DDebrisDraw", MODULETYPE_DRAW);
		const ModuleFactory::ModuleTemplate *laser = world.modules().findModuleTemplate("W3DLaserDraw", MODULETYPE_DRAW);
		const ModuleFactory::ModuleTemplate *stream = world.modules().findModuleTemplate("W3DProjectileStreamDraw", MODULETYPE_DRAW);
		const ModuleFactory::ModuleTemplate *rope = world.modules().findModuleTemplate("W3DRopeDraw", MODULETYPE_DRAW);
		REQUIRE(boat != nullptr);
		REQUIRE(debris != nullptr);
		REQUIRE(laser != nullptr);
		REQUIRE(stream != nullptr);
		REQUIRE(rope != nullptr);
		CHECK(boat->typed);
		CHECK(debris->typed);
		CHECK(laser->typed);
		CHECK(stream->typed);
		CHECK(rope->typed);
	};
	checkWorld(*rotwk->fs);
	checkWorld(*bfme2->fs);
}
