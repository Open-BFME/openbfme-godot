// OpenBFME. GPL-3.0.
//
// ShroudManager's ghosts (S-561): what is left of a destroyed building's shroud record while a player still remembers the building.
//
// TARGET FACTS (RotWK 2.01 game.dat):
//   * RW 0x691602: an object gets a ghost object when GlobalData + 0xC69 is set (the constructor's 1, RW 0x643402; no INI key), its template is
//     KINDOF IMMOBILE (+ 0x108 bit 2) and none of its draw modules is a W3DDefaultDraw.
//   * RW 0xB4F510 (the object leaves): RW 0xB4E190 first takes the look off; when the record has a ghost and any player has seen the object and has it cached as
//     FOGGED (3), the record stays, without its object. Otherwise RW 0xB4EAC0 ends it, the ghost with it.
//   * RW 0xB4E890 goes on for the kept record: a clear cell (CLEAR / PARTIAL_CLEAR) or only shrouded ones make the ghost let go of that player's
//     snapshot (its slot 3); all fogged leaves it.
//   * RW 0x463E6C (BFME2 0x464675, snapShot): nothing for a drawable that is effectively hidden; otherwise, when at least one draw module gave a render
//     object to clone, the ghost object copies the object's GeometryInfo, position and angle (RW 0x463F78 .. 0x463F98); RW 0x4631B0 (BFME2 0x463A1D,
//     freeSnapShot) frees the pictures and leaves the three as they are.
//   * RW 0x462D20 (the ghost manager's updateOrphanedObjects): a ghost without its object ends when the local player has no picture of it, whoever else remembers it.
// Only the local player has snapshots (BFME2 0x464675 / 0x463A1D), so nothing here is game state: the list is not hashed and no rule of the simulation
// reads it. The picture is the client's: GameClient/DrawableGhost.h.

#include "GameLogic/System/ShroudManager.h"

#include "Common/PlayerList.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DModelDraw.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/System/InvisibilityManager.h"

#include <algorithm>

namespace
{
// a draw module that shows a model right now (DrawModule slot 0xC4, BFME2 0x625A98: the base class has no render object, and a model draw whose state says
// "Model = None" has none either). The state is picked by the object's flags as the drawable picks it (RW 0x4B4379)
bool showsModel(const ModuleData *data, const ModelConditionFlags &flags)
{
	const W3DModelDrawModuleData *model = dynamic_cast<const W3DModelDrawModuleData *>(data);
	const ModelConditionInfo *info = model ? model->findBestInfo(flags) : nullptr;
	return info && !info->modelName().empty();
}

// the drawable is effectively hidden on the local player's screen (RW 0x463E6C's first test). The drawable is the client's, so its flags are derived from what
// sets them, as LogicSnapshot does: the flag the logic sets (RW 0x6718FB), another player's phantom structure (RW 0x88D3B2 .. 0x88D3DB), and stealth
// (RW 0x81AA03 look 5, while every draw module is affected by stealth: Drawable + 0x3AB, RW 0x679AE8)
bool hiddenFrom(const Object &obj, const Player *local)
{
	static const int phantom = ObjectTemplateInfoBuilder::objectStatusIndex("PHANTOM_STRUCTURE");
	if (obj.isDrawableHidden() || (phantom >= 0 && obj.testStatus((unsigned)phantom) && obj.getControllingPlayer() != local))
	{
		return true;
	}
	if (InvisibilityManager::clientLook(obj, local) != 5)
	{
		return false;
	}
	const auto &draws = static_cast<const ThingTemplate *>(obj.getTemplate())->getFinalOverride()->moduleList(MODULETYPE_DRAW).nuggets();
	return std::all_of(draws.begin(), draws.end(), [](const auto &n) {
		const W3DModelDrawModuleData *model = dynamic_cast<const W3DModelDrawModuleData *>(n.data.get());
		return !model || model->m_affectedByStealth;
	});
}
} // namespace

bool ShroudManager::drawsMakeGhost(const ThingTemplate &finalOverride)
{
	for (const auto &nugget : finalOverride.moduleList(MODULETYPE_DRAW).nuggets())
	{
		if (nugget.name == "W3DDefaultDraw")
		{
			return false;
		}
	}
	return true;
}

bool ShroudManager::makesGhost(const Object &obj)
{
	static const int immobile = ObjectTemplateInfoBuilder::kindOfIndex("IMMOBILE");
	return obj.isKindOf((unsigned)immobile) && drawsMakeGhost(*static_cast<const ThingTemplate *>(obj.getTemplate())->getFinalOverride());
}

void ShroudManager::takeGhostPlace(const Object &obj)
{
	if (hiddenFrom(obj, m_logic.players().getNthPlayer(m_localPlayer)))
	{
		return; // RW 0x463E9D .. 0x463EA2: no snapshot; a place taken earlier stays as it is
	}
	const ThingTemplate &tt = *static_cast<const ThingTemplate *>(obj.getTemplate())->getFinalOverride();
	ModelConditionFlags flags;
	std::copy(obj.getModelConditionBits().begin(), obj.getModelConditionBits().end(), flags.words());
	const auto &draws = tt.moduleList(MODULETYPE_DRAW).nuggets();
	if (!makesGhost(obj) || std::none_of(draws.begin(), draws.end(), [&flags](const auto &n) { return showsModel(n.data.get(), flags); }))
	{
		return; // RW 0x463F74: no render object was cloned, the place is not taken
	}
	m_ghostPlaces[obj.getID()] = GhostPlace{ obj.geometryShapes(), *obj.getPosition(), obj.getOrientation() };
}

bool ShroudManager::localRemembers(std::uint32_t players) const
{
	return m_localPlayer >= 0 && m_localPlayer < kMaxPlayers && (players & (1u << m_localPlayer)) != 0;
}

void ShroudManager::keepGhost(const Record &r, const Object &obj)
{
	std::uint32_t players = 0;
	for (int p = 0; p < kMaxPlayers; ++p)
	{
		if (r.seen[(size_t)p] && r.status[(size_t)p] == (std::uint8_t)OBJECTSHROUD_FOGGED)
		{
			players |= 1u << p;
		}
	}
	const bool kept = players != 0 && makesGhost(obj);
	if (kept)
	{
		m_ghosts.push_back(Ghost{ r.id, r.covered, players });
	}
	if (!kept || !localRemembers(players))
	{
		m_ghostPlaces.erase(r.id); // RW 0xB4EAC0: the ghost object ends with the record; RW 0x462D20: or as soon as the local player has no picture of it
	}
}

bool ShroudManager::ghostStands(const Ghost &g, const std::vector<int> &viewers) const
{
	bool remembered = false;
	for (int p : viewers)
	{
		if (p < 0 || p >= kMaxPlayers)
		{
			continue;
		}
		remembered = remembered || (g.players & (1u << p)) != 0;
		for (int index : g.covered)
		{
			if (m_cells[(size_t)index].lookers[(size_t)p] > 0)
			{
				return false;
			}
		}
	}
	return remembered;
}

void ShroudManager::updateGhosts()
{
	for (Ghost &g : m_ghosts)
	{
		for (int p = 0; p < kMaxPlayers; ++p)
		{
			if (!(g.players & (1u << p)))
			{
				continue;
			}
			bool clear = false, fogged = false;
			for (int index : g.covered)
			{
				const std::int16_t lookers = m_cells[(size_t)index].lookers[(size_t)p];
				clear = clear || lookers > 0;
				fogged = fogged || lookers == 0;
			}
			if (clear || !fogged)
			{
				g.players &= ~(1u << p);
			}
		}
	}
	const auto ended = [this](const Ghost &g) {
		if (!localRemembers(g.players))
		{
			m_ghostPlaces.erase(g.id); // RW 0x462D20: whoever else still remembers it
		}
		return g.players == 0;
	};
	m_ghosts.erase(std::remove_if(m_ghosts.begin(), m_ghosts.end(), ended), m_ghosts.end());
}
