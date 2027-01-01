// OpenBFME. GPL-3.0. BFME2 RVA runtime: 0x000B1A37 / ctor 0x000B1C41; field table is absent in both editions.

#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DDebrisDraw.h"

#include <utility>

void W3DDebrisDraw::setModelName(std::string modelName, int modelColor)
{
	m_modelName = std::move(modelName);
	m_modelColor = modelColor;
}

void W3DDebrisDraw::setAnimNames(std::string initial, std::string flying, std::string final)
{
	m_animations = { std::move(initial), std::move(flying), std::move(final) };
}

void W3DDebrisDraw::advance(bool aboveTerrain, bool animationComplete)
{
	if (m_state != FINAL && !aboveTerrain && m_frames > 3)
	{
		m_state = FINAL;
	}
	else if (m_state < FINAL && animationComplete)
	{
		m_state = static_cast<State>(static_cast<int>(m_state) + 1);
	}
	++m_frames;
}

W3DDebrisDraw::AnimationMode W3DDebrisDraw::animationMode() const
{
	if (m_state == FLYING)
	{
		return LOOP;
	}
	if (m_state == FINAL && m_finalStop)
	{
		return MANUAL;
	}
	return ONCE;
}
