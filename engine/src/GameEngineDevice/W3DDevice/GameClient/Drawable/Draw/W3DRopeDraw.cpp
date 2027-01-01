// OpenBFME. GPL-3.0. Both editions have no W3DRopeDraw field table. BFME2 routines (RVAs): ctor 0x000CA752,
// initRopeParms 0x000CAC25, segment builder 0x000CA84D, draw step 0x000CACA8.

#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DRopeDraw.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace
{
constexpr float kTwoPi = 6.283185307179586f; // BFME2 RVA 0x000CA9F1 / 0x000CACA8
}

void W3DRopeDraw::initRopeParms(float length, float width, const RGBColor &color, float wobbleLength, float wobbleAmplitude, float wobbleRate,
	const std::vector<std::pair<float, float>> &wobbleAxes)
{
	const float nextMaxLength = std::max(length, 1.0f);
	const float nextWobbleLength = std::min(wobbleLength, nextMaxLength);
	if (!(nextWobbleLength > 0.0f))
	{
		throw std::invalid_argument("W3DRopeDraw: WobbleLength must produce a positive retail segment count");
	}
	const size_t required = static_cast<size_t>(std::ceil(nextMaxLength / nextWobbleLength));
	if (wobbleAxes.size() != required)
	{
		throw std::invalid_argument("W3DRopeDraw: client wobble axes do not match the retail segment count");
	}
	m_maxLength = nextMaxLength;
	m_curLength = 0.0f;
	m_width = width;
	m_color = color;
	m_wobbleLength = nextWobbleLength;
	m_wobbleAmplitude = wobbleAmplitude;
	m_wobbleRate = wobbleRate;
	m_currentZOffset = 0.0f;
	m_wobbleAxes = wobbleAxes;
}

void W3DRopeDraw::setRopeSpeed(float current, float maximum, float acceleration)
{
	m_currentSpeed = current;
	m_maxSpeed = maximum;
	m_acceleration = acceleration;
}

std::vector<W3DRopeSegment> W3DRopeDraw::drawStep(const Coord3D &position)
{
	std::vector<W3DRopeSegment> out;
	if (!m_wobbleAxes.empty())
	{
		out.reserve(m_wobbleAxes.size());
		const float deflection = std::sin(m_currentWobblePhase) * m_wobbleAmplitude;
		Coord3D start{ position.x, position.y, position.z + m_currentZOffset };
		const float eachLength = m_curLength / static_cast<float>(m_wobbleAxes.size());
		for (const auto &axis : m_wobbleAxes)
		{
			const Coord3D end{ position.x + deflection * axis.first, position.y + deflection * axis.second, start.z - eachLength };
			out.push_back({ start, end });
			start = end;
		}
	}

	m_currentWobblePhase += m_wobbleRate;
	if (m_currentWobblePhase > kTwoPi)
	{
		m_currentWobblePhase -= kTwoPi;
	}
	m_currentZOffset += m_currentSpeed;
	m_currentSpeed += m_acceleration;
	if (m_currentSpeed > m_maxSpeed)
	{
		m_currentSpeed = m_maxSpeed;
	}
	else if (m_currentSpeed < -m_maxSpeed)
	{
		m_currentSpeed = -m_maxSpeed;
	}
	return out;
}
