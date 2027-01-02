// OpenBFME. GPL-3.0. Both editions: RotWK table RW 0xBE3F90; BFME2 table RVA 0x7CDFB0.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DProjectileStreamDraw.h"

#include <cstddef>

namespace
{
// Retail order/offsets in RW 0xBE3F90 and BFME2 RVA 0x7CDFB0: Texture +0x08, Width +0x0C,
// TileFactor +0x10, ScrollRate +0x14, MaxSegments +0x18. Parser VAs RW 0x42EE5E / 0x42ED00 / 0x42EC5E;
// BFME2 0x0042F11E / 0x0042EFC0 / 0x0042EF56.
#define STREAM_ROW(name, parse, member) { name, parse, nullptr, (int)offsetof(W3DProjectileStreamDrawModuleData, member) }
const FieldParse kProjectileStreamFields[] = {
	STREAM_ROW("Texture", INI::parseAsciiString, m_texture),
	STREAM_ROW("Width", INI::parseReal, m_width),
	STREAM_ROW("TileFactor", INI::parseReal, m_tileFactor),
	STREAM_ROW("ScrollRate", INI::parseReal, m_scrollRate),
	STREAM_ROW("MaxSegments", INI::parseInt, m_maxSegments),
	{ nullptr, nullptr, nullptr, 0 }
};
#undef STREAM_ROW

bool zero(const Coord3D &point)
{
	return point.x == 0.0f && point.y == 0.0f && point.z == 0.0f;
}
} // namespace

void W3DProjectileStreamDrawModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kProjectileStreamFields);
}

namespace W3DProjectileStreamDrawTables
{
const FieldParse *projectileStream() { return kProjectileStreamFields; }
}

std::vector<W3DProjectileStreamLine> W3DProjectileStreamDraw::update(const std::vector<Coord3D> &points)
{
	m_lines.clear();
	size_t first = 0;
	if (m_data.m_maxSegments != 0)
	{
		const int retailStart = static_cast<int>(points.size()) - m_data.m_maxSegments;
		first = retailStart < 0 ? 0u : static_cast<size_t>(retailStart);
		if (first > points.size())
		{
			m_lines.clear();
			return m_lines;
		}
	}
	W3DProjectileStreamLine line;
	for (size_t i = first; i < points.size(); ++i)
	{
		if (zero(points[i]))
		{
			if (line.size() > 1)
			{
				m_lines.push_back(std::move(line));
			}
			line.clear();
		}
		else
		{
			line.push_back(points[i]);
		}
	}
	if (line.size() > 1)
	{
		m_lines.push_back(std::move(line));
	}
	return m_lines;
}
