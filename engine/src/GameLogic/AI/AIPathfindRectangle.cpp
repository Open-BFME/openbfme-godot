// OpenBFME. GPL-3.0. See AIPathfindRect.h for the target facts.

#include "GameLogic/AI/AIPathfindRectangle.h"
#include "GameLogic/AI/AIPathfindRect.h"

#include <limits>

int PathfindRectangle::fill(const ICoord2D &cell, int width, int height, float angle, const std::function<int(int, int)> &visit)
{
	return PathfindRect::rectangle(cell.x, cell.y, width, height, angle, visit);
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
	std::array<int, 4> xs, ys;
	PathfindRect::corners(high.x, high.y, width, height, angle, xs, ys);
	for (int y : ys) down = std::min(down, y); // the polygon's top row is clamped at zero
	if (down < 0) return false;
	if (angle != 0.0f)
	{
		// Each x depends only on the centre's x, and each y only on its y.
		// The diagonal therefore tests every coordinate on both axes.
		for (int d = 1; d <= std::max(left, down); ++d)
		{
			std::array<int, 4> x, y;
			PathfindRect::corners(high.x - d, high.y - d, width, height, angle, x, y);
			for (size_t k = 0; k < 4; ++k)
			{
				if (x[k] != xs[k] - d) left = std::min(left, d - 1);
				if (y[k] != ys[k] - d) down = std::min(down, d - 1);
			}
		}
	}
	const int result = PathfindRect::polygon(xs, ys, [&](int x, int y) {
		out.push_back({ x - high.x, y - high.y });
		return 0;
	}, &left);
	if (result != 0 || (!first && (left != 2 * kGoalWindow || down != 2 * kGoalWindow))) out.clear();
	if (first) *first = { kGoalWindow - left, kGoalWindow - down };
	return !out.empty();
}
