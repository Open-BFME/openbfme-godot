// OpenBFME. GPL-3.0.
//
// The Godot side of RotWK's Apt View3D render objects (lane UI-2, owner feedback F2 and F1): a clip tagged `_type = "View3D"` with a `_RenderObj` shows
// that W3D model, animated, through its own camera (GameClient/AptView3D.h has the retail facts: RW 0x8145DD, 0xB5442B, 0xB54D33, 0xB5470F). GuiFX.apt's
// end screen uses it for the victory / defeat rings (SFE_GoodVW / SFE_EvilVW) and the shell's MenuFrameAndBg for the menu frame and backdrop
// (SFE_MenuFrame).
//
// Retail renders the scene straight into the frame buffer over what the movie drew (RW 0x518000 with no clear), the model's surfaces blending
// with it (additive ONE / ONE and SRCALPHA / INVSRCALPHA in these models). Every such blend is affine in the colour below, so the device renders the
// model twice in one world, over black (A) and over white (A + M), and a canvas shader computes A + D * M from the screen behind the clip (D), as
// HUD-2's Palantir globe does. INFERENCE [S-1483]: the D3D frame buffer clamps after every blend, the composite once; the viewer's lighting is the
// game's global W3D light set (the device has no per-scene lights), not retail's ambient 0.5 scene.

#pragma once

#include "GameClient/AptCanvas.h"
#include "GameClient/AptView3D.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/sub_viewport.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/rect2.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>

#include <map>
#include <set>
#include <string>
#include <vector>

namespace godot
{

class RetailFileSystem;
class W3DInstancer;

class AptView3DViewers
{
public:
	AptView3DViewers() = default;
	~AptView3DViewers();
	AptView3DViewers(const AptView3DViewers &) = delete;
	AptView3DViewers &operator=(const AptView3DViewers &) = delete;

	void setOwner(Node *owner, const Ref<RetailFileSystem> &fs);
	void prepare(const std::string &renderObject);
	// A canvas build starts: every viewer is marked unused (an unused one stops rendering at endBuild). Lane HUDREDRAW-1: `paths` (non-null) limits that
	// to the viewers of those clip paths (the level ranges drawn again; the kept ones' viewers stay in use)
	void beginBuild(const std::set<std::string> *paths = nullptr);
	// The View3D placeholder `op` (nativeTag, symbolName "View3D") drawn into `item` over `rect` (window pixels). Creates the viewer on first use.
	// `stretchWithStage`: Sol r1 (ONLINE-5, S-4555): the clip is on a shell menu screen (AptView3DOnMenuLevel): it stretches with the stage
	void draw(RID item, const Rect2 &rect, const AptCanvasOp &op, bool stretchWithStage, bool scoreScreen);
	void endBuild();
	// Both editions' presentation: retained membership survives owner hiding, but hidden scenes do no GPU or pose work.
	void syncVisibility(bool forceHidden = false);
	// Per render frame: the animation clocks, the poses and the cameras.
	void advance();
	// Freeze only the background texture clock while the players' load screen is visible.
	void setLoading(bool loading);
	// Lend the live front-end backdrop to the top canvas while the shell
	// replaces the players' movie with the HUD. No readback or new scene.
	Ref<Texture2D> matchRing(bool active);
	const std::set<std::string> &errors() const { return m_errors; }
	const std::set<std::string> &notes() const { return m_notes; }
	std::size_t viewerCount() const { return m_slots.size(); }
	String sourceStyle() const;
	// Active viewers only; read the animation clock without advancing it.
	Dictionary animationFrames() const;
	// lane VIEW3DFADE-1: the active viewers whose model is faded out (AptView3DFadedOut): they keep their clocks and poses but skip both renders and
	// their composite until a pivot fades in again. Keys as animationFrames'
	Array fadedViewers() const;

private:
	struct Slot
	{
		SubViewport *black = nullptr, *white = nullptr;
		ObjectID blackId, whiteId;
		Camera3D *camBlack = nullptr, *camWhite = nullptr;
		W3DInstancer *inst = nullptr;
		ObjectID instId;
		int64_t model = -1, instance = -1;
		int cameraBone = -1;
		std::string renderObject, clip;
		int numFrames = 0;
		float frameRate = 30.0f;
		AptView3DAnimation anim;
		std::string modeName, frameCommand;
		bool keepAspect = true, scoreFrame = false;
		bool used = false, failed = false;
		bool handoff = false;
		Ref<ShaderMaterial> material;
		RID item;                              // the canvas item the last draw composited into, over `rect`
		Rect2 rect;
		bool faded = false, itemEmpty = false; // lane VIEW3DFADE-1
	};
	bool create(Slot &slot, const AptCanvasOp &op);
	void fillComposite(Slot &slot, bool drawn); // lane VIEW3DFADE-1: the composite's draw command and screen copy, or none
	bool ownerVisible() const;
	void pose(Slot &slot, double nowMs);
	void release(Slot &slot);

	double m_ringFrozenAt = -1.0;
	double m_ringPausedMs = 0.0;
	Node *m_owner = nullptr;
	Ref<RetailFileSystem> m_fs;
	Ref<Shader> m_shader;
	std::map<std::string, Slot> m_slots; // by clip path and render object
	std::set<std::string> m_errors;
	std::set<std::string> m_notes;
};

} // namespace godot
