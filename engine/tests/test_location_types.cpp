// OpenBFME unit tests. GPL-3.0.
// The two power types whose own location test RW 0x82DFB7 makes: SPECIAL_TOGGLE_MOUNTED (0x38, RW 0x82E150 .. 0x82E17E: an attacking giant bird does not
// land; RW 0x82E184: no cliff) and SPECIAL_GRAB_PASSENGER (0x27, RW 0x82EDBC: a grabbable tree within the tree query's 5.0 + 7.0). Retail data on "map mp fall back 4p".

#include "doctest.h"
#include "HudTestUtil.h"

#include "Common/Player.h"
#include "Common/SpecialPower.h"
#include "GameLogic/ActionManager.h"
#include "GameLogic/AI/AIPathfindHost.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Map/TerrainTrees.h"
#include "GameLogic/Module/GiantBirdAIUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/System/ShroudManager.h"

#include <cmath>
#include <string>

namespace
{
constexpr float kFrom = 600.0f, kTo = 3000.0f; // away from the map's edge

const SpecialPowerTemplate *power(const char *name)
{
	const SpecialPowerTemplate *t = TheSpecialPowerStore->findSpecialPowerTemplate(name);
	REQUIRE_MESSAGE(t, name);
	return t;
}

void showMap(hudtest::Rig &rig)
{
	rig.logic().shroud()->revealMapForPlayerPermanently(rig.local->getPlayerIndex());
}
} // namespace

TEST_CASE("location types retail: a fell beast lands on open ground, not on a cliff and not while it attacks")
{
	if (!hudtest::haveWorld("location types mount"))
	{
		return;
	}
	hudtest::Rig rig(hudtest::shared(), "map mp fall back 4p", "FactionMordor");
	auto ctx = hudtest::shared().world->enterContext();
	showMap(rig);
	Coord3D open{}, cliff{};
	bool haveOpen = false, haveCliff = false;
	const PathfindTerrain *terrain = rig.logic().aiWorld()->pathfinder().terrainView();
	REQUIRE(terrain);
	for (float y = kFrom; y < kTo && !(haveOpen && haveCliff); y += 50.0f)
	{
		for (float x = kFrom; x < kTo; x += 50.0f)
		{
			if (!haveOpen && rig.clearGround(x, y, 60.0f))
			{
				open = Coord3D{ x, y, 0.0f };
				haveOpen = true;
			}
			if (!haveCliff && terrain->isCliffCell(x, y))
			{
				cliff = Coord3D{ x, y, 0.0f };
				haveCliff = true;
			}
		}
	}
	REQUIRE(haveOpen);
	REQUIRE(haveCliff);
	Object *beast = rig.make("MordorWitchKingOnFellBeast", open.x, open.y);
	rig.frame(20);
	auto *ai = dynamic_cast<GiantBirdAIUpdate *>(beast->getAIUpdateInterface());
	REQUIRE(ai);
	const SpecialPowerTemplate *land = power("SpecialAbilityToggleMountedFromFellBeast");
	const Coord3D spot{ open.x + 20.0f, open.y, 0.0f };
	CHECK(ActionManager::canDoSpecialPowerAtLocation(*beast, spot, land, 0));
	CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*beast, cliff, land, 0));
	ai->setAttacking(true);
	CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*beast, spot, land, 0));
	ai->setAttacking(false);
	CHECK(ActionManager::canDoSpecialPowerAtLocation(*beast, spot, land, 0));
}

TEST_CASE("location types retail: a troll's grab at a place wants a grabbable tree within 5.0 + the tree query's 7.0 of it")
{
	if (!hudtest::haveWorld("location types grab"))
	{
		return;
	}
	hudtest::Rig rig(hudtest::shared(), "map mp fall back 4p", "FactionMordor");
	auto ctx = hudtest::shared().world->enterContext();
	showMap(rig);
	TerrainTrees &trees = rig.logic().trees();
	// a tree with a side on which no other tree is that near the point 13 beside it
	const Coord3D sides[] = { { 1.0f, 0.0f, 0.0f }, { -1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, -1.0f, 0.0f } };
	Coord3D at{}, side{};
	bool found = false;
	for (const TerrainTrees::Record &t : trees.records())
	{
		const Coord3D p = t.position;
		if (found || t.clientId == 0 || t.toppled || !t.grabbable || p.x < kFrom || p.y < kFrom || p.x > kTo || p.y > kTo)
		{
			continue;
		}
		for (const Coord3D &s : sides)
		{
			if (!trees.findClosestTree(Coord3D{ p.x + 13.0f * s.x, p.y + 13.0f * s.y, p.z }, 5.0f, true, 1))
			{
				at = p;
				side = s;
				found = true;
				break;
			}
		}
	}
	REQUIRE(found);
	const Coord3D open = rig.freeSpot(at.x, at.y, 60.0f);
	Object *troll = rig.make("MordorMountainTroll", open.x, open.y);
	rig.frame(20);
	const SpecialPowerTemplate *grab = power("SpecialAbilityGrabPassenger");
	// a troll comes with a rock in its hands and may grab nothing then (RejectedConditions WEAPON_TOGGLE): the player puts it away
	CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*troll, at, grab, 0));
	CommandButton rock;
	rock.m_command = GUI_COMMAND_TOGGLE_WEAPONSET;
	troll->doCommandButton(&rock, CMD_FROM_PLAYER, false);
	rig.frame(1);
	const auto beside = [&](float distance) { return Coord3D{ at.x + distance * side.x, at.y + distance * side.y, at.z }; };
	CHECK(ActionManager::canDoSpecialPowerAtLocation(*troll, at, grab, 0));
	CHECK(ActionManager::canDoSpecialPowerAtLocation(*troll, beside(11.0f), grab, 0));
	CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*troll, beside(13.0f), grab, 0));
}
