// OpenBFME. GPL-3.0.
// The camera distance fade of a model draw module (AlphaCameraFadeOuterRadius / AlphaCameraFadeInnerRadius / AlphaCameraAtInnerRadius): a mountain over a
// cave, a mine's ceiling or a tall tree fades out while the camera is close to it, so the units below it are seen.
//
// TARGET FACTS (RotWK RW 0x4B52C8, BFME2 0x4B5A72: the same instructions; called at RW 0x4BF586 by advanceAnimation RW 0x4BF560, which
// doDrawModule RW 0x4C72BE runs once a drawn frame through RW 0x4BFAF4):
//   - a module whose AlphaCameraAtInnerRadius (module data + 0x14C) is not below 1 has no fade (RW 0x4B52F4);
//   - the distance is the horizontal one, from the view's camera position (TheTacticalView vslot 0x11C, RW 0x487668: the 3D camera's own position, not what
//     it looks at) to the drawable's (RW 0x676711: the interpolated one); squares are compared;
//   - at the outer radius (+ 0x144) or beyond: shown, opacity 1 (RW 0x4B535E); at the inner radius (+ 0x148) or closer: AlphaCameraAtInnerRadius
//     (RW 0x4B53BA); between them linear in the distance (RW 0x4B53C9 .. 0x4B5401);
//   - an opacity of 0 hides the render object (RW 0x4B5438, its vslot 0x194), and so does ANY fade while EffectsLOD (TheGameLODManager RW 0xDE3B84 + 0x1778)
//     is Low or VeryLow (RW 0x4B5413): there the model disappears at the outer radius without a transition.

#pragma once

#include <cmath>

namespace CameraDistanceFade
{

struct Settings
{
	float outerRadius = 0.0f;
	float innerRadius = 0.0f;
	float atInnerRadius = 1.0f;

	bool active() const { return atInnerRadius < 1.0f; }
};

// the opacity the model is drawn with; 0: hidden. `distanceSquared` is the horizontal distance's square
inline float opacityAt(const Settings &s, float distanceSquared, int effectsLOD)
{
	if (!s.active() || distanceSquared >= s.outerRadius * s.outerRadius)
	{
		return 1.0f;
	}
	if (effectsLOD <= 1)
	{
		return 0.0f;
	}
	float opacity = s.atInnerRadius;
	if (s.innerRadius * s.innerRadius < distanceSquared)
	{
		const float range = s.outerRadius - s.innerRadius;
		const float inside = std::sqrt(distanceSquared) - s.innerRadius;
		opacity = ((range - inside) * s.atInnerRadius + inside) / range;
	}
	return opacity > 0.0f ? opacity : 0.0f;
}

} // namespace CameraDistanceFade
