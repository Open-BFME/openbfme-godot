// OpenBFME. GPL-3.0.
// See W3DBuffDraw.h.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DBuffDraw.h"

#include <cstddef>

namespace
{
// RW 0xBE318C, the binary's order
const FieldParse kW3DBuffDrawFields[] = {
	{ "ModelName", INI::parseAsciiString, nullptr, (int)offsetof(W3DBuffDrawModuleData, m_modelName) },
	{ "PreDraw", INI::parseBool, nullptr, (int)offsetof(W3DBuffDrawModuleData, m_preDraw) },
	{ nullptr, nullptr, nullptr, 0 }
};
} // namespace

void W3DBuffDrawModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kW3DBuffDrawFields);
}
