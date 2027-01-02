// OpenBFME. GPL-3.0.
//
// Device layer, lane HUD-6: draws what the core's HUD-6 parts describe (GameClient/ControlBarRadialMenu.h, CommandButtonHelp.h, InGameHelpBox.h): the radial
// command bubbles (the button image in the window's ellipse, grey when disabled, the RadialBorder / RadialOver / RadialPush overlays, the clock) and the help
// box's content clip (the help's lines in the INI fonts, the resource icons). Owned by the HUD node (GodotInGameHud.cpp).

#pragma once

#include "GameClient/GUI/GameWindowManager.h"

#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/rect2.hpp>
#include <godot_cpp/variant/rid.hpp>

#include <functional>
#include <memory>
#include <string>

class InGameHud;
class MappedImageCollection;
struct IconUIOp;
struct Image;

namespace godot
{
class AptMenuPlayer;

class Hud6Draw
{
public:
	typedef std::function<Ref<ImageTexture>(const std::string &file)> TextureFn;
	Hud6Draw(InGameHud &hud, const MappedImageCollection &images, TextureFn textureFor, AptMenuPlayer *player);
	~Hud6Draw();

	// the help's text measure (the fonts the movie's texts use; S-763's display string inference)
	FontMetricsSource *metrics() { return m_metrics.get(); }
	// the help box's content clip: its `_type` is the help box's render name (InGameHelpBox::renderName)
	bool handles(const std::string &symbolName) const;
	void drawHelp(const Rect2 &rect, RID item);
	// the ring, under the Palantir movie (after the drawable decorations)
	void drawRadial(RID parent);
	void drawMessages(RID parent);
	// a decoration's text in a game font (IconUIOp::font), `op.x` / `op.y` its cell's upper left corner; `scale` the UI scale's enlargement
	void drawIconText(RID item, const IconUIOp &op, float scale);
	// { radial: { object, count, radius, centre, buttons: [{ slot, rect, state, hilited }] }, help: { state, shown, name, width, calls } }
	Dictionary state() const;

private:
	bool region(const std::string &image, Ref<ImageTexture> &tex, Rect2 &src);
	InGameHud &m_hud;
	const MappedImageCollection &m_images;
	TextureFn m_textureFor;
	AptMenuPlayer *m_player;
	std::unique_ptr<FontMetricsSource> m_metrics;
	RID m_messageItem;
	float m_messageTop = 0;
	RID m_radialItem, m_grayItem, m_iconItem;
	Ref<Shader> m_grayShader, m_iconShader;
	Ref<ShaderMaterial> m_grayMaterial, m_iconMaterial;
	unsigned m_helpDraws = 0, m_radialDraws = 0;
	unsigned m_attackDraws = 0;  ///< lane DEVPORT-8: draws of the blink window's image
	std::string m_attackImage;   ///< the image the last draw chose ("" none)
	unsigned m_radialTexts = 0; ///< lane OWNERFIX-3: the counts drawn on the bubbles so far
	unsigned m_helpTextOps = 0; ///< lane BUGS-1: the text lines the last help draw drew (0: an empty box)
};

} // namespace godot
