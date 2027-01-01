// OpenBFME. GPL-3.0.
//
// W3DTornadoDraw: the shrinking, turning rings on the ground under a tornado (Galadriel's, Elrond's and the created heroes' whirlwinds).
//
// TARGET FACTS (RotWK 2.01, read in game.dat; vtable RW 0xBE41F8):
//   * The data (constructor RW 0x4D0EC5, table RW 0xBE4130): DecalTemplate (+ 0x8, a nested RadiusDecalTemplate block, RW 0x7327BC), DecalCount (+ 0x3C, 0),
//     DecalMaxRadius (+ 0x40, 200). The draw never reads DecalMaxRadius: the rings go by the template's MaxRadius (RW 0x4D1221).
//   * The rings are made when the drawable is bound to its object (vslot 6, RW 0x4D120A -> RW 0x4D1109): ring i of DecalCount starts at the radius
//     MaxRadius * i / DecalCount. Ring 0 has no radius and gets no decal (RW 0x732E20), nor does any without a Texture (RW 0x732E0E). No controlling player, or OnlyVisibleToOwningPlayer for a player who
//     is not the local one: none (RW 0x732E06, RW 0x732E2D). A ring that starts above 110 lies on the terrain only (RW 0x732EC8, 0xC241BC -> Shadow + 0x64).
//   * Every draw (vslot 11, RW 0x4D0FCB) puts the rings at the drawable's position and runs RadiusDecal::update (RW 0x732926). With RotationsPerMinute,
//     SpiralAcceleration and MaxRadius above 0 (RW 0x732A97 .. 0x732B3F): size -= SpiralAcceleration, below 0 it grows by 2 * MaxRadius, above that it is cut;
//     fade = (1 - size / (2 * MaxRadius))^2; angle = normalizeAngle(angle + fade * RotationsPerMinute) (radians a draw, RW 0x644FD0); the opacity and each
//     colour channel are (int)(fade * 255), whatever the template's Color and opacities say. Otherwise the opacity throbs and the angle follows the client frame.
//   * A hidden, stealthed or fogged drawable keeps its rings on the ground. Drawable::draw (RW 0x67C4D8 .. 0x67C4F1) only skips vslot 11, so they stop stepping;
//     the class's fully-obscured hook (vslot 35, called by RW 0x678F54) is empty (RW 0x9F3A3C), its transform hook (vslot 38, RW 0x4D1000, called by
//     RW 0x67460B without a test) still moves them, and the shadow manager draws a decal made without a render object (RW 0x50BA57) unasked (RW 0x50DD2D).
//   * xfer (RW 0x4D0F87) saves no ring: a load clears them (RW 0x73290B) until the drawable is bound again.
// BFME2 1.06 is the same code, compared instruction by instruction (constructor BFME2 0x4D181D, bind 0x4D19F9 -> 0x4D18F8, draw 0x4D17BA, RadiusDecal::update
// 0x730F98, data 0x4D16B4, table 0xBCE150).
//
// NOT PORTED / INFERENCE (stop S-7776): the tornado's drawable is also tinted 1.5 white over 30 frames (RW 0x4D1241 .. 0x4D1281 -> RW 0x671A73). The rings step
// once per client frame (30 a second, S-456), with the selection's markers, also while the tornado is not drawn: out of the camera, hidden or fogged (retail steps them in the draw,
// once a picture; here a slow picture makes the steps of all its client frames). The
// player whose view it is (an observer's too) is asked at every step, retail asks for the local player once, when it makes them.
#pragma once

#include "Common/INIDataTypes.h"
#include "Common/Module.h"
#include "GameClient/RadiusCursor.h"
#include "GameLogic/ObjectTypes.h"

#include <cstdint>
#include <vector>

struct SelectionDecal;

class W3DTornadoDrawModuleData : public ModuleData
{
public:
	static void buildFieldParse(MultiIniFieldParse &p);

	RadiusDecalTemplate m_decalTemplate;  ///< + 0x08 DecalTemplate
	unsigned m_decalCount = 0;            ///< + 0x3C DecalCount
	float m_decalMaxRadius = 200.0f;      ///< + 0x40 DecalMaxRadius: parsed, never read
};

// the rings of one drawable
class W3DTornadoDraw
{
public:
	struct Ring
	{
		float size = 0.0f;          ///< the decal's width and height (Shadow + 0x58, + 0x5C)
		float angle = 0.0f;         ///< + 0x20
		int opacity = 255;
		std::uint32_t rgb = 0;
		bool terrainOnly = false;   ///< + 0x64
	};

	// RW 0x4D1109; `playerColor` 0xRRGGBB of the controlling player, used when the template's Color is 0
	W3DTornadoDraw(const W3DTornadoDrawModuleData &data, std::uint32_t playerColor);

	// RW 0x732926 for each ring, a step for every client frame since the last call (one at the first)
	void update(unsigned clientFrame, bool drawIconUI);
	// the rings at `position`, as decals of the HUD's grid
	void append(ObjectID object, unsigned drawable, const Coord3D &position, std::vector<SelectionDecal> &out) const;
	const std::vector<Ring> &rings() const { return m_rings; }

private:
	const W3DTornadoDrawModuleData &m_data;
	std::vector<Ring> m_rings;
	bool m_updated = false;
	unsigned m_lastFrame = 0;
};

class DrawableManager;
class GameLogic;
class Player;

// the rings of every tornado `view` may see, stepped to `clientFrame`
void BuildTornadoDecals(DrawableManager &drawables, const GameLogic &logic, const Player *view, unsigned clientFrame, bool drawIconUI, std::vector<SelectionDecal> &out);
