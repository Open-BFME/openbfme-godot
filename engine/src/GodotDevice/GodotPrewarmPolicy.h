// OpenBFME. GPL-3.0.
//
// PERF-4's prewarm wave cap, kept free of Godot so the unit tests can pin its environment contract:
// OPENBFME_PREWARM_WAVES_MAX unset or malformed keeps the default, 0 queues every remaining state, N > 0 caps at N.
#pragma once

#include <cstddef>
#include <cstdlib>
#include <set>
#include <vector>

namespace prewarm
{
// Complete the set before assigning priorities. A payload can also occur
// as a map object, and a production command can lead back to a builder.
template <typename T, typename Visit>
void expandProduction(std::set<T> &defaults, Visit children)
{
	std::vector<T> pending(defaults.begin(), defaults.end());
	while (!pending.empty())
	{
		const T current = pending.back();
		pending.pop_back();
		children(current, [&](T child) {
			if (defaults.insert(child).second) pending.push_back(child);
		});
	}
}

// The previous frame's CPU cost cannot predict a cold W3D upload.
// Spend a small allowance under the loading screen, then wait for a
// settled local pause. A busy or network frame is never a work slot.
inline bool mayWarmExtra(double elapsedMs, std::size_t count, bool network)
{
	return !network && elapsedMs < 200.0 && count < 8;
}

inline bool mayWarmPaused(bool paused, bool network, double lastCpuMs)
{
	return paused && !network && lastCpuMs <= 8.0;
}

inline std::size_t waveLimit(const char *value, std::size_t remaining, std::size_t fallback = 120)
{
	if (!value)
	{
		return fallback;
	}
	char *end = nullptr;
	const long parsed = std::strtol(value, &end, 10);
	if (end == value || *end != '\0' || parsed < 0)
	{
		return fallback;
	}
	return parsed == 0 ? remaining : (std::size_t)parsed;
}
} // namespace prewarm
