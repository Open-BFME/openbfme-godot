// OpenBFME unit tests. GPL-3.0.
// openbfme_peer's exclusive modes. The installs named here do not exist: an accepted command line fails at the mount, a refused one before it, so no
// game data is needed.
#include "doctest.h"

#include "ProcessTestUtil.h"

#include <filesystem>
#include <fstream>
#include <string>

#ifdef OPENBFME_PEER_EXE
namespace
{
const char kRefused[] = "openbfme_peer: --replay, --retail-replay, --solo, --relay-log, and network game modes are mutually exclusive";
const char kMounting[] = "openbfme_peer: the retail mount failed (a headless peer needs every archive a rendering peer reads, the W3D archives included):";

// the first line the peer prints for these arguments
std::string firstLine(const std::string &args)
{
	const std::filesystem::path out = std::filesystem::temp_directory_path() / "openbfme-peer-modes.txt";
	const int rc = processtest::runCommand(std::string("\"") + OPENBFME_PEER_EXE + "\" --rotwk no-such-rotwk --bfme2 no-such-bfme2 " + args + " > \"" +
		out.string() + "\" 2>&1");
	CHECK(rc == 1);
	std::string line;
	{
		std::ifstream f(out);
		std::getline(f, line);
	}
	std::error_code ec;
	std::filesystem::remove(out, ec);
	if (!line.empty() && line.back() == '\r')
	{
		line.pop_back();
	}
	return line;
}
} // namespace

TEST_CASE("openbfme_peer: --relay-log takes the game's START with --online-start; the game modes still exclude each other")
{
	CHECK(firstLine("--relay-log g.obfmerlog --online-start g.json --record g.replay") == kMounting);
	CHECK(firstLine("--relay-log g.obfmerlog --online-start g.json --catch-up 10") == kMounting);
	CHECK(firstLine("--online-start g.json") == kMounting);

	CHECK(firstLine("--relay-log g.obfmerlog --online-start g.json --join 127.0.0.1:1") == kRefused);
	CHECK(firstLine("--relay-log g.obfmerlog --online-start g.json --solo") == kRefused);
	CHECK(firstLine("--relay-log g.obfmerlog --online-start g.json --replay g.replay") == kRefused);
	CHECK(firstLine("--online-start g.json --solo") == kRefused);
	CHECK(firstLine("--online-start g.json --replay g.replay") == kRefused);
}
#endif
