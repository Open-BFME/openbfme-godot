// OpenBFME. GPL-3.0. Both editions: RotWK field table RW 0xBE1798; BFME2 1.06 table RVA 0x7CB840.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DLaserDraw.h"

#include <cstddef>
#include <cstring>

namespace
{
// RW 0x0073A74B (calls RW 0x00A3CF40 -> msvcr71!strcmp on every token including "End" at RW 0x0073A985) and
// BFME2 0x00738E52 (calls BFME2 0x00A291C6 -> msvcr71!strcmp): both retail binaries use case-sensitive strcmp
// for Envelope sub-tokens.
void parseLaserEnvelope(INI *ini, void *, void *store, const void *)
{
	auto *env = static_cast<OrnamentEnvelopeData *>(store);
	env->elapsedFrames = 0;
	env->state = OrnamentEnvelopeData::STATE_INITIAL_DELAY;
	for (const char *tok = ini->getNextTokenOrNull(); tok != nullptr; tok = ini->getNextTokenOrNull())
	{
		if (std::strcmp(tok, "End") == 0)
		{
			break;
		}
		if (std::strcmp(tok, "InitialOpacity") == 0)
			INI::parseReal(ini, nullptr, &env->initialOpacity, nullptr);
		else if (std::strcmp(tok, "PeakOpacity") == 0)
			INI::parseReal(ini, nullptr, &env->peakOpacity, nullptr);
		else if (std::strcmp(tok, "SustainOpacity") == 0)
			INI::parseReal(ini, nullptr, &env->sustainOpacity, nullptr);
		else if (std::strcmp(tok, "InitialDelay") == 0)
			INI::parseDurationUnsignedInt(ini, nullptr, &env->initialDelay, nullptr);
		else if (std::strcmp(tok, "AttackTime") == 0)
			INI::parseDurationUnsignedInt(ini, nullptr, &env->attackTime, nullptr);
		else if (std::strcmp(tok, "DecayTime") == 0)
			INI::parseDurationUnsignedInt(ini, nullptr, &env->decayTime, nullptr);
		else if (std::strcmp(tok, "SustainTime") == 0)
			INI::parseDurationUnsignedInt(ini, nullptr, &env->sustainTime, nullptr);
		else if (std::strcmp(tok, "ReleaseTime") == 0)
			INI::parseDurationUnsignedInt(ini, nullptr, &env->releaseTime, nullptr);
	}
}

#define LASER_ROW(name, parse, member) { name, parse, nullptr, (int)offsetof(W3DLaserDrawModuleData, member) }
// Exact table order in BFME2 RVA 0x7CB840 and RotWK RW 0xBE1798. Both contain the same tokens and data offsets:
// NumBeams (+0x20), InnerBeamWidth (+0x10), OuterBeamWidth (+0x14), InnerColor (+0x08), OuterColor (+0x0C),
// MaxIntensityLifetime (+0x24), FadeLifetime (+0x28), Texture (+0x2C), ScrollRate (+0x18), Tile (+0x1C),
// Segments (+0x38), ArcHeight (+0x3C), SegmentOverlapRatio (+0x40), TilingScalar (+0x44), FanWidth (+0x48), Envelope (+0x4C).
// Generic parser VAs: RW 0x42ECB2 / 0x42ED00 / 0x42F13E / 0x73A429 / 0x42E59E / 0x42E558;
// BFME2 0x0042EF72 / 0x0042EFC0 / 0x0042F3FE / 0x00738B30 / 0x0042E896 / 0x0042E850. Envelope: RW 0x73A74B / BFME2 0x00738E52.
const FieldParse kLaserFields[] = {
	LASER_ROW("NumBeams", INI::parseUnsignedInt, m_numBeams),
	LASER_ROW("InnerBeamWidth", INI::parseReal, m_innerBeamWidth),
	LASER_ROW("OuterBeamWidth", INI::parseReal, m_outerBeamWidth),
	LASER_ROW("InnerColor", INI::parseColorInt, m_innerColor),
	LASER_ROW("OuterColor", INI::parseColorInt, m_outerColor),
	LASER_ROW("MaxIntensityLifetime", INI::parseDurationUnsignedInt, m_maxIntensityLifetime),
	LASER_ROW("FadeLifetime", INI::parseDurationUnsignedInt, m_fadeLifetime),
	LASER_ROW("Texture", INI::parseAsciiStringVectorAppend, m_textures),
	LASER_ROW("ScrollRate", INI::parseReal, m_scrollRate),
	LASER_ROW("Tile", INI::parseBool, m_tile),
	LASER_ROW("Segments", INI::parseUnsignedInt, m_segments),
	LASER_ROW("ArcHeight", INI::parseReal, m_arcHeight),
	LASER_ROW("SegmentOverlapRatio", INI::parseReal, m_segmentOverlapRatio),
	LASER_ROW("TilingScalar", INI::parseReal, m_tilingScalar),
	LASER_ROW("FanWidth", INI::parseReal, m_fanWidth),
	LASER_ROW("Envelope", parseLaserEnvelope, m_envelope),
	{ nullptr, nullptr, nullptr, 0 }
};
#undef LASER_ROW
} // namespace

W3DLaserDrawModuleData::W3DLaserDrawModuleData()
{
	m_envelope.elapsedFrames = 0;
	m_envelope.state = OrnamentEnvelopeData::STATE_INITIAL_DELAY;
}

void W3DLaserDrawModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kLaserFields);
}

namespace W3DLaserDrawTables
{
const FieldParse *laser() { return kLaserFields; }
INIFieldParseProc envelopeParser() { return parseLaserEnvelope; }
}

bool W3DLaserDraw::syncFromUpdate(LaserUpdate &update)
{
	if (!update.isDirty())
	{
		return false;
	}
	m_state.start = update.startPos();
	m_state.end = update.endPos();
	m_state.width = update.widthScalar();
	++m_state.updateCount;
	update.setDirty(false);
	return true;
}
