// OpenBFME. GPL-3.0. Both editions: RotWK table RW 0xBE3EC4; BFME2 table 0x00BCDEE4.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DBoatWakeModelDraw.h"

#include <cstddef>

namespace
{
#define BOAT_WAKE_ROW(name, parse, member) { name, parse, nullptr, (int)offsetof(W3DBoatWakeModelDrawModuleData, member) }
// Retail order: ModelName (RW parse 0x42EE5E, BFME2 parse 0x0042F11E, data +0x08), then Offset
// (RW parse 0x42F247, BFME2 parse 0x0042F507, data +0x0C). Both editions have the same rows and zero/empty defaults.
const FieldParse kBoatWakeFields[] = {
	BOAT_WAKE_ROW("ModelName", INI::parseAsciiString, m_modelName),
	BOAT_WAKE_ROW("Offset", INI::parseCoord3D, m_offset),
	{ nullptr, nullptr, nullptr, 0 }
};
#undef BOAT_WAKE_ROW
} // namespace

void W3DBoatWakeModelDrawModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kBoatWakeFields);
}

namespace W3DBoatWakeModelDrawTables
{
const FieldParse *boatWake() { return kBoatWakeFields; }
}

Coord3D W3DBoatWakeModelDraw::wakeAnchor(const Coord3D &position, const float basis[9]) const
{
	return { position.x + basis[0] * m_data.m_offset.x + basis[1] * m_data.m_offset.y + basis[2] * m_data.m_offset.z,
		position.y + basis[3] * m_data.m_offset.x + basis[4] * m_data.m_offset.y + basis[5] * m_data.m_offset.z,
		position.z + basis[6] * m_data.m_offset.x + basis[7] * m_data.m_offset.y + basis[8] * m_data.m_offset.z };
}
