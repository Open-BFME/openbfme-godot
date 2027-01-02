// OpenBFME. GPL-3.0.
//
// TARGET FACTS: the campaign victory path scans 0x480 persistent-upgrade bits
// in RotWK (RW 0x5EBD4F), and 0x400 in BFME2 1.06 (BFME2 0x5EC616). The RotWK
// reference image has the repository's S-001 provenance caveat.
#pragma once

#include "Common/GameEdition.h"

#include <optional>

namespace CampaignCarryoverEditionRules
{
constexpr unsigned persistedUpgradeBitCount(GameEdition edition)
{
	return edition == GameEdition::BFME2_106 ? 0x400 : 0x480;
}

// BFME1 is outside GameEdition and retains the existing RotWK-era rule.
constexpr unsigned persistedUpgradeBitCount(std::optional<GameEdition> edition)
{
	return persistedUpgradeBitCount(edition.value_or(GameEdition::RotWK201));
}
} // namespace CampaignCarryoverEditionRules
