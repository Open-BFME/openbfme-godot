// OpenBFME. GPL-3.0.

#include "GodotDevice/GodotLoadProfile.h"
#include "GodotDevice/GodotGammaComposite.h"
#include "GodotDevice/GodotGlowEffect.h"
#include "GodotDevice/GodotW3DInstancer.h"
#include "GodotDevice/GodotShaderWarmup.h"
#include "GodotDevice/GodotTiming.h"

#include <cstdio>

#include "Common/JobSystem.h"
#include "GodotDevice/GodotRetailFileSystem.h"

#include "Common/ArchiveFileSystem.h"
#include "Common/AsciiString.h"
#include "Libraries/WWVegas/WW3D2/hanim.h"
#include "Libraries/WWVegas/WW3D2/motchan.h"
#include "Libraries/WWVegas/WW3D2/w3dsort.h"

#include <cmath>

#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/uniform_set_cache_rd.hpp>
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/geometry_instance3d.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/viewport_texture.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/aabb.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

namespace godot
{

namespace
{
// an image of its own for the renderer: a separate render thread reads it while the next poses are written into `image`
Ref<Image> imageForRenderThread(const Ref<Image> &image)
{
	return Image::create_from_data(image->get_width(), image->get_height(), false, image->get_format(), image->get_data());
}


// An opaque copy at this fade or above stays in the solid batch, with its shadow. Some clips hold a visible pivot at 1 - 2^-23 (MUHaradim_IDLC's arrow):
// decoding noise, not a fade.
constexpr float kSolidFade = 0.999f;
// The instances of one job of a per-instance pass.
constexpr size_t kInstanceGrain = 256;
// How far beyond the exact test a caster is posed already (SAGE units), so that a camera that moves between the update and the draw finds it posed.
constexpr float kShadowPoseSlack = 100.0f;

// lane PERF-HD: every MultiMesh's custom AABB, a box beyond any map. Without one Godot recomputes the AABB over every instance at each set_buffer,
// and an animated model's buffers are rewritten every frame; one MultiMesh holds a model's instances across the whole battlefield, so its own
// box culled nothing anyway
const AABB kMultiMeshBounds(Vector3(-200000.0f, -50000.0f, -200000.0f), Vector3(400000.0f, 100000.0f, 400000.0f));

String toGodot(const std::string &s)
{
	return String::utf8(s.c_str(), (int64_t)s.size());
}

std::string toNative(const String &s)
{
	CharString utf8 = s.utf8();
	return std::string(utf8.get_data(), (size_t)utf8.length());
}

double msSince(const std::chrono::steady_clock::time_point &t0)
{
	return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

const char *kindName(RenderSubObject::Kind k)
{
	switch (k)
	{
	case RenderSubObject::SUB_MESH: return "mesh";
	case RenderSubObject::SUB_BOX: return "box";
	case RenderSubObject::SUB_EMITTER: return "emitter";
	default: return "unresolved";
	}
}

} // namespace

// RenderingDevice texture calls are only valid on the render thread. The node thread copies texel bytes into a
// PackedByteArray and appends work here; call_on_render_thread runs that work in order. The callable is a static
// function bound to this queue (not to W3DInstancer), so NOTIFICATION_PREDELETE can drop the node first.
struct PaletteRdQueue
{
	struct Op
	{
		enum Kind
		{
			Create,
			Upload,
			GpuBankSync,
			GpuPose,
			Release
		} kind = Upload;
		int height = 0;
		int row0 = 0;
		int rows = 0;
		bool full = false;
		PackedByteArray bytes;
		// lane PERF-HD: a partial upload of several runs: `bytes` holds them one after another (padded to the stage's rows), each run (palette row,
		// rows) copied to its place; empty: the one run row0 .. row0 + rows
		std::vector<std::pair<int, int>> runs;
		PackedByteArray fallback; // whole palette, used only if a partial copy is rejected
		Ref<Texture2DRD> sampler;
		// #622: GPU skeletal pose bank sync (append-only byte tails) & compute dispatch payloads
		std::uint32_t pivotsOffset = 0u;
		std::uint32_t clipsOffset = 0u;
		std::uint32_t samplesOffset = 0u;
		PackedByteArray pivotsBytes;
		PackedByteArray clipsBytes;
		PackedByteArray samplesBytes;
		std::uint32_t jobCount = 0u;
	};

	std::mutex mu;
	std::vector<Op> ops;
	bool scheduled = false;
	bool retired = false;
	RID palette;
	int palette_height = 0;
	RID stage;
	int stage_rows = 0;
	// #622: render-thread-owned GPU compute pose pipeline and SSBOs
	RID pose_shader;
	RID pose_pipeline;
	RID pivots_buf;
	RID clips_buf;
	RID samples_buf;
	RID jobs_buf;
	int64_t pivots_cap = 0;
	int64_t clips_cap = 0;
	int64_t samples_cap = 0;
	int64_t jobs_cap = 0;
	int64_t pivots_used = 0;
	int64_t clips_used = 0;
	int64_t samples_used = 0;
	Ref<Texture2DRD> sampler;
	std::atomic<bool> force_full{ false };
	std::atomic<bool> create_failed{ false };
	std::atomic<bool> gpu_pose_failed{ false };
	std::mutex gpu_err_mu;
	std::string gpu_pose_error;
	// lane PERF-CLIENT: the staging byte arrays the render thread is done with, handed out again by take(): an upload of several megabytes a frame
	// allocated (and the system zeroed) a new array every frame
	std::vector<PackedByteArray> spare;

	void enqueue(Op op, bool retire);
	PackedByteArray take(int64_t bytes);
	void give(PackedByteArray &bytes);
	void fail_gpu_pose(const std::string &reason);
};

void PaletteRdQueue::fail_gpu_pose(const std::string &reason)
{
	{
		std::lock_guard<std::mutex> lock(gpu_err_mu);
		if (gpu_pose_error.empty())
		{
			gpu_pose_error = reason;
		}
	}
	gpu_pose_failed.store(true, std::memory_order_release);
}

PackedByteArray PaletteRdQueue::take(int64_t bytes)
{
	PackedByteArray out;
	{
		std::lock_guard<std::mutex> lock(mu);
		size_t best = spare.size();
		for (size_t i = 0; i < spare.size(); ++i)
		{
			if (spare[i].size() == bytes)
			{
				best = i;
				break;
			}
			if (best == spare.size() || spare[i].size() > spare[best].size())
			{
				best = i;
			}
		}
		if (best < spare.size())
		{
			out = std::move(spare[best]);
			spare.erase(spare.begin() + (std::ptrdiff_t)best);
		}
	}
	if (out.size() != bytes)
	{
		out.resize(bytes);
	}
	return out;
}

void PaletteRdQueue::give(PackedByteArray &bytes)
{
	if (bytes.is_empty())
	{
		return;
	}
	std::lock_guard<std::mutex> lock(mu);
	if (spare.size() < 4)
	{
		spare.push_back(std::move(bytes));
	}
	bytes = PackedByteArray();
}

static void palette_rd_apply(int64_t raw)
{
	auto *queue = reinterpret_cast<PaletteRdQueue *>(static_cast<std::intptr_t>(raw));
	if (!queue)
	{
		return;
	}
	std::vector<PaletteRdQueue::Op> batch;
	bool dropping = false;
	Ref<Texture2DRD> held;
	{
		std::lock_guard<std::mutex> lock(queue->mu);
		batch.swap(queue->ops);
		queue->scheduled = false;
		dropping = queue->retired;
		held = queue->sampler;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	RenderingDevice *rd = rs ? rs->get_rendering_device() : nullptr;
	auto free_rid = [&](RID &rid) {
		if (rd && rid.is_valid())
		{
			rd->free_rid(rid);
		}
		rid = RID();
	};
	auto upload_ssbo = [&](RID &buf, int64_t &cap, int64_t &used, uint32_t offset, const PackedByteArray &bytes, bool preserveOld, const char *label) -> bool {
		if (bytes.is_empty())
		{
			return true;
		}
		const int64_t needed = (int64_t)offset + bytes.size();
		if (needed > 0x7FFFFFFFLL)
		{
			queue->fail_gpu_pose(std::string("GPU pose ") + label + " storage buffer exceeded 2 GiB limit");
			return false;
		}
		if (!buf.is_valid() || needed > cap)
		{
			const int64_t prevCap = cap;
			const int64_t alloc = std::min<int64_t>(0x7FFFFFFFLL, std::max<int64_t>(needed, std::max<int64_t>(4096, prevCap * 2)));
			RID created = rd->storage_buffer_create((uint32_t)alloc);
			if (!created.is_valid())
			{
				queue->fail_gpu_pose(std::string("GPU pose ") + label + " storage buffer creation failed");
				return false;
			}
			if (preserveOld && buf.is_valid() && used > 0)
			{
				const int64_t copyLen = std::min<int64_t>(used, (int64_t)offset);
				if (copyLen > 0 && rd->buffer_copy(buf, created, 0u, 0u, (uint32_t)copyLen) != OK)
				{
					rd->free_rid(created);
					queue->fail_gpu_pose(std::string("GPU pose ") + label + " storage buffer copy failed");
					return false;
				}
			}
			free_rid(buf);
			buf = created;
			cap = alloc;
		}
		if (rd->buffer_update(buf, offset, (uint32_t)bytes.size(), bytes) != OK)
		{
			queue->fail_gpu_pose(std::string("GPU pose ") + label + " storage buffer update failed");
			return false;
		}
		used = preserveOld ? std::max<int64_t>(used, needed) : needed;
		return true;
	};
	for (PaletteRdQueue::Op &op : batch)
	{
		if (op.kind == PaletteRdQueue::Op::Create)
		{
			if (!rd || op.height <= 0)
			{
				queue->create_failed.store(true, std::memory_order_release);
				continue;
			}
			const BitField<RenderingDevice::TextureUsageBits> baseUsage = RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT |
				RenderingDevice::TEXTURE_USAGE_CAN_UPDATE_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT |
				RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT;
			const BitField<RenderingDevice::TextureUsageBits> storageUsage = baseUsage | RenderingDevice::TEXTURE_USAGE_STORAGE_BIT;
			Ref<RDTextureFormat> fmt;
			fmt.instantiate();
			fmt->set_width(W3D_PALETTE_WIDTH);
			fmt->set_height(op.height);
			fmt->set_format(RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT);
			const bool wantStorage = !queue->gpu_pose_failed.load(std::memory_order_relaxed);
			fmt->set_usage_bits(wantStorage ? storageUsage : baseUsage);
			Ref<RDTextureView> view;
			view.instantiate();
			RID created = rd->texture_create(fmt, view);
			if (!created.is_valid() && wantStorage)
			{
				queue->fail_gpu_pose("w3d_palette texture could not be created with TEXTURE_USAGE_STORAGE_BIT; falling back to CPU pose evaluation");
				fmt->set_usage_bits(baseUsage);
				created = rd->texture_create(fmt, view);
			}
			const RID previous = queue->palette;
			if (!created.is_valid())
			{
				queue->create_failed.store(true, std::memory_order_release);
				continue;
			}
			queue->palette = created;
			queue->palette_height = op.height;
			queue->create_failed.store(false, std::memory_order_release);
			// Skip the sampler when the node is already going away. A later Release in this batch (or the next) frees the RID.
			if (!dropping && op.sampler.is_valid())
			{
				op.sampler->set_texture_rd_rid(created);
			}
			if (previous.is_valid())
			{
				rd->free_rid(previous);
			}
			free_rid(queue->stage);
			queue->stage_rows = 0;
		}
		else if (op.kind == PaletteRdQueue::Op::GpuBankSync)
		{
			if (!rd || queue->gpu_pose_failed.load(std::memory_order_relaxed))
			{
				continue;
			}
			upload_ssbo(queue->pivots_buf, queue->pivots_cap, queue->pivots_used, op.pivotsOffset, op.pivotsBytes, true, "pivots");
			if (!queue->gpu_pose_failed.load(std::memory_order_relaxed))
			{
				upload_ssbo(queue->clips_buf, queue->clips_cap, queue->clips_used, op.clipsOffset, op.clipsBytes, true, "clips");
			}
			if (!queue->gpu_pose_failed.load(std::memory_order_relaxed))
			{
				upload_ssbo(queue->samples_buf, queue->samples_cap, queue->samples_used, op.samplesOffset, op.samplesBytes, true, "samples");
			}
		}
		else if (op.kind == PaletteRdQueue::Op::GpuPose)
		{
			if (!rd || !queue->palette.is_valid() || queue->gpu_pose_failed.load(std::memory_order_relaxed) || op.jobCount == 0u || op.bytes.is_empty())
			{
				continue;
			}
			if (!queue->pivots_buf.is_valid() || !queue->clips_buf.is_valid() || !queue->samples_buf.is_valid())
			{
				queue->fail_gpu_pose("GPU pose dispatched before bank buffers were uploaded");
				continue;
			}
			if (!queue->pose_shader.is_valid())
			{
				Ref<RDShaderSource> src;
				src.instantiate();
				src->set_language(RenderingDevice::SHADER_LANGUAGE_GLSL);
				src->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, String(W3D_Gpu_Pose_Compute_GLSL()));
				Ref<RDShaderSPIRV> spirv = rd->shader_compile_spirv_from_source(src);
				if (spirv.is_null() || !spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).is_empty())
				{
					const std::string err = spirv.is_valid() ? toNative(spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE)) : std::string("null SPIR-V");
					queue->fail_gpu_pose("GPU pose compute shader compile failed: " + err);
					continue;
				}
				queue->pose_shader = rd->shader_create_from_spirv(spirv);
				queue->pose_pipeline = queue->pose_shader.is_valid() ? rd->compute_pipeline_create(queue->pose_shader) : RID();
				if (!queue->pose_pipeline.is_valid())
				{
					free_rid(queue->pose_shader);
					queue->pose_pipeline = RID();
					queue->fail_gpu_pose("GPU pose compute pipeline creation failed");
					continue;
				}
			}
			int64_t jobsUsed = 0;
			if (!upload_ssbo(queue->jobs_buf, queue->jobs_cap, jobsUsed, 0u, op.bytes, false, "jobs"))
			{
				continue;
			}
			Ref<RDUniform> u0, u1, u2, u3, u4;
			u0.instantiate();
			u0->set_uniform_type(RenderingDevice::UNIFORM_TYPE_IMAGE);
			u0->set_binding(0);
			u0->add_id(queue->palette);
			u1.instantiate();
			u1->set_uniform_type(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER);
			u1->set_binding(1);
			u1->add_id(queue->pivots_buf);
			u2.instantiate();
			u2->set_uniform_type(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER);
			u2->set_binding(2);
			u2->add_id(queue->clips_buf);
			u3.instantiate();
			u3->set_uniform_type(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER);
			u3->set_binding(3);
			u3->add_id(queue->samples_buf);
			u4.instantiate();
			u4->set_uniform_type(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER);
			u4->set_binding(4);
			u4->add_id(queue->jobs_buf);
			TypedArray<Ref<RDUniform>> uniforms;
			uniforms.push_back(u0);
			uniforms.push_back(u1);
			uniforms.push_back(u2);
			uniforms.push_back(u3);
			uniforms.push_back(u4);
			const RID uniformSet = UniformSetCacheRD::get_cache(queue->pose_shader, 0, uniforms);
			if (!uniformSet.is_valid())
			{
				queue->fail_gpu_pose("GPU pose uniform set creation failed");
				continue;
			}
			W3DGpuPosePushConstants pc;
			pc.jobCount = op.jobCount;
			pc.paletteWidthMask = (std::uint32_t)(W3D_PALETTE_WIDTH - 1);
			pc.paletteWidthShift = (std::uint32_t)W3D_PALETTE_WIDTH_LOG2;
			pc.paletteHeight = (std::uint32_t)std::max(0, queue->palette_height);
			PackedByteArray pcBytes;
			pcBytes.resize((int64_t)sizeof(pc));
			std::memcpy(pcBytes.ptrw(), &pc, sizeof(pc));
			const int64_t cl = rd->compute_list_begin();
			rd->compute_list_bind_compute_pipeline(cl, queue->pose_pipeline);
			rd->compute_list_bind_uniform_set(cl, uniformSet, 0);
			rd->compute_list_set_push_constant(cl, pcBytes, (uint32_t)sizeof(pc));
			rd->compute_list_dispatch(cl, (op.jobCount + 63u) / 64u, 1u, 1u);
			rd->compute_list_end();
		}
		else if (op.kind == PaletteRdQueue::Op::Upload)
		{
			if (!rd || !queue->palette.is_valid() || op.bytes.is_empty())
			{
				continue;
			}
			if (op.full)
			{
				rd->texture_update(queue->palette, 0, op.bytes);
				continue;
			}
			// lane PERF-HD: a runs upload's bytes are padded to its stage's rows (one of a few fixed sizes), so the stage is seldom made again
			const int stageRows = op.runs.empty() ? op.rows : (int)(op.bytes.size() / ((int64_t)W3D_PALETTE_WIDTH * 16));
			if (queue->stage_rows != stageRows || !queue->stage.is_valid())
			{
				free_rid(queue->stage);
				Ref<RDTextureFormat> fmt;
				fmt.instantiate();
				fmt->set_width(W3D_PALETTE_WIDTH);
				fmt->set_height(stageRows);
				fmt->set_format(RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT);
				fmt->set_usage_bits(RenderingDevice::TEXTURE_USAGE_CAN_UPDATE_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT);
				Ref<RDTextureView> view;
				view.instantiate();
				queue->stage = rd->texture_create(fmt, view);
				queue->stage_rows = queue->stage.is_valid() ? stageRows : 0;
			}
			bool copied = false;
			if (queue->stage.is_valid())
			{
				rd->texture_update(queue->stage, 0, op.bytes);
				if (op.runs.empty())
				{
					const Error err = rd->texture_copy(queue->stage, queue->palette, Vector3(0, 0, 0), Vector3(0, (real_t)op.row0, 0),
						Vector3(W3D_PALETTE_WIDTH, (real_t)op.rows, 1), 0, 0, 0, 0);
					copied = err == OK;
				}
				else
				{
					copied = true;
					int packed = 0;
					for (const std::pair<int, int> &run : op.runs)
					{
						const Error err = rd->texture_copy(queue->stage, queue->palette, Vector3(0, (real_t)packed, 0), Vector3(0, (real_t)run.first, 0),
							Vector3(W3D_PALETTE_WIDTH, (real_t)run.second, 1), 0, 0, 0, 0);
						copied = copied && err == OK;
						packed += run.second;
					}
				}
			}
			if (!copied)
			{
				// fallback is empty unless the caller already copied the whole image. Do not read PaletteImage here.
				if (!op.fallback.is_empty())
				{
					rd->texture_update(queue->palette, 0, op.fallback);
				}
				queue->force_full.store(true, std::memory_order_release);
			}
		}
		else if (op.kind == PaletteRdQueue::Op::Release)
		{
			if (held.is_valid())
			{
				held->set_texture_rd_rid(RID());
				held.unref();
			}
			free_rid(queue->palette);
			free_rid(queue->stage);
			free_rid(queue->pivots_buf);
			free_rid(queue->clips_buf);
			free_rid(queue->samples_buf);
			free_rid(queue->jobs_buf);
			free_rid(queue->pose_shader); // also frees the compute pipeline created from it
			queue->pose_pipeline = RID();
			queue->palette_height = 0;
			queue->stage_rows = 0;
			queue->pivots_cap = 0;
			queue->clips_cap = 0;
			queue->samples_cap = 0;
			queue->jobs_cap = 0;
			queue->pivots_used = 0;
			queue->clips_used = 0;
			queue->samples_used = 0;
			std::lock_guard<std::mutex> lock(queue->mu);
			queue->sampler.unref();
		}
	}
	if (!dropping)
	{
		for (PaletteRdQueue::Op &op : batch)
		{
			if (op.kind == PaletteRdQueue::Op::Upload || op.kind == PaletteRdQueue::Op::GpuPose)
			{
				queue->give(op.bytes); // the device copied them (texture_update / buffer_update stage their own copy)
			}
		}
	}
	bool destroy = false;
	{
		std::lock_guard<std::mutex> lock(queue->mu);
		if (queue->retired && queue->ops.empty() && !queue->scheduled)
		{
			destroy = true;
		}
	}
	if (destroy)
	{
		delete queue;
	}
}

void PaletteRdQueue::enqueue(Op op, bool retire)
{
	RenderingServer *rs = RenderingServer::get_singleton();
	bool schedule = false;
	{
		std::lock_guard<std::mutex> lock(mu);
		if (retire)
		{
			retired = true;
		}
		if (op.kind == Op::Create && op.sampler.is_valid())
		{
			sampler = op.sampler;
		}
		ops.push_back(std::move(op));
		// call_on_render_thread can run the callable before it returns (the render thread is this thread). Do not hold mu across it:
		// the callable locks mu, and a retired queue deletes itself before the call returns.
		if (!scheduled && rs)
		{
			scheduled = true;
			schedule = true;
		}
	}
	if (schedule)
	{
		rs->call_on_render_thread(callable_mp_static(palette_rd_apply).bind((int64_t)(std::intptr_t)this));
	}
}

W3DInstancer::W3DInstancer()
{
	Epoch = std::chrono::steady_clock::now();
	unsigned hw = std::thread::hardware_concurrency();
	Workers = hw >= 8 ? 4 : (hw >= 4 ? 2 : 1);
}

W3DInstancer::~W3DInstancer()
{
	release_palette_rd();
}

void W3DInstancer::_bind_methods()
{
	ClassDB::bind_method(D_METHOD("setup", "fs"), &W3DInstancer::setup);
	ClassDB::bind_method(D_METHOD("prepare_model_mesh", "model_name", "index"), &W3DInstancer::prepare_model_mesh);
	ClassDB::bind_method(D_METHOD("add_model", "model_name"), &W3DInstancer::add_model);
	ClassDB::bind_method(D_METHOD("get_model_report", "model"), &W3DInstancer::get_model_report);
	ClassDB::bind_method(D_METHOD("add_instance", "model", "transform", "clip", "start_time", "speed"), &W3DInstancer::add_instance, DEFVAL(String()), DEFVAL(0.0), DEFVAL(1.0));
	ClassDB::bind_method(D_METHOD("set_instance_cast_shadow", "instance", "enabled"), &W3DInstancer::set_instance_cast_shadow);
	ClassDB::bind_method(D_METHOD("set_shadow_receiving", "enabled"), &W3DInstancer::set_shadow_receiving);
	ClassDB::bind_method(D_METHOD("set_enhanced_pbr", "enabled"), &W3DInstancer::set_enhanced_pbr);
	ClassDB::bind_method(D_METHOD("get_enhanced_pbr"), &W3DInstancer::get_enhanced_pbr);
	ClassDB::bind_method(D_METHOD("set_object_shroud_texels", "texels", "rect"), &W3DInstancer::set_object_shroud_texels);
	ClassDB::bind_static_method("W3DInstancer", D_METHOD("set_shadow_maps_enabled", "enabled"), &W3DInstancer::set_shadow_maps_enabled);
	ClassDB::bind_static_method("W3DInstancer", D_METHOD("set_shadow_pose_margin", "margin"), &W3DInstancer::set_shadow_pose_margin);
	ClassDB::bind_static_method("W3DInstancer", D_METHOD("set_shadow_light_direction", "direction"), &W3DInstancer::set_shadow_light_direction);
	ClassDB::bind_method(D_METHOD("set_lowest_shadow_receiver", "height"), &W3DInstancer::set_lowest_shadow_receiver);
	ClassDB::bind_static_method("W3DInstancer", D_METHOD("get_shadow_pose_margin"), &W3DInstancer::get_shadow_pose_margin);
	ClassDB::bind_static_method("W3DInstancer", D_METHOD("set_retail_shadow_mapping", "enabled"), &W3DInstancer::set_retail_shadow_mapping); // lane MAPCAST-1
	ClassDB::bind_static_method("W3DInstancer", D_METHOD("get_retail_shadow_mapping"), &W3DInstancer::get_retail_shadow_mapping);
	ClassDB::bind_method(D_METHOD("set_instance_shadow_caster", "instance", "kind"), &W3DInstancer::set_instance_shadow_caster);
	ClassDB::bind_method(D_METHOD("set_instance_transform", "instance", "transform"), &W3DInstancer::set_instance_transform);
	ClassDB::bind_method(D_METHOD("remove_instance", "instance"), &W3DInstancer::remove_instance);
	ClassDB::bind_method(D_METHOD("set_instance_clip", "instance", "clip", "start_time", "speed"), &W3DInstancer::set_instance_clip, DEFVAL(0.0), DEFVAL(1.0));
	ClassDB::bind_method(D_METHOD("set_instance_pose", "instance", "clip0", "frame0", "clip1", "frame1", "percentage"), &W3DInstancer::set_instance_pose, DEFVAL(String()), DEFVAL(0.0), DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("get_instance_count"), &W3DInstancer::get_instance_count);
	ClassDB::bind_method(D_METHOD("get_clip_info", "model", "clip"), &W3DInstancer::get_clip_info);
	ClassDB::bind_method(D_METHOD("set_global_time", "seconds"), &W3DInstancer::set_global_time);
	ClassDB::bind_method(D_METHOD("get_global_time"), &W3DInstancer::get_global_time);
	ClassDB::bind_method(D_METHOD("set_playing", "playing"), &W3DInstancer::set_playing);
	ClassDB::bind_method(D_METHOD("is_playing"), &W3DInstancer::is_playing);
	ClassDB::bind_method(D_METHOD("set_time_scale", "scale"), &W3DInstancer::set_time_scale);
	ClassDB::bind_method(D_METHOD("set_worker_threads", "count"), &W3DInstancer::set_worker_threads);
	ClassDB::bind_method(D_METHOD("get_worker_threads"), &W3DInstancer::get_worker_threads);
	ClassDB::bind_method(D_METHOD("set_gpu_skinning", "enabled"), &W3DInstancer::set_gpu_skinning);
	ClassDB::bind_method(D_METHOD("get_gpu_skinning"), &W3DInstancer::get_gpu_skinning);
	ClassDB::bind_method(D_METHOD("set_pose_culling", "enabled"), &W3DInstancer::set_pose_culling); // lane PERF-3
	ClassDB::bind_method(D_METHOD("set_extra_pose_frustum", "planes"), &W3DInstancer::set_extra_pose_frustum);
	ClassDB::bind_method(D_METHOD("get_pose_culling"), &W3DInstancer::get_pose_culling);
	ClassDB::bind_method(D_METHOD("set_draw_culling", "enabled"), &W3DInstancer::set_draw_culling); // lane GPUPERF-2
	ClassDB::bind_method(D_METHOD("set_level_models", "models"), &W3DInstancer::set_level_models);
	ClassDB::bind_method(D_METHOD("get_draw_culling"), &W3DInstancer::get_draw_culling);
	ClassDB::bind_method(D_METHOD("get_instance_palette", "instance"), &W3DInstancer::get_instance_palette);
	ClassDB::bind_method(D_METHOD("update_now"), &W3DInstancer::update_now);
	ClassDB::bind_method(D_METHOD("update_mappers"), &W3DInstancer::update_mappers);
	ClassDB::bind_method(D_METHOD("get_mapper_state"), &W3DInstancer::get_mapper_state);
	ClassDB::bind_method(D_METHOD("get_bone_position", "instance", "bone"), &W3DInstancer::get_bone_position);
	ClassDB::bind_method(D_METHOD("get_stats"), &W3DInstancer::get_stats);
	ClassDB::bind_method(D_METHOD("get_errors"), &W3DInstancer::get_errors);
	ClassDB::bind_method(D_METHOD("get_warnings"), &W3DInstancer::get_warnings);
	ClassDB::bind_method(D_METHOD("set_sort_camera", "transform"), &W3DInstancer::set_sort_camera);
	ClassDB::bind_method(D_METHOD("get_draw_order", "model", "draw"), &W3DInstancer::get_draw_order);
	ClassDB::bind_method(D_METHOD("set_instance_hidden_subobjects", "instance", "names"), &W3DInstancer::set_instance_hidden_subobjects);
	ClassDB::bind_method(D_METHOD("set_auto_update", "enabled"), &W3DInstancer::set_auto_update);
	ClassDB::bind_method(D_METHOD("set_house_colors_enabled", "enabled"), &W3DInstancer::set_house_colors_enabled);
	ClassDB::bind_method(D_METHOD("get_house_colors_enabled"), &W3DInstancer::get_house_colors_enabled);
	ClassDB::bind_method(D_METHOD("set_instance_house_color", "instance", "color"), &W3DInstancer::set_instance_house_color);
	ClassDB::bind_method(D_METHOD("add_model_colored", "model", "kind", "colors"), &W3DInstancer::add_model_colored); // lane CAH-2
	ClassDB::bind_method(D_METHOD("set_instance_infantry_light", "instance", "infantry"), &W3DInstancer::set_instance_infantry_light);
	ClassDB::bind_method(D_METHOD("set_model_glow", "model", "emissive_only"), &W3DInstancer::set_model_glow);
	ClassDB::bind_method(D_METHOD("set_instance_opacity", "instance", "opacity"), &W3DInstancer::set_instance_opacity);
	ClassDB::bind_method(D_METHOD("set_instance_tint", "instance", "tint"), &W3DInstancer::set_instance_tint);
	ClassDB::bind_method(D_METHOD("get_instance_tint", "instance"), &W3DInstancer::get_instance_tint);
	ClassDB::bind_method(D_METHOD("set_instance_occlusion", "instance", "occluder", "slot"), &W3DInstancer::set_instance_occlusion); // lane OCCLUDE-1
	ClassDB::bind_method(D_METHOD("get_occlusion_pass_counts"), &W3DInstancer::get_occlusion_pass_counts);
	ClassDB::bind_method(D_METHOD("get_auto_update"), &W3DInstancer::get_auto_update);
	ClassDB::bind_method(D_METHOD("probe_shaders", "origin"), &W3DInstancer::probe_shaders);
}

void W3DInstancer::_ready()
{
	set_process(AutoUpdate);
}

void W3DInstancer::set_alpha_override(bool enabled)
{
	AlphaOverride = enabled;
	if (Materials)
	{
		Materials->Set_Alpha_Override(enabled);
	}
}

void W3DInstancer::set_house_colors_enabled(bool enabled)
{
	HouseColorEnabled = enabled;
	if (Materials)
	{
		Materials->Set_House_Colors(enabled && HouseColorsLoaded ? &HouseColors : nullptr);
	}
}

void W3DInstancer::set_instance_house_color(int64_t instance, const Color &color)
{
	if (instance < 0 || instance >= (int64_t)Instances.size()) return;
	Instance &inst = Instances[(size_t)instance];

	inst.HcPacked = color.a < 0.5f ? 0.0f : W3D_Pack_House_Color((int)std::lround(color.r * 255.0f), (int)std::lround(color.g * 255.0f), (int)std::lround(color.b * 255.0f));
	note_pose_dirty();
	mark_model(instance);
}

void W3DInstancer::set_model_glow(int64_t model, bool emissive_only)
{
	if (model < 0 || (size_t)model >= Models.size())
	{
		warn("set_model_glow: unknown model " + std::to_string(model));
		return;
	}
	for (DrawItem &d : Models[(size_t)model]->Draws)
	{
		bool glow = true;
		if (emissive_only)
		{
			// MeshClass::Render: the mesh's first vertex material, emissive above 0.01 in any channel
			glow = false;
			for (const MeshDrawSurface &surface : d.Mesh->Data->Surfaces)
			{
				if (surface.HasVertexMaterial)
				{
					const W3dRGBStruct &e = surface.VertexMaterial.Emissive;
					glow = e.R / 255.0f > 0.01f || e.G / 255.0f > 0.01f || e.B / 255.0f > 0.01f;
					break;
				}
			}
		}
		const uint32_t layers = d.Node->get_layer_mask();
		d.Node->set_layer_mask(glow ? (layers | GlowPass::kGlowLayer) : (layers & ~GlowPass::kGlowLayer));
		for (auto *node : d.FadeNodes) node->set_layer_mask(d.Node->get_layer_mask());
		for (LevelBatch &lighter : d.Lighter)
			if (lighter.Node) lighter.Node->set_layer_mask(d.Node->get_layer_mask());
	}
}

void W3DInstancer::set_instance_infantry_light(int64_t instance, bool infantry)
{
	if (instance < 0 || instance >= (int64_t)Instances.size()) return;
	Instances[(size_t)instance].InfantryLight = infantry;
	note_pose_dirty();
	mark_model(instance);
}

void W3DInstancer::set_instance_sway(int64_t instance, int type)
{
	if (instance < 0 || instance >= (int64_t)Instances.size() || type < 0 || type > 10) return;
	Instances[(size_t)instance].Sway = type;
	note_pose_dirty();
	mark_model(instance);
}

void W3DInstancer::set_instance_fogged(int64_t instance, bool fogged)
{
	if (instance < 0 || instance >= (int64_t)Instances.size() || Instances[(size_t)instance].Fogged == fogged) return;
	Instances[(size_t)instance].Fogged = fogged;
	note_pose_dirty();
	mark_model(instance);
}

void W3DInstancer::set_instance_scene_fog(int64_t instance, bool fog)
{
	if (instance < 0 || instance >= (int64_t)Instances.size() || Instances[(size_t)instance].NoSceneFog == !fog) return;
	Instances[(size_t)instance].NoSceneFog = !fog;
	note_pose_dirty();
	mark_model(instance);
}

void W3DInstancer::set_instance_occlusion(int64_t instance, bool occluder, int slot)
{
	if (instance < 0 || instance >= (int64_t)Instances.size()) return;
	if (slot < 0 || slot >= W3D_OCCLUSION_SLOTS)
	{
		warn("set_instance_occlusion: slot " + std::to_string(slot) + " is out of 0 .. " + std::to_string(W3D_OCCLUSION_SLOTS - 1) + ": not an occludee");
		slot = 0;
	}
	Instance &inst = Instances[(size_t)instance];
	if (inst.Occluder == occluder && inst.OcclusionSlot == slot) return;
	inst.Occluder = occluder;
	inst.OcclusionSlot = slot;
	if (occluder || slot != 0)
	{
		for (DrawItem &d : Models[(size_t)inst.Model]->Draws)
		{
			ensure_occlusion_passes(*d.Mesh, occluder, slot != 0);
			for (LevelBatch &lighter : d.Lighter)
				if (lighter.Mesh) ensure_occlusion_passes(*lighter.Mesh, occluder, slot != 0);
		}
	}
	note_pose_dirty();
	mark_model(instance);
}

void W3DInstancer::set_instance_cast_shadow(int64_t instance, bool enabled)
{
	// lane MAPCAST-1 (review of #407): the boolean form sets the whole caster kind, so `false` also ends a kind-2 (retail map only) caster
	set_instance_shadow_caster(instance, enabled ? 1 : 0);
}

void W3DInstancer::set_instance_shadow_caster(int64_t instance, int kind)
{
	if (instance < 0 || instance >= (int64_t)Instances.size()) return;
	Instance &inst = Instances[(size_t)instance];
	const bool always = kind == 1, mapped = kind == 2;
	if (inst.Removed || (inst.CastShadow == always && inst.CastShadowMapped == mapped)) return;
	inst.CastShadow = always;
	inst.CastShadowMapped = mapped;
	note_pose_dirty();
	mark_model(instance);
}

void W3DInstancer::ensure_occlusion_passes(MeshGpu &gpu, bool mark, bool color)
{
	if ((!mark || gpu.HasMark) && (!color || gpu.HasColor)) return;
	gpu.HasMark = gpu.HasMark || mark;
	gpu.HasColor = gpu.HasColor || color;
	gpu.MarkPasses.resize(gpu.Materials.size());
	gpu.ColorPasses.resize(gpu.Materials.size());
	for (size_t i = 0; i < gpu.Materials.size() && i < gpu.Keys.size(); ++i)
	{
		const W3DShaderKey &base = gpu.Keys[i];
		// retail renders the whole object into the stencil; here the opaque surfaces (the blended ones draw in the transparent pass, sorted with
		// the passes, and their alpha mostly leaves no shape)
		if (base.Blend != W3D_GODOT_BLEND_OPAQUE || base.AlphaOverride || !base.DepthWrite || base.DepthTestDisabled) continue;
		auto make = [&](int pass, int priority) {
			W3DShaderKey k = base;
			k.OcclusionPass = pass;
			k.SelectionDecals = false; // lane SELWALL-1: a marker pass draws no decal
			Ref<ShaderMaterial> m = gpu.Materials[i]->duplicate(); // the surface's textures and colours: the passes keep its alpha test
			m->set_shader(Materials->Get_Shader(k));
			m->set_render_priority(priority);
			m->set_next_pass(Ref<Material>());
			AllMaterials.push_back(m); // the palette binding follows (rebuild_layout)
			m->set_shader_parameter("w3d_palette", palette_sampler());
			return m;
		};
		if (gpu.HasMark && gpu.MarkPasses[i].is_null()) gpu.MarkPasses[i] = make(W3D_OCCLUSION_PASS_MARK, W3D_OCCLUSION_PRIORITY_MARK);
		if (gpu.HasColor && gpu.ColorPasses[i].is_null()) gpu.ColorPasses[i] = make(W3D_OCCLUSION_PASS_COLOR, W3D_OCCLUSION_PRIORITY_COLOR);
		// the chain: surface -> mark -> colour (either may be absent)
		const Ref<ShaderMaterial> &mk = gpu.MarkPasses[i];
		const Ref<ShaderMaterial> &co = gpu.ColorPasses[i];
		if (mk.is_valid())
		{
			mk->set_next_pass(co);
			gpu.Materials[i]->set_next_pass(mk);
		}
		else
		{
			gpu.Materials[i]->set_next_pass(co);
		}
	}
}

bool W3DInstancer::instance_outside(int64_t instance, const std::vector<Plane> &frustum)
{
	return instance_outside(instance, frustum, is_inside_tree() ? get_global_transform() : get_transform());
}

bool W3DInstancer::instance_outside(int64_t instance, const std::vector<Plane> &frustum, const Transform3D &nodeXf) const
{
	if (frustum.empty() || instance < 0 || instance >= (int64_t)Instances.size() || Instances[(size_t)instance].Removed) return false;
	const Instance &inst = Instances[(size_t)instance];
	const Vector3 centre = nodeXf.xform(inst.Xf.origin);
	const Vector3 sc = inst.Xf.basis.get_scale_abs();
	const Vector3 ns = nodeXf.basis.get_scale_abs();
	const real_t r = Models[(size_t)inst.Model]->CullRadius * std::max(sc.x, std::max(sc.y, sc.z)) * std::max(ns.x, std::max(ns.y, ns.z));
	for (const Plane &pl : frustum)
	{
		if (pl.distance_to(centre) > r) return true;
	}
	return false;
}

Dictionary W3DInstancer::get_occlusion_pass_counts() const
{
	int marks = 0, colors = 0;
	std::set<const MeshGpu *> seen;
	for (const std::unique_ptr<Model> &mp : Models)
	{
		for (const DrawItem &d : mp->Draws)
		{
			for (const MeshGpu *mesh : { d.Mesh.get(), d.Lighter[0].Mesh.get(), d.Lighter[1].Mesh.get() })
			{
				if (!mesh || !seen.insert(mesh).second) continue;
				for (const Ref<ShaderMaterial> &m : mesh->MarkPasses) marks += m.is_valid() ? 1 : 0;
				for (const Ref<ShaderMaterial> &m : mesh->ColorPasses) colors += m.is_valid() ? 1 : 0;
			}
		}
	}
	Dictionary r;
	r["marks"] = marks;
	r["colors"] = colors;
	return r;
}

void W3DInstancer::set_instance_opacity(int64_t instance, double opacity)
{
	if (instance < 0 || instance >= (int64_t)Instances.size()) return;
	const float o = opacity < 0.0 ? 0.0f : (opacity > 1.0 ? 1.0f : (float)opacity);
	if (Instances[(size_t)instance].Opacity == o) return;
	Instances[(size_t)instance].Opacity = o;
	note_pose_dirty();
	mark_model(instance);
}

void W3DInstancer::set_instance_particle_material(int64_t instance, float packed)
{
	if (instance < 0 || instance >= (int64_t)Instances.size() || Instances[(size_t)instance].HcPacked == packed) return;
	Instances[(size_t)instance].HcPacked = packed;
	note_pose_dirty();
	mark_model(instance);
}

bool W3DInstancer::has_model(const std::string &name)
{
	return Assets && Assets->Create_Render_Obj(name, nullptr) != nullptr;
}

bool W3DInstancer::has_clip(const std::string &clip)
{
	std::string error;
	return Assets && Assets->Get_HAnim(clip, &error) != nullptr;
}

void W3DInstancer::set_instance_tint(int64_t instance, const Vector3 &tint)
{
	if (instance < 0 || instance >= (int64_t)Instances.size()) return;
	Instance &inst = Instances[(size_t)instance];
	if (inst.Tint == tint) return;
	inst.Tint = tint;
	TintsDirty.store(true, std::memory_order_relaxed);
	note_pose_dirty();
}

Vector3 W3DInstancer::get_instance_tint(int64_t instance) const
{
	return instance >= 0 && instance < (int64_t)Instances.size() ? Instances[(size_t)instance].Tint : Vector3();
}

// lane TINT-1: equal colours share a texel (a whole host under one charge effect is one). Only a changed slot rewrites the instance's batches
void W3DInstancer::assign_tint_slots()
{
	if (PaletteImage.is_null() || !TintsDirty.exchange(false, std::memory_order_relaxed))
	{
		return;
	}
	std::map<std::array<float, 3>, int> slots;
	bool full = false;
	float *texels = reinterpret_cast<float *>(PaletteImage->ptrw());
	for (size_t i = 0; i < Instances.size(); ++i)
	{
		Instance &inst = Instances[i];
		if (inst.Removed)
		{
			continue;
		}
		int slot = 0;
		if (inst.Tint != Vector3())
		{
			const std::array<float, 3> key = { (float)inst.Tint.x, (float)inst.Tint.y, (float)inst.Tint.z };
			auto it = slots.find(key);
			if (it == slots.end() && (int)slots.size() + 1 < W3D_TINT_SLOTS)
			{
				it = slots.emplace(key, (int)slots.size() + 1).first;
				float *t = texels + it->second * 4;
				t[0] = key[0];
				t[1] = key[1];
				t[2] = key[2];
				t[3] = 0.0f;
			}
			full = full || it == slots.end();
			slot = it == slots.end() ? 0 : it->second;
		}
		if (slot != inst.TintSlot)
		{
			inst.TintSlot = slot;
			mark_model((int64_t)i);
		}
	}
	if (full)
	{
		warn("set_instance_tint: more than " + std::to_string(W3D_TINT_SLOTS - 1) + " different tints at once; the rest are drawn without");
	}
	if (!slots.empty())
	{
		note_palette_rows(0, W3D_TINT_SLOTS);
	}
}

void W3DInstancer::set_auto_update(bool enabled)
{
	AutoUpdate = enabled;
	set_process(enabled && is_inside_tree());
}

// ---- worker pool -----------------------------------------------------------------------------------------------------

// lane PERF-2: the slices run on the process's client job pool (JobSystem::client()) instead of a pool of threads per instancer (two instancers and the
// client pool were three sets of threads competing for the cores). Each slice writes only its own instances / draw items. Lane PERF-3: `Workers` sets the
// slice size (four slices per worker, at least 32 items each) instead of the number of slices, so the pool's threads share the work out as they come free.
void W3DInstancer::set_worker_threads(int count)
{
	count = std::max(1, std::min(count, 32));
	Workers = count;
}

void W3DInstancer::set_gpu_skinning(bool enabled)
{
	if (GpuSkinning == enabled)
	{
		return;
	}
	GpuSkinning = enabled;
	for (Instance &inst : Instances)
	{
		if (!inst.Removed && inst.GpuPosed)
		{
			inst.PoseStale = true;
			if (!enabled)
			{
				inst.GpuPosed = false;
				inst.CpuPoseValid = false;
				inst.HasLastGpuJob = false;
				inst.LastGpuAnim0 = nullptr;
				inst.LastGpuAnim1 = nullptr;
				inst.LastGpuVisClip0 = nullptr;
				inst.LastGpuVisClip1 = nullptr;
				inst.LastGpuVisPct = -1.0f;
			}
		}
	}
	note_pose_dirty();
}

void W3DInstancer::run_parallel(size_t count, const std::function<void(size_t, size_t)> &fn)
{
	if (Workers <= 1 || count < 64)
	{
		fn(0, count);
		return;
	}
	// lane PERF-3: four chunks per thread (at least 32 items each): the threads that finish early take the remaining chunks, so one slow slice (blended
	// poses, many pivots) or a late worker no longer holds the render thread
	const size_t slice = std::max<size_t>(32, (count + (size_t)Workers * 4 - 1) / ((size_t)Workers * 4));
	JobSystem::client().parallelFor(count, slice, [&fn](size_t, size_t begin, size_t end) { fn(begin, end); });
}

// ---- setup / models --------------------------------------------------------------------------------------------------

Dictionary W3DInstancer::setup(const Ref<RetailFileSystem> &fs)
{
	Dictionary result;
	PackedStringArray errors;
	if (fs.is_null() || !fs->is_mounted() || fs->archive_fs() == nullptr)
	{
		errors.push_back("retail file system is not mounted");
	}
	else
	{
		if (PaletteQueue)
		{
			release_palette_rd();
		}
		GpuBank.clear();
		GpuBankUploadedVersion = 0u;
		GpuUploadedPivots = 0u;
		GpuUploadedClips = 0u;
		GpuUploadedSamples = 0u;
		GpuPoseFailed = false;
		FsRef = fs;
		Source = fs->renderW3DSource(); // lane SDK-0: the asset packs in front (render side only)
		ConvertedMeshes.clear();
		MeshConversionHits = 0;
		Assets.reset(new WW3DAssetManager(*Source));
		Materials.reset(new W3DMaterialFactory(*fs->archive_fs(), fs->w3dTextureCache()));
		Materials->Set_Asset_Packs(fs->assetPacks().empty() ? nullptr : &fs->assetPacks());
		Materials->Set_Alpha_Override(AlphaOverride); // lane BUILD-5 r3
		Materials->Set_Enhanced_Pbr(EnhancedPbrEnabled);
		// housecolor.ini: the table only names which textures have a house texture; applying it is stop S-022 (reported per surface).
		// A missing or malformed file is an error, not an empty table.
		std::vector<std::uint8_t> hcBytes;
		std::string hcError;
		HouseColors = HouseColorTable();
		HouseColorsLoaded = false;
		if (!Source->Read("data\\ini\\housecolor.ini", hcBytes, &hcError))
		{
			errors.push_back(toGodot("housecolor.ini: " + hcError));
		}
		else if (!HouseColors.Parse(std::string(hcBytes.begin(), hcBytes.end()), &hcError))
		{
			errors.push_back(toGodot("housecolor.ini: " + hcError));
		}
		else
		{
			HouseColorsLoaded = true;
		}
	}
	result["ok"] = errors.is_empty();
	result["errors"] = errors;
	return result;
}

std::shared_ptr<W3DInstancer::MeshGpu> W3DInstancer::build_mesh(const MeshModelClass &mesh, std::vector<std::string> &errors)
{
	const std::string key = AsciiStringUtil::lowered(mesh.Get_Name()) + BuildSuffix; // lane CAH-2: a colour set's meshes have their own materials
	auto cached = MeshCache.find(key);
	if (cached != MeshCache.end())
	{
		return cached->second;
	}
	LoadTimer meshTime(&LoadProfile::mesh);
	std::shared_ptr<MeshGpu> gpu = std::make_shared<MeshGpu>();
	// A floor changes the surface order, so it must never mutate a model's
	// shared geometry. Colour and texture variants only change materials.
	const bool floor = Materials && Materials->Is_Floor();
	auto converted = floor ? ConvertedMeshes.end() : ConvertedMeshes.find(&mesh);
	if (converted != ConvertedMeshes.end())
	{
		gpu->Data = converted->second;
		++MeshConversionHits;
	}
	else
	{
		auto data = std::make_shared<MeshRenderData>();
		std::string error;
		if (!Build_Mesh_Render_Data(mesh, *data, &error))
		{
			errors.push_back(error);
			MeshCache[key] = nullptr;
			return nullptr;
		}
		if (floor) Apply_Floor_Draw_Order(*data);
		else ConvertedMeshes.emplace(&mesh, data);
		gpu->Data = std::move(data);
	}
	const MeshRenderData &d = *gpu->Data;
	const int64_t nv = (int64_t)d.NumVertices;
	gpu->Mesh.instantiate();
	W3D_Collect_Mesh_Stops(d, gpu->Stops);

	PackedVector3Array positions, normals;
	positions.resize(nv);
	normals.resize(nv);
	for (int64_t v = 0; v < nv; ++v)
	{
		positions.set(v, Vector3(d.Position[v * 3], d.Position[v * 3 + 1], d.Position[v * 3 + 2]));
		normals.set(v, Vector3(d.Normal[v * 3], d.Normal[v * 3 + 1], d.Normal[v * 3 + 2]));
	}
	PackedFloat32Array tangents;
	if (!d.Tangent.empty())
	{
		tangents.resize(nv * 4);
		for (int64_t v = 0; v < nv; ++v)
		{
			// Godot's BINORMAL = cross(NORMAL, TANGENT.xyz) * w is made the file's bitangent: retail's vertex buffer holds it raw and
			// normalmapped.fxo blob 22 negates it (the generated shader's fx = -BINORMAL); S-023
			tangents.set(v * 4 + 0, d.Tangent[v * 3]);
			tangents.set(v * 4 + 1, d.Tangent[v * 3 + 1]);
			tangents.set(v * 4 + 2, d.Tangent[v * 3 + 2]);
			tangents.set(v * 4 + 3, Godot_Tangent_Sign(&d.Normal[v * 3], &d.Tangent[v * 3], &d.Bitangent[v * 3]));
		}
	}
	PackedFloat32Array custom0, custom1, custom2;
	if (d.Skin)
	{
		custom0.resize(nv * 4);
		for (int64_t v = 0; v < nv; ++v)
		{
			custom0.set(v * 4 + 0, (float)d.Bone0[v]);
			custom0.set(v * 4 + 1, (float)d.Bone1[v]);
			custom0.set(v * 4 + 2, d.Weight0[v]);
			custom0.set(v * 4 + 3, d.Weight1[v]);
		}
		if (d.DualBone)
		{
			custom1.resize(nv * 4);
			custom2.resize(nv * 4);
			for (int64_t v = 0; v < nv; ++v)
			{
				for (int k = 0; k < 3; ++k)
				{
					custom1.set(v * 4 + k, d.Position1[v * 3 + k]);
					custom2.set(v * 4 + k, d.Normal1[v * 3 + k]);
				}
				custom1.set(v * 4 + 3, 0.0f);
				custom2.set(v * 4 + 3, 0.0f);
			}
		}
	}

	bool houseStopped = false;
	for (const MeshDrawSurface &surf : d.Surfaces)
	{
		W3D_Collect_Surface_Stops(d, surf, mesh, HouseColorsLoaded && !HouseColorEnabled ? &HouseColors : nullptr, gpu->Stops); // S-119 replaces S-022 when enabled
		if (surf.Kind == MATERIAL_CLASSIC && surf.State.NeverDraws)
		{
			gpu->Notes.push_back("surface with depth function NEVER skipped");
			continue;
		}
		const bool blends = surf.Kind == MATERIAL_CLASSIC && surf.State.Blend != W3D_GODOT_BLEND_OPAQUE && surf.State.Blend != W3D_GODOT_BLEND_NONE;
		if (blends && surf.Sorted)
		{
			gpu->HasSorted = true;
			gpu->SortPriorities.insert(std::clamp(surf.Pass - std::min(surf.SortLevel, 31) * 4, -128, 127)); // the render_priority the material gets
		}
		Array arrays;
		arrays.resize(Mesh::ARRAY_MAX);
		arrays[Mesh::ARRAY_VERTEX] = positions;
		arrays[Mesh::ARRAY_NORMAL] = normals;
		const int uv0 = surf.StageUVStream[0];
		const int uv1 = surf.StageUVStream[1];
		const int shared = uv0 >= 0 ? uv0 : uv1;
		if (shared >= 0)
		{
			PackedVector2Array uv;
			uv.resize(nv);
			const std::vector<float> &src = d.PassUV[(size_t)shared].UV;
			for (int64_t v = 0; v < nv; ++v) uv.set(v, Vector2(src[v * 2], src[v * 2 + 1]));
			arrays[Mesh::ARRAY_TEX_UV] = uv;
		}
		bool hasUv2 = false;
		if (uv1 >= 0 && uv0 >= 0 && uv1 != uv0)
		{
			PackedVector2Array uv;
			uv.resize(nv);
			const std::vector<float> &src = d.PassUV[(size_t)uv1].UV;
			for (int64_t v = 0; v < nv; ++v) uv.set(v, Vector2(src[v * 2], src[v * 2 + 1]));
			arrays[Mesh::ARRAY_TEX_UV2] = uv;
			hasUv2 = true;
		}
		if (surf.HasDCG)
		{
			PackedColorArray colors;
			colors.resize(nv);
			const std::vector<std::uint8_t> &src = d.PassDCG[(size_t)surf.Pass];
			for (int64_t v = 0; v < nv; ++v) colors.set(v, Color(src[v * 4] / 255.0f, src[v * 4 + 1] / 255.0f, src[v * 4 + 2] / 255.0f, src[v * 4 + 3] / 255.0f));
			arrays[Mesh::ARRAY_COLOR] = colors;
		}
		if (!tangents.is_empty() && d.Camera == MESH_CAMERA_NONE) arrays[Mesh::ARRAY_TANGENT] = tangents;
		uint64_t flags = 0;
		if (d.Skin)
		{
			arrays[Mesh::ARRAY_CUSTOM0] = custom0;
			flags |= (uint64_t)Mesh::ARRAY_CUSTOM_RGBA_FLOAT << Mesh::ARRAY_FORMAT_CUSTOM0_SHIFT;
			if (d.DualBone)
			{
				arrays[Mesh::ARRAY_CUSTOM1] = custom1;
				arrays[Mesh::ARRAY_CUSTOM2] = custom2;
				flags |= (uint64_t)Mesh::ARRAY_CUSTOM_RGBA_FLOAT << Mesh::ARRAY_FORMAT_CUSTOM1_SHIFT;
				flags |= (uint64_t)Mesh::ARRAY_CUSTOM_RGBA_FLOAT << Mesh::ARRAY_FORMAT_CUSTOM2_SHIFT;
			}
		}
		PackedInt32Array indices;
		indices.resize((int64_t)surf.Indices.size());
		for (size_t t = 0; t + 2 < surf.Indices.size() + 0; t += 3)
		{
			// W3D front faces are counter-clockwise; Godot's are clockwise: swap the last two
			indices.set((int64_t)t, (int32_t)surf.Indices[t]);
			indices.set((int64_t)t + 1, (int32_t)surf.Indices[t + 2]);
			indices.set((int64_t)t + 2, (int32_t)surf.Indices[t + 1]);
		}
		arrays[Mesh::ARRAY_INDEX] = indices;
		LoadTimer geometryTime(&LoadProfile::geometry);
		gpu->Mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays, Array(), Dictionary(), flags);
		geometryTime.finish();
		const int surfaceIndex = gpu->Mesh->get_surface_count() - 1;

		LoadTimer materialTime(&LoadProfile::material);
		W3DMaterialResult mat = Materials->Create(d, surf, mesh, hasUv2);
		materialTime.finish();
		gpu->Mesh->surface_set_material(surfaceIndex, mat.Material);
		gpu->Materials.push_back(mat.Material);
		gpu->Keys.push_back(mat.Key);
		if (mat.Key.Blend == W3D_GODOT_BLEND_OPAQUE && !mat.Key.AlphaOverride) gpu->HasOpaque = true;
		for (const W3DMapperBinding &b : mat.Mappers) gpu->Mappers.push_back(b);
		for (const std::string &n : mat.Notes) gpu->Notes.push_back(n);
		for (const std::string &e : mat.Errors) gpu->Errors.push_back(e);
		if (surf.Kind == MATERIAL_FX) gpu->UsesFx = true;
		if (mat.Key.HouseColor && !houseStopped)
		{
			houseStopped = true;
			W3DStopHit h;
			h.Id = "S-119";
			h.Message = W3D_Stop_Message("S-119", mesh.Get_Name() + (mat.Key.HouseColorBaked
			 ? ": house texels recoloured before filtering, combined after the light as retail's DefaultW3D.fx / fixed-function rules do; the owner's colour source is inferred (S-119)"
			 : ": instance colour recolours the filtered house texel as RW 0x531C77 kind 1 (retail recolours before filtering), combined after the light; the owner's colour source is inferred (S-119)"));
			gpu->Stops.push_back(h);
		}
	}
	// vertices are in bone space for rigid meshes and skins: the pose decides where they land, so no useful bounds here
	gpu->Mesh->set_custom_aabb(AABB(Vector3(-400, -400, -400), Vector3(800, 800, 800)));

	// Enhanced-mode data-driven emissive light hint extraction (runs once per unique mesh; zero hardcoded names).
	// Locates glowing additive/emissive surfaces and saturated ice-blue / warm-fire / emerald-rune texel clusters
	// directly in model space so Forward+ clustered OmniLight3D pools light up fortresses, braziers, spires & runes.
	{
		struct Accum
		{
			Vector3 posSum;
			Vector3 colSum;
			int count = 0;
			Vector3 minP = Vector3(1e9f, 1e9f, 1e9f);
			Vector3 maxP = Vector3(-1e9f, -1e9f, -1e9f);
			void add(const Vector3 &p, float r, float g, float b)
			{
				posSum += p;
				colSum += Vector3(r, g, b);
				minP = minP.min(p);
				maxP = maxP.max(p);
				++count;
			}
		};
		Accum iceAcc, fireAcc, runeAcc, addAcc;
		const size_t nSurf = std::min(d.Surfaces.size(), gpu->Materials.size());
		for (size_t si = 0; si < nSurf; ++si)
		{
			const MeshDrawSurface &surf = d.Surfaces[si];
			const W3DShaderKey &sk = gpu->Keys[si];
			if (sk.Vegetation || sk.OcclusionPass || surf.Indices.empty())
			{
				continue;
			}
			const bool isAdd = (sk.Blend == W3D_GODOT_BLEND_ADD || sk.Blend == W3D_GODOT_BLEND_ADD_ALPHA || sk.Blend == W3D_GODOT_BLEND_APPROX_ADD);
			Ref<Image> texImg;
			if (sk.Tex[0] && gpu->Materials[si].is_valid())
			{
				Variant tv = gpu->Materials[si]->get_shader_parameter("w3d_tex0");
				Ref<Texture2D> tex = tv;
				if (tex.is_valid())
				{
					texImg = tex->get_image();
					if (texImg.is_valid() && !texImg->is_empty() && texImg->get_width() <= 1024 && texImg->get_height() <= 1024)
					{
						if (texImg->is_compressed())
						{
							texImg = texImg->duplicate();
							if (texImg->decompress() != OK)
							{
								texImg.unref();
							}
						}
					}
					else
					{
						texImg.unref();
					}
				}
			}
			const int uvStream = surf.StageUVStream[0];
			const bool hasUV = uvStream >= 0 && (size_t)uvStream < d.PassUV.size() && !d.PassUV[(size_t)uvStream].UV.empty() && texImg.is_valid();
			const int tw = hasUV ? texImg->get_width() : 0;
			const int th = hasUV ? texImg->get_height() : 0;
			const size_t step = std::max<size_t>(1, surf.Indices.size() / 384);
			for (size_t k = 0; k < surf.Indices.size(); k += step)
			{
				const std::uint32_t vi = surf.Indices[k];
				if ((size_t)vi * 3 + 2 >= d.Position.size())
				{
					continue;
				}
				const Vector3 gp(d.Position[(size_t)vi * 3], d.Position[(size_t)vi * 3 + 2], -d.Position[(size_t)vi * 3 + 1]);
				float r = 1.0f, g = 1.0f, b = 1.0f;
				if (hasUV && (size_t)vi * 2 + 1 < d.PassUV[(size_t)uvStream].UV.size())
				{
					const float u = d.PassUV[(size_t)uvStream].UV[(size_t)vi * 2];
					const float v = d.PassUV[(size_t)uvStream].UV[(size_t)vi * 2 + 1];
					const float fu = u - std::floor(u);
					const float fv = v - std::floor(v);
					const int px = std::clamp((int)(fu * (float)tw), 0, tw - 1);
					const int py = std::clamp((int)(fv * (float)th), 0, th - 1);
					const Color c = texImg->get_pixel(px, py);
					r = c.r;
					g = c.g;
					b = c.b;
				}
				const float cmax = std::max(r, std::max(g, b));
				const float cmin = std::min(r, std::min(g, b));
				const float sat = cmax > 0.01f ? (cmax - cmin) / cmax : 0.0f;
				const Variant emVar = gpu->Materials[si].is_valid() ? gpu->Materials[si]->get_shader_parameter("w3d_emissive") : Variant();
				const Vector3 emVec = emVar.get_type() == Variant::VECTOR3 ? (Vector3)emVar : Vector3();
				const float emPeak = std::max(emVec.x, std::max(emVec.y, emVec.z));
				if ((isAdd && cmax > 0.30f) || emPeak > 0.30f)
				{
					addAcc.add(gp, isAdd ? r : std::max(r * emVec.x, emVec.x), isAdd ? g : std::max(g * emVec.y, emVec.y), isAdd ? b : std::max(b * emVec.z, emVec.z));
				}
				else if (!d.Skin && hasUV && sat > 0.22f)
				{
					// Rigid structures/props only (never skinned units/horses): detect truly saturated glowing ice
					// crystals/walls, molten forge doorways/windows, and neon magic runes (never white snow trim!).
					if (b > 0.56f && (b - r) > 0.18f && g > 0.42f)
					{
						iceAcc.add(gp, r, g, b);
					}
					else if (sat > 0.36f && r > 0.72f && (r - b) > 0.44f && g > 0.26f && g < r * 0.92f && b < 0.32f)
					{
						fireAcc.add(gp, r, g, b);
					}
					else if (sat > 0.30f && g > 0.54f && (g - std::max(r, b)) > 0.20f)
					{
						runeAcc.add(gp, r, g, b);
					}
				}
			}
		}
		auto emitHint = [&](const Accum &acc, int minSamples, float baseRadius, float baseEnergy, bool flicker, const Color &tintBias) {
			if (acc.count < minSamples)
			{
				return;
			}
			MeshGpu::EmissiveLightHint h;
			h.localPos = acc.posSum / (float)acc.count;
			if (h.localPos.y < 16.0f)
			{
				h.localPos.y += 12.0f;
			}
			const float span = (acc.maxP - acc.minP).length();
			Vector3 avg = acc.colSum / (float)acc.count;
			const float peak = std::max(avg.x, std::max(avg.y, avg.z));
			if (peak > 0.01f)
			{
				avg /= peak;
			}
			h.color = Color(
				std::clamp(avg.x * 0.65f + tintBias.r * 0.35f, 0.0f, 1.0f),
				std::clamp(avg.y * 0.65f + tintBias.g * 0.35f, 0.0f, 1.0f),
				std::clamp(avg.z * 0.65f + tintBias.b * 0.35f, 0.0f, 1.0f),
				1.0f);
			h.radius = std::clamp(baseRadius + span * 0.78f, 65.0f, 240.0f);
			h.energy = baseEnergy * std::clamp(0.80f + span * 0.008f, 0.85f, 1.95f);
			h.flicker = flicker;
			gpu->EmissiveHints.push_back(h);
		};
		emitHint(addAcc, 2, 130.0f, 2.9f, true, Color(1.0f, 0.85f, 0.65f));
		emitHint(iceAcc, 2, 165.0f, 3.4f, false, Color(0.20f, 0.70f, 1.0f));
		emitHint(fireAcc, 2, 135.0f, 2.8f, true, Color(1.0f, 0.52f, 0.14f));
		emitHint(runeAcc, 2, 115.0f, 2.4f, true, Color(0.22f, 1.0f, 0.38f));
	}

	MeshCache[key] = gpu;
	for (const Ref<ShaderMaterial> &m : gpu->Materials)
	{
		AllMaterials.push_back(m);
		if (ObjectShroudTexels.is_valid())
		{
			m->set_shader_parameter("w3d_shroud_tex", ObjectShroudTexels);
			m->set_shader_parameter("w3d_shroud_rect", ObjectShroudRect);
		}
	}
	gpu->MapperBegin = Mappers.size();
	for (const W3DMapperBinding &b : gpu->Mappers) Mappers.push_back(b);
	LayoutDirty = true;
	return gpu;
}

int64_t W3DInstancer::add_model_colored(const String &model_name, int64_t kind, const PackedInt64Array &colors)
{
	// lane CAH-2: RW 0x54BDE0 / 0x535BCF: the render object "#<model>#<options>" whose house colour textures are recoloured per texel (W3DMaterialFactory::
	// Recolored_House_Texture); its meshes are built again under that name so their materials take the baked textures
	HouseColorParams params;
	params.kind = (int)kind;
	for (int i = 0; i < 3; ++i)
	{
		params.colors[i] = i < colors.size() ? (std::uint32_t)colors[i] : 0u;
	}
	char opt[96];
	std::snprintf(opt, sizeof(opt), "#%d&%d&%d&%d", params.kind, (int)params.colors[0], (int)params.colors[1], (int)params.colors[2]);
	if (Materials)
	{
		Materials->Set_House_Params(params);
	}
	BuildSuffix = opt;
	const int64_t id = add_model(model_name);
	BuildSuffix.clear();
	if (Materials)
	{
		Materials->Set_House_Params(HouseColorParams());
	}
	return id;
}

std::string W3DInstancer::Texture_Swap_Suffix(const std::vector<TextureSwap> &swaps)
{
	if (swaps.empty())
	{
		return std::string();
	}
	std::string suffix = "#tex";
	for (const TextureSwap &swap : swaps)
	{
		suffix += "&" + AsciiStringUtil::lowered(swap.first) + "=" + AsciiStringUtil::lowered(swap.second);
		for (const auto &excluded : swap.excludedSubObjects) suffix += "!" + AsciiStringUtil::lowered(excluded);
	}
	return suffix;
}

int64_t W3DInstancer::prepare_model_mesh(const String &model_name, int64_t index)
{
	if (!Assets || index < 0)
	{
		Errors.push_back("prepare_model_mesh needs setup and a non-negative index");
		return -1;
	}
	std::string error;
	const auto *proto = Assets->Create_Render_Obj(toNative(model_name), &error);
	if (!proto)
	{
		Errors.push_back(error);
		return -1;
	}
	// The prototype and mesh cache belong to this instancer. Keep the shared
	// texture cache on the main thread and leave node creation to add_model.
	const auto count = static_cast<int64_t>(proto->SubObjects.size());
	while (index < count)
	{
		const auto &sub = proto->SubObjects[index++];
		if (sub.Type == RenderSubObject::SUB_MESH && !sub.Mesh->Is_Hidden())
		{
			// As in add_model, one bad mesh does not invalidate its siblings.
			// build_mesh caches the failed entry too, so report its errors here.
			const auto firstError = Errors.size();
			if (!build_mesh(*sub.Mesh, Errors))
			{
				for (size_t i = firstError; i < Errors.size(); ++i)
				{
					UtilityFunctions::push_error("W3DInstancer: ", model_name, ": ", toGodot(Errors[i]));
				}
			}
			break;
		}
	}
	return index < count ? index : 0;
}

int64_t W3DInstancer::add_model(const String &model_name)
{
	if (PendingSelectionDecals)
	{
		// lane SELWALL-1: the wall model's meshes under their own name (after a colour set's suffix, before the texture swaps'), their factory flag on
		PendingSelectionDecals = false;
		const std::string savedSuffix = BuildSuffix;
		BuildSuffix += "#sel";
		if (Materials)
		{
			Materials->Set_Selection_Decals(true);
		}
		const int64_t id = add_model(model_name);
		if (Materials)
		{
			Materials->Set_Selection_Decals(false);
		}
		BuildSuffix = savedSuffix;
		return id;
	}
	if (PendingVegetation)
	{
		// the tree's or shrub's meshes under their own name (after a colour set's suffix, before the texture swaps'), their factory flag on
		PendingVegetation = false;
		const std::string savedSuffix = BuildSuffix;
		BuildSuffix += "#veg";
		if (Materials)
		{
			Materials->Set_Vegetation(true);
		}
		const int64_t id = add_model(model_name);
		if (Materials)
		{
			Materials->Set_Vegetation(false);
		}
		BuildSuffix = savedSuffix;
		return id;
	}
	if (PendingBuffPass)
	{
		const int pass = PendingBuffPass;
		PendingBuffPass = 0;
		const std::string savedSuffix = BuildSuffix;
		BuildSuffix += "#buff" + std::to_string(pass);
		if (Materials)
		{
			Materials->Set_Buff_Pass(pass);
		}
		const int64_t id = add_model(model_name);
		if (Materials)
		{
			Materials->Set_Buff_Pass(0);
		}
		BuildSuffix = savedSuffix;
		return id;
	}
	if (PendingFloor)
	{
		// the floor's meshes under their own name (after a colour set's suffix, before the texture swaps'), their factory flag on
		PendingFloor = false;
		const std::string savedSuffix = BuildSuffix;
		BuildSuffix += "#floor";
		if (Materials)
		{
			Materials->Set_Floor(true);
		}
		const int64_t id = add_model(model_name);
		if (Materials)
		{
			Materials->Set_Floor(false);
		}
		BuildSuffix = savedSuffix;
		return id;
	}
	if (PendingSwaps.empty())
	{
		return build_model(model_name);
	}
	// stop S-5015: the swapped model's meshes are cached under their own name (after a colour set's suffix: add_model_colored sets that first)
	std::vector<TextureSwap> swaps;
	swaps.swap(PendingSwaps);
	const std::string savedSuffix = BuildSuffix;
	BuildSuffix += Texture_Swap_Suffix(swaps);
	if (Materials)
	{
		Materials->Set_Texture_Swaps(swaps);
	}
	const int64_t id = build_model(model_name);
	if (Materials)
	{
		Materials->Set_Texture_Swaps({});
	}
	BuildSuffix = savedSuffix;
	return id;
}

int64_t W3DInstancer::build_model(const String &model_name)
{
	if (!Assets)
	{
		Errors.push_back("add_model before setup");
		return -1;
	}
	const std::string name = toNative(model_name);
	std::string error;
	LoadTimer prototypeTime(&LoadProfile::prototype);
	const RenderObjPrototype *proto = Assets->Create_Render_Obj(name, &error);
	prototypeTime.finish();
	if (!proto)
	{
		Errors.push_back(error);
		UtilityFunctions::push_error("W3DInstancer: ", toGodot(error));
		return -1;
	}
	std::unique_ptr<Model> model(new Model());
	model->Name = name;
	model->Proto = proto;
	Dictionary report;
	Array subs;
	PackedStringArray notes, errors;
	size_t surfaces = 0, fxSurfaces = 0;
	std::vector<W3DStopHit> modelStops;
	for (const RenderSubObject &sub : proto->SubObjects)
	{
		Dictionary s;
		s["name"] = toGodot(sub.Name);
		s["kind"] = kindName(sub.Type);
		s["bone"] = sub.BoneIndex;
		s["aggregate"] = sub.Aggregate;
		if (sub.BoneOutsideSkeleton >= 0)
		{
			s["bone_outside_skeleton"] = sub.BoneOutsideSkeleton;
			notes.push_back(toGodot("sub object " + sub.Name + " names bone " + std::to_string(sub.BoneOutsideSkeleton) + " of a " +
				std::to_string(proto->Tree ? proto->Tree->Num_Pivots() : 0) + "-pivot hierarchy; on bone 0 as retail (RW 0x59E9F2)"));
		}
		if (sub.Type == RenderSubObject::SUB_UNRESOLVED)
		{
			s["reason"] = toGodot(sub.Reason);
			if (sub.AbsentFromData)
			{
				// the model's own data names a sub object no file has (e.g. vanilla MUSauronEye's HLOD lists MUSAURONEYE.BOX01):
				// retail's HLodClass creates nothing for it and continues (BFME2 hlod.cpp:1108 .. 1112), so report a note instead of an error
				notes.push_back(toGodot("sub object " + sub.Name + " is in no file: skipped as retail's HLodClass does (" + sub.Reason + ")"));
			}
			else
			{
				errors.push_back(toGodot("sub object " + sub.Name + " unresolved: " + sub.Reason));
			}
		}
		else if (sub.Type == RenderSubObject::SUB_EMITTER)
		{
			notes.push_back(toGodot("emitter " + sub.Name + " not drawn (particle systems are not part of this lane)"));
		}
		else if (sub.Type == RenderSubObject::SUB_MESH)
		{
			if (sub.Mesh->Is_Hidden())
			{
				s["hidden"] = true;
				notes.push_back(toGodot("mesh " + sub.Name + " has the HIDDEN flag and is not drawn"));
				subs.push_back(s);
				continue;
			}
			std::vector<std::string> meshErrors;
			std::shared_ptr<MeshGpu> gpu = build_mesh(*sub.Mesh, meshErrors);
			if (!gpu)
			{
				for (const std::string &e : meshErrors) errors.push_back(toGodot(e));
				s["error"] = true;
				subs.push_back(s);
				continue;
			}
			s["vertices"] = (int64_t)gpu->Data->NumVertices;
			s["triangles"] = (int64_t)gpu->Data->NumTriangles;
			s["skin"] = gpu->Data->Skin;
			s["dual_bone"] = gpu->Data->DualBone;
			s["surfaces"] = (int64_t)gpu->Data->Surfaces.size();
			s["zero_weight_vertices"] = (int64_t)gpu->Data->ZeroWeightVertices;
			{
				PackedInt32Array priorities; // render priorities of the sorted blended surfaces (S-029 compares batches that share one)
				for (int pr : gpu->SortPriorities) priorities.push_back(pr);
				s["sort_priorities"] = priorities;
			}
			surfaces += gpu->Data->Surfaces.size();
			for (const MeshDrawSurface &surf : gpu->Data->Surfaces)
				if (surf.Kind == MATERIAL_FX) ++fxSurfaces;
			for (const std::string &n : gpu->Notes) notes.push_back(toGodot(sub.Name + ": " + n));
			for (const W3DStopHit &h : gpu->Stops) modelStops.push_back(h);
			for (const std::string &e : gpu->Errors) errors.push_back(toGodot(sub.Name + ": " + e));

			DrawItem item;
			item.Sub = &sub;
			item.SubIndex = (int)(&sub - proto->SubObjects.data());
			item.Mesh = gpu;
			item.Rigid = !gpu->Data->Skin;
			item.MM.instantiate();
			item.MM->set_transform_format(MultiMesh::TRANSFORM_3D);
			item.MM->set_custom_aabb(kMultiMeshBounds); // lane PERF-HD: see kMultiMeshBounds
			item.MM->set_use_custom_data(true);
			item.MM->set_mesh(gpu->Mesh);
			item.MM->set_instance_count(0);
			item.Node = memnew(MultiMeshInstance3D);
			item.Node->set_name(toGodot(name + "_" + sub.Name));
			item.Node->set_multimesh(item.MM);
			item.Node->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
			item.Node->set_instance_shader_parameter("w3d_receive_shadows", ShadowReceiving);
			add_child(item.Node);
			model->Draws.push_back(std::move(item));
		}
		subs.push_back(s);
	}
	build_levels(*model, report, notes, modelStops);
	report["name"] = toGodot(name);
	report["type"] = proto->Type == RenderObjPrototype::PROTO_HLOD ? "hlod" : "mesh";
	report["hierarchy"] = toGodot(proto->HierarchyName);
	report["hierarchy_missing"] = proto->HierarchyMissing;
	report["pivots"] = proto->Tree->Num_Pivots();
	report["lod_arrays"] = (int64_t)proto->LodCount;
	report["extra_lod_arrays"] = (int64_t)proto->ExtraLodArrays;
	report["sub_objects"] = subs;
	report["draw_items"] = (int64_t)model->Draws.size();
	report["surfaces"] = (int64_t)surfaces;
	report["fx_surfaces"] = (int64_t)fxSurfaces;
	// Every acceptance stop this model uses, by id: { count = covered vertices / surfaces, hits = messages, messages }. Also in the notes
	// and in get_warnings(); the ids are registered in docs/STOPS.md.
	Dictionary stops;
	{
		std::map<std::string, std::vector<const W3DStopHit *>> byId;
		for (const W3DStopHit &h : modelStops) byId[h.Id].push_back(&h);
		for (const auto &kv : byId)
		{
			Dictionary e;
			int64_t covered = 0;
			PackedStringArray messages;
			std::set<std::string> seenMessage;
			for (const W3DStopHit *h : kv.second)
			{
				covered += (int64_t)h->Count;
				if (seenMessage.insert(h->Message).second)
				{
					messages.push_back(toGodot(h->Message));
					notes.push_back(toGodot(h->Message));
					warn(h->Message);
				}
			}
			e["count"] = covered;
			e["hits"] = (int64_t)kv.second.size();
			e["messages"] = messages;
			stops[toGodot(kv.first)] = e;
		}
	}
	report["stops"] = stops;
	report["notes"] = notes;
	report["errors"] = errors;
	report["ok"] = errors.is_empty();
	for (int64_t i = 0; i < errors.size(); ++i)
	{
		Errors.push_back(toNative(errors[i]));
		UtilityFunctions::push_error("W3DInstancer: ", name.c_str(), ": ", errors[i]);
	}
	model->Report = report;
	Models.push_back(std::move(model));
	LayoutDirty = true;
	return (int64_t)Models.size() - 1;
}

Dictionary W3DInstancer::get_model_report(int64_t model) const
{
	if (model < 0 || model >= (int64_t)Models.size()) return Dictionary();
	return Models[(size_t)model]->Report;
}

// ---- lighter versions (modellevels.h, stop S-7777) ---------------------------------------------------------------------

namespace
{
// The shadow map of ShadowLOD UltraHigh (object_shadows.gd): each of the four splits is 2048 texels wide, and the second one, 400 to 800 units from the
// camera, holds the ground of the tactical camera. It spans about 1500 units, so a unit of the world is about 1.4 texels.
constexpr double kShadowTexelsPerUnit = 1.4;

std::string partName(const std::string &full)
{
	const std::size_t dot = full.find('.');
	return dot == std::string::npos ? full : full.substr(dot + 1);
}
} // namespace

void W3DInstancer::set_level_models(const PackedStringArray &models)
{
	std::set<std::string> names;
	for (int64_t i = 0; i < models.size(); ++i)
	{
		names.insert(AsciiStringUtil::lowered(toNative(models[i])));
	}
	Set_Level_Models(std::move(names));
}

std::vector<std::string> W3DInstancer::level_names(const std::string &name) const
{
	std::vector<std::string> out;
	const std::string key = AsciiStringUtil::lowered(name);
	if (!Source || !LevelModels.count(key))
	{
		return out;
	}
	for (int level = 1; level < W3D_MODEL_LEVELS; ++level)
	{
		const std::string lighter = key + W3D_MODEL_LEVEL_LETTERS[level];
		if (Source->Exists(W3D_Asset_Path(lighter, Source->FlatAssetLayout())))
		{
			out.push_back(lighter);
		}
	}
	return out;
}

// "" when both meshes are drawn with the same materials. Some of the games' lighter files are not: RotWK repainted the orc warrior (MUOrcWar_SKN) and left
// its M and L files with the old colours, and the shield of GUMAArms_SKNL has another shader. That would show at the switch.
std::string W3DInstancer::material_difference(const MeshGpu &full, const MeshGpu &lighter)
{
	return W3D_Pair_Level_Surfaces(full.Materials.size(), lighter.Materials.size(), [&](std::size_t i, std::size_t k) {
		return W3D_Material_Difference(full.Keys[i], full.Materials[i], lighter.Keys[k], lighter.Materials[k]);
	});
}

void W3DInstancer::build_levels(Model &m, Dictionary &report, PackedStringArray &notes, std::vector<W3DStopHit> &stops)
{
	const std::vector<std::string> names = level_names(m.Name);
	if (names.empty())
	{
		return;
	}
	const bool flat = Source->FlatAssetLayout();
	const std::string origin = Source->Origin(W3D_Asset_Path(AsciiStringUtil::lowered(m.Name), flat));
	HTreePose bind;
	m.Proto->Tree->Base_Pose(Matrix3D(), bind);

	std::vector<DrawItem *> full; // the draws a version may replace: a blended one stays one sorted batch
	std::vector<ModelLevelMesh> fullParts;
	std::size_t triangles = 0;
	double area = 0.0;
	bool bones = true; // every bone the meshes name is in the skeleton
	for (DrawItem &d : m.Draws)
	{
		if (d.Mesh->HasSorted) continue;
		full.push_back(&d);
		fullParts.push_back({ partName(d.Sub->Name), d.Sub->BoneIndex, d.Mesh->Data->Skin });
		triangles += d.Mesh->Data->TotalSurfaceTriangles();
		bones = W3D_Mesh_Surface_Area(*d.Mesh->Data, bind, d.Sub->BoneIndex, area) && bones;
	}
	Array levels;
	auto line = [&](const std::string &name, std::size_t count, const std::string &why) {
		Dictionary e;
		e["name"] = toGodot(name);
		e["triangles"] = (int64_t)count;
		e["used"] = why.empty();
		if (why.empty())
		{
			e["pixels_per_unit"] = m.Levels.PixelsPerUnit(m.Levels.Count() - 1, W3D_MODEL_LEVEL_PIXELS);
		}
		else
		{
			e["reason"] = toGodot(why);
			notes.push_back(toGodot("lighter version " + name + " is not used: " + why));
		}
		levels.push_back(e);
	};
	const bool any = bones && m.Levels.Add(triangles, area);
	line(AsciiStringUtil::lowered(m.Name), triangles, any ? "" : bones ? "the full model has no solid surface" : "the full model names a bone that is not in its skeleton");
	for (const std::string &name : names)
	{
		if (!any) break;
		std::string why;
		const RenderObjPrototype *proto = nullptr;
		if (Source->Origin(W3D_Asset_Path(name, flat)) != origin)
		{
			why = "it does not come with the full model (a mod or an asset pack replaced only one of them)";
		}
		else
		{
			proto = Assets->Create_Render_Obj(name, &why);
		}
		std::vector<ModelLevelMesh> parts;
		std::vector<std::shared_ptr<MeshGpu>> meshes;
		triangles = 0;
		area = 0.0;
		if (proto && AsciiStringUtil::compareNoCase(proto->HierarchyName, m.Proto->HierarchyName) != 0)
		{
			why = "its skeleton is " + proto->HierarchyName + ", the full model's " + m.Proto->HierarchyName;
		}
		for (std::size_t i = 0; proto && why.empty() && i < proto->SubObjects.size(); ++i)
		{
			const RenderSubObject &sub = proto->SubObjects[i];
			if (sub.Type != RenderSubObject::SUB_MESH || sub.Mesh->Is_Hidden()) continue;
			std::vector<std::string> meshErrors;
			std::shared_ptr<MeshGpu> gpu = build_mesh(*sub.Mesh, meshErrors);
			if (!gpu || !gpu->Errors.empty())
			{
				why = sub.Name + ": " + (gpu ? gpu->Errors.front() : meshErrors.empty() ? std::string("its mesh cannot be drawn") : meshErrors.front());
				break;
			}
			if (gpu->HasSorted) continue;
			parts.push_back({ partName(sub.Name), sub.BoneIndex, gpu->Data->Skin });
			triangles += gpu->Data->TotalSurfaceTriangles();
			if (!W3D_Mesh_Surface_Area(*gpu->Data, bind, sub.BoneIndex, area))
			{
				why = sub.Name + " names a bone that is not in the skeleton";
				break;
			}
			meshes.push_back(std::move(gpu));
		}
		std::vector<int> pairs;
		if (why.empty() && W3D_Pair_Level_Meshes(fullParts, parts, pairs, why))
		{
			for (std::size_t i = 0; i < full.size() && why.empty(); ++i)
			{
				const std::string other = material_difference(*full[i]->Mesh, *meshes[(std::size_t)pairs[i]]);
				if (!other.empty()) why = "its " + parts[(std::size_t)pairs[i]].Name + " has another " + other;
			}
			if (why.empty() && !m.Levels.Add(triangles, area)) why = "it is no lighter";
		}
		if (why.empty())
		{
			for (std::size_t i = 0; i < full.size(); ++i)
			{
				full[i]->Lighter[m.Levels.Count() - 2].Mesh = meshes[(std::size_t)pairs[i]];
			}
			for (const std::shared_ptr<MeshGpu> &gpu : meshes) stops.insert(stops.end(), gpu->Stops.begin(), gpu->Stops.end());
		}
		line(name, triangles, why);
	}
	if (const int level = m.Levels.Choose(kShadowTexelsPerUnit, W3D_MODEL_LEVEL_TEXELS))
	{
		for (DrawItem *d : full) d->ShadowMesh = d->Lighter[level - 1].Mesh;
	}
	if (m.Levels.Count() > 1)
	{
		warn_stop(W3D_Model_Levels_Stop());
	}
	report["levels"] = levels;
	report["shadow_level"] = m.Levels.Choose(kShadowTexelsPerUnit, W3D_MODEL_LEVEL_TEXELS);
}

W3DInstancer::LevelBatch &W3DInstancer::level_batch(DrawItem &d, int level)
{
	LevelBatch &batch = d.Lighter[level - 1];
	if (!batch.Node)
	{
		batch.MM.instantiate();
		batch.MM->set_transform_format(MultiMesh::TRANSFORM_3D);
		batch.MM->set_custom_aabb(kMultiMeshBounds);
		batch.MM->set_use_custom_data(true);
		batch.MM->set_mesh(batch.Mesh->Mesh);
		batch.Node = memnew(MultiMeshInstance3D);
		batch.Node->set_name(String(d.Node->get_name()) + "_level" + String::num_int64(level));
		batch.Node->set_multimesh(batch.MM);
		batch.Node->set_layer_mask(d.Node->get_layer_mask());
		batch.Node->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		batch.Node->set_instance_shader_parameter("w3d_receive_shadows", ShadowReceiving);
		add_child(batch.Node);
	}
	if (batch.MM->get_instance_count() != d.Allocated)
	{
		batch.MM->set_instance_count(d.Allocated);
		batch.Buffer.resize((int64_t)d.Allocated * 16);
		d.DrawnSolid[level] = -1;
	}
	return batch;
}

W3DInstancer::LevelCamera W3DInstancer::level_camera() const
{
	LevelCamera out;
	Viewport *viewport = is_inside_tree() ? get_viewport() : nullptr;
	Camera3D *camera = viewport ? viewport->get_camera_3d() : nullptr;
	const Ref<ViewportTexture> target = viewport ? viewport->get_texture() : Ref<ViewportTexture>();
	if (!camera || target.is_null())
	{
		return out;
	}
	const Transform3D xf = camera->get_global_transform();
	out.Origin = xf.origin;
	out.Forward = -xf.basis.get_column(2).normalized();
	out.Orthogonal = camera->get_projection() == Camera3D::PROJECTION_ORTHOGONAL;
	// the rows the 3D scene is drawn with: the render scale and an upscaler's input count, the canvas stretch does not
	out.PixelsPerUnit = std::fabs((double)camera->get_camera_projection()[1][1]) * 0.5 * target->get_height() * viewport->get_scaling_3d_scale();
	return out;
}

// ---- clips / instances -----------------------------------------------------------------------------------------------

Dictionary W3DInstancer::get_clip_info(int64_t model, const String &clip)
{
	Dictionary r;
	r["ok"] = false;
	if (model < 0 || model >= (int64_t)Models.size() || !Assets) return r;
	const Model &m = *Models[(size_t)model];
	std::string name = toNative(clip), resolved, error;
	const bool dotted = name.find('.') != std::string::npos;
	if (dotted) resolved = name;
	else if (!Assets->Resolve_Animation(m.Proto->HierarchyName, name, false, 0, &resolved))
	{
		r["error"] = toGodot("clip " + name + " is not registered for hierarchy " + m.Proto->HierarchyName);
		return r;
	}
	const HAnimClass *anim = Assets->Get_HAnim(resolved, &error);
	if (!anim)
	{
		r["error"] = toGodot(error);
		return r;
	}
	if (!dotted)
	{
		const W3DStopHit stop = W3D_Bare_Clip_Stop(name, m.Proto->HierarchyName, resolved);
		warn(stop.Message);
		r["stop"] = toGodot(stop.Message);
	}
	r["ok"] = true;
	r["name"] = toGodot(anim->Get_Name());
	r["frames"] = anim->Get_Num_Frames();
	r["frame_rate"] = anim->Get_Frame_Rate();
	r["seconds"] = (double)anim->Get_Num_Frames() / (double)anim->Get_Frame_Rate();
	r["pivots"] = anim->Get_Num_Pivots();
	return r;
}

int64_t W3DInstancer::add_instance(int64_t model, const Transform3D &transform, const String &clip, double start_time, double speed)
{
	if (model < 0 || model >= (int64_t)Models.size())
	{
		Errors.push_back("add_instance: no such model");
		return -1;
	}
	Instance inst;
	inst.Model = (int)model;
	inst.Xf = transform;
	inst.Start = start_time;
	inst.Speed = speed;
	// lane SMOOTH-1: the pose and the palette block are made here; the layout pass only grows the MultiMesh capacities (it no longer relays out
	// every instance and recreates the palette texture on each add, a frame-time spike whenever an object was created or changed its model)
	inst.Pose.Resize(Models[(size_t)model]->Proto->Tree->Num_Pivots());
	inst.PaletteAnimated = !clip.is_empty();
	inst.DrawPoseState.resize(Models[(size_t)model]->Draws.size());
	allocate_palette(inst);
	Instances.push_back(std::move(inst));
	const int id = (int)Instances.size() - 1;
	Models[(size_t)model]->InstanceIds.push_back(id);
	Models[(size_t)model]->BuffersDirty = true;
	cull_radius(*Models[(size_t)model]); // known from here on: the view tests run on several threads
	LiveDirty = true;
	if ((int)Models[(size_t)model]->InstanceIds.size() > (Models[(size_t)model]->Draws.empty() ? 0 : Models[(size_t)model]->Draws.front().Allocated))
	{
		LayoutDirty = true;
	}
	if (!clip.is_empty() && !set_instance_clip(id, clip, start_time, speed))
	{
		return id; // the instance exists in bind pose; the error is recorded
	}
	return id;
}

void W3DInstancer::set_instance_transform(int64_t instance, const Transform3D &transform)
{
	if (instance >= 0 && instance < (int64_t)Instances.size())
	{
		Instances[(size_t)instance].Xf = transform;
		note_pose_dirty();
		mark_model(instance);
	}
}

Transform3D W3DInstancer::get_instance_transform_native(int64_t instance) const
{
	return instance >= 0 && instance < (int64_t)Instances.size() ? Instances[(size_t)instance].Xf : Transform3D();
}

bool W3DInstancer::remove_instance(int64_t instance)
{
	if (instance < 0 || instance >= (int64_t)Instances.size())
	{
		return false;
	}
	Instance &inst = Instances[(size_t)instance];
	if (!inst.Removed)
	{
		// lane SMOOTH-1: the instance leaves its model's list and its palette block is free for the next instance of the same size
		inst.Removed = true;
		if (inst.TintSlot != 0)
		{
			TintsDirty.store(true, std::memory_order_relaxed); // lane TINT-1: its texel is free for an instance that found none
		}
		Model &m = *Models[(size_t)inst.Model];
		auto it = std::find(m.InstanceIds.begin(), m.InstanceIds.end(), (int)instance);
		if (it != m.InstanceIds.end())
		{
			m.InstanceIds.erase(it);
		}
		m.BuffersDirty = true;
		LiveDirty = true;
		inst.Inexact = false;
		note_inexact(inst);
		if (inst.PaletteSize > 0)
		{
			(inst.PaletteAnimated ? PaletteAnimFree : PaletteFree)[inst.PaletteSize].push_back(inst.PaletteOffset);
		}

		inst.PaletteSize = 0;
		inst.PaletteAnimated = false;
		inst.GpuPosed = false;
		inst.CpuPoseValid = false;
		inst.HasLastGpuJob = false;
		inst.LastGpuAnim0 = nullptr;
		inst.LastGpuAnim1 = nullptr;
		inst.LastGpuVisClip0 = nullptr;
		inst.LastGpuVisClip1 = nullptr;
		// its last draw, and that of an instance sharing its pose, may still be packed again for a camera that moves before the next update
		RetiredIds.push_back((int)instance);
	}
	note_pose_dirty();
	return true;
}

void W3DInstancer::mark_model(int64_t instance)
{
	std::atomic<bool> &dirty = Models[(size_t)Instances[(size_t)instance].Model]->BuffersDirty;
	if (!dirty.load(std::memory_order_relaxed))
	{
		dirty.store(true, std::memory_order_relaxed); // lane PERF-CLIENT: stored once (the per-instance setters may run on several threads)
	}
}

bool W3DInstancer::pose_request_is_local(int64_t instance, const std::string &clip0, const void *key0, const std::string &clip1, const void *key1) const
{
	if (instance < 0 || instance >= (int64_t)Instances.size() || !Assets)
	{
		return true; // set_instance_pose_keyed returns at once
	}
	const Instance &inst = Instances[(size_t)instance];
	// set_instance_pose_keyed's resolve: a key or name the memo answers is local, and so is a clip the model has resolved before (its cache is only read
	// then); a new one is added to that cache
	const Model &m = *Models[(size_t)inst.Model];
	auto known = [&](int k, const std::string &clip, const void *key) {
		return clip.empty() || (inst.MemoAnim[k] && ((key != nullptr && key == inst.MemoKey[k]) || clip == inst.MemoClip[k])) || m.Clips.count(clip) != 0;
	};
	if (!known(0, clip0, key0) || !known(1, clip1, key1))
	{
		return false;
	}
	// adopt_animated_palette moves a static block into the animated pool (shared free lists); local when there is no move to make
	return inst.PaletteAnimated || inst.Removed || inst.PaletteSize == 0;
}

void W3DInstancer::note_palette_rows(int offset, int texels)
{
	if (texels <= 0 || PaletteHeight <= 0)
	{
		return;
	}
	const int r0 = offset / W3D_PALETTE_WIDTH;
	const int r1 = (offset + texels - 1) / W3D_PALETTE_WIDTH;
	// lane PERF-HD: the rows themselves, for an upload of the dirty runs only (culled poses leave most of the span between them unchanged)
	if (PaletteDirtyMap.size() != (size_t)PaletteHeight)
	{
		PaletteDirtyMap.assign((size_t)PaletteHeight, 0);
	}
	for (int r = std::max(0, r0); r <= std::min(PaletteHeight - 1, r1); ++r)
	{
		PaletteDirtyMap[(size_t)r] = 1;
	}
	if (PaletteDirtyRow1 < PaletteDirtyRow0)
	{
		PaletteDirtyRow0 = r0;
		PaletteDirtyRow1 = r1;
	}
	else
	{
		PaletteDirtyRow0 = std::min(PaletteDirtyRow0, r0);
		PaletteDirtyRow1 = std::max(PaletteDirtyRow1, r1);
	}
	PaletteChanged = true;
}

void W3DInstancer::allocate_palette(Instance &inst)
{
	const int size = inst.Pose.Num_Pivots() * W3D_PALETTE_TEXELS_PER_PIVOT;
	inst.PaletteSize = size;
	std::map<int, std::vector<int>> &freeList = inst.PaletteAnimated ? PaletteAnimFree : PaletteFree;
	auto it = freeList.find(size);
	if (it != freeList.end() && !it->second.empty())
	{
		inst.PaletteOffset = it->second.back();
		it->second.pop_back();
		return;
	}
	inst.PaletteOffset = PaletteUsed;
	PaletteUsed += size;
	if (PaletteUsed > PaletteHeight * W3D_PALETTE_WIDTH)
	{
		grow_palette(PaletteUsed);
	}
}

void W3DInstancer::adopt_animated_palette(Instance &inst)
{
	if (inst.PaletteAnimated || inst.Removed)
	{
		return;
	}
	inst.PaletteAnimated = true;
	if (inst.PaletteSize == 0)
	{
		return;
	}
	const int size = inst.PaletteSize;
	const int old = inst.PaletteOffset;
	PaletteFree[size].push_back(old);
	int neu = -1;
	auto it = PaletteAnimFree.find(size);
	if (it != PaletteAnimFree.end() && !it->second.empty())
	{
		neu = it->second.back();
		it->second.pop_back();
	}
	else
	{
		neu = PaletteUsed;
		PaletteUsed += size;
		if (PaletteUsed > PaletteHeight * W3D_PALETTE_WIDTH)
		{
			grow_palette(PaletteUsed);
		}
	}
	inst.PaletteOffset = neu;
	inst.GpuPosed = false;
	inst.CpuPoseValid = false;
	inst.HasLastGpuJob = false;
	inst.LastGpuAnim0 = nullptr;
	inst.LastGpuAnim1 = nullptr;
	inst.LastGpuVisClip0 = nullptr;
	inst.LastGpuVisClip1 = nullptr;
	if (PaletteImage.is_valid() && old != neu)
	{
		std::uint8_t *bytes = PaletteImage->ptrw();
		std::memmove(bytes + (size_t)neu * 16, bytes + (size_t)old * 16, (size_t)size * 16);
	}
	note_palette_rows(neu, size);
	if (inst.Model >= 0 && (size_t)inst.Model < Models.size())
	{
		Models[(size_t)inst.Model]->BuffersDirty = true;
	}
}

void W3DInstancer::reserve_live_palette()
{
	// Growing the pose texture replaces its sampler on every material, including
	// preloaded models. Leave room for the first spawns before binding it once.
	// Only the live layer pays this initial allocation (16 RGBAF rows = 256 KiB).
	// Larger armies still use the normal growth path.
	constexpr int initialRows = 16;
	if (PaletteHeight < initialRows) grow_palette(initialRows * W3D_PALETTE_WIDTH);
}

void W3DInstancer::grow_palette(int texels)
{
	const int capacity = std::max(texels, (PaletteHeight * W3D_PALETTE_WIDTH * 3) / 2);
	const int height = std::max(1, (capacity + W3D_PALETTE_WIDTH - 1) / W3D_PALETTE_WIDTH);
	// lane PERF-3: the new image takes the old one's texels and zeros after them (the palette lives in the image's buffer)
	const Ref<Image> old = PaletteImage;
	const size_t oldBytes = old.is_valid() ? (size_t)PaletteHeight * W3D_PALETTE_WIDTH * 16 : 0;
	PaletteHeight = height;
	PaletteImage = Image::create_empty(W3D_PALETTE_WIDTH, PaletteHeight, false, Image::FORMAT_RGBAF);
	{
		std::uint8_t *dst = PaletteImage->ptrw();
		const size_t bytes = (size_t)PaletteHeight * W3D_PALETTE_WIDTH * 16;
		if (oldBytes > 0)
		{
			std::memcpy(dst, old->ptr(), oldBytes);
		}
		std::memset(dst + oldBytes, 0, bytes - oldBytes);
	}
	bind_palette_gpu();
	PaletteGrown = true;
	PaletteFullUpload = true;
	PaletteChanged = true;
	LayoutDirty = true; // the materials take the new texture in rebuild_layout
}

void W3DInstancer::release_palette_rd()
{
	// The node may be freed before the render thread runs. RIDs live in PaletteQueue, and the queued callable does not touch this.
	PaletteOnRd = false;
	GpuBankUploadedVersion = 0u;
	GpuUploadedPivots = 0u;
	GpuUploadedClips = 0u;
	GpuUploadedSamples = 0u;
	for (Instance &inst : Instances)
	{
		if (!inst.Removed && inst.GpuPosed)
		{
			inst.PoseStale = true;
			inst.GpuPosed = false;
			inst.CpuPoseValid = false;
			inst.HasLastGpuJob = false;
			inst.LastGpuAnim0 = nullptr;
			inst.LastGpuAnim1 = nullptr;
			inst.LastGpuVisClip0 = nullptr;
			inst.LastGpuVisClip1 = nullptr;
			inst.LastGpuVisPct = -1.0f;
		}
	}
	PaletteRdQueue *queue = PaletteQueue;
	PaletteQueue = nullptr;
	if (queue)
	{
		PaletteRdQueue::Op op;
		op.kind = PaletteRdQueue::Op::Release;
		queue->enqueue(std::move(op), true);
	}
	PaletteRD.unref();
}

Ref<Texture2D> W3DInstancer::palette_sampler() const
{
	if (PaletteRD.is_valid())
	{
		return PaletteRD;
	}
	return PaletteTexture;
}

void W3DInstancer::bind_palette_gpu()
{
	RenderingServer *rs = RenderingServer::get_singleton();
	RenderingDevice *rd = rs ? rs->get_rendering_device() : nullptr;
	if (rd && PaletteImage.is_valid() && PaletteHeight > 0)
	{
		if (PaletteRD.is_null())
		{
			PaletteRD.instantiate();
			// its RenderingServer texture is made here, once: the Create op (render thread) then replaces that texture's content. Left to the first user, the
			// materials (this thread) and the op could each make one, and the materials kept the empty one: models with no pose, never drawn
			PaletteRD->get_rid();
		}
		if (!PaletteQueue)
		{
			PaletteQueue = new PaletteRdQueue();
		}
		PaletteRdQueue::Op op;
		op.kind = PaletteRdQueue::Op::Create;
		op.height = PaletteHeight;
		op.sampler = PaletteRD;
		PaletteQueue->enqueue(std::move(op), false);
		PaletteOnRd = true;
		PaletteTexture.unref();
		PaletteFullUpload = true;
		return;
	}
	// Compatibility has no RenderingDevice. ImageTexture::update stays on this thread.
	release_palette_rd();
	PaletteRD.unref();
	PaletteTexture = ImageTexture::create_from_image(imageForRenderThread(PaletteImage));
	PaletteFullUpload = true;
}

void W3DInstancer::upload_palette()
{
	PaletteRowsUploaded = 0;
	PaletteUploadFull = false;
	// Check a failed texture create before any no-change return. A static frame has no dirty rows, and
	// update_now rebuilds materials before this call, so LayoutDirty is what makes them drop PaletteRD.
	if (PaletteOnRd && PaletteQueue && PaletteQueue->create_failed.load(std::memory_order_acquire))
	{
		release_palette_rd();
		PaletteRD.unref();
		if (PaletteImage.is_valid())
		{
			PaletteTexture = ImageTexture::create_from_image(imageForRenderThread(PaletteImage));
		}
		LayoutDirty = true;
	}
	// A rejected partial copy is completed here, on the caller thread, even when this frame wrote no new rows.
	const bool copyRejected = PaletteOnRd && PaletteQueue && PaletteQueue->force_full.load(std::memory_order_acquire);
	if ((!PaletteChanged && !PaletteFullUpload && !copyRejected) || PaletteImage.is_null() || PaletteHeight <= 0)
	{
		PaletteChanged = false;
		return;
	}
	const bool full = PaletteFullUpload || copyRejected || PaletteDirtyRow1 < PaletteDirtyRow0;
	const int row0 = full ? 0 : std::max(0, PaletteDirtyRow0);
	const int row1 = full ? PaletteHeight - 1 : std::min(PaletteHeight - 1, PaletteDirtyRow1);
	const int rows = row1 >= row0 ? row1 - row0 + 1 : 0;
	PaletteRowsUploaded = rows;
	PaletteUploadFull = full || rows == PaletteHeight;
	auto clear = [&]() {
		PaletteChanged = false;
		PaletteFullUpload = false;
		PaletteDirtyRow0 = 0;
		PaletteDirtyRow1 = -1;
		std::fill(PaletteDirtyMap.begin(), PaletteDirtyMap.end(), (std::uint8_t)0);
	};
	if (rows <= 0)
	{
		clear();
		return;
	}
	if (PaletteOnRd && PaletteQueue)
	{
		const bool uploadFull = full || (row0 == 0 && rows == PaletteHeight);
		PaletteRdQueue::Op op;
		op.kind = PaletteRdQueue::Op::Upload;
		op.full = uploadFull;
		op.row0 = row0;
		op.rows = rows;
		// lane PERF-HD: a partial upload sends the dirty runs (gaps of up to kRunGap clean rows bridged) packed into a stage of a few fixed sizes
		constexpr int kRunGap = 4;
		constexpr int kStageRowStep = 64;
		const size_t rowBytes = (size_t)W3D_PALETTE_WIDTH * 16;
		if (!uploadFull && PaletteDirtyMap.size() == (size_t)PaletteHeight)
		{
			int total = 0;
			for (int r = row0; r <= row1;)
			{
				if (!PaletteDirtyMap[(size_t)r])
				{
					++r;
					continue;
				}
				int last = r, gap = 0;
				for (int k = r + 1; k <= row1; ++k)
				{
					if (PaletteDirtyMap[(size_t)k])
					{
						last = k;
						gap = 0;
					}
					else if (++gap > kRunGap)
					{
						break;
					}
				}
				op.runs.emplace_back(r, last - r + 1);
				total += last - r + 1;
				r = last + 1;
			}
			if (!op.runs.empty())
			{
				// the stage is sized in steps of a quarter of the next power of two (at least kStageRowStep), so it is seldom made again
				int pow2 = kStageRowStep;
				while (pow2 < total)
				{
					pow2 *= 2;
				}
				const int step = std::max(kStageRowStep, pow2 / 4);
				const int stageRows = std::min(((total + step - 1) / step) * step, std::max(PaletteHeight, total));
				op.bytes = PaletteQueue->take((int64_t)stageRows * (int64_t)rowBytes);
				std::uint8_t *dst = op.bytes.ptrw();
				for (const std::pair<int, int> &run : op.runs)
				{
					std::memcpy(dst, PaletteImage->ptr() + (size_t)run.first * rowBytes, (size_t)run.second * rowBytes);
					dst += (size_t)run.second * rowBytes;
				}
				op.row0 = op.runs.front().first;
				op.rows = total;
				PaletteRowsUploaded = total;
				PaletteUploadedMask.assign((size_t)PaletteHeight, (std::uint8_t)0);
				for (const std::pair<int, int> &run : op.runs)
				{
					const int rEnd = std::min(PaletteHeight, run.first + run.second);
					for (int r = std::max(0, run.first); r < rEnd; ++r)
					{
						PaletteUploadedMask[(size_t)r] = 1u;
					}
				}
			}
			else
			{
				op.runs.clear();
			}
		}
		if (op.runs.empty())
		{
			const int64_t nbytes = uploadFull ? (int64_t)PaletteHeight * W3D_PALETTE_WIDTH * 16 : (int64_t)rows * W3D_PALETTE_WIDTH * 16;
			const std::uint8_t *src = PaletteImage->ptr() + (uploadFull ? 0 : (size_t)row0 * W3D_PALETTE_WIDTH * 16);
			op.bytes = PaletteQueue->take(nbytes);
			std::memcpy(op.bytes.ptrw(), src, (size_t)nbytes);
			if (!uploadFull)
			{
				PaletteUploadedMask.assign((size_t)PaletteHeight, (std::uint8_t)0);
				const int rEnd = std::min(PaletteHeight, row0 + rows);
				for (int r = std::max(0, row0); r < rEnd; ++r)
				{
					PaletteUploadedMask[(size_t)r] = 1u;
				}
			}
		}
		// A partial copy that can still succeed copies only the dirty rows. The whole image is copied
		// above when uploadFull is set (the copy will not be attempted, or an earlier copy failed).
		if (uploadFull)
		{
			PaletteQueue->force_full.store(false, std::memory_order_release);
			PaletteUploadFull = true;
			PaletteRowsUploaded = PaletteHeight;
		}
		PaletteQueue->enqueue(std::move(op), false);
		if (!uploadFull && PaletteQueue->force_full.load(std::memory_order_acquire))
		{
			// This thread ran the copy and it failed. Copy the whole palette now, still off the render thread.
			PaletteRdQueue::Op fullOp;
			fullOp.kind = PaletteRdQueue::Op::Upload;
			fullOp.full = true;
			fullOp.row0 = 0;
			fullOp.rows = PaletteHeight;
			const int64_t all = (int64_t)PaletteHeight * W3D_PALETTE_WIDTH * 16;
			fullOp.bytes = PaletteQueue->take(all);
			std::memcpy(fullOp.bytes.ptrw(), PaletteImage->ptr(), (size_t)all);
			PaletteQueue->force_full.store(false, std::memory_order_release);
			PaletteQueue->enqueue(std::move(fullOp), false);
			PaletteUploadFull = true;
			PaletteRowsUploaded = PaletteHeight;
		}
		clear();
		return;
	}
	if (PaletteTexture.is_valid())
	{
		// Compatibility has no partial texture update. The image still holds every pose; this copies all of it.
		PaletteTexture->update(imageForRenderThread(PaletteImage));
		PaletteUploadFull = true;
		PaletteRowsUploaded = PaletteHeight;
	}
	clear();
}

const HAnimClass *W3DInstancer::resolve_clip(const Model &m, const std::string &name)
{
	std::string resolved, error;
	if (name.find('.') != std::string::npos) resolved = name;
	else if (!Assets->Resolve_Animation(m.Proto->HierarchyName, name, false, 0, &resolved))
	{
		Errors.push_back("clip " + name + " is not registered for hierarchy " + m.Proto->HierarchyName);
		UtilityFunctions::push_error("W3DInstancer: ", toGodot(Errors.back()));
		return nullptr;
	}
	const HAnimClass *anim = Assets->Get_HAnim(resolved, &error);
	if (!anim)
	{
		Errors.push_back(error);
		UtilityFunctions::push_error("W3DInstancer: ", toGodot(error));
		return nullptr;
	}
	if (name.find('.') == std::string::npos)
	{
		warn(W3D_Bare_Clip_Stop(name, m.Proto->HierarchyName, resolved).Message);
	}
	return anim;
}

bool W3DInstancer::set_instance_clip(int64_t instance, const String &clip, double start_time, double speed)
{
	if (instance < 0 || instance >= (int64_t)Instances.size() || !Assets) return false;
	Instance &inst = Instances[(size_t)instance];
	inst.Start = start_time;
	inst.Speed = speed;
	inst.Explicit = false;
	inst.Anim1 = nullptr;
	inst.PoseStale = true;
	note_pose_dirty();
	if (clip.is_empty())
	{
		inst.Anim = nullptr;
		return true;
	}
	const HAnimClass *anim = resolve_clip_cached(*Models[(size_t)inst.Model], toNative(clip));
	if (!anim) return false;
	inst.Anim = anim;
	adopt_animated_palette(inst);
	return true;
}

const HAnimClass *W3DInstancer::resolve_clip_cached(Model &m, const std::string &name)
{
	// lane SMOOTH-1: an animated drawable is posed every render frame by clip name; resolving the name (the hierarchy lookup, the asset map, the
	// S-0xx bare clip report) once per model and name keeps that per-frame cost a hash lookup. Failures are not cached: they report every time.
	auto it = m.Clips.find(name);
	if (it != m.Clips.end())
	{
		return it->second;
	}
	const HAnimClass *anim = resolve_clip(m, name);
	if (anim)
	{
		m.Clips.emplace(name, anim);
	}
	return anim;
}

bool W3DInstancer::set_instance_pose_native(int64_t instance, const std::string &clip0, double frame0, const std::string &clip1, double frame1, double percentage)
{
	return set_instance_pose_keyed(instance, clip0, nullptr, frame0, clip1, nullptr, frame1, percentage);
}

bool W3DInstancer::set_instance_pose_keyed(int64_t instance, const std::string &clip0, const void *key0, double frame0, const std::string &clip1, const void *key1,
	double frame1, double percentage)
{
	if (instance < 0 || instance >= (int64_t)Instances.size() || !Assets) return false;
	Instance &inst = Instances[(size_t)instance];
	Model &m = *Models[(size_t)inst.Model];
	const HAnimClass *a0 = nullptr;
	const HAnimClass *a1 = nullptr;
	// lane PERF-3: the instance's last names first (a string compare instead of the model's hash lookup); only resolved clips are kept, so a failing name
	// still reports on every call
	auto resolve = [&](int k, const std::string &clip, const void *key) -> const HAnimClass * {
		if (inst.MemoAnim[k] && key != nullptr && key == inst.MemoKey[k])
		{
			return inst.MemoAnim[k]; // the key stands for the name the memo holds
		}
		if (inst.MemoAnim[k] && clip == inst.MemoClip[k])
		{
			inst.MemoKey[k] = key;
			return inst.MemoAnim[k];
		}
		const HAnimClass *a = resolve_clip_cached(m, clip);
		if (a)
		{
			inst.MemoClip[k] = clip;
			inst.MemoAnim[k] = a;
			inst.MemoKey[k] = key;
		}
		return a;
	};
	if (!clip0.empty())
	{
		a0 = resolve(0, clip0, key0);
		if (!a0) return false;
	}
	if (!clip1.empty())
	{
		a1 = resolve(1, clip1, key1);
		if (!a1) return false;
	}
	const HAnimClass *anim1 = a0 ? a1 : nullptr;
	const float f0 = (float)frame0;
	const float f1 = (float)frame1;
	const float pct = (float)(percentage < 0.0 ? 0.0 : (percentage > 1.0 ? 1.0 : percentage));
	if (inst.Explicit && inst.Anim == a0 && inst.Anim1 == anim1 && inst.Frame0 == f0 && inst.Frame1 == f1 && inst.Percentage == pct)
	{
		return true; // the same pose: nothing to evaluate
	}
	inst.Explicit = true;
	inst.Anim = a0;
	inst.Anim1 = anim1;
	inst.Frame0 = f0;
	inst.Frame1 = f1;
	inst.Percentage = pct;
	inst.PoseStale = true;
	note_pose_dirty();
	adopt_animated_palette(inst);
	return true;
}

bool W3DInstancer::set_instance_bone_spins_native(int64_t instance, const std::vector<std::string> &bones, const std::vector<float> &angles)
{
	if (instance < 0 || instance >= (int64_t)Instances.size() || bones.size() != angles.size()) return false;
	Instance &inst = Instances[(size_t)instance];
	const Model &m = *Models[(size_t)inst.Model];
	if (!m.Proto || !m.Proto->Tree) return false;
	std::vector<std::pair<int, float>> spins;
	for (size_t i = 0; i < bones.size(); ++i)
	{
		const int pivot = m.Proto->Tree->Get_Bone_Index(bones[i]);
		if (pivot > 0)
		{
			spins.emplace_back(pivot, angles[i]);
		}
	}
	if (spins == inst.BoneSpins) return true;
	inst.BoneSpins = std::move(spins);
	inst.PoseStale = true;
	note_pose_dirty();
	if (!inst.BoneSpins.empty())
	{
		adopt_animated_palette(inst);
	}
	return true;
}

void W3DInstancer::set_instance_pose_share(int64_t instance, float maxFrameDelta)
{
	if (instance < 0 || instance >= (int64_t)Instances.size())
	{
		return;
	}
	Instances[(size_t)instance].ShareDelta = maxFrameDelta;
}

namespace
{
// lane COMBAT-4: the pivot `p` of the evaluated pose turned by Rotate_Y(angle) in its own frame (Control_Bone after the animation): its world becomes W * R and
// every pivot under it follows (W' * W^-1 * child); the hierarchy lists parents before children
void spinPivot(const HTreeClass &tree, HTreePose &pose, int p, float angle)
{
	const Matrix3D w = pose.Transform[(size_t)p];
	Matrix3D r;
	const float c = std::cos(angle), s = std::sin(angle);
	r.Row[0][0] = c;
	r.Row[0][2] = s;
	r.Row[2][0] = -s;
	r.Row[2][2] = c;
	Matrix3D wNew;
	Matrix3D::Multiply(w, r, &wNew);
	// W^-1 of a rigid transform: the transposed rotation and -R^T t
	Matrix3D inv;
	for (int i = 0; i < 3; ++i)
	{
		for (int j = 0; j < 3; ++j)
		{
			inv.Row[i][j] = w.Row[j][i];
		}
	}
	for (int i = 0; i < 3; ++i)
	{
		inv.Row[i][3] = -(inv.Row[i][0] * w.Row[0][3] + inv.Row[i][1] * w.Row[1][3] + inv.Row[i][2] * w.Row[2][3]);
	}
	Matrix3D delta;
	Matrix3D::Multiply(wNew, inv, &delta);
	pose.Transform[(size_t)p] = wNew;
	std::vector<std::uint8_t> under((size_t)pose.Num_Pivots(), 0);
	under[(size_t)p] = 1;
	for (int i = p + 1; i < pose.Num_Pivots(); ++i)
	{
		const int parent = tree.Get_Pivot(i).ParentIdx;
		if (parent >= 0 && under[(size_t)parent])
		{
			under[(size_t)i] = 1;
			Matrix3D moved;
			Matrix3D::Multiply(delta, pose.Transform[(size_t)i], &moved);
			pose.Transform[(size_t)i] = moved;
		}
	}
}
} // namespace

bool W3DInstancer::set_instance_pose(int64_t instance, const String &clip0, double frame0, const String &clip1, double frame1, double percentage)
{
	return set_instance_pose_native(instance, clip0.is_empty() ? std::string() : toNative(clip0), frame0, clip1.is_empty() ? std::string() : toNative(clip1), frame1, percentage);
}

bool W3DInstancer::set_instance_hidden_subobjects(int64_t instance, const PackedStringArray &names)
{
	if (instance < 0 || instance >= (int64_t)Instances.size()) return false;
	Instance &inst = Instances[(size_t)instance];
	const Model &m = *Models[(size_t)inst.Model];
	std::vector<std::uint8_t> hidden;
	if (!names.is_empty()) hidden.assign(m.Proto->SubObjects.size(), 0);
	for (int64_t i = 0; i < names.size(); ++i)
	{
		const std::string want = AsciiStringUtil::lowered(toNative(names[i]));
		bool found = false;
		for (size_t k = 0; k < m.Proto->SubObjects.size(); ++k)
		{
			if (AsciiStringUtil::lowered(m.Proto->SubObjects[k].Name) == want)
			{
				hidden[k] = 1;
				found = true;
			}
		}
		if (!found)
		{
			Errors.push_back("model " + m.Name + " has no sub object " + want);
			return false;
		}
	}
	inst.HiddenSubs.swap(hidden);
	note_pose_dirty();
	mark_model(instance);
	return true;
}

// ---- per frame -------------------------------------------------------------------------------------------------------

void W3DInstancer::rebuild_layout()
{
	// lane SMOOTH-1: the palette blocks are allocated per instance (allocate_palette); this pass makes sure a palette texture exists for the
	// materials of new models and grows each draw item's MultiMesh capacity by half when its live instances outgrow it (the visible instance
	// count draws only the written ones), so a creation does not reallocate every buffer
	if (PaletteImage.is_null() || (PaletteTexture.is_null() && PaletteRD.is_null()))
	{
		grow_palette(std::max(PaletteUsed, 1));
	}
	// Only the materials that do not have this palette yet: a parameter set again, even to the same texture, makes the renderer rebuild
	// the material's uniform set. Doing that for every material of the match each time one model was added cost a 25 to 35 ms frame
	// (the background model preload adds one every two seconds).
	const Ref<Texture2D> palette = palette_sampler();
	if (PaletteGrown || PaletteBoundTo != palette)
	{
		PaletteBoundCount = 0;
	}
	for (; PaletteBoundCount < AllMaterials.size(); ++PaletteBoundCount)
	{
		AllMaterials[PaletteBoundCount]->set_shader_parameter("w3d_palette", palette);
		++PaletteMaterialBinds;
	}
	PaletteBoundTo = palette;
	PaletteGrown = false;
	PaletteTexels = PaletteUsed;
	for (std::unique_ptr<Model> &mp : Models)
	{
		mp->HasSorted = false;
		const int n = (int)mp->InstanceIds.size();
		for (DrawItem &d : mp->Draws)
		{
			mp->HasSorted = mp->HasSorted || d.Mesh->HasSorted;
			if (d.Mesh->HasSorted && !d.SortBoneChainValid && d.Sub && mp->Proto && mp->Proto->Tree)
			{
				const HTreeClass &tree = *mp->Proto->Tree;
				d.SortBoneChain.clear();
				if (d.Sub->BoneIndex == 0)
				{
					d.SortBoneChainValid = true;
				}
				else if (d.Sub->BoneIndex > 0 && d.Sub->BoneIndex < tree.Num_Pivots())
				{
					bool ok = true;
					int cur = d.Sub->BoneIndex;
					while (cur > 0)
					{
						d.SortBoneChain.push_back((std::uint32_t)cur);
						const int parent = tree.Get_Pivot(cur).ParentIdx;
						if (parent < 0 || parent >= cur)
						{
							ok = false;
							break;
						}
						cur = parent;
					}
					if (ok)
					{
						std::reverse(d.SortBoneChain.begin(), d.SortBoneChain.end());
						d.SortBoneChainValid = true;
					}
					else
					{
						d.SortBoneChain.clear();
					}
				}
			}
			if (n > d.Allocated)
			{
				const int capacity = std::max(n, std::max(4, (d.Allocated * 3) / 2));
				d.MM->set_instance_count(capacity);
				d.Buffer.resize((int64_t)capacity * 16);
				d.DrawnSolid[0] = -1;
				d.Allocated = capacity;
				mp->BuffersDirty = true;
			}
		}
	}
	LayoutDirty = false;
	note_pose_dirty();
}

void W3DInstancer::note_inexact(Instance &inst) const
{
	if (inst.Inexact != inst.InexactCounted)
	{
		inst.InexactCounted = inst.Inexact;
		InexactPoseInstances.fetch_add(inst.Inexact ? 1 : -1, std::memory_order_relaxed);
	}
}

void W3DInstancer::evaluate_pose(Instance &inst) const
{
	evaluate_animation_pose(inst);
	note_inexact(inst);
	if (!inst.BoneSpins.empty())
	{
		const HTreeClass &tree = *Models[(size_t)inst.Model]->Proto->Tree;
		for (const std::pair<int, float> &sp : inst.BoneSpins)
		{
			if (sp.first < inst.Pose.Num_Pivots())
			{
				spinPivot(tree, inst.Pose, sp.first, sp.second);
			}
		}
	}
}

float W3DInstancer::resolve_clip_frame(const Instance &inst) const
{
	if (inst.Explicit || inst.Anim == nullptr)
	{
		return inst.Frame0;
	}
	const double fps = inst.Anim->Get_Frame_Rate();
	const int frames = inst.Anim->Get_Num_Frames();
	double frame = 0.0;
	if (frames > 1)
	{
		// BFME LOOP mode wraps by N - 1 (spec 4.5 table, Rva0076C080AdvanceAnimation.cpp:385-411)
		const double span = (double)(frames - 1);
		frame = std::fmod((GlobalTime * inst.Speed + inst.Start) * fps, span);
		if (frame < 0.0) frame += span;
	}
	return (float)frame;
}

void W3DInstancer::evaluate_animation_pose(Instance &inst) const
{
	const Model &m = *Models[(size_t)inst.Model];
	const HTreeClass &tree = *m.Proto->Tree;
	if (inst.Anim == nullptr)
	{
		tree.Base_Pose(Matrix3D(), inst.Pose);
		inst.Inexact = false;
		return;
	}
	if (inst.Explicit)
	{
		if (inst.Anim1 != nullptr) tree.Blend_Pose(Matrix3D(), inst.Anim, inst.Frame0, inst.Anim1, inst.Frame1, inst.Percentage, inst.Pose);
		else tree.Anim_Pose(Matrix3D(), inst.Anim, inst.Frame0, inst.Pose);
		inst.Inexact = !inst.Pose.ExactOperationOrder;
		return;
	}
	tree.Anim_Pose(Matrix3D(), inst.Anim, resolve_clip_frame(inst), inst.Pose);
	inst.Inexact = !inst.Pose.ExactOperationOrder;
}

bool W3DInstancer::try_prepare_gpu_pose(Instance &inst, const Model &m, W3DGpuPoseJob &outJob, bool *unbaked)
{
	if (!inst.Anim || !inst.BoneSpins.empty() || inst.PaletteSize <= 0 || !m.Proto || !m.Proto->Tree)
	{
		return false;
	}
	const HTreeClass &tree = *m.Proto->Tree;
	if (unbaked)
	{
		*unbaked = !GpuBank.findHierarchy(tree) || !GpuBank.findClip(tree, *inst.Anim) ||
			(inst.Explicit && inst.Anim1 != nullptr && !GpuBank.findClip(tree, *inst.Anim1));
		if (*unbaked)
		{
			return false;
		}
	}
	// without `unbaked` missing entries are baked here; with it every entry is known to be there and these only look them up
	const W3DGpuHierarchyEntry &hier = GpuBank.ensureHierarchy(tree);
	if (!hier.eligible)
	{
		return false;
	}
	const W3DGpuClipEntry &c0 = GpuBank.ensureClip(tree, *inst.Anim);
	const float frame0 = resolve_clip_frame(inst);
	if (!W3DGpuPoseBank::frameInRange(c0, frame0))
	{
		return false;
	}
	const W3DGpuClipEntry *c1 = nullptr;
	float frame1 = 0.0f;
	float blendPct = 0.0f;
	if (inst.Explicit && inst.Anim1 != nullptr)
	{
		c1 = &GpuBank.ensureClip(tree, *inst.Anim1);
		frame1 = inst.Frame1;
		blendPct = inst.Percentage;
		if (!W3DGpuPoseBank::frameInRange(*c1, frame1) || !std::isfinite(blendPct))
		{
			return false;
		}
	}
	const float scale = tree.Get_Scale_Factor();
	if (!std::isfinite(scale))
	{
		return false;
	}

	outJob = W3DGpuPoseJob{};
	outJob.paletteOffset = (std::uint32_t)inst.PaletteOffset;
	outJob.hierarchyOffset = hier.offset;
	outJob.pivotCount = hier.pivotCount;
	outJob.clip0Index = c0.clipIndex;
	outJob.frame0 = frame0;
	outJob.clip1Index = c1 ? (std::int32_t)c1->clipIndex : -1;
	outJob.frame1 = frame1;
	outJob.blendPct = blendPct;
	outJob.scaleFactor = scale;

	// Update per-pivot constant visibility & fade so write_buffers / pack_draw / get_instance_max_fade_native stay exact.
	const int pivotCount = (int)hier.pivotCount;
	if ((int)inst.Pose.IsVisible.size() != pivotCount || (int)inst.Pose.PivotFade.size() != pivotCount)
	{
		inst.Pose.Resize(pivotCount);
		inst.LastGpuVisClip0 = nullptr;
	}
	if (inst.LastGpuVisClip0 != &c0 || inst.LastGpuVisClip1 != c1 || (c1 != nullptr && inst.LastGpuVisPct != blendPct))
	{
		if (!c1)
		{
			inst.Pose.IsVisible = c0.constVis;
			inst.Pose.PivotFade = c0.constFade;
		}
		else
		{
			const int numAnimPivots = std::min((int)c0.numPivots, (int)c1->numPivots);
			inst.Pose.IsVisible[0] = 1u;
			inst.Pose.PivotFade[0] = 1.0f;
			for (int p = 1; p < pivotCount; ++p)
			{
				if (p < numAnimPivots)
				{
					inst.Pose.IsVisible[(size_t)p] = (c0.constVis[(size_t)p] || c1->constVis[(size_t)p]) ? 1u : 0u;
					inst.Pose.PivotFade[(size_t)p] = (c1->constFade[(size_t)p] - c0.constFade[(size_t)p]) * blendPct + c0.constFade[(size_t)p];
				}
				else
				{
					inst.Pose.IsVisible[(size_t)p] = 1u;
					inst.Pose.PivotFade[(size_t)p] = 1.0f;
				}
			}
		}
		inst.LastGpuVisClip0 = &c0;
		inst.LastGpuVisClip1 = c1;
		inst.LastGpuVisPct = blendPct;
	}
	inst.Inexact = c1 != nullptr || c0.inexactSingle;
	note_inexact(inst);
	inst.GpuPosed = true;
	inst.CpuPoseValid = false;
	inst.HasLastGpuJob = true;
	inst.LastGpuJob = outJob;
	inst.LastGpuAnim0 = inst.Anim;
	inst.LastGpuAnim1 = c1 ? inst.Anim1 : nullptr;
	inst.PoseStale = false;
	return true;
}

void W3DInstancer::sync_gpu_pose_bank()
{
	if (!PaletteOnRd || !PaletteQueue || GpuBank.version() == GpuBankUploadedVersion)
	{
		return;
	}
	const std::uint64_t pivTotal = (std::uint64_t)GpuBank.pivots().size() * sizeof(W3DGpuPivotBase);
	const std::uint64_t clipTotal = (std::uint64_t)GpuBank.clips().size() * sizeof(W3DGpuClipHeader);
	const std::uint64_t sampTotal = (std::uint64_t)GpuBank.samples().size() * sizeof(W3DGpuChannelSample);
	if (pivTotal > 0x7FFFFFFFULL || clipTotal > 0x7FFFFFFFULL || sampTotal > 0x7FFFFFFFULL)
	{
		PaletteQueue->fail_gpu_pose("GPU pose bank exceeded 2 GiB storage buffer limit");
		return;
	}
	PaletteRdQueue::Op op;
	op.kind = PaletteRdQueue::Op::GpuBankSync;
	if (GpuBank.pivots().size() > GpuUploadedPivots)
	{
		const std::size_t delta = GpuBank.pivots().size() - GpuUploadedPivots;
		op.pivotsOffset = (std::uint32_t)(GpuUploadedPivots * sizeof(W3DGpuPivotBase));
		const int64_t bytes = (int64_t)(delta * sizeof(W3DGpuPivotBase));
		op.pivotsBytes.resize(bytes);
		std::memcpy(op.pivotsBytes.ptrw(), GpuBank.pivots().data() + GpuUploadedPivots, (size_t)bytes);
		GpuUploadedPivots = GpuBank.pivots().size();
	}
	if (GpuBank.clips().size() > GpuUploadedClips)
	{
		const std::size_t delta = GpuBank.clips().size() - GpuUploadedClips;
		op.clipsOffset = (std::uint32_t)(GpuUploadedClips * sizeof(W3DGpuClipHeader));
		const int64_t bytes = (int64_t)(delta * sizeof(W3DGpuClipHeader));
		op.clipsBytes.resize(bytes);
		std::memcpy(op.clipsBytes.ptrw(), GpuBank.clips().data() + GpuUploadedClips, (size_t)bytes);
		GpuUploadedClips = GpuBank.clips().size();
	}
	if (GpuBank.samples().size() > GpuUploadedSamples)
	{
		const std::size_t delta = GpuBank.samples().size() - GpuUploadedSamples;
		op.samplesOffset = (std::uint32_t)(GpuUploadedSamples * sizeof(W3DGpuChannelSample));
		const int64_t bytes = (int64_t)(delta * sizeof(W3DGpuChannelSample));
		op.samplesBytes.resize(bytes);
		std::memcpy(op.samplesBytes.ptrw(), GpuBank.samples().data() + GpuUploadedSamples, (size_t)bytes);
		GpuUploadedSamples = GpuBank.samples().size();
	}
	GpuBankUploadedVersion = GpuBank.version();
	PaletteQueue->enqueue(std::move(op), false);
}

float W3DInstancer::cull_radius(Model &m) const
{
	if (m.CullRadius >= 0.0f)
	{
		return m.CullRadius;
	}
	// the farthest pivot of the bind pose plus the largest mesh extent (skin vertices are in bone space, rigid ones hang on their pivot), with room for
	// animations that reach beyond the bind pose (a swing, a fall, a mount's stride): 1.5 times that plus 30 units (stop S-1730: our bound, not retail's)
	float pivots = 0.0f;
	if (m.Proto && m.Proto->Tree)
	{
		HTreePose base;
		m.Proto->Tree->Base_Pose(Matrix3D(), base);
		for (int i = 0; i < base.Num_Pivots(); ++i)
		{
			const ::Vector3 t = base.Transform[(size_t)i].Get_Translation();
			pivots = std::max(pivots, std::sqrt(t.X * t.X + t.Y * t.Y + t.Z * t.Z));
		}
	}
	float extent = 0.0f;
	for (const DrawItem &d : m.Draws)
	{
		const float *lo = d.Mesh->Data->BoundsMin, *hi = d.Mesh->Data->BoundsMax;
		const float x = std::max(std::fabs(lo[0]), std::fabs(hi[0])), y = std::max(std::fabs(lo[1]), std::fabs(hi[1])), z = std::max(std::fabs(lo[2]), std::fabs(hi[2]));
		extent = std::max(extent, std::sqrt(x * x + y * y + z * z));
	}
	m.CullRadius = W3D_Pose_Cull_Radius(pivots, extent); // S-1730
	return m.CullRadius;
}

PackedFloat32Array W3DInstancer::get_instance_palette(int64_t instance) const
{
	PackedFloat32Array out;
	if (instance < 0 || instance >= (int64_t)Instances.size() || PaletteImage.is_null())
	{
		return out;
	}
	const Instance &inst = Instances[(size_t)instance];
	if (inst.Removed || inst.PaletteSize == 0)
	{
		return out;
	}
	if (inst.GpuPosed && inst.HasLastGpuJob)
	{
		std::vector<Matrix3D> transforms;
		if (!W3D_Gpu_Pose_Evaluate_Ref(GpuBank, inst.LastGpuJob, transforms) || (int)transforms.size() * W3D_PALETTE_TEXELS_PER_PIVOT != inst.PaletteSize)
		{
			return out;
		}
		out.resize((int64_t)inst.PaletteSize * 4);
		float *dst = out.ptrw();
		for (size_t p = 0; p < transforms.size(); ++p)
		{
			std::memcpy(dst + p * 12, &transforms[p].Row[0][0], sizeof(float) * 12);
		}
		return out;
	}
	out.resize((int64_t)inst.PaletteSize * 4);
	const PackedByteArray data = PaletteImage->get_data();
	std::memcpy(out.ptrw(), data.ptr() + (size_t)inst.PaletteOffset * 16, (size_t)inst.PaletteSize * 16);
	return out;
}

void W3DInstancer::ensure_pose(int64_t instance) const
{
	const Instance &inst = Instances[(size_t)instance];
	if (inst.Removed)
	{
		return;
	}
	if (PoseCulling && inst.PoseStale)
	{
		Instance &mut = const_cast<Instance &>(inst); // the pose is a cache of the instance's inputs: evaluating it does not change what the instance is
		evaluate_pose(mut);
		mut.CpuPoseValid = true;
		// evaluate_pose overwrote Pose.IsVisible / Pose.PivotFade with the queried clip's values; invalidate the GPU
		// vis/fade memo so a later GPU pose on the previous clip refreshes them instead of keeping the queried values.
		mut.LastGpuVisClip0 = nullptr;
		mut.LastGpuVisClip1 = nullptr;
		mut.LastGpuVisPct = -1.0f;
		if (!mut.QueryPosePending)
		{
			Models[(size_t)inst.Model]->QueriedPoseIds.push_back((int)instance);
			mut.QueryPosePending = true;
		}
		return;
	}
	if (inst.GpuPosed && !inst.CpuPoseValid)
	{
		Instance &mut = const_cast<Instance &>(inst);
		if (inst.HasLastGpuJob && inst.LastGpuAnim0 != nullptr)
		{
			const HTreeClass &tree = *Models[(size_t)inst.Model]->Proto->Tree;
			if (inst.LastGpuAnim1 != nullptr)
			{
				tree.Blend_Pose(Matrix3D(), inst.LastGpuAnim0, inst.LastGpuJob.frame0, inst.LastGpuAnim1, inst.LastGpuJob.frame1, inst.LastGpuJob.blendPct, mut.Pose);
			}
			else
			{
				tree.Anim_Pose(Matrix3D(), inst.LastGpuAnim0, inst.LastGpuJob.frame0, mut.Pose);
			}
			mut.CpuPoseValid = true;
			return;
		}
		evaluate_pose(mut);
		mut.CpuPoseValid = true;
	}
}

void W3DInstancer::write_palette(const Instance &inst)
{
	const int pivots = inst.Pose.Num_Pivots();
	if (!PaletteWrite || inst.PaletteSize == 0)
	{
		return;
	}
	float *out = PaletteWrite + (size_t)inst.PaletteOffset * 4;
	for (int p = 0; p < pivots; ++p)
	{
		const Matrix3D &m = inst.Pose.Transform[(size_t)p];
		std::memcpy(out + (size_t)p * 12, &m.Row[0][0], sizeof(float) * 12); // three rows of (x, y, z, translation)
	}
}

void W3DInstancer::write_buffers()
{
	// Camera for depth sorting: the explicit one, else the viewport's current camera.
	bool haveCamera = false;
	::Vector3 camPos, camForward;
	Transform3D cam;
	{
		if (SortCameraSet)
		{
			cam = SortCamera;
			haveCamera = true;
		}
		else if (is_inside_tree() && get_viewport() != nullptr && get_viewport()->get_camera_3d() != nullptr)
		{
			cam = get_viewport()->get_camera_3d()->get_global_transform();
			haveCamera = true;
		}
		if (haveCamera)
		{
			const Vector3 f = -cam.basis.get_column(2);
			camPos = ::Vector3(cam.origin.x, cam.origin.y, cam.origin.z);
			camForward = ::Vector3(f.x, f.y, f.z);
		}
	}
	const Transform3D nodeXf = is_inside_tree() ? get_global_transform() : Transform3D();
	// Instance record changes still rewrite the model. A pose alone only rewrites affected draw items: bone matrices live in the palette,
	// while visibility/fade enter these records. Sorted draws keep the conservative pose/camera invalidation for animated pivot depths.
	const bool cameraMoved = !haveCamera || !HaveLastCamera || !(cam == LastCamera) || !(nodeXf == LastNodeXf); // the node's transform enters the depths too
	LastCamera = cam;
	LastNodeXf = nodeXf;
	HaveLastCamera = haveCamera;

	int sortedItems = 0, writes = 0;
	bool missedCamera = false;
	bool sortRewritten = false;
	// lane GPUPERF-2: update_now has marked the instances in view of the cameras of this moment (the draws written below leave the others out; cull_draws
	// redoes it at frame_pre_draw with the cameras the frame is drawn with)
	Packs.clear();
	Packer.Clear();
	for (std::unique_ptr<Model> &mp : Models)
	{
		Model &m = *mp;
		const bool consumeQueries = !m.QueriedPoseIds.empty() && (m.BuffersDirty || m.PoseEvaluated || (m.HasSorted && cameraMoved));
		if (consumeQueries && !m.BuffersDirty)
		{
			// A query can update a culled Pose outside StaleScratch. The baseline would consume it when ANY pose in this model
			// evaluates, or its sorted camera changes. Compare only these queued candidates, never all historical instances.
			for (int id : m.QueriedPoseIds)
			{
				const Instance &inst = Instances[(size_t)id];
				if (inst.Removed) continue;
				const HTreePose &pose = pose_source(inst).Pose; // lane PERF-HD
				for (size_t k = 0; k < m.Draws.size(); ++k)
				{
					DrawItem &d = m.Draws[k];
					if (d.PoseDirty || d.Mesh->HasSorted) continue;
					const size_t bone = (size_t)d.Sub->BoneIndex;
					if (inst.DrawPoseState[k] != std::make_pair(pose.IsVisible[bone], pose.PivotFade[bone]))
					{
						d.PoseDirty = true;
					}
				}
			}
		}
		bool wrote = false;
		bool offsetsNoted = false;
		m.SortedItems = 0;
		for (DrawItem &d : m.Draws)
		{
			if (!m.BuffersDirty && !d.PoseDirty && !(d.Mesh->HasSorted && cameraMoved))
			{
				m.SortedItems += d.HasBatch ? 1 : 0;
				continue;
			}
			wrote = true;
			// consumeQueries skips HasSorted draws, so include it here when a bone-queried pose is consumed by a sorted rewrite
			// With a shadow light the batch follows the camera: a sorted draw's new order would hide a changed set from cull_draws, so it is packed too
			const bool updateShadow = m.BuffersDirty || d.PoseDirty || (d.Mesh->HasSorted && consumeQueries) || (d.ShadowMM.is_valid() && !d.ShadowBoxValid) ||
				d.ShadowCulled || (DrawCulling && InViewValid && CullLight.Valid);
			d.PoseDirty = false;
			sortRewritten = sortRewritten || d.HasBatch; // a batch that existed and is now gone changes the S-029 count too (review r1)
			d.HasBatch = false;
			if (!d.Mesh->HasSorted)
			{
				add_pack(m, d, true, !offsetsNoted, updateShadow); // its Order is written with its buffers
				offsetsNoted = true;
				continue;
			}
			const int bone = d.Sub->BoneIndex;
			std::vector<int> &ids = d.Order;
			ids.clear();
			for (int id : m.InstanceIds)
			{
				Instance &inst = Instances[(size_t)id];
				if (inst.Removed) continue;
				const HTreePose &pose = pose_source(inst).Pose; // lane PERF-HD: a shared member is drawn with its group's pose
				inst.DrawnOffset = pose_source(inst).PaletteOffset;
				if (!inst.HiddenSubs.empty() && inst.HiddenSubs[(size_t)d.SubIndex]) continue;
				if (!pose.IsVisible[(size_t)bone]) continue;
				if (pose.PivotFade[(size_t)bone] * inst.Opacity <= 0.0f) continue;
				ids.push_back(id);
			}
			if (!ids.empty())
			{
				if (haveCamera)
				{
					// Back to front by the camera depth of the pivot the mesh hangs on (w3dsort.h).
					std::vector<float> &depth = DepthScratch;
					depth.resize(ids.size());
					for (size_t k = 0; k < ids.size(); ++k)
					{
						const Instance &inst = Instances[(size_t)ids[k]];
						const int srcId = inst.ShareLeader >= 0 ? inst.ShareLeader : ids[k];
						const Instance &src = Instances[(size_t)srcId];
						::Vector3 t;
						if (src.GpuPosed && !src.CpuPoseValid)
						{
							if (src.HasLastGpuJob && d.SortBoneChainValid &&
								W3D_Gpu_Pose_Bone_Translation_Ref(GpuBank, src.LastGpuJob, d.SortBoneChain, t))
							{
								// Single ancestor-chain translation for sorted draw depth (avoids full-skeleton CPU pose).
							}
							else
							{
								ensure_pose(srcId);
								t = src.Pose.Transform[(size_t)bone].Get_Translation();
							}
						}
						else
						{
							t = src.Pose.Transform[(size_t)bone].Get_Translation();
						}
						const Vector3 world = nodeXf.xform(inst.Xf.xform(Vector3(t.X, t.Z, -t.Y))); // W3D (x, y, z) -> Godot (x, z, -y)
						depth[k] = (world.x - camPos.X) * camForward.X + (world.y - camPos.Y) * camForward.Y + (world.z - camPos.Z) * camForward.Z;
					}
					d.Batch.Depth = depth;
					d.Batch.Priorities = d.Mesh->SortPriorities;
					d.HasBatch = true;
					sortRewritten = true;
					const std::vector<int> order = W3D_Back_To_Front(depth);
					IdScratch.resize(ids.size());
					for (size_t k = 0; k < order.size(); ++k) IdScratch[k] = ids[(size_t)order[k]];
					ids.swap(IdScratch);
					++m.SortedItems;
				}
				else
				{
					missedCamera = true;
				}
			}
			add_pack(m, d, false, false, updateShadow);
		}
		if (wrote) ++writes;
		if (consumeQueries)
		{
			for (int id : m.QueriedPoseIds) Instances[(size_t)id].QueryPosePending = false;
			m.QueriedPoseIds.clear();
		}
		m.PoseEvaluated = false;
		m.BuffersDirty = false;
		sortedItems += m.SortedItems;
	}
	classify_packs(); // reads the poses and notes what was consumed of them
	write_packs();    // lane GPUPERF-2: the buffers, the MultiMeshes' boxes and the shadow batches
	int visible = 0, culled = 0;
	for (const std::unique_ptr<Model> &mp : Models)
	{
		for (const DrawItem &d : mp->Draws)
		{
			visible += d.Drawn;
			culled += (int)d.Order.size() - d.Drawn;
		}
	}
	if (DrawCulling) DrawCulled = culled;
	SortedDrawItems = sortedItems;
	VisibleInstances = visible;
	BufferWrites = writes;
	// Godot draws each MultiMesh as one instanced draw, so instances of two batches cannot be interleaved: where the depths of two blended
	// batches with a common priority interleave, no order is back to front. Reported, not hidden (stop S-029). Recounted when a sorted item
	// was rewritten (the depths of the others are those of their last write, still current: neither they nor the camera moved).
	if (sortRewritten)
	{
		SortBatchScratch.clear();
		for (const std::unique_ptr<Model> &mp : Models)
			for (const DrawItem &d : mp->Draws)
				if (d.HasBatch) SortBatchScratch.push_back(d.Batch);
		InterleavedBatchPairs = (int)W3D_Count_Interleaved_Batches(SortBatchScratch);
	}
	if (InterleavedBatchPairs > 0) warn_stop(W3D_Batch_Order_Stop((size_t)InterleavedBatchPairs));
	if (missedCamera)
	{
		warn("blended draw items are drawn in insertion order: no sort camera (set_sort_camera) and no current Camera3D");
	}
}

void W3DInstancer::set_draw_culling(bool enabled)
{
	if (DrawCulling == enabled)
	{
		return;
	}
	DrawCulling = enabled;
	InViewValid = false;
	for (std::unique_ptr<Model> &m : Models)
	{
		m->BuffersDirty = true; // every draw list is written again (all instances, or the ones in view) by the next update
		for (DrawItem &d : m->Draws)
		{
			d.ShadowBoxValid = false;
			if (!enabled)
			{
				d.MM->set_custom_aabb(kMultiMeshBounds); // the large box again (lane PERF-HD: Godot need not walk the slots)
				for (LevelBatch &lighter : d.Lighter)
					if (lighter.Node) lighter.MM->set_custom_aabb(kMultiMeshBounds);
				if (d.ShadowMM.is_valid())
				{
					d.ShadowMM->set_custom_aabb(AABB());
				}
			}
		}
	}
	PoseDirty = true;
	RenderingServer *rs = RenderingServer::get_singleton();
	if (enabled && !PreDrawConnected && rs)
	{
		rs->connect("frame_pre_draw", callable_mp(this, &W3DInstancer::cull_draws));
		PreDrawConnected = true;
	}
	// lane GPUPERF-2 review: a scene that updates itself by hand (GameWorld's static layer, set_auto_update(false)) will not apply the dirty buffers
	// while culling is off (cull_draws returns at once), so the instances the last compaction left out would stay missing. Repack now: the toggle is rare
	// and this is only the manual-update scene the caller owns.
	if (!AutoUpdate && Assets)
	{
		update_now();
	}
}

bool W3DInstancer::cull_frustum(std::vector<Plane> &planes, Transform3D &nodeXf) const
{
	planes.clear();
	if (!is_inside_tree() || get_viewport() == nullptr || get_viewport()->get_camera_3d() == nullptr)
	{
		return false;
	}
	const TypedArray<Plane> main = get_viewport()->get_camera_3d()->get_frustum();
	if (main.size() != 6)
	{
		return false;
	}
	for (int64_t k = 0; k < main.size(); ++k)
	{
		planes.push_back(main[k]);
	}
	for (const Plane &pl : ExtraPoseFrustum)
	{
		planes.push_back(pl); // planes 6..11: the PiP camera's (an instance is drawn when it meets either frustum)
	}
	nodeXf = get_global_transform();
	return true;
}

const std::vector<int> &W3DInstancer::live_instances()
{
	if (LiveDirty)
	{
		LiveIds.clear();
		for (const std::unique_ptr<Model> &m : Models)
		{
			LiveIds.insert(LiveIds.end(), m->InstanceIds.begin(), m->InstanceIds.end());
		}
		LiveDirty = false;
	}
	return LiveIds;
}

W3DShadowLight W3DInstancer::shadow_light() const
{
	W3DShadowLight light;
	light.Valid = ShadowLightValid && ShadowMapsEnabled;
	if (light.Valid)
	{
		light.X = ShadowLightDirection.x;
		light.Y = ShadowLightDirection.y;
		light.Z = ShadowLightDirection.z;
		light.LowestReceiver = LowestShadowReceiver;
	}
	return light;
}

void W3DInstancer::begin_view_pass(ViewPass &pass, const std::vector<Plane> &planes, const Transform3D &nodeXf) const
{
	pass.Planes.clear();
	for (const Plane &pl : planes)
	{
		W3DCullPlane plane;
		plane.X = pl.normal.x;
		plane.Y = pl.normal.y;
		plane.Z = pl.normal.z;
		plane.D = pl.d;
		pass.Planes.push_back(plane);
	}
	pass.NodeXf = nodeXf;
	const Vector3 ns = nodeXf.basis.get_scale_abs();
	pass.NodeScale = std::max(ns.x, std::max(ns.y, ns.z));
	pass.Camera = level_camera();
	pass.Light = shadow_light();
}

// the bounding sphere of the model around the instance's origin (S-1730), scaled by the larger of the node's and the instance's scale
W3DInstancer::ViewSphere W3DInstancer::view_sphere(const ViewPass &pass, const Instance &inst) const
{
	const Vector3 centre = pass.NodeXf.xform(inst.Xf.origin);
	const Vector3 sc = inst.Xf.basis.get_scale_abs();
	ViewSphere sphere;
	sphere.X = centre.x;
	sphere.Y = centre.y;
	sphere.Z = centre.z;
	sphere.Scale = std::max(sc.x, std::max(sc.y, sc.z)) * pass.NodeScale;
	sphere.Radius = Models[(size_t)inst.Model]->CullRadius * sphere.Scale;
	return sphere;
}

std::uint8_t W3DInstancer::view_level(const ViewPass &pass, const Instance &inst, const ViewSphere &sphere) const
{
	if (pass.Planes.size() == 12 && !W3D_Sphere_Outside(&pass.Planes[6], 6, sphere.X, sphere.Y, sphere.Z, sphere.Radius))
	{
		return 1; // the caster's picture shows it from a camera of its own, close by: the full model
	}
	if (W3D_Sphere_Outside(pass.Planes.data(), 6, sphere.X, sphere.Y, sphere.Z, sphere.Radius))
	{
		return 0;
	}
	int level = 0;
	const ModelLevels &levels = Models[(size_t)inst.Model]->Levels;
	if (levels.Count() > 1 && pass.Camera.PixelsPerUnit > 0.0)
	{
		const Vector3 centre(sphere.X, sphere.Y, sphere.Z);
		const double depth = pass.Camera.Orthogonal ? 1.0 : std::max(1.0, (double)(centre - pass.Camera.Origin).dot(pass.Camera.Forward));
		level = levels.Choose(pass.Camera.PixelsPerUnit * sphere.Scale / depth, W3D_MODEL_LEVEL_PIXELS);
	}
	return (std::uint8_t)(1 + level);
}

bool W3DInstancer::shadow_reaches(const ViewPass &pass, const ViewSphere &sphere, float slack) const
{
	if (!pass.Light.Valid)
	{
		return true;
	}
	const float radius = sphere.Radius + slack;
	return W3D_Shadow_Reaches(pass.Planes.data(), 6, pass.Light, sphere.X, sphere.Y, sphere.Z, radius) ||
		(pass.Planes.size() == 12 && W3D_Shadow_Reaches(&pass.Planes[6], 6, pass.Light, sphere.X, sphere.Y, sphere.Z, radius));
}

void W3DInstancer::note_view_pass(const std::vector<Plane> &planes, const Transform3D &nodeXf, const ViewPass &pass)
{
	CullPlanes = planes;
	CullNodeXf = nodeXf;
	CullCamera = pass.Camera;
	CullLight = pass.Light;
	InViewValid = true;
	++InViewEpoch;
}

void W3DInstancer::compute_in_view(const std::vector<Plane> &planes, const Transform3D &nodeXf)
{
	InView.assign(Instances.size(), 0);
	ShadowView.assign(Instances.size(), 0);
	ViewPass pass;
	begin_view_pass(pass, planes, nodeXf);
	const std::vector<int> &live = live_instances();
	JobSystem::client().parallelFor(live.size(), kInstanceGrain, [&](size_t, size_t begin, size_t end) {
		for (size_t k = begin; k < end; ++k)
		{
			const Instance &inst = Instances[(size_t)live[k]];
			const ViewSphere sphere = view_sphere(pass, inst);
			const std::uint8_t view = view_level(pass, inst, sphere);
			InView[(size_t)live[k]] = view;
			ShadowView[(size_t)live[k]] = view || shadow_reaches(pass, sphere, 0.0f) ? 1 : 0;
		}
	});
	note_view_pass(planes, nodeXf, pass);
}

// Godot selects the transparent pass per surface, not per MultiMesh entry.
// Keep the solid mesh untouched (including its shadow and occlusion passes).
// Only a mesh that actually fades needs this variant.
void W3DInstancer::ensure_fade_mesh(MeshGpu &gpu)
{
	if (gpu.FadeMesh.is_valid()) return;
	gpu.FadeMesh = gpu.Mesh->duplicate();
	for (size_t i = 0; i < gpu.Keys.size(); ++i)
	{
		W3DShaderKey key = gpu.Keys[i];
		if (key.Blend != W3D_GODOT_BLEND_OPAQUE || key.AlphaOverride) continue;
		key.OpaqueFade = true;
		key.SelectionDecals = false;
		const Ref<ShaderMaterial> &base = gpu.Materials[i];
		Ref<ShaderMaterial> fade = base->duplicate();
		fade->set_next_pass(Ref<Material>());
		fade->set_shader(Materials->Get_Shader(key));
		fade->set_shader_parameter("w3d_palette", palette_sampler());
		AllMaterials.push_back(fade);
		gpu.FadeMesh->surface_set_material((int)i, fade);
		// A texture mapper has a stateful clock. Evaluate it once and send
		// the same matrix to both materials, even during a paused game.
		for (W3DMapperBinding &binding : Mappers)
		{
			if (binding.Material == base) binding.FadeMaterial = fade;
		}
	}
}

std::uint8_t W3DInstancer::pack_mask(const DrawItem &d, int id, const Instance &inst, float fade) const
{
	const bool culling = DrawCulling && InViewValid && (size_t)id < InView.size();
	const std::uint8_t view = culling ? InView[(size_t)id] : (std::uint8_t)1; // lane GPUPERF-2: 0 is outside every camera's frustum
	const bool solid = !d.Mesh->HasOpaque || fade >= kSolidFade;
	std::uint8_t mask = 1u << PACK_MEMBER;
	if (view)
	{
		mask |= (std::uint8_t)(1u << (!solid ? (int)PACK_FADE : d.Lighter[0].Mesh ? view - 1 : 0));
	}
	// lane GPUPERF-2 review: the shadow batch has every caster whose shadow can be seen, not the instances in view: one behind the camera or beside its
	// frustum still throws a shadow onto the visible ground (update_now keeps it posed for exactly this case). A transparent copy must not write a solid
	// silhouette to the shadow map.
	if (solid && casts_shadow(inst) && (!culling || ShadowView[(size_t)id]))
	{
		mask |= 1u << PACK_SHADOW;
	}
	return mask;
}

// the instance matrix (transform, palette, fade, house colour, shading flags): the same for the colour and the shadow batches
void W3DInstancer::pack_instance(const DrawItem &d, const Instance &inst, float *o) const
{
	const int bone = d.Sub->BoneIndex;
	const Instance &src = pose_source(inst); // lane PERF-HD
	const float fade = src.Pose.PivotFade[(size_t)bone] * inst.Opacity;
	const Basis &b = inst.Xf.basis;
	o[0] = b.rows[0][0]; o[1] = b.rows[0][1]; o[2] = b.rows[0][2]; o[3] = inst.Xf.origin.x;
	o[4] = b.rows[1][0]; o[5] = b.rows[1][1]; o[6] = b.rows[1][2]; o[7] = inst.Xf.origin.y;
	o[8] = b.rows[2][0]; o[9] = b.rows[2][1]; o[10] = b.rows[2][2]; o[11] = inst.Xf.origin.z;
	o[12] = inst.InfantryLight ? -(float)(src.PaletteOffset + 1) : (float)src.PaletteOffset;
	o[13] = fade + 2.0f * (float)inst.TintSlot; // lane TINT-1
	o[14] = inst.HcPacked;
	o[15] = (float)((d.Rigid ? (int)bone : 0) + 1024 * inst.Sway + (inst.Fogged ? 16384 : 0) // lane VISUAL-2: the sway type, the fogged light
		+ (inst.OcclusionSlot << W3D_OCCLUSION_SLOT_SHIFT) + (inst.Occluder ? W3D_OCCLUSION_OCCLUDER_BIT : 0) // lane OCCLUDE-1
		+ (inst.NoSceneFog ? W3D_NO_SCENE_FOG_BIT : 0)); // lane INGAMEBG-1
}

void W3DInstancer::add_pack(Model &m, DrawItem &d, bool members, bool noteOffsets, bool shadow)
{
	PackDraw pack;
	pack.Owner = &m;
	pack.Draw = &d;
	pack.Members = members;
	pack.NoteOffsets = noteOffsets;
	pack.Shadow = shadow;
	Packs.push_back(pack);
	Packer.Add(members ? m.InstanceIds.size() : d.Order.size());
}

void W3DInstancer::classify_packs()
{
	Packer.Classify(JobSystem::client(), [this](size_t segment, size_t item) -> std::uint8_t {
		const PackDraw &pack = Packs[segment];
		const DrawItem &d = *pack.Draw;
		const size_t bone = (size_t)d.Sub->BoneIndex;
		if (!pack.Members)
		{
			const int id = d.Order[item];
			const Instance &inst = Instances[(size_t)id];
			return pack_mask(d, id, inst, pose_source(inst).Pose.PivotFade[bone] * inst.Opacity);
		}
		const int id = pack.Owner->InstanceIds[item];
		Instance &inst = Instances[(size_t)id];
		const Instance &src = pose_source(inst); // lane PERF-HD: a shared member is drawn with its group's pose
		if (pack.NoteOffsets)
		{
			inst.DrawnOffset = src.PaletteOffset;
		}
		// Cache every consumed pose before membership filters, including queried culled/hidden/zero-fade instances.
		const std::uint8_t visible = src.Pose.IsVisible[bone];
		const float pivotFade = src.Pose.PivotFade[bone];
		inst.DrawPoseState[(size_t)(&d - pack.Owner->Draws.data())] = std::make_pair(visible, pivotFade);
		if ((!inst.HiddenSubs.empty() && inst.HiddenSubs[(size_t)d.SubIndex]) || !visible || pivotFade * inst.Opacity <= 0.0f)
		{
			return 0;
		}
		return pack_mask(d, id, inst, pivotFade * inst.Opacity);
	});
}

void W3DInstancer::set_drawn(const Ref<MultiMesh> &mm, int &drawn, int count)
{
	if (drawn != count)
	{
		mm->set_visible_instance_count(count);
		drawn = count;
	}
}

void W3DInstancer::write_packs()
{
	const bool culling = DrawCulling && InViewValid;
	for (size_t s = 0; s < Packs.size(); ++s)
	{
		PackDraw &pack = Packs[s];
		if (!pack.Color && !pack.Shadow)
		{
			continue; // dropped
		}
		DrawItem &d = *pack.Draw;
		if (pack.Members)
		{
			d.Order.resize(Packer.Count(s, PACK_MEMBER));
		}
		d.Packed.resize(d.Order.size());
		if (pack.Color)
		{
			for (int level = 0; level < W3D_MODEL_LEVELS; ++level)
			{
				if (Packer.Count(s, level) > 0)
				{
					pack.Out[level] = (level == 0 ? d.Buffer : level_batch(d, level).Buffer).ptrw();
				}
			}
		}
		if (pack.Shadow && Packer.Count(s, PACK_SHADOW) > 0)
		{
			// Share the actual surface shaders: skinning, vegetation sway and alpha cutouts must match the visible mesh.
			// Separate batches are necessary because casting is a GeometryInstance property, while eligibility is per drawable.
			if (d.ShadowMM.is_null())
			{
				d.ShadowMM.instantiate();
				d.ShadowMM->set_transform_format(MultiMesh::TRANSFORM_3D);
				d.ShadowMM->set_use_custom_data(true);
				d.ShadowMM->set_mesh(d.ShadowMesh ? d.ShadowMesh->Mesh : d.Mesh->Mesh);
				MultiMeshInstance3D *shadow = memnew(MultiMeshInstance3D);
				shadow->set_name(String(d.Node->get_name()) + "_shadow");
				shadow->set_multimesh(d.ShadowMM);
				shadow->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_SHADOWS_ONLY);
				add_child(shadow);
			}
			if (d.ShadowMM->get_instance_count() != d.Allocated)
			{
				d.ShadowMM->set_instance_count(d.Allocated);
				d.ShadowBuffer.resize((int64_t)d.Allocated * 16);
				d.DrawnShadow = -1;
			}
			pack.ShadowOut = d.ShadowBuffer.ptrw();
		}
	}
	PackBoxes.assign(culling ? Packer.Part_Count() : 0, PackBounds());
	Packer.Write(JobSystem::client(), [&](size_t part, size_t segment, size_t item, std::uint8_t mask, const size_t *position) {
		if (!mask)
		{
			return;
		}
		const PackDraw &pack = Packs[segment];
		DrawItem &d = *pack.Draw;
		const int id = pack.Members ? pack.Owner->InstanceIds[item] : d.Order[item];
		if (pack.Members)
		{
			d.Order[position[PACK_MEMBER]] = id;
		}
		d.Packed[position[PACK_MEMBER]] = mask;
		const Instance &inst = Instances[(size_t)id];
		float *shadow = pack.ShadowOut && (mask >> PACK_SHADOW & 1u) ? pack.ShadowOut + position[PACK_SHADOW] * 16 : nullptr;
		float *color = nullptr;
		int level = 0;
		for (int k = 0; k < W3D_MODEL_LEVELS; ++k)
		{
			if ((mask >> k & 1u) && pack.Out[k])
			{
				level = k;
				color = pack.Out[k] + position[k] * 16;
			}
		}
		if (!color && !shadow)
		{
			return;
		}
		pack_instance(d, inst, color ? color : shadow);
		if (color && shadow)
		{
			std::memcpy(shadow, color, sizeof(float) * 16);
		}
		if (culling)
		{
			// the drawn instances' spheres in the instancer's space (the draw item nodes sit at its origin)
			const Vector3 sc = inst.Xf.basis.get_scale_abs();
			const float r = pack.Owner->CullRadius * std::max(sc.x, std::max(sc.y, sc.z));
			const Vector3 &c = inst.Xf.origin;
			if (color) PackBoxes[part].Level[level].Add(c.x, c.y, c.z, r);
			if (shadow) PackBoxes[part].Shadow.Add(c.x, c.y, c.z, r);
		}
	});
	// a box for an empty list too: a large one would make Godot walk the slots again
	const auto box = [](const W3DBoundsUnion &b) {
		return b.Empty() ? AABB(Vector3(), Vector3(1, 1, 1))
						 : AABB(Vector3(b.Min[0], b.Min[1], b.Min[2]), Vector3(b.Max[0] - b.Min[0], b.Max[1] - b.Min[1], b.Max[2] - b.Min[2]));
	};
	size_t part = 0;
	for (size_t s = 0; s < Packs.size(); ++s)
	{
		PackBounds bounds;
		for (; part < Packer.Part_Count() && Packer.Part_Segment(part) == s; ++part)
		{
			if (!culling) continue;
			for (int level = 0; level < W3D_MODEL_LEVELS; ++level) bounds.Level[level].Join(PackBoxes[part].Level[level]);
			bounds.Shadow.Join(PackBoxes[part].Shadow);
		}
		const PackDraw &pack = Packs[s];
		DrawItem &d = *pack.Draw;
		if (pack.Color)
		{
			show_fading(d, pack.Owner->CullRadius);
			d.Drawn = d.Fading;
			for (int level = 0; level < W3D_MODEL_LEVELS; ++level)
			{
				if (level > 0 && !d.Lighter[level - 1].Node) continue; // no instance was ever drawn with it
				const int count = (int)Packer.Count(s, level);
				const Ref<MultiMesh> &mm = level == 0 ? d.MM : d.Lighter[level - 1].MM;
				if (count > 0)
				{
					mm->set_buffer(level == 0 ? d.Buffer : d.Lighter[level - 1].Buffer);
				}
				set_drawn(mm, d.DrawnSolid[level], count);
				if (culling)
				{
					mm->set_custom_aabb(box(bounds.Level[level]));
				}
				d.Drawn += count;
			}
			d.PackedEpoch = culling ? InViewEpoch : 0;
		}
		if (pack.Shadow)
		{
			if (d.ShadowMM.is_valid())
			{
				const int count = (int)Packer.Count(s, PACK_SHADOW);
				if (count > 0)
				{
					d.ShadowMM->set_buffer(d.ShadowBuffer);
					++ShadowBufferWrites;
				}
				set_drawn(d.ShadowMM, d.DrawnShadow, count);
				if (culling)
				{
					d.ShadowMM->set_custom_aabb(box(bounds.Shadow));
				}
			}
			d.ShadowBoxValid = culling;
			d.ShadowCulled = culling && CullLight.Valid;
		}
	}
}

// Every fading instance in view gets a copy of its own, with its own bounds, so that Godot can order it against other transparent objects, including
// other models.
void W3DInstancer::show_fading(DrawItem &d, float radius)
{
	int fading = 0;
	for (size_t k = 0; k < d.Order.size(); ++k)
	{
		if (!(d.Packed[k] >> PACK_FADE & 1u))
		{
			continue;
		}
		if (fading == (int)d.FadeNodes.size())
		{
			ensure_fade_mesh(*d.Mesh);
			Ref<MultiMesh> mm;
			mm.instantiate();
			mm->set_transform_format(MultiMesh::TRANSFORM_3D);
			mm->set_use_custom_data(true);
			mm->set_mesh(d.Mesh->FadeMesh);
			mm->set_instance_count(1);
			auto *node = memnew(MultiMeshInstance3D);
			node->set_multimesh(mm);
			node->set_layer_mask(d.Node->get_layer_mask());
			node->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
			node->set_sorting_use_aabb_center(true);
			add_child(node);
			d.FadeNodes.push_back(node);
		}
		auto *node = d.FadeNodes[(size_t)fading++];
		const Ref<MultiMesh> mm = node->get_multimesh();
		const Instance &inst = Instances[(size_t)d.Order[k]];
		PackedFloat32Array data;
		data.resize(16);
		pack_instance(d, inst, data.ptrw());
		const Vector3 sc = inst.Xf.basis.get_scale_abs();
		const real_t r = radius * std::max(sc.x, std::max(sc.y, sc.z));
		mm->set_custom_aabb(AABB(inst.Xf.origin - Vector3(r, r, r), Vector3(2 * r, 2 * r, 2 * r)));
		mm->set_buffer(data);
		node->show();
	}
	for (int j = fading; j < d.Fading; ++j) d.FadeNodes[(size_t)j]->hide();
	BlendedFadeInstances += fading - d.Fading;
	d.Fading = fading;
}

void W3DInstancer::cull_draws()
{
	if (!DrawCulling || !Materials || !is_inside_tree())
	{
		return;
	}
	const auto t0 = std::chrono::steady_clock::now();
	std::vector<Plane> planes;
	Transform3D nodeXf;
	if (!cull_frustum(planes, nodeXf))
	{
		return; // no camera: the lists stay as written
	}
	// the window's or the render scale's new size changes the versions, not the planes
	bool same = InViewValid && nodeXf == CullNodeXf && planes.size() == CullPlanes.size() && (LevelModels.empty() || level_camera() == CullCamera) &&
		shadow_light() == CullLight;
	for (size_t k = 0; same && k < planes.size(); ++k)
	{
		same = planes[k] == CullPlanes[k];
	}
	if (!same)
	{
		compute_in_view(planes, nodeXf); // the cameras moved: every list is checked against them
	}
	// a list packed with this InView is current; the others (packed before the cameras moved, or before update_now marked the views of moved
	// instances) are checked and packed again where their drawn set changed
	Packs.clear();
	Packer.Clear();
	for (std::unique_ptr<Model> &mp : Models)
	{
		for (DrawItem &d : mp->Draws)
		{
			if (d.PackedEpoch != InViewEpoch)
			{
				add_pack(*mp, d, false, false, false);
			}
		}
	}
	bool any = false;
	if (!Packs.empty())
	{
		classify_packs();
		for (size_t s = 0; s < Packs.size(); ++s)
		{
			PackDraw &pack = Packs[s];
			DrawItem &d = *pack.Draw;
			const std::uint8_t *mask = Packer.Mask(s);
			unsigned changed = 0;
			for (size_t k = 0; k < d.Order.size(); ++k)
			{
				changed |= (unsigned)(mask[k] ^ d.Packed[k]);
			}
			pack.Shadow = (changed >> PACK_SHADOW & 1u) || (d.ShadowMM.is_valid() && !d.ShadowBoxValid);
			pack.Color = (changed & ~(1u << PACK_SHADOW)) != 0;
			d.PackedEpoch = InViewEpoch;
			if (!pack.Color && !pack.Shadow)
			{
				Packer.Drop(s);
			}
			any = any || pack.Color || pack.Shadow;
		}
		if (any)
		{
			write_packs();
		}
	}
	int culled = 0;
	int visible = 0;
	for (const std::unique_ptr<Model> &mp : Models)
	{
		for (const DrawItem &d : mp->Draws)
		{
			culled += (int)d.Order.size() - d.Drawn;
			visible += d.Drawn;
		}
	}
	DrawCulled = culled;
	VisibleInstances = visible; // lane GPUPERF-2 review: this compaction changes what is drawn, so the reported count follows it
	send_mappers(); // of what came into view with this camera
	CullMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

void W3DInstancer::update_mappers()
{
	const auto t0 = std::chrono::steady_clock::now();
	const std::uint32_t syncMs = (std::uint32_t)(GlobalTime * 1000.0);
	if (syncMs == MapperSyncMs && MapperCount == Mappers.size())
	{
		MapperMs = msSince(t0); // SMOOTH-1: the clock did not move (paused, or two frames within a millisecond): the matrices are those already set
		return;
	}
	MapperSyncMs = syncMs;
	MapperCount = Mappers.size();
	MapperMatrices.resize(Mappers.size());
	MapperDue.assign(Mappers.size(), 1);
	for (size_t i = 0; i < Mappers.size(); ++i)
	{
		Mappers[i].Mapper->Calculate_Texture_Matrix(MapperMatrices[i], syncMs);
	}
	send_mappers();
	MapperMs = msSince(t0);
}

void W3DInstancer::send_mapper(size_t index)
{
	if (!MapperDue[index])
	{
		return;
	}
	MapperDue[index] = 0;
	const W3DMapperBinding &b = Mappers[index];
	const W3DTexMatrix &m = MapperMatrices[index];
	// SMOOTH-1: the uniform names as StringNames made once per stage (building two Strings per mapper per frame showed in the frame time)
	const size_t stage = (size_t)std::max(0, b.Stage);
	while (MapperNames.size() <= stage)
	{
		const String ss = String::num_int64((int64_t)MapperNames.size());
		MapperNames.push_back({ StringName(String("w3d_m") + ss + "r0"), StringName(String("w3d_m") + ss + "r1") });
	}
	b.Material->set_shader_parameter(MapperNames[stage].first, Vector4(m.M[0][0], m.M[0][1], m.M[0][2], m.M[0][3]));
	b.Material->set_shader_parameter(MapperNames[stage].second, Vector4(m.M[1][0], m.M[1][1], m.M[1][2], m.M[1][3]));
	if (b.FadeMaterial.is_valid())
	{
		b.FadeMaterial->set_shader_parameter(MapperNames[stage].first, Vector4(m.M[0][0], m.M[0][1], m.M[0][2], m.M[0][3]));
		b.FadeMaterial->set_shader_parameter(MapperNames[stage].second, Vector4(m.M[1][0], m.M[1][1], m.M[1][2], m.M[1][3]));
	}
}

void W3DInstancer::send_mappers()
{
	const size_t known = MapperDue.size(); // a mesh made since the last clock has its first matrices from its making
	if (known == 0)
	{
		return;
	}
	const auto send = [&](const std::shared_ptr<MeshGpu> &mesh) {
		if (mesh)
		{
			for (size_t i = mesh->MapperBegin; i < std::min(known, mesh->MapperBegin + mesh->Mappers.size()); ++i)
			{
				send_mapper(i);
			}
		}
	};
	for (const std::unique_ptr<Model> &mp : Models)
	{
		for (const DrawItem &d : mp->Draws)
		{
			if (d.Drawn <= 0 && (d.ShadowMM.is_null() || d.DrawnShadow == 0))
			{
				continue;
			}
			send(d.Mesh);
			send(d.ShadowMesh);
			for (const LevelBatch &lighter : d.Lighter)
			{
				send(lighter.Mesh);
			}
		}
	}
}

Array W3DInstancer::get_mapper_state() const
{
	Array out;
	for (const W3DMapperBinding &b : Mappers)
	{
		Dictionary d;
		const String ss = String::num_int64(b.Stage);
		d["source"] = toGodot(b.Source);
		d["stage"] = b.Stage;
		d["r0"] = b.Material->get_shader_parameter(String("w3d_m") + ss + "r0");
		d["r1"] = b.Material->get_shader_parameter(String("w3d_m") + ss + "r1");
		out.push_back(d);
	}
	return out;
}

bool W3DInstancer::set_extra_pose_frustum(const TypedArray<Plane> &planes)
{
	if (planes.size() != 0 && planes.size() != 6)
	{
		return false;
	}
	ExtraPoseFrustum.clear();
	for (int i = 0; i < planes.size(); ++i)
	{
		ExtraPoseFrustum.push_back(planes[i]);
	}
	return true;
}

void W3DInstancer::update_now()
{
	if (!Assets) return;
	if (LayoutDirty) rebuild_layout();
	for (int id : RetiredIds)
	{
		Instance &inst = Instances[(size_t)id];
		inst.Pose = HTreePose();
		decltype(inst.DrawPoseState)().swap(inst.DrawPoseState);
	}
	RetiredIds.clear();
	assign_tint_slots();
	if (SeenMappingEpoch != ShadowMappingEpoch)
	{
		// lane MAPCAST-1: retail's shadow mapping changed: every model packs its shadow batch again (kind-2 casters join or leave it)
		SeenMappingEpoch = ShadowMappingEpoch;
		for (const std::unique_ptr<Model> &model : Models)
		{
			if (model)
			{
				model->BuffersDirty.store(true, std::memory_order_relaxed);
			}
		}
	}

	update_mappers();

	// lane SMOOTH-1: only the instances whose pose inputs changed are evaluated (a new pose request, a new clip, or the clock for clip-driven
	// instances); before, every instance was evaluated and every palette texel uploaded each render frame
	auto t0 = std::chrono::steady_clock::now();
	std::atomic<int> poseErrors(0);
	std::string firstError;
	std::mutex errorMutex;
	const bool timeMoved = GlobalTime != PosedTime;
	PosedTime = GlobalTime;
	// lane PERF-3 pose culling, lane GPUPERF-2 draw culling: the viewport camera's world-space frustum (and the PiP camera's)
	std::vector<Plane> planes;
	Transform3D nodeXf;
	const bool camera = (PoseCulling || DrawCulling) && cull_frustum(planes, nodeXf);
	const bool cullPoses = PoseCulling && camera;
	const bool cullDraws = DrawCulling && camera;
	// #622: if RD palette texture creation failed on an earlier render-thread pass, drop RD now before deciding
	// whether to dispatch GPU poses for this frame.
	if (PaletteOnRd && PaletteQueue && PaletteQueue->create_failed.load(std::memory_order_acquire))
	{
		release_palette_rd();
		PaletteRD.unref();
		if (PaletteImage.is_valid())
		{
			PaletteTexture = ImageTexture::create_from_image(imageForRenderThread(PaletteImage));
		}
		LayoutDirty = true;
		rebuild_layout();
	}
	// #622: check if the render-thread GPU compute path failed on an earlier dispatch and recover cleanly onto CPU.
	if (PaletteOnRd && PaletteQueue && PaletteQueue->gpu_pose_failed.load(std::memory_order_acquire))
	{
		if (!GpuPoseFailed)
		{
			GpuPoseFailed = true;
			std::string err;
			{
				std::lock_guard<std::mutex> lock(PaletteQueue->gpu_err_mu);
				err = PaletteQueue->gpu_pose_error;
			}
			warn("GPU skeletal pose evaluation disabled (falling back to CPU): " + (err.empty() ? std::string("unknown render-thread error") : err));
			for (Instance &inst : Instances)
			{
				if (!inst.Removed && inst.GpuPosed)
				{
					inst.PoseStale = true;
					inst.GpuPosed = false;
					inst.CpuPoseValid = false;
					inst.HasLastGpuJob = false;
					inst.LastGpuAnim0 = nullptr;
					inst.LastGpuAnim1 = nullptr;
					inst.LastGpuVisClip0 = nullptr;
					inst.LastGpuVisClip1 = nullptr;
					inst.LastGpuVisPct = -1.0f;
				}
			}
		}
	}

	// One pass over the live instances decides what each needs: whether its pose is evaluated now, left pending or current, and (draw culling) which
	// cameras see it or its shadow. It writes only the instance's own state; the lists are made from its codes, in order, afterwards.
	enum : std::uint8_t
	{
		POSE_CURRENT = 0,
		POSE_PENDING = 1, // outside the frustum: posed by the first update that sees it (with the inputs of that frame)
		POSE_NEEDED = 2,
		POSE_SHARABLE = 3
	};
	const std::vector<int> &live = live_instances();
	const bool share = PoseSharing && PoseCulling;
	ViewPass pass;
	if (camera)
	{
		begin_view_pass(pass, planes, nodeXf);
	}
	if (cullDraws)
	{
		InView.assign(Instances.size(), 0);
		ShadowView.assign(Instances.size(), 0);
	}
	else
	{
		InViewValid = false;
	}
	CodeScratch.assign(live.size(), POSE_CURRENT);
	LiveShareScratch.resize(live.size());
	JobSystem::client().parallelFor(live.size(), kInstanceGrain, [&](size_t, size_t begin, size_t end) {
		for (size_t k = begin; k < end; ++k)
		{
			const size_t id = (size_t)live[k];
			Instance &inst = Instances[id];
			const bool stale = inst.PoseStale || (timeMoved && inst.Anim != nullptr && !inst.Explicit) || inst.ShareLeader >= 0;
			const bool caster = casts_shadow(inst) && ShadowMapsEnabled;
			bool wanted = true;
			if (cullDraws || (cullPoses && stale))
			{
				const ViewSphere sphere = view_sphere(pass, inst);
				const std::uint8_t view = view_level(pass, inst, sphere);
				if (cullDraws)
				{
					InView[id] = view;
					ShadowView[id] = view || shadow_reaches(pass, sphere, 0.0f) ? 1 : 0;
				}
				if (cullPoses && stale && !view)
				{
					// an off-screen caster still throws an on-screen shadow
					if (!caster)
					{
						wanted = false;
					}
					else if (pass.Light.Valid)
					{
						wanted = shadow_reaches(pass, sphere, kShadowPoseSlack);
					}
					else if (ShadowPoseMargin >= 0.0f)
					{
						ViewSphere wide = sphere;
						wide.Radius += ShadowPoseMargin;
						wanted = view_level(pass, inst, wide) != 0;
					}
				}
			}
			if (!stale)
			{
				continue;
			}
			const int before = inst.ShareLeader;
			inst.ShareLeader = -1; // lane PERF-HD: off screen it is drawn with its own (pending) block again; a group is made anew each update
			if (!wanted)
			{
				inst.PoseStale = true;
				if (before >= 0)
				{
					Models[(size_t)inst.Model]->BuffersDirty.store(true, std::memory_order_relaxed);
				}
				CodeScratch[k] = POSE_PENDING;
				continue;
			}
			if (before >= 0)
			{
				inst.PoseStale = true; // it was drawn with another's pose: its own is still pending
			}
			CodeScratch[k] = POSE_NEEDED;
			if (share && inst.ShareDelta >= 0.0f && inst.Explicit && inst.Anim != nullptr && inst.Anim1 == nullptr && inst.BoneSpins.empty() && inst.PaletteSize > 0)
			{
				CodeScratch[k] = POSE_SHARABLE;
				ShareKey &key = LiveShareScratch[k];
				key.Model = inst.Model;
				key.Anim = inst.Anim;
				key.Frame0 = inst.Frame0;
				key.ShareDelta = inst.ShareDelta;
				key.Id = id;
			}
		}
	});
	if (cullDraws)
	{
		note_view_pass(planes, nodeXf, pass);
	}
	PoseCulled = 0;
	StaleScratch.clear();
	ShareScratch.clear();
	for (size_t k = 0; k < live.size(); ++k)
	{
		if (CodeScratch[k] == POSE_PENDING)
		{
			++PoseCulled;
		}
		else if (CodeScratch[k] != POSE_CURRENT)
		{
			StaleScratch.push_back((size_t)live[k]);
			if (CodeScratch[k] == POSE_SHARABLE) ShareScratch.push_back(LiveShareScratch[k]);
		}
	}
	// lane PERF-HD: retail's horde pose sharing (W3DHordeModelDrawManager::ProcessGroup, PartOfSameGroup: the same model, clip and mode, frames within the
	// draw's MaxAnimFrameDelta of the group's first). The candidates are sorted by (model, clip, frame), so a group is a run whose frames stay within the delta
	// of its first; its first is posed and written, the others are drawn with that block and keep their own pose pending (the bone queries evaluate it).
	// INFERENCE: retail groups the handles in its own list order; sorting by frame makes the groups as large as the delta allows
	if (ShareScratch.size() > 1)
	{
		std::sort(ShareScratch.begin(), ShareScratch.end(), [](const ShareKey &x, const ShareKey &y) {
			if (x.Model != y.Model) return x.Model < y.Model;
			if (x.Anim != y.Anim) return std::less<const HAnimClass *>()(x.Anim, y.Anim);
			if (x.Frame0 != y.Frame0) return x.Frame0 < y.Frame0;
			return x.Id < y.Id;
		});
		for (size_t g = 0; g < ShareScratch.size();)
		{
			const ShareKey &first = ShareScratch[g];
			size_t e = g + 1;
			while (e < ShareScratch.size())
			{
				const ShareKey &x = ShareScratch[e];
				if (x.Model != first.Model || x.Anim != first.Anim || x.Frame0 - first.Frame0 > std::min(first.ShareDelta, x.ShareDelta))
				{
					break;
				}
				Instances[x.Id].ShareLeader = (int)first.Id;
				++e;
			}
			g = e;
		}
	}
	// the members leave the evaluation list; an instance whose records point at another block than they were written with rewrites its model's records.
	// The GPU jobs of the others are prepared in the same pass; a hierarchy or clip that is not baked yet waits for the loop below, which may bake it
	enum : std::uint8_t
	{
		STALE_MEMBER = 0,
		STALE_GPU,
		STALE_CPU,
		STALE_UNBAKED
	};
	const bool useGpuPose = GpuSkinning && PaletteOnRd && PaletteQueue != nullptr && !GpuPoseFailed;
	CodeScratch.assign(StaleScratch.size(), STALE_CPU);
	JobScratch.resize(useGpuPose ? StaleScratch.size() : 0);
	JobSystem::client().parallelFor(StaleScratch.size(), kInstanceGrain, [&](size_t, size_t begin, size_t end) {
		for (size_t k = begin; k < end; ++k)
		{
			Instance &inst = Instances[StaleScratch[k]];
			Model &m = *Models[(size_t)inst.Model];
			if (pose_source(inst).PaletteOffset != inst.DrawnOffset)
			{
				m.BuffersDirty.store(true, std::memory_order_relaxed);
			}
			if (inst.ShareLeader >= 0)
			{
				CodeScratch[k] = STALE_MEMBER;
			}
			else if (useGpuPose)
			{
				bool unbaked = false;
				if (try_prepare_gpu_pose(inst, m, JobScratch[k], &unbaked)) CodeScratch[k] = STALE_GPU;
				else if (unbaked) CodeScratch[k] = STALE_UNBAKED;
			}
		}
	});
	++GpuUpdateEpoch;
	MemberScratch.clear();
	CpuStaleScratch.clear();
	GpuStaleScratch.clear();
	GpuJobsScratch.clear();
	for (size_t k = 0; k < StaleScratch.size(); ++k)
	{
		const size_t id = StaleScratch[k];
		Instance &inst = Instances[id];
		if (CodeScratch[k] == STALE_MEMBER)
		{
			MemberScratch.push_back(id);
		}
		else if (CodeScratch[k] == STALE_GPU || (CodeScratch[k] == STALE_UNBAKED && try_prepare_gpu_pose(inst, *Models[(size_t)inst.Model], JobScratch[k])))
		{
			inst.GpuDispatchedEpoch = GpuUpdateEpoch;
			GpuStaleScratch.push_back(id);
			GpuJobsScratch.push_back(JobScratch[k]);
		}
		else
		{
			CpuStaleScratch.push_back(id);
		}
	}
	PoseShared = (int)MemberScratch.size();
	PaletteWrite = CpuStaleScratch.empty() || PaletteImage.is_null() ? nullptr : reinterpret_cast<float *>(PaletteImage->ptrw()); // the image's buffer (not shared: no copy)
	run_parallel(CpuStaleScratch.size(), [&](size_t begin, size_t end) {
		for (size_t k = begin; k < end; ++k)
		{
			Instance &inst = Instances[CpuStaleScratch[k]];
			try
			{
				evaluate_pose(inst);
			}
			catch (const std::exception &e)
			{
				if (poseErrors.fetch_add(1) == 0)
				{
					std::lock_guard<std::mutex> lock(errorMutex);
					firstError = e.what();
				}
			}
			write_palette(inst);
			inst.GpuPosed = false;
			inst.CpuPoseValid = true;
			inst.HasLastGpuJob = false;
			inst.LastGpuVisClip0 = nullptr;
			inst.PoseStale = false;
		}
	});
	for (size_t i : CpuStaleScratch)
	{
		note_palette_rows(Instances[i].PaletteOffset, Instances[i].PaletteSize);
	}
	// which draws have to be written again because a pivot's visibility or fade changed (lane PERF-HD: a member's are its group's)
	CodeScratch.assign(StaleScratch.size(), 0);
	JobSystem::client().parallelFor(StaleScratch.size(), kInstanceGrain, [&](size_t, size_t begin, size_t end) {
		for (size_t k = begin; k < end; ++k)
		{
			const Instance &inst = Instances[StaleScratch[k]];
			Model &m = *Models[(size_t)inst.Model];
			if (!m.PoseEvaluated.load(std::memory_order_relaxed))
			{
				m.PoseEvaluated.store(true, std::memory_order_relaxed);
			}
			if (m.BuffersDirty.load(std::memory_order_relaxed)) continue; // the full rewrite will consume and cache all poses, including queried culled ones
			const Instance &src = pose_source(inst);
			for (size_t j = 0; j < m.Draws.size() && !CodeScratch[k]; ++j)
			{
				const DrawItem &d = m.Draws[j];
				const size_t bone = (size_t)d.Sub->BoneIndex;
				CodeScratch[k] = !d.Mesh->HasSorted && inst.DrawPoseState[j] != std::make_pair(src.Pose.IsVisible[bone], src.Pose.PivotFade[bone]) ? 1 : 0;
			}
		}
	});
	for (const std::unique_ptr<Model> &mp : Models)
	{
		if (!mp->HasSorted || !mp->PoseEvaluated.load(std::memory_order_relaxed) || mp->BuffersDirty.load(std::memory_order_relaxed)) continue;
		for (DrawItem &d : mp->Draws)
		{
			d.PoseDirty = d.PoseDirty || d.Mesh->HasSorted;
		}
	}
	for (size_t k = 0; k < StaleScratch.size(); ++k)
	{
		if (!CodeScratch[k]) continue;
		const Instance &inst = Instances[StaleScratch[k]];
		const Instance &src = pose_source(inst);
		Model &m = *Models[(size_t)inst.Model];
		for (size_t j = 0; j < m.Draws.size(); ++j)
		{
			DrawItem &d = m.Draws[j];
			const size_t bone = (size_t)d.Sub->BoneIndex;
			d.PoseDirty = d.PoseDirty || (!d.Mesh->HasSorted && inst.DrawPoseState[j] != std::make_pair(src.Pose.IsVisible[bone], src.Pose.PivotFade[bone]));
		}
	}
	GpuPoseEvaluations = (int)GpuStaleScratch.size();
	PoseEvaluations = (int)(CpuStaleScratch.size() + GpuStaleScratch.size());
	if (PoseCulled > 0)
	{
		warn(W3D_Pose_Cull_Stop().Message); // S-1730 (once: warn keeps each message once)
	}
	if (poseErrors.load() > 0)
	{
		Errors.push_back("pose evaluation failed for " + std::to_string(poseErrors.load()) + " instance(s): " + firstError);
		UtilityFunctions::push_error("W3DInstancer: ", toGodot(Errors.back()));
	}
	PoseMs = msSince(t0);
	const int inexact = InexactPoseInstances.load(std::memory_order_relaxed);
	if (inexact > 0)
	{
		InexactPoseTotal = inexact;
		warn_stop(W3D_Pose_Order_Stop((size_t)inexact));
	}
	else
	{
		InexactPoseTotal = 0;
	}

	t0 = std::chrono::steady_clock::now();
	write_buffers();
	send_mappers(); // of what this update draws for the first time
	// Changed rows only. A static prop stays where it was uploaded; a prop that starts animating has been moved into the animated pool
	// so its row is inside this span. A missed row would keep the previous pose on the GPU.
	upload_palette();
	// Any CPU upload (full palette growth/fallback, or partial dirty rows + bridged gap rows) writes CPU PaletteImage bytes
	// over whole palette rows on the GPU. Re-dispatch any GPU-posed instance whose palette block overlaps an uploaded row
	// (and wasn't already dispatched this frame) so its GPU-computed matrices are restored immediately after Op::Upload.
	if (PaletteRowsUploaded > 0 && PaletteOnRd && PaletteQueue && !GpuPoseFailed)
	{
		CodeScratch.assign(live.size(), 0);
		JobSystem::client().parallelFor(live.size(), kInstanceGrain, [&](size_t, size_t begin, size_t end) {
			for (size_t k = begin; k < end; ++k)
			{
				const Instance &inst = Instances[(size_t)live[k]];
				if (!inst.GpuPosed || !inst.HasLastGpuJob || inst.ShareLeader >= 0 || inst.GpuDispatchedEpoch == GpuUpdateEpoch || inst.PaletteSize <= 0)
				{
					continue;
				}
				bool clobbered = PaletteUploadFull;
				if (!clobbered && PaletteUploadedMask.size() == (size_t)PaletteHeight)
				{
					const int r0 = std::max(0, inst.PaletteOffset / W3D_PALETTE_WIDTH);
					const int r1 = std::min(PaletteHeight - 1, (inst.PaletteOffset + inst.PaletteSize - 1) / W3D_PALETTE_WIDTH);
					for (int r = r0; r <= r1 && !clobbered; ++r)
					{
						clobbered = PaletteUploadedMask[(size_t)r] != 0u;
					}
				}
				CodeScratch[k] = clobbered ? 1 : 0;
			}
		});
		for (size_t k = 0; k < live.size(); ++k)
		{
			if (!CodeScratch[k]) continue;
			const Instance &inst = Instances[(size_t)live[k]];
			W3DGpuPoseJob restore = inst.LastGpuJob;
			restore.paletteOffset = (std::uint32_t)inst.PaletteOffset;
			GpuJobsScratch.push_back(restore);
		}
	}
	if (PaletteOnRd && PaletteQueue && !GpuPoseFailed && !GpuJobsScratch.empty())
	{
		sync_gpu_pose_bank();
		PaletteRdQueue::Op op;
		op.kind = PaletteRdQueue::Op::GpuPose;
		op.jobCount = (std::uint32_t)GpuJobsScratch.size();
		const int64_t bytes = (int64_t)(GpuJobsScratch.size() * sizeof(W3DGpuPoseJob));
		op.bytes = PaletteQueue->take(bytes);
		std::memcpy(op.bytes.ptrw(), GpuJobsScratch.data(), (size_t)bytes);
		PaletteQueue->enqueue(std::move(op), false);
	}
	UploadMs = msSince(t0);
	PoseDirty = false;
}

void W3DInstancer::_notification(int what)
{
	// lane RENDER-3 (S-831): this node's transparent shaders output gamma-space values; the camera that shows them composites the transparent pass in
	// gamma space (GodotGammaComposite.h)
	if (what == NOTIFICATION_PREDELETE)
	{
		release_palette_rd();
		RenderingServer *rs = RenderingServer::get_singleton();
		if (PreDrawConnected && rs)
		{
			const Callable c = callable_mp(this, &W3DInstancer::cull_draws);
			if (rs->is_connected("frame_pre_draw", c))
			{
				rs->disconnect("frame_pre_draw", c);
			}
			PreDrawConnected = false;
		}
	}
	if (what == NOTIFICATION_READY)
	{
		set_process_internal(true);
	}
	if (what == NOTIFICATION_READY || what == NOTIFICATION_INTERNAL_PROCESS)
	{
		GammaComposite::ensure(this);
	}
	if (what == NOTIFICATION_INTERNAL_PROCESS && !(AutoUpdate && PresentationUpdates) && SeenMappingEpoch != ShadowMappingEpoch && Assets)
	{
		update_now(); // lane MAPCAST-1: a static instancer (no automatic update) repacks its shadow batches once after a ShadowLOD change
	}
}

void W3DInstancer::_process(double delta)
{
	if (Playing) GlobalTime += delta * TimeScale;
	if (PresentationUpdates) update_now();
}

Vector3 W3DInstancer::get_bone_position(int64_t instance, int bone) const
{
	if (instance < 0 || instance >= (int64_t)Instances.size()) return Vector3();
	const Instance &inst = Instances[(size_t)instance];
	ensure_pose(instance);
	if (bone < 0 || bone >= inst.Pose.Num_Pivots()) return Vector3();
	::Vector3 t = inst.Pose.Transform[(size_t)bone].Get_Translation();
	return Vector3(t.X, t.Y, t.Z);
}

int W3DInstancer::get_bone_index_native(int64_t model, const std::string &name) const
{
	if (model < 0 || model >= (int64_t)Models.size() || !Models[(size_t)model]->Proto || !Models[(size_t)model]->Proto->Tree)
	{
		return -1;
	}
	// RW 0xB54D33 walks the bone names with _strcmpi (Get_Bone_Index would answer the root for a missing name)
	const HTreeClass &tree = *Models[(size_t)model]->Proto->Tree;
	for (int i = 0; i < tree.Num_Pivots(); ++i)
	{
		const std::string &pivot = tree.Get_Pivot(i).Name;
		if (pivot.size() == name.size() && std::equal(pivot.begin(), pivot.end(), name.begin(), [](char a, char b) { return std::tolower((unsigned char)a) == std::tolower((unsigned char)b); }))
		{
			return i;
		}
	}
	return -1;
}

bool W3DInstancer::get_bone_transform_native(int64_t instance, int bone, ::Matrix3D &out) const
{
	if (instance < 0 || instance >= (int64_t)Instances.size())
	{
		return false;
	}
	const Instance &inst = Instances[(size_t)instance];
	ensure_pose(instance);
	if (bone < 0 || bone >= inst.Pose.Num_Pivots())
	{
		return false;
	}
	out = inst.Pose.Transform[(size_t)bone];
	return true;
}

float W3DInstancer::get_instance_max_fade_native(int64_t instance) const
{
	if (instance < 0 || instance >= (int64_t)Instances.size() || Instances[(size_t)instance].Removed)
	{
		return 0.0f;
	}
	const Instance &inst = Instances[(size_t)instance];
	ensure_pose(instance);
	const HTreePose &pose = pose_source(inst).Pose; // lane PERF-HD: a shared member is drawn with its group's pose
	float best = 0.0f;
	// the membership filters of write_buffers: a hidden sub object and an invisible pivot are not drawn
	for (const DrawItem &d : Models[(size_t)inst.Model]->Draws)
	{
		const size_t bone = (size_t)d.Sub->BoneIndex;
		if (!inst.HiddenSubs.empty() && inst.HiddenSubs[(size_t)d.SubIndex]) continue;
		if (bone >= pose.IsVisible.size() || !pose.IsVisible[bone]) continue;
		best = std::max(best, pose.PivotFade[bone] * inst.Opacity);
	}
	return best;
}

void W3DInstancer::collect_emissive_lights(const Vector3 &camPos, float maxDist, std::vector<WorldEmissiveLight> &out) const
{
	if (!is_visible_in_tree())
	{
		return;
	}
	const float maxDistSq = maxDist * maxDist;
	const Transform3D nodeXf = get_global_transform();
	for (const Instance &inst : Instances)
	{
		if (inst.Removed || inst.Opacity <= 0.05f || inst.Model < 0 || (size_t)inst.Model >= Models.size())
		{
			continue;
		}
		const Model &m = *Models[(size_t)inst.Model];
		if (m.Draws.empty())
		{
			continue;
		}
		bool anyHints = false;
		for (const DrawItem &d : m.Draws)
		{
			if (d.Mesh && !d.Mesh->EmissiveHints.empty())
			{
				anyHints = true;
				break;
			}
		}
		if (!anyHints)
		{
			continue;
		}
		const Transform3D worldXf = nodeXf * inst.Xf;
		if (worldXf.origin.distance_squared_to(camPos) > maxDistSq)
		{
			continue;
		}
		const float scale = std::clamp(worldXf.basis.get_column(0).length(), 0.25f, 4.0f);
		for (const DrawItem &d : m.Draws)
		{
			if (!d.Mesh || d.Mesh->EmissiveHints.empty())
			{
				continue;
			}
			if (d.SubIndex >= 0 && (size_t)d.SubIndex < inst.HiddenSubs.size() && inst.HiddenSubs[(size_t)d.SubIndex])
			{
				continue;
			}
			for (const MeshGpu::EmissiveLightHint &h : d.Mesh->EmissiveHints)
			{
				WorldEmissiveLight wl;
				wl.worldPos = worldXf.xform(h.localPos);
				// Lift slightly off ground so low doorway / spire emitters illuminate surrounding flagstones cleanly.
				wl.worldPos.y += 10.0f * scale;
				wl.color = h.color;
				wl.radius = h.radius * scale;
				wl.energy = h.energy * inst.Opacity;
				wl.flicker = h.flicker;
				out.push_back(wl);
			}
		}
	}
}

Dictionary W3DInstancer::get_stats() const
{
	Dictionary s;
	s["instances"] = (int64_t)Instances.size();
	s["models"] = (int64_t)Models.size();
	s["mesh_conversion_hits"] = MeshConversionHits;
	s["house_source_hits"] = Materials ? Materials->House_Source_Hits() : 0;
	s["house_source_bytes"] = Materials ? Materials->House_Source_Bytes() : 0;
	int64_t draws = 0;
	for (const std::unique_ptr<Model> &m : Models) draws += (int64_t)m->Draws.size();
	s["draw_items"] = draws;
	s["palette_texels"] = PaletteTexels;
	s["palette_rows"] = PaletteHeight;
	s["palette_rows_uploaded"] = PaletteRowsUploaded;
	s["palette_upload_full"] = PaletteUploadFull;
	s["shaders"] = Materials ? (int64_t)Materials->Shader_Count() : 0;
	s["textures"] = Materials ? (int64_t)Materials->Texture_Count() : 0;
	s["pose_ms"] = PoseMs;
	s["upload_ms"] = UploadMs;
	s["pose_evaluations"] = PoseEvaluations; // SMOOTH-1: instances posed in the last update (only the changed ones)
	s["gpu_skinning"] = GpuSkinning;
	s["gpu_skinning_active"] = GpuSkinning && PaletteOnRd && !GpuPoseFailed;
	s["gpu_pose_evaluations"] = GpuPoseEvaluations;
	s["gpu_clips_baked"] = (int64_t)GpuBank.clipCount();
	s["gpu_hierarchies_baked"] = (int64_t)GpuBank.hierarchyCount();
	s["pose_shared"] = PoseShared;           // lane PERF-HD: instances drawn with their horde group's pose in the last update
	s["pose_culled"] = PoseCulled;           // lane PERF-3: instances whose pose the last update left pending (outside the frustum, set_pose_culling)
	s["buffer_writes"] = BufferWrites;       // SMOOTH-1: models whose MultiMesh buffers were rewritten in the last update
	s["mapper_ms"] = MapperMs;
	s["visible_draw_instances"] = VisibleInstances;
	s["worker_threads"] = Workers;
	s["errors"] = (int64_t)Errors.size();
	s["warnings"] = (int64_t)Warnings.size();
	s["inexact_pose_instances"] = InexactPoseTotal;     // S-028 in the last update
	s["dithered_fade_instances"] = 0; // retained for existing diagnostics
	s["blended_fade_instances"] = BlendedFadeInstances;
	s["sorted_draw_items"] = SortedDrawItems;
	s["interleaved_batch_pairs"] = InterleavedBatchPairs; // S-029 (second condition) in the last update
	s["draw_culling"] = DrawCulling;         // lane GPUPERF-2: set_draw_culling, the slots the last compaction left out of the draw lists, its time
	s["draw_culled"] = DrawCulled;
	s["draw_cull_ms"] = CullMs;
	s["palette_material_binds"] = PaletteMaterialBinds; // cumulative w3d_palette bindings: one per material and palette texture
	s["shadow_buffer_writes"] = ShadowBufferWrites; // cumulative ShadowMM->set_buffer uploads
	PackedInt32Array byLevel; // the instance slots drawn with the full model, M and L (modellevels.h)
	byLevel.resize(W3D_MODEL_LEVELS);
	for (const std::unique_ptr<Model> &m : Models)
	{
		for (const DrawItem &d : m->Draws)
		{
			byLevel[0] += d.MM->get_visible_instance_count();
			for (int level = 1; level < W3D_MODEL_LEVELS; ++level)
			{
				byLevel[level] += d.Lighter[level - 1].Node ? d.Lighter[level - 1].MM->get_visible_instance_count() : 0;
			}
		}
	}
	s["drawn_by_level"] = byLevel;
	return s;
}

void W3DInstancer::warm_shaders(const std::vector<ShaderWarmupModel> &models, ShaderWarmup &out)
{
	if (!Assets || !Materials)
	{
		return;
	}
	std::set<std::string> meshes, added; // done already: "mesh|texture swaps|form", "shader key|vertex layout"
	auto add = [&](const W3DShaderKey &key, const ShaderWarmup::Layout &layout, bool castsShadow) {
		if (!added.insert(key.Id() + "|" + std::to_string(layout.id())).second) return;
		Ref<ShaderMaterial> material;
		material.instantiate();
		material->set_shader(Materials->Get_Shader(key));
		out.add(material, layout, ShaderWarmup::MULTI_CUSTOM, castsShadow);
	};
	// Creating a new shader can block before the first draw. Leave time
	// for actual pipeline submissions even on a cold driver cache.
	const double start = timing::nowMs();
	size_t scanned = 0;
	for (const ShaderWarmupModel &model : models)
	{
		if (timing::elapsedMs(start) >= 1500.0)
		{
			UtilityFunctions::print("GAME shader discovery deferred ", (int64_t)(models.size() - scanned), " models to first use");
			break;
		}
		++scanned;
		std::vector<const RenderSubObject *> parts; // the model's, and the ones of its lighter versions
		if (const RenderObjPrototype *proto = Assets->Create_Render_Obj(model.name, nullptr))
		{
			for (const RenderSubObject &sub : proto->SubObjects) parts.push_back(&sub);
			for (const std::string &lighter : level_names(model.name))
			{
				const RenderObjPrototype *other = Assets->Create_Render_Obj(lighter, nullptr); // build_levels names the reason when it cannot be drawn
				for (std::size_t i = 0; other && i < other->SubObjects.size(); ++i) parts.push_back(&other->SubObjects[i]);
			}
		}
		const std::string form = "|" + Texture_Swap_Suffix(model.swaps) + "|" + (model.colored ? "c" : "") + (model.occluder ? "o" : "") + (model.placement ? "p" : "") + (model.selection ? "s" : "") + (model.floor ? "f" : "") + (model.buffPass ? "b" + std::to_string(model.buffPass) : "");
		Materials->Set_Texture_Swaps(model.swaps);
		Materials->Set_Buff_Pass(model.buffPass);
		Materials->Set_Floor(model.floor);
		for (const RenderSubObject *part : parts)
		{
			const RenderSubObject &sub = *part;
			if (sub.Type != RenderSubObject::SUB_MESH || !sub.Mesh || !meshes.insert(AsciiStringUtil::lowered(sub.Name) + form).second) continue;
			// Reuse loaded geometry without retaining speculative shader probes.
			MeshRenderData scratch;
			const auto cached = model.floor ? ConvertedMeshes.end() : ConvertedMeshes.find(sub.Mesh);
			if (cached == ConvertedMeshes.end())
			{
				if (!Build_Mesh_Render_Data(*sub.Mesh, scratch, nullptr)) continue;
				if (model.floor) Apply_Floor_Draw_Order(scratch);
			}
			const MeshRenderData &data = cached == ConvertedMeshes.end() ? scratch : *cached->second;
			for (const MeshDrawSurface &surf : data.Surfaces)
			{
				if (surf.Kind == MATERIAL_CLASSIC && surf.State.NeverDraws) continue;
				const int uv0 = surf.StageUVStream[0], uv1 = surf.StageUVStream[1];
				ShaderWarmup::Layout layout; // the arrays build_mesh gives the surface
				layout.normal = true;
				layout.uv = uv0 >= 0 || uv1 >= 0;
				layout.uv2 = uv1 >= 0 && uv0 >= 0 && uv1 != uv0;
				layout.color = surf.HasDCG;
				layout.tangent = !data.Tangent.empty() && data.Camera == MESH_CAMERA_NONE;
				layout.custom = !data.Skin ? 0 : (data.DualBone ? 3 : 1);
				const W3DShaderKey plain = Materials->Surface_Key(data, surf, *sub.Mesh, layout.uv2);
				const bool opaque = plain.Blend == W3D_GODOT_BLEND_OPAQUE;
				for (const bool baked : { false, true })
				{
					W3DShaderKey key = plain;
					if (baked && (!model.colored || !key.HouseColor)) continue;
					key.HouseColorBaked = baked;
					add(key, layout, opaque);
					if (model.selection && opaque)
					{
						W3DShaderKey selected = key;
						selected.SelectionDecals = true;
						add(selected, layout, true);
					}
					if (model.plain) continue;
					if (opaque)
					{
						W3DShaderKey fading = key;
						fading.OpaqueFade = true;
						fading.SelectionDecals = false;
						add(fading, layout, false);
					}
					if (model.placement)
					{
						W3DShaderKey ghost = key;
						ghost.AlphaOverride = true;
						add(ghost, layout, false);
					}
					if (opaque && key.DepthWrite && !key.DepthTestDisabled) // as ensure_occlusion_passes
					{
						W3DShaderKey pass = key;
						pass.OcclusionPass = model.occluder ? W3D_OCCLUSION_PASS_MARK : W3D_OCCLUSION_PASS_COLOR;
						add(pass, layout, false);
					}
				}
			}
		}
	}
	Materials->Set_Buff_Pass(0);
	Materials->Set_Texture_Swaps({});
	Materials->Set_Floor(false);
}

void W3DInstancer::warm_built_shaders(ShaderWarmup &out)
{
	if (!Materials)
	{
		return;
	}
	std::set<std::string> added; // "shader key|vertex layout"
	for (const auto &built : MeshCache)
	{
		if (!built.second)
		{
			continue; // a mesh that could not be built (build_mesh keeps the failure, the model reports it)
		}
		const MeshGpu &gpu = *built.second;
		for (size_t i = 0; i < gpu.Keys.size(); ++i)
		{
			const uint64_t format = (uint64_t)gpu.Mesh->surface_get_format((int32_t)i);
			ShaderWarmup::Layout layout;
			layout.normal = (format & Mesh::ARRAY_FORMAT_NORMAL) != 0;
			layout.tangent = (format & Mesh::ARRAY_FORMAT_TANGENT) != 0;
			layout.color = (format & Mesh::ARRAY_FORMAT_COLOR) != 0;
			layout.uv = (format & Mesh::ARRAY_FORMAT_TEX_UV) != 0;
			layout.uv2 = (format & Mesh::ARRAY_FORMAT_TEX_UV2) != 0;
			layout.custom = (format & Mesh::ARRAY_FORMAT_CUSTOM1) != 0 ? 3 : (format & Mesh::ARRAY_FORMAT_CUSTOM0) != 0 ? 1 : 0;
			const W3DShaderKey &key = gpu.Keys[i];
			if (!added.insert(key.Id() + "|" + std::to_string(layout.id())).second)
			{
				continue;
			}
			Ref<ShaderMaterial> material;
			material.instantiate();
			material->set_shader(Materials->Get_Shader(key));
			out.add(material, layout, ShaderWarmup::MULTI_CUSTOM, key.Blend == W3D_GODOT_BLEND_OPAQUE);
		}
	}
}

void W3DInstancer::set_enhanced_pbr(bool enabled)
{
	if (EnhancedPbrEnabled == enabled && (!Materials || Materials->Is_Enhanced_Pbr() == enabled))
	{
		return;
	}
	EnhancedPbrEnabled = enabled;
	if (!Materials)
	{
		return;
	}
	Materials->Set_Enhanced_Pbr(enabled);
	for (auto &kv : MeshCache)
	{
		if (!kv.second)
		{
			continue;
		}
		MeshGpu &gpu = *kv.second;
		const size_t n = std::min(gpu.Materials.size(), gpu.Keys.size());
		for (size_t i = 0; i < n; ++i)
		{
			W3DShaderKey &key = gpu.Keys[i];
			const bool eligible = (key.Blend == W3D_GODOT_BLEND_OPAQUE && !key.AlphaOverride && !key.OpaqueFade && !key.OcclusionPass);
			if (!eligible || key.EnhancedPbr == enabled)
			{
				continue;
			}
			key.EnhancedPbr = enabled;
			if (gpu.Materials[i].is_valid())
			{
				gpu.Materials[i]->set_shader(Materials->Get_Shader(key));
				Materials->Apply_Enhanced_Pbr_Maps(gpu.Materials[i], key, enabled);
			}
		}
	}
}

void W3DInstancer::set_object_shroud_texels(const Ref<Texture2D> &texels, const Vector4 &rect)
{
	// the texture is updated in place: the materials are visited only when it is another one or the map's rectangle changes
	if (texels == ObjectShroudTexels && rect == ObjectShroudRect)
	{
		return;
	}
	ObjectShroudTexels = texels;
	ObjectShroudRect = rect;
	for (const Ref<ShaderMaterial> &m : AllMaterials)
	{
		m->set_shader_parameter("w3d_shroud_tex", texels);
		m->set_shader_parameter("w3d_shroud_rect", rect);
	}
}

Dictionary W3DInstancer::probe_shaders(const Vector3 &origin)
{
	Dictionary result;
	result["ok"] = false;
	if (FsRef.is_null() || FsRef->archive_fs() == nullptr)
	{
		result["error"] = "setup first";
		return result;
	}
	ArchiveFileSystem &afs = *FsRef->archive_fs();
	FilenameList list;
	afs.getFileListInDirectory("", "", "*.w3d", list, true);

	struct Probe
	{
		W3DShaderKey Key;
		Ref<ShaderMaterial> Material;
		bool Dual = false;
	};
	std::map<std::string, Probe> distinct;
	W3DMaterialFactory factory(afs);
	size_t files = 0, meshes = 0, surfaces = 0, failures = 0;
	std::vector<std::uint8_t> bytes;
	for (const std::string &path : list)
	{
		std::string error;
		if (!afs.readFile(path, bytes, &error)) continue;
		W3DFileContents contents;
		if (!Load_W3D_File(bytes.data(), bytes.size(), contents, &error)) continue; // the 8 corrupt files
		++files;
		for (const MeshModelClass &mesh : contents.Meshes)
		{
			++meshes;
			MeshRenderData data;
			if (!Build_Mesh_Render_Data(mesh, data, &error))
			{
				++failures;
				continue;
			}
			for (const MeshDrawSurface &surf : data.Surfaces)
			{
				++surfaces;
				if (surf.Kind == MATERIAL_CLASSIC && surf.State.NeverDraws) continue;
				const int uv0 = surf.StageUVStream[0], uv1 = surf.StageUVStream[1];
				const bool hasUv2 = uv1 >= 0 && uv0 >= 0 && uv1 != uv0;
				// the key is decided without touching a texture; only the first surface of each permutation is kept
				W3DMaterialResult r = factory.Create(data, surf, mesh, hasUv2, false);
				const std::string id = r.Key.Id();
				if (distinct.find(id) == distinct.end())
				{
					Probe p;
					p.Key = r.Key;
					p.Material = r.Material;
					distinct[id] = p;
				}
			}
		}
	}

	// identity palette: one pivot, three texels
	Ref<Image> pimg = Image::create_empty(W3D_PALETTE_WIDTH, 1, false, Image::FORMAT_RGBAF);
	PackedByteArray pb;
	pb.resize((int64_t)W3D_PALETTE_WIDTH * 16);
	std::memset(pb.ptrw(), 0, (size_t)pb.size());
	float *pf = reinterpret_cast<float *>(pb.ptrw());
	pf[0] = 1; pf[5] = 1; pf[10] = 1; // rows (1,0,0,0) (0,1,0,0) (0,0,1,0)
	pimg->set_data(W3D_PALETTE_WIDTH, 1, false, Image::FORMAT_RGBAF, pb);
	Ref<ImageTexture> ptex = ImageTexture::create_from_image(pimg);

	int index = 0;
	for (auto &kv : distinct)
	{
		const W3DShaderKey &k = kv.second.Key;
		Array arrays;
		arrays.resize(Mesh::ARRAY_MAX);
		PackedVector3Array v, n;
		v.push_back(Vector3(0, 0, 0)); v.push_back(Vector3(10, 0, 0)); v.push_back(Vector3(0, 0, 10));
		for (int i = 0; i < 3; ++i) n.push_back(Vector3(0, 1, 0));
		arrays[Mesh::ARRAY_VERTEX] = v;
		arrays[Mesh::ARRAY_NORMAL] = n;
		PackedVector2Array uv;
		uv.push_back(Vector2(0, 0)); uv.push_back(Vector2(1, 0)); uv.push_back(Vector2(0, 1));
		arrays[Mesh::ARRAY_TEX_UV] = uv;
		if (k.Uv2) arrays[Mesh::ARRAY_TEX_UV2] = uv;
		if (k.HasDCG)
		{
			PackedColorArray c;
			for (int i = 0; i < 3; ++i) c.push_back(Color(1, 1, 1, 1));
			arrays[Mesh::ARRAY_COLOR] = c;
		}
		if (k.Tangents)
		{
			PackedFloat32Array t;
			for (int i = 0; i < 3; ++i) { t.push_back(1); t.push_back(0); t.push_back(0); t.push_back(1); }
			arrays[Mesh::ARRAY_TANGENT] = t;
		}
		uint64_t flags = 0;
		if (k.Skin)
		{
			PackedFloat32Array c0, c1, c2;
			for (int i = 0; i < 3; ++i)
			{
				c0.push_back(0); c0.push_back(0); c0.push_back(1); c0.push_back(0);
				c1.push_back(0); c1.push_back(0); c1.push_back(0); c1.push_back(0);
				c2.push_back(0); c2.push_back(0); c2.push_back(1); c2.push_back(0);
			}
			arrays[Mesh::ARRAY_CUSTOM0] = c0;
			flags |= (uint64_t)Mesh::ARRAY_CUSTOM_RGBA_FLOAT << Mesh::ARRAY_FORMAT_CUSTOM0_SHIFT;
			if (k.Dual)
			{
				arrays[Mesh::ARRAY_CUSTOM1] = c1;
				arrays[Mesh::ARRAY_CUSTOM2] = c2;
				flags |= (uint64_t)Mesh::ARRAY_CUSTOM_RGBA_FLOAT << Mesh::ARRAY_FORMAT_CUSTOM1_SHIFT;
				flags |= (uint64_t)Mesh::ARRAY_CUSTOM_RGBA_FLOAT << Mesh::ARRAY_FORMAT_CUSTOM2_SHIFT;
			}
		}
		PackedInt32Array idx;
		idx.push_back(0); idx.push_back(2); idx.push_back(1);
		arrays[Mesh::ARRAY_INDEX] = idx;
		Ref<ArrayMesh> am;
		am.instantiate();
		am->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays, Array(), Dictionary(), flags);
		am->surface_set_material(0, kv.second.Material);
		am->set_custom_aabb(AABB(Vector3(-50, -50, -50), Vector3(100, 100, 100)));
		kv.second.Material->set_shader_parameter("w3d_palette", ptex);

		Ref<MultiMesh> mm;
		mm.instantiate();
		mm->set_transform_format(MultiMesh::TRANSFORM_3D);
		mm->set_use_custom_data(true);
		mm->set_mesh(am);
		mm->set_instance_count(1);
		PackedFloat32Array buf;
		buf.resize(16);
		float *b = buf.ptrw();
		std::memset(b, 0, 64);
		b[0] = 1; b[5] = 1; b[10] = 1;
		b[3] = origin.x + (float)(index % 30) * 40.0f;
		b[7] = origin.y;
		b[11] = origin.z + (float)(index / 30) * 40.0f;
		b[12] = 0.0f; // palette offset
		b[13] = 1.0f; // opacity
		b[15] = 0.0f; // rigid bone
		mm->set_buffer(buf);
		MultiMeshInstance3D *node = memnew(MultiMeshInstance3D);
		node->set_name(toGodot("probe_" + kv.first));
		node->set_multimesh(mm);
		node->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		add_child(node);
		++index;
	}
	result["ok"] = true;
	result["files"] = (int64_t)files;
	result["meshes"] = (int64_t)meshes;
	result["surfaces"] = (int64_t)surfaces;
	result["permutations"] = (int64_t)distinct.size();
	result["build_failures"] = (int64_t)failures;
	return result;
}

PackedStringArray W3DInstancer::get_errors() const
{
	PackedStringArray a;
	for (const std::string &e : Errors) a.push_back(toGodot(e));
	if (Materials)
		for (const std::string &e : Materials->Texture_Errors()) a.push_back(toGodot(e));
	return a;
}

PackedStringArray W3DInstancer::get_warnings() const
{
	PackedStringArray out;
	for (const std::string &w : Warnings) out.push_back(toGodot(w));
	return out;
}

// lane PERF-HD: a stop whose message carries this frame's count is reported once per instancer (its first count); the counts stay in get_stats. Keyed by
// the message, every new count printed a line and was kept: about 13 lines a second in a big battle (S-028), each a print on the main thread
void W3DInstancer::warn_stop(const W3DStopHit &hit)
{
	if (WarnedMessages.insert("#stop " + hit.Id).second)
	{
		warn(hit.Message);
	}
}

void W3DInstancer::warn(const std::string &message)
{
	if (WarnedMessages.insert(message).second)
	{
		Warnings.push_back(message);
		UtilityFunctions::print("W3DInstancer: ", toGodot(message));
	}
}

void W3DInstancer::set_sort_camera(const Transform3D &transform)
{
	SortCamera = transform;
	SortCameraSet = true;
	note_pose_dirty();
}

PackedInt32Array W3DInstancer::get_draw_order(int64_t model, int64_t draw) const
{
	PackedInt32Array out;
	if (model < 0 || model >= (int64_t)Models.size()) return out;
	const Model &m = *Models[(size_t)model];
	if (draw < 0 || draw >= (int64_t)m.Draws.size()) return out;
	for (int id : m.Draws[(size_t)draw].Order) out.push_back(id);
	return out;
}

} // namespace godot
