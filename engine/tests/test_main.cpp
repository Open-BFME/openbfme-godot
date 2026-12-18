// OpenBFME unit tests (doctest). GPL-3.0.
#define DOCTEST_CONFIG_IMPLEMENT
#include "doctest.h"
#include "Common/PathIO.h"

#include <cstdlib>
#include <fstream>

static int testMain(int argc, char **argv)
{
	// The tests choose their own data (RetailTestMount: RotWK on BFME2, or BFME2 alone where a test says so), but the game processes some of them start
	// would follow this switch: the two sides would mount different games, and the run would look like a BFME2 one without being it.
	if (const char *edition = std::getenv("OPENBFME_EDITION"); edition && *edition)
	{
		std::fprintf(stderr, "openbfme_tests: unset OPENBFME_EDITION (\"%s\"): the unit tests pick each edition's data themselves\n", edition);
		return 1;
	}
	doctest::Context context(argc, argv);
	context.setAsDefaultForAssertsOutOfTestCases();
	const auto &options = *doctest::getContextOptions();
	std::ofstream output;
	// Doctest's default --out handling opens a narrow path, which uses the Windows ACP.
	if (!options.quiet && options.out.size())
	{
		output.open(PathIO::native(options.out.c_str()));
		if (!output)
		{
			std::fprintf(stderr, "cannot open test output: %s\n", options.out.c_str());
			return 1;
		}
		context.setCout(&output);
	}
	return context.run();
}

int main(int argc, char **argv)
{
	return PathIO::runMain(argc, argv, testMain);
}
