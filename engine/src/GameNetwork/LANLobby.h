// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
//
// LANLobby (the minimal host / join flow of lane MP-1; ZH GameNetwork/LANAPI.cpp is the donor of the shape: a host announces a game, players join it and are
// given a slot, the host starts the game by sending every player the GameInfo and the players' addresses). The real APT LAN lobby (discovery, chat, the
// options UI, the retail LANMessage encoding) is NET-2 / XPLAY-2 (stop S-724); this one joins by address.
//
// Datagrams (on the game's UDP socket, before the Transport takes it over): u16 magic 0x4C42 ("BL"), u8 kind, then
//   JOIN       u8 lobby version (kVersion), wstr name, str profile identity   (player -> host, repeated until ACCEPT / REFUSE)
//   ACCEPT     i32 slot                                     (host -> player)
//   REFUSE     str reason                                   (host -> player: the game is full or already started, another lobby version, another profile)
//   START      u8 version (kVersion: legacy, 9: extended), str profile identity, NewGameMessage, i32 run-ahead, i32 CRC interval,
//              8 or 16 x (u8 used, u32 ip, u16 port), selected by the map's capacity
//                                                           (host -> every player, repeated until START_ACK)
//   START_ACK  i32 slot
// The START's address of the host's own slot is 0:0; a player uses the address it joined.
// The profile identity (GameNetwork/ProfileIdentity.h, PLAN: "peers with different identifiers refuse to play") is compared BEFORE anything is loaded: the
// host refuses a JOIN with another identity, a player refuses a START with another one (LANLobbyClient::error names the differing lines).
//
// Not simulation code (sockets and time); what it produces (the NewGameMessage) is the game every peer starts.

#pragma once

#include "GameNetwork/Network.h"
#include "GameNetwork/ProfileIdentity.h"
#include "GameNetwork/Transport.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

struct LobbyStart
{
	NewGameMessage game;
	int localSlot = -1;
	int runAhead = 1; ///< lane NETLAG-1: RotWK's frame + 1 (was 2)
	int crcInterval = 100;
	std::array<NetAddress, MAX_SLOTS> addresses{}; ///< per slot, the network players' addresses (the local one is its own socket's)
	std::array<bool, MAX_SLOTS> networkSlot{};     ///< the human slots of the game
	// WOTR2 milestone 9: the online battle keeps the war's relay seat while its tactical game uses compact player slots (RW 0x6B5E3E).
	bool battleUsesWarSlots = false;
	std::array<int, MAX_SLOTS> battleSlotOfWarSlot{};
	int gameSlot(int networkSlot) const { return battleUsesWarSlots ? battleSlotOfWarSlot[(size_t)networkSlot] : networkSlot; }
	ProfileIdentity profile;                       ///< the host's (equal to every player's: checked)
	// lane ONLINE-2: an online game (GameNetwork/OnlineStart.h: the START the lobby service built): every peer is behind the relay (Transport relay mode),
	// `addresses` are unused
	bool online = false;
	NetAddress relay;
	std::vector<std::uint8_t> ticket;
	std::vector<std::uint8_t> macKey;    ///< lane AUTH-1: the START's "session_key" (ONLINE16-FIX: one scheme with ANTICHEAT-1), the per-slot k (32 bytes; empty = unauthenticated)
	std::uint64_t onlineGameId = 0;
	// lane ONLINE-3: a rejoin START (the lobby's fresh ticket for a player whose game restarted, ticket version 2): the ticket's generation (0: a first START)
	int rejoinGeneration = 0;
	// lane ONLINE-3: a spectator's START (OnlineStart::Kind::Spectate): its index at the relay (-1: a player) and the delay the relay holds its log back
	int spectatorIndex = -1;
	int spectatorDelay = 0;
	// lane CHAT-1: the slots the lobby's moderators muted (the START's "chatMuted", bit per slot): their in-game chat lines are dropped (Network)
	std::uint32_t chatMutedMask = 0;
	// lane ONLINE-3 (S-3900): an online game holds a dropped player for a rejoin (NetworkConfig::holdForRejoin); LAN hands it over at once (retail).
	// WOTR2 S-4075: a War of the Ring holds no one, on its map or in one of its battles: RotWK 2.01 has no reconnect (a dropped player is gone for good,
	// ConnectionManager::disconnectPlayer RW 0x8D57D8; no rejoin command in the NetCommandType list RW 0x989449; the war's live-human count RW 0x6B5E3E
	// skips a gone player), and the strategic state cannot be caught up from a relay log, so an online war drop is retail's hand-over at once
	bool holdsForRejoin() const { return online && !battleUsesWarSlots && !game.game.warOfTheRing(); }
};

namespace LANLobby
{
// the JOIN / START version: 2: JOIN / START carry the lobby version and the profile identity; 3 (lane HERO-2): the slots' Create-a-Hero records;
// 4 (lane OWNERFIX-2): the GameInfo slots' handicaps (lane P16: 5 is the same START on an extended, 16-slot record); 6 (lane CHEAT-1): the GameInfo's
// Cheat Mode (7: on an extended record); 8 (WOTR2 milestone 8): the GameInfo's game mode and scenario (9: on an extended record; 7 is skipped, the
// legacy START shares the extended START's numbers); 10 (step 4): a resumed war's save identity and state hash (11: on an extended record; 9 is skipped);
// 12: OpenBFME's opt-in Command Point Scaling flag (13: on an extended record; 11 is skipped);
// 14: MTU-safe lobby datagram fragmentation (LOBBY_FRAGMENT, <= 1,200 bytes on the wire; 15: on an extended record; 13 is skipped);
// 16: per-slot preorder entitlement flags for PreorderCreate (17: on an extended record; 15 is skipped)
constexpr std::uint8_t kVersion = 16;
constexpr size_t kMaxWireDatagramBytes = 1200; ///< MTU-safe UDP datagram budget (also below macOS's 9,216-byte maxdgram default)
// the encoded datagrams (exposed for the tests)
std::vector<std::uint8_t> encodeStart(const LobbyStart &s);
bool decodeStart(const std::vector<std::uint8_t> &d, LobbyStart &out, std::string *error);
bool isLobbyDatagram(const std::vector<std::uint8_t> &d);
std::vector<std::uint8_t> encodeStartAck(int slot);

struct FragmentBuffer
{
	NetAddress from;
	std::uint32_t transferId = 0;
	std::uint16_t chunkSize = 0;
	std::uint16_t fragCount = 0;
	std::uint32_t totalBytes = 0;
	std::uint64_t lastTouched = 0;
	std::vector<std::uint8_t> data;
	std::vector<bool> received;
	std::uint16_t receivedCount = 0;
};
} // namespace LANLobby

class LANLobbyHost
{
public:
	// `game`: the game to host; its human slots (SLOT_PLAYER) other than `hostSlot` are filled by the players who join, in the order they join (the slot's
	// name becomes the joiner's)
	LANLobbyHost(UDP &socket, const NewGameMessage &game, int hostSlot, int runAhead, int crcInterval, const ProfileIdentity &profile);
	// call often: answers JOINs; once every human slot is filled sends START (and resends it) until every player acked. True when done.
	bool poll();
	const LobbyStart &start() const { return m_start; }
	std::vector<std::string> log() const { return m_log; }

private:
	UDP &m_socket;
	LobbyStart m_start;
	std::array<bool, MAX_SLOTS> m_filled{}, m_acked{};
	bool m_started = false;
	std::uint64_t m_lastStartSent = 0;
	std::vector<std::string> m_log;
	std::vector<LANLobby::FragmentBuffer> m_fragments;
	void handleDatagram(const NetAddress &from, const std::vector<std::uint8_t> &d, bool allowFragment);
};

class LANLobbyClient
{
public:
	LANLobbyClient(UDP &socket, const NetAddress &host, const std::u16string &name, const ProfileIdentity &profile);
	// call often: JOINs until accepted, then waits for START (acks it). True when the START arrived; false + error() when refused
	bool poll();
	const std::string &error() const { return m_error; }
	const LobbyStart &start() const { return m_start; }
	int slot() const { return m_slot; }
	const NetAddress &host() const { return m_host; }

private:
	UDP &m_socket;
	NetAddress m_host;
	std::u16string m_name;
	ProfileIdentity m_profile;
	int m_slot = -1;
	bool m_started = false;
	std::uint64_t m_lastJoinSent = 0;
	std::string m_error;
	LobbyStart m_start;
	std::vector<LANLobby::FragmentBuffer> m_fragments;
	void handleDatagram(const NetAddress &from, const std::vector<std::uint8_t> &d, bool allowFragment);
};
