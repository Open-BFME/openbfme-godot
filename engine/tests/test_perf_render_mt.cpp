// OpenBFME unit tests. GPL-3.0.
// The render client's per-instance passes (instancepack.h) and the drawables' client steps: what several threads work out is what one thread works out,
// and a shadow left out of the shadow map is one no camera could have seen.
#include "doctest.h"
#include "HudTestUtil.h"

#include "Common/JobSystem.h"
#include "GameClient/Drawable.h"
#include "GameClient/DrawableManager.h"
#include "GameClient/LogicSnapshot.h"
#include "GameClient/StealthLook.h"
#include "Libraries/WWVegas/WW3D2/instancepack.h"

#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <random>
#include <vector>

namespace
{
struct P3
{
	double x = 0.0, y = 0.0, z = 0.0;
};
P3 operator+(const P3 &a, const P3 &b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
P3 operator*(const P3 &a, double s) { return { a.x * s, a.y * s, a.z * s }; }
double dot(const P3 &a, const P3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
P3 cross(const P3 &a, const P3 &b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
P3 unit(const P3 &a) { return a * (1.0 / std::sqrt(dot(a, a))); }

// a perspective camera: its six planes as Camera3D::get_frustum gives them, and points inside them
struct Eye
{
	P3 at, forward, right, up;
	double nearZ, farZ, tanX, tanY;
	std::array<W3DCullPlane, 6> planes;

	Eye(const P3 &position, const P3 &target, double n, double f, double tx, double ty)
		: at(position), nearZ(n), farZ(f), tanX(tx), tanY(ty)
	{
		forward = unit(target + position * -1.0);
		right = unit(cross(forward, P3{ 0.0, 1.0, 0.0 }));
		up = cross(right, forward);
		const auto plane = [](const P3 &normal, const P3 &through) {
			W3DCullPlane p;
			p.X = (float)normal.x;
			p.Y = (float)normal.y;
			p.Z = (float)normal.z;
			p.D = (float)dot(normal, through);
			return p;
		};
		planes = { plane(forward * -1.0, at + forward * nearZ), plane(forward, at + forward * farZ), plane(unit(right + forward * -tanX), at),
			plane(unit(right * -1.0 + forward * -tanX), at), plane(unit(up + forward * -tanY), at), plane(unit(up * -1.0 + forward * -tanY), at) };
	}
	P3 inside(double depth, double sx, double sy) const { return at + forward * depth + right * (sx * tanX * depth) + up * (sy * tanY * depth); }
};
} // namespace

TEST_CASE("perf render mt: a shadow reaches the picture where it should, and ends at the lowest ground")
{
	// a box of a camera: x and z within 100 of the origin, y from -10 to 200
	const std::array<W3DCullPlane, 6> box = { W3DCullPlane{ 1, 0, 0, 100 }, W3DCullPlane{ -1, 0, 0, 100 }, W3DCullPlane{ 0, 1, 0, 200 }, W3DCullPlane{ 0, -1, 0, 10 },
		W3DCullPlane{ 0, 0, 1, 100 }, W3DCullPlane{ 0, 0, -1, 100 } };
	W3DShadowLight sun; // from the west, 45 degrees high: a shadow falls as far to the east as its caster is high
	sun.Valid = true;
	sun.X = std::sqrt(0.5f);
	sun.Y = -std::sqrt(0.5f);
	sun.LowestReceiver = 0.0f;
	const auto reaches = [&](float x, float y, float z, float r) { return W3D_Shadow_Reaches(box.data(), box.size(), sun, x, y, z, r); };
	CHECK(reaches(0, 5, 0, 5));
	CHECK(reaches(-130, 60, 0, 10));       // outside to the west, 60 high: its shadow comes in
	CHECK_FALSE(reaches(-130, 5, 0, 10));  // too low to throw one that far
	CHECK_FALSE(reaches(130, 60, 0, 10));  // outside to the east: the shadow falls away from the picture
	CHECK_FALSE(reaches(0, 60, 130, 10));  // beside the picture, the light runs along its edge
	CHECK_FALSE(reaches(-130, -40, 0, 10)); // sunk below every receiver
	sun.LowestReceiver = -std::numeric_limits<float>::infinity();
	CHECK(reaches(-130, 5, 0, 10)); // the ground is not known: shadows never end
	CHECK_FALSE(reaches(130, 60, 0, 10));
	CHECK_FALSE(reaches(0, 60, 130, 10));
	sun.X = 1.0f;
	sun.Y = 0.0f; // a level light has no lowest point either
	sun.LowestReceiver = 0.0f;
	CHECK(reaches(-5000, 5, 0, 10));
	CHECK_FALSE(reaches(5000, 5, 0, 10));
	CHECK(W3D_Sphere_Outside(box.data(), box.size(), 111, 0, 0, 10));
	CHECK_FALSE(W3D_Sphere_Outside(box.data(), box.size(), 109, 0, 0, 10));
}

TEST_CASE("perf render mt: no caster whose shadow falls into a camera's view is ever left out")
{
	std::mt19937 rng(20261231u);
	const auto real = [&](double lo, double hi) { return lo + (hi - lo) * ((double)(rng() >> 5) / 134217728.0); }; // 2^27 steps
	size_t shadowed = 0, leftOut = 0, wrong = 0;
	constexpr int kCameras = 60, kCasters = 400;
	for (int c = 0; c < kCameras; ++c)
	{
		const P3 target{ real(-2000, 2000), real(0, 100), real(-2000, 2000) };
		const Eye eye(target + P3{ real(-300, 300), real(120, 700), real(50, 500) }, target, 1.0, real(900, 5000), real(0.4, 1.0), real(0.3, 0.6));
		const double angle = real(0.0, 6.28), low = real(0.05, 1.5);
		const P3 light = unit(P3{ std::cos(angle), -low, std::sin(angle) });
		W3DShadowLight sun;
		sun.Valid = true;
		sun.X = (float)light.x;
		sun.Y = (float)light.y;
		sun.Z = (float)light.z;
		sun.LowestReceiver = 0.0f;
		for (int k = 0; k < kCasters; ++k)
		{
			// a caster above a point the camera sees, or somewhere on the map
			const double radius = real(5, 120);
			P3 at{ real(-6000, 6000), real(0, 250), real(-6000, 6000) };
			bool shadows = false;
			if (k % 2 == 0)
			{
				P3 seen = eye.inside(real(eye.nearZ, eye.farZ), real(-1, 1), real(-1, 1));
				if (seen.y < 0.0) continue; // nothing stands below the lowest ground
				const P3 toLight = light * -1.0;
				P3 aside = cross(toLight, P3{ real(-1, 1), real(-1, 1), real(-1, 1) });
				if (dot(aside, aside) < 1.0e-6) continue;
				at = seen + toLight * real(0, 900) + unit(aside) * (radius * real(0, 0.99)); // within the sphere's shadow
				shadows = true;
			}
			const bool drawn = W3D_Shadow_Reaches(eye.planes.data(), eye.planes.size(), sun, (float)at.x, (float)at.y, (float)at.z, (float)radius);
			shadowed += shadows ? 1 : 0;
			wrong += shadows && !drawn ? 1 : 0;
			leftOut += !shadows && !drawn ? 1 : 0;
		}
	}
	CHECK(wrong == 0);
	CHECK(shadowed > 3000); // tolerance: how many of the 24,000 samples are such casters depends on the platform's sin and cos
	CHECK(leftOut > 3000); // tolerance: as above; it does leave out what lies elsewhere on the map
}

namespace
{
struct Packed
{
	std::vector<std::vector<int>> buckets; // segment * 4 + bucket: the items, by position
	std::vector<std::uint8_t> masks;
	std::vector<W3DBoundsUnion> boxes;     // by segment: of the items in bucket 0
};

float coordinate(size_t segment, size_t item, int axis) { return (float)((int)((segment * 7919 + item * 104729 + (size_t)axis * 1299709) % 20011) - 10000) * 0.25f; }

// what the packer must give, one item after the other
Packed packedSerially(const std::vector<size_t> &sizes, const std::vector<std::vector<std::uint8_t>> &masks)
{
	Packed out;
	out.buckets.resize(sizes.size() * 4);
	out.boxes.resize(sizes.size());
	for (size_t s = 0; s < sizes.size(); ++s)
	{
		for (size_t i = 0; i < sizes[s]; ++i)
		{
			for (int b = 0; b < 4; ++b)
			{
				if (masks[s][i] >> b & 1u) out.buckets[s * 4 + (size_t)b].push_back((int)i);
			}
			if (masks[s][i] & 1u) out.boxes[s].Add(coordinate(s, i, 0), coordinate(s, i, 1), coordinate(s, i, 2), 3.5f);
			out.masks.push_back(masks[s][i]);
		}
	}
	return out;
}

Packed packed(JobSystem &pool, W3DInstancePacker<4> &packer, const std::vector<size_t> &sizes, const std::vector<std::vector<std::uint8_t>> &masks, size_t drop)
{
	Packed out;
	packer.Clear();
	for (size_t size : sizes)
	{
		packer.Add(size);
	}
	packer.Classify(pool, [&](size_t s, size_t i) { return masks[s][i]; });
	out.buckets.resize(sizes.size() * 4);
	for (size_t s = 0; s < sizes.size(); ++s)
	{
		out.masks.insert(out.masks.end(), packer.Mask(s), packer.Mask(s) + sizes[s]);
		for (int b = 0; b < 4; ++b)
		{
			out.buckets[s * 4 + (size_t)b].assign(s == drop ? 0 : packer.Count(s, b), -1);
		}
	}
	if (drop < sizes.size())
	{
		packer.Drop(drop);
	}
	std::vector<W3DBoundsUnion> parts(packer.Part_Count());
	packer.Write(pool, [&](size_t part, size_t s, size_t i, std::uint8_t mask, const size_t *position) {
		for (int b = 0; b < 4; ++b)
		{
			if (mask >> b & 1u) out.buckets[s * 4 + (size_t)b][position[b]] = (int)i;
		}
		if (mask & 1u) parts[part].Add(coordinate(s, i, 0), coordinate(s, i, 1), coordinate(s, i, 2), 3.5f);
	});
	out.boxes.resize(sizes.size());
	for (size_t p = 0; p < parts.size(); ++p)
	{
		out.boxes[packer.Part_Segment(p)].Join(parts[p]);
	}
	return out;
}
} // namespace

TEST_CASE("perf render mt: the draws' buffers are the same from 1 and from 8 threads, and as one loop writes them")
{
	std::mt19937 rng(99u);
	JobSystem one(1, JobSystem::FloatingPoint::Client, "pack-one");
	JobSystem eight(8, JobSystem::FloatingPoint::Client, "pack-eight");
	W3DInstancePacker<4> packers[2]; // kept: a packer is used again every frame
	for (int round = 0; round < 12; ++round)
	{
		std::vector<size_t> sizes;
		const size_t segments = round == 0 ? 0 : 1 + rng() % 90;
		for (size_t s = 0; s < segments; ++s)
		{
			// mostly draws of a few instances, some of thousands, some empty, some of exactly one job
			const unsigned kind = rng() % 8;
			sizes.push_back(kind == 0 ? 0 : kind == 1 ? 128 : kind == 2 ? rng() % 5000 : rng() % 40);
		}
		std::vector<std::vector<std::uint8_t>> masks;
		for (size_t size : sizes)
		{
			masks.emplace_back();
			for (size_t i = 0; i < size; ++i) masks.back().push_back((std::uint8_t)(rng() % 16));
		}
		const Packed expected = packedSerially(sizes, masks);
		const size_t drop = round % 3 == 2 ? rng() % sizes.size() : sizes.size();
		const Packed a = packed(one, packers[0], sizes, masks, drop), b = packed(eight, packers[1], sizes, masks, drop);
		REQUIRE(a.masks == expected.masks);
		REQUIRE(b.masks == expected.masks);
		for (size_t s = 0; s < sizes.size(); ++s)
		{
			for (size_t k = s * 4; k < s * 4 + 4; ++k)
			{
				REQUIRE(a.buckets[k] == (s == drop ? std::vector<int>() : expected.buckets[k]));
				REQUIRE(b.buckets[k] == a.buckets[k]);
			}
			const W3DBoundsUnion box = s == drop ? W3DBoundsUnion() : expected.boxes[s];
			REQUIRE(std::memcmp(&a.boxes[s], &box, sizeof(box)) == 0);
			REQUIRE(std::memcmp(&b.boxes[s], &box, sizeof(box)) == 0);
		}
	}
}

TEST_CASE("perf render mt: a stealth look at rest is one the client step leaves alone")
{
	std::vector<StealthLook::State> states(1);
	for (int look : { StealthLook::LOOK_NONE, StealthLook::LOOK_VISIBLE_FRIENDLY, StealthLook::LOOK_VISIBLE_DETECTED, StealthLook::LOOK_INVISIBLE })
	{
		StealthLook::State s;
		s.opacity = 0.4f;
		StealthLook::setLook(s, look, 0.3f, 0.7f, 1.0f, 0.5f, false);
		for (int k = 0; k < 40; ++k)
		{
			states.push_back(s);
			StealthLook::update(s);
		}
	}
	size_t resting = 0;
	const auto same = [](const StealthLook::State &a, const StealthLook::State &b) {
		return a.opacity == b.opacity && a.phase == b.phase && a.blendLeft == b.blendLeft && a.hidden == b.hidden && a.look == b.look;
	};
	for (const StealthLook::State &s : states)
	{
		StealthLook::State stepped = s;
		StealthLook::update(stepped);
		CHECK(StealthLook::atRest(s) == same(s, stepped));
		resting += StealthLook::atRest(s) ? 1 : 0;
		for (const StealthLook::State &parent : states)
		{
			StealthLook::State member = s;
			StealthLook::imitate(member, parent);
			REQUIRE(StealthLook::imitates(s, parent) == same(s, member));
		}
	}
	CHECK(resting > 0); // tolerance: both kinds of state are among them, how many is not the point
	CHECK(resting < states.size()); // tolerance: as above
}

namespace
{
void add(std::vector<std::uint32_t> &out, float v)
{
	std::uint32_t bits;
	std::memcpy(&bits, &v, sizeof(bits));
	out.push_back(bits);
}

// two hordes a side meet while the looks of their soldiers and hordes change under them, and every client frame's drawables
std::vector<std::vector<std::uint32_t>> stealthFight(bool parallel, int threads)
{
	const int before = JobSystem::client().threadCount();
	JobSystem::client().setThreadCount(threads);
	std::vector<std::vector<std::uint32_t>> frames;
	{
		hudtest::Rig rig(hudtest::shared());
		LiveGame &live = *rig.game;
		DrawableManager &dm = live.drawables();
		dm.setParallelSync(parallel);
		dm.setParallelSyncMinimum(0); // jobs of 64 slots however few drawables there are
		Player *enemy = live.players().findPlayerWithName("Player_2");
		REQUIRE(enemy != nullptr);
		std::string err;
		for (int i = 0; i < 2; ++i)
		{
			REQUIRE_MESSAGE(live.createObject("GondorFighterHorde", rig.index(), Coord3D{ 1200.0f + 90.0f * (float)i, 1200.0f, 0 }, 1.57f, &err), err);
			REQUIRE_MESSAGE(live.createObject("MordorFighterHorde", enemy->getPlayerIndex(), Coord3D{ 1200.0f + 90.0f * (float)i, 1330.0f, 0 }, -1.57f, &err), err);
		}
		REQUIRE_MESSAGE(live.createObject("GondorTrebuchet", rig.index(), Coord3D{ 1320.0f, 1120.0f, 0 }, 1.57f, &err), err); // wheels: the ordered physics
		std::vector<std::shared_ptr<LogicSnapshot>> kept; // a drawable remembers the snapshot of its last sync
		std::mt19937 rng(7u);
		for (int f = 0; f < 40; ++f)
		{
			live.logic().runLogicFrame();
			live.refreshClient(1000.0 / 30.0, 0.0);
			REQUIRE(live.presentedSnapshot());
			kept.push_back(std::make_shared<LogicSnapshot>(*live.presentedSnapshot()));
			LogicSnapshot &snapshot = *kept.back();
			for (ObjectSnapshot &rec : snapshot.objects)
			{
				// long stretches of one look, so that the blends end and the drawables come to rest
				rec.stealthLook = (int)((rec.id * 5u + (unsigned)f / 8u) % 6u);
				rec.stealthOpacityMin = 0.25f;
				rec.stealthOpacityMax = 0.75f;
				rec.stealthCycleSeconds = 0.1f * (float)(1 + rec.id % 3);
				rec.stealthParent = rec.containedBy != INVALID_ID && rng() % 8 != 0 ? rec.containedBy : INVALID_ID;
			}
			for (int c = 1; c < 4; ++c)
			{
				dm.syncTransforms(snapshot, (double)c / 4.0, true);
				dm.advance(1000.0 / 30.0);
				if (c == 2 && f % 10 == 3)
				{
					for (size_t id = 1; id < dm.slotCount(); id += 7)
					{
						if (Drawable *d = dm.find((DrawableID)id)) f % 20 == 3 ? d->fadeOut(4) : d->fadeIn(4);
					}
				}
				std::vector<std::uint32_t> out;
				std::map<const void *, std::uint32_t> owner;
				for (size_t id = 1; id < dm.slotCount(); ++id)
				{
					const Drawable *d = dm.find((DrawableID)id);
					if (!d) continue;
					const StealthLook::State &s = d->stealth();
					float basis[9];
					Coord3D at;
					d->getPresentationPose(basis, at);
					out.insert(out.end(), { (std::uint32_t)id, (std::uint32_t)d->getChangeCount(), (std::uint32_t)s.look, s.hidden ? 1u : 0u, (std::uint32_t)s.blendLeft,
						(std::uint32_t)d->stealthParentId(), d->isGhost() ? 1u : 0u, d->fade().hidden ? 1u : 0u });
					for (float v : { s.opacity, s.phase, s.latched, d->fade().opacity, (float)d->fade().counter, at.x, at.y, at.z }) add(out, v);
					for (float v : basis) add(out, v);
					for (const auto &m : d->clientModules()) owner[m.get()] = (std::uint32_t)id;
				}
				for (bool dirty : { true, false })
				{
					for (const AnimationSoundClientBehavior *m : dm.animationSounds().listOrder(dirty)) out.push_back(owner[m]);
				}
				frames.push_back(std::move(out));
			}
		}
	}
	JobSystem::client().setThreadCount(before);
	return frames;
}
} // namespace

TEST_CASE("perf render mt: fades, stealth looks, physics and footstep lists of a fight are the same from the ordered walk, 1 thread and 8 threads")
{
	if (!hudtest::haveWorld("perf render mt drawables"))
	{
		return;
	}
	const auto reference = stealthFight(false, 1), one = stealthFight(true, 1), eight = stealthFight(true, 8);
	REQUIRE(reference.size() == 120);
	REQUIRE(one.size() == reference.size());
	REQUIRE(eight.size() == reference.size());
	size_t different1 = 0, different8 = 0;
	for (size_t i = 0; i < reference.size(); ++i)
	{
		different1 += one[i] != reference[i] ? 1 : 0;
		different8 += eight[i] != reference[i] ? 1 : 0;
	}
	CHECK(different1 == 0);
	CHECK(different8 == 0);
	CHECK(reference.back().size() > 40 * 25); // tolerance: the four hordes' soldiers were there, less those that fell
}
