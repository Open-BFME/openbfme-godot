// OpenBFME unit tests. GPL-3.0.
// The commander's place in the game (Commander v2): its slot, its player, its state in the hash and in a saved game, and that its orders tell nothing about what it
// cannot see. The lobby entry is in test_apt_skirmish.cpp.

#include "doctest.h"

#include "CombatTestUtil.h"
#include "StartTestUtil.h"

#include "Common/BuildVersion.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameClient/GUI/Skirmish/IniSkirmishSetupSource.h"
#include "GameClient/GUI/Skirmish/SkirmishGameRecord.h"
#include "GameClient/LiveGame.h"
#include "GameLogic/NewGame/NewGame.h"
#include "GameLogic/SkirmishAI/AICommander.h"
#include "GameLogic/SkirmishAI/SkirmishAIManager.h"
#include "GameLogic/System/ShroudManager.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"

#include <memory>
#include <string>
#include <vector>

using Result = AIActuator::Result;
using Target = AIActuator::Target;

namespace
{
const char kCommanderObjects[] =
	"Object CommandedMan\n"
	"  KindOf = INFANTRY SELECTABLE\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"  End\n"
	"  LocomotorSet\n"
	"    Locomotor = WalkerLoco\n"
	"    Condition = SET_NORMAL\n"
	"    Speed = 55\n"
	"  End\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 8\n"
	"  GeometryMinorRadius = 8\n"
	"  GeometryHeight = 20\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"End\n";

// marches its man on and on, and counts
class Marcher : public AICommanderBrain
{
public:
	explicit Marcher(ObjectID man = INVALID_ID, std::string name = "marcher") : m_man(man), m_name(std::move(name)) {}
	const char *name() const override { return m_name.c_str(); }
	std::unique_ptr<AICommanderBrain> fresh() const override { return std::make_unique<Marcher>(m_man, m_name); }
	void think(const GameLogic &, const Player &, const AIKnowledge &, AIActuator &act) override
	{
		last = act.move({ m_man }, 500.0f + (float)thoughts, 400.0f);
		++thoughts;
	}
	void crc(StateHasher &h) const override { h.addU32(thoughts); }
	void xfer(Xfer &x, const GameLogic &) override { x.xferUnsignedInt(&thoughts); }

	std::uint32_t thoughts = 0;
	Result last = Result::COUNT;

private:
	ObjectID m_man;
	std::string m_name;
};

// Alice is a commander, Bob is not; the map is explored and in the fog
struct CommandedWorld : combattest::CombatWorld
{
	ShroudManager shroud;
	CommandedWorld() : CombatWorld(kCommanderObjects), shroud(*logic)
	{
		shroud.init(40.0f, 1);
		shroud.setExtent(0.0f, 0.0f, 1000.0f, 1000.0f);
		shroud.attach();
		shroud.revealMapForPlayer(playerOf('A')->getPlayerIndex());
		playerOf('A')->setCommander(true);
	}
	AICommanders &commanders() { return logic->skirmishAI().commanders(); }
	int alice() { return playerOf('A')->getPlayerIndex(); }
	void look(float x, float y, bool on) { shroud.revealCircle(x, y, 100.0f, 1u << alice(), on); }
	std::vector<std::uint8_t> saved()
	{
		XferSave x;
		commanders().xfer(x);
		return x.data();
	}
	// what a load of `bytes` into a game with Alice's commander thinking with `brain` answers
	std::string loadAnswer(const std::vector<std::uint8_t> &bytes, std::unique_ptr<AICommanderBrain> brain)
	{
		AICommanders game(*logic), fresh(*logic);
		game.newGame();
		game.setBrain(alice(), std::move(brain));
		fresh.prepareLoad(game);
		XferLoad x(bytes);
		try
		{
			fresh.xfer(x);
		}
		catch (const XferException &e)
		{
			return e.what();
		}
		return "loaded";
	}
};
} // namespace

TEST_CASE("commander: its slot is C<C> in the kept game, next to retail's four levels")
{
	SkirmishGameInfo game;
	game.mapName = "maps/x/x.map";
	const SlotState states[] = { SLOT_EASY_AI, SLOT_MED_AI, SLOT_HARD_AI, SLOT_BRUTAL_AI, SLOT_COMMANDER_AI };
	for (int i = 0; i < 5; ++i)
	{
		game.slots[i + 1].state = states[i];
		game.slots[i + 1].startPos = i + 1;
		game.slots[i + 1].handicap = -5 * i;
	}
	SkirmishGameRecordLimits limits;
	limits.numColors = 16;
	limits.numTemplates = 16;
	const std::string text = SkirmishGameInfoToString(game, 0);
	const char letters[] = "EMHBC";
	for (int i = 0; i < 5; ++i)
	{
		INFO(text);
		CHECK(text.find(std::string(":C") + letters[i] + ",") != std::string::npos);
	}
	SkirmishGameInfo read;
	std::string error;
	REQUIRE_MESSAGE(ParseSkirmishGameInfo(text, limits, read, nullptr, &error), error);
	for (int i = 0; i < 5; ++i)
	{
		CHECK(read.slots[i + 1].state == states[i]);
		CHECK(read.slots[i + 1].startPos == i + 1);
		CHECK(read.slots[i + 1].handicap == -5 * i);
	}
}

TEST_CASE("commander: no commander, no trace: the hash and the saved game are what they were")
{
	CommandedWorld w;
	w.playerOf('A')->setCommander(false);
	const std::uint32_t before = w.hash();
	w.commanders().newGame();
	CHECK(w.commanders().empty());
	CHECK(w.hash() == before);
	w.playerOf('A')->setCommander(true);
	w.commanders().newGame();
	REQUIRE(w.commanders().all().size() == 1);
	CHECK(w.commanders().all()[0].player == w.alice());
	CHECK(w.commanders().find(w.playerOf('B')->getPlayerIndex()) == nullptr);
	CHECK(w.hash() != before);
}

TEST_CASE("commander: the brain's orders are the player's own, and its state is in the hash")
{
	CommandedWorld w;
	Object *man = w.unit("CommandedMan", 'A', 400, 400);
	w.commanders().newGame();
	CHECK_THROWS_WITH(w.commanders().setBrain(w.playerOf('B')->getPlayerIndex(), nullptr),
		("AICommanders::setBrain: player " + std::to_string(w.playerOf('B')->getPlayerIndex()) + " is not a commander").c_str());
	auto owned = std::make_unique<Marcher>(man->getID());
	Marcher &brain = *owned;
	w.commanders().setBrain(w.alice(), std::move(owned));
	const float from = man->getPosition()->x;
	w.frames(5);
	CHECK(brain.thoughts == 5);
	CHECK(brain.last == Result::Sent);
	CHECK(w.commanders().all()[0].messages == 6); // the selection once, five marches
	CHECK(w.playerOf('A')->selection() == std::vector<ObjectID>{ man->getID() });
	CHECK(man->getPosition()->x > from); // tolerance: how far a man gets in five frames is the locomotor's; that he goes is the order's
	const std::uint32_t before = w.hash();
	++brain.thoughts;
	CHECK(w.hash() != before);
	// defeated: it neither looks nor orders
	w.playerOf('A')->setDefeated(true);
	const std::uint32_t thought = brain.thoughts;
	w.frames(3);
	CHECK(brain.thoughts == thought);
}

TEST_CASE("commander: a saved game goes on with what it knew and thought, and is refused by a game with other commanders")
{
	CommandedWorld w;
	Object *man = w.unit("CommandedMan", 'A', 400, 400);
	w.unit("CommandedMan", 'B', 600, 600);
	w.commanders().newGame();
	w.commanders().setBrain(w.alice(), std::make_unique<Marcher>(man->getID()));
	w.look(600, 600, true);
	w.frames(3);
	w.look(600, 600, false);
	w.frames(3);
	REQUIRE(w.commanders().all()[0].knowledge.records().size() == 1);
	const std::vector<std::uint8_t> bytes = w.saved();
	StateHasher before;
	w.commanders().crc(before);

	AICommanders fresh(*w.logic);
	fresh.prepareLoad(w.commanders());
	XferLoad load(bytes);
	fresh.xfer(load);
	StateHasher after;
	fresh.crc(after);
	CHECK(after.value() == before.value());
	w.commanders().take(fresh);
	CHECK(w.saved() == bytes);

	CHECK(w.loadAnswer(bytes, std::make_unique<Marcher>(man->getID())) == "loaded");
	CHECK(w.loadAnswer(bytes, std::make_unique<Marcher>(man->getID(), "other")) == "commander: the snapshot's commander thinks with 'marcher', this game's with 'other'");
	CHECK(w.loadAnswer(bytes, nullptr) == "commander: the snapshot's commander thinks with 'marcher', this game's with ''");
	w.playerOf('B')->setCommander(true);
	CHECK(w.loadAnswer(bytes, std::make_unique<Marcher>(man->getID())) == "commander: the snapshot has 1 commanders, this game 2");
	w.playerOf('A')->setCommander(false);
	AICommanders bobs(*w.logic), into(*w.logic);
	bobs.newGame();
	into.prepareLoad(bobs);
	XferLoad other(bytes);
	CHECK_THROWS_WITH(into.xfer(other), ("commander: the snapshot's commander is player " + std::to_string(w.alice()) + ", this game's player "
		+ std::to_string(w.playerOf('B')->getPlayerIndex())).c_str());
}

TEST_CASE("commander: a snapshot with commanders and one without do not load into each other's game")
{
	CommandedWorld with, without;
	without.playerOf('A')->setCommander(false);
	with.commanders().newGame();
	auto save = [](CommandedWorld &w) {
		XferSave x;
		x.beginBlock();
		w.logic->skirmishAI().xfer(x);
		x.endBlock();
		return x.data();
	};
	auto load = [](CommandedWorld &w, const std::vector<std::uint8_t> &bytes) {
		XferLoad x(bytes);
		x.beginBlock();
		w.logic->skirmishAI().xfer(x);
		x.endBlock();
	};
	const std::vector<std::uint8_t> one = save(with), none = save(without);
	const size_t version = 8; // behind the lengths of the block and of the one in it
	CHECK(one.at(version) == 10); // only in a game that has a commander
	CHECK(none.at(version) == 5);
	CHECK_THROWS_WITH(load(without, one), "skirmish ai: the snapshot has commanders, this game none");
	CHECK_THROWS_WITH(load(with, none), "skirmish ai: the snapshot has no commander, this game one");
	load(with, one);
	load(without, none);
	CHECK(save(with) == one);
	CHECK(save(without) == none);
}

// The answers of the hands are something a brain can learn from: for what the player does not see they must be the same whether it lives, is dead or never was.
TEST_CASE("commander: no order's answer tells whether something in the fog exists")
{
	CommandedWorld w;
	Object *man = w.unit("CommandedMan", 'A', 200, 200);
	Object *hidden = w.unit("CommandedMan", 'B', 800, 800); // never seen
	Object *lives = w.unit("CommandedMan", 'B', 600, 600), *dies = w.unit("CommandedMan", 'B', 640, 600); // seen, then out of sight
	const ObjectID never = 0x7FFFFFF0u;
	REQUIRE(w.logic->findObjectByID(never) == nullptr);
	AIKnowledge known;
	std::vector<GameMessage> sent;
	const AIActuator::Sink sink = [&sent](const GameMessage &m) { sent.push_back(m); };
	AIActuator act(*w.logic, *w.playerOf('A'), known, sink);

	// every order that names an object, asked about `id`
	auto answers = [&](ObjectID id) {
		const AIActuator::Units mine{ man->getID() }, theirs{ id }, both{ man->getID(), id };
		std::vector<std::string> out;
		auto ask = [&](const char *what, Result r) { out.push_back(std::string(what) + ": " + AIActuator::name(r)); };
		sent.clear();
		w.playerOf('A')->selection().clear();
		ask("attack", act.attack(mine, id));
		ask("force attack", act.forceAttack(mine, Target::of(id)));
		ask("enter", act.enter(mine, id));
		ask("capture", act.capture(mine, id));
		ask("siege", act.deploySiege(mine, id));
		ask("work", act.work(mine, id));
		ask("exit", act.exit(id, man->getID()));
		ask("exit from", act.exit(man->getID(), id));
		ask("press", act.press(mine, 0, Target::of(id)));
		ask("move", act.move(theirs, 300, 300));
		ask("move with", act.move(both, 300, 300));
		ask("formation", act.formation(theirs, 300, 300, 0.0f, 100.0f, false));
		ask("arc", act.turnFiringArc(theirs, 300, 300));
		ask("stop", act.stop(theirs));
		ask("stance", act.setStance(theirs, 1));
		ask("evacuate", act.evacuate(id));
		ask("rally", act.rally(id, 300, 300));
		ask("sell", act.sell(id));
		ask("cancel construction", act.cancelConstruction(id));
		ask("cancel queued", act.cancelQueued(id, 0));
		ask("auto ability", act.autoAbility(id, 0));
		ask("press on", act.press(theirs, 0));
		ask("buttons", act.buttons(id).empty() ? Result::NotOffered : Result::Sent);
		for (const GameMessage &m : sent)
		{
			std::string line = "sent " + std::to_string(m.getType());
			for (size_t i = 0; i < m.getArgumentCount(); ++i)
			{
				line += m.getArgument(i)->type == ARGUMENTDATATYPE_OBJECTID ? " " + std::to_string(m.getArgument(i)->objectID) : " .";
			}
			out.push_back(line);
		}
		return out;
	};

	known.update(*w.logic, *w.playerOf('A'));
	REQUIRE(known.records().empty());
	const std::vector<std::string> nothing = answers(never);
	CHECK(nothing.at(0) == "attack: not in sight");
	CHECK(answers(hidden->getID()) == nothing);

	w.look(620, 600, true);
	w.frames(3);
	known.update(*w.logic, *w.playerOf('A'));
	REQUIRE(known.records().size() == 2);
	CHECK(act.move({ lives->getID() }, 300, 300) == Result::NotMine); // in sight: it is somebody else's, as everybody can see
	w.look(620, 600, false);
	w.frames(3);
	known.update(*w.logic, *w.playerOf('A'));
	const ObjectID livesId = lives->getID(), diesId = dies->getID();
	w.logic->destroyObject(dies);
	w.logic->processDestroyList();
	known.update(*w.logic, *w.playerOf('A'));
	REQUIRE(w.logic->findObjectByID(diesId) == nullptr);
	const std::vector<std::string> dead = answers(diesId);
	CHECK(answers(livesId) == dead);
}

// the diplomacy screen's order (GodotGameWorld's TributeInfo::send, RW 0x914DD6) behind its time gate; no screen exists in the tests, so its layout is written out
TEST_CASE("commander: a tribute goes to an ally that can take it, with what the player has")
{
	CommandedWorld w;
	Player *alice = w.playerOf('A'), *bob = w.playerOf('B');
	w.logic->economy().settings().numMinutesBeforePlayersCanTransferMoney = 1;
	alice->getMoney()->deposit(1000);
	const int cash = w.cash('A'), a = alice->getPlayerIndex(), b = bob->getPlayerIndex();
	AIKnowledge known;
	std::vector<GameMessage> sent;
	const AIActuator::Sink sink = [&sent](const GameMessage &m) { sent.push_back(m); };
	AIActuator act(*w.logic, *alice, known, sink);
	CHECK(act.tribute(b, 100) == Result::BadTarget); // an enemy
	alice->setPlayerRelationship(bob, ALLIES);
	CHECK(act.tribute(b, 100) == Result::NotNow);
	w.frames(300);
	CHECK(act.tribute(a, 100) == Result::BadTarget);
	CHECK(act.tribute(b, 0) == Result::BadTarget);
	CHECK(act.tribute(99, 100) == Result::BadTarget);
	CHECK(act.tribute(b, cash + 1) == Result::TooExpensive);
	CHECK(sent.empty());
	CHECK(act.tribute(b, cash) == Result::Sent);
	REQUIRE(sent.size() == 1);
	CHECK(sent[0].getType() == MSG_GIVE_MONEY);
	CHECK(sent[0].getPlayerIndex() == a);
	REQUIRE(sent[0].getArgumentCount() == 3);
	CHECK(sent[0].getArgument(0)->integer == a);
	CHECK(sent[0].getArgument(1)->integer == b);
	CHECK(sent[0].getArgument(2)->integer == cash);
	bob->setDefeated(true);
	CHECK(act.tribute(b, 100) == Result::BadTarget);
}

TEST_CASE("commander: a real skirmish with a commander in the second slot: a human to the logic, no retail AI, never the local player; saved and loaded")
{
	OPENBFME_REQUIRE_START(s);
	NewGameMessage m;
	m.game.mapName = "maps/map mp evendim/map mp evendim.map";
	m.game.seed = 1234;
	m.game.startingCash = 1500;
	const SlotState states[] = { SLOT_PLAYER, SLOT_COMMANDER_AI };
	const char *factions[] = { "FactionMen", "FactionMordor" };
	for (int i = 0; i < 2; ++i)
	{
		SkirmishGameSlot &slot = m.game.slots[i];
		slot.state = states[i];
		slot.name = i == 0 ? u"Human" : u"Commander";
		const PlayerTemplateStore &store = s->world->playerTemplates();
		for (int t = 0; t < store.getPlayerTemplateCount(); ++t)
		{
			if (store.getNthPlayerTemplate(t)->getName() == factions[i])
			{
				slot.playerTemplate = t;
			}
		}
		slot.startPos = i;
		slot.color = i;
		slot.teamNumber = i;
	}
	std::vector<MapCacheEntry> cache;
	std::string error;
	REQUIRE_MESSAGE(IniSkirmishSetupSource::loadMapCache(*s->mount->fs, cache, &error), error);
	NewGameStart start(RandomAlgorithm::ZH_CarryChain);
	REQUIRE_MESSAGE(NewGame::prepareNewGame(m, s->world->playerTemplates(), s->settings, cache, RandomAlgorithm::ZH_CarryChain, start, &error), error);
	ArchiveW3DFileSource source(*s->mount->fs);
	WW3DAssetManager assets(source);
	LiveGame game(*s->world, *s->mount->fs, assets, s->options);
	LiveGame::Options o;
	o.start = &start;
	REQUIRE_MESSAGE(game.load(o, &error), error);
	GameLogic &logic = game.logic();
	const AICommanders &commanders = logic.skirmishAI().commanders();
	REQUIRE(commanders.all().size() == 1);
	const Player *commander = logic.players().getNthPlayer(commanders.all()[0].player);
	CHECK(commander->isCommander());
	CHECK(commander->getPlayerType() == PLAYER_HUMAN);
	CHECK(commander->getSide() == "Mordor");
	CHECK(commander != logic.players().getLocalPlayer());
	CHECK_FALSE(logic.players().getLocalPlayer()->isCommander());
	CHECK(logic.skirmishAI().findAI(commander->getPlayerIndex()) == nullptr);
	CHECK(logic.skirmishAI().groups().empty());
	for (int i = 0; i < 10; ++i)
	{
		game.advance(0.2);
	}
	// it remembers the map's neutral buildings, which stand on the explored map, and has a brain that builds
	CHECK_FALSE(commanders.all()[0].knowledge.records().empty());
	REQUIRE(commanders.all()[0].brain != nullptr);
	CHECK(std::string(commanders.all()[0].brain->name()) == "v2");
	CHECK(commanders.all()[0].messages > 0); // tolerance: exact order count depends on economy plan tuning; checks the live brain acted
	// the worker pays when he is where the building is to stand; both fortresses earn the same, and the human beside it does nothing
	auto spent = [&] { return (int)logic.players().getLocalPlayer()->getMoney()->countMoney() - (int)commander->getMoney()->countMoney(); };
	for (int i = 0; i < 150 && spent() <= 0; ++i)
	{
		game.advance(0.2);
	}
	CHECK(spent() > 0); // tolerance: what it buys first depends on the plan; checks the live brain spent some of its starting cash
	std::vector<std::uint8_t> bytes, again;
	REQUIRE_MESSAGE(logic.saveSnapshot(bytes, &error), error);
	const std::uint32_t hash = logic.computeStateHash();
	for (int i = 0; i < 10; ++i)
	{
		game.advance(0.2);
	}
	CHECK(logic.computeStateHash() != hash);
	REQUIRE_MESSAGE(game.loadSnapshot(bytes, &error), error);
	CHECK(logic.computeStateHash() == hash);
	REQUIRE_MESSAGE(logic.saveSnapshot(again, &error), error);
	CHECK(again == bytes);
}
