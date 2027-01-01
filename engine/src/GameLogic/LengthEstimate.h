// OpenBFME. GPL-3.0.
//
// Coord3D::GetLengthEstimate, both editions (RW 0x4035AC, BFME2 0x403ACE, the same body): |the larger of x, y| + 0.25 * |the smaller| (0.25 at RW 0xBD1904),
// then the same with that result and |z|. Every step is stored as a float32 while the x87 runs at 24-bit precision, which is what the SimMath f32 operations
// give. The first step alone is Coord2D's (RW 0x403720, BFME2 0x4037D1).

#pragma once

#include "GameLogic/SimMath.h"

inline float lengthEstimate2D(float x, float y)
{
	const auto absf = [](float a) { return a < 0.0f ? SimMath::subf32(0.0f, a) : a; };
	const float a = absf(x), b = absf(y);
	return a > b ? SimMath::addf32(a, SimMath::mulf32(b, 0.25f)) : SimMath::addf32(b, SimMath::mulf32(a, 0.25f));
}

inline float lengthEstimate3D(float x, float y, float z)
{
	return lengthEstimate2D(lengthEstimate2D(x, y), z);
}
