// OpenBFME. GPL-3.0.
//
// Linear campaign records belong to the edition whose subsystem legend loaded
// them. BFME2's base legend owns Good/Evil; RotWK's expansion legend owns
// Angmar. BFME1 is represented by an empty edition and keeps its own campaign
// records isolated from both BFME2 and RotWK.
#pragma once

#include "Common/GameEdition.h"

#include <optional>

namespace CampaignEditionRules
{
constexpr bool campaignBelongsToEdition(std::optional<GameEdition> worldEdition, std::optional<GameEdition> campaignEdition)
{
	return worldEdition == campaignEdition;
}
} // namespace CampaignEditionRules
