// OpenBFME. GPL-3.0.
// See W3DGpuPoseData.h.

#include "GameEngineDevice/W3DDevice/GameClient/W3DGpuPoseData.h"

#include "Libraries/WWVegas/WW3D2/hcanim.h"
#include "Libraries/WWVegas/WW3D2/hrawanim.h"
#include "Libraries/WWVegas/WW3D2/motchan.h"
#include "Libraries/WWVegas/WW3D2/w3d_file.h"
#include "Libraries/WWVegas/WWMath/quat.h"

#include <algorithm>
#include <cmath>

namespace
{

bool isFiniteQuat(const Quaternion &q)
{
	return std::isfinite(q.X) && std::isfinite(q.Y) && std::isfinite(q.Z) && std::isfinite(q.W);
}

bool isFiniteVec(const Vector3 &v)
{
	return std::isfinite(v.X) && std::isfinite(v.Y) && std::isfinite(v.Z);
}

// Returns true when two quaternion keys across a multi-frame gap rotate far enough that piecewise 1-frame nlerp
// diverges noticeably from direct whole-span nlerp (|cos(theta/2)| < 0.99, i.e. > ~16 degrees across > 1 frame).
bool hasLargeSparseQuatSpan(const float q0[4], const float q1[4])
{
	const double x0 = q0[0], y0 = q0[1], z0 = q0[2], w0 = q0[3];
	const double x1 = q1[0], y1 = q1[1], z1 = q1[2], w1 = q1[3];
	const double len0 = x0 * x0 + y0 * y0 + z0 * z0 + w0 * w0;
	const double len1 = x1 * x1 + y1 * y1 + z1 * z1 + w1 * w1;
	if (!std::isfinite(len0) || !std::isfinite(len1) || len0 <= 0.0 || len1 <= 0.0)
	{
		return true;
	}
	const double dot = std::fabs(x0 * x1 + y0 * y1 + z0 * z1 + w0 * w1);
	if (!std::isfinite(dot))
	{
		return true;
	}
	const double cosHalf = dot / (std::sqrt(len0) * std::sqrt(len1));
	return !std::isfinite(cosHalf) || cosHalf < 0.99;
}

bool isNonUnitQuat(const float q[4])
{
	const double len = (double)q[0] * q[0] + (double)q[1] * q[1] + (double)q[2] * q[2] + (double)q[3] * q[3];
	return !std::isfinite(len) || std::fabs(len - 1.0) > 1e-3;
}

// Rejects compressed timecoded channels with binary-movement step flags, keys starting after frame 0, large-angle
// multi-frame quaternion spans, or non-unit trailing quaternion keys held across later frames (those stay on CPU).
bool hasIncompatibleTimeCodedKeys(const HAnimClass &anim, int numPivots, int numFrames, std::string &reason)
{
	const auto *comp = dynamic_cast<const HCompressedAnimClass *>(&anim);
	if (!comp)
	{
		return false;
	}
	if (comp->Uses_Motion_Channels())
	{
		for (int p = 1; p < numPivots; ++p)
		{
			const BFME2CompressedMotionChannels &vm = comp->Get_Vector_Motion(p);
			for (int slot = 0; slot < CHANNEL_SLOT_COUNT; ++slot)
			{
				const BFME2MotionChannel *ch = vm.Channels[slot].get();
				if (!ch || ch->Get_Encoding() != BFME2MotionChannel::ENCODING_TIMECODED)
				{
					continue;
				}
				const int keys = ch->Get_Num_Keys();
				if (keys > 0 && (ch->Get_Key_Time_Code(0) & 0x7FFFu) > 0u)
				{
					reason = "motion channel starts after frame 0";
					return true;
				}
				for (int k = 0; k < keys; ++k)
				{
					if ((ch->Get_Key_Time_Code(k) & 0x8000u) != 0u)
					{
						reason = "motion channel has step timecode flag";
						return true;
					}
					if (slot == CHANNEL_SLOT_Q && k + 1 < keys)
					{
						const std::uint32_t t0 = ch->Get_Key_Time_Code(k) & 0x7FFFu;
						const std::uint32_t t1 = ch->Get_Key_Time_Code(k + 1) & 0x7FFFu;
						if (t1 > t0 + 1u)
						{
							float q0[4], q1[4];
							ch->Get_Key(k, q0);
							ch->Get_Key(k + 1, q1);
							if (hasLargeSparseQuatSpan(q0, q1))
							{
								reason = "motion timecoded quaternion span exceeds single-frame nlerp bound";
								return true;
							}
						}
					}
				}
				if (slot == CHANNEL_SLOT_Q && keys > 0 && (int)(ch->Get_Key_Time_Code(keys - 1) & 0x7FFFu) < numFrames - 1)
				{
					float qLast[4];
					ch->Get_Key(keys - 1, qLast);
					if (isNonUnitQuat(qLast))
					{
						reason = "motion timecoded trailing quaternion is non-unit";
						return true;
					}
				}
			}
		}
		return false;
	}
	if (comp->Get_Flavor() == ANIM_FLAVOR_TIMECODED)
	{
		for (int p = 1; p < numPivots; ++p)
		{
			const NodeCompressedMotionStruct &nm = comp->Get_Node_Motion(p);
			for (int slot = 0; slot < CHANNEL_SLOT_COUNT; ++slot)
			{
				const TimeCodedMotionChannelClass *ch = nm.tc[slot].get();
				if (!ch)
				{
					continue;
				}
				const int keys = ch->Get_Num_Keys();
				if (keys > 0 && (ch->Get_Key_Time_Code(0) & ~W3D_TIMECODED_BINARY_MOVEMENT_FLAG) > 0u)
				{
					reason = "classic timecoded channel starts after frame 0";
					return true;
				}
				for (int k = 0; k < keys; ++k)
				{
					if ((ch->Get_Key_Time_Code(k) & W3D_TIMECODED_BINARY_MOVEMENT_FLAG) != 0u)
					{
						reason = "classic timecoded channel has step flag";
						return true;
					}
					if (slot == CHANNEL_SLOT_Q && k + 1 < keys)
					{
						const std::uint32_t t0 = ch->Get_Key_Time_Code(k) & ~W3D_TIMECODED_BINARY_MOVEMENT_FLAG;
						const std::uint32_t t1 = ch->Get_Key_Time_Code(k + 1) & ~W3D_TIMECODED_BINARY_MOVEMENT_FLAG;
						if (t1 > t0 + 1u)
						{
							float q0[4], q1[4];
							ch->Get_Key(k, q0);
							ch->Get_Key(k + 1, q1);
							if (hasLargeSparseQuatSpan(q0, q1))
							{
								reason = "classic timecoded quaternion span exceeds single-frame nlerp bound";
								return true;
							}
						}
					}
				}
				if (slot == CHANNEL_SLOT_Q && keys > 0 && (int)(ch->Get_Key_Time_Code(keys - 1) & ~W3D_TIMECODED_BINARY_MOVEMENT_FLAG) < numFrames - 1)
				{
					float qLast[4];
					ch->Get_Key(keys - 1, qLast);
					if (isNonUnitQuat(qLast))
					{
						reason = "classic timecoded trailing quaternion is non-unit";
						return true;
					}
				}
			}
		}
	}
	return false;
}

struct RefQT
{
	float Q[4];
	float T[3];
};

void refComposeBase(bool motionArm, const RefQT &P, const W3DGpuPivotBase &piv, RefQT &W)
{
	const float Px = P.Q[0], Py = P.Q[1], Pz = P.Q[2], Pw = P.Q[3];
	const float bx = piv.qx, by = piv.qy, bz = piv.qz, bw = piv.qw;
	const float tx = piv.tx, ty = piv.ty, tz = piv.tz;
	float ax, ay, az, aw;
	if (motionArm)
	{
		ax = (Py * tz - Pz * ty) + tx * Pw;
		ay = Pw * ty - (Px * tz - tx * Pz);
		az = (Px * ty - Py * tx) + tz * Pw;
		aw = 0.0f - (tz * Pz + Px * tx + Py * ty);
		W.T[0] = P.T[0] + ((Py * az - Pz * ay) + (Pw * ax - Px * aw));
		W.T[1] = P.T[1] + ((Pw * ay - Py * aw) - (Px * az - Pz * ax));
		W.T[2] = P.T[2] + ((Px * ay - Py * ax) + (Pw * az - Pz * aw));
		W.Q[0] = (bz * Py - Pz * by) + bx * Pw + bw * Px;
		W.Q[1] = (Pw * by + bw * Py) - (bz * Px - bx * Pz);
		W.Q[2] = (Px * by - Py * bx) + bw * Pz + bz * Pw;
		W.Q[3] = bw * Pw - (Px * bx + bz * Pz + Py * by);
	}
	else
	{
		ax = (tz * Py - Pz * ty) + Pw * tx;
		ay = Pw * ty - (tz * Px - Pz * tx);
		az = (Px * ty - tx * Py) + tz * Pw;
		aw = 0.0f - (ty * Py + tz * Pz + Px * tx);
		W.T[0] = (az * Py - Pz * ay) + (Pw * ax - Px * aw) + P.T[0];
		W.T[1] = P.T[1] + ((Pw * ay - aw * Py) - (Px * az - Pz * ax));
		W.T[2] = P.T[2] + ((Px * ay - ax * Py) + (Pw * az - Pz * aw));
		W.Q[0] = (bz * Py - Pz * by) + bx * Pw + bw * Px;
		W.Q[1] = (bw * Py + Pw * by) - (Px * bz - bx * Pz);
		W.Q[2] = (by * Px - bx * Py) + Pz * bw + Pw * bz;
		W.Q[3] = Pw * bw - (by * Py + bx * Px + Pz * bz);
	}
}

void refApplyTranslation(bool motionArm, bool hasRotation, RefQT &W, float tx, float ty, float tz)
{
	const float Wx = W.Q[0], Wy = W.Q[1], Wz = W.Q[2], Ww = W.Q[3];
	float ax, ay, az, aw;
	if (motionArm)
	{
		ax = (tz * Wy - Wz * ty) + Ww * tx;
		ay = Ww * ty - (tz * Wx - Wz * tx);
		az = (ty * Wx - tx * Wy) + Ww * tz;
		aw = 0.0f - (ty * Wy + tx * Wx + Wz * tz);
		W.T[0] = W.T[0] + ((az * Wy - Wz * ay) + (Ww * ax - aw * Wx));
		if (hasRotation)
		{
			W.T[1] = W.T[1] + ((Ww * ay - aw * Wy) - (az * Wx - Wz * ax));
			W.T[2] = W.T[2] + ((ay * Wx - ax * Wy) + (Ww * az - Wz * aw));
		}
		else
		{
			W.T[1] = ((Ww * ay - aw * Wy) - (az * Wx - Wz * ax)) + W.T[1];
			W.T[2] = (ay * Wx - ax * Wy) + (Ww * az - Wz * aw) + W.T[2];
		}
		return;
	}
	ax = (tz * Wy - ty * Wz) + tx * Ww;
	az = (ty * Wx - Wy * tx) + tz * Ww;
	if (hasRotation)
	{
		ay = ty * Ww - (tz * Wx - tx * Wz);
		aw = 0.0f - (tx * Wx + ty * Wy + tz * Wz);
		W.T[0] = (Wy * az - ay * Wz) + (ax * Ww - aw * Wx) + W.T[0];
	}
	else
	{
		ay = ty * Ww - (tz * Wx - Wz * tx);
		aw = 0.0f - (tx * Wx + tz * Wz + ty * Wy);
		W.T[0] = W.T[0] + ((az * Wy - ay * Wz) + (ax * Ww - aw * Wx));
	}
	W.T[1] = ((ay * Ww - aw * Wy) - (az * Wx - ax * Wz)) + W.T[1];
	W.T[2] = (ay * Wx - Wy * ax) + (az * Ww - aw * Wz) + W.T[2];
}

void refApplyRotation(bool motionArm, RefQT &W, const float q[4])
{
	const float Wx = W.Q[0], Wy = W.Q[1], Wz = W.Q[2], Ww = W.Q[3];
	const float qx = q[0], qy = q[1], qz = q[2], qw = q[3];
	if (motionArm)
	{
		W.Q[0] = (qz * Wy - qy * Wz) + qx * Ww + qw * Wx;
		W.Q[1] = (qw * Wy + qy * Ww) - (qz * Wx - qx * Wz);
		W.Q[2] = (qy * Wx - qx * Wy) + qw * Wz + qz * Ww;
		W.Q[3] = qw * Ww - (qx * Wx + qz * Wz + qy * Wy);
	}
	else
	{
		W.Q[0] = (qz * Wy - qy * Wz) + qw * Wx + qx * Ww;
		W.Q[1] = (qw * Wy + qy * Ww) - (qz * Wx - qx * Wz);
		W.Q[2] = (qy * Wx - qx * Wy) + qw * Wz + qz * Ww;
		W.Q[3] = qw * Ww - (qz * Wz + qy * Wy + qx * Wx);
	}
}

void refNlerp(float out[4], const float p[4], const float q[4], float alpha)
{
	const float dot = p[0] * q[0] + p[2] * q[2] + p[1] * q[1] + p[3] * q[3];
	const float beta = 1.0f - alpha;
	if (dot < 0.0f)
	{
		out[0] = beta * p[0] - alpha * q[0];
		out[1] = beta * p[1] - alpha * q[1];
		out[2] = beta * p[2] - alpha * q[2];
		out[3] = beta * p[3] - alpha * q[3];
	}
	else
	{
		out[0] = beta * p[0] + alpha * q[0];
		out[1] = beta * p[1] + alpha * q[1];
		out[2] = beta * p[2] + alpha * q[2];
		out[3] = beta * p[3] + alpha * q[3];
	}
	const float len = out[0] * out[0] + out[1] * out[1] + out[2] * out[2] + out[3] * out[3];
	if (len != 0.0f)
	{
		const float inv = 1.0f / std::sqrt(len);
		out[0] *= inv;
		out[1] *= inv;
		out[2] *= inv;
		out[3] *= inv;
	}
}

Matrix3D refMatrixOf(const RefQT &w)
{
	const float x = w.Q[0], y = w.Q[1], z = w.Q[2], qw = w.Q[3];
	const float two = 2.0f;
	const float xx2 = x * x * two;
	const float xz2 = x * z * two;
	const float zz2 = z * z * two;
	const float yx2 = y * x * two;
	const float wz2 = qw * z * two;
	const float yw2 = y * qw * two;
	const float xw2 = x * qw * two;
	const float yz2 = y * z * two;
	const float one_yy = 1.0f - y * y * two;
	Matrix3D m;
	m.Row[0][0] = one_yy - zz2;
	m.Row[0][1] = yx2 - wz2;
	m.Row[0][2] = yw2 + xz2;
	m.Row[0][3] = w.T[0];
	m.Row[1][0] = wz2 + yx2;
	m.Row[1][1] = (1.0f - zz2) - xx2;
	m.Row[1][2] = yz2 - xw2;
	m.Row[1][3] = w.T[1];
	m.Row[2][0] = xz2 - yw2;
	m.Row[2][1] = yz2 + xw2;
	m.Row[2][2] = one_yy - xx2;
	m.Row[2][3] = w.T[2];
	return m;
}

void refSampleClip(const std::vector<W3DGpuChannelSample> &samples, const W3DGpuClipHeader &hdr, std::uint32_t piv, float frame, bool rawNearest,
	float outT[3], float outQ[4], bool &outHasRot)
{
	if (rawNearest)
	{
		int iframe = (int)std::lrint(frame);
		if (iframe >= (int)hdr.numFrames || iframe < 0)
		{
			iframe = 0;
		}
		const W3DGpuChannelSample &s = samples[(std::size_t)hdr.sampleOffset + (std::size_t)iframe * hdr.numPivots + piv];
		outT[0] = s.tx;
		outT[1] = s.ty;
		outT[2] = s.tz;
		outQ[0] = s.qx;
		outQ[1] = s.qy;
		outQ[2] = s.qz;
		outQ[3] = s.qw;
		outHasRot = (s.flags & W3D_GPU_SAMPLE_FLAG_HAS_ROT) != 0u;
		return;
	}
	const int t = (int)frame;
	const float ratio = frame - (float)t;
	const std::uint32_t f0 = (t < 0) ? 0u : std::min<std::uint32_t>((std::uint32_t)t, hdr.numFrames - 1u);
	std::uint32_t f1 = f0 + 1u;
	if (f1 >= hdr.numFrames)
	{
		f1 = (hdr.flags & W3D_GPU_CLIP_FLAG_RAW) != 0u ? 0u : (hdr.numFrames - 1u);
	}
	const W3DGpuChannelSample &s0 = samples[(std::size_t)hdr.sampleOffset + (std::size_t)f0 * hdr.numPivots + piv];
	const bool rawClip = (hdr.flags & W3D_GPU_CLIP_FLAG_RAW) != 0u;
	outHasRot = rawClip || ((s0.flags & W3D_GPU_SAMPLE_FLAG_HAS_ROT) != 0u);
	const bool streamNlerp = (s0.flags & W3D_GPU_SAMPLE_FLAG_STREAM_NLERP) != 0u;
	if (ratio == 0.0f)
	{
		outT[0] = s0.tx;
		outT[1] = s0.ty;
		outT[2] = s0.tz;
		if (streamNlerp && outHasRot)
		{
			const W3DGpuChannelSample &s1 = samples[(std::size_t)hdr.sampleOffset + (std::size_t)f1 * hdr.numPivots + piv];
			const float q0[4] = { s0.qx, s0.qy, s0.qz, s0.qw };
			const float q1[4] = { s1.qx, s1.qy, s1.qz, s1.qw };
			refNlerp(outQ, q0, q1, 0.0f);
		}
		else
		{
			outQ[0] = s0.qx;
			outQ[1] = s0.qy;
			outQ[2] = s0.qz;
			outQ[3] = s0.qw;
		}
		return;
	}
	const W3DGpuChannelSample &s1 = samples[(std::size_t)hdr.sampleOffset + (std::size_t)f1 * hdr.numPivots + piv];
	outHasRot = outHasRot || ((s1.flags & W3D_GPU_SAMPLE_FLAG_HAS_ROT) != 0u);
	outT[0] = s0.tx + (s1.tx - s0.tx) * ratio;
	outT[1] = s0.ty + (s1.ty - s0.ty) * ratio;
	outT[2] = s0.tz + (s1.tz - s0.tz) * ratio;
	if (outHasRot)
	{
		const float q0[4] = { s0.qx, s0.qy, s0.qz, s0.qw };
		const float q1[4] = { s1.qx, s1.qy, s1.qz, s1.qw };
		refNlerp(outQ, q0, q1, ratio);
	}
	else
	{
		outQ[0] = 0.0f;
		outQ[1] = 0.0f;
		outQ[2] = 0.0f;
		outQ[3] = 1.0f;
	}
}

const char *const kGpuPoseComputeGlsl = R"GLSL(
#version 450

layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

struct PivotBase {
	float tx, ty, tz;
	int parentIdx;
	float qx, qy, qz, qw;
};

struct ChannelSample {
	float tx, ty, tz;
	uint flags;
	float qx, qy, qz, qw;
};

struct ClipHeader {
	uint sampleOffset;
	uint numFrames;
	uint numPivots;
	uint flags;
};

struct PoseJob {
	uint paletteOffset;
	uint hierarchyOffset;
	uint pivotCount;
	uint clip0Index;
	float frame0;
	int clip1Index;
	float frame1;
	float blendPct;
	float scaleFactor;
	uint pad0, pad1, pad2;
};

layout(rgba32f, set = 0, binding = 0) uniform writeonly restrict image2D u_palette;
layout(std430, set = 0, binding = 1) restrict readonly buffer PivotsBuffer { PivotBase pivots[]; };
layout(std430, set = 0, binding = 2) restrict readonly buffer ClipsBuffer { ClipHeader clips[]; };
layout(std430, set = 0, binding = 3) restrict readonly buffer SamplesBuffer { ChannelSample samples[]; };
layout(std430, set = 0, binding = 4) restrict readonly buffer JobsBuffer { PoseJob jobs[]; };

layout(push_constant, std430) uniform Params {
	uint jobCount;
	uint paletteWidthMask;
	uint paletteWidthShift;
	uint paletteHeight;
} params;

const uint MAX_PIVOTS = 128u;
const uint CLIP_FLAG_RAW = 1u;
const uint CLIP_FLAG_MOTION_ARM = 2u;
const uint SAMPLE_FLAG_HAS_ROT = 1u;
const uint SAMPLE_FLAG_STREAM_NLERP = 2u;

void composeBase(bool motionArm, vec4 Pq, vec3 Pt, PivotBase piv, out vec4 Wq, out vec3 Wt) {
	float Px = Pq.x, Py = Pq.y, Pz = Pq.z, Pw = Pq.w;
	float bx = piv.qx, by = piv.qy, bz = piv.qz, bw = piv.qw;
	float tx = piv.tx, ty = piv.ty, tz = piv.tz;
	float ax, ay, az, aw;
	if (motionArm) {
		ax = (Py * tz - Pz * ty) + tx * Pw;
		ay = Pw * ty - (Px * tz - tx * Pz);
		az = (Px * ty - Py * tx) + tz * Pw;
		aw = 0.0 - (tz * Pz + Px * tx + Py * ty);
		Wt.x = Pt.x + ((Py * az - Pz * ay) + (Pw * ax - Px * aw));
		Wt.y = Pt.y + ((Pw * ay - Py * aw) - (Px * az - Pz * ax));
		Wt.z = Pt.z + ((Px * ay - Py * ax) + (Pw * az - Pz * aw));
		Wq.x = (bz * Py - Pz * by) + bx * Pw + bw * Px;
		Wq.y = (Pw * by + bw * Py) - (bz * Px - bx * Pz);
		Wq.z = (Px * by - Py * bx) + bw * Pz + bz * Pw;
		Wq.w = bw * Pw - (Px * bx + bz * Pz + Py * by);
	} else {
		ax = (tz * Py - Pz * ty) + Pw * tx;
		ay = Pw * ty - (tz * Px - Pz * tx);
		az = (Px * ty - tx * Py) + tz * Pw;
		aw = 0.0 - (ty * Py + tz * Pz + Px * tx);
		Wt.x = (az * Py - Pz * ay) + (Pw * ax - Px * aw) + Pt.x;
		Wt.y = Pt.y + ((Pw * ay - aw * Py) - (Px * az - Pz * ax));
		Wt.z = Pt.z + ((Px * ay - ax * Py) + (Pw * az - Pz * aw));
		Wq.x = (bz * Py - Pz * by) + bx * Pw + bw * Px;
		Wq.y = (bw * Py + Pw * by) - (Px * bz - bx * Pz);
		Wq.z = (by * Px - bx * Py) + Pz * bw + Pw * bz;
		Wq.w = Pw * bw - (by * Py + bx * Px + Pz * bz);
	}
}

void applyTranslation(bool motionArm, bool hasRotation, vec4 Wq, inout vec3 Wt, vec3 t) {
	float Wx = Wq.x, Wy = Wq.y, Wz = Wq.z, Ww = Wq.w;
	float tx = t.x, ty = t.y, tz = t.z;
	float ax, ay, az, aw;
	if (motionArm) {
		ax = (tz * Wy - Wz * ty) + Ww * tx;
		ay = Ww * ty - (tz * Wx - Wz * tx);
		az = (ty * Wx - tx * Wy) + Ww * tz;
		aw = 0.0 - (ty * Wy + tx * Wx + Wz * tz);
		Wt.x = Wt.x + ((az * Wy - Wz * ay) + (Ww * ax - aw * Wx));
		if (hasRotation) {
			Wt.y = Wt.y + ((Ww * ay - aw * Wy) - (az * Wx - Wz * ax));
			Wt.z = Wt.z + ((ay * Wx - ax * Wy) + (Ww * az - Wz * aw));
		} else {
			Wt.y = ((Ww * ay - aw * Wy) - (az * Wx - Wz * ax)) + Wt.y;
			Wt.z = (ay * Wx - ax * Wy) + (Ww * az - Wz * aw) + Wt.z;
		}
		return;
	}
	ax = (tz * Wy - ty * Wz) + tx * Ww;
	az = (ty * Wx - Wy * tx) + tz * Ww;
	if (hasRotation) {
		ay = ty * Ww - (tz * Wx - tx * Wz);
		aw = 0.0 - (tx * Wx + ty * Wy + tz * Wz);
		Wt.x = (Wy * az - ay * Wz) + (ax * Ww - aw * Wx) + Wt.x;
	} else {
		ay = ty * Ww - (tz * Wx - Wz * tx);
		aw = 0.0 - (tx * Wx + tz * Wz + ty * Wy);
		Wt.x = Wt.x + ((az * Wy - ay * Wz) + (ax * Ww - aw * Wx));
	}
	Wt.y = ((ay * Ww - aw * Wy) - (az * Wx - ax * Wz)) + Wt.y;
	Wt.z = (ay * Wx - Wy * ax) + (az * Ww - aw * Wz) + Wt.z;
}

void applyRotation(bool motionArm, inout vec4 Wq, vec4 q) {
	float Wx = Wq.x, Wy = Wq.y, Wz = Wq.z, Ww = Wq.w;
	float qx = q.x, qy = q.y, qz = q.z, qw = q.w;
	if (motionArm) {
		Wq.x = (qz * Wy - qy * Wz) + qx * Ww + qw * Wx;
		Wq.y = (qw * Wy + qy * Ww) - (qz * Wx - qx * Wz);
		Wq.z = (qy * Wx - qx * Wy) + qw * Wz + qz * Ww;
		Wq.w = qw * Ww - (qx * Wx + qz * Wz + qy * Wy);
	} else {
		Wq.x = (qz * Wy - qy * Wz) + qw * Wx + qx * Ww;
		Wq.y = (qw * Wy + qy * Ww) - (qz * Wx - qx * Wz);
		Wq.z = (qy * Wx - qx * Wy) + qw * Wz + qz * Ww;
		Wq.w = qw * Ww - (qz * Wz + qy * Wy + qx * Wx);
	}
}

vec4 bfme2Nlerp(vec4 p, vec4 q, float alpha) {
	float d = p.x * q.x + p.z * q.z + p.y * q.y + p.w * q.w;
	float beta = 1.0 - alpha;
	vec4 r = (d < 0.0) ? (beta * p - alpha * q) : (beta * p + alpha * q);
	float len = r.x * r.x + r.y * r.y + r.z * r.z + r.w * r.w;
	if (len != 0.0) {
		r *= inversesqrt(len);
	}
	return r;
}

void sampleClip(ClipHeader hdr, uint piv, float frame, bool rawNearest, out vec3 outT, out vec4 outQ, out bool outHasRot) {
	if (rawNearest) {
		int iframe = int(roundEven(frame));
		if (iframe >= int(hdr.numFrames) || iframe < 0) {
			iframe = 0;
		}
		ChannelSample s = samples[hdr.sampleOffset + uint(iframe) * hdr.numPivots + piv];
		outT = vec3(s.tx, s.ty, s.tz);
		outQ = vec4(s.qx, s.qy, s.qz, s.qw);
		outHasRot = (s.flags & SAMPLE_FLAG_HAS_ROT) != 0u;
		return;
	}
	int t = int(frame);
	float ratio = frame - float(t);
	uint f0 = (t < 0) ? 0u : min(uint(t), hdr.numFrames - 1u);
	uint f1 = f0 + 1u;
	if (f1 >= hdr.numFrames) {
		f1 = ((hdr.flags & CLIP_FLAG_RAW) != 0u) ? 0u : (hdr.numFrames - 1u);
	}
	ChannelSample s0 = samples[hdr.sampleOffset + f0 * hdr.numPivots + piv];
	bool rawClip = (hdr.flags & CLIP_FLAG_RAW) != 0u;
	outHasRot = rawClip || ((s0.flags & SAMPLE_FLAG_HAS_ROT) != 0u);
	bool streamNlerp = (s0.flags & SAMPLE_FLAG_STREAM_NLERP) != 0u;
	if (ratio == 0.0) {
		outT = vec3(s0.tx, s0.ty, s0.tz);
		if (streamNlerp && outHasRot) {
			ChannelSample s1 = samples[hdr.sampleOffset + f1 * hdr.numPivots + piv];
			outQ = bfme2Nlerp(vec4(s0.qx, s0.qy, s0.qz, s0.qw), vec4(s1.qx, s1.qy, s1.qz, s1.qw), 0.0);
		} else {
			outQ = vec4(s0.qx, s0.qy, s0.qz, s0.qw);
		}
		return;
	}
	ChannelSample s1 = samples[hdr.sampleOffset + f1 * hdr.numPivots + piv];
	outHasRot = outHasRot || ((s1.flags & SAMPLE_FLAG_HAS_ROT) != 0u);
	outT = vec3(s0.tx, s0.ty, s0.tz) + (vec3(s1.tx, s1.ty, s1.tz) - vec3(s0.tx, s0.ty, s0.tz)) * ratio;
	if (outHasRot) {
		outQ = bfme2Nlerp(vec4(s0.qx, s0.qy, s0.qz, s0.qw), vec4(s1.qx, s1.qy, s1.qz, s1.qw), ratio);
	} else {
		outQ = vec4(0.0, 0.0, 0.0, 1.0);
	}
}

void storeMatrix(uint baseTexel, uint bone, vec4 q, vec3 t) {
	float x = q.x, y = q.y, z = q.z, qw = q.w;
	float xx2 = x * x * 2.0;
	float xz2 = x * z * 2.0;
	float zz2 = z * z * 2.0;
	float yx2 = y * x * 2.0;
	float wz2 = qw * z * 2.0;
	float yw2 = y * qw * 2.0;
	float xw2 = x * qw * 2.0;
	float yz2 = y * z * 2.0;
	float one_yy = 1.0 - y * y * 2.0;
	vec4 r0 = vec4(one_yy - zz2, yx2 - wz2, yw2 + xz2, t.x);
	vec4 r1 = vec4(wz2 + yx2, (1.0 - zz2) - xx2, yz2 - xw2, t.y);
	vec4 r2 = vec4(xz2 - yw2, yz2 + xw2, one_yy - xx2, t.z);
	uint idx0 = baseTexel + bone * 3u;
	uint idx1 = idx0 + 1u;
	uint idx2 = idx0 + 2u;
	uint y0 = idx0 >> params.paletteWidthShift;
	uint y1 = idx1 >> params.paletteWidthShift;
	uint y2 = idx2 >> params.paletteWidthShift;
	if (y0 < params.paletteHeight) imageStore(u_palette, ivec2(int(idx0 & params.paletteWidthMask), int(y0)), r0);
	if (y1 < params.paletteHeight) imageStore(u_palette, ivec2(int(idx1 & params.paletteWidthMask), int(y1)), r1);
	if (y2 < params.paletteHeight) imageStore(u_palette, ivec2(int(idx2 & params.paletteWidthMask), int(y2)), r2);
}

void main() {
	uint jid = gl_GlobalInvocationID.x;
	if (jid >= params.jobCount) {
		return;
	}
	PoseJob job = jobs[jid];
	uint pivotCount = min(job.pivotCount, MAX_PIVOTS);
	if (pivotCount == 0u) {
		return;
	}

	vec4 worldQ[MAX_PIVOTS];
	vec3 worldT[MAX_PIVOTS];
	worldQ[0] = vec4(0.0, 0.0, 0.0, 1.0);
	worldT[0] = vec3(0.0);
	storeMatrix(job.paletteOffset, 0u, worldQ[0], worldT[0]);

	ClipHeader c0 = clips[job.clip0Index];
	bool blended = job.clip1Index >= 0;

	if (!blended) {
		bool isRaw = (c0.flags & CLIP_FLAG_RAW) != 0u;
		bool motionArm = (!isRaw) && ((c0.flags & CLIP_FLAG_MOTION_ARM) != 0u);
		for (uint p = 1u; p < pivotCount; ++p) {
			PivotBase piv = pivots[job.hierarchyOffset + p];
			uint parent = uint(max(piv.parentIdx, 0));
			vec4 Wq;
			vec3 Wt;
			composeBase(motionArm, worldQ[parent], worldT[parent], piv, Wq, Wt);
			if (p < c0.numPivots) {
				vec3 trans;
				vec4 q;
				bool hasRot;
				sampleClip(c0, p, job.frame0, isRaw, trans, q, hasRot);
				if (motionArm || job.scaleFactor != 1.0) {
					trans *= job.scaleFactor;
				}
				applyTranslation(motionArm, hasRot, Wq, Wt, trans);
				if (hasRot) {
					applyRotation(motionArm, Wq, q);
				}
			}
			worldQ[p] = Wq;
			worldT[p] = Wt;
			storeMatrix(job.paletteOffset, p, Wq, Wt);
		}
	} else {
		ClipHeader c1 = clips[uint(job.clip1Index)];
		uint numAnimPivots = min(c0.numPivots, c1.numPivots);
		for (uint p = 1u; p < pivotCount; ++p) {
			PivotBase piv = pivots[job.hierarchyOffset + p];
			uint parent = uint(max(piv.parentIdx, 0));
			vec4 Wq;
			vec3 Wt;
			composeBase(false, worldQ[parent], worldT[parent], piv, Wq, Wt);
			if (p < numAnimPivots) {
				vec3 t0, t1;
				vec4 q0, q1;
				bool got0, got1;
				sampleClip(c0, p, job.frame0, false, t0, q0, got0);
				sampleClip(c1, p, job.frame1, false, t1, q1, got1);
				vec3 lerped = (t1 - t0) * job.blendPct + t0;
				if (job.scaleFactor != 1.0) {
					lerped *= job.scaleFactor;
				}
				bool hasRot = got0 || got1;
				applyTranslation(false, hasRot, Wq, Wt, lerped);
				if (hasRot) {
					if (!got0) q0 = vec4(0.0, 0.0, 0.0, 1.0);
					if (!got1) q1 = vec4(0.0, 0.0, 0.0, 1.0);
					vec4 q = bfme2Nlerp(q0, q1, job.blendPct);
					applyRotation(false, Wq, q);
				}
			}
			worldQ[p] = Wq;
			worldT[p] = Wt;
			storeMatrix(job.paletteOffset, p, Wq, Wt);
		}
	}
}
)GLSL";

} // namespace

const W3DGpuHierarchyEntry &W3DGpuPoseBank::ensureHierarchy(const HTreeClass &tree)
{
	auto it = m_hierarchyMap.find(&tree);
	if (it != m_hierarchyMap.end())
	{
		return it->second;
	}
	W3DGpuHierarchyEntry entry;
	const int count = tree.Num_Pivots();
	if (count <= 0 || (std::uint32_t)count > W3D_GPU_MAX_PIVOTS)
	{
		entry.ineligibleReason = "pivot count out of GPU range";
		return m_hierarchyMap.emplace(&tree, std::move(entry)).first->second;
	}
	std::vector<W3DGpuPivotBase> packed((std::size_t)count);
	for (int p = 0; p < count; ++p)
	{
		const PivotClass &piv = tree.Get_Pivot(p);
		if (p == 0 && piv.ParentIdx != -1)
		{
			entry.ineligibleReason = "root pivot has non-root parent";
			return m_hierarchyMap.emplace(&tree, std::move(entry)).first->second;
		}
		if (p > 0 && (piv.ParentIdx < 0 || piv.ParentIdx >= p))
		{
			entry.ineligibleReason = "pivot parent out of topological order";
			return m_hierarchyMap.emplace(&tree, std::move(entry)).first->second;
		}
		if (!isFiniteVec(piv.BaseTrans) || !isFiniteQuat(piv.BaseQuat))
		{
			entry.ineligibleReason = "non-finite pivot base transform";
			return m_hierarchyMap.emplace(&tree, std::move(entry)).first->second;
		}
		packed[(std::size_t)p] = W3DGpuPivotBase{
			piv.BaseTrans.X, piv.BaseTrans.Y, piv.BaseTrans.Z, piv.ParentIdx,
			piv.BaseQuat.X, piv.BaseQuat.Y, piv.BaseQuat.Z, piv.BaseQuat.W
		};
	}
	entry.offset = (std::uint32_t)m_pivots.size();
	entry.pivotCount = (std::uint32_t)count;
	entry.eligible = true;
	m_pivots.insert(m_pivots.end(), packed.begin(), packed.end());
	++m_bakedHierarchies;
	++m_version;
	return m_hierarchyMap.emplace(&tree, std::move(entry)).first->second;
}

const W3DGpuHierarchyEntry *W3DGpuPoseBank::findHierarchy(const HTreeClass &tree) const
{
	const auto it = m_hierarchyMap.find(&tree);
	return it != m_hierarchyMap.end() ? &it->second : nullptr;
}

const W3DGpuClipEntry *W3DGpuPoseBank::findClip(const HTreeClass &tree, const HAnimClass &anim) const
{
	const auto it = m_clipMap.find(std::make_pair(&tree, &anim));
	return it != m_clipMap.end() ? &it->second : nullptr;
}

const W3DGpuClipEntry &W3DGpuPoseBank::ensureClip(const HTreeClass &tree, const HAnimClass &anim)
{
	const auto key = std::make_pair(&tree, &anim);
	auto it = m_clipMap.find(key);
	if (it != m_clipMap.end())
	{
		return it->second;
	}
	W3DGpuClipEntry entry;
	const W3DGpuHierarchyEntry &hier = ensureHierarchy(tree);
	if (!hier.eligible)
	{
		entry.ineligibleReason = hier.ineligibleReason;
		return m_clipMap.emplace(key, std::move(entry)).first->second;
	}
	const int numFrames = anim.Get_Num_Frames();
	if (numFrames <= 0 || (std::uint32_t)numFrames > W3D_GPU_MAX_CLIP_FRAMES)
	{
		entry.ineligibleReason = "frame count out of GPU range";
		return m_clipMap.emplace(key, std::move(entry)).first->second;
	}
	const int treePivots = tree.Num_Pivots();
	const int animPivots = anim.Get_Num_Pivots();
	const int numPivots = std::min(treePivots, std::max(0, animPivots));
	if (numPivots <= 0)
	{
		entry.ineligibleReason = "clip has zero pivots";
		return m_clipMap.emplace(key, std::move(entry)).first->second;
	}
	if (hasIncompatibleTimeCodedKeys(anim, numPivots, numFrames, entry.ineligibleReason))
	{
		return m_clipMap.emplace(key, std::move(entry)).first->second;
	}

	const auto *raw = dynamic_cast<const HRawAnimClass *>(&anim);
	const auto *comp = dynamic_cast<const HCompressedAnimClass *>(&anim);
	std::uint32_t clipFlags = 0u;
	if (raw)
	{
		clipFlags |= W3D_GPU_CLIP_FLAG_RAW;
	}
	else if (comp && comp->Uses_Motion_Channels())
	{
		clipFlags |= W3D_GPU_CLIP_FLAG_MOTION_ARM;
	}

	std::vector<std::uint8_t> constVis((std::size_t)treePivots, (std::uint8_t)1u);
	std::vector<float> constFade((std::size_t)treePivots, 1.0f);
	std::vector<W3DGpuChannelSample> packed((std::size_t)numFrames * (std::size_t)numPivots);

	for (int f = 0; f < numFrames; ++f)
	{
		const float ff = (float)f;
		for (int p = 0; p < numPivots; ++p)
		{
			if (p == 0)
			{
				// Root pivot (0) is never animated by HTreeClass::Anim_Pose / Anim_Pose_Raw / Blend_Pose.
				continue;
			}
			if (!anim.Frame_Is_Defined(p, ff))
			{
				entry.ineligibleReason = "clip has undefined frame";
				return m_clipMap.emplace(key, std::move(entry)).first->second;
			}
			const std::uint8_t vis = anim.Get_Visibility(p, ff) ? (std::uint8_t)1u : (std::uint8_t)0u;
			const float fade = anim.Get_Fade(p, ff);
			if (!std::isfinite(fade))
			{
				entry.ineligibleReason = "clip has non-finite fade";
				return m_clipMap.emplace(key, std::move(entry)).first->second;
			}
			if (f == 0)
			{
				constVis[(std::size_t)p] = vis;
				constFade[(std::size_t)p] = fade;
			}
			else if (vis != constVis[(std::size_t)p] || fade != constFade[(std::size_t)p])
			{
				entry.ineligibleReason = "clip has animated visibility or fade";
				return m_clipMap.emplace(key, std::move(entry)).first->second;
			}

			Vector3 trans(0.0f, 0.0f, 0.0f);
			Quaternion q(0.0f, 0.0f, 0.0f, 1.0f);
			bool hasRot = false;
			bool streamNlerp = false;
			if (raw)
			{
				const NodeMotionStruct &nm = raw->Get_Node_Motion(p);
				if (nm.X) nm.X->Get_Vector(f, &trans.X);
				if (nm.Y) nm.Y->Get_Vector(f, &trans.Y);
				if (nm.Z) nm.Z->Get_Vector(f, &trans.Z);
				if (nm.Q)
				{
					nm.Q->Get_Vector_As_Quat(f, q);
					hasRot = true;
				}
			}
			else
			{
				anim.Get_Translation(trans, p, ff);
				// For AdaptiveDelta / BFME2 stream quaternion channels, store the raw unnormalised decoded key so
				// nlerp between integer frames matches AdaptiveDeltaMotionChannelClass / BFME2MotionChannel exactly.
				if (comp && comp->Uses_Motion_Channels())
				{
					const BFME2MotionChannel *qch = comp->Get_Vector_Motion(p).Channels[CHANNEL_SLOT_Q].get();
					if (qch && qch->Get_Encoding() != BFME2MotionChannel::ENCODING_TIMECODED && qch->Get_Num_Keys() > 0)
					{
						float rawQ[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
						qch->Get_Key(std::min(f, qch->Get_Num_Keys() - 1), rawQ);
						q.Set(rawQ[0], rawQ[1], rawQ[2], rawQ[3]);
						hasRot = true;
						streamNlerp = true;
					}
					else
					{
						hasRot = anim.Get_Orientation(q, p, ff);
					}
				}
				else if (comp && comp->Get_Flavor() == ANIM_FLAVOR_ADAPTIVE_DELTA)
				{
					const AdaptiveDeltaMotionChannelClass *qch = comp->Get_Node_Motion(p).ad[CHANNEL_SLOT_Q].get();
					if (qch && qch->Get_Num_Keys() > 0)
					{
						float rawQ[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
						qch->Get_Key(std::min(f, qch->Get_Num_Keys() - 1), rawQ);
						q.Set(rawQ[0], rawQ[1], rawQ[2], rawQ[3]);
						hasRot = true;
						streamNlerp = true;
					}
					else
					{
						hasRot = anim.Get_Orientation(q, p, ff);
					}
				}
				else
				{
					hasRot = anim.Get_Orientation(q, p, ff);
				}
				if (!hasRot)
				{
					q.Make_Identity();
				}
			}
			if (!isFiniteVec(trans) || !isFiniteQuat(q))
			{
				entry.ineligibleReason = "clip has non-finite transform sample";
				return m_clipMap.emplace(key, std::move(entry)).first->second;
			}
			const std::uint32_t sampleFlags = (hasRot ? W3D_GPU_SAMPLE_FLAG_HAS_ROT : 0u) |
				(streamNlerp ? W3D_GPU_SAMPLE_FLAG_STREAM_NLERP : 0u);
			packed[(std::size_t)f * (std::size_t)numPivots + (std::size_t)p] = W3DGpuChannelSample{
				trans.X, trans.Y, trans.Z, sampleFlags,
				q.X, q.Y, q.Z, q.W
			};
		}
	}

	W3DGpuClipHeader hdr;
	hdr.sampleOffset = (std::uint32_t)m_samples.size();
	hdr.numFrames = (std::uint32_t)numFrames;
	hdr.numPivots = (std::uint32_t)numPivots;
	hdr.flags = clipFlags;

	entry.clipIndex = (std::uint32_t)m_clips.size();
	entry.numFrames = hdr.numFrames;
	entry.numPivots = hdr.numPivots;
	entry.flags = hdr.flags;
	entry.eligible = true;
	entry.inexactSingle = raw != nullptr;
	entry.constVis = std::move(constVis);
	entry.constFade = std::move(constFade);

	m_clips.push_back(hdr);
	m_samples.insert(m_samples.end(), packed.begin(), packed.end());
	++m_bakedClips;
	++m_version;
	return m_clipMap.emplace(key, std::move(entry)).first->second;
}

bool W3DGpuPoseBank::frameInRange(const W3DGpuClipEntry &clip, float frame)
{
	if (!clip.eligible || clip.numFrames == 0u || !std::isfinite(frame))
	{
		return false;
	}
	return frame >= 0.0f && frame <= (float)(clip.numFrames - 1u);
}

void W3DGpuPoseBank::clear()
{
	m_hierarchyMap.clear();
	m_clipMap.clear();
	m_pivots.clear();
	m_clips.clear();
	m_samples.clear();
	m_version = 0u;
	m_bakedHierarchies = 0u;
	m_bakedClips = 0u;
}

const char *W3D_Gpu_Pose_Compute_GLSL()
{
	return kGpuPoseComputeGlsl;
}

bool W3D_Gpu_Pose_Evaluate_Ref(const W3DGpuPoseBank &bank, const W3DGpuPoseJob &job, std::vector<Matrix3D> &outTransforms)
{
	if (job.pivotCount == 0u || job.pivotCount > W3D_GPU_MAX_PIVOTS)
	{
		return false;
	}
	if ((std::size_t)job.hierarchyOffset + job.pivotCount > bank.pivots().size())
	{
		return false;
	}
	if (job.clip0Index >= bank.clips().size())
	{
		return false;
	}
	const bool blended = job.clip1Index >= 0;
	if (blended && (std::size_t)job.clip1Index >= bank.clips().size())
	{
		return false;
	}
	const W3DGpuClipHeader &c0 = bank.clips()[job.clip0Index];
	if (c0.numFrames == 0u || (std::size_t)c0.sampleOffset + (std::size_t)c0.numFrames * c0.numPivots > bank.samples().size())
	{
		return false;
	}
	if (blended)
	{
		const W3DGpuClipHeader &c1 = bank.clips()[(std::size_t)job.clip1Index];
		if (c1.numFrames == 0u || (std::size_t)c1.sampleOffset + (std::size_t)c1.numFrames * c1.numPivots > bank.samples().size())
		{
			return false;
		}
	}

	RefQT world[W3D_GPU_MAX_PIVOTS];
	world[0] = RefQT{ { 0.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.0f } };
	outTransforms.resize(job.pivotCount);
	outTransforms[0] = refMatrixOf(world[0]);

	const auto &pivots = bank.pivots();
	const auto &samples = bank.samples();

	if (!blended)
	{
		const bool isRaw = (c0.flags & W3D_GPU_CLIP_FLAG_RAW) != 0u;
		const bool motionArm = (!isRaw) && ((c0.flags & W3D_GPU_CLIP_FLAG_MOTION_ARM) != 0u);
		for (std::uint32_t p = 1u; p < job.pivotCount; ++p)
		{
			const W3DGpuPivotBase &piv = pivots[(std::size_t)job.hierarchyOffset + p];
			const std::uint32_t parent = piv.parentIdx > 0 ? (std::uint32_t)piv.parentIdx : 0u;
			RefQT W;
			refComposeBase(motionArm, world[parent], piv, W);
			if (p < c0.numPivots)
			{
				float trans[3], q[4];
				bool hasRot = false;
				refSampleClip(samples, c0, p, job.frame0, isRaw, trans, q, hasRot);
				if (motionArm || job.scaleFactor != 1.0f)
				{
					trans[0] *= job.scaleFactor;
					trans[1] *= job.scaleFactor;
					trans[2] *= job.scaleFactor;
				}
				refApplyTranslation(motionArm, hasRot, W, trans[0], trans[1], trans[2]);
				if (hasRot)
				{
					refApplyRotation(motionArm, W, q);
				}
			}
			world[p] = W;
			outTransforms[p] = refMatrixOf(W);
		}
	}
	else
	{
		const W3DGpuClipHeader &c1 = bank.clips()[(std::size_t)job.clip1Index];
		const std::uint32_t numAnimPivots = std::min(c0.numPivots, c1.numPivots);
		for (std::uint32_t p = 1u; p < job.pivotCount; ++p)
		{
			const W3DGpuPivotBase &piv = pivots[(std::size_t)job.hierarchyOffset + p];
			const std::uint32_t parent = piv.parentIdx > 0 ? (std::uint32_t)piv.parentIdx : 0u;
			RefQT W;
			refComposeBase(false, world[parent], piv, W);
			if (p < numAnimPivots)
			{
				float t0[3], t1[3], q0[4], q1[4];
				bool got0 = false, got1 = false;
				refSampleClip(samples, c0, p, job.frame0, false, t0, q0, got0);
				refSampleClip(samples, c1, p, job.frame1, false, t1, q1, got1);
				float lerped[3] = {
					(t1[0] - t0[0]) * job.blendPct + t0[0],
					(t1[1] - t0[1]) * job.blendPct + t0[1],
					(t1[2] - t0[2]) * job.blendPct + t0[2],
				};
				if (job.scaleFactor != 1.0f)
				{
					lerped[0] *= job.scaleFactor;
					lerped[1] *= job.scaleFactor;
					lerped[2] *= job.scaleFactor;
				}
				const bool hasRot = got0 || got1;
				refApplyTranslation(false, hasRot, W, lerped[0], lerped[1], lerped[2]);
				if (hasRot)
				{
					if (!got0) { q0[0] = 0.0f; q0[1] = 0.0f; q0[2] = 0.0f; q0[3] = 1.0f; }
					if (!got1) { q1[0] = 0.0f; q1[1] = 0.0f; q1[2] = 0.0f; q1[3] = 1.0f; }
					float q[4];
					refNlerp(q, q0, q1, job.blendPct);
					refApplyRotation(false, W, q);
				}
			}
			world[p] = W;
			outTransforms[p] = refMatrixOf(W);
		}
	}
	return true;
}

bool W3D_Gpu_Pose_Bone_Translation_Ref(const W3DGpuPoseBank &bank, const W3DGpuPoseJob &job,
	const std::vector<std::uint32_t> &boneChain, Vector3 &outTranslation)
{
	if (job.pivotCount == 0u || job.pivotCount > W3D_GPU_MAX_PIVOTS)
	{
		return false;
	}
	if ((std::size_t)job.hierarchyOffset + job.pivotCount > bank.pivots().size())
	{
		return false;
	}
	if (job.clip0Index >= bank.clips().size())
	{
		return false;
	}
	const bool blended = job.clip1Index >= 0;
	if (blended && (std::size_t)job.clip1Index >= bank.clips().size())
	{
		return false;
	}
	const W3DGpuClipHeader &c0 = bank.clips()[job.clip0Index];
	if (c0.numFrames == 0u || (std::size_t)c0.sampleOffset + (std::size_t)c0.numFrames * c0.numPivots > bank.samples().size())
	{
		return false;
	}
	if (blended)
	{
		const W3DGpuClipHeader &c1 = bank.clips()[(std::size_t)job.clip1Index];
		if (c1.numFrames == 0u || (std::size_t)c1.sampleOffset + (std::size_t)c1.numFrames * c1.numPivots > bank.samples().size())
		{
			return false;
		}
	}
	if (boneChain.empty())
	{
		outTranslation = Vector3(0.0f, 0.0f, 0.0f);
		return true;
	}

	const auto &pivots = bank.pivots();
	const auto &samples = bank.samples();
	RefQT cur = RefQT{ { 0.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.0f } };
	std::uint32_t prevPivot = 0u;

	if (!blended)
	{
		const bool isRaw = (c0.flags & W3D_GPU_CLIP_FLAG_RAW) != 0u;
		const bool motionArm = (!isRaw) && ((c0.flags & W3D_GPU_CLIP_FLAG_MOTION_ARM) != 0u);
		for (std::uint32_t p : boneChain)
		{
			if (p == 0u || p >= job.pivotCount)
			{
				return false;
			}
			const W3DGpuPivotBase &piv = pivots[(std::size_t)job.hierarchyOffset + p];
			const std::uint32_t parent = piv.parentIdx > 0 ? (std::uint32_t)piv.parentIdx : 0u;
			if (parent != prevPivot)
			{
				return false;
			}
			RefQT W;
			refComposeBase(motionArm, cur, piv, W);
			if (p < c0.numPivots)
			{
				float trans[3], q[4];
				bool hasRot = false;
				refSampleClip(samples, c0, p, job.frame0, isRaw, trans, q, hasRot);
				if (motionArm || job.scaleFactor != 1.0f)
				{
					trans[0] *= job.scaleFactor;
					trans[1] *= job.scaleFactor;
					trans[2] *= job.scaleFactor;
				}
				refApplyTranslation(motionArm, hasRot, W, trans[0], trans[1], trans[2]);
				if (hasRot)
				{
					refApplyRotation(motionArm, W, q);
				}
			}
			cur = W;
			prevPivot = p;
		}
	}
	else
	{
		const W3DGpuClipHeader &c1 = bank.clips()[(std::size_t)job.clip1Index];
		const std::uint32_t numAnimPivots = std::min(c0.numPivots, c1.numPivots);
		for (std::uint32_t p : boneChain)
		{
			if (p == 0u || p >= job.pivotCount)
			{
				return false;
			}
			const W3DGpuPivotBase &piv = pivots[(std::size_t)job.hierarchyOffset + p];
			const std::uint32_t parent = piv.parentIdx > 0 ? (std::uint32_t)piv.parentIdx : 0u;
			if (parent != prevPivot)
			{
				return false;
			}
			RefQT W;
			refComposeBase(false, cur, piv, W);
			if (p < numAnimPivots)
			{
				float t0[3], t1[3], q0[4], q1[4];
				bool got0 = false, got1 = false;
				refSampleClip(samples, c0, p, job.frame0, false, t0, q0, got0);
				refSampleClip(samples, c1, p, job.frame1, false, t1, q1, got1);
				float lerped[3] = {
					(t1[0] - t0[0]) * job.blendPct + t0[0],
					(t1[1] - t0[1]) * job.blendPct + t0[1],
					(t1[2] - t0[2]) * job.blendPct + t0[2],
				};
				if (job.scaleFactor != 1.0f)
				{
					lerped[0] *= job.scaleFactor;
					lerped[1] *= job.scaleFactor;
					lerped[2] *= job.scaleFactor;
				}
				const bool hasRot = got0 || got1;
				refApplyTranslation(false, hasRot, W, lerped[0], lerped[1], lerped[2]);
				if (hasRot)
				{
					if (!got0) { q0[0] = 0.0f; q0[1] = 0.0f; q0[2] = 0.0f; q0[3] = 1.0f; }
					if (!got1) { q1[0] = 0.0f; q1[1] = 0.0f; q1[2] = 0.0f; q1[3] = 1.0f; }
					float q[4];
					refNlerp(q, q0, q1, job.blendPct);
					refApplyRotation(false, W, q);
				}
			}
			cur = W;
			prevPivot = p;
		}
	}
	outTranslation = Vector3(cur.T[0], cur.T[1], cur.T[2]);
	return true;
}
