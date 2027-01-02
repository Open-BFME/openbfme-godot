// OpenBFME. GPL-3.0.
//
// The edition rules of multiplayer: the messages players send each other, the host's start check and the LAN lobby (AGENTS.md rule 4, docs/EDITIONS.md). The one
// place where they differ between BFME2 1.06 and RotWK 2.01. The mounted data decides the edition: GameLogic::edition() in a game,
// ShellEnvironment::edition in the menus. Every row was read in both game.dat files and cites both. BFME1 data keeps RotWK's rules (docs/BFME1.md, S-5017): its
// edition is RotWK201, so no row below changes it.
//
// Compared and the same in both games, so no row (only field offsets, vtable slots, string addresses and register choice differ):
//   ConnectionManager (RW 0x8D5C5B, BFME2 0x8D187B; RW 0x8D57D8, BFME2 0x8D13F8), DisconnectManager and the rest of the disconnect screen (RW 0x9191EC / 0x91949D /
//   0x91934F / 0x919529 / 0x9196B9, BFME2 0x912EDD / 0x91318E / 0x913040 / 0x91321A / 0x913382), GameInfo and the setup's refresh flags (RW 0x8404F2 / 0x840593).
// RotWK's other host start tests need data BFME2 does not have: DisabledFactions (RW 0x843422 .. 0x843495 / 0x8435CB .. 0x8435D9) is a row BFME2's scenario
// table (BFME2 0xC63870) lacks, so the INI reader already refuses it there, and the cap at 8 players (RW 0x84324D .. 0x84325A) only matters for a map with more
// than 8 players, which neither game has.
#pragma once

#include "Common/GameEdition.h"

#include <string>

namespace NetworkEditionRules
{
// MSG_ADD_TO_TEAM0 .. 9 (1138 .. 1147): the selection joins control group n without clearing it. RotWK has the ten key commands (names RW 0x711756 .. 0x7117B0, the
// selection translator RW 0x83D252 .. 0x83D2B9), the messages (names RW 0x711CCE .. 0x711D28) and the logic's case (RW 0x77CDDB -> RW 0x6AD722). BFME2 has none of
// them: its message names end before them (BFME2 0x70FA44) and its selection translator goes from VIEW_TEAM to the next case (BFME2 0x83003C)
constexpr bool addToTeamMessages(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// The host's start check asks for the War of the Ring scenario's MinPlayers: RotWK refuses a start whose maximum is below it (RW 0x84326D .. 0x843278) and one with
// fewer players ("LAN:TooFewPlayers", RW 0x84356B .. 0x843575). BFME2 reads the field (its scenario table BFME2 0xC63870, + 0x24) but its check
// (BFME2 0x840BDF) only tests the maximum (BFME2 0x840EDB .. 0x840EED)
constexpr bool hostStartNeedsMinPlayers(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// The LAN lobby's game list in the War of the Ring mode: RotWK writes the scenario's name into the map column (RW 0x8485AF .. 0x848611). BFME2 leaves the cell
// empty (BFME2 0x845980 / 0x845981 jumps past the text)
constexpr bool lanListShowsScenario(GameEdition e)
{
	return e == GameEdition::RotWK201;
}

// The chat line that Quit on the disconnect screen sends first: RotWK formats the game text "Network:PlayerLeftGame" with the player's name
// (RW 0x91962C .. 0x91963D); `translated` is that text, empty when the game has none (then nothing is said). BFME2 adds fixed English words to the name
// (BFME2 0x91330A, its constant at BFME2 0xC65C2C), whatever the game's language is
inline std::u16string quitChatLine(GameEdition e, const std::u16string &translated, const std::u16string &playerName)
{
	if (e == GameEdition::BFME2_106)
	{
		return playerName + u" has left the game.";
	}
	std::u16string line = translated;
	for (const std::u16string &mark : { std::u16string(u"%ls"), std::u16string(u"%s") })
	{
		const std::size_t at = line.find(mark);
		if (at != std::u16string::npos)
		{
			line.replace(at, mark.size(), playerName);
			break;
		}
	}
	return line;
}
} // namespace NetworkEditionRules
