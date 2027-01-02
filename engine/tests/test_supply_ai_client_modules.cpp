// OpenBFME unit tests. GPL-3.0.
// SupplyWarehouseDockUpdate, SupplyWarehouseCripplingBehavior, SupplyTruckAIUpdate, TransportAIUpdate, AssaultTransportAIUpdate, WanderAIUpdate, LaserUpdate,
// RadarMarkerClientUpdate and AnimatedParticleSysBoneClientUpdate. The code of the nine is the same in RotWK 2.01 and BFME2 1.06, so the live cases run in both
// editions. The expected values follow from the INI text below, a logic frame of 200 ms (ceil(ms * 0.005)) and the bodies the module headers cite. Synthetic
// data, but for the cases named "retail".

#include "doctest.h"

#include "CombatTestUtil.h"
#include "FxTestUtil.h"
#include "HudTestUtil.h"
#include "ScriptTestUtil.h"
#include "W3dSynth.h"

#include "Common/GameEdition.h"
#include "Common/Player.h"
#include "Common/ResourceGatheringManager.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameClient/AnimatedParticleSysBoneClientUpdate.h"
#include "GameClient/ClientEvents.h"
#include "GameClient/Drawable.h"
#include "GameClient/DrawableManager.h"
#include "GameClient/FXPlayback.h"
#include "GameClient/GUI/GameTextSource.h"
#include "GameClient/LaserUpdate.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DLaserDraw.h"
#include "GameClient/LiveFX.h"
#include "GameClient/LogicSnapshot.h"
#include "GameClient/MouseoverTooltip.h"
#include "GameClient/Radar.h"
#include "GameClient/RadarMarkerClientUpdate.h"
#include "GameLogic/AI/AIDock.h"
#include "GameLogic/AI/AIGarrisonStates.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Module/AssaultTransportAIUpdate.h"
#include "GameLogic/Module/SupplyTruckAIUpdateModule.h"
#include "GameLogic/Module/SupplyWarehouseCripplingBehavior.h"
#include "GameLogic/Module/SupplyWarehouseDockUpdate.h"
#include "GameLogic/Module/TransportAIUpdate.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/Module/WanderAIUpdate.h"
#include "GameLogic/Module/WorkerAIUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/Object/RetailObjectWorld.h"
#include "GameLogic/ScriptEngine/ScriptActions.h"
#include "GameLogic/System/ShroudManager.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"

#include <algorithm>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace
{
const GameEdition kEditions[] = { GameEdition::RotWK201, GameEdition::BFME2_106 };

// one unit: a small cylinder on feet with 100 health, `modules` its modules
std::string mover(const std::string &name, const std::string &modules, const std::string &kind = "MACHINE SELECTABLE", const std::string &locomotor = "WalkerLoco")
{
	return "Object " + name + "\n"
		   "  KindOf = " + kind + "\n"
		   "  VisionRange = 150\n"
		   "  Geometry = CYLINDER\n"
		   "  GeometryMajorRadius = 8\n"
		   "  GeometryMinorRadius = 8\n"
		   "  GeometryHeight = 20\n"
		   "  Body = ActiveBody ModuleTag_Body\n"
		   "    MaxHealth = 100\n"
		   "  End\n"
		   + modules +
		   "  Behavior = PhysicsBehavior ModuleTag_Physics\n"
		   "  End\n"
		   "  LocomotorSet\n"
		   "    Locomotor = " + locomotor + "\n"
		   "    Condition = SET_NORMAL\n"
		   "    Speed = 55\n"
		   "  End\n"
		   "End\n";
}

// a structure of 40 x 40 with 400 health
std::string building(const std::string &name, const std::string &modules, const std::string &kind = "STRUCTURE IMMOBILE SELECTABLE")
{
	return "Object " + name + "\n"
		   "  KindOf = " + kind + "\n"
		   "  Geometry = BOX\n"
		   "  GeometryMajorRadius = 20\n"
		   "  GeometryMinorRadius = 20\n"
		   "  GeometryHeight = 30\n"
		   "  Body = ActiveBody ModuleTag_Body\n"
		   "    MaxHealth = 400\n"
		   "  End\n"
		   + modules +
		   "End\n";
}

const char kDepotModules[] =
	"  Behavior = SupplyWarehouseCreate ModuleTag_Create\n"
	"  End\n"
	"  Behavior = SupplyWarehouseDockUpdate ModuleTag_Dock\n"
	"    NumberApproachPositions = -1\n"
	"    StartingBoxes = 5\n"
	"  End\n";

const char kCripplingModule[] =
	"  Behavior = SupplyWarehouseCripplingBehavior ModuleTag_Crippling\n"
	"    SelfHealSupression = 1000\n" // 5 frames
	"    SelfHealDelay = 400\n"       // 2 frames
	"    SelfHealAmount = 30\n"
	"  End\n";

const char kCartModule[] =
	"  Behavior = SupplyTruckAIUpdate ModuleTag_AI\n"
	"    MaxBoxes = 2\n"
	"    SupplyCenterActionDelay = 1000\n"   // 5 frames
	"    SupplyWarehouseActionDelay = 401\n" // 2.005 -> 3 frames
	"    SupplyWarehouseScanDistance = 600\n"
	"    HarvestTrees = No\n"
	"    HarvestActivationRange = 25\n"
	"    HarvestPreparationTime = 5000\n"
	"    HarvestActionTime = 3000\n"
	"  End\n";

std::string containModule(const char *statusOfContained)
{
	return std::string("  Behavior = TransportContain ModuleTag_Contain\n"
					   "    Slots = 20\n"
					   "    PassengerFilter = ALL\n"
					   "    ObjectStatusOfContained = ") + statusOfContained + "\n  End\n";
}

std::string supplyObjects()
{
	return std::string("Locomotor FlyerLoco\n"
					   "  Surfaces = AIR\n"
					   "  TurnTime = 500\n"
					   "  Acceleration = 510\n"
					   "  Braking = 510\n"
					   "  Appearance = WINGS\n"
					   "End\n")
		+ building("Depot", std::string(kDepotModules) + kCripplingModule)
		+ building("PlainDepot", "  Behavior = SupplyWarehouseDockUpdate ModuleTag_Dock\n  End\n")
		+ building("EmptyingDepot", "  Behavior = SupplyWarehouseDockUpdate ModuleTag_Dock\n    StartingBoxes = 1\n    DeleteWhenEmpty = Yes\n  End\n")
		+ building("DocklessHut", kCripplingModule)
		+ "Object BodylessHut\n  KindOf = STRUCTURE IMMOBILE\n" + kCripplingModule + "End\n"
		+ building("Market",
			"  Behavior = SupplyCenterCreate ModuleTag_Create\n"
			"  End\n"
			"  Behavior = SupplyCenterDockUpdate ModuleTag_Dock\n"
			"    NumberApproachPositions = -1\n"
			"  End\n")
		+ mover("Cart", kCartModule)
		+ mover("PlainCart", "  Behavior = SupplyTruckAIUpdate ModuleTag_AI\n  End\n")
		+ mover("FlyingCart", kCartModule, "MACHINE SELECTABLE", "FlyerLoco");
}

struct SupplyWorld : combattest::CombatWorld
{
	explicit SupplyWorld(GameEdition edition = GameEdition::RotWK201, const std::string &more = "")
		: combattest::CombatWorld((supplyObjects() + more).c_str())
	{
		logic->setEdition(edition);
		logic->economy().settings().valuePerSupplyBox = 10;
	}
	SupplyWarehouseDockUpdate &depotOf(Object *o)
	{
		auto *d = dynamic_cast<SupplyWarehouseDockUpdate *>(o->findModule("SupplyWarehouseDockUpdate"));
		REQUIRE(d != nullptr);
		return *d;
	}
	SupplyTruckAIUpdate &cartOf(Object *o)
	{
		auto *t = dynamic_cast<SupplyTruckAIUpdate *>(o->getAIUpdateInterface());
		REQUIRE(t != nullptr);
		return *t;
	}
	SupplyWarehouseCripplingBehavior &cripplingOf(Object *o)
	{
		auto *c = dynamic_cast<SupplyWarehouseCripplingBehavior *>(o->findModule("SupplyWarehouseCripplingBehavior"));
		REQUIRE(c != nullptr);
		return *c;
	}
	void hit(Object *o, float amount)
	{
		DamageInfo info;
		info.m_input.m_amount = amount;
		info.m_input.m_damageType = DAMAGE_UNRESISTABLE;
		info.m_input.m_deathType = DEATH_NORMAL;
		o->attemptDamage(info);
	}
	// `docker` stands in the dock's queue, was let in by one dock update and, with `inside`, went in
	void letIn(SupplyWarehouseDockUpdate &dock, Object *docker, bool inside)
	{
		Coord3D pos;
		int index = -1;
		REQUIRE(dock.reserveApproachPosition(*docker, &pos, &index));
		CHECK(index == 0);
		dock.onApproachReached(*docker);
		dock.update();
		REQUIRE(dock.activeDocker() == docker->getID());
		if (inside)
		{
			dock.onEnterReached(*docker);
			REQUIRE(dock.dockerInside());
		}
	}
};

// runs the game until something happens; false when it has not after that many frames
template <class Pred> bool happensIn(combattest::CombatWorld &w, int frames, Pred pred)
{
	w.runUntil(pred, frames);
	return pred();
}

template <class T> std::uint32_t crcOf(const T &m)
{
	StateHasher h;
	m.crc(h);
	return h.value();
}

// what the module wrote before its port: the shell of an update module nobody had ported
template <class T> void loadUpdateShell(T &module)
{
	UnportedUpdateModule shell(module.getObject(), nullptr, MODULEINTERFACE_UPDATE);
	XferSave saved;
	shell.xfer(saved);
	REQUIRE(saved.data().front() == 1);
	XferLoad load(saved.data());
	module.xfer(load);
	CHECK(load.atEnd());
}

// what an AI class wrote while it ran as `base`'s class: that class's module block and, after all the objects, its AI state
void loadAIShell(AIUpdateInterface &module, AIUpdateInterface &base)
{
	XferSave block, state;
	base.xfer(block);
	base.xferAIState(state);
	REQUIRE(block.data().front() == 1);
	XferLoad loadBlock(block.data()), loadState(state.data());
	module.xfer(loadBlock);
	CHECK(loadBlock.atEnd());
	module.xferAIState(loadState);
	CHECK(loadState.atEnd());
}

// both blocks of `from` into `into`, which then writes the same bytes
void roundTripAI(AIUpdateInterface &from, AIUpdateInterface &into)
{
	XferSave block, state;
	from.xfer(block);
	from.xferAIState(state);
	REQUIRE(block.data().front() == 2);
	XferLoad loadBlock(block.data()), loadState(state.data());
	into.xfer(loadBlock);
	CHECK(loadBlock.atEnd());
	into.xferAIState(loadState);
	CHECK(loadState.atEnd());
	XferSave blockAgain, stateAgain;
	into.xfer(blockAgain);
	into.xferAIState(stateAgain);
	CHECK(blockAgain.data() == block.data());
	CHECK(stateAgain.data() == state.data());
	std::vector<std::uint8_t> future = block.data();
	future.front() = 3;
	XferLoad bad(future);
	CHECK_THROWS_AS(into.xfer(bad), XferException);
}

bool hasLine(const std::vector<std::string> &lines, const std::string &line)
{
	return std::find(lines.begin(), lines.end(), line) != lines.end();
}

// the whole game saved, run on for `frames`, loaded and run again: the same game both times
void snapshotRoundTrip(combattest::CombatWorld &w, int frames)
{
	std::string error;
	std::vector<std::uint8_t> saved;
	REQUIRE_MESSAGE(w.logic->saveSnapshot(saved, &error), error);
	const std::uint32_t before = w.hash();
	w.frames(frames);
	const std::uint32_t after = w.hash();
	REQUIRE_MESSAGE(w.logic->loadSnapshot(saved, &error), error);
	CHECK(w.hash() == before);
	w.frames(frames);
	CHECK(w.hash() == after);
}
} // namespace

// ---- the supply warehouse ----------------------------------------------------------------------------------------------------------------------------------

TEST_CASE("supply ai client: the fields and the defaults of the two warehouse modules (RW 0xC60420, 0xC6A15C)")
{
	SupplyWorld w;
	Object *depot = w.unit("Depot", 'A', 300, 300), *plain = w.unit("PlainDepot", 'A', 500, 300);
	const auto &crippling = static_cast<const SupplyWarehouseCripplingBehaviorModuleData &>(*w.cripplingOf(depot).getModuleData());
	CHECK(crippling.m_selfHealSupression == 5u);
	CHECK(crippling.m_selfHealDelay == 2u);
	CHECK(crippling.m_selfHealAmount == 30.0f);
	const SupplyWarehouseCripplingBehaviorModuleData unset;
	CHECK(unset.m_selfHealSupression == 0u);
	CHECK(unset.m_selfHealDelay == 0u);
	CHECK(unset.m_selfHealAmount == 0.0f);

	const auto &dock = static_cast<const SupplyWarehouseDockUpdateModuleData &>(*w.depotOf(depot).getModuleData());
	CHECK(dock.m_startingBoxes == 5);
	CHECK_FALSE(dock.m_deleteWhenEmpty);
	CHECK(dock.m_numberApproachPositions == -1); // the base's own table
	CHECK(w.depotOf(depot).getBoxesStored() == 5);
	const auto &bare = static_cast<const SupplyWarehouseDockUpdateModuleData &>(*w.depotOf(plain).getModuleData());
	CHECK(bare.m_startingBoxes == 1); // BFME2 0x8A7FF0
	CHECK_FALSE(bare.m_deleteWhenEmpty);
	CHECK(w.depotOf(plain).getBoxesStored() == 1);
	CHECK(hasLine(w.logic->report().stops, SupplyWarehouseDockUpdate::supplyStatusStopLine()));
	CHECK(SupplyWarehouseDockUpdate::supplyStatusStopLine().rfind("[S-7801]", 0) == 0);
}

TEST_CASE("supply ai client: each docking action of a warehouse hands over one box, and refuses a full, an unfit and a far docker (RW 0x8AB53D)")
{
	for (GameEdition edition : kEditions)
	{
		CAPTURE(gameEditionName(edition));
		SupplyWorld w(edition);
		Object *depot = w.unit("Depot", 'A', 300, 300), *cart = w.unit("Cart", 'A', 325, 300), *walker = w.unit("Walker", 'A', 300, 325);
		SupplyWarehouseDockUpdate &dock = w.depotOf(depot);
		CHECK(dock.action(*cart, nullptr));
		CHECK(dock.action(*cart, nullptr));
		CHECK(w.cartOf(cart).getNumberBoxes() == 2);
		CHECK(dock.getBoxesStored() == 3);
		CHECK_FALSE(dock.action(*cart, nullptr)); // MaxBoxes 2: the box goes back
		CHECK_FALSE(dock.action(*walker, nullptr)); // carries no supplies
		CHECK(dock.getBoxesStored() == 3);

		// the two bounding circles (28.28 and 8) may be 16 apart, the docker's own diameter: 352 is near enough, 353 is not. The far one is nudged by two
		// whole-number draws and gets no box
		CHECK(dock.action(*w.unit("Cart", 'A', 352, 300), nullptr));
		CHECK(dock.getBoxesStored() == 2);
		Object *far = w.unit("Cart", 'A', 353, 300);
		auto &random = w.logic->random();
		random.clearCallLog();
		random.enableCallLog(true);
		CHECK_FALSE(dock.action(*far, nullptr));
		random.enableCallLog(false);
		REQUIRE(random.callLog().size() == 2);
		for (int i = 0; i < 2; ++i)
		{
			const auto &call = random.callLog()[(size_t)i];
			CHECK(call.file == "SupplyWarehouseDockUpdate.cpp");
			CHECK(call.line == 0x57 + i);
			CHECK(call.lo == -4);
			CHECK(call.hi == 4);
		}
		CHECK(far->getPosition()->x == 353.0f + (float)random.callLog()[0].result);
		CHECK(far->getPosition()->y == 300.0f + (float)random.callLog()[1].result);
		CHECK(w.cartOf(far).getNumberBoxes() == 0);
		CHECK(dock.getBoxesStored() == 2);

		// the last box: the warehouse stays and has nothing more to give, or goes with DeleteWhenEmpty (that action answers no, the box is handed over)
		Object *plain = w.unit("PlainDepot", 'A', 600, 300), *emptying = w.unit("EmptyingDepot", 'A', 600, 500);
		Object *first = w.unit("Cart", 'A', 625, 300), *second = w.unit("Cart", 'A', 625, 500);
		CHECK(w.depotOf(plain).action(*first, nullptr));
		CHECK_FALSE(w.depotOf(plain).action(*first, nullptr));
		CHECK(w.cartOf(first).getNumberBoxes() == 1);
		CHECK_FALSE(plain->isDestroyed());
		CHECK_FALSE(w.depotOf(emptying).action(*second, nullptr));
		CHECK(w.cartOf(second).getNumberBoxes() == 1);
		CHECK(emptying->isDestroyed());
	}
}

TEST_CASE("supply ai client: a warehouse's value is rounded up to whole boxes, by the script action too, and is shown under the pointer (RW 0x8AB64E, 0x7C191A, 0x69F9C0)")
{
	struct Texts : GameTextSource
	{
		bool fetch(const std::string &label, std::u16string &out) const override
		{
			out = label == "TOOLTIP:SupplyWarehouse" ? u" worth %d" : label == "ThingTemplate:Depot" ? u"Depot" : u"?";
			return label == "TOOLTIP:SupplyWarehouse" || label == "ThingTemplate:Depot";
		}
	} texts;
	SupplyWorld w;
	Object *depot = w.unit("Depot", 'B', 300, 300), *walker = w.unit("Walker", 'B', 500, 300);
	SupplyWarehouseDockUpdate &dock = w.depotOf(depot);
	const auto boxesFor = [&dock](int cash) {
		dock.setCashValue(cash);
		return dock.getBoxesStored();
	};
	CHECK(boxesFor(1000) == 100); // ValuePerSupplyBox 10
	CHECK(boxesFor(1001) == 101);
	CHECK(boxesFor(1) == 1);
	CHECK(boxesFor(0) == 0);
	CHECK(boxesFor(-25) == -2); // ceil(-2.5)

	depot->setName("Stock");
	walker->setName("Nobody");
	const auto script = [&w](const char *unit, int value) {
		ScriptActions::execute(w.logic->scriptEngine(), scripttest::act("WAREHOUSE_SET_VALUE", { scripttest::sp(14, unit), scripttest::ip(0, value) }));
	};
	script("Stock", 295);
	CHECK(dock.getBoxesStored() == 30);
	script("Nobody", 50); // no warehouse
	script("NoSuchUnit", 50);
	CHECK(dock.getBoxesStored() == 30);
	CHECK(w.logic->report().errors.empty());

	MouseoverTooltip::Inputs in;
	in.localPlayer = w.playerOf('A');
	ShroudManager shroud(*w.logic); // only what the local player sees has a tooltip
	shroud.init(10.0f, 0u);
	shroud.setExtent(0.0f, 0.0f, 1000.0f, 1000.0f, 10.0f);
	shroud.revealMapForPlayerPermanently(in.localPlayer->getPlayerIndex());
	w.logic->setShroud(&shroud);
	CHECK(MouseoverTooltip::compose(*depot, *w.logic, &texts, in).text == u"Depot worth 300");
	w.logic->setShroud(nullptr);

	w.logic->economy().settings().valuePerSupplyBox = 0;
	dock.setCashValue(40);
	CHECK(dock.getBoxesStored() == 30);
	CHECK(hasLine(w.logic->report().errors, "SupplyWarehouseDockUpdate: 'Depot' cannot hold a value of 40: GameData ValuePerSupplyBox is 0"));
}

TEST_CASE("supply ai client: a hit warehouse heals itself after SelfHealSupression, every SelfHealDelay, and its dock is crippled while it is REALLYDAMAGED "
		  "(RW 0x886D8D, 0x886C76, 0x886DBA)")
{
	for (GameEdition edition : kEditions)
	{
		CAPTURE(gameEditionName(edition));
		SupplyWorld w(edition);
		Object *depot = w.unit("Depot", 'A', 300, 300), *cart = w.unit("Cart", 'A', 325, 300);
		SupplyWarehouseDockUpdate &dock = w.depotOf(depot);
		w.frames(3);
		const auto healths = [&](int frames) {
			std::vector<float> out;
			for (int i = 0; i < frames; ++i)
			{
				w.frames(1);
				out.push_back(w.health(depot));
			}
			return out;
		};
		CHECK(healths(3) == std::vector<float>{ 400.0f, 400.0f, 400.0f });

		// 400 -> 150 is below 40 %: REALLYDAMAGED. Frames are counted from the hit's frame (F): the heals come in the updates of F + 5, F + 7, ...
		const unsigned hitFrame = w.logic->getFrame();
		w.hit(depot, 250.0f);
		CHECK(w.health(depot) == 150.0f);
		CHECK(w.cripplingOf(depot).healingSupressedUntilFrame() == hitFrame + 5);
		CHECK(w.cripplingOf(depot).nextHealingFrame() == hitFrame + 5);
		// nobody is let in while the dock is crippled
		Coord3D pos;
		int index = -1;
		REQUIRE(dock.reserveApproachPosition(*cart, &pos, &index));
		dock.onApproachReached(*cart);
		CHECK(healths(4) == std::vector<float>{ 150.0f, 150.0f, 150.0f, 150.0f });
		CHECK(dock.activeDocker() == INVALID_ID);
		CHECK(healths(5) == std::vector<float>{ 180.0f, 180.0f, 210.0f, 210.0f, 240.0f }); // 180 / 400 is DAMAGED: open again
		CHECK(dock.activeDocker() == cart->getID());

		// a second hit starts the wait again; at full health the healing stops and the module sleeps
		w.hit(depot, 10.0f);
		CHECK(healths(5) == std::vector<float>{ 230.0f, 230.0f, 230.0f, 230.0f, 260.0f });
		w.frames(40);
		CHECK(w.health(depot) == 400.0f);
		CHECK(w.cripplingOf(depot).update() == UPDATE_SLEEP_FOREVER);
		CHECK(w.logic->report().errors.empty());
	}
}

TEST_CASE("supply ai client: a docker inside a warehouse that is crippled dies, a flying one does not, one still outside looks elsewhere (RW 0x8AB6E3)")
{
	for (GameEdition edition : kEditions)
	{
		CAPTURE(gameEditionName(edition));
		SupplyWorld w(edition);
		struct Case
		{
			const char *docker;
			bool inside, dies, wants;
		};
		float y = 200;
		for (const Case &c : { Case{ "Cart", true, true, false }, Case{ "FlyingCart", true, false, false }, Case{ "Cart", false, false, true } })
		{
			CAPTURE(c.docker);
			CAPTURE(c.inside);
			Object *depot = w.unit("Depot", 'A', 300, y), *cart = w.unit(c.docker, 'A', 325, y);
			w.cartOf(cart).aiMoveToPosition(Coord3D{ 700.0f, y, 0.0f }, CMD_FROM_PLAYER);
			w.letIn(w.depotOf(depot), cart, c.inside);
			w.depotOf(depot).setDockCrippled(true);
			CHECK(cart->isEffectivelyDead() == c.dies);
			CHECK(w.cartOf(cart).isForcedIntoWantingState() == c.wants);
			CHECK(w.cartOf(cart).isIdle() == c.wants); // the one inside keeps its order, or is dead
			y += 200;
		}
	}
}

TEST_CASE("supply ai client: the crippling behaviour names an object without a dock or a body, and a truck's gathering manager skips an empty or an enemy warehouse")
{
	SupplyWorld w;
	Object *hut = w.unit("DocklessHut", 'A', 300, 300), *bodyless = w.unit("BodylessHut", 'A', 500, 300);
	w.hit(hut, 300.0f);
	CHECK(hasLine(w.logic->report().errors, "SupplyWarehouseCripplingBehavior: 'DocklessHut' has no dock module to cripple"));
	CHECK(w.cripplingOf(bodyless).update() == UPDATE_SLEEP_FOREVER);
	CHECK(hasLine(w.logic->report().errors, "SupplyWarehouseCripplingBehavior: 'BodylessHut' has no body to heal"));

	Object *cart = w.unit("Cart", 'A', 300, 700), *mine = w.unit("Depot", 'A', 500, 700), *theirs = w.unit("Depot", 'B', 300, 800);
	CHECK(ResourceGatheringManager::canTransferSuppliesAt(cart, mine)); // RW 0x82C66C
	CHECK_FALSE(ResourceGatheringManager::canTransferSuppliesAt(cart, theirs));
	w.depotOf(mine).setCashValue(0);
	CHECK_FALSE(ResourceGatheringManager::canTransferSuppliesAt(cart, mine));
	w.depotOf(mine).setCashValue(-10); // not 0: retail's test is for equality
	CHECK(ResourceGatheringManager::canTransferSuppliesAt(cart, mine));
}

TEST_CASE("supply ai client: the two warehouse modules save version 2 and load the shell they were before (RW 0x8AB451, 0x886E5C)")
{
	SupplyWorld w;
	Object *depot = w.unit("Depot", 'A', 300, 300), *other = w.unit("Depot", 'A', 600, 300), *cart = w.unit("Cart", 'A', 325, 300);
	SupplyWarehouseDockUpdate &dock = w.depotOf(depot), &otherDock = w.depotOf(other);
	SupplyWarehouseCripplingBehavior &crippling = w.cripplingOf(depot), &otherCrippling = w.cripplingOf(other);
	const std::uint32_t freshDock = crcOf(otherDock), freshCrippling = crcOf(otherCrippling);
	w.letIn(dock, cart, true);
	dock.setCashValue(170);
	w.hit(depot, 20.0f);
	CHECK(crcOf(dock) != freshDock);
	CHECK(crcOf(crippling) != freshCrippling);

	XferSave saved;
	dock.xfer(saved);
	crippling.xfer(saved);
	REQUIRE(saved.data().front() == 2);
	XferLoad load(saved.data());
	otherDock.xfer(load);
	otherCrippling.xfer(load);
	CHECK(load.atEnd());
	CHECK(otherDock.getBoxesStored() == 17);
	CHECK(otherDock.activeDocker() == cart->getID());
	CHECK(otherDock.dockerInside());
	CHECK(otherCrippling.nextHealingFrame() == crippling.nextHealingFrame());
	XferSave again;
	otherDock.xfer(again);
	otherCrippling.xfer(again);
	CHECK(again.data() == saved.data());

	std::vector<std::uint8_t> future = saved.data();
	future.front() = 3;
	XferLoad bad(future);
	CHECK_THROWS_AS(otherDock.xfer(bad), XferException);

	loadUpdateShell(dock);
	CHECK(dock.getBoxesStored() == 5); // StartingBoxes
	CHECK(dock.activeDocker() == INVALID_ID);
	loadUpdateShell(crippling);
	CHECK(crippling.healingSupressedUntilFrame() == 0u);
	CHECK(crippling.nextHealingFrame() == 0u);
	// the shell slept for good: the next docker in the queue wakes the dock
	CHECK(dock.friend_getNextCallFrame() == (UnsignedInt)UPDATE_SLEEP_FOREVER);
	Coord3D pos;
	int index = -1;
	REQUIRE(dock.reserveApproachPosition(*cart, &pos, &index));
	dock.onApproachReached(*cart);
	w.frames(2);
	CHECK(dock.activeDocker() == cart->getID());
}

// ---- the supply truck --------------------------------------------------------------------------------------------------------------------------------------

TEST_CASE("supply ai client: the fields and the defaults of a supply truck, and what its supply interface answers (RW 0xC05758, 0xC699A0)")
{
	SupplyWorld w;
	Object *cart = w.unit("Cart", 'A', 300, 300), *plain = w.unit("PlainCart", 'A', 400, 300);
	Object *depot = w.unit("Depot", 'A', 600, 300), *market = w.unit("Market", 'A', 800, 300);
	SupplyTruckAIUpdate &ai = w.cartOf(cart), &bare = w.cartOf(plain);
	CHECK(ai.getMaxBoxes() == 2);
	CHECK(ai.getActionDelayForDock(market) == 5u);
	CHECK(ai.getActionDelayForDock(depot) == 3u);
	CHECK(ai.getActionDelayForDock(plain) == 0u);
	CHECK(ai.getActionDelayForDock(nullptr) == 0u);
	CHECK_FALSE(ai.isHarvestTrees());
	CHECK(ai.getHarvestActivationRange() == 25.0f);
	CHECK(ai.getHarvestPreparationTime() == 25u);
	CHECK(ai.getHarvestActionTime() == 15u);
	CHECK(bare.getMaxBoxes() == 0);
	CHECK(bare.getActionDelayForDock(depot) == 0u);
	CHECK(bare.getWarehouseScanDistance() == 100.0f);
	CHECK_FALSE(bare.isHarvestTrees());
	CHECK(bare.getHarvestActivationRange() == 50.0f);
	CHECK(bare.getHarvestPreparationTime() == 1u); // a worker's defaults are 0
	CHECK(bare.getHarvestActionTime() == 1u);
	CHECK_FALSE(bare.gainOneBox(3)); // MaxBoxes 0
	CHECK_FALSE(bare.loseOneBox());

	// a computer player's truck looks twice as far (RW 0x8AA690); player Bob of the fixture is a computer player
	REQUIRE(w.playerOf('A')->getPlayerType() == PLAYER_HUMAN);
	REQUIRE(w.playerOf('B')->getPlayerType() == PLAYER_COMPUTER);
	CHECK(ai.getWarehouseScanDistance() == 600.0f);
	CHECK(w.cartOf(w.unit("Cart", 'B', 300, 900)).getWarehouseScanDistance() == 1200.0f);

	ai.setCurrentTree(7); // RW 0x9F3A3C: nothing
	CHECK(ai.getCurrentTree() == 0);
	CHECK(ai.isAvailableForSupplying());

	SupplyWorld broken;
	REQUIRE(broken.w.load(mover("OddCart", "  Behavior = SupplyTruckAIUpdate ModuleTag_AI\n    MaxBoxes = many\n  End\n")).empty()); // an AI's fields are read by its module
	CHECK_THROWS_WITH_AS(broken.unit("OddCart", 'A', 300, 300), doctest::Contains("SupplyTruckAIUpdate: MaxBoxes = many is not a value its parser accepts"), std::runtime_error);
}

TEST_CASE("supply ai client: a truck sent to a warehouse fills up, unloads at the supply center for money and goes back on its own, and a saved game goes on the same")
{
	for (GameEdition edition : kEditions)
	{
		CAPTURE(gameEditionName(edition));
		SupplyWorld w(edition);
		Object *depot = w.unit("Depot", 'A', 300, 300), *market = w.unit("Market", 'A', 600, 300), *cart = w.unit("Cart", 'A', 400, 300);
		market->friend_onBuildComplete(); // registers the center with the players
		w.frames(2);
		SupplyTruckAIUpdate &ai = w.cartOf(cart);
		SupplyWarehouseDockUpdate &dock = w.depotOf(depot);
		CHECK(ai.supplyTruckState() == WorkerAIUpdate::ST_IDLE); // it waits for its first order
		CHECK_FALSE(ai.isCurrentlyFerryingSupplies());
		const int cash = w.cash('A');

		ai.aiDock(depot, CMD_FROM_PLAYER);
		CHECK(ai.getPreferredDockID() == depot->getID()); // RW 0x8AA1AC
		w.frames(1);
		CHECK(ai.supplyTruckState() == WorkerAIUpdate::ST_DOCKING);
		CHECK(ai.isCurrentlyFerryingSupplies());
		REQUIRE(happensIn(w, 200, [&] { return ai.getNumberBoxes() == 1; }));
		const unsigned firstBox = w.logic->getFrame();
		REQUIRE(happensIn(w, 200, [&] { return ai.getNumberBoxes() == 2; }));
		CHECK(w.logic->getFrame() - firstBox == 3u); // SupplyWarehouseActionDelay
		CHECK(dock.getBoxesStored() == 3);
		const ObjectID cartId = cart->getID();
		snapshotRoundTrip(w, 20);
		cart = w.byId(cartId); // the load made the objects again
		REQUIRE(cart != nullptr);
		const auto load = [&w] {
			for (Object *o = w.logic->getFirstObject(); o; o = o->getNextObject())
			{
				if (o->getTemplate()->getName() == "Cart")
				{
					return w.cartOf(o).getNumberBoxes();
				}
			}
			return -1;
		};
		REQUIRE(happensIn(w, 400, [&] { return w.cash('A') != cash; }));
		CHECK(w.cash('A') == cash + 20); // two boxes of 10
		CHECK(load() == 0);
		REQUIRE(happensIn(w, 400, [&] { return load() == 2; })); // the second trip
		REQUIRE(happensIn(w, 400, [&] { return w.cash('A') != cash + 20; }));
		CHECK(w.cash('A') == cash + 40);
		REQUIRE(happensIn(w, 600, [&] { return w.cash('A') != cash + 40; }));
		CHECK(w.cash('A') == cash + 50); // the last box
	}
}

TEST_CASE("supply ai client: a player's stop ends a truck's work, and a player's harvest order names the place (RW 0x8AA186, 0x8AA1D7)")
{
	SupplyWorld w;
	Object *depot = w.unit("Depot", 'A', 300, 300), *cart = w.unit("Cart", 'A', 700, 300);
	w.frames(2);
	SupplyTruckAIUpdate &ai = w.cartOf(cart);
	ai.aiDock(depot, CMD_FROM_PLAYER);
	w.frames(2);
	REQUIRE(ai.supplyTruckState() == WorkerAIUpdate::ST_DOCKING);
	// the AI's own stop leaves it looking for the next warehouse; a player's sends it through BUSY, which takes the flag (RW 0x8AA2B8), to IDLE for good
	ai.aiIdle(CMD_FROM_AI);
	CHECK_FALSE(ai.isForcedIntoBusyState());
	w.frames(1);
	CHECK(ai.supplyTruckState() == WorkerAIUpdate::ST_WANTING);
	w.frames(2);
	CHECK(ai.supplyTruckState() == WorkerAIUpdate::ST_DOCKING);
	ai.aiIdle(CMD_FROM_PLAYER);
	CHECK(ai.isForcedIntoBusyState());
	w.frames(1);
	CHECK(ai.supplyTruckState() == WorkerAIUpdate::ST_IDLE);
	CHECK_FALSE(ai.isForcedIntoBusyState());
	w.frames(20);
	CHECK(ai.supplyTruckState() == WorkerAIUpdate::ST_IDLE);
	CHECK(ai.isIdle());

	Coord3D at;
	CHECK_FALSE(ai.getHarvestPosition(at));
	ai.aiHarvest(Coord3D{ 410.0f, 420.0f, 0.0f }, CMD_FROM_AI);
	CHECK_FALSE(ai.getHarvestPosition(at));
	ai.aiHarvest(Coord3D{ 410.0f, 420.0f, 0.0f }, CMD_FROM_PLAYER);
	CHECK(ai.getHarvestPosition(at));
	CHECK(at.x == 410.0f);
	CHECK(at.y == 420.0f);
}

TEST_CASE("supply ai client: a truck saves its boxes and its orders, loads what the base AI wrote for it, and refuses more boxes than it can carry (RW 0x8AA20B)")
{
	SupplyWorld w;
	Object *depot = w.unit("Depot", 'A', 300, 300), *cart = w.unit("Cart", 'A', 325, 300), *other = w.unit("Cart", 'A', 325, 700), *base = w.unit("Dummy", 'A', 600, 600);
	w.frames(2);
	SupplyTruckAIUpdate &ai = w.cartOf(cart), &into = w.cartOf(other);
	ai.aiDock(depot, CMD_FROM_PLAYER);
	w.frames(1);
	REQUIRE(ai.gainOneBox(1));
	REQUIRE(ai.gainOneBox(0));
	ai.setForceWantingState(true);
	roundTripAI(ai, into);
	CHECK(into.getNumberBoxes() == 2);
	CHECK(into.getPreferredDockID() == depot->getID());
	CHECK(into.supplyTruckState() == WorkerAIUpdate::ST_DOCKING);
	CHECK(into.isForcedIntoWantingState());

	loadAIShell(into, *w.aiOf(base));
	CHECK(into.getNumberBoxes() == 0);
	CHECK(into.getPreferredDockID() == INVALID_ID);
	CHECK(into.supplyTruckState() == WorkerAIUpdate::ST_IDLE); // BUSY, left at once: the AI that was loaded is idle
	CHECK_FALSE(into.isForcedIntoWantingState());
	CHECK(into.friend_getNextCallFrame() == w.logic->getFrame() + 1u); // and it does not sleep on as the base's AI did
	roundTripAI(ai, into); // the next save is its own again

	// two boxes into a truck that carries none: refused, and the truck is as it was
	SupplyTruckAIUpdate &bare = w.cartOf(w.unit("PlainCart", 'A', 600, 300));
	XferSave state;
	ai.xferAIState(state);
	const std::uint32_t before = crcOf(bare);
	XferLoad load(state.data());
	CHECK_THROWS_WITH_AS(bare.xferAIState(load), doctest::Contains("supply truck ai: the boxes"), XferException);
	CHECK(crcOf(bare) == before);
}

// ---- the two transports ------------------------------------------------------------------------------------------------------------------------------------

namespace
{
// a soldier that takes one place in a transport, and dies slowly enough to be looked at
std::string soldier(const std::string &name, const std::string &weapon, const std::string &kind = "INFANTRY SELECTABLE CAN_ATTACK")
{
	return mover(name, "  TransportSlotCount = 1\n"
					   "  WeaponSet\n"
					   "    Conditions = None\n"
					   "    Weapon = PRIMARY " + weapon + "\n"
					   "  End\n"
					   "  Behavior = AIUpdateInterface ModuleTag_AI\n"
					   "  End\n", kind);
}

std::string transportObjects()
{
	return "Weapon LobWeapon\n" // one that may be fired at the ground
		   "  AttackRange = 200\n"
		   "  WeaponSpeed = 100\n"
		   "  NoVictimNeeded = Yes\n"
		   "  ProjectileNugget\n"
		   "    ProjectileTemplateName = Arrow\n"
		   "    WarheadTemplateName = BowWarhead\n"
		   "  End\n"
		   "End\n"
		+ soldier("Spearman", "SwordWeapon") + soldier("Bowman", "LobWeapon") + mover("Wagon", "  Behavior = TransportAIUpdate ModuleTag_AI\n  End\n" + containModule("UNSELECTABLE ENCLOSED CAN_ATTACK"))
		+ mover("ShutWagon", "  Behavior = TransportAIUpdate ModuleTag_AI\n  End\n" + containModule("UNSELECTABLE ENCLOSED"))
		+ mover("WarWagon", "  Behavior = AssaultTransportAIUpdate ModuleTag_AI\n    MembersGetHealedAtLifeRatio = 0.5\n    ClearRangeRequiredToContinueAttackMove = 75\n  End\n"
			+ containModule("UNSELECTABLE ENCLOSED")
			+ "  Behavior = SlowDeathBehavior ModuleTag_Death\n    DeathTypes = ALL\n    SinkDelay = 5000\n    SinkRate = 1.0\n    DestructionDelay = 10000\n  End\n")
		+ soldier("Gunner", "LobWeapon", "INFANTRY SELECTABLE CAN_ATTACK PORTABLE_STRUCTURE")
		+ building("Target", "", "STRUCTURE IMMOBILE SELECTABLE")
		+ "Object Crate\n  KindOf = INFANTRY\n  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\nEnd\n";
}

struct TransportWorld : combattest::CombatWorld
{
	explicit TransportWorld(GameEdition edition = GameEdition::RotWK201)
		: combattest::CombatWorld(transportObjects().c_str())
	{
		logic->setEdition(edition);
		combat().setAutoAcquireEnabled(false); // an attack here is one somebody ordered
	}
	Object *aboard(Object *transport, const char *name)
	{
		Object *o = unit(name, 'A', transport->getPosition()->x, transport->getPosition()->y);
		REQUIRE(transport->getContain()->addToContain(o));
		return o;
	}
	AssaultTransportAIUpdate &assaultOf(Object *o)
	{
		auto *a = dynamic_cast<AssaultTransportAIUpdate *>(o->getAIUpdateInterface());
		REQUIRE(a != nullptr);
		return *a;
	}
	unsigned stateOf(Object *o) { return aiOf(o)->aiStateType(); }
};
} // namespace

TEST_CASE("supply ai client: a transport hands a player's or a script's attack order on to everybody who may fire out of it (RW 0x8AC81D, 0x8AC8B6, 0x8AC94F)")
{
	for (GameEdition edition : kEditions)
	{
		CAPTURE(gameEditionName(edition));
		TransportWorld w(edition);
		Object *wagon = w.unit("Wagon", 'A', 300, 300), *shut = w.unit("ShutWagon", 'A', 300, 600), *enemy = w.unit("Dummy", 'B', 400, 300);
		Object *archer = w.aboard(wagon, "Bowman"), *second = w.aboard(wagon, "Bowman"), *enclosed = w.aboard(shut, "Bowman");
		w.aboard(wagon, "Crate"); // no AI: left out
		AIUpdateInterface &ai = *w.aiOf(wagon);
		w.frames(2); // the weapons are loaded

		ai.aiAttackObject(enemy, CMD_FROM_AI);
		CHECK(w.stateOf(archer) == (unsigned)AI_IDLE);
		for (CommandSourceType source : { CMD_FROM_PLAYER, CMD_FROM_SCRIPT })
		{
			CAPTURE((int)source);
			ai.aiAttackObject(enemy, source);
			for (Object *o : { archer, second })
			{
				CHECK(w.stateOf(o) == (unsigned)AI_ATTACK_OBJECT);
				CHECK(w.aiOf(o)->stateMachine().goalObject() == enemy);
				CHECK(w.aiOf(o)->lastCommandSource() == source);
			}
			ai.aiForceAttackObject(enemy, source);
			CHECK(w.stateOf(archer) == (unsigned)AI_FORCE_ATTACK_OBJECT);
			ai.aiAttackPosition(Coord3D{ 350.0f, 300.0f, 0.0f }, 0x7FFFFFFF, source);
			CHECK(w.stateOf(archer) == (unsigned)AI_ATTACK_POSITION);
			CHECK(w.stateOf(second) == (unsigned)AI_ATTACK_POSITION);
		}
		// other orders are the transport's own
		ai.aiMoveToPosition(Coord3D{ 500.0f, 300.0f, 0.0f }, CMD_FROM_PLAYER);
		CHECK(w.stateOf(archer) == (unsigned)AI_ATTACK_POSITION);
		CHECK(w.stateOf(wagon) == (unsigned)AI_MOVE_TO);

		w.aiOf(shut)->aiAttackObject(enemy, CMD_FROM_PLAYER); // ObjectStatusOfContained without CAN_ATTACK
		CHECK(w.stateOf(enclosed) == (unsigned)AI_IDLE);
	}
}

TEST_CASE("supply ai client: a portable structure that is paralyzed or hit by an EMP gets no order from its transport, and a transport saves as its base does")
{
	TransportWorld w;
	Object *wagon = w.unit("Wagon", 'A', 300, 300);
	Object *gunner = w.aboard(wagon, "Gunner"), *archer = w.aboard(wagon, "Bowman");
	for (unsigned disabled : { (unsigned)DISABLED_EMP, (unsigned)DISABLED_PARALYZED })
	{
		CAPTURE(disabled);
		gunner->setDisabled(disabled, w.logic->getFrame() + 50);
		archer->setDisabled(disabled, w.logic->getFrame() + 50); // no PORTABLE_STRUCTURE: it gets the order
		w.aiOf(gunner)->setLastCommandSource(CMD_FROM_AI);
		w.aiOf(archer)->setLastCommandSource(CMD_FROM_AI);
		w.aiOf(wagon)->aiAttackPosition(Coord3D{ 350.0f + (float)disabled, 300.0f, 0.0f }, 0x7FFFFFFF, CMD_FROM_PLAYER); // (the same spot twice is no new order)
		CHECK(w.aiOf(gunner)->lastCommandSource() == CMD_FROM_AI);
		CHECK(w.aiOf(archer)->lastCommandSource() == CMD_FROM_PLAYER);
		gunner->clearDisabled(disabled);
		archer->clearDisabled(disabled);
	}

	Object *other = w.unit("Wagon", 'A', 700, 300), *base = w.unit("Dummy", 'A', 700, 700);
	w.aiOf(wagon)->aiMoveToPosition(Coord3D{ 500.0f, 300.0f, 0.0f }, CMD_FROM_PLAYER);
	w.frames(1);
	roundTripAI(*w.aiOf(wagon), *w.aiOf(other));
	CHECK(w.stateOf(other) == (unsigned)AI_MOVE_TO);
	loadAIShell(*w.aiOf(other), *w.aiOf(base));
	CHECK(w.stateOf(other) == (unsigned)AI_IDLE);
}

TEST_CASE("supply ai client: an assault transport lists who was inside it, and a new occupant joins as a new member (RW 0x892FBB)")
{
	for (GameEdition edition : kEditions)
	{
		CAPTURE(gameEditionName(edition));
		TransportWorld w(edition);
		Object *wagon = w.unit("WarWagon", 'A', 300, 300);
		AssaultTransportAIUpdate &ai = w.assaultOf(wagon);
		Object *healthy = w.aboard(wagon, "Spearman"), *wounded = w.aboard(wagon, "Spearman"), *half = w.aboard(wagon, "Spearman");
		w.aboard(wagon, "Crate");
		wounded->getBodyModule()->setInitialHealth(49);
		half->getBodyModule()->setInitialHealth(50); // 0.5 is not above 0.5
		REQUIRE(w.health(wounded) == 49.0f);
		ai.update();
		REQUIRE(ai.memberCount() == 3);
		const ObjectID ids[] = { healthy->getID(), wounded->getID(), half->getID() };
		for (int i = 0; i < 3; ++i)
		{
			CHECK(ai.member(i).id == ids[i]);
			CHECK(ai.member(i).healing == (i == 1));
			CHECK_FALSE(ai.member(i).isNew);
			CHECK(w.aiOf(w.byId(ids[i]))->isAllowedToChase());
		}
		CHECK(hasLine(w.logic->report().errors, "AssaultTransportAIUpdate: the passenger 'Crate' has no AI to command"));
		CHECK(ai.newOccupantsAreNewMembers());
		Object *late = w.aboard(wagon, "Spearman");
		ai.update();
		REQUIRE(ai.memberCount() == 4);
		CHECK(ai.member(3).id == late->getID());
		CHECK(ai.member(3).isNew);

		// an order of the player's ends the operation: an attack-move keeps its goal
		ai.aiAttackMoveToPosition(Coord3D{ 800.0f, 310.0f, 0.0f }, CMD_FROM_PLAYER);
		CHECK(ai.isAttackMoveOrder());
		CHECK_FALSE(ai.isAttackObjectOrder());
		CHECK(ai.attackMoveGoal().x == 800.0f);
		CHECK(ai.attackMoveGoal().y == 310.0f);
		CHECK(ai.memberCount() == 0);
		CHECK_FALSE(ai.newOccupantsAreNewMembers());
		ai.update(); // everybody inside is a full member again
		REQUIRE(ai.memberCount() == 4);
		CHECK_FALSE(ai.member(3).isNew);

		// ten are as many as it leads
		for (int i = 0; i < 8; ++i)
		{
			w.aboard(wagon, "Spearman");
		}
		ai.update();
		CHECK(ai.memberCount() == AssaultTransportAIUpdate::MAX_MEMBERS);
		CHECK(wagon->getContain()->getContainCount() == 13u);
	}
}

TEST_CASE("supply ai client: an assault transport sends its healthy members at the target, takes the wounded back in and gives a last order when it dies "
		  "(RW 0x8930E4, 0x892D83)")
{
	for (GameEdition edition : kEditions)
	{
		CAPTURE(gameEditionName(edition));
		TransportWorld w(edition);
		Object *wagon = w.unit("WarWagon", 'A', 300, 300), *enemy = w.unit("Target", 'B', 420, 300);
		AssaultTransportAIUpdate &ai = w.assaultOf(wagon);
		Object *a = w.aboard(wagon, "Spearman"), *b = w.aboard(wagon, "Spearman");
		b->getBodyModule()->setInitialHealth(90); // neither healthy nor wounded: it stays in
		ai.aiAttackMoveToPosition(Coord3D{ 800.0f, 300.0f, 0.0f }, CMD_FROM_PLAYER);
		ai.beginAssault(nullptr); // changes nothing
		CHECK(ai.designatedTarget() == INVALID_ID);
		ai.beginAssault(enemy);
		CHECK(ai.designatedTarget() == enemy->getID());
		REQUIRE(happensIn(w, 50, [&] { return !a->getContainedBy(); }));
		REQUIRE(happensIn(w, 50, [&] { return w.stateOf(a) == (unsigned)AI_ATTACK_OBJECT; }));
		CHECK(w.aiOf(a)->stateMachine().goalObject() == enemy);
		CHECK(w.aiOf(a)->lastCommandSource() == CMD_FROM_AI);
		CHECK(b->getContainedBy() == wagon);

		// below MembersGetHealedAtLifeRatio it goes back in, and an idle order calls everybody back
		a->getBodyModule()->setInitialHealth(40);
		ai.update();
		CHECK(w.stateOf(a) == (unsigned)AI_ENTER);
		snapshotRoundTrip(w, 10);
	}
}

TEST_CASE("supply ai client: the members of a dead assault transport carry on with its order, one who took another order leaves the list (RW 0x892D83, 0x892EE7)")
{
	for (GameEdition edition : kEditions)
	{
		CAPTURE(gameEditionName(edition));
		for (bool attacks : { true, false })
		{
			CAPTURE(attacks);
			TransportWorld w(edition);
			Object *wagon = w.unit("WarWagon", 'A', 300, 300), *enemy = w.unit("Target", 'B', 420, 300);
			AssaultTransportAIUpdate &ai = w.assaultOf(wagon);
			Object *a = w.aboard(wagon, "Spearman"), *b = w.aboard(wagon, "Spearman"), *c = w.aboard(wagon, "Spearman");
			if (attacks)
			{
				ai.aiAttackObject(enemy, CMD_FROM_PLAYER);
				CHECK(ai.isAttackObjectOrder());
			}
			else
			{
				ai.aiAttackMoveToPosition(Coord3D{ 800.0f, 300.0f, 0.0f }, CMD_FROM_PLAYER);
			}
			ai.beginAssault(enemy);
			REQUIRE(happensIn(w, 80, [&] { return !a->getContainedBy() && !b->getContainedBy() && !c->getContainedBy(); }));

			w.aiOf(a)->aiMoveToPosition(Coord3D{ 300.0f, 600.0f, 0.0f }, CMD_FROM_PLAYER);
			ai.update();
			REQUIRE(ai.memberCount() == 2);
			CHECK(ai.member(0).id == c->getID()); // the last one took its place
			CHECK(ai.member(1).id == b->getID());
			CHECK_FALSE(w.aiOf(a)->isAllowedToChase());
			CHECK(w.aiOf(b)->isAllowedToChase());

			wagon->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
			REQUIRE(wagon->isEffectivelyDead());
			CHECK(ai.update() == UPDATE_SLEEP_FOREVER);
			for (Object *o : { b, c })
			{
				CHECK(w.aiOf(o)->lastCommandSource() == CMD_FROM_PLAYER);
				CHECK_FALSE(w.aiOf(o)->isAllowedToChase());
				CHECK(w.aiOf(o)->attackMoveActive() == !attacks);
				CHECK((w.stateOf(o) == (unsigned)AI_ATTACK_OBJECT) == attacks);
			}
			CHECK(w.stateOf(a) == (unsigned)AI_MOVE_TO);
		}
	}
}

TEST_CASE("supply ai client: an assault transport that attacks alone stops, and a stop calls its members back in (RW 0x892CAF, 0x892D25)")
{
	TransportWorld w;
	Object *wagon = w.unit("WarWagon", 'A', 300, 300), *enemy = w.unit("Target", 'B', 420, 300);
	AssaultTransportAIUpdate &ai = w.assaultOf(wagon);
	static const unsigned attacking = (unsigned)CombatNames::status("IS_ATTACKING");
	ai.aiMoveToPosition(Coord3D{ 500.0f, 300.0f, 0.0f }, CMD_FROM_PLAYER);
	wagon->setStatus(attacking, true);
	ai.update(); // nobody on the list: pointless
	CHECK(ai.isIdle());
	wagon->setStatus(attacking, false);

	Object *a = w.aboard(wagon, "Spearman");
	ai.aiIdle(CMD_FROM_PLAYER); // a new operation: who is inside now is sent out
	ai.beginAssault(enemy);
	REQUIRE(happensIn(w, 50, [&] { return !a->getContainedBy(); }));
	ai.aiIdle(CMD_FROM_PLAYER);
	CHECK(w.stateOf(a) == (unsigned)AI_ENTER);
	CHECK(w.aiOf(a)->stateMachine().goalObject() == wagon);
	CHECK(ai.memberCount() == 0);
	CHECK(ai.designatedTarget() == INVALID_ID);
}

TEST_CASE("supply ai client: an assault transport saves its members and its order, loads what the base AI wrote for it, and refuses an impossible list (RW 0x892B3C)")
{
	TransportWorld w;
	Object *wagon = w.unit("WarWagon", 'A', 300, 300), *other = w.unit("WarWagon", 'A', 300, 700), *base = w.unit("Dummy", 'A', 700, 700);
	Object *enemy = w.unit("Target", 'B', 420, 300);
	AssaultTransportAIUpdate &ai = w.assaultOf(wagon), &into = w.assaultOf(other);
	Object *a = w.aboard(wagon, "Spearman");
	a->getBodyModule()->setInitialHealth(20);
	ai.aiAttackMoveToPosition(Coord3D{ 800.0f, 310.0f, 5.0f }, CMD_FROM_PLAYER);
	ai.update();
	Object *b = w.aboard(wagon, "Spearman");
	ai.update();
	ai.beginAssault(enemy);
	roundTripAI(ai, into);
	REQUIRE(into.memberCount() == 2);
	CHECK(into.member(0).id == a->getID());
	CHECK(into.member(0).healing);
	CHECK_FALSE(into.member(0).isNew);
	CHECK(into.member(1).id == b->getID());
	CHECK(into.member(1).isNew);
	CHECK(into.designatedTarget() == enemy->getID());
	CHECK(into.isAttackMoveOrder());
	CHECK(into.attackMoveGoal().x == 800.0f);
	CHECK(into.attackMoveGoal().z == 5.0f);
	CHECK(into.newOccupantsAreNewMembers());

	loadAIShell(into, *w.aiOf(base));
	CHECK(into.memberCount() == 0);
	CHECK(into.designatedTarget() == INVALID_ID);
	CHECK_FALSE(into.isAttackMoveOrder());
	CHECK_FALSE(into.newOccupantsAreNewMembers());

	// the member count follows the base's state and one version byte: 11 members, and -1, are refused, and the module is as it was
	XferSave baseState, state;
	w.aiOf(wagon)->AIUpdateInterface::xferAIStateBody(baseState);
	ai.xferAIState(state);
	const size_t at = baseState.data().size() + 1;
	REQUIRE(state.data().at(at) == 2);
	const std::uint32_t before = crcOf(into);
	for (std::uint8_t count : { 11, 255 })
	{
		std::vector<std::uint8_t> bad = state.data();
		bad[at] = count;
		for (size_t i = 1; i < 4; ++i)
		{
			bad[at + i] = count == 255 ? 255 : 0;
		}
		XferLoad load(bad);
		CHECK_THROWS_WITH_AS(into.xferAIState(load), doctest::Contains("assault transport ai: the member count"), XferException);
		CHECK(crcOf(into) == before);
	}
}

// ---- the wanderer ------------------------------------------------------------------------------------------------------------------------------------------

TEST_CASE("supply ai client: a civilian walks to two whole-number draws from where it stands, a wild beast attacks the closest thing it sees (RW 0x8ACAFA)")
{
	const std::string objects = mover("Civilian", "  Behavior = WanderAIUpdate ModuleTag_AI\n  End\n", "INFANTRY SELECTABLE")
		+ mover("ShyCivilian", "  Behavior = WanderAIUpdate ModuleTag_AI\n    WanderDistance = 12\n    Selectable = No\n  End\n", "INFANTRY SELECTABLE")
		+ mover("Wolf", "  Behavior = WanderAIUpdate ModuleTag_AI\n    WildBeast = Yes\n    WanderDistance = 20\n  End\n"
						"  WeaponSet\n    Conditions = None\n    Weapon = PRIMARY SwordWeapon\n  End\n", "INFANTRY SELECTABLE CAN_ATTACK");
	static const unsigned unselectable = (unsigned)CombatNames::status("UNSELECTABLE");
	for (GameEdition edition : kEditions)
	{
		CAPTURE(gameEditionName(edition));
		combattest::CombatWorld w(objects.c_str());
		w.logic->setEdition(edition);
		w.logic->partition().setRegion(0.0f, 0.0f, 1000.0f, 1000.0f);
		auto &random = w.logic->random();
		struct Case
		{
			const char *name;
			int distance, line;
			bool selectable;
		};
		float y = 200;
		for (const Case &c : { Case{ "Civilian", 30, 0x79, true }, Case{ "ShyCivilian", 12, 0x79, false }, Case{ "Wolf", 20, 0x6D, true } })
		{
			CAPTURE(c.name);
			Object *o = w.unit(c.name, 'A', 300, y); // 250 apart: out of the wolf's sight (VisionRange 150)
			y += 250;
			random.clearCallLog();
			random.enableCallLog(true);
			CHECK(o->getAIUpdateInterface()->update() == UPDATE_SLEEP_NONE);
			random.enableCallLog(false);
			std::vector<GameLogicRandom::Call> draws;
			std::copy_if(random.callLog().begin(), random.callLog().end(), std::back_inserter(draws), [](const auto &d) { return d.file == "WanderAIUpdate.cpp"; });
			REQUIRE(draws.size() == 2);
			for (int i = 0; i < 2; ++i)
			{
				CHECK(draws[(size_t)i].line == c.line + i);
				CHECK(draws[(size_t)i].lo == -c.distance);
				CHECK(draws[(size_t)i].hi == c.distance);
			}
			AIUpdateInterface &ai = *o->getAIUpdateInterface();
			CHECK(ai.aiStateType() == (unsigned)AI_MOVE_TO);
			CHECK(ai.lastCommandSource() == CMD_FROM_AI);
			CHECK(ai.stateMachine().goalPosition().x == 300.0f + (float)draws[0].result);
			CHECK(ai.stateMachine().goalPosition().y == y - 250.0f + (float)draws[1].result);
			CHECK(o->testStatus(unselectable) == !c.selectable);
		}

		// the closest one in sight, never itself or a dead one
		Object *wolf = w.unit("Wolf", 'A', 700, 700), *close = w.unit("Dummy", 'B', 740, 700), *dead = w.unit("Swordsman", 'B', 720, 700);
		w.unit("Dummy", 'B', 800, 700);
		w.unit("Dummy", 'B', 700, 860); // 160 away: out of sight
		dead->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
		w.logic->partition().update(); // as at the start of a frame: the units are where they were put
		wolf->getAIUpdateInterface()->update();
		CHECK(wolf->getAIUpdateInterface()->aiStateType() == (unsigned)AI_ATTACK_OBJECT);
		CHECK(wolf->getAIUpdateInterface()->stateMachine().goalObject() == close);

		// nobody asks whose it is: a friend that stands closer is the one it goes for
		Object *pack = w.unit("Wolf", 'A', 300, 860), *friendly = w.unit("Dummy", 'A', 330, 860);
		w.unit("Dummy", 'B', 260, 860);
		w.logic->partition().update();
		pack->getAIUpdateInterface()->update();
		CHECK(pack->getAIUpdateInterface()->aiStateType() == (unsigned)AI_ATTACK_OBJECT);
		CHECK(pack->getAIUpdateInterface()->stateMachine().goalObject() == friendly);
	}
}

TEST_CASE("supply ai client: a wanderer saves its base's state, and loads a civilian saved while AmbientAIUpdate ran it")
{
	const std::string objects = mover("Civilian", "  Behavior = WanderAIUpdate ModuleTag_AI\n    WanderDistance = 25\n  End\n", "INFANTRY SELECTABLE")
		+ mover("Animal", "  Behavior = AnimalAIUpdate ModuleTag_AI\n    WanderPercentage = 0\n  End\n", "INFANTRY SELECTABLE");
	combattest::CombatWorld w(objects.c_str());
	Object *one = w.unit("Civilian", 'A', 300, 300), *two = w.unit("Civilian", 'A', 600, 300), *animal = w.unit("Animal", 'A', 300, 600);
	w.frames(3);
	w.aiOf(one)->aiMoveToPosition(Coord3D{ 800.0f, 800.0f, 0.0f }, CMD_FROM_PLAYER);
	roundTripAI(*w.aiOf(one), *w.aiOf(two));
	CHECK(w.aiOf(two)->stateMachine().goalPosition().x == 800.0f);
	// the animals' class wrote the same two blocks for a civilian
	loadAIShell(*w.aiOf(two), *w.aiOf(animal));
	CHECK(w.aiOf(two)->isIdle());
	roundTripAI(*w.aiOf(one), *w.aiOf(two));
	snapshotRoundTrip(w, 25);
}

// ---- the laser ---------------------------------------------------------------------------------------------------------------------------------------------

namespace
{
const char kLaserObjects[] =
	"Object Beam\n"
	"  ClientUpdate = LaserUpdate ModuleTag_Laser\n"
	"    MuzzleParticleSystem = Flare\n"
	"    TargetParticleSystem = Spark\n"
	"    LaserLifetime = 1000\n" // 30 client frames
	"  End\n"
	"End\n"
	"Object StaffBeam\n"
	"  ClientUpdate = LaserUpdate ModuleTag_Laser\n"
	"    ParentFireBoneName = Staff\n"
	"    ParentFireBoneOnTurret = Yes\n"
	"    TargetParticleSystem = NoSuchSystem\n"
	"    LaserLifetime = 1000\n"
	"  End\n"
	"End\n"
	"Object BareBeam\n"
	"  ClientUpdate = LaserUpdate ModuleTag_Laser\n"
	"  End\n"
	"End\n";

// what the laser asks of the game: two drawables, 1 at (10, 20, 30) with an object of height 40 and 2 at (110, 20, 50) with one of height 100
struct LaserRig : LaserUpdate::Client
{
	objtest::World w;
	fxtest::Sim sim{ fxtest::systemText("Flare", "    Lifetime = 10 10\n    BurstCount = 1 1\n    BurstDelay = 0 0\n", fxtest::kPointOrtho)
		+ fxtest::systemText("Spark", "    Lifetime = 10 10\n    BurstCount = 1 1\n    BurstDelay = 0 0\n", fxtest::kPointOrtho) };
	w3dsynth::MemoryFileSource files;
	WW3DAssetManager assets{ files };
	DrawServices services{ assets, w.modules, W3DLuaDrawScriptHost::Options() };
	std::vector<std::unique_ptr<Drawable>> drawables;
	std::uint32_t frame = 100;
	Coord3D first{ 10.0f, 20.0f, 30.0f }, second{ 110.0f, 20.0f, 50.0f };
	bool secondLives = true, secondObjectLives = true, hasBone = true;
	std::string askedBone;
	bool askedTurret = false;

	LaserRig()
	{
		LaserUpdate::registerClass(w.modules);
		REQUIRE(w.load(kLaserObjects).empty());
	}
	LaserUpdate &make(const char *name)
	{
		const ThingTemplate *tt = w.get(name);
		REQUIRE(tt != nullptr);
		std::vector<ClientEvent::ClientModule> modules(1);
		modules[0].name = "LaserUpdate";
		modules[0].data = tt->getFinalOverride()->moduleList(MODULETYPE_CLIENT_UPDATE).nuggets().at(0).data.get();
		modules[0].resolved = w.modules.findClientModule("LaserUpdate", MODULETYPE_CLIENT_UPDATE);
		REQUIRE(modules[0].resolved.mt != nullptr);
		std::vector<std::string> problems;
		drawables.push_back(std::make_unique<Drawable>(services, tt, (DrawableID)(10 + drawables.size()), INVALID_ID, modules, problems));
		REQUIRE(problems.empty());
		auto *laser = dynamic_cast<LaserUpdate *>(drawables.back()->clientModules().at(0).get());
		REQUIRE(laser != nullptr);
		return *laser;
	}
	std::vector<float> widths(LaserUpdate &laser, int frames)
	{
		std::vector<float> out;
		for (int i = 0; i < frames; ++i)
		{
			++frame;
			out.push_back(laser.clientUpdate(*this) ? laser.widthScalar() : -1.0f);
		}
		return out;
	}
	Coord3D born(FXParticleSystem::ParticleSystemID id) // where the system's next particle appears
	{
		sim.step();
		const auto particles = sim.particles(id);
		REQUIRE(!particles.empty());
		return particles.back()->pos;
	}

	std::uint32_t laserFrame() const override { return frame; }
	FXParticleSystem::ParticleSystemManager &laserParticleSystems() override { return *sim.mgr; }
	const FXParticleSystem::ParticleSystemTemplate *laserParticleTemplate(const std::string &name) override { return sim.store.findTemplate(name); }
	bool laserLogicBone(std::uint32_t, const std::string &bone, bool onTurret, Coord3D &out) override
	{
		askedBone = bone;
		askedTurret = onTurret;
		out = Coord3D{ 1.0f, 2.0f, 3.0f };
		return hasBone;
	}
	bool laserDrawablePosition(std::uint32_t drawable, Coord3D &out) override
	{
		out = drawable == 1 ? first : second;
		return drawable == 1 || (drawable == 2 && secondLives);
	}
	bool laserDrawableBone(std::uint32_t, const std::string &, Coord3D &out) override
	{
		out = Coord3D{ 5.0f, 6.0f, 7.0f };
		return hasBone;
	}
	bool laserObjectHeight(std::uint32_t drawable, float &out) override
	{
		out = drawable == 1 ? 40.0f : 100.0f;
		return drawable == 1 || secondObjectLives;
	}
};

bool same(const Coord3D &a, const Coord3D &b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
} // namespace

TEST_CASE("supply ai client: a laser's fields and defaults (RW 0xC2D890), and its client module is made without a simulation object")
{
	LaserRig r;
	const auto data = [&r](const char *name) -> const LaserUpdateModuleData & { return static_cast<const LaserUpdateModuleData &>(*r.make(name).getModuleData()); };
	CHECK(data("Beam").m_muzzleParticleSystem == "Flare");
	CHECK(data("Beam").m_targetParticleSystem == "Spark");
	CHECK(data("Beam").m_laserLifetime == 1000.0f);
	CHECK(data("StaffBeam").m_parentFireBoneName == "Staff");
	CHECK(data("StaffBeam").m_parentFireBoneOnTurret);
	CHECK(data("BareBeam").m_muzzleParticleSystem.empty());
	CHECK(data("BareBeam").m_targetParticleSystem.empty());
	CHECK(data("BareBeam").m_parentFireBoneName.empty());
	CHECK_FALSE(data("BareBeam").m_parentFireBoneOnTurret);
	CHECK(data("BareBeam").m_laserLifetime == 0.0f);
	CHECK(LaserUpdate::stopLine().rfind("[S-7800]", 0) == 0);

	// the drawable manager gives a drawable without an object its client modules when it is told the factory, and names the gap when it is not
	combattest::CombatWorld world;
	LaserUpdate::registerClass(world.w.modules);
	REQUIRE(world.w.load(kLaserObjects).empty());
	DrawableManager drawables(r.assets, *world.logic);
	const Drawable *made = drawables.createClientDrawable(*world.w.get("Beam"), &world.w.modules);
	REQUIRE(made != nullptr);
	REQUIRE(made->clientModules().size() == 1);
	CHECK(dynamic_cast<LaserUpdate *>(made->clientModules()[0].get()) != nullptr);
	drawables.destroyClientDrawable(made->getID());
	CHECK(drawables.createClientDrawable(*world.w.get("Beam")) == nullptr);
}

TEST_CASE("supply ai client: a laser between two points holds its particle systems at the ends until its lifetime is over (RW 0x7651B1, 0x764E88)")
{
	LaserRig r;
	LaserUpdate &laser = r.make("Beam");
	const Coord3D start{ 0.0f, 10.0f, 20.0f }, end{ 100.0f, 30.0f, 60.0f };
	REQUIRE(laser.initLaser(r, 0, &start, &end));
	W3DLaserDrawModuleData drawData;
	drawData.m_outerBeamWidth = 4.0f;
	W3DLaserDraw draw(drawData);
	CHECK(draw.syncFromUpdate(laser));
	CHECK(draw.templateWidth() == 2.0f);
	CHECK(draw.effectiveWidth() == 2.0f);
	CHECK(draw.state().start.x == start.x);
	CHECK(draw.state().start.y == start.y);
	CHECK(draw.state().start.z == start.z);
	CHECK(draw.state().end.x == end.x);
	CHECK(draw.state().end.y == end.y);
	CHECK(draw.state().end.z == end.z);
	CHECK(draw.state().updateCount == 1u);
	CHECK_FALSE(laser.isDirty());
	CHECK_FALSE(draw.syncFromUpdate(laser));
	CHECK(laser.expiryFrame() == 130u); // 100 + 0.03 * 1000
	CHECK(laser.widthScalar() == 1.0f);
	CHECK_FALSE(laser.isDirty());
	CHECK(same(laser.startPos(), start));
	CHECK(same(laser.endPos(), end));
	CHECK(same(*r.drawables[0]->getPosition(), Coord3D{ 50.0f, 20.0f, 40.0f }));
	CHECK(same(r.born(laser.muzzleSystem()), start));
	CHECK(same(r.born(laser.targetSystem()), end));
	CHECK(r.sim.mgr->savedSystems([](std::uint32_t) { return true; }).empty()); // a load gives no laser back (S-5011): nothing would end them
	CHECK(r.widths(laser, 31) == [] {
		std::vector<float> w(30, 1.0f);
		w.push_back(-1.0f); // the frame above the expiry frame
		return w;
	}());

	// its systems go with it
	const FXParticleSystem::ParticleSystemID muzzle = laser.muzzleSystem(), target = laser.targetSystem();
	r.drawables.clear();
	CHECK(r.sim.mgr->findParticleSystemByID(muzzle)->isDestroyed());
	CHECK(r.sim.mgr->findParticleSystemByID(target)->isDestroyed());

	// no lifetime: one client frame; no start or no end: no laser; an unknown system: none
	LaserUpdate &bare = r.make("BareBeam");
	REQUIRE(bare.initLaser(r, 0, &start, &end));
	CHECK(bare.muzzleSystem() == FXParticleSystem::INVALID_PARTICLE_SYSTEM_ID);
	CHECK(bare.clientUpdate(r));
	CHECK(r.widths(bare, 1) == std::vector<float>{ -1.0f });
	CHECK_FALSE(r.make("BareBeam").initLaser(r, 0, nullptr, &end));
	CHECK_FALSE(r.make("BareBeam").initLaser(r, 0, &start, nullptr));
}

TEST_CASE("supply ai client: a laser widens, narrows and decays over its frames (RW 0x764E88, 0x764C18)")
{
	LaserRig r;
	const Coord3D start{}, end{ 10.0f, 0.0f, 0.0f };
	LaserUpdate &wide = r.make("Beam");
	REQUIRE(wide.initLaser(r, 0, &start, &end, 4));
	CHECK(wide.widthScalar() == 0.0f);
	CHECK(r.widths(wide, 6) == std::vector<float>{ 0.25f, 0.5f, 0.75f, 1.0f, 1.0f, 1.0f });
	LaserUpdate &narrow = r.make("Beam");
	REQUIRE(narrow.initLaser(r, 0, &start, &end, -4));
	CHECK(narrow.widthScalar() == 1.0f);
	CHECK(r.widths(narrow, 4) == std::vector<float>{ 0.75f, 0.5f, 0.25f, -1.0f });
	wide.setDecayFrames(r, 0); // nothing
	CHECK(r.widths(wide, 1) == std::vector<float>{ 1.0f });
	wide.setDecayFrames(r, 2);
	CHECK(r.widths(wide, 2) == std::vector<float>{ 0.5f, -1.0f });
}

TEST_CASE("supply ai client: a laser between two drawables follows them, from a bone or half the height to 0.83 of the height (RW 0x7654A8, 0x764E88)")
{
	LaserRig r;
	LaserUpdate &laser = r.make("Beam");
	REQUIRE(laser.initLaserBetween(r, 77, 1, 2));
	CHECK(same(laser.startPos(), r.first)); // the bare positions until its first client update
	CHECK(same(laser.endPos(), r.second));
	r.second.x = 210.0f;
	CHECK(laser.clientUpdate(r));
	const Coord3D from{ 10.0f, 20.0f, 50.0f }, to{ 210.0f, 20.0f, 50.0f + 100.0f * 0.83f };
	CHECK(same(laser.startPos(), from));
	CHECK(same(laser.endPos(), to));
	CHECK(same(*r.drawables[0]->getPosition(), Coord3D{ 110.0f, 20.0f, (from.z + to.z) * 0.5f }));
	CHECK(same(r.born(laser.muzzleSystem()), from));
	CHECK(same(r.born(laser.targetSystem()), to));
	// an end that is gone: the laser stays where it was
	r.second.x = 400.0f;
	r.secondObjectLives = false;
	CHECK(laser.clientUpdate(r));
	CHECK(same(laser.endPos(), to));
	r.secondLives = false;
	CHECK(laser.clientUpdate(r));
	CHECK(same(laser.endPos(), to));

	// without both drawables nothing starts, and the next client update ends it
	LaserUpdate &alone = r.make("Beam");
	CHECK(alone.initLaserBetween(r, 77, 1, 2));
	CHECK(alone.expiryFrame() == 0u);
	CHECK_FALSE(alone.clientUpdate(r));

	// ParentFireBoneName: the parent object's logic bone at first, the drawable's bone afterwards; a drawable without it gives the origin
	r.secondLives = r.secondObjectLives = true;
	LaserUpdate &staff = r.make("StaffBeam");
	REQUIRE(staff.initLaserBetween(r, 77, 1, 2));
	CHECK(r.askedBone == "Staff");
	CHECK(r.askedTurret);
	CHECK(same(staff.startPos(), Coord3D{ 1.0f, 2.0f, 3.0f }));
	CHECK(same(*r.drawables.back()->getPosition(), Coord3D{ 205.0f, 20.0f, 40.0f })); // halfway between the points given, not from the bone
	CHECK(staff.targetSystem() == FXParticleSystem::INVALID_PARTICLE_SYSTEM_ID);
	CHECK(staff.clientUpdate(r));
	CHECK(same(staff.startPos(), Coord3D{ 5.0f, 6.0f, 7.0f }));
	r.hasBone = false;
	CHECK(staff.clientUpdate(r));
	CHECK(same(staff.startPos(), Coord3D{ 0.0f, 0.0f, 0.0f }));
	CHECK_FALSE(r.make("StaffBeam").initLaserBetween(r, 77, 1, 2)); // RW 0x765292: no laser
	const Coord3D start{ 9.0f, 9.0f, 9.0f };
	LaserUpdate &orphan = r.make("StaffBeam");
	REQUIRE(orphan.initLaser(r, 0, &start, &start)); // no parent: the start given
	CHECK(same(orphan.startPos(), start));
}

TEST_CASE("supply ai client: an FXList's Laser nugget names the two ends, and LaserBackwards turns only the laser to the fallback point (RW 0x5DFC2E, 0x5DFD29)")
{
	struct Call
	{
		std::string name;
		std::uint32_t parent, secondary;
		bool hasPoints;
		Coord3D start, end;
	};
	struct World : FXPlaybackWorld
	{
		std::vector<Call> calls;
		int steps = 0;
		std::uint32_t logicFrame() const override { return 1; }
		float groundHeight(float, float) override { return 0.0f; }
		bool isWater(float, float) override { return false; }
		int shroudStatusAt(const Coord3D &) override { return 0; }
		bool objectShroudedForLocalPlayer(const FXObject &) override { return false; }
		FXParticleSystem::ParticleAttachInfo attachedDrawable(std::uint32_t, const std::string &) override { return {}; }
		FXParticleSystem::ParticleAttachInfo attachedObject(std::uint32_t, const std::string &, int) override { return {}; }
		bool boneWorldMatrix(const FXObject &, const std::string &, Matrix3D &) override { return false; }
		std::vector<FXBoneTransform> boneWorldTransforms(const FXObject &, const std::string &, int, int) override { return {}; }
		bool playSound(const std::string &, const Coord3D *, int) override { return false; }
		int mapWeather() const override { return 0; }
		void clientStep() override { ++steps; }
		bool laser(const std::string &name, const FXObject *parent, const Coord3D *start, const Coord3D *end, const FXObject *secondary) override
		{
			calls.push_back(Call{ name, parent ? parent->objectId() : 0, secondary ? secondary->objectId() : 0, start && end, start ? *start : Coord3D{}, end ? *end : Coord3D{} });
			return true;
		}
	} world;
	struct Seen : FXDummyObject
	{
		bool hasDrawable() const override { return true; }
	} one, two;
	one.id = 5;
	two.id = 6;
	one.pos = Coord3D{ 10.0f, 20.0f, 30.0f };
	initest::Fixture files;
	FXPlayback playback(files.fsys, RandomAlgorithm::RotWK_GameDat_LCG);
	const auto nugget = [](const char *name, const char *backwards) {
		return std::string("FXList ") + name + "\n  Laser\n    LaserName = Beam\n    LaserBackwards = " + backwards
			+ "\n    TargetPositionOffsetFallback = X:0 Y:0 Z:400\n  End\nEnd\n";
	};
	REQUIRE(playback.loadIniText("laser.ini", nugget("Forward", "No") + nugget("Backward", "Yes")).empty());
	playback.setWorld(&world);
	const Coord3D low{ 10.0f, 20.0f, 30.0f }, high{ 10.0f, 20.0f, 430.0f }, other{ 50.0f, 60.0f, 70.0f };
	for (bool backwards : { false, true })
	{
		CAPTURE(backwards);
		const FXList *fx = playback.fxLists().findFXList(backwards ? "Backward" : "Forward");
		REQUIRE(fx != nullptr);
		world.calls.clear();
		fx->doFXPos(playback.services(), playback.fxLists(), &low, nullptr, 0.0f, nullptr);
		fx->doFXPos(playback.services(), playback.fxLists(), &low, nullptr, 0.0f, &other);
		fx->doFXObj(playback.services(), playback.fxLists(), &one, nullptr);
		fx->doFXObj(playback.services(), playback.fxLists(), &one, &two);
		REQUIRE(world.calls.size() == 4);
		for (const Call &c : world.calls)
		{
			CHECK(c.name == "Beam");
		}
		CHECK(same(world.calls[0].start, backwards ? high : low));
		CHECK(same(world.calls[0].end, backwards ? low : high));
		CHECK(world.calls[0].parent == 0u);
		CHECK(same(world.calls[1].start, low)); // two ends given: never turned
		CHECK(same(world.calls[1].end, other));
		CHECK(world.calls[2].parent == 5u);
		CHECK(same(world.calls[2].start, backwards ? high : low));
		CHECK(same(world.calls[2].end, backwards ? low : high));
		CHECK(world.calls[3].parent == 5u);
		CHECK(world.calls[3].secondary == 6u);
		CHECK_FALSE(world.calls[3].hasPoints);
	}
	CHECK(playback.events().empty());
	playback.step();
	CHECK(world.steps == 1);
	playback.setWorld(nullptr);
}

TEST_CASE("supply ai client retail: a laser of each Gandalf template runs in the live game for its lifetime, and changes nothing the simulation hashes")
{
	if (!hudtest::haveWorld("supply ai client laser"))
	{
		return;
	}
	hudtest::SharedWorld &s = hudtest::shared();
	hudtest::Rig rig(s);
	FXPlayback playback(*s.mount->fs, RandomAlgorithm::RotWK_GameDat_LCG);
	REQUIRE(playback.loadRetailData().empty());
	LiveFX fx(*rig.game, playback);
	const auto context = s.world->enterContext();
	const std::uint32_t hash = rig.logic().computeStateHash();
	const size_t drawables = rig.game->drawables().liveCount();
	const Coord3D start{ 1500.0f, 1500.0f, 50.0f }, end{ 1600.0f, 1500.0f, 50.0f };
	struct Case
	{
		const char *name;
		int frames; // 0.03 * LaserLifetime
		bool muzzle, target;
	};
	for (const Case &c : { Case{ "GandalfLaserBeam", 270, true, false }, Case{ "GandalfLightningSword", 30, true, true }, Case{ "GandalfLightningFromAbove", 360, false, true } })
	{
		CAPTURE(c.name);
		CHECK(fx.laser(c.name, nullptr, &start, &end, nullptr));
		REQUIRE(fx.lasers().size() == 1);
		const Drawable *d = rig.game->drawables().find(fx.lasers()[0]);
		REQUIRE(d != nullptr);
		const LaserUpdate *laser = nullptr;
		for (const auto &m : d->clientModules())
		{
			laser = laser ? laser : dynamic_cast<const LaserUpdate *>(m.get());
		}
		REQUIRE(laser != nullptr);
		CHECK((laser->muzzleSystem() != FXParticleSystem::INVALID_PARTICLE_SYSTEM_ID) == c.muzzle);
		CHECK((laser->targetSystem() != FXParticleSystem::INVALID_PARTICLE_SYSTEM_ID) == c.target);
		for (int i = 0; i < c.frames; ++i)
		{
			playback.step();
		}
		CHECK(fx.lasers().size() == 1);
		playback.step();
		CHECK(fx.lasers().empty());
		CHECK(rig.game->drawables().liveCount() == drawables);
	}
	// named, not silent
	CHECK(fx.stats().laserErrors.empty());
	CHECK(fx.laser("NoSuchLaser", nullptr, &start, &end, nullptr));
	CHECK(fx.laser("GondorFighter", nullptr, &start, &end, nullptr));
	CHECK(fx.stats().laserErrors == std::set<std::string>{ "NoSuchLaser: no such template", "GondorFighter: its drawable has no LaserUpdate" });
	CHECK(fx.lasers().empty());
	CHECK(rig.game->drawables().liveCount() == drawables);
	// a laser alive at the end goes with the effects
	CHECK(fx.laser("GandalfLaserBeam", nullptr, &start, &end, nullptr));
	CHECK(rig.logic().computeStateHash() == hash);
}

// ---- the radar marker --------------------------------------------------------------------------------------------------------------------------------------

TEST_CASE("supply ai client: a radar marker is a ping that stands where its drawable is and fades when that goes (RW 0x8CE116, 0x44EDAE)")
{
	const std::string objects =
		"Object Ring\n  KindOf = CRATE\n  ClientUpdate = RadarMarkerClientUpdate ModuleTag_Marker\n    MarkerType = PingOneRing\n  End\nEnd\n"
		"Object Nameless\n  KindOf = CRATE\n  ClientUpdate = RadarMarkerClientUpdate ModuleTag_Marker\n  End\nEnd\n";
	for (GameEdition edition : kEditions)
	{
		CAPTURE(gameEditionName(edition));
		combattest::CombatWorld w(objects.c_str(), 64); // 640 x 640: a radar cell is 5 units
		w.logic->setEdition(edition);
		WorldHeightMap map;
		map.m_width = map.m_height = 65;
		map.m_dataSize = 65 * 65;
		map.m_boundaries = { { 64, 64 } };
		map.m_data.assign(65 * 65, 0);
		const MapChunks chunks; // the terrain keeps it
		TerrainLogic terrain;
		terrain.init(map, chunks);
		w.logic->setTerrain(&terrain);

		ArchiveW3DFileSource source(w.w.fx.fsys);
		WW3DAssetManager assets(source);
		DrawableManager drawables(assets, *w.logic);
		ClientEventRecorder recorder(*w.logic);
		w.logic->setClientHooks(&recorder);
		Object *ring = w.unit("Ring", 'A', 320.0f, 160.0f);
		const std::uint32_t hash = w.hash();
		const auto present = [&] {
			drawables.applyEvents(recorder.take());
			drawables.syncTransforms(*LogicSnapshot::build(*w.logic, nullptr, false, 0), 1.0, false);
		};
		present();

		PinholeView view({ 0, -400, 500 }, { 0, 0, 0 }, 1024, 768, 0.7f);
		InGameUI ui;
		MessageStream stream;
		HudContext ctx{ *w.logic, nullptr, view, ui, stream, nullptr, MouseSettings{} };
		Radar radar(ctx);
		REQUIRE(radar.setupFromTerrain());
		std::vector<Radar::PingCall> calls;
		const auto draw = [&] {
			calls.clear();
			drawables.updateRadarMarkers(radar);
			radar.drawEvents(100, 50, 256, 256, calls);
			return calls.size();
		};
		REQUIRE(draw() == 2);
		CHECK(calls[0].kind == Radar::PingCall::Create);
		CHECK(calls[0].name == "PingOneRing");
		CHECK(calls[1].kind == Radar::PingCall::Move);
		CHECK(calls[1].id == calls[0].id);
		CHECK(calls[1].x == 228.0f); // 320 / 5 = cell 64, two pixels a cell, + 100
		CHECK(calls[1].y == 240.0f); // (127 - 32) * 2 + 50
		CHECK(draw() == 0); // it did not move

		const auto moveTo = [&](float x, float y) {
			const Coord3D p{ x, y, 0.0f };
			ring->setPosition(&p);
			present();
			return draw();
		};
		REQUIRE(moveTo(322.5f, 160.0f) == 1); // not rounded to a cell: half a cell is one pixel
		CHECK(calls[0].x == 229.0f);
		CHECK(moveTo(322.5f, 300.0f) == 0); // only the x is looked at (RW 0x6D5B65)
		REQUIRE(moveTo(-50.0f, 800.0f) == 1); // off the map: its edge
		CHECK(calls[0].x == 100.0f);
		CHECK(calls[0].y == 50.0f);
		CHECK(w.hash() != hash); // the ring moved; the marker itself is no part of the simulation
		const std::uint32_t still = w.hash();
		draw();
		CHECK(w.hash() == still);

		// a second HUD has a radar of its own: the marker is made there too
		Radar again(ctx);
		REQUIRE(again.setupFromTerrain());
		drawables.updateRadarMarkers(again);
		calls.clear();
		again.drawEvents(100, 50, 256, 256, calls);
		REQUIRE(calls.size() == 2);
		CHECK(calls[0].name == "PingOneRing");
		// (the first radar's fades out: its marker is gone)
		calls.clear();
		radar.drawEvents(100, 50, 256, 256, calls);
		REQUIRE(calls.size() == 1);
		CHECK(calls[0].kind == Radar::PingCall::FadeOut);
		CHECK(radar.pings().empty());

		w.logic->destroyObject(ring);
		w.frames(1);
		present();
		drawables.updateRadarMarkers(again);
		calls.clear();
		again.drawEvents(100, 50, 256, 256, calls);
		REQUIRE(calls.size() == 1);
		CHECK(calls[0].kind == Radar::PingCall::FadeOut);
		CHECK(again.pings().empty());

		// MarkerType is "" by default
		w.unit("Nameless", 'A', 100.0f, 100.0f);
		present();
		drawables.updateRadarMarkers(again);
		REQUIRE(again.pings().size() == 1);
		CHECK(again.pings()[0].name.empty());
		w.logic->setClientHooks(nullptr);
		w.logic->setTerrain(nullptr);
	}
}

// ---- the animated bones ------------------------------------------------------------------------------------------------------------------------------------

TEST_CASE("supply ai client retail: with AnimatedParticleSysBoneClientUpdate the first model draw's particle systems follow the bones every frame (RW 0x8CD472)")
{
	if (!hudtest::haveWorld("supply ai client animated bones"))
	{
		return;
	}
	hudtest::SharedWorld &s = hudtest::shared();
	hudtest::Rig rig(s);
	FXPlayback playback(*s.mount->fs, RandomAlgorithm::RotWK_GameDat_LCG);
	REQUIRE(playback.loadRetailData().empty());
	LiveFX fx(*rig.game, playback);
	const auto context = s.world->enterContext();
	std::string err;
	// no retail template has the module. This one's first draw has two systems on BAT_SPINE1 with "FollowBone: no" and no ParticlesAttachedToAnimatedBones: they
	// stay where they were made
	Object *ent = rig.game->createObject("CINE_TrebeardA", rig.index(), Coord3D{ 1500.0f, 1500.0f, 0.0f }, 0.0f, &err);
	REQUIRE_MESSAGE(ent != nullptr, err);
	const auto followed = [&] {
		rig.game->advance(0.2);
		fx.flushPending();
		const auto before = fx.stats().bonesFollowed;
		fx.updateAttachedSystems();
		return fx.stats().bonesFollowed - before;
	};
	followed();
	followed();
	const Drawable *d = rig.game->drawables().findByObject(ent->getID());
	REQUIRE(d != nullptr);
	CHECK_FALSE(AnimatedParticleSysBoneClientUpdate::on(*d));
	CHECK(followed() == 0u);
	AnimatedParticleSysBoneClientUpdateModuleData data;
	auto &modules = const_cast<std::vector<std::unique_ptr<DrawableModule>> &>(d->clientModules());
	modules.push_back(std::make_unique<AnimatedParticleSysBoneClientUpdate>(const_cast<Drawable *>(d), &data));
	CHECK(AnimatedParticleSysBoneClientUpdate::on(*d));
	CHECK(followed() == 2u);
	CHECK(followed() == 2u);
	modules.pop_back();
	CHECK(followed() == 0u);
}

// ---- the retail data ---------------------------------------------------------------------------------------------------------------------------------------

namespace
{
// how many templates of the data have each of the nine modules
std::map<std::string, int> usersOf(const ThingFactory &things)
{
	std::map<std::string, int> out;
	for (const ThingTemplate *tt : things.templates())
	{
		for (const auto &m : tt->getFinalOverride()->moduleList())
		{
			for (const char *name : { "SupplyWarehouseCripplingBehavior", "SupplyWarehouseDockUpdate", "SupplyTruckAIUpdate", "AssaultTransportAIUpdate", "TransportAIUpdate",
					 "WanderAIUpdate", "AnimatedParticleSysBoneClientUpdate", "LaserUpdate", "RadarMarkerClientUpdate" })
			{
				out[name] += m.first == name ? 1 : 0;
			}
		}
	}
	return out;
}

const std::string &markerOf(const ThingFactory &things, const std::string &name)
{
	const ThingTemplate *tt = things.findTemplate(name);
	REQUIRE_MESSAGE(tt != nullptr, name);
	const auto &nuggets = tt->getFinalOverride()->moduleList(MODULETYPE_CLIENT_UPDATE).nuggets();
	const auto it = std::find_if(nuggets.begin(), nuggets.end(), [](const auto &n) { return n.name == "RadarMarkerClientUpdate"; });
	REQUIRE(it != nuggets.end());
	return dynamic_cast<const RadarMarkerClientUpdateModuleData &>(*it->data).m_markerType;
}

std::map<std::string, int> expectedUsers(int markers)
{
	return { { "SupplyWarehouseCripplingBehavior", 0 }, { "SupplyWarehouseDockUpdate", 0 }, { "SupplyTruckAIUpdate", 0 }, { "AssaultTransportAIUpdate", 0 },
		{ "TransportAIUpdate", 0 }, { "WanderAIUpdate", 0 }, { "AnimatedParticleSysBoneClientUpdate", 0 }, { "LaserUpdate", 3 }, { "RadarMarkerClientUpdate", markers } };
}
} // namespace

TEST_CASE("supply ai client retail: RotWK's templates use LaserUpdate three times and RadarMarkerClientUpdate on its nine crates, and none of the other seven")
{
	if (!hudtest::haveWorld("supply ai client RotWK templates"))
	{
		return;
	}
	const ThingFactory &things = hudtest::shared().world->things();
	CHECK(usersOf(things) == expectedUsers(9));
	CHECK(markerOf(things, "TheDroppedRing") == "PingOneRing");
	CHECK(markerOf(things, "PalantirShard") == "PingBeacon");
	for (int i = 1; i <= 7; ++i)
	{
		CHECK(markerOf(things, "PalantirShard0" + std::to_string(i)) == "PingBeacon");
	}
}

TEST_CASE("supply ai client retail: BFME2's templates use LaserUpdate three times and RadarMarkerClientUpdate on the dropped ring, and none of the other seven")
{
	retailtest::Mount *mount = retailtest::bfme2Mount();
	if (!mount)
	{
		retailtest::printSkip("supply ai client BFME2 templates");
		return;
	}
	REQUIRE_MESSAGE(mount->fs, mount->error);
	RetailObjectWorld world(*mount->fs);
	std::string error;
	REQUIRE_MESSAGE(world.load(&error), error);
	CHECK(usersOf(world.things()) == expectedUsers(1));
	CHECK(markerOf(world.things(), "TheDroppedRing") == "PingOneRing");
}

TEST_CASE("supply ai client retail: the dropped ring shows on a live game's minimap")
{
	if (!hudtest::haveWorld("supply ai client dropped ring"))
	{
		return;
	}
	hudtest::SharedWorld &s = hudtest::shared();
	hudtest::Rig rig(s);
	const auto context = s.world->enterContext();
	Object *ring = rig.make("TheDroppedRing", 1500.0f, 1500.0f);
	REQUIRE(ring != nullptr);
	rig.frame(2);
	Radar radar(rig.input->context());
	REQUIRE(radar.setupFromTerrain());
	rig.game->drawables().updateRadarMarkers(radar);
	std::vector<Radar::PingCall> calls;
	radar.drawEvents(0, 0, 128, 128, calls);
	REQUIRE(calls.size() == 2);
	CHECK(calls[0].name == "PingOneRing");
	float maxX = 0, maxY = 0;
	REQUIRE(rig.logic().terrain()->getLargestExtent(maxX, maxY));
	CHECK(calls[1].x == ring->getPosition()->x / (maxX / 128.0f));
	CHECK(calls[1].y == 127.0f - ring->getPosition()->y / (maxY / 128.0f));
}
