// OpenBFME. GPL-3.0.
//
// Both editions: RW 0x004CF121 (BFME2 0x004CEF80). See W3DLightDraw.h.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DLightDraw.h"

#include "Common/Thing/ModuleFactory.h"
#include "Common/GameCommon.h"
#include "GameClient/ClientEffects.h"
#include "GameClient/Drawable.h"
#include "GameClient/SnowManager.h" // CrtRand: WWMath::Random_Float (RW 0xB25D60)
#include "GameLogic/SnapshotXfer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>

namespace
{
#define LIGHT_ROW(name, parse, field) { name, parse, nullptr, (int)offsetof(W3DLightDrawModuleData, field) }
// RW 0xBE3638, the 10 rows in the binary's order (buildFieldParse RW 0x4CF110; the retail table has no terminator: S-074)
const FieldParse kW3DLightDrawFields[] = {
	LIGHT_ROW("Ambient", INI::parseRGBColor, m_ambient),
	LIGHT_ROW("Diffuse", INI::parseRGBColor, m_diffuse),
	LIGHT_ROW("Specular", INI::parseRGBColor, m_specular),
	LIGHT_ROW("Radius", INI::parseReal, m_radius),
	LIGHT_ROW("Intensity", INI::parseReal, m_intensity),
	LIGHT_ROW("FlickerAmplitude", INI::parseReal, m_flickerAmplitude),
	LIGHT_ROW("FlickerFrequency", INI::parseReal, m_flickerFrequency),
	LIGHT_ROW("PulseAmplitude", INI::parseReal, m_pulseAmplitude),
	LIGHT_ROW("PulseFrequency", INI::parseReal, m_pulseFrequency),
	LIGHT_ROW("AttachToBoneInAnotherModule", INI::parseAsciiString, m_attachToBone),
	{ nullptr, nullptr, nullptr, 0 }
};
#undef LIGHT_ROW
} // namespace

namespace W3DLightDrawTables
{
const FieldParse *light()
{
	return kW3DLightDrawFields;
}
} // namespace W3DLightDrawTables

W3DLightDrawModuleData::W3DLightDrawModuleData()
	: m_ambient{ 0.0f, 0.0f, 0.0f }
	, m_diffuse{ 0.0f, 0.0f, 0.0f }
	, m_specular{ 0.0f, 0.0f, 0.0f }
	, m_radius(20.0f)
	, m_intensity(1.0f)
	, m_flickerAmplitude(0.0f)
	, m_flickerFrequency(0.0f)
	, m_pulseAmplitude(0.0f)
	, m_pulseFrequency(0.0f)
	, m_attachToBone("")
{
}

void W3DLightDrawModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kW3DLightDrawFields);
}

namespace
{
const float kTwoPi = 6.2831855f;                  // RW 0xBDD38C
const double kDrawIntervalMs = 1000.0 / 30.0;     // the 30 Hz client step (inference S-113)
CrtRand g_lightRandom;                            // MSVCR71's rand() starts at seed 1
} // namespace

CrtRand &W3DLightDraw::clientRandom()
{
	return g_lightRandom;
}

W3DLightDraw::W3DLightDraw(Thing *thing, const ModuleData *moduleData)
	: DrawableModule(thing, moduleData), m_thing(thing), m_data(dynamic_cast<const W3DLightDrawModuleData *>(moduleData))
{
	// RW 0x4CF121: +0x14 / +0x18 / +0x1C = 0; RW 0x4CF15D: the phase +0x10 = Random_Float * 30.0 (RW 0xBDAE54)
	m_countdown = 0.0f;
	m_step = 0.0f;
	m_height = 0.0f;
	m_phase = (float)((double)clientRandom().randomFloat() * 30.0);
	m_lightIntensity = 1.0f; // LightClass's own until the first draw writes + 0xD0
	m_enabled = true;
	if (m_data)
	{
		updateLight();
	}
}

W3DLightDraw::~W3DLightDraw()
{
	LightPulsePool *pool = getPool();
	if (pool && m_lightHandle >= 0)
	{
		pool->removePersistent(m_lightHandle); // RW 0x4CF5B6: disables and releases the light
		m_lightHandle = -1;
	}
}

LightPulsePool *W3DLightDraw::getPool() const
{
	if (m_pool)
	{
		return m_pool;
	}
	if (m_thing)
	{
		if (const Drawable *d = m_thing->asDrawable())
		{
			return d->drawServices().lightPulses;
		}
	}
	return nullptr;
}

void W3DLightDraw::setLightPool(LightPulsePool *pool)
{
	if (m_pool != pool)
	{
		if (m_pool && m_lightHandle >= 0)
		{
			m_pool->removePersistent(m_lightHandle);
			m_lightHandle = -1;
		}
		m_pool = pool;
		updateLight();
	}
}

float W3DLightDraw::lightRadius() const
{
	return m_data ? m_data->m_radius : 0.0f;
}

RGBColor W3DLightDraw::lightColor() const
{
	// RW 0x004CF18E sets m_ambient (+0xD4) and m_diffuse (+0xE0) separately.
	// The dynamic point light diffuse is Diffuse * the light's Intensity (+ 0xD0; no fallback to Ambient).
	if (!m_data)
	{
		return RGBColor{ 0.0f, 0.0f, 0.0f };
	}
	const RGBColor &base = m_data->m_diffuse;
	return RGBColor{ base.red * m_lightIntensity, base.green * m_lightIntensity, base.blue * m_lightIntensity };
}

Coord3D W3DLightDraw::lightPosition() const
{
	// RW 0x4CF2B5 gives the light the drawable's position (RW 0x67679B) on every draw. reactToTransformChange (RW 0x4CF5EE) sets the bone's
	// transform of AttachToBoneInAnotherModule first, but the draw replaces its translation, so a point light stands at the drawable.
	return m_thing ? *m_thing->getPosition() : Coord3D{ 0.0f, 0.0f, 0.0f };
}

void W3DLightDraw::updateLight()
{
	if (!m_data)
	{
		return;
	}
	LightPulsePool *pool = getPool();
	if (!pool)
	{
		return;
	}
	const Coord3D pos = lightPosition();
	const RGBColor col = lightColor();
	const float rad = lightRadius();
	const bool on = m_enabled && !m_hidden;
	if (m_lightHandle < 0 || (size_t)m_lightHandle >= pool->lights().size())
	{
		if (on)
		{
			m_lightHandle = pool->addPersistent(pos, col, rad);
		}
	}
	else
	{
		pool->updatePersistent(m_lightHandle, pos, col, rad, on);
	}
}

void W3DLightDraw::reactToTransformChange(const Coord3D * /*oldPos*/, float /*oldAngle*/)
{
	// RW 0x004CF5EE: the light takes the drawable's (or the bone's) transform; its translation is the drawable's again at the next draw
	updateLight();
}

void W3DLightDraw::setEnabled(bool enabled)
{
	m_enabled = enabled;
	updateLight();
}

void W3DLightDraw::setHidden(bool hidden)
{
	if (m_hidden != hidden)
	{
		m_hidden = hidden; // RW 0x4CF29D: setEnabled(!hidden)
		updateLight();
	}
}

void W3DLightDraw::doDrawModule()
{
	// RW 0x4CF2BB: phase += 1.0 / (float)LOGICFRAMES_PER_SECOND (SSE); nothing else without module data (RW 0x4CF2EC)
	m_phase += 1.0f / (float)LOGICFRAMES_PER_SECOND;
	if (!m_data)
	{
		return;
	}
	float height = m_data->m_intensity; // RW 0x4CF2F9
	if (m_data->m_flickerAmplitude > 0.0f) // RW 0x4CF3C4: comiss, jbe
	{
		if (!(0.0f < m_countdown)) // RW 0x4CF3C9: an unordered countdown restarts too
		{
			m_countdown = (float)LOGICFRAMES_PER_SECOND / m_data->m_flickerFrequency; // RW 0x4CF3CF (SSE)
			const float maximum = m_data->m_flickerAmplitude;
			const float minimum = -m_data->m_flickerAmplitude; // RW 0x4CF3E7: fchs, stored as float
			// RW 0x4CF3EF .. 0x4CF40B on the x87: Random_Float * (max - min) + min + Intensity - +0x1C, / countdown, stored as float
			const double r = (double)clientRandom().randomFloat();
			const double v = ((double)maximum - (double)minimum) * r + (double)minimum + (double)height - (double)m_height;
			m_step = (float)(v / (double)m_countdown);
		}
		m_countdown -= 1.0f;         // RW 0x4CF413
		height = m_step + m_height;  // RW 0x4CF420
		m_height = height;
	}
	if (m_data->m_pulseAmplitude > 0.0f) // RW 0x4CF434
	{
		// RW 0x4CF43E: PulseFrequency * phase * 2 pi (SSE), fsin, stored as float; then PulseAmplitude * that + height (SSE). +0x1C keeps the flicker
		const float x = m_data->m_pulseFrequency * m_phase * kTwoPi;
		const float s = (float)std::sin((double)x);
		height = m_data->m_pulseAmplitude * s + height;
	}
	m_lightIntensity = height; // RW 0x4CF479: the light's Intensity (+ 0xD0)
	updateLight();
}

void W3DLightDraw::advance(double elapsedMs)
{
	// Drawable::draw does not reach the modules of a hidden drawable: no draw, the light stays off (RW 0x4CF29D)
	if (m_hidden)
	{
		return;
	}
	m_sinceDrawMs += elapsedMs;
	if (m_sinceDrawMs < kDrawIntervalMs)
	{
		return;
	}
	// one draw per client frame at most: a slow frame draws once, as retail's does; the remainder carries at most one step
	m_sinceDrawMs = std::min(m_sinceDrawMs - kDrawIntervalMs, kDrawIntervalMs);
	doDrawModule();
}

void W3DLightDraw::xfer(Xfer &x)
{
	// RW 0x4CF488: +0x10 .. +0x1C as reals (the light itself is not saved)
	SnapshotXfer::version(x, 1, 1);
	x.xferReal(&m_phase);
	x.xferReal(&m_countdown);
	x.xferReal(&m_step);
	x.xferReal(&m_height);
}

void W3DLightDraw::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<W3DLightDrawModuleData>("W3DLightDraw", MODULETYPE_DRAW);
	modules.bindModuleProc("W3DLightDraw", MODULETYPE_DRAW, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
		const auto *typed = dynamic_cast<const W3DLightDrawModuleData *>(data);
		return std::make_unique<W3DLightDraw>(thing, typed);
	});
}
