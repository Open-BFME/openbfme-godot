// OpenBFME unit tests. GPL-3.0.
// Battle lines (Enhanced only, docs/BATTLE-LINES.md): the files of a battalion, the places along the drawn front, the order and the mouse gesture.
#include "doctest.h"

#include "CombatTestUtil.h"
#include "GameClient/FormationAssistant.h"
#include "GameClient/FormationPlacement.h"
#include "GameLogic/AI/BattleLine.h"
#include "GameLogic/Object/Contain/HordeContainCore.h"

#include <cmath>
#include <limits>

namespace
{
const char kData[] =
	"FormationAssistant\n ColumnPadding = 10\n RowPadding = 10\n UnitDefinition Inf\n ObjectFilter = ALL\n End\n FormationTemplate Line\n Rows\n Row = Inf\n End\n End\n"
	" FormationSelection Line\n MaxDragLength = 400\n MaxUnitsSelected = 10\n End\nEnd\n";

// ranks of five, 20 apart, as most battalions of the game
HordeContainModuleData ranksOfFive(int ranks)
{
	HordeContainModuleData d;
	for (int r = 0; r < ranks; ++r)
	{
		RankInfo info;
		info.rankNumber = r + 1;
		info.unitType = "Soldier";
		for (int i = 0; i < 5; ++i)
		{
			HordeRankPosition p;
			p.x = 50.0f - 20.0f * (float)r;
			p.y = 40.0f - 20.0f * (float)i;
			info.positions.push_back(p);
		}
		d.m_rankInfo.push_back(info);
	}
	return d;
}

struct Battalion
{
	HordeContainModuleData data;
	GameLogicRandom rng;
	HordeContainCore core;
	Battalion(int ranks, int men) : data(ranksOfFive(ranks)), rng(RandomAlgorithm::ZH_CarryChain), core(data, rng, [](const std::string &a, const std::string &b) { return a == b; })
	{
		core.buildSlots(true);
		for (int i = 0; i < men; ++i)
		{
			core.addMember((HordeContainCore::ObjectId)(100 + i), "Soldier");
		}
	}
	std::vector<std::pair<float, float>> places(int files) const
	{
		std::vector<std::pair<float, float>> out;
		const auto slots = core.slotsInFiles(files);
		for (int i : core.occupiedRankSlots())
		{
			out.push_back({ slots[(size_t)i].x, slots[(size_t)i].y });
		}
		return out;
	}
};
typedef std::vector<std::pair<float, float>> Places;

ClientMessage mouse(int type, int x, int y, int last = 1000)
{
	ClientMessage m(type);
	m.appendPixel({ x, y });
	m.appendInteger(type == CMSG_RAW_MOUSE_WHEEL ? last : 0);
	m.appendInteger(last);
	return m;
}
struct FlatView : TacticalView
{
	ICoord2D size() const override { return { 1280, 720 }; }
	bool worldToScreen(const Coord3D &p, ICoord2D &out) const override
	{
		out = { (int)p.x, (int)p.y };
		return true;
	}
	bool screenToRay(const ICoord2D &p, Coord3D &o, Coord3D &d) const override
	{
		o = { (float)p.x, (float)p.y, 1000 };
		d = { 0, 0, -1 };
		return true;
	}
	Coord3D position() const override { return {}; }
	void lookAt(const Coord3D &) override {}
};
struct Rig
{
	combattest::CombatWorld world;
	FlatView view;
	InGameUI ui;
	MessageStream stream;
	HudContext ctx{ *world.logic, world.ai.get(), view, ui, stream, nullptr, {} };
	FormationAssistant formations;
	FormationPlacement placement{ ctx };
	std::vector<Object *> units;
	std::string shown;
	explicit Rig(SimulationProfile profile = SimulationProfile::Uber, bool on = true)
	{
		std::string error;
		REQUIRE_MESSAGE(formations.scan(kData, &error), error);
		world.logic->setSimulationProfile(profile);
		ctx.formations = &formations;
		for (int i = 0; i < 3; ++i)
		{
			units.push_back(world.unit("Slasher", 'A', 100.0f + 40.0f * (float)i, 100));
			ui.selectObject(units.back()->getID());
		}
		world.logic->players().setLocalPlayer(units[0]->getControllingPlayer());
		ui.setPlainMessageHandler([this](const std::string &t) { shown = t; });
		placement.setBattleLines(on);
		stream.attachTranslator(&placement, 35);
	}
	std::vector<ClientMessage> send(const ClientMessage &m)
	{
		stream.append(m.type()) = m;
		return stream.propagate();
	}
};
} // namespace

TEST_CASE("battle line: a battalion stands in the files it is given, the last row centred")
{
	const Battalion b(2, 10);
	float across = 0, deep = 0;
	REQUIRE(b.core.fileSpacing(across, deep));
	CHECK(across == 20.0f);
	CHECK(deep == 20.0f);
	CHECK(b.places(10) == Places{ { 0, 90 }, { 0, 70 }, { 0, 50 }, { 0, 30 }, { 0, 10 }, { 0, -10 }, { 0, -30 }, { 0, -50 }, { 0, -70 }, { 0, -90 } });
	CHECK(b.places(4) == Places{ { 20, 30 }, { 20, 10 }, { 20, -10 }, { 20, -30 }, { 0, 30 }, { 0, 10 }, { 0, -10 }, { 0, -30 }, { -20, 10 }, { -20, -10 } });
	CHECK(b.places(99) == b.places(10)); // never wider than its men
}

TEST_CASE("battle line: only the living count, and the empty places stay behind them")
{
	const Battalion b(2, 6);
	CHECK(b.places(3) == Places{ { 10, 20 }, { 10, 0 }, { 10, -20 }, { -10, 20 }, { -10, 0 }, { -10, -20 } });
	const auto slots = b.core.slotsInFiles(3);
	for (int free : b.core.freeList())
	{
		CHECK(slots[(size_t)free].x <= -30.0f); // tolerance: the empty places keep their own distances; they only have to be behind the men, whose last row stands at -10
	}
	CHECK(slots.size() == b.core.slots().size());
}

TEST_CASE("battle line: single units share the front and stand behind each other when it is short")
{
	Rig r;
	std::vector<unsigned> ids;
	for (Object *o : r.units)
	{
		ids.push_back(o->getID());
	}
	// facing up (pi / 2): the front runs along x, the first row stands below it
	const float up = 1.5707964f;
	const auto wide = BattleLine::arrange(*r.world.logic, r.formations, ids, Coord3D{ 500, 500, 0 }, up, 400, BattleLine::SHAPE_LINE);
	REQUIRE(wide.size() == 3);
	CHECK(wide[0].object == ids[0]); // they keep their order from left to right
	CHECK(wide[2].object == ids[2]);
	CHECK(wide[1].position.x == doctest::Approx(500)); // tolerance: float rounding of the turn by pi / 2
	CHECK(wide[1].position.x - wide[0].position.x == doctest::Approx(26)); // tolerance: float rounding of the turn; 16 wide, 10 between them
	CHECK(wide[0].position.y == doctest::Approx(492)); // tolerance: float rounding of the turn by pi / 2
	CHECK(wide[2].position.y == doctest::Approx(492)); // tolerance: float rounding of the turn by pi / 2
	const auto deep = BattleLine::arrange(*r.world.logic, r.formations, ids, Coord3D{ 500, 500, 0 }, up, 20, BattleLine::SHAPE_LINE);
	REQUIRE(deep.size() == 3);
	CHECK(deep[0].position.x == doctest::Approx(500)); // tolerance: float rounding of the turn by pi / 2
	CHECK(deep[1].position.y == doctest::Approx(466)); // tolerance: float rounding of the turn by pi / 2
	CHECK(deep[2].position.y == doctest::Approx(440)); // tolerance: float rounding of the turn by pi / 2
	CHECK(BattleLine::arrange(*r.world.logic, r.formations, ids, Coord3D{ 500, 500, 0 }, up, 400, BattleLine::SHAPE_COUNT).empty());
	CHECK(BattleLine::arrange(*r.world.logic, r.formations, ids, Coord3D{ 500, 500, 0 }, up, std::numeric_limits<float>::quiet_NaN(), 0).empty());
}

TEST_CASE("battle line: a right drag draws the front, its release orders what the preview showed")
{
	Rig r;
	CHECK(r.send(mouse(CMSG_RAW_MOUSE_RIGHT_BUTTON_DOWN, 300, 300)).empty());
	CHECK_FALSE(r.ui.formationActive);
	CHECK(r.send(mouse(CMSG_RAW_MOUSE_POSITION, 700, 300)).empty());
	REQUIRE(r.ui.formationActive);
	CHECK(r.ui.formationSlots.size() == 3);
	CHECK(r.ui.formationAngle == doctest::Approx(1.5707964f)); // tolerance: the angle comes from atan2 in degrees; drawn from left to right they face up
	// the wheel changes the formation and says so; the camera does not see it
	CHECK(r.send(mouse(CMSG_RAW_MOUSE_WHEEL, 700, 300, -1)).empty());
	CHECK(r.placement.battleLineShape() == BattleLine::SHAPE_RANKS);
	CHECK(r.shown == "Formation: Ranks: archers behind");
	const auto preview = r.ui.formationSlots;
	const auto out = r.send(mouse(CMSG_RAW_MOUSE_RIGHT_BUTTON_UP, 700, 300));
	REQUIRE(out.size() == 1);
	CHECK(out[0].type() == MSG_DO_MOVETO_FORMATION);
	REQUIRE(out[0].argumentCount() == 5);
	CHECK(out[0].arg(0).location.x == 500.0f);
	CHECK(out[0].arg(2).integer == BattleLine::SHAPE_RANKS);
	CHECK_FALSE(out[0].arg(3).boolean);
	CHECK(out[0].arg(4).real == 400.0f);
	CHECK(r.send(ClientMessage(CMSG_MOUSE_RIGHT_CLICK)).empty());
	const auto places = BattleLine::arrange(*r.world.logic, r.formations, r.ui.selected(), out[0].arg(0).location, out[0].arg(1).real, out[0].arg(4).real, out[0].arg(2).integer);
	REQUIRE(places.size() == preview.size());
	for (size_t i = 0; i < places.size(); ++i)
	{
		CHECK(places[i].object == preview[i].object);
		CHECK(places[i].position.x == preview[i].position.x);
		CHECK(places[i].position.y == preview[i].position.y);
	}
}

TEST_CASE("battle line: the left button cancels, and a right click still is one")
{
	Rig r;
	r.send(mouse(CMSG_RAW_MOUSE_RIGHT_BUTTON_DOWN, 300, 300));
	r.send(mouse(CMSG_RAW_MOUSE_POSITION, 700, 300));
	CHECK(r.send(mouse(CMSG_RAW_MOUSE_LEFT_BUTTON_DOWN, 700, 300)).empty());
	CHECK_FALSE(r.ui.formationActive);
	CHECK(r.send(mouse(CMSG_RAW_MOUSE_LEFT_BUTTON_UP, 700, 300)).empty());
	CHECK(r.send(mouse(CMSG_RAW_MOUSE_RIGHT_BUTTON_UP, 700, 300)).empty());
	CHECK(r.send(mouse(CMSG_RAW_MOUSE_RIGHT_BUTTON_DOWN, 300, 300)).empty());
	const auto out = r.send(mouse(CMSG_RAW_MOUSE_RIGHT_BUTTON_UP, 301, 300));
	REQUIRE(out.size() == 2);
	CHECK(out[0].type() == CMSG_RAW_MOUSE_RIGHT_BUTTON_DOWN);
	CHECK(out[1].type() == CMSG_RAW_MOUSE_RIGHT_BUTTON_UP);
}

TEST_CASE("battle line: without Enhanced or with the setting off a right drag goes on to the camera")
{
	for (int which : { 0, 1 })
	{
		CAPTURE(which);
		Rig r(which == 0 ? SimulationProfile::Faithful : SimulationProfile::Uber, which == 0);
		CHECK(r.send(mouse(CMSG_RAW_MOUSE_RIGHT_BUTTON_DOWN, 300, 300)).empty());
		const auto out = r.send(mouse(CMSG_RAW_MOUSE_POSITION, 700, 300));
		REQUIRE(out.size() == 2);
		CHECK(out[0].type() == CMSG_RAW_MOUSE_RIGHT_BUTTON_DOWN);
		CHECK_FALSE(r.ui.formationActive);
	}
}

// The order as a player's message: 15 men drawn 10 wide end in rows of ten and five, where the preview showed them
TEST_CASE("battle line: a battalion marches to the line and stands in its files; Original and malformed orders do nothing")
{
	for (int which : { 0, 1, 2, 3 })
	{
		CAPTURE(which);
		movetest::MoveWorld world;
		world.buildMap();
		world.logic->setSimulationProfile(which == 1 ? SimulationProfile::Faithful : SimulationProfile::Uber);
		Object *horde = world.spawn("Horde", 305, 305);
		world.frames(2);
		FormationAssistant formations;
		std::string error;
		REQUIRE_MESSAGE(formations.scan(kData, &error), error);
		world.aiCommands.setFormationAssistant(&formations);
		const HordeContain *contain = world.hordeOf(horde);
		float across = 0, deep = 0;
		REQUIRE(contain->core().fileSpacing(across, deep));
		const float width = which == 3 ? std::numeric_limits<float>::infinity() : across * 10.0f;
		const auto before = contain->core().slotsInFiles(0); // unchanged
		const auto places = BattleLine::arrange(*world.logic, formations, { horde->getID() }, Coord3D{ 605, 605, 0 }, 0.0f, width, 0);
		const auto player = world.playerIndex("Alice");
		world.select(player, { horde });
		GameMessage message(MSG_DO_MOVETO_FORMATION, player);
		message.appendLocationArgument({ 605, 605, 0 });
		message.appendRealArgument(0.0f);
		message.appendIntegerArgument(which == 2 ? 7 : 0);
		message.appendBooleanArgument(false);
		message.appendRealArgument(width);
		world.send(message);
		world.frames(150);
		CHECK(world.aiCommands.stats().formationMoves == (which == 0 ? 1u : 0u));
		CHECK(world.aiCommands.stats().rejected == (which == 0 ? 0u : 1u));
		if (which != 0)
		{
			CHECK(horde->getPosition()->x == 305.0f);
			CHECK(contain->core().slots()[0].y == before[0].y);
			continue;
		}
		REQUIRE(places.size() == 1);
		CHECK(places[0].files == 10);
		REQUIRE(places[0].figures.size() == 15);
		int standing = 0;
		for (const Coord2D &f : places[0].figures)
		{
			for (const Object *m : *contain->getContainedItemsList())
			{
				const float dx = m->getPosition()->x - places[0].position.x - f.x, dy = m->getPosition()->y - places[0].position.y - f.y;
				if (dx * dx + dy * dy < 225) // tolerance: the 10-unit grid cell the horde stops in plus the locomotor's stopping distance
				{
					++standing;
					break;
				}
			}
		}
		CHECK(standing == 15);
	}
}

// Deep and narrow, side by side: each battalion ends on its own place. The search for a free place takes a battalion for as wide as its template says and
// would push the neighbours aside
TEST_CASE("battle line: narrow battalions next to each other end where the preview shows them")
{
	movetest::MoveWorld world;
	world.buildMap();
	world.logic->setSimulationProfile(SimulationProfile::Uber);
	std::vector<Object *> hordes;
	std::vector<unsigned> ids;
	for (int i = 0; i < 3; ++i)
	{
		hordes.push_back(world.spawn("Horde", 305, 205.0f + 200.0f * (float)i));
		ids.push_back(hordes.back()->getID());
	}
	world.frames(2);
	FormationAssistant formations;
	std::string error;
	REQUIRE_MESSAGE(formations.scan(kData, &error), error);
	world.aiCommands.setFormationAssistant(&formations);
	float across = 0, deep = 0;
	REQUIRE(world.hordeOf(hordes[0])->core().fileSpacing(across, deep));
	const float width = across * 9.0f + 20.0f; // three files each and the gaps
	const auto places = BattleLine::arrange(*world.logic, formations, ids, Coord3D{ 605, 405, 0 }, 0.0f, width, 0);
	REQUIRE(places.size() == 3);
	const auto player = world.playerIndex("Alice");
	world.select(player, hordes);
	GameMessage message(MSG_DO_MOVETO_FORMATION, player);
	message.appendLocationArgument({ 605, 405, 0 });
	message.appendRealArgument(0.0f);
	message.appendIntegerArgument(0);
	message.appendBooleanArgument(false);
	message.appendRealArgument(width);
	world.send(message);
	world.frames(200);
	for (const BattleLine::Place &p : places)
	{
		CAPTURE(p.object);
		CHECK(p.files == 3);
		const Coord3D *at = world.logic->findObjectByID(p.object)->getPosition();
		CHECK(std::fabs(at->x - p.position.x) <= 10.0f); // tolerance: the 10-unit grid cell the horde stops in
		CHECK(std::fabs(at->y - p.position.y) <= 10.0f); // tolerance: as above
	}
}

// The search for a free place takes a battalion for as wide as its template says (90 here), so beside a standing neighbour it looks further; a place of a
// battle line is taken as it is, except where the ground is no place to stand
TEST_CASE("battle line: a battalion takes the very place it is given beside another one")
{
	for (bool exact : { false, true })
	{
		CAPTURE(exact);
		movetest::MoveWorld world;
		world.buildMap();
		world.logic->setSimulationProfile(SimulationProfile::Uber);
		Object *neighbour = world.spawn("Horde", 605, 405);
		Object *horde = world.spawn("Horde", 305, 405);
		world.frames(5);
		REQUIRE(neighbour->getPosition()->y == 405.0f);
		const Coord3D place{ 605, 475, 0 };
		AIUpdateInterface *ai = world.aiOf(horde);
		REQUIRE((exact ? ai->aiMoveToPlace(place, 0.0f, CMD_FROM_PLAYER, false) : ai->aiMoveToPositionAndOrientate(place, 0.0f, CMD_FROM_PLAYER)));
		world.frames(150);
		CHECK(horde->getPosition()->x == 605.0f);
		CHECK(horde->getPosition()->y == (exact ? 475.0f : 505.0f));
		CHECK(neighbour->getPosition()->y == 405.0f);
	}
}
