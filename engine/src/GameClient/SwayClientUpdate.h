// OpenBFME. GPL-3.0.
// SwayClientUpdate: ClientUpdate module that sways a drawable's instance matrix in response to
// ScriptEngine::BreezeInfo, using the client random stream so simulation replays are never affected.
//
// TARGET FACTS (RotWK 2.01 module-registry.json):
//   * Registered as ClientUpdate module "SwayClientUpdate" (type 2, mask 2048 / 0x800,
//     create RW 0x652730, createData RW 0x708243, site RW 0x65BA63, vtable RW 0xC07A30); no extra INI fields.
//
// DONOR FACTS (BFME2 1.06 Tier-A decomp Code/GameEngine/Source/GameClient/Drawable/Update/SwayClientUpdate.cpp):
//   * ctor BFME2 0x004C908B: m_curVersion = -1, m_swaying = true, all angle/direction fields 0.0f.
//   * updateSway BFME2 0x004C9125: when breeze.randomness == 0.0f resets m_curValue = 0.0f; computes
//     delta = randomness * 0.5f; draws three client random values in [1 - delta, 1 + delta] for
//     m_curAngleLimit (intensity * r1), m_curDelta (r2 / (maxFPS * breezePeriod) * 2*pi), and
//     m_leanAngle (lean * r3); copies m_curVersion = breeze.breezeVersion; computes
//     angle = breeze.direction - drawableYaw, m_directionX = sin(angle), m_directionY = cos(angle).
//   * clientUpdate BFME2 0x004C923B: returns immediately when !m_swaying; recomputes updateSway when
//     breeze.breezeVersion != m_curVersion, else returns when drawable is not visible; advances
//     m_curValue += m_curDelta (wrapping modulo 2*pi); targetAngle = sin(m_curValue) * m_curAngleLimit
//     + m_leanAngle; deltaAngle = targetAngle - m_curAngle; pre-rotates instanceMatrix around X by
//     -deltaAngle * m_directionX and around Y by deltaAngle * m_directionY; stores m_curAngle = targetAngle;
//     sets m_swaying = false if the object is BURNED or effectively dead.
//   * ToppleUpdate.cpp:184 stops sway by clearing m_swaying (stopSway()).
//
// INFERENCE:
//   * Presentation-only client module; draws exclusively from W3DDrawRandom (client stream) and never
//     touches simulation state or GameLogicRandom.

#pragma once

#include "Common/Module.h"
#include "GameLogic/ScriptEngine/ScriptEngine.h"

class Matrix3D;
class ModuleFactory;
class MultiIniFieldParse;
class W3DDrawRandom;

class SwayClientUpdateModuleData : public ModuleData
{
public:
	static void buildFieldParse(MultiIniFieldParse &p);
};

class SwayClientUpdate : public DrawableModule
{
public:
	static constexpr int kDefaultMaxFPS = 30;
	static constexpr float kTwoPi = 2.0f * 3.14159265f;

	SwayClientUpdate(Thing *thing, const SwayClientUpdateModuleData *data);

	// BFME2 0x004C9125: recomputes per-drawable jittered sway parameters from the script breeze.
	// Returns false without updating m_curVersion if breezePeriod or maxFPS is non-positive.
	bool updateSway(const ScriptEngine::BreezeInfo &breeze, float drawableYaw, W3DDrawRandom &clientRng, int maxFPS = kDefaultMaxFPS);

	// BFME2 0x004C923B: advances sway by one client frame and applies incremental X/Y pre-rotations to instanceMatrix.
	// Returns true when instanceMatrix was updated.
	bool clientUpdate(const ScriptEngine::BreezeInfo &breeze, float drawableYaw, bool visible, bool stopOnDeadOrBurned, Matrix3D &instanceMatrix,
		W3DDrawRandom &clientRng, int maxFPS = kDefaultMaxFPS);

	// ToppleUpdate.cpp:184 / StructureToppleUpdate RW 0x8ABB78: stops swaying permanently.
	void stopSway() { m_swaying = false; }

	bool isSwaying() const { return m_swaying; }
	int curVersion() const { return m_curVersion; }
	float curValue() const { return m_curValue; }
	float curAngle() const { return m_curAngle; }
	float curDelta() const { return m_curDelta; }
	float curAngleLimit() const { return m_curAngleLimit; }
	float leanAngle() const { return m_leanAngle; }
	float directionX() const { return m_directionX; }
	float directionY() const { return m_directionY; }

	static void registerClass(ModuleFactory &modules);

private:
	float m_curValue = 0.0f;
	float m_curAngle = 0.0f;
	float m_curDelta = 0.0f;
	float m_curAngleLimit = 0.0f;
	float m_leanAngle = 0.0f;
	int m_curVersion = -1;
	bool m_swaying = true;
	float m_directionX = 0.0f;
	float m_directionY = 0.0f;
};
