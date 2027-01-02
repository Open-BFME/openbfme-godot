// OpenBFME. GPL-3.0.
//
// EnhancedGraphicsHost: strictly presentation-only C++ device controller for OpenBFME's
// Enhanced mode (zero simulation state mutation, zero simulation RNG consumption, zero
// Original-mode drift when disabled). Owns three data-driven subsystems:
//   1. Clustered Forward+ dynamic OmniLight3D pool (from FX light pulses, bright additive
//      particle systems, and emissive/additive W3D submeshes across all editions & mods).
//   2. Rolling camera-centered 1024x1024 RG8 world-space deformation & wear map
//      (gfx_trail_tex / gfx_trail_rect) for soldier footprints, hoofprints, siege tracks,
//      battle craters, and grass trampling.
//   3. Spatially-tiled GPU-instanced 3D wind-swaying & trample-reactive grass, shoreline
//      reeds, and winter snow tufts generated automatically from terrain chunks & atlas.

#pragma once

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/omni_light3d.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/texture2d_array.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/vector2.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace godot
{

class GameWorld;
class FXPlayer;
class W3DInstancer;
class EnhancedPostEffect;

class EnhancedGraphicsHost : public Node3D
{
	GDCLASS(EnhancedGraphicsHost, Node3D)

public:
	EnhancedGraphicsHost();
	~EnhancedGraphicsHost() override;

	void set_enabled(bool enabled);
	bool is_enabled() const { return m_enabled; }
	void set_detail(double detail);
	void set_night_factor(double factor);
	void set_snow_rate(double rate);

	// Bind scene references (any may be null; works for both live GameWorld and static map_viewer).
	void bind_scene(Node3D *scene_root, Node3D *terrain_root, Camera3D *camera);
	void rebuild_foliage(Node3D *terrain_root);
	void clear_foliage();
	void clear_trails();
	// Presentation / showcase / test helper: stamp a footprint, wheel rut, or crater directly into gfx_trail_tex.
	void stamp_trail(const Vector2 &sage_pos, double angle, double radius, double depth, double wear);
	void update_frame(double delta);
	Dictionary get_stats() const;

	void _exit_tree() override;

protected:
	static void _bind_methods();

private:
	static constexpr int kMaxPoolLights = 64;
	static constexpr int kHeroShadowLights = 2;
	static constexpr int kTrailRes = 512;
	static constexpr float kTrailSpan = 480.0f; // 0.94 SAGE units/texel -> 4x smaller buffer & PCIe upload, silky bilinear footprints

	struct LightCandidate
	{
		Vector3 pos;
		Color color;
		float radius = 95.0f;
		float energy = 1.5f;
		float score = 0.0f;
		bool flicker = false;
		bool highPriority = false;
	};

	struct LightSlot
	{
		bool visible = false;
		bool shadow = false;
		bool flicker = false;
		Vector3 pos;
		Color color;
		float range = 0.0f;
		float baseEnergy = 0.0f;
		float volFogEnergy = 0.0f;
	};

	struct ActorTrack
	{
		float lastX = 0.0f;
		float lastY = 0.0f;
		bool initialized = false;
		bool rightFoot = false;
		uint32_t stepCount = 0;
		uint64_t seenFrame = 0;
	};

	void ensureLightPool();
	void ensureDetailAtlas();
	void hideAllLights();
	void updateLights(double delta, const Vector3 &camPos, const Vector3 &focusGodot);
	void collectInstancers(Node *root, std::vector<W3DInstancer *> &out) const;
	void applyEnhancedShaders(bool enabled);

	void ensureTrailBuffer();
	void flushTrailTexture();
	void shiftTrailOrigin(float newOriginX, float newOriginY);
	void stampEllipse(float sageX, float sageY, float cosA, float sinA, float rx, float ry, float depth, float wear);
	void stampCrater(float sageX, float sageY, float radius);
	void decayTrails(uint8_t step);
	void updateTrails(double delta, const Vector3 &focusGodot);

	void syncFoliageShroud();
	Ref<ArrayMesh> buildGrassClumpMesh();
	Ref<ArrayMesh> buildRockMesh();
	Vector3 computeCameraGroundFocus() const;

	bool m_enabled = false;
	float m_detail = 1.0f;
	float m_nightFactor = 0.0f;
	float m_snowRate = 0.0f;
	double m_clock = 0.0;
	uint64_t m_frameCounter = 0;

	ObjectID m_sceneRootId;
	ObjectID m_terrainRootId;
	ObjectID m_cameraId;
	Ref<EnhancedPostEffect> m_postEffect;

	// Pillar 2: Clustered OmniLight3D pool
	Node3D *m_lightRoot = nullptr;
	std::vector<OmniLight3D *> m_lights;
	std::vector<LightSlot> m_lightSlots;
	std::vector<ObjectID> m_cachedInstancerIds;
	double m_lightAccum = 1.0;
	Vector3 m_lastLightCamPos;
	bool m_hasLightCamPos = false;
	int m_activeLightCount = 0;
	int m_shadowLightCount = 0;

	// Pillar 4: Rolling GPU footprint / track / crater clipmap
	PackedByteArray m_trailBytes;
	std::vector<uint8_t> m_trailShiftBuf;
	Ref<Image> m_trailImage;
	Ref<ImageTexture> m_trailTexture;
	bool m_trailGlobalBound = false;
	Ref<Texture2DArray> m_detailAtlas;
	bool m_detailAtlasBound = false;
	bool m_trailHasOrigin = false;
	bool m_trailDirty = false;
	float m_trailOriginX = 0.0f;
	float m_trailOriginY = 0.0f;
	double m_trailAccum = 1.0;
	double m_decayAccum = 0.0;
	uint64_t m_seenScorchVersion = 0;
	int m_stampsTotal = 0;
	std::unordered_map<uint32_t, ActorTrack> m_actors;

	// Pillar 5: Spatially-tiled GPU-instanced 3D grass / reeds / snow tufts + shadow-casting 3D ground clutter rocks
	Node3D *m_foliageRoot = nullptr;
	Ref<ArrayMesh> m_grassMesh;
	Ref<ShaderMaterial> m_grassMaterial;
	Ref<ArrayMesh> m_rockMesh;
	Ref<ShaderMaterial> m_rockMaterial;
	std::vector<MultiMeshInstance3D *> m_foliageTiles;
	std::vector<MultiMeshInstance3D *> m_rockTiles;
	int m_foliageTuftCount = 0;
	int m_rockCount = 0;
	bool m_foliageBuilt = false;
	std::string m_foliageError;
	double m_detailAtlasMs = 0.0;
	double m_shaderSwapMs = 0.0;
	double m_foliageBuildMs = 0.0;

	// Live shader swaps for terrain, roads, and standing water (restored verbatim when Enhanced turns off)
	struct SwappedShader
	{
		Ref<ShaderMaterial> mat;
		Ref<Shader> original;
	};
	std::vector<SwappedShader> m_swappedTerrainShaders;
	bool m_shadersSwapped = false;
};

} // namespace godot
