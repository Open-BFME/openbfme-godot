// OpenBFME unit tests. GPL-3.0.
// What a map says about an object it places (MapObjectLoop): RotWK applies these settings before the object is complete (RW 0x62E147, then onBuildComplete at
// 0x62E176), so a horde makes its men and a transport its passengers by them, and gives the upgrade list once the objects stand (RW 0x62F8EA -> 0x693A9A).
#include "doctest.h"
#include "CombatTestUtil.h"
#include "HudTestUtil.h"
#include "StealthArena.h"

#include "Common/Upgrade.h"
#include "GameClient/LiveGame.h"
#include "GameClient/MapUtil.h"
#include "GameLogic/MapObjectLoop.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"

#include <algorithm>
#include <deque>
#include <sstream>
#include <string>
#include <vector>

namespace
{
// a map with a few placed objects, all of them Alice's
struct PlacedMap
{
	LoadedMap map;
	MapObjectDrawables classified;
	std::deque<MapTemplateInfo> infos; // the records point into it

	Dict &place(const std::string &name, const std::string &owner)
	{
		MapTemplateInfo &info = infos.emplace_back();
		info.name = name;
		MapObjectDrawable d;
		d.objectIndex = map.chunks.objects.size();
		d.info = &info;
		d.position = { 200.0f + 100.0f * (float)d.objectIndex, 300.0f, 0.0f };
		d.owner = owner;
		classified.drawables.push_back(d);
		return map.chunks.objects.emplace_back().m_properties;
	}
};

const char kWagon[] =
	"Object Passenger\n"
	"  KindOf = INFANTRY SELECTABLE\n"
	"  TransportSlotCount = 1\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"End\n"
	"Object Wagon\n"
	"  KindOf = VEHICLE SELECTABLE\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 500\n"
	"  End\n"
	"  Behavior = TransportContain ModuleTag_Contain\n"
	"    InitialPayload = Passenger 2\n"
	"    Slots = 2\n"
	"    PassengerFilter = NONE +INFANTRY\n"
	"  End\n"
	"End\n";

struct MapWorld : combattest::CombatWorld
{
	PlacedMap placed;
	MapObjectLoopResult result;

	MapWorld() : combattest::CombatWorld(kWagon) {}

	Dict &place(const std::string &name) { return placed.place(name, "teamAlice"); }
	void load()
	{
		result = MapObjectLoop::create(*logic, placed.map, placed.classified, nullptr);
		REQUIRE(result.errors.empty());
		REQUIRE(result.ownerFallbacks.empty());
	}
	Object *object(size_t i) { return logic->findObjectByID(result.ids.at(i)); }
};
} // namespace

TEST_CASE("map settings: a horde placed with a low health starts with that share of its men")
{
	struct Case
	{
		int percent;
		size_t men; // of SwordHorde's 6
	};
	for (const Case &c : { Case{ 100, 6 }, Case{ 90, 6 }, Case{ 75, 5 }, Case{ 50, 3 }, Case{ 25, 2 }, Case{ 5, 1 }, Case{ 0, 6 }, Case{ 150, 6 } })
	{
		CAPTURE(c.percent);
		MapWorld w;
		w.place("SwordHorde").setInt("objectInitialHealth", c.percent);
		w.load();
		Object *horde = w.object(0);
		CHECK(w.membersOf(horde).size() == c.men);
		CHECK(w.result.contained == c.men);
		CHECK(horde->getBodyModule()->getHealth() == 1.0f); // the horde object keeps its own health
		w.frames(2);
		REQUIRE(w.logic->findObjectByID(horde->getID()) == horde);
		CHECK(w.membersOf(horde).size() == c.men);
		// the men left close up: the front rank (the first three slots) is filled before anybody stands in the second
		const std::vector<Object *> men = w.membersOf(horde);
		const auto inFront = std::count_if(men.begin(), men.end(), [&](const Object *man) {
			return dynamic_cast<HordeContain *>(horde->getContain())->getMemberSlot(man) < 3;
		});
		CHECK((size_t)inFront == std::min<size_t>(3, c.men));
	}
}

TEST_CASE("map settings: a horde placed without a health has all its men, and another object takes the health itself")
{
	MapWorld w;
	w.place("SwordHorde");
	w.place("Swordsman").setInt("objectInitialHealth", 50);
	w.load();
	CHECK(w.membersOf(w.object(0)).size() == 6);
	const BodyModuleInterface *body = w.object(1)->getBodyModule();
	CHECK(body->getHealth() == body->getMaxHealth() * 0.5f);
}

TEST_CASE("map settings: the men of a horde the map makes indestructible are indestructible")
{
	MapWorld w;
	w.place("SwordHorde").setBool("objectIndestructible", true);
	w.place("SwordHorde");
	w.load();
	for (size_t i = 0; i < 2; ++i)
	{
		for (const Object *man : w.membersOf(w.object(i)))
		{
			CHECK(man->getBodyModule()->isIndestructible() == (i == 0));
		}
	}
}

TEST_CASE("map settings: the passengers of a transport the map makes indestructible are indestructible, and a transport is filled once it is complete")
{
	MapWorld w;
	w.place("Wagon").setBool("objectIndestructible", true);
	w.place("Wagon");
	w.load();
	for (size_t i = 0; i < 2; ++i)
	{
		const std::vector<Object *> riders = w.membersOf(w.object(i));
		REQUIRE(riders.size() == 2);
		for (const Object *rider : riders)
		{
			CHECK(rider->getBodyModule()->isIndestructible() == (i == 0));
		}
	}
	Object *wagon = w.logic->newObject(w.w.things.findTemplate("Wagon"), w.teamA(), ObjectStatusMaskType{});
	REQUIRE(wagon);
	CHECK(w.membersOf(wagon).empty()); // RW 0x869ED4: nobody is aboard before onBuildComplete
	wagon->friend_onBuildComplete();
	wagon->friend_onBuildComplete();
	CHECK(w.membersOf(wagon).size() == 2);
}

TEST_CASE("map settings: every man of a horde gets the upgrades the map lists for it, unless one of them has the upgrade already")
{
	MapWorld w;
	const UpgradeTemplate *first = TheUpgradeCenter->findUpgrade("Upgrade_Basic"), *second = TheUpgradeCenter->findUpgrade("Upgrade_Harvest");
	REQUIRE(first);
	REQUIRE(second);
	w.place("SwordHorde").setAsciiString("objectUpgradesList", "Upgrade_Basic\tUpgrade_NoSuchThing  Upgrade_Harvest ");
	w.place("Swordsman").setAsciiString("objectUpgradesList", "Upgrade_Harvest");
	w.load();
	CHECK(w.result.upgradesGranted == 3);
	const std::vector<Object *> men = w.membersOf(w.object(0));
	REQUIRE(men.size() == 6);
	for (const Object *man : men)
	{
		CHECK(man->hasUpgrade(first));
		CHECK(man->hasUpgrade(second));
	}
	CHECK_FALSE(w.object(1)->hasUpgrade(first));
	CHECK(w.object(1)->hasUpgrade(second));

	Object *other = w.unit("SwordHorde", 'A', 300, 600);
	HordeContain &horde = *dynamic_cast<HordeContain *>(other->getContain());
	other->giveUpgradeSelf(first);
	CHECK_FALSE(horde.hasMemberWithUpgrade(*first)); // the horde object's own upgrade is not one of its men's
	w.membersOf(other).back()->giveUpgradeSelf(first);
	CHECK(horde.hasMemberWithUpgrade(*first));
}

TEST_CASE("map settings retail: the hordes of Amon Sul start with the men and the upgrades their map gives them")
{
	if (!hudtest::haveWorld("map settings"))
	{
		return;
	}
	hudtest::SharedWorld &s = hudtest::shared();
	auto context = s.world->enterContext();
	ArchiveW3DFileSource source(*s.mount->fs);
	WW3DAssetManager assets(source);
	LiveGame game(*s.world, *s.mount->fs, assets, s.options);
	LiveGame::Options options;
	options.mapName = "map ang amon sul";
	options.seed = 7;
	std::string error;
	REQUIRE_MESSAGE(game.load(options, &error), error);
	const MapObjectLoopResult loop = game.report().loop;
	std::vector<size_t> weakened; // the men of each horde placed with less than its full health
	size_t upgraded = 0;
	for (size_t i = 0; i < loop.ids.size(); ++i)
	{
		Object *horde = game.logic().findObjectByID(loop.ids[i]);
		if (!horde || !dynamic_cast<HordeContain *>(horde->getContain()))
		{
			continue;
		}
		const std::vector<Object *> men = stealthtest::membersOf(*horde);
		const Dict &properties = game.map().chunks.objects.at(loop.objectIndices[i]).m_properties;
		CAPTURE(horde->getTemplate()->getName());
		if (properties.getInt("objectInitialHealth") != 100)
		{
			weakened.push_back(men.size());
		}
		std::istringstream names(properties.getAsciiString("objectUpgradesList"));
		size_t listed = 0;
		for (std::string name; names >> name; ++listed)
		{
			const UpgradeTemplate *upgrade = TheUpgradeCenter->findUpgrade(name);
			REQUIRE_MESSAGE(upgrade, name);
			for (const Object *man : men)
			{
				CHECK_MESSAGE(man->hasUpgrade(upgrade), name);
			}
		}
		upgraded += listed > 0 ? 1 : 0;
	}
	CHECK(weakened == std::vector<size_t>{ 5, 5, 4 }); // hillmen at 25 %: two hordes of 20 spearmen and one of 15 slingers
	CHECK(upgraded == 22);
}
