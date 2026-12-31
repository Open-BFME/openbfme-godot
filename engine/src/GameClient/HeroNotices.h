// OpenBFME. GPL-3.0.
//
// HeroNotices: "<hero> has arrived", "has returned" and "has fallen" in the in-game notification box, for the local player's own heroes.
//
// TARGET FACTS (RotWK 2.01):
//   * TheInGameUI's three notices RW 0x6A1C9E (HeroInitialSpawn), RW 0x6A1CC0 (HeroRespawn) and RW 0x6A1CE2 (HeroDeath) hand their label and seconds (InGameUI
//     + 0x9D0 .. + 0x9E4, InGameUI.ini's Hero<type>NotificationMessage / NotificationTimeout) to RW 0x6A03A9.
//   * Callers: RespawnUpdate for every hero that has one - the death (RW 0x8B381F), the first spawn (RW 0x8B3923), a revival (RW 0x8B3958) - and
//     AnnounceBirthAndDeathBehavior for the ring heroes (RW 0x88844D / 0x888467).
//   * RW 0x6A03A9: a template of kind HERO and the local player's object only; the box type of that name (RW 0x621E3A; none: nothing); the label's game text
//     (RW 0x6A0429: a missing one: nothing, unlike the scripts' notices) formatted with the hero's name (RW 0x68FA0F: a created hero's own, else the template's
//     DisplayName); the icon is the button image (RW 0x73D0BA); the timeout is ftol(seconds * 1000) (RW 0x6A04AF); opened in the main place, not opaque.
// The box itself: GameClient/GUI/AptScreens/InGameNotificationBox.h. BFME1's data has not been checked for these rows: the caller leaves it out.
#pragma once

#include <map>
#include <string>
#include <vector>

class ArchiveFileSystem;
class GameTextSource;
struct ClientEvent;

struct HeroNotice
{
	std::string type;       ///< the box's NotificationType
	std::u16string message;
	std::string image;      ///< a MappedImage ("" none)
	unsigned timeoutMs = 0; ///< 0: until closed
};

struct HeroNoticeSettings
{
	struct Row
	{
		std::string message;  ///< a game text label
		float seconds = 0.0f;
	};
	std::map<std::string, Row> rows; ///< by type
	// data\ini\ingameui.ini's six rows; a missing file, block or row is an error (`memory`, tests: replaces the file)
	static bool load(ArchiveFileSystem *fs, const std::string *memory, HeroNoticeSettings &out, std::string *error);
};

// RW 0x6A0416 .. 0x6A04CD for a HERO_NOTICE event of the local player's; false: nothing is shown
bool composeHeroNotice(const HeroNoticeSettings &settings, const ClientEvent &event, const GameTextSource *text, HeroNotice &out);
