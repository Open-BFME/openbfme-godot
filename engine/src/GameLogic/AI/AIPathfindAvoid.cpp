// OpenBFME. GPL-3.0.
//
// Enhanced only (docs/UBER.md, AVOID): a unit on its path goes around the units of its own side and of neutrals instead of through them. An intentional
// divergence: RotWK's collision answer RW 0x66E233 returns for everything but an enemy (RW 0x66E2CB), so allied units pass through each other.
//
// The other units are read from the pathfinder's position cells (each ground unit's turned footprint, RW 0x8E231B), which are saved and hashed, so the answer is
// the same on every peer and after a load.

#include "GameLogic/AI/AIPathfind.h"

#include "GameLogic/SimMath.h"

#include <algorithm>
#include <queue>

namespace
{
const float kSample = 20.0f;   // the distance between the places looked at along a line
const int kGrid = 49;          // the detour's grid: 49 x 49 points around the unit ...
const float kSpacing = 20.0f;  // ... 20 apart
const int kMaxPoints = 1200;   // ... of which a search visits this many at most
const int kDx[8] = { 1, 1, 0, -1, -1, -1, 0, 1 }, kDy[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };

float headingOf(const Coord3D &a, const Coord3D &b)
{
	return (float)SimMath::atan2d(SimMath::subf32(b.y, a.y), SimMath::subf32(b.x, a.x));
}

float distance2D(const Coord3D &a, const Coord3D &b)
{
	return SimMath::length2d(SimMath::subf32(b.x, a.x), SimMath::subf32(b.y, a.y));
}
} // namespace

int Pathfinder::avoidedCells(const PathfindObject &obj, const Coord3D &pos, float angle, const std::function<bool(const PathfindObject &)> &avoids)
{
	const ICoord2D cell = cellOfPosition(obj, pos);
	std::vector<ICoord2D> &cells = m_avoidCells;
	footprintCells(obj, cell, obj.isKindOf(PK_LARGE_RECTANGLE_PATHFIND) ? headingCode(angle) : 0, cells);
	const bool horde = obj.isKindOf(PK_HORDE);
	int n = 0;
	for (const ICoord2D &c : cells)
	{
		const PathfindCell *at = getCell(obj.getLayer(), c.x, c.y);
		if (!at)
		{
			continue;
		}
		bool taken = false;
		PathfindObjectID blocker = PATHFIND_INVALID_ID;
		for (PathfindOccupantKind kind : { OCC_POSITION, OCC_HORDE_POSITION })
		{
			if (kind == OCC_HORDE_POSITION && !horde)
			{
				continue; // a horde's box is for other hordes; a single unit goes around its soldiers
			}
			for (const PathfindOccupant *node = at->occupants(kind); node && !taken; node = node->next)
			{
				const PathfindObject *o = node->owner != obj.getID() && m_world ? m_world->findObjectByID(node->owner) : nullptr;
				taken = o && avoids(*o);
				blocker = node->owner;
			}
		}
		if (taken && n++ == 0)
		{
			m_avoidBlocker = blocker;
		}
	}
	return n;
}

int Pathfinder::footprintCellCount(const PathfindObject &obj, const Coord3D &pos, float angle)
{
	footprintCells(obj, cellOfPosition(obj, pos), obj.isKindOf(PK_LARGE_RECTANGLE_PATHFIND) ? headingCode(angle) : 0, m_avoidCells);
	return (int)m_avoidCells.size();
}

float Pathfinder::lookAhead(const PathfindObject &obj, float speed)
{
	// a large unit turns within about its own length
	return obj.isKindOf(PK_LARGE_RECTANGLE_PATHFIND) ? SimMath::addf32(SimMath::mulf32(obj.getGeometry().majorRadius, 2.0f), SimMath::mulf32(speed, 2.0f))
													 : SimMath::addf32(SimMath::mulf32(speed, 4.0f), 20.0f);
}

bool Pathfinder::lineAvoids(const PathfindObject &obj, const PathfindLocomotorInfo &loco, const Coord3D &a, const Coord3D &b, int allowed,
	const std::function<bool(const PathfindObject &)> &avoids)
{
	// nothing blocks a line and nobody stands beyond the edge of the map: a way around never leaves it (one that starts out there may come in)
	const auto onMap = [&](const Coord3D &p) {
		const ICoord2D c = cellOfPosition(obj, p);
		return c.x >= m_logicalExtent.lo.x && c.y >= m_logicalExtent.lo.y && c.x <= m_logicalExtent.hi.x && c.y <= m_logicalExtent.hi.y;
	};
	if (onMap(a) && !onMap(b))
	{
		return false;
	}
	if (isLineBlocked(&obj, loco.validSurfaces, obj.getLayer(), a, b))
	{
		return false;
	}
	const float length = distance2D(a, b), angle = headingOf(a, b);
	const int steps = 1 + SimMath::truncToInt32(SimMath::divf32(length, kSample));
	for (int i = 1; i <= steps; ++i)
	{
		const float t = SimMath::divf32((float)i, (float)steps);
		const Coord3D p{ SimMath::addf32(a.x, SimMath::mulf32(SimMath::subf32(b.x, a.x), t)), SimMath::addf32(a.y, SimMath::mulf32(SimMath::subf32(b.y, a.y), t)), a.z };
		if (avoidedCells(obj, p, angle, avoids) > allowed)
		{
			return false;
		}
	}
	return true;
}

Path *Pathfinder::detour(const PathfindObject &obj, const PathfindLocomotorInfo &loco, const Coord3D &to, int allowed,
	const std::function<bool(const PathfindObject &)> &avoids)
{
	const Coord3D from = obj.getPosition();
	const int middle = kGrid / 2;
	const auto at = [&](int i) {
		return Coord3D{ SimMath::addf32(from.x, SimMath::mulf32((float)(i % kGrid - middle), kSpacing)), SimMath::addf32(from.y, SimMath::mulf32((float)(i / kGrid - middle), kSpacing)), from.z };
	};
	struct Point
	{
		int cost = 0x7fffffff, parent = -1;
		bool done = false;
	};
	std::vector<Point> points((size_t)(kGrid * kGrid));
	struct Open
	{
		int total, index;
		bool operator<(const Open &o) const { return total != o.total ? total > o.total : index > o.index; } // the cheapest, then the lowest index
	};
	std::priority_queue<Open> open;
	const auto left = [&](const Coord3D &p) { return SimMath::truncToInt32(SimMath::divf32(distance2D(p, to), 2.0f)); }; // 10 a step of 20
	const int start = middle * kGrid + middle;
	points[(size_t)start].cost = 0;
	open.push({ left(from), start });
	int visited = 0, last = -1;
	while (!open.empty() && visited < kMaxPoints)
	{
		const int c = open.top().index;
		open.pop();
		if (points[(size_t)c].done)
		{
			continue;
		}
		points[(size_t)c].done = true;
		++visited;
		const Coord3D p = at(c);
		if (distance2D(p, to) < SimMath::mulf32(kSpacing, 1.5f) && (c == start || lineAvoids(obj, loco, p, to, allowed, avoids)))
		{
			last = c;
			break;
		}
		for (int d = 0; d < 8; ++d)
		{
			const int x = c % kGrid + kDx[d], y = c / kGrid + kDy[d], n = y * kGrid + x;
			if (x < 0 || y < 0 || x >= kGrid || y >= kGrid || points[(size_t)n].done)
			{
				continue;
			}
			const Coord3D q = at(n);
			// a little dearer on the left of the way there, so two units that meet head on both take their own right
			const float side = SimMath::subf32(SimMath::mulf32(SimMath::subf32(to.x, from.x), SimMath::subf32(q.y, from.y)),
				SimMath::mulf32(SimMath::subf32(to.y, from.y), SimMath::subf32(q.x, from.x)));
			const int cost = points[(size_t)c].cost + (d % 2 ? 14 : 10) + (side > 0.0f ? 2 : 0);
			if (cost >= points[(size_t)n].cost || !lineAvoids(obj, loco, p, q, allowed, avoids))
			{
				continue;
			}
			points[(size_t)n].cost = cost;
			points[(size_t)n].parent = c;
			open.push({ cost + left(q), n });
		}
	}
	if (last < 0)
	{
		return nullptr;
	}
	std::vector<Coord3D> way{ to };
	for (int i = last; i >= 0; i = points[(size_t)i].parent)
	{
		way.push_back(at(i));
	}
	way.back() = from;
	std::reverse(way.begin(), way.end());
	// the corners a straight line can leave out
	std::vector<Coord3D> corners{ from };
	for (size_t i = 0; i + 1 < way.size();)
	{
		size_t j = way.size() - 1;
		while (j > i + 1 && !lineAvoids(obj, loco, way[i], way[j], allowed, avoids))
		{
			--j;
		}
		corners.push_back(way[j]);
		i = j;
	}
	Path *path = new Path(m_uberLimits);
	path->setWaypointSource(this);
	for (size_t i = corners.size(); i-- > 0;)
	{
		path->prependNode(&corners[i], obj.getLayer());
	}
	path->markOptimized();
	return path;
}

Pathfinder::Avoidance Pathfinder::goAround(const PathfindObject &obj, const PathfindLocomotorInfo &loco, float speed, Path &path, bool mayDetour,
	const std::function<bool(const PathfindObject &)> &avoids, const std::function<bool(const PathfindObject &)> &avoidsFar, int mayShare)
{
	const Coord3D pos = obj.getPosition();
	// units that overlap already may move apart: only a place that overlaps more than here is refused
	const int here = avoidedCells(obj, pos, obj.getOrientation(), avoids);
	PathfindObjectID soonBlocker = PATHFIND_INVALID_ID;
	const float reach = lookAhead(obj, speed);
	Coord3D before = pos;
	bool blockedSoon = false, blocked = false;
	const auto next = [&](float ahead, Coord3D &p, float &angle) {
		p = path.computePointAhead(ahead).position;
		if (distance2D(before, p) < 1.0f)
		{
			return false; // the path's end
		}
		angle = headingOf(before, p);
		before = p;
		return true;
	};
	float ahead = SimMath::mulf32(speed, 1.5f), angle = 0.0f;
	Coord3D p;
	for (bool first = true; ahead < reach && next(ahead, p, angle); ahead = SimMath::addf32(ahead, kSample), first = false)
	{
		if (first && avoidedCells(obj, p, angle, avoids) > (here > mayShare ? here : mayShare))
		{
			blockedSoon = true;
			soonBlocker = m_avoidBlocker;
		}
		if (avoidedCells(obj, p, angle, avoidsFar) > here)
		{
			blocked = true;
			break;
		}
	}
	if (blocked && mayDetour)
	{
		// back onto the path at the first free place behind the others
		const float end = SimMath::addf32(ahead, SimMath::mulf32(kSpacing, (float)(kGrid / 2)));
		for (ahead = SimMath::addf32(ahead, kSample); ahead < end && next(ahead, p, angle); ahead = SimMath::addf32(ahead, kSample))
		{
			if (avoidedCells(obj, p, angle, avoidsFar) > here)
			{
				continue;
			}
			if (Path *way = detour(obj, loco, p, here, avoidsFar))
			{
				path.splicePatch(way);
				return AVOID_DETOUR;
			}
			break;
		}
	}
	m_avoidBlocker = soonBlocker;
	return blockedSoon ? AVOID_WAIT : AVOID_CLEAR;
}
