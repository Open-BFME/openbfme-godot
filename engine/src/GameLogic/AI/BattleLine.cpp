// OpenBFME. GPL-3.0. See BattleLine.h.
#include "GameLogic/AI/BattleLine.h"

#include "GameClient/FormationAssistant.h"
#include "GameLogic/Combat/CombatQueries.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object/Contain/HordeContainCore.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/ObjectGeometry.h"
#include "GameLogic/ObjectFilterMatch.h"
#include "GameLogic/SimMath.h"

#include <algorithm>

namespace
{
struct Entry
{
	Object *object = nullptr;
	HordeContain *horde = nullptr; ///< set for a battalion that can change its files
	std::string kind, preview;
	int men = 0;
	float across = 0.0f, deep = 0.0f;  ///< a soldier's share of the front and of the depth
	float width = 0.0f, depth = 0.0f;  ///< an object that keeps its shape
	float along = 0.0f;                ///< where it stands now, along the front
	int files = 0;
	float frontage() const { return horde ? SimMath::mulf32((float)files, across) : width; }
	float reach() const { return horde ? SimMath::mulf32((float)((men + files - 1) / files), deep) : depth; }
	int minFiles() const { return std::min(men, BattleLine::kMinFiles); }
};

typedef std::vector<Entry> Row;

constexpr int kShares = 256;

void setFiles(Row &row, int share)
{
	for (Entry &e : row)
	{
		if (e.horde)
		{
			e.files = std::max(e.minFiles(), e.men * share / kShares);
		}
	}
}

float frontage(const Row &row, float gap)
{
	float total = 0.0f;
	for (size_t i = 0; i < row.size(); ++i)
	{
		total = SimMath::addf32(total, SimMath::addf32(row[i].frontage(), i ? gap : 0.0f));
	}
	return total;
}

// every battalion of a row gets the same share of its men into the front: the largest one the line has room for
void widen(Row &row, float width, float gap)
{
	for (int share = kShares; share > 0; --share)
	{
		setFiles(row, share);
		if (frontage(row, gap) <= width)
		{
			return;
		}
	}
	setFiles(row, 0);
}

// The objects in rows no wider than the line at their narrowest. An object wider than the line has a row of its own.
std::vector<Row> split(const Row &all, float width, float gap)
{
	std::vector<Row> rows;
	for (const Entry &e : all)
	{
		if (!rows.empty())
		{
			Row wider = rows.back();
			wider.push_back(e);
			setFiles(wider, 0);
			if (frontage(wider, gap) <= width)
			{
				rows.back().push_back(e);
				continue;
			}
		}
		rows.push_back(Row{ e });
	}
	return rows;
}

// 0 the front, 1 archers, 2 siege engines, 3 the unarmed: the row order of FormationAssistant.ini's own templates
int rankOf(const std::string &kind)
{
	return kind == "archer" ? 1 : kind == "artillery" ? 2 : kind == "noncom" || kind == "dozer" ? 3 : 0;
}
} // namespace

const char *BattleLine::shapeName(int shape)
{
	switch (shape)
	{
	case SHAPE_LINE:
		return "Line";
	case SHAPE_RANKS:
		return "Ranks: archers behind";
	case SHAPE_WINGS:
		return "Cavalry on the wings";
	default:
		return "";
	}
}

std::vector<BattleLine::Place> BattleLine::arrange(GameLogic &logic, const FormationAssistant &data, const std::vector<unsigned> &ids, const Coord3D &middle,
	float angle, float width, int shape)
{
	std::vector<Place> places;
	if (!validShape(shape) || !validWidth(width))
	{
		return places;
	}
	const float c = SimMath::cosDet(angle), s = SimMath::sinDet(angle); // forward (c, s); along the front, to the right, (s, -c)
	Row all;
	for (unsigned id : ids)
	{
		Object *o = logic.findObjectByID(id);
		if (!o || o->isDestroyed() || o->isEffectivelyDead() || o->isKindOfName("HORDE_MEMBER"))
		{
			continue;
		}
		const AIUpdateInterface *ai = o->getAIUpdateInterface();
		if (!ai || ai->isImmobile() || !ObjectFilterMatch::allows(logic, data.valid, *o, nullptr))
		{
			continue;
		}
		Entry e;
		e.object = o;
		e.preview = data.defaultPreview;
		for (const FormationAssistant::Unit &u : data.units)
		{
			if (ObjectFilterMatch::allows(logic, u.filter, *o, nullptr))
			{
				e.kind = u.name;
				e.preview = u.preview.empty() ? data.defaultPreview : u.preview;
				break;
			}
		}
		HordeContain *horde = dynamic_cast<HordeContain *>(o->getContain());
		if (horde && horde->canStandInFiles())
		{
			e.horde = horde;
			e.men = (int)horde->core().occupiedRankSlots().size();
			horde->core().fileSpacing(e.across, e.deep);
		}
		else if (o->isKindOfName("HORDE"))
		{
			const auto &shapeOf = CombatQueries::geometry(*o);
			e.width = SimMath::mulf32(shapeOf.minorRadius, 2.0f);
			e.depth = SimMath::mulf32(shapeOf.majorRadius, 2.0f);
		}
		else
		{
			e.width = e.depth = SimMath::mulf32(CombatQueries::boundingCircleRadius(*o), 2.0f);
			if (const FormationAssistant::Decal *art = data.decal(e.preview, true)) // the preview's figure must have room as well
			{
				e.width = std::max(e.width, art->width);
				e.depth = std::max(e.depth, art->height);
			}
		}
		const Coord3D &p = *o->getPosition();
		e.along = SimMath::subf32(SimMath::mulf32(SimMath::subf32(p.x, middle.x), s), SimMath::mulf32(SimMath::subf32(p.y, middle.y), c));
		all.push_back(e);
	}
	// from the left end of the front to its right end in the order they stand in now, so their ways cross as little as they can
	std::sort(all.begin(), all.end(), [](const Entry &a, const Entry &b) { return a.along != b.along ? a.along < b.along : a.object->getID() < b.object->getID(); });

	Row groups[4];
	for (const Entry &e : all)
	{
		groups[shape == SHAPE_LINE ? 0 : rankOf(e.kind)].push_back(e);
	}

	float front = 0.0f; // the distance of a row's front behind the line
	for (Row &group : groups)
	{
		for (Row &row : split(group, width, data.columnPadding))
		{
			if (shape == SHAPE_WINGS)
			{
				// the left half of the row's cavalry, the others, the right half
				Row riders, others;
				for (const Entry &e : row)
				{
					(e.kind == "cav" ? riders : others).push_back(e);
				}
				const auto half = riders.begin() + (std::ptrdiff_t)((riders.size() + 1) / 2);
				row.assign(riders.begin(), half);
				row.insert(row.end(), others.begin(), others.end());
				row.insert(row.end(), half, riders.end());
			}
			widen(row, width, data.columnPadding);
			float along = SimMath::mulf32(frontage(row, data.columnPadding), -0.5f), deepest = 0.0f;
			for (const Entry &e : row)
			{
				const float side = SimMath::addf32(along, SimMath::mulf32(e.frontage(), 0.5f));
				const float back = SimMath::addf32(front, SimMath::mulf32(e.reach(), 0.5f));
				along = SimMath::addf32(along, SimMath::addf32(e.frontage(), data.columnPadding));
				deepest = std::max(deepest, e.reach());
				Place place;
				place.object = e.object->getID();
				place.preview = e.preview;
				place.files = e.horde ? e.files : 0;
				place.position.x = SimMath::addf32(middle.x, SimMath::subf32(SimMath::mulf32(side, s), SimMath::mulf32(back, c)));
				place.position.y = SimMath::subf32(middle.y, SimMath::addf32(SimMath::mulf32(side, c), SimMath::mulf32(back, s)));
				if (e.horde)
				{
					const std::vector<HordeContainCore::Slot> slots = e.horde->core().slotsInFiles(e.files);
					for (int i : e.horde->core().occupiedRankSlots())
					{
						place.figures.push_back(Coord2D{ slots[(size_t)i].x, slots[(size_t)i].y });
					}
				}
				else if (e.object->isKindOfName("HORDE"))
				{
					// a formation of its own stands around the middle of its soldiers, which need not be the horde's position
					const Coord2D center = FormationAssistant::rankCenter(*e.object);
					place.position.x = SimMath::subf32(place.position.x, SimMath::subf32(SimMath::mulf32(center.x, c), SimMath::mulf32(center.y, s)));
					place.position.y = SimMath::subf32(place.position.y, SimMath::addf32(SimMath::mulf32(center.x, s), SimMath::mulf32(center.y, c)));
					place.figures = FormationAssistant::rankOffsets(*e.object);
				}
				place.position.z = logic.getGroundHeight(place.position.x, place.position.y);
				places.push_back(std::move(place));
			}
			front = SimMath::addf32(front, SimMath::addf32(deepest, data.rowPadding));
		}
	}
	return places;
}
