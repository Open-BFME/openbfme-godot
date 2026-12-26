// OpenBFME unit tests. GPL-3.0.
// EDITION-1 (docs/EDITIONS.md, Phase 1): the profile identity names the game edition ("edition rotwk" / "edition bfme2", version 4). A lobby JOIN, a
// START, a replay and a save of the other edition are refused by the editions' names; an older text states no edition and is compared in its own format,
// never taken for RotWK. No game data needed.

#include "doctest.h"

#include "Common/GameEdition.h"
#include "Common/MD5.h"
#include "Common/Recorder.h"
#include "Common/System/SaveGame/SaveGameFile.h"
#include "GameNetwork/LANAPI.h"
#include "GameNetwork/LANLobby.h"
#include "GameNetwork/ProfileIdentity.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace
{
const char *const kSim = "0123456789abcdef0123456789abcdef";
const char *const kOtherSim = "ffffffffffffffffffffffffffffffff";
const std::string kPack = "pack HD Orcs 2 " + std::string(64, 'a');

ProfileIdentity identity(std::optional<GameEdition> edition, const std::string &sim = kSim, const std::string &archive = "INI.big")
{
	MountedArchive a;
	a.install = "game";
	a.canonicalPath = archive;
	a.md5 = MD5::ofBytes(archive.data(), archive.size());
	a.size = archive.size();
	return ProfileIdentity::compute({ a }, RandomAlgorithm::ZH_CarryChain, {}, SimulationProfile::Faithful, {}, sim, { kPack }, edition);
}

ProfileIdentity rotwk() { return identity(GameEdition::RotWK201); }
// as a real mount: another edition is other archives and other game data too
ProfileIdentity bfme2() { return identity(GameEdition::BFME2_106, kOtherSim, "BFME2INI.big"); }

std::string without(std::string text, const std::string &line)
{
	const size_t at = text.find("\n" + line + "\n");
	REQUIRE(at != std::string::npos);
	return text.erase(at, line.size() + 1);
}

std::string withHeader(const std::string &text, int version)
{
	return "openbfme-profile " + std::to_string(version) + text.substr(text.find('\n'));
}

// the refusal names both editions and does not bury them under the archives and the data, which always differ between editions
void checkNamed(const std::string &why, const char *ours, const char *theirs)
{
	CAPTURE(why);
	const std::string names = std::string("the game editions differ: ours: ") + ours + " theirs: " + theirs;
	CHECK(why.find(names) != std::string::npos);
	CHECK(why.find("simdata") == std::string::npos);
	CHECK(why.find("archive") == std::string::npos);
	CHECK(why.find("same game install") == std::string::npos);
}

// the START / JOIN of LANLobby over localhost; returns the client's error
std::string joinError(const ProfileIdentity &host, const ProfileIdentity &joiner, bool &started)
{
	UDP hs, cs;
	std::string error;
	REQUIRE_MESSAGE(hs.bind(0x7F000001u, 0, &error), error);
	REQUIRE_MESSAGE(cs.bind(0x7F000001u, 0, &error), error);
	NewGameMessage m;
	m.game.slots[0].state = SLOT_PLAYER;
	m.game.slots[1].state = SLOT_PLAYER;
	LANLobbyHost h(hs, m, 0, 2, 100, host);
	LANLobbyClient c(cs, hs.localAddress(), u"J", joiner);
	bool hostDone = false, clientDone = false;
	const std::uint64_t t0 = NetMilliseconds();
	while (NetMilliseconds() - t0 < 5000 && !(hostDone && clientDone) && c.error().empty())
	{
		hostDone = hostDone || h.poll();
		clientDone = clientDone || c.poll();
		NetSleepMilliseconds(1);
	}
	started = hostDone && clientDone;
	return c.error();
}
} // namespace

TEST_CASE("edition1 identity: version 4 states the edition after the profile line, and the digest counts it")
{
	const ProfileIdentity a = rotwk(), b = identity(GameEdition::BFME2_106);
	CHECK(a.version() == 4);
	CHECK(b.version() == 4);
	CHECK(a.text.rfind("openbfme-profile 4\nprofile enhanced\nedition rotwk\nengine ", 0) == 0);
	CHECK(b.text.rfind("openbfme-profile 4\nprofile enhanced\nedition bfme2\nengine ", 0) == 0);
	CHECK(a.edition() == GameEdition::RotWK201);
	CHECK(b.edition() == GameEdition::BFME2_106);
	// the edition alone tells them apart
	CHECK(without(a.text, "edition rotwk") == without(b.text, "edition bfme2"));
	CHECK(a != b);
	CHECK(a.digest != b.digest);
	CHECK(ProfileIdentity::otherEdition(a, b));
	CHECK(ProfileIdentity::otherEdition(b, a));
	CHECK_FALSE(ProfileIdentity::otherEdition(a, a));
	CHECK(ProfileIdentity::difference(a, a).empty());
	checkNamed(ProfileIdentity::difference(a, b), "RotWK 2.01", "BFME2 1.06");
	checkNamed(ProfileIdentity::difference(bfme2(), a), "BFME2 1.06", "RotWK 2.01");
	// the packs and archives still never count; the data do, and are named as before between two installs of one edition
	CHECK(identity(GameEdition::RotWK201, kSim, "Other.big") == a);
	const std::string data = ProfileIdentity::difference(a, identity(GameEdition::RotWK201, kOtherSim, "Other.big"));
	CHECK(data.find("editions differ") == std::string::npos);
	CHECK(data.find(std::string("ours: 'simdata ") + kSim + "' theirs: 'simdata " + kOtherSim + "'") != std::string::npos);
	CHECK(data.find("mods ours: mods none; theirs: mods none") != std::string::npos);
}

TEST_CASE("edition1 formats: an older text states no edition, and a version 4 identity reads as its exact text")
{
	for (const ProfileIdentity &v4 : { rotwk(), bfme2() })
	{
		const std::string line = std::string("edition ") + gameEditionName(*v4.edition());
		const ProfileIdentity v3 = ProfileIdentity::fromText(withHeader(without(v4.text, line), 3));
		const ProfileIdentity v2 = ProfileIdentity::fromText(withHeader(without(v3.text, kPack), 2));
		const bool rotwkText = v4.edition() == GameEdition::RotWK201;
		const std::string sim = std::string("simdata ") + (rotwkText ? kSim : kOtherSim);
		const ProfileIdentity v1 = ProfileIdentity::fromText(withHeader(without(v2.text, sim), 1));
		CHECK(v3.text == identity(std::nullopt, rotwkText ? kSim : kOtherSim, rotwkText ? "INI.big" : "BFME2INI.big").text); // what the builds before wrote
		int version = 3;
		for (const ProfileIdentity &old : { v3, v2, v1 })
		{
			CAPTURE(version);
			CHECK(old.version() == version--);
			CHECK_FALSE(old.edition().has_value()); // not stated: never RotWK
			CHECK_FALSE(ProfileIdentity::otherEdition(v4, old));
			CHECK_FALSE(ProfileIdentity::otherEdition(old, v4));
			CHECK(ProfileIdentity::inFormatOf(v4, old).text == old.text);
			CHECK(ProfileIdentity::inFormatOf(old, v4).text == old.text); // never upwards
			CHECK(v4 != old); // a live peer of an older build is refused, and says what it knows
			CHECK(ProfileIdentity::difference(v4, old).find(std::string("edition ours: ") + gameEditionTitle(*v4.edition()) + " theirs: not stated") != std::string::npos);
			CHECK(ProfileIdentity::difference(old, v4).find(std::string("edition ours: not stated theirs: ") + gameEditionTitle(*v4.edition())) != std::string::npos);
		}
		// the other lines stay lined up: the header is the only other line that differs
		const std::string why = ProfileIdentity::difference(v4, v3);
		CHECK(why.find("ours: 'openbfme-profile 4' theirs: 'openbfme-profile 3'") != std::string::npos);
		CHECK(why.find("'engine ") == std::string::npos);
		CHECK(why.find("'profile ") == std::string::npos);
	}
}

TEST_CASE("edition1 formats: a version 4 text without a known edition states none and matches nothing")
{
	const ProfileIdentity a = rotwk();
	std::string other = a.text;
	other.replace(other.find("edition rotwk"), 13, "edition bfme9");
	for (const std::string &text : { without(a.text, "edition rotwk"), other })
	{
		const ProfileIdentity p = ProfileIdentity::fromText(text);
		CHECK_FALSE(p.edition().has_value());
		CHECK(p.version() == 1); // the whole text counts
		CHECK(p != a);
		CHECK_FALSE(ProfileIdentity::replayCompatible(a, p));
		SaveGameHeader save;
		save.profile = p;
		CHECK_FALSE(SaveGameCompatibility::checkMenuSave(save, a, "").loadable);
	}
	// two edition lines: no edition is picked
	std::string both = a.text;
	both.insert(both.find("edition rotwk"), "edition bfme2\n");
	CHECK_FALSE(ProfileIdentity::fromText(both).edition().has_value());
	CHECK_FALSE(gameEditionNamed("").has_value());
	CHECK_FALSE(gameEditionNamed("RotWK").has_value());
}

TEST_CASE("edition1 lobby: a JOIN and a START of the other edition are refused by name, both ways; the same edition plays")
{
	for (const auto &game : { rotwk(), bfme2() })
	{
		bool started = false;
		CHECK(joinError(game, game, started).empty());
		CHECK(started);
	}
	bool started = false;
	checkNamed(joinError(rotwk(), bfme2(), started), "RotWK 2.01", "BFME2 1.06");
	CHECK_FALSE(started);
	checkNamed(joinError(bfme2(), rotwk(), started), "BFME2 1.06", "RotWK 2.01");
	CHECK_FALSE(started);

	// the START carries the edition, and a player refuses one of the other edition from a host that did not check
	for (const bool rotwkHost : { true, false })
	{
		const ProfileIdentity host = rotwkHost ? rotwk() : bfme2(), player = rotwkHost ? bfme2() : rotwk();
		UDP hs, cs;
		std::string error;
		REQUIRE(hs.bind(0x7F000001u, 0, &error));
		REQUIRE(cs.bind(0x7F000001u, 0, &error));
		NewGameMessage m;
		m.game.slots[0].state = SLOT_PLAYER;
		m.game.slots[1].state = SLOT_PLAYER;
		m.game.slots[2].state = SLOT_PLAYER; // never filled: this host sends no START of its own
		LANLobbyHost lobby(hs, m, 0, 2, 100, player); // it accepts the player's identity ...
		LANLobbyClient client(cs, hs.localAddress(), u"J", player);
		const std::uint64_t t0 = NetMilliseconds();
		while (NetMilliseconds() - t0 < 5000 && client.slot() < 0 && client.error().empty())
		{
			client.poll();
			NetSleepMilliseconds(1);
			if (client.slot() < 0)
			{
				lobby.poll();
			}
		}
		REQUIRE(client.slot() == 1);
		LobbyStart s;
		s.profile = host; // ... and starts another edition's game
		s.game.game.slots[0].state = SLOT_PLAYER;
		s.game.game.slots[1].state = SLOT_PLAYER;
		s.networkSlot[0] = s.networkSlot[1] = true;
		const std::vector<std::uint8_t> bytes = LANLobby::encodeStart(s);
		LobbyStart back;
		REQUIRE_MESSAGE(LANLobby::decodeStart(bytes, back, &error), error);
		CHECK(back.profile.edition() == host.edition());
		CHECK(back.profile == host);
		REQUIRE(hs.sendTo(cs.localAddress(), bytes.data(), bytes.size()));
		for (int i = 0; i < 2000 && client.error().empty(); ++i)
		{
			CHECK_FALSE(client.poll());
			NetSleepMilliseconds(1);
		}
		CHECK(client.error().rfind("the host's START has another profile: ", 0) == 0);
		checkNamed(client.error(), rotwkHost ? "BFME2 1.06" : "RotWK 2.01", rotwkHost ? "RotWK 2.01" : "BFME2 1.06");
	}
}

TEST_CASE("edition1 lan: the host's join denial names its edition; a refusal within one edition does not")
{
	struct Case
	{
		ProfileIdentity host, joiner;
		std::u16string text;
	};
	const std::vector<Case> cases = {
		{ bfme2(), rotwk(), u"The host plays BFME2 1.06; this game runs RotWK 2.01." },
		{ rotwk(), bfme2(), u"The host plays RotWK 2.01; this game runs BFME2 1.06." },
		{ identity(GameEdition::RotWK201, kOtherSim), rotwk(), u"" },
		{ identity(std::nullopt), rotwk(), u"" }, // a host whose identity states no edition: none is assumed
	};
	std::uint16_t port = 47200;
	for (const Case &c : cases)
	{
		LANAPI::Options o;
		o.playerTemplateCount = 16;
		o.colorCount = 10;
		o.lobbyPortBase = port;
		o.lobbyPorts = 8;
		o.broadcast = false;
		o.extraTargets = { 0x7F000001u };
		o.resendMs = 300;
		o.actionTimeoutMs = 2000;
		port = (std::uint16_t)(port + 8);
		LANAPI host(c.host, u"Host", o), join(c.joiner, u"Joiner", o);
		std::string error;
		REQUIRE_MESSAGE(host.open(&error), error);
		REQUIRE_MESSAGE(join.open(&error), error);
		std::uint64_t clock = 1000;
		std::optional<LANAPI::Event> answer;
		auto run = [&](auto done) {
			for (int i = 0; i < 400 && !done(); ++i)
			{
				clock += 20;
				host.update(clock);
				host.takeEvents();
				join.update(clock);
				for (const LANAPI::Event &e : join.takeEvents())
				{
					if (e.kind == LANAPI::Event::GameJoin)
					{
						answer = e;
					}
				}
				NetSleepMilliseconds(1);
			}
			return done();
		};
		SkirmishGameInfo info;
		info.slots[1].state = SLOT_OPEN;
		host.requestGameCreate(info);
		REQUIRE(run([&] { return join.games().size() == 1; }));
		join.requestGameJoin(0);
		REQUIRE(run([&] { return answer.has_value(); }));
		CHECK(answer->ret == LANAPI::RET_CRC_MISMATCH);
		CHECK(answer->text == c.text);
		CHECK(join.inLobby());
		CHECK(join.errors().empty());
	}
}

TEST_CASE("edition1 lan: a joined player's address that comes back with the other edition is refused, not answered as the player in the slot")
{
	LANAPI::Options o;
	o.playerTemplateCount = 16;
	o.colorCount = 10;
	o.lobbyPortBase = 47240;
	o.lobbyPorts = 8;
	o.broadcast = false;
	o.extraTargets = { 0x7F000001u };
	o.resendMs = 300;
	o.actionTimeoutMs = 2000;
	LANAPI host(rotwk(), u"Host", o);
	std::string error;
	REQUIRE_MESSAGE(host.open(&error), error);
	SkirmishGameInfo info;
	info.slots[1].state = SLOT_OPEN;
	info.slots[2].state = SLOT_OPEN;
	host.requestGameCreate(info);
	std::uint64_t clock = 1000;
	// the program ends without a word (no leave) and starts again on the same port: the same edition gets its slot back, the other one is refused
	auto joinAs = [&](const ProfileIdentity &profile) {
		LANAPI join(profile, u"Joiner", o);
		REQUIRE_MESSAGE(join.open(&error), error);
		std::optional<LANAPI::Event> answer;
		bool asked = false;
		for (int i = 0; i < 400 && !answer; ++i)
		{
			clock += 5; // the slot stays taken all the while
			host.update(clock);
			host.takeEvents();
			join.update(clock);
			for (const LANAPI::Event &e : join.takeEvents())
			{
				if (e.kind == LANAPI::Event::GameJoin)
				{
					answer = e;
				}
			}
			if (!asked && !join.games().empty())
			{
				asked = true;
				join.requestGameJoin(0);
			}
			NetSleepMilliseconds(1);
		}
		REQUIRE(answer.has_value());
		REQUIRE(host.currentGame());
		CHECK(host.currentGame()->info.slots[1].isHuman()); // still taken by the first join
		return *answer;
	};
	CHECK(joinAs(rotwk()).ret == LANAPI::RET_OK);
	CHECK(joinAs(rotwk()).ret == LANAPI::RET_OK);
	const LANAPI::Event refused = joinAs(bfme2());
	CHECK(refused.ret == LANAPI::RET_CRC_MISMATCH);
	CHECK(refused.text == u"The host plays RotWK 2.01; this game runs BFME2 1.06.");
}

TEST_CASE("edition1 replay: a recording of the other edition is refused by name; an older build's recording is compared in its format")
{
	ReplayFile rf;
	rf.header.buildVersion = "v0.4.12";
	rf.header.buildDate = "2026-12-24";
	rf.header.profile = rotwk();
	CHECK(rf.profileMismatch(rotwk()).empty());
	CHECK(rf.loadRefusal(rotwk()).empty());
	checkNamed(rf.profileMismatch(bfme2()), "BFME2 1.06", "RotWK 2.01");
	CHECK(rf.loadRefusal(bfme2()) == "This replay is of RotWK 2.01; the running game is BFME2 1.06.");
	rf.header.profile = bfme2();
	checkNamed(rf.profileMismatch(rotwk()), "RotWK 2.01", "BFME2 1.06");
	CHECK(rf.loadRefusal(rotwk()) == "This replay is of BFME2 1.06; the running game is RotWK 2.01.");
	// the edition alone refuses, even with the same data
	CHECK_FALSE(ProfileIdentity::replayCompatible(rotwk(), identity(GameEdition::BFME2_106)));
	// a version 3 recording: the same data play, the other edition's data do not
	rf.header.profile = identity(std::nullopt);
	CHECK(rf.profileMismatch(rotwk()).empty());
	CHECK(rf.loadRefusal(rotwk()).empty());
	CHECK(rf.profileMismatch(bfme2()).find("edition ours: BFME2 1.06 theirs: not stated") != std::string::npos);
	CHECK(rf.loadRefusal(bfme2()) == RecordingBuild::openWith("v0.4.12", "2026-12-24"));
}

TEST_CASE("edition1 saves: a save of the other edition is refused by name before its build or data; a version 3 text is compared by its data")
{
	const std::string engine = ProfileIdentity::buildId();
	SaveGameHeader save;
	save.engineId = engine;
	save.executionProfile = "enhanced";
	const std::string ofRotwk = "This save is of RotWK 2.01; the running game is BFME2 1.06.", ofBfme2 = "This save is of BFME2 1.06; the running game is RotWK 2.01.";
	for (const bool multiplayer : { false, true })
	{
		save.profile = rotwk();
		CHECK(SaveGameCompatibility::check(save, rotwk(), engine, "", multiplayer).loadable);
		CHECK_FALSE(SaveGameCompatibility::check(save, bfme2(), engine, "", multiplayer).loadable);
		CHECK(SaveGameCompatibility::check(save, bfme2(), engine, "", multiplayer).refusal == ofRotwk);
		CHECK(SaveGameCompatibility::check(save, bfme2(), "another engine", "", multiplayer).refusal == ofRotwk);
		save.profile = bfme2();
		CHECK(SaveGameCompatibility::check(save, bfme2(), engine, "", multiplayer).loadable);
		CHECK(SaveGameCompatibility::check(save, rotwk(), engine, "", multiplayer).refusal == ofBfme2);
	}
	CHECK(SaveGameCompatibility::checkMenuSave(save, bfme2(), "").loadable);
	CHECK_FALSE(SaveGameCompatibility::checkMenuSave(save, rotwk(), "").loadable);
	CHECK(SaveGameCompatibility::checkMenuSave(save, rotwk(), "").refusal == ofBfme2);
	// a version 3 save
	save.profile = identity(std::nullopt);
	CHECK(SaveGameCompatibility::checkMenuSave(save, rotwk(), "").loadable);
	CHECK(SaveGameCompatibility::check(save, rotwk(), engine, "", false).loadable);
	CHECK_FALSE(SaveGameCompatibility::checkMenuSave(save, bfme2(), "").loadable);
	CHECK_FALSE(SaveGameCompatibility::check(save, bfme2(), engine, "", false).loadable);
}
