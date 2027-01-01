// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
// See GameLogic/Map/TerrainLogic.h for sources and the numeric-facade note.

#include "GameLogic/Map/TerrainLogic.h"

#include "Common/NumericState.h"
#include "GameLogic/SimMath.h"
#include "Libraries/WWVegas/WWMath/quat.h"

#include <algorithm>
#include <cmath>

namespace
{
const float MAP_XY_FACTOR_INV = 1.0f / MAP_XY_FACTOR;
}

std::uint16_t TerrainLogic::getClipHeight(int x, int y) const
{
	int xextent = m_map->m_width;
	int yextent = m_map->m_height;
	if (x < 0)
		x = 0;
	else if (x >= xextent)
		x = xextent - 1;
	if (y < 0)
		y = 0;
	else if (y >= yextent)
		y = yextent - 1;
	return m_map->m_data[(size_t)(x + y * xextent)];
}

float TerrainLogic::getGroundHeight(float x, float y, Coord3D *normal) const
{
	if (!m_map || m_map->m_data.empty())
	{
		if (normal)
		{
			normal->x = 0.0f;
			normal->y = 0.0f;
			normal->z = 1.0f;
		}
		return 0;
	}

	float height;

	//	3-----2
	//  |    /|
	//  |  /  |
	//	|/    |
	//  0-----1
	float xdiv = x * MAP_XY_FACTOR_INV;
	float ydiv = y * MAP_XY_FACTOR_INV;
	float ixf = std::floor(xdiv);
	float iyf = std::floor(ydiv);
	float fx = xdiv - ixf;
	float fy = ydiv - iyf;
	int ix = SimMath::cvttss2si(ixf) + m_map->getBorderSize();
	int iy = SimMath::cvttss2si(iyf) + m_map->getBorderSize();
	int xExtent = m_map->getXExtent();

	// Check for extent-3, not extent-1: smoothed triangle points go into the next row/column of data.
	if (ix > (xExtent - 3) || iy > (m_map->getYExtent() - 3) || iy < 1 || ix < 1)
	{
		if (normal)
		{
			normal->x = 0.0f;
			normal->y = 0.0f;
			normal->z = 1.0f;
		}
		return getClipHeight(ix, iy) * MAP_HEIGHT_SCALE;
	}

	// RW 0x46A698 .. 0x46A71C (SSE): the two products first, then the corner both differences are taken from, then the scale
	const std::uint16_t *data = m_map->m_data.data();
	const int idx = ix + iy * xExtent;
	const float p0 = (float)data[idx], p2 = (float)data[idx + xExtent + 1];
	const bool upper = fy > fx;
	const float corner = (float)(upper ? data[idx + xExtent] : data[idx + 1]);
	const float along = upper ? SimMath::mulf32(SimMath::subf32(p2, corner), fx) : SimMath::mulf32(SimMath::subf32(p2, corner), fy);
	const float across = SimMath::mulf32(SimMath::subf32(p0, corner), SimMath::subf32(1.0f, upper ? fy : fx));
	height = SimMath::mulf32(SimMath::addf32(SimMath::addf32(across, along), corner), MAP_HEIGHT_SCALE); // RW 0xBDB8EC

	if (normal)
	{
		//		9		  8
		//		3-----2		7
		//	  |    /|
		//		|/    |
		//11	0-----1		6
		//		4			5
		const std::uint16_t *r0 = data + idx, *r3 = r0 + xExtent, *r4 = r0 - xExtent, *r9 = r3 + xExtent;
		// RW 0x46A72A .. 0x46A84F (x87 PC24 on the sample differences, fild): each slope = (left * (1 - fx) + right * fx), the two rows by 1 - fy and fy, times the scale
		const double ox = NumericState::pc24SubW(1.0, (double)fx), oy = NumericState::pc24SubW(1.0, (double)fy);
		auto slope = [&](int low0, int low1, int high0, int high1) {
			const double high = NumericState::pc24MulW(NumericState::pc24AddW(NumericState::pc24MulW((double)high0, ox), NumericState::pc24MulW((double)high1, (double)fx)), (double)fy);
			const double low = NumericState::pc24MulW(NumericState::pc24AddW(NumericState::pc24MulW((double)low0, ox), NumericState::pc24MulW((double)low1, (double)fx)), oy);
			return (float)NumericState::pc24MulW(NumericState::pc24AddW(low, high), (double)MAP_HEIGHT_SCALE);
		};
		const int d6 = (int)r0[2] - (int)r0[0];
		const float slopeX = slope((int)r0[1] - (int)r0[-1], d6, d6, (int)r3[2] - (int)r3[0]);
		const float slopeY = slope((int)r3[0] - (int)r4[0], (int)r9[0] - (int)r0[0], (int)r3[1] - (int)r4[1], (int)r9[1] - (int)r0[1]);
		// RW 0x46A813 .. 0x46A8C8: cross((20, 0, slopeX), (0, 20, slopeY)) = (-20 slopeX, -20 slopeY, 400), its squares y first (SSE), times WWMath::Inv_Sqrt
		constexpr float kTwoCells = 20.0f; // RW 0xBDBC6C: 2 * MAP_XY_FACTOR
		const float cx = SimMath::subf32(SimMath::mulf32(slopeY, 0.0f), SimMath::mulf32(slopeX, kTwoCells));
		const float cy = SimMath::subf32(SimMath::mulf32(slopeX, 0.0f), SimMath::mulf32(slopeY, kTwoCells));
		const float len2 = SimMath::addf32(SimMath::addf32(SimMath::mulf32(cy, cy), SimMath::mulf32(cx, cx)), 160000.0f); // RW 0xBDBC9C
		const double inv = (double)BFME2_Inverse_Sqrt(len2);
		normal->x = (float)NumericState::pc24MulW((double)cx, inv);
		normal->y = (float)NumericState::pc24MulW((double)cy, inv);
		normal->z = (float)NumericState::pc24MulW(400.0, inv); // RW 0xBDBCA0
	}
	return height;
}

bool TerrainLogic::getExtent(size_t boundary, float &maxX, float &maxY) const
{
	if (!m_map || boundary >= m_map->m_boundaries.size())
	{
		return false;
	}
	maxX = (float)m_map->m_boundaries[boundary].x * MAP_XY_FACTOR;
	maxY = (float)m_map->m_boundaries[boundary].y * MAP_XY_FACTOR;
	return true;
}

bool TerrainLogic::getLargestExtent(float &maxX, float &maxY) const
{
	if (!m_map || m_map->m_boundaries.empty())
	{
		return false;
	}
	// RW 0x4626BB .. 0x462718: cvtsi2ss of the first boundary, then each later one replaces x / y apart when its float is greater (comiss; the cell counts
	// are exact as floats, so the integers compare the same), times 10.0f
	int x = m_map->m_boundaries[0].x, y = m_map->m_boundaries[0].y;
	for (size_t i = 1; i < m_map->m_boundaries.size(); ++i)
	{
		x = std::max(x, m_map->m_boundaries[i].x);
		y = std::max(y, m_map->m_boundaries[i].y);
	}
	maxX = SimMath::mulf32((float)x, MAP_XY_FACTOR);
	maxY = SimMath::mulf32((float)y, MAP_XY_FACTOR);
	return true;
}

bool TerrainLogic::isInBoundaryNoZ(size_t boundary, const Coord3D &pos) const
{
	float maxX = 0.0f, maxY = 0.0f;
	if (!getExtent(boundary, maxX, maxY))
	{
		return false;
	}
	// RW 0x00664A4C..0x00664A74 / BFME2 0x00664C48..0x00664C70 (ZH Region3D::isInRegionNoZ): strict interior test.
	return pos.x > 0.0f && pos.x < maxX && pos.y > 0.0f && pos.y < maxY;
}

bool TerrainLogic::findClosestEdgePoint(size_t boundary, const Coord3D &closestTo, Coord3D &out) const
{
	float maxX = 0.0f, maxY = 0.0f;
	if (!getExtent(boundary, maxX, maxY) || !std::isfinite(closestTo.x) || !std::isfinite(closestTo.y))
	{
		return false;
	}
	// RW 0x0067D961..0x0067D9B1 / BFME2 0x0067D5E0 (RVA 0x0027D5E0, tier A): fld a; fsub b (x87 PC24),
	// fstp qword, MSVCR71 fabs (RW 0xA3CF8A), fstp dword; order: top (lo.y=0), right (hi.x), bottom (hi.y), left (lo.x=0).
	auto dist = [](float a, float b) { return SimMath::fstpDword(SimMath::absD(SimMath::pc24SubW((double)a, (double)b))); };
	const float distances[4] = {
		dist(closestTo.y, 0.0f),
		dist(closestTo.x, maxX),
		dist(closestTo.y, maxY),
		dist(closestTo.x, 0.0f),
	};
	float bestDistance = distances[0];
	int bestIndex = 0;
	for (int i = 1; i < 4; ++i)
	{
		if (distances[i] < bestDistance)
		{
			bestDistance = distances[i];
			bestIndex = i;
		}
	}
	Coord3D result = closestTo;
	if (bestIndex == 0)
	{
		result.y = 0.0f;
	}
	else if (bestIndex == 1)
	{
		result.x = maxX;
	}
	else if (bestIndex == 2)
	{
		result.y = maxY;
	}
	else
	{
		result.x = 0.0f;
	}
	result.z = getGroundHeight(result.x, result.y);
	out = result;
	return true;
}

bool TerrainLogic::findFarthestEdgePoint(size_t boundary, const Coord3D &farthestFrom, Coord3D &out) const
{
	float maxX = 0.0f, maxY = 0.0f;
	if (!getExtent(boundary, maxX, maxY) || !std::isfinite(farthestFrom.x) || !std::isfinite(farthestFrom.y))
	{
		return false;
	}
	// RW 0x0067DA48..0x0067DAE3 / BFME2 0x0067D6DF: mid = (hi - lo) * 0.5f (RW 0x00BD869C); comiss mid, pos; ja keeps hi, else lo (= 0).
	const float midX = SimMath::mulf32(maxX, 0.5f);
	const float midY = SimMath::mulf32(maxY, 0.5f);
	Coord3D result;
	result.x = midX > farthestFrom.x ? maxX : 0.0f;
	result.y = midY > farthestFrom.y ? maxY : 0.0f;
	result.z = getGroundHeight(result.x, result.y);
	out = result;
	return true;
}

namespace
{
// the line-of-sight walk's cell centre on one axis (SSE: cvtsi2ss, mulss 10, addss 5)
float losCellCenter(int i)
{
	return SimMath::addf32(SimMath::mulf32(SimMath::sseFromInt32(i), 10.0f), 5.0f);
}
} // namespace

int LineOfSightLayers::groundLayerOfCell(int i, int j) const
{
	return groundLayer(Coord3D{ losCellCenter(i), losCellCenter(j), 0.0f });
}

bool TerrainLogic::isClearLineOfSight(const Coord3D &pos, const Coord3D &posOther, const LineOfSightLayers *layers) const
{
	// TARGET RW 0x466289 (see the header)
	if (!m_map || m_map->m_data.empty())
	{
		return false; // RW 0x46629C: no height map
	}
	auto wrapSub = [](int a, int b) { return (int)((std::uint32_t)a - (std::uint32_t)b); };
	auto wrapAdd = [](int a, int b) { return (int)((std::uint32_t)a + (std::uint32_t)b); };
	auto crtAbs = [](int a) { return a < 0 ? (int)(0u - (std::uint32_t)a) : a; }; // RW 0xA3D6B0
	const int borderSize = m_map->m_borderSize;
	// RW 0x4662A7 .. 0x466343: fld; fmul 0.1f (RW 0xBD83D4) under PC24 (a 24-bit significand, the register's exponent range: kept wide, then
	// fstp qword); the CRT floor; fstp float; fld; fistp
	auto cellOf = [](float v) { return SimMath::fistp32((double)SimMath::fstpDword(SimMath::floorD(SimMath::pc24MulW((double)v, (double)0.1f)))); };
	const int startX = wrapAdd(cellOf(pos.x), borderSize);
	const int startY = wrapAdd(cellOf(pos.y), borderSize);
	const int endX = wrapAdd(cellOf(posOther.x), borderSize);
	const int endY = wrapAdd(cellOf(posOther.y), borderSize);
	const int deltaX = crtAbs(wrapSub(endX, startX));
	const int deltaY = crtAbs(wrapSub(endY, startY));
	int x = startX, y = startY;
	int xinc1 = endX >= startX ? 1 : -1, xinc2 = xinc1;
	int yinc1 = endY >= startY ? 1 : -1, yinc2 = yinc1;
	int den, num, numadd, numpixels;
	if (deltaX >= deltaY)
	{
		xinc1 = 0;
		yinc2 = 0;
		den = deltaX;
		num = deltaX / 2; // cdq; sub; sar
		numadd = deltaY;
		numpixels = deltaX;
	}
	else
	{
		xinc2 = 0;
		yinc1 = 0;
		den = deltaY;
		num = deltaY / 2;
		numadd = deltaX;
		numpixels = deltaY;
	}
	if (numpixels <= 0)
	{
		return true; // RW 0x466439: no step
	}
	// RW 0x4663DB .. 0x466426 (SSE): zinc = (posOther.z - pos.z) * (1.0f / numpixels)
	const float zinc = SimMath::mulf32(SimMath::subf32(posOther.z, pos.z), SimMath::divf32(1.0f, SimMath::sseFromInt32(numpixels)));
	float z = pos.z;
	bool sawGround = false;
	const std::uint16_t *data = m_map->m_data.data();
	const int xExtent = m_map->m_width;
	const int yExtent = m_map->m_height;
	for (int curpixel = 0; curpixel < numpixels; ++curpixel)
	{
		if (x < 0 || y < 0 || x >= xExtent - 1 || y >= yExtent - 1)
		{
			break; // off the map: done, clear
		}
		int layer = 1; // LAYER_GROUND
		if (layers)
		{
			// RW 0x4664A7 .. 0x4664E8 (SSE): the cell centre, z 0, then GetGroundLayer (RW 0x6EACB9); the centre itself only where a layer height is asked
			layer = layers->groundLayerOfCell(wrapSub(x, borderSize), wrapSub(y, borderSize));
		}
		// RW 0x4664ED .. 0x466547: the four corners (cvtsi2ss of the 16-bit samples; comiss keeps the larger), times MAP_HEIGHT_SCALE
		const size_t idx = (size_t)x + (size_t)y * (size_t)xExtent;
		float height = (float)data[idx];
		const float h1 = (float)data[idx + 1];
		height = height > h1 ? height : h1;
		const float h2 = (float)data[idx + (size_t)xExtent];
		height = height > h2 ? height : h2;
		const float h3 = (float)data[idx + (size_t)xExtent + 1];
		height = height > h3 ? height : h3;
		height = SimMath::mulf32(height, 0.0390625f);
		if (layer != 1)
		{
			if (sawGround)
			{
				const float cx = losCellCenter(wrapSub(x, borderSize)), cy = losCellCenter(wrapSub(y, borderSize));
				// RW 0x466554 .. 0x466592: getLayerHeight (x87) - 20.0f, stored as a float; fcomip keeps the higher
				const float layerHeight = SimMath::pc24Sub(layers->layerHeight(cx, cy, layer), 20.0f);
				if (layerHeight > height)
				{
					height = layerHeight;
				}
			}
		}
		else
		{
			sawGround = true;
		}
		if (height > SimMath::addf32(z, 0.5f)) // RW 0x466598 .. 0x4665AD: comiss; ja
		{
			return false;
		}
		z = SimMath::addf32(z, zinc);
		num = wrapAdd(num, numadd);
		if (num >= den)
		{
			num = wrapSub(num, den);
			x = wrapAdd(x, xinc1);
			y = wrapAdd(y, yinc1);
		}
		x = wrapAdd(x, xinc2);
		y = wrapAdd(y, yinc2);
	}
	return true;
}

void TerrainLogic::getMapExtentIncludingBorder(float &minX, float &minY, float &maxX, float &maxY) const
{
	minX = -(float)m_map->m_borderSize * MAP_XY_FACTOR;
	minY = -(float)m_map->m_borderSize * MAP_XY_FACTOR;
	maxX = (float)(m_map->m_width - m_map->m_borderSize) * MAP_XY_FACTOR;
	maxY = (float)(m_map->m_height - m_map->m_borderSize) * MAP_XY_FACTOR;
}

void TerrainLogic::init(const WorldHeightMap &heightMap, const MapChunks &chunks, std::vector<std::string> *problems)
{
	m_map = &heightMap;
	m_chunks = &chunks;
	m_waypoints.clear();
	m_waypointById.clear();
	for (const MapObject &o : chunks.objects)
	{
		if (!o.isWaypoint())
		{
			continue;
		}
		Waypoint w;
		w.id = o.getWaypointID();
		w.name = o.getWaypointName();
		w.location = o.m_location;
		w.location.z = getGroundHeight(w.location.x, w.location.y); // snap down to the terrain (ZH addWaypoint)
		w.label1 = o.m_properties.getAsciiString("waypointPathLabel1");
		w.label2 = o.m_properties.getAsciiString("waypointPathLabel2");
		w.label3 = o.m_properties.getAsciiString("waypointPathLabel3");
		w.biDirectional = o.m_properties.getBool("waypointPathBiDirectional");
		// lane HUD-5: TerrainLogic::addWaypoint (RW 0x682D4C, BFME2 decomp TerrainLogic.cpp, tier A) passes the map object's waypointType (Int) and
		// waypointTypeOption (AsciiString) to the Waypoint constructor (RW 0x682B6F: + 0x60 / + 0x64); 0 / empty when the map object has none
		w.type = o.m_properties.getInt("waypointType");
		w.typeOption = o.m_properties.getAsciiString("waypointTypeOption");
		if (m_waypointById.count(w.id) && problems)
		{
			problems->push_back("duplicate waypoint id " + std::to_string(w.id));
		}
		m_waypointById[w.id] = m_waypoints.size();
		m_waypoints.push_back(std::move(w));
	}
	for (const WaypointLink &l : chunks.waypointLinks)
	{
		auto a = m_waypointById.find(l.from);
		auto b = m_waypointById.find(l.to);
		if (a == m_waypointById.end() || b == m_waypointById.end())
		{
			if (problems)
			{
				problems->push_back("waypoint link " + std::to_string(l.from) + " -> " + std::to_string(l.to) + " names an unknown waypoint id");
			}
			continue;
		}
		m_waypoints[a->second].linksTo.push_back(l.to);
	}
}

const Waypoint *TerrainLogic::findWaypointById(int id) const
{
	auto it = m_waypointById.find(id);
	return it == m_waypointById.end() ? nullptr : &m_waypoints[it->second];
}

// lane EDAINMAPS-3: retail's waypoint list is built by the Waypoint constructor (RW 0x6829B0), which PREPENDS each new waypoint to the global head
// (RW 0xDE4694: this + 0x1C = head; head = this); TerrainLogic::loadMap adds them in map object order (the map file's order, the order objects are
// created in). The lookups walk that list from its head (TerrainLogic vtable + 0x84 = RW 0x67C54B returns the head; the start code's RW 0x628C29 and
// getWaypointByName stop at the first name match), so a name used twice answers the LAST such waypoint of the file: m_waypoints (file order) is walked
// backwards. BFME2: the same constructor list and loadMap (open-bfme-2 TerrainLogic.cpp, tier A); both editions.
const Waypoint *TerrainLogic::findWaypointByName(const std::string &name) const
{
	for (auto it = m_waypoints.rbegin(); it != m_waypoints.rend(); ++it)
	{
		if (it->name == name)
		{
			return &*it;
		}
	}
	return nullptr;
}

// TARGET RW 0x70E911 (lane PATH-2): the polygon's box (the virtual at RW 0x47D9EB; that it is the min / max of the points is INFERRED) rejects first; then each edge from point i to point i - 1 (point n - 1 for i = 0):
// a horizontal edge is skipped, an edge with both ends left of the point is skipped, the ends are ordered by y (RW 0x70CAD5 swaps them), the edge
// counts when ay < py <= by and (py - ay) * (bx - ax) >= (px - ax) * (by - ay) (SSE float32, each product rounded); every counted edge toggles.
bool TerrainLogic::pointInWaterArea(const std::vector<Point2F> &poly, float x, float y)
{
	if (poly.empty())
	{
		return false;
	}
	float loX = poly[0].x, loY = poly[0].y, hiX = poly[0].x, hiY = poly[0].y;
	for (const Point2F &p : poly)
	{
		if (p.x < loX) loX = p.x;
		if (p.y < loY) loY = p.y;
		if (p.x > hiX) hiX = p.x;
		if (p.y > hiY) hiY = p.y;
	}
	if (loX > x || loY > y || x > hiX || y > hiY)
	{
		return false;
	}
	bool inside = false;
	const size_t n = poly.size();
	for (size_t i = 0; i < n; ++i)
	{
		Point2F a = poly[i];
		Point2F b = poly[i > 0 ? i - 1 : n - 1];
		if (a.y == b.y)
		{
			continue;
		}
		if (x > a.x && x > b.x)
		{
			continue;
		}
		if (a.y > b.y)
		{
			const Point2F t = a;
			a = b;
			b = t;
		}
		if (y > b.y || a.y >= y)
		{
			continue;
		}
		const float lhs = SimMath::mulf32(SimMath::subf32(y, a.y), SimMath::subf32(b.x, a.x));
		const float rhs = SimMath::mulf32(SimMath::subf32(x, a.x), SimMath::subf32(b.y, a.y));
		if (lhs < rhs)
		{
			continue;
		}
		inside = !inside;
	}
	return inside;
}

bool TerrainLogic::getStandingWaterHeight(float x, float y, float &waterZ) const
{
	if (!m_chunks)
	{
		return false;
	}
	// RW 0x67DAE6 with RW 0x681F0A: only water above the ground here counts, the highest of it (strict: the first of equal heights stays); `waterZ` is left
	// alone without any
	float best = getGroundHeight(x, y);
	bool found = false;
	for (const StandingWaterArea &a : m_chunks->standingWaterAreas)
	{
		const float z = (float)a.waterHeight;
		if (z > best && pointInWaterArea(a.points, x, y))
		{
			best = z;
			found = true;
		}
	}
	if (found)
	{
		waterZ = best;
	}
	return found;
}

bool TerrainLogic::isUnderwater(float x, float y, float z) const
{
	float wz;
	return getStandingWaterHeight(x, y, wz) && z < wz;
}
