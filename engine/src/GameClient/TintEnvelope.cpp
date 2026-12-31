// OpenBFME. GPL-3.0.
//
// Lane TINT-1: see TintEnvelope.h. The drawable's side (the FXList's request and the step once per client frame) is here too.

#include "GameClient/TintEnvelope.h"

#include "GameClient/Drawable.h"
#include "GameClient/DrawableManager.h"

#include <algorithm>
#include <cmath>

namespace
{
const float kFadeRateEpsilon = 0.001f; // RW 0xC10D24
const unsigned kDrawableFramesPerFlash = 15; // [0xDE45D8] (RW 0xBC32A7)
const unsigned kWaitingTintClientFrames = 30; // OpenBFME: longer than any presentation delay; an object that died before it was shown never takes its tint

float length(const RGBColor &c)
{
	return std::sqrt(c.red * c.red + c.green * c.green + c.blue * c.blue);
}

RGBColor difference(const RGBColor &a, const RGBColor &b)
{
	return RGBColor{ a.red - b.red, a.green - b.green, a.blue - b.blue };
}

RGBColor scaled(const RGBColor &c, float s)
{
	return RGBColor{ c.red * s, c.green * s, c.blue * s };
}

void add(RGBColor &c, const RGBColor &d)
{
	c.red += d.red;
	c.green += d.green;
	c.blue += d.blue;
}
} // namespace

void TintEnvelope::play(const RGBColor &peak, unsigned attackFrames, unsigned decayFrames, unsigned sustainFrames)
{
	m_peak = peak;
	m_attackRate = scaled(difference(m_peak, m_current), 1.0f / (float)std::max(attackFrames, 1u));
	m_decayRate = scaled(m_peak, -1.0f / (float)std::max(decayFrames, 1u));
	m_state = ATTACK;
	m_sustain = sustainFrames;
	m_affect = true;
	if (length(difference(m_current, m_peak)) <= kFadeRateEpsilon)
	{
		m_state = SUSTAIN;
	}
}

void TintEnvelope::setPulse(float frequency, float amplitude)
{
	m_frequency = frequency;
	m_amplitude = amplitude;
}

void TintEnvelope::update()
{
	switch (m_state)
	{
	case REST:
		m_current = RGBColor{ 0.0f, 0.0f, 0.0f };
		m_affect = false;
		break;
	case ATTACK:
	{
		const float left = length(difference(m_current, m_peak));
		if (length(m_attackRate) > left || left <= kFadeRateEpsilon)
		{
			m_state = m_sustain != 0 ? SUSTAIN : DECAY;
		}
		else
		{
			add(m_current, m_attackRate);
			m_affect = true;
		}
		break;
	}
	case DECAY:
	{
		const float left = length(m_current);
		if (length(m_decayRate) > left || left <= kFadeRateEpsilon)
		{
			m_state = REST;
		}
		else
		{
			add(m_current, m_decayRate);
			m_affect = true;
		}
		break;
	}
	case SUSTAIN:
		if (m_sustain > 0)
		{
			--m_sustain;
		}
		else
		{
			m_state = DECAY;
		}
		break;
	}
}

RGBColor TintEnvelope::color(unsigned logicFrame) const
{
	if (!m_affect)
	{
		return RGBColor{ 0.0f, 0.0f, 0.0f };
	}
	if (m_amplitude == 0.0f || m_frequency == 0.0f)
	{
		return m_current;
	}
	const double wave = std::sin((double)logicFrame * (double)m_frequency);
	return scaled(m_current, (float)(wave * (double)m_amplitude * 0.5 + 0.5));
}

// RW 0x671A73 (the request + 0x6C .. + 0x88) with status bit 0x20 (RW 0x5E0127): taken by the next client frame
void Drawable::requestTint(const RGBColor &color, unsigned attackFrames, unsigned decayFrames, unsigned sustainFrames, float frequency, float amplitude)
{
	if (!m_tint)
	{
		m_tint = std::make_unique<Tint>();
	}
	m_tint->requested = true;
	m_tint->color = color;
	m_tint->attackFrames = attackFrames;
	m_tint->decayFrames = decayFrames;
	m_tint->sustainFrames = sustainFrames;
	m_tint->frequency = frequency;
	m_tint->amplitude = amplitude;
}

void Drawable::setFlash(int count, std::uint32_t color)
{
	if (!m_tint)
	{
		if (count <= 0)
		{
			return;
		}
		m_tint = std::make_unique<Tint>();
	}
	m_tint->flashCount = count;
	m_tint->flashColor = color;
}

// RW 0x675D46 .. 0x675D82 (the flash), RW 0x675E9A .. 0x675F26 (the request starts the envelope), then RW 0x675F79 (its update)
bool Drawable::stepTint(unsigned clientFrame)
{
	if (!m_tint)
	{
		return false;
	}
	if (m_tint->flashCount > 0 && clientFrame % kDrawableFramesPerFlash == 0)
	{
		const std::uint32_t c = m_tint->flashColor;
		m_tint->envelope.play(RGBColor{ (float)((c >> 16) & 0xFFu) / 255.0f, (float)((c >> 8) & 0xFFu) / 255.0f, (float)(c & 0xFFu) / 255.0f }, 0, 4, 0);
		--m_tint->flashCount;
	}
	if (m_tint->requested)
	{
		m_tint->requested = false;
		m_tint->envelope.play(m_tint->color, m_tint->attackFrames, m_tint->decayFrames, m_tint->sustainFrames);
		m_tint->envelope.setPulse(m_tint->frequency, m_tint->amplitude);
	}
	m_tint->envelope.update();
	// at rest the envelope stays: it is made once (RW 0x675752, 0x675EA2) and a flash (RW 0x675749) does not touch the last request's pulse
	return m_tint->envelope.affects() || m_tint->flashCount > 0;
}

RGBColor Drawable::tintColor(unsigned logicFrame) const
{
	return m_tint ? m_tint->envelope.color(logicFrame) : RGBColor{ 0.0f, 0.0f, 0.0f };
}

void DrawableManager::requestTint(ObjectID object, const RGBColor &color, unsigned attackFrames, unsigned decayFrames, unsigned sustainFrames, float frequency,
	float amplitude)
{
	if (Drawable *d = findByObject(object))
	{
		d->requestTint(color, attackFrames, decayFrames, sustainFrames, frequency, amplitude);
		noteTinted(d->getID());
		return;
	}
	m_waitingTints.push_back({ object, color, attackFrames, decayFrames, sustainFrames, frequency, amplitude, 0 });
}

void DrawableManager::takeWaitingTint(ObjectID object)
{
	for (size_t i = 0; i < m_waitingTints.size();)
	{
		if (m_waitingTints[i].object != object)
		{
			++i;
			continue;
		}
		const WaitingTint w = m_waitingTints[i];
		m_waitingTints.erase(m_waitingTints.begin() + (std::ptrdiff_t)i);
		requestTint(w.object, w.color, w.attackFrames, w.decayFrames, w.sustainFrames, w.frequency, w.amplitude);
	}
}

void DrawableManager::flashDrawable(ObjectID object, int count, std::uint32_t color)
{
	if (Drawable *d = findByObject(object))
	{
		d->setFlash(count, color);
		noteTinted(d->getID());
	}
}

void DrawableManager::noteTinted(DrawableID id)
{
	if (std::find(m_tinted.begin(), m_tinted.end(), id) == m_tinted.end())
	{
		m_tinted.push_back(id);
	}
}

void DrawableManager::stepTints()
{
	m_waitingTints.erase(std::remove_if(m_waitingTints.begin(), m_waitingTints.end(), [](WaitingTint &w) {
		return ++w.clientFrames > kWaitingTintClientFrames;
	}), m_waitingTints.end());
	m_tinted.erase(std::remove_if(m_tinted.begin(), m_tinted.end(), [&](DrawableID id) {
		Drawable *d = find(id);
		return !d || !d->stepTint(m_clientFrame);
	}), m_tinted.end());
}
