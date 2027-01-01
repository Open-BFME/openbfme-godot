// OpenBFME unit tests. GPL-3.0.
// Issue #627 (stop S-5160): a network game on a user map. Every player of a LAN game answers the host whether it has the map with the same files
// (MAP_AVAILABILITY: ZH LANAPI::RequestHasMap / handleHasMap, RW 0x84D059 / 0x989F1C); the host starts only when all have it, and two processes with
// their own copies of the map stay in lockstep.

#include "doctest.h"

#include "ProcessTestUtil.h"
#include "StartTestUtil.h"

#include "Common/ArchiveFileSystem.h"
#include "Common/AsciiString.h"
#include "GameEngineDevice/Win32Device/Common/Win32BIGFileSystem.h"
#include "GameNetwork/LANAPI.h"
#include "GameNetwork/NetPacket.h"
#include "GameNetwork/OnlineLobbyClient.h"
#include "GameNetwork/Transport.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace
{
namespace stdfs = std::filesystem;
const char *const kUserMap = "userdata/maps/my map/my map.map";

ProfileIdentity profile()
{
	MountedArchive a;
	a.install = "rotwk";
	a.canonicalPath = "test.big";
	a.size = 1;
	a.md5 = "0123456789abcdef0123456789abcdef";
	return ProfileIdentity::compute({ a }, RandomAlgorithm::ZH_CarryChain, {});
}

// the user maps one player has: name, CRC, size
struct Maps
{
	struct One
	{
		std::string name;
		std::uint32_t crc, size;
	};
	std::vector<One> maps;
	mutable int yesLeft = -1; ///< from 0 on the map counts as gone; -1: no limit
	bool has(const std::string &name, std::uint32_t crc, std::uint32_t size) const
	{
		if (yesLeft == 0)
		{
			return false;
		}
		yesLeft -= yesLeft > 0 ? 1 : 0;
		for (const One &m : maps)
		{
			if (m.name == name && m.crc == crc && m.size == size)
			{
				return true;
			}
		}
		return false;
	}
};

struct Lobby
{
	std::vector<std::unique_ptr<LANAPI>> peers;
	std::vector<std::vector<LANAPI::Event>> events;
	std::uint64_t clock = 1000;

	LANAPI &add(const std::u16string &name, const Maps *maps)
	{
		LANAPI::Options o;
		o.playerTemplateCount = 16;
		o.colorCount = 10;
		o.lobbyPortBase = 36480; // below the dynamic ports Windows reserves blocks of
		o.lobbyPorts = 16;
		o.broadcast = false;
		o.extraTargets = { 0x7F000001u };
		o.resendMs = 300;
		o.actionTimeoutMs = 2000;
		if (maps)
		{
			o.hasUserMap = [maps](const std::string &n, std::uint32_t crc, std::uint32_t size) { return maps->has(n, crc, size); };
		}
		peers.push_back(std::make_unique<LANAPI>(profile(), name, o));
		events.emplace_back();
		std::string error;
		REQUIRE_MESSAGE(peers.back()->open(&error), error);
		return *peers.back();
	}
	void run(int ticks)
	{
		for (int t = 0; t < ticks; ++t)
		{
			clock += 20;
			for (size_t i = 0; i < peers.size(); ++i)
			{
				peers[i]->update(clock);
				for (LANAPI::Event &e : peers[i]->takeEvents())
				{
					events[i].push_back(e);
				}
			}
			NetSleepMilliseconds(1);
		}
	}
	void join(LANAPI &who)
	{
		who.requestLocations();
		run(10);
		REQUIRE(who.games().size() == 1);
		who.requestGameJoin(0);
		run(15);
		REQUIRE(who.currentGame());
	}
	// the answers this player's screen was told, as "slot name yes|no"
	std::vector<std::string> answers(size_t peer) const
	{
		std::vector<std::string> out;
		for (const LANAPI::Event &e : events[peer])
		{
			if (e.kind == LANAPI::Event::MapAvailability)
			{
				out.push_back(std::to_string(e.slot) + " " + std::string(e.name.begin(), e.name.end()) + (e.flag ? " yes" : " no"));
			}
		}
		return out;
	}
};

SkirmishGameInfo gameOn(const std::string &map, std::uint32_t crc, std::uint32_t size)
{
	SkirmishGameInfo g;
	g.mapName = map;
	g.mapCRC = crc;
	g.mapSize = size;
	g.startingCash = 1500;
	g.slots[1].state = SLOT_OPEN;
	g.slots[2].state = SLOT_OPEN;
	g.slots[3].state = SLOT_MED_AI;
	g.slots[3].name = u"Computer";
	return g;
}

struct TempFolder
{
	stdfs::path path;
	TempFolder()
	{
		const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
		path = stdfs::temp_directory_path() / ("openbfme-usermaplan-" + std::to_string(stamp));
		stdfs::create_directories(path);
	}
	~TempFolder()
	{
		std::error_code ec;
		stdfs::remove_all(path, ec);
	}
};

std::string readText(const stdfs::path &path)
{
	std::ifstream f(path, std::ios::binary);
	std::stringstream s;
	s << f.rdbuf();
	return s.str();
}

// the value of a report line "key value"
std::string field(const std::string &report, const std::string &key)
{
	std::stringstream s(report);
	for (std::string line; std::getline(s, line);)
	{
		if (!line.empty() && line.back() == '\r')
		{
			line.pop_back();
		}
		if (line.compare(0, key.size() + 1, key + " ") == 0)
		{
			return line.substr(key.size() + 1);
		}
	}
	return std::string();
}
} // namespace

TEST_CASE("user map lan: every player answers for the host's user map; the start waits until all have the same files")
{
	Maps hosts{ { { kUserMap, 0x1234u, 100u } } };
	Maps alices = hosts;
	Maps bobs{ { { kUserMap, 0x9999u, 100u } } }; // the same name, other files
	Lobby lobby;
	LANAPI &host = lobby.add(u"Host", &hosts);
	LANAPI &alice = lobby.add(u"Alice", &alices);
	LANAPI &bob = lobby.add(u"Bob", &bobs);
	host.requestGameCreate(gameOn(kUserMap, 0x1234u, 100u));
	lobby.join(alice);
	lobby.join(bob);
	REQUIRE(host.currentGame());
	CHECK(host.currentGame()->info.slots[0].hasMap);
	CHECK(host.currentGame()->info.slots[1].hasMap);
	CHECK_FALSE(host.currentGame()->info.slots[2].hasMap);
	CHECK(host.currentGame()->info.slots[3].hasMap); // the computer
	// every player sees it
	CHECK(alice.currentGame()->info.slots[1].hasMap);
	CHECK_FALSE(alice.currentGame()->info.slots[2].hasMap);
	CHECK_FALSE(bob.currentGame()->info.slots[2].hasMap);
	// told once each, however often the options and the answers are repeated
	lobby.run(60);
	CHECK(lobby.answers(0) == std::vector<std::string>{ "1 Alice yes", "2 Bob no" });
	CHECK(lobby.answers(1) == std::vector<std::string>{ "1 Alice yes" });
	CHECK(lobby.answers(2) == std::vector<std::string>{ "2 Bob no" });

	alice.requestAccept(true);
	bob.requestAccept(true);
	lobby.run(10);
	REQUIRE(host.currentGame()->accepted[2]);
	std::string reason;
	CHECK_FALSE(host.hostStartGame(&reason));
	CHECK(reason == std::string("Bob does not have the map ") + kUserMap);
	CHECK_FALSE(host.started());

	// Bob gets the host's files: the next options are answered with yes; an answer changes nobody's accept
	bobs.maps[0].crc = 0x1234u;
	lobby.run(40);
	CHECK(host.currentGame()->info.slots[2].hasMap);
	CHECK(host.currentGame()->accepted[1]);
	CHECK(host.currentGame()->accepted[2]);
	CHECK(lobby.answers(0).back() == "2 Bob yes");
	REQUIRE_MESSAGE(host.hostStartGame(&reason), reason);
	lobby.run(30);
	REQUIRE(host.started());
	REQUIRE(alice.started());
	REQUIRE(bob.started());
	CHECK(bob.start().game.game == host.start().game.game);
	CHECK(bob.start().game.game.mapCRC == 0x1234u);
	CHECK(bob.start().game.game.mapSize == 100u);
	for (int s = 0; s < 3; ++s)
	{
		CAPTURE(s);
		CHECK(bob.start().game.game.slots[s].hasMap);
	}
	CHECK(host.errors().empty());
	CHECK(alice.errors().empty());
	CHECK(bob.errors().empty());
}

TEST_CASE("user map lan: files that changed after a player's yes, the host's or a guest's, start no game")
{
	Maps hosts{ { { kUserMap, 0x1234u, 100u } } };
	Maps alices = hosts, bobs = hosts;
	Lobby lobby;
	LANAPI &host = lobby.add(u"Host", &hosts);
	LANAPI &alice = lobby.add(u"Alice", &alices);
	LANAPI &bob = lobby.add(u"Bob", &bobs);
	host.requestGameCreate(gameOn(kUserMap, 0x1234u, 100u));
	lobby.join(alice);
	lobby.join(bob);
	alice.requestAccept(true);
	bob.requestAccept(true);
	lobby.run(20);
	REQUIRE(host.currentGame()->accepted[1]);
	REQUIRE(host.currentGame()->accepted[2]);
	REQUIRE(host.currentGame()->info.slots[1].hasMap);
	REQUIRE(host.currentGame()->info.slots[2].hasMap);

	// the host's own files: every player is told, once
	hosts.maps[0].crc = 1;
	std::string reason;
	CHECK_FALSE(host.hostStartGame(&reason));
	CHECK(reason == std::string("this player's files of the map ") + kUserMap + " changed since the map was chosen");
	CHECK_FALSE(host.currentGame()->info.slots[0].hasMap);
	lobby.run(40);
	CHECK_FALSE(host.hostStartGame(&reason));
	CHECK_FALSE(alice.currentGame()->info.slots[0].hasMap);
	CHECK(lobby.answers(0) == std::vector<std::string>{ "1 Alice yes", "2 Bob yes", "0 Host no" });
	CHECK(lobby.answers(1) == std::vector<std::string>{ "1 Alice yes", "0 Host no" });
	CHECK(lobby.answers(2) == std::vector<std::string>{ "2 Bob yes", "0 Host no" });
	// another choice of the host's does not make them right; the files back in place do
	SkirmishGameInfo info = host.currentGame()->info;
	info.startingCash = 4000;
	REQUIRE(host.hostSetOptions(info));
	CHECK_FALSE(host.currentGame()->info.slots[0].hasMap);
	hosts.maps[0].crc = 0x1234u;
	lobby.run(40);
	CHECK(host.currentGame()->info.slots[0].hasMap);
	CHECK(alice.currentGame()->info.slots[0].hasMap);
	alice.requestAccept(true);
	bob.requestAccept(true);
	lobby.run(20);
	REQUIRE(host.currentGame()->accepted[1]);
	REQUIRE(host.currentGame()->accepted[2]);

	// one guest's: the other, whose files still stand, does not start alone
	alices.maps[0].crc = 1;
	REQUIRE_MESSAGE(host.hostStartGame(&reason), reason); // the host goes by the yes it has and asks again
	lobby.run(10);
	CHECK_FALSE(host.started());
	CHECK_FALSE(alice.started());
	CHECK_FALSE(bob.started());
	CHECK_FALSE(host.currentGame()->inProgress); // called off, not waiting for them
	CHECK_FALSE(host.currentGame()->info.slots[1].hasMap);
	CHECK(host.currentGame()->info.slots[2].hasMap);
	CHECK(lobby.answers(0) == std::vector<std::string>{ "1 Alice yes", "2 Bob yes", "0 Host no", "1 Alice no" });
	CHECK_FALSE(host.hostStartGame(&reason));
	CHECK(reason == std::string("Alice does not have the map ") + kUserMap);

	// both guests' after that second yes: GAME_START is refused too
	alices.maps[0].crc = 0x1234u;
	lobby.run(40);
	alices.yesLeft = bobs.yesLeft = 1;
	REQUIRE_MESSAGE(host.hostStartGame(&reason), reason);
	lobby.run(10);
	CHECK(alices.yesLeft == 0);
	CHECK(bobs.yesLeft == 0);
	CHECK_FALSE(host.started());
	CHECK_FALSE(alice.started());
	CHECK_FALSE(bob.started());
	CHECK_FALSE(host.currentGame()->inProgress);
	alices.yesLeft = bobs.yesLeft = -1;

	lobby.run(40);
	REQUIRE_MESSAGE(host.hostStartGame(&reason), reason);
	lobby.run(30);
	CHECK(host.started());
	CHECK(alice.started());
	CHECK(bob.started());
	CHECK(host.errors().empty());
	CHECK(alice.errors().empty());
	CHECK(bob.errors().empty());
}

TEST_CASE("user map lan: another map asks again; an official map asks nobody; a build that does not answer has no user map")
{
	const std::string second = "userdata/maps/other/other.map";
	Maps alices{ { { kUserMap, 1u, 10u } } };
	Lobby lobby;
	LANAPI &host = lobby.add(u"Host", nullptr);
	LANAPI &alice = lobby.add(u"Alice", &alices);
	LANAPI &old = lobby.add(u"Old", nullptr);
	host.requestGameCreate(gameOn(kUserMap, 1u, 10u));
	lobby.join(alice);
	lobby.join(old);
	CHECK(host.currentGame()->info.slots[1].hasMap);
	CHECK_FALSE(host.currentGame()->info.slots[2].hasMap);

	// the host's other changes keep the answers, whatever the setup it sends says
	SkirmishGameInfo info = host.currentGame()->info;
	info.startingCash = 4000;
	info.slots[1].hasMap = false;
	info.slots[2].hasMap = true;
	REQUIRE(host.hostSetOptions(info));
	CHECK(host.currentGame()->info.slots[1].hasMap);
	CHECK_FALSE(host.currentGame()->info.slots[2].hasMap);

	info = host.currentGame()->info;
	info.mapName = second;
	REQUIRE(host.hostSetOptions(info));
	CHECK_FALSE(host.currentGame()->info.slots[1].hasMap); // at once: the answer was for the map before
	lobby.run(20);
	CHECK_FALSE(host.currentGame()->info.slots[1].hasMap);

	info = host.currentGame()->info;
	info.mapName = "maps/map mp evendim/map mp evendim.map";
	REQUIRE(host.hostSetOptions(info));
	const size_t told = lobby.answers(0).size();
	lobby.run(40);
	CHECK(host.currentGame()->info.slots[1].hasMap);
	CHECK(host.currentGame()->info.slots[2].hasMap);
	CHECK(lobby.answers(0).size() == told);
	CHECK(host.errors().empty());
	CHECK(alice.errors().empty());
}

TEST_CASE("user map lan: an answer for another map or from a stranger changes nothing; a malformed one is an error")
{
	Lobby lobby;
	LANAPI &host = lobby.add(u"Host", nullptr);
	host.requestGameCreate(gameOn(kUserMap, 0x1234u, 100u));
	UDP fake, stranger;
	std::string error;
	REQUIRE_MESSAGE(fake.bind(0, 0, &error), error);
	REQUIRE_MESSAGE(stranger.bind(0, 0, &error), error);
	auto header = [](std::uint8_t type) {
		NetByteWriter w;
		w.u16(0x4E4C); // the lobby's magic and version
		w.u8(LANAPI::kProtocolVersion);
		w.u8(type);
		w.u32(77);
		w.wstr(u"Mallory");
		return w;
	};
	auto deliver = [&](UDP &from, const NetByteWriter &w) {
		from.sendTo(NetAddress{ 0x7F000001u, host.lobbyPort() }, w.data().data(), w.data().size());
		lobby.run(10);
	};
	auto answer = [&](const std::string &map, std::uint32_t crc, std::uint32_t size, std::uint8_t flag) {
		NetByteWriter w = header(LANMessageType::MAP_AVAILABILITY);
		w.str(map);
		w.u32(crc);
		w.u32(size);
		w.u8(flag);
		return w;
	};
	NetByteWriter join = header(LANMessageType::REQUEST_JOIN);
	join.str(profile().digest);
	join.u16(fake.localAddress().port);
	deliver(fake, join);
	REQUIRE(host.currentGame()->info.slots[1].isHuman());
	auto has = [&] { return host.currentGame()->info.slots[1].hasMap; };
	CHECK_FALSE(has());
	deliver(fake, answer("userdata/maps/other/other.map", 0x1234u, 100u, 1));
	CHECK_FALSE(has());
	deliver(fake, answer(kUserMap, 0x1235u, 100u, 1));
	CHECK_FALSE(has());
	deliver(fake, answer(kUserMap, 0x1234u, 101u, 1));
	CHECK_FALSE(has());
	deliver(stranger, answer(kUserMap, 0x1234u, 100u, 1));
	CHECK_FALSE(has());
	CHECK(host.errors().empty());
	deliver(fake, answer(kUserMap, 0x1234u, 100u, 7));
	CHECK(host.errors().size() == 1);
	NetByteWriter longer = answer(kUserMap, 0x1234u, 100u, 1);
	longer.u8(0);
	deliver(fake, longer);
	CHECK(host.errors().size() == 2);
	CHECK_FALSE(has());
	deliver(fake, answer(kUserMap, 0x1234u, 100u, 1));
	CHECK(has());
	CHECK(host.errors().size() == 2);
}

TEST_CASE("user map lan: the online lobby carries no answers, so its other players count as not having a user map")
{
	for (const bool user : { false, true })
	{
		CAPTURE(user);
		OnlineLobbyClient::Options o;
		o.playerTemplateCount = 16;
		o.colorCount = 10;
		OnlineLobbyClient c(o);
		c.signInGuest(u"Host");
		auto requests = c.takeRequests();
		REQUIRE(requests.size() == 1);
		c.deliver(requests[0].id, 200, "{\"v\":1,\"token\":\"t.t\",\"account\":{\"id\":\"guest:1\",\"name\":\"Host\",\"kind\":\"guest\"}}", "");
		SkirmishGameInfo setup;
		setup.mapName = user ? kUserMap : "maps/my map/my map.map";
		setup.slots[0].state = SLOT_PLAYER;
		c.createGame(u"Game", "", setup, 0);
		requests = c.takeRequests();
		REQUIRE(requests.size() == 1);
		std::string slots;
		for (int i = 0; i < 8; ++i)
		{
			slots += std::string(i ? "," : "") + "{\"state\":\"" + (i < 2 ? "player" : i == 2 ? "medium" : "closed") +
				"\",\"name\":\"p\",\"faction\":-1,\"color\":-1,\"startPos\":-1,\"team\":-1,\"ready\":false,\"you\":" + (i == 0 ? "true" : "false") + "}";
		}
		c.deliver(requests[0].id, 200,
			"{\"v\":1,\"id\":\"0123456789abcdef\",\"game\":{\"id\":\"0123456789abcdef\",\"name\":\"Game\",\"state\":\"open\",\"private\":false,\"hostSlot\":0,"
			"\"setup\":{\"map\":\"" + setup.mapName + "\",\"startingCash\":1500,\"superweaponRestriction\":0,\"legendaryHeroes\":1,\"rules\":null},\"slots\":[" + slots + "],\"seq\":1}}", "");
		REQUIRE(c.inGame());
		CHECK(c.gameInfo().slots[0].hasMap);
		CHECK(c.gameInfo().slots[1].hasMap == !user);
		CHECK(c.gameInfo().slots[2].hasMap);
	}
}

#ifdef OPENBFME_PEER_EXE
TEST_CASE("user map lan: the headless peer's direct --host, which asks nobody for the map, refuses a user map")
{
	TempFolder tmp;
	const std::string err = (tmp.path / "err").u8string();
	const std::string command = std::string("\"") + OPENBFME_PEER_EXE + "\" --rotwk none --bfme2 none --host 36530 --map \"" + kUserMap +
		"\" --slot human,FactionMen,0,0 --slot human,FactionMordor,1,1 --lobby-timeout 5 2> \"" + err + "\"";
	CHECK(processtest::runCommand(command) != 0); // tolerance: any failure code of the process
	const std::string said = readText(tmp.path / "err");
	INFO(said);
	CHECK(said.find("--host does not ask the players for a user map: host it with --lan-host") != std::string::npos);
}

TEST_CASE("user map lan retail: two processes, each with its own copy of the map, find each other in the LAN lobby and play in lockstep; with another "
		  "map.ini the host does not start")
{
	OPENBFME_REQUIRE_START(s);
	ArchiveFileSystem *fs = s->mount->fs.get();
	const std::string name = "map mp withered heath";
	TempFolder tmp;
	std::string error;
	FilenameList files;
	fs->getFileListInDirectory("", "maps\\" + name + "\\", "*", files, true);
	int copied = 0;
	for (const std::string &file : files)
	{
		std::vector<std::uint8_t> bytes;
		REQUIRE_MESSAGE(fs->readFile(file, bytes, &error), error);
		const std::string leaf = AsciiStringUtil::lowered(file.substr(file.find_last_of("\\/") + 1));
		for (const char *who : { "host", "guest" })
		{
			const stdfs::path at = tmp.path / who / name;
			stdfs::create_directories(at);
			std::ofstream out(at / stdfs::u8path(leaf), std::ios::binary);
			out.write((const char *)bytes.data(), (std::streamsize)bytes.size());
			++copied;
		}
	}
	REQUIRE(copied >= 4); // tolerance: the retail map folder may hold more files; its map and map.ini must be there twice

	const int frames = 300;
	auto play = [&](const std::string &tag, int rcs[2]) {
		const std::string base = std::string("\"") + OPENBFME_PEER_EXE + "\" --rotwk \"" + std::getenv("ROTWK_INSTALL") + "\" --bfme2 \"" + std::getenv("BFME2_INSTALL") +
			"\" --frames " + std::to_string(frames) + " --script --crc-interval 100 --lobby-timeout 60 --lan-targets 127.0.0.1 --lan-port-base 36512";
		const std::string roles[2] = { " --lan-host --name Host --map \"userdata/maps/" + name + "/" + name + ".map\" --seed 77 --cash 5000"
									   " --slot human,FactionMen,0,0 --slot human,FactionMordor,1,1",
			" --lan-join --name Guest --lan-faction FactionMordor" };
		std::vector<std::thread> threads;
		for (int i = 0; i < 2; ++i)
		{
			const std::string out = (tmp.path / (tag + std::to_string(i))).u8string();
			const std::string command = base + roles[i] + " --user-maps \"" + (tmp.path / (i == 0 ? "host" : "guest")).u8string() + "\" --report \"" + out +
				".report\" --hashes \"" + out + ".hashes\" 2> \"" + out + ".err\"";
			threads.emplace_back([command, rcs, i] { rcs[i] = processtest::runCommand(command); });
		}
		for (std::thread &t : threads)
		{
			t.join();
		}
	};
	auto text = [&](const std::string &file) { return readText(tmp.path / file); };

	int rcs[2] = { -1, -1 };
	play("same", rcs);
	INFO("host: " << text("same0.err") << "\nguest: " << text("same1.err"));
	CHECK(rcs[0] == 0);
	CHECK(rcs[1] == 0);
	const std::string host = text("same0.report"), guest = text("same1.report");
	CHECK(field(host, "frames") == std::to_string(frames));
	CHECK(field(guest, "frames") == std::to_string(frames));
	CHECK(field(host, "desyncs") == "0");
	CHECK(field(guest, "desyncs") == "0");
	CHECK(field(host, "final_hash") == field(guest, "final_hash"));
	CHECK_FALSE(text("same0.hashes").empty());
	CHECK(text("same0.hashes") == text("same1.hashes")); // every frame

	std::ofstream(tmp.path / "guest" / name / "map.ini", std::ios::app | std::ios::binary) << "\r\n; another version\r\n";
	play("other", rcs);
	CHECK(rcs[0] != 0); // tolerance: any failure code of the process
	CHECK(rcs[1] != 0); // tolerance: any failure code of the process
	const std::string refused = text("other0.err");
	INFO(refused);
	CHECK(refused.find("Guest does not have the map userdata/maps/" + name + "/" + name + ".map") != std::string::npos);
	CHECK(text("other0.hashes").empty());
}
#endif
