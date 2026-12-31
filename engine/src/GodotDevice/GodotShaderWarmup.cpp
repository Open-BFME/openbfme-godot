// OpenBFME. GPL-3.0. See GodotShaderWarmup.h.

#include "GodotDevice/GodotShaderWarmup.h"
#include "GodotDevice/GodotTiming.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/directional_light3d.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/memory.hpp>

#include <algorithm>

namespace godot
{
namespace
{
constexpr real_t kFar = 400000.0f; // from the map, beyond any camera's far plane
constexpr size_t kGroup = 24;      // shaders a frame: about half a second when the driver has to build them
} // namespace

ShaderWarmup::ShaderWarmup() { m_root = memnew(Node3D); }

ShaderWarmup::~ShaderWarmup()
{
	for (Node3D *node : m_nodes)
	{
		if (!node->get_parent())
		{
			memdelete(node);
		}
	}
	memdelete(m_root);
}

Ref<Mesh> ShaderWarmup::meshOf(const Layout &layout)
{
	for (const auto &m : m_meshes)
	{
		if (m.first == layout.id())
		{
			return m.second;
		}
	}
	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	PackedVector3Array positions, normals;
	PackedVector2Array uv;
	PackedColorArray colors;
	PackedFloat32Array tangents, custom;
	PackedInt32Array indices;
	for (int i = 0; i < 3; ++i)
	{
		positions.push_back(Vector3(i == 1 ? 0.01f : 0.0f, i == 2 ? 0.01f : 0.0f, 0.0f));
		normals.push_back(Vector3(0, 0, 1));
		uv.push_back(Vector2());
		colors.push_back(Color(1, 1, 1, 1));
		tangents.append_array(PackedFloat32Array(Array::make(1.0f, 0.0f, 0.0f, 1.0f)));
		custom.append_array(PackedFloat32Array(Array::make(0.0f, 0.0f, 1.0f, 0.0f))); // bone 0, weight 1 (GodotW3DInstancer's CUSTOM0)
		indices.push_back(i);
	}
	arrays[Mesh::ARRAY_VERTEX] = positions;
	arrays[Mesh::ARRAY_INDEX] = indices;
	if (layout.normal) arrays[Mesh::ARRAY_NORMAL] = normals;
	if (layout.tangent) arrays[Mesh::ARRAY_TANGENT] = tangents;
	if (layout.color) arrays[Mesh::ARRAY_COLOR] = colors;
	if (layout.uv) arrays[Mesh::ARRAY_TEX_UV] = uv;
	if (layout.uv2) arrays[Mesh::ARRAY_TEX_UV2] = uv;
	uint64_t flags = 0;
	const int customShift[3] = { Mesh::ARRAY_FORMAT_CUSTOM0_SHIFT, Mesh::ARRAY_FORMAT_CUSTOM1_SHIFT, Mesh::ARRAY_FORMAT_CUSTOM2_SHIFT };
	for (int k = 0; k < layout.custom && k < 3; ++k)
	{
		arrays[Mesh::ARRAY_CUSTOM0 + k] = custom;
		flags |= (uint64_t)Mesh::ARRAY_CUSTOM_RGBA_FLOAT << customShift[k];
	}
	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays, Array(), Dictionary(), flags);
	mesh->set_custom_aabb(AABB(Vector3(-50, -50, -50), Vector3(100, 100, 100))); // never culled, wherever the shader moves its vertices
	m_meshes.emplace_back(layout.id(), mesh);
	return mesh;
}

void ShaderWarmup::add(const Ref<Material> &material, const Layout &layout, Instancing instancing, bool castsShadow)
{
	if (material.is_null())
	{
		return;
	}
	GeometryInstance3D *node = nullptr;
	if (instancing == SINGLE)
	{
		MeshInstance3D *single = memnew(MeshInstance3D);
		single->set_mesh(meshOf(layout));
		node = single;
	}
	else
	{
		Ref<MultiMesh> multi;
		multi.instantiate();
		multi->set_transform_format(MultiMesh::TRANSFORM_3D);
		multi->set_use_colors(instancing == MULTI_COLORED);
		multi->set_use_custom_data(true);
		multi->set_mesh(meshOf(layout));
		multi->set_instance_count(1);
		multi->set_instance_transform(0, Transform3D());
		if (instancing == MULTI_COLORED)
		{
			multi->set_instance_color(0, Color(1, 1, 1, 1));
		}
		multi->set_instance_custom_data(0, Color(0, 1, 0, 0)); // a model: palette texel 0, opacity 1
		MultiMeshInstance3D *many = memnew(MultiMeshInstance3D);
		many->set_multimesh(multi);
		node = many;
	}
	node->set_material_override(material);
	node->set_cast_shadows_setting(castsShadow ? GeometryInstance3D::SHADOW_CASTING_SETTING_ON : GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	m_nodes.push_back(node);
}

int64_t ShaderWarmup::draw(Viewport *viewport, const std::function<void(size_t, size_t)> &drawFrame, double budgetMs, int64_t minimum)
{
	RenderingServer *rs = RenderingServer::get_singleton();
	if (!viewport || !rs || m_nodes.empty())
	{
		return 0;
	}
	const double start = timing::nowMs();
	Camera3D *previous = viewport->get_camera_3d();
	Camera3D *camera = memnew(Camera3D);
	viewport->add_child(m_root);
	m_root->set_global_position(Vector3(0, -kFar, 0));
	m_root->add_child(camera);
	camera->set_position(Vector3(0, 0, 60));
	camera->set_far(200.0f);
	camera->make_current();
	DirectionalLight3D *sun = memnew(DirectionalLight3D); // the match's own is made after the load: the casters' shadow pipelines need one
	sun->set_shadow(true);
	sun->set_param(Light3D::PARAM_SHADOW_MAX_DISTANCE, 200.0f);
	m_root->add_child(sun);
	size_t next = 0;
	// Finish the requested model passes before applying the optional FX budget.
	while (next < m_nodes.size() && ((int64_t)next < minimum || timing::elapsedMs(start) < budgetMs))
	{
		const size_t first = next;
		for (const size_t end = std::min(m_nodes.size(), next + kGroup); next < end; ++next)
		{
			m_root->add_child(m_nodes[next]);
		}
		drawFrame(next, m_nodes.size());
		rs->force_sync(); // the render thread has built them when this returns
		// Earlier batches already have pipelines. Do not redraw every warm-up
		// triangle and shadow caster for every subsequent batch.
		for (size_t i = first; i < next; ++i) m_nodes[i]->hide();
	}
	if (previous)
	{
		previous->make_current();
	}
	else
	{
		camera->clear_current(false); // there was none; without this the viewport picks another one when this goes
	}
	viewport->remove_child(m_root);
	return (int64_t)next;
}

} // namespace godot
