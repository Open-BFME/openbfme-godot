// OpenBFME unit tests. GPL-3.0.
// The bridge, cave, mineshaft and two contain modules: BridgeBehavior, BridgeTowerBehavior, BridgeScaffoldBehavior, CaveContain, HealContain,
// RiderChangeContain, MineshaftPortalBehaviour. Every value is computed by hand from the originals' rules, which are the same in RotWK 2.01 and BFME2 1.06
// (the addresses are in the modules' headers); the live cases run as both editions. The retail case SKIPs without the installs.

#include "doctest.h"

#include "CombatTestUtil.h"
#include "HudTestUtil.h"
#include "RetailTestMount.h"
#include "ScriptTestUtil.h"

#include "Common/GameState.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameClient/FXList.h"
#include "GameClient/LiveGame.h"
#include "GameClient/MapObjectDrawables.h"
#include "GameClient/TerrainRoads.h"
#include "GameLogic/AI/AIGarrisonStates.h"
#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/Map/LogicBridge.h"
#include "GameLogic/MapObjectLoop.h"
#include "GameLogic/Module/BridgeBehavior.h"
#include "GameLogic/Module/BridgeScaffoldBehavior.h"
#include "GameLogic/Module/BridgeTowerBehavior.h"
#include "GameLogic/Module/MineshaftPortalBehaviour.h"
#include "GameLogic/Module/MineshaftPortalNetworkManager.h"
#include "GameLogic/Object/Contain/CaveContain.h"
#include "GameLogic/Object/Contain/HealContain.h"
#include "GameLogic/Object/Contain/RiderChangeContain.h"
#include "GameLogic/Object/Contain/TunnelContainRuntime.h"
#include "GameLogic/Object/ExperienceTracker.h"
#include "GameLogic/Object/RetailObjectWorld.h"
#include "GameLogic/ObjectCreationList.h"
#include "GameLogic/ScriptEngine/ScriptActions.h"
#include "GameLogic/System/CaveSystem.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace
{
const GameEdition kEditions[] = { GameEdition::RotWK201, GameEdition::BFME2_106 };

const char kLists[] =
	"FXList FX_BridgeFall\nEnd\n"
	"FXList FX_BridgeDeck\nEnd\n"
	"FXList FX_BridgeCrack\nEnd\n"
	"FXList FX_BridgeMended\nEnd\n"
	"ObjectCreationList OCL_BridgeRubble\n  CreateObject\n    ObjectNames = TestRubble\n    Count = 1\n  End\nEnd\n";

// a bridge of 128 x 32 with four towers of radius 8; a scaffold piece is 32 wide and 16 high, its support 8 high
const char kBridgeObjects[] =
	"Object TestRubble\n  KindOf = IMMOBILE\nEnd\n"
	"Object TestBridge\n"
	"  KindOf = STRUCTURE IMMOBILE BRIDGE\n"
	"  IsBridge = Yes\n"
	"  Geometry = BOX\n  GeometryMajorRadius = 64\n  GeometryMinorRadius = 16\n  GeometryHeight = 8\n"
	"  ArmorSet\n    Conditions = None\n    Armor = NoArmor\n  End\n"
	"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 1024\n  End\n"
	"  Behavior = BridgeBehavior ModuleTag_Bridge\n"
	"    LateralScaffoldSpeed = 40\n"
	"    VerticalScaffoldSpeed = 20\n"
	"    BridgeDieFX = FX:FX_BridgeFall Delay:0\n"
	"    BridgeDieFX = FX:FX_BridgeDeck Delay:600 Bone:Deck\n"
	"    BridgeDieFX = FX:None Delay:200\n"
	"    BridgeDieOCL = OCL:OCL_BridgeRubble Delay:400 Bone:ParentObject\n"
	"  End\n"
	"End\n"
	"Object TestPlainBridge\n"
	"  KindOf = STRUCTURE IMMOBILE BRIDGE\n"
	"  Geometry = BOX\n  GeometryMajorRadius = 64\n  GeometryMinorRadius = 16\n  GeometryHeight = 8\n"
	"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 1024\n  End\n"
	"  Behavior = BridgeBehavior ModuleTag_Bridge\n  End\n"
	"End\n"
	"Object TestTower\n"
	"  KindOf = STRUCTURE IMMOBILE BRIDGE_TOWER\n"
	"  Geometry = CYLINDER\n  GeometryMajorRadius = 8\n  GeometryMinorRadius = 8\n  GeometryHeight = 24\n"
	"  ArmorSet\n    Conditions = None\n    Armor = NoArmor\n  End\n"
	"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 256\n  End\n"
	"  Behavior = BridgeTowerBehavior ModuleTag_Tower\n  End\n"
	"End\n"
	"Object TestScaffold\n"
	"  KindOf = IMMOBILE NO_COLLIDE\n"
	"  Geometry = CYLINDER\n  GeometryMajorRadius = 16\n  GeometryMinorRadius = 16\n  GeometryHeight = 16\n"
	"  Behavior = BridgeScaffoldBehavior ModuleTag_Scaffold\n  End\n"
	"End\n"
	"Object TestSupport\n"
	"  KindOf = IMMOBILE NO_COLLIDE\n"
	"  Geometry = CYLINDER\n  GeometryMajorRadius = 16\n  GeometryMinorRadius = 16\n  GeometryHeight = 8\n"
	"  Behavior = BridgeScaffoldBehavior ModuleTag_Scaffold\n  End\n"
	"End\n";

const char kRoads[] =
	"Bridge TestBridge\n"
	"  ScaffoldObjectName = TestScaffold\n"
	"  ScaffoldSupportObjectName = TestSupport\n"
	"  TowerObjectNameFromLeft = TestTower\n"
	"  TowerObjectNameFromRight = TestTower\n"
	"  TowerObjectNameToLeft = TestTower\n"
	"  TowerObjectNameToRight = TestTower\n"
	"  DamagedToSound = BridgeCracks\n"
	"  RepairedToSound = BridgeCreaks\n"
	"  TransitionToFX = Transition:Damage ToState:DAMAGED EffectNum:1 FX:FX_BridgeCrack\n"
	"  TransitionToFX = Transition:Repair ToState:PRISTINE EffectNum:2 FX:FX_BridgeMended\n"
	"  TransitionToOCL = Transition:Damage ToState:REALLYDAMAGED EffectNum:3 OCL:OCL_BridgeRubble\n"
	"  TransitionEffectsHeight = 16\n"
	"  NumFXPerType = 3\n"
	"End\n";

const char kContainObjects[] =
	"Object TestWalker\n"
	"  KindOf = INFANTRY SELECTABLE\n"
	"  TransportSlotCount = 1\n"
	"  Geometry = CYLINDER\n  GeometryMajorRadius = 8\n  GeometryMinorRadius = 8\n  GeometryHeight = 20\n"
	"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n  End\n"
	"  Behavior = PhysicsBehavior ModuleTag_Physics\n  End\n"
	"  Behavior = DestroyDie ModuleTag_Destroy\n  End\n"
	"  LocomotorSet\n    Locomotor = WalkerLoco\n    Condition = SET_NORMAL\n    Speed = 55\n  End\n"
	"End\n"
	"Object TestCave\n"
	"  KindOf = STRUCTURE IMMOBILE SELECTABLE\n"
	"  Geometry = BOX\n  GeometryMajorRadius = 20\n  GeometryMinorRadius = 20\n  GeometryHeight = 20\n"
	"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n"
	"  Behavior = CaveContain ModuleTag_Cave\n    CaveIndex = 2\n    ContainMax = 9\n  End\n"
	"End\n"
	"Object TestCaveBadIndex\n"
	"  KindOf = STRUCTURE IMMOBILE\n"
	"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n"
	"  Behavior = CaveContain ModuleTag_Cave\n    CaveIndex = -1\n  End\n"
	"End\n"
	"Object TestHospital\n"
	"  KindOf = STRUCTURE IMMOBILE SELECTABLE\n"
	"  Geometry = BOX\n  GeometryMajorRadius = 20\n  GeometryMinorRadius = 20\n  GeometryHeight = 20\n"
	"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n"
	"  Behavior = HealContain ModuleTag_Heal\n    ContainMax = 5\n    PassengerFilter = NONE +INFANTRY\n    TimeForFullHeal = 2000\n  End\n"
	"End\n"
	"Object TestBike\n"
	"  KindOf = SELECTABLE CAN_ATTACK\n"
	"  Geometry = CYLINDER\n  GeometryMajorRadius = 8\n  GeometryMinorRadius = 8\n  GeometryHeight = 10\n"
	"  ArmorSet\n    Conditions = None\n    Armor = NoArmor\n  End\n"
	"  WeaponSet\n    Conditions = None\n    Weapon = PRIMARY SwordWeapon\n  End\n"
	"  WeaponSet\n    Conditions = WEAPON_RIDER2\n    Weapon = PRIMARY BowWeapon\n  End\n"
	"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n  End\n"
	"  Behavior = RiderChangeContain ModuleTag_Rider\n"
	"    Slots = 1\n    PassengerFilter = NONE +INFANTRY\n"
	"    Rider1 = Dummy RIDER1 WEAPON_RIDER1 RIDER1 TestBikeCommandSet1 SET_NORMAL\n"
	"    Rider2 = TestWalker RIDER2 WEAPON_RIDER2 RIDER2 TestBikeCommandSet2 SET_WANDER\n"
	"    ScuttleDelay = 1000\n"
	"    ScuttleStatus = USER_1\n"
	"  End\n"
	"  LocomotorSet\n    Locomotor = WalkerLoco\n    Condition = SET_NORMAL\n    Speed = 55\n  End\n"
	"  LocomotorSet\n    Locomotor = WalkerLoco\n    Condition = SET_WANDER\n    Speed = 20\n  End\n"
	"End\n"
	"Object TestDeadlyBike\n"
	"  KindOf = SELECTABLE\n"
	"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n"
	"  Behavior = DestroyDie ModuleTag_Destroy\n  End\n"
	"  Behavior = RiderChangeContain ModuleTag_Rider\n"
	"    Slots = 1\n    PassengerFilter = NONE +INFANTRY\n"
	"    Rider1 = Dummy RIDER1 WEAPON_RIDER1 RIDER1 TestBikeCommandSet1 SET_NORMAL\n"
	"    KillRiderWhenVehicleDies = Yes\n"
	"  End\n"
	"End\n";

const char kMineshaftObjects[] =
	"Object TestMineshaft\n"
	"  KindOf = STRUCTURE IMMOBILE SELECTABLE\n"
	"  Geometry = BOX\n  GeometryMajorRadius = 20\n  GeometryMinorRadius = 20\n  GeometryHeight = 20\n"
	"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n"
	"  Behavior = TunnelContain ModuleTag_Tunnel\n    ContainMax = 10\n    PassengerFilter = NONE +INFANTRY\n    AllowAlliesInside = Yes\n    AllowOwnPlayerInsideOverride = Yes\n  End\n"
	"  Behavior = MineshaftPortalBehaviour ModuleTag_Portal\n    AllowEnemies = Yes\n    AllowNonSkirmishAIUnits = Yes\n  End\n"
	"End\n"
	"Object TestMineshaftPlain\n"
	"  KindOf = STRUCTURE IMMOBILE\n"
	"  Geometry = BOX\n  GeometryMajorRadius = 20\n  GeometryMinorRadius = 20\n  GeometryHeight = 20\n"
	"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n"
	"  Behavior = MineshaftPortalBehaviour ModuleTag_Portal\n  End\n"
	"End\n";

struct ModuleWorld : combattest::CombatWorld
{
	FXListStore fxLists;
	FXListStore *savedFx = TheFXListStore;
	ObjectCreationListStore ocls{ w.keys };
	ObjectCreationListStore *savedOcl = TheObjectCreationListStore;

	explicit ModuleWorld(GameEdition edition = GameEdition::RotWK201)
	{
		logic->setEdition(edition);
		TheFXListStore = &fxLists;
		TheObjectCreationListStore = &ocls;
		w.fx.env.blocks.registerBlock("FXList", [](INI *ini) { ParseFXListDefinitionGlobal(ini); });
		w.fx.env.blocks.registerBlock("ObjectCreationList", [](INI *ini) { ObjectCreationListStore::parseObjectCreationListDefinitionGlobal(ini); });
		std::string err = w.load(kLists, INI_LOAD_OVERWRITE, "lists.ini");
		REQUIRE_MESSAGE(err.empty(), err);
		err = w.load(std::string(kBridgeObjects) + kContainObjects + kMineshaftObjects, INI_LOAD_OVERWRITE, "modules.ini");
		REQUIRE_MESSAGE(err.empty(), err);
		RoadTypeIndex roads;
		REQUIRE_MESSAGE(TerrainRoads::scanText(kRoads, roads, &err), err);
		logic->bridges().setTemplates(roads);
		logic->settings().maxTunnelCapacity = 4;
		logic->settings().invisibilityRulesLoaded = true; // its defaults
	}
	~ModuleWorld()
	{
		logic->reset();
		TheFXListStore = savedFx;
		TheObjectCreationListStore = savedOcl;
	}

	// a structure placed and complete, as the map's object loop and the builders leave it
	Object *built(const std::string &name, char side, float x, float y)
	{
		Object *o = unit(name, side, x, y);
		o->friend_onBuildComplete();
		return o;
	}
	Object *bridge(float x = 320.0f, float y = 320.0f, float z = 0.0f)
	{
		Object *o = make("TestBridge", teamA(), INVALID_ID, false);
		const Coord3D p{ x, y, z };
		o->setPosition(&p);
		logic->bridges().addLandmarkBridge(*o);
		return o;
	}
	Object *tower(const Object *bridge, BridgeTowerType type) { return byId(BridgeBehavior::of(bridge)->getTowerID(type)); }
	void hit(Object *victim, float amount, const Object *source)
	{
		DamageInfo info;
		info.m_input.m_damageType = DAMAGE_SLASH;
		info.m_input.m_amount = amount;
		info.m_input.m_sourceID = source ? source->getID() : (ObjectID)INVALID_ID;
		victim->attemptDamage(info);
	}
	std::vector<Object *> all(const char *name)
	{
		std::vector<Object *> out;
		for (Object *o = logic->getFirstObject(); o; o = o->getNextObject())
		{
			if (!o->isDestroyed() && o->getTemplate()->getName() == name)
			{
				out.push_back(o);
			}
		}
		std::sort(out.begin(), out.end(), [](const Object *a, const Object *b) { return a->getID() < b->getID(); });
		return out;
	}
	unsigned long long fx(const char *site) const
	{
		const auto it = logic->fxEvents().perSite().find(site);
		return it == logic->fxEvents().perSite().end() ? 0 : it->second;
	}
	std::vector<std::string> errors() const { return logic->report().errors; }
	Pathfinder &pf() { return ai->pathfinder(); }
};

template <typename Data>
const Data *dataOf(const ThingTemplate *t)
{
	for (const ThingTemplate::Nugget &n : t->getFinalOverride()->behaviorModules().nuggets())
	{
		if (const auto *d = dynamic_cast<const Data *>(n.data.get()))
		{
			return d;
		}
	}
	return nullptr;
}

#define CHECK_AT(object, px, py, pz)       \
	do                                     \
	{                                      \
		CHECK((object)->getPosition()->x == (px)); \
		CHECK((object)->getPosition()->y == (py)); \
		CHECK((object)->getPosition()->z == (pz)); \
	} while (false)

int condition(const char *name)
{
	return CombatNames::modelCondition(name);
}

unsigned status(const char *name)
{
	return (unsigned)CombatNames::status(name);
}

bool weaponFlag(const Object *o, unsigned bit)
{
	return (o->getWeaponSetFlags()[bit >> 5] >> (bit & 31) & 1u) != 0;
}
} // namespace

// ---- the INI data -------------------------------------------------------------------------------------------------------------

// BridgeBehavior RW 0xC57338 / BFME2 0xC40B20, HealContain RW 0xC5A3A4 / 0xC43D24, CaveContain RW 0xC04E28 / 0xBEEAC8, RiderChangeContain RW 0xDAEE78 /
// 0xDC9CA0, MineshaftPortalBehaviour RW 0xC592F8 / 0xC42B10. A frame is 200 ms: a speed per second is a fifth of it per frame, 1000 ms are 5 frames
TEST_CASE("bridge cave contain modules: the fields and the defaults of the five data classes; the scaffold and the tower have none")
{
	ModuleWorld f;
	const BridgeBehaviorModuleData *bridge = dataOf<BridgeBehaviorModuleData>(f.w.get("TestBridge"));
	REQUIRE(bridge);
	CHECK(bridge->m_lateralScaffoldSpeed == 8.0f);
	CHECK(bridge->m_verticalScaffoldSpeed == 4.0f);
	REQUIRE(bridge->m_dieFX.size() == 3);
	CHECK(bridge->m_dieFX[0].name == "FX_BridgeFall");
	CHECK(bridge->m_dieFX[0].delay == 0u);
	CHECK(bridge->m_dieFX[0].boneName.empty());
	CHECK(bridge->m_dieFX[1].name == "FX_BridgeDeck");
	CHECK(bridge->m_dieFX[1].delay == 3u);
	CHECK(bridge->m_dieFX[1].boneName == "Deck");
	CHECK(bridge->m_dieFX[2].name.empty());
	CHECK(bridge->m_dieFX[2].delay == 1u);
	REQUIRE(bridge->m_dieOCL.size() == 1);
	CHECK(bridge->m_dieOCL[0].name == "OCL_BridgeRubble");
	CHECK(bridge->m_dieOCL[0].delay == 2u);
	CHECK(bridge->m_dieOCL[0].boneName == "ParentObject");
	const BridgeBehaviorModuleData *plain = dataOf<BridgeBehaviorModuleData>(f.w.get("TestPlainBridge"));
	REQUIRE(plain);
	CHECK(plain->m_lateralScaffoldSpeed == 1.0f);
	CHECK(plain->m_verticalScaffoldSpeed == 1.0f);
	CHECK(plain->m_dieFX.empty());
	CHECK(plain->m_dieOCL.empty());

	const HealContainModuleData *heal = dataOf<HealContainModuleData>(f.w.get("TestHospital"));
	REQUIRE(heal);
	CHECK(heal->m_framesForFullHeal == 10u);
	CHECK(heal->m_open.m_containMax == 5);
	CHECK(HealContainModuleData().m_framesForFullHeal == 0u);

	const CaveContainModuleData *cave = dataOf<CaveContainModuleData>(f.w.get("TestCave"));
	REQUIRE(cave);
	CHECK(cave->m_caveIndex == 2);
	CHECK(cave->m_open.m_containMax == 9);
	CHECK(CaveContainModuleData().m_caveIndex == 0);

	const RiderChangeContainModuleData *bike = dataOf<RiderChangeContainModuleData>(f.w.get("TestBike"));
	REQUIRE(bike);
	CHECK(bike->m_riders[0].m_templateName == "Dummy");
	CHECK(bike->m_riders[0].m_modelCondition == condition("RIDER1"));
	CHECK(bike->m_riders[0].m_weaponSetFlag == 10); // WEAPON_RIDER1's place in RW 0xDA1328
	CHECK(bike->m_riders[0].m_objectStatus == 41);  // RIDER1's in RW 0xD8AFF0
	CHECK(bike->m_riders[0].m_commandSet == "TestBikeCommandSet1");
	CHECK(bike->m_riders[0].m_locomotorSet == 0);   // SET_NORMAL's in RW 0xDA0530
	CHECK(bike->m_riders[1].m_templateName == "TestWalker");
	CHECK(bike->m_riders[1].m_weaponSetFlag == 11);
	CHECK(bike->m_riders[1].m_objectStatus == 42);
	CHECK(bike->m_riders[1].m_locomotorSet == 3);
	for (size_t i = 2; i < RiderChangeContainModuleData::kMaxRiders; ++i)
	{
		CHECK(bike->m_riders[i].m_templateName.empty());
	}
	CHECK(bike->m_scuttleFrames == 5u);
	CHECK(bike->m_scuttleState == condition("USER_1"));
	CHECK_FALSE(bike->m_killRiderWhenVehicleDies);
	const RiderChangeContainModuleData *deadly = dataOf<RiderChangeContainModuleData>(f.w.get("TestDeadlyBike"));
	REQUIRE(deadly);
	CHECK(deadly->m_scuttleFrames == 0u);
	CHECK(deadly->m_scuttleState == 0); // TOPPLED
	CHECK(deadly->m_killRiderWhenVehicleDies);

	const MineshaftPortalBehaviourModuleData *shaft = dataOf<MineshaftPortalBehaviourModuleData>(f.w.get("TestMineshaft"));
	REQUIRE(shaft);
	CHECK(shaft->m_allowEnemies);
	CHECK(shaft->m_allowNonSkirmishAIUnits);
	const MineshaftPortalBehaviourModuleData *plainShaft = dataOf<MineshaftPortalBehaviourModuleData>(f.w.get("TestMineshaftPlain"));
	REQUIRE(plainShaft);
	CHECK_FALSE(plainShaft->m_allowEnemies);
	CHECK_FALSE(plainShaft->m_allowNonSkirmishAIUnits);

	CHECK(BridgeScaffoldBehavior::of(f.make("TestScaffold")) != nullptr);
	CHECK(BridgeTowerBehavior::of(f.make("TestTower")) != nullptr);
	CHECK(BridgeTowerBehavior::of(f.make("TestScaffold")) == nullptr);
}

TEST_CASE("bridge cave contain modules: a bad row is refused with the text of the original's check")
{
	ModuleWorld f;
	auto load = [&](const std::string &module, const std::string &rows) {
		return f.w.load("Object TestBad\n  Behavior = " + module + " ModuleTag_Bad\n" + rows + "  End\nEnd\n", INI_LOAD_OVERWRITE, "bad.ini");
	};
	auto says = [](const std::string &error, const char *text) { return error.find(text) != std::string::npos; };
	CHECK(says(load("BridgeBehavior", "    BridgeDieFX = OCL:FX_BridgeFall Delay:0\n"), "Expected 'FX' token, found 'OCL'"));
	CHECK(says(load("BridgeBehavior", "    BridgeDieOCL = FX:OCL_BridgeRubble Delay:0\n"), "Expected 'OCL' token, found 'FX'"));
	CHECK(says(load("BridgeBehavior", "    BridgeDieFX = FX:FX_BridgeFall Wait:0\n"), "Expected 'Delay' token, found 'Wait'"));
	CHECK(says(load("BridgeBehavior", "    BridgeDieFX = FX:FX_BridgeFall Delay:0 At:Deck\n"), "Expected 'Bone' token, found 'At'"));
	CHECK_FALSE(load("BridgeScaffoldBehavior", "    LateralScaffoldSpeed = 1\n").empty());
	CHECK_FALSE(load("BridgeTowerBehavior", "    MaxHealth = 1\n").empty());
	CHECK_FALSE(load("RiderChangeContain", "    Rider1 = Dummy NO_SUCH_CONDITION WEAPON_RIDER1 RIDER1 None SET_NORMAL\n").empty());
	CHECK_FALSE(load("RiderChangeContain", "    Rider9 = Dummy RIDER1 WEAPON_RIDER1 RIDER1 None SET_NORMAL\n").empty());
	CHECK_FALSE(load("CaveContain", "    CaveNumber = 1\n").empty());
	CHECK_FALSE(load("HealContain", "    HealTime = 1\n").empty());
	CHECK_FALSE(load("MineshaftPortalBehaviour", "    AllowHordes = Yes\n").empty());
}

// ---- bridges ------------------------------------------------------------------------------------------------------------------

// RW 0x68141D / BFME2 0x680C21: the corners are the box's, the towers stand their bounding circle (8) further out across the bridge
TEST_CASE("bridge: a map object with IsBridge = Yes joins the logic's bridges and gets the four towers of its roads.ini block")
{
	for (const GameEdition edition : kEditions)
	{
		ModuleWorld f(edition);
		// the map's object loop does it (GameLogic's, BFME2 0x64622F)
		MapTemplateInfo info;
		info.name = "TestBridge";
		info.isBridge = true;
		LoadedMap map;
		map.chunks.objects.emplace_back();
		MapObjectDrawables classified;
		MapObjectDrawable d;
		d.objectIndex = 0;
		d.info = &info;
		d.position = { 320.0f, 320.0f, 0.0f };
		d.owner = "teamAlice";
		classified.drawables.push_back(d);
		const MapObjectLoopResult result = MapObjectLoop::create(*f.logic, map, classified, nullptr);
		REQUIRE(result.errors.empty());
		REQUIRE(f.logic->bridges().size() == 1);
		Object *bridge = f.byId(result.ids.at(0));
		REQUIRE(bridge);
		const LogicBridge &b = f.logic->bridges().bridges().front();
		CHECK(b.templateName == "TestBridge");
		CHECK(b.bridgeObjectID == bridge->getID());
		CHECK(b.curDamageState == BODY_PRISTINE);
		CHECK(b.width == 32.0f);
		CHECK((b.fromLeft.x == 256.0f && b.fromLeft.y == 336.0f));
		CHECK((b.fromRight.x == 256.0f && b.fromRight.y == 304.0f));
		CHECK((b.toLeft.x == 384.0f && b.toLeft.y == 336.0f));
		CHECK((b.toRight.x == 384.0f && b.toRight.y == 304.0f));
		CHECK((b.from.x == 256.0f && b.from.y == 320.0f && b.to.x == 384.0f && b.to.y == 320.0f));
		const float x[] = { 256.0f, 256.0f, 384.0f, 384.0f }, y[] = { 344.0f, 296.0f, 344.0f, 296.0f };
		const float turn[] = { 3.14159274f, 3.14159274f, 0.0f, 0.0f }; // the FROM towers look back
		for (int i = 0; i < BRIDGE_MAX_TOWERS; ++i)
		{
			Object *tower = f.tower(bridge, (BridgeTowerType)i);
			REQUIRE(tower);
			CHECK(b.towerObjectID[i] == tower->getID());
			CHECK_AT(tower, x[i], y[i], 0.0f);
			CHECK(tower->getOrientation() == turn[i]);
			CHECK(tower->getTeam() == bridge->getTeam());
			CHECK(BridgeTowerBehavior::of(tower)->getBridgeID() == bridge->getID());
			CHECK(BridgeTowerBehavior::of(tower)->towerType() == (BridgeTowerType)i);
		}
		// RW 0x67F76C: the bridge under a point
		CHECK(f.logic->bridges().findBridgeAt(Coord3D{ 256.0f, 304.0f, 0.0f }) == &b);
		CHECK(f.logic->bridges().findBridgeAt(Coord3D{ 384.0f, 336.0f, 0.0f }) == &b);
		CHECK(f.logic->bridges().findBridgeAt(Coord3D{ 384.5f, 320.0f, 0.0f }) == nullptr);
		CHECK(f.logic->bridges().findBridgeAt(Coord3D{ 320.0f, 303.5f, 0.0f }) == nullptr);
		CHECK(f.errors().empty());
	}
}

TEST_CASE("bridge: the towers of an indestructible bridge are indestructible; a missing tower template and an unknown effect are reported")
{
	ModuleWorld f;
	Object *strong = f.make("TestBridge", f.teamA(), INVALID_ID, false);
	const Coord3D p{ 320.0f, 320.0f, 0.0f };
	strong->setPosition(&p);
	strong->getBodyModule()->setIndestructible(true);
	f.logic->bridges().addLandmarkBridge(*strong);
	for (int i = 0; i < BRIDGE_MAX_TOWERS; ++i)
	{
		CHECK(f.tower(strong, (BridgeTowerType)i)->getBodyModule()->isIndestructible());
	}
	for (const bool on : { false, true }) // RW 0x8C3337 / BFME2 0x8BF197: a later change (the map's property, a script) goes to the towers too
	{
		strong->getBodyModule()->setIndestructible(on);
		for (int i = 0; i < BRIDGE_MAX_TOWERS; ++i)
		{
			CHECK(f.tower(strong, (BridgeTowerType)i)->getBodyModule()->isIndestructible() == on);
		}
	}
	CHECK(f.errors().empty());

	RoadTypeIndex roads;
	std::string err;
	REQUIRE(TerrainRoads::scanText("Bridge TestBridge\n  TowerObjectNameFromLeft = TestTower\n  TowerObjectNameFromRight = NoSuchTower\n  TowerObjectNameToLeft = TestTower\n"
								   "  TowerObjectNameToRight = TestTower\n  TransitionToFX = Transition:Damage ToState:DAMAGED EffectNum:1 FX:FX_NoSuch\nEnd\n",
		roads, &err));
	f.logic->bridges().setTemplates(roads);
	const Coord3D q{ 320.0f, 600.0f, 0.0f };
	Object *weak = f.make("TestBridge", f.teamA(), INVALID_ID, false);
	weak->setPosition(&q);
	f.logic->bridges().addLandmarkBridge(*weak);
	CHECK(f.tower(weak, BRIDGE_TOWER_FROM_LEFT) != nullptr);
	CHECK(f.tower(weak, BRIDGE_TOWER_FROM_RIGHT) == nullptr);
	REQUIRE(f.errors().size() == 2);
	CHECK(f.errors()[0] == "data\\ini\\roads.ini: Bridge TestBridge: the FXList 'FX_NoSuch' is not defined: it is left out");
	CHECK(f.errors()[1] == "data\\ini\\roads.ini: Bridge TestBridge: the tower object 'NoSuchTower' cannot be made: the bridge stands without it");
	CHECK(f.logic->bridges().bridges().front().bridgeObjectID == weak->getID()); // RW 0x681A91: the newest first

	// an object or a tower without a Body is a named error, not a crash as in the original
	REQUIRE(f.w.load("Object TestGhost\n  KindOf = STRUCTURE IMMOBILE\nEnd\n", INI_LOAD_OVERWRITE, "ghost.ini").empty());
	f.logic->bridges().addLandmarkBridge(*f.make("TestGhost", f.teamA()));
	CHECK(f.logic->bridges().size() == 2);
	REQUIRE(TerrainRoads::scanText("Bridge TestPlainBridge\n  TowerObjectNameFromLeft = TestGhost\n  TowerObjectNameFromRight = TestTower\n  TowerObjectNameToLeft = TestTower\n"
								   "  TowerObjectNameToRight = TestTower\nEnd\n",
		roads, &err));
	f.logic->bridges().setTemplates(roads);
	Object *plain = f.make("TestPlainBridge", f.teamA(), INVALID_ID, false);
	f.logic->bridges().addLandmarkBridge(*plain);
	CHECK(f.tower(plain, BRIDGE_TOWER_FROM_LEFT) == nullptr);
	CHECK(f.tower(plain, BRIDGE_TOWER_FROM_RIGHT) != nullptr);
	REQUIRE(f.errors().size() == 4);
	CHECK(f.errors()[2] == "the bridge TestGhost has no Body: it stands without towers and is no bridge of the terrain");
	CHECK(f.errors()[3] == "data\\ini\\roads.ini: Bridge TestPlainBridge: the tower object 'TestGhost' cannot be made: the bridge stands without it");
}

// RW 0x85B8AA, 0x85BA00 (the tower), 0x85A256, 0x85A30C (the bridge): the same share of each one's health
TEST_CASE("bridge: damage and healing of a tower or the bridge go in the same share to all five")
{
	for (const GameEdition edition : kEditions)
	{
		ModuleWorld f(edition);
		Object *bridge = f.bridge();
		Object *enemy = f.unit("Dummy", 'B', 100.0f, 100.0f);
		auto healths = [&](float bridgeHealth, float towerHealth) {
			CHECK(f.health(bridge) == bridgeHealth);
			for (int i = 0; i < BRIDGE_MAX_TOWERS; ++i)
			{
				CHECK(f.health(f.tower(bridge, (BridgeTowerType)i)) == towerHealth);
			}
		};
		healths(1024.0f, 256.0f);
		f.hit(f.tower(bridge, BRIDGE_TOWER_TO_LEFT), 64.0f, enemy); // a quarter
		healths(768.0f, 192.0f);
		f.hit(bridge, 128.0f, enemy); // an eighth
		healths(640.0f, 160.0f);
		f.tower(bridge, BRIDGE_TOWER_FROM_RIGHT)->attemptHealing(32.0f, enemy);
		healths(768.0f, 192.0f);
		bridge->attemptHealing(256.0f, enemy);
		healths(1024.0f, 256.0f);
	}
}

// RW 0x859C83 / BFME2 0x856C1F; the places RW 0x859621: three draws each, BridgeBehavior.cpp lines 502, 511, 525
TEST_CASE("bridge: a new damage state plays the sound and the effects of its Bridge block at random places on the deck, and the terrain takes the state")
{
	for (const GameEdition edition : kEditions)
	{
		ModuleWorld f(edition);
		Object *bridge = f.bridge();
		Object *enemy = f.unit("Dummy", 'B', 100.0f, 100.0f);
		f.logic->random().enableCallLog(true);
		f.logic->random().clearCallLog();
		f.logic->fxEvents().beginFrame();
		f.hit(bridge, 512.0f, enemy); // half: DAMAGED
		CHECK(f.fx("BridgeBehavior sound") == 1);
		CHECK(f.fx("BridgeBehavior transition") == 3); // NumFXPerType
		CHECK(f.logic->bridges().bridges().front().curDamageState == BODY_DAMAGED);
		const auto &draws = f.logic->random().callLog();
		REQUIRE(draws.size() == 9);
		std::vector<FXEvent> events;
		for (const FXEvent &e : f.logic->fxEvents().frameEvents())
		{
			if (std::string(e.site) == "BridgeBehavior sound")
			{
				CHECK(*e.fxList == "BridgeCracks");
			}
			else
			{
				events.push_back(e);
			}
		}
		REQUIRE(events.size() == 3);
		for (size_t i = 0; i < 3; ++i)
		{
			CHECK(draws[3 * i].line == 502);
			CHECK(draws[3 * i + 1].line == 511);
			CHECK(draws[3 * i + 2].line == 525);
			CHECK(draws[3 * i + 2].rhi == 16.0f); // TransitionEffectsHeight
			CHECK(*events[i].fxList == "FX_BridgeCrack");
			CHECK(events[i].position.x == 256.0f + 128.0f * draws[3 * i].rresult);
			CHECK(events[i].position.y == 336.0f - 32.0f * draws[3 * i + 1].rresult);
			CHECK(events[i].position.z == draws[3 * i + 2].rresult);
		}
		f.hit(bridge, 256.0f, enemy); // a quarter left: REALLYDAMAGED, the ObjectCreationList of effect 3
		CHECK(f.logic->bridges().bridges().front().curDamageState == BODY_REALLYDAMAGED);
		CHECK(f.fx("BridgeBehavior sound") == 1); // the block has a sound for DAMAGED only
		CHECK(f.all("TestRubble").size() == 3);
		bridge->attemptHealing(1024.0f, enemy); // PRISTINE again: the repair effects, no sound for that state
		CHECK(f.logic->bridges().bridges().front().curDamageState == BODY_PRISTINE);
		CHECK(f.fx("BridgeBehavior transition") == 6);
		CHECK(f.fx("BridgeBehavior sound") == 1);
	}
}

// RW 0x85BAF1 -> 0x85B26F (the dying tower kills the bridge, the bridge its towers), the timed effects RW 0x859EF1, the towers' end RW 0x85A16E
TEST_CASE("bridge: a dead tower brings the bridge down with the other three; the death effects come at their times; the towers go with the bridge")
{
	for (const GameEdition edition : kEditions)
	{
		ModuleWorld f(edition);
		Object *bridge = f.bridge();
		f.frames(3);
		const UnsignedInt died = f.logic->getFrame();
		std::vector<ObjectID> towers;
		for (int i = 0; i < BRIDGE_MAX_TOWERS; ++i)
		{
			towers.push_back(f.tower(bridge, (BridgeTowerType)i)->getID());
		}
		f.tower(bridge, BRIDGE_TOWER_FROM_LEFT)->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
		CHECK(f.health(bridge) == 0.0f);
		CHECK(bridge->isEffectivelyDead());
		for (const ObjectID id : towers)
		{
			CHECK(f.byId(id)->isEffectivelyDead());
		}
		CHECK(BridgeBehavior::of(bridge)->deathFrame() == died);
		// an effect with Delay 0 comes only from an update in the frame of the death itself
		CHECK(f.fx("BridgeDieFX") == 0);
		BridgeBehavior::of(bridge)->update();
		CHECK(f.fx("BridgeDieFX") == 1);
		CHECK(f.logic->bridges().bridges().front().curDamageState == BODY_RUBBLE);
		// the frames after the death at which each effect came
		std::map<std::string, std::vector<UnsignedInt>> played;
		f.logic->random().enableCallLog(true);
		for (int i = 0; i < 6; ++i)
		{
			f.logic->random().clearCallLog();
			const size_t rubble = f.all("TestRubble").size();
			f.frames(1);
			const UnsignedInt frame = f.logic->getFrame();
			if (frame - died == 1u)
			{
				// RW 0x859FD5..0x85A028 / BFME2 0x856F71..0x856FC4: boneless FX:None draws randomSurfacePosition (3 draws) before FXList::doFXPos returns on NULL
				const auto &draws = f.logic->random().callLog();
				REQUIRE(draws.size() == 3u);
				CHECK(draws[0].line == 502);
				CHECK(draws[1].line == 511);
				CHECK(draws[2].line == 525);
			}
			for (const FXEvent &e : f.logic->fxEvents().frameEvents())
			{
				if (std::string(e.site) == "BridgeDieFX")
				{
					played[*e.fxList].push_back(frame - died);
					if (*e.fxList == "FX_BridgeDeck")
					{
						CHECK((e.position.x == 320.0f && e.position.y == 320.0f && e.position.z == 0.0f)); // no such bone: the bridge's place
					}
				}
			}
			if (f.all("TestRubble").size() != rubble)
			{
				played["rubble"].push_back(frame - died);
				CHECK_AT(f.all("TestRubble").back(), 320.0f, 320.0f, 0.0f);
			}
		}
		CHECK(played == std::map<std::string, std::vector<UnsignedInt>>{ { "FX_BridgeDeck", { 3 } }, { "rubble", { 2 } } });
		f.logic->destroyObject(bridge);
		f.frames(2);
		for (const ObjectID id : towers)
		{
			CHECK(f.byId(id) == nullptr);
		}
		// processDestroyList clears the deleted bridge's id immediately without waiting for another bridge's state change
		CHECK(f.logic->bridges().bridges().front().bridgeObjectID == INVALID_ID); // RW 0x6824EC
		CHECK(f.errors().empty());
	}
}

// ---- scaffolding --------------------------------------------------------------------------------------------------------------

// RW 0x85B48F / BFME2 0x858422: full speed until a quarter of the way is left, then in proportion to the way left, never under 0.08 of it
TEST_CASE("bridge scaffold: a piece rises, slides across, stands, slides back, sinks and is gone; near its place it slows down")
{
	for (const GameEdition edition : kEditions)
	{
		ModuleWorld f(edition);
		Object *piece = f.make("TestScaffold", f.teamA());
		BridgeScaffoldBehavior *scaffold = BridgeScaffoldBehavior::of(piece);
		REQUIRE(scaffold);
		CHECK(scaffold->getCurrentMotion() == STM_STILL);
		CHECK(scaffold->lateralSpeed() == 1.0f);
		CHECK(scaffold->verticalSpeed() == 1.0f);
		const Coord3D create{ 200.0f, 200.0f, -16.0f }, rise{ 200.0f, 200.0f, 0.0f }, build{ 232.0f, 200.0f, 0.0f };
		piece->setPosition(&create);
		scaffold->setPositions(create, rise, build);
		scaffold->setVerticalSpeed(4.0f); // a quarter of the way: at full speed to the end
		scaffold->setLateralSpeed(4.0f);
		f.frames(2);
		CHECK_AT(piece, 200.0f, 200.0f, -16.0f);
		scaffold->setMotion(STM_RISE);
		for (const float z : { -12.0f, -8.0f, -4.0f, 0.0f })
		{
			f.frames(1);
			CHECK_AT(piece, 200.0f, 200.0f, z);
		}
		CHECK(scaffold->getCurrentMotion() == STM_BUILD_ACROSS);
		CHECK(scaffold->targetPos().x == 232.0f);
		// 32 to go, slower over the last 8: a half, a quarter, an eighth of 4, then 0.08 of it
		for (const float x : { 204.0f, 208.0f, 212.0f, 216.0f, 220.0f, 224.0f, 228.0f, 230.0f, 231.0f, 231.5f })
		{
			f.frames(1);
			CHECK_AT(piece, x, 200.0f, 0.0f);
		}
		f.frames(1);
		CHECK(piece->getPosition()->x == 231.5f + 0.08f * 4.0f);
		CHECK(scaffold->getCurrentMotion() == STM_BUILD_ACROSS);
		f.frames(1);
		CHECK_AT(piece, 232.0f, 200.0f, 0.0f);
		CHECK(scaffold->getCurrentMotion() == STM_STILL);
		f.frames(3);
		CHECK_AT(piece, 232.0f, 200.0f, 0.0f);

		scaffold->reverseMotion(); // RW 0x85B346
		CHECK(scaffold->getCurrentMotion() == STM_TEAR_DOWN_ACROSS);
		f.frames(1);
		CHECK_AT(piece, 228.0f, 200.0f, 0.0f);
		scaffold->reverseMotion();
		CHECK(scaffold->getCurrentMotion() == STM_BUILD_ACROSS);
		scaffold->reverseMotion();
		f.frames(11);
		CHECK_AT(piece, 200.0f, 200.0f, 0.0f);
		CHECK(scaffold->getCurrentMotion() == STM_SINK);
		scaffold->reverseMotion();
		CHECK(scaffold->getCurrentMotion() == STM_RISE);
		scaffold->reverseMotion();
		const ObjectID id = piece->getID();
		f.frames(3);
		CHECK_AT(piece, 200.0f, 200.0f, -12.0f);
		f.frames(2);
		CHECK(f.byId(id) == nullptr);
	}
}

// RW 0x85A7A9 / BFME2 0x857737: 128 / 32 = 4 spans, five pieces from both ends in turn; at height 8 each has supports at 0 and -8
TEST_CASE("bridge: the scaffolding stands across the bridge and goes again")
{
	for (const GameEdition edition : kEditions)
	{
		ModuleWorld f(edition);
		Object *bridge = f.bridge(320.0f, 320.0f, 8.0f);
		BridgeBehavior *span = BridgeBehavior::of(bridge);
		CHECK_FALSE(span->isScaffoldPresent());
		CHECK_FALSE(span->isScaffoldInMotion());
		span->createScaffolding();
		CHECK(span->isScaffoldPresent());
		CHECK(span->isScaffoldInMotion());
		CHECK(span->scaffoldIDs().size() == 15);
		span->createScaffolding(); // it stands already
		CHECK(span->scaffoldIDs().size() == 15);
		const std::vector<Object *> pieces = f.all("TestScaffold"), supports = f.all("TestSupport");
		REQUIRE(pieces.size() == 5);
		REQUIRE(supports.size() == 10);
		const float ends[] = { 256.0f, 384.0f, 256.0f, 384.0f, 256.0f }, ways[] = { 0.0f, 0.0f, 32.0f, -32.0f, 64.0f };
		for (size_t i = 0; i < 5; ++i)
		{
			CHECK_AT(pieces[i], ends[i], 320.0f, 8.0f - 16.0f - 8.0f);
			CHECK_AT(supports[2 * i], ends[i], 320.0f, 0.0f - 8.0f - 8.0f);
			CHECK_AT(supports[2 * i + 1], ends[i], 320.0f, -8.0f - 8.0f - 8.0f);
			CHECK(BridgeScaffoldBehavior::of(pieces[i])->verticalSpeed() == 4.0f);
			// the way (0.1 more in x than the plan's) by the half of the bridge, times the bridge's lateral speed
			const float way = std::fabs((ends[i] + ways[i] + 0.1f) - ends[i]);
			CHECK(BridgeScaffoldBehavior::of(pieces[i])->lateralSpeed() == way / 64.0f * 8.0f);
		}
		CHECK(f.runUntil([&] { return !span->isScaffoldInMotion(); }, 200) < 200); // tolerance: the count of frames is the single piece's case above
		for (size_t i = 0; i < 5; ++i)
		{
			CHECK_AT(pieces[i], ends[i] + ways[i] + 0.1f, 320.0f, 8.0f);
			CHECK_AT(supports[2 * i], ends[i] + ways[i] + 0.1f, 320.0f, 0.0f);
			CHECK_AT(supports[2 * i + 1], ends[i] + ways[i] + 0.1f, 320.0f, -8.0f);
		}
		span->removeScaffolding();
		CHECK_FALSE(span->isScaffoldPresent());
		CHECK(span->scaffoldIDs().empty());
		CHECK(f.runUntil([&] { return f.all("TestScaffold").empty() && f.all("TestSupport").empty(); }, 200) < 200); // tolerance: as above
		CHECK(f.errors().empty());

		Object *plain = f.unit("TestPlainBridge", 'A', 320.0f, 700.0f);
		BridgeBehavior::of(plain)->createScaffolding();
		CHECK_FALSE(BridgeBehavior::of(plain)->isScaffoldPresent());
		REQUIRE(f.errors().size() == 1);
		CHECK(f.errors()[0] == "BridgeBehavior of TestPlainBridge: no roads.ini Bridge block: it gets no scaffolding");
	}
}

// ---- caves --------------------------------------------------------------------------------------------------------------------

// RW 0xC5A0F0's table and the owner's change RW 0x869A5A / BFME2 0x866977
TEST_CASE("cave contain: who enters one cave leaves by another; the first occupant's player owns the network until it is empty")
{
	for (const GameEdition edition : kEditions)
	{
		ModuleWorld f(edition);
		Object *north = f.built("TestCave", 'B', 200.0f, 700.0f);
		Object *south = f.built("TestCave", 'B', 200.0f, 200.0f);
		Object *a = f.unit("TestWalker", 'A', 300.0f, 700.0f), *b = f.unit("TestWalker", 'A', 330.0f, 700.0f);
		CaveContain *in = CaveContain::of(*north), *out = CaveContain::of(*south);
		CHECK(in->caveIndex() == 2);
		CHECK(f.logic->caves().size() == 3); // indices 0 .. 2
		CHECK(f.logic->caves().trackerForCaveIndex(0) == nullptr);
		CHECK(f.logic->caves().trackerForCaveIndex(1) == nullptr);
		REQUIRE(in->tracker() != nullptr);
		CHECK(in->tracker() == out->tracker());
		CHECK(in->tracker()->tunnelIds() == std::list<ObjectID>{ north->getID(), south->getID() });
		CHECK(in->getContainMax() == 4); // GameData's MaxTunnelCapacity, not the module's ContainMax
		CHECK(in->isValidContainerFor(*a, true, false)); // an enemy's cave: no relationship test
		REQUIRE(in->addToContain(a));
		CHECK(a->getContainedBy() == north);
		CHECK(in->getContainCount() == 1u);
		CHECK(out->getContainCount() == 1u);
		CHECK(a->isDisabledByType(3)); // HELD
		CHECK(north->getTeam() == f.teamA());
		CHECK(south->getTeam() == f.teamA());
		CHECK(in->originalTeamID() == f.teamB()->getID());
		CHECK(out->originalTeamID() == f.teamB()->getID());
		REQUIRE(in->addToContain(b));
		f.frames(3);
		out->removeFromContain(a);
		CHECK(a->getContainedBy() == nullptr);
		CHECK_FALSE(a->isDisabledByType(3));
		CHECK_AT(a, 200.0f, 200.0f, 0.0f); // at the south cave
		CHECK(in->getContainCount() == 1u);
		CHECK(south->getTeam() == f.teamA());
		out->removeFromContain(a); // not inside: nothing
		CHECK(in->getContainCount() == 1u);
		in->removeAllContained();
		CHECK(in->getContainCount() == 0u);
		CHECK_AT(b, 200.0f, 700.0f, 0.0f);
		CHECK(north->getTeam() == f.teamB());
		CHECK(south->getTeam() == f.teamB());
		CHECK(in->originalTeamID() == (TeamID)TEAM_ID_INVALID);
		CHECK(f.errors().empty());
	}
}

TEST_CASE("cave contain: the capacity is the network's; a unit walks in at one cave and out at the other by its AI's orders")
{
	for (const GameEdition edition : kEditions)
	{
		ModuleWorld f(edition);
		f.logic->settings().maxTunnelCapacity = 1;
		Object *north = f.built("TestCave", 'A', 200.0f, 700.0f);
		Object *south = f.built("TestCave", 'A', 200.0f, 200.0f);
		Object *walker = f.unit("TestWalker", 'A', 300.0f, 700.0f), *second = f.unit("TestWalker", 'A', 600.0f, 700.0f);
		f.frames(2);
		walker->getAIUpdateInterface()->aiEnter(north, CMD_FROM_PLAYER);
		f.runUntil([&] { return walker->getContainedBy() != nullptr; }, 100);
		REQUIRE(walker->getContainedBy() == north);
		CHECK_FALSE(south->getContain()->isValidContainerFor(*second, true, false));
		CHECK(south->getContain()->isValidContainerFor(*second, false, false));
		walker->getAIUpdateInterface()->aiExit(south, CMD_FROM_PLAYER);
		f.runUntil([&] { return walker->getContainedBy() == nullptr; }, 20);
		REQUIRE(walker->getContainedBy() == nullptr);
		CHECK_AT(walker, 200.0f, 200.0f, 0.0f);
		CHECK(south->getContain()->isValidContainerFor(*second, true, false));
	}
}

// onDie RW 0x869807 -> TunnelTracker::onTunnelDestroyed RW 0x8FA4E8; the last cave keeps its occupants
TEST_CASE("cave contain: a dead cave leaves its network and its occupants count as entered by the first cave left; the last one's stay inside")
{
	for (const GameEdition edition : kEditions)
	{
		ModuleWorld f(edition);
		Object *north = f.built("TestCave", 'A', 200.0f, 700.0f);
		Object *south = f.built("TestCave", 'A', 200.0f, 200.0f);
		Object *a = f.unit("TestWalker", 'A', 300.0f, 700.0f);
		REQUIRE(north->getContain()->addToContain(a));
		const TunnelTracker *network = CaveContain::of(*north)->tracker();
		north->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
		CHECK(network->tunnelIds() == std::list<ObjectID>{ south->getID() });
		CHECK(a->getContainedBy() == south);
		CHECK(network->containCount() == 1);
		south->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
		CHECK(network->tunnelIds().empty());
		CHECK(network->containCount() == 1);
		CHECK(f.health(a) == 100.0f);
		f.logic->destroyObject(north);
		f.logic->destroyObject(south);
		f.frames(2);
		CHECK(network->containCount() == 1);
		CHECK(a->getContainedBy() == nullptr);
		// the next cave of the index lets it out
		Object *east = f.built("TestCave", 'A', 700.0f, 700.0f);
		CHECK(east->getContain()->getContainCount() == 1u);
		east->getContain()->removeFromContain(a);
		CHECK_AT(a, 700.0f, 700.0f, 0.0f);
		REQUIRE(east->getContain()->addToContain(a));
		f.logic->destroyObject(a); // a destroyed occupant is in no network
		CHECK(network->containCount() == 0);
		CHECK(f.errors().empty());
	}
}

// the script action SET_CAVE_INDEX RW 0x7C18C5 / BFME2 0x7C0E32 -> tryToSetCaveIndex RW 0x8698B4 / 0x8667D1
TEST_CASE("cave contain: the script action SET_CAVE_INDEX moves a cave between two empty networks only; an index that cannot be a network is an error")
{
	for (const GameEdition edition : kEditions)
	{
		ModuleWorld f(edition);
		Object *north = f.built("TestCave", 'A', 200.0f, 700.0f);
		Object *south = f.built("TestCave", 'A', 200.0f, 200.0f);
		Object *a = f.unit("TestWalker", 'A', 300.0f, 700.0f);
		north->setName("TheCave");
		CaveContain *cave = CaveContain::of(*north);
		auto setIndex = [&](int index) {
			const ScriptActionRec act = scripttest::act("SET_CAVE_INDEX", { scripttest::sp(14, "TheCave"), scripttest::ip(0, index) });
			CHECK(ScriptActions::executeCaveAction(f.logic->scriptEngine(), act, "SET_CAVE_INDEX"));
		};
		REQUIRE(south->getContain()->addToContain(a));
		setIndex(0);
		CHECK(cave->caveIndex() == 2); // someone is in the old network
		south->getContain()->removeFromContain(a);
		setIndex(0);
		CHECK(cave->caveIndex() == 0);
		CHECK(cave->tracker()->tunnelIds() == std::list<ObjectID>{ north->getID() });
		CHECK(CaveContain::of(*south)->tracker()->tunnelIds() == std::list<ObjectID>{ south->getID() });
		REQUIRE(south->getContain()->addToContain(a));
		setIndex(2);
		CHECK(cave->caveIndex() == 0); // someone is in the new one
		CHECK(f.errors().empty());
		setIndex(-1);
		CHECK(cave->caveIndex() == 0);
		REQUIRE(cave->tracker() != nullptr);
		CHECK(cave->tracker()->tunnelIds() == std::list<ObjectID>{ north->getID() });
		REQUIRE(f.errors().size() == 1);
		CHECK(f.errors()[0] == "CaveContain of TestCave: the cave index -1 is not 0 .. 65534: keeping cave index 0");
		Object *bad = f.built("TestCaveBadIndex", 'A', 700.0f, 200.0f);
		REQUIRE(f.errors().size() == 2);
		CHECK(f.errors()[1] == "CaveContain of TestCaveBadIndex: the cave index -1 is not 0 .. 65534: the cave has no network (retail runs out of memory)");
		CHECK(CaveContain::of(*bad)->tracker() == nullptr);
		CHECK(bad->getContain()->getContainCount() == 0u);
		CHECK_FALSE(bad->getContain()->isValidContainerFor(*a, true, false));
		Object *outsider = f.unit("Swordsman", 'A', 680.0f, 200.0f);
		CHECK_FALSE(bad->getContain()->addToContain(outsider));
		CHECK(outsider->getContainedBy() == nullptr);
		CHECK_FALSE(outsider->isDisabledByType(DISABLED_HELD));
	}
}

// ---- heal contain -------------------------------------------------------------------------------------------------------------

// RW 0x869D77, 0x869CE7 / BFME2 0x866C94, 0x866C04: a tenth of the health a frame for TimeForFullHeal = 10 frames, then the rest and out
TEST_CASE("heal contain: an occupant gets MaxHealth / TimeForFullHeal a frame and leaves healed after that time")
{
	for (const GameEdition edition : kEditions)
	{
		ModuleWorld f(edition);
		Object *hospital = f.built("TestHospital", 'A', 300.0f, 300.0f);
		Object *patient = f.unit("TestWalker", 'A', 400.0f, 300.0f), *healthy = f.unit("TestWalker", 'A', 430.0f, 300.0f);
		f.frames(2);
		CHECK(hospital->getContain()->isHealContain());
		CHECK_FALSE(f.built("TestCave", 'A', 700.0f, 700.0f)->getContain()->isHealContain());
		patient->getBodyModule()->setInitialHealth(5); // percent
		REQUIRE(f.health(patient) == 5.0f);
		REQUIRE(hospital->getContain()->addToContain(patient));
		const UnsignedInt entered = f.logic->getFrame();
		for (float health : { 15.0f, 25.0f, 35.0f, 45.0f, 55.0f, 65.0f, 75.0f, 85.0f, 95.0f })
		{
			f.frames(1);
			CHECK(f.health(patient) == health);
			CHECK(patient->getContainedBy() == hospital);
		}
		f.frames(1);
		CHECK(f.logic->getFrame() == entered + 10);
		CHECK(f.health(patient) == 100.0f);
		CHECK(patient->getContainedBy() == nullptr);
		CHECK(hospital->getContain()->getContainCount() == 0u);
		// by its own order a healthy one stays out (RW 0x82CD6D / BFME2 0x81C2D0), a hurt one goes in
		CHECK_FALSE(GarrisonRules::canEnterObject(*healthy, hospital, CMD_FROM_PLAYER, 0, false));
		healthy->getBodyModule()->setInitialHealth(99);
		CHECK(GarrisonRules::canEnterObject(*healthy, hospital, CMD_FROM_PLAYER, 0, false));
		healthy->getBodyModule()->setInitialHealth(100);
		// put inside, it waits its time out too
		REQUIRE(hospital->getContain()->addToContain(healthy));
		f.frames(9);
		CHECK(healthy->getContainedBy() == hospital);
		f.frames(1);
		CHECK(healthy->getContainedBy() == nullptr);
	}
}

// ---- rider change contain -----------------------------------------------------------------------------------------------------

// RW 0x881863, 0x881A5E, 0x88182D / BFME2 0x87E5D4, 0x87E7CF, 0x87E59E
TEST_CASE("rider change contain: the vehicle takes its rider's row and experience, refuses other riders, and is scuttled when the rider leaves")
{
	for (const GameEdition edition : kEditions)
	{
		ModuleWorld f(edition);
		Object *bike = f.unit("TestBike", 'A', 300.0f, 300.0f);
		Object *rider = f.unit("TestWalker", 'A', 400.0f, 300.0f), *wrong = f.unit("Swordsman", 'A', 500.0f, 300.0f);
		f.frames(2);
		auto *module = dynamic_cast<RiderChangeContain *>(bike->getContain());
		REQUIRE(module);
		CHECK_FALSE(module->isValidContainerFor(*wrong, true, false));
		CHECK(module->isValidContainerFor(*rider, true, false));
		CHECK(module->friend_getRider() == nullptr);
		rider->getExperienceTracker()->addExperiencePoints(40.0f, false, false, false);
		rider->getExperienceTracker()->setExperienceScalar(1.5f);
		REQUIRE(module->addToContain(rider));
		CHECK(module->friend_getRider() == rider);
		CHECK(bike->testModelCondition(condition("RIDER2")));
		CHECK_FALSE(bike->testModelCondition(condition("RIDER1")));
		CHECK(bike->testStatus(status("RIDER2")));
		CHECK(weaponFlag(bike, 11));
		CHECK(bike->getCommandSetOverride() == "TestBikeCommandSet2");
		CHECK(bike->getAIUpdateInterface()->curLocomotorSet() == 3); // SET_WANDER
		CHECK(rider->testStatus(status("RIDER_IS_PILOT")));
		CHECK(bike->getExperienceTracker()->getExperience() == 40.0f);
		CHECK(bike->getExperienceTracker()->getExperienceScalar() == 1.5f);
		CHECK(rider->getExperienceTracker()->getExperience() == 0.0f);
		CHECK(module->isValidContainerFor(*rider, true, false)); // the capacity is not asked
		f.frames(5);
		CHECK(module->scuttledOnFrame() == 0u);
		bike->getExperienceTracker()->addExperiencePoints(10.0f, false, false, false);
		const UnsignedInt left = f.logic->getFrame();
		module->removeFromContain(rider);
		CHECK(module->friend_getRider() == nullptr);
		CHECK_FALSE(bike->testModelCondition(condition("RIDER2")));
		CHECK_FALSE(bike->testStatus(status("RIDER2")));
		CHECK_FALSE(weaponFlag(bike, 11));
		CHECK(bike->getExperienceTracker()->getExperience() == 0.0f);
		CHECK(rider->getExperienceTracker()->getExperience() == 0.0f); // the original gives the vehicle's experience to nobody
		CHECK(module->scuttledOnFrame() == left);
		CHECK(bike->testStatus(status("UNSELECTABLE")));
		CHECK(bike->testStatus(status("IMMOBILE")));
		CHECK(bike->testModelCondition(condition("USER_1")));
		CHECK_FALSE(module->isValidContainerFor(*rider, true, false)); // nobody rides a scuttled one
		f.frames(4);
		CHECK_FALSE(bike->isEffectivelyDead());
		f.frames(1); // the frame `left` + 5
		CHECK(bike->isEffectivelyDead());
		CHECK_FALSE(rider->isEffectivelyDead());
		CHECK(f.errors().empty());
	}
}

// RW 0x690A01, 0x69256B: the vehicle's disabling is its rider's; the end of one with its own end is left to the rider's own count
TEST_CASE("rider change contain: the rider is disabled with its vehicle")
{
	for (const GameEdition edition : kEditions)
	{
		ModuleWorld f(edition);
		Object *bike = f.unit("TestBike", 'A', 300.0f, 300.0f), *rider = f.unit("TestWalker", 'A', 400.0f, 300.0f);
		REQUIRE(bike->getContain()->addToContain(rider));
		REQUIRE_FALSE(rider->isDisabledByType(DISABLED_SCRIPT_DISABLED));
		bike->setDisabled(DISABLED_SCRIPT_DISABLED, UPDATE_SLEEP_FOREVER);
		CHECK(rider->isDisabledByType(DISABLED_SCRIPT_DISABLED));
		bike->clearDisabled(DISABLED_SCRIPT_DISABLED);
		CHECK_FALSE(rider->isDisabledByType(DISABLED_SCRIPT_DISABLED));
		bike->setDisabled(DISABLED_EMP, f.logic->getFrame() + 3);
		CHECK(rider->isDisabledByType(DISABLED_EMP));
		bike->clearDisabled(DISABLED_EMP);
		CHECK_FALSE(bike->isDisabledByType(DISABLED_EMP));
		CHECK(rider->isDisabledByType(DISABLED_EMP));
		f.frames(3);
		CHECK_FALSE(rider->isDisabledByType(DISABLED_EMP));
	}
}

TEST_CASE("rider change contain: KillRiderWhenVehicleDies destroys the rider of a dead vehicle; without it the rider gets off")
{
	for (const GameEdition edition : kEditions)
	{
		ModuleWorld f(edition);
		Object *deadly = f.unit("TestDeadlyBike", 'A', 300.0f, 300.0f);
		Object *rider = f.unit("TestWalker", 'A', 400.0f, 300.0f);
		REQUIRE(deadly->getContain()->addToContain(rider));
		const ObjectID riderId = rider->getID(), bikeId = deadly->getID();
		deadly->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
		f.frames(2);
		CHECK(f.byId(bikeId) == nullptr);
		CHECK(f.byId(riderId) == nullptr);
	}
}

// ---- mineshafts ---------------------------------------------------------------------------------------------------------------

namespace
{
const PathfindWaypoint *portalOf(ModuleWorld &f, const Object *shaft)
{
	return f.pf().findWaypoint(MineshaftPortalBehaviour::of(shaft)->waypoint());
}

bool linked(ModuleWorld &f, const Object *a, const Object *b)
{
	const int from = MineshaftPortalBehaviour::of(a)->waypoint(), to = MineshaftPortalBehaviour::of(b)->waypoint();
	const bool there = f.pf().waypointLinksTo(from, to), back = f.pf().waypointLinksTo(to, from);
	CHECK(there == back);
	return there && back;
}

bool inPathfinder(ModuleWorld &f, const Object *shaft)
{
	const PathfindWaypoint *w = portalOf(f, shaft);
	return w && Pathfinder::isPortalWaypoint(*w);
}
} // namespace

// createPortal RW 0x775C56 / BFME2 0x7738F6, the network RW 0x77585D / 0x7734FD
TEST_CASE("mineshaft portal: a complete mineshaft makes its waypoint 10 in front of it; two are linked, one alone is in no path, the nearest of four is left out")
{
	for (const GameEdition edition : kEditions)
	{
		ModuleWorld f(edition);
		Object *a = f.unit("TestMineshaft", 'A', 200.0f, 200.0f);
		f.frames(2);
		CHECK(MineshaftPortalBehaviour::of(a)->waypoint() == PathfindWaypoint::NO_ID); // not built
		CHECK(f.logic->mineshafts().empty());
		a->friend_onBuildComplete();
		f.frames(1);
		const PathfindWaypoint *w = portalOf(f, a);
		REQUIRE(w);
		CHECK((w->pos.x == 230.0f && w->pos.y == 200.0f && w->pos.z == 0.0f));
		CHECK(w->type == PWAYPOINT_MINESHAFT);
		CHECK(w->owner == (PathfindObjectID)a->getID());
		CHECK(w->allowEnemies);
		CHECK(w->allowNonSkirmishAI);
		CHECK_FALSE(inPathfinder(f, a));
		CHECK_FALSE(f.logic->mineshafts().hasMultiplePortals(f.playerOf('A')));

		Object *b = f.built("TestMineshaft", 'A', 300.0f, 200.0f);
		f.frames(1);
		CHECK(linked(f, a, b));
		CHECK(inPathfinder(f, a));
		CHECK(inPathfinder(f, b));
		CHECK(f.logic->mineshafts().hasMultiplePortals(f.playerOf('A')));
		CHECK_FALSE(f.logic->mineshafts().hasMultiplePortals(f.playerOf('B')));
		Object *enemy = f.built("TestMineshaft", 'B', 700.0f, 200.0f);
		f.frames(1);
		CHECK_FALSE(linked(f, a, enemy));
		CHECK_FALSE(inPathfinder(f, enemy));

		Object *c = f.built("TestMineshaft", 'A', 200.0f, 700.0f);
		f.frames(1);
		CHECK((linked(f, a, b) && linked(f, a, c) && linked(f, b, c)));
		// the mean squared distances to the other three: a 290000, b 256667, c 290000, d 490000: b goes
		Object *d = f.built("TestMineshaft", 'A', 800.0f, 700.0f);
		f.frames(1);
		CHECK((linked(f, a, c) && linked(f, a, d) && linked(f, c, d)));
		CHECK_FALSE((linked(f, a, b) || linked(f, b, c) || linked(f, b, d)));
		CHECK_FALSE(inPathfinder(f, b));
		// c dies: b is needed again
		const int gone = MineshaftPortalBehaviour::of(c)->waypoint();
		c->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
		CHECK(f.pf().findWaypoint(gone) == nullptr);
		CHECK(MineshaftPortalBehaviour::of(c)->waypoint() == PathfindWaypoint::NO_ID);
		f.frames(1);
		CHECK((linked(f, a, b) && linked(f, a, d) && linked(f, b, d)));
		CHECK(f.logic->mineshafts().networks().at(f.playerOf('A')->getPlayerIndex()).portals.size() == 3);
		CHECK(f.errors().empty());
	}
}

TEST_CASE("mineshaft portal: a mineshaft without a container is reported; one that changed its owner leaves the network it is in (S-7781)")
{
	ModuleWorld f;
	Object *plain = f.built("TestMineshaftPlain", 'A', 200.0f, 200.0f);
	f.frames(3);
	REQUIRE(f.errors().size() == 1);
	CHECK(f.errors()[0] == "MineshaftPortalBehaviour: TestMineshaftPlain has no container for its portal to lead into");
	CHECK(MineshaftPortalBehaviour::of(plain)->waypoint() == PathfindWaypoint::NO_ID);

	Object *a = f.built("TestMineshaft", 'A', 200.0f, 500.0f), *b = f.built("TestMineshaft", 'A', 500.0f, 500.0f);
	f.frames(1);
	REQUIRE(linked(f, a, b));
	const std::string stop =
		"[S-7781] a mineshaft was destroyed after it changed its owner: its waypoint left the first owner's network (the original game reads the deleted waypoint)";
	auto stops = [&] {
		const std::vector<std::string> lines = f.logic->report().stops;
		return std::count(lines.begin(), lines.end(), stop);
	};
	CHECK(stops() == 0);
	b->setCapturedTeam(f.teamB());
	b->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	CHECK(stops() == 1);
	const MineshaftPortalNetworkManager::Network &network = f.logic->mineshafts().networks().at(f.playerOf('A')->getPlayerIndex());
	CHECK(network.portals == std::vector<int>{ MineshaftPortalBehaviour::of(a)->waypoint() });
	CHECK(portalOf(f, a)->numLinks == 0);

	// A queued exit unit that is destroyed before entering is dropped from m_objectsToExit on update()
	Object *victim = f.unit("TestWalker", 'A', 260.0f, 500.0f);
	MineshaftPortalBehaviour *portalA = MineshaftPortalBehaviour::of(a);
	portalA->addObjectToExit(*victim);
	REQUIRE(portalA->objectsToExit() == std::vector<ObjectID>{ victim->getID() });
	f.logic->destroyObject(victim);
	f.frames(2);
	CHECK(portalA->objectsToExit().empty());
}

// the mover RW 0x669F1B .. 0x66A03C and the module's update RW 0x775ED0. The pathfinder makes no such path yet (S-162), so the test lays it
TEST_CASE("mineshaft portal: a unit whose path runs through the network enters the first mineshaft and is let out at the second")
{
	for (const GameEdition edition : kEditions)
	{
		ModuleWorld f(edition);
		Object *a = f.built("TestMineshaft", 'A', 300.0f, 300.0f), *b = f.built("TestMineshaft", 'A', 300.0f, 700.0f);
		Object *walker = f.unit("TestWalker", 'A', 400.0f, 300.0f);
		f.frames(2);
		REQUIRE(linked(f, a, b));
		AIUpdateInterface *ai = walker->getAIUpdateInterface();
		ai->aiMoveToPosition(Coord3D{ 500.0f, 700.0f, 0.0f }, CMD_FROM_PLAYER);
		f.runUntil([&] { return ai->mover().path() != nullptr; }, 10);
		REQUIRE(ai->mover().path() != nullptr);
		Path *path = new Path();
		path->setWaypointSource(&f.pf());
		const std::pair<Coord3D, int> nodes[] = { { *walker->getPosition(), PathNode::NO_WAYPOINT }, { portalOf(f, a)->pos, MineshaftPortalBehaviour::of(a)->waypoint() },
			{ portalOf(f, b)->pos, MineshaftPortalBehaviour::of(b)->waypoint() }, { Coord3D{ 500.0f, 700.0f, 0.0f }, PathNode::NO_WAYPOINT } };
		for (const auto &n : nodes)
		{
			PathNode *last = path->getLastNode();
			path->appendNode(&n.first, LAYER_GROUND);
			path->getLastNode()->setWaypointID(n.second);
			if (last)
			{
				last->setNextOptimized(path->getLastNode());
			}
		}
		path->markOptimized();
		ai->mover().setPath(path);
		f.runUntil([&] { return !MineshaftPortalBehaviour::of(b)->objectsToExit().empty(); }, 100);
		CHECK(MineshaftPortalBehaviour::of(b)->objectsToExit() == std::vector<ObjectID>{ walker->getID() });
		CHECK(MineshaftPortalBehaviour::of(a)->objectsToExit().empty());
		CHECK(walker->getContainedBy() == nullptr);
		CHECK(ai->currentStateId() == (unsigned)AI_MOVE_TO_POSITION_AND_ENTER);
		CHECK(ai->stateMachine().goalObject() == a);
		f.runUntil([&] { return walker->getContainedBy() != nullptr; }, 100);
		CHECK(walker->getContainedBy() == a);
		f.runUntil([&] { return walker->getContainedBy() == nullptr; }, 10);
		CHECK(walker->getContainedBy() == nullptr);
		CHECK(MineshaftPortalBehaviour::of(b)->objectsToExit().empty());
		CHECK_AT(walker, 300.0f, 700.0f, 0.0f);
	}
}

// ---- saves --------------------------------------------------------------------------------------------------------------------

namespace
{
const std::vector<std::string> kBlocks = { "obfme:TeamFactory", "obfme:Players", "obfme:GameLogic", "obfme:Random", "obfme:Objects", "obfme:UpdateScheduler",
	"obfme:TunnelTracker", "obfme:Combat", "obfme:SellList", "obfme:Experience", "obfme:Invisibility", "obfme:DamageOverTime", "obfme:Partition", "obfme:Emotions",
	"obfme:AIWorld", "obfme:Shroud", "obfme:SkirmishAI", "obfme:Weather" };

std::map<std::string, std::uint32_t> sectionsOf(const GameLogic &logic)
{
	std::vector<GameLogic::StateHashSection> sections;
	logic.computeStateHashBreakdown(sections, nullptr);
	std::map<std::string, std::uint32_t> out;
	for (const GameLogic::StateHashSection &s : sections)
	{
		out[s.name] = s.value;
	}
	return out;
}

// the version byte of the block's own data (after the header, the token, "BLOK" and its end)
int networkBlockVersion(GameLogic &logic)
{
	std::vector<std::uint8_t> bytes;
	logic.gameState().saveBlocks({ "obfme:TunnelTracker" }, bytes);
	return bytes.at(16 + 1 + std::string("obfme:TunnelTracker").size() + 8);
}

// the game `play` made is saved and goes on for `frames`; the save loaded into a new game is the same game: its sections, its own save and every frame after
void savedGameGoesOn(const std::function<void(ModuleWorld &)> &play, int frames, const std::function<void(ModuleWorld &)> &loadedToo)
{
	std::vector<std::uint8_t> stream;
	std::map<std::string, std::uint32_t> before;
	std::vector<std::uint32_t> after;
	{
		ModuleWorld saved;
		play(saved);
		saved.logic->gameState().saveBlocks(kBlocks, stream);
		before = sectionsOf(*saved.logic);
		for (int i = 0; i < frames; ++i)
		{
			saved.frames(1);
			after.push_back(saved.hash());
		}
		CHECK(saved.errors().empty());
	}
	ModuleWorld loaded;
	loaded.logic->gameState().loadBlocks(kBlocks, stream);
	const std::map<std::string, std::uint32_t> sections = sectionsOf(*loaded.logic);
	CHECK(sections.size() == before.size());
	for (const auto &section : before)
	{
		const auto it = sections.find(section.first);
		CHECK_MESSAGE((it != sections.end() && it->second == section.second), section.first);
	}
	std::vector<std::uint8_t> again;
	loaded.logic->gameState().saveBlocks(kBlocks, again);
	CHECK(again == stream);
	loadedToo(loaded);
	std::vector<std::uint32_t> loadedAfter;
	for (int i = 0; i < frames; ++i)
	{
		loaded.frames(1);
		loadedAfter.push_back(loaded.hash());
	}
	CHECK(loadedAfter == after);
	CHECK(loaded.errors().empty());
}
} // namespace

TEST_CASE("bridge cave contain modules: a game without bridges, caves and mineshafts hashes and saves as before")
{
	ModuleWorld f;
	Object *hospital = f.built("TestHospital", 'A', 300.0f, 300.0f);
	f.frames(3);
	CHECK(hospital->getContain()->getContainCount() == 0u);
	const std::map<std::string, std::uint32_t> sections = sectionsOf(*f.logic);
	CHECK(sections.count("caves") == 0);
	CHECK(sections.count("bridges") == 0);
	CHECK(sections.count("mineshafts") == 0);
	CHECK(networkBlockVersion(*f.logic) == 1);
	f.built("TestCave", 'A', 500.0f, 500.0f);
	CHECK(sectionsOf(*f.logic).count("caves") == 1);
	CHECK(networkBlockVersion(*f.logic) == 2);
}

TEST_CASE("bridge: a save with half-built scaffolding and one with a falling bridge go on as the saved game")
{
	savedGameGoesOn(
		[](ModuleWorld &f) {
			Object *bridge = f.bridge();
			f.hit(bridge, 512.0f, nullptr);
			BridgeBehavior::of(bridge)->createScaffolding();
			f.frames(9);
			CHECK(BridgeBehavior::of(bridge)->isScaffoldInMotion());
			CHECK(networkBlockVersion(*f.logic) == 2);
		},
		60,
		[](ModuleWorld &f) {
			REQUIRE(f.logic->bridges().size() == 1);
			const LogicBridge &b = f.logic->bridges().bridges().front();
			CHECK(b.curDamageState == BODY_DAMAGED);
			CHECK(f.logic->bridges().findBridgeAt(Coord3D{ 256.0f, 304.0f, 0.0f }) == &b); // its bounds are made again
			CHECK(BridgeBehavior::of(f.byId(b.bridgeObjectID))->scaffoldIDs().size() == 10);
		});
	savedGameGoesOn(
		[](ModuleWorld &f) {
			Object *bridge = f.bridge();
			f.frames(2);
			bridge->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
			f.frames(1);
		},
		8,
		[](ModuleWorld &f) {
			const Object *bridge = f.byId(f.logic->bridges().bridges().front().bridgeObjectID);
			REQUIRE(bridge);
			CHECK(BridgeBehavior::of(bridge)->deathFrame() == f.logic->getFrame() - 1);
		});
}

TEST_CASE("cave contain: a save with an occupied network goes on as the saved game")
{
	savedGameGoesOn(
		[](ModuleWorld &f) {
			Object *north = f.built("TestCave", 'B', 200.0f, 700.0f);
			f.built("TestCave", 'B', 200.0f, 200.0f);
			REQUIRE(north->getContain()->addToContain(f.unit("TestWalker", 'A', 300.0f, 700.0f)));
			f.frames(3);
		},
		10,
		[](ModuleWorld &f) {
			const std::vector<Object *> caves = f.all("TestCave");
			REQUIRE(caves.size() == 2);
			Object *rider = f.all("TestWalker").at(0);
			CHECK(rider->getContainedBy() == caves[0]);
			CHECK(caves[1]->getContain()->getContainCount() == 1u);
			CHECK(caves[1]->getTeam() == f.teamA());
			CHECK(CaveContain::of(*caves[1])->originalTeamID() == f.teamB()->getID());
		});
}

TEST_CASE("cave contain: deleting a cave without killing it unregisters it from its network and keeps saves loadable")
{
	for (const GameEdition edition : kEditions)
	{
		ModuleWorld f(edition);
		Object *north = f.built("TestCave", 'A', 200.0f, 700.0f);
		Object *south = f.built("TestCave", 'A', 200.0f, 200.0f);
		Object *rider = f.unit("TestWalker", 'A', 300.0f, 700.0f);
		REQUIRE(north->getContain()->addToContain(rider));
		const TunnelTracker *network = CaveContain::of(*north)->tracker();
		REQUIRE(network->tunnelCount() == 2u);
		// destroyObject without kill (NAMED_DELETE / TEAM_DELETE): unregisters north and hands rider off to south
		f.logic->destroyObject(north);
		f.frames(2);
		CHECK(network->tunnelCount() == 1u);
		CHECK(network->tunnelIds() == std::list<ObjectID>{ south->getID() });
		CHECK(rider->getContainedBy() == south);
		// destroyObject on the last cave: unregisters south, clears containedBy, and keeps rider in network
		f.logic->destroyObject(south);
		f.frames(2);
		CHECK(network->tunnelCount() == 0u);
		CHECK(network->tunnelIds().empty());
		CHECK(network->containCount() == 1);
		CHECK(rider->getContainedBy() == nullptr);
		CHECK(f.errors().empty());
	}
	savedGameGoesOn(
		[](ModuleWorld &f) {
			Object *north = f.built("TestCave", 'A', 200.0f, 700.0f);
			f.built("TestCave", 'A', 200.0f, 200.0f);
			REQUIRE(north->getContain()->addToContain(f.unit("TestWalker", 'A', 300.0f, 700.0f)));
			f.logic->destroyObject(north);
			f.frames(2);
		},
		4,
		[](ModuleWorld &f) {
			const std::vector<Object *> caves = f.all("TestCave");
			REQUIRE(caves.size() == 1);
			const TunnelTracker *network = CaveContain::of(*caves[0])->tracker();
			REQUIRE(network);
			CHECK(network->tunnelCount() == 1u);
			CHECK(network->tunnelIds() == std::list<ObjectID>{ caves[0]->getID() });
			CHECK(f.all("TestWalker").at(0)->getContainedBy() == caves[0]);
		});
}

TEST_CASE("cave contain: tryToSetCaveIndex before onBuildComplete does not underflow the old network or double-join on build complete")
{
	for (const GameEdition edition : kEditions)
	{
		ModuleWorld f(edition);
		Object *existing = f.built("TestCave", 'A', 200.0f, 200.0f);
		const TunnelTracker *oldNet = CaveContain::of(*existing)->tracker();
		REQUIRE(oldNet->tunnelCount() == 1u);
		// Spawn a second cave without running onBuildComplete yet
		Object *fresh = f.unit("TestCave", 'A', 200.0f, 700.0f);
		CaveContain *cave = CaveContain::of(*fresh);
		REQUIRE(cave);
		cave->tryToSetCaveIndex(0);
		CHECK(oldNet->tunnelCount() == 1u);
		CHECK(oldNet->tunnelIds() == std::list<ObjectID>{ existing->getID() });
		const TunnelTracker *newNet = cave->tracker();
		REQUIRE(newNet);
		CHECK(newNet->tunnelCount() == 1u);
		CHECK(newNet->tunnelIds() == std::list<ObjectID>{ fresh->getID() });
		// Subsequent onBuildComplete must be a no-op (no duplicate entry or tunnelCount == 2)
		fresh->friend_onBuildComplete();
		CHECK(newNet->tunnelCount() == 1u);
		CHECK(newNet->tunnelIds() == std::list<ObjectID>{ fresh->getID() });
		CHECK(f.errors().empty());
	}
}

TEST_CASE("bridge templates: LiveGame::loadBridgeTemplates fails on RotWK/BFME2 without roads.ini, reports under S-5017 on BFME1, and accepts all 22 BFME1 Bridge fields")
{
	// RotWK mount without roads.ini: fatal error
	{
		ModuleWorld f;
		initest::Fixture fx({ { "Data\\INI\\Default\\SubsystemLegend.ini", "; legend\n" },
			{ "Data\\INI\\Default\\SubsystemLegendExpansion1.ini", "; rotwk\n" } });
		std::string err;
		CHECK_FALSE(LiveGame::loadBridgeTemplates(fx.fsys, *f.logic, &err));
		CHECK_FALSE(err.empty());
	}
	// BFME2 mount without roads.ini: fatal error
	{
		ModuleWorld f(GameEdition::BFME2_106);
		initest::Fixture fx({ { "Data\\INI\\Default\\SubsystemLegend.ini", "; legend\n" },
			{ "Data\\INI\\AwardSystem.ini", "; bfme2\n" } });
		std::string err;
		CHECK_FALSE(LiveGame::loadBridgeTemplates(fx.fsys, *f.logic, &err));
		CHECK_FALSE(err.empty());
	}
	// BFME1 mount without roads.ini: non-fatal, reported under S-5017
	{
		ModuleWorld f;
		initest::Fixture fx({ { "Data\\INI\\Default\\SubsystemLegend.ini", "; bfme1\n" } });
		const size_t stopsBefore = f.logic->report().stops.size();
		std::string err;
		CHECK(LiveGame::loadBridgeTemplates(fx.fsys, *f.logic, &err));
		REQUIRE(f.logic->report().stops.size() == stopsBefore + 1u);
		const std::vector<std::string> &stops = f.logic->report().stops;
		CHECK(std::count_if(stops.begin(), stops.end(), [](const std::string &s) { return s.rfind("[S-5017] BFME1 bridge templates: ", 0) == 0; }) == 1);
	}
	// BFME1 mount with a Bridge block using all 22 fields of BFME1 table 0x01114BF0: loads cleanly with zero new stops
	{
		ModuleWorld f;
		const std::string bfme1Roads =
			"Bridge Bfme1Bridge\n"
			"  BridgeScale = 1.0\n"
			"  ScaffoldObjectName = BridgeScaffold01\n"
			"  ScaffoldSupportObjectName = BridgeScaffoldSupport01\n"
			"  RadarColor = R:128 G:128 B:128\n"
			"  TransitionEffectsHeight = 2.0\n"
			"  NumFXPerType = 1\n"
			"  BridgeModelName = BModel\n"
			"  Texture = BTex.tga\n"
			"  BridgeModelNameDamaged = BModelD\n"
			"  TextureDamaged = BTexD.tga\n"
			"  BridgeModelNameReallyDamaged = BModelR\n"
			"  TextureReallyDamaged = BTexR.tga\n"
			"  BridgeModelNameBroken = BModelB\n"
			"  TextureBroken = BTexB.tga\n"
			"  TowerObjectNameFromLeft = TowerFL\n"
			"  TowerObjectNameFromRight = TowerFR\n"
			"  TowerObjectNameToLeft = TowerTL\n"
			"  TowerObjectNameToRight = TowerTR\n"
			"  DamagedToSound = NoSound\n"
			"  RepairedToSound = NoSound\n"
			"  TransitionToOCL = Transition:Damage ToState:DAMAGED EffectNum:1 OCL:OCL_BridgeRubble\n"
			"  TransitionToFX = Transition:Repair ToState:PRISTINE EffectNum:1 FX:FX_BridgeMended\n"
			"End\n";
		initest::Fixture fx({ { "Data\\INI\\Default\\SubsystemLegend.ini", "; bfme1\n" },
			{ "Data\\INI\\Roads.ini", bfme1Roads } });
		const size_t stopsBefore = f.logic->report().stops.size();
		std::string err;
		REQUIRE_MESSAGE(LiveGame::loadBridgeTemplates(fx.fsys, *f.logic, &err), err);
		CHECK(f.logic->report().stops.size() == stopsBefore);
		const RoadType *loaded = f.logic->bridges().findTemplate("Bfme1Bridge");
		REQUIRE(loaded != nullptr);
		CHECK(loaded->towerObjectName[BRIDGE_TOWER_FROM_LEFT] == "TowerFL");
		CHECK(loaded->towerObjectName[BRIDGE_TOWER_TO_RIGHT] == "TowerTR");
	}
}

TEST_CASE("heal and rider change contain: a save with a patient, a rider and a scuttled vehicle goes on as the saved game")
{
	savedGameGoesOn(
		[](ModuleWorld &f) {
			Object *hospital = f.built("TestHospital", 'A', 300.0f, 300.0f);
			Object *patient = f.unit("TestWalker", 'A', 400.0f, 300.0f);
			patient->getBodyModule()->setInitialHealth(5);
			REQUIRE(hospital->getContain()->addToContain(patient));
			Object *ridden = f.unit("TestBike", 'A', 300.0f, 600.0f), *empty = f.unit("TestBike", 'A', 500.0f, 600.0f);
			REQUIRE(ridden->getContain()->addToContain(f.unit("TestWalker", 'A', 330.0f, 600.0f)));
			Object *rider = f.unit("TestWalker", 'A', 530.0f, 600.0f);
			REQUIRE(empty->getContain()->addToContain(rider));
			f.frames(2);
			empty->getContain()->removeFromContain(rider);
			f.frames(2);
			CHECK_FALSE(empty->isEffectivelyDead());
		},
		12,
		[](ModuleWorld &f) {
			const std::vector<Object *> bikes = f.all("TestBike");
			REQUIRE(bikes.size() == 2);
			CHECK(dynamic_cast<RiderChangeContain *>(bikes[0]->getContain())->friend_getRider() == f.all("TestWalker").at(1));
			CHECK(dynamic_cast<RiderChangeContain *>(bikes[1]->getContain())->scuttledOnFrame() == f.logic->getFrame() - 2);
			CHECK(f.health(f.all("TestWalker").at(0)) == 45.0f);
		});
}

TEST_CASE("mineshaft portal: a save with three linked mineshafts and one left out goes on as the saved game")
{
	savedGameGoesOn(
		[](ModuleWorld &f) {
			for (const Coord2D &p : { Coord2D{ 200.0f, 200.0f }, Coord2D{ 300.0f, 200.0f }, Coord2D{ 200.0f, 700.0f }, Coord2D{ 800.0f, 700.0f } })
			{
				f.built("TestMineshaft", 'A', p.x, p.y);
			}
			f.frames(2);
			f.built("TestMineshaft", 'B', 700.0f, 200.0f);
		},
		10,
		[](ModuleWorld &f) {
			const std::vector<Object *> shafts = f.all("TestMineshaft");
			REQUIRE(shafts.size() == 5);
			CHECK((linked(f, shafts[0], shafts[2]) && linked(f, shafts[0], shafts[3]) && linked(f, shafts[2], shafts[3])));
			CHECK_FALSE(inPathfinder(f, shafts[1]));
			CHECK(MineshaftPortalBehaviour::of(shafts[4])->waypoint() == PathfindWaypoint::NO_ID); // its first update comes after the load
		});
}

// each module's own xfer: what it writes, a fresh module of the same template reads and writes again
TEST_CASE("bridge cave contain modules: a fresh module takes a saved module's whole state; a value out of its range is refused by name")
{
	ModuleWorld f;
	Object *bridge = f.bridge();
	BridgeBehavior::of(bridge)->createScaffolding();
	f.frames(2);
	auto bytesOf = [](BehaviorModule *m) {
		XferSave s;
		m->xfer(s);
		return s.data();
	};
	struct Case
	{
		BehaviorModule *used, *fresh;
	};
	const Case cases[] = {
		{ BridgeBehavior::of(bridge), BridgeBehavior::of(f.make("TestBridge", f.teamA())) },
		{ BridgeTowerBehavior::of(f.tower(bridge, BRIDGE_TOWER_TO_RIGHT)), BridgeTowerBehavior::of(f.make("TestTower", f.teamA())) },
		{ BridgeScaffoldBehavior::of(f.all("TestScaffold").at(2)), BridgeScaffoldBehavior::of(f.make("TestScaffold", f.teamA())) },
	};
	for (const Case &c : cases)
	{
		REQUIRE(c.used);
		REQUIRE(c.fresh);
		const std::vector<std::uint8_t> bytes = bytesOf(c.used);
		CHECK(bytesOf(c.fresh) != bytes);
		XferLoad load(bytes);
		c.fresh->xfer(load);
		CHECK(bytesOf(c.fresh) == bytes);
	}
	std::vector<std::uint8_t> bytes = bytesOf(cases[1].used);
	bytes.back() = 0x7F; // the tower type's high byte
	XferLoad load(bytes);
	CHECK_THROWS_WITH_AS(cases[1].fresh->xfer(load), doctest::Contains("BridgeTowerBehavior tower type"), XferException);
}

TEST_CASE("bridge: a bridge without a roads.ini block still syncs curDamageState and clears bridgeObjectID on delete; invalid scaffold templates leave no orphans")
{
	ModuleWorld f;
	Object *plain = f.make("TestPlainBridge", f.teamA(), INVALID_ID, false);
	const Coord3D pos{ 320.0f, 320.0f, 0.0f };
	plain->setPosition(&pos);
	f.logic->bridges().addLandmarkBridge(*plain);
	REQUIRE(f.logic->bridges().size() == 1u);
	CHECK(f.logic->bridges().bridges().front().curDamageState == BODY_PRISTINE);
	f.hit(plain, 512.0f, nullptr);
	CHECK(f.logic->bridges().bridges().front().curDamageState == BODY_DAMAGED);
	f.logic->destroyObject(plain);
	f.frames(2);
	CHECK(f.logic->bridges().bridges().front().bridgeObjectID == INVALID_ID);

	REQUIRE(f.w
	            .load("Object TestBadScaffold\n  KindOf = IMMOBILE NO_COLLIDE\n  Geometry = CYLINDER\n  GeometryMajorRadius = 16\n  GeometryMinorRadius = 16\n"
	                  "  GeometryHeight = 16\nEnd\n",
	                INI_LOAD_OVERWRITE, "bad_scaffold.ini")
	            .empty());
	RoadTypeIndex badRoads;
	std::string err;
	REQUIRE(TerrainRoads::scanText("Bridge TestBridge\n  ScaffoldObjectName = TestBadScaffold\n  ScaffoldSupportObjectName = TestSupport\n"
	                               "  TowerObjectNameFromLeft = TestTower\n  TowerObjectNameFromRight = TestTower\n"
	                               "  TowerObjectNameToLeft = TestTower\n  TowerObjectNameToRight = TestTower\nEnd\n",
	    badRoads, &err));
	f.logic->bridges().setTemplates(badRoads);
	Object *bridge = f.bridge(320.0f, 640.0f, 8.0f);
	BridgeBehavior *span = BridgeBehavior::of(bridge);
	REQUIRE(span);
	span->createScaffolding();
	CHECK_FALSE(span->isScaffoldPresent());
	CHECK(span->scaffoldIDs().empty());
	CHECK(f.all("TestBadScaffold").empty());
	CHECK(f.all("TestSupport").empty());
	REQUIRE(f.errors().size() == 1u);
	CHECK(f.errors()[0] == "data\\ini\\roads.ini: Bridge TestBridge: the scaffold object 'TestBadScaffold' has no BridgeScaffoldBehavior: the bridge gets no scaffolding");
	span->removeScaffolding();
	CHECK(f.all("TestBadScaffold").empty());

	// A scaffold piece with no geometry or zero height reports a named error instead of falling back to the 0.01 bounding-circle floor or zero height
	REQUIRE(f.w
	            .load("Object TestNoGeomScaffold\n  KindOf = IMMOBILE NO_COLLIDE\n  Behavior = BridgeScaffoldBehavior ModuleTag_Scaf\n  End\nEnd\n"
	                  "Object TestFlatScaffold\n  KindOf = IMMOBILE NO_COLLIDE\n  Geometry = CYLINDER\n  GeometryMajorRadius = 16\n  GeometryMinorRadius = 16\n"
	                  "  GeometryHeight = 0\n  Behavior = BridgeScaffoldBehavior ModuleTag_Scaf\n  End\nEnd\n",
	                INI_LOAD_OVERWRITE, "bad_geom_scaffold.ini")
	            .empty());
	{
		RoadTypeIndex noGeomRoads;
		REQUIRE(TerrainRoads::scanText("Bridge TestBridge\n  ScaffoldObjectName = TestNoGeomScaffold\n  ScaffoldSupportObjectName = TestSupport\n"
		                               "  TowerObjectNameFromLeft = TestTower\n  TowerObjectNameFromRight = TestTower\n"
		                               "  TowerObjectNameToLeft = TestTower\n  TowerObjectNameToRight = TestTower\nEnd\n",
		    noGeomRoads, &err));
		f.logic->bridges().setTemplates(noGeomRoads);
		span->createScaffolding();
		CHECK_FALSE(span->isScaffoldPresent());
		CHECK(f.all("TestNoGeomScaffold").empty());
		REQUIRE(f.errors().size() == 2u);
		CHECK(f.errors()[1] == "data\\ini\\roads.ini: Bridge TestBridge: the scaffold piece 'TestNoGeomScaffold' has no width: the bridge gets no scaffolding");
	}
	{
		RoadTypeIndex flatRoads;
		REQUIRE(TerrainRoads::scanText("Bridge TestBridge\n  ScaffoldObjectName = TestFlatScaffold\n  ScaffoldSupportObjectName = TestSupport\n"
		                               "  TowerObjectNameFromLeft = TestTower\n  TowerObjectNameFromRight = TestTower\n"
		                               "  TowerObjectNameToLeft = TestTower\n  TowerObjectNameToRight = TestTower\nEnd\n",
		    flatRoads, &err));
		f.logic->bridges().setTemplates(flatRoads);
		span->createScaffolding();
		CHECK_FALSE(span->isScaffoldPresent());
		CHECK(f.all("TestFlatScaffold").empty());
		REQUIRE(f.errors().size() == 3u);
		CHECK(f.errors()[2] == "data\\ini\\roads.ini: Bridge TestBridge: the scaffold piece 'TestFlatScaffold' has no height: the bridge gets no scaffolding");
	}

	// A tower template lacking BridgeTowerBehavior/BRIDGE_TOWER or a bridge lacking BridgeBehavior reports a named error instead of silently half-linking
	REQUIRE(f.w
	            .load("Object TestBadTower\n  KindOf = STRUCTURE IMMOBILE\n  Geometry = CYLINDER\n  GeometryMajorRadius = 8\n  GeometryMinorRadius = 8\n"
	                  "  GeometryHeight = 24\n  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 256\n  End\nEnd\n"
	                  "Object TestNoBridgeBehavior\n  KindOf = STRUCTURE IMMOBILE BRIDGE\n  Geometry = BOX\n  GeometryMajorRadius = 64\n  GeometryMinorRadius = 16\n"
	                  "  GeometryHeight = 8\n  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 1024\n  End\nEnd\n",
	                INI_LOAD_OVERWRITE, "bad_bridge_link.ini")
	            .empty());
	RoadTypeIndex badLinkRoads;
	REQUIRE(TerrainRoads::scanText("Bridge TestNoBridgeBehavior\n  TowerObjectNameFromLeft = TestBadTower\n  TowerObjectNameFromRight = TestTower\n"
	                               "  TowerObjectNameToLeft = TestTower\n  TowerObjectNameToRight = TestTower\nEnd\n",
	    badLinkRoads, &err));
	f.logic->bridges().setTemplates(badLinkRoads);
	Object *noBhv = f.make("TestNoBridgeBehavior", f.teamA(), INVALID_ID, false);
	const Coord3D pos2{ 320.0f, 900.0f, 0.0f };
	noBhv->setPosition(&pos2);
	f.logic->bridges().addLandmarkBridge(*noBhv);
	const auto &errs = f.errors();
	CHECK(std::any_of(errs.begin(), errs.end(), [](const std::string &e) { return e.find("TestNoBridgeBehavior has no BridgeBehavior") != std::string::npos; }));
	CHECK(std::any_of(errs.begin(), errs.end(), [](const std::string &e) { return e.find("tower TestBadTower has no BridgeTowerBehavior or KindOf BRIDGE_TOWER") != std::string::npos; }));

	// LogicBridges::xfer rejects a damaged save naming a body-less or nonexistent bridge/tower object
	Object *bodyless = f.make("TestBadScaffold", f.teamA());
	REQUIRE(bodyless->getBodyModule() == nullptr);
	auto makeBridgeBytes = [](ObjectID bridgeId, ObjectID tower0) {
		XferSave s;
		XferVersion v{ 1, 1 };
		s.xferVersion(v);
		std::uint32_t count = 1u;
		s.xferUnsignedInt(&count);
		std::string name = "TestBridge";
		s.xferAsciiString(&name);
		Coord3D zero{ 0.0f, 0.0f, 0.0f };
		for (int i = 0; i < 6; ++i)
		{
			s.xferReal(&zero.x);
			s.xferReal(&zero.y);
			s.xferReal(&zero.z);
		}
		float width = 32.0f;
		s.xferReal(&width);
		std::int32_t state = BODY_PRISTINE;
		s.xferInt(&state);
		s.xferObjectID(&bridgeId);
		ObjectID towers[BRIDGE_MAX_TOWERS] = { tower0, INVALID_ID, INVALID_ID, INVALID_ID };
		for (ObjectID &t : towers)
		{
			s.xferObjectID(&t);
		}
		return s.data();
	};
	{
		const std::vector<std::uint8_t> bad = makeBridgeBytes(bodyless->getID(), INVALID_ID);
		XferLoad l(bad);
		CHECK_THROWS_WITH_AS(f.logic->bridges().xfer(l), doctest::Contains("is not a bridge object with a Body"), XferException);
	}
	{
		const std::vector<std::uint8_t> bad = makeBridgeBytes(bridge->getID(), bodyless->getID());
		XferLoad l(bad);
		CHECK_THROWS_WITH_AS(f.logic->bridges().xfer(l), doctest::Contains("is not a tower object with a Body"), XferException);
	}
	// BridgeBehavior::xfer and BridgeTowerBehavior::xfer also reject snapshots naming a body-less tower or bridge object
	{
		BridgeBehavior *freshSpan = BridgeBehavior::of(f.make("TestBridge", f.teamA()));
		REQUIRE(freshSpan != nullptr);
		XferSave s;
		XferVersion v{ 1, 1 };
		for (int i = 0; i < 5; ++i)
		{
			s.xferVersion(v);
		}
		UnsignedInt next = 0;
		s.xferUnsignedInt(&next);
		ObjectID badTowers[BRIDGE_MAX_TOWERS] = { bodyless->getID(), INVALID_ID, INVALID_ID, INVALID_ID };
		for (ObjectID &t : badTowers)
		{
			s.xferObjectID(&t);
		}
		bool scaf = false;
		s.xferBool(&scaf);
		std::uint32_t scafCount = 0;
		s.xferUnsignedInt(&scafCount);
		UnsignedInt death = 0;
		s.xferUnsignedInt(&death);
		bool resolved = false;
		s.xferBool(&resolved);
		const std::vector<std::uint8_t> bad = s.data();
		XferLoad l(bad);
		CHECK_THROWS_WITH_AS(freshSpan->xfer(l), doctest::Contains("has no Body"), XferException);
	}
	{
		BridgeTowerBehavior *freshTower = BridgeTowerBehavior::of(f.make("TestTower", f.teamA()));
		REQUIRE(freshTower != nullptr);
		XferSave s;
		XferVersion v{ 1, 1 };
		for (int i = 0; i < 4; ++i)
		{
			s.xferVersion(v);
		}
		ObjectID badBridge = bodyless->getID();
		s.xferObjectID(&badBridge);
		std::int32_t type = BRIDGE_TOWER_FROM_LEFT;
		s.xferInt(&type);
		const std::vector<std::uint8_t> bad = s.data();
		XferLoad l(bad);
		CHECK_THROWS_WITH_AS(freshTower->xfer(l), doctest::Contains("has no Body"), XferException);
	}
	// A crafted cave TunnelTracker whose m_tunnelCount disagrees with m_tunnelIds.size() is rejected on load
	{
		ModuleWorld c;
		c.built("TestCave", 'A', 200.0f, 700.0f);
		std::vector<std::uint8_t> bytes;
		c.logic->gameState().saveBlocks({ "obfme:TunnelTracker" }, bytes);
		// Tail layout: u32 m_tunnelCount (4) + u32 nemesis (4) + u32 nemesisFrame (4) + empty bridges (5) + empty mineshafts (5) + "SG_EOF" (7) = 29 bytes
		const size_t countPos = bytes.size() - 29u;
		REQUIRE(bytes.at(countPos) == 1u);
		bytes[countPos] = 2u;
		CHECK_THROWS_WITH_AS(c.logic->gameState().loadBlocks({ "obfme:TunnelTracker" }, bytes),
			doctest::Contains("says it has 2 caves, but lists 1"), XferException);
	}
	// A live bridge whose tower was deleted via destroyObject (NAMED_DELETE) still saves and loads cleanly
	savedGameGoesOn(
		[](ModuleWorld &g) {
			Object *b = g.bridge();
			g.logic->destroyObject(g.tower(b, BRIDGE_TOWER_FROM_LEFT));
			g.frames(2);
		},
		4,
		[](ModuleWorld &g) {
			REQUIRE(g.logic->bridges().size() == 1u);
			const LogicBridge &lb = g.logic->bridges().bridges().front();
			CHECK(g.byId(lb.bridgeObjectID) != nullptr);
			CHECK(g.byId(lb.towerObjectID[BRIDGE_TOWER_FROM_LEFT]) == nullptr);
			CHECK(g.byId(lb.towerObjectID[BRIDGE_TOWER_TO_RIGHT]) != nullptr);
		});
}

TEST_CASE("mineshaft portal: damaged saves fail with named errors and runtime missing waypoints are reported")
{
	// Out-of-range player index, NO_ID sentinel, and duplicate waypoint ID are rejected during MineshaftPortalNetworkManager::xfer
	{
		ModuleWorld f;
		auto makeRaw = [](const std::vector<std::pair<int, std::vector<int>>> &nets) {
			XferSave s;
			XferVersion v{ 1, 1 };
			s.xferVersion(v);
			std::uint32_t count = (std::uint32_t)nets.size();
			s.xferUnsignedInt(&count);
			for (const auto &entry : nets)
			{
				int player = entry.first;
				s.xferInt(&player);
				bool dirty = true;
				s.xferBool(&dirty);
				std::uint32_t n = (std::uint32_t)entry.second.size();
				s.xferUnsignedInt(&n);
				for (int wp : entry.second)
				{
					s.xferInt(&wp);
				}
			}
			return s.data();
		};
		{
			const std::vector<std::uint8_t> raw = makeRaw({ { 99, { 1 } } });
			XferLoad l(raw);
			CHECK_THROWS_WITH_AS(f.logic->mineshafts().xfer(l), doctest::Contains("names player 99"), XferException);
		}
		{
			const std::vector<std::uint8_t> raw = makeRaw({ { 0, { PathfindWaypoint::NO_ID } } });
			XferLoad l(raw);
			CHECK_THROWS_WITH_AS(f.logic->mineshafts().xfer(l), doctest::Contains("invalid waypoint"), XferException);
		}
		{
			const std::vector<std::uint8_t> raw = makeRaw({ { 0, { 7, 7 } } });
			XferLoad l(raw);
			CHECK_THROWS_WITH_AS(f.logic->mineshafts().xfer(l), doctest::Contains("waypoint 7 is listed twice"), XferException);
		}
	}
	// Post-load cross-block validation rejects a mineshaft network naming a waypoint absent from obfme:AIWorld's pathfinder
	{
		std::vector<std::uint8_t> stream;
		int missingWp = PathfindWaypoint::NO_ID;
		{
			ModuleWorld saved;
			Object *a = saved.built("TestMineshaft", 'A', 200.0f, 200.0f);
			saved.built("TestMineshaft", 'A', 400.0f, 200.0f);
			saved.frames(2);
			missingWp = MineshaftPortalBehaviour::of(a)->waypoint();
			REQUIRE(missingWp != PathfindWaypoint::NO_ID);
			// Corrupt the pathfinder by deleting the waypoint directly without unregistering it from the mineshaft network
			saved.pf().destroyWaypoint(missingWp);
			saved.logic->gameState().saveBlocks(kBlocks, stream);
		}
		ModuleWorld loaded;
		CHECK_THROWS_WITH_AS(loaded.logic->gameState().loadBlocks(kBlocks, stream),
			doctest::Contains("which is not a mineshaft waypoint of the snapshot"), XferException);
	}
	// Runtime update() reports a missing waypoint instead of silently skipping it
	{
		ModuleWorld f;
		Object *a = f.built("TestMineshaft", 'A', 200.0f, 200.0f);
		Object *b = f.built("TestMineshaft", 'A', 400.0f, 200.0f);
		f.frames(2);
		const int wpA = MineshaftPortalBehaviour::of(a)->waypoint();
		REQUIRE(wpA != PathfindWaypoint::NO_ID);
		f.pf().destroyWaypoint(wpA);
		// Trigger dirty network update by building a third mineshaft
		f.built("TestMineshaft", 'A', 600.0f, 200.0f);
		f.frames(2);
		REQUIRE(f.errors().size() == 1u);
		CHECK(f.errors()[0].find("mineshaft waypoint " + std::to_string(wpA) + " is not in the pathfinder") != std::string::npos);
		(void)b;
	}
}

// ---- the retail data ----------------------------------------------------------------------------------------------------------

namespace
{
// GenericBridge of data\ini\object\system\system.ini, the only object of either game with one of the seven modules
void checkRetail(RetailObjectWorld &world)
{
	const ThingTemplate *t = world.things().findTemplate("GenericBridge");
	REQUIRE(t);
	const BridgeBehaviorModuleData *d = dataOf<BridgeBehaviorModuleData>(t);
	REQUIRE(d);
	CHECK(d->m_lateralScaffoldSpeed == 20.0f); // 100 a second
	CHECK(d->m_verticalScaffoldSpeed == 14.0f); // 70 a second
	CHECK(d->m_dieFX.empty());
	CHECK(d->m_dieOCL.empty());
}
} // namespace

TEST_CASE("bridge cave contain modules retail: GenericBridge's data in RotWK 2.01 and in BFME2 1.06")
{
	if (hudtest::haveWorld("bridge cave contain modules (RotWK)"))
	{
		checkRetail(*hudtest::shared().world);
	}
	retailtest::Mount *bfme2 = retailtest::bfme2Mount();
	if (!bfme2)
	{
		retailtest::printSkip("bridge cave contain modules (BFME2)");
		return;
	}
	REQUIRE_MESSAGE(bfme2->fs != nullptr, bfme2->error);
	RetailObjectWorld world(*bfme2->fs);
	std::string error;
	REQUIRE_MESSAGE(world.load(&error), error);
	checkRetail(world);
	RoadTypeIndex bfme2Roads;
	REQUIRE_MESSAGE(TerrainRoads::load(*bfme2->fs, bfme2Roads, &error), error);
	CHECK_FALSE(bfme2Roads.byName.empty());
}
