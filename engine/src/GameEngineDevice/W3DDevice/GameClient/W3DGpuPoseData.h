// OpenBFME. GPL-3.0.
//
// Presentation-only GPU skeletal animation data bank, clip baker, GLSL compute shader source, and CPU reference
// evaluator for W3DInstancer (issue #622 / docs/UBER.md Phase U2).
// Strictly Godot-free so clip baking, eligibility gating, std430 packing, and pose parity with HTreeClass::Anim_Pose /
// Blend_Pose are unit-tested directly in openbfme_tests. Never mutates simulation state or consumes simulation RNG.

#pragma once

#include "Libraries/WWVegas/WW3D2/hanim.h"
#include "Libraries/WWVegas/WW3D2/htree.h"
#include "Libraries/WWVegas/WWMath/matrix3d.h"

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

// Maximum pivot count handled on the GPU compute fast path; deeper skeletons fall back to CPU evaluate_pose cleanly.
static constexpr std::uint32_t W3D_GPU_MAX_PIVOTS = 128u;
// Safety cap on baked clip frames (4096 * 128 * 32B = 16 MB worst-case single clip).
static constexpr std::uint32_t W3D_GPU_MAX_CLIP_FRAMES = 4096u;

static constexpr std::uint32_t W3D_GPU_CLIP_FLAG_RAW = 1u << 0;
static constexpr std::uint32_t W3D_GPU_CLIP_FLAG_MOTION_ARM = 1u << 1;
static constexpr std::uint32_t W3D_GPU_SAMPLE_FLAG_HAS_ROT = 1u << 0;
static constexpr std::uint32_t W3D_GPU_SAMPLE_FLAG_STREAM_NLERP = 1u << 1; // raw unnormalised stream key: always nlerp even at ratio == 0

// std430 SSBO element: rest-pose pivot of an HTreeClass (32 bytes).
struct W3DGpuPivotBase
{
	float tx = 0.0f;
	float ty = 0.0f;
	float tz = 0.0f;
	std::int32_t parentIdx = -1;
	float qx = 0.0f;
	float qy = 0.0f;
	float qz = 0.0f;
	float qw = 1.0f;
};
static_assert(sizeof(W3DGpuPivotBase) == 32, "W3DGpuPivotBase must match std430 layout");

// std430 SSBO element: baked local channel sample for one (frame, pivot) (32 bytes).
struct W3DGpuChannelSample
{
	float tx = 0.0f;
	float ty = 0.0f;
	float tz = 0.0f;
	std::uint32_t flags = 0u; // W3D_GPU_SAMPLE_FLAG_HAS_ROT
	float qx = 0.0f;
	float qy = 0.0f;
	float qz = 0.0f;
	float qw = 1.0f;
};
static_assert(sizeof(W3DGpuChannelSample) == 32, "W3DGpuChannelSample must match std430 layout");

// std430 SSBO element: clip header indexing into the baked channel sample buffer (16 bytes).
struct W3DGpuClipHeader
{
	std::uint32_t sampleOffset = 0u; // in W3DGpuChannelSample elements
	std::uint32_t numFrames = 0u;
	std::uint32_t numPivots = 0u;
	std::uint32_t flags = 0u; // W3D_GPU_CLIP_FLAG_RAW | W3D_GPU_CLIP_FLAG_MOTION_ARM
};
static_assert(sizeof(W3DGpuClipHeader) == 16, "W3DGpuClipHeader must match std430 layout");

// std430 SSBO element: one animated instance pose evaluation job dispatched to compute (48 bytes).
struct W3DGpuPoseJob
{
	std::uint32_t paletteOffset = 0u;   // first RGBA32F texel in w3d_palette
	std::uint32_t hierarchyOffset = 0u; // first W3DGpuPivotBase index
	std::uint32_t pivotCount = 0u;      // 1..W3D_GPU_MAX_PIVOTS
	std::uint32_t clip0Index = 0u;      // index into W3DGpuClipHeader buffer
	float frame0 = 0.0f;
	std::int32_t clip1Index = -1;       // -1 for single-clip Anim_Pose, >= 0 for Blend_Pose
	float frame1 = 0.0f;
	float blendPct = 0.0f;
	float scaleFactor = 1.0f;
	std::uint32_t pad[3] = { 0u, 0u, 0u };
};
static_assert(sizeof(W3DGpuPoseJob) == 48, "W3DGpuPoseJob must match std430 layout");

// std430 push constants for the pose compute dispatch (16 bytes).
struct W3DGpuPosePushConstants
{
	std::uint32_t jobCount = 0u;
	std::uint32_t paletteWidthMask = 1023u;
	std::uint32_t paletteWidthShift = 10u;
	std::uint32_t paletteHeight = 0u;
};
static_assert(sizeof(W3DGpuPosePushConstants) == 16, "W3DGpuPosePushConstants must match std430 push constants");

struct W3DGpuHierarchyEntry
{
	std::uint32_t offset = 0u;
	std::uint32_t pivotCount = 0u;
	bool eligible = false;
	std::string ineligibleReason;
};

struct W3DGpuClipEntry
{
	std::uint32_t clipIndex = 0u;
	std::uint32_t numFrames = 0u;
	std::uint32_t numPivots = 0u;
	std::uint32_t flags = 0u;
	bool eligible = false;
	bool inexactSingle = false; // matches HTreeClass::Anim_Pose (!ExactOperationOrder, e.g. HRawAnimClass)
	std::string ineligibleReason;
	// Constant per-pivot visibility and fade across every frame of the clip (sized to tree->Num_Pivots()).
	// Clips whose visibility or fade varies over time are marked eligible = false and fall back to CPU.
	std::vector<std::uint8_t> constVis;
	std::vector<float> constFade;
};

// Owns all baked hierarchy and clip arrays for one W3DInstancer. Append-only over the instancer's lifetime;
// version() advances whenever new hierarchy or clip data is appended and needs GPU SSBO synchronization.
class W3DGpuPoseBank
{
public:
	const W3DGpuHierarchyEntry &ensureHierarchy(const HTreeClass &tree);
	const W3DGpuClipEntry &ensureClip(const HTreeClass &tree, const HAnimClass &anim);
	// The entries as they are, null when not baked yet. They change nothing, so several threads may ask at once while nobody bakes;
	// an entry keeps its address.
	const W3DGpuHierarchyEntry *findHierarchy(const HTreeClass &tree) const;
	const W3DGpuClipEntry *findClip(const HTreeClass &tree, const HAnimClass &anim) const;

	// Returns true when frame is finite and inside [0, clip.numFrames - 1] (safe for baked integer-frame sampling).
	static bool frameInRange(const W3DGpuClipEntry &clip, float frame);

	const std::vector<W3DGpuPivotBase> &pivots() const { return m_pivots; }
	const std::vector<W3DGpuClipHeader> &clips() const { return m_clips; }
	const std::vector<W3DGpuChannelSample> &samples() const { return m_samples; }

	std::uint64_t version() const { return m_version; }
	std::size_t hierarchyCount() const { return m_bakedHierarchies; }
	std::size_t clipCount() const { return m_bakedClips; }

	void clear();

private:
	std::map<const HTreeClass *, W3DGpuHierarchyEntry> m_hierarchyMap;
	std::map<std::pair<const HTreeClass *, const HAnimClass *>, W3DGpuClipEntry> m_clipMap;

	std::vector<W3DGpuPivotBase> m_pivots;
	std::vector<W3DGpuClipHeader> m_clips;
	std::vector<W3DGpuChannelSample> m_samples;

	std::uint64_t m_version = 0u;
	std::size_t m_bakedHierarchies = 0u;
	std::size_t m_bakedClips = 0u;
};

// Returns the Vulkan/GLSL 450 compute shader source matching W3DGpuPoseBank's std430 buffers and w3d_palette layout.
const char *W3D_Gpu_Pose_Compute_GLSL();

// Pure C++ reference evaluator executing the exact same math as W3D_Gpu_Pose_Compute_GLSL(), for unit-testing
// numerical parity against HTreeClass::Anim_Pose / Anim_Pose_Raw / Blend_Pose without requiring a GPU device.
bool W3D_Gpu_Pose_Evaluate_Ref(const W3DGpuPoseBank &bank, const W3DGpuPoseJob &job, std::vector<Matrix3D> &outTransforms);

// Evaluates only a single root-to-bone ancestor chain (excluding root 0, ending at the target pivot) using the exact
// same math as W3D_Gpu_Pose_Compute_GLSL(), returning its model-space translation for back-to-front sorted draw depth
// ordering without evaluating the full skeleton on the CPU.
bool W3D_Gpu_Pose_Bone_Translation_Ref(const W3DGpuPoseBank &bank, const W3DGpuPoseJob &job,
	const std::vector<std::uint32_t> &boneChain, Vector3 &outTranslation);
