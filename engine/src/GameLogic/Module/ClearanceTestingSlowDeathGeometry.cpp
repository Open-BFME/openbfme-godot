// OpenBFME. GPL-3.0. See ClearanceTestingSlowDeathGeometry.h.
#include "GameLogic/Module/ClearanceTestingSlowDeathGeometry.h"
#include "GameLogic/Map/PointInTriangle2D.h"
#include "GameLogic/SimMath.h"

#include <algorithm>
#include <array>
#include <cstdint>

namespace {
using SimMath::addf32;
using SimMath::mulf32;
using SimMath::subf32;
}

std::vector<Coord2D> ClearanceDeathGeometry::sample(const ObjectGeometry::Shape &shape, float angle, const Coord3D &center) {
    float minX, maxX, minY, maxY;
    std::array<Coord2D, 4> corners{};
    const bool box = shape.type == ObjectGeometry::SHAPE_BOX;
    if (box) {
        const float c = SimMath::cosf32(angle), s = SimMath::sinf32(angle);
        const float mc = mulf32(shape.majorRadius, c), ms = mulf32(shape.majorRadius, s);
        const float nc = mulf32(shape.minorRadius, c), ns = mulf32(shape.minorRadius, s);
        corners[0] = { subf32(subf32(center.x, mc), ns), subf32(addf32(center.y, nc), ms) };
        corners[1] = { subf32(addf32(mc, center.x), ns), addf32(addf32(center.y, ms), nc) };
        corners[2] = { addf32(addf32(ns, mc), center.x), addf32(subf32(center.y, nc), ms) };
        corners[3] = { addf32(subf32(center.x, mc), ns), subf32(subf32(center.y, nc), ms) };
        minX = maxX = corners[0].x;
        minY = maxY = corners[0].y;
        for (const Coord2D &p : corners) {
            minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
            minY = std::min(minY, p.y); maxY = std::max(maxY, p.y);
        }
    } else {
        minX = subf32(center.x, shape.majorRadius); maxX = addf32(center.x, shape.majorRadius);
        minY = subf32(center.y, shape.majorRadius); maxY = addf32(center.y, shape.majorRadius);
    }
    const int xmin = SimMath::floorToInt(mulf32(minX, 0.1f));
    const int xmax = SimMath::floorToInt(mulf32(maxX, 0.1f));
    const int ymin = SimMath::floorToInt(mulf32(minY, 0.1f));
    const int ymax = SimMath::floorToInt(mulf32(maxY, 0.1f));
    std::vector<Coord2D> result;
    for (std::int64_t xi = xmin; xi <= xmax; ++xi) {
        for (std::int64_t yi = ymin; yi <= ymax; ++yi) {
            const float x = mulf32(SimMath::sseFromInt32((int)xi), 10.0f);
            const float y = mulf32(SimMath::sseFromInt32((int)yi), 10.0f);
            bool inside;
            if (box) {
                inside = pointInTriangle2D(corners[0], corners[1], corners[3], x, y)
                    || pointInTriangle2D(corners[1], corners[2], corners[3], x, y);
            } else {
                const float dx = subf32(x, center.x), dy = subf32(y, center.y);
                inside = addf32(mulf32(dx, dx), mulf32(dy, dy)) < mulf32(shape.majorRadius, shape.majorRadius);
            }
            if (inside) result.push_back(Coord2D{x, y});
        }
    }
    return result;
}
