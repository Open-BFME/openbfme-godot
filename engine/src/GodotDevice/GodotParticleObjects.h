// OpenBFME. GPL-3.0.
//
// Draws what RenderObjectDraw places (GameClient/ParticleRenderObject.h): one W3D model per DRAWABLE particle, through a W3DInstancer of its own. The
// instances of particles that are gone wait for the next particle of the same model (an instancer never reuses the id of a removed one).

#pragma once

#include "GameClient/ParticleRenderObject.h"

#include <godot_cpp/classes/node3d.hpp>

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace FXParticleSystem
{
class FXParticleSystemTemplateStore;
}

namespace godot
{

class RetailFileSystem;
class ShaderWarmup;
class W3DInstancer;

class ParticleObjects
{
public:
	// A new instancer below `parent` on the mounted archives; the one of before goes
	void setup(Node3D &parent, const Ref<RetailFileSystem> &fs);
	// The models of every DRAWABLE template, built ahead of their first use, and their shaders
	void warm(const FXParticleSystem::FXParticleSystemTemplateStore &templates, ShaderWarmup &out);
	void prepare(const std::string &name);
	void warm_prepared(ShaderWarmup &out);
	// `seconds`: the client time of the placements (RenderObjectClock)
	void update(const std::vector<FXParticleSystem::RenderObjectPlacement> &placements, double seconds);
	int64_t count() const { return (int64_t)m_live.size(); }

private:
	struct Model
	{
		int64_t id = -1;
		std::string clip;             ///< NAME.NAME, empty without one
		std::vector<int64_t> waiting; ///< instances without a particle
	};
	struct Live
	{
		int64_t instance = -1;
		Model *model = nullptr;
		std::uint64_t pass = 0; ///< the update that placed it last
	};
	Model &modelOf(const std::string &name);

	W3DInstancer *m_instancer = nullptr; ///< a child of `parent`
	std::map<std::string, Model> m_models;
	std::map<std::pair<FXParticleSystem::ParticleSystemID, std::uint32_t>, Live> m_live; ///< by system and particle
	std::uint64_t m_pass = 0;
};

} // namespace godot
