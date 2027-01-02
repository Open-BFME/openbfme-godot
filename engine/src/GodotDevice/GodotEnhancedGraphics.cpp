// OpenBFME. GPL-3.0. See GodotEnhancedGraphics.h.

#include "GodotDevice/GodotEnhancedGraphics.h"

#include "GameClient/EnhancedMaterialSynth.h"
#include "GameClient/FXPlayback.h"
#include "GameClient/ParticleSys.h"
#include "GodotDevice/GodotEnhancedCompositor.h"
#include "GodotDevice/GodotFXPlayer.h"
#include "GodotDevice/GodotGameWorld.h"
#include "GodotDevice/GodotTiming.h"
#include "GodotDevice/GodotW3DInstancer.h"

#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/geometry_instance3d.hpp>
#include <godot_cpp/classes/light3d.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/classes/texture2d_array.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/aabb.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/basis.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/transform3d.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <godot_cpp/variant/vector4.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <unordered_set>

namespace godot
{

namespace
{

// Pure presentation-only local deterministic PRNG (never touches simulation RNG).
inline uint32_t hash2i(int x, int y, uint32_t salt)
{
	uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + salt * 1442695041u;
	h = (h ^ (h >> 13)) * 1274126177u;
	return h ^ (h >> 16);
}

inline float hashFloat(uint32_t h)
{
	return (float)(h & 0x00FFFFFFu) / 16777216.0f;
}

inline float smoothNoise2D(float x, float y)
{
	const int ix = (int)std::floor(x);
	const int iy = (int)std::floor(y);
	const float fx = x - (float)ix;
	const float fy = y - (float)iy;
	const float ux = fx * fx * (3.0f - 2.0f * fx);
	const float uy = fy * fy * (3.0f - 2.0f * fy);
	const float a = hashFloat(hash2i(ix, iy, 17u));
	const float b = hashFloat(hash2i(ix + 1, iy, 17u));
	const float c = hashFloat(hash2i(ix, iy + 1, 17u));
	const float d = hashFloat(hash2i(ix + 1, iy + 1, 17u));
	return (a + (b - a) * ux) + ((c + (d - c) * ux) - (a + (b - a) * ux)) * uy;
}

inline uint64_t packCellKey(int cx, int cy)
{
	return ((uint64_t)(uint32_t)(cx + 32768) << 32) | (uint64_t)(uint32_t)(cy + 32768);
}

MeshInstance3D *findFirstTerrainChunk(Node *terrainRoot)
{
	if (!terrainRoot)
	{
		return nullptr;
	}
	Node *inner = terrainRoot->get_node_or_null(NodePath("Terrain"));
	Node *search = inner ? inner : terrainRoot;
	const int64_t n = search->get_child_count();
	for (int64_t i = 0; i < n; ++i)
	{
		MeshInstance3D *mi = Object::cast_to<MeshInstance3D>(search->get_child(i));
		if (mi && mi->get_mesh().is_valid() && mi->get_mesh()->get_surface_count() > 0)
		{
			return mi;
		}
	}
	return nullptr;
}

void collectMeshesByPrefix(Node *node, const char *groupName, std::vector<MeshInstance3D *> &out)
{
	if (!node)
	{
		return;
	}
	Node *sub = node->get_node_or_null(NodePath(groupName));
	if (!sub)
	{
		return;
	}
	const int64_t n = sub->get_child_count();
	for (int64_t i = 0; i < n; ++i)
	{
		MeshInstance3D *mi = Object::cast_to<MeshInstance3D>(sub->get_child(i));
		if (mi && mi->get_mesh().is_valid() && mi->get_mesh()->get_surface_count() > 0)
		{
			out.push_back(mi);
		}
	}
}

} // namespace

EnhancedGraphicsHost::EnhancedGraphicsHost() = default;

EnhancedGraphicsHost::~EnhancedGraphicsHost() = default;

void EnhancedGraphicsHost::_bind_methods()
{
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &EnhancedGraphicsHost::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &EnhancedGraphicsHost::is_enabled);
	ClassDB::bind_method(D_METHOD("set_detail", "detail"), &EnhancedGraphicsHost::set_detail);
	ClassDB::bind_method(D_METHOD("set_night_factor", "factor"), &EnhancedGraphicsHost::set_night_factor);
	ClassDB::bind_method(D_METHOD("set_snow_rate", "rate"), &EnhancedGraphicsHost::set_snow_rate);
	ClassDB::bind_method(D_METHOD("bind_scene", "scene_root", "terrain_root", "camera"), &EnhancedGraphicsHost::bind_scene);
	ClassDB::bind_method(D_METHOD("rebuild_foliage", "terrain_root"), &EnhancedGraphicsHost::rebuild_foliage);
	ClassDB::bind_method(D_METHOD("clear_foliage"), &EnhancedGraphicsHost::clear_foliage);
	ClassDB::bind_method(D_METHOD("clear_trails"), &EnhancedGraphicsHost::clear_trails);
	ClassDB::bind_method(D_METHOD("stamp_trail", "sage_pos", "angle", "radius", "depth", "wear"), &EnhancedGraphicsHost::stamp_trail);
	ClassDB::bind_method(D_METHOD("update_frame", "delta"), &EnhancedGraphicsHost::update_frame);
	ClassDB::bind_method(D_METHOD("get_stats"), &EnhancedGraphicsHost::get_stats);
}

void EnhancedGraphicsHost::_exit_tree()
{
	applyEnhancedShaders(false);
	if (m_postEffect.is_valid())
	{
		if (Camera3D *cam = Object::cast_to<Camera3D>(ObjectDB::get_instance(m_cameraId)))
		{
			m_postEffect->detachFromCamera(cam);
		}
		m_postEffect.unref();
	}
	if (RenderingServer *rs = RenderingServer::get_singleton())
	{
		rs->global_shader_parameter_set("gfx_trail_rect", Vector4(0.0f, 0.0f, 0.0f, 0.0f));
	}
	hideAllLights();
}

void EnhancedGraphicsHost::applyEnhancedShaders(bool enabled)
{
	Node3D *sceneRoot = Object::cast_to<Node3D>(ObjectDB::get_instance(m_sceneRootId));
	GameWorld *gw = Object::cast_to<GameWorld>(sceneRoot);

	// 1. Live-swap opaque W3D models in the gameplay scene (never touches Apt UI View3D scenes).
	std::vector<W3DInstancer *> instancers;
	if (gw)
	{
		if (W3DInstancer *dyn = gw->dynamic_instancer()) instancers.push_back(dyn);
		if (W3DInstancer *st = gw->static_instancer()) instancers.push_back(st);
	}
	if (sceneRoot)
	{
		collectInstancers(sceneRoot, instancers);
	}
	for (W3DInstancer *inst : instancers)
	{
		if (inst)
		{
			inst->set_enhanced_pbr(enabled);
		}
	}

	// 2. Live-swap terrain, road, and standing water shaders (restored verbatim on disable).
	if (!enabled)
	{
		for (const SwappedShader &s : m_swappedTerrainShaders)
		{
			if (s.mat.is_valid() && s.original.is_valid())
			{
				s.mat->set_shader(s.original);
			}
		}
		m_swappedTerrainShaders.clear();
		m_shadersSwapped = false;
		return;
	}

	if (m_shadersSwapped)
	{
		return;
	}
	Node3D *terrainRoot = Object::cast_to<Node3D>(ObjectDB::get_instance(m_terrainRootId));
	if (!terrainRoot)
	{
		return;
	}
	ResourceLoader *rl = ResourceLoader::get_singleton();
	if (!rl)
	{
		return;
	}
	Ref<Shader> terrainEnh = rl->load("res://shaders/terrain_enhanced.gdshader");
	Ref<Shader> roadEnh = rl->load("res://shaders/road_enhanced.gdshader");
	Ref<Shader> waterEnh = rl->load("res://shaders/water_enhanced.gdshader");
	if (terrainEnh.is_null())
	{
		UtilityFunctions::push_error("EnhancedGraphicsHost: failed to load res://shaders/terrain_enhanced.gdshader");
	}
	if (roadEnh.is_null())
	{
		UtilityFunctions::push_error("EnhancedGraphicsHost: failed to load res://shaders/road_enhanced.gdshader");
	}
	if (waterEnh.is_null())
	{
		UtilityFunctions::push_error("EnhancedGraphicsHost: failed to load res://shaders/water_enhanced.gdshader");
	}

	std::unordered_set<uint64_t> seen;
	auto trySwap = [&](const Ref<Material> &baseMat) {
		Ref<ShaderMaterial> sm = baseMat;
		if (sm.is_null() || sm->get_shader().is_null())
		{
			return;
		}
		const uint64_t id = sm->get_instance_id();
		if (!seen.insert(id).second)
		{
			return;
		}
		Ref<Shader> orig = sm->get_shader();
		const String path = orig->get_path();
		Ref<Shader> target;
		if ((path.ends_with("/terrain.gdshader") || path.ends_with("/terrain_low.gdshader")) && terrainEnh.is_valid())
		{
			target = terrainEnh;
		}
		else if (path.ends_with("/road.gdshader") && roadEnh.is_valid())
		{
			target = roadEnh;
		}
		else if (path.ends_with("/water_standing.gdshader") && waterEnh.is_valid())
		{
			target = waterEnh;
		}
		if (target.is_valid() && target != orig)
		{
			m_swappedTerrainShaders.push_back({ sm, orig });
			sm->set_shader(target);
		}
	};

	auto walk = [&](auto &&self, Node *node) -> void {
		if (!node || node == m_lightRoot || node == m_foliageRoot)
		{
			return;
		}
		if (MeshInstance3D *mi = Object::cast_to<MeshInstance3D>(node))
		{
			trySwap(mi->get_material_override());
			if (Ref<Mesh> mesh = mi->get_mesh(); mesh.is_valid())
			{
				for (int32_t i = 0; i < mesh->get_surface_count(); ++i)
				{
					trySwap(mi->get_surface_override_material(i));
					trySwap(mesh->surface_get_material(i));
				}
			}
		}
		for (int32_t i = 0; i < node->get_child_count(); ++i)
		{
			self(self, node->get_child(i));
		}
	};
	walk(walk, terrainRoot);
	m_shadersSwapped = !m_swappedTerrainShaders.empty();
}

void EnhancedGraphicsHost::set_enabled(bool enabled)
{
	if (m_enabled == enabled)
	{
		return;
	}
	m_enabled = enabled;
	if (!m_enabled)
	{
		applyEnhancedShaders(false);
		hideAllLights();
		if (m_postEffect.is_valid())
		{
			if (Camera3D *cam = Object::cast_to<Camera3D>(ObjectDB::get_instance(m_cameraId)))
			{
				m_postEffect->detachFromCamera(cam);
			}
		}
		if (m_foliageRoot)
		{
			m_foliageRoot->set_visible(false);
		}
		if (RenderingServer *rs = RenderingServer::get_singleton())
		{
			rs->global_shader_parameter_set("gfx_trail_rect", Vector4(0.0f, 0.0f, 0.0f, 0.0f));
		}
	}
	else
	{
		const double tDet = timing::nowMs();
		ensureDetailAtlas();
		m_detailAtlasMs = timing::elapsedMs(tDet);
		ensureLightPool();
		ensureTrailBuffer();
		const double tSw = timing::nowMs();
		applyEnhancedShaders(true);
		m_shaderSwapMs = timing::elapsedMs(tSw);
		if (m_postEffect.is_null())
		{
			m_postEffect.instantiate();
		}
		if (Camera3D *cam = Object::cast_to<Camera3D>(ObjectDB::get_instance(m_cameraId)))
		{
			m_postEffect->attachToCamera(cam);
		}
		if (m_foliageRoot)
		{
			m_foliageRoot->set_visible(true);
		}
		else if (Node3D *terrain = Object::cast_to<Node3D>(ObjectDB::get_instance(m_terrainRootId)))
		{
			const double tFol = timing::nowMs();
			rebuild_foliage(terrain);
			m_foliageBuildMs = timing::elapsedMs(tFol);
		}
		if (m_trailHasOrigin)
		{
			if (RenderingServer *rs = RenderingServer::get_singleton())
			{
				rs->global_shader_parameter_set("gfx_trail_rect", Vector4(m_trailOriginX, m_trailOriginY, kTrailSpan, kTrailSpan));
			}
		}
	}
}

void EnhancedGraphicsHost::set_detail(double detail)
{
	m_detail = (float)std::clamp(detail, 0.0, 1.0);
}

void EnhancedGraphicsHost::set_night_factor(double factor)
{
	m_nightFactor = (float)std::clamp(factor, 0.0, 1.0);
}

void EnhancedGraphicsHost::set_snow_rate(double rate)
{
	m_snowRate = (float)std::clamp(rate, 0.0, 1.0);
}

void EnhancedGraphicsHost::bind_scene(Node3D *scene_root, Node3D *terrain_root, Camera3D *camera)
{
	const ObjectID newTerrainId = terrain_root ? ObjectID(terrain_root->get_instance_id()) : ObjectID();
	const bool terrainChanged = newTerrainId != m_terrainRootId;
	m_sceneRootId = scene_root ? ObjectID(scene_root->get_instance_id()) : ObjectID();
	m_terrainRootId = newTerrainId;
	m_cameraId = camera ? ObjectID(camera->get_instance_id()) : ObjectID();
	m_cachedInstancerIds.clear();
	m_lightAccum = 1.0;
	m_trailAccum = 1.0;
	m_hasLightCamPos = false;
	if (terrainChanged)
	{
		if (m_shadersSwapped)
		{
			applyEnhancedShaders(false);
		}
		clear_foliage();
		clear_trails();
		if (m_enabled && terrain_root)
		{
			applyEnhancedShaders(true);
			rebuild_foliage(terrain_root);
		}
	}
}

void EnhancedGraphicsHost::ensureDetailAtlas()
{
	if (m_detailAtlas.is_null())
	{
		// Cache procedural CPU layer bytes in RAM + user disk cache (plain C++ bytes, zero Godot Ref leak)
		// so both cold boot and subsequent matches load the 256x256x4 micro-detail atlas in ~1 ms.
		constexpr uint32_t kSize = 256u;
		constexpr uint32_t kAtlasVer = 2u;
		constexpr size_t kLayerBytes = (size_t)kSize * (size_t)kSize * 4u;
		static bool s_layersGenerated = false;
		static std::array<std::vector<uint8_t>, EnhancedMaterialSynth::kDetailLayerCount> s_layerBytes;
		if (!s_layersGenerated)
		{
			std::string diskPath;
			if (OS *os = OS::get_singleton())
			{
				const String cacheDir = os->get_user_data_dir() + String("/enhanced_pbr_cache/v3");
				DirAccess::make_dir_recursive_absolute(cacheDir);
				const CharString utf8 = (cacheDir + String("/detail_atlas_256.obda")).utf8();
				diskPath.assign(utf8.get_data(), (size_t)utf8.length());
			}
			bool loadedDisk = false;
			if (!diskPath.empty())
			{
				std::ifstream f(diskPath, std::ios::binary);
				char magic[4] = {};
				uint32_t ver = 0, sz = 0, cnt = 0;
				if (f.good())
				{
					f.read(magic, 4);
					f.read(reinterpret_cast<char *>(&ver), sizeof(ver));
					f.read(reinterpret_cast<char *>(&sz), sizeof(sz));
					f.read(reinterpret_cast<char *>(&cnt), sizeof(cnt));
					if (f.good() && std::memcmp(magic, "OBDA", 4) == 0 && ver == kAtlasVer &&
						sz == kSize && cnt == EnhancedMaterialSynth::kDetailLayerCount)
					{
						bool allOk = true;
						for (uint8_t l = 0; l < EnhancedMaterialSynth::kDetailLayerCount; ++l)
						{
							s_layerBytes[l].resize(kLayerBytes);
							f.read(reinterpret_cast<char *>(s_layerBytes[l].data()), (std::streamsize)kLayerBytes);
							if (!f.good())
							{
								allOk = false;
								break;
							}
						}
						loadedDisk = allOk;
					}
				}
			}
			if (!loadedDisk)
			{
				for (uint8_t l = 0; l < EnhancedMaterialSynth::kDetailLayerCount; ++l)
				{
					const EnhancedMaterialSynth::DetailAtlasLayer dl =
						EnhancedMaterialSynth::generateDetailAtlasLayer((EnhancedMaterialSynth::DetailLayer)l, kSize);
					s_layerBytes[l] = dl.rgba;
				}
				if (!diskPath.empty())
				{
					std::ofstream f(diskPath, std::ios::binary | std::ios::trunc);
					if (f.good())
					{
						const uint32_t cnt = EnhancedMaterialSynth::kDetailLayerCount;
						f.write("OBDA", 4);
						f.write(reinterpret_cast<const char *>(&kAtlasVer), sizeof(kAtlasVer));
						f.write(reinterpret_cast<const char *>(&kSize), sizeof(kSize));
						f.write(reinterpret_cast<const char *>(&cnt), sizeof(cnt));
						for (uint8_t l = 0; l < EnhancedMaterialSynth::kDetailLayerCount; ++l)
						{
							f.write(reinterpret_cast<const char *>(s_layerBytes[l].data()), (std::streamsize)kLayerBytes);
						}
					}
				}
			}
			s_layersGenerated = true;
		}
		TypedArray<Image> layers;
		for (uint8_t l = 0; l < EnhancedMaterialSynth::kDetailLayerCount; ++l)
		{
			const std::vector<uint8_t> &rgba = s_layerBytes[l];
			PackedByteArray bytes;
			bytes.resize((int64_t)rgba.size());
			std::memcpy(bytes.ptrw(), rgba.data(), rgba.size());
			Ref<Image> img = Image::create_from_data((int32_t)kSize, (int32_t)kSize, false, Image::FORMAT_RGBA8, bytes);
			img->generate_mipmaps();
			layers.push_back(img);
		}
		m_detailAtlas.instantiate();
		m_detailAtlas->create_from_images(layers);
	}
	if (!m_detailAtlasBound && m_detailAtlas.is_valid())
	{
		if (RenderingServer *rs = RenderingServer::get_singleton())
		{
			rs->global_shader_parameter_set("gfx_detail_atlas", m_detailAtlas);
			m_detailAtlasBound = true;
		}
	}
}

void EnhancedGraphicsHost::ensureLightPool()
{
	if (m_lightRoot)
	{
		return;
	}
	m_lightRoot = memnew(Node3D);
	m_lightRoot->set_name("EnhancedLightPool");
	add_child(m_lightRoot);
	m_lights.reserve(kMaxPoolLights);
	m_lightSlots.assign(kMaxPoolLights, LightSlot{});
	for (int i = 0; i < kMaxPoolLights; ++i)
	{
		OmniLight3D *l = memnew(OmniLight3D);
		l->set_name(String("EnhancedOmni_") + String::num_int64(i));
		l->set_visible(false);
		l->set_param(Light3D::PARAM_ATTENUATION, 1.18f);
		l->set_param(Light3D::PARAM_SPECULAR, 0.58f);
		l->set_param(Light3D::PARAM_VOLUMETRIC_FOG_ENERGY, 3.2f);
		l->set_shadow(false);
		// Dual-paraboloid omni shadows render 2 faces instead of 6 cubemap faces (3x fewer shadow draw passes!).
		l->set_shadow_mode(OmniLight3D::SHADOW_DUAL_PARABOLOID);
		l->set_param(Light3D::PARAM_SHADOW_BLUR, 2.2f);
		l->set_param(Light3D::PARAM_SHADOW_BIAS, 0.16f);
		l->set_param(Light3D::PARAM_SHADOW_NORMAL_BIAS, 0.9f);
		l->set_enable_distance_fade(true);
		l->set_distance_fade_begin(900.0f);
		l->set_distance_fade_length(350.0f);
		m_lightRoot->add_child(l);
		m_lights.push_back(l);
	}
}

void EnhancedGraphicsHost::hideAllLights()
{
	for (size_t i = 0; i < m_lights.size(); ++i)
	{
		OmniLight3D *l = m_lights[i];
		if (l)
		{
			l->set_visible(false);
			l->set_shadow(false);
		}
		if (i < m_lightSlots.size())
		{
			m_lightSlots[i].visible = false;
			m_lightSlots[i].shadow = false;
			m_lightSlots[i].flicker = false;
		}
	}
	m_activeLightCount = 0;
	m_shadowLightCount = 0;
}

void EnhancedGraphicsHost::collectInstancers(Node *root, std::vector<W3DInstancer *> &out) const
{
	if (!root)
	{
		return;
	}
	if (W3DInstancer *inst = Object::cast_to<W3DInstancer>(root))
	{
		if (std::find(out.begin(), out.end(), inst) == out.end())
		{
			out.push_back(inst);
		}
		return;
	}
	const int64_t n = root->get_child_count();
	for (int64_t i = 0; i < n; ++i)
	{
		Node *ch = root->get_child(i);
		// Skip our own pools and terrain chunks for speed.
		if (ch == m_lightRoot || ch == m_foliageRoot)
		{
			continue;
		}
		collectInstancers(ch, out);
	}
}

Vector3 EnhancedGraphicsHost::computeCameraGroundFocus() const
{
	Camera3D *cam = Object::cast_to<Camera3D>(ObjectDB::get_instance(m_cameraId));
	if (!cam)
	{
		return Vector3();
	}
	const Vector3 o = cam->get_global_position();
	const Vector3 fwd = -cam->get_global_transform().basis.get_column(2);
	GameWorld *gw = Object::cast_to<GameWorld>(ObjectDB::get_instance(m_sceneRootId));
	float g = gw ? (float)gw->get_ground_height(o.x, -o.z) : 0.0f;
	Vector3 p = o;
	for (int iter = 0; iter < 3; ++iter)
	{
		if (fwd.y > -0.05f)
		{
			p = o + Vector3(fwd.x, 0.0f, fwd.z).normalized() * 320.0f;
			break;
		}
		const float t = std::clamp((o.y - g) / -fwd.y, 10.0f, 1800.0f);
		p = o + fwd * t;
		if (gw)
		{
			g = (float)gw->get_ground_height(p.x, -p.z);
		}
	}
	return Vector3(p.x, g, p.z);
}

void EnhancedGraphicsHost::updateLights(double delta, const Vector3 &camPos, const Vector3 &focusGodot)
{
	ensureLightPool();
	m_lightAccum += delta;
	const bool camMoved = !m_hasLightCamPos || m_lastLightCamPos.distance_squared_to(camPos) > (14.0f * 14.0f);
	// Run full candidate scan + clustering at 15 Hz (or on camera pan); in-between frames only update flicker!
	if (!camMoved && m_lightAccum < 0.066)
	{
		for (size_t i = 0; i < m_lights.size() && i < m_lightSlots.size(); ++i)
		{
			const LightSlot &sl = m_lightSlots[i];
			if (!sl.visible || !sl.flicker || !m_lights[i])
			{
				continue;
			}
			const double ph = m_clock * 7.2 + (double)sl.pos.x * 0.13 + (double)sl.pos.z * 0.17;
			const float flick = 1.0f + 0.09f * (float)std::sin(ph) + 0.05f * (float)std::sin(ph * 2.17 + 1.3);
			m_lights[i]->set_param(Light3D::PARAM_ENERGY, sl.baseEnergy * flick);
		}
		return;
	}
	m_lightAccum = 0.0;
	m_lastLightCamPos = camPos;
	m_hasLightCamPos = true;

	const int budget = m_detail >= 0.75f ? kMaxPoolLights : (m_detail >= 0.4f ? 32 : 12);
	// Omni shadows are night-only (daytime shadows come from the sun; avoids ~190 draw calls & 600K tris in daylight!).
	const int shadowBudget = (m_detail >= 0.75f && m_nightFactor > 0.35f) ? kHeroShadowLights : 0;
	const float maxDist = 1450.0f;
	std::vector<LightCandidate> raw;
	raw.reserve(192);

	Node3D *sceneRoot = Object::cast_to<Node3D>(ObjectDB::get_instance(m_sceneRootId));
	GameWorld *gw = Object::cast_to<GameWorld>(sceneRoot);
	FXPlayer *fxPlayer = gw ? gw->fx_player_ptr() : nullptr;

	// 1. All active retail dynamic light pulses (W3DLightDraw + LightPulseFXNugget)
	if (fxPlayer && fxPlayer->playback())
	{
		for (const LightPulseFx &lp : fxPlayer->playback()->lightPulses().lights())
		{
			if (!lp.enabled)
			{
				continue;
			}
			const float range = lp.range();
			if (range <= 1.0f)
			{
				continue;
			}
			const RGBColor col = lp.colorNow();
			const float peak = std::max(col.red, std::max(col.green, col.blue));
			if (peak <= 0.02f)
			{
				continue;
			}
			LightCandidate c;
			c.pos = Vector3(lp.position.x, lp.position.z + 6.0f, -lp.position.y);
			if (c.pos.distance_squared_to(camPos) > maxDist * maxDist)
			{
				continue;
			}
			c.color = Color(col.red / peak, col.green / peak, col.blue / peak, 1.0f);
			c.radius = std::clamp(range * 1.35f, 45.0f, 260.0f);
			c.energy = std::clamp(peak * 2.4f, 0.5f, 5.0f);
			c.flicker = !lp.isPersistent;
			c.highPriority = true;
			raw.push_back(c);
		}

		// 2. Active bright additive particle systems (fire, beacons, torches, magic, burning structures)
		const FXParticleSystem::ParticleSystemManager &mgr = fxPlayer->playback()->particles();
		mgr.forEachSystem([&](const FXParticleSystem::ParticleSystem &sys) {
			if (sys.isDestroyed() || sys.particleCount() == 0)
			{
				return;
			}
			const int sh = sys.shaderType();
			const bool isAdd = (sh == FXParticleSystem::PARTICLE_SHADER_ADDITIVE ||
				sh == FXParticleSystem::PARTICLE_SHADER_ADDITIVE_ALPHA_TEST ||
				sh == FXParticleSystem::PARTICLE_SHADER_ADDITIVE_NO_DEPTH_TEST ||
				sh == FXParticleSystem::PARTICLE_SHADER_W3D_EMISSIVE);
			if (!isAdd)
			{
				return;
			}
			Vector3 posSum;
			Vector3 colSum;
			int samples = 0;
			int idx = sys.firstParticle();
			while (idx >= 0 && samples < 6)
			{
				const FXParticleSystem::Particle &p = mgr.particle(idx);
				posSum += Vector3(p.pos.x, p.pos.z, -p.pos.y);
				if (p.color.present)
				{
					colSum += Vector3(p.color.color[0], p.color.color[1], p.color.color[2]);
				}
				else
				{
					colSum += Vector3(1.0f, 0.72f, 0.35f);
				}
				++samples;
				idx = p.sysNext;
			}
			if (samples == 0)
			{
				// GPU-drawn particle systems (101 retail fire/torch/magic emitters) keep position on the system itself.
				const Coord3D sp = sys.position();
				posSum = Vector3(sp.x, sp.z, -sp.y);
				if (const FXParticleSystem::DefaultColorModuleData *cm = sys.colorModule())
				{
					const RGBColor &kc = cm->m_colorKey[0].color;
					colSum = Vector3(kc.red, kc.green, kc.blue);
				}
				else
				{
					colSum = Vector3(1.0f, 0.62f, 0.22f);
				}
				samples = 1;
			}
			Vector3 avgPos = posSum / (float)samples;
			if (avgPos.distance_squared_to(camPos) > maxDist * maxDist)
			{
				return;
			}
			Vector3 avgCol = colSum / (float)samples;
			const float peak = std::max(avgCol.x, std::max(avgCol.y, avgCol.z));
			if (peak < 0.20f)
			{
				return;
			}
			LightCandidate c;
			c.pos = avgPos + Vector3(0.0f, 12.0f, 0.0f);
			c.color = Color(avgCol.x / peak, avgCol.y / peak, avgCol.z / peak, 1.0f);
			const float countBoost = std::clamp(std::sqrt((float)std::max<uint32_t>(sys.particleCount(), 4u)) * 0.36f, 0.80f, 1.75f);
			c.radius = std::clamp(90.0f * countBoost, 75.0f, 220.0f);
			c.energy = std::clamp(1.85f * countBoost, 1.1f, 3.6f);
			c.flicker = true;
			c.highPriority = sys.particleCount() >= 4;
			raw.push_back(c);
		});
	}

	// 3. Emissive / additive W3D submeshes across cached W3DInstancers (refresh list every ~90 frames, not per frame!)
	if (m_cachedInstancerIds.empty() || (m_frameCounter % 90u) == 1u)
	{
		std::vector<W3DInstancer *> found;
		if (gw)
		{
			if (W3DInstancer *dyn = gw->dynamic_instancer()) found.push_back(dyn);
			if (W3DInstancer *st = gw->static_instancer()) found.push_back(st);
		}
		else if (sceneRoot)
		{
			collectInstancers(sceneRoot, found);
		}
		m_cachedInstancerIds.clear();
		for (W3DInstancer *inst : found)
		{
			if (inst) m_cachedInstancerIds.push_back(ObjectID(inst->get_instance_id()));
		}
	}
	std::vector<W3DInstancer::WorldEmissiveLight> w3dLights;
	w3dLights.reserve(128);
	for (ObjectID id : m_cachedInstancerIds)
	{
		if (W3DInstancer *inst = Object::cast_to<W3DInstancer>(ObjectDB::get_instance(id)))
		{
			inst->collect_emissive_lights(camPos, maxDist, w3dLights);
		}
	}
	for (const W3DInstancer::WorldEmissiveLight &wl : w3dLights)
	{
		LightCandidate c;
		c.pos = wl.worldPos;
		c.color = wl.color;
		c.radius = wl.radius;
		c.energy = wl.energy;
		c.flicker = wl.flicker;
		c.highPriority = wl.energy >= 2.0f;
		raw.push_back(c);
	}

	// Cluster overlapping same-hue candidates within 34 SAGE units so distinct spires, doors & runes stay crisp.
	std::vector<LightCandidate> clustered;
	clustered.reserve(raw.size());
	for (const LightCandidate &c : raw)
	{
		bool merged = false;
		for (LightCandidate &dst : clustered)
		{
			if (dst.pos.distance_squared_to(c.pos) < 34.0f * 34.0f)
			{
				const float dr = std::abs(dst.color.r - c.color.r);
				const float dg = std::abs(dst.color.g - c.color.g);
				const float db = std::abs(dst.color.b - c.color.b);
				if (dr + dg + db < 0.55f)
				{
					const float wSum = dst.energy + c.energy;
					dst.pos = (dst.pos * dst.energy + c.pos * c.energy) / std::max(wSum, 1e-4f);
					dst.color = Color(
						(dst.color.r * dst.energy + c.color.r * c.energy) / std::max(wSum, 1e-4f),
						(dst.color.g * dst.energy + c.color.g * c.energy) / std::max(wSum, 1e-4f),
						(dst.color.b * dst.energy + c.color.b * c.energy) / std::max(wSum, 1e-4f),
						1.0f);
					dst.radius = std::min(250.0f, std::max(dst.radius, c.radius) * 1.08f);
					dst.energy = std::min(5.2f, dst.energy + c.energy * 0.35f);
					dst.flicker = dst.flicker || c.flicker;
					dst.highPriority = dst.highPriority || c.highPriority;
					merged = true;
					break;
				}
			}
		}
		if (!merged)
		{
			clustered.push_back(c);
		}
	}

	// Rank by relevance to the camera's ground focus point + energy + priority.
	for (LightCandidate &c : clustered)
	{
		const float dFocus = c.pos.distance_to(focusGodot);
		c.score = (c.energy * c.radius * (c.highPriority ? 1.45f : 1.0f)) / (110.0f + dFocus);
	}
	std::sort(clustered.begin(), clustered.end(), [](const LightCandidate &a, const LightCandidate &b) {
		return a.score > b.score;
	});

	const int count = std::min<int>((int)clustered.size(), budget);
	const float nightBoost = 2.10f + 2.65f * m_nightFactor;
	const float rangeBoost = 1.12f + 0.24f * m_nightFactor;
	const float volFogBoost = (1.1f + 1.85f * m_nightFactor) * m_detail;
	m_activeLightCount = count;
	m_shadowLightCount = 0;

	for (int i = 0; i < (int)m_lights.size(); ++i)
	{
		OmniLight3D *l = m_lights[(size_t)i];
		LightSlot &sl = m_lightSlots[(size_t)i];
		if (!l)
		{
			continue;
		}
		if (i < count)
		{
			const LightCandidate &c = clustered[(size_t)i];
			const float baseE = c.energy * nightBoost * m_detail;
			const float rng = c.radius * rangeBoost;
			float flick = 1.0f;
			if (c.flicker)
			{
				const double ph = m_clock * 7.2 + (double)c.pos.x * 0.13 + (double)c.pos.z * 0.17;
				flick = 1.0f + 0.09f * (float)std::sin(ph) + 0.05f * (float)std::sin(ph * 2.17 + 1.3);
			}
			if (!sl.visible || sl.pos.distance_squared_to(c.pos) > 0.04f)
			{
				l->set_global_position(c.pos);
				sl.pos = c.pos;
			}
			if (!sl.visible || std::abs(sl.color.r - c.color.r) + std::abs(sl.color.g - c.color.g) + std::abs(sl.color.b - c.color.b) > 0.01f)
			{
				l->set_color(c.color);
				sl.color = c.color;
			}
			if (!sl.visible || std::abs(sl.range - rng) > 0.5f)
			{
				l->set_param(Light3D::PARAM_RANGE, rng);
				sl.range = rng;
			}
			if (!sl.visible || std::abs(sl.volFogEnergy - volFogBoost) > 0.05f)
			{
				l->set_param(Light3D::PARAM_VOLUMETRIC_FOG_ENERGY, volFogBoost);
				sl.volFogEnergy = volFogBoost;
			}
			sl.baseEnergy = baseE;
			sl.flicker = c.flicker;
			l->set_param(Light3D::PARAM_ENERGY, baseE * flick);
			const bool castShadow = (i < shadowBudget) && (c.pos.distance_squared_to(focusGodot) < 460.0f * 460.0f);
			if (sl.shadow != castShadow)
			{
				l->set_shadow(castShadow);
				sl.shadow = castShadow;
			}
			if (castShadow)
			{
				++m_shadowLightCount;
			}
			if (!sl.visible)
			{
				l->set_visible(true);
				sl.visible = true;
			}
		}
		else
		{
			if (sl.visible)
			{
				l->set_visible(false);
				sl.visible = false;
			}
			if (sl.shadow)
			{
				l->set_shadow(false);
				sl.shadow = false;
			}
			sl.flicker = false;
		}
	}
}

// ---- Pillar 4: Real-Time GPU Footprints, Hoofprints, Siege Tracks & Battle Craters ----

void EnhancedGraphicsHost::ensureTrailBuffer()
{
	const int64_t byteCount = (int64_t)kTrailRes * kTrailRes * 2;
	if (m_trailBytes.size() != byteCount)
	{
		m_trailBytes.resize(byteCount);
		std::memset(m_trailBytes.ptrw(), 0, (size_t)byteCount);
		m_trailImage = Image::create_from_data(kTrailRes, kTrailRes, false, Image::FORMAT_RG8, m_trailBytes);
		m_trailTexture = ImageTexture::create_from_image(m_trailImage);
		m_trailDirty = false;
	}
	if (!m_trailGlobalBound && m_trailTexture.is_valid())
	{
		if (RenderingServer *rs = RenderingServer::get_singleton())
		{
			// Bind the sampler global ONCE so Godot never rebuilds terrain/grass material pipelines per frame.
			rs->global_shader_parameter_set("gfx_trail_tex", m_trailTexture);
			m_trailGlobalBound = true;
		}
	}
}

void EnhancedGraphicsHost::flushTrailTexture()
{
	if (!m_trailDirty || m_trailBytes.is_empty() || m_trailTexture.is_null() || m_trailImage.is_null())
	{
		return;
	}
	// Reuse existing Image object in-place (zero per-upload Image allocation!).
	m_trailImage->set_data(kTrailRes, kTrailRes, false, Image::FORMAT_RG8, m_trailBytes);
	m_trailTexture->update(m_trailImage);
	m_trailDirty = false;
}

void EnhancedGraphicsHost::clear_trails()
{
	m_actors.clear();
	m_seenScorchVersion = 0;
	m_trailHasOrigin = false;
	m_stampsTotal = 0;
	if (!m_trailBytes.is_empty())
	{
		std::memset(m_trailBytes.ptrw(), 0, (size_t)m_trailBytes.size());
		m_trailDirty = true;
		flushTrailTexture();
	}
	m_trailDirty = false;
}

void EnhancedGraphicsHost::shiftTrailOrigin(float newOriginX, float newOriginY)
{
	const float texelsPerUnit = (float)kTrailRes / kTrailSpan;
	if (!m_trailHasOrigin)
	{
		m_trailOriginX = newOriginX;
		m_trailOriginY = newOriginY;
		m_trailHasOrigin = true;
		if (RenderingServer *rs = RenderingServer::get_singleton())
		{
			rs->global_shader_parameter_set("gfx_trail_rect", Vector4(m_trailOriginX, m_trailOriginY, kTrailSpan, kTrailSpan));
		}
		return;
	}
	const int dx = (int)std::lround((newOriginX - m_trailOriginX) * texelsPerUnit);
	const int dy = (int)std::lround((newOriginY - m_trailOriginY) * texelsPerUnit);
	if (dx == 0 && dy == 0)
	{
		return;
	}
	m_trailOriginX += (float)dx / texelsPerUnit;
	m_trailOriginY += (float)dy / texelsPerUnit;

	uint8_t *buf = m_trailBytes.ptrw();
	if (std::abs(dx) >= kTrailRes || std::abs(dy) >= kTrailRes)
	{
		std::memset(buf, 0, (size_t)m_trailBytes.size());
	}
	else
	{
		const size_t totalBytes = (size_t)kTrailRes * kTrailRes * 2;
		m_trailShiftBuf.assign(totalBytes, 0u);
		const int srcX0 = std::max(0, dx);
		const int srcX1 = std::min(kTrailRes, kTrailRes + dx);
		const int dstX0 = std::max(0, -dx);
		const int copyW = srcX1 - srcX0;
		if (copyW > 0)
		{
			for (int dstY = 0; dstY < kTrailRes; ++dstY)
			{
				const int srcY = dstY + dy;
				if (srcY < 0 || srcY >= kTrailRes)
				{
					continue;
				}
				std::memcpy(
					m_trailShiftBuf.data() + ((size_t)dstY * kTrailRes + (size_t)dstX0) * 2,
					buf + ((size_t)srcY * kTrailRes + (size_t)srcX0) * 2,
					(size_t)copyW * 2);
			}
		}
		std::memcpy(buf, m_trailShiftBuf.data(), totalBytes);
	}
	m_trailDirty = true;
	if (RenderingServer *rs = RenderingServer::get_singleton())
	{
		rs->global_shader_parameter_set("gfx_trail_rect", Vector4(m_trailOriginX, m_trailOriginY, kTrailSpan, kTrailSpan));
	}
}

void EnhancedGraphicsHost::stampEllipse(float sageX, float sageY, float cosA, float sinA, float rx, float ry, float depth, float wear)
{
	if (m_trailBytes.is_empty() || !m_trailHasOrigin)
	{
		return;
	}
	const float texelsPerUnit = (float)kTrailRes / kTrailSpan;
	const float cx = (sageX - m_trailOriginX) * texelsPerUnit;
	const float cy = (sageY - m_trailOriginY) * texelsPerUnit;
	const float maxR = std::max(rx, ry) * texelsPerUnit;
	if (cx + maxR < 0.0f || cx - maxR >= (float)kTrailRes || cy + maxR < 0.0f || cy - maxR >= (float)kTrailRes)
	{
		return;
	}
	const int x0 = std::max(0, (int)std::floor(cx - maxR - 1.0f));
	const int x1 = std::min(kTrailRes - 1, (int)std::ceil(cx + maxR + 1.0f));
	const int y0 = std::max(0, (int)std::floor(cy - maxR - 1.0f));
	const int y1 = std::min(kTrailRes - 1, (int)std::ceil(cy + maxR + 1.0f));
	const float invRx = 1.0f / std::max(rx * texelsPerUnit, 0.75f);
	const float invRy = 1.0f / std::max(ry * texelsPerUnit, 0.75f);

	uint8_t *buf = m_trailBytes.ptrw();
	bool touched = false;
	for (int py = y0; py <= y1; ++py)
	{
		const float dy = ((float)py + 0.5f) - cy;
		for (int px = x0; px <= x1; ++px)
		{
			const float dx = ((float)px + 0.5f) - cx;
			const float lx = (dx * cosA + dy * sinA) * invRx;
			const float ly = (-dx * sinA + dy * cosA) * invRy;
			const float r2 = lx * lx + ly * ly;
			if (r2 >= 1.0f)
			{
				continue;
			}
			const float falloff = 1.0f - r2;
			const float soft = falloff * falloff;
			const uint8_t dByte = (uint8_t)std::clamp((int)(depth * soft * 255.0f), 0, 255);
			const uint8_t wByte = (uint8_t)std::clamp((int)(wear * falloff * 255.0f), 0, 255);
			const size_t idx = ((size_t)py * kTrailRes + (size_t)px) * 2;
			if (dByte > buf[idx])
			{
				buf[idx] = dByte;
				touched = true;
			}
			if (wByte > buf[idx + 1])
			{
				buf[idx + 1] = wByte;
				touched = true;
			}
		}
	}
	if (touched)
	{
		m_trailDirty = true;
		++m_stampsTotal;
	}
}

void EnhancedGraphicsHost::stampCrater(float sageX, float sageY, float radius)
{
	const float r = std::clamp(radius, 6.0f, 44.0f);
	stampEllipse(sageX, sageY, 1.0f, 0.0f, r * 0.85f, r * 0.85f, 0.96f, 0.92f);
}

void EnhancedGraphicsHost::stamp_trail(const Vector2 &sage_pos, double angle, double radius, double depth, double wear)
{
	ensureTrailBuffer();
	if (!m_trailHasOrigin)
	{
		const Vector3 focus = computeCameraGroundFocus();
		shiftTrailOrigin(std::floor((focus.x - kTrailSpan * 0.5f) / 8.0f) * 8.0f, std::floor((-focus.z - kTrailSpan * 0.5f) / 8.0f) * 8.0f);
	}
	const float ca = (float)std::cos(angle);
	const float sa = (float)std::sin(angle);
	const float r = (float)std::clamp(radius, 1.2, 48.0);
	stampEllipse((float)sage_pos.x, (float)sage_pos.y, ca, sa, r * 1.35f, r * 0.72f, (float)std::clamp(depth, 0.0, 1.0), (float)std::clamp(wear, 0.0, 1.0));
	flushTrailTexture();
}

void EnhancedGraphicsHost::decayTrails(uint8_t step)
{
	if (m_trailBytes.is_empty() || step == 0)
	{
		return;
	}
	uint8_t *buf = m_trailBytes.ptrw();
	const int64_t n = m_trailBytes.size();
	bool any = false;
	for (int64_t i = 0; i < n; ++i)
	{
		if (buf[i] > 0)
		{
			buf[i] = buf[i] > step ? (uint8_t)(buf[i] - step) : 0u;
			any = true;
		}
	}
	if (any)
	{
		m_trailDirty = true;
	}
}

void EnhancedGraphicsHost::updateTrails(double delta, const Vector3 &focusGodot)
{
	ensureTrailBuffer();
	// Throttle CPU trail stamping, decay & PCIe upload to 20 Hz (cuts trail CPU & GPU bandwidth ~28x!).
	m_trailAccum += delta;
	if (m_trailHasOrigin && m_trailAccum < 0.05)
	{
		return;
	}
	const double stepDelta = m_trailAccum;
	m_trailAccum = 0.0;

	// Snap rolling origin to 16.0 SAGE-unit boundaries around camera ground focus.
	const float targetOriginX = std::floor((focusGodot.x - kTrailSpan * 0.5f) / 16.0f) * 16.0f;
	const float targetOriginY = std::floor((-focusGodot.z - kTrailSpan * 0.5f) / 16.0f) * 16.0f;
	if (!m_trailHasOrigin || std::abs(targetOriginX - m_trailOriginX) >= 24.0f || std::abs(targetOriginY - m_trailOriginY) >= 24.0f)
	{
		shiftTrailOrigin(targetOriginX, targetOriginY);
	}

	// Gradual natural decay (accelerated when actively snowing so snowfall fills footprints back in).
	const double decayInterval = m_snowRate > 0.15f ? 0.16 : 0.45;
	m_decayAccum += stepDelta;
	if (m_decayAccum >= decayInterval)
	{
		const uint8_t step = (uint8_t)std::clamp((int)(m_decayAccum / decayInterval), 1, 4);
		m_decayAccum = std::fmod(m_decayAccum, decayInterval);
		decayTrails(step);
	}

	GameWorld *gw = Object::cast_to<GameWorld>(ObjectDB::get_instance(m_sceneRootId));
	if (gw)
	{
		std::vector<GameWorld::EnhancedTrailActor> actors;
		gw->collect_enhanced_trail_actors(actors);
		for (const GameWorld::EnhancedTrailActor &a : actors)
		{
			ActorTrack &tr = m_actors[a.id];
			tr.seenFrame = m_frameCounter;
			if (!tr.initialized)
			{
				tr.lastX = a.sageX;
				tr.lastY = a.sageY;
				tr.initialized = true;
				tr.rightFoot = (a.id & 1u) != 0u;
				// Gentle standing print beneath boots/hooves so even newly loaded regiments sit in the snow.
				const float ca = std::cos(a.angle);
				const float sa = std::sin(a.angle);
				if (a.heavy)
				{
					const float lat = std::clamp(a.radius * 0.20f, 1.5f, 2.8f);
					stampEllipse(a.sageX - sa * lat, a.sageY + ca * lat, ca, sa, 2.0f, 1.25f, 0.52f, 0.30f);
					stampEllipse(a.sageX + sa * lat, a.sageY - ca * lat, ca, sa, 2.0f, 1.25f, 0.52f, 0.30f);
				}
				else
				{
					stampEllipse(a.sageX, a.sageY, ca, sa, 1.45f, 0.95f, 0.36f, 0.18f);
				}
				continue;
			}
			const float dx = a.sageX - tr.lastX;
			const float dy = a.sageY - tr.lastY;
			const float dist = std::sqrt(dx * dx + dy * dy);
			const float stride = a.heavy ? 4.4f : 3.6f;
			if (dist >= stride && dist < 80.0f)
			{
				const float ca = dx / dist;
				const float sa = dy / dist;
				const int steps = std::min(6, (int)(dist / stride));
				for (int s = 1; s <= steps; ++s)
				{
					const float frac = (float)s / (float)steps;
					const float sx = tr.lastX + dx * frac;
					const float sy = tr.lastY + dy * frac;
					++tr.stepCount;
					// Organic per-step sway + depth noise so regiments churn natural snow/mud trails instead of ruler-straight dotted zippers.
					const uint32_t jh = hash2i((int)a.id, (int)tr.stepCount, 613u);
					const float jLong = (hashFloat(jh) - 0.5f) * 1.65f;
					const float jLat = (hashFloat(jh ^ 0x4Du) - 0.5f) * 1.25f;
					const float jDep = 0.76f + 0.24f * hashFloat(jh ^ 0x9Au);
					if (a.heavy)
					{
						// Natural staggered hoofprints + subtle churned trough for cavalry & heavy siege
						const float lat = std::clamp(a.radius * 0.18f, 1.35f, 2.35f);
						const float stag = tr.rightFoot ? 1.40f : -1.40f;
						stampEllipse(sx, sy, ca, sa, 2.4f, 1.75f, 0.22f * jDep, 0.28f);
						const float pxL = sx - sa * (lat + jLat * 0.65f) + ca * (stag + jLong);
						const float pyL = sy + ca * (lat + jLat * 0.65f) + sa * (stag + jLong);
						const float pxR = sx + sa * (lat - jLat * 0.65f) + ca * (-stag + jLong * 0.5f);
						const float pyR = sy - ca * (lat - jLat * 0.65f) + sa * (-stag + jLong * 0.5f);
						stampEllipse(pxL, pyL, ca, sa, 1.50f, 0.95f, 0.62f * jDep, 0.44f);
						stampEllipse(pxR, pyR, ca, sa, 1.50f, 0.95f, 0.58f * jDep, 0.42f);
						tr.rightFoot = !tr.rightFoot;
					}
					else
					{
						// Soft trampled snow trough + natural alternating boot depression
						const float side = tr.rightFoot ? 1.0f : -1.0f;
						const float lat = 1.00f * side + jLat * 0.75f;
						stampEllipse(sx - sa * (jLat * 0.45f), sy + ca * (jLat * 0.45f), ca, sa, 2.15f, 1.35f, 0.24f * jDep, 0.20f);
						stampEllipse(sx - sa * lat + ca * jLong, sy + ca * lat + sa * jLong, ca, sa, 1.30f, 0.82f, 0.58f * jDep, 0.30f);
						tr.rightFoot = !tr.rightFoot;
					}
				}
				tr.lastX = a.sageX;
				tr.lastY = a.sageY;
			}
			else if (dist >= 80.0f)
			{
				// Teleported / respawned: reset without drawing a streak across the map.
				tr.lastX = a.sageX;
				tr.lastY = a.sageY;
			}
		}

		// Prune stale actor entries periodically.
		if ((m_frameCounter & 127u) == 0u)
		{
			for (auto it = m_actors.begin(); it != m_actors.end();)
			{
				if (m_frameCounter - it->second.seenFrame > 240u)
				{
					it = m_actors.erase(it);
				}
				else
				{
					++it;
				}
			}
		}

		// Stamp any new explosion / battle scorch craters from FXPlayback.
		if (FXPlayer *fx = gw->fx_player_ptr())
		{
			if (FXPlayback *pb = fx->playback())
			{
				const uint64_t ver = pb->scorches().version();
				if (ver != m_seenScorchVersion)
				{
					m_seenScorchVersion = ver;
					for (const ScorchFx &sc : pb->scorches().entries())
					{
						stampCrater(sc.position.x, sc.position.y, sc.radius);
					}
				}
			}
		}
	}

	flushTrailTexture();
}

// ---- Pillar 5: Spatially-Tiled GPU-Instanced 3D Wind-Swaying & Trample-Reactive Grass/Reeds/Snow Tufts ----

Ref<ArrayMesh> EnhancedGraphicsHost::buildGrassClumpMesh()
{
	if (m_grassMesh.is_valid())
	{
		return m_grassMesh;
	}
	// Lean 6-blade arched organic grass/sedge clump (2 vertical segments per blade = 24 tris vs 54 -> 2.25x faster GPU geometry!).
	PackedVector3Array verts;
	PackedVector3Array norms;
	PackedVector2Array uvs;
	PackedInt32Array idx;

	constexpr int kBlades = 6;
	constexpr int kSegs = 2;
	const float bladeAngles[kBlades] = { 0.0f, 1.05f, 2.09f, 3.14f, 4.19f, 5.24f };
	const float bladeOffsets[kBlades][2] = {
		{ 0.0f, 0.0f },
		{ 1.05f, 0.42f },
		{ -0.92f, 0.65f },
		{ 0.42f, -1.02f },
		{ -0.82f, -0.58f },
		{ 0.78f, 0.92f }
	};
	const float bladeHeights[kBlades] = { 1.12f, 0.96f, 0.88f, 1.02f, 0.84f, 0.94f };
	const float bladeLean[kBlades] = { 0.34f, 0.64f, 0.56f, 0.68f, 0.52f, 0.62f };

	for (int b = 0; b < kBlades; ++b)
	{
		const float ang = bladeAngles[b];
		const float ca = std::cos(ang);
		const float sa = std::sin(ang);
		const float ox = bladeOffsets[b][0];
		const float oz = bladeOffsets[b][1];
		const float hScale = bladeHeights[b];
		const float lean = bladeLean[b];
		const int baseVert = (int)verts.size();

		for (int s = 0; s <= kSegs; ++s)
		{
			const float v = (float)s / (float)kSegs;
			const float y = v * hScale;
			const float halfW = 0.34f * (1.0f - v * 0.88f);
			const float droop = v * v * lean;
			const Vector3 n = Vector3(-sa, 0.55f, ca).normalized();
			const float cx = ox - sa * droop;
			const float cz = oz + ca * droop;
			verts.push_back(Vector3(cx - ca * halfW, y, cz - sa * halfW));
			verts.push_back(Vector3(cx + ca * halfW, y, cz + sa * halfW));
			norms.push_back(n);
			norms.push_back(n);
			uvs.push_back(Vector2(0.0f, v));
			uvs.push_back(Vector2(1.0f, v));
		}
		for (int s = 0; s < kSegs; ++s)
		{
			const int r0 = baseVert + s * 2;
			const int r1 = r0 + 2;
			idx.push_back(r0);
			idx.push_back(r0 + 1);
			idx.push_back(r1 + 1);
			idx.push_back(r0);
			idx.push_back(r1 + 1);
			idx.push_back(r1);
		}
	}

	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = verts;
	arrays[Mesh::ARRAY_NORMAL] = norms;
	arrays[Mesh::ARRAY_TEX_UV] = uvs;
	arrays[Mesh::ARRAY_INDEX] = idx;

	m_grassMesh.instantiate();
	m_grassMesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	return m_grassMesh;
}

Ref<ArrayMesh> EnhancedGraphicsHost::buildRockMesh()
{
	if (m_rockMesh.is_valid())
	{
		return m_rockMesh;
	}
	// Crisp 20-face faceted boulder (4x fewer triangles than 80-face subdivided icosahedron in main + 4 shadow passes!).
	const float t = (1.0f + std::sqrt(5.0f)) * 0.5f;
	std::vector<Vector3> pts = {
		Vector3(-1, t, 0), Vector3(1, t, 0), Vector3(-1, -t, 0), Vector3(1, -t, 0),
		Vector3(0, -1, t), Vector3(0, 1, t), Vector3(0, -1, -t), Vector3(0, 1, -t),
		Vector3(t, 0, -1), Vector3(t, 0, 1), Vector3(-t, 0, -1), Vector3(-t, 0, 1)
	};
	for (Vector3 &p : pts)
	{
		p.normalize();
	}
	std::vector<int32_t> sub = {
		0,11,5, 0,5,1, 0,1,7, 0,7,10, 0,10,11,
		1,5,9, 5,11,4, 11,10,2, 10,7,6, 7,1,8,
		3,9,4, 3,4,2, 3,2,6, 3,6,8, 3,8,9,
		4,9,5, 2,4,11, 6,2,10, 8,6,7, 9,8,1
	};

	// Deterministic craggy boulder displacement + flattened base so rocks embed organically into slopes.
	for (Vector3 &p : pts)
	{
		const float n1 = std::sin(p.x * 3.7f + 0.4f) * std::cos(p.z * 3.1f - 0.5f) * 0.16f;
		const float n2 = std::sin(p.y * 5.2f + p.x * 4.1f) * 0.09f;
		float r = 1.0f + n1 + n2;
		p *= r;
		p.y *= 0.62f;
		if (p.y < -0.18f)
		{
			p.y = -0.18f + (p.y + 0.18f) * 0.35f;
		}
		p.y += 0.24f;
	}

	std::vector<Vector3> nsum(pts.size(), Vector3());
	for (size_t i = 0; i < sub.size(); i += 3)
	{
		int32_t &i0 = sub[i];
		int32_t &i1 = sub[i + 1];
		int32_t &i2 = sub[i + 2];
		const Vector3 &a = pts[(size_t)i0];
		const Vector3 &b = pts[(size_t)i1];
		const Vector3 &c = pts[(size_t)i2];
		Vector3 fn = (c - a).cross(b - a);
		const Vector3 centroid = (a + b + c) * (1.0f / 3.0f) - Vector3(0.0f, 0.24f, 0.0f);
		if (fn.dot(centroid) < 0.0f)
		{
			std::swap(i1, i2);
			fn = -fn;
		}
		nsum[(size_t)i0] += fn;
		nsum[(size_t)i1] += fn;
		nsum[(size_t)i2] += fn;
	}

	PackedVector3Array verts;
	PackedVector3Array norms;
	PackedInt32Array idx;
	verts.resize((int64_t)pts.size());
	norms.resize((int64_t)pts.size());
	for (size_t i = 0; i < pts.size(); ++i)
	{
		verts.set((int64_t)i, pts[i]);
		norms.set((int64_t)i, nsum[i].length_squared() > 1e-6f ? nsum[i].normalized() : Vector3(0, 1, 0));
	}
	idx.resize((int64_t)sub.size());
	for (size_t i = 0; i < sub.size(); ++i)
	{
		idx.set((int64_t)i, sub[i]);
	}

	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = verts;
	arrays[Mesh::ARRAY_NORMAL] = norms;
	arrays[Mesh::ARRAY_INDEX] = idx;

	m_rockMesh.instantiate();
	m_rockMesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	return m_rockMesh;
}

void EnhancedGraphicsHost::clear_foliage()
{
	if (m_foliageRoot)
	{
		m_foliageRoot->queue_free();
		m_foliageRoot = nullptr;
	}
	m_foliageTiles.clear();
	m_rockTiles.clear();
	m_foliageTuftCount = 0;
	m_rockCount = 0;
	m_foliageBuilt = false;
	m_foliageError.clear();
}

void EnhancedGraphicsHost::rebuild_foliage(Node3D *terrain_root)
{
	clear_foliage();
	if (!terrain_root)
	{
		return;
	}
	MeshInstance3D *firstChunk = findFirstTerrainChunk(terrain_root);
	if (!firstChunk)
	{
		return;
	}
	auto failFoliage = [&](const char *reason) {
		m_foliageError = reason;
		m_foliageBuilt = true; // Stop update_frame() from retrying a broken foliage setup every frame.
		UtilityFunctions::push_error(String("EnhancedGraphicsHost::rebuild_foliage: ") + String(reason));
	};

	// Load shared grass & rock shaders first so missing shaders fail fast with a named error before
	// decompressing the terrain atlas or scanning roads and water.
	ResourceLoader *rl = ResourceLoader::get_singleton();
	if (!rl)
	{
		failFoliage("ResourceLoader singleton unavailable");
		return;
	}
	if (m_grassMaterial.is_null())
	{
		Ref<Shader> sh = rl->load("res://shaders/enhanced_grass.gdshader");
		if (sh.is_null())
		{
			failFoliage("failed to load res://shaders/enhanced_grass.gdshader");
			return;
		}
		m_grassMaterial.instantiate();
		m_grassMaterial->set_shader(sh);
	}
	if (m_rockMaterial.is_null())
	{
		Ref<Shader> rsh = rl->load("res://shaders/enhanced_rock.gdshader");
		if (rsh.is_null())
		{
			UtilityFunctions::push_error("EnhancedGraphicsHost::rebuild_foliage: failed to load res://shaders/enhanced_rock.gdshader");
		}
		else
		{
			m_rockMaterial.instantiate();
			m_rockMaterial->set_shader(rsh);
		}
	}

	Ref<ShaderMaterial> terrainMat = firstChunk->get_mesh()->surface_get_material(0);
	if (terrainMat.is_null())
	{
		failFoliage("terrain chunk surface 0 has no ShaderMaterial");
		return;
	}
	Ref<Texture2D> baseAtlasTex = terrainMat->get_shader_parameter("base_atlas");
	if (baseAtlasTex.is_null())
	{
		failFoliage("terrain ShaderMaterial has no base_atlas texture");
		return;
	}
	Ref<Image> atlasImg = baseAtlasTex->get_image();
	if (atlasImg.is_null() || atlasImg->is_empty())
	{
		failFoliage("terrain base_atlas image is empty");
		return;
	}
	if (atlasImg->is_compressed())
	{
		atlasImg = atlasImg->duplicate();
		if (atlasImg->decompress() != OK)
		{
			failFoliage("failed to decompress terrain base_atlas");
			return;
		}
	}
	if (atlasImg->get_format() != Image::FORMAT_RGBA8)
	{
		atlasImg = atlasImg->duplicate();
		atlasImg->convert(Image::FORMAT_RGBA8);
	}
	const int aw = atlasImg->get_width();
	const int ah = atlasImg->get_height();
	const PackedByteArray atlasBytes = atlasImg->get_data();
	const uint8_t *atlasPtr = atlasBytes.ptr();
	if ((size_t)atlasBytes.size() < (size_t)aw * (size_t)ah * 4u)
	{
		failFoliage("terrain base_atlas RGBA8 buffer smaller than expected dimensions");
		return;
	}

	// Collect standing water AABBs / elevations so grass never spawns underwater and tall reeds spawn along banks.
	struct WaterBox
	{
		float minX, maxX, minZ, maxZ, y;
	};
	std::vector<WaterBox> waters;
	{
		std::vector<MeshInstance3D *> waterMeshes;
		collectMeshesByPrefix(terrain_root, "StandingWater", waterMeshes);
		for (MeshInstance3D *wm : waterMeshes)
		{
			const AABB box = wm->get_mesh()->get_aabb();
			const Transform3D xf = wm->get_global_transform();
			const Vector3 p0 = xf.xform(box.position);
			const Vector3 p1 = xf.xform(box.position + box.size);
			waters.push_back({
				std::min(p0.x, p1.x) - 12.0f,
				std::max(p0.x, p1.x) + 12.0f,
				std::min(p0.z, p1.z) - 12.0f,
				std::max(p0.z, p1.z) + 12.0f,
				std::max(p0.y, p1.y)
			});
		}
	}

	// Collect road cells (8x8 SAGE unit exclusion hash) so grass never pokes through roads.
	std::unordered_set<uint64_t> roadCells;
	{
		std::vector<MeshInstance3D *> roadMeshes;
		collectMeshesByPrefix(terrain_root, "Roads", roadMeshes);
		for (MeshInstance3D *rm : roadMeshes)
		{
			const Array arr = rm->get_mesh()->surface_get_arrays(0);
			if (arr.size() <= Mesh::ARRAY_VERTEX)
			{
				continue;
			}
			const PackedVector3Array verts = arr[Mesh::ARRAY_VERTEX];
			const Transform3D xf = rm->get_global_transform();
			for (int64_t i = 0; i < verts.size(); ++i)
			{
				const Vector3 wp = xf.xform(verts[i]);
				const int cx = (int)std::floor(wp.x / 8.0f);
				const int cz = (int)std::floor(wp.z / 8.0f);
				for (int ox = -1; ox <= 1; ++ox)
				{
					for (int oz = -1; oz <= 1; ++oz)
					{
						roadCells.insert(packCellKey(cx + ox, cz + oz));
					}
				}
			}
		}
	}

	Ref<ArrayMesh> clumpMesh = buildGrassClumpMesh();
	clumpMesh->surface_set_material(0, m_grassMaterial);

	Ref<ArrayMesh> rockMesh = buildRockMesh();
	if (m_rockMaterial.is_valid())
	{
		rockMesh->surface_set_material(0, m_rockMaterial);
	}

	struct TuftInstance
	{
		Transform3D xf;
		Color custom; // rgb = terrain gamma albedo, a = kind (0 grass, 0.55 snow tuft, 1.0 reed)
	};
	struct RockInstance
	{
		Transform3D xf;
		Color custom; // rgb = stone gamma base, a = snow-cap weight (0..1)
	};
	constexpr float kTileSize = 360.0f;
	std::unordered_map<uint64_t, std::vector<TuftInstance>> tiles;
	std::unordered_map<uint64_t, std::vector<RockInstance>> rockTiles;

	Node *inner = terrain_root->get_node_or_null(NodePath("Terrain"));
	Node *chunkParent = inner ? inner : terrain_root;
	const int64_t nChunks = chunkParent->get_child_count();
	int totalTufts = 0;
	int totalRocks = 0;
	constexpr int kMaxMapTufts = 60000;
	constexpr int kMaxMapRocks = 5500;

	for (int64_t ci = 0; ci < nChunks && (totalTufts < kMaxMapTufts || totalRocks < kMaxMapRocks); ++ci)
	{
		MeshInstance3D *mi = Object::cast_to<MeshInstance3D>(chunkParent->get_child(ci));
		if (!mi || mi->get_mesh().is_null() || mi->get_mesh()->get_surface_count() <= 0)
		{
			continue;
		}
		const Array arrays = mi->get_mesh()->surface_get_arrays(0);
		if (arrays.size() <= Mesh::ARRAY_TEX_UV)
		{
			continue;
		}
		const PackedVector3Array verts = arrays[Mesh::ARRAY_VERTEX];
		const PackedVector3Array norms = arrays[Mesh::ARRAY_NORMAL];
		const PackedVector2Array uvs = arrays[Mesh::ARRAY_TEX_UV];
		const Vector3 *vPtr = verts.ptr();
		const Vector3 *nPtr = norms.ptr();
		const Vector2 *uvPtr = uvs.ptr();
		const Transform3D xf = mi->get_global_transform();

		// Each terrain cell in TerrainComposite emits 4 vertices (quad corners). Walk cell-by-cell cleanly!
		const int64_t vCount = std::min(verts.size(), std::min(norms.size(), uvs.size()));
		for (int64_t v = 0; v + 3 < vCount && (totalTufts < kMaxMapTufts || totalRocks < kMaxMapRocks); v += 4)
		{
			const Vector3 p0 = xf.xform(vPtr[v]);
			const Vector3 p1 = xf.xform(vPtr[v + 1]);
			const Vector3 p2 = xf.xform(vPtr[v + 2]);
			const Vector3 p3 = xf.xform(vPtr[v + 3]);
			const Vector3 center = (p0 + p1 + p2 + p3) * 0.25f;
			const Vector3 nrm = (nPtr[v] + nPtr[v + 1] + nPtr[v + 2] + nPtr[v + 3]).normalized();
			if (nrm.y < 0.72f)
			{
				continue; // Exclude vertical cliffs.
			}

			// Road exclusion.
			if (!roadCells.empty())
			{
				const int rx = (int)std::floor(center.x / 8.0f);
				const int rz = (int)std::floor(center.z / 8.0f);
				if (roadCells.count(packCellKey(rx, rz)) > 0)
				{
					continue;
				}
			}

			// Water depth / shoreline reed check.
			bool underwater = false;
			bool shoreline = false;
			for (const WaterBox &wb : waters)
			{
				if (center.x >= wb.minX && center.x <= wb.maxX && center.z >= wb.minZ && center.z <= wb.maxZ)
				{
					const float above = center.y - wb.y;
					if (above < 0.6f)
					{
						underwater = true;
						break;
					}
					if (above < 18.0f)
					{
						shoreline = true;
					}
				}
			}
			if (underwater)
			{
				continue;
			}

			// Direct O(1) RGBA8 pointer read instead of 50,000+ Godot get_pixel() calls!
			const Vector2 uv = (uvPtr[v] + uvPtr[v + 1] + uvPtr[v + 2] + uvPtr[v + 3]) * 0.25f;
			const float fu = uv.x - std::floor(uv.x);
			const float fv = uv.y - std::floor(uv.y);
			const int px = std::clamp((int)(fu * (float)aw), 0, aw - 1);
			const int py = std::clamp((int)(fv * (float)ah), 0, ah - 1);
			const uint8_t *pxPtr = atlasPtr + ((size_t)py * (size_t)aw + (size_t)px) * 4u;
			const Color col((float)pxPtr[0] * (1.0f / 255.0f), (float)pxPtr[1] * (1.0f / 255.0f), (float)pxPtr[2] * (1.0f / 255.0f), 1.0f);

			const float luma = col.r * 0.299f + col.g * 0.587f + col.b * 0.114f;
			const float cmax = std::max(col.r, std::max(col.g, col.b));
			const float cmin = std::min(col.r, std::min(col.g, col.b));
			const float sat = cmax > 0.01f ? (cmax - cmin) / cmax : 0.0f;

			// Classify biome purely from terrain texture pixel color (zero hardcoded map names!).
			const bool isGreenGrass = (col.g >= col.r * 0.90f && col.g > col.b * 1.06f && luma > 0.11f && luma < 0.72f);
			const bool isSnow = (luma > 0.56f && sat < 0.25f);
			const bool isEarth = (!isGreenGrass && !isSnow && sat > 0.15f && luma > 0.15f && luma < 0.62f);

			const int cellIx = (int)std::floor(center.x * 0.1f);
			const int cellIz = (int)std::floor(center.z * 0.1f);
			const float patch = smoothNoise2D(center.x * 0.015f, center.z * 0.015f);
			const float rockPatch = smoothNoise2D(center.x * 0.024f + 41.3f, center.z * 0.024f - 17.8f);
			const int tx = (int)std::floor(center.x / kTileSize);
			const int tz = (int)std::floor(center.z / kTileSize);

			// 1. Spawn shadow-casting 3D snow-capped / mossy ground clutter rock clusters on slopes, snowdrifts & ridges!
			//    (Skip flat fortress flagstones, paved courtyards & sandy beaches so paved stone stays clean.)
			const bool isCobblePad = (!isGreenGrass && !isSnow && sat < 0.24f && nrm.y > 0.88f);
			const bool isFlatBeach = (shoreline && !isSnow && nrm.y > 0.86f);
			if (totalRocks < kMaxMapRocks && !isCobblePad && !isFlatBeach && m_rockMaterial.is_valid())
			{
				const float slopeBonus = std::clamp((0.97f - nrm.y) * 2.4f, 0.0f, 0.36f);
				const float rockThresh = (isSnow ? 0.60f : 0.68f) - slopeBonus;
				if (rockPatch > rockThresh)
				{
					const uint32_t rh = hash2i(cellIx, cellIz, 733u);
					const float roll = hashFloat(rh);
					const float prob = isSnow ? 0.18f : 0.12f;
					if (roll < prob)
					{
						// Spawn a natural 1..2 boulder + companion stone cluster casting crisp directional shadows!
						const int clusterN = (hashFloat(rh ^ 0x31u) > 0.50f) ? 2 : 1;
						std::vector<RockInstance> &rtile = rockTiles[packCellKey(tx, tz)];
						for (int rc = 0; rc < clusterN && totalRocks < kMaxMapRocks; ++rc)
						{
							const uint32_t h0 = hash2i(cellIx, cellIz, 811u + (uint32_t)rc * 53u);
							const uint32_t h1 = hash2i(cellIx, cellIz, 977u + (uint32_t)rc * 61u);
							const float u = hashFloat(h0);
							const float w = hashFloat(h1);
							const Vector3 q0 = p0.lerp(p1, u);
							const Vector3 q1 = p3.lerp(p2, u);
							const Vector3 pos = q0.lerp(q1, w) - Vector3(0.0f, 0.55f, 0.0f);
							const float baseSz = (rc == 0)
								? (2.6f + 3.4f * hashFloat(h0 ^ 0x55AAu))
								: (1.5f + 1.8f * hashFloat(h1 ^ 0xAA55u));
							const float stretchX = 0.85f + 0.45f * hashFloat(h0 ^ 0x1357u);
							const float stretchZ = 0.85f + 0.45f * hashFloat(h1 ^ 0x2468u);
							const float stretchY = 0.65f + 0.40f * hashFloat((h0 + h1) ^ 0x99u);
							const float yaw = hashFloat(h0 ^ 0xF00Du) * 6.2831853f;
							const float pitch = (hashFloat(h1 ^ 0xBEEFu) - 0.5f) * 0.25f;
							Basis rot = Basis(Vector3(0.0f, 1.0f, 0.0f), yaw) * Basis(Vector3(1.0f, 0.0f, 0.0f), pitch);
							Basis scl = Basis::from_scale(Vector3(baseSz * stretchX, baseSz * stretchY, baseSz * stretchZ));

							// Natural weathered granite / warm sandstone (never chalk-white pebbles on warm beaches!).
							const float tone = (isSnow ? 0.48f : 0.46f) + 0.12f * hashFloat(h0 ^ 0x77u);
							const float mixTerrain = isSnow ? 0.20f : 0.48f;
							const float rr = tone * (1.0f - mixTerrain) + col.r * mixTerrain + 0.02f;
							const float gg = tone * (1.0f - mixTerrain) + col.g * mixTerrain + 0.01f;
							const float bb = tone * (1.0f - mixTerrain) + col.b * mixTerrain + (isSnow ? 0.03f : -0.02f);
							const float maxC = isSnow ? 0.72f : 0.62f;
							RockInstance ri;
							ri.xf = Transform3D(rot * scl, pos);
							ri.custom = Color(
								std::clamp(rr, 0.36f, maxC),
								std::clamp(gg, 0.34f, maxC),
								std::clamp(bb, 0.32f, maxC),
								isSnow ? 0.92f : 0.0f);
							rtile.push_back(ri);
							++totalRocks;
						}
					}
				}
			}

			// 2. Spawn lush 3D grass strictly on green meadows & grassy banks (keeps snowfields, dry sand beaches,
			//    cobblestones & fortress flagstones completely clean and stubble-free!).
			if (totalTufts >= kMaxMapTufts || nrm.y < 0.80f || !isGreenGrass)
			{
				continue;
			}

			int spawnCount = 0;
			float kind = 0.0f;
			float baseHeight = 5.4f;
			float baseWidth = 3.2f;

			if (shoreline)
			{
				if (patch < 0.32f) continue;
				spawnCount = patch > 0.62f ? 2 : 1;
				kind = 1.0f; // Lush shoreline reeds on grassy waterbanks
				baseHeight = 8.4f;
				baseWidth = 3.2f;
			}
			else
			{
				if (patch < 0.24f) continue;
				spawnCount = patch > 0.58f ? 3 : 2;
				kind = 0.0f;
				baseHeight = 5.6f;
				baseWidth = 3.2f;
			}

			std::vector<TuftInstance> &tile = tiles[packCellKey(tx, tz)];

			for (int k = 0; k < spawnCount && totalTufts < kMaxMapTufts; ++k)
			{
				const uint32_t h0 = hash2i(cellIx, cellIz, 200u + (uint32_t)k * 31u);
				const uint32_t h1 = hash2i(cellIx, cellIz, 500u + (uint32_t)k * 37u);
				const float u = hashFloat(h0);
				const float w = hashFloat(h1);
				// Bilinear position inside the cell quad
				const Vector3 q0 = p0.lerp(p1, u);
				const Vector3 q1 = p3.lerp(p2, u);
				const Vector3 pos = q0.lerp(q1, w) - Vector3(0.0f, 0.35f, 0.0f);

				const float yaw = hashFloat(h0 ^ 0xA531u) * 6.2831853f;
				const float scaleJitter = 0.70f + 0.62f * hashFloat(h1 ^ 0x5C91u);
				const float sx = baseWidth * scaleJitter;
				const float sy = baseHeight * scaleJitter;

				Basis rot(Vector3(0.0f, 1.0f, 0.0f), yaw);
				Basis scl = Basis::from_scale(Vector3(sx, sy, sx));
				TuftInstance ti;
				ti.xf = Transform3D(rot * scl, pos);
				ti.custom = Color(
					std::clamp(col.r * (0.92f + 0.16f * u), 0.05f, 1.0f),
					std::clamp(col.g * (0.92f + 0.16f * w), 0.05f, 1.0f),
					std::clamp(col.b * (0.92f + 0.16f * u), 0.05f, 1.0f),
					kind);
				tile.push_back(ti);
				++totalTufts;
			}
		}
	}

	if (tiles.empty() && rockTiles.empty())
	{
		m_foliageBuilt = true;
		return;
	}

	m_foliageRoot = memnew(Node3D);
	m_foliageRoot->set_name("EnhancedFoliage");
	m_foliageRoot->set_visible(m_enabled);
	add_child(m_foliageRoot);

	auto packInst = [](float *o, const Transform3D &xf, const Color &c) {
		const Basis &b = xf.basis;
		o[0] = b.rows[0][0]; o[1] = b.rows[0][1]; o[2] = b.rows[0][2]; o[3] = xf.origin.x;
		o[4] = b.rows[1][0]; o[5] = b.rows[1][1]; o[6] = b.rows[1][2]; o[7] = xf.origin.y;
		o[8] = b.rows[2][0]; o[9] = b.rows[2][1]; o[10] = b.rows[2][2]; o[11] = xf.origin.z;
		o[12] = c.r; o[13] = c.g; o[14] = c.b; o[15] = c.a;
	};

	int tileIdx = 0;
	for (const auto &kv : tiles)
	{
		const std::vector<TuftInstance> &list = kv.second;
		if (list.empty())
		{
			continue;
		}
		Ref<MultiMesh> mm;
		mm.instantiate();
		mm->set_transform_format(MultiMesh::TRANSFORM_3D);
		mm->set_use_custom_data(true);
		mm->set_mesh(clumpMesh);
		mm->set_instance_count((int32_t)list.size());

		PackedFloat32Array buf;
		buf.resize((int64_t)list.size() * 16);
		float *dst = buf.ptrw();
		Vector3 bmin(1e9f, 1e9f, 1e9f);
		Vector3 bmax(-1e9f, -1e9f, -1e9f);
		for (size_t i = 0; i < list.size(); ++i)
		{
			packInst(dst + i * 16, list[i].xf, list[i].custom);
			bmin = bmin.min(list[i].xf.origin - Vector3(8.0f, 2.0f, 8.0f));
			bmax = bmax.max(list[i].xf.origin + Vector3(8.0f, 18.0f, 8.0f));
		}
		mm->set_buffer(buf);
		mm->set_custom_aabb(AABB(bmin, bmax - bmin));

		MultiMeshInstance3D *mmi = memnew(MultiMeshInstance3D);
		mmi->set_name(String("GrassTile_") + String::num_int64(tileIdx++));
		mmi->set_multimesh(mm);
		mmi->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		mmi->set_visibility_range_end(760.0f);
		mmi->set_visibility_range_end_margin(200.0f);
		mmi->set_visibility_range_fade_mode(GeometryInstance3D::VISIBILITY_RANGE_FADE_SELF);
		m_foliageRoot->add_child(mmi);
		m_foliageTiles.push_back(mmi);
	}

	int rockTileIdx = 0;
	for (const auto &kv : rockTiles)
	{
		const std::vector<RockInstance> &list = kv.second;
		if (list.empty())
		{
			continue;
		}
		Ref<MultiMesh> mm;
		mm.instantiate();
		mm->set_transform_format(MultiMesh::TRANSFORM_3D);
		mm->set_use_custom_data(true);
		mm->set_mesh(rockMesh);
		mm->set_instance_count((int32_t)list.size());

		PackedFloat32Array buf;
		buf.resize((int64_t)list.size() * 16);
		float *dst = buf.ptrw();
		Vector3 bmin(1e9f, 1e9f, 1e9f);
		Vector3 bmax(-1e9f, -1e9f, -1e9f);
		for (size_t i = 0; i < list.size(); ++i)
		{
			packInst(dst + i * 16, list[i].xf, list[i].custom);
			bmin = bmin.min(list[i].xf.origin - Vector3(10.0f, 4.0f, 10.0f));
			bmax = bmax.max(list[i].xf.origin + Vector3(10.0f, 12.0f, 10.0f));
		}
		mm->set_buffer(buf);
		mm->set_custom_aabb(AABB(bmin, bmax - bmin));

		MultiMeshInstance3D *mmi = memnew(MultiMeshInstance3D);
		mmi->set_name(String("RockTile_") + String::num_int64(rockTileIdx++));
		mmi->set_multimesh(mm);
		// Shadow-casting 3D ground clutter rocks cast crisp real directional shadows across snowfields!
		mmi->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_ON);
		mmi->set_visibility_range_end(720.0f);
		mmi->set_visibility_range_end_margin(180.0f);
		mmi->set_visibility_range_fade_mode(GeometryInstance3D::VISIBILITY_RANGE_FADE_SELF);
		m_foliageRoot->add_child(mmi);
		m_rockTiles.push_back(mmi);
	}
	m_foliageTuftCount = totalTufts;
	m_rockCount = totalRocks;
	m_foliageBuilt = true;
	syncFoliageShroud();
}

void EnhancedGraphicsHost::syncFoliageShroud()
{
	if (m_grassMaterial.is_null() && m_rockMaterial.is_null())
	{
		return;
	}
	Node3D *terrainRoot = Object::cast_to<Node3D>(ObjectDB::get_instance(m_terrainRootId));
	MeshInstance3D *firstChunk = findFirstTerrainChunk(terrainRoot);
	if (!firstChunk)
	{
		return;
	}
	Ref<ShaderMaterial> tmat = firstChunk->get_mesh()->surface_get_material(0);
	if (tmat.is_null())
	{
		return;
	}
	auto copyShroud = [&](const Ref<ShaderMaterial> &dst) {
		if (dst.is_null()) return;
		dst->set_shader_parameter("shroud_enabled", tmat->get_shader_parameter("shroud_enabled"));
		dst->set_shader_parameter("shroud_tex", tmat->get_shader_parameter("shroud_tex"));
		dst->set_shader_parameter("shroud_origin", tmat->get_shader_parameter("shroud_origin"));
		dst->set_shader_parameter("shroud_extent", tmat->get_shader_parameter("shroud_extent"));
		dst->set_shader_parameter("shroud_color", tmat->get_shader_parameter("shroud_color"));
	};
	copyShroud(m_grassMaterial);
	copyShroud(m_rockMaterial);
	if (m_grassMaterial.is_valid())
	{
		Variant amb = tmat->get_shader_parameter("ambient_color");
		if (amb.get_type() == Variant::VECTOR3)
		{
			m_grassMaterial->set_shader_parameter("ambient_tint", amb);
		}
	}
}

void EnhancedGraphicsHost::update_frame(double delta)
{
	if (!m_enabled)
	{
		return;
	}
	++m_frameCounter;
	const double dt = std::clamp(delta, 0.0, 0.1);
	m_clock += dt;

	// Ensure any instancers or terrain chunks created after initial activation also receive Enhanced PBR shaders.
	if (!m_shadersSwapped)
	{
		applyEnhancedShaders(true);
	}
	else if ((m_frameCounter & 63u) == 1u)
	{
		if (GameWorld *gw = Object::cast_to<GameWorld>(ObjectDB::get_instance(m_sceneRootId)))
		{
			if (W3DInstancer *dyn = gw->dynamic_instancer()) dyn->set_enhanced_pbr(true);
			if (W3DInstancer *st = gw->static_instancer()) st->set_enhanced_pbr(true);
		}
	}

	Camera3D *cam = Object::cast_to<Camera3D>(ObjectDB::get_instance(m_cameraId));
	if (cam && m_postEffect.is_valid() && m_frameCounter == 1u)
	{
		m_postEffect->attachToCamera(cam);
	}
	const Vector3 camPos = cam ? cam->get_global_position() : Vector3();
	const Vector3 focus = computeCameraGroundFocus();

	if (!m_foliageBuilt)
	{
		if (Node3D *terrain = Object::cast_to<Node3D>(ObjectDB::get_instance(m_terrainRootId)))
		{
			rebuild_foliage(terrain);
		}
	}
	if (m_foliageRoot)
	{
		const bool wantVis = m_detail > 0.2f;
		if (m_foliageRoot->is_visible() != wantVis)
		{
			m_foliageRoot->set_visible(wantVis);
		}
	}
	if ((m_frameCounter & 31u) == 1u)
	{
		syncFoliageShroud();
	}

	updateLights(dt, camPos, focus);
	updateTrails(dt, focus);
}

Dictionary EnhancedGraphicsHost::get_stats() const
{
	Dictionary d;
	d["enabled"] = m_enabled;
	d["detail"] = m_detail;
	d["active_lights"] = m_activeLightCount;
	d["shadow_lights"] = m_shadowLightCount;
	d["foliage_tufts"] = m_foliageTuftCount;
	d["foliage_tiles"] = (int64_t)m_foliageTiles.size();
	d["rock_clutter"] = m_rockCount;
	d["rock_tiles"] = (int64_t)m_rockTiles.size();
	d["swapped_terrain_shaders"] = (int64_t)m_swappedTerrainShaders.size();
	d["trail_stamps"] = m_stampsTotal;
	d["trail_actors"] = (int64_t)m_actors.size();
	d["detail_atlas_ms"] = m_detailAtlasMs;
	d["shader_swap_ms"] = m_shaderSwapMs;
	d["foliage_build_ms"] = m_foliageBuildMs;
	d["foliage_error"] = String(m_foliageError.c_str());
	d["post_effect_error"] = m_postEffect.is_valid() ? String(m_postEffect->problem().c_str()) : String();
	return d;
}

} // namespace godot
