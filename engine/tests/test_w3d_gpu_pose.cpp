// OpenBFME unit tests: W3DGpuPoseBank clip baking, eligibility gating, std430 layout, and pose parity
// between the GPU compute reference evaluator (W3D_Gpu_Pose_Evaluate_Ref) and HTreeClass::Anim_Pose / Blend_Pose.
// GPL-3.0.

#include "doctest.h"
#include "RetailTestMount.h"
#include "W3dSynth.h"
#include "W3dTestUtil.h"

#include "GameEngineDevice/W3DDevice/GameClient/W3DGpuPoseData.h"
#include "GameEngineDevice/Win32Device/Common/Win32BIGFileSystem.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"
#include "Libraries/WWVegas/WW3D2/hcanim.h"
#include "Libraries/WWVegas/WW3D2/hrawanim.h"
#include "Libraries/WWVegas/WW3D2/htree.h"
#include "Libraries/WWVegas/WW3D2/w3d_file.h"
#include "Libraries/WWVegas/WWLib/chunkio.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <utility>
#include <vector>

using namespace w3dtest;

namespace
{

#define NEEDS_RETAIL(testName)                          \
	retailtest::Mount *mount = retailtest::pureMount(); \
	if (!mount)                                         \
	{                                                   \
		retailtest::printSkip(testName);                \
		return;                                         \
	}                                                   \
	REQUIRE_MESSAGE(mount->fs, mount->error)

W3dPivotStruct makePivot(const char *name, std::uint32_t parent, float x, float y, float z,
	float qx = 0.0f, float qy = 0.0f, float qz = 0.0f, float qw = 1.0f)
{
	W3dPivotStruct p = {};
	setName(p.Name, W3D_NAME_LEN, name);
	p.ParentIdx = parent;
	p.Translation = { x, y, z };
	p.Rotation.Q[0] = qx;
	p.Rotation.Q[1] = qy;
	p.Rotation.Q[2] = qz;
	p.Rotation.Q[3] = qw;
	return p;
}

HTreeClass makeTree(const std::vector<W3dPivotStruct> &pivots)
{
	std::vector<std::uint8_t> bytes = w3dsynth::hierarchyChunk("GPU_SKL", pivots);
	ChunkLoadClass cload(bytes.data(), bytes.size());
	REQUIRE(cload.Open_Chunk());
	HTreeClass tree;
	std::string error;
	REQUIRE_MESSAGE(tree.Load_W3D(cload, &error) == HTreeClass::OK, error);
	return tree;
}

HTreeClass sampleChainTree()
{
	const float s = 0.70710678118654752f;
	return makeTree({
		makePivot("ROOTTRANSFORM", 0xFFFFFFFFu, 0.0f, 0.0f, 0.0f),
		makePivot("PELVIS", 0u, 1.0f, 2.0f, 3.0f, 0.0f, 0.0f, s, s),
		makePivot("TORSO", 1u, 0.0f, 4.0f, -1.0f, 0.1f, 0.2f, 0.3f, 0.92736185f),
		makePivot("WEAPON", 2u, 2.5f, 0.0f, 1.5f),
	});
}

HRawAnimClass loadRaw(const std::vector<std::uint8_t> &bytes, int numNodes)
{
	ChunkLoadClass cload(bytes.data(), bytes.size());
	REQUIRE(cload.Open_Chunk());
	HRawAnimClass anim;
	std::string error;
	REQUIRE_MESSAGE(anim.Load_W3D(cload, numNodes, &error) == HRawAnimClass::OK, error);
	return anim;
}

Bytes timeCoded(std::uint16_t pivot, std::uint8_t vlen, std::uint8_t type,
	const std::vector<std::pair<std::uint32_t, std::vector<float>>> &keys)
{
	Bytes b;
	b.u32((std::uint32_t)keys.size()).u16(pivot).u8(vlen).u8(type);
	for (const auto &k : keys)
	{
		b.u32(k.first);
		for (float f : k.second) b.f32(f);
	}
	return b;
}

Bytes adaptiveHeader(std::uint32_t frames, std::uint16_t pivot, std::uint8_t vlen, std::uint8_t type,
	float scale, const std::vector<float> &initial)
{
	Bytes b;
	b.u32(frames).u16(pivot).u8(vlen).u8(type).f32(scale);
	for (float f : initial) b.f32(f);
	return b;
}

void block4(Bytes &b, std::uint8_t filter, const std::vector<int> &nibbles)
{
	b.u8(filter);
	for (int i = 0; i < 16; i += 2)
	{
		const int lo = i < (int)nibbles.size() ? nibbles[i] : 0;
		const int hi = i + 1 < (int)nibbles.size() ? nibbles[i + 1] : 0;
		b.u8((std::uint8_t)((lo & 0xF) | ((hi & 0xF) << 4)));
	}
}

Bytes motionHeader(std::uint8_t encoding, std::uint8_t comps, std::uint8_t type, std::uint16_t count, std::uint16_t pivot)
{
	Bytes b;
	b.u8(0).u8(encoding).u8(comps).u8(type).u16(count).u16(pivot);
	return b;
}

std::vector<std::uint8_t> compressedAnimChunk(std::uint32_t version, std::uint16_t flavor, std::uint32_t frames,
	const std::vector<std::pair<std::uint32_t, Bytes>> &channels)
{
	ChunkWriter anim;
	W3dCompressedAnimHeaderStruct h = {};
	h.Version = version;
	setName(h.Name, W3D_NAME_LEN, "CLIP");
	setName(h.HierarchyName, W3D_NAME_LEN, "GPU_SKL");
	h.NumFrames = frames;
	h.FrameRate = 30;
	h.Flavor = flavor;
	anim.chunk(W3D_CHUNK_COMPRESSED_ANIMATION_HEADER, ChunkWriter::of(h));
	for (const auto &ch : channels)
	{
		anim.chunk(ch.first, ch.second.v);
	}
	ChunkWriter file;
	file.wrapper(W3D_CHUNK_COMPRESSED_ANIMATION, anim);
	return file.bytes;
}

HCompressedAnimClass loadCompressed(const std::vector<std::uint8_t> &bytes, int numNodes)
{
	ChunkLoadClass cload(bytes.data(), bytes.size());
	REQUIRE(cload.Open_Chunk());
	HCompressedAnimClass anim;
	std::string error;
	REQUIRE_MESSAGE(anim.Load_W3D(cload, numNodes, &error) == HCompressedAnimClass::OK, error);
	return anim;
}

float maxMatrixDelta(const std::vector<Matrix3D> &a, const std::vector<Matrix3D> &b)
{
	REQUIRE(a.size() == b.size());
	float best = 0.0f;
	for (std::size_t p = 0; p < a.size(); ++p)
	{
		for (int r = 0; r < 3; ++r)
		{
			for (int c = 0; c < 4; ++c)
			{
				const float d = std::fabs(a[p].Row[r][c] - b[p].Row[r][c]);
				if (d > best) best = d;
			}
		}
	}
	return best;
}

} // namespace

TEST_CASE("W3DGpuPoseData: std430 struct sizes and GLSL compute shader source invariants")
{
	CHECK(sizeof(W3DGpuPivotBase) == 32);
	CHECK(sizeof(W3DGpuChannelSample) == 32);
	CHECK(sizeof(W3DGpuClipHeader) == 16);
	CHECK(sizeof(W3DGpuPoseJob) == 48);
	CHECK(sizeof(W3DGpuPosePushConstants) == 16);

	const char *glsl = W3D_Gpu_Pose_Compute_GLSL();
	REQUIRE(glsl != nullptr);
	const std::string src(glsl);
	CHECK(src.find("#version 450") != std::string::npos);
	CHECK(src.find("local_size_x = 64") != std::string::npos);
	CHECK(src.find("imageStore(u_palette") != std::string::npos);
	CHECK(src.find("bfme2Nlerp") != std::string::npos);
}

TEST_CASE("W3DGpuPoseBank: hierarchy baking caches entries and enforces pivot-count and topological bounds")
{
	W3DGpuPoseBank bank;
	HTreeClass okTree = sampleChainTree();
	const W3DGpuHierarchyEntry &h1 = bank.ensureHierarchy(okTree);
	CHECK(h1.eligible);
	CHECK(h1.offset == 0u);
	CHECK(h1.pivotCount == 4u);
	CHECK(bank.hierarchyCount() == 1u);
	CHECK(bank.version() == 1u);

	// Second call hits the cache without advancing version or duplicating pivot storage.
	const W3DGpuHierarchyEntry &h2 = bank.ensureHierarchy(okTree);
	CHECK(h2.eligible);
	CHECK(h2.offset == 0u);
	CHECK(bank.pivots().size() == 4u);
	CHECK(bank.version() == 1u);

	// Exact 128-pivot boundary is accepted cleanly.
	std::vector<W3dPivotStruct> maxOk;
	maxOk.push_back(makePivot("ROOTTRANSFORM", 0xFFFFFFFFu, 0, 0, 0));
	for (std::uint32_t i = 1; i < W3D_GPU_MAX_PIVOTS; ++i)
	{
		maxOk.push_back(makePivot(("M" + std::to_string(i)).c_str(), i - 1u, 1.0f, 0.0f, 0.0f));
	}
	HTreeClass okMaxTree = makeTree(maxOk);
	const W3DGpuHierarchyEntry &hMax = bank.ensureHierarchy(okMaxTree);
	CHECK(hMax.eligible);
	CHECK(hMax.pivotCount == W3D_GPU_MAX_PIVOTS);
	CHECK(bank.hierarchyCount() == 2u);

	// Hierarchy with > W3D_GPU_MAX_PIVOTS (129 pivots) is rejected cleanly.
	std::vector<W3dPivotStruct> tooMany = maxOk;
	tooMany.push_back(makePivot("B128", W3D_GPU_MAX_PIVOTS - 1u, 1.0f, 0.0f, 0.0f));
	HTreeClass bigTree = makeTree(tooMany);
	const W3DGpuHierarchyEntry &hBig = bank.ensureHierarchy(bigTree);
	CHECK_FALSE(hBig.eligible);
	CHECK(hBig.ineligibleReason == "pivot count out of GPU range");
	CHECK(bank.hierarchyCount() == 2u);

	// Non-finite base pivot transform is rejected cleanly.
	HTreeClass nanTree = makeTree({
		makePivot("ROOTTRANSFORM", 0xFFFFFFFFu, 0, 0, 0),
		makePivot("NAN_BONE", 0u, std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f),
	});
	const W3DGpuHierarchyEntry &hNan = bank.ensureHierarchy(nanTree);
	CHECK_FALSE(hNan.eligible);
	CHECK(hNan.ineligibleReason == "non-finite pivot base transform");

	bank.clear();
	CHECK(bank.version() == 0u);
	CHECK(bank.hierarchyCount() == 0u);
	CHECK(bank.clipCount() == 0u);
	CHECK(bank.pivots().empty());
}

TEST_CASE("W3DGpuPoseBank: raw animation single-clip parity, ScaleFactor, and visibility/fade gating")
{
	HTreeClass tree = sampleChainTree();
	tree.Set_Scale_Factor(2.0f);

	// 4 frames, X/Z translation + unnormalised quaternion on pivot 1, Z translation only on pivot 2.
	HRawAnimClass raw = loadRaw(w3dsynth::rawAnimChunk("RAW", "GPU_SKL", 4, 30, {
		{ ANIM_CHANNEL_X, 1, 0, 1, { 0.0f, 1.0f, 2.0f, 3.0f } },
		{ ANIM_CHANNEL_Z, 1, 0, 1, { 0.0f, 10.0f, 20.0f, 30.0f } },
		{ ANIM_CHANNEL_Q, 1, 0, 4, {
			0.0f, 0.0f, 0.0f, 1.0f,
			0.0f, 0.0f, 0.5f, 0.5f,
			0.0f, 0.6f, 0.0f, 0.8f,
			0.3f, 0.4f, 0.0f, 0.8660254f,
		} },
		{ ANIM_CHANNEL_Z, 2, 0, 1, { 1.0f, 2.0f, 3.0f, 4.0f } },
	}), 4);

	W3DGpuPoseBank bank;
	const W3DGpuHierarchyEntry &hier = bank.ensureHierarchy(tree);
	const W3DGpuClipEntry &clip = bank.ensureClip(tree, raw);
	REQUIRE(hier.eligible);
	REQUIRE(clip.eligible);
	CHECK(clip.inexactSingle);
	CHECK((clip.flags & W3D_GPU_CLIP_FLAG_RAW) != 0u);
	CHECK(W3DGpuPoseBank::frameInRange(clip, 0.0f));
	CHECK(W3DGpuPoseBank::frameInRange(clip, 3.0f));
	CHECK_FALSE(W3DGpuPoseBank::frameInRange(clip, -0.01f));
	CHECK_FALSE(W3DGpuPoseBank::frameInRange(clip, 3.01f));
	CHECK_FALSE(W3DGpuPoseBank::frameInRange(clip, std::numeric_limits<float>::quiet_NaN()));

	for (float f : { 0.0f, 0.4f, 0.6f, 1.5f, 2.5f, 3.0f })
	{
		HTreePose cpu;
		tree.Anim_Pose(Matrix3D(), &raw, f, cpu);

		W3DGpuPoseJob job;
		job.hierarchyOffset = hier.offset;
		job.pivotCount = hier.pivotCount;
		job.clip0Index = clip.clipIndex;
		job.frame0 = f;
		job.scaleFactor = tree.Get_Scale_Factor();
		std::vector<Matrix3D> gpu;
		REQUIRE(W3D_Gpu_Pose_Evaluate_Ref(bank, job, gpu));
		INFO("raw frame " << f);
		CHECK(maxMatrixDelta(cpu.Transform, gpu) == 0.0f);

		// Single-clip raw ancestor-chain bone translation matches bit-for-bit (with ScaleFactor = 2.0).
		Vector3 rawLeafT;
		REQUIRE(W3D_Gpu_Pose_Bone_Translation_Ref(bank, job, { 1u, 2u, 3u }, rawLeafT));
		CHECK(rawLeafT.X == gpu[3].Get_Translation().X);
		CHECK(rawLeafT.Y == gpu[3].Get_Translation().Y);
		CHECK(rawLeafT.Z == gpu[3].Get_Translation().Z);
	}

	// Constant non-1 fade and constant hidden pivot are preserved in constFade / constVis.
	// Keep constVF alive alongside animFade because W3DGpuPoseBank keys clips by HAnimClass pointer identity.
	ChunkWriter constAnim;
	W3dAnimHeaderStruct h = {};
	h.Version = W3D_MAKE_VERSION(4, 1);
	setName(h.Name, W3D_NAME_LEN, "CONSTVF");
	setName(h.HierarchyName, W3D_NAME_LEN, "GPU_SKL");
	h.NumFrames = 3;
	h.FrameRate = 30;
	constAnim.chunk(W3D_CHUNK_ANIMATION_HEADER, ChunkWriter::of(h));
	Bytes fade;
	fade.u16(0).u16(2).u16(1).u16(ANIM_CHANNEL_FADE).u16(1).u16(0).f32(0.5f).f32(0.5f).f32(0.5f);
	constAnim.chunk(W3D_CHUNK_ANIMATION_CHANNEL, fade.v);
	Bytes vis;
	vis.u16(0).u16(2).u16(BIT_CHANNEL_VIS).u16(2).u8(0).u8(0x00);
	constAnim.chunk(W3D_CHUNK_BIT_CHANNEL, vis.v);
	ChunkWriter constFile;
	constFile.wrapper(W3D_CHUNK_ANIMATION, constAnim);
	HRawAnimClass constVF = loadRaw(constFile.bytes, 4);
	const W3DGpuClipEntry &c = bank.ensureClip(tree, constVF);
	REQUIRE(c.eligible);
	CHECK(c.constFade[1] == 0.5f);
	CHECK(c.constFade[2] == 1.0f);
	CHECK(c.constVis[1] == 1u);
	CHECK(c.constVis[2] == 0u);

	// Animated fade is rejected so CPU evaluates exact per-frame fade.
	HRawAnimClass animFade = loadRaw(w3dsynth::rawAnimChunk("FADE", "GPU_SKL", 3, 30, {
		{ ANIM_CHANNEL_FADE, 1, 0, 1, { 1.0f, 0.5f, 0.0f } },
	}), 4);
	const W3DGpuClipEntry &cFade = bank.ensureClip(tree, animFade);
	CHECK_FALSE(cFade.eligible);
	CHECK(cFade.ineligibleReason == "clip has animated visibility or fade");
}

TEST_CASE("W3DGpuPoseBank: compressed AdaptiveDelta & BFME2MotionChannel parity (single-clip and Blend_Pose)")
{
	HTreeClass tree = sampleChainTree();

	// Classic AdaptiveDelta (flavor 1): X + Q on pivot 1, 3 frames.
	Bytes ax = adaptiveHeader(3, 1, 1, ANIM_CHANNEL_X, 0.5f, { 1.0f });
	block4(ax, 8, { 2, 4 }); // frames 0..2: 1.0, 2.0, 4.0
	Bytes aq = adaptiveHeader(3, 1, 4, ANIM_CHANNEL_Q, 0.1f, { 0.0f, 0.0f, 0.0f, 1.0f });
	block4(aq, 8, {});
	block4(aq, 8, {});
	block4(aq, 8, { 3, 3 });  // z: 0.0, 0.3, 0.6
	block4(aq, 8, { -1, -1 }); // w: 1.0, 0.9, 0.8
	HCompressedAnimClass classicAD = loadCompressed(
		compressedAnimChunk(1, ANIM_FLAVOR_ADAPTIVE_DELTA, 3, {
			{ W3D_CHUNK_COMPRESSED_ANIMATION_CHANNEL, ax },
			{ W3D_CHUNK_COMPRESSED_ANIMATION_CHANNEL, aq },
		}), 4);

	// BFME2 MotionChannel (version 0x10000, encoding 1): Y + Q on pivot 1, Z on pivot 2, 3 frames.
	Bytes my = motionHeader(1, 1, ANIM_CHANNEL_Y, 3, 1);
	my.f32(1.0f).f32(0.0f);
	block4(my, 8, { 3, -1 }); // frames 0..2: 0.0, 3.0, 2.0
	Bytes mq = motionHeader(1, 4, ANIM_CHANNEL_Q, 3, 1);
	mq.f32(0.1f).f32(0.0f).f32(0.0f).f32(0.0f).f32(1.0f);
	block4(mq, 8, { 2, 2 });   // x: 0.0, 0.2, 0.4
	block4(mq, 8, {});
	block4(mq, 8, {});
	block4(mq, 8, { -1, -1 }); // w: 1.0, 0.9, 0.8
	Bytes mz = motionHeader(1, 1, ANIM_CHANNEL_Z, 3, 2);
	mz.f32(0.5f).f32(2.0f);
	block4(mz, 8, { 4, 2 }); // frames 0..2: 2.0, 4.0, 5.0
	HCompressedAnimClass motionAD = loadCompressed(
		compressedAnimChunk(0x10000, 0, 3, {
			{ W3D_CHUNK_COMPRESSED_ANIMATION_MOTION_CHANNEL, my },
			{ W3D_CHUNK_COMPRESSED_ANIMATION_MOTION_CHANNEL, mq },
			{ W3D_CHUNK_COMPRESSED_ANIMATION_MOTION_CHANNEL, mz },
		}), 4);

	W3DGpuPoseBank bank;
	const W3DGpuHierarchyEntry &hier = bank.ensureHierarchy(tree);
	const W3DGpuClipEntry &cClassic = bank.ensureClip(tree, classicAD);
	const W3DGpuClipEntry &cMotion = bank.ensureClip(tree, motionAD);
	REQUIRE(hier.eligible);
	REQUIRE(cClassic.eligible);
	REQUIRE(cMotion.eligible);
	CHECK_FALSE(cClassic.inexactSingle);
	CHECK_FALSE(cMotion.inexactSingle);
	CHECK((cClassic.flags & W3D_GPU_CLIP_FLAG_MOTION_ARM) == 0u);
	CHECK((cMotion.flags & W3D_GPU_CLIP_FLAG_MOTION_ARM) != 0u);

	for (float f : { 0.0f, 0.25f, 0.5f, 1.0f, 1.75f, 2.0f })
	{
		HTreePose cpu0, cpu1;
		tree.Anim_Pose(Matrix3D(), &classicAD, f, cpu0);
		tree.Anim_Pose(Matrix3D(), &motionAD, f, cpu1);

		W3DGpuPoseJob job0;
		job0.hierarchyOffset = hier.offset;
		job0.pivotCount = hier.pivotCount;
		job0.clip0Index = cClassic.clipIndex;
		job0.frame0 = f;
		std::vector<Matrix3D> gpu0;
		REQUIRE(W3D_Gpu_Pose_Evaluate_Ref(bank, job0, gpu0));
		// tolerance: GLSL/ref 1/sqrt(len) vs BFME2_Inverse_Sqrt (x87 12-bit rsqrt + 1 Newton step) differs at ~1e-6
		CHECK(maxMatrixDelta(cpu0.Transform, gpu0) <= 5e-5f);
		Vector3 classicLeafT;
		REQUIRE(W3D_Gpu_Pose_Bone_Translation_Ref(bank, job0, { 1u, 2u, 3u }, classicLeafT));
		CHECK(classicLeafT.X == gpu0[3].Get_Translation().X);
		CHECK(classicLeafT.Y == gpu0[3].Get_Translation().Y);
		CHECK(classicLeafT.Z == gpu0[3].Get_Translation().Z);

		W3DGpuPoseJob job1;
		job1.hierarchyOffset = hier.offset;
		job1.pivotCount = hier.pivotCount;
		job1.clip0Index = cMotion.clipIndex;
		job1.frame0 = f;
		std::vector<Matrix3D> gpu1;
		REQUIRE(W3D_Gpu_Pose_Evaluate_Ref(bank, job1, gpu1));
		// tolerance: GLSL/ref 1/sqrt(len) vs BFME2_Inverse_Sqrt differs at ~1e-6
		CHECK(maxMatrixDelta(cpu1.Transform, gpu1) <= 5e-5f);
		Vector3 motionLeafT;
		REQUIRE(W3D_Gpu_Pose_Bone_Translation_Ref(bank, job1, { 1u, 2u, 3u }, motionLeafT));
		CHECK(motionLeafT.X == gpu1[3].Get_Translation().X);
		CHECK(motionLeafT.Y == gpu1[3].Get_Translation().Y);
		CHECK(motionLeafT.Z == gpu1[3].Get_Translation().Z);
	}

	// Blend_Pose across classicAD and motionAD at several blend percentages (including 0 and 1).
	for (float pct : { 0.0f, 0.25f, 0.5f, 0.8f, 1.0f })
	{
		HTreePose cpuBlend;
		tree.Blend_Pose(Matrix3D(), &classicAD, 0.75f, &motionAD, 1.25f, pct, cpuBlend);

		W3DGpuPoseJob job;
		job.hierarchyOffset = hier.offset;
		job.pivotCount = hier.pivotCount;
		job.clip0Index = cClassic.clipIndex;
		job.frame0 = 0.75f;
		job.clip1Index = (std::int32_t)cMotion.clipIndex;
		job.frame1 = 1.25f;
		job.blendPct = pct;
		std::vector<Matrix3D> gpuBlend;
		REQUIRE(W3D_Gpu_Pose_Evaluate_Ref(bank, job, gpuBlend));
		// tolerance: GLSL/ref 1/sqrt(len) vs BFME2_Inverse_Sqrt in nlerp differs at ~1e-6
		CHECK(maxMatrixDelta(cpuBlend.Transform, gpuBlend) <= 5e-5f);

		// Ancestor-chain bone translation helper must match the full evaluator bit-for-bit on every pivot.
		const std::vector<std::uint32_t> chain1 = { 1u };
		const std::vector<std::uint32_t> chain3 = { 1u, 2u, 3u };
		Vector3 t0, t1, t3;
		REQUIRE(W3D_Gpu_Pose_Bone_Translation_Ref(bank, job, {}, t0));
		CHECK(t0.X == 0.0f);
		CHECK(t0.Y == 0.0f);
		CHECK(t0.Z == 0.0f);
		REQUIRE(W3D_Gpu_Pose_Bone_Translation_Ref(bank, job, chain1, t1));
		CHECK(t1.X == gpuBlend[1].Get_Translation().X);
		CHECK(t1.Y == gpuBlend[1].Get_Translation().Y);
		CHECK(t1.Z == gpuBlend[1].Get_Translation().Z);
		REQUIRE(W3D_Gpu_Pose_Bone_Translation_Ref(bank, job, chain3, t3));
		CHECK(t3.X == gpuBlend[3].Get_Translation().X);
		CHECK(t3.Y == gpuBlend[3].Get_Translation().Y);
		CHECK(t3.Z == gpuBlend[3].Get_Translation().Z);
		// Broken chain (skipping parent 2 -> jumping 1 -> 3) and invalid job (even with empty chain) are rejected cleanly.
		Vector3 badT;
		CHECK_FALSE(W3D_Gpu_Pose_Bone_Translation_Ref(bank, job, { 1u, 3u }, badT));
		W3DGpuPoseJob badJob = job;
		badJob.pivotCount = 0u;
		CHECK_FALSE(W3D_Gpu_Pose_Bone_Translation_Ref(bank, badJob, {}, badT));
	}
}

TEST_CASE("W3DGpuPoseBank: rejects timecoded step flags and channels starting after frame 0")
{
	HTreeClass tree = sampleChainTree();
	W3DGpuPoseBank bank;

	// Classic timecoded with binary-movement step flag -> rejected.
	Bytes stepClassic = timeCoded(1, 1, ANIM_CHANNEL_X, {
		{ 0u, { 0.0f } },
		{ 2u | W3D_TIMECODED_BINARY_MOVEMENT_FLAG, { 10.0f } },
	});
	HCompressedAnimClass aStepClassic = loadCompressed(
		compressedAnimChunk(1, ANIM_FLAVOR_TIMECODED, 4, { { W3D_CHUNK_COMPRESSED_ANIMATION_CHANNEL, stepClassic } }), 4);
	const W3DGpuClipEntry &e1 = bank.ensureClip(tree, aStepClassic);
	CHECK_FALSE(e1.eligible);
	CHECK(e1.ineligibleReason == "classic timecoded channel has step flag");

	// Classic timecoded starting at frame 2 -> rejected.
	Bytes lateClassic = timeCoded(1, 1, ANIM_CHANNEL_X, { { 2u, { 1.0f } }, { 3u, { 2.0f } } });
	HCompressedAnimClass aLateClassic = loadCompressed(
		compressedAnimChunk(1, ANIM_FLAVOR_TIMECODED, 4, { { W3D_CHUNK_COMPRESSED_ANIMATION_CHANNEL, lateClassic } }), 4);
	const W3DGpuClipEntry &e2 = bank.ensureClip(tree, aLateClassic);
	CHECK_FALSE(e2.eligible);
	CHECK(e2.ineligibleReason == "classic timecoded channel starts after frame 0");

	// BFME2 motion channel encoding 0 with step flag 0x8000 -> rejected.
	Bytes stepMotion = motionHeader(0, 1, ANIM_CHANNEL_X, 2, 1);
	stepMotion.u16(0).u16(2u | 0x8000u).f32(0.0f).f32(5.0f);
	HCompressedAnimClass aStepMotion = loadCompressed(
		compressedAnimChunk(0x10000, 0, 4, { { W3D_CHUNK_COMPRESSED_ANIMATION_MOTION_CHANNEL, stepMotion } }), 4);
	const W3DGpuClipEntry &e3 = bank.ensureClip(tree, aStepMotion);
	CHECK_FALSE(e3.eligible);
	CHECK(e3.ineligibleReason == "motion channel has step timecode flag");

	// BFME2 motion channel encoding 0 starting at frame 1 -> rejected.
	Bytes lateMotion = motionHeader(0, 1, ANIM_CHANNEL_X, 2, 1);
	lateMotion.u16(1).u16(3).f32(0.0f).f32(5.0f);
	HCompressedAnimClass aLateMotion = loadCompressed(
		compressedAnimChunk(0x10000, 0, 4, { { W3D_CHUNK_COMPRESSED_ANIMATION_MOTION_CHANNEL, lateMotion } }), 4);
	const W3DGpuClipEntry &e4 = bank.ensureClip(tree, aLateMotion);
	CHECK_FALSE(e4.eligible);
	CHECK(e4.ineligibleReason == "motion channel starts after frame 0");

	// Classic timecoded quaternion with a large-angle multi-frame gap (90 deg across 4 frames) -> rejected cleanly.
	const float s = 0.70710678118654752f;
	Bytes sparseClassicQ = timeCoded(1, 4, ANIM_CHANNEL_Q, {
		{ 0u, { 0.0f, 0.0f, 0.0f, 1.0f } },
		{ 4u, { 0.0f, 0.0f, s, s } },
	});
	HCompressedAnimClass aSparseQ = loadCompressed(
		compressedAnimChunk(1, ANIM_FLAVOR_TIMECODED, 5, { { W3D_CHUNK_COMPRESSED_ANIMATION_CHANNEL, sparseClassicQ } }), 4);
	const W3DGpuClipEntry &e5 = bank.ensureClip(tree, aSparseQ);
	CHECK_FALSE(e5.eligible);
	CHECK(e5.ineligibleReason == "classic timecoded quaternion span exceeds single-frame nlerp bound");

	// Classic timecoded quaternion with a non-unit trailing key held across later frames -> rejected cleanly.
	Bytes nonUnitTailQ = timeCoded(1, 4, ANIM_CHANNEL_Q, {
		{ 0u, { 0.0f, 0.0f, 0.0f, 1.0f } },
		{ 1u, { 0.0f, 0.0f, 0.5f, 0.5f } },
	});
	HCompressedAnimClass aNonUnitTailQ = loadCompressed(
		compressedAnimChunk(1, ANIM_FLAVOR_TIMECODED, 4, { { W3D_CHUNK_COMPRESSED_ANIMATION_CHANNEL, nonUnitTailQ } }), 4);
	const W3DGpuClipEntry &e6 = bank.ensureClip(tree, aNonUnitTailQ);
	CHECK_FALSE(e6.eligible);
	CHECK(e6.ineligibleReason == "classic timecoded trailing quaternion is non-unit");
}

TEST_CASE("W3DGpuPoseBank: retail RotWK models & clips match HTreeClass::Anim_Pose and Blend_Pose")
{
	NEEDS_RETAIL("W3DGpuPoseBank retail parity");
	ArchiveW3DFileSource source(*mount->fs);
	WW3DAssetManager assets(source);
	W3DGpuPoseBank bank;

	struct Pair { const char *model; const char *clip0; const char *clip1; };
	const Pair pairs[] = {
		{ "GUMAArms_SKN", "GUManMocap_IDLB", "GUManMocap_RUNB" },
		{ "GUMAArms_SKN", "GUManMocap_RUNA", "GUManMocap_ATKA" },
	};

	for (const Pair &p : pairs)
	{
		std::string err;
		const RenderObjPrototype *proto = assets.Create_Render_Obj(p.model, &err);
		REQUIRE_MESSAGE(proto != nullptr, err);
		REQUIRE(proto->Tree != nullptr);
		const HTreeClass &tree = *proto->Tree;
		const W3DGpuHierarchyEntry &hier = bank.ensureHierarchy(tree);
		REQUIRE_MESSAGE(hier.eligible, p.model << ": " << hier.ineligibleReason);

		std::string res0, res1;
		REQUIRE(assets.Resolve_Animation(proto->HierarchyName, p.clip0, false, 0, &res0));
		REQUIRE(assets.Resolve_Animation(proto->HierarchyName, p.clip1, false, 0, &res1));
		const HAnimClass *a0 = assets.Get_HAnim(res0, &err);
		REQUIRE_MESSAGE(a0 != nullptr, err);
		const HAnimClass *a1 = assets.Get_HAnim(res1, &err);
		REQUIRE_MESSAGE(a1 != nullptr, err);

		const W3DGpuClipEntry &c0 = bank.ensureClip(tree, *a0);
		const W3DGpuClipEntry &c1 = bank.ensureClip(tree, *a1);
		REQUIRE_MESSAGE(c0.eligible, res0 << ": " << c0.ineligibleReason);
		REQUIRE_MESSAGE(c1.eligible, res1 << ": " << c1.ineligibleReason);

		const float last0 = (float)(a0->Get_Num_Frames() - 1);
		for (float f : { 0.0f, 0.25f, 1.5f, last0 * 0.5f, last0 })
		{
			HTreePose cpu;
			tree.Anim_Pose(Matrix3D(), a0, f, cpu);
			W3DGpuPoseJob job;
			job.hierarchyOffset = hier.offset;
			job.pivotCount = hier.pivotCount;
			job.clip0Index = c0.clipIndex;
			job.frame0 = f;
			job.scaleFactor = tree.Get_Scale_Factor();
			std::vector<Matrix3D> gpu;
			REQUIRE(W3D_Gpu_Pose_Evaluate_Ref(bank, job, gpu));
			INFO(p.model << " / " << res0 << " frame=" << f);
			// tolerance: GLSL/ref 1/sqrt(len) vs BFME2_Inverse_Sqrt + sparse timecoded chord approximation across a 1-frame step
			CHECK(maxMatrixDelta(cpu.Transform, gpu) <= 2e-3f);

			// Verify single-bone ancestor-chain translation matches the full GPU evaluator bit-for-bit on every pivot.
			for (int target = 1; target < tree.Num_Pivots(); ++target)
			{
				std::vector<std::uint32_t> chain;
				for (int cur = target; cur > 0; cur = tree.Get_Pivot(cur).ParentIdx)
				{
					chain.push_back((std::uint32_t)cur);
				}
				std::reverse(chain.begin(), chain.end());
				Vector3 bt;
				REQUIRE(W3D_Gpu_Pose_Bone_Translation_Ref(bank, job, chain, bt));
				const Vector3 fullT = gpu[(std::size_t)target].Get_Translation();
				CHECK(bt.X == fullT.X);
				CHECK(bt.Y == fullT.Y);
				CHECK(bt.Z == fullT.Z);
			}
		}

		// Two-clip Blend_Pose parity
		const float f0 = std::min(2.35f, last0);
		const float f1 = std::min(1.65f, (float)(a1->Get_Num_Frames() - 1));
		HTreePose cpuBlend;
		tree.Blend_Pose(Matrix3D(), a0, f0, a1, f1, 0.4f, cpuBlend);
		W3DGpuPoseJob job;
		job.hierarchyOffset = hier.offset;
		job.pivotCount = hier.pivotCount;
		job.clip0Index = c0.clipIndex;
		job.frame0 = f0;
		job.clip1Index = (std::int32_t)c1.clipIndex;
		job.frame1 = f1;
		job.blendPct = 0.4f;
		job.scaleFactor = tree.Get_Scale_Factor();
		std::vector<Matrix3D> gpuBlend;
		REQUIRE(W3D_Gpu_Pose_Evaluate_Ref(bank, job, gpuBlend));
		INFO(p.model << " blend " << res0 << " -> " << res1);
		// tolerance: GLSL/ref 1/sqrt(len) vs BFME2_Inverse_Sqrt + sparse timecoded chord approximation across a 1-frame step
		CHECK(maxMatrixDelta(cpuBlend.Transform, gpuBlend) <= 2e-3f);
	}

	// Retail corpus sweep: verify parity on a diverse sample of retail W3D animations (raw, classic, motion-channel).
	FilenameList w3ds;
	mount->fs->getFileListInDirectory("", "", "*.w3d", w3ds, true);
	std::size_t eligibleChecked = 0u;
	std::size_t ineligibleChecked = 0u;
	float worstDelta = 0.0f;
	for (const std::string &path : w3ds)
	{
		if (eligibleChecked >= 50u)
		{
			break;
		}
		std::vector<std::uint8_t> bytes;
		std::string err;
		if (!mount->fs->readFile(path, bytes, &err))
		{
			continue;
		}
		W3DFileContents contents;
		if (!Load_W3D_File(bytes.data(), bytes.size(), contents, &err))
		{
			continue;
		}
		W3DGpuPoseBank corpusBank;
		auto checkAnim = [&](const HAnimClass &anim) {
			if (eligibleChecked >= 50u)
			{
				return;
			}
			const HTreeClass *tree = assets.Get_HTree(anim.Get_HName(), &err);
			if (!tree)
			{
				return;
			}
			const W3DGpuHierarchyEntry &hier = corpusBank.ensureHierarchy(*tree);
			const W3DGpuClipEntry &clip = corpusBank.ensureClip(*tree, anim);
			if (!clip.eligible)
			{
				CHECK_FALSE(clip.ineligibleReason.empty());
				++ineligibleChecked;
				return;
			}
			REQUIRE(hier.eligible);
			const float last = (float)(anim.Get_Num_Frames() - 1);
			for (float f : { 0.0f, std::min(0.37f, last), last * 0.5f, last })
			{
				HTreePose cpu;
				tree->Anim_Pose(Matrix3D(), &anim, f, cpu);
				W3DGpuPoseJob job;
				job.hierarchyOffset = hier.offset;
				job.pivotCount = hier.pivotCount;
				job.clip0Index = clip.clipIndex;
				job.frame0 = f;
				job.scaleFactor = tree->Get_Scale_Factor();
				std::vector<Matrix3D> gpu;
				REQUIRE(W3D_Gpu_Pose_Evaluate_Ref(corpusBank, job, gpu));
				const float delta = maxMatrixDelta(cpu.Transform, gpu);
				if (delta > worstDelta) worstDelta = delta;
				float rotDelta = 0.0f, transDelta = 0.0f, maxTrans = 1.0f;
				for (std::size_t p = 0; p < cpu.Transform.size(); ++p)
				{
					for (int r = 0; r < 3; ++r)
					{
						for (int c = 0; c < 3; ++c)
						{
							rotDelta = std::max(rotDelta, std::fabs(cpu.Transform[p].Row[r][c] - gpu[p].Row[r][c]));
						}
						transDelta = std::max(transDelta, std::fabs(cpu.Transform[p].Row[r][3] - gpu[p].Row[r][3]));
						maxTrans = std::max(maxTrans, std::fabs(cpu.Transform[p].Row[r][3]));
					}
				}
				INFO(anim.Get_Name() << " flags=" << clip.flags << " frame=" << f
					<< " rotDelta=" << rotDelta << " transDelta=" << transDelta << " maxTrans=" << maxTrans);
				// tolerance: GLSL/ref 1/sqrt(len) vs BFME2_Inverse_Sqrt + bounded small-angle timecoded 1-frame chord
				CHECK(rotDelta <= 1e-4f);
				// tolerance: translation error scales linearly with pivot chain radius (maxTrans)
				CHECK(transDelta <= std::max(1e-4f, maxTrans * 1e-4f));
				for (int p = 0; p < tree->Num_Pivots(); ++p)
				{
					CHECK(clip.constVis[(std::size_t)p] == cpu.IsVisible[(std::size_t)p]);
					CHECK(clip.constFade[(std::size_t)p] == cpu.PivotFade[(std::size_t)p]);
				}
			}
			++eligibleChecked;
		};
		for (const HRawAnimClass &raw : contents.RawAnims) checkAnim(raw);
		for (const HCompressedAnimClass &comp : contents.CompressedAnims) checkAnim(comp);
	}
	CHECK(eligibleChecked == 50u);
	MESSAGE("retail corpus checked=" << eligibleChecked << " ineligible=" << ineligibleChecked << " worst_delta=" << worstDelta);
}
