// OpenBFME. GPL-3.0.
//
// The cells a LARGE_RECTANGLE_PATHFIND unit (ships, siege engines, hordes) covers when it is turned: the rectangle's corners and the polygon fill.
//
// TARGET FACTS (RotWK game.dat; BFME2 1.06 game.dat has the same bytes but for addresses):
//   * RW 0x8E216E (BFME2 0x8DDDA4), for the reservations of RW 0x8E231B, and RW 0x6F0195 (BFME2 0x6EED80), for checkDestination RW 0x6F1584: a 1 x 1
//     rectangle is its cell; angle 0 gives the corners cell - size / 2 and that + size - 1; any other angle turns the half sizes by fsincos of the angle (single
//     precision sums, truncated to cells) in the order (-w, -h), (+w, -h), (+w, +h), (-w, +h);
//   * RW 0x8E1E64 (BFME2 0x8DDA9A) and its copy RW 0x6ECC06 fill that polygon by rows with two edges in 1/256 cells (RW 0x6E8190), both ends of a row included.
//     Fewer than three different corners fill nothing and answer -1. The highest row starts at 0 and skips the first corner, as read.
// INFERENCE: fsincos is the deterministic sine and cosine of SimMath (S-167).

#pragma once

#include "GameLogic/AI/AIPathfind.h"

#include <functional>
#include <vector>

namespace PathfindRectangle
{
// Visits the covered cells row by row (x, y); a visitor that answers non-zero ends the walk. Answers that value, 0 after a full walk, -1 when the corners
// fall together. Cells off the map are the visitor's to skip (RW: no cell, no call)
int fill(const ICoord2D &cell, int width, int height, float angle, const std::function<int(int, int)> &visit);

// Enhanced only. The offsets apply to centres within this window.
// Passing first also accepts a partial window, from the returned x and y
// offsets through +kGoalWindow inclusive. Else require the whole window.
constexpr int kGoalWindow = 50;
bool translatedCells(const ICoord2D &cell, int width, int height, float angle, std::vector<ICoord2D> &out, ICoord2D *first = nullptr);
} // namespace PathfindRectangle
