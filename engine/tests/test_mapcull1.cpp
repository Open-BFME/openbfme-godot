// OpenBFME unit tests. GPL-3.0.
// lane MAPCULL-1: GameLogic::loadAllObjects RW 0x62DCE4, the cull at RW 0x62DF7B .. 0x62DFE9 (BFME2 0x644D56, open-bfme-2
// GameLogicInit.cpp:5283-5288): a map object whose originalOwner starts with "Player_" and resolves to the neutral player's default team (a
// multiplayer slot nobody took) is not made, unless its template has KindOf NEVER_CULL_FOR_MP (tt + 0x122 bit 1). Retail skirmish starts on
// the two RotWK maps the decompfind census names (logs: cullcheck): map mp brown lands owns a Backdoor3 tactical marker through Player_3, map mp
// amon sul fortress owns FornostBuilding04 / 05 / 07 through Player_1 next to its NEVER_CULL_FOR_MP fortress walls. SKIP without the installs.

#include "doctest.h"

#include "StartTestUtil.h"

#include "GameEngineDevice/Win32Device/Common/Win32BIGFileSystem.h"
#include "Common/PlayerList.h"
#include "Common/PlayerTemplate.h"
#include "GameClient/GUI/Skirmish/IniSkirmishSetupSource.h"
#include "GameClient/LiveGame.h"
#include "GameLogic/NewGame/NewGame.h"
#include "GameLogic/Object/Object.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"

#include <map>
#include <string>
#include <vector>

namespace
{
int templateIndex(const PlayerTemplateStore &store, const std::string &name)
{
	for (int i = 0; i < store.getPlayerTemplateCount(); ++i)
	{
		if (store.getNthPlayerTemplate(i)->getName() == name)
		{
			return i;
		}
	}
	return -1;
}

struct CullRun
{
	size_t culled = 0;
	std::map<std::string, size_t> culledByTemplate;
	std::map<std::string, int> alive;            // live objects per template name after load
	std::map<std::string, int> aliveNeutral;     // ... of the neutral player
};

CullRun runMap(starttest::Shared &s, const std::string &map, const std::vector<int> &starts)
{
	static std::vector<MapCacheEntry> cache;
	std::string error;
	if (cache.empty())
	{
		REQUIRE_MESSAGE(IniSkirmishSetupSource::loadMapCache(*s.mount->fs, cache, &error), error);
	}
	NewGameMessage m;
	m.game.mapName = "maps/" + map + "/" + map + ".map";
	m.game.seed = 1234;
	m.game.startingCash = 1500;
	const char *factions[] = { "FactionMen", "FactionMordor", "FactionElves", "FactionIsengard" };
	for (size_t i = 0; i < starts.size(); ++i)
	{
		SkirmishGameSlot &slot = m.game.slots[i];
		slot.state = i == 0 ? SLOT_PLAYER : SLOT_MED_AI;
		slot.name = i == 0 ? u"Human" : u"Computer";
		slot.playerTemplate = templateIndex(s.world->playerTemplates(), factions[i]);
		slot.startPos = starts[i];
		slot.color = (int)i;
		slot.teamNumber = (int)i;
	}
	NewGameStart start(RandomAlgorithm::ZH_CarryChain);
	REQUIRE_MESSAGE(NewGame::prepareNewGame(m, s.world->playerTemplates(), s.settings, cache, RandomAlgorithm::ZH_CarryChain, start, &error), error);
	ArchiveW3DFileSource source(*s.mount->fs);
	WW3DAssetManager assets(source);
	LiveGame game(*s.world, *s.mount->fs, assets, s.options);
	LiveGame::Options o;
	o.start = &start;
	REQUIRE_MESSAGE(game.load(o, &error), error);
	CullRun r;
	const LiveGame::Report rep = game.report();
	r.culled = rep.loop.culledForMP;
	r.culledByTemplate = rep.loop.culledByTemplate;
	GameLogic &logic = game.logic();
	const Player *neutral = logic.players().getNeutralPlayer();
	for (Object *x = logic.getFirstObject(); x; x = x->getNextObject())
	{
		++r.alive[x->getTemplate()->getName()];
		r.aliveNeutral[x->getTemplate()->getName()] += x->getControllingPlayer() == neutral ? 1 : 0;
	}
	return r;
}
} // namespace

TEST_CASE("mapcull1 retail: brown lands without a player on start 3 has no Backdoor3; with one it keeps it (RW 0x62DF7B)")
{
	OPENBFME_REQUIRE_START(s);
	CullRun empty = runMap(*s, "map mp brown lands", { 0, 1 });
	CHECK(empty.culled == 1);
	CHECK(empty.culledByTemplate["Backdoor3"] == 1);
	CHECK(empty.alive["Backdoor3"] == 0);
	CullRun taken = runMap(*s, "map mp brown lands", { 0, 2 });
	CHECK(taken.culled == 0);
	CHECK(taken.alive["Backdoor3"] == 1);
	CHECK(taken.aliveNeutral["Backdoor3"] == 0); // Player_3's own
}

TEST_CASE("mapcull1 retail: amon sul fortress without start 1 loses FornostBuilding04/05/07 and keeps its NEVER_CULL_FOR_MP fortress (neutral)")
{
	OPENBFME_REQUIRE_START(s);
	CullRun empty = runMap(*s, "map mp amon sul fortress", { 1, 2 });
	CHECK(empty.culled == 3);
	CHECK(empty.culledByTemplate["FornostBuilding04"] == 1);
	CHECK(empty.culledByTemplate["FornostBuilding05"] == 1);
	CHECK(empty.culledByTemplate["FornostBuilding07"] == 1);
	CHECK(empty.alive["FornostBuilding04"] + empty.alive["FornostBuilding05"] + empty.alive["FornostBuilding07"] == 0);
	// the census: AmonSulWall x30, AmonSulGate x3 under Player_1, all NEVER_CULL_FOR_MP: kept, on the neutral default team
	CHECK(empty.alive["AmonSulWall"] == 30);
	CHECK(empty.aliveNeutral["AmonSulWall"] == 30);
	CHECK(empty.alive["AmonSulGate"] == 3);
	CullRun taken = runMap(*s, "map mp amon sul fortress", { 0, 1 });
	CHECK(taken.culled == 0);
	CHECK(taken.alive["FornostBuilding04"] == 1);
	CHECK(taken.alive["FornostBuilding05"] == 1);
	CHECK(taken.alive["FornostBuilding07"] == 1);
	CHECK(taken.aliveNeutral["AmonSulWall"] == 0);
}
