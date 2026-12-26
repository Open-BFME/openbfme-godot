// OpenBFME. GPL-3.0.
//
// BuffDraw (lane SPELL-4): the buffs of the FXList BuffNugget (non-complex): the glow model a power puts on the units it touches, e.g. Heal's
// HealingBuff (EXHealbuff) and Rallying Call's LeadershipBuff*Lvl1 (the owner: the 5-point powers show "just a circle"; the port noted the nugget and drew
// nothing). Client-only: it reads drawables and templates, never changes the game.
//
// TARGET FACTS (RotWK game.dat, caveat S-001; BFME2 twins tier A with byte-matched decomp source):
// - BuffNugget::doFXObj (RW 0x5E2838's class, BFME2 decomp BuffNuggetFXNugget.cpp): a drawable needed; BuffLifeTime <= 0 turns the type off
//   (RW 0x671EC6 -> BuffManager::TurnOffBuff, not immediate); a complex buff is the glow-outline kind (asserted unsupported, MakeGlowOutlineBuff);
//   else a HORDE gets none, the template by KindOf (CAVALRY, ORC, INFANTRY, TROLL, MUMAKIL, SHIP, MONSTER, else BuffThingTemplate) through
//   TheThingFactory (none: nothing) and Drawable::TurnOnBuff (RW 0x671E56: the drawable's BuffManager + 0x450, made on first use);
// - BuffManager::TurnOnBuff (RW 0x764483, BFME2 decomp GlowMaterial.cpp:620): buff types 1 .. 8 only, nine 0x44-byte instances by type; every type is
//   sub type 1 (table RW 0xDC0138 equivalent): BuffInstance::MakeNormalBuff (RW 0x7641A2, decomp GlowMaterial.cpp): no template or drawable: false;
//   an instance without a TBuff makes one (BuffLogic::addBuff RW 0x707FFF -> W3DBuffBuffer::addBuff RW 0x4D3376); another template replaces it (the
//   old TBuff released); the same template while it fades out (state 2) is put back to state 1 at opacity 1; then active, the expiry frame = logic
//   frame + BuffLifeTime (+ 0x14);
// - BuffInstance::TurnOff (decomp GlowMaterial.cpp): immediate releases the TBuff; else an active sub type 1 instance puts its TBuff into state 2
//   (fade out) and goes inactive;
// - TBuff (constructor RW 0x4D12FA): state 0 (fade in), opacity 0, visible = the drawable's + 0x441, position = the drawable's interpolated
//   position (RW 0x676711), scale = the drawable's instance scale (+ 0x200); W3DBuffBuffer::addBuff refuses a 1001st TBuff of a model (RW 0x4D33F5);
// - TBuff::UpdateFade (RW 0x4D1417, decomp TBuff.cpp), once per fill, that is once per mesh of the model in a drawn frame: state 0 adds 1/12 (0.083333336) up to
//   1 (then state 1), state 2 subtracts 1/12 down to 0 (then state 3); the fill (RW 0x4D1ACD, decomp W3DBuffBuffer.cpp) draws the buff model's
//   meshes at the TBuff's position + the mesh's translation, the vertices times the scale, the colour emissive * vertex colour * opacity.
// - the refresh: BuffManager::Update (RW 0x7644EC, every client frame from RW 0x64594B) copies the drawable's position into each TBuff (RW 0x764374) and,
//   on the first client frame of a logic frame only, refreshes every instance (RW 0x764442) and then the suppression (RW 0x7643F9). An instance turns off
//   when logic frame > its expiry frame (RW 0x76445B: cmp, jbe keeps it), and a TBuff in state 3 is released;
// - the suppression (RW 0x7643F9, also after each successful TurnOnBuff, RW 0x7644E2; not after a turn-off): the masks of table RW 0xDA5280 (a bit per type)
//   of the instances that hold a TBuff, are active and were not suppressed by the refresh before (RW 0x76431D) are joined, and each TBuff's + 0x45 is set
//   from its type's bit. A set + 0x45 skips the TBuff's vertices (RW 0x4D1CEC); its fade goes on (RW 0x4D2086). Only two masks are not 0: LeaderShip (2)
//   hides Buff (6), Debuff (7) hides LeaderShip and Buff;
// - Object + 0x458 bit 0 going up (RW 0x68D950: effectively dead) turns types 1 .. 8 off, not immediate (RW 0x68DA09 .. 0x68DA16);
// - the draw (RW 0x4D20C6) fills once per mesh of the buff model (RW 0x4D2F10, the loop closes at 0x4D2F9B), and each fill ends with the TBuff's
//   UpdateFade (RW 0x4D2088): a model of three meshes (EXCripple, EXDominate) fades three steps a drawn frame.
// - the look of a buff (RW 0x4D20C6 / 0x4D1ACD) is W3D_Apply_Buff_Pass (w3dshadergen.h): additive, unlit, unfogged, over everything without PreDraw.
// Stop S-4642: the model is drawn through the live object instancer, so its place among the blended surfaces is Godot's (retail: after the static sort
//   lists, before the translucent objects and the particles) and a mesh's offset is scaled with the drawable (retail scales the vertices only); a mesh with
//   an FX shader material keeps that material's look (no buff model of the games has one); all meshes of a model show the opacity of the drawn frame's last step; a paused game keeps the glow (RW 0x4D20F6 draws none).

#pragma once

#include "Common/INIDataTypes.h"
#include "GameClient/ClientSaveState.h"
#include "GameLogic/ObjectTypes.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

class ClientBuffs
{
public:
	enum
	{
		MAX_TYPES = 9,          ///< BuffManager's instances (types 1 .. 8 are used)
		MAX_PER_MODEL = 1000    ///< W3DBuffBuffer::addBuff: a model's set takes a new TBuff below 1000
	};
	enum FadeState
	{
		FADE_IN = 0,
		ON = 1,
		FADE_OUT = 2,
		GONE = 3
	};
	struct Buff
	{
		ObjectID object = INVALID_ID;
		int type = 0;              ///< BuffType 1 .. 8
		std::string thing;         ///< the buff ThingTemplate (BuffInfantryTemplate, ...)
		std::string model;         ///< its W3DBuffDraw ModelName
		bool active = false;       ///< BuffInstance + 0x04
		unsigned expireFrame = 0;  ///< BuffInstance + 0x14: the logic frame it is turned off at
		int state = FADE_IN;       ///< TBuff + 0x08
		float opacity = 0.0f;      ///< TBuff + 0x0C
		bool suppressed = false;   ///< TBuff + 0x45: hidden by a buff of another type
		unsigned meshCount = 1;    ///< the model's meshes: UpdateFade steps a drawn frame
		bool preDraw = false;      ///< its W3DBuffDraw PreDraw: drawn first, with the depth test; else over everything (RW 0x4D20C6)
		std::uint64_t serial = 0;  ///< a new TBuff gets a new serial (the device's instance follows it)
		float shownOpacity() const { return suppressed ? 0.0f : opacity; }
	};

	// Drawable::TurnOnBuff / MakeNormalBuff. False when nothing was made (type outside 1 .. 8, no template / model, the model's 1000 TBuffs)
	// `meshCount`: the meshes of the model; `preDraw`: its W3DBuffDraw PreDraw
	bool turnOn(ObjectID object, int type, const std::string &thing, const std::string &model, unsigned lifeFrames, unsigned logicFrame, unsigned meshCount = 1,
		bool preDraw = false);
	// BuffManager::TurnOffBuff
	void turnOff(ObjectID object, int type, bool immediate);
	// the object is gone: its buffs go at once (its drawable and BuffManager are deleted)
	void removeObject(ObjectID object);
	// Object::setEffectivelyDead(true) (RW 0x68D950): the object's buffs fade out. Retail does it once, at the change; the client calls this at every step for a
	// dead object, so a buff put on a corpse goes too (the queued effects do not tell which came first in a logic frame, the buff or the death)
	void ownerDead(ObjectID object);
	// once per drawn (client) frame: on the first one of a logic frame the refresh (expiry, release, suppression), then UpdateFade of every TBuff
	void update(unsigned logicFrame);
	// `seconds` of render time: update() once per 1/30 s (RotWK draws at 30 frames a second, S-456), at most 8 at once (a stall is not caught up)
	void advance(double seconds, unsigned logicFrame);
	// what a save keeps of a buff, and a loaded save's buff (BuffInstance::xfer RW 0x76455D, TBuff::xfer RW 0x4D18E9) as it was, a fade where it was; false past the model's 1000 TBuffs or for a
	// type turned on already. After the last one restoredAll: the suppression, which is not saved, and a refresh at the next update
	static ClientSaveState::Buff saved(const Buff &buff);
	bool restore(const ClientSaveState::Buff &saved, const std::string &model, unsigned meshCount, bool preDraw);
	void restoredAll();
	void clear(); ///< every buff goes at once
	const std::map<std::pair<ObjectID, int>, Buff> &buffs() const { return m_buffs; }
	size_t count() const { return m_buffs.size(); }

	// TBuff::UpdateFade (RW 0x4D1417)
	static void updateFade(int &state, float &opacity);

private:
	std::map<std::pair<ObjectID, int>, Buff> m_buffs; ///< by (object, type): BuffManager's instance array
	std::map<std::string, size_t> m_perModel;         ///< the TBuffs of each model, lower case (W3DBuffBuffer's sets)
	std::uint64_t m_serial = 0;
	double m_clock = 0.0; ///< render time not yet stepped
	bool m_refreshed = false;    ///< a refresh ran (m_refreshFrame is valid)
	unsigned m_refreshFrame = 0; ///< the logic frame of the last refresh
	void refresh(unsigned logicFrame);
	void refreshSuppression(ObjectID object);
	void refreshAllSuppression();
	void release(std::map<std::pair<ObjectID, int>, Buff>::iterator it);
};
