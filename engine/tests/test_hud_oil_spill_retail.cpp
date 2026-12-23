// OpenBFME retail tests for OilSpillUpdate (RW 0x88F97A): Create-a-Hero's oil drum lays its breadcrumbs. They share the HUD tests' retail world (the
// file name sorts with the test_hud_* files) and SKIP when ROTWK_INSTALL / BFME2_INSTALL are unset.

#include "doctest.h"
#include "HudTestUtil.h"

#include "Common/PlayerList.h"
#include "Common/Team.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Combat/CombatState.h"
#include "GameLogic/Economy.h"
#include "GameLogic/EconomySettings.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/OilSpillUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/Object/RetailObjectWorld.h"

#include "PathfindTestUtil.h"
#include "RetailTestMount.h"

#include <memory>
#include <string>
#include <vector>

namespace
{
using hudtest::SharedWorld;
using hudtest::shared;

struct Arena
{
	std::unique_ptr<RetailObjectWorld::ContextScope> context;
	TeamFactory teams;
	PlayerList players;
	GameLogic logic;
	AIWorldConfig cfg;
	pathtest::SyntheticTerrain terrain;
	std::unique_ptr<AIWorld> ai;

	explicit Arena(SharedWorld &s)
		: context(s.world->enterContext())
		, players(s.world->nameKeys(), s.world->playerTemplates(), teams)
		, logic(s.world->things(), s.world->modules(), players, RandomAlgorithm::ZH_CarryChain)
		, terrain(120, 120)
	{
		SkirmishSetup setup;
		setup.startingMoney = 0;
		setup.players.push_back({ "A", "FactionMen", true, 0, 0, 1 });
		setup.players.push_back({ "B", "FactionMordor", false, 1, 0, 2 });
		const std::vector<std::string> errors = players.setupSkirmish(setup);
		REQUIRE_MESSAGE(errors.empty(), (errors.empty() ? "" : errors[0]));
		std::string err;
		REQUIRE_MESSAGE(GameLogicSettingsLoader::load(*s.mount->fs, logic.settings(), &err), err);
		REQUIRE_MESSAGE(EconomySettings::load(*s.mount->fs, logic.economy().settings(), &err), err);
		logic.random().seedRandom(7);
		logic.economy().initAllCommandPoints();
		REQUIRE_MESSAGE(AIWorldConfigLoader::load(*s.mount->fs, cfg, &err), err);
		ai = std::make_unique<AIWorld>(logic, cfg, s.world->iniMacros());
		ai->attach();
		ai->newMap(terrain);
		logic.partition().setRegion(0.0f, 0.0f, 1200.0f, 1200.0f); // the terrain's extent (RW 0x62FCCD)
		logic.combat().setAutoAcquireEnabled(false);
	}
	~Arena()
	{
		logic.reset();
		ai.reset();
	}
	Object *place(const char *templateName, float x, float y)
	{
		const ThingTemplate *t = shared().world->things().findTemplate(templateName);
		REQUIRE_MESSAGE(t != nullptr, "retail template " << templateName);
		Object *o = logic.newObject(t, players.findPlayerWithName("A")->getDefaultTeam(), ObjectStatusMaskType{});
		REQUIRE_MESSAGE(o != nullptr, templateName);
		const Coord3D p{ x, y, 0.0f };
		o->setPosition(&p);
		return o;
	}
	std::vector<Object *> crumbs()
	{
		std::vector<Object *> out;
		for (Object *o = logic.getFirstObject(); o; o = o->getNextObject())
		{
			if (o->getTemplate()->getName() == "CreateAHeroBreadCrumb_Level1")
			{
				out.push_back(o);
			}
		}
		return out;
	}
	void moveTo(Object *o, float x, float y)
	{
		const Coord3D p{ x, y, 0.0f };
		o->setPosition(&p);
		logic.runLogicFrame();
	}
};
} // namespace

TEST_CASE("oil spill retail: CreateAHeroOilDrum_Level1 lays CreateAHeroBreadCrumb_Level1 for its player where it starts and every IgnitionWeaponSpacing")
{
	if (!hudtest::haveWorld("oil spill retail"))
	{
		return;
	}
	Arena a(shared());
	Object *drum = a.place("CreateAHeroOilDrum_Level1", 600.0f, 600.0f);
	OilSpillUpdate *mod = dynamic_cast<OilSpillUpdate *>(drum->findModule("OilSpillUpdate"));
	REQUIRE(mod);
	const OilSpillUpdateModuleData *data = dynamic_cast<const OilSpillUpdateModuleData *>(mod->getModuleData());
	REQUIRE(data);
	CHECK(data->m_breadcrumbName == "CreateAHeroBreadCrumb_Level1");
	CHECK(data->m_oilSpillFX == "FX_OilSpill");
	const float spacing = data->m_ignitionWeaponSpacing; // CREATE_A_HERO_OIL_BREADCRUMB_SPACING_L1
	REQUIRE(spacing == 20.0f); // createaherogamedata.inc
	a.logic.runLogicFrame();
	a.logic.runLogicFrame();

	std::vector<Object *> crumbs = a.crumbs();
	REQUIRE(crumbs.size() == 1u);
	CHECK(crumbs[0]->getPosition()->x == 600.0f);
	CHECK(crumbs[0]->getPosition()->y == 600.0f);
	CHECK(crumbs[0]->getControllingPlayer() == a.players.findPlayerWithName("A"));
	CHECK(a.logic.fxEvents().perSite().at("OilSpillUpdate") == 1u);

	a.moveTo(drum, 600.0f + spacing * 0.5f, 600.0f);
	CHECK(a.crumbs().size() == 1u);
	a.moveTo(drum, 600.0f + spacing, 600.0f);
	CHECK(a.crumbs().size() == 2u);
	CHECK(mod->points().size() == 2u);
	CHECK(a.logic.fxEvents().perSite().at("OilSpillUpdate") == 2u);
}
