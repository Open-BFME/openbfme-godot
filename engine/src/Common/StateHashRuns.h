// OpenBFME - lane UBER-MT (Enhanced only): the part of a state hash section that is long and falls into independent runs.
//
// GameLogic::hashState makes each run a job of its own, and asks the contributor for its section once all runs are done (the contributor chains the runs'
// values in order, so the thread count cannot be seen in the hash). A contributor asked without the runs makes them itself.
#pragma once

#include "Common/StateHash.h"

#include <cstddef>
#include <cstdint>
#include <vector>

struct StateHashRuns
{
	virtual ~StateHashRuns() = default;
	virtual std::size_t beginHashRuns() const = 0;     ///< the number of runs for the state as it is now (0: the section has none in this game)
	virtual void hashRun(std::size_t run) const = 0;   ///< on any thread
};

// the values of an owner's runs, from its beginHashRuns to the section that chains them
class StateHashRunValues
{
public:
	std::size_t begin(std::size_t runs) ///< beginHashRuns: room for `runs` values
	{
		m_values.assign(runs, 0u);
		m_made = runs != 0;
		return runs;
	}
	std::size_t count() const { return m_values.size(); }
	void set(std::size_t run, const StateHasher &h) { m_values[run] = h.value(); } ///< hashRun's result (each run has a place of its own)
	template <class Owner>
	void chain(StateHasher &h, const Owner &owner) ///< the section: the runs' values in order, made here when the hash's jobs did not
	{
		if (!m_made)
		{
			for (std::size_t r = 0, n = owner.beginHashRuns(); r < n; ++r)
			{
				owner.hashRun(r);
			}
		}
		m_made = false;
		for (std::uint32_t v : m_values)
		{
			h.addU32(v);
		}
	}

private:
	std::vector<std::uint32_t> m_values;
	bool m_made = false;
};
