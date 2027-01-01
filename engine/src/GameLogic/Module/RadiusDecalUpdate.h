// OpenBFME. GPL-3.0.
// RadiusDecalUpdate retains its active state and update cadence; the radius decal renderer is presentation-only.
#pragma once

#include "GameLogic/Module/UpdateModule.h"

#include "Common/INI.h"

#include <string>

class ModuleFactory;

class RadiusDecalUpdate : public UpdateModule
{
public:
	OBFME_MODULE_XFER(RadiusDecalUpdate)
	RadiusDecalUpdate(Thing *thing, const ModuleData *data);
	void createRadiusDecal(const std::string &templateName, float radius, const Coord3D &position);
	void setKillWhenNoLongerAttacking(bool kill) { m_killWhenNoLongerAttacking = kill; }
	UpdateSleepTime update() override;
	void crc(StateHasher &hasher) const override;
	static void registerClass(ModuleFactory &factory);

private:
	bool m_killWhenNoLongerAttacking = false;
	bool m_active = false;
	std::string m_templateName;
	float m_radius = 0.0f;
	Coord3D m_position{};
};
