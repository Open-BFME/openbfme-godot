// OpenBFME. GPL-3.0.
//
// Retail 2.01 SpecialPowerTemplate::getName, inlined at its callers (e.g. RW 0x68FFAB, 0x6A4D11, 0x77BA63):
// walks Overridable::getFinalOverride() (RW 0x688D3C) before reading m_name (+0x10).

#include "Common/SpecialPower.h"
#include "doctest.h"

// Expectations from retail RotWK 2.01 RW 0x68FFAB (call 0x688d3c getFinalOverride; add eax, 0x10 m_name).
TEST_CASE("SpecialPowerTemplate::getName follows final override (RW 0x688D3C, + 0x10)")
{
	SpecialPowerTemplate base;
	base.m_name = "BaseSpecialPower";

	SpecialPowerTemplate ov1;
	ov1.m_name = "OverrideOne";
	ov1.m_isOverride = true;

	SpecialPowerTemplate ov2;
	ov2.m_name = "OverrideFinal";
	ov2.m_isOverride = true;

	CHECK(base.getName() == "BaseSpecialPower");

	base.m_nextOverride = &ov1;
	CHECK(base.getName() == "OverrideOne");

	ov1.m_nextOverride = &ov2;
	CHECK(base.getName() == "OverrideFinal");
	CHECK(ov1.getName() == "OverrideFinal");
	CHECK(ov2.getName() == "OverrideFinal");
}

// Neighbor check: Overridable::getFinalOverride() without overrides returns self.
TEST_CASE("SpecialPowerTemplate::getName without override returns own name (RW 0x688D3C, + 0x10)")
{
	SpecialPowerTemplate standalone;
	standalone.m_name = "StandalonePower";
	CHECK(standalone.getFinalOverride() == &standalone);
	CHECK(standalone.getName() == "StandalonePower");
}
