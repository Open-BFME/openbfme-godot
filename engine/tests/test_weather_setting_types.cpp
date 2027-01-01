// OpenBFME unit tests: the two structs the Weather block is read into. GPL-3.0.
//
// WeatherSettingStore keeps a WeatherSetting (GameClient/WeatherSetting.h); MapWeatherScan reads into a MapWeatherSetting (GameClient/WeatherSettings.h),
// which has two bookkeeping members more. Both were named WeatherSetting once: the linker then kept one constructor for both, and the store's objects were
// written past their end. This file includes both headers, which does not compile while two structs share a name.

#include "doctest.h"

#include "GameClient/WeatherSetting.h"
#include "GameClient/WeatherSettings.h"

#include <cstring>
#include <new>
#include <type_traits>

namespace
{
// how many of the bytes behind a T its constructor changed
template <typename T>
int writtenBehind()
{
	constexpr size_t kBehind = 64;
	alignas(T) unsigned char room[sizeof(T) + kBehind];
	std::memset(room, 0xA5, sizeof(room));
	T *t = new (room) T();
	int written = 0;
	for (size_t i = 0; i < kBehind; ++i)
	{
		written += room[sizeof(T) + i] == 0xA5 ? 0 : 1;
	}
	t->~T();
	return written;
}
} // namespace

TEST_CASE("weather setting types: the store's struct and the map scan's are two types, and neither constructor writes behind its object")
{
	CHECK_FALSE(std::is_same_v<WeatherSetting, MapWeatherSetting>);
	CHECK(writtenBehind<WeatherSetting>() == 0);
	CHECK(writtenBehind<MapWeatherSetting>() == 0);
}
