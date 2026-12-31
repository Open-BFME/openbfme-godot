// OpenBFME. GPL-3.0.
// Presentation only. Sample the rotated DynamicDecal footprint on the same ground as the scorch below it.
#pragma once

#include "Common/MapObject.h"
#include "GameClient/FXList.h"

#include <algorithm>
#include <cmath>

// A single quad can sink under a ridge, hiding its centre. Use an even number of cells so the impact itself is always
// sampled, roughly one step per height-map cell. Bound the mesh cost for oversized effects (also supplied by mods).
template <class Height, class Vertex, class Triangle>
void BuildFXDecalGrid(const FXDecalDesc &d, Height height, Vertex vertex, Triangle triangle)
{
	if (!(d.size > 0.0f))
	{
		return;
	}
	const int cells = 2 * (int)std::ceil(std::clamp(d.size * 0.5f / MAP_XY_FACTOR, 1.0f, 8.0f));
	const float c = std::cos(d.yaw), s = std::sin(d.yaw);
	for (int j = 0; j <= cells; ++j)
	{
		const float v = (float)j / (float)cells;
		const float ly = (v - 0.5f) * d.size;
		for (int i = 0; i <= cells; ++i)
		{
			const float u = (float)i / (float)cells;
			const float lx = (u - 0.5f) * d.size;
			const float x = d.position.x + lx * c - ly * s;
			const float y = d.position.y + lx * s + ly * c;
			vertex(Coord3D{ x, y, height(x, y) + 1.0f }, u, v);
			if (i && j)
			{
				const int end = j * (cells + 1) + i;
				const int start = end - cells - 2;
				triangle(start, start + 1, end);
				triangle(start, end, end - 1);
			}
		}
	}
}
