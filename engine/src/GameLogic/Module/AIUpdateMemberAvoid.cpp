// OpenBFME. GPL-3.0.
//
// Enhanced only (docs/UBER.md, AVOID): hordes walk through each other, their members do not. A member steps to its slot (RW 0x66C748) and goes around every
// other friendly or neutral model, and defenders on a march, regroup or attack approach. An intentional divergence: RotWK's member step looks at the terrain only. Each member moves in its
// turn and reads where the others stand at that moment, so the answer is the same on every peer.

#include "GameLogic/Module/AIUpdate.h"

#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/AI/AIMove.h"
#include "GameLogic/AI/AIStateMachine.h"
#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/System/InvisibilityManager.h"
#include "GameLogic/SimMath.h"

#include <algorithm>
#include <array>
#include <vector>

namespace
{
const float kBody = 0.56f;      // a model's body is narrower than its geometry: two infantrymen (radius 8) keep 9 apart ...
const float kSqueeze = 0.6f;    // a member far behind its slot squeezes past the others: from kNear to kFar from its slot its room shrinks to this part
const float kNear = 30.0f, kFar = 90.0f;
const float kLast = 0.5f;      // extra room to squeeze through when held up in combat
const int kPatienceFrames = 25; // After five seconds without room, allow tighter allied spacing. Keep checking bodies however long the delay.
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
	float minimum = 0.0f; ///< normal clearance when there is no room to pass wide
	float vx = 0.0f, vy = 0.0f; // stride measured at the last simulation boundary
};

float dot(float ax, float ay, float bx, float by)
{
	return SimMath::addf32(SimMath::mulf32(ax, bx), SimMath::mulf32(ay, by));
}

// A guard out of its file needs room to finish stepping aside or to
// return. Catch-up clearance alone can squeeze a straggler in its way.
bool displacedGuard(const Object &member, const Object &other, const Object *rank, const Coord3D &at)
{
	if (!rank || rank == member.getContainedBy()) return false;
	const auto *ai = rank->getAIUpdateInterface();
	if (!ai || ai->isMoving() || !ai->isIdle() || ai->isAttacking() || ai->attackMoveActive() ||
		member.getRelationship(other) != ALLIES || other.getRelationship(member) != ALLIES) return false;
	const auto *formation = dynamic_cast<const HordeContain *>(rank->getContain());
	if (!formation || formation->meleeEngaged() || formation->isGarrisoned() || formation->isCowering()) return false;
	const Coord3D slot = formation->getMemberFormationPosition(&other);
	const float x = SimMath::subf32(at.x, slot.x), y = SimMath::subf32(at.y, slot.y);
	return dot(x, y, x, y) > 484.0f; // More than 22 units from its own file.
}

// All soldiers try the same angles, including on the half-stride pass.
struct Turn { float c, s; };

const Turn &direction(int i)
{
	static const auto angles = [] {
		std::array<Turn, 2 * kBack + 1> result{};
		for (int n = 0; n <= 2 * kBack; ++n)
		{
			const float turn = SimMath::mulf32(kTurn, SimMath::sseFromInt32(n % 2 ? -(n + 1) / 2 : n / 2));
			result[n] = { SimMath::cosf32(turn), SimMath::sinf32(turn) };
		}
		return result;
	}();
	return angles[i];
}

// GameLogic phase 2 records the last two simulation transforms. They
// are saved and hashed with the object, independent of render frames.
Coord2D lastStride(const Object &o)
{
	using namespace SimMath;
	if (!o.hasRecordedTransform()) return {};
	const auto &a = o.getPreviousPosition(), &b = o.getRecordedPosition();
	return {subf32(b.x, a.x), subf32(b.y, a.y)};
}

// Check the entire stride. A soldier who starts too close must finish
// at least as far from the other body as it started.
bool clears(const Other &o, float x, float y, float length)
{
	const float along = dot(x, y, o.x, o.y);
	const bool overlapping = o.now < o.apart;
	// When moving away, the closest point is the start. It already
	// meets the normal clearance unless the bodies initially overlap.
	if (along <= 0.0f && !overlapping) return true;
	// Only an initial overlap or a projection past the end needs the
	// endpoint distance. In an overlap the member must not finish closer.
	float closest = o.now;
	if (overlapping || !(along < length))
	{
		const float ex = SimMath::subf32(o.x, x), ey = SimMath::subf32(o.y, y);
		closest = dot(ex, ey, ex, ey);
		if (overlapping && closest < o.now) return false;
		if (along <= 0.0f) return true;
	}
	if (along < length)
	{
		const float cross = SimMath::subf32(SimMath::mulf32(x, o.y), SimMath::mulf32(y, o.x));
		closest = SimMath::divf32(SimMath::mulf32(cross, cross), length);
	}
	// one that stands too close already may come a little closer while the member slips out beside it
	float least = overlapping ? SimMath::mulf32(o.now, kSlip) : o.apart;
	// A preferred margin must never relax the normal swept clearance.
	if (o.now >= o.minimum) least = std::max(least, o.minimum);
	return !(closest < least);
}

// Reuse the squared center distance from the grid. PC24 and the
// stride's binary32 dot can differ when squares underflow. Above
// 2^-90 a subnormal term is smaller than half a binary32 ulp.
float stepDistance(const PartitionHit &hit, float x, float y)
{
	return hit.distSqr >= 0x1p-90f ? hit.distSqr : dot(x, y, x, y);
}

bool mayCollide(const PartitionHits &hits, const Coord3D &start, float dx, float dy, float strideSqr, float gapSqr)
{
	// A clear straight stride needs neither the neighbour records nor any
	// team or locomotor queries. Use the largest possible neighbour, and
	// defer every initial overlap to the full check. The slip margin for
	// bodies already too close depends on their actual radii.
	// (gap + stride)^2 <= 2 * (gap^2 + stride^2). At the 60-unit
	// search radius one squared unit covers rounding at the boundary.
	const float reachSqr = SimMath::addf32(1.0f, SimMath::mulf32(2.0f, SimMath::addf32(gapSqr, strideSqr)));
	for (const PartitionHit &hit : hits)
	{
		// Independent units can be larger than the member radius used for the early rejection.
		if (!hit.object->getContainedBy()) return true;
		if (hit.distSqr > reachSqr) continue;
		const Coord3D &p = *hit.object->getPosition();
		const float x = SimMath::subf32(p.x, start.x), y = SimMath::subf32(p.y, start.y);
		const Other o{x, y, gapSqr, stepDistance(hit, x, y)};
		if (o.now < gapSqr || !clears(o, dx, dy, strideSqr)) return true;
	}
	return false;
}

bool isFree(const std::vector<Other> &others, float x, float y)
{
	const float length = dot(x, y, x, y);
	for (const Other &o : others)
	{
		if (!clears(o, x, y, length)) return false;
	}
	return true;
}

// Near a slot, a shallow angle can still overshoot. Apply the same
// progress rule to the rounded step, the velocity search and sidesteps.
struct SlotApproach
{
	float x, y, left;
	bool allows(float dx, float dy) const
	{
		using namespace SimMath;
		return left > kNear || length2d(subf32(x, dx), subf32(y, dy)) <= left;
	}
};

// A finite velocity search for moving files. The nearest relative approach
// in the next 1.65 ticks is a soft cost. Present-day swept clearance and
// terrain are hard constraints. A fixed sample order resolves ties.
bool chooseStride(const Coord3D &start, float z, float dx, float dy, float strideSqr, const Coord2D &last,
	const SlotApproach &slot, const std::vector<Other> &others, AIMover &mover, AIMover::StepUse use, Coord2D &out)
{
	using namespace SimMath;
	const float horizon = 1.65f;
	const float inertia = 0.4f;
	const float caution = 0.75f;
	float best = 0.0f, bx = 0.0f, by = 0.0f;
	bool found = false;
	const float inv = divf32(1.0f, strideSqr);
	// Nearby samples often meet the same body. Reject against the last
	// blocker first, before doing any relative-velocity projections.
	const Other *blocker = nullptr;
	const auto sample = [&](float x, float y) {
		const float ux = subf32(x, dx), uy = subf32(y, dy);
		const float ax = subf32(x, last.x), ay = subf32(y, last.y);
		const float change = mulf32(inertia, dot(ax, ay, ax, ay));
		float cost = mulf32(inv, addf32(dot(ux, uy, ux, uy), change));
		if (found && cost >= best) return;
		const float step = dot(x, y, x, y);
		if (blocker && !clears(*blocker, x, y, step)) return;
		for (const auto &o : others)
		{
			if (&o == blocker || clears(o, x, y, step)) continue;
			blocker = &o;
			return;
		}
		float risk = 0.0f;
		for (const auto &o : others)
		{
			const float rx = subf32(x, o.vx), ry = subf32(y, o.vy);
			const float approach = dot(o.x, o.y, rx, ry);
			if (approach <= 0.0f || o.apart <= 0.0f) continue;
			const float speed = dot(rx, ry, rx, ry);
			if (speed <= 0.0f) continue;
			const float t = std::min(horizon, divf32(approach, speed));
			const float sx = subf32(o.x, mulf32(rx, t)), sy = subf32(o.y, mulf32(ry, t));
			const float margin = mulf32(1.44f, o.apart);
			const float d = dot(sx, sy, sx, sy);
			if (d < margin) risk = std::max(risk, mulf32(subf32(1.0f, divf32(d, margin)),
				subf32(1.0f, divf32(t, addf32(horizon, 0.5f)))));
		}
		cost = addf32(cost, mulf32(caution, risk));
		if (found && cost >= best) return;
		const Coord3D to{addf32(start.x, x), addf32(start.y, y), z};
		if ((x != dx || y != dy) && (!slot.allows(x, y) || !mover.stepValid(start, to, use))) return;
		found = true;
		best = cost;
		bx = x;
		by = y;
	};
	for (int i = 0; i <= 8; ++i)
	{
		const auto &turn = direction(i);
		const float x = subf32(mulf32(dx, turn.c), mulf32(dy, turn.s));
		const float y = addf32(mulf32(dx, turn.s), mulf32(dy, turn.c));
		for (const float scale : {1.0f, 0.75f, 0.5f, 0.25f}) sample(mulf32(x, scale), mulf32(y, scale));
		if (found && best == 0.0f) break;
	}
	if (found) out = {bx, by};
	return found;
}

// Two settled allies can pinch the approach to an otherwise open slot.
// Aim between their centres. Only these two shoulders can use a second
// slip margin, and only in the middle of the stride.
bool betweenShoulders(std::vector<Other> &others, float dx, float dy, float strideSqr, float &x, float &y)
{
	using namespace SimMath;
	Other *pair[2]{};
	for (Other &o : others)
	{
		const float along = dot(dx, dy, o.x, o.y);
		if (along <= 0.0f || along >= strideSqr || o.now < o.apart) continue;
		Other *&side = pair[mulf32(dx, o.y) < mulf32(dy, o.x)];
		if (!side || o.now < side->now) side = &o;
	}
	if (!pair[0] || !pair[1]) return false;
	const float ax = addf32(pair[0]->x, pair[1]->x), ay = addf32(pair[0]->y, pair[1]->y);
	const float span = length2d(ax, ay);
	if (span == 0.0f) return false;
	const float scale = divf32(length2d(dx, dy), span);
	x = mulf32(ax, scale);
	y = mulf32(ay, scale);
	for (Other *o : pair)
	{
		const float along = dot(x, y, o->x, o->y);
		const float ex = subf32(o->x, x), ey = subf32(o->y, y);
		if (along <= 0.0f || along >= strideSqr || dot(ex, ey, ex, ey) < o->apart) return false;
	}
	for (Other *o : pair) o->apart = mulf32(o->apart, kSlip);
	return true;
}

// These adjustments are only for re-forming between settled allied ranks.
bool settledRanks(const Object &member, const PartitionHits &hits, const Coord3D &goal, bool &headingHome)
{
	const auto settled = [](const Object *h) -> const HordeContain * {
		const auto *group = h ? dynamic_cast<const HordeContain *>(h->getContain()) : nullptr;
		if (!group || h->getContainedBy() || group->isGarrisoned() || group->isCowering() || group->meleeEngaged()) return nullptr;
		const auto *ai = h->getAIUpdateInterface();
		return ai && ai->isIdle() && !ai->isMoving() && !ai->isAttacking() && !ai->attackMoveActive() ? group : nullptr;
	};
	const Object *rank = member.getContainedBy();
	const auto *own = settled(rank);
	if (!own) return false;
	for (const auto &hit : hits)
	{
		const Object &other = *hit.object;
		const auto *ai = other.getAIUpdateInterface();
		if (!ai || other.isEffectivelyDead()) continue;
		if (ai->isMoving() || ai->isAttacking() || ai->attackMoveActive() ||
			member.getRelationship(other) != ALLIES || other.getRelationship(member) != ALLIES) return false;
		const auto *h = other.getContainedBy();
		if (h != rank && (!settled(h) || h->getAIUpdateInterface()->adapter().getLayer() != rank->getAIUpdateInterface()->adapter().getLayer())) return false;
	}
	// Temporary lanes can move again on the next tick.
	const Coord3D slot = own->getMemberFormationPosition(&member);
	headingHome = slot.x == goal.x && slot.y == goal.y;
	return true;
}
} // namespace

// Enhanced only. A slot can be a temporary fallback during deployment
// or a combat target. Keep those orders on the usual movement rules.
AIMover::StepUse AIUpdateInterface::memberStepUse() const
{
	if (!m_world->pathfinder().uberLimits()) return AIMover::StepUse::Ordinary;
	const Object *leader = getObject()->getContainedBy();
	const auto *ai = leader ? leader->getAIUpdateInterface() : nullptr;
	if (!ai || ai->isAttacking() || isAttacking() || attackMoveActive())
		return AIMover::StepUse::Ordinary;
	const auto *rank = dynamic_cast<const HordeContain *>(leader->getContain());
	if (!rank || rank->meleeEngaged() || rank->isGarrisoned() || rank->isCowering() ||
		(!ai->isMoving() && rank->formationRefreshFrame() == 0)) return AIMover::StepUse::Ordinary;
	return AIMover::StepUse::Formation;
}

bool AIUpdateInterface::stepBesideModels(const Coord3D &start, const Coord3D &goal, Coord3D &target)
{
	Object *obj = getObject();
	float dx = SimMath::subf32(target.x, start.x), dy = SimMath::subf32(target.y, start.y);
	if (!m_world->mapReady() || !m_world->pathfinder().uberLimits() || !obj->getContainedBy() || obj->getContainedBy()->getContainedBy() || (dx == 0.0f && dy == 0.0f))
	{
		return false;
	}
	static const int kHorde = ObjectTemplateInfoBuilder::kindOfIndex("HORDE"), kStructure = ObjectTemplateInfoBuilder::kindOfIndex("STRUCTURE");
	const auto body = [&](const Object &o) {
		const float r = SimMath::mulf32(m_world->movementInfo(*o.getTemplate()).geometry.majorRadius, kBody);
		// a troll or a siege engine stands in no horde and keeps its whole body
		return r < HordeContain::kMaxMemberRadius || !o.getContainedBy() ? r : HordeContain::kMaxMemberRadius;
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
	const int held = m_mover->blockedFrames();
	// A clear step or a successful turn toward the slot ends the delay.
	// A sidestep away from it may be necessary to round a defender.
	const auto noteProgress = [&](float x, float y) {
		if (held > 0 && dot(gx, gy, x, y) > SimMath::mulf32(0.5f, dot(x, y, x, y)))
			m_mover->clearBlocked();
	};
	// The fallback path can look past a bend. The locomotor makes that
	// step before asking us for room, so check it even if no other unit
	// is near. Keep the existing layer and explicit waypoint rules.
	// setPath clears the goal even when the search returned no path.
	// That failed stride still needs a legal alternative or a stop.
	const bool failedSearch = !m_mover->path() && m_mover->goalType() == AIGOAL_NONE;
	const bool corner = (failedSearch || (m_mover->path() && !m_mover->path()->hasExplicitZ())) &&
		adapter().getLayer() == LAYER_GROUND && memberStepUse() == AIMover::StepUse::Formation &&
		!m_mover->stepValid(start, target, AIMover::StepUse::Formation);
	const AIUpdateInterface *leader = obj->getContainedBy()->getAIUpdateInterface();
	const bool outOfCombat = leader && !leader->isAttacking() && !isAttacking() && !attackMoveActive();
	// Adjacent marching files need catch-up clearance even after a long delay.
	// A finished attack can leave the controller idle while the survivors
	// are still fighting their way out. Keep the tighter escape for them.
	const bool marching = leader && leader->isMoving() && (leader->currentStateId() == AI_MOVE_TO ||
		leader->currentStateId() == AI_FOLLOW_PATH || leader->currentStateId() == AI_FOLLOW_PATH_AS_TEAM ||
		leader->currentStateId() == AI_FOLLOW_PATH_AS_TEAM_ATTACK);
	float room = SimMath::subf32(1.0f, SimMath::mulf32(behind, SimMath::subf32(1.0f, kSqueeze)));
	if (held > kPatienceFrames) room = marching && outOfCombat ? kSqueeze : kLast;
	// A collision needs distance <= stride + gap, whose square is at most
	// 2 * (stride^2 + gap^2), even when turning. The allied traffic test
	// looks farther, so use its factor of four and the largest possible body.
	float strideSqr = dot(dx, dy, dx, dy);
	const bool canYield = held < kPatienceFrames && marching;
	// Hold a little more than ordinary catch-up spacing for a moving
	// guard until the same patience limit used by the passing files.
	constexpr float guardRoom = 0.85f;
	const bool passing = canYield && room < guardRoom && outOfCombat;
	// Enhanced-only: use full body clearance against defenders even when
	// catching up. They never participate in the allied yielding rules.
	const auto *rank = dynamic_cast<const HordeContain *>(obj->getContainedBy()->getContain());
	const Object *focus = leader ? leader->currentVictim() : nullptr;
	// The leader can be engaged with a building while its soldiers still
	// have to pass guards. Temporary melee steps are not formation slots.
	const bool assault = focus && focus->isKindOf((unsigned)kStructure);
	// Enhanced-only: a file can meet a counterattack while its leader
	// is still approaching. Keep opposing bodies solid across the handoff
	// to melee, including a member that has started an individual attack.
	// Ranged files walking into position must respect the
	// same hostile bodies as the soldiers on the other side of the line.
	const bool meeting = focus && (focus->isKindOf((unsigned)kHorde) ||
		(focus->getContainedBy() && focus->getContainedBy()->isKindOf((unsigned)kHorde))) &&
		rank && (rank->meleeEngaged() || leader->isAttacking());
	// A straggler may still be crossing the enemy line when the leader
	// reaches its destination. Exclude the initial deployment as before.
	const bool regrouping = leader && !leader->isMoving() && leader->isIdle() && rank && rank->formationRefreshFrame() != 0;
	const bool following = (marching || regrouping) && outOfCombat && rank && !rank->meleeEngaged();
	const bool avoidEnemies = (assault || following || meeting) &&
		rank && !rank->isGarrisoned() && !rank->isCowering() && (meeting || !isAttacking()) && adapter().getLayer() == LAYER_GROUND;
	const float gap = SimMath::mulf32(SimMath::addf32(own, HordeContain::kMaxMemberRadius),
		following && canYield ? 1.3f : avoidEnemies ? 1.0f : passing ? guardRoom : room);
	const float gapSqr = SimMath::mulf32(gap, gap);
	// Keep the full neighbourhood for larger bodies outside hordes (#717).
	const bool reforming = behind == 0.0f && left > gap && leader && !leader->isMoving() && leader->isIdle() && outOfCombat;
	// Stride clearance is an all-neighbors test. Risk takes a maximum
	// and enemy contact takes the lowest id. Only the settled approach
	// breaks equal-distance shoulder ties by quadtree visit order.
	using Kind = PartitionManager::FormationKind;
	const auto hits = obj->logic().partition().formationNeighbors(start, kLook, reforming ? Kind::Models : Kind::StrideModels, obj);
	if (!corner && !mayCollide(hits, start, dx, dy, strideSqr, gapSqr))
	{
		noteProgress(dx, dy);
		return false;
	}
	std::vector<Other> others;
	others.reserve(hits.size());
	bool alliedTraffic = false, enemyContact = false;
	bool buffered = false;
	const bool steering = marching && following && avoidEnemies && !corner && strideSqr > 0.0f &&
		left > SimMath::length2d(dx, dy);
	const Object *line = nullptr;
	for (const PartitionHit &hit : hits)
	{
		const Object &o = *hit.object;
		const AIUpdateInterface *ai = o.getAIUpdateInterface();
		const Object *in = o.getContainedBy();
		if (!ai || o.isEffectivelyDead() || o.isKindOf((unsigned)kHorde) || o.isKindOf((unsigned)kStructure) || (in && (!in->isKindOf((unsigned)kHorde) || in->getContainedBy())) ||
			!ai->isDoingGroundMovement() || AIMover::stepsOver(ai->adapter(), adapter()))
		{
			continue;
		}
		const auto relation = obj->getRelationship(o);
		const bool enemy = relation == ENEMIES;
		if (enemy && (!avoidEnemies || ai->adapter().getLayer() != LAYER_GROUND || crushOrSquishPolicy(ai->adapter()) ||
			InvisibilityManager::isStealthedAndUndetected(o, obj->getControllingPlayer()))) continue;
		const Coord3D p = *o.getPosition();
		Other other{ SimMath::subf32(p.x, start.x), SimMath::subf32(p.y, start.y), 0.0f, 0.0f };
		const float clearance = enemy ? 1.0f : passing && displacedGuard(*obj, o, in, p) ? guardRoom : room;
		const float sum = SimMath::mulf32(SimMath::addf32(own, body(o)), clearance);
		other.apart = SimMath::mulf32(sum, sum);
		other.now = stepDistance(hit, other.x, other.y);
		if (!(avoidEnemies && rank->meleeEngaged()) && in == obj->getContainedBy() && ai->mover().goalType() == AIGOAL_EXPLICIT)
		{
			// two of one horde may stand as close as their slots are
			const Coord3D slot = ai->mover().goalPosition();
			const float sx = SimMath::subf32(slot.x, goal.x), sy = SimMath::subf32(slot.y, goal.y), slots = dot(sx, sy, sx, sy);
			other.apart = slots < other.apart ? slots : other.apart;
		}
		// Give other moving files a shoulder of space while a gentle
		// adjustment still suffices. Release that margin in a bottleneck.
		// Head-on ranks already have dedicated alternating lanes.
		// Extra lateral space would push the outside files into the bank.
		const auto separateFiles = [&](const Object &column) {
			const float *a = obj->getContainedBy()->getBasis(), *b = column.getBasis();
			return dot(a[0], a[3], b[0], b[3]) > -0.94f;
		};
		if (following && canYield && in && in != obj->getContainedBy() && !enemy && separateFiles(*in) &&
			in->getAIUpdateInterface() && in->getAIUpdateInterface()->isMoving() && !in->getAIUpdateInterface()->isAttacking() &&
			relation == ALLIES && o.getRelationship(*obj) == ALLIES)
		{
			other.minimum = other.apart;
			other.apart = SimMath::mulf32(other.apart, 1.69f); // 1.3 times the usual separation, squared
			buffered = true;
		}
		if (canYield && in && !alliedTraffic && dot(other.x, other.y, dx, dy) > 0.0f &&
			other.now < SimMath::mulf32(4.0f, SimMath::addf32(other.apart, strideSqr)) &&
			relation == ALLIES && o.getRelationship(*obj) == ALLIES)
		{
			const AIUpdateInterface *next = in->getAIUpdateInterface();
			alliedTraffic = next && !next->isAttacking() && next->isMoving();
		}
		if (enemy && !clears(other, dx, dy, strideSqr))
		{
			enemyContact = true;
			if (in && (!line || in->getID() < line->getID())) line = in;
		}
		if (steering && !enemy && in && ai->adapter().getLayer() == LAYER_GROUND && !ai->isAttacking())
		{
			const auto v = lastStride(o);
			other.vx = v.x;
			other.vy = v.y;
		}
		others.push_back(other);
	}
	const SlotApproach slot{gx, gy, left};
	// Limit the velocity change in traffic when the curved step fits.
	// An unsafe arc leaves the original terrain-checked stride intact.
	const bool easing = steering && buffered && !enemyContact;
	const auto recent = easing ? lastStride(*obj) : Coord2D{};
	bool rounded = false;
	if (easing)
	{
		using namespace SimMath;
		const float prior = dot(recent.x, recent.y, recent.x, recent.y);
		const float rate = 0.62f;
		const float ax = subf32(dx, recent.x), ay = subf32(dy, recent.y);
		const float change = dot(ax, ay, ax, ay);
		if (prior > 0.0f && prior <= mulf32(3.0f, strideSqr) &&
			change > mulf32(mulf32(rate, rate), strideSqr))
		{
			const float t = mulf32(rate, divf32(length2d(dx, dy), length2d(ax, ay)));
			const float tx = addf32(recent.x, mulf32(t, ax)), ty = addf32(recent.y, mulf32(t, ay));
			const float speed = dot(tx, ty, tx, ty);
			const Coord3D p{addf32(start.x, tx), addf32(start.y, ty), target.z};
			if (speed <= strideSqr && speed > 0.0f && dot(tx, ty, dx, dy) > 0.0f &&
				slot.allows(tx, ty) && isFree(others, tx, ty) && m_mover->stepValid(start, p, AIMover::StepUse::Formation))
			{
				dx = tx;
				dy = ty;
				strideSqr = speed;
				target = p;
				rounded = true;
			}
		}
	}
	const bool predict = easing && alliedTraffic;
	// The velocity search checks its own samples. Otherwise an enemy
	// already blocking this exact stride makes a second sweep redundant.
	if (!predict && (rounded || (!enemyContact && !corner && isFree(others, dx, dy))))
	{
		noteProgress(dx, dy);
		return rounded;
	}
	const int turns = 2 * (behind > 0.0f && (obj->logic().getFrame() / 4 + obj->getID()) % 4 == 0 ? kBack : kAside);
	// In a marching file, slow down before turning across the next file.
	// Keep the wider escape search when catching up or engaging the enemy.
	const bool inTraffic = alliedTraffic && behind <= 0.25f && outOfCombat;
	bool inFile = false;
	if (inTraffic)
	{
		const float *face = obj->getContainedBy()->getBasis();
		// A step within about 30 degrees of the leader's forward axis.
		inFile = dot(dx, dy, face[0], face[3]) >= SimMath::mulf32(0.87f, SimMath::length2d(dx, dy));
	}

	bool headingHome = false;
	const bool settled = reforming && settledRanks(*obj, hits, goal, headingHome);
	const auto use = memberStepUse();
	const auto tryStep = [&](float x, float y) {
		// A nearly sideways full stride can be undone by the next one.
		// If half this stride ends closer to home, try a shorter step.
		if (headingHome && dot(gx, gy, x, y) < SimMath::mulf32(0.75f, dot(x, y, x, y))) return false;
		if (!slot.allows(x, y))
		{
			return false; // close to its slot it does not walk away from it
		}
		const Coord3D to{ SimMath::addf32(start.x, x), SimMath::addf32(start.y, y), target.z };
		if (!isFree(others, x, y) || !m_mover->stepValid(start, to, use)) return false;
		target = to;
		noteProgress(x, y);
		return true;
	};
	// Enhanced-only: at a solid line, a locally successful sidestep can
	// send the file straight back into the last defender. Project actual
	// enemy bodies on the axis across our march. Follow only the connected
	// interval in front of us, so a real gap still beats a distant flank.
	if (line && following && left > kNear && line->getContain())
	{
		const auto *members = line->getContain()->getContainedItemsList();
		if (members && members->size() > 1)
		{
			using namespace SimMath;
			const float ux = divf32(gx, left), uy = divf32(gy, left);
			std::vector<std::pair<float, float>> spans;
			for (const Object *defender : *members)
			{
				if (!defender || defender->isEffectivelyDead()) continue;
				const auto *defenderAI = defender->getAIUpdateInterface();
				if (!defenderAI || defenderAI->adapter().getLayer() != LAYER_GROUND ||
					!defenderAI->isDoingGroundMovement() || crushOrSquishPolicy(defenderAI->adapter()) ||
					InvisibilityManager::isStealthedAndUndetected(*defender, obj->getControllingPlayer())) continue;
				const auto &p = *defender->getPosition();
				const float x = subf32(p.x, start.x), y = subf32(p.y, start.y);
				const float ahead = dot(x, y, ux, uy);
				const float r = addf32(own, body(*defender));
				if (ahead < -r || ahead > std::min(left, kLook)) continue;
				const float side = dot(x, y, -uy, ux);
				spans.emplace_back(subf32(side, r), addf32(side, r));
			}
			std::sort(spans.begin(), spans.end());
			for (size_t i = 0; i < spans.size();)
			{
				const float lo = spans[i].first;
				float hi = spans[i++].second;
				while (i < spans.size() && spans[i].first < hi)
				{
					hi = std::max(hi, spans[i].second);
					++i;
				}
				if (lo >= 0.0f || hi <= 0.0f) continue;
				const float sign = hi < -lo ? 1.0f : -1.0f;
				// Favor a full side step while the opening is still several
				// strides away. A short retreat can clear an inside corner.
				const float len = length2d(dx, dy);
				for (const float scale : {1.0f, 0.5f})
				{
					for (int j = 4; j <= kBack; ++j)
					{
						const auto &turn = direction(2 * j);
						const float fwd = mulf32(mulf32(len, scale), turn.c);
						const float side = mulf32(mulf32(mulf32(len, scale), turn.s), sign);
						if (tryStep(subf32(mulf32(fwd, ux), mulf32(side, uy)),
							addf32(mulf32(fwd, uy), mulf32(side, ux)))) return true;
					}
				}
				break;
			}
		}
	}
	Coord2D next{};
	if (predict && chooseStride(start, target.z, dx, dy, strideSqr, recent, slot, others, *m_mover, use, next))
	{
		noteProgress(next.x, next.y);
		if (next.x == dx && next.y == dy) return rounded;
		target = {SimMath::addf32(start.x, next.x), SimMath::addf32(start.y, next.y), target.z};
		return true;
	}
	// Project a stride onto the chosen direction. A long sidestep
	// would put the soldier across another file and force a sharp turn
	// back on the next tick. Keep at least half a stride, and gradually
	// restore full speed as the gap to the slot grows from 30 to 45.
	const float shortest = inTraffic ? SimMath::addf32(0.5f, SimMath::mulf32(2.0f, behind)) : 1.0f;
	const auto tryTurns = [&](int first, int last, float part) {
		for (int i = first; i <= last; ++i)
		{
			const auto &turn = direction(i);
			// Leave the first gentle turn and the partial-step retries alone.
			const float stride = part == 1.0f && i > 2 ? std::max(turn.c, shortest) : part;
			const float c = SimMath::mulf32(turn.c, stride), s = SimMath::mulf32(turn.s, stride);
			const float x = SimMath::subf32(SimMath::mulf32(dx, c), SimMath::mulf32(dy, s));
			const float y = SimMath::addf32(SimMath::mulf32(dx, s), SimMath::mulf32(dy, c));
			if (tryStep(x, y)) return true;
		}
		return false;
	};
	// The full straight step already failed. Try one angle per side when
	// following the leader, three in other allied traffic, then fan out.
	const int gentle = inFile ? 2 : alliedTraffic ? 6 : turns;
	// Enhanced-only: in a moving crowd try shortening the stride before
	// swerving across a file and turning back. Keep both wider searches
	// when slowing down would leave this soldier boxed in.
	const int first = alliedTraffic && marching && outOfCombat && others.size() >= 3 ? std::min(4, gentle) : gentle;
	if (buffered)
	{
		constexpr int adjust = 2;
		if (tryTurns(1, adjust, 1.0f) || tryTurns(0, adjust, 0.5f)) return true;
		for (auto &o : others) if (o.minimum > 0.0f) o.apart = o.minimum;
		if (!corner && isFree(others, dx, dy))
		{
			noteProgress(dx, dy);
			return false;
		}
	}
	if (tryTurns(1, first, 1.0f) || tryTurns(0, first, 0.5f)) return true;
	if (first < gentle && (tryTurns(first + 1, gentle, 1.0f) || tryTurns(first + 1, gentle, 0.5f))) return true;
	if (inFile && behind == 0.0f && tryStep(SimMath::mulf32(dx, 0.25f), SimMath::mulf32(dy, 0.25f))) return true;
	if (tryTurns(gentle + 1, turns, 1.0f) || tryTurns(gentle + 1, turns, 0.5f)) return true;

	// A boxed-in file may still have a fraction of a step available.
	if (steering && !enemyContact && (tryTurns(0, 2 * kAside, 0.25f) || tryTurns(0, 2 * kAside, 0.125f))) return true;
	// While reforming, two neighbours can leave less than half a stride
	// between their shoulders. Take a small step toward a free slot. Never
	// start circling a soldier already standing on the destination.
	if (reforming)
	{
		bool freeSlot = true, openApproach = true;
		for (const Other &o : others)
		{
			const float x = SimMath::subf32(gx, o.x), y = SimMath::subf32(gy, o.y);
			const float space = dot(x, y, x, y);
			if (space < o.apart)
			{
				freeSlot = false;
				// An adjacent file can just graze the slot. Allow a step
				// toward it, but never finish inside the normal clearance.
				if (strideSqr >= dot(gx, gy, gx, gy) || space < SimMath::mulf32(o.apart, kSlip))
				{
					openApproach = false;
					break;
				}
			}
		}
		if (freeSlot && tryTurns(0, turns, 0.25f)) return true;
		if (openApproach && others.size() >= 2 && settled && (freeSlot || headingHome))
		{
			// Two shoulders can leave a gap just shy of the usual clearance.
			// Keep checking the swept segment and terrain. The last attempt
			// may briefly pass closer between just two stationary neighbours.
			for (Other &o : others)
			{
				if (o.now >= o.apart) o.apart = SimMath::mulf32(o.apart, kSlip);
			}
			if (tryTurns(0, turns, 1.0f)) return true;
			float x, y;
			if (freeSlot && headingHome && strideSqr < dot(gx, gy, gx, gy) &&
				betweenShoulders(others, dx, dy, strideSqr, x, y) && tryStep(x, y)) return true;
		}
	}
	// Enhanced-only: a marching soldier can be boxed in on three sides.
	// Look for a short step or a way out behind either shoulder now,
	// without waiting for the periodic wide turn. Keep all body checks.
	if (enemyContact && following && behind > 0.0f)
	{
		if (tryTurns(0, 2 * kAside, 0.25f) || tryTurns(turns + 1, 2 * kBack, 1.0f) ||
			tryTurns(turns + 1, 2 * kBack, 0.5f) || tryTurns(2 * kAside + 1, 2 * kBack, 0.25f))
			return true;
	}
	// Count only a failed update. No additional spacing change is
	// needed after the tighter allied clearance is available.
	if (behind > 0.0f && held <= kPatienceFrames) m_mover->countBlockedFrame();
	target = Coord3D{ start.x, start.y, target.z };
	return true;
}
