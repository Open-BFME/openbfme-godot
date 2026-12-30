// OpenBFME. GPL-3.0.
// See modellevels.h.

#include "Libraries/WWVegas/WW3D2/modellevels.h"

#include "Common/AsciiString.h"

#include <cmath>

bool W3D_Mesh_Surface_Area(const MeshRenderData &mesh, const HTreePose &bind, int bone, double &area)
{
	auto inside = [&](int b) { return b >= 0 && b < bind.Num_Pivots(); };
	if (!mesh.Skin && !inside(bone))
	{
		return false;
	}
	for (std::size_t v = 0; mesh.Skin && v < mesh.Bone0.size(); ++v)
	{
		if (!inside(mesh.Bone0[v]) || (mesh.Weight1[v] != 0.0f && !inside(mesh.Bone1[v])))
		{
			return false;
		}
	}
	for (const MeshDrawSurface &surface : mesh.Surfaces)
	{
		for (std::size_t i = 0; i + 2 < surface.Indices.size(); i += 3)
		{
			const Vector3 a = Deform_Position(mesh, surface.Indices[i], bind, bone);
			const Vector3 b = Deform_Position(mesh, surface.Indices[i + 1], bind, bone);
			const Vector3 c = Deform_Position(mesh, surface.Indices[i + 2], bind, bone);
			const double ux = b.X - a.X, uy = b.Y - a.Y, uz = b.Z - a.Z;
			const double vx = c.X - a.X, vy = c.Y - a.Y, vz = c.Z - a.Z;
			const double x = uy * vz - uz * vy, y = uz * vx - ux * vz, z = ux * vy - uy * vx;
			area += 0.5 * std::sqrt(x * x + y * y + z * z);
		}
	}
	return true;
}

bool W3D_Pair_Level_Meshes(const std::vector<ModelLevelMesh> &full, const std::vector<ModelLevelMesh> &lighter, std::vector<int> &out, std::string &why)
{
	out.assign(full.size(), -1);
	if (full.size() != lighter.size())
	{
		why = "it has " + std::to_string(lighter.size()) + " solid parts, the full model " + std::to_string(full.size());
		return false;
	}
	auto fits = [](const ModelLevelMesh &a, const ModelLevelMesh &b) { return a.Bone == b.Bone && a.Skin == b.Skin; };
	std::vector<bool> taken(lighter.size(), false);
	int open = 0, last = -1;
	for (std::size_t i = 0; i < full.size(); ++i)
	{
		for (std::size_t k = 0; k < lighter.size() && out[i] < 0; ++k)
		{
			if (!taken[k] && fits(full[i], lighter[k]) && AsciiStringUtil::compareNoCase(full[i].Name, lighter[k].Name) == 0)
			{
				out[i] = (int)k;
				taken[k] = true;
			}
		}
		if (out[i] < 0)
		{
			++open;
			last = (int)i;
		}
	}
	if (open == 1)
	{
		for (std::size_t k = 0; k < lighter.size(); ++k)
		{
			if (!taken[k] && fits(full[(std::size_t)last], lighter[k]))
			{
				out[(std::size_t)last] = (int)k;
				open = 0;
			}
		}
	}
	if (open > 0)
	{
		why = "it has no part for " + full[(std::size_t)last].Name;
		return false;
	}
	return true;
}

std::string W3D_Pair_Level_Surfaces(std::size_t full, std::size_t lighter, const std::function<std::string(std::size_t, std::size_t)> &difference)
{
	std::vector<bool> taken(lighter, false);
	for (std::size_t i = 0; i < full && full == lighter; ++i)
	{
		std::string why = "surface";
		for (std::size_t k = 0; k < lighter && !why.empty(); ++k)
		{
			if (taken[k]) continue;
			why = difference(i, k);
			taken[k] = why.empty();
		}
		if (!why.empty()) return why;
	}
	return full == lighter ? std::string() : "number of surfaces";
}

W3DStopHit W3D_Model_Levels_Stop()
{
	W3DStopHit h;
	h.Id = "S-7777";
	h.Message = W3D_Stop_Message("S-7777", "horde members are drawn with the M or L version of their model where the full model's triangles are smaller than 4 pixels "
		"(shadows: than a texel of the shadow map); retail draws one version for the whole game");
	return h;
}

bool ModelLevels::Add(std::size_t triangles, double area)
{
	if (Levels == W3D_MODEL_LEVELS || triangles == 0 || !(area > 0.0) || (Levels > 0 && triangles >= Triangles[Levels - 1]))
	{
		return false;
	}
	Triangles[Levels] = triangles;
	PixelsPerUnit2[Levels] = (double)triangles / area;
	++Levels;
	return true;
}

double ModelLevels::PixelsPerUnit(int level, double pixels) const
{
	return level >= 0 && level < Levels ? std::sqrt(PixelsPerUnit2[level] * pixels) : 0.0;
}

int ModelLevels::Choose(double pixelsPerUnit, double pixels) const
{
	const double scale = pixelsPerUnit * pixelsPerUnit;
	for (int level = 0; level < Levels; ++level)
	{
		if (scale >= PixelsPerUnit2[level] * pixels)
		{
			return level;
		}
	}
	return Levels > 0 ? Levels - 1 : 0;
}
