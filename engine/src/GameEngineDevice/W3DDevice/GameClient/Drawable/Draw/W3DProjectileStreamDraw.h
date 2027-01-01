// OpenBFME. GPL-3.0. Module-data ctor RW 0x4D09E1 / BFME2 0x004D11D2; field tables RW 0xBE3F90 / BFME2 RVA 0x7CDFB0.
// The stream points are read from the existing ProjectileStreamUpdate presentation snapshot.

#pragma once

#include "Common/INI.h"
#include "Common/Module.h"
#include "Common/INIDataTypes.h"

#include <vector>

class W3DProjectileStreamDrawModuleData : public ModuleData
{
public:
	static void buildFieldParse(MultiIniFieldParse &p);

	std::string m_texture;
	float m_width = 0.0f;
	float m_tileFactor = 0.0f;
	float m_scrollRate = 0.0f;
	int m_maxSegments = 0;
};

namespace W3DProjectileStreamDrawTables
{
const FieldParse *projectileStream();
}

using W3DProjectileStreamLine = std::vector<Coord3D>;

// Retail RW 0x4D14F9 / BFME2 0x004D14F9: keeps the newest MaxSegments points, treats the zero point as a line separator,
// and outputs only runs with at least two points.
class W3DProjectileStreamDraw
{
public:
	explicit W3DProjectileStreamDraw(const W3DProjectileStreamDrawModuleData &data) : m_data(data) {}
	std::vector<W3DProjectileStreamLine> update(const std::vector<Coord3D> &points);
	const std::vector<W3DProjectileStreamLine> &lines() const { return m_lines; }
	const W3DProjectileStreamDrawModuleData &data() const { return m_data; }

private:
	const W3DProjectileStreamDrawModuleData &m_data;
	std::vector<W3DProjectileStreamLine> m_lines;
};
