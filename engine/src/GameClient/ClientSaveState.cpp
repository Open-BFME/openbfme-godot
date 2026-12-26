// OpenBFME. GPL-3.0.
// See ClientSaveState.h. Client-only.

#include "GameClient/ClientSaveState.h"

#include "GameClient/BuffDraw.h"
#include "GameNetwork/NetPacket.h"

#include <utility>

std::vector<std::uint8_t> ClientSaveState::encode() const
{
	if (empty())
	{
		return {};
	}
	NetByteWriter w;
	w.u32(kVersion);
	w.u32((std::uint32_t)buffs.size());
	for (const Buff &b : buffs)
	{
		w.u32(b.object);
		w.u8((std::uint8_t)b.type);
		w.str(b.thing);
		w.u8(b.active ? 1 : 0);
		w.u32(b.expireFrame);
		w.u8((std::uint8_t)b.state);
		w.f32(b.opacity);
	}
	return w.take();
}

bool ClientSaveState::parse(const std::vector<std::uint8_t> &bytes, ClientSaveState &out, std::string *error)
{
	auto refuse = [&](const std::string &why) {
		if (error)
		{
			*error = why;
		}
		return false;
	};
	ClientSaveState parsed;
	if (bytes.empty())
	{
		out = std::move(parsed);
		return true;
	}
	NetByteReader r(bytes);
	const std::uint32_t version = r.u32();
	if (!r.failed() && version != kVersion)
	{
		return refuse("its version " + std::to_string(version) + " is not one this build reads (" + std::to_string(kVersion) + ")");
	}
	const std::uint32_t count = r.u32();
	for (std::uint32_t i = 0; i < count && !r.failed(); ++i)
	{
		Buff b;
		b.object = r.u32();
		b.type = r.u8();
		b.thing = r.str();
		b.active = r.flag();
		b.expireFrame = r.u32();
		b.state = r.u8();
		b.opacity = r.f32();
		if (r.failed())
		{
			break;
		}
		const std::string name = "buff " + std::to_string(i) + " ";
		if (b.object == INVALID_ID || b.thing.empty())
		{
			return refuse(name + "names no object or no template");
		}
		if (b.type < 1 || b.type >= ClientBuffs::MAX_TYPES)
		{
			return refuse(name + "has the type " + std::to_string(b.type) + " (1 to 8)");
		}
		if (!parsed.buffs.empty() && std::make_pair(parsed.buffs.back().object, parsed.buffs.back().type) >= std::make_pair(b.object, b.type))
		{
			return refuse(name + "is not after the one before it (object " + std::to_string(b.object) + ", type " + std::to_string(b.type) + ")");
		}
		if (b.state > ClientBuffs::GONE)
		{
			return refuse(name + "has the fade state " + std::to_string(b.state) + " (0 to 3)");
		}
		// a turn-off sets both, a turn-on both again (BuffInstance::TurnOff, MakeNormalBuff); after the fade either is possible until the next refresh
		if (b.state != ClientBuffs::GONE && b.active != (b.state != ClientBuffs::FADE_OUT))
		{
			return refuse(name + (b.active ? "is active and fades out" : "is off and does not fade out"));
		}
		if (!(b.opacity >= 0.0f && b.opacity <= 1.0f))
		{
			return refuse(name + "has an opacity outside 0 to 1");
		}
		parsed.buffs.push_back(std::move(b));
	}
	if (r.failed())
	{
		return refuse(r.badFlag() ? "a flag is neither 0 nor 1" : "it ends early");
	}
	if (!r.atEnd())
	{
		return refuse(std::to_string(r.remaining()) + " bytes after its last buff");
	}
	out = std::move(parsed);
	return true;
}
