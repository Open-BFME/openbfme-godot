// OpenBFME unit tests. GPL-3.0.
// In Enhanced (SimulationProfile::Uber) hordes walk through each other and their members go around one another (GameLogic/Module/AIUpdateMemberAvoid.cpp). In
// Original the members pass through each other, as in retail (RW 0x66C748 steps straight to the slot).

#include "doctest.h"
#include "MoveTestUtil.h"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace movetest;

namespace
{
struct Crossed
{
	int through = 0;       ///< pairs of members of two hordes whose centres came within 4 during a frame, summed over the frames
	int hordesOver = 0;    ///< frames in which the two horde objects stood within 30 of each other: the hordes themselves are not kept apart
	int arrivedFrame = -1; ///< both hordes idle and every member within 1 of where it ends
};

Crossed cross(SimulationProfile profile)
{
	MoveWorld mw;
	mw.logic->setSimulationProfile(profile);
	mw.buildMap();
	Object *hordes[2] = { mw.spawn("Horde", 305.0f, 505.0f), mw.spawn("Horde", 705.0f, 505.0f, 3.14159265f) };
	mw.frames(5);
	mw.aiOf(hordes[0])->aiMoveToPosition(Coord3D{ 705.0f, 505.0f, 0.0f }, CMD_FROM_PLAYER);
	mw.aiOf(hordes[1])->aiMoveToPosition(Coord3D{ 305.0f, 505.0f, 0.0f }, CMD_FROM_PLAYER);
	std::vector<Object *> a = mw.membersOf(hordes[0]), b = mw.membersOf(hordes[1]), all = a;
	all.insert(all.end(), b.begin(), b.end());
	std::vector<Coord3D> last;
	Crossed r;
	for (int f = 0; f < 300; ++f)
	{
		std::vector<Coord3D> now;
		mw.frames(1);
		for (Object *m : all)
		{
			now.push_back(*m->getPosition());
		}
		bool still = !last.empty() && mw.aiOf(hordes[0])->isIdle() && mw.aiOf(hordes[1])->isIdle();
		for (size_t i = 0; !last.empty() && i < all.size(); ++i)
		{
			still = still && dist2d(now[i], last[i]) < 1.0f;
			for (size_t j = a.size(); i < a.size() && j < all.size(); ++j)
			{
				const float x = last[i].x - last[j].x, y = last[i].y - last[j].y, vx = now[i].x - now[j].x - x, vy = now[i].y - now[j].y - y;
				const float t = std::clamp(-(x * vx + y * vy) / std::max(vx * vx + vy * vy, 1e-6f), 0.0f, 1.0f);
				r.through += std::hypot(x + vx * t, y + vy * t) < 4.0f ? 1 : 0;
			}
		}
		r.hordesOver += dist2d(*hordes[0]->getPosition(), *hordes[1]->getPosition()) < 30.0f ? 1 : 0;
		last = now;
		if (still && f > 10)
		{
			r.arrivedFrame = f;
			break;
		}
	}
	return r;
}
} // namespace

TEST_CASE("enhanced member avoid: two hordes walk through each other, their members do not")
{
	const Crossed o = cross(SimulationProfile::Faithful), e = cross(SimulationProfile::Uber);
	CHECK(o.through == 90);
	CHECK(o.hordesOver == 3);
	CHECK(o.arrivedFrame == 44);
	CHECK(e.through == 0);
	CHECK(e.hordesOver == 3);
	CHECK(e.arrivedFrame == 46);
}

TEST_CASE("enhanced member avoid: a horde's members keep clear of the whole body of a large unit")
{
	// a horde walks past a giant of its own side (radius 40) that stands in its way: how close a member's centre comes to the giant's
	const char *giant =
		"Object Giant\n  KindOf = MONSTER SELECTABLE\n  Geometry = CYLINDER\n  GeometryMajorRadius = 40\n  GeometryMinorRadius = 40\n  GeometryHeight = 60\n"
		"  Behavior = AIUpdateInterface ModuleTag_AI\n  End\n  LocomotorSet\n    Locomotor = WalkerLoco\n    Condition = SET_NORMAL\n    Speed = 55\n  End\nEnd\n";
	const auto closest = [&](SimulationProfile profile) {
		MoveWorld mw(100, 100, giant);
		mw.logic->setSimulationProfile(profile);
		mw.buildMap();
		Object *horde = mw.spawn("Horde", 305.0f, 505.0f), *stands = mw.spawn("Giant", 505.0f, 505.0f);
		mw.frames(5);
		mw.aiOf(horde)->aiMoveToPosition(Coord3D{ 705.0f, 505.0f, 0.0f }, CMD_FROM_PLAYER);
		float least = 1000.0f;
		for (int f = 0; f < 150; ++f)
		{
			mw.frames(1);
			for (Object *m : mw.membersOf(horde))
			{
				least = std::min(least, dist2d(*m->getPosition(), *stands->getPosition()));
			}
		}
		CHECK(mw.aiOf(horde)->isIdle());
		// Original offsets a large rectangle's goal by 20 along the reverse heading
		// (RW 0x6FD1FE .. 0x6FD29D). Enhanced keeps the actual ordered point.
		CHECK(std::lround(horde->getPosition()->x) == (profile == SimulationProfile::Faithful ? 685 : 705));
		CHECK(std::lround(stands->getPosition()->x) == 505);
		return std::lround(least);
	};
	CHECK(closest(SimulationProfile::Faithful) == 8);
	CHECK(closest(SimulationProfile::Uber) == 24);
}
