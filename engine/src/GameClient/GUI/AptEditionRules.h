// OpenBFME. GPL-3.0.
//
// The edition rules of the menus and the in-game Apt screens (AGENTS.md rule 4, docs/EDITIONS.md): the one place where they differ between BFME2 1.06 and
// RotWK 2.01. The mounted data decides the edition: ShellEnvironment::edition for a screen, GameLogic::edition() for a screen over a game. Presentation only: no
// row reaches the simulation. Every row was read in both game.dat files and cites both. BFME1 data keeps RotWK's rules (docs/BFME1.md, S-5017): its edition is
// RotWK201, so no row below changes it.
//
// Compared and the same in both games, so no row (only field offsets, vtable slots, string addresses, enum values and register choice differ):
//   the map preview's start spots (RW 0x9770CF, BFME2 0x97DB97), AptPlayer (RW 0x624FFD, BFME2 0x625301), the command availability and the command bar
//   but for the 33rd command set slot (RW 0x943AA0, BFME2 0x93D086), the palantir's spell book (RW 0x9312B9, BFME2 0x92A85D) but for the banner offsets (S-7951), the
//   hero's model (RW 0x9C0AEE / 0x9BF539 / 0x9BFD40, BFME2 0x9B1B5E / 0x9B07C1 / 0x9B0EE6).
// Data decides the rest: a 33rd command, UnitCost (RW 0x943439 .. 0x943480), HistoricalScenario (RW 0x975942) and DisabledFactions (RW 0x844BD4) are INI rows BFME2's
// own tables lack, so the INI reader refuses them on BFME2's data and those paths cannot run there.
#pragma once

#include "Common/GameEdition.h"

#include <cstdint>
#include <string>
#include <vector>

namespace AptEditionRules
{
// The spell store's layout in a campaign game: RotWK gives Angmar the _multiplayer page (RW 0x822E15 .. 0x822E39 -> 3, the names RW 0x822E8E .. 0x822EAA). BFME2 has no
// such case: every evil player gets _campaignEvil (BFME2 0x83C933, the names BFME2 0x83CD87 .. 0x83CD9C)
constexpr bool spellStoreHasAngmarLayout(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// The quit menu of a network game: RotWK also disables Restart for a local player who is already defeated (RW 0x921DEE .. 0x921DF5). BFME2 never asks
// (BFME2 0x91B5B5: + 0x114 == 3 BFME2 0x91B62C, else the War of the Ring map BFME2 0x91B625)
constexpr bool quitMenuDisablesRestartForDefeated(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// A lobby's chat entry after Send: RotWK empties it before it looks at the text (RW 0x9BEE1B .. 0x9BEE2E). BFME2 empties it only when the line went out
// (BFME2 0x9B007F .. 0x9B0096): a blank line, or one nobody could take, stays in the entry
constexpr bool chatEntryAlwaysClears(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// Profile Stats' FactionColor<i>. Both games have the same six colours (RW 0x9EFFB7, BFME2 0x9DCFCE); RotWK adds Angmar's (RW 0x9EFFDE). Any other side is white
constexpr const char *statsFactionColor(GameEdition e, int side)
{
	constexpr const char *colors[7] = { "0x0E75D6", "0x12AC7F", "0xC0B60A", "0x646464", "0xD00303", "0xF5772A", "0x80B4FF" };
	return side >= 0 && side < (e == GameEdition::BFME2_106 ? 6 : 7) ? colors[side] : "0xFFFFFFFF";
}

// The score screen's statistics: the colour of a row's best value and of the others. RotWK: white and a dull blue (RW 0x9F082F). BFME2: green (BFME2 0x9DD89D) and
// white (BFME2 0x9DD88A)
constexpr std::uint32_t timeLineValueColor(GameEdition e, bool best)
{
	if (e == GameEdition::BFME2_106)
	{
		return best ? 0xFF64FF64u : 0xFFFFFFFFu;
	}
	return best ? 0xFFFFFFFFu : 0xFF7FAABBu;
}

// The main menu's Angmar campaign and epilogue: Expansion1Campaign (RW 0x91CB02), BonusCampaign (RW 0x91CB5C) and the epilogue's lock
// MainMenuUnlockBonusCampaign (RW 0x91D253). BFME2's menu registers GoodCampaign (BFME2 0x91636A) and EvilCampaign (BFME2 0x9163C4) and no lock: its game has no such
// campaigns. (Which campaign rows either menu style shows follows the campaigns the data holds: ShellEnvironment::availableLinearCampaigns)
constexpr bool mainMenuHasExpansionCampaigns(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// Create-a-Hero's page of new features ("do not show again": AptCreateAHero::SuppressCAHPromo, RW 0x91AA84, its handler RW 0x91A5E9): RotWK only, BFME2's constructor
// registers no such name
constexpr bool createAHeroHasPromoPage(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// A created hero's price: RotWK prices each power and shows the sum (APT:MyHeroCost RW 0x9C02DB, MyHero::HeroBuildCost RW 0x9C0527, the movie's UpdateHeroBuildCost
// RW 0x9C1168). BFME2 shows none (its hero model BFME2 0x9B12C5 has neither name)
constexpr bool createAHeroShowsBuildCost(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// The "no power" choice, which leaves a rank without a power: RotWK's AptCreateAHero::OnNoPowerSelect (RW 0x9C34D4), its dummy command button (RW 0x9C3786) and its
// icon CAHNoPower (RW 0x9C2061). BFME2's page has none (BFME2 0x9B414F; its AddMyPower BFME2 0x9B3676 has no such case)
constexpr bool createAHeroHasNoPowerChoice(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// The War of the Ring setup's hint box ("do not show again": AptSkirmish::SuppressStrategicPromo, RW 0x929D18, its handler RW 0x9296A3): RotWK only (BFME2's constructor
// BFME2 0x922B0E has no such name)
constexpr bool skirmishHasStrategicPromo(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// The War of the Ring setup's scenario text: RotWK adds the victory type and its goals to the description (RW 0x9767ED -> RW 0x97606B). BFME2 shows the description
// alone (BFME2 0x97C99E)
constexpr bool scenarioTextShowsVictoryType(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// The reinforcement banners of a War of the Ring battle: four slots in RotWK (RW 0x616AF0 / 0x616DA6), two in BFME2 (BFME2 0x616DBC / 0x617071)
constexpr int bannerSlots(GameEdition e)
{
	return e == GameEdition::BFME2_106 ? 2 : 4;
}

// The War of the Ring map's statistics: RotWK's seventh line is the treasury's income (STRATEGICHUD:StatsTreasuryIncome, RW 0x984070 .. 0x98408B). BFME2 has no such
// line (BFME2 0x979E82) and no such text
constexpr bool strategicHudShowsIncome(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// What neither edition of the port does yet in code where the two games differ (docs/stops)
inline std::vector<std::string> stopLines()
{
	return {
		"[S-7950] War of the Ring setup: in RotWK a start region can also set the player's faction and team; the port only sets the region (BFME2 never does more)",
		"[S-7951] War of the Ring battle: the reinforcement banners do not move aside for a long spell book",
	};
}
} // namespace AptEditionRules
