// OpenBFME. GPL-3.0.
//
// AIBuildSites (Commander v2; OpenBFME, not a port): where to put a building. The ground a farm could claim is counted as the placement preview shows it to a human
// (TerrainResourceClaimView: unexplored ground counts for nothing, an enemy's claim in the fog is not seen), for a whole area at once.
//
// BFME1 is left out (skirmish offers no commander there): its GameData has no TerrainResourceCellSize, a cell of 1.0 stands in (S-5017), and its farms need no ground.
// With its data no site is found.
//
// No simulation state. Integers: distances in world units, ground in per mille of the full disc.

#pragma once

#include "Common/INIDataTypes.h"

#include <functional>
#include <vector>

class GameLogic;
class Player;

class AIBuildSites
{
public:
	struct Site
	{
		Coord3D place{};
		int ground = 0; ///< per mille of the disc that can still be claimed there
		int worth = 0;
	};

	// the claimable ground within `reach` of `centre`, as `player` sees it now
	AIBuildSites(const GameLogic &logic, const Player &player, const Coord3D &centre, int reach);

	struct Shape ///< a disc in cells
	{
		std::vector<int> half; ///< per row, top to bottom: how far it goes to each side
		int cells = 0;
	};
	Shape shapeOf(float radius) const;
	int groundAt(float x, float y, const Shape &shape) const;
	// the `keep` best places on a lattice of `step`, best first; `worth` rates one (0 and less: no). `radius` is the disc the ground is counted in
	std::vector<Site> best(float radius, int step, size_t keep, const std::function<int(const Coord3D &place, int ground)> &worth) const;

private:
	int freeInRow(int y, int x0, int x1) const; ///< cells x0 .. x1 of row y, both included

	int m_left = 0, m_top = 0, m_wide = 0, m_high = 0; ///< the area in cells of the claim grid
	float m_cell = 0.0f, m_originX = 0.0f, m_originY = 0.0f;
	float m_maxX = 0.0f, m_maxY = 0.0f;
	Coord3D m_centre{};
	int m_reach = 0;
	std::vector<int> m_sums; ///< (wide + 1) per row: the claimable cells left of each
};
