## Godot shadow maps as a presentation substitute for SAGE volume shadows (S-3304).
## The scene's existing main object light supplies coverage; the shaders retain their retail lighting.
extends RefCounted

static func configure(sun: DirectionalLight3D, lighting: Dictionary, lod: int = 3) -> void:
	var enabled := lod >= 2
	if lighting.has("direction"):
		var direction: Vector3 = lighting.direction
		enabled = enabled and direction.is_finite() and direction.length_squared() > 0.00000001
	sun.shadow_enabled = enabled
	if enabled:
		# RotWK's shadow map is MapSize² (ShadowMap INI block, retail 1024, RW 0x47B69E), at least 2048² at ShadowLOD
		# UltraHigh (RW 0x47B2B5). PARALLEL_4_SPLITS gives each split a quarter of the atlas, so the edge is twice that.
		# Medium keeps High's size: retail draws no shadow map there.
		RenderingServer.directional_shadow_atlas_set_size(4096 if lod >= 4 else 2048, false)
	sun.directional_shadow_mode = DirectionalLight3D.SHADOW_PARALLEL_4_SPLITS
	sun.directional_shadow_blend_splits = true
	# Keep shadow span strictly below retail camera.far (1800) so TacticalCamera::fogShift() zoom-out
	# and terrain-height far-plane changes never resize the 4 cascades and break texel snapping.
	sun.directional_shadow_max_distance = 1750.0
	sun.directional_shadow_fade_start = 0.875
	sun.directional_shadow_pancake_size = 0.0
	sun.shadow_bias = 0.05
	sun.shadow_normal_bias = 0.5
	var packed := int(lighting.shadow_color) # GlobalLighting's ShadowColor (the engine's lighting report)
	RenderingServer.global_shader_parameter_set("w3d_shadow", Vector4(
		float((packed >> 16) & 255) / 255.0,
		float((packed >> 8) & 255) / 255.0,
		float(packed & 255) / 255.0, 1.0 if enabled else 0.0))
	ClassDB.class_call_static("W3DInstancer", "set_shadow_maps_enabled", enabled)
	# Expand pose culling by 800 SAGE units around the frustum while shadow maps are active (covers a 200-unit structure at a 15-degree
	# sun while still culling distant armies and props across the rest of the map).
	ClassDB.class_call_static("W3DInstancer", "set_shadow_pose_margin", 800.0 if enabled else -1.0)
	# The way the light travels: with it the instancers draw (and pose) only the casters whose shadow can fall on something in the picture. Without a
	# direction every caster of the map is drawn into the shadow map.
	ClassDB.class_call_static("W3DInstancer", "set_shadow_light_direction", lighting.direction if enabled and lighting.has("direction") else Vector3.ZERO)
	# lane MAPCAST-1: RotWK's own shadow map (ShadowLOD High / UltraHigh) draws every visible object, so the models that throw no volume shadow
	# (SHADOW_DECAL infantry, cavalry, trees; SHADOW_NONE) cast into the map too; at Medium only the volume casters' substitute is drawn
	ClassDB.class_call_static("W3DInstancer", "set_retail_shadow_mapping", enabled and lod >= 3)
	# lane BLOBSHADOW-1: retail's UseShadowDecals / UseShadowVolumes (ShadowLOD Low and Medium draw the SHADOW_DECAL blobs, Medium the volumes)
	ClassDB.class_call_static("GameWorld", "set_shadow_decals", lod == 1 or lod == 2, lod == 2)

static func disable() -> void:
	RenderingServer.directional_shadow_atlas_set_size(4096, false) # Godot's default, so a later scene does not inherit ours
	RenderingServer.global_shader_parameter_set("w3d_shadow", Vector4(1.0, 1.0, 1.0, 0.0))
	ClassDB.class_call_static("W3DInstancer", "set_shadow_maps_enabled", false)
	ClassDB.class_call_static("W3DInstancer", "set_shadow_pose_margin", -1.0)
	ClassDB.class_call_static("W3DInstancer", "set_shadow_light_direction", Vector3.ZERO)
	ClassDB.class_call_static("W3DInstancer", "set_retail_shadow_mapping", false)
	ClassDB.class_call_static("GameWorld", "set_shadow_decals", false, false)
