// OpenBFME. GPL-3.0.
//
// Battle lines (Enhanced only, not retail: docs/BATTLE-LINES.md): the places of a selection along a front the player drew. The client's preview and the order's
// execution call the same function, so the units go where the preview stood.
#pragma once

#include "Common/INIDataTypes.h"

#include <string>
#include <vector>

class FormationAssistant;
class GameLogic;

class BattleLine
{
public:
	enum Shape
	{
		SHAPE_LINE = 0,  ///< everyone side by side
		SHAPE_RANKS = 1, ///< fighters in front, archers behind them, siege engines and the unarmed last
		SHAPE_WINGS = 2, ///< ranks, with the cavalry on both ends of the front
		SHAPE_COUNT = 3
	};
	struct Place
	{
		unsigned object = 0;
		Coord3D position{};           ///< the destination of the object
		int files = 0;                ///< the files a battalion stands in; 0: it keeps its own formation
		std::string preview;          ///< the preview object of FormationAssistant.ini
		std::vector<Coord2D> figures; ///< a battalion's soldiers from `position`, unturned (x forward)
	};
	static constexpr float kMinWidth = 1.0f, kMaxWidth = 100000.0f;
	static constexpr int kMinFiles = 3; ///< the narrowest battalion

	static bool validShape(int shape) { return shape >= 0 && shape < SHAPE_COUNT; }
	static bool validWidth(float width) { return width >= kMinWidth && width <= kMaxWidth; } // false for a NaN
	static const char *shapeName(int shape);

	// `middle` is the middle of the front, `angle` the facing. The first row stands with its front on the line, the others behind it.
	static std::vector<Place> arrange(GameLogic &logic, const FormationAssistant &data, const std::vector<unsigned> &ids, const Coord3D &middle, float angle,
		float width, int shape);
};
