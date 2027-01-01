// OpenBFME. GPL-3.0.
// The lighter versions of a horde member's model, drawn by its size on the screen (docs/stops/S-7777.md).
//
// The games ship many unit models three times: X, XM and XL (GUMAArms_SKN, GUMAArms_SKNM, GUMAArms_SKNL), each with fewer triangles. Retail picks
// one of them for the whole game from the Model Detail setting. This file holds the rule of OpenBFME's renderer, which picks per instance and per
// frame: the most detailed version whose average triangle still covers a few pixels (W3D_MODEL_LEVEL_PIXELS). Smaller triangles cost the graphics card as
// much as large ones, and nobody sees them. The rule needs no model name, size or distance.
//
// Presentation only: the simulation has its own asset manager and never asks for a level.

#pragma once

#include "Libraries/WWVegas/WW3D2/htree.h"
#include "Libraries/WWVegas/WW3D2/meshrender.h"
#include "Libraries/WWVegas/WW3D2/w3dstops.h"

#include <functional>
#include <string>
#include <vector>

constexpr int W3D_MODEL_LEVELS = 3;                                      // the full model, M and L
constexpr const char *W3D_MODEL_LEVEL_LETTERS[W3D_MODEL_LEVELS] = { "", "m", "l" }; // appended to the model's name

// How many pixels of the picture, and texels of a shadow map, a version's average triangle has to cover. In the picture no difference between the versions was
// seen below 4 pixels (docs/performance/2026-12-28-model-levels-earlier.md); a shadow map keeps the outline to the texel, because the picture magnifies it.
constexpr double W3D_MODEL_LEVEL_PIXELS = 4.0;
constexpr double W3D_MODEL_LEVEL_TEXELS = 1.0;

// Adds the surface of a mesh in the bind pose to `area`, in square model units. A rigid mesh hangs on `bone`; a skin brings its own bones. False, and
// `area` as it was, when one of them is not in the skeleton: a mod's file may name one, and nothing before this rejects it.
bool W3D_Mesh_Surface_Area(const MeshRenderData &mesh, const HTreePose &bind, int bone, double &area);

// What pairing compares of one mesh of a version
struct ModelLevelMesh
{
	std::string Name; // without the container: "MANATARMS" of "GUMAARMS_SKN.MANATARMS"
	int Bone = 0;
	bool Skin = false;
};

// Which mesh of a lighter version stands for which mesh of the full one: out[i] is the index in `lighter` for `full[i]`. The same name on the same
// bone, and then one last pair whose names differ (the far soldier's body is MANATARMS_03). False + why when the two do not hold the same parts:
// drawing half of each would lose a part or draw it twice.
bool W3D_Pair_Level_Meshes(const std::vector<ModelLevelMesh> &full, const std::vector<ModelLevelMesh> &lighter, std::vector<int> &out, std::string &why);

// Whether two meshes are drawn with the same materials, each surface of one with a surface of its own of the other, in any order. `difference(i, k)` is
// "" for equal materials, else what sets them apart. Returns "" or what differs; equal surfaces are counted, so a lost one is noticed.
std::string W3D_Pair_Level_Surfaces(std::size_t full, std::size_t lighter, const std::function<std::string(std::size_t, std::size_t)> &difference);

// S-7777, reported once per instancer when a model gets its first lighter version
W3DStopHit W3D_Model_Levels_Stop();

// The versions a model can be drawn with, the most detailed first
class ModelLevels
{
public:
	// False when the version has no surface or is no lighter than the one before it (the games ship some M files that equal the full model)
	bool Add(std::size_t triangles, double area);
	int Count() const { return Levels; }
	double PixelsPerUnit(int level, double pixels) const; // the smallest scale at which the version's average triangle covers `pixels`
	// The first version whose average triangle covers at least `pixels` at `pixelsPerUnit`, else the last one
	int Choose(double pixelsPerUnit, double pixels) const;

private:
	int Levels = 0;
	std::size_t Triangles[W3D_MODEL_LEVELS] = {};
	double PixelsPerUnit2[W3D_MODEL_LEVELS] = {}; // at this square scale the average triangle covers one pixel
};
