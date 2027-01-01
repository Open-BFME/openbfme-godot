// OpenBFME. GPL-3.0. See W3DTornadoDraw.h.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DTornadoDraw.h"

#include "Common/INI.h"
#include "Common/Player.h"
#include "GameClient/Drawable.h"
#include "GameClient/DrawableManager.h"
#include "GameClient/SelectionDecals.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"

#include <cstddef>

namespace
{
constexpr float kTerrainOnlyRadius = 110.0f; // RW 0xC241BC, BFME2 0xC0DB68 (createRadiusDecal BFME2 0x731459 is RW 0x732DE7's code)

#define TORNADO_OFF(m) (int)offsetof(W3DTornadoDrawModuleData, m)
const FieldParse kFields[] = { // RW 0xBE4130
	{ "DecalTemplate", RadiusDecalTemplate::parse, nullptr, TORNADO_OFF(m_decalTemplate) },
	{ "DecalCount", INI::parseUnsignedInt, nullptr, TORNADO_OFF(m_decalCount) },
	{ "DecalMaxRadius", INI::parseReal, nullptr, TORNADO_OFF(m_decalMaxRadius) },
	{ nullptr, nullptr, nullptr, 0 }
};
#undef TORNADO_OFF

float normalizeAngle(float a) // RW 0x644FD0
{
	constexpr float kPi = 3.14159274f, kTwoPi = 6.28318548f;
	while (a > kPi)
	{
		a -= kTwoPi;
	}
	while (a <= -kPi)
	{
		a += kTwoPi;
	}
	return a;
}
} // namespace

void W3DTornadoDrawModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kFields);
}

W3DTornadoDraw::W3DTornadoDraw(const W3DTornadoDrawModuleData &data, std::uint32_t playerColor)
	: m_data(data)
{
	const RadiusDecalTemplate &t = data.m_decalTemplate;
	if (t.texture.empty())
	{
		return; // RW 0x732E0E: no decal without a Texture
	}
	for (unsigned i = 0; i < data.m_decalCount; ++i)
	{
		const float radius = (float)i * t.maxRadius / (float)data.m_decalCount; // RW 0x4D11B1
		if (!(radius > 0.0f))
		{
			continue; // RW 0x732E20
		}
		Ring r;
		r.size = radius * 2.0f;
		r.rgb = (t.color != 0 ? t.color : playerColor) & 0xFFFFFFu; // RW 0x732EAA
		r.terrainOnly = radius > kTerrainOnlyRadius;
		m_rings.push_back(r);
	}
}

void W3DTornadoDraw::update(unsigned clientFrame, bool drawIconUI)
{
	if (m_updated && m_lastFrame == clientFrame)
	{
		return;
	}
	unsigned steps = m_updated && clientFrame > m_lastFrame ? clientFrame - m_lastFrame : 1u;
	m_updated = true;
	m_lastFrame = clientFrame;
	const RadiusDecalTemplate &t = m_data.m_decalTemplate;
	const float limit = t.maxRadius * 2.0f;
	if (!(t.spiralAcceleration > 0.0f && t.rotationsPerMinute > 0.0f && limit > 0.0f))
	{
		const int opacity = RadiusCursor::throbOpacity(t, clientFrame, drawIconUI);
		for (Ring &r : m_rings)
		{
			r.opacity = opacity;
			if (t.rotationsPerMinute != 0.0f)
			{
				r.angle = (float)clientFrame * ((1.0f / 30.0f) * 0.0174532924f * t.rotationsPerMinute * 60.0f); // RW 0x732B4F, as RadiusCursor::update
			}
		}
		return;
	}
	// the client clock counts render time, so a slow picture passes several client frames at once: a step for each
	for (; steps > 0; --steps)
	{
		for (Ring &r : m_rings)
		{
			float size = r.size - t.spiralAcceleration;
			if (size < 0.0f)
			{
				size += limit;
			}
			else if (size > limit)
			{
				size = limit;
			}
			r.size = size;
			const float inner = 1.0f - size / limit;
			const float fade = inner * inner;
			r.angle = normalizeAngle(fade * t.rotationsPerMinute + r.angle);
			r.opacity = (int)(fade * 255.0f);
			r.rgb = (std::uint32_t)r.opacity * 0x10101u; // RW 0x732B2A
		}
	}
}

void W3DTornadoDraw::append(ObjectID object, unsigned drawable, const Coord3D &position, std::vector<SelectionDecal> &out) const
{
	const RadiusDecalTemplate &t = m_data.m_decalTemplate;
	for (const Ring &r : m_rings)
	{
		if (!(r.size > 0.0f))
		{
			continue; // shrunk to nothing this frame
		}
		SelectionDecal d;
		d.object = object;
		d.drawable = drawable;
		d.position = position;
		d.drawZ = position.z;
		d.size = r.size;
		d.angle = r.angle;
		d.texture = t.texture;
		d.texture2 = t.texture2;
		d.style = t.style;
		d.color = ((std::uint32_t)r.opacity << 24) | r.rgb; // the grid takes the opacity apart from the colour for every style, additive too
		d.terrainOnly = r.terrainOnly;
		out.push_back(std::move(d));
	}
}

void BuildTornadoDecals(DrawableManager &drawables, const GameLogic &logic, const Player *view, unsigned clientFrame, bool drawIconUI, std::vector<SelectionDecal> &out)
{
	out.clear();
	drawables.forEachTornado([&](Drawable &d) {
		// no test of the drawable's look: retail leaves the rings of a hidden, stealthed or fogged tornado on the ground (RW 0x50DD2D; see the header)
		const Object *obj = logic.findObjectByID(d.getObjectID());
		const Player *owner = obj ? obj->getControllingPlayer() : nullptr;
		if (!owner)
		{
			return; // RW 0x732E06
		}
		for (DrawEntry &e : d.entries())
		{
			const auto *data = dynamic_cast<const W3DTornadoDrawModuleData *>(e.data);
			// a script's module hide (DrawEntry::moduleHidden) does not reach the rings: vslots 16 and 18 are empty for this class (RW 0x9F3A3C)
			if (!data || (data->m_decalTemplate.onlyVisibleToOwningPlayer && owner != view)) // RW 0x732E2D, BFME2 0x73149F
			{
				continue;
			}
			if (!e.tornado)
			{
				e.tornado = std::make_unique<W3DTornadoDraw>(*data, owner->getPlayerColor() & 0xFFFFFFu);
			}
			e.tornado->update(clientFrame, drawIconUI);
			e.tornado->append(d.getObjectID(), d.getID(), d.getPresentationPosition(), out);
		}
	});
}
