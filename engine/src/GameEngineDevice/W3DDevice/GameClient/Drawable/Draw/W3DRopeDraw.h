// OpenBFME. GPL-3.0. RotWK ctor RW 0x4C9F37 / BFME2 RVA 0x000CA752: current length 0, max length 1, width 0.5, black, speed/accel 0, wobble length 1,
// wobble amplitude/rate/phase/z-offset 0. There is no retail ModuleData table; runtime values come from RopeDrawInterface.

#pragma once

#include "Common/INI.h"
#include "Common/INIDataTypes.h"
#include "Common/Module.h"

#include <utility>
#include <vector>

class W3DRopeDrawModuleData : public ModuleData
{
public:
	static void buildFieldParse(MultiIniFieldParse &) {}
};

struct W3DRopeSegment
{
	Coord3D start{ 0.0f, 0.0f, 0.0f };
	Coord3D end{ 0.0f, 0.0f, 0.0f };
};

// Client-side rope state from BFME2 0x004CAC25 / 0x004CACA8. Wobble axes are supplied by the caller's
// client-only random stream, keeping presentation randomness outside GameLogic.
class W3DRopeDraw
{
public:
	void initRopeParms(float length, float width, const RGBColor &color, float wobbleLength, float wobbleAmplitude, float wobbleRate,
		const std::vector<std::pair<float, float>> &wobbleAxes);
	void setRopeCurLen(float length) { m_curLength = length; }
	void setRopeSpeed(float current, float maximum, float acceleration);
	std::vector<W3DRopeSegment> drawStep(const Coord3D &position);

	float currentLength() const { return m_curLength; }
	float maxLength() const { return m_maxLength; }
	float width() const { return m_width; }
	const RGBColor &color() const { return m_color; }
	float currentSpeed() const { return m_currentSpeed; }
	float maxSpeed() const { return m_maxSpeed; }
	float acceleration() const { return m_acceleration; }
	float wobbleLength() const { return m_wobbleLength; }
	float wobbleAmplitude() const { return m_wobbleAmplitude; }
	float wobbleRate() const { return m_wobbleRate; }
	float wobblePhase() const { return m_currentWobblePhase; }
	float zOffset() const { return m_currentZOffset; }
	size_t segmentCount() const { return m_wobbleAxes.size(); }

private:
	float m_curLength = 0.0f;
	float m_maxLength = 1.0f;
	float m_width = 0.5f;
	RGBColor m_color{ 0.0f, 0.0f, 0.0f };
	float m_currentSpeed = 0.0f;
	float m_maxSpeed = 0.0f;
	float m_acceleration = 0.0f;
	float m_wobbleLength = 1.0f;
	float m_wobbleAmplitude = 0.0f;
	float m_wobbleRate = 0.0f;
	float m_currentWobblePhase = 0.0f;
	float m_currentZOffset = 0.0f;
	std::vector<std::pair<float, float>> m_wobbleAxes;
};
