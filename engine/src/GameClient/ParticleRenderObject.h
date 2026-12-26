// OpenBFME. GPL-3.0.
//
// RenderObjectDraw: a DRAWABLE particle system (Type = DRAWABLE, Draw = RenderObjectDraw; 135 in retail: light shafts, rocks, bricks, ice) has one W3D render
// object per particle and moves it. What it places, without a graphics API; the device (GodotParticleObjects) draws the models.

#pragma once

#include "GameClient/ParticleSys.h"
#include "Libraries/WWVegas/WWMath/matrix3d.h"

#include <cstdint>
#include <string>
#include <vector>

namespace FXParticleSystem
{

struct RenderObjectPlacement
{
	ParticleSystemID system = INVALID_PARTICLE_SYSTEM_ID;
	std::uint32_t particle = 0;    ///< Particle::particleID, unique within the system
	double clipStart = 0.0;        ///< seconds to add to RenderObjectClock: the model's animation loops from its frame 0 at the creation (RW 0x5FBD49)
	std::string model;
	int shader = 0;                ///< PARTICLE_SHADER_*: W3D_DIFFUSE, W3D_ALPHA and W3D_EMISSIVE replace a material value, the others none
	Matrix3D transform;            ///< SAGE world space
	float color[3] = {};           ///< the particle's colour times its alpha
	float alpha = 0.0f;
};

// The render object a ParticleName names: the constructor of a particle (RW 0x5FBBC4) cuts the last four characters (".w3d") off
std::string RenderObjectName(const std::string &particleName);

// The seconds the models' animations are at in a client frame: WW3D::Sync counts whole milliseconds, 33 a frame (RW 0x44B911)
double RenderObjectClock(std::uint32_t clientFrame);

// RW 0x964C00 (RotWK), 0x962DDB (BFME2): the DRAWABLE systems' particles, in list order
std::vector<RenderObjectPlacement> PlaceRenderObjects(ParticleSystemManager &manager);

} // namespace FXParticleSystem
