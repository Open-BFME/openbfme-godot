// OpenBFME. GPL-3.0.
// Tests for the opt-in Command Point Scaling OpenBFME rule (Common/CommandPoints.h, Common/MpGameRules.h).

#include "Common/CommandPoints.h"
#include "Common/MpGameRules.h"
#include "Common/Recorder.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/EconomySettings.h"
#include "GameNetwork/GameInfo.h"
#include "GameNetwork/LANLobby.h"
#include "GameNetwork/NetPacket.h"
#include "GameNetwork/OnlineStart.h"
#include "GameNetwork/ProfileIdentity.h"

#include "doctest.h"

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace
{
bool noFilter(const ObjectFilter &) { return false; }

std::uint32_t hashOf(const CommandPoints &cp)
{
	StateHasher h;
	cp.crc(h);
	return h.value();
}

std::uint32_t hashOf(const EconomyContext &ctx)
{
	StateHasher h;
	ctx.crc(h);
	return h.value();
}
} // namespace

TEST_CASE("scale command points: default Cap-only keeps retail RW 0x6A7DE2 behaviour and unchanged CRC")
{
	CommandPoints cpDefault;
	cpDefault.reset();
	CommandPointsSource src;
	src.start = 100;
	src.cap = 1000;
	src.lobbyPercent = 10000; // 100X
	src.applyLobbyPercent = true;
	src.scaleAll = false;
	cpDefault.init(0, src);

	CHECK(cpDefault.getCap() == 100000);
	CHECK(cpDefault.getBase() == 100);
	CHECK_FALSE(cpDefault.scaleAll());
	CHECK(cpDefault.getLimit(noFilter) == 100);
	cpDefault.addBonus(50);
	CHECK(cpDefault.getLimit(noFilter) == 150);
	cpDefault.addRecord(50, 7, nullptr);
	CHECK(cpDefault.getLimit(noFilter) == 200);
	cpDefault.removeBonus(50);
	CHECK(cpDefault.getLimit(noFilter) == 150);

	// Exact same CRC as an unscaled pool with the same resulting cap (m_scaleAll=false hashes nothing extra).
	CommandPoints cpSameCap;
	cpSameCap.reset();
	CommandPointsSource capSrc;
	capSrc.start = 100;
	capSrc.cap = 100000;
	capSrc.applyLobbyPercent = false;
	cpSameCap.init(0, capSrc);
	cpSameCap.addRecord(50, 7, nullptr);
	CHECK(hashOf(cpDefault) == hashOf(cpSameCap));

	EconomyContext ctxOff;
	EconomyContext ctxBaseline;
	ctxOff.lobbyCommandPointPercent = 10000;
	ctxBaseline.lobbyCommandPointPercent = 10000;
	CHECK(hashOf(ctxOff) == hashOf(ctxBaseline));

	EconomyContext ctxOn = ctxOff;
	ctxOn.scaleCommandPoints = true;
	CHECK(hashOf(ctxOn) != hashOf(ctxOff));
}

TEST_CASE("scale command points: Base + Gained + Cap scales starting CP, bonuses, and records at 100X, 4X, HalfX without int32 overflow")
{
	CommandPoints cp;
	cp.reset();
	CommandPointsSource src;
	src.start = 100;
	src.cap = 1000;
	src.lobbyPercent = 10000; // 100X
	src.applyLobbyPercent = true;
	src.scaleAll = true;
	cp.init(0, src);

	CHECK(cp.scaleAll());
	CHECK(cp.lobbyPercent() == 10000);
	CHECK(cp.getCap() == 100000);
	CHECK(cp.getLimit(noFilter) == 10000);
	cp.addBonus(50);
	CHECK(cp.getLimit(noFilter) == 15000);
	cp.addRecord(50, 11, nullptr);
	CHECK(cp.getLimit(noFilter) == 20000);
	cp.removeBonus(50);
	CHECK(cp.getLimit(noFilter) == 15000);
	// Reaching cap clamps cleanly.
	cp.addBonus(900);
	CHECK(cp.getLimit(noFilter) == 100000);
	// Very large bonus must clamp instead of wrapping int32.
	cp.addBonus(500000000);
	CHECK(cp.getLimit(noFilter) == 100000);

	// 4X
	cp.reset();
	src.start = 100;
	src.cap = 1000;
	src.lobbyPercent = 400;
	cp.init(0, src);
	CHECK(cp.getCap() == 4000);
	CHECK(cp.getLimit(noFilter) == 400);
	cp.addBonus(50);
	CHECK(cp.getLimit(noFilter) == 600);

	// HalfX (50%)
	cp.reset();
	src.start = 100;
	src.cap = 1000;
	src.lobbyPercent = 50;
	cp.init(0, src);
	CHECK(cp.getCap() == 500);
	CHECK(cp.getLimit(noFilter) == 50);
	cp.addBonus(50);
	CHECK(cp.getLimit(noFilter) == 75);

	// Overflow guard on cap itself when lobbyPercent * cap > INT32_MAX
	cp.reset();
	src.start = 100;
	src.cap = 50000000;
	src.lobbyPercent = 10000;
	cp.init(0, src);
	CHECK(cp.getCap() == std::numeric_limits<std::int32_t>::max());

	// ThirdX (33%) truncation toward zero, and negative bonus handling
	cp.reset();
	src.start = 100;
	src.cap = 1000;
	src.lobbyPercent = 33;
	cp.init(0, src);
	CHECK(cp.getCap() == 330);
	CHECK(cp.getLimit(noFilter) == 33);
	cp.addBonus(-50);
	CHECK(cp.getLimit(noFilter) == 16);

	// Extreme lobbyPercent and bonus must not trigger signed 64-bit overflow UB
	cp.reset();
	src.start = 1000000000;
	src.cap = std::numeric_limits<std::int32_t>::max();
	src.lobbyPercent = std::numeric_limits<std::int32_t>::max();
	cp.init(0, src);
	cp.addBonus(std::numeric_limits<std::int32_t>::max());
	cp.addRecord(std::numeric_limits<std::int32_t>::max(), 1, nullptr);
	CHECK(cp.getLimit(noFilter) == std::numeric_limits<std::int32_t>::max());

	// setFromScript clears scaling so script base and cap remain symmetric
	cp.setFromScript(200, 1000);
	CHECK_FALSE(cp.scaleAll());
	CHECK(cp.lobbyPercent() == 100);
	CHECK(cp.getBase() == 200);
	CHECK(cp.getCap() == 1000);

	// Re-init with applyLobbyPercent == false clears prior m_scaleAll
	src.start = 100;
	src.cap = 1000;
	src.lobbyPercent = 10000;
	src.applyLobbyPercent = true;
	src.scaleAll = true;
	cp.init(0, src);
	REQUIRE(cp.scaleAll());
	src.applyLobbyPercent = false;
	cp.init(0, src);
	CHECK_FALSE(cp.scaleAll());
	CHECK(cp.lobbyPercent() == 100);
}

TEST_CASE("scale command points: xfer v2 round-trip and v1 backwards compatibility")
{
	CommandPoints cp;
	cp.reset();
	CommandPointsSource src;
	src.start = 100;
	src.cap = 1000;
	src.lobbyPercent = 10000;
	src.applyLobbyPercent = true;
	src.scaleAll = true;
	cp.init(0, src);
	cp.addBonus(25);
	cp.addRecord(10, 4, nullptr);

	XferSave save;
	cp.xfer(save);
	CHECK(save.data().front() == 2);

	CommandPoints loaded;
	loaded.reset();
	XferLoad load(save.data());
	loaded.xfer(load);
	CHECK(load.atEnd());
	CHECK(loaded.scaleAll());
	CHECK(loaded.lobbyPercent() == 10000);
	CHECK(loaded.getCap() == 100000);
	CHECK(loaded.getLimit(noFilter) == 13500);
	CHECK(hashOf(loaded) == hashOf(cp));

	// Version 1 bytes (without the two trailing fields) load cleanly as unscaled.
	std::vector<std::uint8_t> v1 = save.data();
	v1[0] = 1;
	v1.resize(v1.size() - 5); // remove bool (1) + int32 (4)
	CommandPoints loadedV1;
	loadedV1.reset();
	XferLoad loadV1(v1);
	loadedV1.xfer(loadV1);
	CHECK(loadV1.atEnd());
	CHECK_FALSE(loadedV1.scaleAll());
	CHECK(loadedV1.lobbyPercent() == 100);
	CHECK(loadedV1.getLimit(noFilter) == 135);
}

TEST_CASE("scale command points: GameInfo, NetPacket, LANLobby, and Replay round-trips")
{
	SkirmishGameInfo g;
	g.mapName = "maps/test";
	g.rules = MpGameRules::defaults(RULES_MODE_SKIRMISH);
	g.rules[RULE_COMMAND_POINT_FACTOR] = 10000;
	g.slots[0].state = SLOT_PLAYER;
	g.slots[0].name = u"Host";
	g.slots[1].state = SLOT_EASY_AI;
	g.slots[1].name = u"AI";
	SkirmishGameInfo other = g;
	other.scaleCommandPoints = true;
	CHECK_FALSE(g == other);

	// NetPacket round-trip with scaleCpField = true
	NetByteWriter w;
	NetPacket::writeGameInfo(w, other, true, true);
	NetByteReader r(w.data());
	SkirmishGameInfo out;
	std::string error;
	REQUIRE_MESSAGE(NetPacket::readGameInfo(r, out, &error, false, true, true, true, true), error);
	CHECK(r.atEnd());
	CHECK(out.scaleCommandPoints);
	CHECK(out == other);

	// LANLobby round-trip
	LobbyStart start;
	start.game.game = other;
	start.networkSlot[0] = true;
	const std::vector<std::uint8_t> startBytes = LANLobby::encodeStart(start);
	LobbyStart startOut;
	REQUIRE_MESSAGE(LANLobby::decodeStart(startBytes, startOut, &error), error);
	CHECK(startOut.game.game.scaleCommandPoints);

	// Replay round-trip: default writes v11 (v12 battle), enabled writes v13 (v14 battle)
	ReplayHeader h;
	h.profile = ProfileIdentity::fromText("test profile\n");
	h.game.game = g;
	h.recordingSlot = 0;
	ReplayWriter writerOff;
	writerOff.setKeepCopy(true);
	REQUIRE_MESSAGE(writerOff.open("", h, &error), error);
	writerOff.recordHash(0, 42);
	std::vector<std::uint8_t> bytesOff;
	REQUIRE_MESSAGE(writerOff.logUpTo(0, 42, bytesOff, &error), error);
	CHECK(bytesOff[8] == 11);
	ReplayFile parsedOff;
	REQUIRE_MESSAGE(ReplayFile::parse(bytesOff, parsedOff, &error), error);
	CHECK_FALSE(parsedOff.header.game.game.scaleCommandPoints);

	h.game.game = other;
	ReplayWriter writerOn;
	writerOn.setKeepCopy(true);
	REQUIRE_MESSAGE(writerOn.open("", h, &error), error);
	writerOn.recordHash(0, 42);
	std::vector<std::uint8_t> bytesOn;
	REQUIRE_MESSAGE(writerOn.logUpTo(0, 42, bytesOn, &error), error);
	CHECK(bytesOn[8] == 13);
	ReplayFile parsedOn;
	REQUIRE_MESSAGE(ReplayFile::parse(bytesOn, parsedOn, &error), error);
	CHECK(parsedOn.header.game.game.scaleCommandPoints);

	h.game.livingWorldBattle.active = true;
	h.game.livingWorldBattle.ownerSlot = 0;
	ReplayWriter writerBattleOn;
	writerBattleOn.setKeepCopy(true);
	REQUIRE_MESSAGE(writerBattleOn.open("", h, &error), error);
	writerBattleOn.recordHash(0, 42);
	std::vector<std::uint8_t> bytesBattleOn;
	REQUIRE_MESSAGE(writerBattleOn.logUpTo(0, 42, bytesBattleOn, &error), error);
	CHECK(bytesBattleOn[8] == 14);
	ReplayFile parsedBattleOn;
	REQUIRE_MESSAGE(ReplayFile::parse(bytesBattleOn, parsedBattleOn, &error), error);
	CHECK(parsedBattleOn.header.game.game.scaleCommandPoints);
	CHECK(parsedBattleOn.header.game.livingWorldBattle.active);

	// Mode-0 check on wire: War of the Ring with scaleCommandPoints = true is refused
	SkirmishGameInfo badWotr = other;
	badWotr.gameMode = 1;
	badWotr.scenario = "TestScenario";
	NetByteWriter wBad;
	NetPacket::writeGameInfo(wBad, badWotr, true, true);
	NetByteReader rBad(wBad.data());
	SkirmishGameInfo badOut;
	CHECK_FALSE(NetPacket::readGameInfo(rBad, badOut, &error, false, true, true, true, true));
	CHECK(error == "GameInfo Command Point Scaling is Open Play only");

	// 16-slot extended LANLobby START (v13) with scaleCommandPoints = true
	LobbyStart wide = start;
	wide.game.game.mapStartCount = 16;
	const std::vector<std::uint8_t> wideBytes = LANLobby::encodeStart(wide);
	CHECK(wideBytes[3] == 13);
	LobbyStart wideOut;
	REQUIRE_MESSAGE(LANLobby::decodeStart(wideBytes, wideOut, &error), error);
	CHECK(wideOut.game.game.scaleCommandPoints);
	CHECK(wideOut.game.game.mapStartCount == 16);
}
