// OpenBFME. GPL-3.0. See GodotParticleObjects.h.

#include "GodotDevice/GodotParticleObjects.h"

#include "GameClient/ObjectShadow.h"
#include "GodotDevice/GodotRetailFileSystem.h"
#include "GodotDevice/GodotShaderWarmup.h"
#include "GodotDevice/GodotW3DInstancer.h"

using namespace FXParticleSystem;

namespace godot
{
namespace
{

// SAGE (x, y, z) is Godot (x, z, -y), for the world and for the model alike
Transform3D toGodotSpace(const Matrix3D &m)
{
	const auto &r = m.Row;
	return Transform3D(Basis(r[0][0], r[0][2], -r[0][1], r[2][0], r[2][2], -r[2][1], -r[1][0], -r[1][2], r[1][1]), Vector3(r[0][3], r[2][3], -r[1][3]));
}

float materialOf(const RenderObjectPlacement &p)
{
	// RW 0x965231: the shader picks the material value the particle replaces
	W3DParticleMaterial what = W3DParticleMaterial::Authored;
	switch (p.shader)
	{
	case PARTICLE_SHADER_W3D_DIFFUSE: what = W3DParticleMaterial::Diffuse; break;
	case PARTICLE_SHADER_W3D_ALPHA: what = W3DParticleMaterial::Opacity; break;
	case PARTICLE_SHADER_W3D_EMISSIVE: what = W3DParticleMaterial::Emissive; break;
	default: break;
	}
	return W3D_Pack_Particle_Material(what, p.color[0], p.color[1], p.color[2], p.alpha);
}
} // namespace

void ParticleObjects::setup(Node3D &parent, const Ref<RetailFileSystem> &fs)
{
	if (m_instancer)
	{
		m_instancer->queue_free();
	}
	m_models.clear();
	m_live.clear();
	m_instancer = memnew(W3DInstancer);
	m_instancer->set_name("ParticleObjects");
	m_instancer->set_shadow_receiving(true);
	m_instancer->set_auto_update(false);
	parent.add_child(m_instancer);
	m_instancer->setup(fs);
	m_instancer->Set_Particle_Materials(true);
	m_instancer->set_playing(false); // update() gives the time
}

ParticleObjects::Model &ParticleObjects::modelOf(const std::string &name)
{
	const auto added = m_models.try_emplace(name);
	Model &model = added.first->second;
	if (added.second)
	{
		model.id = m_instancer->add_model(String::utf8(name.c_str(), (int64_t)name.size()));
		const std::string clip = name + "." + name; // RW 0x5FBBC4
		if (m_instancer->has_clip(clip))
		{
			model.clip = clip;
		}
	}
	return model;
}

void ParticleObjects::warm_prepared(ShaderWarmup &out)
{
	if (m_instancer && !m_models.empty()) m_instancer->warm_built_shaders(out);
}

void ParticleObjects::prepare(const std::string &name)
{
	// Use the same instancer and key as the first actual particle. Missing
	// models keep the usual runtime diagnostics rather than caching failure.
	if (m_instancer && !m_models.count(name) && m_instancer->has_model(name)) modelOf(name);
}

void ParticleObjects::warm(const FXParticleSystemTemplateStore &templates, ShaderWarmup &out)
{
	if (!m_instancer)
	{
		return;
	}
	std::vector<ShaderWarmupModel> models;
	std::map<std::string, bool> seen;
	for (const std::string &name : templates.templateNames())
	{
		const ParticleSystemTemplate *t = templates.findTemplate(name);
		const FXParticleSystem::ModuleData *draw = t ? t->module(MODULE_CATEGORY_DRAW) : nullptr;
		if (!draw || draw->classId != MODULE_RENDER_OBJECT_DRAW || t->info().m_particleType != PARTICLE_TYPE_DRAWABLE)
		{
			continue;
		}
		const std::string model = RenderObjectName(t->info().m_particleTypeName);
		if (!seen.emplace(model, true).second || !m_instancer->has_model(model))
		{
			continue; // 15 of retail's 58 models are in no archive: their particles have no render object
		}
		modelOf(model);
		ShaderWarmupModel w;
		w.name = model;
		w.plain = true;
		models.push_back(std::move(w));
	}
	m_instancer->warm_shaders(models, out);
}

void ParticleObjects::update(const std::vector<RenderObjectPlacement> &placements, double seconds)
{
	if (!m_instancer || (placements.empty() && m_live.empty()))
	{
		return;
	}
	++m_pass;
	for (const RenderObjectPlacement &p : placements)
	{
		Live &live = m_live[{ p.system, p.particle }];
		live.pass = m_pass;
		const Transform3D transform = toGodotSpace(p.transform);
		if (!live.model)
		{
			live.model = &modelOf(p.model);
			const String clip = String::utf8(live.model->clip.c_str(), (int64_t)live.model->clip.size());
			if (live.model->waiting.empty())
			{
				live.instance = live.model->id < 0 ? -1 : m_instancer->add_instance(live.model->id, transform, clip, p.clipStart, 1.0);
				m_instancer->set_instance_shadow_caster(live.instance, ObjectShadow::CASTER_MAPPING); // retail's shadow map draws the whole scene (ObjectShadow.h)
			}
			else
			{
				live.instance = live.model->waiting.back();
				live.model->waiting.pop_back();
				m_instancer->set_instance_clip(live.instance, clip, p.clipStart, 1.0);
				m_instancer->set_instance_opacity(live.instance, 1.0);
			}
		}
		m_instancer->set_instance_transform(live.instance, transform);
		m_instancer->set_instance_particle_material(live.instance, materialOf(p));
	}
	for (auto it = m_live.begin(); it != m_live.end();)
	{
		if (it->second.pass == m_pass)
		{
			++it;
			continue;
		}
		if (it->second.instance >= 0)
		{
			m_instancer->set_instance_opacity(it->second.instance, 0.0); // not drawn
			m_instancer->set_instance_clip(it->second.instance, String(), 0.0, 1.0); // nor posed
			it->second.model->waiting.push_back(it->second.instance);
		}
		it = m_live.erase(it);
	}
	m_instancer->set_global_time(seconds);
	m_instancer->update_now();
}

} // namespace godot
