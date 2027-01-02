// OpenBFME. GPL-3.0.
//
// Device layer: draws retail W3D models, many instances of each, with GPU skinning and no Skeleton3D / scene node per unit
// (spec w3d-and-draw.md 5.2, 5.3).
//
//  * the C++ side owns the asset registry, the pose evaluation (HTreeClass::Anim_Pose, one HTreePose per instance) and the
//    clip state; Godot only receives a palette texture (3 RGBA32F texels per pivot) and, per HLOD sub object, one MultiMesh
//    whose instance buffer holds {transform, palette offset, opacity, rigid bone};
//  * hidden sub objects (pivot visibility, HIDDEN meshes, fade 0) are simply not written to their MultiMesh;
//  * animation is driven by clip name: "HIERARCHY.CLIP" or a bare clip name resolved through the model's hierarchy name
//    (BFME2 resolution, assetmgr.h).
//
// Scope limits (reported by get_model_report): no model condition states of its own (the draw module runtime,
// GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DScriptedModelDraw.h, chooses model and clips and hands a clip pair to
// set_instance_pose), no turrets / captured bones, no projected/decal shadows, no emitters. See GodotW3DMaterial.h for the shading divergences.

#pragma once
#include "Common/TextureSwap.h"

#include "GodotDevice/GodotW3DMaterial.h"

#include "GameEngineDevice/W3DDevice/GameClient/W3DGpuPoseData.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"
#include "Libraries/WWVegas/WW3D2/htree.h"
#include "Libraries/WWVegas/WW3D2/instancepack.h"
#include "Libraries/WWVegas/WW3D2/meshrender.h"
#include "Libraries/WWVegas/WW3D2/modellevels.h"
#include "GameEngineDevice/W3DDevice/GameClient/HouseColor.h"
#include "Libraries/WWVegas/WW3D2/w3dstops.h"
#include "Libraries/WWVegas/WW3D2/w3dsort.h"

#include <cstdint>

#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/texture2drd.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/plane.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/transform3d.hpp>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <limits>
#include <map>
#include <set>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>


namespace godot
{

class RetailFileSystem;

struct PaletteRdQueue;

class ShaderWarmup;
struct ShaderWarmupModel;

class W3DInstancer : public Node3D
{
	GDCLASS(W3DInstancer, Node3D)

public:
	W3DInstancer();
	~W3DInstancer() override;

	// Mounts nothing itself: takes the mounted archives of a RetailFileSystem. { ok, errors }
	Dictionary setup(const Ref<RetailFileSystem> &fs);

	// Warm one ordinary model mesh on the main thread. Start at zero and
	// pass the returned subobject index back until zero (ready) or -1 (error).
	int64_t prepare_model_mesh(const String &model_name, int64_t index);

	// Builds the model (meshes, materials, MultiMeshes). Returns the model id, or -1; the report says why either way.
	int64_t add_model(const String &model_name);
	Dictionary get_model_report(int64_t model) const;

	// clip: "HIERARCHY.CLIP" or a clip name of the model's hierarchy; empty = bind pose. Returns the instance id or -1.
	int64_t add_instance(int64_t model, const Transform3D &transform, const String &clip, double start_time, double speed);
	void set_instance_transform(int64_t instance, const Transform3D &transform);
	// Takes an instance out of the picture (it is no longer posed or written to any MultiMesh; its id is not reused). Idempotent; false for an
	// unknown id. (Added by lane LOGIC-1: live objects die.)
	bool remove_instance(int64_t instance);
	bool set_instance_clip(int64_t instance, const String &clip, double start_time, double speed);
	// Poses an instance exactly, from the draw module runtime (W3DScriptedModelDraw::frame): clip0 at frame0, blended with clip1 at
	// frame1 by `percentage` (0 = clip0, 1 = clip1; HTreeClass::Blend_Pose); an empty clip1 poses clip0 alone, an empty clip0 gives the
	// bind pose. The pose then stays until set_instance_clip or this is called again. Clip names are resolved as in set_instance_clip.
	// (Added by lane DRAW-1; the GDExtension is not built in the lane's environment, so this is unbuilt, unrun code.)
	bool set_instance_pose(int64_t instance, const String &clip0, double frame0, const String &clip1, double frame1, double percentage);
	// lane SMOOTH-1 (C++ only, not bound): set_instance_pose without the Godot String round trip, for GameWorld's per-frame posing; clip names are
	// resolved once per model (cached) and an unchanged pose is not evaluated again
	bool set_instance_pose_native(int64_t instance, const std::string &clip0, double frame0, const std::string &clip1, double frame1, double percentage);
	// lane PERF-3: the same with a key per clip that stands for its name (the caller's resolved animation: equal keys, equal names; null: no key), so a
	// drawable posed with the same clips frame after frame is matched without comparing the names
	bool set_instance_pose_keyed(int64_t instance, const std::string &clip0, const void *key0, double frame0, const std::string &clip1, const void *key1, double frame1,
		double percentage);
	// lane COMBAT-4 (C++ only): bones turned about their own Y axis after the pose (W3D Control_Bone with Rotate_Y, what W3DTruckDraw does to its tires, RW 0x4CBFFB);
	// a bone the hierarchy lacks is skipped. An unchanged list is not evaluated again
	bool set_instance_bone_spins_native(int64_t instance, const std::vector<std::string> &bones, const std::vector<float> &angles);
	// lane PERF-HD (C++ only): retail's horde pose sharing (W3DHordeModelDrawManager::ProcessGroup / PartOfSameGroup, openbfme2): instances of one model playing
	// one clip whose frames lie within `maxFrameDelta` of the group's first (the draw's LodOptions MaxAnimFrameDelta) are posed once, with the group's first
	// instance's pose. A negative delta never shares. Only with pose culling (set_pose_culling): the bone queries still answer the instance's own pose
	void set_instance_pose_share(int64_t instance, float maxFrameDelta);
	void set_pose_sharing(bool enabled) { PoseSharing = enabled; }
	// lane PERF-CLIENT (C++ only): whether set_instance_pose_keyed with these clips would change only the instance itself (its clip memo answers both keys,
	// its palette block is already in the animated pool): then the call may run on several threads at once, each for its own instances, as may
	// set_instance_transform / _opacity / _fogged / _cast_shadow / _pose_share. Nothing else may run on this instancer meanwhile.
	bool pose_request_is_local(int64_t instance, const std::string &clip0, const void *key0, const std::string &clip1, const void *key1) const;
	// Hides sub objects of ONE instance by name (case-insensitive; the names the draw module runtime reports in W3DDrawFrame::hiddenSubObjects,
	// i.e. what the retail BeginScript bodies hide): a hidden sub object is not written to its MultiMesh for that instance. An empty list shows
	// everything again. Unknown names are an error (returns false, recorded). (Added by lane MAPOBJ-1.)
	bool set_instance_hidden_subobjects(int64_t instance, const PackedStringArray &names);
	int64_t get_instance_count() const { return (int64_t)Instances.size(); }
	// Stop S-119 (lane MAPOBJ-1): team colours. After setup() and BEFORE the first add_model, enable them and every classic surface whose stage
	// 0 texture has a housecolor.ini texture gets the HouseColor shader permutation (W3DShaderKey::HouseColor: the texture recoloured with the instance's
	// colour, combined after the light as retail does, S-022); the per-surface S-022 reports are replaced by one S-119 report
	// per mesh. set_instance_house_color then tints one instance (alpha < 0.5: none).
	void set_house_colors_enabled(bool enabled);
	bool get_house_colors_enabled() const { return HouseColorEnabled; }
	void set_instance_house_color(int64_t instance, const Color &color);
	// lane BUILD-5 r3: every instance of this instancer is a translucent drawable (the placement ghost): set after setup() and BEFORE the first add_model, its
	// opaque surfaces blend at the instance opacity (W3DShaderKey::AlphaOverride, ZH's translucent pass)
	void set_alpha_override(bool enabled);
	// GodotShaderWarmup.h: the shader of every surface the models have, in each form a match draws it in, added to `out`. Reads the model files only: no
	// texture is loaded and no model is built. A model that does not load is skipped here; add_model reports it when it is used
	void warm_shaders(const std::vector<ShaderWarmupModel> &models, ShaderWarmup &out);
	// the same for the models this instancer has built already (the map's client-only layer: whatever a match shows of it is placed by the load)
	void warm_built_shaders(ShaderWarmup &out);
	std::vector<std::shared_ptr<const Ref<Shader>>> shader_owners() const { return Materials ? Materials->Shader_Owners() : std::vector<std::shared_ptr<const Ref<Shader>>>(); }
	// lane CAH-2 (stop S-1408): a model whose house colour textures are recoloured for a colour set (RotWK's house colour options, HouseColor.h: kind
	// 1 .. 3 and up to three ARGB colours; a Create-a-Hero is kind 3 with its record's three colours) texel by texel BEFORE filtering (RW 0x531C77), as
	// retail builds the render object "#<model>#<options>" with its own recoloured textures (RW 0x54BDE0). Its instances take no team colour.
	int64_t add_model_colored(const String &model_name, int64_t kind, const PackedInt64Array &colors);
	// stop S-5015 (C++ only): the next add_model / add_model_colored builds the model with a ModelConditionState's `Texture = A B` swaps (a building's SNOW
	// state: KBHall.tga -> KBHall_snow.tga): its meshes are built again, under a name that carries Texture_Swap_Suffix, with every texture A loaded as B.
	// The add clears them.
	void Set_Build_Texture_Swaps(const std::vector<TextureSwap> &swaps) { PendingSwaps = swaps; }
	// lane SELWALL-1 (C++ only): the next add_model / add_model_colored builds a wall top or bridge model (KINDOF_WALK_ON_TOP_OF_WALL): its meshes are built
	// again under a name with "#sel", their opaque surfaces draw the selection decals (W3DShaderKey::SelectionDecals: the merge decals and, lane HERORING-1,
	// the alpha decals). The add clears it
	void Set_Build_Selection_Decals(bool on) { PendingSelectionDecals = on; }
	// C++ only: the next add_model builds a W3DTreeDraw tree or shrub with Vegetation.fx lighting (W3DShaderKey::Vegetation); the model is cached under its
	// own name ("#veg"). The add clears it
	void Set_Build_Vegetation(bool on) { PendingVegetation = on; }
	// Every model added after setup lies under the local player's shroud (W3DShaderKey::ObjectShroud); before the first add_model. The shroud itself:
	// W3DShroud's texels (r: the red nibble, a: the alpha nibble) over the SAGE rectangle (x, y, width, height); a width of 0 draws the models without it
	void set_object_shroud_texels(const Ref<Texture2D> &texels, const Vector4 &rect);
	void Set_Object_Shroud(bool on)
	{
		if (Materials)
		{
			Materials->Set_Object_Shroud(on);
		}
	}
	// C++ only: the next add_model builds a buff's glow model with W3DBuffBuffer's draw states (W3D_Apply_Buff_Pass; W3D_BUFF_PASS_*), its meshes under
	// their own names ("#buff1" / "#buff2"). The add clears it
	void Set_Build_Buff_Pass(int pass) { PendingBuffPass = pass; }
	// C++ only: every model of this instancer is a DRAWABLE particle's render object (W3DShaderKey::ParticleMaterial); after setup() and before the first
	// add_model. set_instance_particle_material then replaces one material value of an instance (W3D_Pack_Particle_Material; 0: as authored)
	void Set_Particle_Materials(bool on)
	{
		if (Materials)
		{
			Materials->Set_Particle_Material(on);
		}
	}
	void set_instance_particle_material(int64_t instance, float packed);
	// C++ only: whether a model, or a clip by its full name ("HIERARCHY.CLIP"), is in the archives; no error is recorded
	bool has_model(const std::string &name);
	bool has_clip(const std::string &clip);
	// C++ only: the next add_model / add_model_colored builds a W3DFloorDraw floor with the floor buffer's state (W3D_Apply_Floor_State); the model is cached
	// under its own name ("#floor"). The add clears it
	void Set_Build_Floor(bool on) { PendingFloor = on; }
	// "#tex&a=b&c=d" (lower case, in the state's order): the part of a model's cache name that its texture swaps make; empty without swaps
	static std::string Texture_Swap_Suffix(const std::vector<TextureSwap> &swaps);
	// RENDER-1 (stop S-390): the instance is lit by the map's infantry light set (KINDOF_INFANTRY drawables) instead of the objects set;
	// the buffer stores the palette base as -(base + 1) for it.
	void set_instance_infantry_light(int64_t instance, bool infantry);
	// lane GLOW-1 (stop S-5231): the model's draws are also drawn by the glow pass's camera (GodotGlowEffect.h kGlowLayer), as retail's glow-flagged render objects
	// are in pass mode 3 (RW 0x46FE84): every instance of this model glows, so the caller keys glowing and plain draws of one W3D model apart. With
	// emissive_only (GlowEmissive, RW 0xDD1E18) a mesh glows only when its first vertex material's emissive is above 0.01 (MeshClass::Render).
	void set_model_glow(int64_t model, bool emissive_only);
	// lane VISUAL-2: the tree's vegetation sway type (0 none, 1 .. 10: W3DVegetationSway, RW 0x4EC93A), written to INSTANCE_CUSTOM.w as bone + 1024 * type
	void set_instance_sway(int64_t instance, int type);
	// lane VISUAL-2: the instance is lit by the fogged light (a last-seen object in the fog: lights and ambient times w3d_fogged_frac), INSTANCE_CUSTOM.w += 16384
	void set_instance_fogged(int64_t instance, bool fogged);
	// lane INGAMEBG-1: false for an instance of a scene without fog (the Apt View3D's own scene, RW 0x5424E0: SceneClass's FogEnabled false): the map's
	// hardware fog (S-1651) is not applied to it (INSTANCE_CUSTOM.w += W3D_NO_SCENE_FOG_BIT)
	void set_instance_scene_fog(int64_t instance, bool fog);
	// lane OCCLUDE-1: the instance's behind-building role (GameClient/RTS3DSceneOcclusion.h): an occluder marks the stencil where it is in front, an
	// occludee (colour slot 1 .. 31 of the global w3d_occl_colors) is drawn in its colour where a mark covers it. The model's opaque surfaces get the
	// occlusion passes (W3DShaderKey::OcclusionPass) chained the first time one of its instances asks for them. INSTANCE_CUSTOM.w carries the bits
	void set_instance_occlusion(int64_t instance, bool occluder, int slot);
	// lane OCCLUDE-1: the instance's bounding sphere (the pose culling's, S-1730) lies outside one of `frustum`'s planes (outward normals, Camera3D::get_frustum);
	// false for an empty frustum or an unknown instance
	bool instance_outside(int64_t instance, const std::vector<Plane> &frustum);
	// the same with this node's global transform given: it only reads, so several threads may ask at once
	bool instance_outside(int64_t instance, const std::vector<Plane> &frustum, const Transform3D &nodeXf) const;
	// the occlusion pass materials made so far (for tests): { marks, colours }
	Dictionary get_occlusion_pass_counts() const;
	// Presentation only. Shadow-only batches share the posed mesh and palette, but contain only eligible instances.
	void set_instance_cast_shadow(int64_t instance, bool enabled);
	// lane MAPCAST-1: 0 none, 1 casts whenever shadow maps are drawn (the volume shadows' substitute, ShadowLOD Medium and up), 2 casts only while
	// retail's own shadow map is on (ShadowLOD High / UltraHigh, set_retail_shadow_mapping): RotWK's map draws every visible object (ObjectShadow.h)
	void set_instance_shadow_caster(int64_t instance, int kind);
	// Set before adding models. UI / standalone model viewers default to no shadow reception.
	void set_shadow_receiving(bool enabled) { ShadowReceiving = enabled; }
	// Presentation-only Enhanced mode: live-swap opaque W3D surfaces between retail D3D9 and native Forward+ PBR shaders.
	void set_enhanced_pbr(bool enabled);
	bool get_enhanced_pbr() const { return EnhancedPbrEnabled; }
	// Engine-wide, set with the w3d_shadow global (object_shadows.gd): while no shadow map is drawn, casters are pose-culled like any instance.
	static void set_shadow_maps_enabled(bool enabled) { ShadowMapsEnabled = enabled; }
	// Engine-wide world-space frustum expansion (SAGE units) for pose-culling shadow casters while ShadowMapsEnabled is true.
	// Negative or non-finite values keep every off-screen shadow caster posed unconditionally (the default, -1.0).
	static void set_shadow_pose_margin(double margin)
	{
		if (std::isfinite(margin) && margin >= 0.0 && margin <= (double)std::numeric_limits<float>::max())
		{
			ShadowPoseMargin = (margin == 0.0) ? 0.0f : (float)margin;
		}
		else
		{
			ShadowPoseMargin = -1.0f;
		}
	}
	static double get_shadow_pose_margin() { return (double)ShadowPoseMargin; }
	// Engine-wide: the way the light of the shadow map travels (world space). With it an instancer that culls its draws also leaves out the casters whose
	// shadow cannot fall on anything a camera sees, and poses only the others (instancepack.h, W3D_Shadow_Reaches). A zero or non-finite direction (the
	// default) keeps every caster of the map in the shadow batches and the pose margin above.
	static void set_shadow_light_direction(const Vector3 &direction)
	{
		const real_t length = direction.length();
		ShadowLightValid = direction.is_finite() && length > 1.0e-6f;
		ShadowLightDirection = ShadowLightValid ? direction / length : Vector3();
	}
	// the lowest world height anything that shows a shadow stands on; shadows end there. Unknown (the default): they never end
	void set_lowest_shadow_receiver(double height) { LowestShadowReceiver = std::isfinite(height) ? (float)height : -std::numeric_limits<float>::infinity(); }
	// lane MAPCAST-1: retail's shadow mapping (GlobalData + 0x62, ShadowLOD High / UltraHigh): the kind-2 casters join the shadow batches. A change makes
	// every instancer pack its shadow batches again on its next frame (an instancer without automatic updates too)
	static void set_retail_shadow_mapping(bool enabled)
	{
		if (RetailShadowMapping != enabled)
		{
			RetailShadowMapping = enabled;
			++ShadowMappingEpoch;
		}
	}
	static bool get_retail_shadow_mapping() { return RetailShadowMapping; }
	// lane PROJ-2: the drawable's opacity (RW Drawable +0xB0, the fade of DrawableFade): multiplies every pivot's fade of the instance; 0 draws nothing
	void set_instance_opacity(int64_t instance, double opacity);
	// lane TINT-1: the drawable's tint (GameClient/TintEnvelope.h), added to every light and the ambient of the instance; black: none
	void set_instance_tint(int64_t instance, const Vector3 &tint);
	Vector3 get_instance_tint(int64_t instance) const;
	// A scene that needs no per-frame work (every instance static) turns the automatic update off and calls update_now() itself after
	// changes. Default on. (Added by lane MAPOBJ-1.)
	void set_auto_update(bool enabled);
	bool get_auto_update() const { return AutoUpdate; }
	// Owned offscreen View3D scenes can skip presentation work while their animation clock keeps normal process-delta semantics.
	void set_presentation_updates(bool enabled) { PresentationUpdates = enabled; }

	// { ok, name, frames, frame_rate, seconds, pivots } for a clip of a model
	Dictionary get_clip_info(int64_t model, const String &clip);

	// Animation clock. set_global_time pins it (deterministic screenshots); the clock runs only while playing.
	void set_global_time(double seconds) { GlobalTime = seconds; note_pose_dirty(); }
	double get_global_time() const { return GlobalTime; }
	void set_playing(bool playing) { Playing = playing; }
	bool is_playing() const { return Playing; }
	void set_time_scale(double scale) { TimeScale = scale; }
	void set_worker_threads(int count);
	int get_worker_threads() const { return Workers; }
	// Presentation only (issue #622 / UBER Phase U2): evaluate eligible skeletal animation poses on the GPU via a
	// RenderingDevice compute shader writing directly into w3d_palette. Automatically falls back to CPU on headless /
	// Compatibility or for clips/instances using dynamic visibility/fade, step keys, bone spins, or sorted draws.
	void set_gpu_skinning(bool enabled);
	bool get_gpu_skinning() const { return GpuSkinning; }
	// lane PERF-3 (presentation only): instances whose bounds lie outside the current camera's frustum are not posed; their pose stays pending and is
	// evaluated in the first update that sees them (and by the bone queries below). Godot draws a MultiMesh whole, so a culled instance is drawn with its
	// last pose, off screen. Off by default; additional views must supply their frustum or leave culling disabled.
	void reserve_live_palette(); // C++ only: reserve the live world before adding its first instances
	void set_pose_culling(bool enabled) { PoseCulling = enabled; }
	// An additional presentation camera's six world-space planes; empty removes it. Poses visible in either camera stay current.
	bool set_extra_pose_frustum(const TypedArray<Plane> &planes);
	// lane GPUPERF-2 (presentation only): draw culling. The instances whose bounds (the pose culling's sphere, S-1730) lie outside the viewport camera's
	// frustum and the extra one (set_extra_pose_frustum: the caster PiP) are left out of their MultiMeshes, and each MultiMesh's AABB is the union of
	// the drawn instances' spheres, so Godot culls a batch that has nothing in view (and no longer walks every slot to make the box). The draw lists are
	// compacted again at frame_pre_draw (after every process, the PiP camera's included) when the cameras or the drawn sets changed; the order of the
	// instances drawn is the order written (back to front for sorted items). Off by default; GameWorld turns it on for the live and the static objects.
	void set_draw_culling(bool enabled);
	bool get_draw_culling() const { return DrawCulling; }
	// The models (lower case) that may be drawn with their lighter versions (modellevels.h, stop S-7777): the ones of horde members. Set before add_model;
	// empty by default. add_model then builds the M and L files too, when they hold the same parts and come from the same supplier as the full model.
	// While draw culling is on, an instance is drawn with the version whose triangles fit its size on the screen, and its shadow with the version that
	// fits the shadow map.
	void Set_Level_Models(std::set<std::string> models) { LevelModels = std::move(models); }
	void set_level_models(const PackedStringArray &models);
	// lane PERF-3 (tests): the palette texels of one instance as the last update wrote them (3 RGBA texels per pivot), empty for an unknown instance
	PackedFloat32Array get_instance_palette(int64_t instance) const;
	bool get_pose_culling() const { return PoseCulling; }

	// Evaluates everything now (also done by _process).
	void update_now();
	// Only the texture mappers: recomputes every time-variant mapper's matrix at the animation clock and sets it on its material. The
	// instance poses and buffers are not touched, so a scene whose poses are static (batched once) still has moving textures. (Added
	// by lane MAPOBJ-1.)
	void update_mappers();
	// One entry per time-variant mapper binding: { source (mesh name), stage, r0, r1 } with the matrix rows read back from the material.
	Array get_mapper_state() const;

	// World position of a pivot of an instance in W3D model space (current pose), for tests.
	Vector3 get_bone_position(int64_t instance, int bone) const;
	// lane UI-2 (C++ only): the posed transform of a pivot in W3D model space as of the last update (call update_now() after posing); the camera bone
	// of an Apt View3D viewer. False for an unknown instance or pivot.
	bool get_bone_transform_native(int64_t instance, int bone, ::Matrix3D &out) const;
	// lane VIEW3DFADE-1 (C++ only): the largest fade (pivot fade times the drawable's opacity) of the instance's visible draw items in the current pose:
	// 0 when no sub object is drawn. An Apt View3D viewer whose model is below 1/64 everywhere skips its two renders (AptView3DViewers::pose)
	float get_instance_max_fade_native(int64_t instance) const;
	// lane SPELL-4 (C++ only, tests): where the instance stands; the identity for an unknown id
	Transform3D get_instance_transform_native(int64_t instance) const;
	// lane UI-2 (C++ only): a pivot of a model's hierarchy by name (case-insensitive); -1 when absent
	int get_bone_index_native(int64_t model, const std::string &name) const;
	// Presentation-only Enhanced mode: emissive / additive light centroids discovered automatically
	// from W3D submeshes & textures (zero hardcoded template names, 100% mod-compatible).
	struct WorldEmissiveLight
	{
		Vector3 worldPos;
		Color color;
		float radius = 95.0f;
		float energy = 1.6f;
		bool flicker = false;
	};
	void collect_emissive_lights(const Vector3 &camPos, float maxDist, std::vector<WorldEmissiveLight> &out) const;

	// { instances, models, draw_items, multimeshes, palette_texels, shaders, textures, pose_ms, upload_ms, mapper_ms, visible_instances }
	Dictionary get_stats() const;
	// get_stats' times of the last update alone: get_stats counts every draw item, too much to ask each frame
	double pose_ms() const { return PoseMs; }
	double upload_ms() const { return UploadMs; }
	double mapper_ms() const { return MapperMs; }
	PackedStringArray get_errors() const;
	// Every stop the render path took at run time, one line each, in first-use order ("[S-0xx] ..."). A stop is reported when a model
	// or clip that triggers it is created, never silently; docs/STOPS.md registers the ids.
	PackedStringArray get_warnings() const;

	// Camera for depth sorting of blended draw items. Without it the viewport's current Camera3D is used; with
	// neither, sorted draw items keep their insertion order and a warning says so. `transform` is the camera's global transform.
	void set_sort_camera(const Transform3D &transform);
	// Instance ids of draw item `draw` of `model` in the order the last update wrote them (for tests): back to front for sorted items.
	PackedInt32Array get_draw_order(int64_t model, int64_t draw) const;

	// Shader coverage probe: scans every .w3d of the mounted archives, derives the shader permutation of every draw surface and
	// draws one probe mesh per distinct permutation (placeholder textures) starting at `origin`, 40 units apart, so a windowed run
	// compiles every generated shader. { files, meshes, surfaces, permutations, build_failures }
	Dictionary probe_shaders(const Vector3 &origin);

	void _ready() override;
	void _process(double delta) override;
	void _notification(int what); // lane RENDER-3: installs the gamma-space transparent pass (S-831)

protected:
	static void _bind_methods();

private:
	struct MeshGpu
	{
		std::shared_ptr<const MeshRenderData> Data;
		Ref<ArrayMesh> Mesh;
		std::vector<Ref<ShaderMaterial>> Materials;
		std::vector<W3DMapperBinding> Mappers;
		size_t MapperBegin = 0;          // where they are in the instancer's own list (W3DInstancer::Mappers)
		std::vector<std::string> Notes;
		std::vector<std::string> Errors;
		std::vector<W3DStopHit> Stops;   // S-020..S-027 raised by this mesh and its surfaces (w3dstops.h)
		bool UsesFx = false;
		std::set<int> SortPriorities;    // render priorities of the sorted blended surfaces
		bool HasSorted = false;          // a surface with MeshDrawSurface::Sorted that blends: instances need back to front order
		bool HasOpaque = false;
		Ref<ArrayMesh> FadeMesh;         // lazy, shared by all fading copies of this mesh
		std::vector<W3DShaderKey> Keys;  // lane OCCLUDE-1: the surfaces' keys, in Materials' order
		std::vector<Ref<ShaderMaterial>> MarkPasses, ColorPasses; // lane OCCLUDE-1: by surface; null where none (yet, or a blended surface)
		bool HasMark = false, HasColor = false;
		struct EmissiveLightHint
		{
			Vector3 localPos; // Godot model space (x, z, -y)
			Color color;
			float radius = 95.0f;
			float energy = 1.6f;
			bool flicker = false;
		};
		std::vector<EmissiveLightHint> EmissiveHints;
	};
	// One lighter version's mesh of a draw item, with the instances drawn with it this frame. Node and MM are made at its first use
	struct LevelBatch
	{
		std::shared_ptr<MeshGpu> Mesh;
		MultiMeshInstance3D *Node = nullptr;
		Ref<MultiMesh> MM;
		PackedFloat32Array Buffer;
	};
	struct DrawItem
	{
		const RenderSubObject *Sub = nullptr;
		int SubIndex = 0;                // index of Sub in the prototype's SubObjects
		std::shared_ptr<MeshGpu> Mesh;
		MultiMeshInstance3D *Node = nullptr;
		Ref<MultiMesh> MM;
		PackedFloat32Array Buffer;
		LevelBatch Lighter[W3D_MODEL_LEVELS - 1]; // by level - 1; empty for a blended mesh, which must stay one sorted batch
		std::shared_ptr<MeshGpu> ShadowMesh;      // the version the shadow maps draw; null: Mesh
		Ref<MultiMesh> ShadowMM;
		PackedFloat32Array ShadowBuffer;
		int Allocated = 0;
		std::vector<int> Order;          // instance ids as written by the last write_buffers
		W3DSortBatch Batch;              // SMOOTH-1: the depths of the last write (sorted items), kept for the S-029 check of frames that skip this model
		bool HasBatch = false;
		bool PoseDirty = false;         // pivot visibility/fade changed, or sorted animated depth may have changed
		// One sortable item per visible translucent copy. Reuse these on subsequent frames.
		std::vector<MultiMeshInstance3D *> FadeNodes;
		int Fading = 0;
		std::vector<std::uint8_t> Packed; // the buffers each instance of Order went into when they were last packed (PackBucket bits)
		int Drawn = 0;                  // the instances of Order that some camera sees (the solid versions and the fading copies)
		int DrawnSolid[W3D_MODEL_LEVELS] = { -1, -1, -1 }; // the MultiMeshes' visible instance counts as last set, by version (-1: not set yet)
		int DrawnShadow = -1;
		bool ShadowCulled = false;      // the shadow batch was packed for a shadow light: it follows the camera
		bool Rigid = false;             // the mesh is rigid (INSTANCE_CUSTOM.w carries the pivot)
		uint64_t PackedEpoch = 0;       // lane GPUPERF-2: the InView computation the buffer was packed with (0: none)
		bool ShadowBoxValid = false;    // ShadowMM already has its culled custom_aabb for the current DrawCulling state
		std::vector<std::uint32_t> SortBoneChain; // #622: root-to-bone ancestor chain for sorted-draw depth without full CPU pose
		bool SortBoneChainValid = false;
	};
	struct Model
	{
		std::string Name;
		const RenderObjPrototype *Proto = nullptr;
		std::vector<DrawItem> Draws;
		std::vector<int> InstanceIds;    // the LIVE instances in creation order (SMOOTH-1: a removed instance leaves the list)
		Dictionary Report;
		// lane SMOOTH-1: per-frame work only where something changed
		std::unordered_map<std::string, const HAnimClass *> Clips; // clip name as asked -> resolved clip (resolve_clip once per name)
		// instance records / palette bases / membership changed: all this model's draw buffers are rewritten (lane PERF-CLIENT: atomic, the per-instance
		// setters may run on several threads; see pose_request_is_local)
		std::atomic<bool> BuffersDirty{ true };
		std::atomic<bool> PoseEvaluated{ false }; // this update evaluated a pose: the baseline would consume every live instance's cached Pose
		bool HasSorted = false;          // a camera/node change was also a whole-model rewrite trigger in the baseline
		std::vector<int> QueriedPoseIds; // deduplicated poses evaluated by bone queries, retained until a baseline model rewrite trigger
		int SortedItems = 0;
		float CullRadius = -1.0f;        // lane PERF-3: cull_radius, computed on first use
		ModelLevels Levels;              // the versions it can be drawn with; empty: the full model only
	};
	struct Instance
	{
		int Model = 0;
		Transform3D Xf;
		const HAnimClass *Anim = nullptr;
		bool Explicit = false;                // posed by set_instance_pose: Anim at Frame0, blended with Anim1 at Frame1 by Percentage
		const HAnimClass *Anim1 = nullptr;
		float Frame0 = 0.0f;
		float Frame1 = 0.0f;
		float Percentage = 0.0f;
		double Start = 0.0;
		double Speed = 1.0;
		int PaletteOffset = 0; // first texel
		HTreePose Pose;
		// Visibility/fade consumed by each unsorted DrawItem's last rewrite, independent of Pose (which a culled bone query can change).
		// Evaluating a pose compares with this state; only write_buffers refreshes it, before membership filtering.
		std::vector<std::pair<std::uint8_t, float>> DrawPoseState;
		float HcPacked = 0.0f;                // W3D_Pack_House_Color or W3D_Pack_Particle_Material, or 0 (INSTANCE_CUSTOM.z)
		bool InfantryLight = false;           // set_instance_infantry_light (INSTANCE_CUSTOM.x < 0)
		int Sway = 0;                         // lane VISUAL-2: set_instance_sway (INSTANCE_CUSTOM.w += 1024 * Sway)
		bool Fogged = false;                  // lane VISUAL-2: set_instance_fogged (INSTANCE_CUSTOM.w += 16384)
		bool NoSceneFog = false;              // lane INGAMEBG-1: set_instance_scene_fog(false) (INSTANCE_CUSTOM.w += W3D_NO_SCENE_FOG_BIT)
		bool Occluder = false;                // lane OCCLUDE-1: set_instance_occlusion (INSTANCE_CUSTOM.w += W3D_OCCLUSION_OCCLUDER_BIT)
		int OcclusionSlot = 0;                // lane OCCLUDE-1: (INSTANCE_CUSTOM.w += slot << W3D_OCCLUSION_SLOT_SHIFT)
		bool CastShadow = false;
		bool CastShadowMapped = false;        // lane MAPCAST-1: casts only while RetailShadowMapping (set_instance_shadow_caster kind 2)
		std::vector<std::uint8_t> HiddenSubs; // by sub object index; empty = none hidden (set_instance_hidden_subobjects)
		bool Removed = false;                 // remove_instance: skipped by the pose and buffer passes
		float Opacity = 1.0f;                 // set_instance_opacity (lane PROJ-2)
		Vector3 Tint;                         // lane TINT-1: set_instance_tint
		int TintSlot = 0;                     // lane TINT-1: its texel in the palette's first row (INSTANCE_CUSTOM.y += 2 * TintSlot), 0 = none
		bool PoseStale = true;                // SMOOTH-1: the pose inputs changed since the last evaluation (clip-driven instances follow GlobalTime)
		bool GpuPosed = false;                // #622: latest pose matrices live in GPU PaletteRD rather than CPU PaletteImage
		bool CpuPoseValid = false;            // #622: CPU Pose.Transform holds the latest evaluated pose (false after GPU evaluation until queried)
		bool HasLastGpuJob = false;           // #622: LastGpuJob holds the most recent GPU compute dispatch for this instance
		std::uint64_t GpuDispatchedEpoch = 0u;
		W3DGpuPoseJob LastGpuJob;
		const HAnimClass *LastGpuAnim0 = nullptr;
		const HAnimClass *LastGpuAnim1 = nullptr;
		const W3DGpuClipEntry *LastGpuVisClip0 = nullptr;
		const W3DGpuClipEntry *LastGpuVisClip1 = nullptr;
		float LastGpuVisPct = -1.0f;
		bool QueryPosePending = false;        // deduplicates bone-query evaluations until a baseline model consumption trigger
		float ShareDelta = -1.0f;             // lane PERF-HD: set_instance_pose_share (< 0: never shares)
		int ShareLeader = -1;                 // lane PERF-HD: the instance whose pose and palette block this one is drawn with this frame (-1: its own)
		int DrawnOffset = -1;                 // lane PERF-HD: the palette offset its records were last written with (write_buffers)
		bool Inexact = false;                 // SMOOTH-1: the last evaluation used an arm whose summation order is not retail's (S-028)
		bool InexactCounted = false;          // it is in InexactPoseInstances
		int PaletteSize = 0;                  // SMOOTH-1: texels of the palette block (pivots * W3D_PALETTE_TEXELS_PER_PIVOT); 0 = none yet
		bool PaletteAnimated = false;         // the block lives in the animated pool (moved there when a clip, pose, or bone spin starts)
		// lane PERF-3: the clip names of the last set_instance_pose_native and what they resolved to (a drawable asks for the same clips frame after frame)
		std::string MemoClip[2];
		const HAnimClass *MemoAnim[2] = { nullptr, nullptr };
		const void *MemoKey[2] = { nullptr, nullptr };
		std::vector<std::pair<int, float>> BoneSpins; // lane COMBAT-4: (pivot, angle about its Y) applied after the pose (set_instance_bone_spins_native)
	};
	// lane PERF-3: the radius around an instance's origin, in model units, that holds every vertex of the model in any pose (pose culling)
	float cull_radius(Model &m) const;
	void ensure_pose(int64_t instance) const; // the bone queries: a pose that culling left pending is evaluated now

	void warn_stop(const W3DStopHit &hit); // lane PERF-HD: once per stop id
	void warn(const std::string &message);
	void ensure_occlusion_passes(MeshGpu &gpu, bool mark, bool color); // lane OCCLUDE-1
	const HAnimClass *resolve_clip(const Model &m, const std::string &name); // nullptr (and an error recorded) when the clip is not registered
	std::shared_ptr<MeshGpu> build_mesh(const MeshModelClass &mesh, std::vector<std::string> &errors);
	int64_t build_model(const String &model_name); // add_model without the pending texture swaps' set-up
	void rebuild_layout();
	void evaluate_pose(Instance &inst) const;
	void evaluate_animation_pose(Instance &inst) const; ///< the animation part of evaluate_pose (lane COMBAT-4 adds the bone spins after it)
	float resolve_clip_frame(const Instance &inst) const;
	// `unbaked` given: nothing is baked, so several threads may call it, each for its own instances; *unbaked is set when the hierarchy or a clip is missing
	bool try_prepare_gpu_pose(Instance &inst, const Model &m, W3DGpuPoseJob &outJob, bool *unbaked = nullptr);
	void sync_gpu_pose_bank();
	void write_palette(const Instance &inst);
	void write_buffers();
	// lane GPUPERF-2: draw culling. cull_frustum gathers the camera planes (false without a camera: nothing is culled); compute_in_view marks every live
	// instance whose sphere meets them, and every one whose shadow can (ShadowView)
	bool cull_frustum(std::vector<Plane> &planes, Transform3D &nodeXf) const;
	void compute_in_view(const std::vector<Plane> &planes, const Transform3D &nodeXf);
	// the viewport camera as the choice of a model's version needs it: how many pixels a unit covers at a depth along Forward
	struct LevelCamera
	{
		Vector3 Origin, Forward;
		double PixelsPerUnit = 0.0; // at depth 1, or at any depth for an orthogonal camera
		bool Orthogonal = false;
		bool operator==(const LevelCamera &o) const
		{
			return Origin == o.Origin && Forward == o.Forward && PixelsPerUnit == o.PixelsPerUnit && Orthogonal == o.Orthogonal;
		}
	};
	LevelCamera level_camera() const;
	// What the per-instance view tests of one pass read. The tests are pure functions of it and the instance, so they run on the client pool.
	struct ViewPass
	{
		std::vector<W3DCullPlane> Planes; // the main camera's six, then the PiP camera's six if there is one
		Transform3D NodeXf;
		float NodeScale = 1.0f;
		LevelCamera Camera;
		W3DShadowLight Light;
	};
	void begin_view_pass(ViewPass &pass, const std::vector<Plane> &planes, const Transform3D &nodeXf) const;
	W3DShadowLight shadow_light() const; // the engine-wide direction with this instancer's lowest receiver
	struct ViewSphere
	{
		float X = 0.0f, Y = 0.0f, Z = 0.0f, Radius = 0.0f, Scale = 1.0f;
	};
	ViewSphere view_sphere(const ViewPass &pass, const Instance &inst) const; // world space; the model's CullRadius is known (add_instance)
	std::uint8_t view_level(const ViewPass &pass, const Instance &inst, const ViewSphere &sphere) const; // the InView value
	bool shadow_reaches(const ViewPass &pass, const ViewSphere &sphere, float slack) const;
	void note_view_pass(const std::vector<Plane> &planes, const Transform3D &nodeXf, const ViewPass &pass); // InView and ShadowView hold this pass
	const std::vector<int> &live_instances(); // every live instance, model by model
	void note_inexact(Instance &inst) const;  // S-028: keeps InexactPoseInstances the number of live instances with Inexact
	static std::string material_difference(const MeshGpu &full, const MeshGpu &lighter);
	void build_levels(Model &m, Dictionary &report, PackedStringArray &notes, std::vector<W3DStopHit> &stops);
	std::vector<std::string> level_names(const std::string &name) const; // the M and L files that may stand in for `name`; empty for a model without
	LevelBatch &level_batch(DrawItem &d, int level); // d.Lighter[level - 1], its node made and its capacity the draw item's
	void ensure_fade_mesh(MeshGpu &gpu);
	// The buffers of a draw item, as the buckets of W3DInstancePacker: a solid instance goes into its version's, a fading one gets a copy of its own, a
	// caster also goes into the shadow batch. PACK_MEMBER is the draw's Order: hidden sub objects, invisible pivots and zero fades are not in it.
	enum PackBucket
	{
		PACK_FADE = W3D_MODEL_LEVELS,
		PACK_SHADOW,
		PACK_MEMBER,
		PACK_BUCKETS
	};
	struct PackDraw
	{
		Model *Owner = nullptr;
		DrawItem *Draw = nullptr;
		bool Members = false;     // the items are the model's instances and Order is written from them; else they are Order's, which is current
		bool NoteOffsets = false; // the first such draw of its model also notes the instances' DrawnOffset
		bool Color = true, Shadow = true; // the batches to write
		float *Out[W3D_MODEL_LEVELS] = {};
		float *ShadowOut = nullptr;
	};
	std::uint8_t pack_mask(const DrawItem &d, int id, const Instance &inst, float fade) const;
	void pack_instance(const DrawItem &d, const Instance &inst, float *out) const; // the 16 floats of its MultiMesh slot
	void add_pack(Model &m, DrawItem &d, bool members, bool noteOffsets, bool shadow);
	void classify_packs();
	void write_packs();                              // the buffers on the client pool, then the MultiMeshes, their boxes and the fading copies here
	void show_fading(DrawItem &d, float radius);
	void set_drawn(const Ref<MultiMesh> &mm, int &drawn, int count);
	void cull_draws(); // frame_pre_draw
	const HAnimClass *resolve_clip_cached(Model &m, const std::string &name);
	void allocate_palette(Instance &inst);   // SMOOTH-1: a block of the palette for one instance (a free block of the size, else the end)
	void grow_palette(int texels);           // SMOOTH-1: a larger palette image / texture (capacity grows by half), the data kept
	void adopt_animated_palette(Instance &inst); // move a static block into the animated pool when the prop starts animating
	void note_palette_rows(int offset, int texels);
	void bind_palette_gpu();
	void upload_palette();
	void release_palette_rd();
	Ref<Texture2D> palette_sampler() const;
	void mark_model(int64_t instance);       // SMOOTH-1: the instance's model rewrites its buffers
	void run_parallel(size_t count, const std::function<void(size_t, size_t)> &fn);

	Ref<RetailFileSystem> FsRef;
	std::unique_ptr<W3DFileSource> Source;
	std::unique_ptr<WW3DAssetManager> Assets;
	std::unique_ptr<W3DMaterialFactory> Materials;
	bool AlphaOverride = false; // lane BUILD-5 r3
	// One asset manager owns the source meshes. Variant-specific materials,
	// palette bindings and draw passes stay in MeshCache.
	std::map<const MeshModelClass *, std::shared_ptr<const MeshRenderData>> ConvertedMeshes;
	int64_t MeshConversionHits = 0;
	std::map<std::string, std::shared_ptr<MeshGpu>> MeshCache;
	std::string BuildSuffix; // lane CAH-2: the colour set of the model being built (add_model_colored), part of the mesh cache key
	std::vector<TextureSwap> PendingSwaps; // stop S-5015: Set_Build_Texture_Swaps, taken by the next add_model
	bool PendingSelectionDecals = false; // lane SELWALL-1: Set_Build_Selection_Decals, taken by the next add_model
	bool PendingVegetation = false; // Set_Build_Vegetation, taken by the next add_model
	int PendingBuffPass = 0;        // Set_Build_Buff_Pass, taken by the next add_model
	bool PendingFloor = false; // Set_Build_Floor, taken by the next add_model
	std::vector<std::unique_ptr<Model>> Models;
	std::vector<Instance> Instances;
	bool ShadowReceiving = false;
	bool EnhancedPbrEnabled = false;
	static inline bool ShadowMapsEnabled = false;
	static inline float ShadowPoseMargin = -1.0f;   // < 0: keep every off-screen shadow caster posed unconditionally
	static inline bool RetailShadowMapping = false; // lane MAPCAST-1
	static inline int ShadowMappingEpoch = 0;       // lane MAPCAST-1: bumped by set_retail_shadow_mapping
	static inline bool ShadowLightValid = false;    // set_shadow_light_direction
	static inline Vector3 ShadowLightDirection;
	float LowestShadowReceiver = -std::numeric_limits<float>::infinity(); // set_lowest_shadow_receiver
	int SeenMappingEpoch = 0;                       // lane MAPCAST-1: the epoch this instancer's shadow batches were packed for
	bool casts_shadow(const Instance &inst) const { return inst.CastShadow || (inst.CastShadowMapped && RetailShadowMapping); }
	std::vector<Ref<ShaderMaterial>> AllMaterials;
	Ref<Texture2D> ObjectShroudTexels; // set_object_shroud_texels
	Vector4 ObjectShroudRect;
	size_t PaletteBoundCount = 0;                // the first AllMaterials that have PaletteBoundTo as their palette (rebuild_layout)
	Ref<Texture2D> PaletteBoundTo;
	int64_t PaletteMaterialBinds = 0;
	std::vector<W3DMapperBinding> Mappers;

	// palette (lane PERF-3: the poses are written into PaletteImage's own buffer, PaletteWrite during an update; no separate copy is kept)
	float *PaletteWrite = nullptr;
	int PaletteTexels = 0;
	int PaletteHeight = 0;
	Ref<ImageTexture> PaletteTexture;
	Ref<Texture2DRD> PaletteRD;              // Forward+/Mobile: the sampled texture, so a frame can copy only dirty rows
	// Owns the RenderingDevice palette and staging RIDs. Create, upload, copy, and free run on the render thread, in queue order.
	// The node does not free those RIDs, and PREDELETE does not queue a method on this (the queue outlives the node).
	PaletteRdQueue *PaletteQueue = nullptr;
	bool PaletteOnRd = false;
	Ref<Image> PaletteImage;
	bool LayoutDirty = true;
	std::atomic<bool> PoseDirty{ true }; // lane PERF-CLIENT: atomic (see pose_request_is_local); set through note_pose_dirty
	void note_pose_dirty()
	{
		if (!PoseDirty.load(std::memory_order_relaxed))
		{
			PoseDirty.store(true, std::memory_order_relaxed); // stored once: the setters on several threads then only read the line
		}
	}
	// lane SMOOTH-1: the palette is allocated per instance (removed instances' blocks are reused by size) instead of relaid out on every add
	int PaletteUsed = W3D_TINT_SLOTS;            // texels up to the high-water mark; lane TINT-1: the first row is the tints'
	std::atomic<bool> TintsDirty{ false };       // lane TINT-1: set_instance_tint (may run on several threads); the slots are given out in update_now
	void assign_tint_slots();
	std::map<int, std::vector<int>> PaletteFree; // static block size -> free offsets (a prop that starts animating returns its block here)
	std::map<int, std::vector<int>> PaletteAnimFree; // animated block size -> free offsets
	bool PaletteGrown = false;                   // the texture was recreated: set on every material, full upload
	bool PaletteFullUpload = true;               // the GPU texture is new or the partial copy path cannot be used
	bool PaletteChanged = true;                  // some instance's palette block changed: upload
	int PaletteDirtyRow0 = 0;
	int PaletteDirtyRow1 = -1;                   // inclusive; empty when row1 < row0
	int PaletteRowsUploaded = 0;
	std::vector<std::uint8_t> PaletteDirtyMap;   // lane PERF-HD: per palette row, changed since the last upload
	std::vector<std::uint8_t> PaletteUploadedMask; // #622: per palette row uploaded from CPU this frame (when !PaletteUploadFull)
	bool PaletteUploadFull = false;
	double PosedTime = -1.0;                     // GlobalTime of the last evaluation of clip-driven instances
	bool HaveLastCamera = false;
	Transform3D LastCamera;                      // the camera of the last write (sorted draw items are rewritten when it moves)
	Transform3D LastNodeXf;
	std::vector<size_t> StaleScratch;            // per-frame scratch, kept to avoid allocations
	std::vector<int> IdScratch;
	std::vector<float> DepthScratch;
	std::vector<W3DSortBatch> SortBatchScratch;
	std::vector<std::pair<StringName, StringName>> MapperNames; // SMOOTH-1: per stage, the w3d_m<stage>r0 / r1 uniform names
	std::uint32_t MapperSyncMs = 0xFFFFFFFFu;     // the mapper clock of the last update_mappers
	size_t MapperCount = 0;
	// Every moving texture's matrix is worked out at each clock (the mappers keep state), but a material is only given it while something drawn uses the
	// material: each set makes the renderer write the material's whole uniform block again, and nearly all of an army's moving textures are out of view
	std::vector<W3DTexMatrix> MapperMatrices;     // by Mappers' index
	std::vector<std::uint8_t> MapperDue;          // 1: the material does not have its matrix yet
	void send_mappers();                          // gives the drawn materials what is due to them
	void send_mapper(size_t index);
	int PoseEvaluations = 0, BufferWrites = 0;   // stats of the last update: instances posed, models rewritten
	bool GpuSkinning = true;                     // #622: GPU compute pose evaluation (active when PaletteOnRd && !GpuPoseFailed)
	bool GpuPoseFailed = false;                  // #622: render-thread compute setup failed; permanently falls back to CPU with warning
	W3DGpuPoseBank GpuBank;                      // #622: baked hierarchies & clips for GPU compute skinning
	std::uint64_t GpuBankUploadedVersion = 0u;   // #622: last GpuBank.version() enqueued to PaletteQueue
	std::size_t GpuUploadedPivots = 0u;          // #622: element count already synced to render-thread pivots SSBO
	std::size_t GpuUploadedClips = 0u;           // #622: element count already synced to render-thread clips SSBO
	std::size_t GpuUploadedSamples = 0u;         // #622: element count already synced to render-thread samples SSBO
	std::vector<size_t> CpuStaleScratch;         // #622: per-frame CPU-fallback pose indices
	std::vector<size_t> GpuStaleScratch;         // #622: per-frame GPU-evaluated pose indices
	std::vector<W3DGpuPoseJob> GpuJobsScratch;   // #622: packed 48B compute jobs for the current frame
	std::vector<W3DGpuPoseJob> JobScratch;       // by position in StaleScratch: what the parallel preparation made
	std::vector<std::uint8_t> CodeScratch;       // by item: what a parallel pass decided, applied in order on this thread
	std::vector<int> LiveIds;                    // live_instances
	std::vector<int> RetiredIds;                 // removed since the last update: their poses are freed by it
	bool LiveDirty = true;
	struct ShareKey // lane PERF-HD: a sharing candidate, with what the grouping compares
	{
		int Model = 0;
		const HAnimClass *Anim = nullptr;
		float Frame0 = 0.0f, ShareDelta = 0.0f;
		std::size_t Id = 0;
	};
	std::vector<ShareKey> LiveShareScratch, ShareScratch; // by position in LiveIds; the candidates of this frame
	W3DInstancePacker<PACK_BUCKETS> Packer;
	std::vector<PackDraw> Packs;                 // the packer's segments
	struct PackBounds
	{
		W3DBoundsUnion Level[W3D_MODEL_LEVELS], Shadow;
	};
	std::vector<PackBounds> PackBoxes;           // by the packer's parts
	std::uint64_t GpuUpdateEpoch = 0u;           // #622: monotonically increments each update_now() to deduplicate restore jobs
	int GpuPoseEvaluations = 0;                  // #622: instances posed on GPU in the last update

	double GlobalTime = 0.0;
	double TimeScale = 1.0;
	bool Playing = true;
	bool AutoUpdate = true;
	bool PresentationUpdates = true;
	bool HouseColorEnabled = false;

	// stats
	double PoseMs = 0.0, UploadMs = 0.0, MapperMs = 0.0;
	int VisibleInstances = 0;
	std::vector<std::string> Errors;
	std::vector<std::string> Warnings;          // see get_warnings
	std::set<std::string> WarnedMessages;
	HouseColorTable HouseColors;                // data\ini\housecolor.ini, read in setup (S-022 reports which textures name a house texture)
	bool HouseColorsLoaded = false;
	mutable std::atomic<int> InexactPoseInstances{ 0 }; // live instances whose pose was evaluated with an arm whose summation order is not retail's (S-028)
	int InexactPoseTotal = 0;
	int BlendedFadeInstances = 0;
	int SortedDrawItems = 0;
	int InterleavedBatchPairs = 0;               // blended batch pairs whose depths interleave (S-029) in the last update
	bool SortCameraSet = false;
	Transform3D SortCamera;
	std::chrono::steady_clock::time_point Epoch;

	// worker threads (pose evaluation and buffer writing are independent per instance / per draw item); lane PERF-2: the slices run on the client job pool
	int Workers = 1;
	bool PoseCulling = false;                    // lane PERF-3: set_pose_culling
	std::vector<Plane> ExtraPoseFrustum;
	bool DrawCulling = false;                    // lane GPUPERF-2: set_draw_culling
	bool PreDrawConnected = false;
	std::vector<std::uint8_t> InView;            // by instance id: 0 outside every camera's frustum, else 1 + the version to draw (valid while InViewValid)
	std::vector<std::uint8_t> ShadowView;        // by instance id: 1 when its shadow can fall on something a camera sees (always, without a shadow light)
	W3DShadowLight CullLight;                    // the light ShadowView was computed for
	std::set<std::string> LevelModels;           // Set_Level_Models
	LevelCamera CullCamera;                      // the camera InView's versions were chosen for
	bool InViewValid = false;
	std::vector<Plane> CullPlanes;               // the planes and node transform InView was computed for
	Transform3D CullNodeXf;
	uint64_t InViewEpoch = 0;                    // counts compute_in_view (a draw packed with an older one is checked again)
	int DrawCulled = 0;                          // instance slots left out of the draw lists by the last compaction
	int64_t ShadowBufferWrites = 0;              // cumulative ShadowMM->set_buffer calls across write_buffers and cull_draws
	double CullMs = 0.0;
	int PoseCulled = 0;                          // instances whose pose the last update left pending (outside the frustum)
	bool PoseSharing = true;                     // lane PERF-HD: set_pose_sharing
	int PoseShared = 0;                          // lane PERF-HD: instances drawn with another's pose in the last update
	std::vector<size_t> MemberScratch;           // lane PERF-HD: the instances drawn with another's pose this frame
	// lane PERF-HD: the instance whose pose (and palette block) `inst` is drawn with
	const Instance &pose_source(const Instance &inst) const { return inst.ShareLeader >= 0 ? Instances[(size_t)inst.ShareLeader] : inst; }
};

} // namespace godot
