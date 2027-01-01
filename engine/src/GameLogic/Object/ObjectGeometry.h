// OpenBFME. GPL-3.0.
//
// The shape list of a template's geometry (lane COMBAT-2), replayed from the Geometry rows the object parse recorded (ThingTemplate::geometryEvents).
//
// TARGET FACTS (RotWK game.dat, caveat S-001): the template keeps a vector of 0x24 byte shapes at +0xA0 (begin +0x2C, end +0x30); the rows apply to it as they parse:
//   * Geometry = <SPHERE | CYLINDER | BOX> (RW 0xAD4040, names RW 0xDC1C38 = 0, 1, 2): the list is resized to one shape (a new one is the default shape: type 0, height / major /
//     minor radius 1.0, offset 0, active 1, flag +0x21 = 1) and shape 0's type is set;
//   * AdditionalGeometry = <type> (RW 0xAD3BC0): appends a default shape of that type;
//   * GeometryHeight (RW 0xAD2B60, shape + 4), GeometryMajorRadius (RW 0xAD2BC0, + 8), GeometryMinorRadius (RW 0xAD2C10, + 0xC), GeometryOffset (RW 0xAD1770, + 0x10 / 0x14 / 0x18),
//     GeometryActive (RW 0xAD16F0, byte + 0x20) change the LAST shape.
//   * getMaxHeightAbovePosition (RW 0xAD1920): the maximum over the ACTIVE shapes of (a sphere's major radius, a cylinder's or box's height) + the shape's z offset, never below 0.
//   * lane BUILD-3: GeometryContactPoint = X:<x> Y:<y> Z:<z> [<label>] (RW 0xAD3D30): the coordinate by the sub tokens X / Y / Z (parseReal each), then the next token
//     (getNextTokenOrNull) or "" is the label; appended (RW 0xAD3C80) to the 16 byte records of GeometryInfo + 0x38 / + 0x3C (x, y, z, the label string at + 0xC).
//   * mode 1 (RW 0xAD3187 -> RW 0xAD3340): the GeometryInfo member +0x44, the highest GeometryContactPoint row in the object's own space (the row parser
//     RW 0xAD3DD5 .. 0xAD3DEB replaces it with a strictly higher z, RW 0xAD3DC9), z clamped to getMaxHeightAbovePosition (RW 0xAD1920, RW 0xAD3357 .. 0xAD336D),
//     always true (RW 0xAD3373); no caller position and no overlap test are read. The GiantBird swoop / attack fallback asks for it (RW 0x76B6FF .. 0x76B721)
//     through Object::getWorldspaceBestContactPoint RW 0x690D20. Without rows it is the aim place below, or half the start shape's height (the constructor,
//     RW 0x450497 .. 0x4504AE / BFME2 0x450B74: highest = (0, 0, height * 0.5)).
//   * the aim place + 0x50 (RW 0xAD25B0 / BFME2 0xABE450, called by the GeometryHeight row RW 0xAD2BA7 and the GeometryContactPoint row RW 0xAD3D30): (0, 0,
//     getMaxHeightAbovePosition * 0.67f (RW 0xBDD984)); the highest point + 0x44 is raised to it when it lies below.
//   * mode 3 (RW 0xAD31A4 / BFME2 0xABF044): with two or more points the one at seed % (count - 1) and the next, mixed by ((seed >> 8) & 0xFF) / 255
//     (RW 0xBD1920); with fewer the aim place. z clamped to the height; without `preferred` and with no overlap at that point the middle of the first active
//     shape instead; then the same z clamp and height * 0.1f floor as mode 0. Every other mode answers false (RW 0xAD350E). In every mode *out starts as the
//     aim place (RW 0xAD316E .. 0xAD3184), so a false answer leaves it there; the object level wrapper RW 0x690BD2 keeps the caller's value then.
//   * getBestContactPoint (RW 0xAD30E0 / BFME2 0xABEF80) with mode 0 and a caller position: over the points whose label equals the asked one
//     (StringBase compare RW 0x406585: exact bytes), z clamped to getMaxHeightAbovePosition (x87 fcomp: when the height is below z), the overlap test RW 0xAD2CE0
//     unless `preferred` is set (the dozer's call sets it; lane AIMAIM-1 ported the test: the sphere of radius 2 at the point, RW 0xAD3415), the smallest x87 PC24 distance (dx^2 + dy^2) + dz^2 strictly below the best (start
//     FLT_MAX, RW 0x7F7FFFFF); the winner's z is clamped to the height again, then raised to height * 0.1f (RW 0xBD83D4, x87 PC24) when it lies below that.
//   * lane HUD-5: GeometryName (RW 0xAD16B0) parses an AsciiString (INI::parseAsciiString) into the LAST shape's name (+ 0x1C); GeometryInfo::setActive(name, flag)
//     (RW 0xAD3520, RotWK only: the gates' GeometryForOpen / GeometryForClosed) sets the active byte of every shape whose name equals `name` exactly (byte
//     compare and equal length) and recomputes the bounds (RW 0xAD2860). An object keeps its own GeometryInfo (Object + 0xA8): Object::setGeometryActive.
//   * GeometryIsSmall (RW 0xAD2B30): INI::parseBool into GeometryInfo + 4; the last row stays.
// INFERENCE: the GeometryUsedForHealthBox row is not read here (it does not change a shape's extent); a row's value that does not parse is an error (PLAN
// rule 10), not a default.

#pragma once

#include "GameLogic/AI/AIPathfindHost.h"

#include <string>
#include <vector>

class Object;
class ThingTemplate;

namespace ObjectGeometry
{
enum ShapeType
{
	SHAPE_SPHERE = 0,
	SHAPE_CYLINDER = 1,
	SHAPE_BOX = 2
};

struct Shape
{
	int type = SHAPE_SPHERE;
	float height = 1.0f;
	float majorRadius = 1.0f;
	float minorRadius = 1.0f;
	float offsetX = 0.0f, offsetY = 0.0f, offsetZ = 0.0f;
	bool active = true;
	std::string name; ///< lane HUD-5: GeometryName (+ 0x1C)
};

// the shapes the template's geometry rows build, in order (an empty list when the template has no geometry row); throws std::logic_error on a row that does not parse
std::vector<Shape> shapesOf(const ThingTemplate &tt);
// lane FLANK-1: shapesOf kept with the template (built once, on the logic thread): the per-contact overlap tests (RW 0xAD2CE0) must not re-parse the rows
const std::vector<Shape> &cachedShapesOf(const ThingTemplate &tt);
// RW 0xAD1920
float maxHeightAbovePosition(const std::vector<Shape> &shapes);
// RW 0xAD1A00 (BFME2 0xABD8A0): the largest major radius of the active spheres (the other shapes reach nothing below their position), never below 0
float maxHeightBelowPosition(const std::vector<Shape> &shapes);
// RW 0xAD2040: the box around the active shapes in the object's own space, from 0 .. 0 (each shape's offset +- its major radius in x, a box's minor and the
// others' major radius in y; a sphere's offset z +- its major radius, the others' offset z .. offset z + height)
void localBox(const std::vector<Shape> &shapes, float lo[3], float hi[3]);
// RW 0xAD2860's GeometryInfo + 0x24 / + 0x28: the larger of hi and -lo of that box, in x (major) and in y (minor)
void halfExtents(const std::vector<Shape> &shapes, float &major, float &minor);
// lane TREES1: RW 0xAD2860's GeometryInfo + 0x18 (read by RW 0xAD15D0): the centre of that box, (lo + hi) * 0.5 on the x87 (PC24, fstp dword)
Coord3D boxCentre(const std::vector<Shape> &shapes);
// GeometryIsSmall (RW 0xAD2B30, GeometryInfo + 4): the template's last row; safe on the job pool (it does not use the cache of cachedShapesOf)
bool isSmall(const ThingTemplate &tt);
// RW 0x68C9AC / BFME2 0x68C2DD: the middle of an object: that box centre put into the world with its transform; an object with GeometryIsSmall answers with its position
Coord3D worldspaceCentre(const Object &obj);

// lane BUILD-3: a GeometryContactPoint row (RW 0xAD3D30), in the object's own space
struct ContactPoint
{
	float x = 0.0f, y = 0.0f, z = 0.0f;
	std::string label;
};
// what GeometryInfo keeps of the rows: the points in row order (+ 0x38), the highest of them (+ 0x44) and the place shots are aimed at without points (+ 0x50)
struct Contacts
{
	std::vector<ContactPoint> points;
	Coord3D highest{ 0.0f, 0.0f, 0.5f }; ///< RW 0x4504A4: half the height of the shape a template starts with
	Coord3D aim{ 0.0f, 0.0f, 0.0f };     ///< RW 0xAD25B0: 0.67 of the height, set by every GeometryHeight and GeometryContactPoint row
};
// kept with the template like cachedShapesOf; throws std::logic_error on a row that does not parse
const Contacts &contactsOf(const ThingTemplate &tt);
enum ContactMode
{
	CONTACT_NEAREST = 0, ///< the point with `label` nearest to the caller's position; false when there is none
	CONTACT_HIGHEST = 1,
	CONTACT_SEEDED = 3   ///< a place between two neighbouring points, both picked by the seed
};
// RW 0xAD30E0 (object space); without `preferred` a point must touch the geometry (lane AIMAIM-1). `out` is written in every case (see above). A negative seed
// is an error: every caller draws it from 0 up (RW 0x76B715 .. 0x76B728: 0 .. 12345678)
bool getBestContactPoint(const std::vector<Shape> &shapes, const Contacts &contacts, const Coord3D &callerPos, const std::string &label, int mode, bool preferred,
                         Coord3D &out, int seed = 0);
// RW 0x690BD2 Object::getWorldspaceBestContactPoint: the caller's position into the object's space (the orthogonal inverse of its transform, RW 0xB26C00, SSE in
// the binary's order), getBestContactPoint there, a RUBBLE body (body vslot 0x24 == 3) takes the geometry's height as the point's z, and the point back to the
// world (SSE). The transform is the object's basis and position (Thing); the shapes are its own GeometryInfo's (Object::geometryShapes, lane MODCOMPAT-MOD1), the
// points its template's (S-1281)
bool worldspaceBestContactPoint(const Object &obj, const Coord3D &callerPos, const std::string &label, int mode, bool preferred, Coord3D &out, int seed = 0);
// lane PATH-2 (S-341): the template's shape list into the pathfinder's geometry (every shape, and shape 0's values as the single-shape fields); nothing changes
// when the template has no shape. Throws std::logic_error like shapesOf.
void fillPathfindGeometry(const ThingTemplate &tt, PathfindGeometry &out);
// lane MODCOMPAT-MOD1: the same from a shape list (an object's own GeometryInfo, Object::geometryShapes)
void fillPathfindGeometry(const std::vector<Shape> &shapes, PathfindGeometry &out);
} // namespace ObjectGeometry
