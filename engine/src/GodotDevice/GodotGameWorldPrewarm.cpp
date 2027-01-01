// OpenBFME. GPL-3.0.
// See GodotDevice/GodotGameWorld.h.
//
// Client-side model prewarm. This translation unit is
// excluded from the simulation audit (tools/sim/sim_policy.json): it builds W3D
// models/textures/materials and keeps them in the draw cache, reads the logic's
// templates and objects, and never writes simulation state. It uses wall-clock
// timing for load reports and wave pacing, which is presentation-only.

#include "GodotDevice/GodotGameWorld.h"
#include "GodotDevice/GodotPrewarmPolicy.h"
#include "GodotDevice/GodotFXPlayer.h"
#include "GodotDevice/GodotRetailFileSystem.h"
#include "GodotDevice/GodotShaderWarmup.h"
#include "GodotDevice/GodotTiming.h"
#include "GodotDevice/GodotW3DInstancer.h"

#include "Common/ArchiveFileSystem.h"
#include "Common/AsciiString.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/PlayerTemplate.h"
#include "Common/SpecialPower.h"
#include "GameClient/SummonPrewarm.h"
#include "GameClient/SpellPrewarm.h"
#include "GameClient/SummonDependencies.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameClient/CameraSettings.h"
#include "GameClient/ConstructionLighting.h"
#include "GameClient/LiveFX.h"
#include "GameClient/ControlBarCommands.h"
#include "GameClient/MapUtil.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DModelDraw.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DTreeDraw.h"
#include "Common/Thing/KindOfTokens.h"
#include "GameLogic/Module/CombatModules.h"
#include "GameLogic/Module/HordeContain.h"
#include "GameLogic/Module/SpawnBehavior.h"
#include "GameLogic/Module/SpecialPowerModules.h"
#include "GameLogic/Module/SpellBookPowers.h"
#include "GameLogic/ObjectCreationList.h"
#include "GameLogic/Object/Contain/HordeContainBehaviorData.h"
#include "GameLogic/Module/TransportContain.h"
#include "GameLogic/Object/Object.h"

#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/object.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_int64_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <array>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace godot
{

namespace
{
String toGodot(const std::string &s)
{
	return String::utf8(s.c_str(), (int64_t)s.size());
}

std::string toNative(const String &s)
{
	CharString utf8 = s.utf8();
	return std::string(utf8.get_data(), (size_t)utf8.length());
}

std::string houseOptions(const HouseColorParams &p)
{
	char opt[96];
	std::snprintf(opt, sizeof(opt), "#%d&%d&%d&%d", p.kind, (int)p.colors[0], (int)p.colors[1], (int)p.colors[2]);
	return opt;
}

// the live animated path's key: "#<model>#<kind>&<c0>&<c1>&<c2><swap suffix>"
std::string animatedColoredKey(const std::string &model, const std::vector<TextureSwap> &swaps, const HouseColorParams &p)
{
	return "#" + model + houseOptions(p) + W3DInstancer::Texture_Swap_Suffix(swaps);
}

// the live static path's key: "<model><swap suffix>#palette&<kind>&<c0>&<c1>&<c2>"
std::string staticColoredKey(const std::string &model, const std::vector<TextureSwap> &swaps, const HouseColorParams &p)
{
	return model + W3DInstancer::Texture_Swap_Suffix(swaps) + "#palette&" + std::to_string(p.kind) + "&" + std::to_string(p.colors[0]) + "&" +
		std::to_string(p.colors[1]) + "&" + std::to_string(p.colors[2]);
}

std::string prewarmJobKey(const std::string &model, const std::vector<TextureSwap> &swaps, const HouseColorParams &color)
{
	return color.kind > 0 ? staticColoredKey(model, swaps, color) : model + W3DInstancer::Texture_Swap_Suffix(swaps);
}

// InGameSpellBookModel reads the current cast bar. A book can inherit
// modules for powers that this faction never offers.
bool offersPower(const CommandSet *bar, const SpecialPowerTemplate *power)
{
	if (!bar || !TheSpecialPowerStore) return false;
	for (int i = 0; i < CommandSet::MAX_BUTTONS; ++i)
	{
		const auto *button = bar->getCommandButton(i);
		if (button && !button->m_specialPowerName.empty()
			&& TheSpecialPowerStore->findSpecialPowerTemplate(button->m_specialPowerName) == power) return true;
	}
	return false;
}

// Inspect names without rolling the list or instantiating any objects.
template <typename Visit>
void visitCreatedObjects(const std::string &listName, const Visit &visit)
{
	const auto *list = TheObjectCreationListStore->findObjectCreationList(listName);
	if (!list) return;
	for (const auto &entry : list->nuggets())
	{
		if (entry.kind != OCLNugget::CREATE_OBJECT) continue;
		for (const auto &name : entry.objectNames) visit(name, entry.useJustBuiltFlag);
	}
}

double nowMs()
{
	return timing::nowMs();
}

template <typename ModelCache>
bool warmVariant(W3DInstancer &dyn, const std::string &model, const std::vector<TextureSwap> &swaps,
	const HouseColorParams &color, ModelCache &models, const std::string &lighting = {}, bool blend = false, const std::string *floorKey = nullptr)
{
	if (floorKey) dyn.Set_Build_Floor(true);
	if (!lighting.empty()) dyn.Set_Build_Lighting(lighting);
	if (!swaps.empty())
	{
		dyn.Set_Build_Texture_Swaps(swaps, blend); // taken by the add below (stop S-5015)
	}
	int64_t id = -1;
	if (color.kind > 0)
	{
		PackedInt64Array palette;
		for (int i = 0; i < 3; ++i)
		{
			palette.push_back((int64_t)color.colors[i]);
		}
		id = dyn.add_model_colored(toGodot(model), color.kind, palette);
	}
	else
	{
		id = dyn.add_model(toGodot(model));
	}
	if (id >= 0)
	{
		if (floorKey)
		{
			models[*floorKey] = id;
			return true;
		}
		const std::string suffix = (blend ? "|spell-snow" : "") + ConstructionLighting::suffix(lighting);
		if (color.kind > 0)
		{
			models[animatedColoredKey(model, swaps, color) + suffix] = id;
			models[staticColoredKey(model, swaps, color) + suffix] = id;
		}
		else
		{
			models[model + W3DInstancer::Texture_Swap_Suffix(swaps) + suffix] = id;
		}
		return true;
	}
	return false;
}

W3DInstancer *instancerOf(uint64_t id)
{
	if (id == 0 || !UtilityFunctions::is_instance_id_valid(id))
	{
		return nullptr;
	}
	return Object::cast_to<W3DInstancer>(UtilityFunctions::instance_from_id(id));
}
} // namespace

// The models worth drawing in lighter versions: a horde's members come by the hundred, and StaticModelLODMode is the data's word that a draw module's
// models have M and L files. A hero, a monster or a building stays the full model at every size.
std::set<std::string> GameWorld::levelModels() const
{
	std::set<std::string> names;
	if (!m_world)
	{
		return names;
	}
	const auto worldContext = m_world->enterContext();
	for (const ThingTemplate *tt : m_world->things().templates())
	{
		for (const ThingTemplate::Nugget &n : tt->getFinalOverride()->drawModules().nuggets())
		{
			const W3DHordeModelDrawModuleData *draw = dynamic_cast<const W3DHordeModelDrawModuleData *>(n.data.get());
			if (!draw || !draw->m_staticModelLODMode)
			{
				continue;
			}
			for (const ModelConditionInfo &state : draw->m_conditionStates)
			{
				for (const std::string &name : state.modelNames)
				{
					names.insert(AsciiStringUtil::lowered(name));
				}
			}
		}
	}
	return names;
}

void GameWorld::prewarm_match_models(W3DInstancer &dyn, Dictionary &timings, const LoadWork &work, bool warmView)
{
	// Lane PERF-4 (owner report 2026-11-10: the first Uruk / the first build flag stutters). The models are built exactly as the live
	// drawables ask for them (the same instancer, house colours already enabled) and kept under their plain, lower-cased key in
	// `m_dynamicModels` with no instance: nothing draws, and the first drawable that needs one reuses it instead of paying the W3D,
	// texture and material build at the moment the unit appears or the building is placed.
	const double t0 = nowMs();
	timings["model_preload_ms"] = 0.0;
	m_warmModels.clear();
	if (std::getenv("OPENBFME_NO_MODEL_PRELOAD") != nullptr)
	{
		return; // A/B and profile runs can keep the old first-use cost
	}
	const DisplayServer *display = DisplayServer::get_singleton();
	if (display && display->get_name() == String("headless"))
	{
		return; // a headless game draws nothing: building its models would only slow the run down
	}
	if (!m_game || !m_world)
	{
		return;
	}
	const auto worldContext = m_world->enterContext(); // commands() / the templates read this world's stores
	// The live draw path asks for a coloured model when m_houseColors is on and the owner colour is nonzero (Render_House_Color_Params
	// kind 1). Prewarm the distinct player colours too; the local player's colour goes first so its initial pass and first waves cover
	// the units the player sees and builds first.
	std::vector<HouseColorParams> colors;
	auto ownerColor = [&](const ::Player *owner) {
		HouseColorParams color;
		if (m_houseColors && owner && owner->hasTeamColor())
		{
			const auto argb = m_game->logic().settings().night ? owner->getPlayerNightColor() : owner->getPlayerColor();
			color = Render_House_Color_Params(argb, 0, nullptr);
		}
		return color;
	};
	HouseColorParams localColor;
	if (m_houseColors)
	{
		auto addColor = [&](const HouseColorParams &p) {
			if (p.kind <= 0)
			{
				return;
			}
			for (const HouseColorParams &q : colors)
			{
				if (q.kind == p.kind && q.colors[0] == p.colors[0] && q.colors[1] == p.colors[1] && q.colors[2] == p.colors[2])
				{
					return;
				}
			}
			colors.push_back(p);
		};
		if (const ::Player *local = m_game->players().getLocalPlayer())
		{
			localColor = ownerColor(local);
			addColor(localColor);
		}
		for (int i = 0; i < m_game->players().getPlayerCount(); ++i)
		{
			const ::Player *player = m_game->players().getNthPlayer(i);
			if (player && !player->isObserver())
			{
				addColor(ownerColor(player));
			}
		}
	}
	// A recursive command-set walk reaches whole factions, including late-game
	// upgrades. Identify the opening roster before walking it, so a template
	// reached via another player's build list cannot lose its live priority.
	auto visitBuilds = [&](const ThingTemplate *tt, const auto &visit, const ::Object *live = nullptr) {
		std::string commandSet;
		if (live)
		{
			commandSet = live->getCommandSetName();
		}
		else if (const FieldValue *v = tt->findField("CommandSet"))
		{
			if (const std::string *name = std::get_if<std::string>(v))
			{
				commandSet = *name;
			}
		}
		if (!commandSet.empty())
		{
			if (const CommandSet *set = m_world->commands().findCommandSet(commandSet))
			{
				for (int i = 0; i < CommandSet::slotCapacity(); ++i)
				{
					if (const CommandButton *button = set->getCommandButton(i))
					{
						if (const ThingTemplate *built = button->getThingTemplate())
						{
							visit(built, button->m_command);
						}
					}
				}
			}
		}
	};
	// First construction orders can arrive together for several AI players.
	// Use only the actual owner's palette for each starting builder's choices.
	SpellPrewarm resources;
	std::map<std::string, PrewarmJob> buildings;
	auto addBuilding = [&](const ThingTemplate &building, const HouseColorParams &color) {
		for (const auto &n : building.getFinalOverride()->drawModules().nuggets())
		{
			const auto *draw = dynamic_cast<const W3DModelDrawModuleData *>(n.data.get());
			if (!draw) continue;
			auto addState = [&](const ModelConditionInfo *state) {
				if (!state) return;
				for (const auto &bone : state->particleSysBones) SpellPrewarm::add(resources.particles, bone.systemName);
				for (const auto &name : state->modelNames)
				{
					if (name.empty() || AsciiStringUtil::compareNoCase(name, "None") == 0) continue;
					const auto model = AsciiStringUtil::lowered(name);
					const std::string lighting = current_profile() == SimulationProfile::Uber
						? ConstructionLighting::settledModel(*draw, state) : std::string();
					buildings.emplace(prewarmJobKey(model, state->textures, color) + ConstructionLighting::suffix(lighting),
						PrewarmJob{ model, state->textures, color, lighting });
				}
			};
			// Use the same combinations that turn on the building's draw
			// states. A single active bit misses a state requiring both bits.
			static const int snow = ModelCondition::indexOf("SNOW");
			static const int initial = ModelCondition::indexOf("JUST_BUILT");
			static const int awaiting = ModelCondition::indexOf("AWAITING_CONSTRUCTION");
			static const int active = ModelCondition::indexOf("ACTIVELY_BEING_CONSTRUCTED");
			static const int partial = ModelCondition::indexOf("PARTIALLY_CONSTRUCTED");
			ModelConditionFlags weather;
			if (m_streakWeather == 1) weather.set(snow, true);
			addState(draw->findBestInfo(weather));
			for (const int bit : { initial, awaiting, active })
			{
				if (bit == initial && current_profile() != SimulationProfile::Uber) continue;
				auto flags = weather;
				flags.set(bit, true);
				addState(draw->findBestInfo(flags));
				if (bit == active)
				{
					flags.set(partial, true);
					addState(draw->findBestInfo(flags));
				}
			}
			for (const auto &anim : draw->m_animationStates)
			{
				if (!anim.conditions.test(initial) && !anim.conditions.test(awaiting) &&
					!anim.conditions.test(active) && !anim.conditions.test(partial)) continue;
				SpellPrewarm::add(resources.effects, anim.enteringStateFX);
				for (const auto &bone : anim.particleSysBones) SpellPrewarm::add(resources.particles, bone.systemName);
			}
		}
	};
	// Lairs create their first units after the initial snapshot. A cache miss
	// in refresh_views would decode and upload them during the opening frames,
	// even when the lair is outside the camera. Use the spawner's actual team.
	std::map<std::string, PrewarmJob> spawns;

	PackedStringArray missingDependencies;
	std::map<std::string, ShaderWarmupModel> activations;
	std::set<std::string> snowVariants, floorKeys;
	const bool spellSnow = m_game->logic().uber() && !m_game->logic().settings().snowy;
	static const int snowBit = ModelCondition::indexOf("SNOW");
	auto warmPass = [&](const std::string &model, const std::vector<TextureSwap> &swaps, const HouseColorParams &color, bool structure) {
		auto &entry = activations[prewarmJobKey(model, swaps, color) + (structure ? "|mark" : "|color")];
		entry.occluder = structure;
		entry.name = model;
		entry.swaps = swaps;
		entry.colored = color.kind > 0;
	};
	// Starting structures and the local builder's menu share the same
	// material paths. Only build the palette of the actual owner.
	auto prepareSnow = [&](const ThingTemplate *tt, const HouseColorParams &color) {
		ModelConditionFlags flags;
		flags.set(snowBit, true);
		for (const auto &module : tt->getFinalOverride()->drawModules().nuggets())
		{
			if (const auto *floor = dynamic_cast<const W3DFloorDrawModuleData *>(module.data.get()))
			{
				const auto model = AsciiStringUtil::lowered(floor->m_modelName);
				if (model.empty() || model == "none") continue;
				for (const auto &weather : floor->m_weatherTextures)
				{
					if (weather.first != 1) continue;
					const std::vector<TextureSwap> swaps{ TextureSwap("*", weather.second) };
					const auto key = prewarmJobKey(model + W3DInstancer::Texture_Swap_Suffix(swaps) + "#floor", {}, color) + "|spell-snow";
					if (!snowVariants.insert(key).second) break;
					floorKeys.insert(key);
					spawns.emplace(key, PrewarmJob{ model, swaps, color });
					auto &pass = activations[key + "|mark"];
					pass.name = model;
					pass.swaps = swaps;
					pass.floor = true;
					pass.colored = color.kind > 0;
					pass.blendSource = true;
					break;
				}
				continue;
			}
			const auto *draw = dynamic_cast<const W3DModelDrawModuleData *>(module.data.get());
			const auto *state = draw ? draw->findBestInfo(flags) : nullptr;
			if (!state || !state->conditions.test(snowBit) || state->textures.empty()) continue;
			for (const auto &name : state->modelNames)
			{
				const auto model = AsciiStringUtil::lowered(name);
				if (model.empty() || model == "none") continue;
				const auto key = prewarmJobKey(model, state->textures, color) + "|spell-snow";
				if (!snowVariants.insert(key).second) continue;
				spawns.emplace(prewarmJobKey(model, state->textures, color), PrewarmJob{ model, state->textures, color });
				warmPass(model, state->textures, color, true);
				spawns.emplace(key, PrewarmJob{ model, state->textures, color });
				auto &pass = activations[key + "|mark"];
				pass.name = model;
				pass.swaps = state->textures;
				pass.occluder = true;
				pass.colored = color.kind > 0;
				pass.blendSource = true;
			}
		}
	};
	auto preparePlacement = [&](const ThingTemplate &building, const HouseColorParams &color, bool cursorNeeded) {
		if (spellSnow) prepareSnow(&building, color);
		static const int cursor = ModelCondition::indexOf("BUILD_PLACEMENT_CURSOR");
		ModelConditionFlags flags;
		flags.set(cursor, true);
		for (const auto &n : building.getFinalOverride()->drawModules().nuggets())
		{
			if (const auto *floor = dynamic_cast<const W3DFloorDrawModuleData *>(n.data.get()))
			{
				const auto model = AsciiStringUtil::lowered(floor->m_modelName);
				if (model.empty() || model == "none") continue;
				std::vector<TextureSwap> swaps;
				for (const auto &weather : floor->m_weatherTextures)
				{
					if (weather.first != m_streakWeather) continue;
					swaps.emplace_back("*", weather.second);
					break;
				}
				const auto key = prewarmJobKey(model + W3DInstancer::Texture_Swap_Suffix(swaps) + "#floor", {}, color);
				floorKeys.insert(key);
				spawns.emplace(key, PrewarmJob{ model, swaps, color });
				auto &pass = activations[key + "|floor"];
				pass.name = model;
				pass.swaps = swaps;
				pass.floor = true;
				pass.colored = color.kind > 0;
				continue;
			}
			if (!cursorNeeded) continue;
			const auto *draw = dynamic_cast<const W3DModelDrawModuleData *>(n.data.get());
			const auto *state = draw ? draw->findBestInfo(flags) : nullptr;
			if (!state) continue;
			for (const auto &name : state->modelNames)
			{
				const auto model = AsciiStringUtil::lowered(name);
				if (model.empty() || model == "none") continue;
				// The illegal red tint is an instance uniform on this same shader.
				auto &pass = activations[model + "|placement"];
				pass.name = model;
				pass.placement = true;
				pass.occluder = true;
			}
		}
	};
	std::map<std::string, std::set<std::string>> activationClips;
	std::set<const ThingTemplate *> starting, firstBuild, localBuild, firstTroops;
	std::set<std::pair<const ThingTemplate *, bool>> placements;
	const ::Player *localPlayer = m_game->players().getLocalPlayer();
	for (const ::Object *o = m_game->logic().getFirstObject(); o; o = o->getNextObject())
	{
		const ThingTemplate *tt = o->getTemplate();
		if (warmView)
		{
			for (const auto &module : o->modules())
			{
				const auto *spawn = dynamic_cast<const SpawnBehavior *>(module.get());
				if (!spawn || !spawn->isSpawnerActive()) continue;
				const auto &data = *spawn->data();
				if (data.m_spawnNumber <= 0 || (data.m_activationMask.any() && !spawn->isAlreadyUpgraded())) continue;
				const auto color = ownerColor(o->getControllingPlayer());
				const size_t count = std::min((size_t)data.m_spawnNumber, data.m_spawnTemplateNames.size());
				for (size_t i = 0; i < count; ++i)
				{
					const auto &name = data.m_spawnTemplateNames[i];
					const auto model = AsciiStringUtil::lowered(toNative(get_template_model(toGodot(name))));
					if (model.empty() || model == "none") continue;
					spawns.emplace(prewarmJobKey(model, {}, color), PrewarmJob{ model, {}, color });
				}
			}
		}
		if (spellSnow && tt && o->getControllingPlayer() && o->isKindOfName("STRUCTURE"))
			prepareSnow(tt, ownerColor(o->getControllingPlayer()));
		if (warmView && tt && o->getControllingPlayer())
		{
			const auto *owner = o->getControllingPlayer();
			// The opening view covers intact keeps only. A collapse swaps the
			// whole structure, including secondary draw modules such as gates.
			if (o->isKindOfName("CASTLE_KEEP"))
			{
				const auto color = ownerColor(owner);
				static const int rubble = ModelCondition::indexOf("RUBBLE");
				ModelConditionFlags flags;
				flags.set(rubble, true);
				for (const auto &module : tt->getFinalOverride()->drawModules().nuggets())
				{
					const auto *draw = dynamic_cast<const W3DModelDrawModuleData *>(module.data.get());
					const auto *state = draw ? draw->findBestInfo(flags) : nullptr;
					if (!state || !state->conditions.test(rubble)) continue;
					for (const auto &name : state->modelNames)
					{
						const auto model = AsciiStringUtil::lowered(name);
						if (model.empty() || model == "none") continue;
						const auto key = prewarmJobKey(model, state->textures, color);
						spawns.emplace(key, PrewarmJob{ model, state->textures, color });
						warmPass(model, state->textures, color, true);
					}
				}
			}
			// Read the local cast bar as InGameSpellBookModel does. Inherited
			// spell books can contain modules that this faction never offers.
			// Keep other players limited to the affordable opening choices.
			if (TheObjectCreationListStore && o->isKindOfName("SPELL_BOOK"))
			{
				const auto &science = owner->science();
				const auto color = ownerColor(owner);
				const CommandSet *bar = owner == localPlayer ? m_world->commands().findCommandSet(o->getCommandSetName()) : nullptr;
				std::set<std::pair<std::string, bool>> visited;
				auto prepare = [&](const ThingTemplate &thing, bool justBuilt, bool localCast) {
					bool structure = false, unit = false;
					if (localCast)
					{
						if (!visited.emplace(thing.getName(), justBuilt).second) return;
						// Match the static eligibility in RTS3DSceneOcclusion. The
						// renderer still decides visibility and assigns the slot.
						std::array<std::uint32_t, 7> mask{};
						std::string kindError;
						KindOfTokens::parseTemplate(thing, mask, kindError);
						if (!kindError.empty()) missingDependencies.push_back(toGodot(thing.getName() + ": " + kindError));
						auto has = [&](const char *kind) {
							const int bit = KindOfTokens::indexOf(kind);
							return bit >= 0 && (mask[(size_t)bit / 32] >> (bit % 32) & 1u) != 0;
						};
						structure = has("STRUCTURE") && !has("NONOCCLUDING");
						unit = !has("IGNORED_IN_GUI") && !has("INERT") && (has("INFANTRY") || has("MONSTER") || has("MACHINE") || has("CAVALRY"));
						for (const auto &module : thing.behaviorModules().nuggets())
						{
							if (const auto *fire = dynamic_cast<const FireWeaponUpdateModuleData *>(module.data.get()))
								resources.collect(*fire);
						}
					}
					for (const auto &n : thing.drawModules().nuggets())
					{
						const auto *draw = dynamic_cast<const W3DModelDrawModuleData *>(n.data.get());
						if (!draw) continue;
						auto attachments = [&](const ModelConditionInfo *state) {
							if (!localCast || !state) return;
							for (const auto &bone : state->particleSysBones) SpellPrewarm::add(resources.particles, bone.systemName);
						};
						// Invisible sunbeams and seed effects can still emit particles.
						if (localCast) attachments(draw->findBestInfo(ModelConditionFlags{}));
						auto lightingFor = [&](const ModelConditionInfo &state) {
							return justBuilt && current_profile() == SimulationProfile::Uber
								? ConstructionLighting::settledModel(*draw, &state) : std::string();
						};
						const bool hasModel = visitSummonModels(*draw, justBuilt, [&](const std::string &modelName, const ModelConditionInfo &state) {
							const auto model = AsciiStringUtil::lowered(modelName);
							const auto &swaps = state.textures;
							static const int hero = ModelCondition::indexOf("HERO");
							const bool activation = localCast && (structure || unit || (hero >= 0 && state.conditions.test(hero)));
							if (activation)
							{
								// The opening camera never sees summoned models.
								warmPass(model, swaps, color, structure);
							}
							attachments(&state);
							const auto lighting = lightingFor(state);
							spawns.emplace(prewarmJobKey(model, swaps, color) + ConstructionLighting::suffix(lighting), PrewarmJob{ model, swaps, color, lighting });
						});
						if (localCast && hasModel)
						{
							for (const auto &anim : draw->m_animationStates)
							{
								static const int initial = ModelCondition::indexOf("JUST_BUILT");
								static const int building = ModelCondition::indexOf("BASE_BUILD");
								static const int dying = ModelCondition::indexOf("DYING");
								if (!summonActivationAnimation(anim) && !(justBuilt && initial >= 0 && anim.conditions.test(initial))
									&& !(justBuilt && building >= 0 && anim.conditions.test(building))
									&& !(dying >= 0 && anim.conditions.test(dying)) && anim.kind != AnimationStateInfo::KIND_IDLE) continue;
								SpellPrewarm::add(resources.effects, anim.enteringStateFX);
								for (const auto &bone : anim.particleSysBones) SpellPrewarm::add(resources.particles, bone.systemName);
								const auto *state = draw->findBestInfo(anim.conditions);
								if (!state || state->modelNames.empty()) continue;
								const auto key = prewarmJobKey(AsciiStringUtil::lowered(state->modelNames.front()), state->textures, color)
									+ ConstructionLighting::suffix(lightingFor(*state));
								for (const auto &clip : anim.animations)
								{
									if (!clip.clipName().empty()) activationClips[key].insert(clip.clipName());
								}
							}
						}
						// Local attachments may live on a second draw module.
						if (!localCast && !justBuilt && hasModel) break;
					}
				};
				for (const auto &module : o->modules())
				{
					const auto *power = dynamic_cast<const SpecialPowerModule *>(module.get());
					if (!power || !power->getSpecialPowerTemplate()) continue;
					const auto *special = power->getSpecialPowerTemplate();
					if (offersPower(bar, special))
					{
						resources.collect(*power->spData());
						continue;
					}
					const auto *ocl = dynamic_cast<const OCLSpecialPower *>(power);
					const auto *land = dynamic_cast<const TaintSpecialPower *>(power);
					const auto *wood = dynamic_cast<const ElvenWoodSpecialPower *>(power);
					if (!ocl && !land && !wood) continue;
					const auto &required = special->getRequiredSciences();
					if (!std::all_of(required.begin(), required.end(), [&](ScienceType st) {
						return science.hasScience(st) || science.isCapableOfPurchasingScience(st);
					})) continue;
					const auto &list = ocl ? ocl->data()->m_ocl : land ? land->data()->m_taintOCL : wood->data()->m_elvenWoodOCL;
					if (!list.empty()) visitCreatedObjects(list, [&](const std::string &name, bool built) {
						if (const auto *thing = m_world->things().findTemplate(name)) prepare(*thing->getFinalOverride(), built, false);
					});
				}
				if (bar)
				{
					std::set<std::pair<std::string, bool>> roots;
					for (const auto &name : resources.roots) roots.emplace(name, false);
					for (const auto &list : resources.creations)
					{
						if (!TheObjectCreationListStore->findObjectCreationList(list)) missingDependencies.push_back(toGodot(list));
						visitCreatedObjects(list, [&](const std::string &name, bool built) { roots.emplace(name, built); });
					}
					// Keep speculative .bse reads out of the live simulation's
					// layout cache and error history.
					CastleTemplateStore layouts;
					if (m_fs.is_valid() && m_fs->archive_fs())
						layouts.setLoader(CastleTemplateStore::fileSystemLoader(*m_fs->archive_fs()));
					for (const auto &[name, built] : roots)
					{
						const bool complete = visitSummonDependencies(m_world->things(), *TheObjectCreationListStore, name, built,
							[&](const ThingTemplate &thing, bool initial) { prepare(thing, initial, true); },
							[&](const std::string &fx) { SpellPrewarm::add(resources.effects, fx); }, &layouts, owner->getSide());
						if (!complete) missingDependencies.push_back(toGodot(name));
					}
					resources.creations.clear();
					resources.roots.clear();
				}
			}
			visitBuilds(tt, [&](const ThingTemplate *built, int command) {
				if (owner == localPlayer) localBuild.insert(built);
				const bool cursor = command == GUI_COMMAND_DOZER_CONSTRUCT;
				if (!cursor && command != GUI_COMMAND_FOUNDATION_CONSTRUCT) return;
				if (owner == localPlayer && placements.emplace(built, cursor).second)
					preparePlacement(*built, ownerColor(owner), cursor);
				// A blizzard reaches other players' construction choices too.
				// Prepare their winter variants in the actual owner's colours
				// before a camera pan reveals a newly built structure.
				if (spellSnow && owner != localPlayer)
					prepareSnow(built, ownerColor(owner));
				addBuilding(*built, ownerColor(owner));
			}, o);
		}
		if (tt && starting.insert(tt).second)
		{
			visitBuilds(tt, [&](const ThingTemplate *built, int) { firstBuild.insert(built); });
		}
	}
	auto visitPayload = [&](const ThingTemplate *tt, const auto &visit) {
		// a horde's default model is only its marker; the visible soldiers are its HordeContain payload members
		for (const ThingTemplate::Nugget &n : tt->getFinalOverride()->behaviorModules().nuggets())
		{
			if (const HordeContainBehaviorData *behavior = dynamic_cast<const HordeContainBehaviorData *>(n.data.get()))
			{
				const HordeContainModuleData *horde = &behavior->horde;
				for (const InitialPayloadEntry &entry : horde->m_transport.m_initialPayload)
				{
					if (const ThingTemplate *member = m_world->things().findTemplate(entry.name))
					{
						visit(member);
					}
				}
				// owner report 2026-11-13: the banner carrier is spawned at runtime (BannerCarriersAllowed), so its model was built on the first
				// appearance and the carrier took seconds to show. Preload the banner template with its horde.
				for (const std::string &bannerName : horde->m_bannerCarriersAllowed)
				{
					if (const ThingTemplate *banner = m_world->things().findTemplate(bannerName))
					{
						visit(banner);
					}
				}
			}
		}
	};
	// PERF-4: keep the entire production chain's unit defaults, without
	// promoting all its upgrades, damage states or placement previews.
	auto production = warmView ? localBuild : firstBuild;
	std::set<std::string> seenTemplates;
	std::set<std::string> models; // lower-cased W3D names, the m_dynamicModels key
	std::set<std::string> deferredDefaults;
	std::set<std::string> remainingSeen; // the other model-condition states, for the time waves
	std::vector<PrewarmJob> remaining;   // in encounter order (the local player's graph first)
	std::vector<std::pair<const ThingTemplate *, bool>> pending; // template, essential (a live object's states load now)
	// Collect opening shaders here. Scanning queued variants would decode their W3Ds synchronously.
	std::map<std::string, ShaderWarmupModel> warm;
	bool structure = false, wallTop = false; // the template being added
	auto addWarm = [&](const std::string &model, const std::vector<TextureSwap> &swaps, bool placement, bool floor = false) {
		if (warmView) return;
		ShaderWarmupModel &w = warm[model + W3DInstancer::Texture_Swap_Suffix(swaps) + (structure ? "|s" : "") + (floor ? "|floor" : "")];
		w.name = model;
		w.swaps = swaps;
		w.colored = m_houseColors;
		w.occluder = structure;
		w.placement = w.placement || placement;
		w.selection = w.selection || wallTop;
		w.floor = floor;
	};
	auto addModel = [&](const std::string &name) {
		if (!name.empty() && AsciiStringUtil::compareNoCase(name, "None") != 0)
		{
			addWarm(AsciiStringUtil::lowered(name), {}, false);
			models.insert(AsciiStringUtil::lowered(name));
		}
	};
	auto loadsEarly = [](const ModelConditionInfo &state) {
		// A building's first rubble/death look and its construction look are paid at the moment they first appear; a
		// time wave may not have reached them. Load them with the main pass (owner report 2026-11-11: the first
		// destruction of a building type stuttered).
		static const int rubble = ModelCondition::indexOf("RUBBLE");
		static const int die = ModelCondition::indexOf("DIE");
		static const int death = ModelCondition::indexOf("DEATH");
		static const int postCollapse = ModelCondition::indexOf("POST_COLLAPSE");
		static const int constructing = ModelCondition::indexOf("ACTIVELY_BEING_CONSTRUCTED");
		return (rubble >= 0 && state.conditions.test(rubble)) || (die >= 0 && state.conditions.test(die)) || (death >= 0 && state.conditions.test(death))
			|| (postCollapse >= 0 && state.conditions.test(postCollapse)) || (constructing >= 0 && state.conditions.test(constructing));
	};
	auto addRemaining = [&](const std::string &name, const std::vector<TextureSwap> &swaps, const std::string &lighting = {}) {
		if (!name.empty() && AsciiStringUtil::compareNoCase(name, "None") != 0)
		{
			const std::string model = AsciiStringUtil::lowered(name);
			auto push = [&](const HouseColorParams &color) {
				const PrewarmJob job{ model, swaps, color, lighting };
				if (remainingSeen.insert(prewarmJobKey(job.model, job.swaps, job.color) + ConstructionLighting::suffix(lighting)).second)
				{
					remaining.push_back(job);
				}
			};
			if (localColor.kind > 0)
			{
				push(localColor); // the local player's units / buildings first
			}
			push(HouseColorParams{}); // unowned / no-colour users keep the plain model
			for (const HouseColorParams &color : colors)
			{
				if (color.kind != localColor.kind || color.colors[0] != localColor.colors[0] || color.colors[1] != localColor.colors[1] ||
					color.colors[2] != localColor.colors[2])
				{
					push(color);
				}
			}
		}
	};
	std::function<void(const ThingTemplate *, bool)> addTemplate = [&](const ThingTemplate *tt, bool essential) {
		if (!tt || !seenTemplates.insert(tt->getName()).second)
		{
			return;
		}
		{
			// not through the logic (templateKindOf): it keeps a KindOf error of a template that the match may never use, which fails the load
			std::array<std::uint32_t, 7> mask {};
			std::string ignored; // the logic reports it at the template's first use
			KindOfTokens::parseTemplate(*tt->getFinalOverride(), mask, ignored);
			const auto kindOf = [&](const char *name) {
				const int bit = KindOfTokens::indexOf(name);
				return bit >= 0 && (mask[(size_t)bit / 32] >> (bit % 32) & 1u) != 0;
			};
			structure = kindOf("STRUCTURE");
			wallTop = kindOf("WALK_ON_TOP_OF_WALL"); // selectionDecalReceiver
		}
		const std::string defaultModel = toNative(get_template_model(toGodot(tt->getName())));
		essential = essential || starting.count(tt) != 0;
		// refresh_views builds every live object in its exact current state and colour.
		// Avoid making neutral and local copies of every enemy, prop, damage and upgrade
		// variant. Keep the local build menu's defaults and construction states ready.
		const bool opening = warmView ? localBuild.count(tt) != 0 : essential || firstBuild.count(tt) != 0;
		if (opening || (!structure && production.count(tt)))
		{
			addModel(defaultModel);
		}
		else if (!defaultModel.empty() && AsciiStringUtil::compareNoCase(defaultModel, "None") != 0)
		{
			deferredDefaults.insert(AsciiStringUtil::lowered(defaultModel));
			addRemaining(defaultModel, {});
		}
		const auto addGhost = [&](const std::string &name) { // the looks a building has while it follows the cursor
			if (opening && structure && !name.empty() && AsciiStringUtil::compareNoCase(name, "None") != 0)
			{
				addWarm(AsciiStringUtil::lowered(name), {}, true);
			}
		};
		addGhost(defaultModel);
		// every other model-condition state of the same template (upgrades, rubble, damage, ...), queued for a later wave
		for (const ThingTemplate::Nugget &n : tt->getFinalOverride()->drawModules().nuggets())
		{
			if (const W3DModelDrawModuleData *draw = dynamic_cast<const W3DModelDrawModuleData *>(n.data.get()))
			{
				for (const ModelConditionInfo &state : draw->m_conditionStates)
				{
					const std::string lighting = current_profile() == SimulationProfile::Uber
						? ConstructionLighting::settledModel(*draw, &state) : std::string();
					for (const std::string &name : state.modelNames)
					{
						if (!lighting.empty())
						{
							// The live JUST_BUILT path uses a distinct suffix, including
							// when the animation shares a mesh with another condition.
							if (essential || (opening && loadsEarly(state)))
							{
								const auto key = AsciiStringUtil::lowered(name);
								addWarm(key, state.textures, false);
								if (!m_dynamicModels.count(prewarmJobKey(key, state.textures, localColor) + ConstructionLighting::suffix(lighting)))
									warmVariant(dyn, key, state.textures, localColor, m_dynamicModels, lighting);
							}
							addRemaining(name, state.textures, lighting);
							continue;
						}
						if (!state.conditions.any())
						{
							addGhost(name);
						}
						if ((!warmView && essential) || (opening && loadsEarly(state)))
						{
							addModel(name); // a live object's states, or a building's destruction / construction look: load them now
						}
						else
						{
							addRemaining(name, {}); // a production / upgrade state: a later wave
						}
						if (!state.textures.empty())
						{
							if (essential) addWarm(AsciiStringUtil::lowered(name), state.textures, false);
							addRemaining(name, state.textures); // its `Texture = A B` variant (an upgrade / snow look)
						}
					}
				}
			}
			else if (const W3DFloorDrawModuleData *floor = dynamic_cast<const W3DFloorDrawModuleData *>(n.data.get()))
			{
				if (opening && !floor->m_modelName.empty())
				{
					addWarm(AsciiStringUtil::lowered(floor->m_modelName), {}, false, true); // the ground plate of a building
				}
			}
		}
		visitPayload(tt, [&](const ThingTemplate *child) { pending.push_back({ child, opening }); });
		// The HUD warms cursor models separately: PlacementGhostRenderer owns a separate per-icon W3DInstancer and does not read
		// m_dynamicModels, so a copy built in this instancer would never be reused by the ghost.
		visitBuilds(tt, [&](const ThingTemplate *built, int) { pending.push_back({ built, false }); });
	};
	// The match's live objects seed the graph: every player's starting fortress / units (local and enemies) and the map's
	// neutral creatures and lairs. Their CommandSets then give every buildable unit / building of those factions; the model
	// set is deduplicated, so factions that share troops pay for them once. The local player's graph goes first, so its
	// remaining states are the first waves.
	for (const ::Object *o = m_game->logic().getFirstObject(); o; o = o->getNextObject())
	{
		if (!localPlayer || o->getControllingPlayer() != localPlayer)
		{
			pending.push_back({ o->getTemplate(), true });
		}
	}
	for (int i = 0; i < m_game->players().getPlayerCount(); ++i)
	{
		const ::Player *player = m_game->players().getNthPlayer(i);
		if (!player || player->isObserver())
		{
			continue;
		}
		if (const PlayerTemplate *playerTemplate = player->getPlayerTemplate())
		{
			for (const std::string &name : playerTemplate->m_buildableHeroesMP)
			{
				if (const ThingTemplate *tt = m_world->things().findTemplate(name))
				{
					if (!warmView || player == localPlayer) production.insert(tt);
					pending.push_back({ tt, false });
				}
			}
		}
	}
	// The map's own objects and build lists: the neutral creatures, lairs and camp flags are not live objects at load time, so
	// a map script that reveals one would otherwise build its model (the CAPFLAG_SKN family has every faction's flag) during play.
	const LoadedMap &map = m_game->map();
	for (const MapObject &object : map.chunks.objects)
	{
		if (const ThingTemplate *tt = m_world->things().findTemplate(object.m_objectName))
		{
			pending.push_back({ tt, false });
		}
	}
	for (const SidesInfo &side : map.sides.sides)
	{
		for (const BuildListInfo &entry : side.buildList)
		{
			if (const ThingTemplate *tt = m_world->things().findTemplate(entry.templateName))
			{
				pending.push_back({ tt, false });
			}
		}
	}
	for (const FactionBuildList &buildList : map.sides.factionBuildLists)
	{
		for (const BuildListInfo &entry : buildList.entries)
		{
			if (const ThingTemplate *tt = m_world->things().findTemplate(entry.templateName))
			{
				pending.push_back({ tt, false });
			}
		}
	}
	// Pushed last, so the local player's graph is visited first by the LIFO walk: its remaining states lead the waves.
	if (localPlayer)
	{
		for (const ::Object *o = m_game->logic().getFirstObject(); o; o = o->getNextObject())
		{
			if (o->getControllingPlayer() == localPlayer)
			{
				pending.push_back({ o->getTemplate(), true });
			}
		}
	}
	prewarm::expandProduction(production, [&](const ThingTemplate *tt, const auto &visit) {
		visitBuilds(tt, [&](const ThingTemplate *built, auto...) { visit(built); });
		visitPayload(tt, visit);
	});
	while (!pending.empty())
	{
		const std::pair<const ThingTemplate *, bool> entry = pending.back();
		pending.pop_back();
		addTemplate(entry.first, entry.second);
	}
	// The initial models above were built plain; every player colour also needs its live key for the first spawn / first state.
	// The local colour is built in the load pass below. Other colours are candidates for the idle queue.
	for (const std::string &model : models)
	{
		for (const HouseColorParams &color : colors)
		{
			const PrewarmJob job{ model, {}, color };
			if (remainingSeen.insert(prewarmJobKey(job.model, job.swaps, job.color)).second)
			{
				remaining.push_back(job);
			}
		}
	}
	CameraSettings camera;
	std::string cameraError;
	if (m_fs.is_valid() && m_fs->archive_fs() && CameraSettings::load(*m_fs->archive_fs(), camera, &cameraError))
	{
		addModel(camera.moveHintName); // the in-game UI's move hint (retail SCMoveHint)
	}
	else if (m_fs.is_valid() && m_fs->archive_fs())
	{
		const String error = cameraError.empty() ? String("CameraSettings::load failed") : toGodot(cameraError);
		timings["camera_error"] = error;
		UtilityFunctions::push_warning("GAME model preload camera settings: ", error);
	}
	structure = wallTop = false;
	// Auras can affect any player's units, even outside the opening view. Build
	// each shared buff/debuff glow once, under the exact key syncBuffs uses.
	if (m_fxPlayer)
	{
		const double fxStart = nowMs();
		for (const auto &name : resources.weapons)
		{
			const auto *weapon = TheWeaponStore ? TheWeaponStore->findWeaponTemplate(name) : nullptr;
			if (weapon) resources.collect(*weapon);
			else missingDependencies.push_back(toGodot(name));
		}
		for (const auto &name : resources.effects) m_fxPlayer->prepare_list(name);
		for (const auto &name : resources.particles) m_fxPlayer->prepare_particle(name);
		timings["spell_effect_lists"] = (int64_t)resources.effects.size();
		timings["spell_attachments"] = (int64_t)resources.particles.size();
		timings["spell_fx_ms"] = timing::elapsedMs(fxStart);
	}
	if (!missingDependencies.is_empty()) timings["incomplete_spell_dependencies"] = missingDependencies;
	const double buffStart = nowMs();
	const auto glows = m_liveFX ? m_liveFX->buffModelNames() : std::vector<std::string>{};
	const bool coloredOnly = warmView && localColor.kind > 0;
	const size_t total = glows.size() + spawns.size() + buildings.size() + models.size() * (localColor.kind > 0 && !coloredOnly ? 2u : 1u);
	size_t processed = 0;
	int buffModels = 0;
	PackedStringArray readyGlows;
	for (const std::string &name : glows)
	{
		if (work) work(processed++, total);
		addWarm(AsciiStringUtil::lowered(name), {}, false);
		auto entry = m_dynamicModels.try_emplace(name, -1);
		if (entry.second)
		{
			entry.first->second = dyn.add_model(toGodot(name)); // -1: as syncBuffs, the instancer's report names why
			if (entry.first->second >= 0) ++buffModels;
		}
		if (m_testHooks && entry.first->second >= 0) readyGlows.push_back(toGodot(name));
	}
	timings["buff_models"] = buffModels;
	timings["buff_model_ms"] = timing::elapsedMs(buffStart);
	if (m_testHooks) timings["ready_glows"] = readyGlows;
	for (const char *name : { "palantir", "mpbeacon", "sfe_menuspells" })
	{
		addWarm(name, {}, false); // the interface's own 3D models: the globe, the beacon, the spell book's screen
	}
	if (warmView)
	{
		for (const auto &entry : buildings)
		{
			const auto &job = entry.second;
			warmPass(job.model, job.swaps, job.color, true);
		}
		warm = activations;
	}
	else for (const auto &key : snowVariants) warm.emplace(key + "|mark", activations.at(key + "|mark"));
	// The first budgeted draw group must include the dual-sampler
	// shader. The opening view already covers its ordinary counterpart.
	for (auto &w : warm)
	{
		if (w.second.blendSource) m_warmModels.push_back(w.second);
	}
	for (auto &w : warm)
	{
		if (!w.second.blendSource) m_warmModels.push_back(std::move(w.second));
	}
	timings["opening_models"] = (int64_t)models.size();
	timings["spell_snow_variants"] = (int64_t)snowVariants.size();
	timings["shader_models"] = (int64_t)m_warmModels.size();
	if (!coloredOnly)
	{
		for (const std::string &model : models)
		{
			if (work) work(processed++, total);
			if (m_dynamicModels.count(model))
			{
				continue;
			}
			const int64_t id = dyn.add_model(toGodot(model));
			if (id < 0)
			{
				continue; // the instancer's report names why; a missing optional model must not fail the load
			}
			m_dynamicModels[model] = id;
		}
	}
	// The local player's colour is what the first played frames show: build those variants in the load pass, while the other players'
	// colours wait for the waves (their units are usually farther away and appear later).
	if (localColor.kind > 0)
	{
		PackedInt64Array palette;
		for (int i = 0; i < 3; ++i)
		{
			palette.push_back((int64_t)localColor.colors[i]);
		}
		for (const std::string &model : models)
		{
			if (work) work(processed++, total);
			const std::string animated = animatedColoredKey(model, {}, localColor);
			const std::string stationary = staticColoredKey(model, {}, localColor);
			if (m_dynamicModels.count(animated) || m_dynamicModels.count(stationary))
			{
				continue;
			}
			const int64_t id = dyn.add_model_colored(toGodot(model), localColor.kind, palette);
			if (id >= 0)
			{
				m_dynamicModels[animated] = id;
				m_dynamicModels[stationary] = id;
			}
		}
	}
	const double buildingStart = nowMs();
	int buildingModels = 0;
	for (const auto &entry : buildings)
	{
		if (work) work(processed++, total);
		const auto &job = entry.second;
		if (!m_dynamicModels.count(entry.first) && warmVariant(dyn, job.model, job.swaps, job.color, m_dynamicModels, job.lighting))
		{
			++buildingModels;
			const auto loaded = m_dynamicModels.find(entry.first);
			if (loaded != m_dynamicModels.end()) dyn.prepare_occlusion(loaded->second, true, false);
		}
	}
	timings["builder_models"] = buildingModels;
	timings["builder_models_ms"] = timing::elapsedMs(buildingStart);
	const double spawnStart = nowMs();
	int spawnModels = 0;
	for (const auto &entry : spawns)
	{
		if (work) work(processed++, total);
		const auto &job = entry.second;
		const bool blend = snowVariants.count(entry.first) != 0;
		if (!m_dynamicModels.count(entry.first) && warmVariant(dyn, job.model, job.swaps, job.color, m_dynamicModels, job.lighting, blend, floorKeys.count(entry.first) ? &entry.first : nullptr))
		{
			++spawnModels;
		}
		const auto loaded = m_dynamicModels.find(entry.first);
		if (loaded != m_dynamicModels.end() && !activations.empty() && !floorKeys.count(entry.first))
		{
			const auto key = prewarmJobKey(job.model, job.swaps, job.color);
			dyn.prepare_occlusion(loaded->second, blend || activations.count(key + "|mark") != 0, activations.count(key + "|color") != 0);
		}
	}
	int loadedClips = 0;
	PackedStringArray missedClips;
	for (const auto &[key, clips] : activationClips)
	{
		const auto model = m_dynamicModels.find(key);
		for (const auto &clip : clips)
		{
			if (model != m_dynamicModels.end() && bool(dyn.get_clip_info(model->second, toGodot(clip)).get("ok", false))) ++loadedClips;
			else missedClips.push_back(toGodot(clip));
		}
	}
	timings["activation_clips"] = loadedClips;
	if (!missedClips.is_empty()) timings["activation_clips_missing"] = missedClips;
	timings["spawn_models"] = spawnModels;
	timings["spawn_model_ms"] = timing::elapsedMs(spawnStart);
	// The rest of the present factions' / map's model-condition states go to the time waves, one spare-time model each.
	m_prewarmQueue.clear();
	m_prewarmCursor = 0;
	m_prewarmBuilt = m_prewarmFailed = 0;
	// Put the first spawn of a later unit before its damage and upgrade
	// variants. Keep the local-first ordering within each group.
	std::stable_partition(remaining.begin(), remaining.end(), [&](const PrewarmJob &job) {
		return job.swaps.empty() && deferredDefaults.count(job.model) && !models.count(job.model);
	});
	// a few minutes of waves; OPENBFME_PREWARM_WAVES_MAX tunes it (0: every remaining model)
	const size_t waveLimit = prewarm::waveLimit(std::getenv("OPENBFME_PREWARM_WAVES_MAX"), remaining.size());
	for (const PrewarmJob &job : remaining)
	{
		if (m_prewarmQueue.size() >= waveLimit) break;
		if (!m_dynamicModels.count(prewarmJobKey(job.model, job.swaps, job.color) + ConstructionLighting::suffix(job.lighting)))
		{
			m_prewarmQueue.push_back(job);
		}
	}
	// The first queued models used to run on the first apparently cheap
	// gameplay frame. Finish a bounded prefix before handing over control.
	const double extraStart = nowMs();
	while (!warmView && m_prewarmCursor < m_prewarmQueue.size() &&
		prewarm::mayWarmExtra(timing::elapsedMs(extraStart), m_prewarmCursor, m_netStarted))
	{
		const auto &job = m_prewarmQueue[m_prewarmCursor++];
		if (warmVariant(dyn, job.model, job.swaps, job.color, m_dynamicModels, job.lighting)) ++m_prewarmBuilt;
		else ++m_prewarmFailed;
	}
	timings["extra_models"] = (int64_t)m_prewarmCursor;
	timings["extra_model_ms"] = timing::elapsedMs(extraStart);
	m_prewarmNextMs = nowMs() + 2500.0;
	if (!m_prewarmQueue.empty())
	{
		UtilityFunctions::print("GAME model preload waves: ", (int64_t)(m_prewarmQueue.size() - m_prewarmCursor), " models queued after the load (", (int64_t)remaining.size(),
			" states found)");
	}
	timings["model_preload_ms"] = timing::elapsedMs(t0);
}

Dictionary GameWorld::warm_shaders(W3DInstancer &dyn, const std::function<void(size_t, size_t)> &drawFrame, double loadStartMs, bool preparedOnly)
{
	const double t0 = nowMs();
	Dictionary report;
	report["ms"] = 0.0;
	report["count"] = 0;
	report["left"] = 0;
	const DisplayServer *display = DisplayServer::get_singleton();
	if (std::getenv("OPENBFME_NO_SHADER_WARMUP") != nullptr || !is_inside_tree() || (display && display->get_name() == String("headless")))
	{
		return report;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	if (!rs || rs->get_current_rendering_method() == String("gl_compatibility"))
	{
		return report; // 15 s at every start of the game there, and nothing gained once its own shader cache is filled (docs/performance/2026-12-24-shader-warmup.md)
	}
	ShaderWarmup warmup;
	int64_t modelPasses = 0;
	if (preparedOnly && !m_warmModels.empty())
	{
		// Submit activation passes in the first budgeted group, before
		// the particle inventory can consume the entire draw allowance.
		dyn.warm_shaders(m_warmModels, warmup);
		modelPasses = warmup.size();
		report["activation_models"] = (int64_t)m_warmModels.size();
		report["activation_ms"] = timing::elapsedMs(t0);
		m_warmModels.clear();
	}
	if (m_fxPlayer)
	{
		const double fxStart = nowMs();
		m_fxPlayer->warm_shaders(warmup, preparedOnly);
		report["fx_ms"] = timing::elapsedMs(fxStart);
	}
	if (preparedOnly)
	{
		// Local opening view covers visible models. Limit hidden draws to
		// prepared effect resources. An in-flight group may exceed the budget.
		const int64_t drawn = warmup.draw(get_viewport(), drawFrame, 33.0, modelPasses);
		report["count"] = drawn;
		report["left"] = warmup.size() - drawn;
		report["ms"] = timing::elapsedMs(t0);
		return report;
	}
	for (int additive = 0; additive < 2; ++additive)
	{
		Ref<ShaderMaterial> material;
		material.instantiate();
		material->set_shader(streakShader(additive == 1));
		ShaderWarmup::Layout layout;
		layout.color = layout.uv = true;
		warmup.add(material, layout, ShaderWarmup::SINGLE, false);
	}
	dyn.warm_shaders(m_warmModels, warmup);
	if (W3DInstancer *st = instancerOf(m_staticId))
	{
		st->warm_built_shaders(warmup);
		for (const auto &owner : st->shader_owners()) // the static layer goes with the game: the next one finds its shaders built
		{
			m_sessionShaders.insert(owner);
		}
	}
	m_warmModels.clear();
	const double collected = timing::elapsedMs(t0);
	report["collect_ms"] = collected;
	// A network game's other players hear nothing from this one until its load is over, and show the "waiting for players" screen after 20 s of that
	// (DisconnectManager.h: NetworkDisconnectTime times four). Alone, the limit is what a player waits for on a slow
	// computer. What is left then is built when it is first drawn; the driver keeps what was built, so the next load gets further.
	// Limit speculative work once effects and opening variants are collected.
	// A driver submission already in flight can still outlast this budget.
	const double budgetMs = m_netStarted ? std::min(8000.0, 12000.0 - (t0 - loadStartMs)) : 3000.0;
	// Even if collection overran on a slow machine, give the local match
	// a first effects batch. Never extend a network game's deadline.
	const double drawMs = m_netStarted ? budgetMs - collected : std::max(1.0, budgetMs - collected);
	const int64_t drawn = warmup.draw(get_viewport(), drawFrame, drawMs);
	report["left"] = warmup.size() - drawn;
	for (const auto &owner : dyn.shader_owners())
	{
		m_sessionShaders.insert(owner);
	}
	report["count"] = warmup.size();
	report["ms"] = timing::elapsedMs(t0);
	return report;
}

void GameWorld::prewarm_wave_tick()
{
	if (m_prewarmCursor >= m_prewarmQueue.size() || !m_game || m_dynamicId == 0)
	{
		return;
	}
	if (std::getenv("OPENBFME_NO_MODEL_PRELOAD") != nullptr)
	{
		return;
	}
	const DisplayServer *display = DisplayServer::get_singleton();
	if (display && display->get_name() == String("headless"))
	{
		return;
	}
	const double now = nowMs();
	// Never stall a played frame, the opening of Esc, or a network tick.
	if (!prewarm::mayWarmPaused(m_paused, m_netStarted, m_lastMainCpuMs))
	{
		m_prewarmNextMs = std::max(m_prewarmNextMs, now + 2000.0);
		return;
	}
	if (now < m_prewarmNextMs) return;
	W3DInstancer *dyn = instancerOf(m_dynamicId);
	if (!dyn)
	{
		return;
	}
	const PrewarmJob job = m_prewarmQueue[m_prewarmCursor++];
	if (m_dynamicModels.count(prewarmJobKey(job.model, job.swaps, job.color) + ConstructionLighting::suffix(job.lighting)))
	{
		m_prewarmNextMs = now + 100.0;
		return;
	}
	const double t0 = nowMs();
	if (warmVariant(*dyn, job.model, job.swaps, job.color, m_dynamicModels, job.lighting)) ++m_prewarmBuilt;
	else ++m_prewarmFailed;
	const double builtMs = timing::elapsedMs(t0);
	// Leave longer gaps after an expensive upload, even while paused.
	m_prewarmNextMs = nowMs() + std::min(15000.0, 500.0 + builtMs * 50.0);
	UtilityFunctions::print("GAME model preload wave: ", toGodot(job.model), " (", builtMs, " ms), ", m_prewarmBuilt, " built, ",
		(int64_t)(m_prewarmQueue.size() - m_prewarmCursor), " left");
	if (m_prewarmCursor >= m_prewarmQueue.size())
	{
		UtilityFunctions::print("GAME model preload waves complete: ", m_prewarmBuilt, " built, ", m_prewarmFailed, " failed");
	}
}

} // namespace godot
