// OpenBFME. GPL-3.0.
//
// RW 0x67EF1F (BFME2 0x67EAFC), WWMath's Point_In_Triangle_2D over (x, y): the point inside the triangle or on its edges; a triangle without an area is its
// longest edge, or its one point (RW 0x67F09F). All SSE.

#pragma once

#include "Common/INIDataTypes.h" // Coord2D

bool pointInTriangle2D(const Coord2D &a, const Coord2D &b, const Coord2D &c, float x, float y);
