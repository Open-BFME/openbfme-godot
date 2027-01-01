// OpenBFME unit tests: the control groups' "add to" key command in BFME2 1.06 and RotWK 2.01 (GameNetwork/NetworkEditionRules.h addToTeamMessages,
// docs/EDITIONS.md). The rest of the menus' and multiplayer's edition rules: test_bfme2_ui_net_terrain_parity.cpp. No game files are needed.

#include "doctest.h"
#include "SyntheticHudTestUtil.h"

#include "Common/GameEdition.h"
#include "Common/Player.h"

#include <algorithm>
#include <string>
#include <vector>

TEST_CASE("bfme2 net parity: MSG_ADD_TO_TEAMn exists in RotWK only (RW 0x83D252 / 0x77CDDB): BFME2's translator and logic know no such message (BFME2 0x83003C / 0x70FA44)")
{
	for (const GameEdition edition : { GameEdition::RotWK201, GameEdition::BFME2_106 })
	{
		const std::string editionName = gameEditionName(edition);
		CAPTURE(editionName);
		synthetichud::Rig r;
		r.logic->setEdition(edition);
		Player &local = *r.players.getLocalPlayer();
		Object *a = r.place("TestFighter", 200, 200), *b = r.place("TestFighter", 400, 200);
		r.click(200, 200);
		r.selected({ a->getID() });
		r.input->stream().append(CMSG_META_CREATE_TEAM1); // both games have it
		r.drain();
		REQUIRE(local.hotkeySquad(1) == std::vector<ObjectID>{ a->getID() });
		r.click(900, 700, HudInput::Button::Right); // the selection is dropped
		r.drain();
		r.click(400, 200);
		r.selected({ b->getID() });
		r.input->stream().append(CMSG_META_ADD_TO_TEAM1);
		r.input->update();
		const auto added = std::count_if(r.commands.messages().begin(), r.commands.messages().end(), [](const GameMessage &m) { return m.getType() == MSG_ADD_TO_TEAM1; });
		CHECK(added == (edition == GameEdition::RotWK201 ? 1 : 0));
		r.drain();
		CHECK(local.hotkeySquad(1) == (edition == GameEdition::RotWK201 ? std::vector<ObjectID>{ a->getID(), b->getID() } : std::vector<ObjectID>{ a->getID() }));
	}
}
