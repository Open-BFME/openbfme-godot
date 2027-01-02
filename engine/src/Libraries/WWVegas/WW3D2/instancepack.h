// OpenBFME. GPL-3.0.
// What an instanced renderer works out per instance and per frame, without the renderer: which instances a camera sees, whose shadows reach what it
// sees, and the split of a draw's instances into its buffers. No Godot type and no shared state, so the parts run on a job pool and are tested
// without a display (engine/tests/test_perf_render_mt.cpp).
//
// Presentation only: nothing here is read by the simulation.

#pragma once

#include "Common/JobSystem.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

// A plane as Camera3D::get_frustum gives it: the normal points out of the frustum, Distance > 0 is outside.
struct W3DCullPlane
{
	float X = 0.0f, Y = 0.0f, Z = 0.0f, D = 0.0f;
	float Distance(float x, float y, float z) const { return X * x + Y * y + Z * z - D; }
};

inline bool W3D_Sphere_Outside(const W3DCullPlane *planes, std::size_t count, float x, float y, float z, float radius)
{
	for (std::size_t k = 0; k < count; ++k)
	{
		if (planes[k].Distance(x, y, z) > radius)
		{
			return true;
		}
	}
	return false;
}

// The directional light whose shadow map is drawn. A shadow falls along (X, Y, Z) and ends at the lowest height anything in the picture stands on.
struct W3DShadowLight
{
	bool Valid = false;
	float X = 0.0f, Y = -1.0f, Z = 0.0f;                                // unit length, the way the light travels; Y is up
	float LowestReceiver = -std::numeric_limits<float>::infinity(); // unknown: shadows never end
	bool operator==(const W3DShadowLight &o) const
	{
		return Valid == o.Valid && X == o.X && Y == o.Y && Z == o.Z && LowestReceiver == o.LowestReceiver;
	}
};

// Whether the shadow of a sphere can fall on something inside the frustum. The sphere sweeps along the light until all of it is below the lowest
// receiver; one plane with the whole sweep on its outer side proves that nothing in the picture is shadowed. The answer errs towards true only.
inline bool W3D_Shadow_Reaches(const W3DCullPlane *planes, std::size_t count, const W3DShadowLight &light, float x, float y, float z, float radius)
{
	float length = std::numeric_limits<float>::infinity();
	if (light.Y < -1.0e-4f && std::isfinite(light.LowestReceiver))
	{
		length = std::max(0.0f, (y + radius - light.LowestReceiver) / -light.Y);
	}
	for (std::size_t k = 0; k < count; ++k)
	{
		const float along = planes[k].X * light.X + planes[k].Y * light.Y + planes[k].Z * light.Z;
		// a shadow without an end that moves inwards always gets in; the product is not formed for along == 0 (0 * infinity)
		const float inwards = along < 0.0f ? along * length : 0.0f;
		if (planes[k].Distance(x, y, z) + inwards > radius)
		{
			return false;
		}
	}
	return true;
}

// The box around a set of spheres. Adding them in any order, or in parts that are joined, gives the same box.
struct W3DBoundsUnion
{
	float Min[3] = { std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max() };
	float Max[3] = { std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest() };
	bool Empty() const { return Min[0] > Max[0]; }
	void Add(float x, float y, float z, float r)
	{
		const float c[3] = { x, y, z };
		for (int k = 0; k < 3; ++k)
		{
			Min[k] = std::min(Min[k], c[k] - r);
			Max[k] = std::max(Max[k], c[k] + r);
		}
	}
	void Join(const W3DBoundsUnion &o)
	{
		for (int k = 0; k < 3; ++k)
		{
			Min[k] = std::min(Min[k], o.Min[k]);
			Max[k] = std::max(Max[k], o.Max[k]);
		}
	}
};

// Splits lists of items into buckets on a job pool; every bucket keeps the items' order. A segment is one list (the instances of one draw), an item may
// go into any number of its segment's BUCKETS buckets (a buffer each), and one dispatch serves all segments.
//   Clear, Add per segment, Classify, then Count / Drop / the caller's buffers, then Write.
// The parts are cut from the counts alone, so the result does not depend on the pool's threads.
template <int BUCKETS>
class W3DInstancePacker
{
public:
	static constexpr std::size_t kGrain = 128;

	void Clear()
	{
		Segments.clear();
		Chunks.clear();
		Masks.clear();
	}
	std::size_t Add(std::size_t items)
	{
		Segment s;
		s.First = Segments.empty() ? 0 : Segments.back().First + Segments.back().Items;
		s.Items = items;
		Segments.push_back(s);
		return Segments.size() - 1;
	}
	std::size_t Segment_Count() const { return Segments.size(); }
	// after Classify: the segment's buffers are current, Write leaves it out
	void Drop(std::size_t segment) { Segments[segment].Dropped = true; }
	// after Classify: the pieces Write runs one at a time each, so a caller can keep a result per piece and join them in order
	std::size_t Part_Count() const { return Chunks.size(); }
	std::size_t Part_Segment(std::size_t part) const { return Chunks[part].SegmentIndex; }

	// classify(segment, item) -> the buckets as bits; it may write state that belongs to the item
	template <class F>
	void Classify(JobSystem &pool, F &&classify)
	{
		Chunks.clear();
		Tasks.clear();
		std::size_t load = kGrain;
		for (std::size_t s = 0; s < Segments.size(); ++s)
		{
			std::fill(Segments[s].Count, Segments[s].Count + BUCKETS, (std::size_t)0);
			Segments[s].Dropped = false;
			for (std::size_t begin = 0; begin < Segments[s].Items; begin += kGrain)
			{
				Chunk c;
				c.SegmentIndex = s;
				c.Begin = begin;
				c.End = std::min(Segments[s].Items, begin + kGrain);
				// short segments share a task: a map has a thousand draws of one or two instances
				if (load + (c.End - c.Begin) > kGrain)
				{
					Tasks.push_back(Chunks.size());
					load = 0;
				}
				load += c.End - c.Begin;
				Chunks.push_back(c);
			}
		}
		const std::size_t items = Segments.empty() ? 0 : Segments.back().First + Segments.back().Items;
		Masks.assign(items, 0);
		Run(pool, [&](Chunk &c, std::size_t) {
			std::uint8_t *masks = Masks.data() + Segments[c.SegmentIndex].First;
			for (std::size_t i = c.Begin; i < c.End; ++i)
			{
				const std::uint8_t mask = classify(c.SegmentIndex, i);
				masks[i] = mask;
				for (int b = 0; b < BUCKETS; ++b)
				{
					c.Offset[b] += (mask >> b) & 1u;
				}
			}
		});
		// each part's counts become its first position in every bucket
		for (Chunk &c : Chunks)
		{
			Segment &s = Segments[c.SegmentIndex];
			for (int b = 0; b < BUCKETS; ++b)
			{
				const std::size_t count = c.Offset[b];
				c.Offset[b] = s.Count[b];
				s.Count[b] += count;
			}
		}
	}
	std::size_t Count(std::size_t segment, int bucket) const { return Segments[segment].Count[bucket]; }
	const std::uint8_t *Mask(std::size_t segment) const { return Masks.data() + Segments[segment].First; }

	// write(part, segment, item, mask, position): position[b] is the item's place in bucket b, for the buckets of its mask
	template <class F>
	void Write(JobSystem &pool, F &&write)
	{
		Run(pool, [&](Chunk &c, std::size_t part) {
			if (Segments[c.SegmentIndex].Dropped)
			{
				return;
			}
			const std::uint8_t *masks = Masks.data() + Segments[c.SegmentIndex].First;
			std::size_t position[BUCKETS];
			std::copy(c.Offset, c.Offset + BUCKETS, position);
			for (std::size_t i = c.Begin; i < c.End; ++i)
			{
				write(part, c.SegmentIndex, i, masks[i], (const std::size_t *)position);
				for (int b = 0; b < BUCKETS; ++b)
				{
					position[b] += (masks[i] >> b) & 1u;
				}
			}
		});
	}

private:
	static_assert(BUCKETS >= 1 && BUCKETS <= 8, "the buckets of an item are the bits of a byte");
	struct Segment
	{
		std::size_t First = 0, Items = 0;
		std::size_t Count[BUCKETS] = {};
		bool Dropped = false;
	};
	struct Chunk
	{
		std::size_t SegmentIndex = 0, Begin = 0, End = 0;
		std::size_t Offset[BUCKETS] = {};
	};
	template <class F>
	void Run(JobSystem &pool, F &&chunk)
	{
		pool.parallelFor(Tasks.size(), 1, [&](std::size_t, std::size_t begin, std::size_t end) {
			for (std::size_t t = begin; t < end; ++t)
			{
				const std::size_t last = t + 1 < Tasks.size() ? Tasks[t + 1] : Chunks.size();
				for (std::size_t k = Tasks[t]; k < last; ++k)
				{
					chunk(Chunks[k], k);
				}
			}
		});
	}

	std::vector<Segment> Segments;
	std::vector<Chunk> Chunks;
	std::vector<std::size_t> Tasks; // the first chunk of each job
	std::vector<std::uint8_t> Masks;
};
