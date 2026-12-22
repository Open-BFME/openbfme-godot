// OpenBFME. GPL-3.0.
//
// W3DLightDraw: light sources (torches, campfires, flashes) with flickering and pulsing (lane MODGAP-2, stop S-113).
//
// Both editions:
//   RotWK 2.01 (read in game.dat; the class's vtable RW 0xBE36D8 names the module's slots):
//     - friend_newModuleInstance: RW 0x004645EE (object size 0x20; calls the constructor RW 0x004CF121)
//     - friend_newModuleData:     RW 0x00464626
//     - buildFieldParse:          RW 0x004CF110, table RW 0x00BE3638 (10 rows; the class name string "W3DLightDraw" is RW 0x00BDBB08)
//     - ModuleData ctor:          RW 0x004CF515 (Radius 20.0, Intensity 1.0, the rest 0)
//     - W3DLightDraw ctor:        RW 0x004CF121: +0x14 / +0x18 / +0x1C = 0, the phase +0x10 = WWMath::Random_Float (RW 0xB25D60) * 30.0
//                                 (RW 0xBDAE54); a pool light, enabled, Ambient (+ 0xD4) and Diffuse (+ 0xE0) from the data, FrameFade (0, 0),
//                                 FarAttenStart 1.0, FarAttenEnd = Radius
//     - ~W3DLightDraw:            RW 0x004CF5B6 (vslot 0: disables and releases the light)
//     - setHidden:                RW 0x004CF29D (vslot 16): the light's setEnabled(!hidden)
//     - doDrawModule:             RW 0x004CF2B5 (vslot 11), once per Drawable::draw:
//                                   phase += 1.0 / LOGICFRAMES_PER_SECOND (RW 0x4CF2BB); height = Intensity;
//                                   the light's translation = the drawable's position (RW 0x67679B, vslot 0x54), its rotation kept;
//                                   FlickerAmplitude > 0: when the countdown +0x14 is not above 0 it restarts at LOGICFRAMES_PER_SECOND /
//                                     FlickerFrequency draws (RW 0x4CF3CF) and the step +0x18 = (Random_Float * 2A - A + Intensity - +0x1C) /
//                                     countdown (RW 0x4CF3EF .. 0x4CF40B, x87); countdown -= 1; height = step + +0x1C; +0x1C = height;
//                                   PulseAmplitude > 0: height += PulseAmplitude * sin(PulseFrequency * phase * 2 pi) (RW 0x4CF43E);
//                                   the light's Intensity (+ 0xD0) = height (RW 0x4CF479). The pulse never reaches +0x1C.
//     - reactToTransformChange:   RW 0x004CF5EE (vslot 38): the light takes the drawable's transform, or the bone's of
//                                 AttachToBoneInAnotherModule (RW 0x672B5B); the next draw puts its translation back on the drawable
//     - xfer:                     RW 0x004CF488: +0x10, +0x14, +0x18, +0x1C as reals, then DrawModule's xfer
//   BFME2 1.06:
//     - friend_newModuleInstance: BFME2 0x00464DF8 (or 0x00064E1E)
//     - friend_newModuleData:     BFME2 0x00464E2F (or 0x00064E2F)
//     - buildFieldParse:          BFME2 0x000CFBDF, table BFME2 0x00BCD918
//     - ModuleData ctor:          BFME2 0x000CFB3E, vtable BFME2 0x00BCD820
//     - W3DLightDraw ctor:        BFME2 0x004CEF80 (or 0x000CF91D), vtable BFME2 0x00BCD728
//     - ~W3DLightDraw:            BFME2 0x000CFA42
//     - doDrawModule:             BFME2 0x000CFC0C
//     - reactToTransformChange:   BFME2 0x000CFDFB
//     - xfer:                     BFME2 0x000CFAB1
//
// BFME1 left out: it runs RotWK's draw above on BFME1 data (maintenance freeze, stop S-5017). BFME1's own module (read in Open-BFME-1's
// byte-matched C++, lotrbfme.exe) differs:
//     - W3DLightDraw ctor:        BFME1 0x007583A0: the same (+0x14 / +0x18 / +0x1C = 0, phase = Random_Float * 30.0, light setup as above)
//     - doDrawModule:             BFME1 0x00758890 (vtable 0x01122B20 slot 9): the same position, flicker and pulse arithmetic, but the phase
//                                 steps a fixed 0.2 a draw and the flicker countdown restarts at 5.0 / FlickerFrequency draws (RotWK: 1 / and
//                                 LOGICFRAMES_PER_SECOND / FlickerFrequency)
//     - setHidden:                none of its own: the vtable keeps DrawModule's slots, so stealth does not switch a BFME1 light off
//
// INFERENCE (stop S-113): retail draws a drawable once per Display::draw at its 30 FPS limit; the port runs the draw on a 30 Hz client step (at
// most one draw per client frame, as a slower retail frame draws once too). Random_Float is an MSVCR71 rand() of the light draws' own (retail
// shares the process's), so the phases and flicker targets follow retail's arithmetic but not its sequence.

#pragma once

#include "Common/INI.h"
#include "Common/INIDataTypes.h"
#include "Common/Module.h"

#include <string>

class CrtRand;
class Xfer;

class W3DLightDrawModuleData : public ModuleData
{
public:
	W3DLightDrawModuleData();
	static void buildFieldParse(MultiIniFieldParse &p);

	RGBColor m_ambient{ 0.0f, 0.0f, 0.0f };   ///< +0x08 Ambient (RW 0x4CF1A0): parsed and kept; its retail use (Init_From_Point RW 0x53F90C) is lane LOCAL-38, not ported here, and never a fallback for a black Diffuse
	RGBColor m_diffuse{ 0.0f, 0.0f, 0.0f };   ///< +0x14 Diffuse
	RGBColor m_specular{ 0.0f, 0.0f, 0.0f };  ///< +0x20 Specular: parsed, never given to the light (RW 0x4CF121)
	float m_radius = 20.0f;                   ///< +0x2C Radius (default 20.0f)
	float m_intensity = 1.0f;                 ///< +0x30 Intensity (default 1.0f)
	float m_flickerAmplitude = 0.0f;          ///< +0x34 FlickerAmplitude (default 0.0f)
	float m_flickerFrequency = 0.0f;          ///< +0x38 FlickerFrequency (default 0.0f)
	float m_pulseAmplitude = 0.0f;            ///< +0x3C PulseAmplitude (default 0.0f)
	float m_pulseFrequency = 0.0f;            ///< +0x40 PulseFrequency (default 0.0f)
	std::string m_attachToBone;               ///< +0x44 AttachToBoneInAnotherModule
};

namespace W3DLightDrawTables
{
const FieldParse *light(); ///< RW 0x00BE3638 / BFME2 0x00BCD918
}

class ModuleFactory;
class LightPulsePool;

class W3DLightDraw : public DrawableModule
{
public:
	OBFME_MODULE_XFER(W3DLightDraw)

	W3DLightDraw(Thing *thing, const ModuleData *moduleData);
	~W3DLightDraw() override;

	void reactToTransformChange(const Coord3D *oldPos, float oldAngle) override;

	// a script's module hide (Drawable::showModule): the light leaves the pool while the module is hidden
	void setEnabled(bool enabled);
	bool isEnabled() const { return m_enabled; }
	// RW 0x4CF29D: the drawable is hidden (by stealth to this player, or by this client): the light is off, the module is not drawn
	void setHidden(bool hidden);
	bool isHidden() const { return m_hidden; }

	float phase() const { return m_phase; }                      ///< +0x10
	float flickerCountdown() const { return m_countdown; }       ///< +0x14, in draws
	float flickerStep() const { return m_step; }                 ///< +0x18
	float flickerHeight() const { return m_height; }             ///< +0x1C: the flicker's level, without the pulse
	float lightIntensity() const { return m_lightIntensity; }    ///< the light's Intensity (+ 0xD0): LightClass's 1.0 until the first draw

	float lightRadius() const;
	RGBColor lightColor() const;
	Coord3D lightPosition() const;

	// RW 0x4CF2B5: one draw of the module (the phase, the flicker and the pulse), then the light follows
	void doDrawModule();
	// the client frame's time: one draw when a 30 Hz step (1000 / 30 ms) has passed, at most one per call
	void advance(double elapsedMs);
	void updateLight();

	const W3DLightDrawModuleData *getData() const { return m_data; }
	void setLightPool(LightPulsePool *pool);
	int lightHandle() const { return m_lightHandle; }

	// the light draws' Random_Float (RW 0xB25D60): one MSVCR71 generator for every W3DLightDraw (client only)
	static CrtRand &clientRandom();

	static void registerClass(ModuleFactory &modules);

private:
	LightPulsePool *getPool() const;

	Thing *m_thing = nullptr;
	const W3DLightDrawModuleData *m_data = nullptr;
	LightPulsePool *m_pool = nullptr;
	int m_lightHandle = -1;
	float m_phase = 0.0f;                     ///< +0x10
	float m_countdown = 0.0f;                 ///< +0x14
	float m_step = 0.0f;                      ///< +0x18
	float m_height = 0.0f;                    ///< +0x1C
	float m_lightIntensity = 1.0f;            ///< the light's Intensity (+ 0xD0)
	double m_sinceDrawMs = 0.0;               ///< the client time since the last draw (the 30 Hz step)
	bool m_enabled = true;
	bool m_hidden = false;
};
