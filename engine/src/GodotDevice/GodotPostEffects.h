// OpenBFME. GPL-3.0.
//
// The map's post effects on the 3D view (lane RENDER-4, stop S-1650): PostEffectsChunk "LookupTablePostEffect", the colour grade of
// postfx_lookuptable.fxo (W3DLookupTablePostEffect.h has the target facts and the reference arithmetic).
//
// LookupTablePostEffect is a CompositorEffect at POST_TRANSPARENT that runs after GammaComposite's decode: one compute pass reads the linear 3D colour
// buffer, encodes it to the displayed (gamma) value retail's frame buffer holds, clamps it as the D3D9 frame buffer does, samples the 32^3 lookup
// (LINEAR / CLAMP) at that value, lerps by BlendFactor and decodes back to linear. MapPostEffectsHost (a child of the map root MapTerrainBuilder builds)
// keeps the effect last in the compositor of the camera showing the map and takes it off when the map leaves the tree. The interface is drawn after
// the 3D view and is not graded. lane GPUPERF-1: when the decode directly precedes it, the host leaves the decode to this pass (one full-screen pass
// less; GammaComposite::deferDecodeTo), which then grades the gamma-space buffer and decodes once.

#pragma once

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/compositor_effect.hpp>
#include <godot_cpp/classes/image_texture3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/render_data.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/typed_array.hpp>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace godot
{

class LookupTablePostEffect : public CompositorEffect
{
	GDCLASS(LookupTablePostEffect, CompositorEffect)

public:
	LookupTablePostEffect();
	~LookupTablePostEffect() override;
	// The 32^3 RGBA8 volume of W3DLookupTablePostEffect::VolumeFromStrip and the chunk's BlendFactor
	void setLookup(const std::vector<std::uint8_t> &volume, float blend);
	float blend() const { return m_blend; }
	// lane GLOW-1: retail runs the grade only above a low effects LOD (W3DViewDrawPostPass.h; GlowPostEffectHost decides each frame): a suppressed grade draws nothing
	void setSuppressed(bool suppressed) { m_suppressed.store(suppressed); }
	bool suppressed() const { return m_suppressed.load(); }
	// Enhanced-only presentation switch: preserve HDR highlights (> 1.0) across the 3D LUT so selective HDR bloom survives.
	static void setEnhanced(bool enabled) { s_enhanced.store(enabled); }
	static bool enhanced() { return s_enhanced.load(); }
	// Render-time failures (a shader that does not compile, an unsupported colour buffer): reported, never silent
	std::string problem() const;
	int64_t passes() const { return m_passes.load(); }
	int64_t fusedPasses() const { return m_fusedPasses.load(); } // lane GPUPERF-1
	void _render_callback(int32_t p_effect_callback_type, RenderData *p_render_data) override;

protected:
	static void _bind_methods() {}

private:
	void fail(const char *why);
	Ref<ImageTexture3D> m_lookup; // set once, before the effect is on a camera
	float m_blend = 0.0f;
	RID m_shader;
	RID m_pipeline;
	RID m_sampler;
	std::atomic<bool> m_failed{ false };
	mutable std::mutex m_mutex; // m_problem: written on the render thread, read on the main thread
	std::string m_problem;
	std::atomic<int64_t> m_passes{ 0 };
	std::atomic<int64_t> m_fusedPasses{ 0 };
	std::atomic<bool> m_suppressed{ false };
	static std::atomic<bool> s_enhanced;
};

class MapPostEffectsHost : public Node3D
{
	GDCLASS(MapPostEffectsHost, Node3D)

public:
	void setEffect(const Ref<LookupTablePostEffect> &effect) { m_effect = effect; }
	// lane GLOW-1: the glow host reads the grade (the holder is active when an effect is set, RW 0x501B01) and suppresses it at a low effects LOD
	bool hasEffect() const { return m_effect.is_valid(); }
	Ref<LookupTablePostEffect> effect() const { return m_effect; }
	void setSuppressed(bool suppressed)
	{
		if (m_effect.is_valid())
		{
			m_effect->setSuppressed(suppressed);
		}
	}
	void _notification(int what);
	// { installed, passes, blend, problem, suppressed }
	Dictionary get_post_effect_stats() const;

protected:
	static void _bind_methods();

private:
	void ensureOnCamera();
	void removeFromCameras();
	void deferDecode(Viewport *vp, const TypedArray<Ref<CompositorEffect>> &effects); // lane GPUPERF-1
	Ref<LookupTablePostEffect> m_effect;
	std::vector<ObjectID> m_cameras;
};

} // namespace godot
