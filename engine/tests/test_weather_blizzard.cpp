// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "RetailTestMount.h"
#include "Common/RandomValue.h"
#include "Common/Audio/WeatherAudio.h"
#include "GameClient/WeatherClient.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DDrawServices.h"
#include "GameEngineDevice/Win32Device/Common/Win32BIGFileSystem.h"

TEST_CASE("A different caster can change the weather sound without changing RAINY")
{
	auto *mount = retailtest::pureMount();
	if (!mount || !mount->fs)
	{
		retailtest::printSkip("blizzard weather sound");
		return;
	}
	std::vector<std::string> starts;
	std::vector<std::uint32_t> stops;
	WeatherClient client;
	WeatherClient::Audio audio;
	audio.start = [&](const std::string &name) {
		starts.push_back(name);
		return 42u;
	};
	audio.stop = [&](std::uint32_t h) { stops.push_back(h); };
	client.setAudio(audio);
	std::string error;
	REQUIRE_MESSAGE(client.load(*mount->fs, "map mp withered heath", [](const std::string &name) { return name == "RainStereoLoop"; },
		200, 200, 30, 1400.0f, 1400.0f, &error), error);
	W3DClientRandom rnd(RandomAlgorithm::RotWK_GameDat_LCG);
	const std::string wind = "Amb_WindCold1";
	client.advance(0.1, WEATHER_TYPE_RAINY, rnd);
	client.advance(0.1, WEATHER_TYPE_RAINY, rnd, &wind);
	client.advance(0.1, WEATHER_TYPE_RAINY, rnd, &wind);
	client.advance(0.1, WEATHER_TYPE_RAINY, rnd);
	client.advance(0.1, WEATHER_TYPE_NONE, rnd);
	const std::vector<std::string> expected = { "RainStereoLoop", wind, "RainStereoLoop" };
	const std::vector<std::uint32_t> removed = { 1u, 42u, 42u, 42u };
	CHECK(starts == expected);
	CHECK(stops == removed);
	CHECK(client.soundHandle() == 1u);
}

TEST_CASE("Weather cast overrides apply only to the configured side, cue and active owner")
{
	int first = 0, second = 0;
	WeatherAudio::bind(&first, "Angmar", "ThunderStrikesStereo");
	CHECK(WeatherAudio::replacesThunder("angmar", "ThunderStrikesStereo"));
	CHECK_FALSE(WeatherAudio::replacesThunder("Isengard", "ThunderStrikesStereo"));
	CHECK_FALSE(WeatherAudio::replacesThunder("Angmar", "DifferentCue"));
	WeatherAudio::bind(&second, "ModSide", "ModSound");
	WeatherAudio::release(&first);
	CHECK(WeatherAudio::replacesThunder("ModSide", "ModSound"));
	CHECK_FALSE(WeatherAudio::replacesThunder("Angmar", "ThunderStrikesStereo"));
	WeatherAudio::release(&second);
	CHECK_FALSE(WeatherAudio::replacesThunder("ModSide", "ModSound"));
}
