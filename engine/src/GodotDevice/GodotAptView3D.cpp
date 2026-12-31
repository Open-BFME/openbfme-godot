// OpenBFME. GPL-3.0.
// See GodotDevice/GodotAptView3D.h.

#include "GodotDevice/GodotAptView3D.h"
#include "GodotDevice/GodotShaderBudget.h"

#include "GodotDevice/GodotGammaComposite.h"
#include "GodotDevice/GodotRetailFileSystem.h"
#include "GodotDevice/GodotW3DInstancer.h"

#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/canvas_item.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/viewport_texture.hpp>
#include <godot_cpp/classes/world3d.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

static constexpr int kView3DPixelBudget = 1920 * 1080; // lane PERF-2: see AptView3DViewers::draw

namespace godot
{

namespace
{
// out = A + D * M with A the picture over black, A + M the picture over white and D the screen behind the clip (see the header)
const char *kView3DShader = R"(shader_type canvas_item;
render_mode blend_disabled;
uniform sampler2D screen_tex : hint_screen_texture, filter_nearest;
uniform sampler2D over_black : filter_linear;
uniform sampler2D over_white : filter_linear;
void fragment() {
	vec3 d = texture(screen_tex, SCREEN_UV).rgb;
	vec3 a = texture(over_black, UV).rgb;
	vec3 m = texture(over_white, UV).rgb - a;
	COLOR = vec4(clamp(a + d * m, vec3(0.0), vec3(1.0)), 1.0);
}
)";

std::string varOf(const AptCanvasOp &op, const char *name, bool *has = nullptr)
{
	for (const auto &kv : op.nativeVars)
	{
		if (kv.first == name)
		{
			if (has)
			{
				*has = true;
			}
			return kv.second;
		}
	}
	if (has)
	{
		*has = false;
	}
	return std::string();
}

double nowMs()
{
	return (double)Time::get_singleton()->get_ticks_usec() / 1000.0;
}

Camera3D *makeCamera(SubViewport *view, const Color &clear)
{
	Ref<Environment> env;
	env.instantiate();
	env->set_background(Environment::BG_COLOR);
	env->set_bg_color(clear);
	env->set_tonemapper(Environment::TONE_MAPPER_LINEAR);
	Camera3D *cam = memnew(Camera3D);
	cam->set_environment(env);
	// RW 0xB544CC / 0xB544E4: clip planes 1 / 5000, horizontal field of view 0.8726646 rad (50 degrees), the vertical one from the aspect
	cam->set_keep_aspect_mode(Camera3D::KEEP_WIDTH);
	cam->set_fov(50.0f);
	cam->set_near(1.0f);
	cam->set_far(5000.0f);
	view->add_child(cam);
	cam->set_current(true);
	return cam;
}
} // namespace

AptView3DViewers::~AptView3DViewers()
{
	for (auto &kv : m_slots)
	{
		release(kv.second);
	}
}

void AptView3DViewers::setOwner(Node *owner, const Ref<RetailFileSystem> &fs)
{
	if (m_owner == owner && m_fs.ptr() == fs.ptr())
	{
		return;
	}
	for (auto &kv : m_slots)
	{
		release(kv.second);
	}
	m_slots.clear();
	m_errors.clear();
	m_notes.clear();
	m_owner = owner;
	m_fs = fs;
}

String AptView3DViewers::sourceStyle() const
{
	return m_fs.is_valid() && m_fs->is_shell_source() ? "bfme2-106" : "rotwk-201";
}

void AptView3DViewers::release(Slot &slot)
{
	// the viewports own their children (cameras, the instancer). Godot frees a node's children when the node is deleted (NOTIFICATION_PREDELETE,
	// before the player's destructor runs): a viewport that is gone already is skipped
	for (ObjectID id : { slot.whiteId, slot.blackId })
	{
		SubViewport *v = Object::cast_to<SubViewport>(ObjectDB::get_instance(id));
		if (v)
		{
			if (v->get_parent())
			{
				v->get_parent()->remove_child(v);
			}
			memdelete(v);
		}
	}
	slot.black = slot.white = nullptr;
	slot.inst = nullptr;
}

bool AptView3DViewers::create(Slot &slot, const AptCanvasOp &op)
{
	slot.renderObject = op.renderObject;
	m_notes.insert("[S-1483] View3D " + op.renderObject + ": the frame command is the clip's _Frame, the clock is real time, the model is lit by the game's W3D light set, the "
		"frame buffer's per-blend clamp is applied once (composite A + D * M)");
	if (!m_owner || m_fs.is_null())
	{
		m_errors.insert("View3D " + op.renderObject + ": the player has no node or file system");
		return false;
	}
	if (m_shader.is_null())
	{
		m_shader.instantiate();
		SetShaderCode(m_shader.ptr(), kView3DShader, "Apt View3D composite");
	}
	slot.black = memnew(SubViewport);
	slot.black->set_use_own_world_3d(true);
	slot.black->set_transparent_background(false);
	slot.black->set_size(Vector2i(4, 4));
	slot.blackId = slot.black->get_instance_id();
	m_owner->add_child(slot.black);
	slot.camBlack = makeCamera(slot.black, Color(0, 0, 0, 1));
	slot.white = memnew(SubViewport);
	slot.white->set_transparent_background(false);
	slot.white->set_size(Vector2i(4, 4));
	slot.whiteId = slot.white->get_instance_id();
	m_owner->add_child(slot.white);
	slot.white->set_world_3d(slot.black->find_world_3d()); // one scene, two clears
	slot.camWhite = makeCamera(slot.white, Color(1, 1, 1, 1));
	slot.inst = memnew(W3DInstancer);
	slot.instId = slot.inst->get_instance_id();
	slot.black->add_child(slot.inst);
	const Dictionary setup = slot.inst->setup(m_fs);
	if (!bool(setup.get("ok", false)))
	{
		m_errors.insert("View3D " + op.renderObject + ": the W3D instancer did not set up");
		return false;
	}
	// RW 0xB54D33: the render object by name, at the identity
	slot.model = slot.inst->add_model(String(op.renderObject.c_str()));
	slot.instance = slot.model >= 0 ? slot.inst->add_instance(slot.model, Transform3D(), String(), 0.0, 1.0) : -1;
	if (slot.instance < 0)
	{
		m_errors.insert("View3D " + op.renderObject + ": the W3D model did not load");
		return false;
	}
	// lane INGAMEBG-1: the viewer's scene is its own (RW 0xB5442B news one; its constructor RW 0x5424E0 sets FogEnabled (+ 0x1C) false and nothing turns it
	// on), so the map's hardware fog of a running game does not reach the model (it turned the quit menu's in-game background SFE_MenuOverlay cream)
	slot.inst->set_instance_scene_fog(slot.instance, false);
	slot.cameraBone = slot.inst->get_bone_index_native(slot.model, "CAMERA");
	if (slot.cameraBone < 0)
	{
		// retail keeps the camera of RW 0xB5442B (turned about two axes by -pi and pi) when the model has no CAMERA bone; not ported
		m_errors.insert("View3D " + op.renderObject + ": the model has no CAMERA bone (the viewer's default camera is not ported) [S-1483]");
	}
	// RW 0xB54C1A: the animation "<name>.<name>" (none: the bind pose)
	slot.clip = op.renderObject + "." + op.renderObject;
	const Dictionary info = slot.inst->get_clip_info(slot.model, String(slot.clip.c_str()));
	if (bool(info.get("ok", false)))
	{
		slot.numFrames = (int)(int64_t)info.get("frames", 0);
		slot.frameRate = (float)(double)info.get("frame_rate", 30.0);
	}
	slot.material.instantiate();
	slot.material->set_shader(m_shader);
	slot.material->set_shader_parameter("over_black", slot.black->get_texture());
	slot.material->set_shader_parameter("over_white", slot.white->get_texture());
	return true;
}

void AptView3DViewers::prepare(const std::string &renderObject)
{
	// The movie level isn't known until the store opens. Reserve one unused
	// scene per model, without starting its animation or drawing a canvas item.
	for (const auto &entry : m_slots)
	{
		if (entry.second.renderObject == renderObject) return;
	}
	AptCanvasOp op{};
	op.renderObject = renderObject;
	auto it = m_slots.try_emplace("|" + renderObject).first;
	Slot &slot = it->second;
	if (!create(slot, op))
	{
		release(slot);
		m_slots.erase(it);
		return;
	}
	slot.inst->update_now();
	slot.inst->set_presentation_updates(false);
	slot.black->set_update_mode(SubViewport::UPDATE_DISABLED);
	slot.white->set_update_mode(SubViewport::UPDATE_DISABLED);
}

void AptView3DViewers::beginBuild(const std::set<std::string> *paths)
{
	for (auto &kv : m_slots)
	{
		if (!paths || paths->count(kv.first.substr(0, kv.first.find('|')))) // the key is "<clip path>|<render object>" (draw)
		{
			kv.second.used = false;
		}
	}
}

void AptView3DViewers::draw(RID item, const Rect2 &rect, const AptCanvasOp &op, bool stretchWithStage, bool scoreScreen)
{
	if (op.renderObject.empty() || rect.size.x < 1.0f || rect.size.y < 1.0f)
	{
		return;
	}
	const std::string key = op.path + "|" + op.renderObject;
	auto it = m_slots.find(key);
	if (it == m_slots.end())
	{
		auto prepared = m_slots.extract("|" + op.renderObject);
		if (!prepared.empty())
		{
			prepared.key() = key;
			it = m_slots.insert(std::move(prepared)).position;
		}
	}
	if (it == m_slots.end())
	{
		it = m_slots.emplace(key, Slot()).first;
		it->second.failed = !create(it->second, op);
	}
	Slot &slot = it->second;
	if (slot.failed)
	{
		return;
	}
	slot.used = true;
	slot.scoreFrame = scoreScreen && op.renderObject == "SFE_MenuFrame";
	// RW 0x8145DD: `_KeepAspectRatio` (true unless its text has an 'f') and `_AnimMode`
	bool hasKeep = false;
	const std::string keep = varOf(op, "_KeepAspectRatio", &hasKeep);
	slot.keepAspect = !hasKeep || AptView3DKeepAspect(keep);
	if (!slot.keepAspect)
	{
		m_errors.insert("View3D " + op.renderObject + ": _KeepAspectRatio false: the camera's own aspect is not ported, the clip's is used [S-1483]");
	}
	slot.modeName = varOf(op, "_AnimMode");
	const int mode = AptView3DAnimModeIndex(slot.modeName);
	const double now = nowMs();
	if (slot.numFrames > 0 && !slot.anim.started())
	{
		slot.anim.setAnimation(slot.numFrames, 1, mode, now); // RW 0xB54C1A -> 0xB5430E(1, mode)
	}
	// RW 0x813514: a changed "_frame=<n>" command -> setFrame(n, `_AnimMode`) (RW 0xB54BFC); the port's command is the clip's `_Frame` [S-1483]
	bool hasFrame = false;
	const std::string frame = varOf(op, "_Frame", &hasFrame);
	if (hasFrame && frame != slot.frameCommand && slot.numFrames > 0)
	{
		slot.frameCommand = frame;
		const int target = AptView3DFrameOf(frame);
		// TimeLine opens on a populated panel. Start the ornament in the first
		// visible part of its own fade, keeping the authored hold and exit.
		if (slot.scoreFrame && mode == APT_VIEW3D_PLAY_TO_FRAME && slot.anim.frame() < target / 4)
		{
			slot.anim.setAnimation(slot.numFrames, target / 4, APT_VIEW3D_MANUAL, now);
		}
		// Both RotWK 2.01 and BFME2 1.06 SFE_MenuBkgrnd.W3D animations
		// reach full plane opacity at 15. On pivots 1, 2 and 4 the alpha
		// channels end at 14 (RotWK, then opaque) or hold 1 from 15 (BFME2).
		// Skip the opaque hold only on the front-end reverse command.
		constexpr int opaqueFrame = 15;
		if (op.renderObject == "SFE_MenuBkgrnd" && m_fs.is_valid() && !m_fs->is_bfme1()
			&& mode == APT_VIEW3D_PLAY_TO_FRAME && target == 1 && slot.anim.frame() > opaqueFrame)
		{
			slot.anim.setAnimation(slot.numFrames, opaqueFrame, APT_VIEW3D_MANUAL, now);
		}
		slot.anim.setAnimation(slot.numFrames, target, mode, now);
	}
	// RW 0xB5470F: the viewport is the clip's rectangle. Lane ONLINE-5 [S-4555]: under an uneven stage stretch (a window that is not 4:3) a menu
	// screen's model (stretchWithStage) is rendered with its clip's stage aspect and stretched with the movie (AptView3DImageSize), so the 3D menu frame
	// stays around its panels; any other View3D (GuiFX's end-screen rings) keeps retail's aspect
	int imageW = 1, imageH = 1;
	AptView3DImageSize(rect.size.x, rect.size.y, op.scaleX, op.scaleY, slot.keepAspect, stretchWithStage, imageW, imageH);
	// lane PERF-2 (not retail): each viewer renders its scene twice (black and white clears) into images the clip's size, every frame; a menu frame
	// covering a 2880x1800 window was four 5-6 megapixel 3D renders a frame and held an integrated GPU at 16 fps. The images are drawn stretched over
	// the clip anyway, so they render at most kView3DPixelBudget pixels (1920x1080's count) with the clip's aspect kept
	AptView3DPixelBudget(imageW, imageH, kView3DPixelBudget);
	const Vector2i size(imageW, imageH);
	if (slot.black->get_size() != size)
	{
		slot.black->set_size(size);
		slot.white->set_size(size);
	}
	RenderingServer::get_singleton()->canvas_item_set_material(item, slot.material->get_rid());
	slot.item = item;
	slot.rect = rect;
	fillComposite(slot, true); // endBuild's syncVisibility empties it again while the model is faded out
	pose(slot, now);
}

void AptView3DViewers::fillComposite(Slot &slot, bool drawn)
{
	// lane VIEW3DFADE-1 (review): a faded-out viewer's composite item is emptied (no draw command, no copy of the screen), not hidden: the player's
	// item pool resets an item's commands, material and back-buffer copy when it hands it out again, so an emptied item carries nothing into its
	// next use (a hidden one hid the clip it was reused for)
	SubViewport *black = Object::cast_to<SubViewport>(ObjectDB::get_instance(slot.blackId)); // gone once the owner frees its children
	drawn = drawn && black;
	RenderingServer *rs = RenderingServer::get_singleton();
	rs->canvas_item_clear(slot.item);
	// The screen sampler reads every pixel covered by the fractional clip. Truncating
	// its origin and size separately can omit the final column/row (Powers globe).
	// Expand only the copy, preserving the authored geometry and aspect ratio.
	const Vector2 first = slot.rect.position.floor();
	const Vector2 end = (slot.rect.position + slot.rect.size).ceil();
	rs->canvas_item_set_copy_to_backbuffer(slot.item, drawn, drawn ? Rect2(first, end - first) : Rect2());
	if (drawn)
	{
		rs->canvas_item_add_texture_rect(slot.item, slot.rect, black->get_texture()->get_rid());
	}
	slot.itemEmpty = !drawn;
}

void AptView3DViewers::endBuild()
{
	syncVisibility();
}

bool AptView3DViewers::ownerVisible() const
{
	const CanvasItem *owner = Object::cast_to<CanvasItem>(m_owner);
	return owner && owner->is_inside_tree() && owner->is_visible_in_tree();
}

void AptView3DViewers::syncVisibility(bool forceHidden)
{
	const bool visible = !forceHidden && ownerVisible();
	for (auto &kv : m_slots)
	{
		Slot &slot = kv.second;
		// lane VIEW3DFADE-1: a faded-out model renders neither scene, and its composite (a copy of the screen and a full-clip pass) is emptied: over a
		// model that draws nothing it would give back the screen behind it
		const bool drawn = slot.used && !slot.failed && !slot.faded && !slot.handoff;
		if (slot.used && !slot.failed && slot.item.is_valid() && slot.itemEmpty == drawn)
		{
			fillComposite(slot, drawn);
		}
		const bool updating = (drawn || slot.handoff) && visible;
		// Children can already be gone when the owner's destructor clears its retained canvas.
		for (ObjectID id : { slot.blackId, slot.whiteId })
		{
			SubViewport *view = Object::cast_to<SubViewport>(ObjectDB::get_instance(id));
			// The opaque handoff samples only the black pass.
			const bool needed = updating && (!slot.handoff || id == slot.blackId);
			const auto mode = needed ? SubViewport::UPDATE_ALWAYS : SubViewport::UPDATE_DISABLED;
			if (view && view->get_update_mode() != mode)
			{
				view->set_update_mode(mode);
			}
		}
		W3DInstancer *inst = Object::cast_to<W3DInstancer>(ObjectDB::get_instance(slot.instId));
		if (inst)
		{
			inst->set_presentation_updates(updating); // pose() still poses a faded model (its fade can rise again)
		}
	}
}

Ref<Texture2D> AptView3DViewers::matchRing(bool active)
{
	for (auto &entry : m_slots)
	{
		Slot &slot = entry.second;
		if (active)
		{
			if (slot.renderObject != "SFE_MenuBkgrnd" || !slot.used || slot.failed || slot.faded) continue;
			SubViewport *view = Object::cast_to<SubViewport>(ObjectDB::get_instance(slot.blackId));
			if (!view) continue;
			// Background.apt is normally composited over black. Reuse that
			// live pass at full opacity above the world and HUD instead.
			slot.handoff = true;
			syncVisibility();
			return view->get_texture();
		}
		if (slot.handoff)
		{
			slot.handoff = false;
			pose(slot, nowMs());
			syncVisibility();
			break;
		}
	}
	return {};
}

void AptView3DViewers::setLoading(bool loading)
{
	if (loading == (m_ringFrozenAt >= 0.0)) return;
	const double now = nowMs();
	if (loading)
	{
		m_ringFrozenAt = now;
	}
	else
	{
		m_ringPausedMs += now - m_ringFrozenAt;
		m_ringFrozenAt = -1.0;
	}
}

void AptView3DViewers::pose(Slot &slot, double now)
{
	// World teardown and the first viewport render can consume the whole fade
	// between two draws. Limit only the score ornament's opening step.
	const bool opening = slot.scoreFrame && slot.anim.mode() == APT_VIEW3D_PLAY_TO_FRAME && slot.anim.frame() < slot.anim.target();
	if (opening) slot.anim.limitStep(now, 1000.0 / 30.0);
	// Keep the existing incremental clock (including LOOP/PINGPONG boundaries) running while hidden.
	// Only evaluating/uploading the model pose and updating its cameras depends on visibility.
	// The W3D clips and the movie that drives them use the authored rate.
	slot.anim.progress(now, slot.frameRate);
	if (!ownerVisible() || !ObjectDB::get_instance(slot.blackId) || !ObjectDB::get_instance(slot.whiteId) ||
		!ObjectDB::get_instance(slot.instId) || slot.instance < 0)
	{
		return;
	}
	// The shell can finish its hide while the transition owns the live
	// picture. Keep the visible pose and advance only the W3D mapper below.
	if (slot.numFrames > 0 && !slot.handoff)
	{
		slot.inst->set_instance_pose_native(slot.instance, slot.clip, (double)slot.anim.frame(), std::string(), 0.0, 0.0);
	}
	// These rings rotate via W3D texture mappers, independently of the clip's
	// fade frame. Forced swaps during synchronous loads skip Node::_process.
	if (slot.renderObject == "SFE_MenuOverlay" || slot.renderObject == "SFE_MenuBkgrnd")
	{
		// Use one clock for both normal and forced frames. Otherwise _process
		// adds delta again and the next pose can step backwards, wrapping the
		// texture mapper's unsigned millisecond delta.
		slot.inst->set_playing(false);
		const double ringMs = (m_ringFrozenAt >= 0.0 ? m_ringFrozenAt : now) - m_ringPausedMs;
		slot.inst->set_global_time(ringMs * 0.001);
	}
	slot.inst->update_now();
	slot.faded = AptView3DFadedOut(slot.inst->get_instance_max_fade_native(slot.instance)); // lane VIEW3DFADE-1, applied by syncVisibility
	::Matrix3D m;
	if (slot.cameraBone >= 0 && slot.inst->get_bone_transform_native(slot.instance, slot.cameraBone, m))
	{
		// the bone's transform is the camera's (W3D cameras look down -Z with +Y up, as Godot's); Godot's frame is (x, z, -y) (HUD-2's globe camera)
		auto toGodot3 = [](float x, float y, float z) { return Vector3(x, z, -y); };
		const Basis basis(toGodot3(m.Row[0][0], m.Row[1][0], m.Row[2][0]), toGodot3(m.Row[0][1], m.Row[1][1], m.Row[2][1]), toGodot3(m.Row[0][2], m.Row[1][2], m.Row[2][2]));
		const Transform3D xf(basis, toGodot3(m.Row[0][3], m.Row[1][3], m.Row[2][3]));
		slot.camBlack->set_transform(xf);
		slot.camWhite->set_transform(xf);
		if (opening)
		{
			// The first score swap can run before the
			// scene tree normally flushes the newly created cameras.
			slot.camBlack->force_update_transform();
			slot.camWhite->force_update_transform();
		}
	}
	GammaComposite::ensure(slot.camBlack);
	GammaComposite::ensure(slot.camWhite);
}

Dictionary AptView3DViewers::animationFrames() const
{
	Dictionary frames;
	for (const auto &entry : m_slots)
	{
		if (entry.second.used && !entry.second.failed)
		{
			frames[String(entry.first.c_str())] = entry.second.anim.frame();
		}
	}
	return frames;
}

Array AptView3DViewers::fadedViewers() const
{
	Array faded;
	for (const auto &entry : m_slots)
	{
		if (entry.second.used && !entry.second.failed && entry.second.faded)
		{
			faded.push_back(String(entry.first.c_str()));
		}
	}
	return faded;
}

void AptView3DViewers::advance()
{
	syncVisibility();
	const double now = nowMs();
	for (auto &kv : m_slots)
	{
		if ((kv.second.used || kv.second.handoff) && !kv.second.failed)
		{
			pose(kv.second, now);
		}
	}
	syncVisibility(); // lane VIEW3DFADE-1: a model that faded in or out in this pose renders (or stops) in this frame
}

} // namespace godot
