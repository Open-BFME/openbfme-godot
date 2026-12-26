// OpenBFME. GPL-3.0.
// See DrawableParts.h.

#include "GameLogic/Object/DrawableParts.h"

#include "Common/Xfer.h"

void DrawableParts::show(bool module, const std::string &name, bool visible)
{
	for (Part &p : parts)
	{
		if (p.module == module && (module ? p.name == name : AsciiStringUtil::compareNoCase(p.name, name) == 0))
		{
			p.visible = visible;
			return;
		}
	}
	parts.push_back({ module, visible, name });
}

void DrawableParts::upgradeTexture(const TextureSwap &swap, bool enabled)
{
	for (auto it = textures.begin(); it != textures.end(); ++it)
	{
		if (AsciiStringUtil::compareNoCase(it->first, swap.first) != 0)
		{
			continue;
		}
		if (enabled)
		{
			*it = swap;
		}
		else if (AsciiStringUtil::compareNoCase(it->second, swap.second) == 0)
		{
			textures.erase(it);
		}
		return;
	}
	if (enabled)
	{
		textures.push_back(swap);
	}
}

void DrawableParts::xfer(Xfer &x)
{
	x.xferVectorSize(parts, 3); // two flags and an empty string
	for (Part &p : parts)
	{
		x.xferBool(&p.module);
		x.xferBool(&p.visible);
		x.xferAsciiString(&p.name);
	}
	x.xferVectorSize(textures, 6); // two empty strings and a count
	for (TextureSwap &t : textures)
	{
		x.xferAsciiString(&t.first);
		x.xferAsciiString(&t.second);
		x.xferVectorSize(t.excludedSubObjects, 1);
		for (std::string &name : t.excludedSubObjects)
		{
			x.xferAsciiString(&name);
		}
	}
}
