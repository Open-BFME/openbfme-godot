// OpenBFME. GPL-3.0.

#include "GodotDevice/GodotRenderThread.h"

#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/typed_array.hpp>

namespace godot
{
namespace RenderThread
{
namespace
{
TypedArray<RID> validOnes(const std::vector<RID> &rids)
{
	TypedArray<RID> out;
	for (const RID &rid : rids)
	{
		if (rid.is_valid())
		{
			out.push_back(rid);
		}
	}
	return out;
}

void freeNow(const TypedArray<RID> &rids, const TypedArray<RID> &dependent)
{
	RenderingServer *rs = RenderingServer::get_singleton();
	RenderingDevice *rd = rs ? rs->get_rendering_device() : nullptr;
	if (!rd)
	{
		return;
	}
	for (int64_t i = 0; i < dependent.size(); ++i)
	{
		const RID rid = dependent[i];
		if (rd->framebuffer_is_valid(rid) || rd->render_pipeline_is_valid(rid) || rd->texture_is_valid(rid))
		{
			rd->free_rid(rid);
		}
	}
	for (int64_t i = 0; i < rids.size(); ++i)
	{
		rd->free_rid(rids[i]);
	}
}
} // namespace

void waitForDrawnFrames()
{
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs && !rs->is_on_render_thread()) // on it, nothing is being drawn beside this call, and the wait would never end
	{
		rs->force_sync();
	}
}

void freeRids(const std::vector<RID> &rids, const std::vector<RID> &dependent)
{
	RenderingServer *rs = RenderingServer::get_singleton();
	const TypedArray<RID> own = validOnes(rids), made = validOnes(dependent);
	if (rs && (!own.is_empty() || !made.is_empty()))
	{
		rs->call_on_render_thread(callable_mp_static(&freeNow).bind(own, made));
	}
}
} // namespace RenderThread
} // namespace godot
