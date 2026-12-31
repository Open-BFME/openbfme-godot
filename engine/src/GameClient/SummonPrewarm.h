// OpenBFME. GPL-3.0.
#pragma once

#include "Common/AsciiString.h"
#include "Common/ModelState.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DModelDraw.h"

// Summoned heroes can unpack with their hero weapon set, then pack
// with HERO active. Ignore unrelated movement, attack and idle states.
inline bool summonActivationAnimation(const AnimationStateInfo &state)
{
	static const int weapon = ModelCondition::indexOf("WEAPONSET_HERO_MODE");
	static const int hero = ModelCondition::indexOf("HERO");
	static const int unpack = ModelCondition::indexOf("UNPACKING");
	static const int pack = ModelCondition::indexOf("PACKING");
	auto has = [&](int bit) { return bit >= 0 && state.conditions.test(bit); };
	return (has(weapon) && has(unpack)) || (has(hero) && has(pack));
}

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
			visit(name, *state);
			return true;
		}
		return false;
	};
	ModelConditionFlags flags;
	const auto *normal = draw.findBestInfo(flags);
	const bool visible = firstModel(normal);
	// A summoned hero may switch to a different skin on first activation.
	// Only warm an explicit HERO match. Keep the normal visibility result
	// for following creation lists through invisible intermediaries.
	static const int hero = ModelCondition::indexOf("HERO");
	if (visible && hero >= 0)
	{
		ModelConditionFlags active;
		active.set((size_t)hero, true);
		const auto *alternate = draw.findBestInfo(active);
		if (alternate && alternate != normal && alternate->conditions.test(hero)) firstModel(alternate);
	}
	if (!justBuilt) return visible;
	static const int bit = ModelCondition::indexOf("JUST_BUILT");
	if (bit < 0) return visible;
	flags.set((size_t)bit, true);
	const auto *initial = draw.findBestInfo(flags);
	if (initial && initial != normal && initial->conditions.test(bit)) firstModel(initial);
	// Timed castle unpack replaces JUST_BUILT with BASE_BUILD before
	// clearing it. Even when the mesh matches, its attachments can differ.
	static const int baseBuild = ModelCondition::indexOf("BASE_BUILD");
	if (baseBuild >= 0)
	{
		ModelConditionFlags building;
		building.set((size_t)baseBuild, true);
		const auto *state = draw.findBestInfo(building);
		if (state && state != initial && state != normal && state->conditions.test(baseBuild)) firstModel(state);
	}
	// A temporary model does not make the settled state visible. Its
	// timed death list can still be the source of the actual summon.
	return visible;
}
