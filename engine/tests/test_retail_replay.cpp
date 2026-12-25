// OpenBFME. GPL-3.0.
// Unit tests for Common/RetailReplay.{h,cpp}: retail BFME2RPL parser, strict validation,
// NewGameMessage conversion, and RetailReplayPlayback CRC comparison (runs without retail files).

#include "doctest.h"

#include "Common/RetailReplay.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace
{
void pushU8(std::vector<std::uint8_t> &b, std::uint8_t v)
{
	b.push_back(v);
}

void pushU16(std::vector<std::uint8_t> &b, std::uint16_t v)
{
	b.push_back((std::uint8_t)(v & 0xFFu));
	b.push_back((std::uint8_t)((v >> 8) & 0xFFu));
}

void pushU32(std::vector<std::uint8_t> &b, std::uint32_t v)
{
	b.push_back((std::uint8_t)(v & 0xFFu));
	b.push_back((std::uint8_t)((v >> 8) & 0xFFu));
	b.push_back((std::uint8_t)((v >> 16) & 0xFFu));
	b.push_back((std::uint8_t)((v >> 24) & 0xFFu));
}

void pushI32(std::vector<std::uint8_t> &b, std::int32_t v)
{
	std::uint32_t u = 0;
	std::memcpy(&u, &v, sizeof(u));
	pushU32(b, u);
}

void pushF32(std::vector<std::uint8_t> &b, float v)
{
	std::uint32_t u = 0;
	std::memcpy(&u, &v, sizeof(u));
	pushU32(b, u);
}

void pushWStr(std::vector<std::uint8_t> &b, const std::string &ascii)
{
	for (unsigned char c : ascii)
	{
		pushU16(b, (std::uint16_t)c);
	}
	pushU16(b, 0);
}

void pushAStr(std::vector<std::uint8_t> &b, const std::string &s)
{
	b.insert(b.end(), s.begin(), s.end());
	b.push_back(0);
}

const std::string kDefaultOptions =
	"M=387maps/map test;MC=384A860D;MS=1234;SD=801010171;GSID=329D;GT=0;SI=-1;"
	"GR=1 0 1 100 1000 -1 -1 -1 -1 -1 ;"
	"S=HAlice,AA94501,8094,TT,1,0,0,0,-10,1,0:"
	"CB,-1,-1,1,1,0,0:O:X:X:X:X:X:;";

std::vector<std::uint8_t> buildHeader(const std::string &options = kDefaultOptions, const std::string &localSlot = "0",
	std::uint32_t frameCount = 200, std::int32_t startingMoney = 0,
	const std::vector<std::pair<int, std::vector<std::uint8_t>>> &heroes = {})
{
	std::vector<std::uint8_t> b;
	const char magic[8] = { 'B', 'F', 'M', 'E', '2', 'R', 'P', 'L' };
	b.insert(b.end(), magic, magic + 8);
	pushU32(b, 1785962368u); // startTime
	pushU32(b, 1785964000u); // endTime
	pushU32(b, frameCount);
	pushU32(b, 100u);        // netCrcInterval
	pushI32(b, -1);          // desyncFrame
	pushU8(b, 0);            // flag0x1C
	for (int i = 0; i < 8; ++i) pushU8(b, 0);
	pushWStr(b, "Last Replay");
	const std::uint16_t st[8] = { 2026, 12, 1, 21, 10, 0, 0, 0 };
	for (std::uint16_t x : st) pushU16(b, x);
	pushWStr(b, "2.01");
	pushWStr(b, "2007-03-30 19:47:21");
	pushU32(b, 0x249EFCACu); // iniCrc
	pushU8(b, 0);            // fastGamePlay
	pushI32(b, startingMoney);
	pushAStr(b, options);
	pushAStr(b, localSlot);
	for (int slot = 0; slot < 8; ++slot)
	{
		const std::vector<std::uint8_t> *blob = nullptr;
		for (const auto &kv : heroes)
		{
			if (kv.first == slot)
			{
				blob = &kv.second;
				break;
			}
		}
		if (!blob)
		{
			pushU8(b, 0);
		}
		else
		{
			pushU8(b, 1);
			pushU32(b, (std::uint32_t)blob->size());
			b.insert(b.end(), blob->begin(), blob->end());
		}
	}
	pushI32(b, 1); // difficulty
	pushI32(b, 1); // originalGameMode
	pushI32(b, 0); // rankPoints
	pushI32(b, 0); // maxFps
	return b;
}

void appendRawMsg(std::vector<std::uint8_t> &b, std::uint32_t frame, std::uint32_t type, std::int32_t player,
	const std::vector<std::pair<std::uint8_t, std::vector<std::uint8_t>>> &argGroups,
	const std::vector<std::uint8_t> &counts = {})
{
	pushU32(b, frame);
	pushU32(b, type);
	pushI32(b, player);
	pushU8(b, (std::uint8_t)argGroups.size());
	for (std::size_t i = 0; i < argGroups.size(); ++i)
	{
		pushU8(b, argGroups[i].first);
		pushU8(b, i < counts.size() ? counts[i] : 1u);
	}
	for (const auto &g : argGroups)
	{
		b.insert(b.end(), g.second.begin(), g.second.end());
	}
}

void appendCrcMsg(std::vector<std::uint8_t> &b, std::uint32_t frame, std::int32_t player, std::uint32_t crc, std::uint32_t logicFrame, bool fiveArgs = true)
{
	std::vector<std::uint8_t> gCrc, gTs, gFlags;
	pushU32(gCrc, crc);
	pushU32(gTs, 0u);
	pushU32(gTs, logicFrame);
	pushU8(gFlags, 0u);
	if (fiveArgs) pushU8(gFlags, 0u);
	appendRawMsg(b, frame, MSG_LOGIC_CRC, player,
		{ { (std::uint8_t)ARGUMENTDATATYPE_INTEGER, gCrc },
		  { (std::uint8_t)ARGUMENTDATATYPE_TIMESTAMP, gTs },
		  { (std::uint8_t)ARGUMENTDATATYPE_BOOLEAN, gFlags } },
		{ (std::uint8_t)1u, (std::uint8_t)2u, (std::uint8_t)(fiveArgs ? 2u : 1u) });
}
} // namespace

TEST_CASE("RetailReplay: parses header, options, logic commands, CRCs, and completeness")
{
	std::vector<std::uint8_t> data = buildHeader(kDefaultOptions, "0", 200, 0);

	// Frame 5: MSG_CREATE_SELECTED_GROUP (bool=true, object_id=42)
	std::vector<std::uint8_t> gBool{ 1u };
	std::vector<std::uint8_t> gObj;
	pushU32(gObj, 42u);
	appendRawMsg(data, 5, MSG_CREATE_SELECTED_GROUP, 3,
		{ { (std::uint8_t)ARGUMENTDATATYPE_BOOLEAN, gBool }, { (std::uint8_t)ARGUMENTDATATYPE_OBJECTID, gObj } });

	// Frame 10: MSG_DO_MOVETO (location=(12.5, 34.0, 1.25))
	std::vector<std::uint8_t> gLoc;
	pushF32(gLoc, 12.5f);
	pushF32(gLoc, 34.0f);
	pushF32(gLoc, 1.25f);
	appendRawMsg(data, 10, MSG_DO_MOVETO, 3, { { (std::uint8_t)ARGUMENTDATATYPE_LOCATION, gLoc } });

	// Frame 12: MSG_SET_REPLAY_CAMERA (stream control, not a logic command)
	appendRawMsg(data, 12, MSG_SET_REPLAY_CAMERA, 3, { { (std::uint8_t)ARGUMENTDATATYPE_LOCATION, gLoc } });

	// Frame 15: MSG_SET_BEACON_TEXT (carries WIDECHAR -> recorded in droppedMessages, never silently mutilated)
	std::vector<std::uint8_t> gWide;
	pushU16(gWide, 'A');
	appendRawMsg(data, 15, MSG_SET_BEACON_TEXT, 3, { { (std::uint8_t)ARGUMENTDATATYPE_WIDECHAR, gWide } });

	// Retail CRC checkpoints at logic frame 100 (agreement) and 200 (cross-player desync)
	appendCrcMsg(data, 101, 3, 0x11223344u, 100, true);
	appendCrcMsg(data, 102, 4, 0x11223344u, 100, false);
	appendCrcMsg(data, 201, 3, 0xAAAAAAAAu, 200, true);
	appendCrcMsg(data, 202, 4, 0xBBBBBBBBu, 200, true);

	// Terminal MSG_CLEAR_GAME_DATA at frame 205
	appendRawMsg(data, 205, RetailReplayFile::kMsgClearGameData, 3, {});

	RetailReplayFile rf;
	std::string error;
	REQUIRE(RetailReplayFile::parse(data, rf, &error));
	CHECK(error.empty());
	CHECK(rf.complete == true);
	CHECK(rf.incompleteReasons.empty());
	CHECK(rf.leftoverBytes == 0);
	CHECK(rf.lastMessageFrame == 205);
	CHECK(rf.targetFinalFrame() == 205);
	CHECK(rf.totalMessages == 9);
	CHECK(rf.streamControlMessages == 2); // MSG_SET_REPLAY_CAMERA + MSG_CLEAR_GAME_DATA
	CHECK(rf.convertedCommandCount() == 2);
	CHECK(rf.header.frameCount == 200);
	CHECK(rf.header.localSlot == 0);
	CHECK(rf.header.options.mapContentsMask == 0x387u);
	CHECK(rf.header.options.mapPath == "maps/map test");
	CHECK(rf.header.options.mapCrc == 0x384A860Du);
	CHECK(rf.header.options.seed == 801010171);
	CHECK(rf.header.options.gameRules[RULE_INITIAL_RESOURCES] == 1000);
	CHECK(rf.header.options.slots[0].kind == RetailReplaySlot::Kind::Human);
	CHECK(rf.header.options.slots[0].name == "Alice");
	CHECK(rf.header.options.slots[0].handicap == -10);
	CHECK(rf.header.options.slots[1].kind == RetailReplaySlot::Kind::AI);
	CHECK(rf.header.options.slots[1].aiState == SLOT_BRUTAL_AI);
	CHECK(rf.header.options.slots[2].kind == RetailReplaySlot::Kind::Open);
	CHECK(rf.header.options.slots[3].kind == RetailReplaySlot::Kind::Closed);

	REQUIRE(rf.frames.count(5) == 1);
	REQUIRE(rf.frames[5].size() == 1);
	CHECK(rf.frames[5][0].getType() == MSG_CREATE_SELECTED_GROUP);
	CHECK(rf.frames[5][0].getPlayerIndex() == 3);
	REQUIRE(rf.frames[5][0].getArgumentCount() == 2);
	CHECK(rf.frames[5][0].getArgument(0)->boolean == true);
	CHECK(rf.frames[5][0].getArgument(1)->objectID == 42u);

	REQUIRE(rf.frames.count(10) == 1);
	REQUIRE(rf.frames[10].size() == 1);
	CHECK(rf.frames[10][0].getArgument(0)->location.x == 12.5f);
	CHECK(rf.frames[10][0].getArgument(0)->location.y == 34.0f);
	CHECK(rf.frames[10][0].getArgument(0)->location.z == 1.25f);

	REQUIRE(rf.droppedMessages.size() == 1);
	CHECK(rf.droppedMessages[0].frame == 15);
	CHECK(rf.droppedMessages[0].type == (std::uint32_t)MSG_SET_BEACON_TEXT);

	REQUIRE(rf.crcRecords.size() == 4);
	REQUIRE(rf.crcByLogicFrame.size() == 2);
	CHECK(rf.crcByLogicFrame[100][3] == std::vector<std::uint32_t>{ 0x11223344u });
	CHECK(rf.crcByLogicFrame[200][4] == std::vector<std::uint32_t>{ 0xBBBBBBBBu });

	// RetailReplayPlayback checks CRC matching, mismatching, and retail cross-player desync classification
	RetailReplayPlayback playback(rf);
	CHECK(playback.stopFrame() == 205);
	CHECK(playback.hashWanted(100) == true);
	CHECK(playback.hashWanted(200) == true);
	CHECK(playback.hashWanted(101) == false);

	FrameBatch batch;
	REQUIRE(playback.acquire(5, batch));
	CHECK(batch.commands.size() == 1);
	CHECK(playback.commandsFed() == 1);

	FrameCompletion c100;
	c100.frame = 100;
	c100.hashed = true;
	c100.hash = 0x11223344u;
	playback.completed(c100);
	CHECK(playback.crcCheckpointsCompared() == 1);
	CHECK(playback.crcCheckpointsMatched() == 1);
	CHECK(playback.crcCheckpointsMismatched() == 0);
	CHECK(playback.hasCrcMismatch() == false);

	FrameCompletion c200;
	c200.frame = 200;
	c200.hashed = true;
	c200.hash = 0xAAAAAAAAu;
	playback.completed(c200);
	CHECK(playback.crcCheckpointsCompared() == 2);
	CHECK(playback.crcCheckpointsRetailDesync() == 1);
	CHECK(playback.hasCrcMismatch() == false);
}

TEST_CASE("RetailReplay: strict errors on bad magic, malformed options, invalid bool, bad CRC signature, and trailing truncation")
{
	RetailReplayFile rf;
	std::string error;

	// Bad magic
	std::vector<std::uint8_t> badMagic(32, 0);
	CHECK_FALSE(RetailReplayFile::parse(badMagic, rf, &error));
	CHECK(error.find("BFME2RPL") != std::string::npos);

	// Invalid boolean byte (2)
	std::vector<std::uint8_t> badBool = buildHeader(kDefaultOptions, "0", 10, 0);
	appendRawMsg(badBool, 5, MSG_CREATE_SELECTED_GROUP, 3, { { (std::uint8_t)ARGUMENTDATATYPE_BOOLEAN, { 2u } } });
	CHECK_FALSE(RetailReplayFile::parse(badBool, rf, &error));
	CHECK(error.find("boolean argument byte is 2") != std::string::npos);

	// Invalid MSG_LOGIC_CRC signature (missing timestamps)
	std::vector<std::uint8_t> badCrc = buildHeader(kDefaultOptions, "0", 10, 0);
	std::vector<std::uint8_t> gCrc;
	pushU32(gCrc, 0x1234u);
	appendRawMsg(badCrc, 10, MSG_LOGIC_CRC, 3, { { (std::uint8_t)ARGUMENTDATATYPE_INTEGER, gCrc } });
	CHECK_FALSE(RetailReplayFile::parse(badCrc, rf, &error));
	CHECK(error.find("MSG_LOGIC_CRC") != std::string::npos);

	// Missing option key
	std::vector<std::uint8_t> badOpts = buildHeader("MC=1234;", "0", 10, 0);
	CHECK_FALSE(RetailReplayFile::parse(badOpts, rf, &error));
	CHECK(error.find("missing field") != std::string::npos);

	// Partial trailing message is reported as leftoverBytes + incomplete (never silent)
	std::vector<std::uint8_t> partial = buildHeader(kDefaultOptions, "0", 50, 0);
	appendRawMsg(partial, 10, MSG_DO_STOP, 3, {});
	partial.insert(partial.end(), { 1, 2, 3, 4, 5 });
	REQUIRE(RetailReplayFile::parse(partial, rf, &error));
	CHECK(rf.complete == false);
	CHECK(rf.leftoverBytes == 5);
	CHECK(rf.incompleteReasons.size() == 3); // leftover bytes, missing MSG_CLEAR_GAME_DATA, declared 50 > last 10
}

TEST_CASE("RetailReplay: buildNewGameMessage resolves normalized map path, rules, cash, and rejects bad slots")
{
	std::vector<std::uint8_t> data = buildHeader(kDefaultOptions, "0", 10, 0);
	appendRawMsg(data, 10, RetailReplayFile::kMsgClearGameData, 3, {});

	RetailReplayFile rf;
	std::string error;
	REQUIRE(RetailReplayFile::parse(data, rf, &error));

	MapCacheEntry entry;
	entry.name = "maps/map test/map test.map";
	entry.numPlayers = 4;
	std::vector<MapCacheEntry> maps{ entry };

	NewGameMessage msg;
	REQUIRE(rf.buildNewGameMessage(maps, 10, 8, SimulationProfile::Faithful, msg, &error));
	CHECK(msg.mode == NewGameMode::Skirmish);
	CHECK(msg.game.mapName == "maps/map test/map test.map");
	CHECK(msg.game.seed == 801010171u);
	CHECK(msg.game.startingCash == 1000); // from GR[RULE_INITIAL_RESOURCES] since header.startingMoney == 0
	CHECK(msg.game.slots[0].state == SLOT_PLAYER);
	CHECK(msg.game.slots[0].name == u"Alice");
	CHECK(msg.game.slots[0].handicap == -10);
	CHECK(msg.game.slots[1].state == SLOT_BRUTAL_AI);
	CHECK(msg.game.slots[2].state == SLOT_OPEN);
	CHECK(msg.game.slots[3].state == SLOT_CLOSED);

	// issue #627: a user map: MC is the CRC of the .map alone, which the setup turns into OpenBFME's over the files beside it; another .map is refused by name
	{
		std::string userOpts = kDefaultOptions;
		const std::size_t mapAt = userOpts.find("maps/map test;");
		REQUIRE(mapAt != std::string::npos);
		userOpts.replace(mapAt, 14, "UserData/Maps/map test;");
		std::vector<std::uint8_t> userData = buildHeader(userOpts, "0", 10, 0);
		appendRawMsg(userData, 10, RetailReplayFile::kMsgClearGameData, 3, {});
		RetailReplayFile userRf;
		REQUIRE_MESSAGE(RetailReplayFile::parse(userData, userRf, &error), error);
		MapCacheEntry user = entry;
		user.name = "userdata/maps/map test/map test.map";
		user.isUserMap = true;
		user.fileSize = 1234;
		user.fileCRC = 0x77u;
		user.mapFileCRC = 0x384A860Du;
		NewGameMessage own;
		REQUIRE_MESSAGE(userRf.buildNewGameMessage({ user }, 10, 8, SimulationProfile::Faithful, own, &error), error);
		CHECK(own.game.mapName == user.name);
		CHECK(own.game.mapCRC == 0x77u);
		CHECK(own.game.mapSize == 1234u);
		const std::string changed = "the user map 'userdata/maps/map test/map test.map' is not the one this retail replay was made with: its .map changed";
		user.mapFileCRC = 0x77u;
		CHECK_FALSE(userRf.buildNewGameMessage({ user }, 10, 8, SimulationProfile::Faithful, own, &error));
		CHECK(error == changed);
		user.mapFileCRC = 0x384A860Du;
		user.fileSize = 1235;
		CHECK_FALSE(userRf.buildNewGameMessage({ user }, 10, 8, SimulationProfile::Faithful, own, &error));
		CHECK(error == changed);
	}

	// Missing map must fail loudly
	std::vector<MapCacheEntry> noMaps;
	CHECK_FALSE(rf.buildNewGameMessage(noMaps, 10, 8, SimulationProfile::Faithful, msg, &error));
	CHECK(error.find("not in the map cache") != std::string::npos);

	// Out-of-range player template must fail loudly
	CHECK_FALSE(rf.buildNewGameMessage(maps, 0, 8, SimulationProfile::Faithful, msg, &error));
	CHECK(error.find("player template") != std::string::npos);

	// Non-skirmish GT=1 must fail loudly
	std::string wotrOpts = kDefaultOptions;
	const std::size_t gtPos = wotrOpts.find("GT=0;");
	REQUIRE(gtPos != std::string::npos);
	wotrOpts.replace(gtPos, 5, "GT=1;");
	std::vector<std::uint8_t> wotrData = buildHeader(wotrOpts, "0", 10, 0);
	appendRawMsg(wotrData, 10, RetailReplayFile::kMsgClearGameData, 3, {});
	RetailReplayFile wotrRf;
	REQUIRE(RetailReplayFile::parse(wotrData, wotrRf, &error));
	CHECK_FALSE(wotrRf.buildNewGameMessage(maps, 10, 8, SimulationProfile::Faithful, msg, &error));
	CHECK(error.find("GT=1") != std::string::npos);

	// Non-human local_slot must fail loudly
	std::vector<std::uint8_t> badLocal = buildHeader(kDefaultOptions, "1", 10, 0);
	appendRawMsg(badLocal, 10, RetailReplayFile::kMsgClearGameData, 3, {});
	RetailReplayFile badLocalRf;
	REQUIRE(RetailReplayFile::parse(badLocal, badLocalRf, &error));
	CHECK_FALSE(badLocalRf.buildNewGameMessage(maps, 10, 8, SimulationProfile::Faithful, msg, &error));
	CHECK(error.find("not a human slot") != std::string::npos);

	// Negative starting_money must fail loudly
	std::vector<std::uint8_t> negMoney = buildHeader(kDefaultOptions, "0", 10, -50);
	appendRawMsg(negMoney, 10, RetailReplayFile::kMsgClearGameData, 3, {});
	RetailReplayFile negMoneyRf;
	REQUIRE(RetailReplayFile::parse(negMoney, negMoneyRf, &error));
	CHECK_FALSE(negMoneyRf.buildNewGameMessage(maps, 10, 8, SimulationProfile::Faithful, msg, &error));
	CHECK(error.find("negative starting_money") != std::string::npos);

	// Create-a-Hero blob when GR[AllowCustomHeroes] == 0 must fail loudly
	std::string noHeroOpts = kDefaultOptions;
	const std::size_t grPos = noHeroOpts.find("GR=1 ");
	REQUIRE(grPos != std::string::npos);
	noHeroOpts.replace(grPos, 5, "GR=0 ");
	std::vector<std::uint8_t> noHeroData = buildHeader(noHeroOpts, "0", 10, 0, { { 0, { 1, 2, 3, 4 } } });
	appendRawMsg(noHeroData, 10, RetailReplayFile::kMsgClearGameData, 3, {});
	RetailReplayFile noHeroRf;
	REQUIRE(RetailReplayFile::parse(noHeroData, noHeroRf, &error));
	CHECK_FALSE(noHeroRf.buildNewGameMessage(maps, 10, 8, SimulationProfile::Faithful, msg, &error));
	CHECK(error.find("AllowCustomHeroes") != std::string::npos);

	// RetailReplayPlayback with maxFrame == 1 reports finished immediately
	RetailReplayPlayback singleFramePlayback(rf, 1);
	CHECK(singleFramePlayback.stopFrame() == 1);
	CHECK(singleFramePlayback.finished() == true);
}
