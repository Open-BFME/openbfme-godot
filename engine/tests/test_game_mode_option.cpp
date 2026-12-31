// OpenBFME. GPL-3.0.
//
// The one game mode setting (Options > Mode, OpenBFMEMode = original / enhanced) and how the two keys it replaced are read from an older build's
// Options.ini: OpenBFMEUberPerformance keeps the player's choice, OpenBFMELook is dropped and never puts a player in Enhanced mode.

#include "doctest.h"

#include "GameClient/GUI/ProfileSwitch.h"
#include "GameClient/OptionPreferences.h"

namespace
{
std::string migrated(const std::string &text, size_t taken)
{
	OptionPreferences p;
	p.parse(text);
	CHECK(p.migrateLegacyKeys().size() == taken);
	CHECK(p.migrateLegacyKeys().empty()); // once
	return p.text();
}
} // namespace

TEST_CASE("game mode: an older build's Uber performance mode becomes the mode; Look alone never changes it")
{
	CHECK(migrated("OpenBFMEUberPerformance = yes\n", 1) == "OpenBFMEMode = enhanced\n");
	CHECK(migrated("OpenBFMEUberPerformance = no\n", 1) == "OpenBFMEMode = original\n");
	CHECK(migrated("OpenBFMELook = enhanced\nScrollFactor = 50\n", 1) == "ScrollFactor = 50\n");
	CHECK(migrated("OpenBFMELook = enhanced\nOpenBFMEUberPerformance = no\n", 2) == "OpenBFMEMode = original\n");
	CHECK(migrated("OpenBFMELook = original\nOpenBFMEUberPerformance = yes\n", 2) == "OpenBFMEMode = enhanced\n");
	CHECK(migrated("OpenBFMEMode = original\nOpenBFMEUberPerformance = yes\n", 1) == "OpenBFMEMode = original\n"); // the new key wins
	CHECK(migrated("ScrollFactor = 50\n", 0) == "ScrollFactor = 50\n");
}

TEST_CASE("game mode: absent, original and an unknown value are Original; enhanced is Enhanced")
{
	OptionPreferences p;
	CHECK(p.simulationProfile() == SimulationProfile::Faithful);
	for (const char *v : { "original", "yes", "uber" })
	{
		p.set(OptionPreferences::kMode, v);
		CHECK(p.simulationProfile() == SimulationProfile::Faithful);
	}
	p.set(OptionPreferences::kMode, OptionPreferences::kModeEnhanced);
	CHECK(p.simulationProfile() == SimulationProfile::Uber);
	CHECK(std::string(performanceModeName(SimulationProfile::Faithful)) == "Original");
	CHECK(std::string(performanceModeName(SimulationProfile::Uber)) == "Enhanced");
}
