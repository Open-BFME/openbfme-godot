// OpenBFME. GPL-3.0.
// See GameLogic/Map/PointInTriangle2D.h.

#include "GameLogic/Map/PointInTriangle2D.h"

#include "GameLogic/SimMath.h"

using SimMath::addf32;
using SimMath::mulf32;
using SimMath::subf32;

bool pointInTriangle2D(const Coord2D &a, const Coord2D &b, const Coord2D &c, float x, float y) {
	const float area = subf32(mulf32(subf32(b.x, a.x), subf32(c.y, a.y)),
							mulf32(subf32(b.y, a.y), subf32(c.x, a.x)));
	if (area == 0.0f) {
		// RW 0x67F09F: a degenerate triangle reduces to its longest edge,
		// including a single point when all three corners coincide.
		const auto length2 = [](const Coord2D &p, const Coord2D &q) {
			const float dx = subf32(q.x, p.x), dy = subf32(q.y, p.y);
			return addf32(mulf32(dx, dx), mulf32(dy, dy));
		};
		const Coord2D *p = &a, *q = &b;
		float longest = length2(a, b);
		const float bc = length2(b, c), ca = length2(c, a);
		if (bc > longest) { p = &b; q = &c; longest = bc; }
		if (ca > longest) { p = &c; q = &a; longest = ca; }
		const Coord2D point{x, y};
		if (longest == 0.0f) return length2(*p, point) == 0.0f;
		const float dx = subf32(q->x, p->x), dy = subf32(q->y, p->y);
		const float px = subf32(x, p->x), py = subf32(y, p->y);
		return subf32(mulf32(dx, py), mulf32(dy, px)) == 0.0f
			&& length2(*p, point) <= longest && length2(*q, point) <= longest;
	}
	const float d1 = subf32(mulf32(subf32(b.x, a.x), subf32(y, a.y)), mulf32(subf32(b.y, a.y), subf32(x, a.x)));
	const float d2 = subf32(mulf32(subf32(c.x, b.x), subf32(y, b.y)), mulf32(subf32(c.y, b.y), subf32(x, b.x)));
	const float d3 = subf32(mulf32(subf32(a.x, c.x), subf32(y, c.y)), mulf32(subf32(a.y, c.y), subf32(x, c.x)));
	return !((d1 < 0.0f || d2 < 0.0f || d3 < 0.0f) && (d1 > 0.0f || d2 > 0.0f || d3 > 0.0f));
}
