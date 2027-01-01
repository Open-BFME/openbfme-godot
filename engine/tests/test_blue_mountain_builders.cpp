// OpenBFME unit tests. GPL-3.0.
// Issues #676 / #542: MAP GOOD Blue Mountain gives the player the two DwarvenPorters of 'PlyrElves/ID - Intro - Porters' for its "build inside" objective.
// Their computer owner's difficulty bonus (Player::applyDifficultyBonusesForObject RW 0x6AC32D) is an upgrade on them, and GiveUpgradeUpdate's search used
// to start by itself at their creation, so they delivered it to the heroes and faded out. Retail starts that search only from an ordered ability
// (RW 0x8A006C -> RW 0x89FEBD; the constructor RW 0x89FB64 clears the flag and slot 5 of RW 0xC67B58 is empty).

#include "doctest.h"
#include "CampaignTestUtil.h"
#include "LogicTestUtil.h"
#include "ScriptTestUtil.h"

#include "Common/Player.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/GiveUpgradeUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ScriptEngine/ScriptConditions.h"

#include <vector>

TEST_CASE("blue mountain retail: the intro's two dwarven builders carry the difficulty bonus, change sides and are still the player's after it")
{
	OPENBFME_REQUIRE_BFME2_START(s);
	campaigntest::Mission m;
	m.loadCampaignMission(*s, "GOOD_CAMPAIGN", 3); // Medium
	const Team *team = ScriptConditions::team(m.engine(), "PlyrElves/ID - Intro - Porters");
	REQUIRE(team != nullptr);
	std::vector<ObjectID> porters;
	for (const Object *o : ScriptConditions::members(*team))
	{
		CHECK(static_cast<const ThingTemplate *>(o->getTemplate())->getName() == "DwarvenPorter");
		CHECK(o->hasUpgrade(std::string("Upgrade_MediumAISinglePlayer")));
		porters.push_back(o->getID());
	}
	REQUIRE(porters.size() == 2);
	m.step(300);
	for (ObjectID id : porters)
	{
		const Object *o = m.logic().findObjectByID(id);
		REQUIRE(o != nullptr);
		CHECK_FALSE(o->isEffectivelyDead());
		CHECK(o->getControllingPlayer()->getPlayerName() == "PlyrDwarves");
		int searching = 0;
		for (const auto &module : o->modules())
		{
			const auto *give = dynamic_cast<const GiveUpgradeUpdate *>(module.get());
			searching += give && (give->isSearching() || give->isFading()) ? 1 : 0;
		}
		CHECK(searching == 0);
	}
}
