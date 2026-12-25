// OpenBFME unit tests. GPL-3.0.
// GameInfo::adjustSlotsForMap (RW 0x80171A, BFME2 0x80052C; SkirmishGameSetup::adjustSlotsForMap): a network host's slots follow the starts of its map. The
// expected slots are worked out by hand from the disassembly. The lobby screens that call it: test_mp2_lan_lobby.cpp, test_online4_screens.cpp.

#include "doctest.h"

#include "GameClient/GUI/Skirmish/SkirmishGameSetup.h"
#include "GameClient/GUI/Skirmish/SkirmishSetup.h"

#include <string>
#include <vector>

namespace
{
class Maps : public SkirmishSetupSource
{
public:
	std::vector<SkirmishFaction> fac;
	std::vector<SkirmishColor> col;
	std::vector<MapCacheEntry> map;
	std::vector<int> cash;
	const std::vector<SkirmishFaction> &factions() const override { return fac; }
	const std::vector<SkirmishColor> &colors() const override { return col; }
	const std::vector<MapCacheEntry> &maps() const override { return map; }
	int defaultStartingCash() const override { return 1000; }
	const std::vector<int> &startingCashChoices() const override { return cash; }
	int mapContentsMask(const MapCacheEntry &) const override { return 1; }
	bool fileExists(const std::string &) const override { return false; }
	bool hasFileSystem() const override { return false; }
	Maps()
	{
		for (int players : { 2, 4, 8, 12 })
		{
			MapCacheEntry m;
			m.name = m.rawName = nameOf(players);
			m.numPlayers = players;
			m.isMultiplayer = true;
			map.push_back(m);
		}
	}
	static std::string nameOf(int players) { return "maps/m" + std::to_string(players) + "/m" + std::to_string(players) + ".map"; }
};

// one letter a slot: P a player, A a computer, o open, - closed
std::string slotsOf(const SkirmishGameInfo &info)
{
	std::string out;
	for (const SkirmishGameSlot &s : info.slots)
	{
		out += s.isHuman() ? 'P' : s.isAI() ? 'A' : s.state == SLOT_OPEN ? 'o' : '-';
	}
	return out;
}
} // namespace

TEST_CASE("lobby slots: a network game opens as many slots as its map has starts and closes the rest (RW 0x80171A)")
{
	Maps maps;
	SkirmishGameSetup setup(maps, nullptr);
	std::string error;
	REQUIRE_MESSAGE(setup.init(u"Host", 1, Maps::nameOf(2), &error), error);
	setup.setNetwork(0);
	REQUIRE(setup.setSlotState(1, SLOT_CLOSED, u""));
	const auto on = [&](int players) {
		REQUIRE(setup.setMap(Maps::nameOf(players)));
		setup.adjustSlotsForMap();
		return slotsOf(setup.info());
	};
	const std::string none8(8, '-');
	CHECK(on(2) == "Po------" + none8);
	CHECK(on(8) == "Pooooooo" + none8);
	CHECK(on(4) == "Pooo----" + none8);
	CHECK(on(12) == "Pooooooooooo----"); // OpenBFME's maps with more than eight starts
	CHECK(on(2) == "Po------" + none8);

	// slots in use keep their place and count; nobody is sent away from a map with fewer starts
	REQUIRE(on(8) == "Pooooooo" + none8);
	REQUIRE(setup.setSlotState(5, SLOT_HARD_AI, u""));
	REQUIRE(setup.setSlotTeam(5, 1));
	CHECK(on(4) == "Poo--A--" + none8);
	CHECK(setup.info().slots[5].state == SLOT_HARD_AI);
	CHECK(setup.info().slots[5].teamNumber == 1);
	CHECK(on(2) == "P----A--" + none8);
	REQUIRE(setup.setSlotState(3, SLOT_EASY_AI, u""));
	CHECK(on(2) == "P--A-A--" + none8);
	CHECK(on(4) == "Po-A-A--" + none8);

	// a map the cache does not have changes nothing (RW 0x80174D)
	SkirmishGameInfo unknown = setup.info();
	unknown.mapName = "maps/gone/gone.map";
	setup.adjustSlotsForMap(unknown);
	CHECK(slotsOf(unknown) == "Po-A-A--" + none8);
}

TEST_CASE("lobby slots: War of the Ring opens only up to two humans, and a challenge room only its second slot")
{
	Maps maps;
	SkirmishGameSetup setup(maps, nullptr);
	std::string error;
	REQUIRE_MESSAGE(setup.init(u"Host", 1, Maps::nameOf(8), &error), error);
	setup.setNetwork(0);
	REQUIRE(setup.setSlotState(1, SLOT_CLOSED, u""));
	SkirmishGameInfo info = setup.info();
	const std::string none8(8, '-');
	info.gameMode = 1;
	setup.adjustSlotsForMap(info);
	CHECK(slotsOf(info) == "Po------" + none8);
	info.slots[1].state = SLOT_PLAYER;
	setup.adjustSlotsForMap(info);
	CHECK(slotsOf(info) == "PP------" + none8);
	info.gameMode = 0;
	setup.adjustSlotsForMap(info);
	CHECK(slotsOf(info) == "PPoooooo" + none8);

	info = setup.info();
	setup.adjustSlotsForMap(info, 2);
	CHECK(slotsOf(info) == "Po------" + none8);
}
