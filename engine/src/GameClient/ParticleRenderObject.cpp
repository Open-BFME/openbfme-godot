// OpenBFME. GPL-3.0. See ParticleRenderObject.h.

#include "GameClient/ParticleRenderObject.h"

#include "Libraries/WWVegas/WW3D2/part_emt.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace FXParticleSystem
{
namespace
{
constexpr int kMaxPerSystem = 0x200; // RW 0x964C00
constexpr float kMinSize = 0.0001f;  // RW 0xBD19E0

// D3DXMatrixRotationX / Y / Z / Axis, whose rows retail reads as the rows of its own column-vector matrix (RW 0x964F0C: 0xB2AA60 copies them): the turn goes
// the other way round than the angle's sign says
void rotationRows(int rotation, float angle, const Particle &p, float out[3][3])
{
	const float c = std::cos(angle), s = std::sin(angle);
	float x = 0.0f, y = 0.0f, z = 0.0f;
	switch (rotation)
	{
	case PARTICLE_ROTATION_X: x = 1.0f; break;
	case PARTICLE_ROTATION_Y: y = 1.0f; break;
	case PARTICLE_ROTATION_V: // RW 0x964E08: about the velocity, its y negated
	{
		const float length = std::sqrt(p.vel.x * p.vel.x + p.vel.y * p.vel.y + p.vel.z * p.vel.z);
		if (length > 0.0f)
		{
			x = p.vel.x / length;
			y = -p.vel.y / length;
			z = p.vel.z / length;
		}
		break;
	}
	default: z = 1.0f; break;
	}
	const float t = 1.0f - c;
	const float rows[3][3] = { { t * x * x + c, t * x * y + s * z, t * x * z - s * y },
		{ t * x * y - s * z, t * y * y + c, t * y * z + s * x },
		{ t * x * z + s * y, t * y * z - s * x, t * z * z + c } };
	for (int i = 0; i < 3; ++i)
	{
		std::copy(std::begin(rows[i]), std::end(rows[i]), out[i]);
	}
}

Matrix3D transformOf(const ParticleSystem &s, const Particle &p, bool sunk, float sinkRate)
{
	Matrix3D m = s.localTransform();
	if (sunk)
	{
		m.Row[2][3] += sinkRate; // RW 0x964EED: the system's own transform, neither turned nor scaled, at the system's place
		return m;
	}
	const UpdateState &u = p.update;
	const int rotation = u.present ? u.rotation : PARTICLE_ROTATION_OFF; // RW 0x5F4458
	if (rotation != PARTICLE_ROTATION_OFF)
	{
		float r[3][3];
		rotationRows(rotation, u.present ? u.angleZ : 0.0f, p, r);
		const Matrix3D l = s.localTransform();
		for (int i = 0; i < 3; ++i)
		{
			for (int k = 0; k < 3; ++k)
			{
				// RW 0x964F27: an untransformed system takes the turn alone
				m.Row[i][k] = s.isLocalIdentity() ? r[i][k] : l.Row[i][0] * r[0][k] + l.Row[i][1] * r[1][k] + l.Row[i][2] * r[2][k];
			}
		}
	}
	// RW 0x5F43C1 / 0x5F43E8 / 0x5F440F: 1 without an Update module; DefaultUpdate has one size (its vtable slots + 0x14 .. + 0x1C are the same function)
	for (int k = 0; k < 3; ++k)
	{
		const float size = std::max(!u.present ? 1.0f : u.isRenderObject ? u.size[k] : u.size[0], kMinSize);
		for (int i = 0; i < 3; ++i)
		{
			m.Row[i][k] *= size;
		}
	}
	m.Set_Translation(Vector3(p.pos.x, p.pos.y, p.pos.z));
	return m;
}
} // namespace

std::string RenderObjectName(const std::string &particleName)
{
	return particleName.size() > 4 ? particleName.substr(0, particleName.size() - 4) : std::string();
}

double RenderObjectClock(std::uint32_t clientFrame)
{
	return clientFrame * (W3DEmitterWorld::kFrameLengthMs / 1000.0);
}

std::vector<RenderObjectPlacement> PlaceRenderObjects(ParticleSystemManager &manager)
{
	std::vector<RenderObjectPlacement> out;
	manager.forEachSystem([&](const ParticleSystem &s) {
		const ModuleData *draw = s.drawModule();
		if (!draw || draw->classId != MODULE_RENDER_OBJECT_DRAW || s.particleType() != PARTICLE_TYPE_DRAWABLE)
		{
			return;
		}
		const RenderObjectDrawModuleData &data = static_cast<const RenderObjectDrawModuleData &>(*draw);
		int placed = 0;
		for (int i = s.firstParticle(); i >= 0 && placed < kMaxPerSystem; i = manager.particle(i).sysNext)
		{
			const Particle &p = manager.particle(i);
			if (!p.hasRenderObject)
			{
				continue;
			}
			++placed;
			RenderObjectPlacement o;
			o.system = s.id();
			o.particle = p.particleID;
			o.clipStart = -RenderObjectClock(p.createFrame);
			o.model = RenderObjectName(s.info().m_particleTypeName);
			o.shader = s.shaderType();
			const bool sunk = data.m_sinkOnTerrainCollision && p.pos.z < manager.environment().groundHeight(p.pos.x, p.pos.y); // RW 0x964D65
			o.transform = transformOf(s, p, sunk, data.m_sinkRate);
			o.alpha = p.alpha.present ? p.alpha.alpha : 0.0f;
			for (int k = 0; k < 3; ++k)
			{
				o.color[k] = p.color.present ? p.color.color[k] * o.alpha : 0.0f;
			}
			out.push_back(std::move(o));
		}
	});
	return out;
}

} // namespace FXParticleSystem
