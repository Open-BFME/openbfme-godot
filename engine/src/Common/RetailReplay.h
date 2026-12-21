// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (Common/Recorder.cpp).
//
// RetailReplay: parser and LiveGameFrameDriver playback for retail Rise of the Witch-king 2.01 / BFME2 1.06
// replays (*.BfME2Replay, magic "BFME2RPL"). Supports both Original and Enhanced simulation profiles for offline
// retail-vs-OpenBFME parity auditing and telemetry diffing (tools/replay/replay_diff.py).
//
// SOURCES:
//   * BFME2 1.06 decompilation (Open-BFME/BFME2-Rebuild Code/GameEngine/Source/Common/Recorder.cpp; RVA + 0x400000 = VA):
//       RecorderClass::readArgument       RVA 0x0037AF88 / BFME2 0x0077AF88 (11 GameMessageArgumentDataType widths)
//       RecorderClass::writeToFile        RVA 0x0037B461 / BFME2 0x0077B461 (frame u32, type u32, player i32, numTypes u8, pairs, args)
//       RecorderClass::appendNextCommand  RVA 0x0037B7F6 / BFME2 0x0077B7F6 (stream decoding, skips MSG_CLEAR_GAME_DATA / BEGIN_NETWORK)
//       RecorderClass::logGameEnd         RVA 0x0037AE4E / BFME2 0x0077AE4E (end_time +0x0C, frame_count +0x10)
//       RecorderClass::playbackFile       RVA 0x0037D1E6 / BFME2 0x0077D1E6 (header tail: difficulty, originalGameMode, rankPoints, maxFPS)
//   * RotWK 2.01 / BFME2 1.06 game_options string (verified in GameClient/GUI/Skirmish/SkirmishGameRecord.h):
//       GameInfoToAsciiString             RW 0x8023C1 / BFME2 0x800AF8
//       ParseAsciiStringToGameInfo        RW 0x802DBA / BFME2 0x80116B
//   * tools/replay/rotwk_replay.py (RotWK 2.01 header offsets and GameLogic::update 0x62e805 MSG_LOGIC_CRC 4/5-arg signature)
//     and ZH Common/Recorder.cpp.
//
// No silent fallbacks: malformed headers, invalid option fields, bad boolean bytes, malformed MSG_LOGIC_CRC
// signatures, unresolvable map names, or invalid slot parameters return false with a named error. Non-stream-control
// commands carrying argument types not yet represented in OpenBFME's GameMessageArgument (DRAWABLEID, TEAMID, PIXEL,
// PIXELREGION, TIMESTAMP, WIDECHAR, or unknown > 10) or non-finite floats are recorded in `droppedMessages` and never
// silently fed with shifted arguments.

#pragma once

#include "Common/MpGameRules.h"
#include "Common/SimulationProfile.h"
#include "GameClient/LiveGameFrameDriver.h"
#include "GameClient/MapCache.h"
#include "GameLogic/GameMessage.h"
#include "GameNetwork/GameInfo.h"
#include "GameNetwork/Network.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

struct RetailReplaySlot
{
	enum class Kind
	{
		Open,
		Closed,
		Human,
		AI
	};

	Kind kind = Kind::Closed;
	std::string name; ///< human slot name (raw ASCII/Latin-1 as recorded in game_options)
	std::uint32_t ip = 0;
	int port = 0;
	bool accepted = false;
	bool hasMap = false;
	SlotState aiState = SLOT_CLOSED; ///< SLOT_EASY_AI .. SLOT_BRUTAL_AI when kind == Kind::AI
	int color = -1;
	int playerTemplate = -1;
	int startPos = -1;
	int team = -1;
	int handicap = 0; ///< retail GameSlot + 0x20
	int extra40 = 0;  ///< retail human GameSlot + 0x40
	int heroByte = 0; ///< retail GameSlot hero byte
};

struct RetailReplayOptions
{
	std::uint32_t mapContentsMask = 0;
	std::string mapPath;
	std::uint32_t mapCrc = 0;
	std::int32_t mapSize = 0;
	std::int32_t seed = 0;
	std::uint32_t gsid = 0;
	std::int32_t gameType = 0;
	std::int32_t scenarioIndex = -1;
	GameRules gameRules = MpGameRules::none();
	std::array<RetailReplaySlot, LEGACY_MAX_SLOTS> slots{};
};

struct RetailReplayHeroBlob
{
	int slot = -1;
	std::vector<std::uint8_t> bytes;
};

struct RetailReplayHeader
{
	std::uint32_t startTime = 0;
	std::uint32_t endTime = 0;
	std::uint32_t frameCount = 0;
	std::uint32_t netCrcInterval = 0;
	std::int32_t desyncFrame = -1;
	std::uint8_t flag0x1C = 0;
	std::array<std::uint8_t, LEGACY_MAX_SLOTS> playerDisconnected{};
	std::u16string replayName;
	std::array<std::uint16_t, 8> systemTime{}; ///< year, month, dayOfWeek, day, hour, minute, second, ms
	std::u16string version;
	std::u16string buildTime;
	std::uint32_t iniCrc = 0;
	std::uint8_t fastGamePlay = 0;
	std::int32_t startingMoney = 0;
	std::string gameOptionsRaw;
	int localSlot = -1;
	std::vector<RetailReplayHeroBlob> createAHeroes;
	std::int32_t difficulty = 0;
	std::int32_t originalGameMode = 0;
	std::int32_t rankPoints = 0;
	std::int32_t maxFps = 0;
	std::size_t headerSize = 0;
	RetailReplayOptions options;
};

struct RetailReplayCrcRecord
{
	UnsignedInt frame = 0;        ///< stream frame on which MSG_LOGIC_CRC arrived
	int player = -1;              ///< issuing player index
	std::uint32_t crc = 0;        ///< 32-bit retail logic CRC
	std::uint32_t auxTimestamp = 0;
	UnsignedInt logicFrame = 0;   ///< logic frame that the CRC hashes
	std::vector<std::uint8_t> flags;
};

struct RetailReplayDroppedMessage
{
	UnsignedInt frame = 0;
	std::uint32_t type = 0;
	int player = -1;
	std::string reason;
};

struct RetailReplayFile
{
	static constexpr std::size_t kMaxBytes = 256u << 20;
	static constexpr std::uint32_t kMsgClearGameData = 29;

	RetailReplayHeader header;
	/// Converted network logic commands indexed by retail frame number.
	std::map<UnsignedInt, std::vector<GameMessage>> frames;
	/// Every parsed MSG_LOGIC_CRC record in stream order.
	std::vector<RetailReplayCrcRecord> crcRecords;
	/// Retail CRCs grouped by logicFrame -> player -> list of values (preserves duplicates).
	std::map<UnsignedInt, std::map<int, std::vector<std::uint32_t>>> crcByLogicFrame;
	/// Commands that could not be converted into OpenBFME GameMessages (never silently dropped).
	std::vector<RetailReplayDroppedMessage> droppedMessages;
	UnsignedInt lastMessageFrame = 0;
	std::size_t totalMessages = 0;
	std::size_t streamControlMessages = 0;
	std::size_t leftoverBytes = 0;
	bool complete = false;
	std::vector<std::string> incompleteReasons;

	UnsignedInt targetFinalFrame() const
	{
		return header.frameCount > lastMessageFrame ? header.frameCount : lastMessageFrame;
	}
	unsigned long long convertedCommandCount() const;

	static bool load(const std::string &path, RetailReplayFile &out, std::string *error);
	static bool parse(const std::vector<std::uint8_t> &bytes, RetailReplayFile &out, std::string *error);
	static bool parseOptions(const std::string &text, RetailReplayOptions &out, std::string *error);

	/// Builds an OpenBFME NewGameMessage from the parsed retail header against the mounted map cache and store limits.
	/// Returns false with a named error if the game type is not skirmish/MP (GT != 0), the map is absent from
	/// `maps`, or any slot's colour, template, start position, team, handicap, or Create-a-Hero blob is invalid.
	bool buildNewGameMessage(const std::vector<MapCacheEntry> &maps, int templateCount, int numColors,
		SimulationProfile profile, NewGameMessage &out, std::string *error) const;
};

/// Plays a parsed retail .BfME2Replay through LiveGame's frame-driver interface, comparing OpenBFME's
/// state hash against retail MSG_LOGIC_CRC checkpoints when available.
class RetailReplayPlayback : public LiveGameFrameDriver
{
public:
	RetailReplayPlayback(const RetailReplayFile &replay, UnsignedInt maxFrame = 0);

	Capture capture() const override;
	bool hashWanted(UnsignedInt frame) const override;
	void pump(UnsignedInt protocolFrame, CommandList &pending) override;
	bool acquire(UnsignedInt frame, FrameBatch &out) override;
	void completed(const FrameCompletion &c) override;

	UnsignedInt stopFrame() const { return m_stopFrame; }
	bool finished() const { return m_stopFrame <= 1 || (m_pumped && m_protocolFrame >= m_stopFrame); }

	struct CrcMismatch
	{
		UnsignedInt frame = 0;
		std::uint32_t retailCrc = 0;
		std::uint32_t playedHash = 0;
	};

	bool hasCrcMismatch() const { return m_hasMismatch; }
	const CrcMismatch &firstCrcMismatch() const { return m_firstMismatch; }
	unsigned long long crcCheckpointsCompared() const { return m_crcCompared; }
	unsigned long long crcCheckpointsMatched() const { return m_crcMatched; }
	unsigned long long crcCheckpointsMismatched() const { return m_crcMismatched; }
	unsigned long long crcCheckpointsRetailDesync() const { return m_crcRetailDesync; }
	unsigned long long commandsFed() const { return m_commandsFed; }
	unsigned long long frameZeroCommandsSkipped() const { return m_frameZeroSkipped; }
	unsigned long long localInputIgnored() const { return m_localIgnored; }

private:
	const RetailReplayFile &m_replay;
	UnsignedInt m_stopFrame = 0;
	UnsignedInt m_protocolFrame = 0;
	bool m_pumped = false;
	bool m_hasMismatch = false;
	CrcMismatch m_firstMismatch;
	unsigned long long m_crcCompared = 0;
	unsigned long long m_crcMatched = 0;
	unsigned long long m_crcMismatched = 0;
	unsigned long long m_crcRetailDesync = 0;
	unsigned long long m_commandsFed = 0;
	unsigned long long m_frameZeroSkipped = 0;
	unsigned long long m_localIgnored = 0;
};
