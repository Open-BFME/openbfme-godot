// OpenBFME. GPL-3.0.
#pragma once
#include <functional>
#include "GodotDevice/GodotTiming.h"

namespace godot
{
// Nested wall times on the loading thread. A material build includes its texture work.
// Resource creation times measure submission, not the GPU's asynchronous execution.
struct LoadProfile
{
	inline static thread_local LoadProfile *active = nullptr;
	LoadProfile *previous = active;
	// Scoped to the current synchronous stage, never called from client jobs.
	std::function<void(size_t, size_t)> work;
	static void completed(size_t done, size_t total)
	{
		if (active && active->work && total) active->work(done, total);
	}
	double shader = 0;
	double prototype = 0, mesh = 0, geometry = 0, material = 0, decode = 0, texture = 0;
	LoadProfile() { active = this; }
	~LoadProfile() { active = previous; }
};
struct LoadTimer
{
	double LoadProfile::*field;
	double start;
	explicit LoadTimer(double LoadProfile::*counter) : field(counter), start(LoadProfile::active ? timing::nowMs() : 0) {}
	void finish()
	{
		if (field && LoadProfile::active)
		{
			auto &total = LoadProfile::active->*field;
			total = timing::sumMs(total, timing::elapsedMs(start));
		}
		field = nullptr;
	}
	~LoadTimer() { finish(); }
};
} // namespace godot
