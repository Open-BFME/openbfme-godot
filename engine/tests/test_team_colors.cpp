// OpenBFME. GPL-3.0.
// Who and what takes a team colour (stops S-119, S-6022; editions: BFME2 1.06 and RotWK 2.01, presentation only).
// Sources, read in BFME2 1.06's game.dat:
//   - Player::init 0x6AF729 (PreferredColor by day and night; no PlayerTemplate: 0xFF404040, 0x6AFB8A), setColorsFromDict 0x6A9ACC
//   - Object::getIndicatorColor 0x68B026 / getNightIndicatorColor 0x68B050 (RW 0x68B6F5 / RW 0x68B71F)
//   - the team change 0x697506 -> Drawable::changedTeam 0x6742AC -> Drawable::setIndicatorColor 0x6741DE (RW 0x674504) -> 0x670FAC
//   - W3DModelDraw::replaceIndicatorColor 0x4B51DA (OkToChangeModelColor, module data + 0x68)
//   - ENABLE_HOUSE_COLOR 0x7BD2A6 -> 0x63D68E

#include "doctest.h"

#include "LogicTestUtil.h"
#include "RetailTestMount.h"
#include "ScriptTestUtil.h"

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "GameClient/ClientEvents.h"
#include "GameClient/Drawable.h"
#include "GameClient/DrawableManager.h"
#include "GameClient/MapObjectDrawables.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DModelDraw.h"
#include "GameEngineDevice/W3DDevice/GameClient/HouseColor.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/RetailObjectWorld.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace scripttest;

namespace
{
const char kObjects[] =
	"Object ColorTower\n KindOf = STRUCTURE\n"
	" Draw = W3DScriptedModelDraw ModuleTag_Tinted\n  OkToChangeModelColor = Yes\n  DefaultModelConditionState\n   Model = None\n  End\n End\n"
	" Draw = W3DScriptedModelDraw ModuleTag_No\n  OkToChangeModelColor = No\n  DefaultModelConditionState\n   Model = None\n  End\n End\n"
	" Draw = W3DScriptedModelDraw ModuleTag_Absent\n  DefaultModelConditionState\n   Model = None\n  End\n End\n"
	" Draw = W3DFloorDraw ModuleTag_Floor\n  ModelName = Bib\n End\n"
	"End\n"
	"Object ColorPlot\n KindOf = STRUCTURE BASE_SITE\nEnd\n"
	"Object ColorAlways\n KindOf = STRUCTURE ALWAYS_SHOW_HOUSE_COLOR\nEnd\n"
	"Object ColorFlag\n KindOf = STRUCTURE CAPTUREFLAG\nEnd\n";

// the logic's client calls recorded, and applied to drawables as LiveGame does
struct ColorWorld
{
	logictest::LogicWorld f;
	std::unique_ptr<ArchiveW3DFileSource> source;
	std::unique_ptr<WW3DAssetManager> assets;
	std::unique_ptr<DrawableManager> drawables;
	std::unique_ptr<ClientEventRecorder> events;

	ColorWorld()
	{
		W3DDrawModules::registerTypedDrawModuleData(f.w.modules);
		const std::string err = f.w.load(kObjects, INI_LOAD_OVERWRITE, "colors.ini");
		REQUIRE_MESSAGE(err.empty(), err);
		source = std::make_unique<ArchiveW3DFileSource>(f.w.fx.fsys);
		assets = std::make_unique<WW3DAssetManager>(*source);
		drawables = std::make_unique<DrawableManager>(*assets, *f.logic);
		events = std::make_unique<ClientEventRecorder>(*f.logic);
		f.logic->setClientHooks(events.get());
		player("Alice").setPlayerColor(0xFF112233u);
		player("Bob").setPlayerColor(0xFF445566u);
		player("Bob").setPlayerNightColor(0xFF778899u);
	}
	~ColorWorld()
	{
		f.logic->reset();
		f.logic->setClientHooks(nullptr);
	}
	Player &player(const char *name) { return *f.players.findPlayerWithName(name); }
	Drawable &make(const char *tmpl, const char *owner, Object **object = nullptr)
	{
		Object *o = f.make(tmpl, f.teamOf(owner));
		if (object)
		{
			*object = o;
		}
		apply();
		Drawable *d = drawables->findByObject(o->getID());
		REQUIRE(d != nullptr);
		return *d;
	}
	size_t apply()
	{
		size_t recolours = 0;
		const std::vector<ClientEvent> list = events->take(false);
		for (const ClientEvent &e : list)
		{
			recolours += e.kind == ClientEvent::OWNER_COLOR ? 1u : 0u;
		}
		drawables->applyEvents(list);
		return recolours;
	}
};
} // namespace

TEST_CASE("team colours: a player's indicator colour is its own, else its template's, else 0x404040; the night colour falls back to the day's")
{
	logictest::LogicWorld f(RandomAlgorithm::ZH_CarryChain, "PlayerTemplate FactionCivilian\n  Side = Civilian\n  PreferredColor = R:64 G:64 B:64\nEnd\n");
	REQUIRE(f.loadError.empty());
	Player &p = *f.players.findPlayerWithName("Alice");
	// a template's PreferredColor by day and by night (BFME2 0x6AF729), a faction without a StartingBuilding too
	CHECK(p.getIndicatorColor(false) == 0xFFFF0080u);
	CHECK(p.getIndicatorColor(true) == 0xFFFF0080u);
	p.init(f.templates.findPlayerTemplate("FactionCivilian"), 0);
	CHECK_FALSE(p.hasTeamColor());
	CHECK(p.getIndicatorColor(false) == 0xFF404040u);
	CHECK(p.getIndicatorColor(true) == 0xFF404040u);
	// no template (0x6AFB8A): the constant; the stored colours, which the state hash covers, stay as they were
	p.init(nullptr, 0);
	CHECK(p.getIndicatorColor(false) == 0xFF404040u);
	CHECK(p.getIndicatorColor(true) == 0xFF404040u);
	CHECK(p.getPlayerColor() == 0u);
	CHECK(p.getPlayerNightColor() == 0u);
	// the side's playerColor is stored for both times of day, playerNightColor for the night (0x6A9ACC)
	p.setPlayerColor(0xFF112233u);
	CHECK(p.getIndicatorColor(false) == 0xFF112233u);
	CHECK(p.getIndicatorColor(true) == 0xFF112233u);
	p.setPlayerNightColor(0xFF445566u);
	CHECK(p.getIndicatorColor(false) == 0xFF112233u);
	CHECK(p.getIndicatorColor(true) == 0xFF445566u);
}

TEST_CASE("team colours: only a draw module with OkToChangeModelColor takes the owner's colour, a floor never does")
{
	ColorWorld w;
	Drawable &d = w.make("ColorTower", "Alice");
	CHECK(d.getHouseColor() == 0xFF112233u);
	const std::vector<DrawEntry> &e = d.entries();
	REQUIRE(e.size() == 4);
	CHECK(e[0].tag == "ModuleTag_Tinted");
	CHECK(d.ownerColorFor(e[0]) == 0xFF112233u);
	CHECK(e[1].tag == "ModuleTag_No");
	CHECK(d.ownerColorFor(e[1]) == 0u);
	CHECK(e[2].tag == "ModuleTag_Absent"); // the field's default is No
	CHECK(d.ownerColorFor(e[2]) == 0u);
	CHECK(e[3].tag == "ModuleTag_Floor");
	CHECK(d.ownerColorFor(e[3]) == 0u);
	CHECK_FALSE(W3DModelDrawModuleData::takesOwnerColor(nullptr));
}

TEST_CASE("team colours: an object that changes its owner takes the new owner's colour, a drawable that stands still is redrawn")
{
	ColorWorld w;
	Object *o = nullptr;
	Drawable &d = w.make("ColorTower", "Alice", &o);
	std::uint32_t seen = d.customColorRevision();
	o->setTeam(w.f.teamOf("Bob"));
	CHECK(w.apply() == 1);
	CHECK(d.getHouseColor() == 0xFF445566u);
	CHECK(d.customColorRevision() != seen);
	// the same owner again: no event, nothing to redraw
	seen = d.customColorRevision();
	o->setTeam(w.f.teamOf("Bob"));
	CHECK(w.apply() == 0);
	CHECK(d.customColorRevision() == seen);
	// at night the night colour (0x6742BE); a player without one keeps its day colour
	w.f.logic->settings().night = true;
	o->setTeam(w.f.teamOf("Alice"));
	CHECK(w.apply() == 1);
	CHECK(d.getHouseColor() == 0xFF112233u);
	o->setTeam(w.f.teamOf("Bob"));
	CHECK(w.apply() == 1);
	CHECK(d.getHouseColor() == 0xFF778899u);
	// a capture flag's colour comes with its raising and lowering (ClientEventRecorder::pushFlush)
	Object *flag = nullptr;
	w.make("ColorFlag", "Alice", &flag);
	flag->setTeam(w.f.teamOf("Bob"));
	CHECK(w.apply() == 0);
}

TEST_CASE("team colours: the owner change and its events leave the state hash alone")
{
	std::uint32_t hash[2] = { 0u, 0u };
	for (int hooked = 0; hooked < 2; ++hooked)
	{
		ColorWorld w;
		if (!hooked)
		{
			w.f.logic->setClientHooks(nullptr);
		}
		Object *o = w.f.make("ColorTower", w.f.teamOf("Alice"));
		o->setTeam(w.f.teamOf("Bob"));
		hash[hooked] = w.f.logic->computeStateHash();
		CHECK((w.events->pending() == 0) == (hooked == 0));
	}
	CHECK(hash[0] == hash[1]);
}

TEST_CASE("team colours: the script action ENABLE_HOUSE_COLOR hides and shows the owners' colours; BASE_SITE and ALWAYS_SHOW_HOUSE_COLOR objects keep theirs")
{
	ColorWorld w;
	Drawable &tower = w.make("ColorTower", "Alice");
	Drawable &plot = w.make("ColorPlot", "Alice");
	Drawable &always = w.make("ColorAlways", "Alice");
	CHECK(w.drawables->houseColorEnabled());
	const std::uint32_t seen = tower.customColorRevision();

	ScriptClientRequest r;
	r.action = "ENABLE_HOUSE_COLOR";
	r.params = { ip(8, 0) };
	CHECK(w.drawables->applyHouseColorRequest(r));
	CHECK_FALSE(w.drawables->houseColorEnabled());
	CHECK_FALSE(tower.houseColorShown());
	CHECK(tower.ownerColorFor(tower.entries()[0]) == 0u);
	CHECK(tower.getHouseColor() == 0xFF112233u); // the colour itself stays (+ 0x454)
	CHECK(tower.customColorRevision() != seen);
	CHECK(plot.houseColorShown());         // 0x63D6A1: switching off skips BASE_SITE
	CHECK_FALSE(always.houseColorShown()); // but not ALWAYS_SHOW_HOUSE_COLOR, which only setIndicatorColor asks about (0x674209)

	// objects made, or taken over, while it is off
	Object *late = nullptr;
	Drawable &lateTower = w.make("ColorTower", "Bob", &late);
	CHECK_FALSE(lateTower.houseColorShown());
	CHECK(w.make("ColorPlot", "Bob").houseColorShown());
	CHECK(w.make("ColorAlways", "Bob").houseColorShown());
	late->setTeam(w.f.teamOf("Alice"));
	CHECK(w.apply() == 1);
	CHECK_FALSE(lateTower.houseColorShown());

	r.params = { ip(8, 1) };
	CHECK(w.drawables->applyHouseColorRequest(r));
	CHECK(tower.ownerColorFor(tower.entries()[0]) == 0xFF112233u);
	CHECK(lateTower.ownerColorFor(lateTower.entries()[0]) == 0xFF112233u);
	CHECK(always.houseColorShown());

	r.action = "SHOW_WEATHER";
	CHECK_FALSE(w.drawables->applyHouseColorRequest(r));
}

namespace
{
// { draw modules whose OkToChangeModelColor is on, all model draw modules } of an object
std::pair<int, int> tintedDraws(RetailObjectWorld &world, const char *name)
{
	const ThingTemplate *t = world.things().findTemplate(name);
	REQUIRE_MESSAGE(t != nullptr, name);
	std::pair<int, int> n{ 0, 0 };
	for (const ThingTemplate::Nugget &d : t->getFinalOverride()->drawModules().nuggets())
	{
		n.first += W3DModelDrawModuleData::takesOwnerColor(d.data.get()) ? 1 : 0;
		n.second += dynamic_cast<const W3DModelDrawModuleData *>(d.data.get()) ? 1 : 0;
	}
	return n;
}

void checkRetailColors(retailtest::Mount *mount, const char *what)
{
	if (!mount)
	{
		retailtest::printSkip(what);
		return;
	}
	REQUIRE_MESSAGE(mount->fs != nullptr, mount->error);
	std::string error;
	RetailObjectWorld world(*mount->fs);
	REQUIRE_MESSAGE(world.load(&error), error);
	// the neutral buildings whose INI says No keep their own colours whoever holds them; a soldier takes its owner's
	CHECK(tintedDraws(world, "Inn") == std::pair<int, int>(0, 1));
	CHECK(tintedDraws(world, "Outpost") == std::pair<int, int>(0, 1));
	// (its own W3DHordeModelDraw says Yes; the stars of StunDrawModuleSmall.inc, a second model draw, say nothing: the default No)
	CHECK(tintedDraws(world, "GondorFighter") == std::pair<int, int>(1, 2));
	// the factions nobody plays have a grey of their own
	MapObjectOptions options;
	REQUIRE_MESSAGE(MapObjectGameData::loadPlayerTemplates(*mount->fs, options, &error), error);
	for (const char *faction : { "FactionCivilian", "FactionNeutral", "FactionObserver" })
	{
		REQUIRE_MESSAGE(options.factionColors.count(faction) == 1, faction);
		CHECK(options.factionColors.at(faction) == 0x404040u);
	}
}
} // namespace

TEST_CASE("team colours retail: RotWK 2.01's neutral buildings take no owner's colour, its unplayed factions are 0x404040")
{
	checkRetailColors(retailtest::pureMount(), "team colours retail (RotWK 2.01)");
}

TEST_CASE("team colours retail: BFME2 1.06's neutral buildings take no owner's colour, its unplayed factions are 0x404040")
{
	checkRetailColors(retailtest::bfme2Mount(), "team colours retail (BFME2 1.06)");
}
