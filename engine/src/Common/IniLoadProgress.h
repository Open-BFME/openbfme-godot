// OpenBFME. GPL-3.0.
#pragma once

#include <cstddef>
#include <functional>
#include <utility>

// A world can reload its INIs synchronously inside the last live game's
// destructor. Notify only the calling thread between templates or INI files.
// Never service input or run game logic from this presentation callback.
class IniLoadProgress
{
public:
	explicit IniLoadProgress(std::function<void()> callback) : m_callback(std::move(callback)), m_previous(current) { current = this; }
	~IniLoadProgress() { current = m_previous; }
	IniLoadProgress(const IniLoadProgress &) = delete;
	IniLoadProgress &operator=(const IniLoadProgress &) = delete;

	// Count complete files independently of redraw callbacks. A later reset
	// on the same mount can use the base load's actual file count as its weight.
	static std::size_t completedFiles() { return files; }
	static void fileLoaded()
	{
		++files;
		update();
	}

	static bool active() { return current != nullptr; }

	static void update()
	{
		if (current && !current->m_drawing)
		{
			current->m_drawing = true;
			current->m_callback();
			current->m_drawing = false;
		}
	}

private:
	inline static thread_local std::size_t files = 0;
	inline static thread_local IniLoadProgress *current = nullptr;
	std::function<void()> m_callback;
	IniLoadProgress *m_previous;
	bool m_drawing = false;
};
