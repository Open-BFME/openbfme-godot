// OpenBFME. GPL-3.0. See AIPathfindRect.h for the target facts.

#include "GameLogic/AI/AIPathfindRectangle.h"
#include "GameLogic/AI/AIPathfindRect.h"

int PathfindRectangle::fill(const ICoord2D &cell, int width, int height, float angle, const std::function<int(int, int)> &visit)
{
	return PathfindRect::rectangle(cell.x, cell.y, width, height, angle, visit);
}
