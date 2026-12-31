// OpenBFME. GPL-3.0.
#pragma once

#include "Common/AsciiString.h"
#include "Common/ModelState.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DModelDraw.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"

namespace ConstructionLighting
{
// Enhanced only. Some JUST_BUILT animations split a finished mesh into several
// parts exported with the effect's default white diffuse and bright specular.
// Keep the animation, but light these surfaces like their settled counterpart.
inline std::string settledModel(const W3DModelDrawModuleData &draw, const ModelConditionInfo *initial, ModelConditionFlags flags)
{
	static const int built = ModelCondition::indexOf("JUST_BUILT");
	if (!initial || built < 0 || !initial->conditions.test(built) || initial->modelNames.size() != 1) return {};
	// The chosen binding can be less specific than the drawable. Preserve its
	// other conditions when looking up the model after construction.
	flags.set(built, false);
	const auto *normal = draw.findBestInfo(flags);
	if (!normal || normal->modelNames.size() != 1) return {};
	const auto &name = normal->modelNames.front();
	if (name.empty() || AsciiStringUtil::compareNoCase(name, "None") == 0
		|| AsciiStringUtil::compareNoCase(name, initial->modelNames.front()) == 0) return {};
	return AsciiStringUtil::lowered(name);
}

// Prewarming a condition state in isolation has no live drawable.
inline std::string settledModel(const W3DModelDrawModuleData &draw, const ModelConditionInfo *initial)
{
	return initial ? settledModel(draw, initial, initial->conditions) : std::string();
}

inline std::string suffix(const std::string &model)
{
	return model.empty() ? std::string() : "|lighting=" + model;
}

// RotWK and BFME2 NormalMapped.fx only. BFME1's classic vertex materials
// have no ShaderMaterials to pair and keep their authored lighting in
// Enhanced as well as Original. Never substitute an unrelated material.
inline bool matches(const MeshShaderMaterialDef &piece, const MeshShaderMaterialDef &finished)
{
	if (AsciiStringUtil::compareNoCase(piece.TypeName, "NormalMapped.fx") != 0
		|| AsciiStringUtil::compareNoCase(piece.TypeName, finished.TypeName) != 0
		|| piece.Technique != finished.Technique || piece.Properties.size() != finished.Properties.size()) return false;
	bool diffuse = false, specular = false, exponent = false, texture = false;
	for (size_t i = 0; i < piece.Properties.size(); ++i)
	{
		const auto &a = piece.Properties[i];
		const auto &b = finished.Properties[i];
		if (a.Type != b.Type || a.Name != b.Name || a.StringValue != b.StringValue || a.Bool != b.Bool || a.Int != b.Int) return false;
		const auto name = AsciiStringUtil::lowered(a.Name);
		if (name == "diffusecolor" || name == "specularcolor")
		{
			const float value = name == "diffusecolor" ? 1.0f : 0.8f;
			if (a.Float[0] != value || a.Float[1] != value || a.Float[2] != value || a.Float[3] != b.Float[3]) return false;
			if (name == "diffusecolor") diffuse = true;
			else specular = true;
		}
		else if (name == "specularexponent")
		{
			if (a.Float[0] != 50.0f) return false;
			exponent = true;
		}
		else
		{
			if (name == "diffusetexture" && !a.StringValue.empty()) texture = true;
			for (int j = 0; j < 4; ++j) if (a.Float[j] != b.Float[j]) return false;
		}
	}
	return texture && diffuse && specular && exponent;
}

inline const MeshModelClass *reference(const RenderObjPrototype &initial, const RenderObjPrototype &finished)
{
	if (finished.SubObjects.size() != 1 || initial.SubObjects.size() < 2) return nullptr;
	const auto *mesh = finished.SubObjects.front().Mesh;
	if (!mesh || mesh->ShaderMaterials.size() != 1) return nullptr;
	for (const auto &part : initial.SubObjects)
	{
		if (!part.Mesh || part.Mesh->ShaderMaterials.size() != 1 ||
			!matches(part.Mesh->ShaderMaterials.front(), mesh->ShaderMaterials.front())) return nullptr;
	}
	return mesh;
}
} // namespace ConstructionLighting
