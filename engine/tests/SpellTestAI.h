// OpenBFME unit tests. GPL-3.0.
// Lane SPELL-2: TheAI for the spell book test games (a flat synthetic terrain of 8000 x 9000 units under an AIWorld). The effect objects of the spell book
// fire weapons (FireWeaponUpdate) and the combat geometry is the pathfinder's, so a game that casts needs one. Declare it after the GameLogic it serves, call attach()
// once the logic exists and reset the logic in the fixture's destructor (the objects leave the pathfinder while the world exists; MoveTestUtil.h).

#pragma once

#include "doctest.h"
#include "PathfindTestUtil.h"
#include "StartTestUtil.h"

#include "GameClient/MapChunks.h"
#include "GameEngineDevice/W3DDevice/GameClient/WorldHeightMap.h"
#include "GameEngineDevice/Win32Device/Common/Win32BIGFileSystem.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Map/TerrainLogic.h"

#include <memory>
#include <string>

namespace spelltest
{
struct GameAI
{
	pathtest::SyntheticTerrain terrain{ 800, 900 };
	AIWorldConfig config;
	std::unique_ptr<WorldHeightMap> heightMap;
	MapChunks mapChunks;
	TerrainLogic terrainLogic;
	std::unique_ptr<AIWorld> ai;
	GameLogic *attachedLogic = nullptr;

	~GameAI()
	{
		if (attachedLogic)
		{
			attachedLogic->setTerrain(nullptr);
		}
	}

	void attach(starttest::Shared &s, GameLogic &logic)
	{
		std::string err;
		REQUIRE_MESSAGE(AIWorldConfigLoader::load(*s.mount->fs, config, &err), err);
		heightMap = std::make_unique<WorldHeightMap>();
		heightMap->m_borderSize = 0;
		heightMap->m_width = 800;
		heightMap->m_height = 900;
		heightMap->m_dataSize = 800 * 900;
		heightMap->m_data.assign((size_t)heightMap->m_dataSize, 0);
		heightMap->m_boundaries.push_back(ICoord2D{ 800, 900 });
		terrainLogic.init(*heightMap, mapChunks);
		logic.setTerrain(&terrainLogic);
		attachedLogic = &logic;
		ai = std::make_unique<AIWorld>(logic, config, s.world->iniMacros());
		ai->attach();
		ai->newMap(terrain);
	}
};
} // namespace spelltest
