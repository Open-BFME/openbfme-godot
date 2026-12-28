// OpenBFME. GPL-3.0.
// See DrawableParts.h.

#include "GameLogic/Object/DrawableParts.h"

#include "Common/Xfer.h"

#include <set>
#include <utility>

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
	if (parts.size() < kMaxRequests) // past it the request is only drawn, not saved (S-5011): a longer list is a save no load takes
	{
		parts.push_back({ module, visible, name });
	}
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
	if (enabled && textures.size() < kMaxRequests)
	{
		textures.push_back(swap);
	}
}

namespace
{
void checkCount(size_t n, const char *what)
{
	if (n > DrawableParts::kMaxRequests)
	{
		throw XferException("the snapshot's object has " + std::to_string(n) + " " + what + " requests of its drawable (at most "
			+ std::to_string(DrawableParts::kMaxRequests) + ")");
	}
}
} // namespace

void DrawableParts::xfer(Xfer &x)
{
	std::set<std::pair<bool, std::string>> seenParts; // as show() finds them: a module's tag by case, a sub object's name without
	std::set<std::string> seenTextures;
	x.xferVectorSize(parts, 3); // two flags and an empty string
	checkCount(parts.size(), "part");
	for (Part &p : parts)
	{
		x.xferBool(&p.module);
		x.xferBool(&p.visible);
		x.xferAsciiString(&p.name);
		if (x.isLoading() && !seenParts.emplace(p.module, p.module ? p.name : AsciiStringUtil::lowered(p.name)).second)
		{
			throw XferException("the snapshot's object asks its drawable twice for the part '" + p.name + "'");
		}
	}
	x.xferVectorSize(textures, 6); // two empty strings and a count
	checkCount(textures.size(), "texture");
	for (TextureSwap &t : textures)
	{
		x.xferAsciiString(&t.first);
		x.xferAsciiString(&t.second);
		if (x.isLoading() && !seenTextures.insert(AsciiStringUtil::lowered(t.first)).second)
		{
			throw XferException("the snapshot's object asks its drawable twice for the texture '" + t.first + "'");
		}
		x.xferVectorSize(t.excludedSubObjects, 1);
		for (std::string &name : t.excludedSubObjects)
		{
			x.xferAsciiString(&name);
		}
	}
}
