// OpenBFME. GPL-3.0.
// RadarMarkerClientUpdate: a drawable that has its own ping on the radar for as long as it exists: the dropped One Ring (PingOneRing) and the palantir
// shards of crate.ini (PingBeacon).
//
// TARGET FACTS (RotWK 2.01): module data 0xC bytes, field table RW 0xC759C8 (MarkerType at + 0x8, an AsciiString); clientUpdate RW 0x8CE116: with a drawable,
// the first call asks TheRadar (vslot 0x30, RW 0x44F0FA) for a marker of that type, every call gives it the drawable's position (RW 0x676711); the
// destructor RW 0x8CE072 lets the marker go. No visibility, owner or shroud test anywhere: the ping shows wherever the drawable is.
// BFME2 1.06: the same class (clientUpdate 0x8C9CF7).
//
// The marker itself is Radar::setMarkers' (GameClient/Radar.h); DrawableManager::radarMarkers lists the drawables that have this module.
#pragma once

#include "Common/INIDataTypes.h"
#include "Common/Module.h"

#include <string>

class ModuleFactory;
class MultiIniFieldParse;

// one drawable's marker (0x24 bytes, ctor RW 0x44E813)
struct RadarMarker
{
	unsigned drawable = 0;
	std::string name;   ///< the ping's movie symbol (PingOneRing, PingBeacon)
	Coord3D position{}; ///< + 0x14
};

class RadarMarkerClientUpdateModuleData : public ModuleData
{
public:
	std::string m_markerType; ///< + 0x8

	static void buildFieldParse(MultiIniFieldParse &p);
};

class RadarMarkerClientUpdate : public DrawableModule
{
public:
	RadarMarkerClientUpdate(Thing *thing, const RadarMarkerClientUpdateModuleData *data);

	const std::string &markerType() const { return m_data->m_markerType; }

	static void registerClass(ModuleFactory &modules);

private:
	const RadarMarkerClientUpdateModuleData *m_data;
};
