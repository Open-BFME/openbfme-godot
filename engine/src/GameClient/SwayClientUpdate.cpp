// OpenBFME. GPL-3.0.
// See GameClient/SwayClientUpdate.h for sources, donor facts, and inference notes.

#include "GameClient/SwayClientUpdate.h"

#include "Common/Thing/ModuleFactory.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DDrawServices.h"
#include "Libraries/WWVegas/WWMath/matrix3d.h"

#include <cmath>
#include <memory>
#include <stdexcept>
#include <string>

namespace
{
// WWMath Matrix3D::In_Place_Pre_Rotate_X / Y: pre-multiplies the 3x3 rotation part.
void preRotateX(Matrix3D &m, float theta)
{
	const float c = std::cos(theta);
	const float s = std::sin(theta);
	for (int col = 0; col < 3; ++col)
	{
		const float r1 = m.Row[1][col];
		const float r2 = m.Row[2][col];
		m.Row[1][col] = c * r1 - s * r2;
		m.Row[2][col] = s * r1 + c * r2;
	}
}

void preRotateY(Matrix3D &m, float theta)
{
	const float c = std::cos(theta);
	const float s = std::sin(theta);
	for (int col = 0; col < 3; ++col)
	{
		const float r0 = m.Row[0][col];
		const float r2 = m.Row[2][col];
		m.Row[0][col] = c * r0 + s * r2;
		m.Row[2][col] = -s * r0 + c * r2;
	}
}
} // namespace

void SwayClientUpdateModuleData::buildFieldParse(MultiIniFieldParse &)
{
}

SwayClientUpdate::SwayClientUpdate(Thing *thing, const SwayClientUpdateModuleData *data)
	: DrawableModule(thing, data)
{
}

bool SwayClientUpdate::updateSway(const ScriptEngine::BreezeInfo &breeze, float drawableYaw, W3DDrawRandom &clientRng, int maxFPS)
{
	const float denom = (float)maxFPS * (float)breeze.breezePeriod;
	if (!(denom > 0.0f))
	{
		return false;
	}
	if (breeze.randomness == 0.0f)
	{
		m_curValue = 0.0f;
	}
	const float delta = breeze.randomness * 0.5f;
	const float lo = 1.0f - delta;
	const float hi = 1.0f + delta;
	m_curAngleLimit = breeze.intensity * clientRng.real(lo, hi);
	const float deltaRand = clientRng.real(lo, hi);
	m_curDelta = (deltaRand / denom) * kTwoPi;
	m_leanAngle = breeze.lean * clientRng.real(lo, hi);
	m_curVersion = breeze.breezeVersion;

	const float angle = breeze.direction - drawableYaw;
	m_directionX = std::sin(angle);
	m_directionY = std::cos(angle);
	return true;
}

bool SwayClientUpdate::clientUpdate(const ScriptEngine::BreezeInfo &breeze, float drawableYaw, bool visible, bool stopOnDeadOrBurned,
	Matrix3D &instanceMatrix, W3DDrawRandom &clientRng, int maxFPS)
{
	if (!m_swaying)
	{
		return false;
	}
	if (breeze.breezeVersion != m_curVersion)
	{
		if (!updateSway(breeze, drawableYaw, clientRng, maxFPS))
		{
			return false;
		}
	}
	else if (!visible)
	{
		return false;
	}

	m_curValue += m_curDelta;
	if (m_curValue > kTwoPi)
	{
		m_curValue -= kTwoPi;
	}
	const float targetAngle = std::sin(m_curValue) * m_curAngleLimit + m_leanAngle;
	const float deltaAngle = targetAngle - m_curAngle;

	preRotateX(instanceMatrix, -deltaAngle * m_directionX);
	preRotateY(instanceMatrix, deltaAngle * m_directionY);
	m_curAngle = targetAngle;

	if (stopOnDeadOrBurned)
	{
		m_swaying = false;
	}
	return true;
}

void SwayClientUpdate::registerClass(ModuleFactory &modules)
{
	static const char kName[] = "SwayClientUpdate"; // registration RW 0x65BA63
	modules.bindTypedData<SwayClientUpdateModuleData>(kName, MODULETYPE_CLIENT_UPDATE);
	modules.bindModuleProc(kName, MODULETYPE_CLIENT_UPDATE,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const SwayClientUpdateModuleData *typed = dynamic_cast<const SwayClientUpdateModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error(std::string(kName) + ": the module data is not typed");
			}
			return std::make_unique<SwayClientUpdate>(thing, typed);
		});
}
