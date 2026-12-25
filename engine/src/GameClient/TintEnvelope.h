// OpenBFME. GPL-3.0.
//
// TintEnvelope (lane TINT-1): the colour a drawable's lights are shifted by over time - what makes Lurtz glow red in his Blood Rage and Theoden's riders
// white in the Glorious Charge. CLIENT ONLY: nothing here reaches the simulation (tools/sim/sim_policy.json excludes it).
//
// TARGET FACTS (RotWK game.dat, caveat S-001; the 0x50 byte object at Drawable + 0x68; names from ZH Drawable.h TintEnvelope and the matched BFME2 twins
// play 0x2744F2 / update 0x274591 / setAttackFrames 0x27192B / setDecayFrames 0x2719C0):
//   +0x04 attack rate, +0x10 decay rate, +0x1C peak, +0x28 current, +0x34 sustain counter, +0x38 state (0 rest, 1 attack, 2 decay, 3 sustain), +0x39 affect,
//   +0x3C amplitude, +0x40 frequency.
//   play RW 0x674818(peak, attack, decay, sustain): the attack rate is (peak - current) / max(attack, 1) (RW 0x671C25), the decay rate -peak / max(decay, 1)
//     (RW 0x671CBA); state attack, affect set; already within 0.001 (RW 0xC10D24) of the peak: state sustain.
//   update RW 0x6748B7, once per client frame: rest: current 0, no effect. attack: |rate| > |current - peak| or that distance <= 0.001: sustain when the
//     counter is not 0, else decay; otherwise current += rate. decay: |rate| > |current| or |current| <= 0.001: rest; otherwise current += rate.
//     sustain: the counter runs down, then decay.
//   A script's flash (NAMED_FLASH_WHITE, RW 0x7BC013) sets a count (+ 0x168) and a colour (+ 0x16C); the drawable's update (RW 0x675D46 .. 0x675D82) plays the
//     colour with (attack 0, decay 4, sustain 0) (RW 0x675749) on every client frame divisible by 15 ([0xDE45D8]) while the count is above 0, and counts down.
//   the colour RW 0x672F9A -> RW 0x671B92: current; with an amplitude and a frequency, current * (0.5 + 0.5 * amplitude * sin(logic frame * frequency)).
#pragma once

#include "Common/INIDataTypes.h"

class TintEnvelope
{
public:
	enum State
	{
		REST,
		ATTACK,
		DECAY,
		SUSTAIN,
	};

	void play(const RGBColor &peak, unsigned attackFrames, unsigned decayFrames, unsigned sustainFrames); ///< RW 0x674818
	void setPulse(float frequency, float amplitude); ///< RW 0x671CA1: + 0x40 / + 0x3C
	void update();                                   ///< RW 0x6748B7, once per client frame
	bool affects() const { return m_affect; }        ///< + 0x39
	State state() const { return m_state; }
	RGBColor color(unsigned logicFrame) const; ///< RW 0x672F9A: black while it has no effect

private:
	RGBColor m_attackRate{ 0.0f, 0.0f, 0.0f };
	RGBColor m_decayRate{ 0.0f, 0.0f, 0.0f };
	RGBColor m_peak{ 0.0f, 0.0f, 0.0f };
	RGBColor m_current{ 0.0f, 0.0f, 0.0f };
	unsigned m_sustain = 0;
	State m_state = REST;
	bool m_affect = false;
	float m_amplitude = 0.0f;
	float m_frequency = 0.0f;
};
