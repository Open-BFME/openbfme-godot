// OpenBFME unit tests. GPL-3.0.
// A real skirmish with a commander (Commander v2) in the second slot and an idle human in the first, for the tests of what the commander does.

#pragma once

#include "StartTestUtil.h"

#include "GameClient/GUI/Skirmish/IniSkirmishSetupSource.h"
#include "GameClient/LiveGame.h"
#include "GameLogic/NewGame/NewGame.h"
#include "GameLogic/SkirmishAI/AICommander.h"
#include "GameLogic/SkirmishAI/CommanderBrain.h"
#include "GameLogic/SkirmishAI/SkirmishAIManager.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"
#include "GameEngineDevice/Win32Device/Common/Win32BIGFileSystem.h"

#include <memory>
#include <string>
#include <vector>

namespace commandertest
{
struct Game
{
	ArchiveW3DFileSource source;
	WW3DAssetManager assets;
	NewGameStart start;
	std::unique_ptr<LiveGame> live;
	CommanderBrain *brain = nullptr; ///< owned by the game

	Game(starttest::Shared &s, const std::string &faction, const std::string &map = "maps/map mp evendim/map mp evendim.map", unsigned seed = 1234)
		: source(*s.mount->fs), assets(source), start(RandomAlgorithm::ZH_CarryChain)
	{
		NewGameMessage m;
		m.game.mapName = map;
		m.game.seed = (int)seed;
		m.game.startingCash = 1000;
		for (int i = 0; i < 2; ++i)
		{
			SkirmishGameSlot &slot = m.game.slots[i];
			slot.state = i == 0 ? SLOT_PLAYER : SLOT_COMMANDER_AI;
			slot.name = i == 0 ? u"Human" : u"Commander";
			const PlayerTemplateStore &store = s.world->playerTemplates();
			for (int t = 0; t < store.getPlayerTemplateCount(); ++t)
			{
				slot.playerTemplate = store.getNthPlayerTemplate(t)->getName() == faction ? t : slot.playerTemplate;
			}
			slot.startPos = slot.color = slot.teamNumber = i;
		}
		std::vector<MapCacheEntry> cache;
		std::string error;
		REQUIRE_MESSAGE(IniSkirmishSetupSource::loadMapCache(*s.mount->fs, cache, &error), error);
		REQUIRE_MESSAGE(NewGame::prepareNewGame(m, s.world->playerTemplates(), s.settings, cache, RandomAlgorithm::ZH_CarryChain, start, &error), error);
		live = std::make_unique<LiveGame>(*s.world, *s.mount->fs, assets, s.options);
		LiveGame::Options o;
		o.start = &start;
		REQUIRE_MESSAGE(live->load(o, &error), error);
		REQUIRE(logic().skirmishAI().commanders().all().size() == 1);
		findBrain();
	}
	GameLogic &logic() { return live->logic(); }
	Player &player() { return *logic().players().getNthPlayer(logic().skirmishAI().commanders().all()[0].player); }
	void frames(int n)
	{
		for (int i = 0; i < n; ++i)
		{
			logic().runLogicFrame();
		}
	}
	// a loaded game has new brains
	void load(const std::vector<std::uint8_t> &bytes)
	{
		std::string error;
		REQUIRE_MESSAGE(live->loadSnapshot(bytes, &error), error);
		findBrain();
	}

private:
	void findBrain()
	{
		brain = dynamic_cast<CommanderBrain *>(logic().skirmishAI().commanders().all()[0].brain.get());
		REQUIRE(brain != nullptr);
	}
};
} // namespace commandertest
