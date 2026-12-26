// OpenBFME unit tests. GPL-3.0.
// The client's part of a save (GameClient/ClientSaveState.h, SaveGameFile's CLNT part): the buffs of the BuffNugget come back as they were. The retail case SKIPs
// without ROTWK_INSTALL / BFME2_INSTALL; the way through GameWorld's save and load is godot/tests/buff_save_test.gd.

#include "HudTestUtil.h"

#include "Common/Recorder.h"
#include "Common/System/SaveGame/SaveGameFile.h"
#include "GameClient/BuffDraw.h"
#include "GameClient/ClientSaveState.h"
#include "GameClient/CommandLogLoad.h"
#include "GameClient/FXPlayback.h"
#include "GameClient/LiveFX.h"
#include "GameLogic/Object/Object.h"
#include "GameNetwork/NetPacket.h"

#include <cstring>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

namespace
{
ClientSaveState stateOf(const ClientBuffs &b)
{
	ClientSaveState s;
	for (const auto &kv : b.buffs())
	{
		s.buffs.push_back(ClientBuffs::saved(kv.second));
	}
	return s;
}

ClientSaveState reread(const ClientSaveState &s)
{
	ClientSaveState out;
	std::string error;
	REQUIRE_MESSAGE(ClientSaveState::parse(s.encode(), out, &error), error);
	return out;
}

// every field, a float by its bits
std::string text(const ClientSaveState &s)
{
	std::string out;
	for (const ClientSaveState::Buff &b : s.buffs)
	{
		std::uint32_t bits = 0;
		std::memcpy(&bits, &b.opacity, 4);
		out += std::to_string(b.object) + " " + std::to_string(b.type) + " " + b.thing + " " + (b.active ? "on " : "off ") + std::to_string(b.expireFrame) + " "
			+ std::to_string(b.state) + " " + std::to_string(bits) + "\n";
	}
	return out;
}

// the models of the test's templates: "<thing>" is drawn by "EX<thing>", three meshes for Cripple
void restoreAll(ClientBuffs &b, const ClientSaveState &s)
{
	b.clear();
	for (const ClientSaveState::Buff &buff : s.buffs)
	{
		REQUIRE(b.restore(buff, "EX" + buff.thing, buff.thing == "Cripple" ? 3u : 1u, false));
	}
	b.restoredAll();
}

std::string refusal(const ClientSaveState &s)
{
	ClientSaveState out;
	out.buffs.resize(1); // untouched by a refusal
	std::string error;
	CHECK_FALSE(ClientSaveState::parse(s.encode(), out, &error));
	CHECK(out.buffs.size() == 1u);
	return error;
}

std::string refusalOf(const std::vector<std::uint8_t> &bytes)
{
	ClientSaveState out;
	std::string error;
	CHECK_FALSE(ClientSaveState::parse(bytes, out, &error));
	return error;
}

ClientSaveState one(ObjectID object = 7, int type = 2)
{
	ClientSaveState s;
	ClientSaveState::Buff b;
	b.object = object;
	b.type = type;
	b.thing = "Heal";
	b.active = true;
	b.expireFrame = 172;
	b.state = ClientBuffs::ON;
	b.opacity = 1.0f;
	s.buffs.push_back(b);
	return s;
}

// a save whose log reads back (one frame) and whose snapshot is only bytes: enough for CommandLogLoad::prepare
SaveGameFile gameSave()
{
	ReplayHeader h;
	h.profile = ProfileIdentity::fromText(std::string("openbfme-profile 1\nprofile enhanced\nengine ") + ProfileIdentity::buildId()
		+ "\nrng ZH_CarryChain\nmods none\narchive 0 rotwk:INI.big 0123456789abcdef0123456789abcdef 100\n");
	h.game.game.mapName = "maps/synthetic/synthetic.map";
	h.game.game.seed = 1;
	h.game.game.slots[0].state = SLOT_PLAYER;
	h.game.game.slots[0].name = u"Human";
	ReplayWriter writer;
	writer.setKeepCopy(true);
	std::string error;
	REQUIRE_MESSAGE(writer.open("", h, &error), error);
	writer.recordHash(1, 0x12345678u);
	SaveGameFile f;
	REQUIRE_MESSAGE(writer.logUpTo(1, 0x12345678u, f.log, &error), error);
	f.header.buildVersion = "test";
	f.header.engineId = ProfileIdentity::buildId();
	f.header.profile = h.profile;
	f.header.executionProfile = "enhanced";
	f.header.gameKind = 2;
	f.header.frame = 1;
	f.header.stateHash = 0x12345678u;
	f.snapshot = { 1, 2, 3 };
	return f;
}

std::string parseError(const std::vector<std::uint8_t> &bytes, bool headerOnly = false)
{
	SaveGameFile out;
	std::string error;
	return SaveGameFile::parse(bytes, out, &error, headerOnly) ? "(parsed)" : error;
}
} // namespace

TEST_CASE("client save state: every buff comes back as it was, and from there goes on as the game that was not saved, a fade in the middle too")
{
	ClientBuffs played;
	REQUIRE(played.turnOn(7, 2, "LeaderShip", "EXLeaderShip", 40, 100)); // hidden by the Debuff
	REQUIRE(played.turnOn(7, 7, "Debuff", "EXDebuff", 3, 100));
	REQUIRE(played.turnOn(8, 2, "Heal", "EXHeal", 5, 100));
	REQUIRE(played.turnOn(9, 4, "Cripple", "EXCripple", 1, 100, 3));
	REQUIRE(played.turnOn(9, 5, "Heal", "EXHeal", 60, 100));
	for (int i = 0; i < 20; ++i)
	{
		played.update(100);
	}
	played.turnOff(8, 2, false);
	played.update(101);
	played.update(102); // the Cripple is past its expiry: fading, three steps a frame
	REQUIRE(played.turnOn(10, 1, "Heal", "EXHeal", 4, 102));
	played.update(102); // a fade in
	REQUIRE(played.buffs().at({ 7, 2 }).suppressed);
	REQUIRE(played.buffs().at({ 9, 4 }).state == ClientBuffs::FADE_OUT);

	const ClientSaveState saved = reread(stateOf(played));
	CHECK(saved.buffs.size() == 6u);
	ClientBuffs loaded;
	REQUIRE(loaded.turnOn(99, 1, "Start", "EXStart", 1000, 0)); // what the started game showed goes
	restoreAll(loaded, saved);
	CHECK(text(stateOf(loaded)) == text(saved));
	CHECK(text(saved) == text(stateOf(played)));
	// the suppression is not saved: it stands before the first drawn frame
	CHECK(loaded.buffs().at({ 7, 2 }).suppressed);
	CHECK(loaded.buffs().at({ 7, 2 }).shownOpacity() == 0.0f);
	CHECK_FALSE(loaded.buffs().at({ 7, 7 }).suppressed);
	CHECK(loaded.buffs().at({ 9, 4 }).meshCount == 3u);
	for (unsigned frame = 103; frame <= 170; ++frame)
	{
		CAPTURE(frame);
		for (int drawn = 0; drawn < 6; ++drawn)
		{
			played.update(frame);
			loaded.update(frame);
			REQUIRE(text(stateOf(loaded)) == text(stateOf(played)));
		}
	}
	CHECK(loaded.count() == 0u); // the longest ran to frame 160
	// the model's 1000 count again after a load
	ClientBuffs full;
	for (ObjectID id = 1; id <= 1000; ++id)
	{
		REQUIRE(full.restore(one(id).buffs[0], "EXHeal", 1, false));
	}
	CHECK_FALSE(full.restore(one(1001).buffs[0], "exheal", 1, false));
	CHECK_FALSE(full.restore(one(1000).buffs[0], "EXOther", 1, false)); // that type of that object is there
	full.clear();
	CHECK(full.restore(one(1001).buffs[0], "EXHeal", 1, false));
}

TEST_CASE("client save state: a value out of its range, a pair twice or out of order, another version, too few or too many bytes are refused by name")
{
	CHECK(ClientSaveState().encode().empty());
	ClientSaveState none = one();
	std::string error;
	REQUIRE(ClientSaveState::parse({}, none, &error));
	CHECK(none.empty());

	ClientSaveState s = one(INVALID_ID);
	CHECK(refusal(s) == "buff 0 names no object or no template");
	s = one();
	s.buffs[0].thing.clear();
	CHECK(refusal(s) == "buff 0 names no object or no template");
	CHECK(refusal(one(7, 0)) == "buff 0 has the type 0 (1 to 8)");
	CHECK(refusal(one(7, 9)) == "buff 0 has the type 9 (1 to 8)");
	s = one();
	s.buffs.push_back(s.buffs[0]);
	CHECK(refusal(s) == "buff 1 is not after the one before it (object 7, type 2)");
	s.buffs[1].type = 1;
	CHECK(refusal(s) == "buff 1 is not after the one before it (object 7, type 1)");
	s.buffs[1].type = 3;
	CHECK(reread(s).buffs.size() == 2u);
	s = one();
	s.buffs[0].state = 4;
	CHECK(refusal(s) == "buff 0 has the fade state 4 (0 to 3)");
	s.buffs[0].state = ClientBuffs::FADE_OUT;
	CHECK(refusal(s) == "buff 0 is active and fades out");
	s.buffs[0].active = false;
	CHECK(reread(s).buffs.size() == 1u);
	s.buffs[0].state = ClientBuffs::ON;
	CHECK(refusal(s) == "buff 0 is off and does not fade out");
	for (const float bad : { -0.1f, 1.1f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity() })
	{
		s = one();
		s.buffs[0].opacity = bad;
		CHECK(refusal(s) == "buff 0 has an opacity outside 0 to 1");
	}

	const std::vector<std::uint8_t> good = one().encode();
	for (size_t n = 1; n < good.size(); ++n)
	{
		CAPTURE(n);
		CHECK(refusalOf(std::vector<std::uint8_t>(good.begin(), good.begin() + (std::ptrdiff_t)n)) == "it ends early");
	}
	std::vector<std::uint8_t> b = good;
	b.push_back(0);
	CHECK(refusalOf(b) == "1 bytes after its end");
	b = good;
	b[0] = 3;
	CHECK(refusalOf(b) == "its version 3 is not one this build reads (1 to 2)");
	b = good;
	b[7] = 0xFF; // a count no part can hold: read to the end, nothing allocated for it
	CHECK(refusalOf(b) == "it ends early");
	b = good;
	b[4 + 4 + 4 + 1 + 4 + 4] = 2; // the active flag, after version, count, object, type and the template's length and four letters
	CHECK(refusalOf(b) == "a flag is neither 0 nor 1");
}

TEST_CASE("client save state: the container's CLNT part is written only when there is one; versions 1 and 2 load without; a damaged one refuses the save first")
{
	SaveGameFile f = gameSave();
	const std::vector<std::uint8_t> without = f.encode();
	CHECK(without[8] == 2); // the container older builds and launchers read
	f.client = one().encode();
	const std::vector<std::uint8_t> with = f.encode();
	CHECK(with[8] == 3);
	// the four parts are the same bytes, the fifth follows
	CHECK(with.size() == without.size() + 40 + f.client.size());
	CHECK(std::vector<std::uint8_t>(with.begin() + 12, with.begin() + (std::ptrdiff_t)without.size()) == std::vector<std::uint8_t>(without.begin() + 12, without.end()));
	CHECK(std::string((const char *)with.data() + without.size(), 4) == "CLNT");

	SaveGameFile back;
	std::string error;
	REQUIRE_MESSAGE(SaveGameFile::parse(with, back, &error), error);
	CHECK(back.client == f.client);
	REQUIRE_MESSAGE(SaveGameFile::parse(without, back, &error), error);
	CHECK(back.client.empty());
	std::vector<std::uint8_t> v1(without.begin(), without.end() - 40); // version 1: no War of the Ring part (empty here)
	v1[8] = 1;
	REQUIRE_MESSAGE(SaveGameFile::parse(v1, back, &error), error);
	CHECK(back.client.empty());

	std::vector<std::uint8_t> bad = with;
	bad.back() ^= 1;
	CHECK(parseError(bad) == "the save is damaged (the client part's SHA-256 does not match its content)");
	CHECK(parseError(bad, true) == "(parsed)"); // the listing reads the header only
	bad = with;
	bad[without.size() + 7] = 0x7F; // the part's length
	CHECK(parseError(bad).rfind("the save's client part declares ", 0) == 0);
	CHECK(parseError(std::vector<std::uint8_t>(with.begin(), with.end() - 1)).rfind("the save is truncated (the client part has ", 0) == 0);
	SaveGameFile logOnly = f;
	logOnly.snapshot.clear();
	CHECK(parseError(logOnly.encode()) == "the save carries the client's state of a game without its snapshot");

	// a client part the reader would refuse is not written, and the save that is there stays
	const std::string path = (std::filesystem::temp_directory_path() / "openbfme_client_part.obfmesave").string();
	REQUIRE_MESSAGE(f.write(path, &error), error);
	SaveGameFile tooLarge = f;
	tooLarge.client.assign((size_t)SaveGameFile::kMaxClientBytes + 1, 0);
	CHECK_FALSE(tooLarge.write(path, &error));
	CHECK(error == "cannot write the save " + path + ": its client part has 16777217 bytes (at most 16777216)");
	REQUIRE_MESSAGE(SaveGameFile::load(path, back, &error), error);
	CHECK(back.client == f.client);
	std::filesystem::remove(path);

	// CommandLogLoad::prepare, before the running game is left
	CommandLogLoad load;
	REQUIRE_MESSAGE(load.prepare(f, &error), error);
	CHECK(load.mode() == CommandLogLoad::Mode::Snapshot);
	CHECK(text(load.clientState()) == text(one()));
	SaveGameFile damaged = f;
	damaged.client[damaged.client.size() - 5] = 0x7F; // the last buff's opacity (sign and exponent), before the number of particle systems
	CHECK_FALSE(load.prepare(damaged, &error));
	CHECK(error == "the save's client part is damaged: buff 0 has an opacity outside 0 to 1");
	CHECK(load.clientState().empty());
	// a save caught up from its log shows what its own frames made, not the saved client
	load.setVerifyLog(true);
	REQUIRE_MESSAGE(load.prepare(f, &error), error);
	CHECK(load.mode() == CommandLogLoad::Mode::CatchUp);
	CHECK(load.clientState().empty());
}

TEST_CASE("client save state retail: LiveFX keeps the buffs of the objects that are there and gives them back with the template's model; one whose object or "
		  "template is not there is left out by name")
{
	if (!hudtest::haveWorld("client save state"))
	{
		return;
	}
	hudtest::SharedWorld &s = hudtest::shared();
	hudtest::Rig rig(s, "map mp fall back 4p", "FactionMen");
	FXPlayback playback(*s.mount->fs, RandomAlgorithm::RotWK_GameDat_LCG);
	REQUIRE(playback.loadRetailData().empty());
	LiveFX fx(*rig.game, playback);
	const auto context = s.world->enterContext();
	std::string error;
	std::vector<ObjectID> ids;
	for (int i = 0; i < 2; ++i)
	{
		Object *o = rig.game->createObject("GondorFighter", rig.index(), Coord3D{ 600.0f + 30.0f * (float)i, 600.0f, 0.0f }, 0.0f, &error);
		REQUIRE_MESSAGE(o, error);
		ids.push_back(o->getID());
	}
	FXDummyObject unit;
	unit.id = ids[0];
	REQUIRE(fx.turnOnBuff(unit, 2, "LeadershipBuffInfantryLvl1", 50));
	REQUIRE(fx.turnOnBuff(unit, 4, "CripplingStrikeBuff", 50));
	unit.id = ids[1];
	REQUIRE(fx.turnOnBuff(unit, 1, "HealingBuff", 50));
	unit.id = 900000; // an object that is gone
	REQUIRE(fx.turnOnBuff(unit, 1, "HealingBuff", 50));
	fx.buffs().update(rig.logic().getFrame());
	REQUIRE(fx.buffs().count() == 4u);
	ClientSaveState saved = fx.saveClientState();
	CHECK(saved.buffs.size() == 3u);

	fx.buffs().clear();
	CHECK(fx.loadClientState(reread(saved)).empty());
	CHECK(text(fx.saveClientState()) == text(saved));
	const ClientBuffs::Buff &leader = fx.buffs().buffs().at({ ids[0], 2 });
	CHECK(leader.model == "EXLeaderbuff");
	CHECK(leader.preDraw);
	CHECK(fx.buffs().buffs().at({ ids[0], 4 }).meshCount == 3u);

	ClientSaveState odd = saved;
	odd.buffs[1].thing = "NoSuchBuff";
	odd.buffs.push_back(one(900000, 1).buffs[0]);
	odd.buffs.back().thing = "HealingBuff";
	odd.buffs.push_back(one(900001, 1).buffs[0]);
	odd.buffs.back().thing = "GondorFighter";
	const std::vector<std::string> leftOut = fx.loadClientState(odd);
	REQUIRE(leftOut.size() == 3u);
	CHECK(leftOut[0] == "the saved buff NoSuchBuff of object " + std::to_string((unsigned)ids[0]) + ": no such template");
	CHECK(leftOut[1] == "the saved buff HealingBuff of object 900000: no such object");
	CHECK(leftOut[2] == "the saved buff GondorFighter of object 900001: no such object");
	CHECK(fx.buffs().count() == 2u);
	odd = saved;
	odd.buffs[0].thing = "GondorFighter";
	CHECK(fx.loadClientState(odd) == std::vector<std::string>{ "the saved buff GondorFighter of object " + std::to_string((unsigned)ids[0]) + ": its template has no usable model" });
	CHECK(fx.buffErrors().size() == 1u);

	// what the loaded game's drawables queued before the first frame does not replace a saved buff: a heal of the unit whose HealingBuff fades out
	odd.buffs.assign(1, saved.buffs.back());
	REQUIRE(odd.buffs[0].thing == "HealingBuff");
	odd.buffs[0].active = false;
	odd.buffs[0].state = ClientBuffs::FADE_OUT;
	odd.buffs[0].opacity = 0.5f;
	const Object *healed = rig.logic().findObjectByID(ids[1]);
	const std::string heal = "FX_DefaultUnitHealBuff";
	fx.discardPending();
	fx.onFXEvent(FXEventLog::objectEvent(FXEvent::OBJECT_FX, "test", rig.logic().getFrame(), heal, *healed));
	REQUIRE(fx.pendingEvents() == 1u);
	CHECK(fx.loadClientState(odd).empty());
	fx.flushPending();
	CHECK(text(fx.saveClientState()) == text(odd));
	fx.onFXEvent(FXEventLog::objectEvent(FXEvent::OBJECT_FX, "test", rig.logic().getFrame(), heal, *healed)); // one of the played game does
	fx.flushPending();
	CHECK(fx.buffs().buffs().at({ ids[1], odd.buffs[0].type }).active);

	// a save with more missing objects than anyone reads: the first are named, the rest counted
	odd.buffs.clear();
	for (ObjectID id = 900000; id < 900000 + 5000; ++id)
	{
		odd.buffs.push_back(one(id, 1).buffs[0]);
	}
	const std::vector<std::string> many = fx.loadClientState(odd);
	REQUIRE(many.size() == LiveFX::kMaxLeftOutLines + 1);
	CHECK(many[0] == "the saved buff Heal of object 900000: no such object");
	CHECK(many.back() == "and 4980 more");
}
