// OpenBFME. GPL-3.0.
//
// ClientSaveState: the client's part of a save (SaveGameFile's CLNT part): what the client shows that the logic does not know: the buffs of the
// BuffNugget (GameClient/BuffDraw.h) and the particle systems the effects made (GameClient/ParticleSys.h). It is a part of its own and not a block of the
// snapshot, because the fade follows the drawn frames: the snapshot holds logic state only and must be byte for byte the one its log replays to
// (CommandLogLoad's verify mode).
//
// TARGET FACTS (RotWK game.dat, caveat S-001; BFME2 1.06 has the same layout): Drawable::xfer (RW 0x67A544, version 11), from version 2 on, writes a flag for its
// BuffManager (+ 0x450) and the manager, not in the CRC run. BuffManager::xfer (RW 0x76438C, version 1) writes nine BuffInstances; BuffInstance::xfer (RW
// 0x76455D, version 5) active, type, sub type, life time, expiry frame (an absolute logic frame), the template by name, the TBuff, then the glow outline's
// colour, strength and material; TBuff::xfer (RW 0x4D18E9, version 5) the fade state, the opacity, visible (+ 0x44), position and scale. A fade goes on where it was.
// The suppression (+ 0x45) is not written: the refresh makes it again (RW 0x7643F9).
//
// FXParticleSystemManager::xfer (RW 0x5F88C6, version 2, the block "ParticleSystem"): the counters, then per system its template's name and the system; a system
// that is destroyed (+ 0x1A4) or not saveable (+ 0x1A6, cleared by RW 0x5F3C2D for the ParticleSysBone systems at RW 0x4C6B35 and other draw modules' own)
// has an empty name instead. A load makes the system from the template without its slave (RW 0x5F526A) and reads it (ParticleSystem::xfer RW 0x5FA976, version 3):
// drawable, object and bone, the local and the world transform, the delays, the start frame, the lifetime left, the next particle's id, position, target,
// slave and master; before them its modules' own values (RW 0x5F9F84: a cylinder volume's present radius, RW 0x9686E2). Of the particles only the number is written and dropped again (RW 0x7B095A): the systems come back empty and emit on.
//
// OpenBFME DIFFERENCES: a native layout; kept is what cannot be derived (visible, position and scale come from the drawable, the model from the template; the glow
// outline is never made, S-4642). A buff whose object or template is not there is left out and named (retail refuses the whole save, RW 0x76462F).
//
// Of a particle system the template's own values and the ids are not kept, nor the coefficients nothing in the port sets (velocity, burst, size); the start frame is
// kept as an age, because the port's client frame starts again; the slot of a TransitionDamageFX system is the client's here (LiveFX), the module's in retail. A
// PerParticleAttachedSystem's system goes with its particle and is left out (retail does not write the particle it follows; what its load makes of such a system
// was not looked at).
//
// Layout (little-endian, NetPacket's byte writer): u32 version 2, u32 count, then per buff, in the order of (object, type) and each pair once: u32 object id, u8 type
// (1 .. 8), str template, u8 active, u32 expiry frame, u8 fade state (0 .. 3), f32 opacity (0 .. 1).
// Version 2 adds u32 count, then per particle system, a slave before its master as the manager lists them, the fields of System in their order; `slave` is the
// number of an earlier system plus 1 (0: none), each at most once.

#pragma once

#include "GameLogic/ObjectTypes.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

struct ClientSaveState
{
	static constexpr std::uint32_t kVersion = 2;
	static constexpr float kMaxPlace = 1.0e7f; ///< a system's places and target
	static constexpr int kMaxChain = 64;       ///< a system and its slaves: what ParticleSystem::destroy walks
	struct Buff
	{
		ObjectID object = INVALID_ID;
		int type = 0;             ///< BuffType 1 .. 8
		std::string thing;        ///< the buff ThingTemplate
		bool active = false;      ///< BuffInstance + 0x04
		unsigned expireFrame = 0; ///< BuffInstance + 0x14
		int state = 0;            ///< TBuff + 0x08 (ClientBuffs::FadeState)
		float opacity = 0.0f;     ///< TBuff + 0x0C
	};
	struct System
	{
		std::string thing;        ///< the FXParticleSystem template
		std::uint32_t slave = 0;  ///< its slave: the number of that system in `systems` plus 1, 0 without (+ 0x15C)
		ObjectID object = INVALID_ID; ///< attached to (+ 0xB4)
		std::string bone;         ///< + 0xB8
		bool localIdentity = true, identity = true; ///< + 0x1A0, + 0x1A1
		std::array<float, 12> local{}, transform{}; ///< + 0xBC, + 0xEC, by rows
		unsigned age = 0;         ///< client frames since its start frame (+ 0x124)
		unsigned initialDelayLeft = 0, burstDelayLeft = 0, lifetimeLeft = 0; ///< + 0x120, + 0x11C, + 0x128
		bool forever = false, stopped = false; ///< + 0x1A2, + 0x1A3
		unsigned nextParticle = 0; ///< + 0x12C
		bool firstPos = true;     ///< + 0x1A5
		std::array<float, 3> pos{}, lastPos{}; ///< + 0x144, + 0x150
		float sizeBonus = 0.0f;   ///< + 0x180
		float cylinderRadius = 0.0f; ///< CylinderEmissionVolume + 0x24, which its RadiusRate moves
		bool hasTarget = false;   ///< + 0x194
		std::array<float, 3> target{}; ///< + 0x188
		std::array<float, 4> wind{}; ///< DefaultWind: the angle, its rate, the lower and the upper end
		bool windToEnd = true;
		struct Event
		{
			unsigned time = 0;
			bool armed = true;
		};
		std::vector<Event> events; ///< one per Event module of the template
		bool hasSlot = false;     ///< TransitionDamageFX's (LiveFX): the system of `slot` of the object
		std::uint32_t slot = 0;
	};
	std::vector<Buff> buffs;
	std::vector<System> systems;

	bool empty() const { return buffs.empty() && systems.empty(); }
	std::vector<std::uint8_t> encode() const; ///< no bytes when there is nothing to save
	// no bytes: nothing was saved. false + *error (which value is wrong) otherwise, `out` untouched
	static bool parse(const std::vector<std::uint8_t> &bytes, ClientSaveState &out, std::string *error);
};
