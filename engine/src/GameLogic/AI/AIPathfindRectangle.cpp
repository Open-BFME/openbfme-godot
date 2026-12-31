// OpenBFME. GPL-3.0. See AIPathfindRectangle.h for the target facts.

#include "GameLogic/AI/AIPathfindRectangle.h"

#include "GameLogic/SimMath.h"

#include <algorithm>
#include <limits>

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
int fillPolygon(int *xs, int *ys, int n, const std::function<int(int, int)> &visit, int *leftRoom = nullptr)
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
	// A translated footprint needs both edges initialised. The normal walk
	// still follows the original fill for a degenerate rectangle.
	if (leftRoom && (left.rows <= 0 || right.rows <= 0)) return -1;
	while (y <= top)
	{
		// Edge::column divides toward zero. Never translate a row across
		// that discontinuity, including the last step past a sloped edge.
		if (leftRoom)
		{
			if (left.x < 0 || right.x < 0) return -1;
			*leftRoom = std::min(*leftRoom, std::min(left.x, right.x) / 256);
		}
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

void corners(const ICoord2D &cell, int width, int height, float angle, int *xs, int *ys)
{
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
	corners(cell, width, height, angle, xs, ys);
	return fillPolygon(xs, ys, 4, visit);
}

// Enhanced only. A rotated corner can round differently even one cell
// away. Start at the high end of the search window and prove how far
// each axis can shift back. A change near zero then only costs the
// original polygon walk for the affected rows or columns.
bool PathfindRectangle::translatedCells(const ICoord2D &cell, int width, int height, float angle, std::vector<ICoord2D> &out, ICoord2D *first)
{
	out.clear();
	// Bound scratch and leave room for the shifted corners and the last
	// edge steps, in 1/256 cells. Larger shapes use the ordinary fill.
	constexpr int kMaxCell = std::numeric_limits<int>::max() / 256 - 8 * kGoalWindow;
	if (width < 1 || height < 1 || width > 2 * kGoalWindow || height > 2 * kGoalWindow ||
		cell.x < 0 || cell.y < 0 || cell.x > kMaxCell || cell.y > kMaxCell) return false;
	if (width == 1 && height == 1)
	{
		if (first) *first = { -kGoalWindow, -kGoalWindow };
		out.push_back({ 0, 0 });
		return true;
	}
	const ICoord2D high{ cell.x + kGoalWindow, cell.y + kGoalWindow };
	int left = 2 * kGoalWindow, down = 2 * kGoalWindow;
	int xs[4], ys[4];
	corners(high, width, height, angle, xs, ys);
	for (int y : ys) down = std::min(down, y); // the polygon's top row is clamped at zero
	if (down < 0) return false;
	if (angle != 0.0f)
	{
		// Each x depends only on the centre's x, and each y only on its y.
		// The diagonal therefore tests every coordinate on both axes.
		for (int d = 1; d <= std::max(left, down); ++d)
		{
			int x[4], y[4];
			corners({ high.x - d, high.y - d }, width, height, angle, x, y);
			for (int k = 0; k < 4; ++k)
			{
				if (x[k] != xs[k] - d) left = std::min(left, d - 1);
				if (y[k] != ys[k] - d) down = std::min(down, d - 1);
			}
		}
	}
	const int result = fillPolygon(xs, ys, 4, [&](int x, int y) {
		out.push_back({ x - high.x, y - high.y });
		return 0;
	}, &left);
	if (result != 0 || (!first && (left != 2 * kGoalWindow || down != 2 * kGoalWindow))) out.clear();
	if (first) *first = { kGoalWindow - left, kGoalWindow - down };
	return !out.empty();
}
