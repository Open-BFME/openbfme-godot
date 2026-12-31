// OpenBFME. GPL-3.0.
//
// DrawGroupInfo (RW TheDrawGroupInfo 0xDE7720): data\ini\drawgroupinfo.ini, how the number of a control group (Ctrl + 0 .. 9) is drawn beside a selected
// unit of that group. TARGET FACTS (RotWK game.dat; BFME2 decomp INIDrawGroupInfo.cpp and Drawable::drawUIText BFME2 0x673C47, the same code):
//   * the block's table RW 0xBF1F88; a Pixel row and a Percent row share one offset, the last one read counts (RW 0x5DC399 / 0x5DC3C7);
//   * the numerals (RW 0x48FE84): the game texts NUMBER:0 .. NUMBER:9 in FontName / FontSize / FontIsBold. language.ini's DrawGroupInfoFont (RW GlobalLanguage)
//     is not read there; the retail files give both the same font;
//   * the place (RW 0x673F6D): the health bar's upper left corner plus the offset, the text's lower right corner there.

#pragma once

#include "Common/INIDataTypes.h"
#include "GameClient/GUI/GameWindow.h"

#include <cstdint>
#include <string>

class ArchiveFileSystem;
class Object;
class Player;

struct DrawGroupInfo
{
	std::string fontName;           ///< + 0x0
	int fontSize = 0;               ///< + 0x4
	bool fontIsBold = false;        ///< + 0x8
	bool usePlayerColor = false;    ///< + 0x9
	Color colorForText = 0;         ///< + 0xC, 0xAARRGGBB
	Color colorForDropShadow = 0;   ///< + 0x10
	int dropShadowOffsetX = 0;      ///< + 0x14
	int dropShadowOffsetY = 0;      ///< + 0x18
	struct Offset
	{
		int pixels = 0;
		float percent = 0.0f;       ///< of the health bar's own extent
		bool usePixels = true;
	};
	Offset x, y;                    ///< + 0x1C, + 0x24

	// a missing file or block is an error (no default)
	static bool load(ArchiveFileSystem &fs, DrawGroupInfo &out, std::string *error);
	static bool scan(const std::string &ini, DrawGroupInfo &out, std::string *error);

	// RW 0x673FD6 .. 0x674078: one axis of the text's lower right corner from the bar's `lo` and its extent
	static int place(const Offset &o, int lo, int extent);
	// Player::getSquadNumberForObject (RW 0x6AABB2): the first group that has the object; -1: none
	static int squadNumberOf(const Player &player, const Object &object);
};
