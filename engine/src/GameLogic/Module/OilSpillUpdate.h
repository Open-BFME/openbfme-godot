// OpenBFME. GPL-3.0.
//
// OilSpillUpdate: a FireWeaponUpdate that also lays a trail. Each update it runs FireWeaponUpdate's and then, whenever the object stands at least
// IgnitionWeaponSpacing (2D) from the last point it laid (or has laid none), builds a BreadcrumbName object there for its controlling player, plays
// OilSpillFX there and keeps the point. RotWK 2.01's users are Create-a-Hero's oil drums (CreateAHeroOilDrum_Level1 .. 3, the Spill Oil power).
//
// Target facts (RotWK 2.01 game.dat, caveat S-001; BFME2 1.06 is the same code, its addresses after the RotWK ones):
//   * Registration: create RW 0x64CC80, createData RW 0x64CCB8, site RW 0x659072, type MODULETYPE_BEHAVIOR (0), mask 1; the module is 0x38 bytes
//     (operator new at RW 0x64CC8D), the data 0x20 (RW 0x64CCC4).
//   * Field tables: FireWeaponUpdate's (RW 0xC62A40) + own table RW 0xC62AD8: BreadcrumbName + 0x10 (AsciiString), IgnitionWeaponName + 0x14
//     (AsciiString), IgnitionWeaponSpacing + 0x18 (Real), OilSpillFX + 0x1C (FXList) (BFME2-Rebuild OilSpillUpdateModuleData.h, BFME2 RVA 0x48C151).
//   * Constructor RW 0x88F863 / BFME2 0x88C1F7: FireWeaponUpdate's (RW 0x88F731), an empty point vector at + 0x2C, then the module wakes next frame
//     (RW 0x850C32(obj, 1)).
//   * update RW 0x88F97A / BFME2 0x88C30E (263 bytes, identical once addresses are masked; interface slot 0 at + 0x10):
//       - FireWeaponUpdate::update (RW 0x88F554); its sleep is dropped;
//       - no module data (+ 4) or no object (+ 8): sleep forever (0x3FFFFFFF);
//       - pos = the object's position (+ 0x38); with points, the distance to the last one is RW 0x405482 on (pos - last) (scalar SSE subss): x87
//         sqrt(y * y + x * x) (z is not read), compared with IgnitionWeaponSpacing (fld / fcomip / jb): below it nothing more happens;
//       - else the BreadcrumbName template (ThingFactory::findTemplate RW 0x6D1305); when it exists, BuildAssistant::buildObjectNow (TheBuildAssistant
//         RW 0xDE8200, slot 0x38) builds it with the object as the builder, at pos, angle 0, for the object's controlling player (RW 0x68B678), the
//         result unused, and FXList::doFXPos(OilSpillFX, pos, null, 0, null) (RW 0x494615) plays; with or without the template, pos is appended
//         (RW 0x66E1D3);
//       - sleep 1 (wake next frame).
//   * IgnitionWeaponName is parsed and read nowhere in the module (no RotWK template sets it).
//   * xfer RW 0x88FA81 / BFME2 0x88C415: version (1, 1) (RW 0x88FA96), FireWeaponUpdate's, then (BFME2-Rebuild's reading: not for a light CRC) the
//     point count and each point. The port keeps its own snapshot (S-4190): version 2, FireWeaponUpdate's, then the points; version 1, the
//     unported shell's block, still loads.
// BFME1 left out: its module factory (Open-BFME-1 module_factory.cpp registers FireWeaponUpdate, then FlammableUpdate) has no OilSpillUpdate, so BFME1
// data cannot name it; RotWK's code here runs for RotWK and BFME2 data alike (the two binaries' update is the same).
#pragma once

#include "GameLogic/Module/SpellEffectModules.h"

#include <string>
#include <vector>

class ModuleFactory;

class OilSpillUpdateModuleData : public FireWeaponUpdateModuleData
{
public:
	std::string m_breadcrumbName;        ///< + 0x10 BreadcrumbName
	std::string m_ignitionWeaponName;    ///< + 0x14 IgnitionWeaponName (read nowhere)
	float m_ignitionWeaponSpacing = 0.0f; ///< + 0x18 IgnitionWeaponSpacing
	std::string m_oilSpillFX;            ///< + 0x1C OilSpillFX ("" = none)
	static void buildFieldParse(MultiIniFieldParse &p);
};

class OilSpillUpdate : public FireWeaponUpdate
{
public:
	OBFME_MODULE_XFER(OilSpillUpdate)
	OilSpillUpdate(Thing *thing, const OilSpillUpdateModuleData *data);
	UpdateSleepTime update() override; ///< RW 0x88F97A
	void crc(StateHasher &hasher) const override;
	const std::vector<Coord3D> &points() const { return m_points; }
	static void registerClass(ModuleFactory &factory);

private:
	const OilSpillUpdateModuleData *m_oilData;
	std::vector<Coord3D> m_points; ///< + 0x2C
};
