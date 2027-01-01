// OpenBFME unit tests. GPL-3.0.
// Exact edition routing for the audio enter-response ids and linear campaign records.

#include "doctest.h"

#include "Common/Audio/AudioEditionRules.h"
#include "Common/GameEdition.h"
#include "Common/INI.h"
#include "GameClient/CampaignEditionRules.h"
#include "GameClient/LinearCampaign.h"
#include "GameLogic/CampaignCarryoverEditionRules.h"
#include "GameLogic/Object/RetailObjectWorld.h"
#include "GameEngineDevice/Win32Device/Common/Win32BIGFileSystem.h"
#include "RetailTestMount.h"

TEST_CASE("audio edition rules: the paired enter response ids map to their semantic voice kinds")
{
	using AudioEditionRules::EnterKind;
	CHECK(AudioEditionRules::enterMessageId(GameEdition::RotWK201, EnterKind::Enter) == 0xB9);
	CHECK(AudioEditionRules::enterMessageId(GameEdition::RotWK201, EnterKind::Contest) == 0xBA);
	CHECK(AudioEditionRules::enterMessageId(GameEdition::RotWK201, EnterKind::Slaughter) == 0xCB);
	CHECK(AudioEditionRules::enterMessageId(GameEdition::RotWK201, EnterKind::DeliverRing) == 0xCC);
	CHECK(AudioEditionRules::enterMessageId(GameEdition::BFME2_106, EnterKind::Enter) == 0xAF);
	CHECK(AudioEditionRules::enterMessageId(GameEdition::BFME2_106, EnterKind::Contest) == 0xB0);
	CHECK(AudioEditionRules::enterMessageId(GameEdition::BFME2_106, EnterKind::Slaughter) == 0xC1);
	CHECK(AudioEditionRules::enterMessageId(GameEdition::BFME2_106, EnterKind::DeliverRing) == 0xC2);

	CHECK(AudioEditionRules::enterKind(GameEdition::RotWK201, 0xB9) == EnterKind::Enter);
	CHECK(AudioEditionRules::enterKind(GameEdition::RotWK201, 0xBA) == EnterKind::Contest);
	CHECK(AudioEditionRules::enterKind(GameEdition::RotWK201, 0xCB) == EnterKind::Slaughter);
	CHECK(AudioEditionRules::enterKind(GameEdition::RotWK201, 0xCC) == EnterKind::DeliverRing);
	CHECK(AudioEditionRules::enterKind(GameEdition::BFME2_106, 0xAF) == EnterKind::Enter);
	CHECK(AudioEditionRules::enterKind(GameEdition::BFME2_106, 0xB0) == EnterKind::Contest);
	CHECK(AudioEditionRules::enterKind(GameEdition::BFME2_106, 0xC1) == EnterKind::Slaughter);
	CHECK(AudioEditionRules::enterKind(GameEdition::BFME2_106, 0xC2) == EnterKind::DeliverRing);
	CHECK_FALSE(AudioEditionRules::enterKind(GameEdition::RotWK201, 0xAF).has_value());
	CHECK_FALSE(AudioEditionRules::enterKind(GameEdition::BFME2_106, 0xB9).has_value());
	CHECK(AudioEditionRules::enterMessageId(std::nullopt, EnterKind::Enter) == 0xB9); // BFME1's existing Original route
	CHECK(AudioEditionRules::enterMessageId(std::nullopt, EnterKind::Contest) == 0xBA);
	CHECK(AudioEditionRules::enterMessageId(std::nullopt, EnterKind::Slaughter) == 0xCB);
	CHECK(AudioEditionRules::enterMessageId(std::nullopt, EnterKind::DeliverRing) == 0xCC);

	CHECK(AudioEditionRules::retryUnplayableLoop(GameEdition::RotWK201));
	CHECK_FALSE(AudioEditionRules::retryUnplayableLoop(GameEdition::BFME2_106));
	CHECK(AudioEditionRules::retryUnplayableLoop(std::nullopt)); // BFME1 stays in the legacy RotWK-era lane
}

TEST_CASE("campaign edition rules: only same-edition records are visible, including BFME1 isolation")
{
	using CampaignEditionRules::campaignBelongsToEdition;
	CHECK(campaignBelongsToEdition(GameEdition::RotWK201, GameEdition::RotWK201));
	CHECK(campaignBelongsToEdition(GameEdition::BFME2_106, GameEdition::BFME2_106));
	CHECK_FALSE(campaignBelongsToEdition(GameEdition::RotWK201, GameEdition::BFME2_106));
	CHECK_FALSE(campaignBelongsToEdition(GameEdition::BFME2_106, GameEdition::RotWK201));
	CHECK(campaignBelongsToEdition(std::nullopt, std::nullopt)); // BFME1 records remain in their own unlabelled lane
	CHECK_FALSE(campaignBelongsToEdition(std::nullopt, GameEdition::RotWK201));
	CHECK_FALSE(campaignBelongsToEdition(std::nullopt, GameEdition::BFME2_106));
	CHECK_FALSE(campaignBelongsToEdition(GameEdition::RotWK201, std::nullopt));
	CHECK_FALSE(campaignBelongsToEdition(GameEdition::BFME2_106, std::nullopt));

	// Value-owned availableNames() filters by m_edition and survives LinearCampaignManager destruction.
	std::vector<std::string> snapshot;
	{
		LinearCampaignManager mgr;
		INIEnvironment env;
		mgr.registerBlock(env.blocks);
		LinearCampaignManager *prev = TheLinearCampaignManager;
		TheLinearCampaignManager = &mgr;
		INI ini(env);
		const std::string text = "LinearCampaign GOOD_CAMPAIGN\nEnd\nLinearCampaign EVIL_CAMPAIGN\nEnd\n";
		const std::vector<std::uint8_t> bytes(text.begin(), text.end());
		mgr.setEdition(GameEdition::BFME2_106);
		ini.loadMemory("Data\\INI\\bfme2_campaigns.ini", bytes, INI_LOAD_OVERWRITE);
		TheLinearCampaignManager = prev;
		snapshot = mgr.availableNames();
		CHECK(snapshot == std::vector<std::string>{ "GOOD_CAMPAIGN", "EVIL_CAMPAIGN" });
		mgr.setEdition(GameEdition::RotWK201);
		CHECK(mgr.availableNames().empty());
	}
	CHECK(snapshot == std::vector<std::string>{ "GOOD_CAMPAIGN", "EVIL_CAMPAIGN" });
}

TEST_CASE("campaign carryover edition rules: persistent upgrade scan matches each retail edition")
{
	using CampaignCarryoverEditionRules::persistedUpgradeBitCount;
	CHECK(persistedUpgradeBitCount(GameEdition::RotWK201) == 0x480);
	CHECK(persistedUpgradeBitCount(GameEdition::BFME2_106) == 0x400);
	CHECK(persistedUpgradeBitCount(std::nullopt) == 0x480); // BFME1 remains on its legacy RotWK-era path
}

TEST_CASE("campaign edition rules: BFME2 1.06 loads Good/Evil only from its own campaign legend")
{
	retailtest::Mount *mount = retailtest::bfme2Mount();
	if (!mount)
	{
		retailtest::printSkip("bfme2 audio/campaign edition: BFME2 1.06 retail data is not installed");
		return;
	}
	REQUIRE_MESSAGE(mount->fs != nullptr, mount->error);
	RetailObjectWorld world(*mount->fs);
	std::string error;
	REQUIRE_MESSAGE(world.load(&error), error);

	const LinearCampaignManager &campaigns = world.linearCampaigns();
	REQUIRE(campaigns.edition() == GameEdition::BFME2_106);
	REQUIRE(campaigns.campaigns().size() == 2);
	CHECK(campaigns.campaigns()[0].name == "GOOD_CAMPAIGN");
	CHECK(campaigns.campaigns()[1].name == "EVIL_CAMPAIGN");
	for (const LinearCampaign &campaign : campaigns.campaigns())
	{
		CHECK(campaign.sourceEdition == GameEdition::BFME2_106);
		CHECK_FALSE(campaign.missions.empty());
	}
	CHECK(campaigns.find("GOOD_CAMPAIGN") == &campaigns.campaigns()[0]);
	CHECK(campaigns.find("EVIL_CAMPAIGN") == &campaigns.campaigns()[1]);
	CHECK(campaigns.find("ANGMAR_CAMPAIGN") == nullptr);
	CHECK(campaigns.find("ANGMAR_BONUS_CAMPAIGN") == nullptr);
	CHECK(campaigns.availableNames() == std::vector<std::string>{ "GOOD_CAMPAIGN", "EVIL_CAMPAIGN" });
}
