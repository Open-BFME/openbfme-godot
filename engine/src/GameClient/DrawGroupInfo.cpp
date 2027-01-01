// OpenBFME. GPL-3.0.
// See DrawGroupInfo.h.

#include "Common/BfmeGame.h"
#include "GameClient/DrawGroupInfo.h"

#include "Common/ArchiveFileSystem.h"
#include "Common/INI.h"
#include "Common/Player.h"
#include "GameLogic/Object/Object.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace
{
DrawGroupInfo::Offset &axis(void *instance, const void *userData)
{
	DrawGroupInfo *info = static_cast<DrawGroupInfo *>(instance);
	return userData ? info->y : info->x;
}
void parsePixel(INI *ini, void *instance, void *, const void *userData) // RW 0x5DC399
{
	DrawGroupInfo::Offset &o = axis(instance, userData);
	o.usePixels = true;
	INI::parseInt(ini, instance, &o.pixels, nullptr);
}
void parsePercent(INI *ini, void *instance, void *, const void *userData) // RW 0x5DC3C7
{
	DrawGroupInfo::Offset &o = axis(instance, userData);
	o.usePixels = false;
	INI::parsePercentToReal(ini, instance, &o.percent, nullptr);
}
const int kY = 1;

// RW 0xBF1F88
const FieldParse kFields[] = {
	{ "UsePlayerColor", INI::parseBool, nullptr, (int)offsetof(DrawGroupInfo, usePlayerColor) },
	{ "ColorForText", INI::parseColorInt, nullptr, (int)offsetof(DrawGroupInfo, colorForText) },
	{ "ColorForTextDropShadow", INI::parseColorInt, nullptr, (int)offsetof(DrawGroupInfo, colorForDropShadow) },
	{ "FontName", INI::parseQuotedAsciiString, nullptr, (int)offsetof(DrawGroupInfo, fontName) },
	{ "FontSize", INI::parseInt, nullptr, (int)offsetof(DrawGroupInfo, fontSize) },
	{ "FontIsBold", INI::parseBool, nullptr, (int)offsetof(DrawGroupInfo, fontIsBold) },
	{ "DropShadowOffsetX", INI::parseInt, nullptr, (int)offsetof(DrawGroupInfo, dropShadowOffsetX) },
	{ "DropShadowOffsetY", INI::parseInt, nullptr, (int)offsetof(DrawGroupInfo, dropShadowOffsetY) },
	{ "DrawPositionXPixel", parsePixel, nullptr, 0 },
	{ "DrawPositionXPercent", parsePercent, nullptr, 0 },
	{ "DrawPositionYPixel", parsePixel, &kY, 0 },
	{ "DrawPositionYPercent", parsePercent, &kY, 0 },
	{ nullptr, nullptr, nullptr, 0 },
};

bool run(ArchiveFileSystem *fs, const std::string *memory, DrawGroupInfo &out, std::string *error)
{
	const char *file = "data\\ini\\drawgroupinfo.ini";
	const auto fail = [&](const std::string &why) {
		if (error)
		{
			*error = std::string(file) + ": " + why;
		}
		return false;
	};
	out = DrawGroupInfo();
	INIEnvironment env;
	env.fileSystem = fs;
	bool block = false;
	env.blocks.registerBlock("DrawGroupInfo", [&](INI *ini) {
		block = true;
		ini->initFromINI(&out, kFields);
	});
	try
	{
		INI ini(env);
		if (memory)
		{
			ini.loadMemory(file, std::vector<std::uint8_t>(memory->begin(), memory->end()), INI_LOAD_OVERWRITE);
		}
		else if (!fs || !fs->doesFileExist(file))
		{
			return fail("file not found in any mounted archive");
		}
		else
		{
			ini.load(file, INI_LOAD_OVERWRITE);
		}
	}
	catch (const std::exception &e)
	{
		return fail(e.what());
	}
	return block ? true : fail("no DrawGroupInfo block");
}
} // namespace

bool DrawGroupInfo::load(ArchiveFileSystem &fs, DrawGroupInfo &out, std::string *error)
{
	return run(&fs, nullptr, out, error);
}

bool DrawGroupInfo::scan(const std::string &ini, DrawGroupInfo &out, std::string *error)
{
	return run(nullptr, &ini, out, error);
}

int DrawGroupInfo::place(const Offset &o, int lo, int extent)
{
	return o.usePixels ? lo + o.pixels : (int)((float)extent * o.percent + (float)lo);
}

int DrawGroupInfo::squadNumberOf(const Player &player, const Object &object)
{
	for (int n = 0; n < Player::NUM_HOTKEY_SQUADS; ++n)
	{
		const std::vector<ObjectID> &squad = player.hotkeySquad(n);
		if (std::find(squad.begin(), squad.end(), object.getID()) != squad.end())
		{
			return n;
		}
	}
	return -1;
}
