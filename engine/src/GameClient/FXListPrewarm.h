// OpenBFME. GPL-3.0.
#pragma once

#include "GameClient/FXList.h"
#include "GameClient/ParticleRenderObject.h"

// Event is a multi-slot category. Visit every authored event in order;
// a caller preparing the referenced list stops after that one hop.
template <class Visit>
void visitParticleEventFX(const FXParticleSystem::ParticleSystemTemplate &particle, const Visit &visit)
{
	for (const auto &module : particle.events())
	{
		const auto *event = static_cast<const FXParticleSystem::EventModuleData *>(module.get());
		if (event && !event->m_eventFX.empty()) visit(event->m_eventFX);
	}
}

// Visit only direct references. Loading must not play the list, roll delays
// or create systems. Ordinary sprite textures are handled by preload_textures.
template <class Model, class Decal>
void visitFXListResources(const FXList &list, const FXParticleSystem::FXParticleSystemTemplateStore &templates,
	const Model &model, const Decal &decal)
{
	for (const auto &n : list.nuggets())
	{
		if (const auto *p = dynamic_cast<const ParticleSystemFXNugget *>(n.get()))
		{
			const auto *t = templates.findTemplate(p->m_name);
			if (!t || t->info().m_particleType != FXParticleSystem::PARTICLE_TYPE_DRAWABLE) continue;
			const auto *draw = t->module(FXParticleSystem::MODULE_CATEGORY_DRAW);
			if (!draw || draw->classId != FXParticleSystem::MODULE_RENDER_OBJECT_DRAW) continue;
			const auto name = FXParticleSystem::RenderObjectName(t->info().m_particleTypeName);
			if (!name.empty()) model(name);
		}
		else if (const auto *d = dynamic_cast<const DynamicDecalFXNugget *>(n.get()))
		{
			if (!d->m_decalName.empty()) decal(d->m_decalName, d->m_shader == 1);
		}
	}
}
