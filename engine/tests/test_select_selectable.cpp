// OpenBFME unit tests. GPL-3.0.
// GameLogic::selectObject (RW 0x625685) as the selection message (RW 0x77A0C1 .. 0x77A0FF) and the control groups (RW 0x6AD5CA, RW 0x6AD677) call it, and the
// group an order moves (Squad::getLiveObjects RW 0x8DB103). Synthetic; both editions (the BFME2 decompile has the same Player and Squad functions).
#include "doctest.h"
#include "MoveTestUtil.h"

#include "Common/Player.h"
#include "GameLogic/AI/AICommands.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/PlayerCommands.h"

#include <vector>

namespace
{
const char kThings[] =
	"Object SelMan\n"
	"  KindOf = INFANTRY SELECTABLE\n"
	"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n  End\n"
	"  Geometry = CYLINDER\n  GeometryMajorRadius = 8\n  GeometryHeight = 20\n"
	"  LocomotorSet\n    Locomotor = WalkerLoco\n    Condition = SET_NORMAL\n    Speed = 30\n  End\n"
	"End\n"
	"Object SelHouse\n"
	"  KindOf = STRUCTURE IMMOBILE SELECTABLE\n"
	"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n"
	"  Geometry = BOX\n  GeometryMajorRadius = 10\n  GeometryMinorRadius = 10\n  GeometryHeight = 10\n"
	"End\n"
	"Object SelProp\n"
	"  KindOf = SELECTABLE\n"
	"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n"
	"  Geometry = CYLINDER\n  GeometryMajorRadius = 5\n  GeometryHeight = 5\n"
	"End\n";

struct Scene
{
	movetest::MoveWorld w{ 100, 100, kThings };
	PlayerCommands teams;
	int player = 0;
	Object *a = nullptr, *b = nullptr, *c = nullptr, *house = nullptr, *house2 = nullptr;
	Scene()
	{
		w.buildMap();
		teams.registerHandlers(w.dispatcher);
		player = w.playerIndex("Alice");
		a = w.spawn("SelMan", 305.0f, 305.0f);
		b = w.spawn("SelMan", 405.0f, 305.0f);
		c = w.spawn("SelMan", 505.0f, 305.0f);
		house = w.spawn("SelHouse", 305.0f, 605.0f);
		house2 = w.spawn("SelHouse", 505.0f, 605.0f);
		w.frames(1);
	}
	std::vector<ObjectID> &selection() { return w.logic->players().getNthPlayer(player)->selection(); }
	std::vector<ObjectID> group() { return AICommands::selection(*w.logic, player); }
	void select(const std::vector<Object *> &objs, bool createNew = true)
	{
		w.select(player, objs, createNew);
		w.frames(1);
	}
};

std::vector<ObjectID> ids(const std::vector<Object *> &objs)
{
	std::vector<ObjectID> out;
	for (const Object *o : objs)
	{
		out.push_back(o->getID());
	}
	return out;
}

unsigned unselectable()
{
	return (unsigned)ObjectTemplateInfoBuilder::objectStatusIndex("UNSELECTABLE");
}
} // namespace

TEST_CASE("select selectable: a dying or an UNSELECTABLE object does not join a selection, only the first object of a new one is taken unasked")
{
	Scene s;
	s.b->friend_setEffectivelyDead(true);
	s.select({ s.a, s.b, s.c });
	CHECK(s.selection() == ids({ s.a, s.c }));
	s.select({ s.b }, false);
	CHECK(s.selection() == ids({ s.a, s.c }));

	s.c->setStatus(unselectable(), true);
	s.select({ s.a, s.c });
	CHECK(s.selection() == ids({ s.a }));

	// RW 0x77A0D7 .. 0x77A0E5: the first object starts the selection whatever it is, but it takes no order (RW 0x8DB124)
	s.select({ s.b, s.a });
	CHECK(s.selection() == ids({ s.b, s.a }));
	CHECK(s.group() == ids({ s.a }));
}

TEST_CASE("select selectable: a structure is selected alone, never beside another object")
{
	Scene s;
	s.select({ s.house });
	CHECK(s.selection() == ids({ s.house }));
	CHECK(s.group() == ids({ s.house }));
	s.select({ s.house2 }, false); // RW 0x693805: template + 0x108 bit 7
	CHECK(s.selection() == ids({ s.house }));
	s.select({ s.a, s.house, s.b });
	CHECK(s.selection() == ids({ s.a, s.b }));
}

TEST_CASE("select selectable: an object without an AI that is no structure joins no group, but still starts a new selection")
{
	Scene s;
	Object *prop = s.w.spawn("SelProp", 605.0f, 305.0f);
	s.w.frames(1);
	REQUIRE(prop->getAIUpdateInterface() == nullptr);
	s.select({ s.a });
	s.select({ prop }, false);
	CHECK(s.selection() == ids({ s.a }));
	s.select({ prop }); // RW 0x770956: AIGroup::add refuses it, the old selection is gone all the same
	CHECK(s.selection().empty());
}

TEST_CASE("select selectable: an object that becomes unselectable stays selected and takes no order until it is selectable again")
{
	Scene s;
	s.select({ s.a, s.b });
	s.a->setStatus(unselectable(), true);
	CHECK(s.selection() == ids({ s.a, s.b }));
	CHECK(s.group() == ids({ s.b }));
	s.a->setStatus(unselectable(), false);
	CHECK(s.group() == ids({ s.a, s.b }));
}

TEST_CASE("select selectable: a control group is recalled through selectObject: of several structures the first, none beside units")
{
	Scene s;
	Player *alice = s.w.logic->players().getNthPlayer(s.player);
	auto order = [&](int type) {
		s.w.commands.append(GameMessage(type, s.player));
		s.w.frames(1);
	};
	alice->hotkeySquad(1) = ids({ s.house, s.house2 });
	order(MSG_SELECT_TEAM0 + 1);
	CHECK(s.selection() == ids({ s.house }));

	alice->hotkeySquad(2) = ids({ s.b, s.a, s.house, s.c });
	s.b->friend_setEffectivelyDead(true);
	order(MSG_SELECT_TEAM0 + 2);
	CHECK(s.selection() == ids({ s.a, s.c })); // the first LIVE member starts it

	// RW 0x6AD6F3: adding a group puts its live members on the list by id, a structure as well
	order(MSG_ADD_TEAM0 + 1);
	CHECK(s.selection() == ids({ s.a, s.c, s.house, s.house2 }));
}
