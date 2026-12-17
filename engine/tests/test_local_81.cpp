// OpenBFME unit tests (fork issue 705): retail 2.01 script actions and conditions, exercised by synthetic data (no retail files).
// GPL-3.0.

#include "doctest.h"

#include "PathfindTestUtil.h"
#include "ProdTestUtil.h"
#include "GameLogic/AI/AIWorld.h"
#include "ScriptTestUtil.h"

#include "Common/BuildAssistant.h"
#include "Common/Player.h"
#include "Common/SpecialPower.h"
#include "Common/Team.h"
#include "GameLogic/ActionManager.h"
#include "GameLogic/ObjectCreationList.h"
#include "GameLogic/ScriptEngine/ScriptActions.h"
#include "Common/Thing/ThingFactory.h"
#include "GameClient/ControlBarCommands.h"
#include "GameClient/MapChunks.h"
#include "GameLogic/BitFlags.h"
#include "GameLogic/BuildAssistantSell.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/SpecialPowerModules.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/ObjectTypes.h"
#include "GameLogic/ScriptEngine/ScriptActions.h"
#include "GameLogic/ScriptEngine/ScriptConditions.h"

#include <cmath>
#include <vector>

using namespace prodtest;
using namespace scripttest;

namespace
{

const char kLocal81Ini[] =
	"SpecialPower SpecialAbilityL81Pos\n"
	"  Enum = SPECIAL_GENERAL_TARGETLESS\n"
	"  ReloadTime = 1000\n"
	"End\n"
	"SpecialPower SpecialAbilityL81Obj\n"
	"  Enum = SPECIAL_HERO_MODE\n"
	"  ReloadTime = 1000\n"
	"End\n"
	"CommandButton Command_L81Sell\n"
	"  Command = SELL\n"
	"End\n"
	"CommandButton Command_L81PosPower\n"
	"  Command = SPECIAL_POWER\n"
	"  SpecialPower = SpecialAbilityL81Pos\n"
	"  Options = NEED_TARGET_POS\n"
	"End\n"
	"CommandButton Command_L81ObjPower\n"
	"  Command = SPECIAL_POWER\n"
	"  SpecialPower = SpecialAbilityL81Obj\n"
	"  Options = NEED_TARGET_ENEMY_OBJECT\n"
	"End\n"
	"CommandSet L81SellSet\n"
	"  1 = Command_L81Sell\n"
	"End\n"
	"CommandButton Command_L81Fire\n"
	"  Command = FIRE_WEAPON\n"
	"End\n"
	"CommandButton Command_L81Upgrade\n"
	"  Command = OBJECT_UPGRADE\n"
	"  Upgrade = Upgrade_Barracks2\n"
	"End\n"
	"Object L81Upgradable\n"
	"  KindOf = INFANTRY SELECTABLE\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"  Behavior = CommandSetUpgrade ModuleTag_CSU\n"
	"    TriggeredBy = Upgrade_Barracks2\n"
	"    CommandSet = L81HeroSet\n"
	"  End\n"
	"End\n"
"CommandSet L81HeroSet\n"
	"  1 = Command_L81PosPower\n"
	"  2 = Command_L81ObjPower\n"
	"End\n"
	"Object L81Fortress\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE\n"
	"  BuildCost = 1000\n"
	"  CommandSet = L81SellSet\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 500\n"
	"  End\n"
	"End\n"
	"Object L81Factory\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE\n"
	"  BuildCost = 500\n"
	"  CommandSet = L81SellSet\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 300\n"
	"  End\n"
	"End\n"
	"Object L81OtherFactory\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE\n"
	"  BuildCost = 500\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 300\n"
	"  End\n"
	"End\n"
	"Object L81Hero\n"
	"  KindOf = HERO INFANTRY SELECTABLE\n"
	"  CommandSet = L81HeroSet\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 200\n"
	"  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"  End\n"
	"  Behavior = SpecialPowerModule ModuleTag_SPPos\n"
	"    SpecialPowerTemplate = SpecialAbilityL81Pos\n"
	"    StartsPaused = No\n"
	"  End\n"
	"  Behavior = SpecialPowerModule ModuleTag_SPObj\n"
	"    SpecialPowerTemplate = SpecialAbilityL81Obj\n"
	"    StartsPaused = No\n"
	"  End\n"
	"End\n"
	"Object L81Transport\n"
	"  KindOf = STRUCTURE GARRISON SELECTABLE IMMOBILE\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 400\n"
	"  End\n"
	"  Behavior = GarrisonContain ModuleTag_Contain\n"
	"    ContainMax = 5\n"
	"  End\n"
	"End\n"
	"Object L81Shrub\n"
	"  KindOf = SHRUBBERY IMMOBILE\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 50\n"
	"  End\n"
	"End\n";

struct Local81Host : ScriptEngineHost
{
	ProdWorld &w;
	explicit Local81Host(ProdWorld &world) : w(world) {}
	Object *createObject(const ThingTemplate &tmpl, Team &team, const Coord3D &pos, float angle) override
	{
		Object *o = w.logic->newObject(&tmpl, &team, ObjectStatusMaskType{});
		if (o)
		{
			o->setPosition(&pos);
			o->setOrientation(angle);
			w.logic->partition().registerObject(*o);
		}
		return o;
	}
};

struct Local81Fx : ProdWorld
{
	SpecialPowerStore powers;
	SpecialPowerStore *savedPowers = nullptr;
	AIWorldConfig aiCfg;
	pathtest::SyntheticTerrain terrain{ 100, 100 };
	std::unique_ptr<AIWorld> ai;
	std::vector<ScriptList> lists = std::vector<ScriptList>(3);
	Local81Host host{ *this };
	Player *p0 = nullptr;
	Player *p1 = nullptr;

	Local81Fx()
	{
		aiCfg.pathfind = pathtest::testConfig();
		ai = std::make_unique<AIWorld>(*logic, aiCfg, w.fx.env.macros);
		ai->attach();
		ai->newMap(terrain);
		savedPowers = TheSpecialPowerStore;
		TheSpecialPowerStore = &powers;
		w.fx.env.blocks.registerBlock("SpecialPower", [](INI *ini) { SpecialPowerStore::parseSpecialPowerDefinitionGlobal(ini); });
		p0 = players.findPlayerWithName("Alice");
		p1 = players.findPlayerWithName("Bob");
		REQUIRE(p0 != nullptr);
		REQUIRE(p1 != nullptr);
		load(kLocal81Ini);
		logic->settings().buildRulesLoaded = true;
		logic->settings().bodyThresholdsLoaded = true;
		logic->settings().unitDamagedThreshold = 0.65f;
		logic->settings().unitReallyDamagedThreshold = 0.4f;
		logic->partition().setRegion(0.0f, 0.0f, 1000.0f, 1000.0f);
		logic->scriptEngine().setHost(&host);
	}
	~Local81Fx()
	{
		logic->reset();
		ai.reset();
		TheSpecialPowerStore = savedPowers;
	}

	Object *spawn(const char *tmpl, Team *team, float x, float y)
	{
		const ThingTemplate *tt = logic->things().findTemplate(tmpl);
		REQUIRE_MESSAGE(tt != nullptr, tmpl);
		Object *o = logic->newObject(tt, team, ObjectStatusMaskType{});
		REQUIRE(o != nullptr);
		Coord3D pos{ x, y, 0.0f };
		o->setPosition(&pos);
		logic->partition().registerObject(*o);
		return o;
	}

	void runOnce(std::unique_ptr<Script> s, int sideIdx = 1)
	{
		lists[(size_t)sideIdx].items.clear();
		lists[(size_t)sideIdx].items.push_back(item(std::move(s)));
		std::vector<ScriptEngine::SideScripts> sides(3);
		const char *names[] = { "", "Alice", "Bob" };
		for (size_t i = 0; i < 3; ++i)
		{
			sides[i].sideName = names[i];
			sides[i].lists.push_back(&lists[i]);
		}
		logic->scriptEngine().newGame(sides, nullptr, nullptr, false);
		logic->scriptEngine().update();
	}
	void execAction(ScriptActionRec a)
	{
		ScriptActions::execute(logic->scriptEngine(), a);
	}
};

int findNameInTable(const char *const *table, const char *name)
{
	for (int i = 0; table[i]; ++i)
	{
		if (std::strcmp(table[i], name) == 0)
		{
			return i;
		}
	}
	return -1;
}

int kindOfIndex(const char *name)
{
	return findNameInTable(TheKindOfNames, name);
}

} // namespace

TEST_CASE("LOCAL-81 CREATE_NAMED_ON_TEAM_AT_OBJECTTYPE creates named hero at nearest fortress (RW 0x7C5B3B)")
{
	Local81Fx fx;
	Team *teamA = fx.p0->getDefaultTeam();
	fx.spawn("L81Hero", teamA, 100.0f, 100.0f);
	fx.spawn("L81Fortress", teamA, 150.0f, 120.0f);
	fx.spawn("L81Fortress", teamA, 800.0f, 800.0f);

	fx.execAction(act("CREATE_NAMED_ON_TEAM_AT_OBJECTTYPE", {
		sp(14, "Ringheld"),
		sp(15, "L81Hero"),
		sp(3, "Alice/" + teamA->getName()),
		sp(15, "L81Fortress"),
	}));

	Object *hero = fx.logic->scriptEngine().getUnitNamed("Ringheld");
	REQUIRE(hero != nullptr);
	CHECK(hero->getTeam() == teamA);
	CHECK(hero->getPosition()->x == 150.0f);
	CHECK(hero->getPosition()->y == 120.0f);

	// RW 0x7C5B6E: calling again while Ringheld is alive must not create a second one
	int beforeCount = 0;
	for (Object *o = fx.logic->getFirstObject(); o; o = o->getNextObject())
	{
		++beforeCount;
	}
	fx.execAction(act("CREATE_NAMED_ON_TEAM_AT_OBJECTTYPE", {
		sp(14, "Ringheld"),
		sp(15, "L81Hero"),
		sp(3, "Alice/" + teamA->getName()),
		sp(15, "L81Fortress"),
	}));
	int afterCount = 0;
	for (Object *o = fx.logic->getFirstObject(); o; o = o->getNextObject())
	{
		++afterCount;
	}
	CHECK(afterCount == beforeCount);
}

TEST_CASE("LOCAL-81 TEAM_ENTER_NAMED orders team AI members to enter named target (RW 0x7BFA20)")
{
	Local81Fx fx;
	Team *teamA = fx.p0->getDefaultTeam();
	Object *unit = fx.spawn("L81Hero", teamA, 100.0f, 100.0f);
	Object *building = fx.spawn("L81Transport", teamA, 140.0f, 100.0f);
	building->setName("TargetBldg");

	REQUIRE(unit->getAIUpdateInterface() != nullptr);
	
	fx.execAction(act("TEAM_ENTER_NAMED", {
		sp(3, "Alice/" + teamA->getName()),
		sp(14, "TargetBldg"),
	}));

	// RW 0x7BFA20 -> RW 0x7724BE -> RW 0x66C5A4: AI received CMD_FROM_SCRIPT enter order targeting building
	CHECK(unit->getAIUpdateInterface()->lastCommandSource() == CMD_FROM_SCRIPT);
	CHECK(fx.logic->scriptEngine().stats().unportedActions.empty());
}

TEST_CASE("LOCAL-81 PLAYER_ENABLE_FACTORIES clears DISABLED_SCRIPT_DISABLED on matching template only (RW 0x7BBE76 / 0x6AC7C5)")
{
	Local81Fx fx;
	Object *f1 = fx.spawn("L81Factory", fx.p0->getDefaultTeam(), 100.0f, 100.0f);
	Object *f2 = fx.spawn("L81OtherFactory", fx.p0->getDefaultTeam(), 200.0f, 100.0f);
	Object *enemyF = fx.spawn("L81Factory", fx.p1->getDefaultTeam(), 300.0f, 100.0f);

	f1->setScriptStatus(1, true);
	f2->setScriptStatus(1, true);
	enemyF->setScriptStatus(1, true);
	REQUIRE(f1->isDisabledByType(DISABLED_SCRIPT_DISABLED));
	REQUIRE(f2->isDisabledByType(DISABLED_SCRIPT_DISABLED));
	REQUIRE(enemyF->isDisabledByType(DISABLED_SCRIPT_DISABLED));

	fx.execAction(act("PLAYER_ENABLE_FACTORIES", {
		sp(11, "Alice"),
		sp(15, "L81Factory"),
	}));

	CHECK_FALSE(f1->isDisabledByType(DISABLED_SCRIPT_DISABLED));
	CHECK(f2->isDisabledByType(DISABLED_SCRIPT_DISABLED));
	CHECK(enemyF->isDisabledByType(DISABLED_SCRIPT_DISABLED));
}

TEST_CASE("LOCAL-81 PLAYER_SELL_EVERYTHING queues player's sellable structures for sale (RW 0x7BBD3B / 0x6ABFF9)")
{
	Local81Fx fx;
	Object *fort = fx.spawn("L81Fortress", fx.p0->getDefaultTeam(), 100.0f, 100.0f);
	Object *enemyFort = fx.spawn("L81Fortress", fx.p1->getDefaultTeam(), 300.0f, 100.0f);

	REQUIRE_FALSE(fort->testStatus((unsigned)findNameInTable(TheObjectStatusNames, "SOLD")));
	REQUIRE_FALSE(enemyFort->testStatus((unsigned)findNameInTable(TheObjectStatusNames, "SOLD")));

	fx.execAction(act("PLAYER_SELL_EVERYTHING", {
		sp(11, "Alice"),
	}));

	CHECK(fort->testStatus((unsigned)findNameInTable(TheObjectStatusNames, "SOLD")));
	CHECK_FALSE(enemyFort->testStatus((unsigned)findNameInTable(TheObjectStatusNames, "SOLD")));
}

TEST_CASE("LOCAL-81 TEAM_SET_PLAYERS_NEAREST_UNIT_OF_TYPE_TO_REFERENCE picks nearest owned unit to team centre (RW 0x7C50BB)")
{
	Local81Fx fx;
	Team *teamA = fx.p0->getDefaultTeam();
	fx.spawn("L81Hero", teamA, 100.0f, 100.0f);
	Object *nearFort = fx.spawn("L81Fortress", teamA, 180.0f, 100.0f);
	fx.spawn("L81Fortress", teamA, 700.0f, 100.0f);
	fx.spawn("L81Fortress", fx.p1->getDefaultTeam(), 110.0f, 100.0f); // closer, but enemy

	fx.execAction(act("TEAM_SET_PLAYERS_NEAREST_UNIT_OF_TYPE_TO_REFERENCE", {
		sp(61, "L81Fortress"),
		sp(3, "Alice/" + teamA->getName()),
		sp(54, "InnAI"),
	}));

	Object *ref = fx.logic->scriptEngine().getUnitNamed("InnAI");
	CHECK(ref == nearFort);
}

TEST_CASE("LOCAL-81 NAMED_USE_COMMANDBUTTON_ON_NEAREST_KINDOF fires ready command button at nearest enemy KindOf (RW 0x7BE6EE)")
{
	Local81Fx fx;
	Object *hero = fx.spawn("L81Hero", fx.p0->getDefaultTeam(), 100.0f, 100.0f);
	hero->setName("RingHolder");
	fx.spawn("L81Shrub", fx.p0->getDefaultTeam(), 110.0f, 100.0f); // ally, must be skipped (RW 0xC1676C mask 4 = ENEMIES)
	fx.spawn("L81Shrub", fx.p1->getDefaultTeam(), 250.0f, 100.0f); // enemy

	const SpecialPowerTemplate *spPos = TheSpecialPowerStore->findSpecialPowerTemplate("SpecialAbilityL81Pos");
	REQUIRE(spPos != nullptr);
	SpecialPowerModuleInterface *mod = SpecialPowerModules::findModule(*hero, spPos);
	REQUIRE(mod != nullptr);
	REQUIRE(mod->isReady());

	const int shrubBit = kindOfIndex("SHRUBBERY");
	REQUIRE(shrubBit != -1);

	fx.execAction(act("NAMED_USE_COMMANDBUTTON_ON_NEAREST_KINDOF", {
		sp(14, "RingHolder"),
		sp(42, "Command_L81PosPower"),
		ip(27, shrubBit),
	}));

	// Firing the special power starts its reload cooldown (RW 0x7BE7FE -> Object::doCommandButtonAtPosition)
	CHECK_FALSE(mod->isReady());
}

TEST_CASE("LOCAL-81 SKIRMISH_SPECIAL_POWER_READY checks ready, non-disabled, built units of player (RW 0x7E9C33)")
{
	Local81Fx fx;
	Object *hero = fx.spawn("L81Hero", fx.p0->getDefaultTeam(), 100.0f, 100.0f);

	auto checkReady = [&]() -> bool {
		ScriptCondition c = cond("SKIRMISH_SPECIAL_POWER_READY", {
			sp(11, "Alice"),
			sp(31, "SpecialAbilityL81Pos"),
		});
		return ScriptConditions::evaluate(fx.logic->scriptEngine(), c);
	};

	// Ready by default (StartsPaused = No, ReloadTime = 1000)
	CHECK(checkReady());

	// Disabled object is skipped (RW 0x7E9D22 -> +0x1C8)
	hero->setDisabled(DISABLED_SCRIPT_DISABLED, (UnsignedInt)UPDATE_SLEEP_FOREVER);
	CHECK_FALSE(checkReady());
	hero->clearDisabled(DISABLED_SCRIPT_DISABLED);
	CHECK(checkReady());

	// Under construction object is skipped (RW 0x7E9D15 -> testStatus(2))
	hero->setStatus(OBJECT_STATUS_UNDER_CONSTRUCTION, true);
	CHECK_FALSE(checkReady());
	hero->setStatus(OBJECT_STATUS_UNDER_CONSTRUCTION, false);
	CHECK(checkReady());

	// Unknown power returns false
	ScriptCondition unknown = cond("SKIRMISH_SPECIAL_POWER_READY", {
		sp(11, "Alice"),
		sp(31, "SpecialAbilityDoesNotExist"),
	});
	CHECK_FALSE(ScriptConditions::evaluate(fx.logic->scriptEngine(), unknown));
}

TEST_CASE("LOCAL-81 REGION_CAMPS_SHOULD_UNPACK evaluates to false without unported warning (RW 0x7ED40B)")
{
	Local81Fx fx;
	ScriptCondition c = cond("REGION_CAMPS_SHOULD_UNPACK", {});
	CHECK_FALSE(ScriptConditions::evaluate(fx.logic->scriptEngine(), c));
	CHECK(fx.logic->scriptEngine().stats().unportedConditions.empty());
}

namespace
{

// NAMED_ / TEAM_ALL_USE_COMMANDBUTTON_ON_NEAREST_ENEMY_UNIT: an OCLSpecialPower makes a marker where it is cast, so the marker's position says which
// enemy the search picked
const char kNearEnemyIni[] =
	"SpecialPower SpecialAbilityNEOcl\n"
	"  Enum = SPECIAL_GENERAL_TARGETLESS\n"
	"  ReloadTime = 1000\n"
	"End\n"
	"CommandButton Command_NEOcl\n"
	"  Command = SPECIAL_POWER\n"
	"  SpecialPower = SpecialAbilityNEOcl\n"
	"  Options = NEED_TARGET_POS\n"
	"End\n"
	"CommandButton Command_NEFire\n"
	"  Command = FIRE_WEAPON\n"
	"  Upgrade = Upgrade_Barracks2\n"
	"End\n"
	"CommandSet NESet\n"
	"  1 = Command_NEOcl\n"
	"End\n"
	"CommandSet NEFireSet\n"
	"  1 = Command_NEFire\n"
	"End\n"
	"ObjectCreationList OCL_NEMarker\n"
	"  CreateObject\n"
	"    ObjectNames = NEMarker\n"
	"    Count = 1\n"
	"  End\n"
	"End\n"
	"Object NEMarker\n"
	"  KindOf = INERT\n"
	"End\n"
	"Object NEHero\n"
	"  KindOf = HERO INFANTRY SELECTABLE\n"
	"  CommandSet = NESet\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 200\n"
	"  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"  End\n"
	"  Behavior = OCLSpecialPower ModuleTag_OCL\n"
	"    SpecialPowerTemplate = SpecialAbilityNEOcl\n"
	"    OCL = OCL_NEMarker\n"
	"    CreateLocation = CREATE_AT_LOCATION\n"
	"    StartsPaused = No\n"
	"  End\n"
	"End\n"
	"Object NEPlainHero\n" // the module, no command set
	"  KindOf = HERO INFANTRY SELECTABLE\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 200\n"
	"  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"  End\n"
	"  Behavior = OCLSpecialPower ModuleTag_OCL\n"
	"    SpecialPowerTemplate = SpecialAbilityNEOcl\n"
	"    OCL = OCL_NEMarker\n"
	"    CreateLocation = CREATE_AT_LOCATION\n"
	"    StartsPaused = No\n"
	"  End\n"
	"End\n"
	"Object NESoldier\n"
	"  KindOf = INFANTRY SELECTABLE\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"  End\n"
	"End\n"
	"Object NEFireSoldier\n"
	"  KindOf = INFANTRY SELECTABLE\n"
	"  CommandSet = NEFireSet\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"  End\n"
	"End\n"
	"Object NEUnattackable\n"
	"  KindOf = INFANTRY UNATTACKABLE\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"End\n"
	"Object NEInert\n"
	"  KindOf = INFANTRY INERT\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"End\n"
	"Object NENotAuto\n"
	"  KindOf = INFANTRY NOT_AUTOACQUIRABLE\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"End\n";

struct NearEnemyFx : Local81Fx
{
	ObjectCreationListStore oclStore{ w.keys };
	ObjectCreationListStore *savedOcl = nullptr;
	NearEnemyFx()
	{
		savedOcl = TheObjectCreationListStore;
		TheObjectCreationListStore = &oclStore;
		w.fx.env.blocks.registerBlock("ObjectCreationList", [](INI *ini) { ObjectCreationListStore::parseObjectCreationListDefinitionGlobal(ini); });
		load(kNearEnemyIni);
	}
	~NearEnemyFx() { TheObjectCreationListStore = savedOcl; }

	SpecialPowerModuleInterface *power(Object &o)
	{
		return SpecialPowerModules::findModule(o, TheSpecialPowerStore->findSpecialPowerTemplate("SpecialAbilityNEOcl"));
	}
	// the marker of the object's last cast, null when it didn't cast
	const Object *marker(Object &o)
	{
		const OCLSpecialPower *ocl = dynamic_cast<const OCLSpecialPower *>(power(o));
		REQUIRE(ocl != nullptr);
		return ocl->created().empty() ? nullptr : logic->findObjectByID(ocl->created().front());
	}
	unsigned long long s1190() const
	{
		unsigned long long n = 0;
		for (const auto &kv : logic->scriptEngine().stats().notes)
		{
			n += kv.first.rfind("[S-1190]", 0) == 0 ? kv.second : 0;
		}
		return n;
	}
};

} // namespace

TEST_CASE("LOCAL-81 NAMED_USE_COMMANDBUTTON_ON_NEAREST_ENEMY_UNIT (RW 0x7BE38E): the closest enemy of the unit's player that is none of INERT, "
		  "UNATTACKABLE and NOT_AUTOACQUIRABLE; a NEED_TARGET_POS button is cast at its position")
{
	NearEnemyFx fx;
	Object *hero = fx.spawn("NEHero", fx.p0->getDefaultTeam(), 100.0f, 100.0f);
	hero->setName("Caster");
	fx.spawn("NESoldier", fx.p0->getDefaultTeam(), 110.0f, 100.0f); // an ally, closest
	fx.spawn("NEUnattackable", fx.p1->getDefaultTeam(), 120.0f, 100.0f);
	fx.spawn("NEInert", fx.p1->getDefaultTeam(), 130.0f, 100.0f);
	fx.spawn("NENotAuto", fx.p1->getDefaultTeam(), 140.0f, 100.0f);
	Object *far = fx.spawn("NESoldier", fx.p1->getDefaultTeam(), 500.0f, 100.0f);
	fx.spawn("NESoldier", fx.p1->getDefaultTeam(), 100.0f, 400.0f); // farther than 300 in 2D
	Object *enemy = fx.spawn("NESoldier", fx.p1->getDefaultTeam(), 100.0f, 350.0f);
	(void)far;
	REQUIRE(fx.power(*hero)->isReady());

	fx.execAction(act("NAMED_USE_COMMANDBUTTON_ON_NEAREST_ENEMY_UNIT", { sp(14, "Caster"), sp(42, "Command_NEOcl") }));
	const Object *m = fx.marker(*hero);
	REQUIRE(m != nullptr);
	CHECK(m->getPosition()->x == enemy->getPosition()->x);
	CHECK(m->getPosition()->y == enemy->getPosition()->y);
	CHECK_FALSE(fx.power(*hero)->isReady());
	CHECK(fx.s1190() == 0);
	CHECK(fx.logic->scriptEngine().stats().unportedActions.empty());
}

TEST_CASE("LOCAL-81 NAMED_USE_COMMANDBUTTON_ON_NEAREST_ENEMY_UNIT gates: an unknown unit or button, a button outside the unit's command set "
		  "(canUseCommandButton RW 0x692A75), a power not ready (RW 0x75CC3E), only excluded enemies: nothing is cast")
{
	NearEnemyFx fx;
	Object *hero = fx.spawn("NEHero", fx.p0->getDefaultTeam(), 100.0f, 100.0f);
	hero->setName("Caster");
	Object *plain = fx.spawn("NEPlainHero", fx.p0->getDefaultTeam(), 150.0f, 100.0f);
	plain->setName("NoSet");
	fx.spawn("NEUnattackable", fx.p1->getDefaultTeam(), 300.0f, 100.0f);
	auto run = [&](const char *unit, const char *button) {
		fx.execAction(act("NAMED_USE_COMMANDBUTTON_ON_NEAREST_ENEMY_UNIT", { sp(14, unit), sp(42, button) }));
	};
	// only an UNATTACKABLE enemy: no target, the power stays ready
	run("Caster", "Command_NEOcl");
	CHECK(fx.power(*hero)->isReady());
	CHECK(fx.marker(*hero) == nullptr);
	fx.spawn("NESoldier", fx.p1->getDefaultTeam(), 400.0f, 100.0f);
	run("Nobody", "Command_NEOcl");
	run("Caster", "Command_NoSuchButton");
	run("NoSet", "Command_NEOcl"); // the module but not the button's command set
	CHECK(fx.power(*hero)->isReady());
	CHECK(fx.power(*plain)->isReady());
	CHECK(fx.marker(*plain) == nullptr);
	fx.power(*hero)->setReadyFrame(1000000u); // not ready
	run("Caster", "Command_NEOcl");
	CHECK(fx.marker(*hero) == nullptr);
	CHECK(fx.logic->scriptEngine().stats().unportedActions.empty());
}

TEST_CASE("LOCAL-81 TEAM_ALL_USE_COMMANDBUTTON_ON_NEAREST_ENEMY_UNIT (RW 0x7C1B6B): the source is the first group member with the power's module, only "
		  "its readiness counts; the enemy closest to the group's centre; every member casts at it")
{
	NearEnemyFx fx;
	Team *team = fx.p0->getDefaultTeam();
	const std::string teamName = "Alice/" + team->getName();
	Object *h1 = fx.spawn("NEHero", team, 100.0f, 100.0f);
	Object *h2 = fx.spawn("NEPlainHero", team, 300.0f, 100.0f); // no command set: the team form doesn't test it
	fx.spawn("NESoldier", team, 200.0f, 100.0f);              // no module
	Object *nearSource = fx.spawn("NESoldier", fx.p1->getDefaultTeam(), 300.0f, 160.0f);
	Object *nearCenter = fx.spawn("NESoldier", fx.p1->getDefaultTeam(), 200.0f, 150.0f);
	(void)nearSource;
	// the group is newest first (RW 0x7A3D3D from Team + 0x38): the soldier, h2, h1; the first with the module is h2
	Object *source = h2;
	Object *other = h1;
	auto run = [&]() { fx.execAction(act("TEAM_ALL_USE_COMMANDBUTTON_ON_NEAREST_ENEMY_UNIT", { sp(3, teamName), sp(42, "Command_NEOcl") })); };

	// the source not ready: nobody casts, even the other hero whose power is ready
	fx.power(*source)->setReadyFrame(1000000u);
	run();
	CHECK(fx.marker(*other) == nullptr);
	CHECK(fx.power(*other)->isReady());

	// the source ready: both heroes cast at the enemy closest to the centre (200, 100), not the one closest to either hero
	fx.power(*source)->setReadyFrame(0u);
	REQUIRE(fx.power(*source)->isReady());
	run();
	for (Object *h : { h1, h2 })
	{
		const Object *m = fx.marker(*h);
		REQUIRE(m != nullptr);
		CHECK(m->getPosition()->x == nearCenter->getPosition()->x);
		CHECK(m->getPosition()->y == nearCenter->getPosition()->y);
	}
	CHECK(fx.s1190() == 0); // the soldier without the module does nothing (RW 0x697A8A: no module), which is no unported case
	CHECK(fx.logic->scriptEngine().stats().unportedActions.empty());
}

TEST_CASE("LOCAL-81 TEAM_ALL_USE_COMMANDBUTTON_ON_NEAREST_ENEMY_UNIT: a button without a power takes the first member whose command set has a button of "
		  "the same command (RW 0x76FE16); the enemies are the team player's; an unknown team or button does nothing")
{
	NearEnemyFx fx;
	Team *team = fx.p0->getDefaultTeam();
	const std::string teamName = "Alice/" + team->getName();
	const UpgradeTemplate *up = Player::resolveUpgrade("Upgrade_Barracks2", false);
	REQUIRE(up != nullptr);
	// FIRE_WEAPON's readiness: its upgrade, then the unported deadline (S-1871, counted): the count says whether the source had the upgrade
	Object *noSet = fx.spawn("NESoldier", team, 100.0f, 100.0f);
	Object *withSet = fx.spawn("NEFireSoldier", team, 140.0f, 100.0f);
	noSet->giveUpgrade(up); // the first member without a FIRE_WEAPON button has the upgrade
	auto run = [&](const std::string &t, const char *b) { fx.execAction(act("TEAM_ALL_USE_COMMANDBUTTON_ON_NEAREST_ENEMY_UNIT", { sp(3, t), sp(42, b) })); };
	const unsigned long long fire0 = ActionManager::stats().fireWeaponButtons;
	run(teamName, "Command_NEFire");
	CHECK(ActionManager::stats().fireWeaponButtons == fire0); // the source is the member with the set, which lacks the upgrade
	withSet->giveUpgrade(up);
	run(teamName, "Command_NEFire");
	CHECK(ActionManager::stats().fireWeaponButtons == fire0 + 1);
	run("Alice/NoSuchTeam", "Command_NEFire");
	run(teamName, "Command_NoSuchButton");
	CHECK(ActionManager::stats().fireWeaponButtons == fire0 + 1);

	// the relationship is the team's player's: Bob's team casting with Alice's units around picks Alice's
	Object *bobHero = fx.spawn("NEHero", fx.p1->getDefaultTeam(), 600.0f, 600.0f);
	Object *alice = fx.spawn("NESoldier", team, 600.0f, 700.0f);
	run("Bob/" + fx.p1->getDefaultTeam()->getName(), "Command_NEOcl");
	const Object *m = fx.marker(*bobHero);
	REQUIRE(m != nullptr);
	CHECK(m->getPosition()->y == alice->getPosition()->y);
	CHECK(fx.logic->scriptEngine().stats().unportedActions.empty());
}

TEST_CASE("LOCAL-81 TEAM_ALL_USE_COMMANDBUTTON_ON_NEAREST_ENEMY_UNIT: the group is newest first (RW 0x66362D / 0x6632C9, RW 0x770917 -> 0x5FFFBF), so the "
		  "newer of two casters is the source: it alone being ready lets both cast, the older alone being ready casts nothing")
{
	NearEnemyFx fx;
	Team *team = fx.p0->getDefaultTeam();
	const std::string teamName = "Alice/" + team->getName();
	Object *older = fx.spawn("NEHero", team, 100.0f, 100.0f);
	Object *newer = fx.spawn("NEHero", team, 140.0f, 100.0f);
	Object *enemy = fx.spawn("NESoldier", fx.p1->getDefaultTeam(), 120.0f, 300.0f);
	auto run = [&]() { fx.execAction(act("TEAM_ALL_USE_COMMANDBUTTON_ON_NEAREST_ENEMY_UNIT", { sp(3, teamName), sp(42, "Command_NEOcl") })); };

	// only the older one ready: the source (the newer) isn't, nobody casts
	fx.power(*newer)->setReadyFrame(1000000u);
	REQUIRE(fx.power(*older)->isReady());
	run();
	CHECK(fx.marker(*older) == nullptr);
	CHECK(fx.marker(*newer) == nullptr);
	CHECK(fx.power(*older)->isReady());

	// only the newer one ready: the source is ready, the team casts at the enemy (the older too: no per-member test, RW 0x76FA2A)
	fx.power(*newer)->setReadyFrame(0u);
	fx.power(*older)->setReadyFrame(1000000u);
	REQUIRE(fx.power(*newer)->isReady());
	REQUIRE_FALSE(fx.power(*older)->isReady());
	run();
	const Object *m = fx.marker(*newer);
	REQUIRE(m != nullptr);
	CHECK(m->getPosition()->x == enemy->getPosition()->x);
	CHECK(m->getPosition()->y == enemy->getPosition()->y);
	CHECK_FALSE(fx.power(*newer)->isReady());
	CHECK(fx.logic->scriptEngine().stats().unportedActions.empty());
}

TEST_CASE("LOCAL-81 *_USE_COMMANDBUTTON_ON_NEAREST_ENEMY_UNIT: the enemy filter's player layers (RW 0x6610E2 -> RW 0x6A8695(index, 4 | 1, false)) skip "
		  "an enemy whose player's default team is not an enemy, though its own team is; a team with overrides (layer -1) is always walked")
{
	NearEnemyFx fx;
	// Alice sees Bob's default team as NEUTRAL, yet two of his other teams as ENEMIES (Alice's team overrides, RW 0x6ADBEB)
	TeamPrototype *raidProto = fx.teams.initTeam("teamNERaid", fx.p1, false);
	TeamPrototype *flaggedProto = fx.teams.initTeam("teamNEFlagged", fx.p1, false);
	REQUIRE(raidProto != nullptr);
	REQUIRE(flaggedProto != nullptr);
	Team *raid = fx.teams.createTeam(raidProto, true);
	Team *flagged = fx.teams.createTeam(flaggedProto, true);
	REQUIRE(raid != nullptr);
	REQUIRE(flagged != nullptr);
	fx.p0->setPlayerRelationship(fx.p1, NEUTRAL);
	fx.p0->setTeamRelationship(raid, ENEMIES);
	fx.p0->setTeamRelationship(flagged, ENEMIES);
	flagged->setPlayerRelationship(fx.p0, NEUTRAL); // an override of its own: its objects sit on layer -1 (RW 0x68EE53)
	REQUIRE(fx.p0->getRelationship(fx.p1->getDefaultTeam()) == NEUTRAL);

	Object *hero = fx.spawn("NEHero", fx.p0->getDefaultTeam(), 100.0f, 100.0f);
	hero->setName("Caster");
	Object *nearRaid = fx.spawn("NESoldier", raid, 100.0f, 150.0f);      // an enemy by its team, on Bob's layer: skipped
	Object *farFlagged = fx.spawn("NESoldier", flagged, 100.0f, 400.0f); // an enemy on layer -1: the one found
	REQUIRE(fx.logic->partition().layerOf(*nearRaid) == fx.p1->getPlayerIndex());
	REQUIRE(fx.logic->partition().layerOf(*farFlagged) == -1);
	fx.execAction(act("NAMED_USE_COMMANDBUTTON_ON_NEAREST_ENEMY_UNIT", { sp(14, "Caster"), sp(42, "Command_NEOcl") }));
	const Object *m = fx.marker(*hero);
	REQUIRE(m != nullptr);
	CHECK(m->getPosition()->x == farFlagged->getPosition()->x);
	CHECK(m->getPosition()->y == farFlagged->getPosition()->y);

	// the team form: the same filter, from the team's player
	TeamPrototype *castersProto = fx.teams.initTeam("teamNECasters", fx.p0, false);
	REQUIRE(castersProto != nullptr);
	Team *casters = fx.teams.createTeam(castersProto, true);
	REQUIRE(casters != nullptr);
	Object *teamHero = fx.spawn("NEHero", casters, 100.0f, 110.0f);
	fx.execAction(act("TEAM_ALL_USE_COMMANDBUTTON_ON_NEAREST_ENEMY_UNIT", { sp(3, "Alice/" + casters->getName()), sp(42, "Command_NEOcl") }));
	const Object *tm = fx.marker(*teamHero);
	REQUIRE(tm != nullptr);
	CHECK(tm->getPosition()->x == farFlagged->getPosition()->x);
	CHECK(tm->getPosition()->y == farFlagged->getPosition()->y);
	CHECK(fx.logic->scriptEngine().stats().unportedActions.empty());
}

TEST_CASE("LOCAL-81 SKIRMISH_COMMAND_BUTTON_READY_ALL / _PARTIAL (RW 0x7E7FB8): the team's members the button applies to, tested with CommandButton::isReady "
		  "(RW 0x75CC3E); ALL needs every one ready (and is true with none), PARTIAL one; the player parameter is not read; an unknown team or button is false")
{
	Local81Fx fx;
	Team *team = fx.p0->getDefaultTeam();
	const std::string teamName = "Alice/" + team->getName();
	Object *h1 = fx.spawn("L81Hero", team, 100.0f, 100.0f);
	Object *h2 = fx.spawn("L81Hero", team, 140.0f, 100.0f);
	fx.spawn("L81Fortress", team, 300.0f, 300.0f); // no power: the power button doesn't apply to it (RW 0x68DF46)
	const SpecialPowerTemplate *pos = TheSpecialPowerStore->findSpecialPowerTemplate("SpecialAbilityL81Pos");
	REQUIRE(pos != nullptr);
	SpecialPowerModuleInterface *m1 = SpecialPowerModules::findModule(*h1, pos);
	SpecialPowerModuleInterface *m2 = SpecialPowerModules::findModule(*h2, pos);
	REQUIRE(m1 != nullptr);
	REQUIRE(m2 != nullptr);

	auto ready = [&](const char *which, const char *player, const std::string &teamParam, const char *button) -> bool {
		ScriptCondition c = cond(which, { sp(11, player), sp(3, teamParam), sp(42, button) });
		return ScriptConditions::evaluate(fx.logic->scriptEngine(), c);
	};
	const char *ALL = "SKIRMISH_COMMAND_BUTTON_READY_ALL", *PARTIAL = "SKIRMISH_COMMAND_BUTTON_READY_PARTIAL";

	// both heroes' power ready (StartsPaused = No); the player parameter names another player and changes nothing
	CHECK(ready(ALL, "Alice", teamName, "Command_L81PosPower"));
	CHECK(ready(PARTIAL, "Bob", teamName, "Command_L81PosPower"));
	m1->setReadyFrame(1000000u); // h1 not ready (a ready frame far ahead)
	CHECK_FALSE(ready(ALL, "Alice", teamName, "Command_L81PosPower"));
	CHECK(ready(PARTIAL, "Alice", teamName, "Command_L81PosPower"));
	m2->setReadyFrame(1000000u); // neither ready
	CHECK_FALSE(ready(ALL, "Alice", teamName, "Command_L81PosPower"));
	CHECK_FALSE(ready(PARTIAL, "Alice", teamName, "Command_L81PosPower"));

	// a button that applies to no member: ALL true, PARTIAL false (the walk's end returns the flag)
	CHECK(ready(ALL, "Alice", teamName, "Command_L81Sell"));
	CHECK_FALSE(ready(PARTIAL, "Alice", teamName, "Command_L81Sell"));
	// an unknown team or button: false for both
	const auto &notes = fx.logic->scriptEngine().stats().notes;
	const std::string missing = "***WARNING: Command button 'Command_NoSuchButton' not found***";
	for (const char *which : { ALL, PARTIAL })
	{
		CHECK_FALSE(ready(which, "Alice", "Alice/NoSuchTeam", "Command_L81PosPower"));
		CHECK_FALSE(ready(which, "Alice", "Alice/NoSuchTeam", "Command_NoSuchButton"));
	}
	CHECK(notes.count(missing) == 0);
	CHECK_FALSE(ready(ALL, "Alice", teamName, "Command_NoSuchButton"));
	CHECK_FALSE(ready(PARTIAL, "Alice", teamName, "Command_NoSuchButton"));
	REQUIRE(notes.count(missing) == 1);
	CHECK(notes.at(missing) == 2);

	// FIRE_WEAPON applies to every member; its readiness (Object + 0x478) isn't ported: not ready, counted (S-1871)
	const unsigned long long fireBefore = ActionManager::stats().fireWeaponButtons;
	CHECK_FALSE(ready(ALL, "Alice", teamName, "Command_L81Fire"));
	CHECK_FALSE(ready(PARTIAL, "Alice", teamName, "Command_L81Fire"));
	CHECK(ActionManager::stats().fireWeaponButtons == fireBefore + 1 + 3); // ALL stops at the first member, PARTIAL tests all three

	// an upgrade button: ready while the member would take the upgrade and lacks it (RW 0x694914 / 0x691421)
	Team *bobTeam = fx.p1->getDefaultTeam();
	const std::string bobTeamName = "Bob/" + bobTeam->getName();
	Object *u = fx.spawn("L81Upgradable", bobTeam, 500.0f, 500.0f);
	const UpgradeTemplate *up = Player::resolveUpgrade("Upgrade_Barracks2", false);
	REQUIRE(up != nullptr);
	REQUIRE(u->affectedByUpgrade(up));
	CHECK(ready(ALL, "Bob", bobTeamName, "Command_L81Upgrade"));
	CHECK(ready(PARTIAL, "Bob", bobTeamName, "Command_L81Upgrade"));
	u->giveUpgrade(up);
	CHECK_FALSE(ready(ALL, "Bob", bobTeamName, "Command_L81Upgrade"));
	CHECK_FALSE(ready(PARTIAL, "Bob", bobTeamName, "Command_L81Upgrade"));
	CHECK(fx.logic->scriptEngine().stats().unportedConditions.empty());
}
