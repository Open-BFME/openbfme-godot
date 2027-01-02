// OpenBFME. GPL-3.0.
//
// NOT A PORT. The GPU driver builds a shader's pipelines when something is drawn with it for the first time, which stops the picture for 20 to 500 ms.
// A match knows during its load which shaders it can need (GameWorld::warm_shaders). Each of them is added here on a tiny mesh of the vertex layout it
// is used with, and draw() draws them all behind the loading screen, before a camera that sees nothing else.

#pragma once

#include "Common/TextureSwap.h"

#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/mesh.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace godot
{

struct ShaderWarmupModel // a model whose shaders the match can need (W3DInstancer::warm_shaders)
{
	std::string name;
	std::vector<TextureSwap> swaps;
	bool colored = false;   ///< also drawn in a player's colour (add_model_colored)
	bool occluder = false;  ///< a building: units behind it show through (set_instance_occlusion); else the model can be such a unit
	bool placement = false; ///< also drawn as the placement cursor's ghost (set_alpha_override)
	bool plain = false;     ///< never fades, is marked or coloured (a particle's render object)
	bool selection = false; ///< a wall top or bridge: drawn with the selection decals (Set_Build_Selection_Decals)
	bool floor = false;     ///< a W3DFloorDraw's ground plate (Set_Build_Floor)
	bool troop = false;     ///< only the first buildings' troops need it: searched after the opening's models, in an allowance of its own
};

class Node3D;
class Viewport;

class ShaderWarmup
{
public:
	struct Layout // the vertex streams of the surfaces the shader is used on (a pipeline belongs to one layout)
	{
		bool normal = false, tangent = false, color = false, uv = false, uv2 = false;
		int custom = 0; // float4 streams CUSTOM0 .. (skinned models: 1, two positions a vertex: 3)
		int id() const { return (normal ? 1 : 0) | (tangent ? 2 : 0) | (color ? 4 : 0) | (uv ? 8 : 0) | (uv2 ? 16 : 0) | custom << 5; }
	};
	enum Instancing
	{
		SINGLE,        // a MeshInstance3D
		MULTI_CUSTOM,  // a MultiMesh with custom data (models)
		MULTI_COLORED, // a MultiMesh with colours and custom data (particles)
	};

	ShaderWarmup();
	~ShaderWarmup();
	ShaderWarmup(const ShaderWarmup &) = delete;
	ShaderWarmup &operator=(const ShaderWarmup &) = delete;

	void add(const Ref<Material> &material, const Layout &layout, Instancing instancing, bool castsShadow);
	int64_t size() const { return (int64_t)m_nodes.size(); }
	// Main thread, a loading screen over `viewport`. Returns when everything is drawn; the viewport has the camera of before back. The first match after an update
	// of the game or the driver takes seconds, so the shaders go in small groups, in the order they were added, with `drawFrame` (the loading screen's own
	// frame) after each. No group starts after `budgetMs`; the rest is built when it is first drawn. Returns how many were drawn.
	int64_t draw(Viewport *viewport, const std::function<void(size_t, size_t)> &drawFrame, double budgetMs);

private:
	Ref<Mesh> meshOf(const Layout &layout);

	Node3D *m_root = nullptr;
	std::vector<std::pair<int, Ref<Mesh>>> m_meshes; // by Layout::id
	std::vector<Node3D *> m_nodes; // of m_root once drawn, else freed here
};

} // namespace godot
