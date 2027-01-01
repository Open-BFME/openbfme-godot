extends CanvasLayer
## Lane WOTR-2: the War of the Ring setup's map preview. Retail draws TheLivingWorld's 3D display in preview mode (RW 0x976877: + 0x44 = 1, the region
## colours from the setup, RW 0x975E04) inside AptMapPreview's "LivingWorld" gadget; the regions are picked on it (AptSkirmish::clickRegion: RW 0x845830's
## start position branch with RW 0x975C3A) and the region under the mouse fills the territory description (RW 0x976D64). Here LivingMap and the LMR_Fill
## region fills are drawn in a SubViewport of their own world, shown in the gadget's rectangle (presentation, S-1335): a region a slot holds is filled
## with that slot's LivingWorldColor, a free selectable region under the mouse with the next slot's (RW 0x975E04 with region + 0x160 == -1).

var game: Node
var lw: RefCounted           # LivingWorldGame (the static map data)
var data := {}
var built_campaign := ""
# Each slice finishes a whole mesh before yielding. The instancer's shared
# texture cache and the physics bodies stay on the main thread.
const PREVIEW_BUDGET_US := 6000
signal prepare_frame
var requested := false
var preparing := false
var map_failed := false
var map_ready := true
var regions: Array = []
var fills := {}              # region index -> MeshInstance3D (LMR_Fill: the pick bodies)
var region_fx: Node3D        # wotr_region_fx.gd
var shell_start_color := Color(0.95, 0.95, 0.95)
var vp: SubViewport
var view: TextureRect
var cam: Camera3D
var hover := -1
var last_state := {}
var pressed_button := -1


func init(game_node: Node) -> void:
	game = game_node
	set_process(false)
	layer = 1 # over the shell's movie (its map frame is an opaque panel), under every other overlay; the rectangle is the LivingWorld clip's
	name = "WotrSetupPreview"
	view = TextureRect.new()
	view.stretch_mode = TextureRect.STRETCH_SCALE
	view.expand_mode = TextureRect.EXPAND_IGNORE_SIZE # the gadget's size, never the texture's
	view.mouse_filter = Control.MOUSE_FILTER_STOP
	view.visible = false
	view.gui_input.connect(_on_view_input)
	view.mouse_exited.connect(func(): _set_hover(-1))
	add_child(view)


func prepare_setup() -> void:
	map_failed = false # Retry a failed map only on a new War of the Ring request.
	requested = true


func _process(_delta: float) -> void:
	# A battle can start while the preview is hidden and no longer ticked.
	if game._state != game.State.MENU:
		set_process(false)
		return
	prepare_frame.emit()


# Start once, even if Continue or a second scenario arrives mid-build. Only
# tick publishes a finished preview, after checking the current campaign.
func _prepare(campaign: String) -> void:
	preparing = true
	set_process(true)
	if vp == null and not await _prepare_map():
		map_failed = true
		requested = false
		if vp != null:
			vp.queue_free()
			vp = null
	elif not campaign.is_empty():
		await _build(campaign)
	preparing = false
	set_process(false)


## game.gd's frame: show the preview while the strategic setup's LivingWorld gadget is on screen
func tick() -> void:
	if map_failed or game._state != game.State.MENU:
		if view.visible:
			_set_preview_visible(false)
			_set_hover(-1)
		set_process(false)
		return
	var st: Dictionary = game._shell.strategic_setup({"kind": "state"})
	var shown := bool(st.get("found", false)) and bool(st.get("visible", false))
	if requested and not game._shell.shell_stack().has("Skirmish.apt"):
		requested = false
	if not shown and view.visible:
		_set_preview_visible(false)
		_set_hover(-1)
	if preparing:
		# Leaving during a slice pauses work until the next strategic visit.
		set_process(shown or requested)
		return
	if not shown:
		if requested and vp == null:
			_prepare("")
		return
	if region_fx == null or st.region_campaign != built_campaign:
		if view.visible:
			_set_preview_visible(false)
			_set_hover(-1)
		_prepare(str(st.region_campaign))
		return
	var r: Dictionary = st.rect
	# the gadget's rectangle is in the shell's stage coordinates; the overlay is in window pixels
	var lo: Vector2 = game._shell.stage_to_window(Vector2(r.x, r.y))
	var hi: Vector2 = game._shell.stage_to_window(Vector2(r.x + r.w, r.y + r.h))
	view.position = lo
	view.size = Vector2(maxf(1.0, hi.x - lo.x), maxf(1.0, hi.y - lo.y))
	var want := Vector2i(maxi(64, int(view.size.x)), maxi(64, int(view.size.y)))
	if vp.size != want:
		vp.size = want
		_frame_camera()
	if not view.visible:
		lw.apply_map_lighting() # LivingWorldMapInfo's lights as the W3D shaders' light set (a battle's map set its own)
	# Avoid showing an uninitialised viewport when the intro was skipped.
	if not map_ready:
		if vp.render_target_update_mode == SubViewport.UPDATE_DISABLED:
			vp.render_target_update_mode = SubViewport.UPDATE_ONCE
		return
	_set_preview_visible(true)
	region_fx.update_gamma()
	_apply_colors(st)
	last_state = st


func _set_preview_visible(shown: bool) -> void:
	view.visible = shown
	if not shown:
		pressed_button = -1 # a press before a covering dialog must not become a pick after it closes
	if vp != null:
		# Presentation only (both editions): hiding the TextureRect does not stop an
		# UPDATE_ALWAYS viewport. Keep its scene and animation clocks, but draw only
		# while the setup preview is shown; a later reveal resumes normal rendering.
		vp.render_target_update_mode = SubViewport.UPDATE_ALWAYS if shown else SubViewport.UPDATE_DISABLED


func _map_drawn() -> void:
	map_ready = true


func _prepare_map() -> bool:
	if lw == null:
		lw = ClassDB.instantiate("LivingWorldGame")
		data = lw.setup(game._world)
		if not data.get("ok", false):
			push_error("WotR preview: " + str(data.get("error", "")))
			lw = null
			return false
	await prepare_frame
	vp = SubViewport.new()
	vp.own_world_3d = false
	vp.world_3d = World3D.new() # the preview's own scene and physics space (the strategic map's world stays apart)
	vp.transparent_bg = false
	vp.render_target_update_mode = SubViewport.UPDATE_DISABLED # tick enables it when the preview is shown
	vp.size = Vector2i(512, 384)
	add_child(vp)
	var env := WorldEnvironment.new()
	env.environment = Environment.new()
	env.environment.background_mode = Environment.BG_COLOR
	env.environment.background_color = Color.BLACK
	env.environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	var amb: Color = data.map_info.get("ambient", Color(0.35, 0.35, 0.35))
	env.environment.ambient_light_color = amb # LivingWorldMapInfo's Ambient
	vp.add_child(env)
	var mi: Dictionary = data.map_info
	var instancer: Node3D = ClassDB.instantiate("W3DInstancer")
	vp.add_child(instancer)
	var setup: Dictionary = instancer.setup(game._fs)
	if not setup.ok:
		push_error("WotR preview: " + str(setup.errors))
		return false
	var index := 0
	var deadline := Time.get_ticks_usec() + PREVIEW_BUDGET_US
	while true:
		index = instancer.prepare_model_mesh(mi.map_object, index)
		if index <= 0:
			break
		if Time.get_ticks_usec() >= deadline:
			await prepare_frame
			deadline = Time.get_ticks_usec() + PREVIEW_BUDGET_US
	if index < 0:
		push_error("WotR preview: " + str(instancer.get_errors()))
		return false
	await prepare_frame
	var model: int = instancer.add_model(mi.map_object)
	if model < 0:
		return false # add_model reports the failed model.
	var rep: Dictionary = instancer.get_model_report(model)
	var inst: int = instancer.add_instance(model, Transform3D.IDENTITY)
	if inst < 0:
		push_error("WotR preview: " + str(instancer.get_errors()))
		return false
	var hidden := PackedStringArray()
	var cloud_border := str(mi.get("cloud_border_sub_object", "")).to_upper()
	var text_layer := str(mi.get("text_layer_sub_object", "")).to_upper()
	for so in rep.sub_objects:
		var sub := str(so.name).to_upper()
		# as the strategic map (wotr.gd _build_map, S-1335): the IMPASSABLE overlays and the border cloud are hidden; the preview also leaves out
		# TextLayerSubObject ("text plane": the names and the territory lines), which retail's setup preview does not show (the owner's RotWK 2.01
		# screenshot) [presentation; the preview mode's own rule was not read]
		if sub.contains("IMPASSABLE") or sub.ends_with(".PLANE03") or (not cloud_border.is_empty() and sub.get_slice(".", 1) == cloud_border) \
				or (not text_layer.is_empty() and sub.get_slice(".", 1) == text_layer):
			hidden.append(str(so.name))
	instancer.set_instance_hidden_subobjects(inst, hidden)
	cam = Camera3D.new()
	cam.fov = 45
	cam.near = 5.0
	cam.far = 40000.0
	vp.add_child(cam)
	cam.current = true
	_frame_camera()
	view.texture = vp.get_texture()
	lw.apply_map_lighting()
	map_ready = false
	vp.render_target_update_mode = SubViewport.UPDATE_ONCE
	RenderingServer.frame_post_draw.connect(_map_drawn, CONNECT_ONE_SHOT)
	return true


func _build(campaign_name: String) -> void:
	# Only the region overlays and hit shapes depend on the campaign.
	if region_fx != null:
		vp.remove_child(region_fx)
		region_fx.queue_free()
	fills.clear()
	map_bounds = AABB()
	regions = []
	for rc in data.region_campaigns:
		if rc.name == campaign_name:
			regions = rc.regions
	var fx: Dictionary = data.region_effects[0] if data.region_effects.size() > 0 else {}
	region_fx = preload("res://scripts/wotr_region_fx.gd").new()
	vp.add_child(region_fx)
	for kind in region_fx.MODELS:
		await prepare_frame
		region_fx.build(game._fs, regions, fx, [kind])
	shell_start_color = fx.get("shell_start_color", Color(0.95, 0.95, 0.95))
	await _bind_fills(region_fx.fill_meshes())
	_frame_camera()
	built_campaign = campaign_name
	applied_key = ""


var map_bounds := AABB()

func _frame_camera() -> void:
	# retail's setup preview looks straight down on the map and fills the frame with it (the owner's reference screenshot of RotWK 2.01): an orthographic
	# camera above the regions' centre, sized so 84% of the regions' width spans the gadget (as that screenshot) [presentation; retail's preview camera
	# was not read]
	if cam == null or data.is_empty():
		return
	var b := map_bounds
	if b.size == Vector3.ZERO:
		var mi: Dictionary = data.map_info
		b = AABB(Vector3(mi.center.x - mi.extent.x * 0.5, 0.0, -mi.center.y - mi.extent.y * 0.5), Vector3(mi.extent.x, 1.0, mi.extent.y))
	var center := b.get_center()
	var aspect := float(vp.size.x) / maxf(1.0, float(vp.size.y))
	cam.projection = Camera3D.PROJECTION_ORTHOGONAL
	cam.size = b.size.x * 0.84 / aspect # Camera3D.size is the vertical extent (keep_aspect height); retail's frame cuts the far west coast and the east
	cam.position = center + Vector3(0, 8000.0, 0)
	cam.look_at(center, Vector3(0, 0, -1))


## the region pick bodies on LMR_Fill's sub-objects (RegionObject: "the name of W3D object that has regions pick-boxes"); their bounds frame the camera
func _bind_fills(fill_meshes: Dictionary) -> void:
	fills = fill_meshes
	var first := true
	var deadline := Time.get_ticks_usec() + PREVIEW_BUDGET_US
	for i in fills.keys():
		if Time.get_ticks_usec() >= deadline:
			await prepare_frame
			deadline = Time.get_ticks_usec() + PREVIEW_BUDGET_US
		var mesh: MeshInstance3D = fills[i]
		var body := StaticBody3D.new()
		body.set_meta("region", i)
		var shape := CollisionShape3D.new()
		shape.shape = mesh.mesh.create_trimesh_shape()
		body.add_child(shape)
		mesh.add_child(body)
		var ab: AABB = mesh.global_transform * mesh.get_aabb()
		map_bounds = ab if first else map_bounds.merge(ab)
		first = false


func _color(ci: int) -> Color:
	var colors: Array = data.get("colors", [])
	if ci == -1:
		return Color.WHITE # a random colour: MultiplayerSettings' own definition (RW 0x78385B, + 0x84), white in every colour (RW 0x783136)
	if ci < 0 or ci >= colors.size():
		return Color(0.5, 0.5, 0.5) # no definition: RW 0x975E04's default
	var rgb: int = int(colors[ci].living_world)
	if rgb == 0:
		rgb = int(colors[ci].rgb)
	return Color8((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255)


## the regions a slot starts with: FilledOwnershipEffect in its colour, HomeRegionHighlight too for the home region (RW 0x9770CF, the colour from RW
## 0x975E04); the free regions under the mouse (RW 0x7EFFFD): the fill in the next slot's colour (region + 0x160 == -1: RW 0x975C3A's slot)
var applied_key := ""

func _apply_colors(st: Dictionary) -> void:
	var free_starts: Array = st.get("free_starts", [])
	var hover_regions: Array = st.get("hover_regions", [])
	var key := JSON.stringify([st.holders, free_starts, hover_regions, st.next_slot, st.next_color])
	if key == applied_key:
		return
	applied_key = key
	region_fx.clear_regions()
	var none := Color(0, 0, 0, 0)
	var held := {}
	for h in st.holders:
		held[int(h.region)] = true
		var c := _color(int(h.color))
		region_fx.set_region(int(h.region), c, c if h.home else none, none) # RegionSelectionEffect (LMR_Edge) has LoadInShell = No
	# issue #761: the start regions nobody holds yet are ringed in ShellStartPositionColor (RW 0x977292), the one under the mouse too
	for r in free_starts:
		region_fx.set_region(int(r), none, shell_start_color, none)
	if int(st.next_slot) >= 0:
		for r in hover_regions:
			if not held.has(int(r)):
				region_fx.set_region(int(r), _color(int(st.next_color)), shell_start_color if free_starts.has(r) else none, none)


func pick(local: Vector2) -> int:
	if cam == null:
		return -1
	var p := local * Vector2(vp.size) / view.size
	var from := cam.project_ray_origin(p)
	var to := from + cam.project_ray_normal(p) * 60000.0
	var hit := vp.find_world_3d().direct_space_state.intersect_ray(PhysicsRayQueryParameters3D.create(from, to))
	if hit.is_empty() or not hit.collider.has_meta("region"):
		return -1
	return int(hit.collider.get_meta("region"))


## the region the preview shows at a stage position (the scripted run's check of its own click), -1 none
func pick_stage(stage: Vector2) -> int:
	var w: Vector2 = game._shell.stage_to_window(stage)
	return pick(w - view.position)


func _set_hover(r: int) -> void:
	if r == hover:
		return
	hover = r
	game._shell.strategic_setup({"kind": "hover", "region": r})


func _on_view_input(event: InputEvent) -> void:
	if not view.visible:
		return
	if event is InputEventMouseMotion:
		_set_hover(pick(event.position))
	elif event is InputEventMouseButton and (event.button_index == MOUSE_BUTTON_LEFT or event.button_index == MOUSE_BUTTON_RIGHT):
		# a click is a press and a release on the same region (the gadget's GBM_SELECTED / GBM_SELECTED_RIGHT on the release)
		var r := pick(event.position)
		if event.pressed:
			pressed_button = event.button_index if r >= 0 else -1
		elif pressed_button == event.button_index and r >= 0:
			pressed_button = -1
			var res: Dictionary = game._shell.strategic_setup({"kind": "click", "region": r, "right": event.button_index == MOUSE_BUTTON_RIGHT})
			print("WOTR setup: region %d (%s) clicked: %s" % [r, regions[r].name if r < regions.size() else "?", "taken" if res.get("taken", false) else "ignored"])


## the scripted run: a click on region `r` through the same path as the mouse
func click_region(r: int, right: bool = false) -> Dictionary:
	return game._shell.strategic_setup({"kind": "click", "region": r, "right": right})


## the stage position of region `r`'s centre in the preview (for the scripted run's real mouse clicks); Vector2(-1, -1) when it is not drawn
func region_screen_position(r: int) -> Vector2:
	if cam == null or not view.visible or r < 0 or r >= regions.size():
		return Vector2(-1, -1)
	var reg: Dictionary = regions[r]
	var c: Vector2 = reg.center if (reg.get("custom_center", false) or reg.hero_spots.is_empty()) else reg.hero_spots[0]
	var p := cam.unproject_position(Vector3(c.x, 0.0, -c.y))
	return game._shell.window_to_stage(view.position + p * view.size / Vector2(vp.size)) # stage coordinates, as game.gd's _mouse_event takes
