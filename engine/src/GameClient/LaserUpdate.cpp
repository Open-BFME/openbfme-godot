// OpenBFME. GPL-3.0.
// See GameClient/LaserUpdate.h for the target facts.

#include "GameClient/LaserUpdate.h"

#include "Common/INI.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameClient/Drawable.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

using FXParticleSystem::INVALID_PARTICLE_SYSTEM_ID;
using FXParticleSystem::ParticleSystemID;

namespace
{
#define LU_OFF(member) (int)offsetof(LaserUpdateModuleData, member)
// RW 0xC2D890
const FieldParse kLaserUpdateFieldParse[] = {
	{ "MuzzleParticleSystem", INI::parseAsciiString, nullptr, LU_OFF(m_muzzleParticleSystem) },
	{ "TargetParticleSystem", INI::parseAsciiString, nullptr, LU_OFF(m_targetParticleSystem) },
	{ "ParentFireBoneName", INI::parseAsciiString, nullptr, LU_OFF(m_parentFireBoneName) },
	{ "ParentFireBoneOnTurret", INI::parseBool, nullptr, LU_OFF(m_parentFireBoneOnTurret) },
	{ "LaserLifetime", INI::parseReal, nullptr, LU_OFF(m_laserLifetime) },
	{ nullptr, nullptr, nullptr, 0 }
};
#undef LU_OFF

constexpr float kClientFramesPerMs = 0.03f; // RW 0xD9F624

Coord3D halfway(const Coord3D &a, const Coord3D &b)
{
	return Coord3D{ (a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, (a.z + b.z) * 0.5f };
}
} // namespace

void LaserUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kLaserUpdateFieldParse);
}

std::string LaserUpdate::stopLine()
{
	return "[S-7800] a laser (LaserUpdate, RW 0x764E88 / BFME2 0x763233) runs for an FXList's Laser nugget, with its particle systems; W3DLaserDraw copies its typed "
		   "endpoint / width state but its beam mesh is not drawn (S-7860); a ParentFireBoneOnTurret bone (RW 0x68E807) is not looked up and makes no laser; the lasers of SpecialAbilityUpdate "
		   "(RW 0x852914) and AssistedTargetingUpdate (RW 0x88A1E6) are not made";
}

LaserUpdate::LaserUpdate(Thing *thing, const LaserUpdateModuleData *data) : DrawableModule(thing, data), m_data(data)
{
}

LaserUpdate::~LaserUpdate()
{
	if (m_particleSystem != INVALID_PARTICLE_SYSTEM_ID)
	{
		m_systems->destroyParticleSystemByID(m_particleSystem);
	}
	if (m_targetParticleSystem != INVALID_PARTICLE_SYSTEM_ID)
	{
		m_systems->destroyParticleSystemByID(m_targetParticleSystem);
	}
}

ParticleSystemID LaserUpdate::makeSystem(Client &client, const std::string &name)
{
	const FXParticleSystem::ParticleSystemTemplate *t = name.empty() ? nullptr : client.laserParticleTemplate(name);
	if (!t)
	{
		return INVALID_PARTICLE_SYSTEM_ID; // RW 0x765331: an unknown name makes none, without a word
	}
	m_systems = &client.laserParticleSystems();
	const ParticleSystemID id = m_systems->createParticleSystem(t, true);
	if (FXParticleSystem::ParticleSystem *s = m_systems->findParticleSystemByID(id))
	{
		s->setSaveable(false); // OpenBFME: retail saves them, and their ids with the laser (RW 0x764C4D); here a load gives no laser back (S-5011) to end them
	}
	return id;
}

void LaserUpdate::placeSystems(Client &client)
{
	FXParticleSystem::ParticleSystemManager &systems = client.laserParticleSystems();
	if (FXParticleSystem::ParticleSystem *s = systems.findParticleSystemByID(m_particleSystem))
	{
		s->setPosition(m_startPos);
	}
	if (FXParticleSystem::ParticleSystem *s = systems.findParticleSystemByID(m_targetParticleSystem))
	{
		s->setPosition(m_endPos);
	}
}

bool LaserUpdate::initLaser(Client &client, std::uint32_t parentObject, const Coord3D *startPos, const Coord3D *endPos, int sizeDeltaFrames)
{
	const std::uint32_t now = client.laserFrame();
	if (sizeDeltaFrames > 0)
	{
		m_widening = true;
		m_widenStartFrame = now;
		m_widenFinishFrame = now + (std::uint32_t)sizeDeltaFrames;
		m_currentWidthScalar = 0.0f;
	}
	else if (sizeDeltaFrames < 0)
	{
		m_decaying = true;
		m_decayStartFrame = now;
		m_decayFinishFrame = now - (std::uint32_t)sizeDeltaFrames;
		m_currentWidthScalar = 1.0f;
	}
	m_expiryFrame = (std::uint32_t)(std::int64_t)((float)now + kClientFramesPerMs * m_data->m_laserLifetime); // the low half of a 64-bit truncation, as retail's

	if (parentObject != 0 && !m_data->m_parentFireBoneName.empty())
	{
		if (!client.laserLogicBone(parentObject, m_data->m_parentFireBoneName, m_data->m_parentFireBoneOnTurret, m_startPos))
		{
			return false; // RW 0x765292 / 0x7652C1
		}
	}
	else if (startPos)
	{
		m_startPos = *startPos;
	}
	else
	{
		return false;
	}
	if (!endPos)
	{
		return false; // RW 0x765300
	}
	m_endPos = *endPos;

	if (m_particleSystem == INVALID_PARTICLE_SYSTEM_ID)
	{
		m_particleSystem = makeSystem(client, m_data->m_muzzleParticleSystem);
		const ParticleSystemID target = makeSystem(client, m_data->m_targetParticleSystem);
		if (target != INVALID_PARTICLE_SYSTEM_ID)
		{
			m_targetParticleSystem = target;
		}
	}
	placeSystems(client);

	// RW 0x76543F: halfway between the points given. Retail reads the start even when a bone replaced it; every caller gives one
	const Coord3D middle = halfway(startPos ? *startPos : m_startPos, *endPos);
	getDrawable()->setPosition(&middle);
	m_dirty = true;
	return true;
}

bool LaserUpdate::initLaserBetween(Client &client, std::uint32_t parentObject, std::uint32_t source, std::uint32_t target, int sizeDeltaFrames)
{
	Coord3D start, end;
	if (source == 0 || target == 0 || !client.laserDrawablePosition(source, start) || !client.laserDrawablePosition(target, end))
	{
		return true; // RW 0x7654A8: nothing; the expiry frame 0 ends the laser in the next client frame
	}
	m_parentID = source;
	m_targetID = target;
	return initLaser(client, parentObject, &start, &end, sizeDeltaFrames);
}

void LaserUpdate::setDecayFrames(Client &client, std::uint32_t decayFrames)
{
	if (decayFrames > 0)
	{
		m_decaying = true;
		m_decayStartFrame = client.laserFrame();
		m_decayFinishFrame = m_decayStartFrame + decayFrames;
		m_currentWidthScalar = 1.0f;
	}
}

bool LaserUpdate::clientUpdate(Client &client)
{
	const std::uint32_t now = client.laserFrame();
	if (now > m_expiryFrame)
	{
		return false;
	}
	if (m_decaying)
	{
		m_currentWidthScalar = 1.0f - (float)(now - m_decayStartFrame) / (float)(m_decayFinishFrame - m_decayStartFrame);
		if (m_currentWidthScalar <= 0.0f)
		{
			m_currentWidthScalar = 0.0f;
			return false;
		}
	}
	else if (m_widening)
	{
		m_currentWidthScalar = (float)(now - m_widenStartFrame) / (float)(m_widenFinishFrame - m_widenStartFrame);
		if (m_currentWidthScalar >= 1.0f)
		{
			m_currentWidthScalar = 1.0f;
			m_widening = false;
		}
	}
	m_dirty = true;

	Coord3D start, end;
	if (m_parentID == 0 || m_targetID == 0 || !client.laserDrawablePosition(m_parentID, start) || !client.laserDrawablePosition(m_targetID, end))
	{
		return true;
	}
	float height = 0.0f;
	if (!m_data->m_parentFireBoneName.empty())
	{
		if (!client.laserDrawableBone(m_parentID, m_data->m_parentFireBoneName, start))
		{
			start = Coord3D{ 0.0f, 0.0f, 0.0f }; // RW 0x765021: the result is not tested, the matrix is still the identity
		}
	}
	else
	{
		// OpenBFME: retail's drawable never outlives its object. Here it can by a frame or so: the end then stays where it was
		if (!client.laserObjectHeight(m_parentID, height))
		{
			return true;
		}
		start.z += height * 0.5f;
	}
	if (!client.laserObjectHeight(m_targetID, height))
	{
		return true;
	}
	end.z += height * 0.83f; // RW 0xC2D8F0
	m_startPos = start;
	m_endPos = end;
	placeSystems(client);
	const Coord3D middle = halfway(m_startPos, m_endPos);
	getDrawable()->setPosition(&middle);
	return true;
}

void LaserUpdate::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<LaserUpdateModuleData>("LaserUpdate", MODULETYPE_CLIENT_UPDATE);
	modules.bindModuleProc("LaserUpdate", MODULETYPE_CLIENT_UPDATE, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
		const auto *typed = dynamic_cast<const LaserUpdateModuleData *>(data);
		if (!typed)
		{
			throw std::logic_error("LaserUpdate: the module data is not typed");
		}
		return std::make_unique<LaserUpdate>(thing, typed);
	});
}
