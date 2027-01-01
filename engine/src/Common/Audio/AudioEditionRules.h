// OpenBFME. GPL-3.0.
//
// The unit voice picker consumes the enter-kind value returned by
// ActionManager::getEnterMessage. Retail uses different values in BFME2 and
// RotWK, even though the actions have the same meaning.
//
// TARGET FACTS (paired offsets from the available edition census; the RotWK
// image has the S-001 provenance caveat and is not a clean 2.01 oracle):
//   RW 0x82CEFB: enter 0xB9, contest 0xBA, slaughter 0xCB, deliver-ring 0xCC.
//   BFME2 0x81C5F6: enter 0xAF, contest 0xB0, slaughter 0xC1, deliver-ring 0xC2.
// The functions are tier B same-shape; their distinct return values are the
// edition divergence consumed by pickAndPlayUnitVoiceResponse (RW 0x8DEDBB,
// BFME2 0x8DAAFD). BFME1 has no GameEdition value and keeps the RotWK-era
// behavior used by its existing runtime path.
#pragma once

#include "Common/GameEdition.h"

#include <initializer_list>
#include <optional>

namespace AudioEditionRules
{
enum class EnterKind
{
	Enter,
	Contest,
	Slaughter,
	DeliverRing
};

constexpr int enterMessageId(GameEdition edition, EnterKind kind)
{
	if (edition == GameEdition::BFME2_106)
	{
		switch (kind)
		{
		case EnterKind::Enter:
			return 0xAF;
		case EnterKind::Contest:
			return 0xB0;
		case EnterKind::Slaughter:
			return 0xC1;
		case EnterKind::DeliverRing:
			return 0xC2;
		}
	}
	switch (kind)
	{
	case EnterKind::Enter:
		return 0xB9;
	case EnterKind::Contest:
		return 0xBA;
	case EnterKind::Slaughter:
		return 0xCB;
	case EnterKind::DeliverRing:
		return 0xCC;
	}
	return 0;
}

inline std::optional<EnterKind> enterKind(GameEdition edition, int id)
{
	for (const EnterKind kind : { EnterKind::Enter, EnterKind::Contest, EnterKind::Slaughter, EnterKind::DeliverRing })
	{
		if (enterMessageId(edition, kind) == id)
		{
			return kind;
		}
	}
	return std::nullopt;
}

// BFME1 is not represented by GameEdition and currently runs the Original
// RotWK rules. Preserve that routing when callers have only statedEdition().
inline int enterMessageId(std::optional<GameEdition> edition, EnterKind kind)
{
	return enterMessageId(edition.value_or(GameEdition::RotWK201), kind);
}

// RW 0x461A83 keeps a sound-effect loop request queued when its due-time
// play check refuses it, rolls its per-file delay, then checks again later.
// BFME2 1.06 0x46236D drops that refused request. BFME1 has no GameEdition
// value and retains the legacy RotWK-era request behavior.
constexpr bool retryUnplayableLoop(std::optional<GameEdition> edition)
{
	return edition != GameEdition::BFME2_106;
}
} // namespace AudioEditionRules
