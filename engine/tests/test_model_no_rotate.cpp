#include "doctest.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DModelDraw.h"

TEST_CASE("NoRotate preserves the authored model basis when the mover turns")
{
	W3DModelDrawModuleData draw;
	const float turn[9] = { 0, -1, 0, 1, 0, 0, 0, 0, 1 };
	const float reverse[9] = { -1, 0, 0, 0, -1, 0, 0, 0, 1 };
	CHECK(draw.modelBasis(turn) == turn);
	draw.m_noRotate = true;
	for (int i = 0; i < 9; ++i)
	{
		const float expected = i % 4 == 0 ? 1.0f : 0.0f;
		CHECK(draw.modelBasis(turn)[i] == expected);
		CHECK(draw.modelBasis(reverse)[i] == expected);
	}
	draw.m_useFiringArcRotation = true;
	CHECK(draw.modelBasis(reverse) == reverse);
}
