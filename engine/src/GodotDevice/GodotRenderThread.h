// OpenBFME. GPL-3.0.
//
// NOT A PORT. With Godot's separate render thread a CompositorEffect is made and dropped on the main thread while its callback and its
// RenderingDevice objects belong to the render thread. An effect's destructor hands its objects over here.

#pragma once

#include <godot_cpp/variant/rid.hpp>

#include <vector>

namespace godot
{
namespace RenderThread
{
// Main thread, first in an effect's destructor: returns once no frame that could still call the effect is being drawn.
void waitForDrawnFrames();
// RenderingDevice objects freed on the render thread, in order. `dependent`, freed first: framebuffers, render pipelines and textures that may be gone
// already with what they were made from (skipped then).
void freeRids(const std::vector<RID> &rids, const std::vector<RID> &dependent = {});
} // namespace RenderThread
} // namespace godot
