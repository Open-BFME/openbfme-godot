// OpenBFME. GPL-3.0.
#pragma once

#include "GameClient/ClientEffects.h"

// Presentation only. One entry per texture and blend mode. Keep the inputs
// used by BuildFXDecalGrid and the vertex colours in their original order.
// Playback can replace its whole decal vector between two client steps.
class FXDecalMeshCache
{
public:
	using Group = std::vector<const DecalFx *>;

	template <class Height>
	bool matches(const Group &group, std::uint32_t frame, Height height) const
	{
		if (group.size() != m_inputs.size()) return false;
		for (std::size_t i = 0; i < group.size(); ++i)
		{
			const auto &d = group[i]->desc;
			const auto &old = m_inputs[i];
			if (d.position.x != old.x || d.position.y != old.y || d.yaw != old.yaw || d.size != old.size ||
				d.color != old.color || group[i]->opacityAt(frame) != old.opacity) return false;
		}
		// FXPlaybackWorld exposes no height-map revision. Check the actual
		// sampled heights so a deformation inside a footprint invalidates
		// the mesh, even when its centre and all four corners are unchanged.
		for (const auto &p : m_samples)
		{
			if (height(p.x, p.y) != p.z) return false;
		}
		return true;
	}

	void beginMesh(const Group &group, std::uint32_t frame)
	{
		m_samples.clear();
		m_inputs.clear();
		for (const auto *decal : group)
		{
			const auto &d = decal->desc;
			m_inputs.push_back({ d.position.x, d.position.y, d.yaw, d.size, d.color, decal->opacityAt(frame) });
		}
	}

	float recordHeight(float x, float y, float z)
	{
		m_samples.push_back({ x, y, z });
		return z;
	}

private:
	struct Input
	{
		float x, y, yaw, size;
		std::uint32_t color;
		int opacity;
	};
	std::vector<Input> m_inputs;
	std::vector<Coord3D> m_samples;
};
