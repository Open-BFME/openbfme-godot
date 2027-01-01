// OpenBFME unit tests: what castles and structures do differently in BFME2 1.06 and RotWK 2.01 (GameLogic/StructureEditionRules.h, docs/EDITIONS.md).
//
// Read in both game.dat files; each test runs the same scene under both editions, and on BFME1 data, which keeps RotWK's rules (docs/BFME1.md, S-5017):
//   * a horde whose last man has left a building with a rally point: RotWK orders it there at once (RW 0x8A3D23 .. 0x8A3D32); BFME2 lets it stand until its
//     men have walked to their places and orders it then (BFME2 0x8A065C .. 0x8A0665, 0x89ABEB .. 0x89AC28);
//   * buildObjectNow completes a KindOf HORDE object without its producer in RotWK only (RW 0x7979D4 .. 0x797A02; BFME2 0x795511);
//   * the command set slots BuildAssistant scans: 33 (RW 0x793D8E, 0x7950E2) / 32 (BFME2 0x7919CB, 0x792C81);
//   * the computer's gate: RotWK closes it when no ally is in its box (RW 0x8B4DA6), BFME2 only with an enemy in it as well (BFME2 0x8B0C9E);
//   * Object::teleportTo idles the AI as a player's order in RotWK unless the object is leaving a factory (RW 0x696EE3 .. 0x696EF7), in BFME2 always as the
//     AI's (BFME2 0x69668B).
// No game files are needed.

#include "doctest.h"
#include "CombatTestUtil.h"

#include "Common/GameEdition.h"
#include "Common/BuildAssistant.h"
#include "Common/Player.h"
#include "Common/Team.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameClient/ControlBarCommands.h"
#include "GameLogic/AI/AICommandSink.h"
#include "GameLogic/AI/AIStateMachine.h"
#include "GameLogic/BuildAssistantSell.h"
#include "GameLogic/Construction.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/GateModules.h"
#include "GameLogic/Module/HordeAIUpdate.h"
#include "GameLogic/Module/QueueProductionExitUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SkirmishAI/SkirmishAIData.h"
#include "GameLogic/SkirmishAI/SkirmishAIManager.h"
#include "GameLogic/StructureEditionRules.h"
#include "GameLogic/WallSpan.h"

#include <string>
#include <vector>

namespace
{
const char kStructureObjects[] =
	// three men in one rank, made by the barracks or by InitialPayload
	"Object CspHorde\n"
	"  KindOf = HORDE MELEE_HORDE SELECTABLE\n"
	"  Geometry = BOX\n  GeometryMajorRadius = 20\n  GeometryMinorRadius = 30\n  GeometryHeight = 20\n"
	"  Body = ImmortalBody ModuleTag_Body\n    MaxHealth = 1\n  End\n"
	"  Behavior = HordeAIUpdate ModuleTag_AI\n  End\n"
	"  Behavior = HordeContain ModuleTag_Contain\n"
	"    RankInfo = RankNumber:1 UnitType:Swordsman Position:X:10 Y:0 Position:X:10 Y:20 Position:X:10 Y:-20\n"
	"    InitialPayload = Swordsman 3\n"
	"  End\n"
	"  LocomotorSet\n    Locomotor = HordeLoco\n    Condition = SET_NORMAL\n    Speed = 50\n  End\n"
	"End\n"
	"Object CspBarracks\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE\n"
	"  Geometry = CYLINDER\n  GeometryMajorRadius = 10\n  GeometryMinorRadius = 10\n  GeometryHeight = 10\n"
	"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 1000\n  End\n"
	"  Behavior = QueueProductionExitUpdate ModuleTag_Q\n"
	"    UnitCreatePoint = X:0.0 Y:0.0 Z:0.0\n    NaturalRallyPoint = X:60.0 Y:0.0 Z:0.0\n    ExitDelay = 400\n    UseReturnToFormation = No\n"
	"  End\n"
	"End\n"
	// the same with the men returned to formation by the building (the default)
	"Object CspRange\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE\n"
	"  Geometry = CYLINDER\n  GeometryMajorRadius = 10\n  GeometryMinorRadius = 10\n  GeometryHeight = 10\n"
	"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 1000\n  End\n"
	"  Behavior = QueueProductionExitUpdate ModuleTag_Q\n"
	"    UnitCreatePoint = X:0.0 Y:0.0 Z:0.0\n    NaturalRallyPoint = X:60.0 Y:0.0 Z:0.0\n    ExitDelay = 400\n"
	"  End\n"
	"End\n"
	"Object CspLastSlotHall\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE\n  CommandSet = CspLastSlotSet\n"
	"  Geometry = CYLINDER\n  GeometryMajorRadius = 10\n  GeometryMinorRadius = 10\n  GeometryHeight = 10\n"
	"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 1000\n  End\n"
	"End\n"
	"ChildObject CspSlot32Hall CspLastSlotHall\n  CommandSet = CspSlot32Set\nEnd\n"
	"ChildObject CspOffer33Hall CspLastSlotHall\n  CommandSet = CspOffer33Set\nEnd\n"
	"ChildObject CspOffer32Hall CspLastSlotHall\n  CommandSet = CspOffer32Set\nEnd\n"
	// a gate the computer runs: open at the start, its box 100 x 100
	"Object CspGate\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE\n"
	"  Geometry = BOX\n  GeometryMajorRadius = 15\n  GeometryMinorRadius = 5\n  GeometryHeight = 20\n"
	"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 2000\n  End\n"
	"  Behavior = GateOpenAndCloseBehavior ModuleTag_Gate\n    OpenByDefault = Yes\n    ResetTimeInMilliseconds = 400\n    PercentOpenForPathing = 50\n  End\n"
	"  Behavior = AIGateUpdate ModuleTag_AIGate\n    TriggerWidthX = 100\n    TriggerWidthY = 100\n  End\n"
	"End\n";

const char kStructureCommands[] =
	"CommandButton Command_CspSell\n  Command = SELL\nEnd\n"
	"CommandButton Command_CspMan\n  Command = UNIT_BUILD\n  Object = Swordsman\nEnd\n"
	"CommandSet CspLastSlotSet\n  33 = Command_CspSell\nEnd\n"
	"CommandSet CspSlot32Set\n  32 = Command_CspSell\nEnd\n"
	"CommandSet CspOffer33Set\n  33 = Command_CspMan\nEnd\n"
	"CommandSet CspOffer32Set\n  32 = Command_CspMan\nEnd\n";

const unsigned kLeavingFactory = 0x5A; // IS_LEAVING_FACTORY in both games (RW 0x89E38A, BFME2 0x89ABCA)

struct StructureWorld : combattest::CombatWorld
{
	CommandStore buttons;
	CommandStore *savedButtons;
	SkirmishAIStore aiStore{ w.keys };

	explicit StructureWorld(GameEdition edition, bool bfme1 = false)
		: combattest::CombatWorld("", 100, bfme1)
		, savedButtons(TheCommandStore)
	{
		logic->setEdition(edition);
		TheCommandStore = &buttons;
		buttons.setThingFactory(&w.things);
		w.fx.env.blocks.registerBlock("CommandButton", [](INI *ini) { CommandStore::parseCommandButtonDefinitionGlobal(ini); });
		w.fx.env.blocks.registerBlock("CommandSet", [](INI *ini) { CommandStore::parseCommandSetDefinitionGlobal(ini); });
		GateModules::registerAll(w.modules);
		for (const char *text : { kStructureObjects, kStructureCommands })
		{
			const std::string err = w.load(text, INI_LOAD_OVERWRITE, "structures.ini");
			REQUIRE_MESSAGE(err.empty(), err);
		}
		combat().setAutoAcquireEnabled(false);
		frames(2);
	}
	~StructureWorld()
	{
		logic->reset();
		logic->skirmishAI().setStore(nullptr);
		TheCommandStore = savedButtons;
	}
	const ThingTemplate &tmpl(const char *name)
	{
		const ThingTemplate *t = w.get(name);
		REQUIRE_MESSAGE(t, name);
		return *t;
	}
	template <class T> static T &module(Object *o, const char *name)
	{
		REQUIRE(o != nullptr);
		T *m = dynamic_cast<T *>(o->findModule(name));
		REQUIRE_MESSAGE(m != nullptr, name);
		return *m;
	}
	static HordeAIUpdate &hordeAI(Object *horde)
	{
		HordeAIUpdate *ai = dynamic_cast<HordeAIUpdate *>(horde->getAIUpdateInterface());
		REQUIRE(ai != nullptr);
		return *ai;
	}
	// Bob becomes a skirmish AI (the one AIGateUpdate asks for, RW 0x6A950B / BFME2 0x6A8AB1)
	void computer()
	{
		INIEnvironment env;
		aiStore.registerBlocks(env.blocks);
		INI ini(env);
		const std::string text = "SkirmishAIData\nEnd\n";
		ini.loadMemory("skirmishaidata.ini", std::vector<std::uint8_t>(text.begin(), text.end()), INI_LOAD_OVERWRITE);
		logic->skirmishAI().setStore(&aiStore);
		Player *bob = playerOf('B');
		bob->setPlayerType(PLAYER_COMPUTER, true);
		bob->setSkirmishDifficulty(0);
		REQUIRE(logic->skirmishAI().newGame(true) == 1);
		REQUIRE(logic->skirmishAI().findAI(bob->getPlayerIndex()) != nullptr);
	}
};

// a barracks at (305, 405) with its rally point far to the east has just let the last of a horde's three men out. As ProductionUpdate does, everything it makes
// IS_LEAVING_FACTORY (RW 0x8A28D8)
struct RallyScene
{
	StructureWorld f;
	Coord3D rally{ 805.0f, 405.0f, 0.0f };
	Object *horde = nullptr;
	Coord3D stand{ 0.0f, 0.0f, 0.0f }; // where the horde was put, in front of the door

	explicit RallyScene(GameEdition edition, bool bfme1 = false, const char *building = "CspBarracks")
		: f(edition, bfme1)
	{
		Object *barracks = f.unit(building, 'A', 305.0f, 405.0f);
		QueueProductionExitUpdate &exit = f.module<QueueProductionExitUpdate>(barracks, "QueueProductionExitUpdate");
		exit.setRallyPoint(&rally);
		const auto leave = [&](const char *name) {
			f.logic->setPendingProducer(barracks->getID());
			Object *o = f.make(name, f.teamA());
			REQUIRE(o != nullptr);
			o->setStatus(kLeavingFactory, true);
			exit.exitObjectViaDoor(o, DOOR_1);
			return o;
		};
		horde = leave("CspHorde");
		REQUIRE(f.membersOf(horde).empty()); // it has a producer: no InitialPayload
		for (int i = 0; i < 3; ++i)
		{
			leave("Swordsman");
			f.frames(2);
		}
		REQUIRE(f.membersOf(horde).size() == 3u);
		stand = *horde->getPosition();
		f.logic->aiCommands().clearRecorded();
		exit.releaseLastExit();
	}
	// a man has not reached his place in front of the door yet: fresh out of it (IS_LEAVING_FACTORY) or walking there
	bool anyManOnTheWay()
	{
		static const int moving = AIUpdateInterface::modelConditionBit("MOVING");
		for (const Object *m : f.membersOf(horde))
		{
			if (m->testStatus(kLeavingFactory) || m->testModelCondition(moving))
			{
				return true;
			}
		}
		return false;
	}
	size_t moveOrders() const
	{
		size_t n = 0;
		for (const AICommand &c : f.logic->aiCommands().issued())
		{
			if (c.type == AICMD_MOVE_TO_POSITION && c.object == horde->getID())
			{
				++n;
				REQUIRE(c.path.size() == 1u);
				CHECK(c.path[0].x == rally.x);
				CHECK(c.path[0].y == rally.y);
				CHECK(c.source == CMD_FROM_AI);
			}
		}
		return n;
	}
	// the stored rally point is still there: the horde has not taken it (slot 0x248, RW 0x86BD98 / BFME2 0x868C7B)
	bool hordeStillWaits() { return f.hordeAI(horde).storedRallyPoint() != nullptr; }
	bool standsAtDoor() const { return horde->getPosition()->x == stand.x && horde->getPosition()->y == stand.y; }
	bool marching() const { return horde->getAIUpdateInterface()->currentStateId() == AI_MOVE_TO; }
};
} // namespace

TEST_CASE("castles and structures: the edition rules (StructureEditionRules.h)")
{
	using namespace StructureEditionRules;
	const GameEdition rotwk = GameEdition::RotWK201, bfme2 = GameEdition::BFME2_106;
	CHECK(hordeMarchesToRallyAtOnce(rotwk));
	CHECK_FALSE(hordeMarchesToRallyAtOnce(bfme2));
	CHECK(buildCompletesHordeWithoutProducer(rotwk));
	CHECK_FALSE(buildCompletesHordeWithoutProducer(bfme2));
	CHECK(commandSetSlots(rotwk, 33) == 33);
	CHECK(commandSetSlots(rotwk, 64) == 64); // a mod's engine feature widens RotWK's scan (ModEngineFeature::EdainUnchainedCommandSetLimit)
	CHECK(commandSetSlots(bfme2, 33) == 32);
	CHECK(commandSetSlots(bfme2, 64) == 32);
	CHECK(aiGateClosesWithoutEnemy(rotwk));
	CHECK_FALSE(aiGateClosesWithoutEnemy(bfme2));
	CHECK_FALSE(teleportIdleIsAlwaysTheAIs(rotwk));
	CHECK(teleportIdleIsAlwaysTheAIs(bfme2));
}

TEST_CASE("castles and structures: RotWK and BFME1 send a produced horde to the rally point while its men still walk out (RW 0x8A3D23 .. 0x8A3D32)")
{
	for (bool bfme1 : { false, true })
	{
		for (const char *building : { "CspBarracks", "CspRange" })
		{
			CAPTURE(bfme1);
			CAPTURE(building);
			RallyScene s(GameEdition::RotWK201, bfme1, building);
			CHECK(s.anyManOnTheWay());
			CHECK(s.moveOrders() == 1u);
			CHECK(s.marching());
			CHECK_FALSE(s.hordeStillWaits());
			CHECK_FALSE(s.horde->testStatus(kLeavingFactory)); // the order took it off the horde (RW 0x89E243 .. 0x89E256)
		}
	}
}

TEST_CASE("castles and structures: a BFME2 horde waits at the door until its men stand in their places, then marches (BFME2 0x8A0665, 0x89ABEB .. 0x89AC28)")
{
	RallyScene s(GameEdition::BFME2_106);
	REQUIRE(s.anyManOnTheWay());
	CHECK(s.moveOrders() == 0u); // no order from the building
	CHECK(s.hordeStillWaits());
	CHECK_FALSE(s.marching());
	int waited = 0;
	bool onTheWay = true;
	while (s.hordeStillWaits() && waited < 400)
	{
		CHECK_FALSE(s.marching());
		CHECK(s.standsAtDoor());
		onTheWay = s.anyManOnTheWay();
		s.f.frames(1);
		++waited;
	}
	CHECK(waited == 7); // the frames the last man needs to his place
	CHECK_FALSE(onTheWay); // every man stood in his place when the horde took the point
	CHECK_FALSE(s.horde->testStatus(kLeavingFactory));
	CHECK(s.marching());
	CHECK(s.f.hordeAI(s.horde).lastCommandSource() == CMD_FROM_AI); // BFME2 0x89AC1A: source 2
	CHECK(s.moveOrders() == 0u); // the horde's own AI gave it
	s.f.frames(200);
	CHECK_FALSE(s.marching());

	// both games end at the same place
	RallyScene r(GameEdition::RotWK201);
	r.f.frames(waited + 200);
	CHECK_FALSE(r.marching());
	CHECK(s.horde->getPosition()->x == r.horde->getPosition()->x);
	CHECK(s.horde->getPosition()->y == r.horde->getPosition()->y);

	// a building that returns the men to formation itself leaves none to wait for: the horde goes once the last man has his place, still walking
	RallyScene range(GameEdition::BFME2_106, false, "CspRange");
	CHECK(range.moveOrders() == 0u);
	REQUIRE(range.hordeStillWaits());
	int quick = 0;
	while (range.hordeStillWaits() && quick < 400)
	{
		onTheWay = range.anyManOnTheWay();
		range.f.frames(1);
		++quick;
	}
	CHECK(onTheWay);
	CHECK(quick == 1);
	CHECK(range.marching());
}

TEST_CASE("castles and structures: an order given to the waiting BFME2 horde wins over the stored rally point (BFME2 0x89AA83 .. 0x89AA96)")
{
	RallyScene s(GameEdition::BFME2_106);
	REQUIRE(s.hordeStillWaits());
	const Coord3D away{ 405.0f, 805.0f, 0.0f };
	s.f.aiOf(s.horde)->aiMoveToPosition(away, CMD_FROM_PLAYER);
	CHECK_FALSE(s.horde->testStatus(kLeavingFactory)); // any such order clears it, and only a leaving horde takes the stored point
	CHECK_FALSE(s.hordeStillWaits());
	s.f.frames(400);
	CHECK_FALSE(s.marching());

	// it ends exactly where the same order ends without a rally point
	RallyScene r(GameEdition::BFME2_106);
	r.f.hordeAI(r.horde).storeRallyPoint(away, true);
	s.f.aiOf(r.horde)->aiMoveToPosition(away, CMD_FROM_PLAYER);
	r.f.frames(400);
	CHECK(s.horde->getPosition()->x == r.horde->getPosition()->x);
	CHECK(s.horde->getPosition()->y == r.horde->getPosition()->y);
	CHECK(s.horde->getPosition()->y != s.stand.y);
}

TEST_CASE("castles and structures: the stored rally point is hashed and saved; a loaded BFME2 horde marches in the same frame")
{
	RallyScene a(GameEdition::BFME2_106), b(GameEdition::BFME2_106);
	REQUIRE(a.hordeStillWaits());
	CHECK(a.f.hash() == b.f.hash());

	XferSave out;
	a.f.hordeAI(a.horde).xferAIState(out);
	b.f.hordeAI(b.horde).storeRallyPoint(Coord3D{ 1.0f, 2.0f, 3.0f }, false);
	CHECK(a.f.hash() != b.f.hash());
	XferLoad in(out.data());
	b.f.hordeAI(b.horde).xferAIState(in);
	CHECK(in.atEnd());
	REQUIRE(b.hordeStillWaits());
	CHECK(b.f.hordeAI(b.horde).storedRallyPoint()->x == a.rally.x);
	CHECK(b.f.hordeAI(b.horde).storedRallyPoint()->y == a.rally.y);
	CHECK(b.f.hordeAI(b.horde).storedRallyPoint()->z == a.rally.z);
	CHECK(a.f.hash() == b.f.hash());
	for (int i = 0; i < 200; ++i)
	{
		a.f.frames(1);
		b.f.frames(1);
		REQUIRE(a.marching() == b.marching());
		REQUIRE(a.f.hash() == b.f.hash());
	}
	CHECK_FALSE(b.hordeStillWaits());

	// RotWK's horde stores none (its building gives the order), so its state and its hash are what they were
	RallyScene r(GameEdition::RotWK201);
	HordeAIUpdate &rai = r.f.hordeAI(r.horde);
	CHECK(rai.storedRallyPoint() == nullptr);
	XferSave plain, with;
	rai.xferAIState(plain);
	rai.storeRallyPoint(r.rally, true);
	rai.xferAIState(with);
	CHECK(with.data().size() == plain.data().size() + 14u); // two flags and a point, written only by a horde that has one: RotWK's saves are unchanged
	XferLoad older(plain.data());
	rai.xferAIState(older);
	CHECK(older.atEnd());
	CHECK(rai.storedRallyPoint() == nullptr);
}

TEST_CASE("castles and structures: buildObjectNow fills a horde built by someone in RotWK, not in BFME2 (RW 0x7979D4 .. 0x797A02; BFME2 0x795511)")
{
	for (GameEdition e : { GameEdition::RotWK201, GameEdition::BFME2_106 })
	{
		CAPTURE((int)e);
		StructureWorld f(e);
		Object *builder = f.unit("Swordsman", 'A', 205.0f, 205.0f);
		REQUIRE(builder != nullptr);
		Player *owner = f.playerOf('A');
		Object *horde = Construction::buildObjectNow(*f.logic, builder, f.tmpl("CspHorde"), Coord3D{ 505.0f, 505.0f, 0.0f }, 0.0f, *owner);
		REQUIRE(horde != nullptr);
		CHECK(f.membersOf(horde).size() == (e == GameEdition::RotWK201 ? 3u : 0u));
		CHECK(horde->getProducerID() == builder->getID());
		// without a builder there is no producer to hide: the payload comes in both games
		Object *alone = Construction::buildObjectNow(*f.logic, nullptr, f.tmpl("CspHorde"), Coord3D{ 505.0f, 805.0f, 0.0f }, 0.0f, *owner);
		REQUIRE(alone != nullptr);
		CHECK(f.membersOf(alone).size() == 3u);
	}
}

TEST_CASE("castles and structures: BuildAssistant scans 33 command set slots in RotWK and 32 in BFME2 (RW 0x793D8E, 0x7950E2; BFME2 0x7919CB, 0x792C81)")
{
	for (GameEdition e : { GameEdition::RotWK201, GameEdition::BFME2_106 })
	{
		const bool rotwk = e == GameEdition::RotWK201;
		CAPTURE(rotwk);
		StructureWorld f(e);
		const auto sells = [&](const char *name, float x) {
			Object *o = f.unit(name, 'A', x, 305.0f);
			REQUIRE(o != nullptr);
			const auto before = f.logic->sellList().stats().sold;
			f.logic->sellList().sellObject(o);
			return f.logic->sellList().stats().sold - before;
		};
		CHECK(sells("CspSlot32Hall", 205.0f) == 1u);
		CHECK(sells("CspLastSlotHall", 305.0f) == (rotwk ? 1u : 0u));
		const auto offers = [&](const char *name, float x) {
			Object *o = f.unit(name, 'A', x, 605.0f);
			REQUIRE(o != nullptr);
			return BuildAssistant::isInProducersCommandSet(*o, &f.tmpl("Swordsman"), -1);
		};
		CHECK(offers("CspOffer32Hall", 205.0f));
		CHECK(offers("CspOffer33Hall", 305.0f) == rotwk);
	}
}

TEST_CASE("castles and structures: the computer's open gate closes with nobody near in RotWK, only for an enemy in BFME2 (RW 0x8B4DA6; BFME2 0x8B0C9E)")
{
	for (GameEdition e : { GameEdition::RotWK201, GameEdition::BFME2_106 })
	{
		const bool rotwk = e == GameEdition::RotWK201;
		CAPTURE(rotwk);
		StructureWorld f(e);
		f.computer();
		f.playerOf('A')->setPlayerRelationship(f.playerOf('B'), ENEMIES);
		f.playerOf('B')->setPlayerRelationship(f.playerOf('A'), ENEMIES);
		Object *gate = f.unit("CspGate", 'B', 505.0f, 505.0f);
		REQUIRE(gate != nullptr);
		GateOpenAndCloseBehavior &door = f.module<GateOpenAndCloseBehavior>(gate, "GateOpenAndCloseBehavior");
		AIGateUpdate &ai = f.module<AIGateUpdate>(gate, "AIGateUpdate");
		f.frames(20);
		REQUIRE(ai.triggerIndex() == 0);
		REQUIRE(ai.alliesInside() == 0);
		REQUIRE(ai.enemiesInside() == 0);
		CHECK(door.state() == (rotwk ? GateOpenAndCloseBehavior::CLOSED : GateOpenAndCloseBehavior::OPEN));

		// an enemy comes into the box: both are shut
		Object *enemy = f.unit("Swordsman", 'A', 505.0f, 205.0f);
		const auto put = [&](Object *o, float x, float y) {
			Coord3D p{ x, y, 0.0f };
			o->setPosition(&p);
			p.x += 3.0f; // the triggers are told at a move to another integer cell (RW 0x69264D)
			o->setPosition(&p);
		};
		put(enemy, 505.0f, 480.0f);
		f.frames(20);
		REQUIRE(ai.enemiesInside() == 1);
		CHECK(door.state() == GateOpenAndCloseBehavior::CLOSED);

		// one of the computer's own units as well: both open
		Object *friendly = f.unit("Swordsman", 'B', 205.0f, 505.0f);
		put(friendly, 505.0f, 530.0f);
		f.frames(20);
		REQUIRE(ai.alliesInside() == 1);
		CHECK(door.state() == GateOpenAndCloseBehavior::OPEN);

		// it leaves with the enemy still there: both shut. The enemy leaves too: BFME2 keeps the gate shut, for an open gate is what the rule is about
		put(friendly, 205.0f, 505.0f);
		f.frames(20);
		REQUIRE(ai.alliesInside() == 0);
		CHECK(door.state() == GateOpenAndCloseBehavior::CLOSED);
		put(enemy, 505.0f, 205.0f);
		f.frames(20);
		REQUIRE(ai.enemiesInside() == 0);
		CHECK(door.state() == GateOpenAndCloseBehavior::CLOSED);
	}
}

TEST_CASE("castles and structures: teleportTo idles the AI as a player's order in RotWK, as the AI's in BFME2 (RW 0x696EE3 .. 0x696EF7; BFME2 0x69668B)")
{
	for (GameEdition e : { GameEdition::RotWK201, GameEdition::BFME2_106 })
	{
		const bool rotwk = e == GameEdition::RotWK201;
		for (bool leaving : { false, true })
		{
			CAPTURE(rotwk);
			CAPTURE(leaving);
			StructureWorld f(e);
			Object *man = f.unit("Swordsman", 'A', 205.0f, 205.0f);
			REQUIRE(man != nullptr);
			f.aiOf(man)->aiMoveToPosition(Coord3D{ 805.0f, 205.0f, 0.0f }, CMD_FROM_PLAYER);
			f.frames(3);
			man->setStatus(kLeavingFactory, leaving);
			const Coord3D to{ 405.0f, 605.0f, 0.0f };
			man->teleportTo(&to, false);
			CHECK(f.aiOf(man)->isIdle());
			CHECK(f.aiOf(man)->lastCommandSource() == (rotwk && !leaving ? CMD_FROM_PLAYER : CMD_FROM_AI));
		}
	}
}

TEST_CASE("castles and structures: the wall between two standing hubs is a named stop (S-7910)")
{
	bool found = false;
	for (const std::string &line : WallSpan::stopLines())
	{
		found = found || line.find("[S-7910]") != std::string::npos;
	}
	CHECK(found);
}
