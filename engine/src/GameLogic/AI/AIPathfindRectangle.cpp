// OpenBFME. GPL-3.0. See AIPathfindRectangle.h for the target facts.

#include "GameLogic/AI/AIPathfindRectangle.h"

#include "GameLogic/SimMath.h"

namespace
{
// RW 0x6E8190: an edge walked upwards from (x0) to (x1) over `rows` rows, x in 1/256 cells
struct Edge
{
	int x = 0;
	int step = 0;
	int rows = 0;
	void set(int x0, int x1, int count)
	{
		rows = count;
		if (count > 0)
		{
			step = (x1 - x0) * 256 / count;
			x = step / 2 + x0 * 256;
		}
	}
	void next()
	{
		x += step;
		--rows;
	}
	int column() const { return (x + 128) / 256; } // idiv: towards zero
};

// RW 0x8E1E64 / 0x6ECC06
int fillPolygon(int *xs, int *ys, int n, const std::function<int(int, int)> &visit)
{
	int kept = 1;
	for (int i = 1; i < n; ++i)
	{
		if (xs[i] != xs[kept - 1] || ys[i] != ys[kept - 1])
		{
			xs[kept] = xs[i];
			ys[kept] = ys[i];
			++kept;
		}
	}
	while (kept > 2 && xs[0] == xs[kept - 1] && ys[0] == ys[kept - 1])
	{
		--kept;
	}
	if (kept < 3)
	{
		return -1;
	}
	int lowest = 0, top = 0;
	bool flat = true;
	for (int i = 1; i < kept; ++i)
	{
		if (ys[i] < ys[lowest] || (ys[i] == ys[lowest] && xs[i] < xs[lowest]))
		{
			lowest = i;
		}
		if (ys[i] > top)
		{
			top = ys[i];
		}
		flat = flat && ys[i] == ys[0];
	}
	if (flat)
	{
		return -1; // three corners on one row: RW never leaves the loop that looks for the right edge. No rectangle gives them
	}
	const auto before = [kept](int i) { return i > 0 ? i - 1 : kept - 1; };
	const auto after = [kept](int i) { return i + 1 < kept ? i + 1 : 0; };
	int y = ys[lowest];
	Edge left, right;
	int leftAt = before(lowest);
	left.set(xs[lowest], xs[leftAt], ys[leftAt] - y);
	int rightAt = lowest;
	while (ys[rightAt] == ys[after(rightAt)])
	{
		rightAt = after(rightAt);
	}
	right.set(xs[rightAt], xs[after(rightAt)], ys[after(rightAt)] - ys[rightAt]);
	rightAt = after(rightAt);
	while (y <= top)
	{
		const int last = right.column();
		for (int x = left.column(); x <= last; ++x)
		{
			if (const int answer = visit(x, y))
			{
				return answer;
			}
		}
		++y;
		left.next();
		while (left.rows == 0)
		{
			const int to = before(leftAt);
			const int rows = ys[to] - ys[leftAt];
			if (rows < 0)
			{
				break;
			}
			left.set(xs[leftAt], xs[to], rows);
			leftAt = to;
		}
		right.next();
		while (right.rows == 0)
		{
			const int to = after(rightAt);
			const int rows = ys[to] - ys[rightAt];
			if (rows < 0)
			{
				break;
			}
			right.set(xs[rightAt], xs[to], rows);
			rightAt = to;
		}
	}
	return 0;
}
} // namespace

int PathfindRectangle::fill(const ICoord2D &cell, int width, int height, float angle, const std::function<int(int, int)> &visit)
{
	// a side below one cell: RW walks edges it never set (uninitialised); the port takes one cell
	width = width < 1 ? 1 : width;
	height = height < 1 ? 1 : height;
	if (width == 1 && height == 1)
	{
		return visit(cell.x, cell.y);
	}
	int xs[4], ys[4];
	if (angle == 0.0f)
	{
		const int x0 = cell.x - width / 2, y0 = cell.y - height / 2;
		const int x1 = x0 + width - 1, y1 = y0 + height - 1;
		xs[0] = xs[3] = x0;
		xs[1] = xs[2] = x1;
		ys[0] = ys[1] = y0;
		ys[2] = ys[3] = y1;
	}
	else
	{
		using namespace SimMath;
		const float c = cosDet(angle), s = sinDet(angle);
		const float cx = (float)cell.x, cy = (float)cell.y;
		const float halfW = mulf32((float)width, 0.5f), halfH = mulf32((float)height, 0.5f);
		const float hs = mulf32(halfH, s), hc = mulf32(halfH, c), wc = mulf32(halfW, c), ws = mulf32(halfW, s);
		// the sums in RW's order (RW 0x8E221E .. 0x8E229F)
		const float west = subf32(cx, wc), south = subf32(cy, hc);
		xs[0] = truncToInt32(addf32(hs, west));
		ys[0] = truncToInt32(subf32(south, ws));
		xs[1] = truncToInt32(addf32(addf32(hs, wc), cx));
		ys[1] = truncToInt32(addf32(ws, south));
		xs[2] = truncToInt32(subf32(addf32(wc, cx), hs));
		ys[2] = truncToInt32(addf32(addf32(ws, hc), cy));
		xs[3] = truncToInt32(subf32(west, hs));
		ys[3] = truncToInt32(subf32(addf32(hc, cy), ws));
	}
	return fillPolygon(xs, ys, 4, visit);
}
