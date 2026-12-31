// OpenBFME. GPL-3.0.
//
// Device layer for the FX stack: plays retail FXLists and particle systems (FXPlayback, no Godot) and draws the simulator's state with
// batched MultiMeshes. The simulation stays in C++ at a fixed 30 Hz (RW steps particles once per Display::draw under the 30 FPS limit);
// rendering runs at any rate and never feeds back into the simulation.
//
// Batching: DefaultDraw sprites are one MultiMesh per (texture, blend, ground-aligned, volume) with a vertex shader that builds the
// billboard in view space (RW PointGroup::Render, notes fx-draw.md 4.1); GPU particle systems (GpuDraw, 101 retail systems) are one
// MultiMesh per system with a port of gpuparticle.fxo's vs_2_0 (notes fx-draw-gpu.md 2.1); Streak / Lightning / Quad / Butterfly systems
// are one dynamic mesh per system. Blend states follow RW ShaderClass::Apply (fx-draw.md 3). Everything is unlit and unshadowed.

#pragma once

#include "GameClient/FXPlayback.h"
#include "GameClient/ParticleDraw.h"
#include "GodotDevice/GodotParticleObjects.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/aabb.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/plane.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include <atomic>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace godot
{

class RetailFileSystem;
class ShaderWarmup;

class FXPlayer : public Node3D
{
	GDCLASS(FXPlayer, Node3D)

public:
	FXPlayer();
	~FXPlayer() override;

	// Loads the retail FX INI data from the mounted archives. { ok, errors, particle_systems, fx_lists }
	Dictionary setup(const Ref<RetailFileSystem> &fs);
	// C++ only: loads the retail FX INI data with the #define macro table captured before TheFXParticleSystemManager (SubsystemLoadReport::macrosBeforeFX).
	Dictionary setupWithMacros(const Ref<RetailFileSystem> &fs, const INIMacroTable &macrosBeforeFX);
	PackedStringArray list_particle_systems() const;
	PackedStringArray list_fx_lists() const;

	// Positions are Godot world space (x, up, -south): the simulation keeps SAGE space (x east, y north, z up) and maps (x, z, -y).
	int64_t play_particle_system(const String &name, const Vector3 &position);
	bool play_fx_list(const String &name, const Vector3 &position, bool as_object);
	// Test and mod hook: loads FXParticleSystem / FXList blocks from INI text (as a file named `name`) into the running stores; returns the errors.
	Array define_ini(const String &name, const String &text);
	// W3D model emitter (e_fire_sm, e_smoke_sm, ...): { ok, error }
	Dictionary play_w3d_emitter(const String &name, const Vector3 &position);
	void clear();
	// lane SDK-1b: forgets every decoded texture and the particles' models (asset packs were switched on or off: GameWorld::set_asset_packs_used)
	void clearTextureCache();
	// lane PERF-1 r2: decode the particle textures of every particle system template ahead of their first use (definition order), until `budget_ms`
	// has passed (<= 0: all); returns how many are left. A texture's first use takes the decoded one (its miss reported then): what is drawn and
	// reported does not change, only when the decoding happens (the load instead of the battle's first volley)
	int64_t preload_textures(double budget_ms);
	// GodotShaderWarmup.h: the shader of every particle system template, the scorches and the decals, added to `out`
	void warm_shaders(ShaderWarmup &out);
	void seed(int64_t seed);

	// Advances the simulation by `delta` seconds of client time (fixed 30 Hz steps, at most max_steps per call) and refreshes the
	// batches. paused simulation still redraws.
	void advance(double delta);
	void step_once();
	void rebuild();
	// lane GPUPERF-3: an additional presentation camera's six world-space planes (the caster PiP; empty removes it): what it sees is built too
	bool set_extra_pose_frustum(const TypedArray<Plane> &planes);
	// lane GPUPERF-3: the culling of systems out of view before they are built (default on; off: every system is built, as before)
	void set_frustum_culling(bool enabled) { m_frustumCulling = enabled; m_buildDirty = true; }
	bool get_frustum_culling() const { return m_frustumCulling; }
	// lane FEAT-BLDFX-1: rebuilds the terrain decal meshes (scorches, RW 0x5E0045 / DONOR BFME2 0x67EA3; DynamicDecal, RW 0x5E05AB / DONOR BFME2 0x10C785) from the playback's client
	// effect state. Called by step_once; a viewer that plays a list without stepping calls it itself.
	void updateClientEffects();
	void updateLightPulseUniforms(); // lane FEAT-BLDFX-1: the active pulses as the object shaders' four dynamic lights
	const ScorchBuffer &scorches() const;
	int64_t decalCount() const; // int64_t: godot-cpp has no size_t binding on macOS (unsigned long)
	int64_t scorchCount() const { return (int64_t)scorches().entries().size(); }
	void set_paused(bool paused) { m_paused = paused; }
	// lane FX-3 round 2: soft particles (fade by the depth distance to the opaque scene; presentation beyond retail). false: retail's exact look
	void set_soft_particles(bool enabled);
	void set_heat_effects(bool enabled)
	{
		using Heat = FXParticleSystem::ParticleDrawBuilder::Heat;
		const auto selected = enabled ? Heat::Enabled : Heat::Disabled;
		if (m_heat == selected) return;
		m_heat = selected;
		m_buildDirty = true;
	}
	bool get_soft_particles() const { return m_soft; }
	bool is_paused() const { return m_paused; }
	void set_max_particles(int64_t count);
	// lane OPTS-2: the static detail level's particle limits (GameLODManager's state: GlobalData + 0xAC8 MaxParticleCount, the manager's + 0x17A0
	// MinParticlePriority and + 0x17A4 MinParticleSkipPriority, which ParticleSystem::createParticle reads, RW 0x5FA2CE)
	void set_particle_lod(int64_t max_count, int64_t min_priority, int64_t min_skip_priority);

	// { frame, systems, particles, batches, sprites, gpu_instances, mesh_vertices, step_us, build_us, upload_us, missing_textures }
	Dictionary get_stats() const;
	PackedStringArray get_unverified() const;
	// Engine calls the FXLists made that no lane implements yet: [{ kind, detail, frame }]
	Array get_events() const;
	int64_t get_frame() const { return m_playback ? (int64_t)m_playback->clientFrame() : 0; }
	// lane RENDER-4 (diagnostic, client only): with the summary on, every rebuild records one entry per draw batch of the builder: { template, kind
	// (sprites / gpu / mesh), shader, texture, deferred, count, centre (SAGE x, y, z), mean_size, max_size, mean_color (r, g, b, a of the vertex colours),
	// max_alpha }. Off by default (no cost); the FX reports and the ep03 smoke investigation read it.
	void set_batch_summary(bool enabled) { m_summaryEnabled = enabled; if (!enabled) m_summary.clear(); }
	Array get_batch_summary() const { return m_summary; }
	// lane FX-2 (C++ only): the playback the live game's LiveFX drives; null before setup() succeeded
	FXPlayback *playback() const { return m_playback.get(); }
	// PORT-330 (S-190): the FXList blocks' parse-time name checks, answered from the game's object world's tables before setup()
	// Port fix: the playback a previous setup made parsed with the old services and keeps them on its FXList store; it takes the new ones (or
	// null when the world that owned them went) too, so neither holds a pointer into a destroyed world
	void setParseServices(FXListParseServices *services)
	{
		m_fxParseServices = services;
		if (m_playback)
		{
			m_playback->setParseServices(services);
		}
	}
	// lane WEATHER-1 (C++ only): a particle texture through this player's cache (the snow manager's TextureAsset::Get is the particle texture loader,
	// BFME2 0x00132D89); a name that does not resolve is the 1x1 white and is reported in get_stats().missing_textures
	Ref<Texture2D> particleTexture(const std::string &name) { return loadTexture(name); }

protected:
	static void _bind_methods();
	void _notification(int what);

private:
	Dictionary setupFrom(const Ref<RetailFileSystem> &fs, const INIMacroTable *macrosBeforeFX); // null: FXPlayback's own GameData macros
	struct Batch
	{
		MeshInstance3D *meshNode = nullptr;
		MultiMeshInstance3D *multiNode = nullptr;
		Ref<MultiMesh> multi;
		Ref<ArrayMesh> mesh;
		Ref<ShaderMaterial> material;
		int kind = 0;
		std::string key;
		// lane PERF-1: what the slot last handed to the rendering server, so an unchanged frame (no particle step, the same camera) re-sends nothing: the
		// instance buffer, the GPU batch's parameters and texture, the mesh batch's texture, the draw order
		PackedFloat32Array lastBuffer;
		bool haveGpuParams = false;
		FXParticleSystem::GpuDrawParams lastGpuParams;
		Ref<Texture2D> lastTexture;
		bool haveOrder = false;
		FXParticleSystem::BatchOrder lastOrder{ 0, 0.0f };
		// lane GPUPERF-3: a mesh batch's last geometry (its ArrayMesh is kept while the next build gives the same) and the node box last set
		std::vector<FXParticleSystem::MeshVertex> lastVertices;
		std::vector<std::uint32_t> lastIndices;
		bool haveAabb = false;
		AABB lastAabb;
	};
	Ref<Texture2D> loadTexture(const std::string &name);
	// lane PERF-1 r2: a particle texture read and decoded (the 1x1 white for a name that does not resolve, `missing` = the report line), not cached
	Ref<Texture2D> decodeTexture(const std::string &name, std::string &missing);
	struct Preloaded
	{
		Ref<Texture2D> texture;
		std::string missing; ///< reported when the texture is first used, as an unpreloaded load reports it
	};
	std::map<std::string, Preloaded> m_preloaded;
	std::vector<std::string> m_preloadQueue;
	size_t m_preloadNext = 0;
	bool m_preloadQueued = false;
	bool m_summaryEnabled = false; ///< lane RENDER-4
	Array m_summary;
	// A standalone player may never receive a detail setting. Preserve
	// the S-194 diagnostic until a caller explicitly enables or disables it.
	FXParticleSystem::ParticleDrawBuilder::Heat m_heat = FXParticleSystem::ParticleDrawBuilder::Heat::Unsupported;
	bool m_soft = true; ///< lane FX-3 round 2 (set from the project setting in the constructor)
	Ref<Shader> shaderFor(const std::string &key, const std::string &code);
	Ref<Shader> heatShader();
	Ref<Shader> spriteShaderFor(int shader, bool ground);
	Ref<Shader> gpuShaderFor(int shader);
	Ref<Shader> meshShaderFor(int shader);
	Ref<Shader> decalShaderFor(bool additive); // the scorches' too (alpha)
	Batch &batchSlot(size_t index, const std::string &key, int kind);
	void upload(const std::vector<FXParticleSystem::DrawBatch> &batches);
	void summarize(const std::vector<FXParticleSystem::DrawBatch> &batches); // lane RENDER-4
	static void applyOrder(Batch &b, const FXParticleSystem::BatchOrder &order);
	// lane PERF-1: hands `buf` to the slot's MultiMesh unless it is bit for bit the buffer the slot already shows
	static void setBufferIfChanged(Batch &b, const PackedFloat32Array &buf);

	Ref<RetailFileSystem> m_fs;
	// PORT-330 (S-190): the game's TheAudio / TheEva parse-time answers for the FXList blocks; owned by the game world (GodotGameWorld) and
	// installed on the playback before the FX files load. Null: the FXList store keeps the names unvalidated and reports them (S-190)
	FXListParseServices *m_fxParseServices = nullptr;
	std::unique_ptr<FXPlayback> m_playback;
	std::unique_ptr<W3DClientRandom> m_renderRandom;
	std::unique_ptr<FXParticleSystem::ParticleDrawBuilder> m_builder;
	// lane FEAT-BLDFX-1: the terrain decal renderer (a Node3D with one scorch mesh and one mesh per dynamic decal texture / shader)
	struct DecalKey
	{
		std::string name;
		int shader = 0;
		bool operator<(const DecalKey &o) const { return name != o.name ? name < o.name : shader < o.shader; }
	};
	Node3D *m_decalRoot = nullptr;
	MeshInstance3D *m_scorchNode = nullptr;
	Ref<ArrayMesh> m_scorchMesh;
	Ref<ShaderMaterial> m_scorchMaterial;
	std::uint64_t m_scorchVersion = 0;
	std::map<DecalKey, MeshInstance3D *> m_decalNodes;
	Ref<Shader> m_decalShaders[2]; // alpha, additive
	bool m_hadDecals = false;
	std::map<std::string, Ref<Texture2D>> m_textures;
	std::map<std::string, Ref<Shader>> m_shaders;
	std::vector<Batch> m_batches;
	ParticleObjects m_objects; ///< the DRAWABLE systems' models
	std::vector<std::string> m_missing;
	std::vector<std::string> m_emitterStops;
	bool m_sortedBatchSeen = false;
	Ref<ArrayMesh> m_quad;
	Ref<ArrayMesh> m_gpuQuad;
	double m_accumulator = 0.0;
	bool m_paused = false;
	double m_stepUs = 0.0, m_buildUs = 0.0, m_uploadUs = 0.0;
	// lane GPUPERF-3: the view the batches were built for (the cameras' planes) and the playback's state then: advance() rebuilds only when either
	// changed or a particle step ran; set by anything that changes what is drawn outside a step (play, clear, the soft particles, the textures)
	std::vector<Plane> cullPlanes() const;
	uint64_t playbackSignature() const;
	static void setNodeAabb(Batch &b, GeometryInstance3D *node, const AABB &box);
	std::vector<Plane> m_extraFrustum;
	std::vector<Plane> m_builtPlanes;
	Transform3D m_builtCamera;
	uint64_t m_builtSignature = 0;
	std::atomic<uint64_t> m_playGen{ 0 }; // lane GPUPERF-3: a play call between steps changed the systems (the logic thread may add them)
	bool m_built = false;
	bool m_buildDirty = true;
	bool m_frustumCulling = true;
	int64_t m_rebuildsSkipped = 0;
	size_t m_culledBatches = 0;
	size_t m_sprites = 0, m_gpu = 0, m_vertices = 0, m_batchCount = 0;
};

} // namespace godot
