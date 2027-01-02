// OpenBFME. GPL-3.0.
// See BuffDraw.h (lane SPELL-4). Client-only.

#include "GameClient/BuffDraw.h"

#include "Common/AsciiString.h"

#include <iterator>

namespace
{
// RW 0xDA5280: per BuffType the types it hides (bit = type); the second dword (1: normal, 2: complex) is 1 for all
const unsigned kSuppresses[ClientBuffs::MAX_TYPES] = { 0, 0, 0x40, 0, 0, 0, 0, 0x44, 0 };

// W3DBuffBuffer's sets go by the ModelName, case ignored (RW 0x4D33AE: 0x4065D4 compares module data + 0x08 with each set's name): the fourteen Leadership
// templates share EXLeaderbuff's
std::string modelKey(std::string model)
{
	AsciiStringUtil::toLower(model);
	return model;
}
} // namespace

void ClientBuffs::updateFade(int &state, float &opacity)
{
	// RW 0x4D1417
	switch (state)
	{
	case FADE_IN:
		opacity = opacity + 0.083333336f;
		if (opacity >= 1.0f)
		{
			state = ON;
			opacity = 1.0f;
		}
		return;
	case ON:
		opacity = 1.0f;
		return;
	case FADE_OUT:
		opacity = opacity - 0.083333336f;
		if (opacity <= 0.0f)
		{
			state = GONE;
			opacity = 0.0f;
		}
		return;
	case GONE:
		opacity = 0.0f;
		return;
	default:
		return;
	}
}

void ClientBuffs::release(std::map<std::pair<ObjectID, int>, Buff>::iterator it)
{
	auto t = m_perModel.find(modelKey(it->second.model));
	if (t != m_perModel.end() && t->second > 0)
	{
		--t->second;
	}
	m_buffs.erase(it);
}

bool ClientBuffs::turnOn(ObjectID object, int type, const std::string &thing, const std::string &model, unsigned lifeFrames, unsigned logicFrame, unsigned meshCount,
	bool preDraw)
{
	// BuffManager::TurnOnBuff (RW 0x764483): types 1 .. 8; MakeNormalBuff (RW 0x7641A2)
	if (type >= MAX_TYPES || type < 1 || thing.empty() || model.empty())
	{
		return false;
	}
	const auto key = std::make_pair(object, type);
	auto it = m_buffs.find(key);
	if (it != m_buffs.end() && it->second.thing != thing)
	{
		release(it); // another template: the old TBuff is released, a new one made
		it = m_buffs.end();
	}
	if (it == m_buffs.end())
	{
		size_t &n = m_perModel[modelKey(model)];
		if (n >= MAX_PER_MODEL)
		{
			return false; // W3DBuffBuffer::addBuff RW 0x4D33E9: the model's set holds 1000 (the instance stays inactive)
		}
		++n;
		Buff b;
		b.object = object;
		b.type = type;
		b.thing = thing;
		b.model = model;
		b.meshCount = meshCount;
		b.preDraw = preDraw;
		b.serial = ++m_serial;
		it = m_buffs.emplace(key, b).first;
	}
	else if (it->second.state == FADE_OUT)
	{
		it->second.state = ON;
		it->second.opacity = 1.0f;
	}
	it->second.active = true;
	it->second.expireFrame = logicFrame + lifeFrames;
	refreshSuppression(object); // RW 0x7644E2
	return true;
}

void ClientBuffs::turnOff(ObjectID object, int type, bool immediate)
{
	// BuffManager::TurnOffBuff -> BuffInstance::TurnOff
	auto it = m_buffs.find(std::make_pair(object, type));
	if (it == m_buffs.end())
	{
		return;
	}
	if (immediate)
	{
		release(it);
		return;
	}
	if (it->second.active)
	{
		it->second.state = FADE_OUT;
		it->second.active = false;
	}
}

void ClientBuffs::removeObject(ObjectID object)
{
	for (auto it = m_buffs.lower_bound(std::make_pair(object, 0)); it != m_buffs.end() && it->first.first == object;)
	{
		auto next = std::next(it);
		release(it);
		it = next;
	}
}

void ClientBuffs::ownerDead(ObjectID object)
{
	for (int type = 1; type < MAX_TYPES; ++type) // RW 0x68DA06 .. 0x68DA16
	{
		turnOff(object, type, false);
	}
}

void ClientBuffs::refreshSuppression(ObjectID object)
{
	// RW 0x7643F9: the masks read the flags of the refresh before, then every flag is written
	const auto first = m_buffs.lower_bound(std::make_pair(object, 0));
	unsigned hidden = 0;
	for (auto it = first; it != m_buffs.end() && it->first.first == object; ++it)
	{
		if (it->second.active && !it->second.suppressed) // RW 0x76431D
		{
			hidden |= kSuppresses[it->second.type];
		}
	}
	for (auto it = first; it != m_buffs.end() && it->first.first == object; ++it)
	{
		it->second.suppressed = (hidden & (1u << it->second.type)) != 0u;
	}
}

void ClientBuffs::refresh(unsigned logicFrame)
{
	// RW 0x7644EC with its second argument set: RW 0x764442 for every instance, then RW 0x7643F9
	for (auto it = m_buffs.begin(); it != m_buffs.end();)
	{
		Buff &b = it->second;
		if (b.active && logicFrame > b.expireFrame) // RW 0x76445B
		{
			b.state = FADE_OUT;
			b.active = false;
		}
		auto next = std::next(it);
		if (b.state == GONE)
		{
			release(it);
		}
		it = next;
	}
	refreshAllSuppression();
}

void ClientBuffs::refreshAllSuppression()
{
	for (auto it = m_buffs.begin(); it != m_buffs.end();)
	{
		const ObjectID object = it->first.first;
		refreshSuppression(object);
		it = m_buffs.lower_bound(std::make_pair(object, (int)MAX_TYPES)); // the next object
	}
}

ClientSaveState::Buff ClientBuffs::saved(const Buff &buff)
{
	ClientSaveState::Buff s;
	s.object = buff.object;
	s.type = buff.type;
	s.thing = buff.thing;
	s.active = buff.active;
	s.expireFrame = buff.expireFrame;
	s.state = buff.state;
	s.opacity = buff.opacity;
	return s;
}

bool ClientBuffs::restore(const ClientSaveState::Buff &saved, const std::string &model, unsigned meshCount, bool preDraw)
{
	const auto key = std::make_pair(saved.object, saved.type);
	size_t &n = m_perModel[modelKey(model)];
	if (n >= MAX_PER_MODEL || m_buffs.count(key))
	{
		return false;
	}
	++n;
	Buff b;
	b.object = saved.object;
	b.type = saved.type;
	b.thing = saved.thing;
	b.model = model;
	b.active = saved.active;
	b.expireFrame = saved.expireFrame;
	b.state = saved.state;
	b.opacity = saved.opacity;
	b.meshCount = meshCount;
	b.preDraw = preDraw;
	b.serial = ++m_serial;
	m_buffs.emplace(key, b);
	return true;
}

void ClientBuffs::restoredAll()
{
	m_refreshed = false;
	refreshAllSuppression();
}

void ClientBuffs::clear()
{
	m_buffs.clear();
	m_perModel.clear(); // m_serial goes on: a buff made after this is never taken for one before it
}

void ClientBuffs::update(unsigned logicFrame)
{
	if (!m_refreshed || logicFrame != m_refreshFrame)
	{
		m_refreshed = true;
		m_refreshFrame = logicFrame;
		refresh(logicFrame);
	}
	for (auto &kv : m_buffs)
	{
		for (unsigned mesh = 0; mesh < kv.second.meshCount; ++mesh)
		{
			updateFade(kv.second.state, kv.second.opacity); // RW 0x4D2088
		}
	}
}

void ClientBuffs::advance(double seconds, unsigned logicFrame)
{
	m_clock += seconds;
	int steps = 0;
	while (m_clock >= 1.0 / 30.0 && steps < 8)
	{
		m_clock -= 1.0 / 30.0;
		update(logicFrame);
		++steps;
	}
	if (steps >= 8)
	{
		m_clock = 0.0; // a stall: no catching up
	}
}
