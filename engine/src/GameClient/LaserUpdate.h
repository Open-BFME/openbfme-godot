// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (GameLogic/Module/LaserUpdate.h / .cpp).
//
// LaserUpdate: the ClientUpdate module of a laser's drawable, which has no object. It holds the beam's two ends and its width, moves the particle systems at
// the ends and takes the drawable away when its time is over. W3DLaserDraw copies its endpoint / width snapshot; beam geometry remains S-7860.
//
// TARGET FACTS (RotWK game.dat / BFME2 game.dat; both editions have the same bodies):
//   * registered at RW 0x659313 (ClientUpdate), create RW 0x64D1FB, data RW 0x64D233, vtable RW 0xC2D768. Retail data: GandalfLaserBeam, GandalfLightningSword and
//     GandalfLightningFromAbove, in both editions; no FXList of either has a Laser nugget that would make one.
//   * the data: field table RW 0xC2D890, constructor RW 0x764D9C (BFME2 0x763147): MuzzleParticleSystem (+ 0x08), ParentFireBoneName (+ 0x0C),
//     ParentFireBoneOnTurret (+ 0x10, No), TargetParticleSystem (+ 0x14), LaserLifetime (+ 0x18, a Real in milliseconds, 0).
//   * the constructor RW 0x764B43 (BFME2 0x762EEE): the width scalar 1, everything else 0.
//   * initLaser with two points RW 0x7651B1 (BFME2 0x76355C): a positive size delta widens the beam from 0 over that many client frames, a negative one narrows
//     it from 1; the expiry frame is the client frame + 0.03 * LaserLifetime, truncated; the start is the parent object's logic bone ParentFireBoneName when
//     there are both, else the start given; the end is the end given. No such bone, no start or no end: the drawable is destroyed. The two particle systems are
//     made when the laser has no muzzle system yet (so a laser without a MuzzleParticleSystem makes a new target system at every call and forgets the last
//     one; no laser is initialised twice here), and put at the ends. The drawable stands halfway between the two points GIVEN, not between the ends kept.
//   * initLaser with two drawables RW 0x7654A8 (BFME2 0x763853): both there: their ids are kept and their positions are the two points; else nothing, and the
//     expiry frame 0 takes the drawable away in the next client frame.
//   * setDecayFrames RW 0x764C18 (BFME2 0x762FC3): nothing calls it in either edition.
//   * clientUpdate RW 0x764E88 (BFME2 0x763233): a client frame ABOVE the expiry frame destroys the drawable, so a laser of lifetime 0 lives one client frame.
//     Narrowing: the scalar is 1 - the part of its frames that passed; at 0 the drawable is destroyed. Else widening: the part that passed, at 1 it stops.
//     Then, when both drawables are known and exist, the start is the parent drawable's bone of ParentFireBoneName as it stands now (the origin when it has
//     none: the result is not tested), or its position raised by half of its object's height; the end is the target's position raised by 0.83 of its object's
//     height; the systems and the drawable (halfway between the ends) follow.
//   * the destructor RW 0x764BB9 (BFME2 0x762F64) destroys both particle systems.
//   * xfer RW 0x764C4D (BFME2 0x762FF8) writes the fields into a saved game's drawables; this engine's drawables are made anew on load, as for every client
//     module.

#pragma once

#include "Common/INIDataTypes.h"
#include "Common/Module.h"
#include "GameClient/ParticleSys.h"

#include <cstdint>
#include <string>

class ModuleFactory;
class MultiIniFieldParse;

class LaserUpdateModuleData : public ModuleData
{
public:
	std::string m_muzzleParticleSystem;    ///< + 0x08
	std::string m_parentFireBoneName;      ///< + 0x0C
	bool m_parentFireBoneOnTurret = false; ///< + 0x10
	std::string m_targetParticleSystem;    ///< + 0x14
	float m_laserLifetime = 0.0f;          ///< + 0x18, milliseconds
	static void buildFieldParse(MultiIniFieldParse &p);
};

class LaserUpdate : public DrawableModule
{
public:
	// what the module asks of TheGameClient, TheFXParticleSystemManager and the drawables (GameClient/LiveFX answers it)
	class Client
	{
	public:
		virtual ~Client() = default;
		virtual std::uint32_t laserFrame() const = 0;                                     ///< TheGameClient vslot 0x7C
		virtual FXParticleSystem::ParticleSystemManager &laserParticleSystems() = 0;
		virtual const FXParticleSystem::ParticleSystemTemplate *laserParticleTemplate(const std::string &name) = 0; ///< RW 0x5F889B
		virtual bool laserLogicBone(std::uint32_t parentObject, const std::string &bone, bool onTurret, Coord3D &out) = 0; ///< RW 0x68C5AF / 0x68E807
		virtual bool laserDrawablePosition(std::uint32_t drawable, Coord3D &out) = 0;     ///< TheGameClient vslot 0x40, then RW 0x676711; false: no such drawable
		virtual bool laserDrawableBone(std::uint32_t drawable, const std::string &bone, Coord3D &out) = 0; ///< RW 0x672B5B
		virtual bool laserObjectHeight(std::uint32_t drawable, float &out) = 0;           ///< the drawable's object's RW 0xAD1920; false: its object is gone
	};

	LaserUpdate(Thing *thing, const LaserUpdateModuleData *data);
	~LaserUpdate() override;

	// Each answers false when retail destroys the laser's drawable (TheGameClient vslot 0x74): the caller, which made it, does that. `parentObject` 0: none
	bool initLaser(Client &client, std::uint32_t parentObject, const Coord3D *startPos, const Coord3D *endPos, int sizeDeltaFrames = 0);
	bool initLaserBetween(Client &client, std::uint32_t parentObject, std::uint32_t source, std::uint32_t target, int sizeDeltaFrames = 0);
	bool clientUpdate(Client &client);
	void setDecayFrames(Client &client, std::uint32_t decayFrames);

	// what W3DLaserDraw reads
	const Coord3D &startPos() const { return m_startPos; }
	const Coord3D &endPos() const { return m_endPos; }
	float widthScalar() const { return m_currentWidthScalar; }
	bool isDirty() const { return m_dirty; }
	void setDirty(bool dirty) { m_dirty = dirty; }

	std::uint32_t expiryFrame() const { return m_expiryFrame; }
	FXParticleSystem::ParticleSystemID muzzleSystem() const { return m_particleSystem; }
	FXParticleSystem::ParticleSystemID targetSystem() const { return m_targetParticleSystem; }

	static std::string stopLine(); ///< S-7800
	static void registerClass(ModuleFactory &modules);

private:
	FXParticleSystem::ParticleSystemID makeSystem(Client &client, const std::string &name);
	void placeSystems(Client &client);

	const LaserUpdateModuleData *m_data;
	FXParticleSystem::ParticleSystemManager *m_systems = nullptr; ///< the one that made the two systems
	Coord3D m_startPos{ 0.0f, 0.0f, 0.0f };       ///< + 0x0C
	Coord3D m_endPos{ 0.0f, 0.0f, 0.0f };         ///< + 0x18
	bool m_dirty = false;                         ///< + 0x24
	FXParticleSystem::ParticleSystemID m_particleSystem = FXParticleSystem::INVALID_PARTICLE_SYSTEM_ID;       ///< + 0x28
	FXParticleSystem::ParticleSystemID m_targetParticleSystem = FXParticleSystem::INVALID_PARTICLE_SYSTEM_ID; ///< + 0x2C
	bool m_widening = false;                      ///< + 0x30
	bool m_decaying = false;                      ///< + 0x31
	std::uint32_t m_widenStartFrame = 0, m_widenFinishFrame = 0; ///< + 0x34, + 0x38
	float m_currentWidthScalar = 1.0f;            ///< + 0x3C
	std::uint32_t m_decayStartFrame = 0, m_decayFinishFrame = 0; ///< + 0x40, + 0x44
	std::uint32_t m_expiryFrame = 0;              ///< + 0x48
	std::uint32_t m_parentID = 0, m_targetID = 0; ///< + 0x4C, + 0x50: drawables
};
