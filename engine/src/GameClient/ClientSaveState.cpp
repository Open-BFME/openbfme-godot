// OpenBFME. GPL-3.0.
// See ClientSaveState.h. Client-only.

#include "GameClient/ClientSaveState.h"

#include "GameClient/BuffDraw.h"
#include "GameNetwork/NetPacket.h"

#include <cmath>
#include <set>
#include <utility>

namespace
{
template <size_t N>
void put(NetByteWriter &w, const std::array<float, N> &values)
{
	for (float v : values)
	{
		w.f32(v);
	}
}

// false: one is not a number or infinite
template <size_t N>
bool take(NetByteReader &r, std::array<float, N> &values)
{
	bool finite = true;
	for (float &v : values)
	{
		v = r.f32();
		finite = finite && std::isfinite(v);
	}
	return finite;
}

// a place far outside any map: no game saves one
template <size_t N>
bool tooFar(const std::array<float, N> &values)
{
	for (float v : values)
	{
		if (std::fabs(v) > ClientSaveState::kMaxPlace)
		{
			return true;
		}
	}
	return false;
}
} // namespace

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
	w.u32((std::uint32_t)systems.size());
	for (const System &s : systems)
	{
		w.str(s.thing);
		w.u32(s.slave);
		w.u32(s.object);
		w.str(s.bone);
		w.u8(s.localIdentity ? 1 : 0);
		w.u8(s.identity ? 1 : 0);
		put(w, s.local);
		put(w, s.transform);
		w.u32(s.age);
		w.u32(s.initialDelayLeft);
		w.u32(s.burstDelayLeft);
		w.u32(s.lifetimeLeft);
		w.u8(s.forever ? 1 : 0);
		w.u8(s.stopped ? 1 : 0);
		w.u32(s.nextParticle);
		w.u8(s.firstPos ? 1 : 0);
		put(w, s.pos);
		put(w, s.lastPos);
		w.f32(s.sizeBonus);
		w.f32(s.cylinderRadius);
		w.u8(s.hasTarget ? 1 : 0);
		put(w, s.target);
		put(w, s.wind);
		w.u8(s.windToEnd ? 1 : 0);
		w.u32((std::uint32_t)s.events.size());
		for (const System::Event &e : s.events)
		{
			w.u32(e.time);
			w.u8(e.armed ? 1 : 0);
		}
		w.u8(s.hasSlot ? 1 : 0);
		w.u32(s.slot);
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
	if (!r.failed() && (version < 1 || version > kVersion))
	{
		return refuse("its version " + std::to_string(version) + " is not one this build reads (1 to " + std::to_string(kVersion) + ")");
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
	const std::uint32_t systemCount = version >= 2 && !r.failed() ? r.u32() : 0; // version 1: the buffs only
	std::set<std::uint32_t> slaves;
	std::vector<int> depths; // of each system's slave chain
	std::set<std::pair<ObjectID, std::uint32_t>> slots;
	for (std::uint32_t i = 0; i < systemCount && !r.failed(); ++i)
	{
		System s;
		s.thing = r.str();
		s.slave = r.u32();
		s.object = r.u32();
		s.bone = r.str();
		s.localIdentity = r.flag();
		s.identity = r.flag();
		bool finite = take(r, s.local);
		finite = take(r, s.transform) && finite;
		s.age = r.u32();
		s.initialDelayLeft = r.u32();
		s.burstDelayLeft = r.u32();
		s.lifetimeLeft = r.u32();
		s.forever = r.flag();
		s.stopped = r.flag();
		s.nextParticle = r.u32();
		s.firstPos = r.flag();
		finite = take(r, s.pos) && finite;
		finite = take(r, s.lastPos) && finite;
		s.sizeBonus = r.f32();
		finite = std::isfinite(s.sizeBonus) && finite;
		s.cylinderRadius = r.f32();
		finite = std::isfinite(s.cylinderRadius) && finite;
		s.hasTarget = r.flag();
		finite = take(r, s.target) && finite;
		finite = take(r, s.wind) && finite;
		s.windToEnd = r.flag();
		const std::uint32_t events = r.u32();
		for (std::uint32_t e = 0; e < events && !r.failed(); ++e)
		{
			System::Event event;
			event.time = r.u32();
			event.armed = r.flag();
			s.events.push_back(event);
		}
		s.hasSlot = r.flag();
		s.slot = r.u32();
		if (r.failed())
		{
			break;
		}
		const std::string name = "particle system " + std::to_string(i) + " ";
		if (s.thing.empty())
		{
			return refuse(name + "names no template");
		}
		if (s.slave > i || (s.slave > 0 && !slaves.insert(s.slave).second))
		{
			return refuse(name + "has the slave " + std::to_string(s.slave) + ", which is not one before it or is another's");
		}
		if (!finite)
		{
			return refuse(name + "has a value that is not a finite number");
		}
		if (tooFar(s.local) || tooFar(s.transform) || tooFar(s.pos) || tooFar(s.lastPos) || tooFar(s.target))
		{
			return refuse(name + "is more than 1e7 away");
		}
		depths.push_back(s.slave > 0 ? depths[s.slave - 1] + 1 : 1);
		if (depths.back() > kMaxChain)
		{
			return refuse(name + "has a chain of more than " + std::to_string(kMaxChain) + " slaves");
		}
		if (s.hasSlot && (s.object == INVALID_ID || !slots.insert(std::make_pair(s.object, s.slot)).second))
		{
			return refuse(name + "has a slot of no object or one that is taken (object " + std::to_string(s.object) + ", slot " + std::to_string(s.slot) + ")");
		}
		parsed.systems.push_back(std::move(s));
	}
	if (r.failed())
	{
		return refuse(r.badFlag() ? "a flag is neither 0 nor 1" : "it ends early");
	}
	if (!r.atEnd())
	{
		return refuse(std::to_string(r.remaining()) + " bytes after its end");
	}
	out = std::move(parsed);
	return true;
}
