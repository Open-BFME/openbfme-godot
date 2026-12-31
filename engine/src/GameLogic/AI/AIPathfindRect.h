// OpenBFME. GPL-3.0.
//
// The turned rectangle of a LARGE_RECTANGLE_PATHFIND unit on the pathfinder's grid (stop S-164). Read from RotWK 2.01's instructions (caveat S-001):
//   * RW 0x6F0195 (the destination test) and RW 0x8E216E (the reservations): the same code with another callback. A 1 x 1 rectangle is its cell. Angle 0: the
//     corners (x - w / 2, y - h / 2) .. (+ w - 1, + h - 1). Otherwise the four corners around the cell's integer coordinates, turned by the angle, truncated.
//   * RW 0x6ECC06 / 0x8E1E64: the integer scan conversion of a convex polygon (8 fraction bits, both ends of a row included). Fewer than three different corners
//     (a rectangle one cell high or wide at angle 0): -1, no cell is visited; the destination test refuses the place then, the reservation holds nothing.
//     The bottom row starts from 0, not from the first corner: a first corner below all the others leaves its row out, as in retail.

#pragma once

#include "GameLogic/SimMath.h"

#include <algorithm>
#include <array>
#include <cstddef>

namespace PathfindRect
{
// RW 0x6E8190: one edge of the scan
struct Edge
{
	int x = 0, step = 0, rows = 0;
	void set(int from, int to, int height)
	{
		rows = height;
		if (height > 0)
		{
			step = ((to - from) * 256) / height;
			x = step / 2 + from * 256;
		}
	}
	void advance()
	{
		x += step;
		--rows;
	}
	int cell() const { return (x + 0x80) / 256; }
};

// visit(x, y) != 0 ends the walk with that value; 0: every cell was visited; -1: no polygon
template <class Visit> int polygon(std::array<int, 4> xs, std::array<int, 4> ys, Visit &&visit, int *leftRoom = nullptr)
{
	int n = 1;
	for (std::size_t i = 1; i < xs.size(); ++i)
	{
		if (xs[i] != xs[(std::size_t)n - 1] || ys[i] != ys[(std::size_t)n - 1])
		{
			xs[(std::size_t)n] = xs[i];
			ys[(std::size_t)n] = ys[i];
			++n;
		}
	}
	while (n > 2 && xs[0] == xs[(std::size_t)n - 1] && ys[0] == ys[(std::size_t)n - 1])
	{
		--n;
	}
	if (n < 3)
	{
		return -1;
	}
	const auto X = [&](int i) { return xs[(size_t)i]; };
	const auto Y = [&](int i) { return ys[(size_t)i]; };
	const auto before = [n](int i) { return (i ? i : n) - 1; };
	const auto after = [n](int i) { return i + 1 == n ? 0 : i + 1; };
	int top = 0, last = 0;
	bool flat = true;
	for (int i = 1; i < n; ++i)
	{
		if (Y(i) < Y(top) || (Y(i) == Y(top) && X(i) < X(top)))
		{
			top = i;
		}
		if (Y(i) > last)
		{
			last = Y(i);
		}
		flat = flat && Y(i) == Y(0);
	}
	if (flat)
	{
		return -1;
	}
	int y = Y(top);
	Edge left, right;
	left.set(X(top), X(before(top)), Y(before(top)) - y);
	int l = before(top), r = top;
	while (Y(r) == Y(after(r)))
	{
		r = after(r);
	}
	right.set(X(r), X(after(r)), Y(after(r)) - Y(r));
	r = after(r);
	// Enhanced cached footprints must prove integer translation is exact.
	if (leftRoom && (left.rows <= 0 || right.rows <= 0)) return -1;
	while (y <= last)
	{
		if (leftRoom)
		{
			// Edge::cell divides toward zero. Do not cross that discontinuity.
			if (left.x < 0 || right.x < 0) return -1;
			*leftRoom = std::min(*leftRoom, std::min(left.x, right.x) / 256);
		}
		const int end = right.cell();
		for (int x = left.cell(); x <= end; ++x)
		{
			if (const int stop = visit(x, y))
			{
				return stop;
			}
		}
		++y;
		left.advance();
		while (left.rows == 0)
		{
			const int height = Y(before(l)) - Y(l);
			if (height < 0)
			{
				break;
			}
			left.set(X(l), X(before(l)), height);
			l = before(l);
		}
		right.advance();
		while (right.rows == 0)
		{
			const int height = Y(after(r)) - Y(r);
			if (height < 0)
			{
				break;
			}
			right.set(X(r), X(after(r)), height);
			r = after(r);
		}
		if (right.rows < 0)
		{
			return 0; // RW 0x6ECEB6
		}
	}
	return 0;
}

inline void corners(int cellX, int cellY, int w, int h, float angle, std::array<int, 4> &xs, std::array<int, 4> &ys)
{
	if (angle == 0.0f)
	{
		const int x0 = cellX - w / 2, y0 = cellY - h / 2, x1 = x0 + w - 1, y1 = y0 + h - 1;
		xs = { x0, x1, x1, x0 };
		ys = { y0, y0, y1, y1 };
		return;
	}
	const float c = SimMath::cosf32(angle), s = SimMath::sinf32(angle); // fsincos, both stored
	const float x = SimMath::sseFromInt32(cellX), y = SimMath::sseFromInt32(cellY);
	const float hw = SimMath::mulf32(SimMath::sseFromInt32(w), 0.5f), hh = SimMath::mulf32(SimMath::sseFromInt32(h), 0.5f);
	const float hhs = SimMath::mulf32(hh, s), hhc = SimMath::mulf32(hh, c), hwc = SimMath::mulf32(hw, c), hws = SimMath::mulf32(hw, s);
	const float xl = SimMath::subf32(x, hwc), yt = SimMath::subf32(y, hhc);
	const auto cell = [](float v) { return SimMath::truncToInt32(v); };
	xs = { cell(SimMath::addf32(hhs, xl)), cell(SimMath::addf32(SimMath::addf32(hhs, hwc), x)), cell(SimMath::subf32(SimMath::addf32(hwc, x), hhs)),
	                   cell(SimMath::subf32(xl, hhs)) };
	ys = { cell(SimMath::subf32(yt, hws)), cell(SimMath::addf32(hws, yt)), cell(SimMath::addf32(SimMath::addf32(hws, hhc), y)),
			cell(SimMath::subf32(SimMath::addf32(hhc, y), hws)) };
}

template <class Visit> int rectangle(int cellX, int cellY, int w, int h, float angle, Visit &&visit)
{
	w = w < 1 ? 1 : w;
	h = h < 1 ? 1 : h;
	if (w == 1 && h == 1)
	{
		return visit(cellX, cellY);
	}
	std::array<int, 4> xs, ys;
	corners(cellX, cellY, w, h, angle, xs, ys);
	return polygon(xs, ys, visit);
}
} // namespace PathfindRect
