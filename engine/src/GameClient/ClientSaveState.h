// OpenBFME. GPL-3.0.
//
// ClientSaveState: the client's part of a save (SaveGameFile's CLNT part): what the drawables show that the logic does not know. Today that is the buffs of the
// BuffNugget (GameClient/BuffDraw.h). It is a part of its own and not a block of the snapshot, because the fade follows the drawn frames: the snapshot holds
// logic state only and must be byte for byte the one its log replays to (CommandLogLoad's verify mode).
//
// TARGET FACTS (RotWK game.dat, caveat S-001; BFME2 1.06 has the same layout): Drawable::xfer (RW 0x67A544, version 11), from version 2 on, writes a flag for its
// BuffManager (+ 0x450) and the manager, not in the CRC run. BuffManager::xfer (RW 0x76438C, version 1) writes nine BuffInstances; BuffInstance::xfer (RW
// 0x76455D, version 5) active, type, sub type, life time, expiry frame (an absolute logic frame), the template by name, the TBuff, then the glow outline's
// colour, strength and material; TBuff::xfer (RW 0x4D18E9, version 5) the fade state, the opacity, visible (+ 0x44), position and scale. A fade goes on where it was.
// The suppression (+ 0x45) is not written: the refresh makes it again (RW 0x7643F9).
//
// OpenBFME DIFFERENCES: a native layout; kept is what cannot be derived (visible, position and scale come from the drawable, the model from the template; the glow
// outline is never made, S-4642). A buff whose object or template is not there is left out and named (retail refuses the whole save, RW 0x76462F).
//
// Layout (little-endian, NetPacket's byte writer): u32 version 1, u32 count, then per buff, in the order of (object, type) and each pair once: u32 object id, u8 type
// (1 .. 8), str template, u8 active, u32 expiry frame, u8 fade state (0 .. 3), f32 opacity (0 .. 1).

#pragma once

#include "GameLogic/ObjectTypes.h"

#include <cstdint>
#include <string>
#include <vector>

struct ClientSaveState
{
	static constexpr std::uint32_t kVersion = 1;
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
	std::vector<Buff> buffs;

	bool empty() const { return buffs.empty(); }
	std::vector<std::uint8_t> encode() const; ///< no bytes when there is nothing to save
	// no bytes: nothing was saved. false + *error (which value is wrong) otherwise, `out` untouched
	static bool parse(const std::vector<std::uint8_t> &bytes, ClientSaveState &out, std::string *error);
};
