// OpenBFME unit tests. GPL-3.0.
// Who sees a stealthed unit on the radar (RW 0x44DFBA with RW 0x694C0D): its own player, blinking; nobody else while it is undetected, an ally neither;
// everyone, without blinking, once it is detected. Retail data on "map mp fall back 4p".

#include "doctest.h"
#include "HudTestUtil.h"

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "GameClient/LogicSnapshot.h"
#include "GameClient/Radar.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/System/InvisibilityManager.h"

#include <algorithm>
#include <vector>

namespace
{
unsigned status(const char *name)
{
	const int i = ObjectTemplateInfoBuilder::objectStatusIndex(name);
	REQUIRE_MESSAGE(i != -1, name);
	return (unsigned)i;
}
} // namespace

TEST_CASE("radar stealth retail: a hidden unit blinks for its own player only; a detected one is drawn as it is for everyone")
{
	if (!hudtest::haveWorld("radar stealth"))
	{
		return;
	}
	hudtest::Rig rig(hudtest::shared(), "map mp fall back 4p", "FactionMen", "FactionMen"); // Player_3: an ally
	auto ctx = hudtest::shared().world->enterContext();
	GameLogic &logic = rig.logic();
	Player *me = rig.local;
	const Player *other = logic.players().getNeutralPlayer();
	REQUIRE(other);
	REQUIRE(other != me);
	Object *unit = rig.make("GondorFighter", 1000.0f, 1000.0f);
	rig.frame(2);
	auto seenBy = [&](const Player *p) {
		ObjectSnapshot::RadarEntry e;
		Radar::captureObject(logic, *unit, p, e);
		return (int)e.stealth;
	};
	CHECK(seenBy(me) == Radar::STEALTH_NONE);
	CHECK(seenBy(other) == Radar::STEALTH_NONE);
	unit->setStatus(status("STEALTHED"), true);
	CHECK(seenBy(me) == Radar::STEALTH_BLINKS);
	CHECK(seenBy(other) == Radar::STEALTH_LEFT_OUT);
	// each of the three ways to be detected ends both
	for (const char *how : { "DETECTED", "INVISIBLE_DETECTED", "INVISIBLE_DETECTED_BY_FRIEND" })
	{
		CAPTURE(how);
		unit->setStatus(status(how), true);
		CHECK(seenBy(me) == Radar::STEALTH_NONE);
		CHECK(seenBy(other) == Radar::STEALTH_NONE);
		unit->setStatus(status(how), false);
	}
	CHECK(seenBy(me) == Radar::STEALTH_BLINKS);
	// the lists of all objects (blips) follow the same rule, for an ally too, from the logic and from the snapshot
	Player *ally = logic.players().findPlayerWithName("Player_3");
	REQUIRE(ally);
	REQUIRE(me->getRelationship(ally->getDefaultTeam()) == ALLIES);
	Radar radar(rig.input->context());
	REQUIRE(radar.setupFromTerrain());
	const auto listed = [&](Player *p) {
		logic.players().setLocalPlayer(p);
		const auto has = [&](const std::vector<Radar::Blip> &blips) {
			return std::any_of(blips.begin(), blips.end(), [&](const Radar::Blip &b) { return b.object == unit->getID(); });
		};
		const bool live = has(radar.blips(256));
		CHECK(has(radar.blips(*LogicSnapshot::build(logic, nullptr, false, 0), 256, p->getPlayerIndex())) == live);
		logic.players().setLocalPlayer(me);
		return live;
	};
	CHECK(listed(me));
	CHECK_FALSE(listed(ally));
	unit->setStatus(status("DETECTED"), true);
	CHECK(listed(ally));
	unit->setStatus(status("DETECTED"), false);
	// detected by a friend only: this rule draws it plainly, but an enemy's view still hides it (RW 0x81AA67, look 5) and with it the radar (RW 0x6D86D8)
	Player *enemy = logic.players().findPlayerWithName("Player_2");
	REQUIRE(enemy);
	unit->setStatus(status("INVISIBLE_DETECTED_BY_FRIEND"), true);
	CHECK(seenBy(enemy) == Radar::STEALTH_NONE);
	CHECK(InvisibilityManager::clientLook(*unit, enemy) == 5);
	CHECK_FALSE(listed(enemy));
	CHECK(listed(ally));
}
