// OpenBFME. GPL-3.0. See fxtechnique.h.

#include "Libraries/WWVegas/WW3D2/fxtechnique.h"

#include <algorithm>

std::string FX_Technique_For_LOD(const std::vector<std::string> &techniques, const std::string &authored, int lod)
{
	static const char *const suffixes[] = { "_L", "_M", "", "_U" };
	std::string stem = authored;
	int own = lod == 3 ? 3 : 2;
	for (int level : { 0, 1, 3 })
	{
		if (authored.size() >= 2 && authored.compare(authored.size() - 2, 2, suffixes[level]) == 0)
		{
			own = level;
			stem.resize(stem.size() - 2);
			break;
		}
	}
	const int start = std::min(lod, own);
	auto technique = [&](int level) {
		const std::string name = stem + suffixes[level];
		return std::find(techniques.begin(), techniques.end(), name) != techniques.end() ? name : std::string();
	};
	for (int level = start; level >= 0; --level)
		if (const std::string name = technique(level); !name.empty()) return name;
	for (int level = start + 1; level <= 3; ++level)
		if (const std::string name = technique(level); !name.empty()) return name;
	return std::string();
}

int W3D_NormalMapped_Technique(int index, int shaderLOD, std::string *error)
{
	static const std::vector<std::string> techniques = { "Default_L", "Default_M", "Default", "_CreateShadowMap" }; // normalmapped.fxo's, in file order
	const std::string authored = index >= 0 && index < (int)techniques.size() ? techniques[(size_t)index] : std::string();
	const std::string drawn = authored.empty() ? std::string() : FX_Technique_For_LOD(techniques, authored, shaderLOD);
	if (drawn == "Default_L") return W3D_FX_TECHNIQUE_LOW;
	if (drawn == "Default_M") return W3D_FX_TECHNIQUE_MEDIUM;
	if (drawn != "Default" && error)
	{
		*error = "technique index " + std::to_string(index) + " is no lighting technique of normalmapped.fxo, drawn as Default";
	}
	return W3D_FX_TECHNIQUE_HIGH;
}

bool FX_GpuParticle_Low(int shaderLOD)
{
	static const std::vector<std::string> techniques = { "Default", "Default_L", "_CreateShadowMap" }; // gpuparticle.fxo's, in file order
	return FX_Technique_For_LOD(techniques, "Default", shaderLOD) == "Default_L";
}
