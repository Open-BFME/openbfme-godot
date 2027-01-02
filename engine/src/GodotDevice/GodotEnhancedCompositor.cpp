// OpenBFME. GPL-3.0. See GodotEnhancedCompositor.h.

#include "GodotDevice/GodotEnhancedCompositor.h"

#include "GodotDevice/GodotPostEffects.h"
#include "GodotDevice/GodotRenderThread.h"

#include <godot_cpp/classes/compositor.hpp>
#include <godot_cpp/classes/rd_sampler_state.hpp>
#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/render_scene_buffers_rd.hpp>
#include <godot_cpp/classes/render_scene_data.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/uniform_set_cache_rd.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/projection.hpp>
#include <godot_cpp/variant/transform3d.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace godot
{

namespace
{

// Pass 1 (half-resolution): reads linear color & reverse-Z depth via samplers (zero CAN_COPY_FROM_BIT).
// Skips the 24-tap GTAO/SSIL loop completely when native Forward+ SSAO is handling AO (ao==0 && ssil==0),
// running a lean 4-step IGN-jittered contact micro-shadow pass at 1/4 pixel count (~10x faster!).
const char *kPass1Compute = R"GLSL(
#version 450
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(rgba16f, set = 0, binding = 0) uniform restrict writeonly image2D dst_work;
layout(set = 0, binding = 1) uniform sampler2D src_color;
layout(set = 0, binding = 2) uniform sampler2D src_depth;

layout(push_constant, std430) uniform Params {
	mat4 inv_proj;
	vec4 sun_view_and_detail; // xyz: view-space toward-sun unit vector, w: detail (0..1)
	vec4 size_and_strengths;  // xy: work texture size (half-res), z: ao_strength, w: contact_strength
	vec4 extra;               // x: ssil_strength, y: proj_scale_x, z: proj_scale_y, w: unused
} params;

vec3 view_pos_at(vec2 uv, float depth) {
	vec4 clip = vec4(uv * 2.0 - 1.0, depth, 1.0);
	vec4 vp = params.inv_proj * clip;
	return vp.xyz / max(abs(vp.w), 1e-6) * (vp.w < 0.0 ? -1.0 : 1.0);
}

float ign(vec2 p) {
	return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

void main() {
	ivec2 px = ivec2(gl_GlobalInvocationID.xy);
	ivec2 sz = ivec2(params.size_and_strengths.xy);
	if (px.x >= sz.x || px.y >= sz.y) {
		return;
	}
	vec2 inv_sz = 1.0 / params.size_and_strengths.xy;
	vec2 uv = (vec2(px) + 0.5) * inv_sz;
	float depth = textureLod(src_depth, uv, 0.0).r;
	if (depth <= 1e-5) {
		imageStore(dst_work, px, vec4(0.0, 0.0, 0.0, 1.0));
		return;
	}

	float detail = clamp(params.sun_view_and_detail.w, 0.0, 1.0);
	vec3 P = view_pos_at(uv, depth);
	float dist = -P.z;
	float dist_fade = smoothstep(2200.0, 1100.0, dist) * detail;
	if (dist_fade <= 0.005) {
		imageStore(dst_work, px, vec4(0.0, 0.0, 0.0, 1.0));
		return;
	}

	// Edge-preserving view-space normal reconstruction from reverse-Z depth.
	vec2 du = vec2(inv_sz.x * 0.5, 0.0);
	vec2 dv = vec2(0.0, inv_sz.y * 0.5);
	vec3 pL = view_pos_at(uv - du, textureLod(src_depth, uv - du, 0.0).r);
	vec3 pR = view_pos_at(uv + du, textureLod(src_depth, uv + du, 0.0).r);
	vec3 pD = view_pos_at(uv - dv, textureLod(src_depth, uv - dv, 0.0).r);
	vec3 pU = view_pos_at(uv + dv, textureLod(src_depth, uv + dv, 0.0).r);
	vec3 dPdx = (abs(pR.z - P.z) < abs(pL.z - P.z)) ? (pR - P) : (P - pL);
	vec3 dPdy = (abs(pU.z - P.z) < abs(pD.z - P.z)) ? (pU - P) : (P - pD);
	vec3 N = normalize(cross(dPdy, dPdx));
	if (dot(N, -P) < 0.0) {
		N = -N;
	}

	float noise = ign(vec2(px));
	float ao = 1.0;
	vec3 bounce = vec3(0.0);

	// 1) Optional GTAO + single-bounce SSIL (skipped cleanly when native Forward+ SSAO is active!).
	if (params.size_and_strengths.z > 0.005 || params.extra.x > 0.005) {
		float world_radius = clamp(dist * 0.032, 6.0, 26.0);
		vec2 screen_radius = vec2(
			world_radius * abs(params.extra.y) / max(dist, 1.0),
			world_radius * abs(params.extra.z) / max(dist, 1.0)
		);
		float max_r = 0.065;
		float r_len = max(screen_radius.x, screen_radius.y);
		if (r_len > max_r) {
			screen_radius *= max_r / r_len;
		}
		float angle0 = noise * 6.2831853;
		float occ_acc = 0.0;
		vec3 ssil_acc = vec3(0.0);
		const int DIRS = 8;
		const int STEPS = 3;
		for (int d = 0; d < DIRS; ++d) {
			float ang = angle0 + float(d) * (6.2831853 / float(DIRS));
			vec2 dir = vec2(cos(ang), sin(ang));
			float max_h = 0.0;
			for (int s = 1; s <= STEPS; ++s) {
				float frac = (float(s) - 0.35 + 0.35 * fract(noise * 7.13 + float(d) * 0.37)) / float(STEPS);
				vec2 suv = uv + dir * screen_radius * (frac * frac);
				if (suv.x <= 0.001 || suv.x >= 0.999 || suv.y <= 0.001 || suv.y >= 0.999) {
					continue;
				}
				float sd = textureLod(src_depth, suv, 0.0).r;
				if (sd <= 1e-5) {
					continue;
				}
				vec3 S = view_pos_at(suv, sd);
				vec3 V = S - P;
				float vlen = length(V);
				if (vlen < 0.05 || vlen > world_radius * 1.45) {
					continue;
				}
				vec3 Vn = V / vlen;
				float ndv = dot(N, Vn);
				float falloff = 1.0 - smoothstep(world_radius * 0.25, world_radius * 1.45, vlen);
				float h = max(ndv - 0.08, 0.0) * falloff;
				max_h = max(max_h, h);

				if (params.extra.x > 0.005 && s >= 2 && h > 0.02) {
					vec3 scol = textureLod(src_color, suv, 0.0).rgb;
					float luma = dot(scol, vec3(0.2126, 0.7152, 0.0722));
					if (luma > 0.22) {
						vec3 capped = scol * min(1.0, 2.5 / max(luma, 1e-4));
						ssil_acc += capped * (h * falloff);
					}
				}
			}
			occ_acc += max_h;
		}
		if (params.size_and_strengths.z > 0.005) {
			float ao_raw = clamp(1.0 - (occ_acc / float(DIRS)) * params.size_and_strengths.z, 0.24, 1.0);
			ao = mix(1.0, ao_raw, dist_fade);
		}
		bounce = (ssil_acc / float(DIRS)) * (params.extra.x * dist_fade);
	}

	// 2) Short-range Screen-Space Contact Micro-Shadows along sun direction (4 IGN-jittered steps).
	float contact = 1.0;
	float contact_str = params.size_and_strengths.w * dist_fade;
	if (contact_str > 0.01) {
		vec3 L = normalize(params.sun_view_and_detail.xyz);
		float ndl = dot(N, L);
		if (ndl > 0.05) {
			float ray_world = clamp(dist * 0.020, 4.0, 14.0);
			vec3 P_end = P + L * ray_world;
			vec2 step_uv = vec2(
				(P_end.x / max(-P_end.z, 1.0) - P.x / max(-P.z, 1.0)) * params.extra.y * 0.5,
				(P_end.y / max(-P_end.z, 1.0) - P.y / max(-P.z, 1.0)) * params.extra.z * 0.5
			);
			float step_len = length(step_uv);
			if (step_len > 0.04) {
				step_uv *= 0.04 / step_len;
			}
			float thickness = clamp(dist * 0.008, 1.2, 5.5);
			float hit = 0.0;
			const int CSTEPS = 4;
			for (int i = 1; i <= CSTEPS; ++i) {
				float t = (float(i) - 0.5 + 0.5 * fract(noise * 3.7)) / float(CSTEPS);
				vec2 cuv = uv + step_uv * t;
				if (cuv.x <= 0.001 || cuv.x >= 0.999 || cuv.y <= 0.001 || cuv.y >= 0.999) {
					break;
				}
				float cd = textureLod(src_depth, cuv, 0.0).r;
				if (cd <= 1e-5) {
					continue;
				}
				float ray_z = mix(P.z, P_end.z, t);
				float scene_z = view_pos_at(cuv, cd).z;
				float dz = scene_z - ray_z;
				if (dz > 0.28 && dz < thickness) {
					hit = max(hit, (1.0 - t * 0.65) * smoothstep(thickness, thickness * 0.2, dz));
				}
			}
			contact = 1.0 - hit * contact_str * smoothstep(0.05, 0.30, ndl);
		}
	}

	imageStore(dst_work, px, vec4(bounce, ao * contact));
}
)GLSL";

// Pass 2: Fast 5-tap depth-aware bilateral cross upsample from half-res m_workTex onto full-res color_image.
// Preserves bright HDR emissives (> 1.0) untouched so AgX HDR Bloom stays crisp.
const char *kPass2Composite = R"GLSL(
#version 450
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(rgba16f, set = 0, binding = 0) uniform restrict image2D color_image;
layout(set = 0, binding = 1) uniform sampler2D work_tex;
layout(set = 0, binding = 2) uniform sampler2D src_depth;

layout(push_constant, std430) uniform Params {
	vec2 size;
	vec2 work_size;
} params;

void main() {
	ivec2 px = ivec2(gl_GlobalInvocationID.xy);
	ivec2 sz = ivec2(params.size);
	if (px.x >= sz.x || px.y >= sz.y) {
		return;
	}
	float d0 = texelFetch(src_depth, px, 0).r;
	if (d0 <= 1e-5) {
		return;
	}
	ivec2 wsz = ivec2(params.work_size);
	ivec2 hpx = min(px >> 1, wsz - ivec2(1));
	const float depth_tol = max(d0 * 0.08, 1e-4);

	const ivec2 offs[5] = ivec2[5](
		ivec2(0, 0), ivec2(-1, 0), ivec2(1, 0), ivec2(0, -1), ivec2(0, 1)
	);
	const float sws[5] = float[5](1.0, 0.65, 0.65, 0.65, 0.65);

	vec4 acc = vec4(0.0);
	float wsum = 0.0;
	for (int i = 0; i < 5; ++i) {
		ivec2 hq = clamp(hpx + offs[i], ivec2(0), wsz - ivec2(1));
		ivec2 fq = min(hq * 2 + ivec2(1), sz - ivec2(1));
		float dq = texelFetch(src_depth, fq, 0).r;
		float w = exp(-abs(dq - d0) / depth_tol) * sws[i];
		acc += texelFetch(work_tex, hq, 0) * w;
		wsum += w;
	}
	vec4 filt = acc / max(wsum, 1e-4);
	if (filt.a >= 0.998 && dot(filt.rgb, vec3(1.0)) <= 1e-4) {
		return;
	}
	vec4 base = imageLoad(color_image, px);
	float peak = max(base.r, max(base.g, base.b));
	float em_guard = smoothstep(0.95, 1.45, peak);
	float shade = mix(filt.a, 1.0, em_guard);
	vec3 out_rgb = base.rgb * shade + filt.rgb * clamp(base.rgb + vec3(0.045), vec3(0.0), vec3(1.0));
	imageStore(color_image, px, vec4(out_rgb, base.a));
}
)GLSL";

bool compileCompute(RenderingDevice *rd, const char *source, RID &shader, RID &pipeline, std::string &why)
{
	Ref<RDShaderSource> src;
	src.instantiate();
	src->set_language(RenderingDevice::SHADER_LANGUAGE_GLSL);
	src->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, String(source));
	Ref<RDShaderSPIRV> spirv = rd->shader_compile_spirv_from_source(src);
	if (spirv.is_null() || !spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).is_empty())
	{
		why = spirv.is_valid() ? std::string(spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).utf8().get_data()) : "no SPIR-V";
		return false;
	}
	shader = rd->shader_create_from_spirv(spirv);
	pipeline = shader.is_valid() ? rd->compute_pipeline_create(shader) : RID();
	if (!pipeline.is_valid())
	{
		why = "EnhancedPostEffect: compute pipeline creation failed";
		return false;
	}
	return true;
}

} // namespace

std::atomic<bool> EnhancedPostEffect::s_enabled{ false };
std::atomic<float> EnhancedPostEffect::s_detail{ 1.0f };
std::atomic<float> EnhancedPostEffect::s_sunX{ 0.45f };
std::atomic<float> EnhancedPostEffect::s_sunY{ 0.75f };
std::atomic<float> EnhancedPostEffect::s_sunZ{ 0.45f };
std::atomic<float> EnhancedPostEffect::s_aoStrength{ 0.0f };
std::atomic<float> EnhancedPostEffect::s_contactStrength{ 0.34f };
std::atomic<float> EnhancedPostEffect::s_ssilStrength{ 0.0f };

EnhancedPostEffect::EnhancedPostEffect()
{
	set_effect_callback_type(EFFECT_CALLBACK_TYPE_PRE_TRANSPARENT);
	set_access_resolved_color(true);
	set_access_resolved_depth(true);
}

EnhancedPostEffect::~EnhancedPostEffect()
{
	RenderThread::waitForDrawnFrames();
	RenderThread::freeRids({ m_shaderCompute, m_shaderComposite, m_samplerNearest, m_samplerLinear, m_workTex });
}

void EnhancedPostEffect::_bind_methods()
{
	ClassDB::bind_static_method("EnhancedPostEffect", D_METHOD("set_enhanced_enabled", "enabled"), &EnhancedPostEffect::set_enhanced_enabled);
	ClassDB::bind_static_method("EnhancedPostEffect", D_METHOD("is_enhanced_enabled"), &EnhancedPostEffect::is_enhanced_enabled);
	ClassDB::bind_static_method("EnhancedPostEffect", D_METHOD("set_detail", "detail"), &EnhancedPostEffect::set_detail);
	ClassDB::bind_static_method("EnhancedPostEffect", D_METHOD("set_sun_direction", "world_to_sun"), &EnhancedPostEffect::set_sun_direction);
	ClassDB::bind_static_method("EnhancedPostEffect", D_METHOD("set_ao_strength", "strength"), &EnhancedPostEffect::set_ao_strength);
	ClassDB::bind_static_method("EnhancedPostEffect", D_METHOD("set_contact_strength", "strength"), &EnhancedPostEffect::set_contact_strength);
	ClassDB::bind_static_method("EnhancedPostEffect", D_METHOD("set_ssil_strength", "strength"), &EnhancedPostEffect::set_ssil_strength);
}

void EnhancedPostEffect::set_enhanced_enabled(bool enabled)
{
	s_enabled.store(enabled, std::memory_order_relaxed);
	LookupTablePostEffect::setEnhanced(enabled);
}

bool EnhancedPostEffect::is_enhanced_enabled()
{
	return s_enabled.load(std::memory_order_relaxed);
}

void EnhancedPostEffect::set_detail(double detail)
{
	s_detail.store((float)std::clamp(detail, 0.0, 1.0), std::memory_order_relaxed);
}

void EnhancedPostEffect::set_sun_direction(const Vector3 &world_to_sun)
{
	Vector3 d = world_to_sun;
	if (d.length_squared() > 1e-6f)
	{
		d.normalize();
		s_sunX.store(d.x, std::memory_order_relaxed);
		s_sunY.store(d.y, std::memory_order_relaxed);
		s_sunZ.store(d.z, std::memory_order_relaxed);
	}
}

void EnhancedPostEffect::set_ao_strength(double strength)
{
	s_aoStrength.store((float)std::clamp(strength, 0.0, 2.5), std::memory_order_relaxed);
}

void EnhancedPostEffect::set_contact_strength(double strength)
{
	s_contactStrength.store((float)std::clamp(strength, 0.0, 1.0), std::memory_order_relaxed);
}

void EnhancedPostEffect::set_ssil_strength(double strength)
{
	s_ssilStrength.store((float)std::clamp(strength, 0.0, 1.5), std::memory_order_relaxed);
}

void EnhancedPostEffect::attachToCamera(Camera3D *camera)
{
	if (!camera)
	{
		return;
	}
	Ref<Compositor> comp = camera->get_compositor();
	if (comp.is_null())
	{
		comp.instantiate();
		camera->set_compositor(comp);
	}
	Ref<CompositorEffect> self(this);
	TypedArray<Ref<CompositorEffect>> effects = comp->get_compositor_effects();
	if (effects.size() > 0 && Ref<CompositorEffect>(effects[0]) == self)
	{
		return;
	}
	for (int64_t i = effects.size() - 1; i >= 0; --i)
	{
		if (Ref<CompositorEffect>(effects[i]) == self)
		{
			effects.remove_at(i);
		}
	}
	effects.push_front(self);
	comp->set_compositor_effects(effects);
}

void EnhancedPostEffect::detachFromCamera(Camera3D *camera)
{
	if (!camera)
	{
		return;
	}
	Ref<Compositor> comp = camera->get_compositor();
	if (comp.is_null())
	{
		return;
	}
	Ref<CompositorEffect> self(this);
	TypedArray<Ref<CompositorEffect>> effects = comp->get_compositor_effects();
	bool changed = false;
	for (int64_t i = effects.size() - 1; i >= 0; --i)
	{
		if (Ref<CompositorEffect>(effects[i]) == self)
		{
			effects.remove_at(i);
			changed = true;
		}
	}
	if (changed)
	{
		comp->set_compositor_effects(effects);
	}
}

std::string EnhancedPostEffect::problem() const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	return m_problem;
}

void EnhancedPostEffect::fail(const char *why)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	const bool first = !m_failed.exchange(true, std::memory_order_relaxed);
	m_problem = why;
	if (first)
	{
		UtilityFunctions::push_error(String("EnhancedPostEffect: ") + String(why));
	}
}

void EnhancedPostEffect::_render_callback(int32_t p_effect_callback_type, RenderData *p_render_data)
{
	(void)p_effect_callback_type;
	if (!s_enabled.load(std::memory_order_relaxed) || m_failed.load(std::memory_order_relaxed) || !p_render_data)
	{
		return;
	}
	const float detail = s_detail.load(std::memory_order_relaxed);
	const float aoStr = s_aoStrength.load(std::memory_order_relaxed);
	const float contactStr = s_contactStrength.load(std::memory_order_relaxed);
	const float ssilStr = s_ssilStrength.load(std::memory_order_relaxed);
	if (detail <= 0.01f || (aoStr <= 0.005f && contactStr <= 0.005f && ssilStr <= 0.005f))
	{
		return;
	}
	Ref<RenderSceneBuffersRD> buffers = p_render_data->get_render_scene_buffers();
	RenderSceneData *sceneData = p_render_data->get_render_scene_data();
	if (buffers.is_null() || !sceneData)
	{
		return;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	RenderingDevice *rd = rs ? rs->get_rendering_device() : nullptr;
	if (!rd)
	{
		return;
	}
	if (!m_shaderCompute.is_valid())
	{
		std::string why;
		if (!compileCompute(rd, kPass1Compute, m_shaderCompute, m_pipelineCompute, why) ||
			!compileCompute(rd, kPass2Composite, m_shaderComposite, m_pipelineComposite, why))
		{
			fail(why.c_str());
			return;
		}
		auto makeSampler = [&](RenderingDevice::SamplerFilter f) {
			Ref<RDSamplerState> ss;
			ss.instantiate();
			ss->set_min_filter(f);
			ss->set_mag_filter(f);
			ss->set_mip_filter(RenderingDevice::SAMPLER_FILTER_NEAREST);
			ss->set_repeat_u(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
			ss->set_repeat_v(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
			return rd->sampler_create(ss);
		};
		m_samplerNearest = makeSampler(RenderingDevice::SAMPLER_FILTER_NEAREST);
		m_samplerLinear = makeSampler(RenderingDevice::SAMPLER_FILTER_LINEAR);
		if (!m_samplerNearest.is_valid() || !m_samplerLinear.is_valid())
		{
			fail("EnhancedPostEffect: sampler creation failed");
			return;
		}
	}

	const Vector2i size = buffers->get_internal_size();
	if (size.x <= 0 || size.y <= 0)
	{
		return;
	}
	const Vector2i workSize((size.x + 1) / 2, (size.y + 1) / 2);
	if (!m_workTex.is_valid() || m_workSize != workSize)
	{
		if (m_workTex.is_valid())
		{
			rd->free_rid(m_workTex);
			m_workTex = RID();
		}
		Ref<RDTextureFormat> fmt;
		fmt.instantiate();
		fmt->set_texture_type(RenderingDevice::TEXTURE_TYPE_2D);
		fmt->set_format(RenderingDevice::DATA_FORMAT_R16G16B16A16_SFLOAT);
		fmt->set_width((uint32_t)workSize.x);
		fmt->set_height((uint32_t)workSize.y);
		fmt->set_usage_bits(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_STORAGE_BIT);
		Ref<RDTextureView> view;
		view.instantiate();
		m_workTex = rd->texture_create(fmt, view);
		m_workSize = workSize;
		if (!m_workTex.is_valid())
		{
			fail("EnhancedPostEffect: failed to allocate half-res RGBA16F work texture");
			return;
		}
	}

	const Transform3D camXf = sceneData->get_cam_transform();
	const Vector3 sunWorld(
		s_sunX.load(std::memory_order_relaxed),
		s_sunY.load(std::memory_order_relaxed),
		s_sunZ.load(std::memory_order_relaxed));
	Vector3 sunView = camXf.basis.xform_inv(sunWorld);
	if (sunView.length_squared() > 1e-6f)
	{
		sunView.normalize();
	}
	else
	{
		sunView = Vector3(0.0f, 1.0f, 0.0f);
	}

	const uint32_t wgx = (uint32_t)((workSize.x + 7) / 8);
	const uint32_t wgy = (uint32_t)((workSize.y + 7) / 8);
	const uint32_t gx = (uint32_t)((size.x + 7) / 8);
	const uint32_t gy = (uint32_t)((size.y + 7) / 8);

	for (uint32_t view = 0; view < buffers->get_view_count(); ++view)
	{
		const RID colorImg = buffers->get_color_layer(view, false);
		const RID depthImg = buffers->get_depth_layer(view, false);
		if (!colorImg.is_valid() || !depthImg.is_valid())
		{
			continue;
		}
		Ref<RDTextureFormat> cfmt = rd->texture_get_format(colorImg);
		if (cfmt.is_null() || cfmt->get_format() != RenderingDevice::DATA_FORMAT_R16G16B16A16_SFLOAT)
		{
			fail("the 3D colour buffer is not RGBA16F; Enhanced contact micro-shadows are not drawn");
			return;
		}

		const Projection proj = sceneData->get_view_projection(view);
		const Projection invProj = proj.inverse();

		// Pass 1: Compute GTAO + Contact Micro-Shadows + SSIL into m_workTex
		{
			Ref<RDUniform> u0;
			u0.instantiate();
			u0->set_uniform_type(RenderingDevice::UNIFORM_TYPE_IMAGE);
			u0->set_binding(0);
			u0->add_id(m_workTex);

			Ref<RDUniform> u1;
			u1.instantiate();
			u1->set_uniform_type(RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE);
			u1->set_binding(1);
			u1->add_id(m_samplerLinear);
			u1->add_id(colorImg);

			Ref<RDUniform> u2;
			u2.instantiate();
			u2->set_uniform_type(RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE);
			u2->set_binding(2);
			u2->add_id(m_samplerNearest);
			u2->add_id(depthImg);

			TypedArray<Ref<RDUniform>> uniforms;
			uniforms.push_back(u0);
			uniforms.push_back(u1);
			uniforms.push_back(u2);
			const RID set = UniformSetCacheRD::get_cache(m_shaderCompute, 0, uniforms);

			PackedFloat32Array push;
			push.resize(28);
			float *p = push.ptrw();
			for (int col = 0; col < 4; ++col)
			{
				p[col * 4 + 0] = invProj.columns[col].x;
				p[col * 4 + 1] = invProj.columns[col].y;
				p[col * 4 + 2] = invProj.columns[col].z;
				p[col * 4 + 3] = invProj.columns[col].w;
			}
			p[16] = sunView.x;
			p[17] = sunView.y;
			p[18] = sunView.z;
			p[19] = detail;
			p[20] = (float)workSize.x;
			p[21] = (float)workSize.y;
			p[22] = aoStr;
			p[23] = contactStr;
			p[24] = ssilStr;
			p[25] = proj.columns[0].x;
			p[26] = proj.columns[1].y;
			p[27] = 0.0f;

			const PackedByteArray bytes = push.to_byte_array();
			const int64_t list = rd->compute_list_begin();
			rd->compute_list_bind_compute_pipeline(list, m_pipelineCompute);
			rd->compute_list_bind_uniform_set(list, set, 0);
			rd->compute_list_set_push_constant(list, bytes, (uint32_t)bytes.size());
			rd->compute_list_dispatch(list, wgx, wgy, 1);
			rd->compute_list_end();
		}

		// Pass 2: Fast 5-tap depth-aware bilateral cross upsample + composite onto colorImg
		{
			Ref<RDUniform> u0;
			u0.instantiate();
			u0->set_uniform_type(RenderingDevice::UNIFORM_TYPE_IMAGE);
			u0->set_binding(0);
			u0->add_id(colorImg);

			Ref<RDUniform> u1;
			u1.instantiate();
			u1->set_uniform_type(RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE);
			u1->set_binding(1);
			u1->add_id(m_samplerNearest);
			u1->add_id(m_workTex);

			Ref<RDUniform> u2;
			u2.instantiate();
			u2->set_uniform_type(RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE);
			u2->set_binding(2);
			u2->add_id(m_samplerNearest);
			u2->add_id(depthImg);

			TypedArray<Ref<RDUniform>> uniforms;
			uniforms.push_back(u0);
			uniforms.push_back(u1);
			uniforms.push_back(u2);
			const RID set = UniformSetCacheRD::get_cache(m_shaderComposite, 0, uniforms);

			PackedFloat32Array push;
			push.push_back((float)size.x);
			push.push_back((float)size.y);
			push.push_back((float)workSize.x);
			push.push_back((float)workSize.y);
			const PackedByteArray bytes = push.to_byte_array();
			const int64_t list = rd->compute_list_begin();
			rd->compute_list_bind_compute_pipeline(list, m_pipelineComposite);
			rd->compute_list_bind_uniform_set(list, set, 0);
			rd->compute_list_set_push_constant(list, bytes, (uint32_t)bytes.size());
			rd->compute_list_dispatch(list, gx, gy, 1);
			rd->compute_list_end();
		}
	}
	++m_passes;
}

} // namespace godot
