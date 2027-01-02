// OpenBFME. GPL-3.0.
#pragma once

#include "Common/AsciiString.h"
#include <mutex>
#include <string>

// Client presentation only. A spell can request audio on the logic worker
// before the view has received the weather snapshot for this cast.
namespace WeatherAudio
{
struct Profile
{
	std::mutex mutex;
	const void *owner = nullptr;
	std::string side;
	std::string thunder;
};
inline Profile &profile()
{
	static Profile value;
	return value;
}
inline void bind(const void *owner, const std::string &side, const std::string &thunder)
{
	auto &p = profile();
	std::lock_guard<std::mutex> guard(p.mutex);
	p.owner = owner;
	p.side = side;
	p.thunder = thunder;
}
inline void release(const void *owner)
{
	auto &p = profile();
	std::lock_guard<std::mutex> guard(p.mutex);
	if (p.owner == owner) p.owner = nullptr;
}
inline bool replacesThunder(const std::string &side, const std::string &sound)
{
	auto &p = profile();
	std::lock_guard<std::mutex> guard(p.mutex);
	return p.owner && !side.empty() && AsciiStringUtil::compareNoCase(side, p.side) == 0 &&
		AsciiStringUtil::compareNoCase(sound, p.thunder) == 0;
}
}
