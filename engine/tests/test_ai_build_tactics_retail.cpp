// OpenBFME unit tests. GPL-3.0.
// The skirmish AI's build tactics (GameLogic/SkirmishAI/AIBuildTactics.h) in a whole retail game: Medium Mordor against Medium Men on Evendim. Every request of a
// StructureCreep, FarmBuilder or LumberMillBuild tactic is checked against the binary's rule for it (test_ai_build_tactics.cpp has the rules one by one, without
// game files); which of them run, and when, is the game's.

#include "HordeCompleteTestUtil.h"
#include "doctest.h"

#include "StartTestUtil.h"

#include "GameEngineDevice/Win32Device/Common/Win32BIGFileSystem.h"

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/PlayerTemplate.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameClient/GUI/Skirmish/IniSkirmishSetupSource.h"
#include "GameClient/LiveGame.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/NewGame/NewGame.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SkirmishAI/AIBaseBuilder.h"
#include "GameLogic/SkirmishAI/AIBuildTactics.h"
#include "GameLogic/SkirmishAI/AITacticalAI.h"
#include "GameLogic/SkirmishAI/SkirmishAIData.h"
#include "GameLogic/SkirmishAI/SkirmishAIManager.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace
{
int factionIndex(const PlayerTemplateStore &store, const std::string &name)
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

// one build tactic followed from its request to its end
struct Followed
{
	int player = -1;
	AIBuildTactics::Kind kind = AIBuildTactics::STRUCTURE_CREEP;
	std::shared_ptr<AIBuildRequest> request;
	ObjectID dozer = INVALID_ID;
	std::uint32_t ordered = 0, ended = 0;
	bool over = false;
	Coord3D site{}, base{}, fortress{};
	// at the tactic's end
	bool standing = false, garrison = false; // the structure is there; it has KindOf GARRISON
	bool dozerAlive = false, manned = false;
	int queued = -1; // units in the structure's queue
};

struct BuildTacticsGame
{
	std::unique_ptr<NewGameStart> start;
	std::unique_ptr<ArchiveW3DFileSource> source;
	std::unique_ptr<WW3DAssetManager> assets;
	std::unique_ptr<LiveGame> game;
	std::map<std::pair<int, std::uint32_t>, Followed> tactics; // by player and tactic id

	GameLogic &logic() { return game->logic(); }

	void load(starttest::Shared &s)
	{
		static std::vector<MapCacheEntry> cache;
		std::string error;
		if (cache.empty())
		{
			REQUIRE_MESSAGE(IniSkirmishSetupSource::loadMapCache(*s.mount->fs, cache, &error), error);
		}
		NewGameMessage m;
		m.game.mapName = "maps/map mp evendim/map mp evendim.map";
		m.game.seed = 2;
		m.game.startingCash = 1500;
		const char *factions[2] = { "FactionMordor", "FactionMen" };
		for (int i = 0; i < 2; ++i)
		{
			SkirmishGameSlot &slot = m.game.slots[i];
			slot.state = SLOT_MED_AI;
			slot.name = i == 0 ? u"Player0" : u"Player1";
			slot.playerTemplate = factionIndex(s.world->playerTemplates(), factions[i]);
			slot.startPos = i;
			slot.color = i;
			slot.teamNumber = i;
		}
		start = std::make_unique<NewGameStart>(RandomAlgorithm::ZH_CarryChain);
		REQUIRE_MESSAGE(NewGame::prepareNewGame(m, s.world->playerTemplates(), s.settings, cache, RandomAlgorithm::ZH_CarryChain, *start, &error), error);
		source = std::make_unique<ArchiveW3DFileSource>(*s.mount->fs);
		assets = std::make_unique<WW3DAssetManager>(*source);
		game = std::make_unique<LiveGame>(*s.world, *s.mount->fs, *assets, s.options);
		LiveGame::Options o;
		o.start = start.get();
		REQUIRE_MESSAGE(game->load(o, &error), error);
	}

	// after a frame: new requests are recorded, tactics that are gone or ended are closed
	void follow()
	{
		GameLogic &l = logic();
		std::map<std::pair<int, std::uint32_t>, bool> live;
		for (int i = 0; i < l.players().getPlayerCount(); ++i)
		{
			const AISkirmishPlayer *ai = l.skirmishAI().findAI(i);
			if (!ai)
			{
				continue;
			}
			for (const AITactic &t : ai->brain.tactics)
			{
				AIBuildTactics::Kind kind;
				if (!AIBuildTactics::ofTactic(t, kind) || !t.request)
				{
					continue;
				}
				const std::pair<int, std::uint32_t> key(i, (std::uint32_t)t.id);
				Followed &f = tactics[key];
				if (!f.request)
				{
					f.player = i;
					f.kind = kind;
					f.request = t.request;
					f.dozer = t.build.dozer;
					f.ordered = l.getFrame();
					f.site = t.build.site;
					f.base = ai->build.startPosition;
					const Object *fortress = AITacticalAI::firstDozerFactory(l, i);
					f.fortress = fortress ? *fortress->getPosition() : Coord3D{};
				}
				live[key] = !t.ended;
			}
		}
		for (auto &kv : tactics)
		{
			Followed &f = kv.second;
			if (f.over || live[kv.first])
			{
				continue;
			}
			f.over = true;
			f.ended = l.getFrame();
			const Object *dozer = l.findObjectByID(f.dozer);
			f.dozerAlive = dozer && !dozer->isEffectivelyDead();
			f.manned = dozer && dozer->testStatus((unsigned)CombatNames::statuses().insideGarrison);
			Object *built = l.findObjectByID(f.request->built);
			f.standing = built && !built->isEffectivelyDead();
			f.garrison = built && built->isKindOfName("GARRISON");
			f.queued = built && built->getProductionUpdate() ? built->getProductionUpdate()->getProductionCount() : -1;
		}
	}
};

double distance2D(const Coord3D &a, const Coord3D &b)
{
	return std::sqrt(((double)a.x - b.x) * ((double)a.x - b.x) + ((double)a.y - b.y) * ((double)a.y - b.y));
}

bool holds(const std::vector<std::string> &names, const std::string &name)
{
	return std::find(names.begin(), names.end(), name) != names.end();
}
} // namespace

TEST_CASE("ai build tactics retail: Mordor and Men build towers, extra farms and lumber mills where RotWK's rules put them (Evendim, seed 2)")
{
	OPENBFME_REQUIRE_START(s);
	BuildTacticsGame g;
	g.load(*s);
	for (int i = 0; i < 6500; ++i)
	{
		g.game->advance(0.2);
		g.follow();
	}
	const char *names[] = { "StructureCreep", "LumberMillBuild", "FarmBuilder" };
	std::ostringstream log;
	for (const auto &kv : g.tactics)
	{
		const Followed &f = kv.second;
		log << names[f.kind] << " player " << f.player << " #" << kv.first.second << " " << f.request->templateName << " ordered " << f.ordered << " ended " << (f.over ? (int)f.ended : -1)
			<< " state " << f.request->state << " at " << f.request->offset.x << "," << f.request->offset.y << " site " << f.site.x << "," << f.site.y << " base " << f.base.x << "," << f.base.y
			<< " standing " << f.standing << " garrison " << f.garrison << " dozer " << f.dozerAlive << " manned " << f.manned << " queued " << f.queued << "\n";
	}
	MESSAGE(log.str());
	int finished[AIBuildTactics::KIND_COUNT] = {};
	int garrisoned = 0;
	for (const auto &kv : g.tactics)
	{
		const Followed &f = kv.second;
		CAPTURE(kv.first.first);
		CAPTURE(kv.first.second);
		const AISkirmishPlayer *ai = g.logic().skirmishAI().findAI(f.player);
		REQUIRE(ai != nullptr);
		REQUIRE(ai->army != nullptr);
		const Coord3D &at = f.request->offset;
		const bool done = f.over && f.request->state == 2;
		finished[f.kind] += done ? 1 : 0;
		if (f.kind == AIBuildTactics::FARM_BUILDER)
		{
			CHECK(f.request->templateName == ai->army->economyTemplate);
			CHECK(distance2D(at, f.base) > 459.99); // tolerance: RW 0x9B59A5 draws 460 .. 800; the place is rounded to float
			CHECK(distance2D(at, f.base) < 800.01); // tolerance: as above
		}
		else if (f.kind == AIBuildTactics::LUMBER_MILL)
		{
			CHECK(holds(ai->army->scavangedResourceBuildings, f.request->templateName));
			CHECK(distance2D(at, f.fortress) > 499.99); // tolerance: RW 0x9B95EC keeps 500 from the fortress; no exact place without the port's own draws
			CHECK(f.queued <= 3); // tolerance: three workers (RW 0x9B8F84), fewer without the money for them or once one is out
		}
		else
		{
			CHECK(holds(ai->army->offensiveBuildings, f.request->templateName));
			// RW 0x9BA6D5: 200 from the defended place toward the base, measured in three dimensions
			const double dx = (double)f.base.x - f.site.x, dy = (double)f.base.y - f.site.y, dz = (double)f.base.z - f.site.z, k = 200.0 / std::sqrt(dx * dx + dy * dy + dz * dz);
			CHECK(std::fabs(at.x - (f.site.x + dx * k)) < 0.01); // tolerance: the port computes in float as RW does, this in double
			CHECK(std::fabs(at.y - (f.site.y + dy * k)) < 0.01); // tolerance: as above
			if (done && f.standing && f.dozerAlive)
			{
				CHECK(f.manned == f.garrison); // RW 0x9BABBF: only a GARRISON structure takes the dozer in, and the tactic ends once it is inside
				garrisoned += f.manned ? 1 : 0;
			}
		}
	}
	CHECK(finished[AIBuildTactics::STRUCTURE_CREEP] >= 1); // tolerance: how many depends on the fights; that the tactic comes to its end in a game is the statement
	CHECK(finished[AIBuildTactics::LUMBER_MILL] >= 1);     // tolerance: as above
	CHECK(finished[AIBuildTactics::FARM_BUILDER] >= 1);    // tolerance: as above
	CHECK(garrisoned >= 1);                                // tolerance: as above, a tower manned by its builder
}
