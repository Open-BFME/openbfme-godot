// OpenBFME. GPL-3.0.
//
// Enhanced only (docs/UBER.md, SPREAD and AVOID): a move order to one point gives every unit a place of its own, and units of a kind trade places until their ways
// do not cross. Original: AIGroup::planningMoveToPosition (RW 0x94DF97).

#include "GameLogic/AI/AIGroup.h"

#include "GameLogic/AI/AIGarrisonStates.h"
#include "GameLogic/AI/AIMove.h"
#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Module/PhysicsBehavior.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"

#include <utility>
#include <vector>

namespace
{
// Match the player order's gates before freeing any of its existing reservations.
bool canMoveHorde(const Object &o)
{
	static const int rampage = CombatNames::weaponSetBit("RAMPAGE");
	const auto *ai = o.getAIUpdateInterface();
	return ai && !o.isDestroyed() && !ai->isContained() && ai->isDoingGroundMovement() &&
		ai->adapter().isKindOf(PK_HORDE) && ai->adapter().isKindOf(PK_LARGE_RECTANGLE_PATHFIND) &&
		GarrisonRules::isMobile(o) && !BitFlagsTest(o.getWeaponSetFlags(), (size_t)rampage) &&
		ai->allowedToRespondToCommand(CMD_FROM_PLAYER, 0) &&
		ai->allowedToRespondToCommand(CMD_FROM_PLAYER, AIUpdateInterface::kCommandUnidentifiedMove);
}

// A horde reserves through its soldiers. Free the previous order for the whole
// selection before placing its first battalion. Unselected allies keep their places.
void releaseHordeGoals(AIWorld &world, const std::vector<Object *> &members)
{
	Pathfinder &pf = world.pathfinder();
	for (Object *o : members)
	{
		if (!canMoveHorde(*o)) continue;
		auto *horde = dynamic_cast<HordeContain *>(o->getContain());
		if (!horde || horde->meleeEngaged()) continue;
		// Clear the anchor too, so reusing this cell refreshes the member goals.
		pf.removeGoal(world.adapterFor(*o));
		for (Object *member : *horde->getContainedItemsList())
		{
			if (member && !member->isEffectivelyDead()) pf.removeGoal(world.adapterFor(*member));
		}
	}
}

// Enhanced only. A group arriving from one direction can reserve space
// for its final facing. Independent headings point the outside files at
// each other, even when the leaders have different destinations.
bool sharedApproach(const std::vector<Object *> &members, const Coord3D &goal, float &heading, bool &abreast)
{
	using namespace SimMath;
	if (members.size() < 2) return false;
	Coord3D centre;
	if (!AIGroup::centerOf(members, centre)) return false;
	const float dx = subf32(goal.x, centre.x), dy = subf32(goal.y, centre.y);
	const float length = length2d(dx, dy);
	if (length < 1.0f) return false;
	// A formed front has no trailing rank to gather. Its wings need
	// freedom to adjust their paths as two lines pass through each other.
	bool singleRank = true;
	for (const Object *o : members)
	{
		if (!canMoveHorde(*o)) return false;
		// Keep independent arrivals for a surround or a short move within
		// the group. Every approach must be within 60 degrees of the centre's.
		const float x = subf32(goal.x, o->getPosition()->x), y = subf32(goal.y, o->getPosition()->y);
		const float projection = addf32(mulf32(dx, x), mulf32(dy, y));
		if (projection <= mulf32(mulf32(0.5f, length), length2d(x, y))) return false;
		const float depth = o->getAIUpdateInterface()->adapter().getGeometry().minorRadius;
		if (absD(subf32(projection, mulf32(length, length))) > mulf32(depth, length)) singleRank = false;
	}
	abreast = singleRank;
	heading = fstpDword(atan2d(dy, dx));
	return true;
}

// A click inside an already aligned group is a local regroup. Keep the ranks
// parallel instead of turning each battalion towards the middle. An accompanying
// builder or hero does not define the formation's facing.
bool regroupHeading(const std::vector<Object *> &members, const Coord3D &goal, float &heading)
{
	using namespace SimMath;
	const Object *first = nullptr;
	int count = 0;
	bool left = false, right = false, above = false, below = false;
	float footprint = 0.0f, farthest = 0.0f;
	for (const Object *o : members)
	{
		if (!canMoveHorde(*o)) continue;
		if (!first) first = o;
		const auto *a = first->getBasis(), *b = o->getBasis();
		// Half the 30 degree step used for goal reservations.
		if (addf32(mulf32(a[0], b[0]), mulf32(a[3], b[3])) < 0.9659258f) return false;
		const Coord3D &p = *o->getPosition();
		// Bound the regroup by the area of the selected formations. Distant
		// groups approaching from opposite sides keep their independent headings.
		const float radius = o->getAIUpdateInterface()->adapter().getGeometry().boundingCircleRadius();
		footprint = addf32(footprint, mulf32(4.0f, mulf32(radius, radius)));
		const float distance = sumSquares2(subf32(goal.x, p.x), subf32(goal.y, p.y));
		if (distance > farthest) farthest = distance;
		left |= p.x <= goal.x;
		right |= p.x >= goal.x;
		above |= p.y <= goal.y;
		below |= p.y >= goal.y;
		++count;
	}
	if (count < 2 || farthest > footprint || !left || !right || !above || !below) return false;
	heading = first->getOrientation();
	return true;
}

// Enhanced-only: a compact group ordered back the way it came can
// reverse in place. Translate its footprint instead of rotating each
// battalion's offset through the neighbours in front of it.
bool reversingMarch(const std::vector<Object *> &members, const Coord3D &goal, Coord3D &centre)
{
	using namespace SimMath;
	if (!AIGroup::centerOf(members, centre)) return false;
	const float dx = subf32(goal.x, centre.x), dy = subf32(goal.y, centre.y);
	const float distance = length2d(dx, dy);
	for (const auto *unit : members)
	{
		const auto *dir = unit->getBasis();
		if (unit->getTemplate() != members.front()->getTemplate() ||
			addf32(mulf32(dir[0], dx), mulf32(dir[3], dy)) > mulf32(-0.7f, distance)) return false;
		const Coord3D &p = *unit->getPosition();
		if (length2d(subf32(p.x, centre.x), subf32(p.y, centre.y)) > mulf32(0.6f, distance)) return false;
	}
	return true;
}

struct Place
{
	Object *unit;
	AIUpdateInterface *ai;
	Coord3D at;
	float heading; // a large unit's reserved heading
	bool large;
	bool checked = false;
};

void reserve(Pathfinder &pf, PathfindObject &adapter, const Place &p)
{
	if (p.large)
	{
		pf.updateGoalAngle(adapter, &p.at, p.heading, LAYER_GROUND);
	}
	else
	{
		pf.updateGoal(adapter, &p.at, LAYER_GROUND);
	}
}

// Two units trade places when that shortens the sum of the squared ways, which is when the units and their places lie in opposite orders. Every trade lowers
// the sum, so the passes end; the limit only bounds the time
void untangle(std::vector<Place> &places)
{
	bool traded = true;
	for (int pass = 0; traded && pass < 16; ++pass)
	{
		traded = false;
		for (size_t i = 0; i < places.size(); ++i)
		{
			for (size_t j = i + 1; j < places.size(); ++j)
			{
				Place &a = places[i], &b = places[j];
				if (a.unit->getTemplate() != b.unit->getTemplate())
				{
					continue;
				}
				const Coord3D &pa = *a.unit->getPosition(), &pb = *b.unit->getPosition();
				const float along = SimMath::addf32(SimMath::mulf32(SimMath::subf32(pa.x, pb.x), SimMath::subf32(a.at.x, b.at.x)),
					SimMath::mulf32(SimMath::subf32(pa.y, pb.y), SimMath::subf32(a.at.y, b.at.y)));
				if (along < -1.0f)
				{
					std::swap(a.at, b.at);
					std::swap(a.heading, b.heading);
					std::swap(a.checked, b.checked);
					traded = true;
				}
			}
		}
	}
}
} // namespace

void AIGroup::moveToPlacesOfTheirOwn(const Coord3D &pos, bool attackMove, CommandSourceType source)
{
	AIWorld &world = *m_logic.aiWorld();
	Pathfinder &pf = world.pathfinder();
	float heading = 0.0f;
	bool abreast = false;
	const bool align = !attackMove && source == CMD_FROM_PLAYER && sharedApproach(m_members, pos, heading, abreast);
	Coord3D centre{};
	const bool reverse = align && reversingMarch(m_members, pos, centre);
	const bool gather = !attackMove && source == CMD_FROM_PLAYER && m_members.size() > 1;
	const bool regroup = gather && !align && regroupHeading(m_members, pos, heading);
	if (gather) releaseHordeGoals(world, m_members);
	std::vector<Place> places;
	for (Object *o : m_members)
	{
		AIUpdateInterface *ai = o->isDestroyed() ? nullptr : o->getAIUpdateInterface();
		if (gather && ai && ai->adapter().isKindOf(PK_HORDE) && ai->adapter().isKindOf(PK_LARGE_RECTANGLE_PATHFIND) &&
			!canMoveHorde(*o)) continue; // a refused move keeps its previous place
		if (!ai || ai->isContained() || !ai->acceptCommand(source, 0))
		{
			continue; // as in the original
		}
		if (!ai->isDoingGroundMovement())
		{
			ai->aiMoveToPosition(pos, source);
			if (attackMove)
			{
				ai->armAttackMove(ai->stateMachine().goalPosition());
			}
			continue;
		}
		PathfindObject &adapter = world.adapterFor(*o);
		Place p{ o, ai, { pos.x, pos.y, pf.getLayerHeight(pos.x, pos.y, pf.getLayerAt(pos.x, pos.y, pos.z)) }, 0.0f, adapter.isKindOf(PK_LARGE_RECTANGLE_PATHFIND) };
		if (reverse)
		{
			// Keep the existing footprint only where the map can hold it.
			// The normal reservation below still checks terrain and neighbours.
			const auto &start = *o->getPosition();
			p.at.x = SimMath::addf32(pos.x, SimMath::subf32(start.x, centre.x));
			p.at.y = SimMath::addf32(pos.y, SimMath::subf32(start.y, centre.y));
			const auto cell = Pathfinder::worldToCellUnclamped(&p.at, true);
			if (pf.getCell(LAYER_GROUND, cell.x, cell.y))
				p.at.z = pf.getLayerHeight(p.at.x, p.at.y, pf.getLayerAt(p.at.x, p.at.y, pos.z));
			else
				p.at = pos;
		}
		if (p.large)
		{
			// looked for and reserved at one heading, so the reserved rectangles do not overlap
			p.heading = (align || (regroup && adapter.isKindOf(PK_HORDE))) ? heading : SimMath::pc24Add(ObjectKnockback::relativeAngle2D(*o, p.at), o->getOrientation());
		}
		p.checked = pf.adjustDestinationForOrder(adapter, ai->locomotorInfo(), &p.at, &pos, p.large ? &p.heading : nullptr);
		if (!p.checked)
		{
			p.at = pos;
		}
		reserve(pf, adapter, p); // the next unit looks further
		places.push_back(p);
	}
	untangle(places);
	for (const Place &p : places)
	{
		reserve(pf, world.adapterFor(*p.unit), p);
	}
	for (const Place &p : places)
	{
		const bool planned = gather && !abreast && p.checked && p.large && world.adapterFor(*p.unit).isKindOf(PK_HORDE);
		AIMover::GroupGoal scope(p.ai->mover(), planned);
		if (p.large && (align || regroup || !world.adapterFor(*p.unit).isKindOf(PK_HORDE)))
		{
			p.ai->aiMoveToPositionAndOrientate(p.at, pf.goalAngle(p.unit->getID()), source); // it stops as its place was reserved
		}
		else
		{
			p.ai->aiMoveToPosition(p.at, source);
		}
		if (attackMove)
		{
			p.ai->armAttackMove(p.ai->stateMachine().goalPosition());
		}
	}
}
