// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
// See GameNetwork/LANAPI.h.

#include "GameNetwork/LANAPI.h"

#include "Common/ArchiveFileSystem.h"
#include "Common/GameEdition.h"
#include "GameNetwork/NetPacket.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <utility>

namespace
{
constexpr std::uint16_t kMagic = 0x4E4C; // "LN"
constexpr std::uint8_t kVersion = LANAPI::kProtocolVersion;
constexpr std::uint32_t kBroadcast = 0xFFFFFFFFu;
constexpr std::uint32_t kLoopback = 0x7F000001u;
constexpr std::uint64_t kStartGiveUpMs = 10000; // OpenBFME: a host stops resending GAME_START after this (reported)
constexpr size_t kMaxDatagramBytes = 65507; // IPv4's 65535 bytes minus its 20-byte header and UDP's 8-byte header
// OpenBFME wire extension (stop S-724: retail's fixed 472-byte LANMessage at RW 0x84C264 / 0x84C2DF fits a single Ethernet frame;
// OpenBFME's GAME_START / GAME_OPTIONS carry ProfileIdentity and Create-a-Hero records and must stay <= 1,200 bytes on the wire to
// avoid IPv4 fragmentation and macOS's 9,216-byte default net.inet.udp.maxdgram EMSGSIZE limit).
constexpr size_t kMinFragmentChunkBytes = 64;
constexpr size_t kFragmentMetaBytes = 4 + 2 + 2 + 2 + 4 + 4; // transferId, chunkSize, fragIndex, fragCount, totalBytes, chunk length prefix
constexpr size_t kMaxFragmentCount = 1024;
constexpr size_t kMaxPendingFragments = 16;
constexpr std::uint64_t kFragmentTimeoutMs = 15000;

std::uint32_t fnv1a32(const std::vector<std::uint8_t> &bytes)
{
	std::uint32_t h = 2166136261u;
	for (std::uint8_t b : bytes)
	{
		h ^= b;
		h *= 16777619u;
	}
	return h;
}

NetAddress discoveryAddress(const NetAddress &previous, const NetAddress &incoming)
{
	// Keep a LAN route once discovered: loopback cannot be shared with remote peers at game start.
	return (previous.ip >> 24) == 127 && (incoming.ip >> 24) != 127 ? incoming : previous;
}

// GAME_OPTIONS sub-kinds (OpenBFME): the host's whole setup, a player's request for its own slot, a player's keep-alive (ZH's "HELLO")
enum : std::uint8_t
{
	OPT_FULL = 0,
	OPT_SLOT_REQUEST = 1,
	OPT_HELLO = 2,
	OPT_SLOT_CREATE_A_HERO = 3, ///< lane HERO-2: a player's Create-a-Hero for its own slot (u8 flag, then the record's .cah bytes)
	OPT_SAVE_AVAILABILITY = 4   ///< WOTR2 milestone 8 (step 4): a player's answer to a resumed war: str save identity, u8 ok, str reason (LAN API 6)
};

// issue #627: a game on a map of the user maps folder (its portable name: GameState::realMapPathToPortableMapPath, RW 0x6DD947)
bool isUserMapGame(const SkirmishGameInfo &info)
{
	return !info.warOfTheRing() && info.mapName.rfind(ArchiveFileSystem::kPortableLocalFolder, 0) == 0;
}

// UTF-16 to UTF-8 (the refusal lines name the players)
std::string utf8Of(const std::u16string &in)
{
	std::string out;
	for (size_t i = 0; i < in.size(); ++i)
	{
		std::uint32_t c = in[i];
		if (c >= 0xD800 && c <= 0xDBFF && i + 1 < in.size() && in[i + 1] >= 0xDC00 && in[i + 1] <= 0xDFFF)
		{
			c = 0x10000 + ((c - 0xD800) << 10) + (in[i + 1] - 0xDC00);
			++i;
		}
		if (c < 0x80)
		{
			out.push_back((char)c);
		}
		else if (c < 0x800)
		{
			out.push_back((char)(0xC0 | (c >> 6)));
			out.push_back((char)(0x80 | (c & 0x3F)));
		}
		else if (c < 0x10000)
		{
			out.push_back((char)(0xE0 | (c >> 12)));
			out.push_back((char)(0x80 | ((c >> 6) & 0x3F)));
			out.push_back((char)(0x80 | (c & 0x3F)));
		}
		else
		{
			out.push_back((char)(0xF0 | (c >> 18)));
			out.push_back((char)(0x80 | ((c >> 12) & 0x3F)));
			out.push_back((char)(0x80 | ((c >> 6) & 0x3F)));
			out.push_back((char)(0x80 | (c & 0x3F)));
		}
	}
	return out;
}

// UTF-8 to UTF-16 (the system chat line); a malformed byte becomes U+FFFD
std::u16string u16Of(const std::string &in)
{
	std::u16string out;
	for (size_t i = 0; i < in.size();)
	{
		const std::uint8_t b = (std::uint8_t)in[i];
		std::uint32_t c = 0xFFFD;
		size_t n = 1;
		if (b < 0x80)
		{
			c = b;
		}
		else if ((b & 0xE0) == 0xC0 && i + 1 < in.size())
		{
			c = ((b & 0x1Fu) << 6) | ((std::uint8_t)in[i + 1] & 0x3Fu);
			n = 2;
		}
		else if ((b & 0xF0) == 0xE0 && i + 2 < in.size())
		{
			c = ((b & 0x0Fu) << 12) | (((std::uint8_t)in[i + 1] & 0x3Fu) << 6) | ((std::uint8_t)in[i + 2] & 0x3Fu);
			n = 3;
		}
		else if ((b & 0xF8) == 0xF0 && i + 3 < in.size())
		{
			c = ((b & 0x07u) << 18) | (((std::uint8_t)in[i + 1] & 0x3Fu) << 12) | (((std::uint8_t)in[i + 2] & 0x3Fu) << 6) | ((std::uint8_t)in[i + 3] & 0x3Fu);
			n = 4;
		}
		i += n;
		if (c >= 0x10000)
		{
			c -= 0x10000;
			out.push_back((char16_t)(0xD800 + (c >> 10)));
			out.push_back((char16_t)(0xDC00 + (c & 0x3FF)));
		}
		else
		{
			out.push_back((char16_t)c);
		}
	}
	return out;
}

void writeAddress(NetByteWriter &w, const NetAddress &a)
{
	w.u32(a.ip);
	w.u16(a.port);
}
NetAddress readAddress(NetByteReader &r)
{
	NetAddress a;
	a.ip = r.u32();
	a.port = r.u16();
	return a;
}

std::string toNarrow(const std::u16string &s)
{
	std::string out;
	for (char16_t c : s)
	{
		out.push_back(c < 0x80 ? (char)c : '?');
	}
	return out;
}
} // namespace

void LANAPI::applySlotRequest(SkirmishGameInfo &info, int slot, int playerTemplate, int color, int team, int startPos, int handicap, int preorder)
{
	// ZH LanGameOptionsMenu handle*Selection as the host applies them: a colour or start position another slot holds is refused (random -1 never is)
	SkirmishGameSlot &s = info.slots[slot];
	if (playerTemplate != kKeep)
	{
		s.playerTemplate = playerTemplate;
	}
	if (color != kKeep && (color == -1 || !info.isColorTaken(color, slot)))
	{
		s.color = color;
	}
	if (team != kKeep)
	{
		s.teamNumber = team;
	}
	if (startPos != kKeep && (startPos == -1 || !info.isStartPositionTaken(startPos, slot)))
	{
		s.startPos = startPos;
	}
	if (handicap != kKeep)
	{
		s.handicap = handicap; // lane OWNERFIX-2: the player's own GameSlot + 0x20 (RotWK's "Handicap=%d" of the slot's option string, RW 0x8476E6)
	}
	if (preorder != kKeep)
	{
		s.isPreorder = preorder != 0; // protocol 11: player's preorder entitlement for PreorderCreate
	}
}

bool LANAPI::slotRequestValid(const SkirmishGameInfo &info, int playerTemplate, int color, int team, int startPos, int handicap, int preorder, std::string *why) const
{
	if (info.mapStartCount < LEGACY_MAX_SLOTS || info.mapStartCount > MAX_SLOTS)
	{
		if (why) *why = "invalid map capacity " + std::to_string(info.mapStartCount);
		return false;
	}
	auto check = [&](const char *name, int v, int count) {
		if (v == kKeep || (v >= -1 && v < count))
		{
			return true;
		}
		if (why)
		{
			*why = std::string(name) + " " + std::to_string(v) + " (-1 .. " + std::to_string(count - 1) + ")";
		}
		return false;
	};
	// lane P16: team bounds track the game's own slot count and start positions the map's advertised
	// capacity — see SkirmishGameSetup::teamEntries for the same rule
	const int slotCount = info.serializedSlotCount();
	int starts = info.mapStartCount;
	if (info.warOfTheRing())
	{
		// WOTR2 milestone 8: a region index of the scenario's region campaign (RW 0x9759BB / 0x975D3F)
		starts = m_options.warRegionCount ? m_options.warRegionCount(info.scenario) : -1;
		if (starts < 0)
		{
			if (why) *why = "the War of the Ring scenario '" + info.scenario + "' is not known here";
			return false;
		}
	}
	if (!(check("faction", playerTemplate, m_options.playerTemplateCount) && check("colour", color, m_options.colorCount) && check("team", team, slotCount / 2)
			&& check("start position", startPos, starts)))
	{
		return false;
	}
	// lane OWNERFIX-2: the handicap's closed set is the combo's item data (0, -5 .. -95, SkirmishGameSlot::handicapValid)
	if (handicap != kKeep && !SkirmishGameSlot::handicapValid(handicap))
	{
		if (why)
		{
			*why = "handicap " + std::to_string(handicap) + " (0, -5 .. -95)";
		}
		return false;
	}
	if (preorder != kKeep && preorder != 0 && preorder != 1)
	{
		if (why)
		{
			*why = "preorder " + std::to_string(preorder) + " (0 or 1)";
		}
		return false;
	}
	return true;
}

bool LANAPI::gameInfoValid(const SkirmishGameInfo &info, std::string *why) const
{
	// lane UBER-1: a game of another simulation profile is never played (the identity check at the join refuses it first; this holds the options and the
	// start to it as well)
	if (info.simulationProfile != m_profile.simulationProfile())
	{
		if (why)
		{
			*why = std::string("the simulation profile ") + simulationProfileName(info.simulationProfile) + " (this player runs " +
				simulationProfileName(m_profile.simulationProfile()) + ")";
		}
		return false;
	}
	for (int i = 0; i < MAX_SLOTS; ++i)
	{
		const SkirmishGameSlot &s = info.slots[i];
		std::string w;
		if (!slotRequestValid(info, s.playerTemplate, s.color, s.teamNumber, s.startPos, s.handicap, s.isPreorder ? 1 : 0, &w) || s.playerTemplate == kKeep || s.color == kKeep
			|| s.teamNumber == kKeep
			|| s.startPos == kKeep)
		{
			if (why)
			{
				*why = "slot " + std::to_string(i) + ": " + (w.empty() ? std::string("a field is the keep marker") : w);
			}
			return false;
		}
		if (s.hasCreateAHero && !info.customHeroesAllowed())
		{
			if (why)
			{
				*why = "slot " + std::to_string(i) + ": a Create-a-Hero while AllowCustomHeroes is off";
			}
			return false;
		}
		if (s.hasCreateAHero && !createAHeroValid(s, &w))
		{
			if (why)
			{
				*why = "slot " + std::to_string(i) + ": " + w;
			}
			return false;
		}
	}
	return true;
}

bool LANAPI::createAHeroValid(const SkirmishGameSlot &s, std::string *why) const
{
	if (!s.isHuman())
	{
		if (why)
		{
			*why = "a Create-a-Hero on a slot without a human player";
		}
		return false;
	}
	if (!m_options.validateCreateAHero)
	{
		if (why)
		{
			*why = "a Create-a-Hero, but the lobby has no Create-a-Hero validator (LANAPI::Options::validateCreateAHero)";
		}
		return false;
	}
	return m_options.validateCreateAHero(s.createAHero, why);
}

int LANGame::humanSlots() const
{
	int n = 0;
	for (const SkirmishGameSlot &s : info.slots)
	{
		n += s.isHuman() ? 1 : 0;
	}
	return n;
}

LANAPI::LANAPI(const ProfileIdentity &profile, const std::u16string &name, const Options &options)
	: m_profile(profile)
	, m_name(name)
	, m_options(options)
{
	// this instance's mark (its own broadcasts come back to it); not simulation state
	m_nonce = (std::uint32_t)(NetMilliseconds() * 2654435761ull) ^ (std::uint32_t)(std::uintptr_t)this ^ 0x9E3779B9u;
}

LANAPI::~LANAPI() = default;

void LANAPI::note(const std::string &s)
{
	if (m_log.size() < 400)
	{
		m_log.push_back(s);
	}
}

bool LANAPI::open(std::string *error)
{
	if (m_options.playerTemplateCount <= 0 || m_options.colorCount <= 0)
	{
		if (error)
		{
			*error = "the LAN lobby needs the faction and colour counts (LANAPI::Options) to check the players' requests";
		}
		return false;
	}
	// RW 0x84C862 .. 0x84C8A3: 8086 + atoi(getenv("_EA_RTS_HEADLESS")), the next port while the bind fails, below 8094
	const char *offset = std::getenv("_EA_RTS_HEADLESS");
	int port = (int)m_options.lobbyPortBase + (offset ? std::atoi(offset) : 0);
	const int end = (int)m_options.lobbyPortBase + m_options.lobbyPorts;
	m_lobbySocket = std::make_unique<UDP>();
	std::string why;
	for (; port < end; ++port)
	{
		if (m_lobbySocket->bind(0, (std::uint16_t)port, &why))
		{
			break;
		}
	}
	if (port >= end)
	{
		if (error)
		{
			*error = "no free LAN lobby port in " + std::to_string(m_options.lobbyPortBase) + " .. " + std::to_string(end - 1);
		}
		return false;
	}
	m_lobbyPort = (std::uint16_t)port;
	m_lobbySocket->enableBroadcast();
	m_gameSocket = std::make_unique<UDP>();
	if (!m_gameSocket->bind(0, 0, error))
	{
		return false;
	}
	m_gamePort = m_gameSocket->localAddress().port;
	note("lobby port " + std::to_string(m_lobbyPort) + ", game port " + std::to_string(m_gamePort));
	return true;
}

std::vector<std::uint8_t> LANAPI::header(std::uint8_t type) const
{
	NetByteWriter w;
	w.u16(kMagic);
	w.u8(kVersion);
	w.u8(type);
	w.u32(m_nonce);
	w.wstr(m_name);
	return w.take();
}

void LANAPI::sendTo(const NetAddress &to, const std::vector<std::uint8_t> &bytes)
{
	if (!m_lobbySocket || to.port == 0)
	{
		return;
	}
	if (bytes.size() > kMaxDatagramBytes)
	{
		m_errors.push_back("LAN datagram of " + std::to_string(bytes.size()) + " bytes exceeds the IPv4 UDP payload limit: not sent to " + to.text());
		return;
	}
	if (bytes.size() <= kMaxWireDatagramBytes)
	{
		std::string why;
		if (!m_lobbySocket->sendTo(to, bytes.data(), bytes.size(), &why))
		{
			m_errors.push_back("failed to send LAN datagram of " + std::to_string(bytes.size()) + " bytes to " + to.text()
				+ (why.empty() ? std::string() : ": " + why));
		}
		return;
	}
	const std::vector<std::uint8_t> prefix = header(LANMessageType::FRAGMENT);
	if (prefix.size() + kFragmentMetaBytes + kMinFragmentChunkBytes > kMaxWireDatagramBytes)
	{
		m_errors.push_back("LAN fragment header of " + std::to_string(prefix.size() + kFragmentMetaBytes) + " bytes leaves no room within " +
			std::to_string(kMaxWireDatagramBytes) + " bytes: not sent to " + to.text());
		return;
	}
	const size_t chunkSize = kMaxWireDatagramBytes - prefix.size() - kFragmentMetaBytes;
	const size_t fragCount = (bytes.size() + chunkSize - 1) / chunkSize;
	if (fragCount < 2 || fragCount > kMaxFragmentCount)
	{
		m_errors.push_back("LAN message of " + std::to_string(bytes.size()) + " bytes requires " + std::to_string(fragCount) +
			" fragments (limit " + std::to_string(kMaxFragmentCount) + "): not sent to " + to.text());
		return;
	}
	const std::uint32_t transferId = fnv1a32(bytes);
	for (size_t i = 0; i < fragCount; ++i)
	{
		const size_t offset = i * chunkSize;
		const size_t len = std::min(chunkSize, bytes.size() - offset);
		NetByteWriter w;
		w.u32(transferId);
		w.u16((std::uint16_t)chunkSize);
		w.u16((std::uint16_t)i);
		w.u16((std::uint16_t)fragCount);
		w.u32((std::uint32_t)bytes.size());
		w.bytes(std::vector<std::uint8_t>(bytes.begin() + (std::ptrdiff_t)offset, bytes.begin() + (std::ptrdiff_t)(offset + len)));
		std::vector<std::uint8_t> d = prefix;
		const std::vector<std::uint8_t> body = w.take();
		d.insert(d.end(), body.begin(), body.end());
		std::string why;
		if (!m_lobbySocket->sendTo(to, d.data(), d.size(), &why))
		{
			m_errors.push_back("failed to send LAN fragment " + std::to_string(i + 1) + "/" + std::to_string(fragCount) + " (" +
				std::to_string(d.size()) + " bytes) to " + to.text() + (why.empty() ? std::string() : ": " + why));
			return;
		}
	}
}

void LANAPI::sendToAll(const std::vector<std::uint8_t> &bytes)
{
	// RW 0x84C2DF: every lobby port 8086 .. 8093 of the broadcast address (and, OpenBFME, of each active IPv4
	// subnet broadcast so macOS/BSD multi-homed or VPN hosts reach LAN interfaces beyond the default route,
	// plus 127.0.0.1 and the extra targets)
	std::vector<std::uint32_t> targets = m_options.extraTargets;
	auto addUnique = [&targets](std::uint32_t ip) {
		if (std::find(targets.begin(), targets.end(), ip) == targets.end())
		{
			targets.push_back(ip);
		}
	};
	if (m_options.broadcast)
	{
		addUnique(kBroadcast);
		for (std::uint32_t subnetBroadcast : LocalBroadcastIPv4Addresses())
		{
			addUnique(subnetBroadcast);
		}
		addUnique(kLoopback);
	}
	for (std::uint32_t ip : targets)
	{
		for (int p = 0; p < m_options.lobbyPorts; ++p)
		{
			const std::uint16_t port = (std::uint16_t)(m_options.lobbyPortBase + p);
			if (ip == kLoopback && port == m_lobbyPort)
			{
				continue; // ourselves
			}
			sendTo(NetAddress{ ip, port }, bytes);
		}
	}
}

void LANAPI::sendToGame(const std::vector<std::uint8_t> &bytes)
{
	if (!m_inGame)
	{
		return;
	}
	for (int s = 0; s < MAX_SLOTS; ++s)
	{
		if (s != m_localSlot && m_current.info.slots[s].isHuman() && m_current.lobby[(size_t)s].port != 0)
		{
			sendTo(m_current.lobby[(size_t)s], bytes);
		}
	}
}

std::vector<std::uint8_t> LANAPI::gameAnnounce() const
{
	// ZH RequestGameAnnounce: the game's name, in progress, the options
	std::vector<std::uint8_t> h = header(LANMessageType::GAME_ANNOUNCE);
	NetByteWriter w;
	w.wstr(m_current.name);
	w.u8(m_current.inProgress ? 1 : 0);
	w.str(m_profile.digest);
	NetPacket::writeGameInfo(w, m_current.info, true, true, true); // protocol 5: game mode; protocol 8: scaleCommandPoints; protocol 11: slotPreorder
	std::vector<std::uint8_t> b = w.take();
	h.insert(h.end(), b.begin(), b.end());
	return h;
}

void LANAPI::broadcastOptions()
{
	// the host's whole setup to every player of the game (ZH RequestGameOptions(GenerateGameOptionsString()))
	if (!amIHost())
	{
		return;
	}
	std::vector<std::uint8_t> h = header(LANMessageType::GAME_OPTIONS);
	NetByteWriter w;
	w.u8(OPT_FULL);
	w.wstr(m_current.name);
	NetPacket::writeGameInfo(w, m_current.info, true, true, true); // protocol 5: game mode; protocol 8: scaleCommandPoints; protocol 11: slotPreorder
	// lane P16: the trailing per-slot entries follow the record's wire layout: 8 for a legacy (<=8 start) map, 16 for an extended one
	for (int s = 0; s < m_current.info.serializedSlotCount(); ++s)
	{
		writeAddress(w, m_current.lobby[(size_t)s]);
		writeAddress(w, m_current.game[(size_t)s]);
		w.u8(m_current.accepted[(size_t)s] ? 1 : 0);
	}
	std::vector<std::uint8_t> b = w.take();
	h.insert(h.end(), b.begin(), b.end());
	sendToGame(h);
	event(Event{ Event::GameOptions });
}

// ---- requests ---------------------------------------------------------------------------------------------------------------------
void LANAPI::requestLocations()
{
	sendToAll(header(LANMessageType::REQUEST_LOCATIONS));
}

void LANAPI::requestSetName(const std::u16string &name)
{
	// ZH RequestSetName: the new name, announced (in the lobby: LOBBY_ANNOUNCE)
	m_name = name;
	if (!m_inGame)
	{
		sendToAll(header(LANMessageType::LOBBY_ANNOUNCE));
	}
}

void LANAPI::requestGameCreate(const SkirmishGameInfo &game)
{
	// ZH RequestGameCreate: we host; slot 0 is ours
	if (m_inGame || m_pending != ACT_NONE)
	{
		event(Event{ Event::GameCreate, RET_BUSY });
		return;
	}
	m_current = LANGame();
	resetPlatforms();
	m_current.name = m_name;
	m_current.info = game;
	m_current.info.simulationProfile = m_profile.simulationProfile(); // lane UBER-1: the host's game runs the host's profile (its identity's)
	m_current.info.slots[0].state = SLOT_PLAYER;
	m_current.info.slots[0].name = m_name;
	m_current.info.inProgress = false;
	m_current.lobby[0] = NetAddress{ 0, m_lobbyPort };
	m_current.game[0] = NetAddress{ 0, m_gamePort };
	m_inGame = true;
	m_host = true;
	m_localSlot = 0;
	m_started = false;
	syncPlatforms(); // lane PLATFORMICON-1
	note("hosting game " + toNarrow(m_name));
	sendToAll(gameAnnounce());
	event(Event{ Event::GameCreate, RET_OK });
}

void LANAPI::requestGameJoin(int index)
{
	if (index < 0 || index >= (int)m_games.size())
	{
		event(Event{ Event::GameJoin, RET_GAME_GONE });
		return;
	}
	requestGameJoinDirect(m_games[(size_t)index].host);
}

void LANAPI::requestGameJoinDirect(const NetAddress &host)
{
	// ZH RequestGameJoin: REQUEST_JOIN, then wait m_actionTimeout for the answer
	if (m_pending != ACT_NONE || m_inGame)
	{
		event(Event{ Event::GameJoin, RET_BUSY });
		return;
	}
	std::vector<std::uint8_t> h = header(LANMessageType::REQUEST_JOIN);
	NetByteWriter w;
	w.str(m_profile.digest);
	w.u16(m_gamePort);
	std::vector<std::uint8_t> b = w.take();
	h.insert(h.end(), b.begin(), b.end());
	sendTo(host, h);
	m_pending = ACT_JOIN;
	m_joinTarget = host;
	m_expiration = m_now + m_options.actionTimeoutMs;
	note("join request to " + host.text());
}

void LANAPI::requestGameLeave()
{
	// ZH RequestGameLeave: the host leaves at once (its game ends), a player when the host answers or after the timeout
	if (!m_inGame)
	{
		return;
	}
	std::vector<std::uint8_t> h = header(LANMessageType::REQUEST_GAME_LEAVE);
	NetByteWriter w;
	w.u8(0); // not a kick
	std::vector<std::uint8_t> b = w.take();
	h.insert(h.end(), b.begin(), b.end());
	sendToGame(h);
	note(m_host ? "the host leaves its game" : "leaving the game");
	leaveToLobby();
}

void LANAPI::requestLobbyLeave()
{
	sendToAll(header(LANMessageType::REQUEST_LOBBY_LEAVE));
}

void LANAPI::requestAccept(bool accepted)
{
	if (!m_inGame || m_localSlot < 0)
	{
		return;
	}
	m_current.accepted[(size_t)m_localSlot] = accepted;
	if (m_host)
	{
		broadcastOptions();
		return;
	}
	std::vector<std::uint8_t> h = header(LANMessageType::SET_ACCEPT);
	NetByteWriter w;
	w.u8(accepted ? 1 : 0);
	std::vector<std::uint8_t> b = w.take();
	h.insert(h.end(), b.begin(), b.end());
	sendTo(m_current.lobby[0], h);
}

void LANAPI::requestChat(const std::u16string &text, bool system)
{
	std::vector<std::uint8_t> h = header(LANMessageType::CHAT);
	NetByteWriter w;
	w.wstr(text);
	w.u8(system ? 1 : 0);
	std::vector<std::uint8_t> b = w.take();
	h.insert(h.end(), b.begin(), b.end());
	if (m_inGame)
	{
		sendToGame(h);
	}
	else
	{
		// ZH RequestChat without a game: the lobby's players. Zero Hour broadcasts it; here each player heard gets one copy, as a broadcast comes once on
		// every interface and a line has no number to know it again by
		for (const LobbyPlayer &p : m_lobbyPlayers)
		{
			sendTo(p.address, h);
		}
	}
	event(Event{ Event::Chat, RET_OK, m_inGame ? m_localSlot : -1, system, m_name, text });
}

void LANAPI::requestSlotOptions(int playerTemplate, int color, int team, int startPos, int handicap, int preorder)
{
	if (!m_inGame || m_localSlot < 0)
	{
		return;
	}
	if (m_host)
	{
		SkirmishGameInfo info = m_current.info;
		applySlotRequest(info, m_localSlot, playerTemplate, color, team, startPos, handicap, preorder);
		hostSetOptions(info);
		return;
	}
	std::vector<std::uint8_t> h = header(LANMessageType::GAME_OPTIONS);
	NetByteWriter w;
	w.u8(OPT_SLOT_REQUEST);
	w.i32(playerTemplate);
	w.i32(color);
	w.i32(team);
	w.i32(startPos);
	w.i32(handicap); // lane OWNERFIX-2 (protocol 3)
	w.i32(preorder); // protocol 11: preorder entitlement (kKeep, 0, or 1)
	std::vector<std::uint8_t> b = w.take();
	h.insert(h.end(), b.begin(), b.end());
	sendTo(m_current.lobby[0], h);
}

bool LANAPI::requestSlotCreateAHero(const CreateAHeroHero *hero, std::string *error)
{
	if (!m_inGame || m_localSlot < 0)
	{
		if (error)
		{
			*error = "not in a game";
		}
		return false;
	}
	if (hero && !m_current.info.customHeroesAllowed())
	{
		// lane RULES-1: AllowCustomHeroes is off (the slot's hero combo is disabled, RW 0x842A85): no hero to send
		if (error)
		{
			*error = "AllowCustomHeroes is off";
		}
		return false;
	}
	SkirmishGameSlot slot = m_current.info.slots[m_localSlot];
	slot.clearCreateAHero();
	if (hero && (!slot.setCreateAHero(*hero, error) || !createAHeroValid(slot, error)))
	{
		return false;
	}
	if (m_host)
	{
		applyCreateAHero(m_localSlot, slot);
		return true;
	}
	std::vector<std::uint8_t> h = header(LANMessageType::GAME_OPTIONS);
	NetByteWriter w;
	w.u8(OPT_SLOT_CREATE_A_HERO);
	w.u8(slot.hasCreateAHero ? 1 : 0);
	if (slot.hasCreateAHero)
	{
		w.bytes(slot.createAHero.save());
	}
	std::vector<std::uint8_t> b = w.take();
	h.insert(h.end(), b.begin(), b.end());
	sendTo(m_current.lobby[0], h);
	return true;
}

void LANAPI::applyCreateAHero(int slot, const SkirmishGameSlot &from)
{
	SkirmishGameSlot &s = m_current.info.slots[slot];
	const bool changed = s.hasCreateAHero != from.hasCreateAHero || !(s.createAHero == from.createAHero);
	s.hasCreateAHero = from.hasCreateAHero;
	s.createAHero = from.createAHero;
	if (changed)
	{
		m_current.accepted.fill(false); // ZH: a change of the options unaccepts everybody
	}
	broadcastOptions();
}

bool LANAPI::handleSlotCreateAHero(NetByteReader &r, const NetAddress &from)
{
	const bool has = r.flag();
	std::vector<std::uint8_t> bytes;
	if (has)
	{
		bytes = r.bytes();
	}
	if (r.failed() || !r.atEnd())
	{
		m_errors.push_back("a malformed Create-a-Hero request from " + from.text());
		return false;
	}
	const int s = slotOf(from);
	if (!m_inGame || !m_host || s <= 0)
	{
		return true;
	}
	SkirmishGameSlot slot = m_current.info.slots[s];
	slot.clearCreateAHero();
	std::string why;
	if (has && !m_current.info.customHeroesAllowed())
	{
		m_errors.push_back("a Create-a-Hero request from " + from.text() + " while AllowCustomHeroes is off: refused"); // lane RULES-1
		return false;
	}
	if (has && (!slot.setCreateAHeroBytes(bytes, &why) || !createAHeroValid(slot, &why)))
	{
		m_errors.push_back("a Create-a-Hero request from " + from.text() + ": " + why + ": refused");
		return false;
	}
	applyCreateAHero(s, slot);
	return true;
}

bool LANAPI::hostSetOptions(const SkirmishGameInfo &info)
{
	if (!amIHost())
	{
		return false;
	}
	// the human slots and their addresses stay the host's (a player joins or leaves through the join / leave messages)
	SkirmishGameInfo next = info;
	next.simulationProfile = m_profile.simulationProfile(); // lane UBER-1: the profile is the host's identity's, never a setup's
	// issue #627: whether a player has the map is that player's answer; another user map waits for new answers, the official maps are in everybody's archives
	const bool sameMap = next.mapName == m_current.info.mapName && next.mapCRC == m_current.info.mapCRC && next.mapSize == m_current.info.mapSize;
	for (int s = 0; s < MAX_SLOTS; ++s)
	{
		if (m_current.info.slots[s].isHuman())
		{
			next.slots[s].state = SLOT_PLAYER;
			next.slots[s].name = m_current.info.slots[s].name;
			// lane HERO-2: a human slot's Create-a-Hero is its player's (requestSlotCreateAHero), like its name
			next.slots[s].hasCreateAHero = m_current.info.slots[s].hasCreateAHero;
			next.slots[s].createAHero = m_current.info.slots[s].createAHero;
		}
		else if (next.slots[s].isHuman())
		{
			next.slots[s].state = SLOT_OPEN; // a human slot is never made up by the host
		}
		if (!next.slots[s].isHuman())
		{
			next.slots[s].clearCreateAHero(); // only a human slot has one
		}
		// the host chose the map from its own list; only its check at the start can find the files changed since (refreshHostMap)
		next.slots[s].hasMap = !next.slots[s].isHuman() || !isUserMapGame(next) || (sameMap ? m_current.info.slots[s].hasMap : s == 0);
	}
	// lane RULES-1: with AllowCustomHeroes off the players' records go too (RW 0x842A85 drops every slot's hero choice); the authoritative setup has none
	next.clearCreateAHeroesIfNotAllowed();
	const bool changed = !(next == m_current.info);
	m_current.info = next;
	syncPlatforms(); // lane PLATFORMICON-1: the host's setup carries no platform
	if (changed)
	{
		m_current.accepted.fill(false); // ZH: a change of the options unaccepts everybody
	}
	broadcastOptions();
	return true;
}

bool LANAPI::hostKick(int slot)
{
	if (!amIHost() || slot <= 0 || slot >= MAX_SLOTS || !m_current.info.slots[slot].isHuman())
	{
		return false;
	}
	std::vector<std::uint8_t> h = header(LANMessageType::REQUEST_GAME_LEAVE);
	NetByteWriter w;
	w.u8(1); // kicked
	std::vector<std::uint8_t> b = w.take();
	h.insert(h.end(), b.begin(), b.end());
	sendTo(m_current.lobby[(size_t)slot], h);
	const std::u16string who = m_current.info.slots[slot].name;
	m_current.info.slots[slot] = SkirmishGameSlot();
	m_current.info.slots[slot].state = SLOT_OPEN;
	m_current.lobby[(size_t)slot] = NetAddress();
	m_current.game[(size_t)slot] = NetAddress();
	m_current.accepted.fill(false);
	note("kicked slot " + std::to_string(slot));
	event(Event{ Event::PlayerLeave, RET_OK, slot, false, who });
	broadcastOptions();
	return true;
}

bool LANAPI::hostStartGame(std::string *reason)
{
	if (!amIHost())
	{
		if (reason)
		{
			*reason = "only the host starts the game";
		}
		return false;
	}
	for (int s = 1; s < MAX_SLOTS; ++s)
	{
		if (m_current.info.slots[s].isHuman() && !m_current.accepted[(size_t)s])
		{
			if (reason)
			{
				*reason = "slot " + std::to_string(s) + " has not accepted";
			}
			return false;
		}
	}
	if (!refreshHostMap())
	{
		if (reason)
		{
			*reason = "this player's files of the map " + m_current.info.mapName + " changed since the map was chosen";
		}
		return false;
	}
	for (int s = 1; s < MAX_SLOTS; ++s)
	{
		if (m_current.info.slots[s].isHuman() && !m_current.info.slots[s].hasMap)
		{
			if (reason)
			{
				*reason = utf8Of(m_current.info.slots[s].name) + " does not have the map " + m_current.info.mapName;
			}
			return false;
		}
	}
	if (m_current.info.resumed())
	{
		// WOTR2 milestone 8 (step 4): a resumed war starts only with every saved human back and every joiner's copy of the save, loaded with the saved
		// state hash (OpenBFME: RotWK ignores a joiner without the file, RW 0x81869B, which then starts a war of its own). The refusal names the player
		// and goes to every PC as a system line
		std::string why;
		for (const ResumeSeat &seat : m_resumeSeats)
		{
			if (seat.slot < 1 || seat.slot >= MAX_SLOTS)
			{
				why = "the saved war's seat " + std::to_string(seat.slot) + " is not a joiner's slot";
				break;
			}
			const SkirmishGameSlot &slot = m_current.info.slots[(size_t)seat.slot];
			if (why.empty() && !slot.isHuman())
			{
				why = utf8Of(seat.name) + "'s seat is open: every player of the saved war must come back to resume it";
			}
			else if (why.empty() && slot.name != seat.name)
			{
				// (Sol wotr2m8s4 #4) a joiner takes the first open slot: the seat must hold the saved player
				why = utf8Of(slot.name) + " sits in " + utf8Of(seat.name) + "'s seat: every player of the saved war takes their own seat";
			}
		}
		for (int s = 1; s < MAX_SLOTS && why.empty(); ++s)
		{
			const SkirmishGameSlot &slot = m_current.info.slots[(size_t)s];
			const bool seat = std::any_of(m_resumeSeats.begin(), m_resumeSeats.end(), [&](const ResumeSeat &r) { return r.slot == s; });
			if (slot.isHuman() && !seat)
			{
				why = utf8Of(slot.name) + " sits in a slot that is no player's seat in the saved war";
			}
		}
		if (why.empty() && m_current.info.rules != m_resumeRules)
		{
			why = "the game's rules are not the saved war's";
		}
		for (int s = 1; s < MAX_SLOTS && why.empty(); ++s)
		{
			const SkirmishGameSlot &slot = m_current.info.slots[s];
			const SaveCheck &c = m_saveChecks[(size_t)s];
			if (!slot.isHuman())
			{
				continue;
			}
			if (!c.heard || c.save != m_current.info.resumeSave || c.player != slot.name)
			{
				why = utf8Of(slot.name) + " has not checked the saved war yet";
			}
			else if (!c.ok)
			{
				why = utf8Of(slot.name) + " cannot resume the saved war: " + c.why;
			}
		}
		if (!why.empty())
		{
			note("system: " + why);
			requestChat(u16Of(why), true);
			if (reason)
			{
				*reason = why;
			}
			return false;
		}
	}
	// the start every peer begins from (GameNetwork/LANLobby.h LobbyStart)
	LobbyStart start;
	start.game.mode = NewGameMode::Skirmish;
	start.game.game = m_current.info;
	if (m_current.info.resumed())
	{
		// (Sol wotr2m8s4 #4) each saved human's seat as it was saved: its faction, colour, team, start and handicap (the joiner's lobby choices do not change
		// the resumed war)
		for (const ResumeSeat &seat : m_resumeSeats)
		{
			SkirmishGameSlot &s = start.game.game.slots[(size_t)seat.slot];
			s.playerTemplate = seat.saved.playerTemplate;
			s.color = seat.saved.color;
			s.teamNumber = seat.saved.teamNumber;
			s.startPos = seat.saved.startPos;
			s.handicap = seat.saved.handicap;
			s.isPreorder = seat.saved.isPreorder;
			s.origPlayerTemplate = seat.saved.origPlayerTemplate;
			s.origColor = seat.saved.origColor;
			s.origStartPos = seat.saved.origStartPos;
		}
	}
	start.game.game.inProgress = true;
	if (start.game.game.seed == 0)
	{
		start.game.game.seed = (std::uint32_t)(m_now * 2654435761u) | 1u; // the host's choice (retail: GetTickCount)
	}
	start.runAhead = m_options.runAhead;
	start.crcInterval = m_options.crcInterval;
	start.profile = m_profile;
	for (int s = 0; s < MAX_SLOTS; ++s)
	{
		start.networkSlot[(size_t)s] = m_current.info.slots[s].isHuman();
		start.addresses[(size_t)s] = m_current.game[(size_t)s]; // the host's own ip is 0: a player takes the address it heard the host from
	}
	NetByteWriter body;
	body.u8(0); // the receiver's slot
	body.bytes(LANLobby::encodeStart(start));
	const size_t bytes = header(LANMessageType::GAME_START).size() + body.data().size();
	if (bytes > kMaxDatagramBytes)
	{
		if (reason)
		{
			*reason = "LAN START of " + std::to_string(bytes) + " bytes exceeds the IPv4 UDP payload limit (" + std::to_string(kMaxDatagramBytes) + ")";
		}
		return false;
	}
	start.localSlot = 0;
	m_start = std::move(start);
	m_current.inProgress = true;
	m_starting = true;
	m_startAcked.fill(false);
	m_confirmingMap = isUserMapGame(m_current.info);
	m_mapConfirmed.fill(false);
	m_lastStartSend = 0;
	note("starting the game");
	return true;
}

void LANAPI::leaveToLobby()
{
	m_inGame = false;
	m_host = false;
	m_localSlot = -1;
	m_current = LANGame();
	resetPlatforms();
	m_pending = ACT_NONE;
	m_starting = false;
	m_lastResend = 0; // announced at the next update: the lobby's players forgot this one while it was in the game, and take a chat line of a player they know only
}

void LANAPI::resetPlatforms()
{
	m_mapAnswers.fill(std::string()); // issue #627: another game
	m_peerPlatform.fill(PlatformKind::None);
	m_peerPlatformAddr.fill(NetAddress());
	m_platformSentTo.fill(NetAddress());
}

// ---- issue #627: which player has the user map -------------------------------------------------------------------------------------
void LANAPI::mapAvailabilityEvent(int slot, bool has)
{
	const SkirmishGameInfo &info = m_current.info;
	const std::string answer = utf8Of(info.slots[(size_t)slot].name) + "\n" + info.mapName + "\n" + std::to_string(info.mapCRC) + "\n" + std::to_string(info.mapSize) +
		(has ? "\nyes" : "\nno");
	if (m_mapAnswers[(size_t)slot] == answer)
	{
		return; // the answers are repeated with the options
	}
	m_mapAnswers[(size_t)slot] = answer;
	note("slot " + std::to_string(slot) + (has ? " has the user map " : " does not have the user map ") + info.mapName);
	event(Event{ Event::MapAvailability, RET_OK, slot, has, info.slots[(size_t)slot].name });
}

// ZH LANAPI::RequestHasMap: the player's answer to the host. ZH names the map by the CRC of its portable name; this one by name, CRC and size, so that an
// answer for the map (or the version of its files) chosen before is not taken for the current one
bool LANAPI::haveUserMap(const SkirmishGameInfo &info) const
{
	return m_options.hasUserMap && m_options.hasUserMap(info.mapName, info.mapCRC, info.mapSize);
}

bool LANAPI::refreshHostMap()
{
	const bool has = !isUserMapGame(m_current.info) || haveUserMap(m_current.info);
	if (m_current.info.slots[0].hasMap != has)
	{
		m_current.info.slots[0].hasMap = has;
		if (has)
		{
			m_mapAnswers[0].clear(); // the next no is told again
		}
		else
		{
			mapAvailabilityEvent(0, false);
		}
		broadcastOptions();
	}
	return has;
}

void LANAPI::sendMapAvailability(const SkirmishGameInfo &info)
{
	const bool has = haveUserMap(info);
	std::vector<std::uint8_t> h = header(LANMessageType::MAP_AVAILABILITY);
	NetByteWriter w;
	w.str(info.mapName);
	w.u32(info.mapCRC);
	w.u32(info.mapSize);
	w.u8(has ? 1 : 0);
	std::vector<std::uint8_t> b = w.take();
	h.insert(h.end(), b.begin(), b.end());
	sendTo(m_current.lobby[0], h);
	mapAvailabilityEvent(m_localSlot, has);
}

// ZH LANAPI::handleHasMap / OnHasMap: the host keeps the answer in the player's slot (GameSlot::setMapAvailability)
bool LANAPI::handleMapAvailability(NetByteReader &r, const NetAddress &from)
{
	const std::string mapName = r.str();
	const std::uint32_t mapCRC = r.u32();
	const std::uint32_t mapSize = r.u32();
	const bool has = r.flag();
	if (r.failed() || !r.atEnd())
	{
		m_errors.push_back((r.badFlag() ? "a map availability with a flag that is not 0 / 1 from " : "a malformed map availability from ") + from.text());
		return false;
	}
	const SkirmishGameInfo &info = m_current.info;
	const int s = slotOf(from);
	if (!amIHost() || s <= 0 || !info.slots[(size_t)s].isHuman() || !isUserMapGame(info) || mapName != info.mapName || mapCRC != info.mapCRC || mapSize != info.mapSize)
	{
		return true;
	}
	const bool changed = info.slots[(size_t)s].hasMap != has;
	m_current.info.slots[(size_t)s].hasMap = has;
	mapAvailabilityEvent(s, has);
	m_mapConfirmed[(size_t)s] = has;
	if (!has && m_starting)
	{
		// the map's files changed after the player's yes: no GAME_START is sent. Only when they change in the moment between the yes the host asked for and
		// GAME_START (handleGameStart) may another player have started: it then misses the host, as after a start the host gives up
		note("the start is called off: slot " + std::to_string(s) + " does not have the map any more");
		m_starting = false;
		m_current.inProgress = false;
	}
	if (changed)
	{
		broadcastOptions();
	}
	return true;
}

void LANAPI::sendPlatform(bool all)
{
	// lane PLATFORMICON-1: one PLATFORM_INFO byte to every other human of the game at an address it was not sent at yet (or all of them: the resend)
	if (!m_inGame || m_options.platform == PlatformKind::None)
	{
		return;
	}
	std::vector<std::uint8_t> h = header(LANMessageType::PLATFORM_INFO);
	h.push_back((std::uint8_t)m_options.platform);
	for (int s = 0; s < MAX_SLOTS; ++s)
	{
		const NetAddress &to = m_current.lobby[(size_t)s];
		if (s != m_localSlot && m_current.info.slots[s].isHuman() && to.port != 0 && (all || !(m_platformSentTo[(size_t)s] == to)))
		{
			sendTo(to, h);
			m_platformSentTo[(size_t)s] = to;
		}
	}
}

void LANAPI::syncPlatforms()
{
	if (!m_inGame)
	{
		return;
	}
	bool changed = false;
	for (int s = 0; s < MAX_SLOTS; ++s)
	{
		SkirmishGameSlot &slot = m_current.info.slots[s];
		PlatformKind kind = PlatformKind::None;
		if (!slot.isHuman())
		{
			// an occupant left (or never was): what it told is forgotten with it, so the same endpoint joining again without telling (an older build)
			// shows no icon instead of the last occupant's; and our own is sent to the next occupant of the slot again
			m_peerPlatform[(size_t)s] = PlatformKind::None;
			m_peerPlatformAddr[(size_t)s] = NetAddress();
			m_platformSentTo[(size_t)s] = NetAddress();
		}
		else
		{
			kind = s == m_localSlot ? m_options.platform : (m_peerPlatformAddr[(size_t)s] == m_current.lobby[(size_t)s] ? m_peerPlatform[(size_t)s] : PlatformKind::None);
		}
		if (slot.platform != kind)
		{
			slot.platform = kind;
			changed = true;
		}
	}
	if (changed)
	{
		event(Event{ Event::GameOptions }); // the screens refresh their rows
	}
}

int LANAPI::slotOf(const NetAddress &lobbyAddress) const
{
	for (int s = 0; s < MAX_SLOTS; ++s)
	{
		if (m_current.info.slots[s].isHuman() && m_current.lobby[(size_t)s] == lobbyAddress)
		{
			return s;
		}
	}
	return -1;
}

std::vector<LANAPI::Event> LANAPI::takeEvents()
{
	std::vector<Event> e;
	e.swap(m_events);
	return e;
}

// ---- update -----------------------------------------------------------------------------------------------------------------------
void LANAPI::update(std::uint64_t now)
{
	struct Sync // lane PLATFORMICON-1: the platforms told are copied into the slots after whatever this tick changed
	{
		LANAPI &self;
		~Sync() { self.syncPlatforms(); }
	} sync{ *this };
	m_now = now;
	if (!m_lobbySocket)
	{
		return;
	}
	NetAddress from;
	std::vector<std::uint8_t> bytes;
	while (m_lobbySocket->receiveFrom(from, bytes))
	{
		handle(from, bytes, now);
	}
	pruneFragments(now);
	// ZH: the periodic announcements
	const bool resendDue = m_lastResend == 0 || now - m_lastResend >= m_options.resendMs;
	sendPlatform(resendDue); // lane PLATFORMICON-1
	if (resendDue)
	{
		m_lastResend = now;
		if (!m_inGame)
		{
			sendToAll(header(LANMessageType::LOBBY_ANNOUNCE));
		}
		else if (m_host && !m_current.inProgress)
		{
			sendToAll(gameAnnounce());
			if (!m_current.info.slots[0].hasMap)
			{
				refreshHostMap(); // the files may be back
			}
			broadcastOptions();
		}
		else if (!m_current.inProgress)
		{
			std::vector<std::uint8_t> h = header(LANMessageType::GAME_OPTIONS);
			h.push_back(OPT_HELLO);
			sendTo(m_current.lobby[0], h);
		}
	}
	// ZH: who has not been heard for a while
	const std::uint64_t forget = 2ull * m_options.resendMs;
	const size_t gamesBefore = m_games.size();
	m_games.erase(std::remove_if(m_games.begin(), m_games.end(), [&](const LANGame &g) { return now - g.lastHeardHost > forget; }), m_games.end());
	if (m_games.size() != gamesBefore)
	{
		event(Event{ Event::GameList });
	}
	const size_t playersBefore = m_lobbyPlayers.size();
	m_lobbyPlayers.erase(std::remove_if(m_lobbyPlayers.begin(), m_lobbyPlayers.end(), [&](const LobbyPlayer &p) { return now - p.lastHeard > forget; }),
		m_lobbyPlayers.end());
	if (m_lobbyPlayers.size() != playersBefore)
	{
		event(Event{ Event::PlayerList });
	}
	if (m_inGame && !m_current.inProgress)
	{
		if (!m_host && now - m_current.lastHeardHost > 16ull * m_options.resendMs)
		{
			note("the host is not responding");
			event(Event{ Event::Chat, RET_OK, -1, true, u"", u"LAN:HostNotResponding" });
			event(Event{ Event::HostLeave });
			leaveToLobby();
		}
		else if (m_host)
		{
			for (int s = 1; s < MAX_SLOTS; ++s)
			{
				if (m_current.info.slots[s].isHuman() && now - m_current.lastHeard[(size_t)s] > 8ull * m_options.resendMs)
				{
					const std::u16string who = m_current.info.slots[s].name;
					m_current.info.slots[s] = SkirmishGameSlot();
					m_current.info.slots[s].state = SLOT_OPEN;
					m_current.lobby[(size_t)s] = NetAddress();
					m_current.game[(size_t)s] = NetAddress();
					note("slot " + std::to_string(s) + " dropped (not heard)");
					event(Event{ Event::Chat, RET_OK, s, true, who, u"LAN:PlayerDropped" });
					event(Event{ Event::PlayerLeave, RET_OK, s, false, who });
					broadcastOptions();
				}
			}
		}
	}
	// the pending join / leave
	if (m_pending != ACT_NONE && now > m_expiration)
	{
		if (m_pending == ACT_JOIN)
		{
			event(Event{ Event::GameJoin, RET_TIMEOUT });
		}
		m_pending = ACT_NONE;
	}
	// OpenBFME: the host repeats GAME_START until every player answered, then starts too
	if (m_starting && m_host)
	{
		bool all = true;
		for (int s = 1; s < MAX_SLOTS; ++s)
		{
			all = all && (!m_current.info.slots[s].isHuman() || (m_confirmingMap ? m_mapConfirmed : m_startAcked)[(size_t)s]);
		}
		if (all && m_confirmingMap)
		{
			// issue #627: a player starts as soon as it has GAME_START, which cannot be taken back: first everybody says once more that the map is there
			m_confirmingMap = false;
			m_lastStartSend = 0;
			note("every player still has the map");
			all = std::none_of(std::begin(m_current.info.slots) + 1, std::end(m_current.info.slots), [](const SkirmishGameSlot &s) { return s.isHuman(); });
		}
		if (all)
		{
			m_starting = false;
			m_started = true;
			note("every player has the start");
			event(Event{ Event::GameStart });
		}
		else if (m_lastStartSend == 0 || now - m_lastStartSend >= m_options.startResendMs)
		{
			if (m_lastStartSend == 0)
			{
				m_expiration = now + kStartGiveUpMs;
			}
			else if (now > m_expiration)
			{
				m_errors.push_back("a player did not answer the game start in " + std::to_string(kStartGiveUpMs) + " ms");
				m_starting = false;
				m_current.inProgress = false;
				return;
			}
			m_lastStartSend = now;
			if (m_confirmingMap)
			{
				broadcastOptions(); // each copy is answered (handleGameOptions)
				return;
			}
			for (int s = 1; s < MAX_SLOTS; ++s)
			{
				if (m_current.info.slots[s].isHuman() && !m_startAcked[(size_t)s])
				{
					std::vector<std::uint8_t> h = header(LANMessageType::GAME_START);
					NetByteWriter w;
					w.u8((std::uint8_t)s); // the receiver's slot
					w.bytes(LANLobby::encodeStart(m_start));
					std::vector<std::uint8_t> b = w.take();
					h.insert(h.end(), b.begin(), b.end());
					sendTo(m_current.lobby[(size_t)s], h);
				}
			}
		}
	}
}

void LANAPI::pruneFragments(std::uint64_t now)
{
	m_fragments.erase(std::remove_if(m_fragments.begin(), m_fragments.end(), [now](const FragmentBuffer &f) {
		return now >= f.lastTouched && now - f.lastTouched > kFragmentTimeoutMs;
	}), m_fragments.end());
}

void LANAPI::handle(const NetAddress &from, const std::vector<std::uint8_t> &bytes, std::uint64_t now)
{
	handleMessage(from, bytes, now, true);
}

void LANAPI::handleMessage(const NetAddress &from, const std::vector<std::uint8_t> &bytes, std::uint64_t now, bool allowFragment)
{
	// lane PLATFORMICON-1: whatever the message changed in the game's slots, the platforms told are copied into them after it
	struct Sync
	{
		LANAPI &self;
		~Sync()
		{
			self.sendPlatform(false);
			self.syncPlatforms();
		}
	} sync{ *this };
	NetByteReader r(bytes);
	if (r.u16() != kMagic || r.failed())
	{
		return; // not a lobby message (the game socket's datagrams never come here)
	}
	const std::uint8_t version = r.u8();
	if (version != kVersion)
	{
		m_errors.push_back("a LAN lobby message of version " + std::to_string(version) + " (this build speaks " + std::to_string(kVersion) + ") from " + from.text());
		return;
	}
	const std::uint8_t type = r.u8();
	const std::uint32_t nonce = r.u32();
	const std::u16string sender = r.wstr();
	if (nonce == m_nonce)
	{
		return; // our own message (a broadcast comes back on every interface)
	}
	if (r.failed())
	{
		m_errors.push_back("a malformed LAN lobby message from " + from.text());
		return;
	}
	// lane MP-2 (review): every message is read whole and checked (nothing missing, nothing after it) before it changes any lobby state
	auto complete = [&](const char *what) {
		if (r.failed() || !r.atEnd())
		{
			m_errors.push_back(std::string("a malformed ") + what + " from " + from.text() + ": "
				+ (r.badFlag() ? std::string("a flag that is not 0 / 1") : r.failed() ? std::string("truncated") : std::to_string(r.remaining()) + " trailing bytes"));
			return false;
		}
		return true;
	};
	auto heardPlayer = [&]() {
		for (LobbyPlayer &p : m_lobbyPlayers)
		{
			if (p.address == from || (p.nonce == nonce && p.address.port == from.port))
			{
				p.address = p.nonce == nonce ? discoveryAddress(p.address, from) : from;
				p.nonce = nonce;
				p.lastHeard = now;
				if (p.name != sender)
				{
					p.name = sender;
					event(Event{ Event::NameChange, RET_OK, -1, false, sender });
				}
				return;
			}
		}
		m_lobbyPlayers.push_back(LobbyPlayer{ sender, from, now, nonce });
		event(Event{ Event::PlayerList });
	};
	auto heardInGame = [&]() {
		if (m_inGame)
		{
			const int s = slotOf(from);
			if (s >= 0)
			{
				m_current.lastHeard[(size_t)s] = now;
			}
			if (!m_host && from == m_current.lobby[0])
			{
				m_current.lastHeardHost = now;
			}
		}
	};
	switch (type)
	{
	case LANMessageType::REQUEST_LOCATIONS:
		// ZH handleRequestLocations: a lobby player answers with LOBBY_ANNOUNCE, a host with GAME_ANNOUNCE
		if (!complete("location request"))
		{
			return;
		}
		heardInGame();
		if (!m_inGame)
		{
			sendTo(from, header(LANMessageType::LOBBY_ANNOUNCE));
		}
		else if (m_host && !m_current.inProgress)
		{
			sendTo(from, gameAnnounce());
		}
		return;
	case LANMessageType::LOBBY_ANNOUNCE:
		if (complete("lobby announcement"))
		{
			heardInGame();
			heardPlayer();
		}
		return;
	case LANMessageType::REQUEST_LOBBY_LEAVE:
	{
		if (!complete("lobby leave"))
		{
			return;
		}
		heardInGame();
		const size_t before = m_lobbyPlayers.size();
		m_lobbyPlayers.erase(std::remove_if(m_lobbyPlayers.begin(), m_lobbyPlayers.end(), [&](const LobbyPlayer &p) {
			return p.address == from || (p.nonce == nonce && p.address.port == from.port);
		}),
			m_lobbyPlayers.end());
		if (before != m_lobbyPlayers.size())
		{
			event(Event{ Event::PlayerList });
		}
		return;
	}
	case LANMessageType::GAME_ANNOUNCE:
		if (handleGameAnnounce(r, nonce, from, now))
		{
			heardInGame();
		}
		return;
	case LANMessageType::REQUEST_JOIN:
		if (handleRequestJoin(r, sender, from, now))
		{
			heardInGame();
		}
		return;
	case LANMessageType::JOIN_ACCEPT:
	{
		const int slot = r.u8();
		if (!complete("join accept"))
		{
			return;
		}
		if (m_pending != ACT_JOIN || !(from == m_joinTarget) || slot <= 0 || slot >= MAX_SLOTS)
		{
			return;
		}
		m_pending = ACT_NONE;
		m_inGame = true;
		m_host = false;
		m_localSlot = slot;
		m_current = LANGame();
		resetPlatforms();
		m_current.host = from;
		m_current.lobby[0] = from;
		m_current.lastHeardHost = now;
		m_started = false;
		for (const LANGame &g : m_games)
		{
			if (g.host == from)
			{
				m_current.name = g.name;
				m_current.info = g.info;
			}
		}
		note("joined as slot " + std::to_string(slot));
		event(Event{ Event::GameJoin, RET_OK, slot });
		return;
	}
	case LANMessageType::JOIN_DENY:
	{
		const int reason = r.u8();
		const std::optional<GameEdition> theirs = gameEditionNamed(r.str()); // EDITION-1: "" from a host whose identity states none
		if (!complete("join deny"))
		{
			return;
		}
		if (reason <= RET_OK || reason > RET_UNKNOWN)
		{
			m_errors.push_back("a join deny from " + from.text() + " with the reason " + std::to_string(reason));
			return;
		}
		if (m_pending != ACT_JOIN || !(from == m_joinTarget))
		{
			return;
		}
		m_pending = ACT_NONE;
		note("join denied (" + std::to_string(reason) + ")");
		Event e{ Event::GameJoin, (ReturnType)reason };
		if (const std::optional<GameEdition> ours = m_profile.edition(); reason == RET_CRC_MISMATCH && ours && theirs && *ours != *theirs)
		{
			const std::string why = std::string("The host plays ") + gameEditionTitle(*theirs) + "; this game runs " + gameEditionTitle(*ours) + ".";
			note("join denied: " + why);
			e.text.assign(why.begin(), why.end());
		}
		event(e);
		return;
	}
	case LANMessageType::REQUEST_GAME_LEAVE:
	{
		const bool kicked = r.flag();
		if (!complete("game leave"))
		{
			return;
		}
		heardInGame();
		if (!m_inGame)
		{
			return;
		}
		if (!m_host && from == m_current.lobby[0])
		{
			// the host left (ZH OnHostLeave) or removed us
			event(Event{ kicked ? Event::Kicked : Event::HostLeave });
			note(kicked ? "kicked by the host" : "the host left");
			leaveToLobby();
			return;
		}
		if (m_host)
		{
			const int s = slotOf(from);
			if (s > 0)
			{
				const std::u16string who = m_current.info.slots[s].name;
				m_current.info.slots[s] = SkirmishGameSlot();
				m_current.info.slots[s].state = SLOT_OPEN;
				m_current.lobby[(size_t)s] = NetAddress();
				m_current.game[(size_t)s] = NetAddress();
				m_current.accepted.fill(false);
				event(Event{ Event::PlayerLeave, RET_OK, s, false, who });
				broadcastOptions();
			}
		}
		return;
	}
	case LANMessageType::SET_ACCEPT:
	{
		const bool flag = r.flag();
		if (!complete("accept"))
		{
			return;
		}
		heardInGame();
		const int s = slotOf(from);
		if (m_host && s > 0)
		{
			m_current.accepted[(size_t)s] = flag;
			event(Event{ Event::Accept, RET_OK, s, flag });
			broadcastOptions();
		}
		return;
	}
	case LANMessageType::CHAT:
	{
		const std::u16string text = r.wstr();
		const bool system = r.flag();
		if (!complete("chat"))
		{
			return;
		}
		heardInGame();
		if (m_inGame && slotOf(from) >= 0)
		{
			event(Event{ Event::Chat, RET_OK, slotOf(from), system, sender, text });
			if (system)
			{
				note("system: " + utf8Of(text)); // WOTR2 milestone 8 (step 4): the host's refusals of a resumed war, in every player's log
			}
		}
		else if (!m_inGame && std::any_of(m_lobbyPlayers.begin(), m_lobbyPlayers.end(), [&](const LobbyPlayer &p) { return p.nonce == nonce && p.address.port == from.port; }))
		{
			event(Event{ Event::Chat, RET_OK, -1, false, sender, text }); // ZH handleChat: in the lobby, a line of a player it knows; never a system line
		}
		return;
	}
	case LANMessageType::GAME_OPTIONS:
		if (handleGameOptions(r, from, now))
		{
			heardInGame();
		}
		return;
	case LANMessageType::GAME_START:
		if (handleGameStart(r, from))
		{
			heardInGame();
		}
		return;
	case LANMessageType::GAME_START_ACK:
	{
		if (!complete("game start answer"))
		{
			return;
		}
		heardInGame();
		const int s = slotOf(from);
		if (m_host && m_starting && s > 0)
		{
			m_startAcked[(size_t)s] = true;
		}
		return;
	}
	case LANMessageType::MAP_AVAILABILITY:
		if (handleMapAvailability(r, from))
		{
			heardInGame();
		}
		return;
	case LANMessageType::PLATFORM_INFO:
	{
		// lane PLATFORMICON-1: one byte, PlatformKind 0 .. 3, from a human of our game. A message that is cut or has bytes after it, or a value outside
		// the closed set, changes nothing and is named in errors()
		const std::uint8_t code = r.u8();
		if (!complete("platform message"))
		{
			return;
		}
		PlatformKind kind = PlatformKind::None;
		if (!platformFromByte(code, kind))
		{
			m_errors.push_back("a platform message from " + from.text() + " with the platform " + std::to_string(code) + " (0 .. 3 are known): ignored");
			return;
		}
		heardInGame();
		const int s = slotOf(from);
		if (m_inGame && s >= 0 && s != m_localSlot)
		{
			m_peerPlatform[(size_t)s] = kind;
			m_peerPlatformAddr[(size_t)s] = from;
		}
		return;
	}
	case LANMessageType::FRAGMENT:
	{
		if (!allowFragment)
		{
			m_errors.push_back("a nested LAN fragment from " + from.text());
			return;
		}
		const std::uint32_t transferId = r.u32();
		const std::uint16_t chunkSize = r.u16();
		const std::uint16_t fragIndex = r.u16();
		const std::uint16_t fragCount = r.u16();
		const std::uint32_t totalBytes = r.u32();
		const std::vector<std::uint8_t> chunk = r.bytes();
		if (!complete("fragment"))
		{
			return;
		}
		if (totalBytes <= kMaxWireDatagramBytes || totalBytes > kMaxDatagramBytes || chunkSize < kMinFragmentChunkBytes || chunkSize > kMaxWireDatagramBytes)
		{
			m_errors.push_back("a LAN fragment with invalid bounds from " + from.text());
			return;
		}
		const size_t expectedCount = ((size_t)totalBytes + (size_t)chunkSize - 1) / (size_t)chunkSize;
		if (fragCount < 2 || fragCount > kMaxFragmentCount || (size_t)fragCount != expectedCount || fragIndex >= fragCount)
		{
			m_errors.push_back("a LAN fragment with invalid index/count from " + from.text());
			return;
		}
		const size_t offset = (size_t)fragIndex * (size_t)chunkSize;
		const size_t expectedLen = std::min<size_t>(chunkSize, (size_t)totalBytes - offset);
		if (chunk.size() != expectedLen)
		{
			m_errors.push_back("a LAN fragment with mismatched length from " + from.text());
			return;
		}
		pruneFragments(now);
		auto it = std::find_if(m_fragments.begin(), m_fragments.end(), [&](const FragmentBuffer &f) {
			return f.from == from && f.transferId == transferId;
		});
		if (it != m_fragments.end())
		{
			if (it->totalBytes != totalBytes || it->chunkSize != chunkSize || it->fragCount != fragCount)
			{
				m_fragments.erase(it);
				m_errors.push_back("conflicting LAN fragment metadata from " + from.text());
				return;
			}
		}
		else
		{
			if (m_fragments.size() >= kMaxPendingFragments)
			{
				auto oldest = std::min_element(m_fragments.begin(), m_fragments.end(), [](const FragmentBuffer &a, const FragmentBuffer &b) {
					return a.lastTouched < b.lastTouched;
				});
				m_fragments.erase(oldest);
			}
			FragmentBuffer buf;
			buf.from = from;
			buf.transferId = transferId;
			buf.chunkSize = chunkSize;
			buf.fragCount = fragCount;
			buf.totalBytes = totalBytes;
			buf.lastTouched = now;
			buf.data.resize(totalBytes);
			buf.received.assign(fragCount, false);
			m_fragments.push_back(std::move(buf));
			it = m_fragments.end() - 1;
		}
		it->lastTouched = now;
		if (it->received[fragIndex])
		{
			if (std::memcmp(it->data.data() + offset, chunk.data(), chunk.size()) != 0)
			{
				m_fragments.erase(it);
				m_errors.push_back("conflicting duplicate LAN fragment from " + from.text());
				return;
			}
		}
		else
		{
			std::memcpy(it->data.data() + offset, chunk.data(), chunk.size());
			it->received[fragIndex] = true;
			++it->receivedCount;
		}
		if (it->receivedCount == it->fragCount)
		{
			std::vector<std::uint8_t> assembled = std::move(it->data);
			m_fragments.erase(it);
			if (fnv1a32(assembled) != transferId)
			{
				m_errors.push_back("a LAN fragment reassembly failed its integrity check from " + from.text());
				return;
			}
			handleMessage(from, assembled, now, false);
		}
		return;
	}
	default:
		note("unhandled LAN message type " + std::to_string(type) + " from " + from.text());
		return;
	}
}

bool LANAPI::handleGameAnnounce(NetByteReader &r, std::uint32_t nonce, const NetAddress &from, std::uint64_t now)
{
	LANGame g;
	g.name = r.wstr();
	g.inProgress = r.flag();
	g.profileDigest = r.str();
	std::string error;
	if (!NetPacket::readGameInfo(r, g.info, &error, true, true, true, true, true, true) || r.failed() || !r.atEnd()) // lane UBERJOIN-1: an announcement without the profile is Faithful; protocol 8: scaleCommandPoints; protocol 11: slotPreorder
	{
		m_errors.push_back("a malformed game announcement from " + from.text() + ": " + (error.empty() ? std::string("truncated or trailing bytes") : error));
		return false;
	}
	g.host = from;
	g.hostNonce = nonce;
	g.lastHeardHost = now;
	for (LANGame &e : m_games)
	{
		if (e.host == from || (e.hostNonce == nonce && e.host.port == from.port))
		{
			if (e.hostNonce == nonce)
			{
				g.host = discoveryAddress(e.host, from);
			}
			e = g;
			event(Event{ Event::GameList });
			return true;
		}
	}
	m_games.push_back(g);
	event(Event{ Event::GameList });
	return true;
}

bool LANAPI::handleRequestJoin(NetByteReader &r, const std::u16string &sender, const NetAddress &from, std::uint64_t now)
{
	// ZH handleRequestJoin: the host checks the request and gives the joiner the first open slot
	const std::string digest = r.str();
	const std::uint16_t gamePort = r.u16();
	if (r.failed() || !r.atEnd())
	{
		m_errors.push_back("a malformed join request from " + from.text());
		return false;
	}
	if (!amIHost())
	{
		return true;
	}
	auto deny = [&](ReturnType why) {
		std::vector<std::uint8_t> h = header(LANMessageType::JOIN_DENY);
		h.push_back((std::uint8_t)why);
		NetByteWriter w;
		w.str(m_profile.edition() ? gameEditionName(*m_profile.edition()) : "");
		const std::vector<std::uint8_t> b = w.take();
		h.insert(h.end(), b.begin(), b.end());
		sendTo(from, h);
		note("denied a join from " + from.text() + " (" + std::to_string((int)why) + ")");
	};
	// before the repeated request below: a player who comes back to the slot's address with another build or edition is not the one in the slot
	if (digest != m_profile.digest)
	{
		deny(RET_CRC_MISMATCH);
		return true;
	}
	const int already = slotOf(from);
	if (already > 0)
	{
		std::vector<std::uint8_t> h = header(LANMessageType::JOIN_ACCEPT); // a repeated request: the same answer
		h.push_back((std::uint8_t)already);
		sendTo(from, h);
		return true;
	}
	if (m_current.inProgress)
	{
		deny(RET_GAME_STARTED);
		return true;
	}
	for (const SkirmishGameSlot &s : m_current.info.slots)
	{
		if (s.isHuman() && s.name == sender)
		{
			deny(RET_DUPLICATE_NAME);
			return true;
		}
	}
	int slot = -1;
	for (int s = 1; s < MAX_SLOTS && slot < 0; ++s)
	{
		slot = m_current.info.slots[s].state == SLOT_OPEN ? s : -1;
	}
	if (slot < 0)
	{
		deny(RET_GAME_FULL);
		return true;
	}
	SkirmishGameSlot &gs = m_current.info.slots[slot];
	gs = SkirmishGameSlot();
	gs.state = SLOT_PLAYER;
	gs.name = sender;
	gs.hasMap = !isUserMapGame(m_current.info); // issue #627: until the player answers
	m_mapAnswers[(size_t)slot].clear();
	m_current.lobby[(size_t)slot] = from;
	m_current.game[(size_t)slot] = NetAddress{ from.ip, gamePort };
	m_current.lastHeard[(size_t)slot] = now;
	m_current.accepted.fill(false);
	std::vector<std::uint8_t> h = header(LANMessageType::JOIN_ACCEPT);
	h.push_back((std::uint8_t)slot);
	sendTo(from, h);
	note("slot " + std::to_string(slot) + " joined: " + toNarrow(sender));
	event(Event{ Event::PlayerJoin, RET_OK, slot, false, sender });
	broadcastOptions();
	return true;
}

bool LANAPI::handleGameOptions(NetByteReader &r, const NetAddress &from, std::uint64_t now)
{
	const std::uint8_t kind = r.u8();
	if (r.failed())
	{
		m_errors.push_back("a malformed game options message from " + from.text());
		return false;
	}
	if (kind == OPT_HELLO)
	{
		if (!r.atEnd())
		{
			m_errors.push_back("a game keep-alive from " + from.text() + " with " + std::to_string(r.remaining()) + " trailing bytes");
			return false;
		}
		return true; // the keep-alive (its arrival refreshed the slot)
	}
	if (kind == OPT_SLOT_REQUEST)
	{
		return handleSlotRequest(r, from);
	}
	if (kind == OPT_SLOT_CREATE_A_HERO)
	{
		return handleSlotCreateAHero(r, from);
	}
	if (kind == OPT_SAVE_AVAILABILITY)
	{
		return handleSaveAvailability(r, from);
	}
	if (kind != OPT_FULL)
	{
		m_errors.push_back("game options of the unknown kind " + std::to_string(kind) + " from " + from.text());
		return false;
	}
	LANGame g;
	g.name = r.wstr();
	std::string error;
	if (!NetPacket::readGameInfo(r, g.info, &error, false, true, true, true, true, true)) // protocol 5: game mode; protocol 8: scaleCommandPoints; protocol 11: slotPreorder
	{
		m_errors.push_back("malformed game options: " + error);
		return false;
	}
	for (int s = 0; s < g.info.serializedSlotCount(); ++s)
	{
		g.lobby[(size_t)s] = readAddress(r);
		g.game[(size_t)s] = readAddress(r);
		g.accepted[(size_t)s] = r.flag();
	}
	if (r.failed() || !r.atEnd())
	{
		m_errors.push_back((r.badFlag() ? "game options with a flag that is not 0 / 1 from " : r.failed() ? "truncated game options from " : "game options with trailing bytes from ") + from.text());
		return false;
	}
	std::string why;
	if (!gameInfoValid(g.info, &why))
	{
		m_errors.push_back("game options from " + from.text() + " with " + why + ": refused");
		return false;
	}
	if (!m_inGame || m_host || !(from == m_current.lobby[0]))
	{
		return true;
	}
	// the host's own lobby address is the one we hear it from
	g.lobby[0] = from;
	g.game[0].ip = g.game[0].ip == 0 ? from.ip : g.game[0].ip;
	g.host = from;
	g.lastHeardHost = now;
	g.lastHeard = m_current.lastHeard;
	if (!g.info.slots[m_localSlot].isHuman() || g.info.slots[m_localSlot].name != m_name)
	{
		// our slot is not ours any more: the host removed us (ZH: the slot list without our name)
		note("our slot was taken away");
		event(Event{ Event::Kicked });
		leaveToLobby();
		return true;
	}
	m_current = g;
	event(Event{ Event::GameOptions });
	if (m_current.info.slots[0].hasMap)
	{
		m_mapAnswers[0].clear();
	}
	else
	{
		mapAvailabilityEvent(0, false); // the host's own files changed (refreshHostMap)
	}
	if (g.info.resumed())
	{
		sendSaveAvailability(); // WOTR2 milestone 8 (step 4): answered with every copy of the options (the datagrams may be lost)
	}
	if (isUserMapGame(m_current.info))
	{
		sendMapAvailability(m_current.info); // issue #627: likewise
	}
	return true;
}

// WOTR2 milestone 8 (step 4): a joiner's answer to a resumed war: its copy of the save (by the identity) and that copy's loaded state hash
void LANAPI::sendSaveAvailability()
{
	const SkirmishGameInfo &info = m_current.info;
	// a refused check is made again with the next options (the player may have copied the save in meanwhile)
	if (!m_checkedDone || !m_checkedWhy.empty() || m_checkedSave != info.resumeSave || m_checkedHash != info.resumeHash)
	{
		m_checkedSave = info.resumeSave;
		m_checkedHash = info.resumeHash;
		m_checkedWhy = m_options.resumeCheck ? m_options.resumeCheck(info.resumeSave, info.resumeHash) : std::string("this game cannot look for saved wars");
		m_checkedDone = true;
		note(m_checkedWhy.empty() ? "has the resumed war's save" : "cannot resume the war: " + m_checkedWhy);
	}
	std::vector<std::uint8_t> h = header(LANMessageType::GAME_OPTIONS);
	NetByteWriter w;
	w.u8(OPT_SAVE_AVAILABILITY);
	w.str(m_checkedSave);
	w.u8(m_checkedWhy.empty() ? 1 : 0);
	w.str(m_checkedWhy);
	std::vector<std::uint8_t> b = w.take();
	h.insert(h.end(), b.begin(), b.end());
	sendTo(m_current.lobby[0], h);
}

bool LANAPI::handleSaveAvailability(NetByteReader &r, const NetAddress &from)
{
	const std::string save = r.str();
	const std::uint8_t ok = r.u8();
	const std::string why = r.str();
	if (r.failed() || !r.atEnd() || ok > 1 || save.size() > 64 || why.size() > 512)
	{
		m_errors.push_back("a malformed save availability from " + from.text());
		return false;
	}
	const int s = slotOf(from);
	if (!m_host || s <= 0 || !m_current.info.slots[s].isHuman())
	{
		return true;
	}
	SaveCheck &c = m_saveChecks[(size_t)s];
	c.heard = true;
	c.ok = ok == 1 && why.empty();
	c.save = save;
	c.why = why;
	c.player = m_current.info.slots[s].name;
	return true;
}

void LANAPI::hostSetResumeSeats(const std::vector<ResumeSeat> &seats, const GameRules &rules)
{
	m_resumeSeats = seats;
	m_resumeRules = rules;
}

bool LANAPI::handleSlotRequest(NetByteReader &r, const NetAddress &from)
{
	// a player's request for its own slot (ZH LanGameOptionsMenu -> RequestGameOptions -> the host's handleGameOptions)
	const int playerTemplate = r.i32();
	const int color = r.i32();
	const int team = r.i32();
	const int startPos = r.i32();
	const int handicap = r.i32(); // lane OWNERFIX-2 (protocol 3)
	const int preorder = r.i32(); // protocol 11: preorder entitlement (kKeep, 0, or 1)
	if (r.failed() || !r.atEnd())
	{
		m_errors.push_back("a malformed slot request from " + from.text());
		return false;
	}
	std::string why;
	if (!slotRequestValid(m_current.info, playerTemplate, color, team, startPos, handicap, preorder, &why))
	{
		m_errors.push_back("a slot request from " + from.text() + " with the " + why + ": refused");
		return false;
	}
	const int s = slotOf(from);
	if (!m_inGame || !m_host || s <= 0)
	{
		return true;
	}
	SkirmishGameInfo info = m_current.info;
	// RW 0x64A31E: asked from a screen that still showed another scenario or map, the position may be none of this game's
	const bool startRefused = startPos >= 0 && m_options.startPositionValid && !m_options.startPositionValid(info, startPos);
	if (startRefused)
	{
		// no error: the request and the host's choice only crossed (openbfme_peer leaves the lobby at the first error)
		note("a slot request from " + from.text() + " with the start position " + std::to_string(startPos) + ", which this game does not offer: kept the slot's");
	}
	applySlotRequest(info, s, playerTemplate, color, team, startRefused ? kKeep : startPos, handicap, preorder);
	hostSetOptions(info);
	return true;
}

bool LANAPI::handleGameStart(NetByteReader &r, const NetAddress &from)
{
	const int slot = r.u8();
	const std::vector<std::uint8_t> payload = r.bytes();
	if (r.failed() || !r.atEnd())
	{
		m_errors.push_back("a malformed game start from " + from.text());
		return false;
	}
	LobbyStart s;
	std::string error;
	if (!LANLobby::decodeStart(payload, s, &error))
	{
		m_errors.push_back("a malformed game start from " + from.text() + ": " + error);
		return false;
	}
	if (!m_inGame || m_host || !(from == m_current.lobby[0]) || slot != m_localSlot)
	{
		return true;
	}
	if (!m_started && isUserMapGame(s.game.game) && !haveUserMap(s.game.game))
	{
		// issue #627: the yes the host went by may be old (the files edited since, or a late datagram): no answer to the start, but a no for the map
		note("the game start is refused: this player does not have the user map " + s.game.game.mapName + " with the host's files");
		sendMapAvailability(s.game.game);
		return true;
	}
	std::vector<std::uint8_t> ack = header(LANMessageType::GAME_START_ACK);
	sendTo(from, ack);
	if (m_started)
	{
		return true; // a repeat
	}
	if (s.profile.digest != m_profile.digest)
	{
		m_errors.push_back("the game start of another profile identity: " + ProfileIdentity::difference(m_profile, s.profile));
		return true;
	}
	if (s.game.game.simulationProfile != m_profile.simulationProfile())
	{
		// lane UBER-1: the start's game of another simulation profile than the identities agree on (a host that broke the rule): refused, never played
		m_errors.push_back(std::string("the game start of the simulation profile ") + simulationProfileName(s.game.game.simulationProfile) + " (this player runs " +
			simulationProfileName(m_profile.simulationProfile()) + ")");
		return true;
	}
	s.localSlot = m_localSlot;
	if (s.addresses[0].ip == 0)
	{
		s.addresses[0].ip = from.ip; // the host's game socket is where we hear the host from
	}
	for (int i = 0; i < MAX_SLOTS; ++i)
	{
		s.game.game.slots[i].platform = m_current.info.slots[i].isHuman() ? m_current.info.slots[i].platform : PlatformKind::None; // lane PLATFORMICON-1: the start carries none
	}
	m_start = s;
	m_started = true;
	m_current.inProgress = true;
	note("the game starts");
	event(Event{ Event::GameStart });
	return true;
}
