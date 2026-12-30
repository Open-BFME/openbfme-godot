// OpenBFME. GPL-3.0. See AIBuildSites.h (Commander v2; not a port).

#include "GameLogic/SkirmishAI/AIBuildSites.h"

#include "Common/Thing/ThingFactory.h"
#include "Common/Player.h"
#include "GameClient/TerrainResourceFeedback.h"
#include "GameLogic/Economy.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/SimMath.h"

#include <algorithm>

namespace
{
int rootOf(int square) // the largest r with r * r <= square
{
	int r = 0;
	for (int bit = 1 << 15; bit > 0; bit >>= 1)
	{
		if ((r + bit) * (r + bit) <= square)
		{
			r += bit;
		}
	}
	return r;
}

int cellOf(float at, float origin, float cell)
{
	return SimMath::floorToInt(SimMath::addf32(SimMath::divf32(SimMath::subf32(at, origin), cell), 0.5f));
}
} // namespace

AIBuildSites::AIBuildSites(const GameLogic &logic, const Player &player, const Coord3D &centre, int reach) : m_centre(centre), m_reach(reach)
{
	const TerrainResourceManager &grid = logic.economy().resources();
	if (logic.things().bfme1Data() || !grid.hasGrid() || !logic.terrain() || !logic.terrain()->getLargestExtent(m_maxX, m_maxY))
	{
		return;
	}
	m_cell = grid.cellSize();
	m_originX = grid.originX();
	m_originY = grid.originY();
	const int cells = SimMath::ceilToInt(SimMath::divf32((float)reach, m_cell)) + SimMath::ceilToInt(SimMath::divf32(grid.largestRadius(), m_cell));
	const int cx = cellOf(centre.x, m_originX, m_cell), cy = cellOf(centre.y, m_originY, m_cell);
	m_left = std::max(0, cx - cells);
	m_top = std::max(0, cy - cells);
	m_wide = std::max(0, std::min(grid.width(), cx + cells + 1) - m_left);
	m_high = std::max(0, std::min(grid.height(), cy + cells + 1) - m_top);
	m_sums.assign((size_t)(m_wide + 1) * (size_t)m_high, 0);
	for (int y = 0; y < m_high; ++y)
	{
		int *row = &m_sums[(size_t)y * (size_t)(m_wide + 1)];
		for (int x = 0; x < m_wide; ++x)
		{
			row[x + 1] = row[x] + (TerrainResourceClaimView::claimable(logic, m_left + x, m_top + y, 0u, INVALID_ID, false, player.getPlayerIndex()) ? 1 : 0);
		}
	}
}

int AIBuildSites::freeInRow(int y, int x0, int x1) const
{
	const int row = y - m_top, from = std::max(0, x0 - m_left), to = std::min(m_wide, x1 + 1 - m_left);
	if (row < 0 || row >= m_high || from >= to)
	{
		return 0;
	}
	const int *sums = &m_sums[(size_t)row * (size_t)(m_wide + 1)];
	return sums[to] - sums[from];
}

AIBuildSites::Shape AIBuildSites::shapeOf(float radius) const
{
	Shape shape;
	const int r = m_sums.empty() || !(radius > 0.0f) ? -1 : SimMath::ceilToInt(SimMath::divf32(radius, m_cell));
	for (int dy = -r; dy <= r; ++dy)
	{
		shape.half.push_back(rootOf(r * r - dy * dy));
		shape.cells += 2 * shape.half.back() + 1;
	}
	return shape;
}

int AIBuildSites::groundAt(float x, float y, const Shape &shape) const
{
	if (shape.cells == 0)
	{
		return 0;
	}
	const int cx = cellOf(x, m_originX, m_cell), cy = cellOf(y, m_originY, m_cell), r = (int)shape.half.size() / 2;
	int open = 0;
	for (int dy = -r; dy <= r; ++dy)
	{
		const int half = shape.half[(size_t)(dy + r)];
		open += freeInRow(cy + dy, cx - half, cx + half);
	}
	return open * 1000 / shape.cells;
}

std::vector<AIBuildSites::Site> AIBuildSites::best(float radius, int step, size_t keep, const std::function<int(const Coord3D &place, int ground)> &worth) const
{
	std::vector<Site> sites;
	if (m_sums.empty())
	{
		return sites; // no farm grid, no terrain or BFME1: also not the corner of the map
	}
	const Shape shape = shapeOf(radius);
	const int cx = SimMath::truncToInt32(m_centre.x), cy = SimMath::truncToInt32(m_centre.y), rows = m_reach / step;
	for (int iy = -rows; iy <= rows; ++iy)
	{
		for (int ix = -rows; ix <= rows; ++ix)
		{
			const int x = cx + ix * step, y = cy + iy * step;
			if (ix * ix + iy * iy > rows * rows || x < 0 || y < 0 || (float)x > m_maxX || (float)y > m_maxY)
			{
				continue;
			}
			Site s;
			s.place = Coord3D{ (float)x, (float)y, 0.0f };
			s.ground = groundAt(s.place.x, s.place.y, shape);
			s.worth = worth(s.place, s.ground);
			if (s.worth > 0)
			{
				sites.push_back(s);
			}
		}
	}
	const size_t n = std::min(keep, sites.size());
	std::stable_sort(sites.begin(), sites.end(), [](const Site &a, const Site &b) { return a.worth > b.worth; });
	sites.resize(n);
	return sites;
}
