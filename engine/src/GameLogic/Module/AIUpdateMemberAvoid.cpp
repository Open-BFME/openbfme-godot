// OpenBFME. GPL-3.0.
//
// Enhanced only (docs/UBER.md, AVOID): hordes walk through each other, their members do not. A member steps to its slot (RW 0x66C748) and goes around every
// other model of its own side and of neutrals on the way. An intentional divergence: RotWK's member step looks at the terrain only. Each member moves in its
// turn and reads where the others stand at that moment, so the answer is the same on every peer.

#include "GameLogic/Module/AIUpdate.h"

#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/AI/AIMove.h"
#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SimMath.h"

#include <vector>

namespace
{
const float kBody = 0.56f;      // a model's body is narrower than its geometry: two infantrymen (radius 8) keep 9 apart ...
const float kLargestBody = 4.75f; // ... and a horde's member always fits between two slots, which are 20 apart
const float kSqueeze = 0.6f;    // a member far behind its slot squeezes past the others: from kNear to kFar from its slot its room shrinks to this part
const float kNear = 30.0f, kFar = 90.0f;
const float kLast = 0.5f;      // ... and to this one when it is held up for long
const int kPatienceFrames = 25, kWaitFrames = 75; // logic frames, 5 a second: held up for 5 s it squeezes closer, for 15 s it goes through, so nobody is left behind
const float kSlip = 0.7f;       // squared distances: how much closer a member comes for a moment to one that stands too close already
const float kLook = 60.0f;      // the step, both bodies and what moved since the partition's last update
// the ways a member tries: straight on, then further and further aside, its right first, so two that meet head on both give way
const float kTurn = 0.2f;
const int kAside = 8, kBack = 13; // turns: up to 90 degrees; a member far behind also goes back now and then, which loosens a crowd that holds itself

struct Other
{
	float x, y; ///< from the member
	float apart; ///< squared: what the two centres keep
	float now;   ///< squared: the distance before the step
};

float dot(float ax, float ay, float bx, float by)
{
	return SimMath::addf32(SimMath::mulf32(ax, bx), SimMath::mulf32(ay, by));
}

// the step (x, y) leaves the room every other needs; from one that stands too close already it has to end further away
bool isFree(const std::vector<Other> &others, float x, float y)
{
	const float length = dot(x, y, x, y);
	for (const Other &o : others)
	{
		const float ex = SimMath::subf32(o.x, x), ey = SimMath::subf32(o.y, y);
		const float end = dot(ex, ey, ex, ey);
		const float along = dot(x, y, o.x, o.y);
		float closest = end;
		if (along <= 0.0f)
		{
			closest = o.now;
		}
		else if (along < length)
		{
			const float cross = SimMath::subf32(SimMath::mulf32(x, o.y), SimMath::mulf32(y, o.x));
			closest = SimMath::divf32(SimMath::mulf32(cross, cross), length);
		}
		// one that stands too close already may come a little closer while the member slips out beside it
		const float least = o.now < o.apart ? SimMath::mulf32(o.now, kSlip) : o.apart;
		if (closest < least || (o.now < o.apart && end < o.now))
		{
			return false;
		}
	}
	return true;
}
} // namespace

bool AIUpdateInterface::stepBesideModels(const Coord3D &start, const Coord3D &goal, Coord3D &target)
{
	Object *obj = getObject();
	const float dx = SimMath::subf32(target.x, start.x), dy = SimMath::subf32(target.y, start.y);
	if (!m_world->mapReady() || !m_world->pathfinder().uberLimits() || !obj->getContainedBy() || obj->getContainedBy()->getContainedBy() || (dx == 0.0f && dy == 0.0f))
	{
		return false;
	}
	static const int kHorde = ObjectTemplateInfoBuilder::kindOfIndex("HORDE"), kStructure = ObjectTemplateInfoBuilder::kindOfIndex("STRUCTURE");
	const auto body = [&](const Object &o) {
		const float r = SimMath::mulf32(m_world->movementInfo(*o.getTemplate()).geometry.majorRadius, kBody);
		// a troll or a siege engine stands in no horde and keeps its whole body
		return r < kLargestBody || !o.getContainedBy() ? r : kLargestBody;
	};
	const float own = body(*obj);
	const float gx = SimMath::subf32(goal.x, start.x), gy = SimMath::subf32(goal.y, start.y);
	const float left = SimMath::length2d(gx, gy);
	float behind = SimMath::divf32(SimMath::subf32(left, kNear), SimMath::subf32(kFar, kNear));
	behind = behind < 0.0f ? 0.0f : behind > 1.0f ? 1.0f : behind;
	if (behind == 0.0f)
	{
		m_mover->clearBlocked();
	}
	const int held = m_mover->blockedFrames(); // the frames it found its way taken since it fell behind
	if (held >= kWaitFrames)
	{
		return false;
	}
	const float room = held > kPatienceFrames ? kLast : SimMath::subf32(1.0f, SimMath::mulf32(behind, SimMath::subf32(1.0f, kSqueeze)));
	std::vector<Other> others;
	for (const PartitionHit &hit : obj->logic().partition().iterateObjectsInRange(start, kLook, FROM_CENTER_2D, {}, ITER_FASTEST))
	{
		const Object &o = *hit.object;
		const AIUpdateInterface *ai = o.getAIUpdateInterface();
		const Object *in = o.getContainedBy();
		if (&o == obj || !ai || o.isEffectivelyDead() || o.isKindOf((unsigned)kHorde) || o.isKindOf((unsigned)kStructure) || (in && (!in->isKindOf((unsigned)kHorde) || in->getContainedBy())) ||
			obj->getRelationship(o) == ENEMIES || !ai->adapter().isDoingGroundMovement() || AIMover::stepsOver(ai->adapter(), adapter()))
		{
			continue;
		}
		const Coord3D p = *o.getPosition();
		Other other{ SimMath::subf32(p.x, start.x), SimMath::subf32(p.y, start.y), 0.0f, 0.0f };
		const float sum = SimMath::mulf32(SimMath::addf32(own, body(o)), room);
		other.apart = SimMath::mulf32(sum, sum);
		other.now = dot(other.x, other.y, other.x, other.y);
		if (in == obj->getContainedBy() && ai->mover().goalType() == AIGOAL_EXPLICIT)
		{
			// two of one horde may stand as close as their slots are
			const Coord3D slot = ai->mover().goalPosition();
			const float sx = SimMath::subf32(slot.x, goal.x), sy = SimMath::subf32(slot.y, goal.y), slots = dot(sx, sy, sx, sy);
			other.apart = slots < other.apart ? slots : other.apart;
		}
		others.push_back(other);
	}
	if (isFree(others, dx, dy))
	{
		return false;
	}
	if (behind > 0.0f)
	{
		m_mover->countBlockedFrame();
	}
	const int turns = 2 * (behind > 0.0f && (obj->logic().getFrame() / 4 + obj->getID()) % 4 == 0 ? kBack : kAside);
	for (float part : { 1.0f, 0.5f })
	{
		for (int i = 0; i <= turns; ++i)
		{
			const float turn = SimMath::mulf32(kTurn, (float)(i % 2 ? -(i + 1) / 2 : i / 2));
			const float c = SimMath::mulf32(SimMath::cosf32(turn), part), s = SimMath::mulf32(SimMath::sinf32(turn), part);
			const float x = SimMath::subf32(SimMath::mulf32(dx, c), SimMath::mulf32(dy, s)), y = SimMath::addf32(SimMath::mulf32(dx, s), SimMath::mulf32(dy, c));
			if (behind == 0.0f && SimMath::length2d(SimMath::subf32(gx, x), SimMath::subf32(gy, y)) > left)
			{
				continue; // close to its slot it does not walk away from it
			}
			const Coord3D to{ SimMath::addf32(start.x, x), SimMath::addf32(start.y, y), target.z };
			if (isFree(others, x, y) && m_mover->stepValid(start, to))
			{
				target = to;
				return true;
			}
		}
	}
	target = Coord3D{ start.x, start.y, target.z };
	return true;
}
