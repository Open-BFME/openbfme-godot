// OpenBFME unit tests. GPL-3.0.
// GitHub issue #21 (stop S-4701): the discs' Data1.big is a known copy next to the All In One one, in both games. Names, sizes and md5s only, as
// tools/release/big_entries.py printed them from the archives of a disc install (RotWK 402,708 bytes md5 b1fac2712d72f9101e4154e3463ba477, BFME2
// 404,213 bytes md5 5b847f11687a86e00cc28f0cfc055ed1): no retail bytes, no install needed. How an archive is held against the pinned versions is
// tested with synthetic archives in test_contrib1_layouts.cpp.

#include "doctest.h"

#include "Common/RetailArchivePolicy.h"
#include "GameNetwork/ProfileIdentity.h"

#include <algorithm>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace
{

struct Entry
{
	const char *name;
	std::uint64_t size;
	const char *md5;
};

// the three fonts are the same files on both games' discs, and the same (other) files in both All In One copies
const std::vector<Entry> kDiscFonts = {
	{ "albertusmt.otf", 24712, "a42ae18afaa77bb7a4204b7a441f3f6e" },
	{ "omnialtstd.ttf", 109444, "715ab4cd401e97276380b58aaf8e50a6" },
	{ "sachwt__.ttf", 68212, "1184f066b48517cd7d8afebc87de3716" },
};
const std::vector<Entry> kAioFonts = {
	{ "albertusmt.otf", 33860, "e750107d36bdfdf47ed4a9e0da9c9d05" },
	{ "omnialtstd.ttf", 109476, "9f3d88d62a2cdc29c2cc8b416911d7c9" },
	{ "sachwt__.ttf", 69296, "e66014f4647fd234f4dbe5994c879e1a" },
};
// the discs' other entries
const std::vector<Entry> kRotwkRest = {
	{ "data\\scripts\\scriptevents.xml", 28970, "2ff14da66778eb7ee2874dfe70607d3f" },
	{ "data\\scripts\\scripts.ini", 133616, "f713220033c793ec5fae46db467a5b75" },
	{ "data\\scripts\\scripts.lua", 29240, "38849a61980303adb37db8519c7204f1" },
	{ "data\\systemheroes\\myhero_47c6206b5c124324a54a2da3.cah", 1005, "770ee9eebbe00d952a68aa7414c66558" },
	{ "data\\systemheroes\\myhero_53f8791579b841c595864db3.cah", 957, "2b1a65280786d15f732b66db030fd8ac" },
	{ "data\\systemheroes\\myhero_54e1572918804a4cb8ed643.cah", 958, "3f11c3888830075bb6f90ef8d3ab3c8b" },
	{ "data\\systemheroes\\myhero_7fa6f036a68f4381b2929ff7.cah", 955, "81922397b02e8416c7853b8ec4a3065a" },
	{ "data\\systemheroes\\myhero_86f62c3a695e43ecac101f38.cah", 986, "138b80a18de42cb26c410cb131382abf" },
	{ "data\\systemheroes\\myhero_cd5992a9cc24a29bc03282.cah", 982, "d42d4da43d87bc27f3fa08679d7364aa" },
	{ "data\\systemheroes\\myhero_d24a5d30798e43d4986d3ec.cah", 1050, "50fb004a26fe3fc7d4267de99d2db31b" },
	{ "data\\systemheroes\\myhero_e06bd0f22e8d478db6484e29.cah", 934, "d8b36bacc583af469906d9c680d57363" },
};
const std::vector<Entry> kBfme2Rest = {
	{ "data\\scripts\\scriptevents.xml", 28643, "c08c178908a5bc3f7bb50891e7c15602" },
	{ "data\\scripts\\scriptevents.xsd", 3026, "9ce6bdae94a8852cdbbaf8154c04959e" },
	{ "data\\scripts\\scriptevents.xsx", 1655, "8db1f038ce0f650c18a2cd966927eb3f" },
	{ "data\\scripts\\scripts.ini", 133616, "f713220033c793ec5fae46db467a5b75" },
	{ "data\\scripts\\scripts.lua", 27334, "fdaa95e8f4fd221919ffdf736bdfeb6c" },
	{ "data\\systemheroes\\myhero_47c6206b5c124324a54a2da3.cah", 1005, "770ee9eebbe00d952a68aa7414c66558" },
	{ "data\\systemheroes\\myhero_53f8791579b841c595864db3.cah", 957, "2b1a65280786d15f732b66db030fd8ac" },
	{ "data\\systemheroes\\myhero_7fa6f036a68f4381b2929ff7.cah", 955, "8f08d53ccadd143370f95a629721a765" },
	{ "data\\systemheroes\\myhero_86f62c3a695e43ecac101f38.cah", 986, "84b989f43e401b59618d057dd2d03ba8" },
	{ "data\\systemheroes\\myhero_cd5992a9cc24a29bc03282.cah", 982, "d42d4da43d87bc27f3fa08679d7364aa" },
	{ "data\\systemheroes\\myhero_d24a5d30798e43d4986d3ec.cah", 1050, "50fb004a26fe3fc7d4267de99d2db31b" },
	{ "data\\systemheroes\\myhero_e06bd0f22e8d478db6484e29.cah", 934, "d8b36bacc583af469906d9c680d57363" },
};

RetailEntryCheckedArchive data1Of(const std::string &policyId)
{
	RetailArchivePolicy policy;
	std::string error;
	REQUIRE_MESSAGE(RetailArchivePolicy::loadBuiltin(policyId, policy, &error), error);
	const RetailEntryCheckedArchive *check = policy.entryCheckOf("Data1.big");
	REQUIRE(check != nullptr);
	return *check;
}

// the entries of `copy` that no pinned version covers, each followed by a space: what CheckArchiveEntries would refuse the copy for
std::string unknownOf(const RetailEntryCheckedArchive &check, const std::vector<Entry> &copy)
{
	std::string out;
	for (const Entry &e : copy)
	{
		if (std::none_of(check.versions.begin(), check.versions.end(),
				[&e](const RetailArchiveContentEntry &v) { return v.name == e.name && v.size == e.size && v.md5 == e.md5; }))
		{
			out += std::string(e.name) + " ";
		}
	}
	return out;
}

std::vector<Entry> join(std::vector<Entry> a, const std::vector<Entry> &b)
{
	a.insert(a.end(), b.begin(), b.end());
	return a;
}

} // namespace

TEST_CASE("disc Data1.big: both games' policies know every entry of the disc copy and still know the All In One copy")
{
	struct Game
	{
		std::string policy;
		const std::vector<Entry> &rest;
	};
	for (const Game &game : { Game{ "rotwk-201", kRotwkRest }, Game{ "bfme2-106", kBfme2Rest } })
	{
		CAPTURE(game.policy);
		const RetailEntryCheckedArchive check = data1Of(game.policy);
		const std::vector<Entry> disc = join(kDiscFonts, game.rest), aio = join(kAioFonts, game.rest);
		CHECK(unknownOf(check, disc) == "");
		CHECK(unknownOf(check, aio) == "");
		// nothing else is pinned: the two copies' fonts and the entries they share, so neither copy lacks a pinned name
		CHECK(check.versions.size() == kDiscFonts.size() + kAioFonts.size() + game.rest.size());
	}
}

TEST_CASE("disc Data1.big: the copies differ in files the simulation does not read, so they do not tell two players apart")
{
	for (const std::string policy : { "rotwk-201", "bfme2-106" })
	{
		CAPTURE(policy);
		std::set<std::string> names;
		std::string severalVersions; // the names with a second pinned version, in the policy's order
		for (const RetailArchiveContentEntry &v : data1Of(policy).versions)
		{
			if (!names.insert(v.name).second)
			{
				severalVersions += v.name + " ";
				CAPTURE(v.name);
				CHECK_FALSE(SimulationData::covers(v.name));
			}
		}
		CHECK(severalVersions == "albertusmt.otf omnialtstd.ttf sachwt__.ttf ");
	}

	// the same game data with either copy mounted: one identity (LAN, online, replays), and the archive list still names the copy
	MountedArchive disc, aio;
	disc.install = aio.install = "rotwk";
	disc.canonicalPath = aio.canonicalPath = "Data1.big";
	disc.size = 402708;
	disc.md5 = "b1fac2712d72f9101e4154e3463ba477";
	aio.size = 625668;
	aio.md5 = "ee5c0791c75a55a5123d0c21b5fd680f";
	const std::string simData = "0123456789abcdef0123456789abcdef";
	const auto identity = [&simData](const MountedArchive &a) {
		return ProfileIdentity::compute({ a }, RandomAlgorithm::ZH_CarryChain, {}, SimulationProfile::Faithful, {}, simData);
	};
	CHECK(identity(disc) == identity(aio));
	CHECK(ProfileIdentity::difference(identity(disc), identity(aio)) == "");
	CHECK(identity(disc).archiveLines() == std::vector<std::string>{ "rotwk:Data1.big b1fac2712d72f9101e4154e3463ba477 402708" });
}
