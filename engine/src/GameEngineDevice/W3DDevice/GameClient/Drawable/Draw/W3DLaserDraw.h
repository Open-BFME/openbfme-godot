// OpenBFME. GPL-3.0. Module-data ctor RW 0x4C917B / BFME2 0x004C9A6F; field tables RW 0xBE1798 / BFME2 RVA 0x7CB840.
// Its endpoints and width come from GameClient::LaserUpdate.

#pragma once

#include "Common/INI.h"
#include "Common/INIDataTypes.h"
#include "Common/Module.h"
#include "GameClient/LaserUpdate.h"
#include "GameLogic/Module/FadeAndDieOrnamentUpdate.h"

#include <string>
#include <vector>

class W3DLaserDrawModuleData : public ModuleData
{
public:
	W3DLaserDrawModuleData();
	static void buildFieldParse(MultiIniFieldParse &p);

	unsigned m_numBeams = 1;
	float m_innerBeamWidth = 0.0f;
	float m_outerBeamWidth = 1.0f;
	int m_innerColor = -1;
	int m_outerColor = -1;
	unsigned m_maxIntensityLifetime = 0;
	unsigned m_fadeLifetime = 0;
	std::vector<std::string> m_textures;
	float m_scrollRate = 0.0f;
	bool m_tile = false;
	unsigned m_segments = 1;
	float m_arcHeight = 0.0f;
	float m_segmentOverlapRatio = 0.0f;
	float m_tilingScalar = 1.0f;
	float m_fanWidth = 0.0f;
	OrnamentEnvelopeData m_envelope;
};

namespace W3DLaserDrawTables
{
const FieldParse *laser();
INIFieldParseProc envelopeParser();
}

struct W3DLaserBeamState
{
	Coord3D start{ 0.0f, 0.0f, 0.0f };
	Coord3D end{ 0.0f, 0.0f, 0.0f };
	float width = 0.0f;
	unsigned updateCount = 0;
};

// Client presentation mirror of LaserUpdate. Geometry construction remains at stop S-7860 / S-7800.
class W3DLaserDraw
{
public:
	explicit W3DLaserDraw(const W3DLaserDrawModuleData &data) : m_data(data) {}
	bool syncFromUpdate(LaserUpdate &update);
	float templateWidth() const { return m_data.m_outerBeamWidth * 0.5f; } ///< BFME2 RVA 0x000C9353
	float effectiveWidth() const { return templateWidth() * m_state.width; }
	const W3DLaserBeamState &state() const { return m_state; }

private:
	const W3DLaserDrawModuleData &m_data;
	W3DLaserBeamState m_state;
};
