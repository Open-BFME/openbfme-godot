// OpenBFME unit tests. GPL-3.0.
// A troll pulls a tree out of the ground: its button (AutoPickUpUpdate RW 0x8998F0 .. 0x899995) sends its grab power to the closest grabbable tree, the
// grab (RW 0x8540D4 .. 0x854112) turns the map's tree into an object (RW 0x68449B, TerrainTrees::makeTreeObject), the troll holds it and hits with it.
// Retail data on a retail map ("map mp fall back 4p").

#include "doctest.h"
#include "HudTestUtil.h"

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/StateHash.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameClient/ControlBarCommands.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/Weapon.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Map/TerrainTrees.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Object/Object.h"

#include <cmath>
#include <string>
#include <vector>

namespace
{
const TerrainTrees::Record *record(hudtest::Rig &rig, std::uint32_t clientId)
{
	for (const TerrainTrees::Record &t : rig.logic().trees().records())
	{
		if (t.clientId == clientId)
		{
			return &t;
		}
	}
	return nullptr;
}

// a standing grabbable tree away from the map's edge, with open ground `side` to its west
const TerrainTrees::Record *standingTree(hudtest::Rig &rig, float side)
{
	for (const TerrainTrees::Record &t : rig.logic().trees().records())
	{
		const bool inside = t.position.x > 600.0f && t.position.y > 600.0f && t.position.x < 3000.0f && t.position.y < 3000.0f;
		if (inside && t.clientId != 0 && !t.toppled && t.grabbable && rig.clearGround(t.position.x - side, t.position.y, 20.0f))
		{
			return &t;
		}
	}
	return nullptr;
}

size_t removals(const TerrainTrees &trees, std::uint32_t clientId)
{
	size_t n = 0;
	for (const TerrainTrees::Event &e : trees.events())
	{
		n += e.kind == TerrainTrees::Event::REMOVE_NOW && e.clientId == clientId ? 1 : 0;
	}
	return n;
}
} // namespace

TEST_CASE("troll tree retail: the Mountain and the Cave Troll's tree button: the troll pulls the closest tree out, holds it and hits with it")
{
	if (!hudtest::haveWorld("troll tree"))
	{
		return;
	}
	const char *unit = nullptr;
	SUBCASE("Mountain Troll") { unit = "MordorMountainTroll"; }
	SUBCASE("Cave Troll") { unit = "GoblinCaveTroll"; }
	hudtest::Rig rig(hudtest::shared(), "map mp fall back 4p", "FactionMordor");
	auto ctx = hudtest::shared().world->enterContext();
	const TerrainTrees::Record *near = standingTree(rig, 60.0f);
	REQUIRE(near);
	Object *troll = rig.make(unit, near->position.x - 60.0f, near->position.y);
	REQUIRE(troll);
	rig.frame(20); // a new unit is disabled for its first frames
	const TerrainTrees::Record *closest = rig.logic().trees().findClosestTree(*troll->getPosition(), 300.0f, true, 1);
	REQUIRE(closest);
	const std::uint32_t id = closest->clientId;
	const Coord3D at = closest->position;
	const ThingTemplate *tmpl = closest->tmpl;
	// a troll comes with a rock in its hands (its DoCommandUpgrade presses the rock button) and grabs nothing then (RejectedConditions WEAPON_TOGGLE): the player puts it away
	CHECK(troll->testModelCondition(CombatNames::modelCondition("WEAPONSET_TOGGLE_1")));
	CommandButton rock;
	rock.m_command = GUI_COMMAND_TOGGLE_WEAPONSET;
	troll->doCommandButton(&rock, CMD_FROM_PLAYER, false);
	rig.frame(1);
	REQUIRE_FALSE(troll->testModelCondition(CombatNames::modelCondition("WEAPONSET_TOGGLE_1")));
	CommandButton b;
	b.m_command = GUI_COMMAND_WAKE_AUTO_PICKUP;
	b.m_options = 0x4000u; // OPTION_TWO, the trees
	troll->doCommandButton(&b, CMD_FROM_PLAYER, false);
	ContainModuleInterface *contain = troll->getContain();
	REQUIRE(contain);
	int frames = 0;
	while (contain->getContainCount() == 0 && frames < 200)
	{
		rig.frame(1);
		++frames;
	}
	MESSAGE(std::string(unit) << " holds " << tmpl->getName() << " from (" << at.x << ", " << at.y << ") after " << frames << " frames");
	REQUIRE(contain->getContainCount() == 1);
	Object *tree = contain->getContainedItemsList()->front();
	CHECK(tree->getTemplate()->getName() == tmpl->getName());
	CHECK(tree->getContainedBy() == troll);
	CHECK(tree->getControllingPlayer() == rig.logic().players().getNeutralPlayer());
	// the map's own tree is gone, for the logic and (at once, no fall) for the picture
	CHECK(record(rig, id) == nullptr);
	CHECK(removals(rig.logic().trees(), id) == 1);
	rig.frame(20);
	// the contain's TypeOneForWeaponSet = CLUB: the troll hits with the tree
	ObjectWeapons *weapons = troll->getWeapons();
	REQUIRE(weapons);
	REQUIRE(weapons->currentWeapon());
	CHECK(weapons->currentWeapon()->getTemplate()->getName() == "MordorCaveTrollClubSwing");
	// a second press while it holds one does nothing
	const size_t events = rig.logic().trees().events().size();
	troll->doCommandButton(&b, CMD_FROM_PLAYER, false);
	rig.frame(60);
	CHECK(contain->getContainCount() == 1);
	CHECK(rig.logic().trees().events().size() == events);
}

TEST_CASE("troll tree retail: a tree becomes the neutral player's object at its place, once; with no tree there nothing is made")
{
	if (!hudtest::haveWorld("troll tree object"))
	{
		return;
	}
	hudtest::Rig rig(hudtest::shared(), "map mp fall back 4p", "FactionMordor");
	auto ctx = hudtest::shared().world->enterContext();
	TerrainTrees &trees = rig.logic().trees();
	const TerrainTrees::Record *t = standingTree(rig, 60.0f);
	REQUIRE(t);
	const std::uint32_t id = t->clientId;
	const Coord3D at = t->position;
	const ThingTemplate *tmpl = t->tmpl;
	StateHasher before;
	trees.crc(before);
	Object *made = trees.makeTreeObject(at);
	REQUIRE(made);
	CHECK(made->getTemplate() == tmpl);
	CHECK(made->getPosition()->x == at.x);
	CHECK(made->getPosition()->y == at.y);
	CHECK(made->getPosition()->z == at.z);
	CHECK(record(rig, id) == nullptr);
	CHECK(removals(trees, id) == 1);
	StateHasher after;
	trees.crc(after);
	CHECK(before.value() != after.value()); // both peers must have lost the same tree
	// off the map's trees
	const size_t events = trees.events().size();
	CHECK(trees.makeTreeObject(Coord3D{ -5000.0f, -5000.0f, 0.0f }) == nullptr);
	CHECK(trees.events().size() == events);
}
