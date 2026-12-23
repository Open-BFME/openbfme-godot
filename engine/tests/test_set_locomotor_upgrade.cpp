// OpenBFME unit tests. GPL-3.0.
// AIUpdateInterface::setLocomotorUpgrade (RW 0x6624E5 / BFME2 0x662804), the AI call LocomotorSetUpgrade makes: it writes the flag and chooses the normal
// set again; it does not clear the current set first. The retail case SKIPs without the installs.

#include "doctest.h"

#include "HudTestUtil.h"
#include "MoveTestUtil.h"

#include "Common/Upgrade.h"
#include "GameLogic/Economy.h"
#include "GameLogic/EconomySettings.h"
#include "GameLogic/Module/LocomotorSetUpgrade.h"
#include "GameLogic/Object/RetailObjectWorld.h"

#include <string>

namespace
{
const char kNoUpgradedSet[] =
	"Upgrade Upgrade_TestLocoSet\n Type = OBJECT\nEnd\n"
	"Object TestLocoNoUpgradedSet\n KindOf = INFANTRY SELECTABLE\n"
	" Behavior = AIUpdateInterface AI\n End\n"
	" Behavior = LocomotorSetUpgrade Upgrade\n  TriggeredBy = Upgrade_TestLocoSet\n End\n"
	" LocomotorSet\n  Locomotor = WalkerLoco\n  Condition = SET_NORMAL\n  Speed = 55\n End\nEnd\n";

struct UpgradeWorld : movetest::MoveWorld
{
	const UpgradeTemplate *upgrade = nullptr;
	explicit UpgradeWorld(GameEdition edition)
	{
		logic->setEdition(edition);
		const std::string error = w.load(kNoUpgradedSet);
		REQUIRE_MESSAGE(error.empty(), error);
		buildMap();
		REQUIRE(TheUpgradeCenter);
		upgrade = TheUpgradeCenter->findUpgrade("Upgrade_TestLocoSet");
		REQUIRE(upgrade);
	}
};

LocomotorSetUpgrade &moduleOf(Object &o)
{
	auto *m = dynamic_cast<LocomotorSetUpgrade *>(o.findModule("LocomotorSetUpgrade"));
	REQUIRE(m);
	return *m;
}
} // namespace

TEST_CASE("set locomotor upgrade: an object without a SET_NORMAL_UPGRADED set keeps its normal set current (RW 0x6624E5 writes only the flag)")
{
	for (GameEdition edition : { GameEdition::RotWK201, GameEdition::BFME2_106 })
	{
		CAPTURE(gameEditionName(edition));
		UpgradeWorld w(edition);
		Object *o = w.spawn("TestLocoNoUpgradedSet", 300, 300);
		AIUpdateInterface *ai = o->getAIUpdateInterface();
		REQUIRE(ai);
		const Locomotor *before = ai->curLocomotor();
		REQUIRE(before);
		o->giveUpgrade(w.upgrade);
		CHECK(moduleOf(*o).isAlreadyUpgraded());
		CHECK(ai->curLocomotorSet() == LOCOMOTORSET_NORMAL);
		CHECK(ai->curLocomotor() == before);
		o->removeUpgrade(w.upgrade);
		CHECK(ai->curLocomotorSet() == LOCOMOTORSET_NORMAL);
		CHECK(ai->curLocomotor() == before); // RW 0x6680C6: the set is current already, so its locomotors are not made again
	}
}

// createaheropowers.inc ModuleTag_CreateAHeroClimbWallsUpgrade and createahero.ini's two LocomotorSets
TEST_CASE("set locomotor upgrade retail: Upgrade_CreateAHeroClimbWalls gives the Create-A-Hero its wall scaling locomotor")
{
	if (!hudtest::haveWorld("set locomotor upgrade retail"))
	{
		return;
	}
	hudtest::SharedWorld &s = hudtest::shared();
	const auto context = s.world->enterContext();
	TeamFactory teams;
	PlayerList players(s.world->nameKeys(), s.world->playerTemplates(), teams);
	SkirmishSetup setup;
	setup.players.push_back({ "A", "FactionMen", true, 0, 0, 1 });
	REQUIRE(players.setupSkirmish(setup).empty());
	GameLogic logic(s.world->things(), s.world->modules(), players, RandomAlgorithm::ZH_CarryChain);
	std::string err;
	REQUIRE_MESSAGE(GameLogicSettingsLoader::load(*s.mount->fs, logic.settings(), &err), err);
	REQUIRE_MESSAGE(EconomySettings::load(*s.mount->fs, logic.economy().settings(), &err), err);
	logic.setUpgradeTypes(&s.world->upgradeTypes());
	logic.random().seedRandom(7);
	logic.economy().initAllCommandPoints();
	AIWorldConfig cfg;
	REQUIRE_MESSAGE(AIWorldConfigLoader::load(*s.mount->fs, cfg, &err), err);
	pathtest::SyntheticTerrain terrain(60, 60);
	AIWorld ai(logic, cfg, s.world->iniMacros());
	ai.attach();
	ai.newMap(terrain);

	const ThingTemplate *t = s.world->things().findTemplate("CreateAHero");
	REQUIRE(t);
	Object *hero = logic.newObject(t, players.findPlayerWithName("A")->getDefaultTeam(), ObjectStatusMaskType{});
	REQUIRE(hero);
	const Coord3D at{ 300.0f, 300.0f, 0.0f };
	hero->setPosition(&at);
	AIUpdateInterface *heroAI = hero->getAIUpdateInterface();
	REQUIRE(heroAI);
	REQUIRE(heroAI->curLocomotor());
	CHECK(heroAI->curLocomotor()->getTemplate().m_name == "HeroHumanLocomotor");
	CHECK_FALSE(heroAI->curLocomotor()->getTemplate().m_scalesWalls);

	const UpgradeTemplate *climb = s.world->upgrades().findUpgrade("Upgrade_CreateAHeroClimbWalls");
	REQUIRE(climb);
	hero->giveUpgrade(climb);
	CHECK(heroAI->curLocomotorSet() == LOCOMOTORSET_NORMAL_UPGRADED);
	REQUIRE(heroAI->curLocomotor());
	CHECK(heroAI->curLocomotor()->getTemplate().m_name == "HeroHumanScalingLocomotor");
	CHECK(heroAI->curLocomotor()->getTemplate().m_scalesWalls);
	logic.reset(); // the objects leave the pathfinder before the AI world goes
}
