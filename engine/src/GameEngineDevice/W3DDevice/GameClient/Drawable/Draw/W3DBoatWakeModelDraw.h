// OpenBFME. GPL-3.0.
// RotWK 2.01 module-data ctor RW 0x4D04E2 / table RW 0xBE3EC4; BFME2 1.06 ctor 0x004D0CD8 / table RVA 0x7CDEE4.
// Its instance ctor RW 0x4D03D4 / BFME2 0x004D0B34 calls DrawModule directly; it is not a W3DScriptedModelDraw descendant.

#pragma once

#include "Common/INI.h"
#include "Common/INIDataTypes.h"
#include "Common/Module.h"

#include <string>

class W3DBoatWakeModelDrawModuleData : public ModuleData
{
public:
	static void buildFieldParse(MultiIniFieldParse &p);

	std::string m_modelName; ///< RW 0xBE3EC4 +0x08; BFME2 0x00BCDEE4 +0x08
	Coord3D m_offset{ 0.0f, 0.0f, 0.0f }; ///< RW 0xBE3EC4 +0x0C; BFME2 0x00BCDEE4 +0x0C
};

namespace W3DBoatWakeModelDrawTables
{
const FieldParse *boatWake();
}

// Client-side point calculation used by the wake runtime. It does not access the Object or simulation RNG.
class W3DBoatWakeModelDraw
{
public:
	explicit W3DBoatWakeModelDraw(const W3DBoatWakeModelDrawModuleData &data) : m_data(data) {}
	Coord3D wakeAnchor(const Coord3D &position, const float basis[9]) const;
	void update(const Coord3D &position, const float basis[9])
	{
		m_anchor = wakeAnchor(position, basis);
		++m_updates;
	}
	const Coord3D &anchor() const { return m_anchor; }
	unsigned updates() const { return m_updates; }
	const W3DBoatWakeModelDrawModuleData &data() const { return m_data; }

private:
	const W3DBoatWakeModelDrawModuleData &m_data;
	Coord3D m_anchor{ 0.0f, 0.0f, 0.0f };
	unsigned m_updates = 0;
};
