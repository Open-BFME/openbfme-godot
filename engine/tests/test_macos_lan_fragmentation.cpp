// OpenBFME. GPL-3.0.
// Regression tests for MTU-safe LAN datagram fragmentation (LANAPI and LANLobby), ensuring large
// retail ProfileIdentity / Create-a-Hero payloads stay <= 1,200 bytes on the wire (avoiding IPv4
// fragmentation and macOS's 9,216-byte default net.inet.udp.maxdgram EMSGSIZE limit).

#include "doctest.h"

#include "GameNetwork/LANAPI.h"
#include "GameNetwork/LANLobby.h"
#include "GameNetwork/NetPacket.h"
#include "GameNetwork/ProfileIdentity.h"
#include "GameNetwork/Transport.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

namespace
{
std::uint16_t nextPortBase()
{
	static std::uint16_t port = 34200;
	const std::uint16_t out = port;
	port = (std::uint16_t)(port + 32);
	return out;
}

// Runs `step` until it returns true: a datagram sent over the loopback is not always readable the moment sendTo returns (macOS delivers it a little later).
// The five seconds only end a test whose datagram never comes
template <typename Step> bool within5s(Step step)
{
	const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);
	while (!step())
	{
		if (std::chrono::steady_clock::now() >= end)
		{
			return false;
		}
		std::this_thread::yield();
	}
	return true;
}

ProfileIdentity largeRetailLikeProfile()
{
	std::vector<MountedArchive> archives;
	for (int i = 0; i < 200; ++i)
	{
		MountedArchive a;
		a.install = (i % 2 == 0) ? "rotwk" : "bfme2";
		a.canonicalPath = "data/archive_" + std::to_string(i) + "_retail_payload_name.big";
		a.md5 = "0123456789abcdef0123456789abcdef";
		a.size = 1048576ull + (std::uint64_t)i;
		archives.push_back(std::move(a));
	}
	return ProfileIdentity::compute(archives, RandomAlgorithm::RotWK_GameDat_LCG, {}, SimulationProfile::Faithful, {}, "abcdef0123456789abcdef0123456789");
}

SkirmishGameInfo sampleGame()
{
	SkirmishGameInfo g;
	g.mapName = "maps/map mp evendim/map mp evendim.map";
	g.mapStartCount = 8;
	g.startingCash = 1000;
	g.seed = 42;
	g.slots[0].state = SLOT_PLAYER;
	g.slots[0].name = u"Host";
	g.slots[0].playerTemplate = 0;
	g.slots[0].color = 0;
	g.slots[0].startPos = 0;
	g.slots[1].state = SLOT_OPEN;
	return g;
}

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

NetByteWriter lanHeader(std::uint8_t type, std::uint32_t nonce, const std::u16string &name)
{
	NetByteWriter w;
	w.u16(0x4E4C);
	w.u8(LANAPI::kProtocolVersion);
	w.u8(type);
	w.u32(nonce);
	w.wstr(name);
	return w;
}
} // namespace

TEST_CASE("LANAPI: large GAME_START (> 9,216 B) fragments into <= 1,200 B datagrams and recovers from dropped chunks across resends")
{
	const ProfileIdentity profile = largeRetailLikeProfile();
	const bool exceedsMacOSMaxDgram = profile.text.size() > 9216;
	REQUIRE(exceedsMacOSMaxDgram);

	std::string err;
	LANAPI::Options opts;
	opts.playerTemplateCount = 16;
	opts.colorCount = 10;
	opts.lobbyPortBase = nextPortBase();
	opts.lobbyPorts = 8;
	opts.broadcast = false;
	opts.extraTargets = { 0x7F000001u };
	opts.startResendMs = 100;

	LANAPI host(profile, u"Host", opts);
	LANAPI joiner(profile, u"Joiner", opts);
	REQUIRE_MESSAGE(host.open(&err), err);
	REQUIRE_MESSAGE(joiner.open(&err), err);

	// Inspect every wire datagram on a proxy UDP socket between host and joiner.
	UDP proxyToHost, proxyToJoiner;
	REQUIRE_MESSAGE(proxyToHost.bind(0x7F000001u, 0, &err), err);
	REQUIRE_MESSAGE(proxyToJoiner.bind(0x7F000001u, 0, &err), err);

	const NetAddress hostAddr{ 0x7F000001u, host.lobbyPort() };
	const NetAddress joinerAddr{ 0x7F000001u, joiner.lobbyPort() };
	const NetAddress proxyHostEnd = proxyToHost.localAddress();
	const NetAddress proxyJoinerEnd = proxyToJoiner.localAddress();

	host.requestGameCreate(sampleGame());
	joiner.requestGameJoinDirect(proxyJoinerEnd);

	size_t maxWireBytes = 0;
	size_t exceededBudget = 0;
	size_t fragmentDatagramsSeen = 0;
	bool droppedOneFragment = false;

	auto pumpProxy = [&]() {
		NetAddress from;
		std::vector<std::uint8_t> d;
		while (proxyToJoiner.receiveFrom(from, d))
		{
			maxWireBytes = std::max(maxWireBytes, d.size());
			if (d.size() > LANAPI::kMaxWireDatagramBytes)
			{
				++exceededBudget;
			}
			proxyToHost.sendTo(hostAddr, d.data(), d.size());
		}
		while (proxyToHost.receiveFrom(from, d))
		{
			maxWireBytes = std::max(maxWireBytes, d.size());
			if (d.size() > LANAPI::kMaxWireDatagramBytes)
			{
				++exceededBudget;
			}
			if (d.size() >= 4 && d[0] == 0x4C && d[1] == 0x4E && d[3] == LANMessageType::FRAGMENT)
			{
				++fragmentDatagramsSeen;
				// Drop the 2nd fragment on the first attempt; host's resend must fill it in via the same transferId.
				if (!droppedOneFragment && fragmentDatagramsSeen == 2)
				{
					droppedOneFragment = true;
					continue;
				}
			}
			proxyToJoiner.sendTo(joinerAddr, d.data(), d.size());
		}
	};

	std::uint64_t clock = 1000;
	bool accepted = false;
	bool startedCall = false;
	for (int step = 0; step < 80 && (!host.started() || !joiner.started()); ++step)
	{
		clock += 50;
		host.update(clock);
		pumpProxy();
		joiner.update(clock);
		pumpProxy();
		if (joiner.currentGame() != nullptr && !accepted)
		{
			joiner.requestAccept(true);
			accepted = true;
		}
		if (accepted && !startedCall && host.currentGame() && host.currentGame()->accepted[1])
		{
			std::string why;
			REQUIRE_MESSAGE(host.hostStartGame(&why), why);
			startedCall = true;
		}
	}

	REQUIRE(host.started());
	REQUIRE(joiner.started());
	CHECK(droppedOneFragment);
	CHECK(exceededBudget == 0);
	CHECK(maxWireBytes == LANAPI::kMaxWireDatagramBytes);
	const bool fragmented = fragmentDatagramsSeen > 1;
	CHECK(fragmented);
	CHECK(host.errors().empty());
	CHECK(joiner.errors().empty());
	CHECK(joiner.start().profile.text == profile.text);
	CHECK(joiner.start().localSlot == 1);
	CHECK(joiner.start().game.game.mapName == "maps/map mp evendim/map mp evendim.map");
}

TEST_CASE("LANAPI: malformed, nested, conflicting, and integrity-failing fragments are rejected with named errors")
{
	const ProfileIdentity profile = ProfileIdentity::compute({}, RandomAlgorithm::RotWK_GameDat_LCG);
	std::string err;
	LANAPI::Options opts;
	opts.playerTemplateCount = 16;
	opts.colorCount = 10;
	opts.lobbyPortBase = nextPortBase();
	opts.lobbyPorts = 8;
	opts.broadcast = false;
	opts.extraTargets = { 0x7F000001u };

	LANAPI host(profile, u"Host", opts);
	REQUIRE_MESSAGE(host.open(&err), err);
	UDP attacker;
	REQUIRE_MESSAGE(attacker.bind(0x7F000001u, 0, &err), err);
	const NetAddress dst{ 0x7F000001u, host.lobbyPort() };

	std::uint64_t clock = 2000;
	auto sendAndUpdate = [&](const std::vector<std::uint8_t> &pkt) {
		REQUIRE(attacker.sendTo(dst, pkt.data(), pkt.size()));
		clock += 10;
		host.update(clock);
	};
	// the host read what was sent, and it named one error more than before
	auto errorCount = [&](size_t count) {
		return within5s([&] {
			host.update(clock);
			return host.errors().size() >= count;
		}) && host.errors().size() == count;
	};

	// 1. Invalid bounds (totalBytes <= kMaxWireDatagramBytes)
	{
		NetByteWriter w = lanHeader(LANMessageType::FRAGMENT, 99, u"Peer");
		w.u32(1);
		w.u16(500);
		w.u16(0);
		w.u16(2);
		w.u32(1000);
		w.bytes(std::vector<std::uint8_t>(500, 0xAA));
		sendAndUpdate(w.data());
		REQUIRE(errorCount(1));
		CHECK(host.errors().back().rfind("a LAN fragment with invalid bounds from ", 0) == 0);
	}

	// 2. Conflicting duplicate fragment
	{
		NetByteWriter w1 = lanHeader(LANMessageType::FRAGMENT, 99, u"Peer");
		w1.u32(0x12345678u);
		w1.u16(700);
		w1.u16(0);
		w1.u16(2);
		w1.u32(1400);
		w1.bytes(std::vector<std::uint8_t>(700, 0x11));
		sendAndUpdate(w1.data());

		NetByteWriter w2 = lanHeader(LANMessageType::FRAGMENT, 99, u"Peer");
		w2.u32(0x12345678u);
		w2.u16(700);
		w2.u16(0);
		w2.u16(2);
		w2.u32(1400);
		w2.bytes(std::vector<std::uint8_t>(700, 0x22));
		sendAndUpdate(w2.data());
		REQUIRE(errorCount(2));
		CHECK(host.errors().back().rfind("conflicting duplicate LAN fragment from ", 0) == 0);
	}

	// 3. Wrong transferId integrity check
	{
		const std::vector<std::uint8_t> fakePayload(1400, 0x55);
		const std::uint32_t wrongId = fnv1a32(fakePayload) ^ 1u;
		for (std::uint16_t idx = 0; idx < 2; ++idx)
		{
			NetByteWriter w = lanHeader(LANMessageType::FRAGMENT, 99, u"Peer");
			w.u32(wrongId);
			w.u16(700);
			w.u16(idx);
			w.u16(2);
			w.u32(1400);
			w.bytes(std::vector<std::uint8_t>(700, 0x55));
			sendAndUpdate(w.data());
		}
		REQUIRE(errorCount(3));
		CHECK(host.errors().back().rfind("a LAN fragment reassembly failed its integrity check from ", 0) == 0);
	}

	// 4. Nested fragment rejected
	{
		NetByteWriter inner = lanHeader(LANMessageType::FRAGMENT, 99, u"Peer");
		inner.u32(1);
		inner.u16(700);
		inner.u16(0);
		inner.u16(2);
		inner.u32(1400);
		inner.bytes(std::vector<std::uint8_t>(1400, 0x33));
		const std::vector<std::uint8_t> innerBytes = inner.take();
		const std::uint32_t id = fnv1a32(innerBytes);
		const std::uint16_t chunkSize = 800;
		const std::uint16_t fragCount = (std::uint16_t)((innerBytes.size() + chunkSize - 1) / chunkSize);
		for (std::uint16_t idx = 0; idx < fragCount; ++idx)
		{
			const size_t offset = (size_t)idx * chunkSize;
			const size_t len = std::min<size_t>(chunkSize, innerBytes.size() - offset);
			NetByteWriter w = lanHeader(LANMessageType::FRAGMENT, 99, u"Peer");
			w.u32(id);
			w.u16(chunkSize);
			w.u16(idx);
			w.u16(fragCount);
			w.u32((std::uint32_t)innerBytes.size());
			w.bytes(std::vector<std::uint8_t>(innerBytes.begin() + (std::ptrdiff_t)offset, innerBytes.begin() + (std::ptrdiff_t)(offset + len)));
			sendAndUpdate(w.data());
		}
		REQUIRE(errorCount(4));
		CHECK(host.errors().back().rfind("a nested LAN fragment from ", 0) == 0);
	}
}

TEST_CASE("LANLobby: large JOIN and START (> 9,216 B) fragment into <= 1,200 B datagrams end-to-end")
{
	const ProfileIdentity profile = largeRetailLikeProfile();
	const bool exceedsMacOSMaxDgram = profile.text.size() > 9216;
	REQUIRE(exceedsMacOSMaxDgram);

	std::string err;
	UDP hostSock, clientSock, proxyHost, proxyClient;
	REQUIRE_MESSAGE(hostSock.bind(0x7F000001u, 0, &err), err);
	REQUIRE_MESSAGE(clientSock.bind(0x7F000001u, 0, &err), err);
	REQUIRE_MESSAGE(proxyHost.bind(0x7F000001u, 0, &err), err);
	REQUIRE_MESSAGE(proxyClient.bind(0x7F000001u, 0, &err), err);

	NewGameMessage msg;
	msg.game = sampleGame();
	msg.game.slots[1].state = SLOT_PLAYER;
	msg.game.slots[1].name = u"Joiner";

	LANLobbyHost host(hostSock, msg, 0, 2, 100, profile);
	LANLobbyClient client(clientSock, proxyClient.localAddress(), u"Joiner", profile);

	size_t maxWireBytes = 0;
	size_t exceededBudget = 0;
	size_t clientFragments = 0;
	size_t hostFragments = 0;
	bool hostDone = false, clientDone = false;
	for (int step = 0; step < 100 && (!hostDone || !clientDone); ++step)
	{
		if (!clientDone)
		{
			clientDone = client.poll();
		}
		NetAddress from;
		std::vector<std::uint8_t> d;
		while (proxyClient.receiveFrom(from, d))
		{
			maxWireBytes = std::max(maxWireBytes, d.size());
			if (d.size() > LANLobby::kMaxWireDatagramBytes)
			{
				++exceededBudget;
			}
			if (d.size() >= 3 && d[2] == 6)
			{
				++clientFragments;
			}
			proxyHost.sendTo(hostSock.localAddress(), d.data(), d.size());
		}
		if (!hostDone)
		{
			hostDone = host.poll();
		}
		while (proxyHost.receiveFrom(from, d))
		{
			maxWireBytes = std::max(maxWireBytes, d.size());
			if (d.size() > LANLobby::kMaxWireDatagramBytes)
			{
				++exceededBudget;
			}
			if (d.size() >= 3 && d[2] == 6)
			{
				++hostFragments;
			}
			proxyClient.sendTo(clientSock.localAddress(), d.data(), d.size());
		}
		if (!hostDone || !clientDone)
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		}
	}

	REQUIRE(hostDone);
	REQUIRE(clientDone);
	CHECK(client.error().empty());
	CHECK(exceededBudget == 0);
	CHECK(maxWireBytes == LANLobby::kMaxWireDatagramBytes);
	const bool bothSidesFragmented = clientFragments > 1 && hostFragments > 1;
	CHECK(bothSidesFragmented);
	CHECK(client.start().profile.text == profile.text);
	CHECK(client.slot() == 1);
}

TEST_CASE("LANLobby: fragment version mismatch is refused by name and send failure surfaces in error()")
{
	const ProfileIdentity profile = largeRetailLikeProfile();
	std::string err;
	UDP hostSock, peerSock;
	REQUIRE_MESSAGE(hostSock.bind(0x7F000001u, 0, &err), err);
	REQUIRE_MESSAGE(peerSock.bind(0x7F000001u, 0, &err), err);

	NewGameMessage msg;
	msg.game = sampleGame();
	msg.game.slots[1].state = SLOT_PLAYER;
	LANLobbyHost host(hostSock, msg, 0, 2, 100, profile);

	// 1. Wrong fragment version sent to host -> host replies LOBBY_REFUSE naming both versions
	{
		NetByteWriter w;
		w.u16(0x4C42);
		w.u8(6); // LOBBY_FRAGMENT
		w.u8(12); // pre-fragmentation version
		w.u32(0x11223344u);
		w.u16(700);
		w.u16(0);
		w.u16(2);
		w.u32(1400);
		w.bytes(std::vector<std::uint8_t>(700, 0xAA));
		REQUIRE(peerSock.sendTo(hostSock.localAddress(), w.data().data(), w.data().size()));
		NetAddress from;
		std::vector<std::uint8_t> reply;
		bool complete = false;
		REQUIRE(within5s([&] {
			complete = host.poll() || complete;
			return peerSock.receiveFrom(from, reply);
		}));
		CHECK_FALSE(complete);
		NetByteReader r(reply);
		CHECK(r.u16() == 0x4C42);
		CHECK(r.u8() == 3); // LOBBY_REFUSE
		CHECK(r.str() == "lobby version 12 (the host speaks 14)");
		CHECK(r.atEnd());
	}

	// 2. Wrong fragment version sent to client -> client sets error() naming both versions
	{
		UDP clientSock;
		REQUIRE_MESSAGE(clientSock.bind(0x7F000001u, 0, &err), err);
		LANLobbyClient client(clientSock, peerSock.localAddress(), u"Joiner", profile);
		NetByteWriter w;
		w.u16(0x4C42);
		w.u8(6); // LOBBY_FRAGMENT
		w.u8(12);
		w.u32(0x11223344u);
		w.u16(700);
		w.u16(0);
		w.u16(2);
		w.u32(1400);
		w.bytes(std::vector<std::uint8_t>(700, 0xAA));
		REQUIRE(peerSock.sendTo(clientSock.localAddress(), w.data().data(), w.data().size()));
		bool complete = false;
		REQUIRE(within5s([&] {
			complete = client.poll() || complete;
			return !client.error().empty();
		}));
		CHECK_FALSE(complete);
		CHECK(client.error() == "lobby fragment version 12 (this build speaks 14)");
	}

	// 3. Unbound socket causes UDP::sendTo to fail -> client reports the fragment send failure in error()
	{
		UDP unboundSock;
		LANLobbyClient client(unboundSock, hostSock.localAddress(), u"Joiner", profile);
		CHECK_FALSE(client.poll());
		CHECK(client.error().rfind("failed to send lobby fragment 1/", 0) == 0);
	}
}
