// OpenBFME. GPL-3.0.
//
// Enhanced only (docs/UBER.md, SPREAD and AVOID): a move order to one point gives every unit a place of its own, and units of a kind trade places until their ways
// do not cross. Original: AIGroup::planningMoveToPosition (RW 0x94DF97).

#include "GameLogic/AI/AIGroup.h"

#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Module/PhysicsBehavior.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/SimMath.h"

#include <utility>
#include <vector>

namespace
{
struct Place
{
	Object *unit;
	AIUpdateInterface *ai;
	Coord3D at;
	float heading; // a large unit's reserved heading
	bool large;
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
	std::vector<Place> places;
	for (Object *o : m_members)
	{
		AIUpdateInterface *ai = o->isDestroyed() ? nullptr : o->getAIUpdateInterface();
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
		if (p.large)
		{
			// looked for and reserved at one heading, so the reserved rectangles do not overlap
			p.heading = SimMath::pc24Add(ObjectKnockback::relativeAngle2D(*o, p.at), o->getOrientation());
		}
		if (!(p.large ? pf.adjustDestinationFacing(adapter, ai->locomotorInfo(), &p.at, &pos, p.heading) : pf.adjustDestination(adapter, ai->locomotorInfo(), &p.at, &pos)))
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
		if (p.large && !world.adapterFor(*p.unit).isKindOf(PK_HORDE))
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
