// OpenBFME. GPL-3.0.
//
// A battalion that stands in a chosen number of files (Enhanced only, not retail: docs/BATTLE-LINES.md). The slot table keeps its records, ranks, unit types and
// member links; only the places of the slots change. The table is hashed and saved with its places, so a reshaped battalion needs no state of its own.
#include "GameLogic/Object/Contain/HordeContainCore.h"

#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object/Contain/HordeContainBehaviorData.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"

#include <algorithm>
#include <cmath>

namespace
{
size_t rankSlotCount(const HordeContainModuleData &data)
{
	size_t n = 0;
	for (const RankInfo &r : data.m_rankInfo)
	{
		n += r.positions.size();
	}
	return n;
}
} // namespace

// The distances of the data's own formation: `across` between neighbours side by side, `deep` between neighbours behind each other. A pair counts as side by side
// when it lies more sideways than forward, so staggered and round formations give a distance as well. One direction without a pair takes the other's.
bool HordeContainCore::fileSpacing(float &across, float &deep) const
{
	across = deep = 0.0f;
	std::vector<HordeRankPosition> all;
	for (const RankInfo &r : m_data.m_rankInfo)
	{
		all.insert(all.end(), r.positions.begin(), r.positions.end());
	}
	for (size_t i = 0; i < all.size(); ++i)
	{
		for (size_t j = i + 1; j < all.size(); ++j)
		{
			const float dx = SimMath::subf32(all[i].x, all[j].x), dy = SimMath::subf32(all[i].y, all[j].y);
			const float d = SimMath::length2d(dx, dy);
			float &best = SimMath::absD(dx) < SimMath::absD(dy) ? across : deep;
			if (d > 0.0f && (best == 0.0f || d < best))
			{
				best = d;
			}
		}
	}
	across = across == 0.0f ? deep : across;
	deep = deep == 0.0f ? across : deep;
	return across > 0.0f;
}

// the slots of the ranks that hold a member now, front rank first
std::vector<int> HordeContainCore::occupiedRankSlots() const
{
	const int count = (int)std::min(rankSlotCount(m_data), m_slots.size());
	std::vector<int> out;
	for (const Member &m : m_members)
	{
		const int s = slotOf(m.id);
		if (s >= 0 && s < count && std::find(out.begin(), out.end(), s) == out.end())
		{
			out.push_back(s);
		}
	}
	std::sort(out.begin(), out.end(), [this](int a, int b) {
		return m_slots[(size_t)a].rank != m_slots[(size_t)b].rank ? m_slots[(size_t)a].rank < m_slots[(size_t)b].rank : a < b;
	});
	return out;
}

// The slot table with the occupied slots in rows of `files`, the front rank's slots in the first row and the last row centred. The block of the living is centred
// on the horde; the free slots (reinforcements) fill the rows behind it, the leader's and the banner carriers' slots stand in front of it.
std::vector<HordeContainCore::Slot> HordeContainCore::slotsInFiles(int files) const
{
	std::vector<Slot> out = m_slots;
	std::vector<int> order = occupiedRankSlots();
	float across = 0.0f, deep = 0.0f;
	if (files < 1 || order.empty() || !fileSpacing(across, deep))
	{
		return out;
	}
	const int living = (int)order.size();
	files = std::min(files, living);
	const int rows = (living + files - 1) / files;
	const float front = SimMath::mulf32(SimMath::mulf32((float)(rows - 1), 0.5f), deep);
	const size_t rankSlots = std::min(rankSlotCount(m_data), out.size());
	for (size_t i = 0; i < rankSlots; ++i)
	{
		if (std::find(order.begin(), order.end(), (int)i) == order.end())
		{
			order.push_back((int)i);
		}
	}
	const auto place = [&](Slot &s, int row, int file, int inRow) {
		s.x = SimMath::subf32(front, SimMath::mulf32((float)row, deep));
		s.y = SimMath::mulf32(SimMath::subf32(SimMath::mulf32((float)(inRow - 1), 0.5f), (float)file), across);
		s.x2 = s.x;
		s.y2 = s.y;
	};
	// the living, then the free slots, each from the start of a row
	int row = 0;
	for (size_t begin = 0; begin < order.size();)
	{
		const size_t groupEnd = begin < (size_t)living ? (size_t)living : order.size();
		const int inRow = (int)std::min(groupEnd - begin, (size_t)files);
		for (int f = 0; f < inRow; ++f)
		{
			place(out[(size_t)order[begin + (size_t)f]], row, f, inRow);
		}
		begin += (size_t)inRow;
		++row;
	}
	const int extra = (int)(out.size() - rankSlots);
	for (int e = 0; e < extra; ++e)
	{
		place(out[rankSlots + (size_t)e], -1, e, extra);
	}
	return out;
}

void HordeContainCore::standInFiles(int files)
{
	m_slots = slotsInFiles(files);
}

// A formation of its own (a porcupine, a wedge, a block: every AlternateFormation) and a machine with its crew keep the places of their data.
bool HordeContain::canStandInFiles() const
{
	const HordeContainModuleData &d = m_data->horde;
	float across = 0.0f, deep = 0.0f;
	return d.m_thisFormationIsTheMainFormation && !d.m_isPorcupineFormation && !m_core->hasMachineRank() && !m_core->occupiedRankSlots().empty() &&
		m_core->fileSpacing(across, deep);
}

void HordeContain::standInFiles(int files)
{
	if (!canStandInFiles())
	{
		return;
	}
	m_core->standInFiles(files);
	reassignMembersToNearestSlots(); // each member takes the nearest place of its own kind
	updateFormation();
}

bool AIUpdateInterface::aiMoveToPlace(const Coord3D &pos, float angle, CommandSourceType source, bool attackMove)
{
	Pathfinder &pf = world().pathfinder();
	bool exact = world().mapReady();
	if (exact)
	{
		const PathfindCell *cell = pf.getCell(LAYER_GROUND, SimMath::floorToInt(SimMath::mulf32(pos.x, 0.1f)), SimMath::floorToInt(SimMath::mulf32(pos.y, 0.1f)));
		const PathfindLocomotorInfo info = locomotorInfo();
		exact = cell && cell->getType() == PathfindCell::CELL_CLEAR && pf.clientSafeQuickDoesPathExist(info, getObject()->getPosition(), &pos, &adapter());
	}
	m_machine->setExactGoal(exact);
	const bool accepted = attackMove ? aiAttackMoveToPositionAndFaceDirection(pos, angle, source) : aiMoveToPositionAndOrientate(pos, angle, source);
	m_machine->setExactGoal(false);
	if (accepted && exact)
	{
		pf.updateGoalAngle(adapter(), &pos, angle, LAYER_GROUND); // the soldiers' places, in the direction they will face: the units ordered next see them taken
	}
	return accepted;
}
