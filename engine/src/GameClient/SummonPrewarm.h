// OpenBFME. GPL-3.0.
#pragma once

#include "Common/AsciiString.h"
#include "Common/ModelState.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DModelDraw.h"

// A creation list can request JUST_BUILT before the normal draw state
// (ObjectCreationList.cpp). Resolve it without creating a simulation object.
template <class Visit>
bool visitSummonModels(const W3DModelDrawModuleData &draw, bool justBuilt, const Visit &visit)
{
	auto firstModel = [&](const ModelConditionInfo *state) {
		if (!state) return false;
		for (const auto &name : state->modelNames)
		{
			if (name.empty() || AsciiStringUtil::compareNoCase(name, "None") == 0) continue;
			visit(name, state->textures);
			return true;
		}
		return false;
	};
	ModelConditionFlags flags;
	const auto *normal = draw.findBestInfo(flags);
	const bool visible = firstModel(normal);
	if (!justBuilt) return visible;
	static const int bit = ModelCondition::indexOf("JUST_BUILT");
	if (bit < 0) return visible;
	flags.set((size_t)bit, true);
	const auto *initial = draw.findBestInfo(flags);
	if (initial && initial != normal && initial->conditions.test(bit)) firstModel(initial);
	// A temporary model does not make the settled state visible. Its
	// timed death list can still be the source of the actual summon.
	return visible;
}
