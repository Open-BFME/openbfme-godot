// OpenBFME. GPL-3.0.
//
// Enhanced-mode 2-pass Vulkan compute post-pass (presentation only, zero Original-mode drift):
// runs at EFFECT_CALLBACK_TYPE_PRE_TRANSPARENT before GammaCompositeEffect when Enhanced
// mode is active.
//   Pass 1: reads linear RGBA16F opaque buffer + resolved reverse-Z depth via samplers (no
//           CAN_COPY_FROM_BIT required), computes 8-dir horizon-based GTAO, short-range
//           screen-space contact micro-shadows along the sun direction, and single-bounce
//           SSIL indirect color bleed into an intermediate RGBA16F work texture.
//   Pass 2: depth-aware 3x3 bilateral denoise + composite onto color_image while preserving
//           HDR highlights (> 1.0) for downstream AgX HDR Bloom.
//
// Owned as a member Ref<EnhancedPostEffect> by EnhancedGraphicsHost (never a process-global
// static Ref) so all Vulkan RIDs are freed cleanly on the render thread before shutdown.

#pragma once

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/compositor_effect.hpp>
#include <godot_cpp/classes/render_data.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/vector2i.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>

namespace godot
{

class EnhancedPostEffect : public CompositorEffect
{
	GDCLASS(EnhancedPostEffect, CompositorEffect)

public:
	EnhancedPostEffect();
	~EnhancedPostEffect() override;

	static void set_enhanced_enabled(bool enabled);
	static bool is_enhanced_enabled();
	static void set_detail(double detail);
	static void set_sun_direction(const Vector3 &world_to_sun);
	static void set_ao_strength(double strength);
	static void set_contact_strength(double strength);
	static void set_ssil_strength(double strength);

	void attachToCamera(Camera3D *camera);
	void detachFromCamera(Camera3D *camera);

	int64_t passes() const { return m_passes.load(); }
	std::string problem() const;
	void _render_callback(int32_t p_effect_callback_type, RenderData *p_render_data) override;

protected:
	static void _bind_methods();

private:
	void fail(const char *why);

	RID m_shaderCompute;
	RID m_pipelineCompute;
	RID m_shaderComposite;
	RID m_pipelineComposite;
	RID m_samplerNearest;
	RID m_samplerLinear;
	RID m_workTex; // RGBA16F: rgb = SSIL bounce, a = ao * contact shade
	Vector2i m_workSize;
	std::atomic<bool> m_failed{ false };
	std::atomic<int64_t> m_passes{ 0 };
	mutable std::mutex m_mutex;
	std::string m_problem;

	static std::atomic<bool> s_enabled;
	static std::atomic<float> s_detail;
	static std::atomic<float> s_sunX;
	static std::atomic<float> s_sunY;
	static std::atomic<float> s_sunZ;
	static std::atomic<float> s_aoStrength;
	static std::atomic<float> s_contactStrength;
	static std::atomic<float> s_ssilStrength;
};

} // namespace godot
