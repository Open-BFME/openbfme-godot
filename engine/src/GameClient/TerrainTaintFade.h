// OpenBFME. GPL-3.0.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

// Client only. RW 0x4735AB / BFME2 0x473CC0 set the final byte of a cell.
// RW 0x473AAB (0x473AFD, constant 0xBDC544) / BFME2 0x4741C0 (0x474212,
// constant 0xBC65A4) step current bytes toward those targets by elapsed ms
// times 0.064, capped at 128 per render. Overpaint passes through neutral.
// Carry fractions as in ShroudFade so rendering above 64 Hz cannot stall it.
class TerrainTaintFade
{
public:
	static constexpr std::uint8_t neutral = 128;
	bool active() const { return !m_dirty.empty(); }
	std::uint8_t level(std::size_t i) const { return m_levels[i]; }

	// RGBA8. Both W3DTaintMask paths give white at neutral without fire.
	// Keep the one-texel GameData border, including on subsequent updates.
	void prepare(int nx, int ny, std::uint8_t border, std::uint8_t *rgba)
	{
		target(std::size_t(nx) * ny, nullptr, true, true);
		const std::size_t pitch = (std::size_t(nx) + 2) * 4;
		std::fill_n(rgba, pitch * (ny + 2), border);
		for (int y = 0; y < ny; ++y)
		{
			auto *cell = rgba + (y + 1) * pitch + 4;
			for (int x = 0; x < nx; ++x, cell += 4)
			{
				cell[0] = cell[1] = cell[2] = 255;
				cell[3] = neutral;
			}
		}
	}

	// Only called for a changed snapshot. A cleared grid still has to fade out.
	void target(std::size_t count, const std::uint8_t *values, bool reset, bool snap)
	{
		if (reset || count != m_levels.size())
		{
			m_levels.assign(count, neutral);
			m_carry = 0.0;
		}
		m_dirty.clear();
		for (std::size_t i = 0; i < count; ++i)
		{
			const std::uint8_t goal = values ? values[i] : neutral;
			if (snap) m_levels[i] = goal;
			else if (m_levels[i] != goal) m_dirty.push_back({ i, goal });
		}
		if (!active()) m_carry = 0.0;
	}

	template <class Write>
	bool advance(double ms, Write write)
	{
		if (!active() || ms <= 0.0) return false;
		m_carry += ms * 0.064;
		const int step = static_cast<int>(std::min(m_carry, 128.0));
		if (!step) return false;
		m_carry = step == 128 ? 0.0 : m_carry - step;
		std::size_t keep = 0;
		for (const Cell cell : m_dirty)
		{
			auto &value = m_levels[cell.index];
			value = static_cast<std::uint8_t>(value + std::clamp(int(cell.goal) - value, -step, step));
			write(cell.index, value);
			if (value != cell.goal) m_dirty[keep++] = cell;
		}
		m_dirty.resize(keep);
		if (!active()) m_carry = 0.0;
		return true;
	}

private:
	struct Cell
	{
		std::size_t index;
		std::uint8_t goal;
	};
	std::vector<Cell> m_dirty;
	std::vector<std::uint8_t> m_levels;
	double m_carry = 0.0;
};
