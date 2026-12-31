// OpenBFME. GPL-3.0.
#pragma once

#include "GameEngineDevice/W3DDevice/GameClient/W3DTaintMask.h"
#include "GameLogic/System/TaintManager.h"

#include <memory>

// Sample only at the completed-tick boundary. RW 0x4735AB writes individual cell changes
// to the display. Here a changed grid gets a fresh immutable view, shared until the next paint.
inline std::shared_ptr<const TaintView> captureTerrainTaint(const TaintManager &grid, const std::shared_ptr<const TaintView> &previous)
{
	if (!grid.anyNonDefault())
	{
		return nullptr;
	}
	if (previous && previous->taintVersion == grid.displayVersion())
	{
		return previous;
	}
	auto view = std::make_shared<TaintView>();
	view->taintVersion = grid.displayVersion();
	view->countX = grid.width();
	view->countY = grid.height();
	view->originX = grid.region().loX;
	view->originY = grid.region().loY;
	view->cellSize = grid.cellSize();
	view->values.reserve((size_t)grid.width() * (size_t)grid.height());
	for (int y = 0; y < grid.height(); ++y)
	{
		for (int x = 0; x < grid.width(); ++x)
		{
			view->values.push_back(grid.cellAt(x, y)->kind);
		}
	}
	// TheFireLogicSystem is separate (S-191). RW 0x497F60 returns white without it.
	view->fireTypes.assign(view->values.size(), 0);
	return view;
}
