// OpenBFME. GPL-3.0.
//
// RadarMarkerClientUpdate: the ClientUpdate module that keeps a Palantir ping on the minimap where its drawable is (RotWK's crates: the dropped ring is a
// PingOneRing, the Palantir shards are PingBeacons; BFME2's crate.ini has the ring alone).
//
// TARGET FACTS (RotWK game.dat / BFME2 game.dat; both editions have the same bodies):
//   * registered at RW 0x65BAD5 (ClientUpdate), create RW 0x65287A, data RW 0x6528B2, vtable RW 0xC759E8.
//   * the data: field table RW 0xC759C8, constructor RW 0x8CE0B7 (BFME2 0x8C9C98): MarkerType (+ 0x08), the ping's movie symbol, "" by default.
//   * clientUpdate RW 0x8CE116 (BFME2 0x8C9CF7): the first update with a radar makes the marker (TheRadar vslot 0x30, createMarker RW 0x44F0FA / BFME2 0x44F84E);
//     every update gives it the drawable's interpolated position (RW 0x676711). Nothing else is asked: retail tests neither the shroud nor whether the
//     drawable is hidden, so every player sees the mark of a ring lying in the fog of war.
//   * the destructor RW 0x8CE072 (BFME2 0x8C9C38) lets the marker go, which fades its ping out (GameClient/Radar.h, RadarMarker).

#pragma once

#include "Common/Module.h"

#include <memory>
#include <string>

class ModuleFactory;
class MultiIniFieldParse;
class Radar;
class RadarMarker;

class RadarMarkerClientUpdateModuleData : public ModuleData
{
public:
	std::string m_markerType; ///< + 0x08
	static void buildFieldParse(MultiIniFieldParse &p);
};

class RadarMarkerClientUpdate : public DrawableModule
{
public:
	RadarMarkerClientUpdate(Thing *thing, const RadarMarkerClientUpdateModuleData *data);

	void clientUpdate(Radar &radar);
	const RadarMarker *marker() const { return m_marker.get(); }

	static void registerClass(ModuleFactory &modules);

private:
	const RadarMarkerClientUpdateModuleData *m_data;
	std::shared_ptr<RadarMarker> m_marker; ///< + 0x0C
};
