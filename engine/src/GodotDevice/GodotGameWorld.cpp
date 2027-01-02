// OpenBFME. GPL-3.0.
// See GodotDevice/GodotGameWorld.h.

#include "Common/GameEdition.h"
#include "GodotDevice/GodotLoadProfile.h"
#include "Common/ModEngineFeatures.h"
#include "Common/IniLoadProgress.h"
#include "GodotDevice/GodotGammaComposite.h"
#include "Common/PathIO.h"
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include "GodotDevice/GodotGameWorld.h"
#include "GodotDevice/GodotPlacementGhost.h"
#include "GodotDevice/GodotW3DModelBuilder.h"
#include <godot_cpp/classes/decal.hpp>
#include "GodotDevice/GodotShaderBudget.h"
#include "Common/MD5.h"
#include "GameClient/GUI/ProfileSwitch.h"
#include "GameClient/ObjectShadow.h"
#include "GameClient/InGameChat.h"

#include "GameClient/FrameCensus.h"
#include "GameEngineDevice/W3DDevice/GameClient/HouseColor.h"
#include "GameClient/ReplaySeek.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameClient/GUI/TributeInfo.h"

#include "Common/Prefetch.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Module/HordeContain.h"
#include "GameLogic/CreateAHeroSystem.h"
#include "GameLogic/SkirmishAI/SkirmishAIManager.h"

#include "GameClient/HudObjects.h"
#include "GameClient/SpellBookUI.h"
#include "GameLogic/GlobalWeatherSystem.h"

#include "GameNetwork/ScriptedPlayer.h"
#include "GameNetwork/NetworkSettings.h"
#include "GameNetwork/OnlineStart.h"
#include "GameNetwork/RelayLog.h"
#include "GameClient/GUI/LoadScreenInfo.h"
#include "GameClient/StealthLook.h"
#include "GameClient/EvaDamage.h"
#include "GameClient/RTS3DSceneOcclusion.h"
#include "GameClient/MusicScripts.h"
#include "GameClient/LiveFX.h"
#include "GameClient/Visual2Stops.h"
#include "GodotDevice/GodotFXPlayer.h"
#include "GodotDevice/GodotWeather.h" // lane WEATHER-1
#include "GodotDevice/GodotGlowEffect.h"
#include "GodotDevice/GodotPostEffects.h"
#include "Common/Audio/AudioRequests.h"
#include "Common/JobSystem.h"
#include "Common/WindowsCrashDump.h"
#include "Common/Upgrade.h"
#include "GameLogic/Combat/CombatState.h"
#include "GameLogic/Module/ProjectileModules.h"
#include "GameLogic/VictoryConditions.h"
#include "Common/PlayerList.h"
#include "Common/Science.h"
#include "Common/SpecialPower.h"
#include "GameLogic/Module/SpecialPowerModules.h"
#include "GameLogic/Module/SpellBookPowers.h"
#include "GameLogic/ObjectCreationList.h"
#include "GameLogic/ObjectTemplateInfo.h"

#include "Common/ArchiveFileSystem.h"
#include "Common/AsciiString.h"
#include "GameClient/ConstructionLighting.h"
#include "Common/Player.h"
#include "Common/Team.h"
#include "GameClient/DrawableManager.h"
#include "GameClient/GameRecords.h"
#include "GameClient/LiveGame.h"
#include "GameClient/LinearCampaign.h"
#include "GameNetwork/OnlineLobbyClient.h"
#include "GameClient/MapObjectRuntime.h"
#include "GameClient/MapClassification.h"
#include "GameClient/TreeTopple.h"
#include "GameLogic/Map/TerrainTrees.h"
#include "GameLogic/Module/NotifyCrushModules.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DTreeDraw.h"
#include "GameLogic/AI/AICommandSink.h"
#include "GameLogic/GameMessage.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/GameMessage.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/DozerAIUpdate.h"
#include "GameLogic/Economy.h"
#include "GameLogic/Construction.h"
#include "GameClient/ShroudTexel.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/Damage.h"
#include "GameClient/LogicSnapshot.h"
#include "GameLogic/Module/CastleModules.h"
#include "GameLogic/Object/AttributeModifierPool.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/Object/RetailObjectWorld.h"
#include "GodotDevice/GodotLivingWorld.h" // WOTR2 milestone 8: lan_strategic_begin
#include "Common/Thing/ThingTemplate.h"
#include "GameClient/PlacementGhost.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DModelDraw.h"
#include "GameClient/PlacementGhost.h"
#include "GameLogic/Map/CastleTemplates.h"
#include "GameClient/GUI/Skirmish/IniSkirmishSetupSource.h"
#include "GodotDevice/GodotGameStart.h"
#include "GameLogic/Object/ExperienceTracker.h"
#include "GodotDevice/GodotMapTerrain.h"
#include "GodotDevice/GodotTiming.h"
#include "GodotDevice/GodotRetailFileSystem.h"
#include "GodotDevice/GodotW3DInstancer.h"
#include "GodotDevice/GodotW3DMaterial.h"
#include "GameEngineDevice/W3DDevice/GameClient/W3DObjectLighting.h"

#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/geometry_instance3d.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/script_backtrace.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/basis.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include <algorithm>
#include <cctype>
#include <cstdio>
#if defined(__GLIBC__)
#include <dlfcn.h>
#include <execinfo.h>
#endif
#include <cstring>
#include <fstream>
#include <chrono>
#include <cmath>
#include <set>

// the binary's model condition names (GameLogic/BitFlags.h: not included here, its ModelConditionFlags typedef collides with Common/ModelState.h)
extern const char *const TheModelConditionNames[];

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

double nowMs()
{
	return timing::nowMs();
}

bool optBool(const Dictionary &o, const char *key, bool def)
{
	return o.has(key) ? (bool)o[key] : def;
}

int64_t optInt(const Dictionary &o, const char *key, int64_t def)
{
	return o.has(key) ? (int64_t)o[key] : def;
}

// SAGE basis (row-major 3x3, columns X, Y, Z) and position -> Godot (x, z, -y), with the instance scale
Transform3D toTransform(const float *basis, const Coord3D &pos, float scale)
{
	static const float P[3][3] = { { 1, 0, 0 }, { 0, 0, 1 }, { 0, -1, 0 } };
	float b[3][3];
	for (int i = 0; i < 3; ++i)
	{
		for (int j = 0; j < 3; ++j)
		{
			float v = 0.0f;
			for (int a = 0; a < 3; ++a)
			{
				for (int c = 0; c < 3; ++c)
				{
					v += P[i][a] * basis[a * 3 + c] * P[j][c];
				}
			}
			b[i][j] = v * scale;
		}
	}
	Basis basisG(Vector3(b[0][0], b[1][0], b[2][0]), Vector3(b[0][1], b[1][1], b[2][1]), Vector3(b[0][2], b[1][2], b[2][2]));
	return Transform3D(basisG, Vector3(pos.x, pos.z, -pos.y));
}

PackedStringArray toPacked(const std::vector<std::string> &v)
{
	PackedStringArray a;
	for (const std::string &s : v)
	{
		a.push_back(toGodot(s));
	}
	return a;
}

Dictionary countsToDict(const std::map<std::string, size_t> &m, size_t limit = 0)
{
	std::vector<std::pair<std::string, size_t>> v(m.begin(), m.end());
	if (limit)
	{
		std::stable_sort(v.begin(), v.end(), [](const auto &a, const auto &b) { return a.second > b.second; });
		if (v.size() > limit)
		{
			v.resize(limit);
		}
	}
	Dictionary d;
	for (const auto &kv : v)
	{
		d[toGodot(kv.first)] = (int64_t)kv.second;
	}
	return d;
}

Array toArray(const std::vector<std::string> &v)
{
	Array a;
	for (const std::string &s : v)
	{
		a.push_back(toGodot(s));
	}
	return a;
}

W3DInstancer *instancerOf(uint64_t id)
{
	if (id == 0 || !UtilityFunctions::is_instance_id_valid(id))
	{
		return nullptr;
	}
	return Object::cast_to<W3DInstancer>(UtilityFunctions::instance_from_id(id));
}

Color houseColorOf(std::uint32_t argb)
{
	return Color(((argb >> 16) & 255) / 255.0f, ((argb >> 8) & 255) / 255.0f, (argb & 255) / 255.0f, 1.0f);
}
} // namespace

void GameWorld::_bind_methods()
{
	bindHeroMethods(); // lane HERO-1 (GodotGameWorldHeroes.cpp)
	bindStealthMethods(); // lane STEALTH-1 (GodotGameWorldStealth.cpp)
	bindCreateAHeroMethods(); // lane CAH-1 (GodotGameWorldCah.cpp)
	bindScriptMethods();  // lane SCRIPT-1 (GodotGameWorldScripts.cpp)
	bindCheatMethods();   // lane CHEAT-1 (GodotGameWorldCheats.cpp)
	bindCampaignMethods(); // lane CAMP-1 (GodotGameWorldCampaign.cpp)
	bindSaveMethods();     // lane SAVE-2 (GodotGameWorldSave.cpp)
	bindGarrisonMethods(); // lane GARRISON-1 (GodotGameWorldGarrison.cpp)
	ClassDB::bind_method(D_METHOD("setup", "fs"), &GameWorld::setup);
	ClassDB::bind_method(D_METHOD("load_map", "map_name", "options"), &GameWorld::load_map, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("prepare_new_game", "message"), &GameWorld::prepare_new_game);
	ClassDB::bind_method(D_METHOD("start_new_game", "options"), &GameWorld::start_new_game, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("advance", "delta"), &GameWorld::advance);
	ClassDB::bind_method(D_METHOD("set_auto_advance", "enabled"), &GameWorld::set_auto_advance);
	ClassDB::bind_method(D_METHOD("get_auto_advance"), &GameWorld::get_auto_advance);
	ClassDB::bind_method(D_METHOD("set_paused", "paused"), &GameWorld::set_paused);
	ClassDB::bind_method(D_METHOD("is_paused"), &GameWorld::is_paused);
	ClassDB::bind_method(D_METHOD("set_time_scale", "scale"), &GameWorld::set_time_scale);
	ClassDB::bind_method(D_METHOD("get_time_scale"), &GameWorld::get_time_scale);
	ClassDB::bind_method(D_METHOD("caster_playback", "paused", "speed"), &GameWorld::caster_playback);
	ClassDB::bind_method(D_METHOD("caster_step"), &GameWorld::caster_step);
	ClassDB::bind_method(D_METHOD("caster_transport_status"), &GameWorld::caster_transport_status);
	ClassDB::bind_method(D_METHOD("caster_restart_live", "options"), &GameWorld::caster_restart_live, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("caster_seek_step", "target", "budget_ms"), &GameWorld::caster_seek_step, DEFVAL(20));
	ClassDB::bind_method(D_METHOD("caster_events", "from_frame"), &GameWorld::caster_events, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("caster_metrics", "from_frame"), &GameWorld::caster_metrics, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("replay_seek_step", "target", "budget_ms"), &GameWorld::replay_seek_step, DEFVAL(20));
	ClassDB::bind_method(D_METHOD("get_frame"), &GameWorld::get_frame);
	ClassDB::bind_method(D_METHOD("get_presented_frame"), &GameWorld::get_presented_frame); // lane PATHPERF-1: never waits for the worker
	ClassDB::bind_method(D_METHOD("get_state_hash"), &GameWorld::get_state_hash);
	ClassDB::bind_method(D_METHOD("get_alpha"), &GameWorld::get_alpha);
	ClassDB::bind_method(D_METHOD("get_object_count"), &GameWorld::get_object_count);
	ClassDB::bind_method(D_METHOD("get_object_ids"), &GameWorld::get_object_ids);
	ClassDB::bind_method(D_METHOD("get_object", "id"), &GameWorld::get_object);
	ClassDB::bind_method(D_METHOD("get_combat_report"), &GameWorld::get_combat_report);
	ClassDB::bind_method(D_METHOD("get_shroud_report"), &GameWorld::get_shroud_report);
	ClassDB::bind_method(D_METHOD("get_ai_report"), &GameWorld::get_ai_report);
	ClassDB::bind_method(D_METHOD("get_shroud_status_at", "x", "y"), &GameWorld::get_shroud_status_at);
	ClassDB::bind_method(D_METHOD("get_object_shroud_status", "object_id"), &GameWorld::get_object_shroud_status);
	ClassDB::bind_method(D_METHOD("set_shroud_drawn", "on"), &GameWorld::set_shroud_drawn);
	ClassDB::bind_method(D_METHOD("set_shroud_fade", "on"), &GameWorld::set_shroud_fade); // lane FOGFX-1: off = the texels snap (the proof's "before")
	ClassDB::bind_method(D_METHOD("get_shroud_cells"), &GameWorld::get_shroud_cells);
	ClassDB::bind_method(D_METHOD("get_projectiles"), &GameWorld::get_projectiles);
	ClassDB::bind_method(D_METHOD("get_victory_report"), &GameWorld::get_victory_report);
	ClassDB::bind_method(D_METHOD("start_victory_rules", "players"), &GameWorld::start_victory_rules, DEFVAL(PackedStringArray()));
	ClassDB::bind_method(D_METHOD("get_end_game_state"), &GameWorld::get_end_game_state); // lane END-1
	ClassDB::bind_method(D_METHOD("take_end_game_requests"), &GameWorld::take_end_game_requests);
	ClassDB::bind_method(D_METHOD("set_asset_packs_used", "used"), &GameWorld::set_asset_packs_used); // lane SDK-1b
	ClassDB::bind_method(D_METHOD("clear_game_data", "show_score_screen", "restart_frame"), &GameWorld::clear_game_data, DEFVAL(Callable()));
	ClassDB::bind_method(D_METHOD("is_model_fog_enabled"), &GameWorld::is_model_fog_enabled);
	ClassDB::bind_method(D_METHOD("get_quit_menu_context"), &GameWorld::get_quit_menu_context); // lane END-2
	ClassDB::bind_method(D_METHOD("get_player_status_state"), &GameWorld::get_player_status_state); // lane HUD-5
	ClassDB::bind_method(D_METHOD("self_destruct", "transfer"), &GameWorld::self_destruct);
	ClassDB::bind_method(D_METHOD("debug_kill_player_objects", "player", "keep"), &GameWorld::debug_kill_player_objects);
	ClassDB::bind_method(D_METHOD("debug_damage_object", "id", "amount", "source_id"), &GameWorld::debug_damage_object);
	ClassDB::bind_method(D_METHOD("debug_set_object_status", "id", "status", "on"), &GameWorld::debug_set_object_status); // lane SPELL-3
	ClassDB::bind_method(D_METHOD("debug_clear_weather"), &GameWorld::debug_clear_weather);                                // lane SPELL-3
	ClassDB::bind_method(D_METHOD("debug_set_weather", "weather", "frames"), &GameWorld::debug_set_weather);                // lane WEATHER-1
	ClassDB::bind_method(D_METHOD("debug_set_use_formations", "on"), &GameWorld::debug_set_use_formations);                // lane BACKLOG-8 r2
	ClassDB::bind_method(D_METHOD("get_player_objects", "player"), &GameWorld::get_player_objects);
	ClassDB::bind_method(D_METHOD("get_logic_trees", "x", "y", "radius"), &GameWorld::get_logic_trees); // lane SPELL-3
	ClassDB::bind_method(D_METHOD("destroy_object", "id"), &GameWorld::destroy_object);
	ClassDB::bind_method(D_METHOD("find_object_by_template", "template_name"), &GameWorld::find_object_by_template);
	ClassDB::bind_method(D_METHOD("get_template_model", "template_name"), &GameWorld::get_template_model);
	ClassDB::bind_method(D_METHOD("get_player_beacon_template", "player_index"), &GameWorld::get_player_beacon_template); // the ping wheel
	ClassDB::bind_method(D_METHOD("get_placement_ghost", "template_name"), &GameWorld::get_placement_ghost);
	ClassDB::bind_method(D_METHOD("create_object", "template_name", "player", "x", "y", "angle"), &GameWorld::create_object, DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("get_ground_height", "x", "y"), &GameWorld::get_ground_height);
	ClassDB::bind_method(D_METHOD("get_align_on_terrain_height", "x", "y", "z"), &GameWorld::get_align_on_terrain_height);
	ClassDB::bind_method(D_METHOD("queue_unit", "player", "producer", "template_name", "secondary"), &GameWorld::queue_unit, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("cancel_unit", "player", "producer", "template_name", "all"), &GameWorld::cancel_unit, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("set_rally_point", "player", "producer", "x", "y"), &GameWorld::set_rally_point);
	ClassDB::bind_method(D_METHOD("queue_upgrade", "player", "producer", "upgrade_name"), &GameWorld::queue_upgrade);
	ClassDB::bind_method(D_METHOD("get_upgrades", "id"), &GameWorld::get_upgrades);
	ClassDB::bind_method(D_METHOD("get_production", "player", "producer"), &GameWorld::get_production);
	ClassDB::bind_method(D_METHOD("purchase_science", "player", "science"), &GameWorld::purchase_science);
	ClassDB::bind_method(D_METHOD("cast_special_power", "player", "power", "x", "y"), &GameWorld::cast_special_power);
	ClassDB::bind_method(D_METHOD("get_spellbook", "player"), &GameWorld::get_spellbook);
	ClassDB::bind_method(D_METHOD("get_spell_power_effect", "player", "power"), &GameWorld::get_spell_power_effect); // lane SPELL-3
	ClassDB::bind_method(D_METHOD("get_buff_state"), &GameWorld::get_buff_state); // lane SPELL-4
	ClassDB::bind_method(D_METHOD("get_object_tint", "id"), &GameWorld::get_object_tint); // lane TINT-1
	ClassDB::bind_method(D_METHOD("spell_store_open", "player"), &GameWorld::spell_store_open);
	ClassDB::bind_method(D_METHOD("get_spell_store"), &GameWorld::get_spell_store);
	ClassDB::bind_method(D_METHOD("spell_store_click", "index"), &GameWorld::spell_store_click);
	ClassDB::bind_method(D_METHOD("spell_store_reset"), &GameWorld::spell_store_reset);
	ClassDB::bind_method(D_METHOD("spell_store_close"), &GameWorld::spell_store_close);
	ClassDB::bind_method(D_METHOD("get_spell_bar", "player"), &GameWorld::get_spell_bar);
	ClassDB::bind_method(D_METHOD("spell_bar_press", "player", "index"), &GameWorld::spell_bar_press);
	ClassDB::bind_method(D_METHOD("spell_bar_click_world", "player", "x", "y"), &GameWorld::spell_bar_click_world);
	ClassDB::bind_method(D_METHOD("spell_bar_cancel"), &GameWorld::spell_bar_cancel);
	ClassDB::bind_method(D_METHOD("debug_add_science_points", "player", "points"), &GameWorld::debug_add_science_points);
	ClassDB::bind_method(D_METHOD("debug_set_object_rank", "id", "rank"), &GameWorld::debug_set_object_rank); // lane HUD-5
	ClassDB::bind_method(D_METHOD("debug_grant_upgrade", "player", "upgrade"), &GameWorld::debug_grant_upgrade);
	ClassDB::bind_method(D_METHOD("order_move", "ids", "x", "y", "options"), &GameWorld::order_move, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("order_stop", "ids"), &GameWorld::order_stop);
	ClassDB::bind_method(D_METHOD("build2_wall_hub", "player", "hub_template"), &GameWorld::build2_wall_hub);
	ClassDB::bind_method(D_METHOD("build2_construct_on_plot", "player", "template_name"), &GameWorld::build2_construct_on_plot);
	ClassDB::bind_method(D_METHOD("build2_wall_span", "hub", "cap_template", "x0", "y0", "x1", "y1", "options"), &GameWorld::build2_wall_span);
	ClassDB::bind_method(D_METHOD("build2_damage", "id", "amount"), &GameWorld::build2_damage);
	ClassDB::bind_method(D_METHOD("build2_repair", "dozers", "target"), &GameWorld::build2_repair);
	ClassDB::bind_method(D_METHOD("get_stats"), &GameWorld::get_stats);
	ClassDB::bind_method(D_METHOD("rules_reset_progress"), &GameWorld::rules_reset_progress);
	ClassDB::bind_method(D_METHOD("get_frame_timings"), &GameWorld::get_frame_timings);
	ClassDB::bind_method(D_METHOD("set_parallel_views", "enabled"), &GameWorld::set_parallel_views); // lane PERF-CLIENT: the A/B switch (tests)
	ClassDB::bind_method(D_METHOD("get_logic_wait_sites"), &GameWorld::get_logic_wait_sites);
	ClassDB::bind_method(D_METHOD("is_logic_held"), &GameWorld::is_logic_held);
	ClassDB::bind_method(D_METHOD("logic_failure"), &GameWorld::logic_failure);
	ClassDB::bind_method(D_METHOD("crash_test_logic"), &GameWorld::crash_test_logic);
	ClassDB::bind_method(D_METHOD("get_client_window_stats"), &GameWorld::get_client_window_stats);
	ClassDB::bind_method(D_METHOD("reset_logic_wait_sites"), &GameWorld::reset_logic_wait_sites);
	ClassDB::bind_method(D_METHOD("set_render_interpolation", "enabled"), &GameWorld::set_render_interpolation);
	ClassDB::bind_method(D_METHOD("set_perf3_client", "enabled"), &GameWorld::set_perf3_client); // lane PERF-3
	ClassDB::bind_method(D_METHOD("set_draw_culling", "enabled"), &GameWorld::set_draw_culling); // lane GPUPERF-2
	ClassDB::bind_method(D_METHOD("set_model_levels", "enabled"), &GameWorld::set_model_levels);
	ClassDB::bind_method(D_METHOD("get_model_levels"), &GameWorld::get_model_levels);
	ClassDB::bind_method(D_METHOD("get_draw_culling"), &GameWorld::get_draw_culling);
	ClassDB::bind_method(D_METHOD("get_perf3_client"), &GameWorld::get_perf3_client);
	ClassDB::bind_method(D_METHOD("set_logic_thread", "enabled"), &GameWorld::set_logic_thread);
	ClassDB::bind_method(D_METHOD("get_logic_thread"), &GameWorld::get_logic_thread);
	ClassDB::bind_method(D_METHOD("get_frame_hashes"), &GameWorld::get_frame_hashes);
	ClassDB::bind_method(D_METHOD("get_render_interpolation"), &GameWorld::get_render_interpolation);
	ClassDB::bind_method(D_METHOD("get_render_pose", "id"), &GameWorld::get_render_pose);
	ClassDB::bind_method(D_METHOD("get_particles_near", "x", "y", "radius"), &GameWorld::get_particles_near);
	ClassDB::bind_method(D_METHOD("get_tree_sway"), &GameWorld::get_tree_sway);
	ClassDB::bind_method(D_METHOD("get_economy"), &GameWorld::get_economy);
	ClassDB::bind_method(D_METHOD("get_report"), &GameWorld::get_report);
	ClassDB::bind_method(D_METHOD("get_live_report"), &GameWorld::get_live_report);
	ClassDB::bind_method(D_METHOD("net_host", "port", "message", "run_ahead", "crc_interval"), &GameWorld::net_host, DEFVAL(1), DEFVAL(100));
	ClassDB::bind_method(D_METHOD("net_join", "address", "name"), &GameWorld::net_join);
	ClassDB::bind_method(D_METHOD("net_poll"), &GameWorld::net_poll);
	ClassDB::bind_method(D_METHOD("net_online", "start_json"), &GameWorld::net_online); // lane ONLINE-2
	ClassDB::bind_method(D_METHOD("net_profile_digest"), &GameWorld::net_profile_digest);
	ClassDB::bind_method(D_METHOD("net_begin", "options"), &GameWorld::net_begin, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("lan_strategic_begin", "living_world", "slot_of_player", "options"), &GameWorld::lan_strategic_begin, DEFVAL(Dictionary())); // WOTR2 milestone 8
	ClassDB::bind_method(D_METHOD("lan_strategic_end"), &GameWorld::lan_strategic_end);
	ClassDB::bind_method(D_METHOD("lan_war_battle", "message", "lobby_slot_of_battle_slot"), &GameWorld::lan_war_battle);
	ClassDB::bind_method(D_METHOD("lan_war_battle_end"), &GameWorld::lan_war_battle_end);
	ClassDB::bind_method(D_METHOD("lan_war_battle_departed"), &GameWorld::lan_war_battle_departed);
	ClassDB::bind_method(D_METHOD("lan_host_set_resume", "save", "state_hash", "seats", "lobby"), &GameWorld::lan_host_set_resume);
	ClassDB::bind_method(D_METHOD("lan_war_battle_end_frame"), &GameWorld::lan_war_battle_end_frame);
	ClassDB::bind_method(D_METHOD("online_war_phase", "start_json", "phase"), &GameWorld::online_war_phase);
	ClassDB::bind_method(D_METHOD("online_war_map_begin"), &GameWorld::online_war_map_begin);
	ClassDB::bind_method(D_METHOD("net_is_online"), &GameWorld::net_is_online);
	ClassDB::bind_method(D_METHOD("net_status"), &GameWorld::net_status);
	ClassDB::bind_method(D_METHOD("net_finish"), &GameWorld::net_finish);
	ClassDB::bind_method(D_METHOD("net_write_census", "path"), &GameWorld::net_write_census); // lane MP-3
	ClassDB::bind_method(D_METHOD("net_disconnect_kick", "row"), &GameWorld::net_disconnect_kick); // lane MP-2
	ClassDB::bind_method(D_METHOD("net_disconnect_quit"), &GameWorld::net_disconnect_quit);
	ClassDB::bind_method(D_METHOD("net_pause"), &GameWorld::net_pause); // lane ONLINE-3
	ClassDB::bind_method(D_METHOD("net_chat_info"), &GameWorld::net_chat_info); // lane CHAT-1
	ClassDB::bind_method(D_METHOD("net_chat_send", "line", "mask"), &GameWorld::net_chat_send);
	ClassDB::bind_method(D_METHOD("net_chat_take"), &GameWorld::net_chat_take);
	ClassDB::bind_method(D_METHOD("net_chat_mask", "mode"), &GameWorld::net_chat_mask);
	ClassDB::bind_method(D_METHOD("net_chat_set_muted", "slot", "muted"), &GameWorld::net_chat_set_muted);
	ClassDB::bind_method(D_METHOD("net_chat_stats"), &GameWorld::net_chat_stats);
	ClassDB::bind_method(D_METHOD("net_disconnect_chat", "text"), &GameWorld::net_disconnect_chat);
	ClassDB::bind_method(D_METHOD("net_disconnect_chat_take"), &GameWorld::net_disconnect_chat_take);
	ClassDB::bind_method(D_METHOD("net_resume"), &GameWorld::net_resume);
	ClassDB::bind_method(D_METHOD("net_observe_next", "forward"), &GameWorld::net_observe_next, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("net_observed"), &GameWorld::net_observed);
	ClassDB::bind_method(D_METHOD("caster_status"), &GameWorld::caster_status);
	ClassDB::bind_method(D_METHOD("caster_observe", "player", "team"), &GameWorld::caster_observe, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("lan_open", "options"), &GameWorld::lan_open); // lane MP-2
	ClassDB::bind_method(D_METHOD("set_simulation_profile", "name"), &GameWorld::set_simulation_profile); // lane UBER-1
	ClassDB::bind_method(D_METHOD("running_simulation_profile"), &GameWorld::running_simulation_profile);
	ClassDB::bind_method(D_METHOD("simulation_profile"), &GameWorld::simulation_profile);                 // lane UBER-1
	ClassDB::bind_method(D_METHOD("restore_simulation_profile"), &GameWorld::restore_simulation_profile); // lane UBERJOIN-1
	ClassDB::bind_method(D_METHOD("profile_switched"), &GameWorld::profile_switched);                     // lane UBERJOIN-1
	ClassDB::bind_method(D_METHOD("leave_lan_room_and_restore_profile"), &GameWorld::leave_lan_room_and_restore_profile); // lane UBERJOIN-1
	ClassDB::bind_method(D_METHOD("switch_simulation_profile_for_game", "name"), &GameWorld::switch_simulation_profile_for_game); // lane UBERJOIN-1 (the lobby screens' switch, for the headless lifecycle test)
	ClassDB::bind_method(D_METHOD("get_census"), &GameWorld::get_census);                                 // lane UBER-1
	ClassDB::bind_method(D_METHOD("lan_close"), &GameWorld::lan_close);
	ClassDB::bind_method(D_METHOD("lan_begin"), &GameWorld::lan_begin);
	ClassDB::bind_method(D_METHOD("lan_set_create_a_hero", "record"), &GameWorld::lan_set_create_a_hero);
	ClassDB::bind_method(D_METHOD("lan_status"), &GameWorld::lan_status);
	ClassDB::bind_method(D_METHOD("prepare_replay", "path"), &GameWorld::prepare_replay); // lane MP-2
	ClassDB::bind_method(D_METHOD("start_replay", "options"), &GameWorld::start_replay);
	ClassDB::bind_method(D_METHOD("replay_status"), &GameWorld::replay_status);
	ClassDB::bind_method(D_METHOD("recording_status"), &GameWorld::recording_status);
	ClassDB::bind_method(D_METHOD("list_replays", "directory"), &GameWorld::list_replays);
	ClassDB::bind_method(D_METHOD("attach_audio"), &GameWorld::attach_audio);
	ClassDB::bind_method(D_METHOD("get_audio_report"), &GameWorld::get_audio_report);
	ClassDB::bind_method(D_METHOD("get_fx_report"), &GameWorld::get_fx_report);
	ClassDB::bind_method(D_METHOD("get_weather_report"), &GameWorld::get_weather_report); // lane WEATHER-1
	ClassDB::bind_method(D_METHOD("get_weather_fx_state"), &GameWorld::get_weather_fx_state); // lane WEATHERFX-1
	ClassDB::bind_method(D_METHOD("set_storm_front", "axis", "clock", "shade", "sound"), &GameWorld::set_storm_front, DEFVAL(-1.0));
	ClassDB::bind_method(D_METHOD("set_weather_replacement", "owner", "system"), &GameWorld::set_weather_replacement);
	ClassDB::bind_method(D_METHOD("set_weather_fx_cover", "amount"), &GameWorld::set_weather_fx_cover);
	ClassDB::bind_method(D_METHOD("set_weather_fx_sway", "scale"), &GameWorld::set_weather_fx_sway);
	ClassDB::bind_method(D_METHOD("get_weather_fx_ground", "x", "y"), &GameWorld::get_weather_fx_ground);
	ClassDB::bind_method(D_METHOD("get_fx_player"), &GameWorld::get_fx_player);
	ClassDB::bind_method(D_METHOD("set_effects_lod", "lod"), &GameWorld::set_effects_lod); // lane GLOW-1
	ClassDB::bind_method(D_METHOD("get_glow_host"), &GameWorld::get_glow_host);
	ClassDB::bind_static_method("GameWorld", D_METHOD("set_texture_reduction", "reduction"), &GameWorld::set_texture_reduction); // lane OPTS-2
	ClassDB::bind_static_method("GameWorld", D_METHOD("set_detail_tiers", "use_terrain_normal_map", "terrain_lod", "shader_lod", "shader_material_replacement", "show_props"),
		&GameWorld::set_detail_tiers);
	ClassDB::bind_static_method("GameWorld", D_METHOD("get_detail_tiers"), &GameWorld::get_detail_tiers);
	ClassDB::bind_static_method("GameWorld", D_METHOD("set_shadow_decals", "decals", "volumes"), &GameWorld::set_shadow_decals); // lane BLOBSHADOW-1
	ClassDB::bind_method(D_METHOD("get_blob_report"), &GameWorld::get_blob_report);
	ClassDB::bind_method(D_METHOD("get_decal_shadows"), &GameWorld::get_decal_shadows); // lane DRAWDECAL-1
	ClassDB::bind_static_method("GameWorld", D_METHOD("get_texture_reduction"), &GameWorld::get_texture_reduction);
	ClassDB::bind_method(D_METHOD("order_attack", "ids", "target"), &GameWorld::order_attack);
}

Dictionary GameWorld::attach_audio()
{
	Dictionary d;
	if (!m_game)
	{
		d["ok"] = false;
		d["error"] = "no game loaded";
		return d;
	}
	m_audio.reset();
	std::string error, side;
	m_audio = LiveGameAudio::attachToInstalled(*m_game, m_fs.is_valid() ? m_fs->archive_fs() : nullptr, &error, &side);
	d["ok"] = m_audio != nullptr;
	if (!m_audio)
	{
		d["error"] = toGodot(error);
	}
	else if (const std::string logPath = PathIO::environment("OPENBFME_AUDIO_LOG"); !logPath.empty())
	{
		// AUDIO-3: every sound request and its outcome, appended to the file once per update (a diagnostic)
		std::string logError;
		d["audio_log"] = m_audio->openEventLogFile(logPath, &logError);
		if (!logError.empty())
		{
			d["audio_log_error"] = toGodot(logError);
		}
	}
	d["eva_side"] = toGodot(side);
	return d;
}

Dictionary GameWorld::get_audio_report() const
{
	Dictionary d;
	d["attached"] = m_audio != nullptr;
	const LiveGameAudio::ApiCounters api = LiveGameAudio::apiCounters();
	d["calls_without_audio"] = (int64_t)api.callsWithoutAudio;
	d["calls_without_eva"] = (int64_t)api.callsWithoutEva;
	d["unit_voices_without_handler"] = (int64_t)api.unitVoicesWithoutHandler;
	if (m_audio)
	{
		const LiveGameAudio::Stats &st = m_audio->stats();
		d["ambient_started"] = (int64_t)st.ambientStarted;
		d["ambient_stopped"] = (int64_t)st.ambientStopped;
		d["ambient_playing"] = (int64_t)st.ambientPlaying;
		d["ambient_out_of_range"] = (int64_t)st.ambientOutOfRange;
		d["ambient_unknown_event"] = (int64_t)st.ambientUnknownEvent;
		d["battle_ambient_templates"] = (int64_t)st.battleAmbientTemplates;
		d["eva_damaged"] = (int64_t)st.evaDamaged;
		d["eva_deaths"] = (int64_t)st.evaDeaths;
		d["large_group_started"] = (int64_t)st.largeGroupStarted;
		d["large_group_events"] = (int64_t)st.largeGroupEvents;   // lane AUDIO-4: the LargeGroupAudioUpdate modules' calls applied
		d["large_group_members"] = (int64_t)st.largeGroupMembers;
		if (m_game)
		{
			// lane AUDIO-4: TheAnimationSoundModuleManager (the footsteps): modules, sounds started / refused by the audio manager
			const AnimationSoundModuleManager &steps = m_game->drawables().animationSounds();
			d["footstep_modules"] = (int64_t)steps.moduleCount();
			d["footsteps_played"] = (int64_t)steps.stats().played;
			d["footsteps_refused"] = (int64_t)steps.stats().refused;
		}
		d["large_group_playing"] = (int64_t)st.largeGroupPlaying;
		d["held_move_loops"] = (int64_t)AudioApi::heldSounds(AudioApi::HELD_MOVE_LOOP);
		d["held_building_loops"] = (int64_t)AudioApi::heldSounds(AudioApi::HELD_BUILDING_LOOP);
		d["music_error"] = toGodot(m_audio->musicError());
		if (MusicScripts *m = m_audio->music())
		{
			d["music_scripts"] = (int64_t)m->scriptCount();
			d["music_track"] = toGodot(m->currentTrack());
			d["music_tracks_started"] = (int64_t)m->stats().tracksStarted;
			d["music_track_failures"] = (int64_t)m->stats().trackFailures;
			d["music_scripts_run"] = (int64_t)m->stats().scriptsRun;
			Dictionary un;
			for (const auto &kv : m->stats().unported)
			{
				un[toGodot(kv.first)] = (int64_t)kv.second;
			}
			d["music_unported"] = un;
		}
	}
	PackedStringArray stops;
	for (const std::string &l : LiveGameAudio::acceptanceStops())
	{
		stops.push_back(toGodot(l));
	}
	for (const std::string &l : MusicScripts::acceptanceStops())
	{
		stops.push_back(toGodot(l));
	}
	for (const std::string &l : EvaDamage::acceptanceStops()) // lane EVADAMAGE-1
	{
		stops.push_back(toGodot(l));
	}
	d["stops"] = stops;
	return d;
}

GameWorld::GameWorld()
{
	m_choice.identityFor = [this](SimulationProfile p) { return profileIdentityFor(p); }; // lane UBERJOIN-1
}

GameWorld::~GameWorld()
{
	releaseGameClients(); // already done for a node that was freed (NOTIFICATION_PREDELETE)
	// the game before the world and the assets it points into
	m_spellStore.reset(); // lane SPELL-2 (review r1): the spell book screens hold the game's player and templates: they go before it
	m_spellBar.reset();
	m_cahCameraOffsetValid = false;
	m_placedSites.clear();
	restoreClientPool(); // lane PERF-CLIENT: the client job pool has its full size again
	// This node owns both objects. A normal restart or return to the lobby
	// uses clear_scene instead and must still rebuild the base rules.
	if (m_world) m_world->retire();
	m_game.reset();
	m_clientRuntime.reset();
	m_treeTopple.reset(); // lane SPELL-3
}

// what points at the running game and at child nodes. The children are freed before the destructor runs, so it goes at NOTIFICATION_PREDELETE
void GameWorld::releaseGameClients()
{
	m_netSession.reset(); // MP-1: the session points at the game
	releaseLocalDrivers(); // lane MP-2: the recording / replay driver too
	if (m_game)
	{
		m_game->drainFrames(); // the logic thread sends its effects and sounds to the ones below: it has nothing left to run when they go
	}
	m_audio.reset(); // AUDIO-2: the audio side reads the game
	m_weather.reset(); // lane WEATHER-1: the weather (its sound, its terrain uniforms) before the effect player and the game
	m_liveFX.reset(); // lane FX-2: the effect player (a child node) leaves the logic and the drawables before they go
}

void GameWorld::_notification(int what)
{
	if (what == NOTIFICATION_PREDELETE)
	{
		releaseGameClients();
		return;
	}
	// lane RENDERWAIT-1: the client window of each render frame opens before any node's process (SceneTree process_frame) and ends when this frame's logic
	// frames are queued (LiveGame::advance), at the latest before the frame is drawn (RenderingServer frame_pre_draw)
	if (what == NOTIFICATION_ENTER_TREE)
	{
		get_tree()->connect("process_frame", callable_mp(this, &GameWorld::beginClientWindow));
		RenderingServer::get_singleton()->connect("frame_pre_draw", callable_mp(this, &GameWorld::endClientWindow));
	}
	if (what == NOTIFICATION_EXIT_TREE)
	{
		endClientWindow();
		get_tree()->disconnect("process_frame", callable_mp(this, &GameWorld::beginClientWindow));
		RenderingServer::get_singleton()->disconnect("frame_pre_draw", callable_mp(this, &GameWorld::endClientWindow));
	}
	// lane RENDER-3 (S-831): this node's transparent shaders output gamma-space values; the camera that shows them composites the transparent pass in
	// gamma space (GodotGammaComposite.h)
	if (what == NOTIFICATION_READY)
	{
		set_process_internal(true);
	}
	if (what == NOTIFICATION_READY || what == NOTIFICATION_INTERNAL_PROCESS)
	{
		GammaComposite::ensure(this);
	}
}

void GameWorld::beginClientWindow()
{
	if (m_game)
	{
		m_game->beginClientWindow();
	}
}

void GameWorld::endClientWindow()
{
	if (m_game)
	{
		m_game->endClientWindow();
	}
}

bool GameWorld::is_logic_held() const
{
	return !m_game || m_game->logicHeld();
}

String GameWorld::logic_failure() const
{
	return m_game ? toGodot(m_game->logicFailure()) : String();
}

void GameWorld::crash_test_logic()
{
	if (m_game && OS::get_singleton()->is_debug_build())
	{
		m_game->setWorkerFrameFailure("a deliberate failure (--crash-test-logic)");
	}
}

Dictionary GameWorld::get_client_window_stats() const
{
	Dictionary d;
	if (!m_game)
	{
		return d;
	}
	const LiveGame::ClientWindowStats w = m_game->clientWindowStats();
	d["opened"] = (int64_t)w.opened;
	d["missed"] = (int64_t)w.missed;
	d["parks"] = (int64_t)w.parks;
	d["park_timeouts"] = (int64_t)w.parkTimeouts;
	d["window_ms"] = w.windowMs;
	d["max_window_ms"] = w.maxWindowMs;
	d["unended"] = (int64_t)w.unended;
	d["input_holds"] = (int64_t)w.inputHolds;
	d["worker_held_ms"] = w.workerHeldMs;
	return d;
}

void GameWorld::_process(double delta)
{
	if (m_autoAdvance && (!m_game || m_game->logicFailure().empty())) // lane WORKERFAIL-1: a stopped logic is not driven (game.gd ends the game)
	{
		advance(delta);
	}
}

Dictionary GameWorld::setup(const Ref<RetailFileSystem> &fs)
{
	Dictionary result;
	Array errors;
	if (fs.is_null() || !fs->is_mounted() || fs->archive_fs() == nullptr)
	{
		errors.push_back("retail file system is not mounted");
	}
	else if (!m_world || m_fs != fs)
	{
		releaseGameClients();
		m_spellStore.reset(); // lane SPELL-2 (review r1): the spell book screens hold the game's player and templates: they go before it
		m_spellBar.reset();
		m_cahCameraOffsetValid = false;
		m_placedSites.clear();
		restoreClientPool(); // lane PERF-CLIENT: the client job pool has its full size again
		m_game.reset();
		m_clientRuntime.reset();
	m_treeTopple.reset(); // lane SPELL-3
		reset_streaks(); // the streak texture factory references the previous archive file system
		if (m_fxPlayer)
		{
			// PORT-330 port fix: the FX player (kept across setups) holds the old world's FXList parse services; they go with that world, so
			// the player and its playback must not keep the pointer when this setup fails before the FX block hands them the new world's
			m_fxPlayer->setParseServices(nullptr);
		}
		// The old world's pending reset must join while its mount is still owned.
		m_world.reset(new RetailObjectWorld(*fs->archive_fs()));
		m_fs = fs;
		m_options.reset(new MapObjectOptions());
		std::string error;
		const double t0 = nowMs();
		if (!m_world->load(&error))
		{
			errors.push_back(toGodot(error));
			m_world.reset();
		}
		else if (!MapObjectGameData::load(*fs->archive_fs(), *m_options, &error) || !MapObjectGameData::loadPlayerTemplates(*fs->archive_fs(), *m_options, &error) ||
			!MapCreationHooks::load(*fs->archive_fs(), m_options->creationScripts, &error))
		{
			errors.push_back(toGodot(error));
			m_world.reset();
		}
		else
		{
			// lane MODS-3 (S-5306): with a mod mounted, a file the mod's data cannot parse is what retail meets too: the rest of that file is skipped
			// (INI::loadSubsystemFiles) and the game goes on. The errors are reported (mod_data_errors, printed), the game starts. Retail data has none, so
			// without a mod every error stays fatal (a port bug)
			const bool modded = !fs->modIdentity().empty();
			Array modDataErrors;
			for (const SubsystemLoadReport::FileError &e : m_world->report().errors)
			{
				(modded ? modDataErrors : errors).push_back(toGodot(e.file + ": " + e.message));
			}
			if (!modDataErrors.is_empty())
			{
				UtilityFunctions::print("GameWorld: S-5306: the mod's data has ", modDataErrors.size(),
					" INI error(s); as retail, the rest of each failing file is skipped and the game goes on:");
				for (int64_t i = 0; i < modDataErrors.size(); ++i)
				{
					UtilityFunctions::print("GameWorld:   ", modDataErrors[i]);
				}
			}
			result["mod_data_errors"] = modDataErrors;
			result["seconds"] = timing::elapsedSeconds(t0);
			result["templates"] = (int64_t)m_world->things().templateCount();
			result["factions"] = (int64_t)m_world->setupPlayerTemplates().playableSideIndices().size();
			UserMapCache::Report userMaps;
			if (!IniSkirmishSetupSource::loadMapCache(*fs->archive_fs(), m_mapCache, &error, &userMaps))
			{
				errors.push_back(toGodot("map cache: " + error));
				m_world.reset();
			}
			// issue #627 (S-5160): the user maps listed with the official ones, and every user map that could not be listed, by path and reason
			Dictionary userMapReport;
			Array userMapProblems;
			for (const std::string &problem : userMaps.problems)
			{
				userMapProblems.push_back(toGodot(problem));
				UtilityFunctions::print("GameWorld: user maps: ", toGodot(problem));
			}
			userMapReport["folder"] = toGodot(userMaps.folder);
			userMapReport["cached"] = (int64_t)userMaps.cached;
			userMapReport["rebuilt"] = (int64_t)userMaps.rebuilt;
			userMapReport["problems"] = userMapProblems;
			result["user_maps"] = userMapReport;
			m_settings.reset(new GameLogicSettings());
			if (!GameLogicSettingsLoader::load(*fs->archive_fs(), *m_settings, &error))
			{
				errors.push_back(toGodot("settings: " + error));
				m_world.reset();
			}
			m_source = fs->renderW3DSource(); // lane SDK-0: the drawables' (render) assets, asset packs in front; LiveGame's launch bones read m_fs
			m_assets.reset(new WW3DAssetManager(*m_source));
			// lane FX-2: the effect player of the live games (FXParticleSystem.ini / FXList.ini through FX-1's FXPlayer), a child kept across loads
			if (!m_fxPlayer)
			{
				m_fxPlayer = memnew(FXPlayer);
				m_fxPlayer->set_name("LiveFX");
				add_child(m_fxPlayer);
			}
			// PORT-330 (S-190): the FXList blocks the FX player parses are checked against the same TheAudio / TheEva tables the world loaded.
			// Port fix: a world the map cache or the settings dropped above leaves none (the services went with it), never a dangling pointer
			m_fxPlayer->setParseServices(m_world ? m_world->fxListParseServices() : nullptr);
			// the FX files are read with the #define table retail's FX load sees (macros a mod defines in an earlier file, e.g. Water.ini #include);
			// a world whose load never reached the FX subsystems is an error, never the GameData macros alone
			Dictionary fx;
			if (m_world && m_world->report().macrosBeforeFXTaken)
			{
				fx = m_fxPlayer->setupWithMacros(fs, m_world->report().macrosBeforeFX);
			}
			else if (m_world)
			{
				errors.push_back("FX: the object world's INI load did not reach TheFXParticleSystemManager (no FX macro table)");
			}
			else
			{
				fx = m_fxPlayer->setup(fs);
			}
			m_fxSetupErrors = fx.get("errors", Array());
			for (int64_t i = 0; i < m_fxSetupErrors.size(); ++i)
			{
				const String line = String("FX: ") + String(m_fxSetupErrors[i]);
				if (modded)
				{
					// lane MODUI-1: the effect files follow the same S-5306 rule (FXPlayback::loadRetailData loads each file up to its error, as
					// retail's INI::loadSubsystemFiles): Ennorath's FXList.ini names an undefined macro and the game stopped before the main menu
					UtilityFunctions::print("GameWorld: S-5306: the mod's effect data: ", line, " (the rest of that file is skipped, as retail)");
					modDataErrors.push_back(line);
				}
				else
				{
					errors.push_back(line);
				}
			}
			result["mod_data_errors"] = modDataErrors;
		}
	}
	result["ok"] = errors.is_empty();
	result["errors"] = errors;
	return result;
}

int GameWorld::rules_reset_progress() const
{
	return m_world ? m_world->resetProgress() : 100;
}

void GameWorld::clear_scene(const Callable &restartFrame)
{
	// A local restart or exit can repaint the shell between teardown phases. Keep all
	// resource destruction on the main thread and never step the old simulation.
	const bool restarting = restartFrame.is_valid();
	double lastDraw = nowMs();
	auto pump = [&]() {
		if (restarting && nowMs() - lastDraw >= 33.0)
		{
			restartFrame.call();
			lastDraw = nowMs();
		}
	};
	m_endGame.reset(); // lane END-1: the end sequence of the game that goes
	m_endGameRequests.clear();
	m_endGameFrame = 0;
	// lane RENDERWAIT-1 r3 (Sol r2): what the render side deferred for the game that goes (its script requests and their audio, the effects' time, the
	// network overlay's hash) must not reach the next game's audio, player and objects. (LiveGame's pending input goes with the game; the HUD's deferred
	// presses with the HUD)
	m_pendingScriptAudio.clear();
	m_pendingScriptRequests.clear();
	m_untakenScriptRequests = Array(); // lane SAVEUIHELD-1
	m_fxPendingDt = 0.0;
	m_netHash = 0;
	m_netHashFrame = 0;
	releaseGameClients();
	if (m_fxPlayer)
	{
		m_fxPlayer->clear();
	}
	m_spellStore.reset(); // lane SPELL-2 (review r1): the spell book screens hold the game's player and templates: they go before it
	m_spellBar.reset();
	m_cahCameraOffsetValid = false;
	m_placedSites.clear();
	restoreClientPool(); // lane PERF-CLIENT: the client job pool has its full size again
	pump();
	// The last world claim reloads the base rules if the map modified them.
	if (restarting)
	{
		IniLoadProgress repaint(pump);
		m_game.reset();
	}
	else
	{
		m_game.reset(); // the objects (and through them the drawables) first
	}
	pump();
	m_blobSpecs.clear(); // lane BLOBSHADOW-1 (review): keyed by template, module and state addresses, which the next map's data may reuse
	m_decalSpecs.clear(); // lane DRAWDECAL-1: the same keys
	m_decalShadows.clear();
	m_decalFades.clear();
	m_clientRuntime.reset();
	m_treeTopple.reset(); // lane SPELL-3
	for (uint32_t id = 0; id < m_views.size(); ++id)
	{
		remove_view(id);
		if (id % 64 == 0) pump();
	}
	m_views.clear();
	m_dynamicModels.clear();
	m_staticModels.clear();
	m_prewarmQueue.clear();
	m_prewarmCursor = 0;
	m_prewarmNextMs = 0.0;
	m_prewarmBuilt = m_prewarmFailed = 0;
	m_buffInstances.clear(); // lane SPELL-4: the buffs' instances went with the instancer
	m_staticId = m_dynamicId = 0;
	m_textureClock = 0.0;
	m_animatedDrawables = 0;
	m_streaks.clear();
	m_streakNode = nullptr; // freed with the other children below
	m_streakMesh.unref();
	m_streakDiag.beginScene(); // the failed keys and their messages together: the next load asks and reports again (review r2)
	for (int64_t i = get_child_count() - 1; i >= 0; --i)
	{
		Node *c = get_child(i);
		if (c == m_fxPlayer)
		{
			continue; // lane FX-2: kept across loads (its stores are the mounted data's)
		}
		remove_child(c);
		c->queue_free();
		pump();
	}
}

// lane GLOW-1 (S-5231): a model draw module's GlowEnabled / GlowEmissive (module data + 0x128 / + 0x129, RW 0x4C518B): 0 none, 1 glows, 2 glows emissive only
// lane SELWALL-1: a drawable whose models receive the selection decals: KINDOF_WALK_ON_TOP_OF_WALL, the casters RotWK's decal projection collects
// (W3DProjectedShadowManager RW 0x50C876 .. 0x50C8B1: iterateObjectsInRange with that bit; the retail maps' bridges are such objects, S-161). INFERENCE
// (S-2522): every such model receives the decals over it, not RotWK's at most 16 objects within sqrt(sx^2 + sy^2) + 50 of the decal
static bool selectionDecalReceiver(const Drawable *d)
{
	static const int bit = ObjectTemplateInfoBuilder::kindOfIndex("WALK_ON_TOP_OF_WALL");
	return d && d->isKindOfIndex(bit);
}

static int staticGlowOf(const ModuleData *data)
{
	const W3DModelDrawModuleData *md = dynamic_cast<const W3DModelDrawModuleData *>(data);
	return md && md->m_glowEnabled ? (md->m_glowEmissive ? 2 : 1) : 0;
}

// stops S-115 / S-5015: a W3DFloorDraw's WeatherTexture of the map's weather (the first entry, as RW 0x4CFA9A picks a streak's) replaces the floor model's
// texture: every texture of the model ("*"; 92 of the 96 retail floor models that set one have a single texture, the other four none or one name the
// extractor split). INFERENCE: the floor draw's own routine was not read. Empty for any other draw module or when no entry has the weather.
static std::vector<TextureSwap> floorWeatherSwaps(const ModuleData *data, int weather)
{
	std::vector<TextureSwap> swaps;
	if (const W3DFloorDrawModuleData *fd = dynamic_cast<const W3DFloorDrawModuleData *>(data))
	{
		for (const std::pair<int, std::string> &w : fd->m_weatherTextures)
		{
			if (w.first == weather)
			{
				swaps.emplace_back("*", w.second);
				break;
			}
		}
	}
	return swaps;
}

void GameWorld::build_static_layer(W3DInstancer *staticInst, const Ref<RetailFileSystem> &fs, Dictionary &report, Array &errors, Array &stops, const LoadWork &work)
{
	staticInst->set_shadow_receiving(true);
	const Dictionary s = staticInst->setup(fs);
	if (!(bool)s["ok"])
	{
		const Array e = s["errors"];
		for (int64_t i = 0; i < e.size(); ++i)
		{
			errors.push_back(e[i]);
		}
	}
	staticInst->set_house_colors_enabled(false); // client-only trees and props have no owner
	staticInst->Set_Object_Shroud(true); // vegetation.fxo's ShroudSampler; RW 0x4EE041 (the prop buffer's shroud pass)
	staticInst->set_auto_update(false);
	staticInst->set_draw_culling(m_drawCulling); // lane GPUPERF-2: the trees and props off screen leave the draw
	m_clientRuntime.reset(new MapObjectRuntime(*m_assets));
	m_clientRuntime->build(m_game->clientOnly(), false);
	m_treeTopple.reset(new TreeTopple()); // lane SPELL-3
	m_treeViews.clear();
	m_footprintViews.clear(); // lane TREES1
	m_vegSway.reset(); // lane VISUAL-2
	m_swayTypeCounts.fill(0);
	m_treeEventsSeen = 0;
	size_t instances = 0, missing = 0, props = 0, hiddenProps = 0;
	size_t processed = 0;
	for (MapPlacedModel &p : m_clientRuntime->models())
	{
		if (work) work(processed++, m_clientRuntime->models().size());
		props += p.kind == W3D_DRAWKIND_PROP ? 1 : 0;
		if (propHidden(p.kind))
		{
			++hiddenProps; // not drawn; the map object, its fate and the client's random numbers are those of every other level
			continue;
		}
		if (p.missingModel)
		{
			++missing;
			continue;
		}
		const MapObjectDrawable &d = m_game->clientOnly().drawables[p.drawable];
		const Transform3D xf = toTransform(d.basis, d.position, d.scale);
		// stop S-5015: a model draw's state swaps textures (a rock's or a civilian building's SNOW state on a snowy map): its own model variant
		std::vector<TextureSwap> swaps;
		if (p.draw)
		{
			W3DDrawPoseView view;
			p.draw->poseView(view);
			swaps = *view.textureSwaps;
		}
		else if (p.kind == W3D_DRAWKIND_FLOOR && p.module < d.draws.size())
		{
			swaps = floorWeatherSwaps(d.draws[p.module].data, m_streakWeather); // a map-placed building's floor (bib) on a snowy map
		}
		else if (p.kind == W3D_DRAWKIND_TREE && !p.textureName.empty())
		{
			// RW 0x4E8C1B / RW 0x4EC9B5: W3DShrubBuffer / W3DTreeBuffer keys tree types by (ModelName, TextureName) and applies TextureName
			swaps.emplace_back("*", p.textureName);
		}
		const bool isTree = p.kind == W3D_DRAWKIND_TREE; // RW 0x4E6753 / 0x4E699E / 0x4E9BD5: trees and shrubs draw with Vegetation.fx
		const bool isFloor = p.kind == W3D_DRAWKIND_FLOOR; // the floor buffer's state (W3D_Apply_Floor_State)
		const std::string key = AsciiStringUtil::lowered(p.modelName) + W3DInstancer::Texture_Swap_Suffix(swaps) + (isTree ? "#veg" : isFloor ? "#floor" : "");
		auto it = m_staticModels.find(key);
		int64_t model;
		if (it == m_staticModels.end())
		{
			staticInst->Set_Build_Texture_Swaps(swaps);
			staticInst->Set_Build_Vegetation(isTree);
			staticInst->Set_Build_Floor(isFloor);
			model = staticInst->add_model(toGodot(p.modelName));
			m_staticModels[key] = model;
		}
		else
		{
			model = it->second;
		}
		const int64_t instance = model < 0 ? -1 : staticInst->add_instance(model, xf, String(), 0.0, 1.0);
		if (instance < 0)
		{
			++missing;
			continue;
		}
		++instances;
		// lane TREES1: a shrub or prop a construction or a felled tree may remove
		if (p.kind != W3D_DRAWKIND_FLOOR)
		{
			const auto *module = p.module < d.draws.size() ? dynamic_cast<const W3DModelDrawModuleData *>(d.draws[p.module].data) : nullptr;
			staticInst->set_instance_shadow_caster(instance, ObjectShadow::casterKind(d.info ? d.info->tmpl : nullptr, module,
				p.draw ? p.draw->currentModelState() : nullptr)); // lane MAPCAST-1
		}
		if (d.fate == MAPOBJ_CLIENT_SHRUB || d.fate == MAPOBJ_CLIENT_PROP)
		{
			FootprintView f;
			f.instance = instance;
			f.position = d.position;
			f.scale = d.scale;
			f.prop = d.fate == MAPOBJ_CLIENT_PROP;
			m_footprintViews.push_back(f);
		}
		// lane SPELL-3: a tree the logic may topple (its TerrainTrees client id is the map object index + 1, S-930)
		if (p.kind == W3D_DRAWKIND_TREE && p.module < d.draws.size())
		{
			if (const W3DTreeDrawModuleData *td = dynamic_cast<const W3DTreeDrawModuleData *>(d.draws[p.module].data))
			{
				// lane VISUAL-2: RW 0x4EC93A, the tree's sway type (TaintedTree: none, else GameClientRandomValue(1, 10)); the buffer's sway starts with
				// the first tree (W3DVegetationSway.h)
				const int swayType = W3DVegetationSway::treeSwayType(td->m_taintedTree, m_clientRuntime->random());
				staticInst->set_instance_sway(instance, swayType);
				++m_swayTypeCounts[(size_t)swayType];
				if (!m_vegSway)
				{
					m_vegSway.reset(new W3DVegetationSway());
				}
				m_treeTopple->add((std::uint32_t)d.objectIndex + 1u, d.position, td);
				ToppleTreeView v;
				v.instance = instance;
				std::copy(d.basis, d.basis + 9, v.basis);
				v.position = d.position;
				v.scale = d.scale;
				m_treeViews.push_back(v);
			}
		}
	}
	Dictionary d;
	d["instances"] = (int64_t)instances;
	d["models"] = (int64_t)m_staticModels.size();
	d["missing"] = (int64_t)missing;
	d["props"] = (int64_t)props; // the map's W3DPropDraw models, at every level
	d["hidden_props"] = (int64_t)hiddenProps;
	d["runtime_errors"] = toArray(m_clientRuntime->report().errors);
	report["client_only"] = d;
	for (const std::string &e : m_clientRuntime->report().errors)
	{
		errors.push_back(toGodot(e));
	}
	for (const std::string &st : m_clientRuntime->report().stops)
	{
		stops.push_back(toGodot(st));
	}
}

Dictionary GameWorld::load_map(const String &map_name, const Dictionary &options)
{
	if (WindowsCrashDump::reassertHandlers())
		UtilityFunctions::push_warning("CRASH a crash handler was replaced; restored OpenBFME handlers before match loading");
	LiveGame::Options lo;
	lo.mapName = toNative(map_name);
	lo.seed = (std::uint32_t)optInt(options, "seed", 1);
	lo.defaultStartingCash = (std::uint32_t)optInt(options, "default_cash", 0); // 0: the game's DefaultStartingCash
	lo.maxFramesPerAdvance = (int)optInt(options, "max_frames_per_advance", 10);
	lo.sixTickPacing = optBool(options, "six_tick_pacing", false);
	// SMOOTH-1 (S-810): the logic on its worker thread (default) or on the main thread (the single-thread fallback); the presentation delay in seconds
	lo.logicThread = optBool(options, "logic_thread", false); // load_map (viewers, scripted tests): the main thread unless asked
	lo.presentationDelaySeconds = options.has("presentation_delay") ? (double)options["presentation_delay"] : (lo.logicThread ? 0.03 : 0.0);
	lo.hashEveryFrame = optBool(options, "hash_every_frame", false);
	lo.campaign = optBool(options, "campaign", false);         // lane SCRIPT-1: a campaign mission (single player game, the map's sides and scripts)
	// lane BFME2CAMP1: "carryover_campaign": the named campaign's first-mission carry-over (its fresh records and its first mission's
	// DelayCarryoverSpawningOf), as GameWorld.start_campaign_mission gives mission 0 (viewers' captures of a campaign's first mission)
	if (options.has("carryover_campaign") && m_world)
	{
		if (const LinearCampaign *c = m_world->linearCampaigns().find(toNative(String(options["carryover_campaign"]))))
		{
			if (!c->missions.empty())
			{
				lo.campaignCarryover = true;
				lo.carryover = CampaignCarryover::beginCampaign(c->carryoverUnits);
				lo.carryoverDelayed = c->missions[0].delayCarryover;
			}
		}
	}
	m_testHooks = optBool(options, "test_hooks", false);       // lane SCRIPT-2: the viewer's scripted captures (map_viewer --cine-drive)
	lo.mapScripts = (int)optInt(options, "map_scripts", -1);  // lane SCRIPT-1: -1 auto, 0 off, 1 on
	if (options.has("starting_money"))
	{
		lo.slots.startingMoney = (long long)(int64_t)options["starting_money"];
	}
	if (options.has("slots"))
	{
		const Array slots = options["slots"];
		for (int64_t i = 0; i < slots.size(); ++i)
		{
			const Dictionary sd = slots[i];
			SkirmishPlayer sp;
			sp.name = toNative((String)sd["player"]);
			sp.faction = toNative((String)sd["faction"]);
			sp.human = optBool(sd, "human", false);
			sp.team = (int)optInt(sd, "team", -1);
			sp.color = (std::uint32_t)optInt(sd, "color", 0);
			sp.startIndex = (int)optInt(sd, "start_index", (int64_t)i);
			sp.isPreorder = optBool(sd, "preorder", false);
			if (sd.has("create_a_hero"))
			{
				// lane HERO-2: the slot's Create-a-Hero record (get_create_a_hero_record at the setup), installed by the game start (LiveGame::load)
				const PackedByteArray b = sd["create_a_hero"];
				std::vector<std::uint8_t> bytes((size_t)b.size());
				for (int64_t k = 0; k < b.size(); ++k)
				{
					bytes[(size_t)k] = b[k];
				}
				SkirmishGameSlot slot;
				std::string why;
				if (!slot.setCreateAHeroBytes(bytes, &why))
				{
					Dictionary result;
					Array errors;
					errors.push_back(toGodot("load_map: slot " + std::to_string(i) + " " + why));
					result["ok"] = false;
					result["errors"] = errors;
					return result;
				}
				sp.hasCreateAHero = true;
				sp.createAHero = slot.createAHero;
			}
			lo.slots.players.push_back(sp);
		}
	}
	// lane CAH-1: `terrain` (default false) builds the map's terrain under this node too, as start_new_game does (the Create-a-Hero builder's map mode)
	return load_internal(lo, map_name, options, Callable(), optBool(options, "terrain", false));
}

Dictionary GameWorld::prepare_new_game(const Dictionary &message)
{
	// Resolution uses the independent setup templates. If the player pressed
	// Play immediately after Continue, join in start_new_game after the load
	// screen is visible, before creating or running the simulation.
	const auto worldContext = m_world && !m_world->resetPending() ? m_world->enterContext() : nullptr;
	Dictionary result;
	Array errors;
	result["ok"] = false;
	result["errors"] = errors;
	if (m_fs.is_null() || !m_world || !m_settings)
	{
		errors.push_back("GameWorld.setup has not run");
		return result;
	}
	NewGameMessage in;
	std::string error;
	if (!newGameFromDictionary(message, in, &error))
	{
		errors.push_back(toGodot(error));
		return result;
	}
	if (in.game.simulationProfile != m_choice.current)
	{
		// lane UBER-1: the game's profile is the setup's (the player's option or the LAN host's); this world runs and records another: refused, never mixed
		errors.push_back(toGodot(std::string("the game's mode is ") + performanceModeName(in.game.simulationProfile) + ", this player's is " +
			performanceModeName(m_choice.current) + " (Options > Mode)"));
		return result;
	}
	if (!m_netStarted) // a network game's setup is the host's
	{
		UserMapCache::stateMapFiles(m_mapCache, in.game);
	}
	auto start = std::make_unique<NewGameStart>(RandomAlgorithm::ZH_CarryChain);
	if (!NewGame::prepareNewGame(in, m_world->setupPlayerTemplates(), *m_settings, m_mapCache, RandomAlgorithm::ZH_CarryChain, *start, &error))
	{
		errors.push_back(toGodot(error));
		return result;
	}
	if (m_netStarted)
	{
		start->localSlot = m_netStart.gameSlot(m_netStart.localSlot); // MP-1: tactical player slot (the online battle's authenticated relay slot stays original)
		start->observer = m_netStart.spectatorIndex >= 0; // lane ONLINE-3: a spectator watches as the ReplayObserver side
	}
	result["resolved"] = newGameToDictionary(start->message);
	m_recordMessage = start->message; // lane ONLINEHUB-1
	m_recordLocalSlot = start->observer ? -1 : start->localSlot;
	result["map"] = toGodot(start->mapName);
	result["local_slot"] = start->localSlot;
	result["notes"] = toArray(start->notes);
	result["rng_state"] = (int64_t)start->random.seedArray()[0];
	m_start = std::move(start);
	m_startMessage = in; // lane MP-2: a recording's header holds the message before its random choices were resolved
	m_pendingReplay.reset();
	result["ok"] = true;
	return result;
}

Dictionary GameWorld::start_new_game(const Dictionary &options)
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr; // this world's stores and audio validator while it runs (several worlds may live)
	if (!m_start)
	{
		Dictionary report;
		Array errors;
		errors.push_back("prepare_new_game has not run (or failed)");
		report["errors"] = errors;
		report["ok"] = false;
		return report;
	}
	if (m_start->message.game.simulationProfile != m_choice.current)
	{
		// lane UBER-1 (review): the profile changed between prepare and start (set_simulation_profile in between): the prepared game is not started
		Dictionary report;
		Array errors;
		errors.push_back(toGodot(std::string("the prepared game's mode is ") + performanceModeName(m_start->message.game.simulationProfile) +
			", this player's is now " + performanceModeName(m_choice.current)));
		report["errors"] = errors;
		report["ok"] = false;
		return report;
	}
	LiveGame::Options lo;
	lo.start = m_start.get();
	lo.maxFramesPerAdvance = (int)optInt(options, "max_frames_per_advance", 10);
	lo.sixTickPacing = optBool(options, "six_tick_pacing", false);
	// SMOOTH-1 (S-810): the logic on its worker thread (default) or on the main thread (the single-thread fallback); the presentation delay in seconds
	lo.logicThread = optBool(options, "logic_thread", m_logicThreadDefault); // the game (start_new_game): the worker unless switched off
	lo.presentationDelaySeconds = options.has("presentation_delay") ? (double)options["presentation_delay"] : (lo.logicThread ? 0.03 : 0.0);
	lo.hashEveryFrame = optBool(options, "hash_every_frame", false);
	Callable progress;
	if (options.has("progress"))
	{
		progress = options["progress"];
	}
	m_testHooks = optBool(options, "test_hooks", false);
	Dictionary report = load_internal(lo, toGodot(m_start->mapName), options, progress, true);
	// WOTR2 milestone 6: a War of the Ring battle is recorded too (replay format 12 carries its start, NewGameMessage::livingWorldBattle)
	if ((bool)report.get("ok", false) && options.has("record") && !m_netStarted)
	{
		// lane MP-2: every skirmish is recorded (MP-1's ReplayWriter behind a driver without a network: the local commands run on the next frame as before)
		m_recordPath = std::string(String(options["record"]).utf8().get_data());
		m_localWriter = std::make_unique<ReplayWriter>();
		m_localWriter->setKeepCopy(true); // lane SAVE-2: a save takes the log so far from memory
		ReplayHeader h;
		h.game = m_startMessage;
		h.recordingSlot = m_start->localSlot;
		h.algorithm = RandomAlgorithm::ZH_CarryChain;
		h.profile = net_profile();
		std::string error;
		if (!m_localWriter->open(m_recordPath, h, &error))
		{
			Array errors = report.get("errors", Array());
			errors.push_back(toGodot("recording: " + error));
			report["errors"] = errors;
			m_localWriter.reset();
		}
		else
		{
			m_localDriver = std::make_unique<LockstepDriver>(nullptr, m_localWriter.get());
			RegisterLogicCRCHandler(m_game->dispatch());
			m_game->setFrameDriver(m_localDriver.get());
		}
		report["recording"] = toGodot(m_recordPath);
	}
	if ((bool)report.get("ok", false))
	{
		startEndGame(); // lane END-1
		Array stops = report.get("stops", Array());
		for (const std::string &l : EndGameController::stopLines())
		{
			stops.push_back(toGodot(l));
		}
		report["stops"] = stops;
		if (!m_endGameErrors.empty())
		{
			Array errors = report.get("errors", Array());
			for (const std::string &e : m_endGameErrors)
			{
				errors.push_back(toGodot(e));
			}
			report["errors"] = errors;
			report["ok"] = false;
		}
	}
	return report;
}

Dictionary GameWorld::load_internal(const LiveGame::Options &loIn, const String &map_name, const Dictionary &options, const Callable &progress, bool withTerrain)
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr; // this world's stores and audio validator while it runs (several worlds may live)
	const double loadStartMs = nowMs();
	LoadProfile profile;
	Dictionary report;
	Array errors, stops;
	Dictionary timings;
	m_detailTiers = s_detailTiers;
	W3DMaterialFactory::Set_Shader_Material_Replacement(m_detailTiers.shaderMaterialReplacement); // before the first model of the game is built
	report["detail_tiers"] = detailTiersDictionary(m_detailTiers);
	report["errors"] = errors;
	report["stops"] = stops;
	report["timings_ms"] = timings;
	report["map"] = map_name;
	report["ok"] = false;
	m_report = report;
	auto fail = [&](const std::string &message) -> Dictionary {
		errors.push_back(toGodot(message));
		report["ok"] = false;
		UtilityFunctions::push_error("GameWorld: ", toGodot(message));
		m_report = report;
		return report;
	};
	if (m_fs.is_null() || !m_world || !m_assets)
	{
		return fail("GameWorld.setup has not run");
	}
	clear_scene();
	m_animations = optBool(options, "animations", true);
	m_houseColors = optBool(options, "house_colors", true);
	m_textureAnimation = optBool(options, "texture_animation", true);

	LiveGame::Options lo = loIn;
	lo.heroStatsProfile = m_heroStatsProfile;
	lo.heroStatsMessage = [](const std::string &message) { UtilityFunctions::print(toGodot(message)); };
	// Counts for later phases only exist after earlier ones finish. Reserve an estimated
	// weight per phase, then advance by completed items. Keep retail milestones in the report.
	// The local skirmish shell draws the actual camera and HUD before revealing them.
	const bool warmView = !m_netStarted && !m_warBattle && optBool(options, "warm_match_view", false);
	const bool weighted = progress.is_valid() && (bool)options.get("weighted_progress", false);
	int lastPercent = -1;
	auto present = [&](int percent, const char *stage, bool drawRequired = false) {
		if (weighted && (percent > lastPercent || drawRequired))
		{
			lastPercent = percent;
			progress.call(percent, String(stage));
		}
	};
	if (progress.is_valid())
	{
		lo.progress = [progress, weighted, warmView, previous = -1](int percent) mutable {
			if (!weighted)
			{
				progress.call(percent);
				return;
			}
			const int value = percent * (warmView ? 13 : 20) / 95;
			if (value > previous)
			{
				previous = value;
				progress.call(value, String("Preparing match"));
			}
		};
	}
	m_netSession.reset(); // MP-1: the session points at the game
	releaseLocalDrivers(); // lane MP-2: the recording / replay driver too
	m_audio.reset(); // AUDIO-2: the audio side reads the game
	m_cahCameraOffsetValid = false;
	m_game.reset(new LiveGame(*m_world, *m_fs->archive_fs(), *m_assets, *m_options));
	// Pause and playback speed belong to this node and can survive a failed Watch or an abandoned game.
	// Start the new game independently; replay and pause controls may override these after loading.
	m_paused = false;
	m_timeScale = 1.0;
	// lane WORKERFAIL-1: game.gd stops the game with this text (logic_failure); printed at once, on the worker, so the session log has it whatever happens next
	m_game->setLogicFailureHandler([](const std::string &text) { UtilityFunctions::printerr(toGodot("GAME logic worker stopped " + text)); });
	m_game->setRenderInterpolation(m_renderInterpolation);
	// lane RENDERWAIT-1: a blocking wait on the logic worker names its script caller (the innermost GDScript frame: the C++ site of a bound query is
	// the query itself, the script line says who asked)
	m_game->setWaitSiteDetail([]() -> std::string {
		const TypedArray<Ref<ScriptBacktrace>> traces = Engine::get_singleton()->capture_script_backtraces(false);
		for (int64_t i = 0; i < traces.size(); ++i)
		{
			const Ref<ScriptBacktrace> bt = traces[i];
			if (bt.is_valid() && bt->get_frame_count() > 0)
			{
				const String where = bt->get_frame_file(0).get_file() + ":" + String::num_int64(bt->get_frame_line(0)) + " " + bt->get_frame_function(0);
				return std::string(where.utf8().get_data());
			}
		}
#if defined(__GLIBC__)
		// no script on the stack (an engine callback: input, a signal): the native callers inside this library, as offsets for addr2line (diagnostic)
		void *frames[12];
		const int n = backtrace(frames, 12);
		std::string native;
		for (int i = 1; i < n; ++i)
		{
			Dl_info info;
			if (dladdr(frames[i], &info) && info.dli_fname && std::strstr(info.dli_fname, "openbfme"))
			{
				char buf[32];
				std::snprintf(buf, sizeof(buf), "%s0x%zx", native.empty() ? "native " : " ", (size_t)((const char *)frames[i] - (const char *)info.dli_fbase));
				native += buf;
			}
		}
		return native;
#else
		return std::string();
#endif
	});
	double t0 = nowMs();
	std::string error;
	const bool gameLoaded = m_game->load(lo, &error); // joins the background reset of the rules (RetailObjectWorld::beginGame)
	if (const std::string failed = m_world->takeBackgroundResetError(); !failed.empty())
	{
		UtilityFunctions::push_warning(toGodot("GameWorld: the background reload of the rules failed, they were loaded again for this game: " + failed));
	}
	if (!gameLoaded)
	{
		m_netSession.reset(); // MP-1: the session points at the game
	releaseLocalDrivers(); // lane MP-2: the recording / replay driver too
		m_audio.reset(); // AUDIO-2: the audio side reads the game
		m_spellStore.reset(); // lane SPELL-2 (review r1): the spell book screens hold the game's player and templates: they go before it
		m_spellBar.reset();
		m_cahCameraOffsetValid = false;
		m_placedSites.clear();
		restoreClientPool(); // lane PERF-CLIENT: the client job pool has its full size again
		m_game.reset();
		return fail(error);
	}
	timings["load_logic_ms"] = timing::elapsedMs(t0);
	// lane PERF-1: the map's weather, read once here (LiveGame::load sets it, nothing changes it later): the streaks read it every render frame, and
	// m_game->logic() waits for the logic worker, which made every render frame during a logic frame wait for the whole frame (a 5 Hz hitch)
	m_streakWeather = m_game->logic().settings().snowy ? 1 : 0;
	// VIS-1: the shroud is drawn for a game started from a game setup (a skirmish: RW 0x62F91A gave every player its explored map); a bare map load (the map and HUD
	// viewers, the smoke test) has no explored cells and is drawn without it (set_shroud_drawn switches it)
	m_shroudDrawn = m_game->shroud().displayed();
	if (m_fxPlayer && m_fxPlayer->playback())
	{
		m_liveFX.reset(new LiveFX(*m_game, *m_fxPlayer->playback())); // lane FX-2: from here on the logic's effect calls play
		// lane FEAT-BLDFX-1 (S-117): the map's Scorch objects enter the terrain scorch buffer (BFME2 W3DTerrainVisualLoad.cpp:526)
		for (const MapScorch &s : m_game->classified().report.scorches)
		{
			m_fxPlayer->playback()->addMapScorch(s.position, s.radius, s.type);
		}
		// lane PERF-1 r2: every particle texture decoded during the load (280 retail textures, about 30-70 ms), not at its first use in a battle
		const double tp = nowMs();
		if (warmView && weighted)
		{
			present(14, "Loading effects");
			profile.work = [&](size_t done, size_t total) { present(14 + int(4 * done / total), "Loading effects"); };
		}
		m_fxPlayer->preload_textures(0.0);
		profile.work = {};
		timings["fx_texture_preload_ms"] = timing::elapsedMs(tp);
	}
	auto emit = [&](int percent) {
		if (progress.is_valid())
		{
			progress.call(percent);
		}
	};
	// Keep the scenery off-tree until Terrain, weather and GlowPass are in their
	// normal places. In particular, a failed terrain load must not leak a node.
	auto discard = [](W3DInstancer *node) { memdelete(node); };
	std::unique_ptr<W3DInstancer, decltype(discard)> staged(nullptr, discard);
	double sceneryMs = 0;
	int sceneryProgress = 0;
	if (withTerrain)
	{
		// the client terrain of the map (heightmap, water, rivers, roads) under this node: retail's TerrainVisual load (RW progress 96)
		if (warmView && weighted)
		{
			present(19, "Building terrain");
			profile.work = [&](size_t done, size_t total) { present(19 + int(19 * done / total) + sceneryProgress, "Building terrain"); };
		}
		else if (weighted) present(21, "Building terrain");
		else emit(96);
		t0 = nowMs();
		Ref<MapTerrainBuilder> terrainBuilder;
		terrainBuilder.instantiate();
		Dictionary terrainOptions = Dictionary(options.get("terrain_options", Dictionary())).duplicate(); // the caller's own dictionary stays as it is
		// the detail level's terrain tier, unless the caller names one
		for (const char *key : { "use_terrain_normal_map", "terrain_lod", "shader_lod" })
		{
			if (!terrainOptions.has(key))
			{
				terrainOptions[key] = detailTiersDictionary(m_detailTiers)[key];
			}
		}
		if (!terrainOptions.has("markers"))
		{
			terrainOptions["markers"] = false; // the objects are live objects, not markers
		}
		if (!terrainOptions.has("fog"))
		{
			terrainOptions["fog"] = true; // lane WEATHER-1: the map's hardware fog as retail draws it (the free camera's extra distance is w3d_fog_shift, PLAY-1); {"fog": false} turns it off
		}
		terrainOptions["maps_folder"] = toGodot(m_game->report().mapsFolder); // a user map's folder (issue #627)
		MapTerrainBuilder::SceneryWork prepareScenery;
		if (warmView && optBool(options, "parallel_loading", true) && JobSystem::client().threadCount() > 1)
		{
			prepareScenery = [&](const std::atomic<int> &step) {
				const double start = nowMs();
				staged.reset(memnew(W3DInstancer));
				auto advance = [&](size_t done, size_t total) {
					sceneryProgress = int(8 * done / total);
					const int terrainStep = step.load(std::memory_order_relaxed);
					present(19 + terrainStep + sceneryProgress, "Building terrain and scenery");
				};
				build_static_layer(staged.get(), m_fs, report, errors, stops, advance);
				sceneryProgress = 8;
				sceneryMs = timing::elapsedMs(start);
			};
		}
		Node3D *terrain = terrainBuilder->build_match_map(m_fs, map_name, terrainOptions, prepareScenery);
		profile.work = {};
		const Dictionary trep = terrainBuilder->get_report();
		report["terrain_timings_ms"] = trep.get("timings_ms", Dictionary());
		// the terrain builder's own report (the map viewer prints the same "texture not found: SkyEnv.tga": no such file in the archives, RENDER-1's): kept in the
		// report under terrain_errors and not counted as a failure of the start unless no terrain was built
		report["terrain_errors"] = trep.get("errors", Array());
		if (!terrain)
		{
			return fail("the terrain of the map could not be built");
		}
		terrain->set_name("Terrain");
		add_child(terrain);
		report["terrain"] = trep;
		// The scenery preparation interval is nested in the builder's wall time.
		timings["terrain_ms"] = timing::spanMs(timing::elapsedMs(t0), sceneryMs);
	}
	const int sceneryStart = warmView ? 39 : 35;
	const int modelStart = warmView ? 48 : 55;
	const int unitStart = warmView ? 70 : 90;
	if (weighted) present(sceneryStart + sceneryProgress, staged ? "Finishing terrain" : "Placing scenery");
	else emit(97);
	loadWeather(map_name, report); // lane WEATHER-1

	{
		// lane GLOW-1 (S-5231): retail's glow pass and the effects-LOD gate on the post chain. The active GlowEffect is the world's after the map.ini was read
		// (LiveGame::load above); the colour grade host is the terrain's.
		GlowPostEffectHost *glow = memnew(GlowPostEffectHost);
		glow->set_name("GlowPass");
		MapPostEffectsHost *grade = nullptr;
		if (Node *terrainRoot = get_node_or_null(NodePath("Terrain")))
		{
			grade = Object::cast_to<MapPostEffectsHost>(terrainRoot->get_node_or_null(NodePath("PostEffects")));
		}
		glow->configure(m_world->glowEffect().active(), grade);
		glow->set_effects_lod(m_effectsLod);
		add_child(glow);
		m_glowHost = glow->get_instance_id();
		if (m_world->glowEffect().active().glowEnabled)
		{
			stops.push_back("S-5231");
		}
	}

	t0 = nowMs();
	const bool sceneryPrepared = bool(staged);
	W3DInstancer *staticInst = sceneryPrepared ? staged.release() : memnew(W3DInstancer);
	staticInst->set_name("StaticObjects");
	add_child(staticInst);
	m_staticId = staticInst->get_instance_id();
	if (!sceneryPrepared)
	{
		LoadWork scenery;
		if (weighted) scenery = [&](size_t done, size_t total) { present(sceneryStart + int((modelStart - sceneryStart - 1) * done / total), "Placing scenery"); };
		build_static_layer(staticInst, m_fs, report, errors, stops, scenery);
	}
	staticInst->update_now();
	W3DInstancer *dyn = memnew(W3DInstancer);
	dyn->set_shadow_receiving(true);
	dyn->set_name("LiveObjects");
	add_child(dyn);
	m_dynamicId = dyn->get_instance_id();
	{
		const Dictionary s = dyn->setup(m_fs);
		if (!(bool)s["ok"])
		{
			const Array e = s["errors"];
			for (int64_t i = 0; i < e.size(); ++i)
			{
				errors.push_back(e[i]);
			}
		}
	}
	dyn->set_house_colors_enabled(m_houseColors);
	dyn->reserve_live_palette();
	dyn->set_playing(false); // time only enters through set_instance_pose
	dyn->set_pose_culling(m_perf3Client); // PiP supplies an additional frustum when a second camera sees the live objects.
	dyn->set_draw_culling(m_drawCulling); // lane GPUPERF-2: the same frusta decide what is drawn
	const LoadedMap &loaded = m_game->map();
	if (loaded.hasHeightMap && !loaded.heightMap.m_data.empty())
	{
		// where the shadows of this map end: its lowest ground, with room for what stands sunk into it (instancepack.h, W3D_Shadow_Reaches)
		constexpr float kSunk = 50.0f;
		const std::uint16_t lowest = *std::min_element(loaded.heightMap.m_data.begin(), loaded.heightMap.m_data.end());
		for (W3DInstancer *layer : { dyn, instancerOf(m_staticId) })
		{
			if (layer) layer->set_lowest_shadow_receiver((double)((float)lowest * MAP_HEIGHT_SCALE - kSunk));
		}
	}
	if (m_modelLevels)
	{
		dyn->Set_Level_Models(levelModels()); // before the first model is built (the preload below)
	}
	timings["static_layer_ms"] = timing::sumMs(sceneryMs, timing::elapsedMs(t0));
	// lane PERF-4 (owner report 2026-11-10): build the local faction's unit / building / placement-flag / move-hint models now, while the
	// loading screen covers the map; their meshes, textures and materials are then cached for the first spawn or first placement. Its own
	// timing is outside static_layer_ms, so the load report's total does not count it twice.
	LoadWork models;
	if (weighted)
	{
		present(modelStart, "Loading models");
		models = [&](size_t done, size_t total) { present(modelStart + int((unitStart - modelStart - 1) * done / total), "Loading models"); };
	}
	prewarm_match_models(*dyn, timings, models, warmView);
	present(unitStart, "Preparing units");
	if (warmView && weighted)
	{
		profile.work = [&](size_t done, size_t total) { present(unitStart + int(26 * done / total), "Preparing units"); };
	}

	t0 = nowMs();
	refresh_shroud(true);
	refresh_views(0.0);
	// The initial frustum omits distant structures and units. Prepare the
	// eligible passes while covered, leaving visibility and budget decisions
	// to the ordinary per-frame admission path.
	const double passStart = nowMs();
	for (const auto &view : m_views)
	{
		if (!view.valid || !view.occlusionEligible) continue;
		for (const auto index : view.occlusionCalls)
		{
			const auto &entry = view.entries[index];
			if (entry.instance < 0 || entry.occlusion != 0) continue;
			const auto model = m_dynamicModels.find(entry.model);
			if (model == m_dynamicModels.end() || model->second < 0) continue;
			dyn->prepare_occlusion(model->second,
				(view.occlusionEligible & RTS3DSceneOcclusion::ROLE_OCCLUDER) != 0,
				(view.occlusionEligible & RTS3DSceneOcclusion::ROLE_OCCLUDEE) != 0);
		}
	}
	timings["offscreen_passes_ms"] = timing::elapsedMs(passStart);
	profile.work = {};
	dyn->update_now();
	timings["live_layer_ms"] = timing::elapsedMs(t0);
	if (!warmView) present(94, "Preparing shaders");
	Dictionary warmed;
	if (warmView)
	{
		// The first covered draw uses the actual visible materials and vertex layouts.
		// Preserve shader owners across restarts without building speculative dummy draws.
		for (const auto &owner : dyn->shader_owners()) m_sessionShaders.insert(owner);
		// Draw prepared FX and local summon activations behind the cover. The shell
		// submits the actual opening view after this report returns.
		warmed = warm_shaders(*dyn, [&](size_t, size_t) {
			// The loading UI exempts this stage from its 50 ms redraw throttle.
			if (weighted) present(97, "Preparing shaders", true);
			else RenderingServer::get_singleton()->force_draw(true, 0.0);
		}, loadStartMs, true);
		warmed["deferred"] = "remaining non-opening pipelines on first use";
		warmed["opening_view"] = true;
	}
	else
	{
		warmed = warm_shaders(*dyn, [&](size_t submitted, size_t total) {
			if (progress.is_valid())
			{
				// Each shader batch must render, including batches at the same percentage.
				if (weighted) present(94 + int(4 * submitted / total), "Preparing shaders", true);
				else emit(97);
			}
			else
			{
				RenderingServer::get_singleton()->force_draw(true, 0.0);
			}
		}, loadStartMs);
	}
	report["shader_warmup"] = warmed;
	if (!warmView) timings["shader_warmup_ms"] = warmed["ms"];
	if (weighted) present(99, "Starting match");
	else emit(98);

	// ---- the report ------------------------------------------------------------------------------------------------------
	const LiveGame::Report r = m_game->report();
	for (const std::string &e : r.errors)
	{
		errors.push_back(toGodot(e));
	}
	for (const std::string &s : r.stops)
	{
		stops.push_back(toGodot(s));
	}
	Dictionary objects;
	objects["map_objects"] = (int64_t)r.mapObjects;
	objects["created"] = (int64_t)r.loop.created;
	objects["bridge_pass"] = (int64_t)r.loop.bridgePass;
	objects["contained"] = (int64_t)r.loop.contained;
	objects["hordes"] = (int64_t)r.loop.hordes;
	objects["initial_health_applied"] = (int64_t)r.loop.initialHealthApplied;
	objects["by_template_top"] = countsToDict(r.loop.byTemplate, 30);
	objects["owner_fallbacks"] = countsToDict(r.loop.ownerFallbacks);
	objects["culled_for_mp"] = (int64_t)r.loop.culledForMP;              // MAPCULL-1: objects of an empty multiplayer slot (RW 0x62DF7B)
	objects["culled_by_template"] = countsToDict(r.loop.culledByTemplate);
	objects["unported_keys"] = countsToDict(r.loop.unportedKeys);
	report["objects"] = objects;
	Dictionary logic;
	logic["frame"] = (int64_t)r.logic.frame;
	logic["objects"] = (int64_t)r.logic.objects;
	logic["update_modules"] = (int64_t)r.logic.updateModules;
	logic["sleeping_modules"] = (int64_t)r.logic.sleepingModules;
	{
		Dictionary unported;
		for (const auto &kv : r.logic.unportedModules)
		{
			Dictionary e;
			e["modules"] = (int64_t)kv.second.modules;
			e["objects"] = (int64_t)kv.second.objects;
			unported[toGodot(kv.first)] = e;
		}
		logic["unported_modules"] = unported;
		logic["helper_shells"] = countsToDict(r.logic.helperShells);
	}
	report["logic"] = logic;
	Dictionary draw;
	draw["created"] = (int64_t)r.drawables.created;
	draw["live"] = (int64_t)r.drawables.live;
	draw["model_draws"] = (int64_t)r.drawables.modelDraws;
	draw["models_shown"] = (int64_t)r.drawables.modelsShown;
	draw["animated_model_draws"] = (int64_t)r.drawables.animatedModelDraws;
	draw["static_model_draws"] = (int64_t)r.drawables.staticModelDraws;
	draw["static_models"] = (int64_t)r.drawables.staticModels;
	draw["not_drawn_entries"] = (int64_t)r.drawables.notDrawnEntries;
	draw["distinct_models"] = (int64_t)r.drawables.distinctModels.size();
	draw["data_defects"] = countsToDict(r.drawables.dataDefects);
	draw["hide_misses"] = countsToDict(r.drawables.hideMisses);
	draw["scripts_run"] = (int64_t)r.drawables.scriptsRun;
	draw["unported_client_modules"] = countsToDict(r.drawables.unportedClientModules);
	report["drawables"] = draw;
	report["players"] = toArray(r.playerSummary);
	report["player_notes"] = toArray(r.playerNotes);
	if (lo.start)
	{
		Dictionary start;
		Array slotPlayers, objects, startProgress;
		for (const std::string &n : r.startSlotPlayers)
		{
			slotPlayers.push_back(toGodot(n));
		}
		for (const StartingBase::Placed &p : r.startingObjects)
		{
			Dictionary o;
			o["template"] = toGodot(p.templateName);
			o["id"] = (int64_t)p.id;
			o["x"] = p.position.x;
			o["y"] = p.position.y;
			o["z"] = p.position.z;
			o["structure"] = p.structure;
			o["army"] = p.armyId; // lane WOTR-1: the War of the Ring army member (-1 none)
			o["member"] = p.memberIndex;
			objects.push_back(o);
		}
		for (int pc : r.progressCalls)
		{
			startProgress.push_back(pc);
		}
		start["slot_players"] = slotPlayers;
		start["starting_objects"] = objects;
		start["errors"] = toArray(r.startErrors);
		start["notes"] = toArray(r.startNotes); // lane WOTR-1
		start["progress"] = startProgress;
		const Player *local = m_game->players().getLocalPlayer();
		start["local_player"] = local ? toGodot(local->getPlayerName()) : String();
		start["local_player_index"] = local ? local->getPlayerIndex() : -1; // lane SPELL-2: the spell book screens address the player by index
		Vector3 spot(0, 0, 0);
		bool haveSpot = false;
		if (local)
		{
			for (const StartingBase::Placed &p : r.startingObjects)
			{
				const ::Object *o = m_game->logic().findObjectByID((::ObjectID)p.id);
				if (p.structure && o && o->getControllingPlayer() == local)
				{
					spot = Vector3(p.position.x, p.position.z, -p.position.y);
					haveSpot = true;
					break;
				}
			}
			if (!haveSpot)
			{
				const std::string wp = "Player_" + std::to_string(local->getMultiplayerStartIndex() + 1) + "_Start";
				if (const Waypoint *w = m_game->logic().terrain() ? m_game->logic().terrain()->findWaypointByName(wp) : nullptr)
				{
					spot = Vector3(w->location.x, w->location.z, -w->location.y);
					haveSpot = true;
				}
			}
		}
		start["local_start"] = spot;
		start["have_local_start"] = haveSpot;
		// lane CAM-1: where the camera looks at the start of the game (BFME1 GameLogic::startNewGame, GameLogic.cpp:4996 .. 5025): the local player's Player_N_Start waypoint, else (50, 50, 0)
		{
			Vector3 camSpot(50.0f, 0.0f, -50.0f);
			bool haveWaypoint = false;
			if (local && m_game->logic().terrain())
			{
				const std::string wp = "Player_" + std::to_string(local->getMultiplayerStartIndex() + 1) + "_Start";
				if (const Waypoint *w = m_game->logic().terrain()->findWaypointByName(wp))
				{
					camSpot = Vector3(w->location.x, w->location.z, -w->location.y);
					haveWaypoint = true;
				}
			}
			start["camera_start"] = camSpot;
			start["camera_start_is_waypoint"] = haveWaypoint;
		}
		report["start"] = start;
		for (const std::string &e : r.startErrors)
		{
			errors.push_back(toGodot(e));
		}
	}
	{
		Dictionary inst;
		size_t live = 0, dynamicInstances = 0;
		for (const DrawableView &v : m_views)
		{
			if (v.valid)
			{
				++live;
				for (const EntryView &e : v.entries)
				{
					dynamicInstances += e.instance >= 0 ? 1 : 0;
				}
			}
		}
		inst["views"] = (int64_t)live;
		inst["live_instances"] = (int64_t)dynamicInstances;
		inst["live_models"] = (int64_t)m_dynamicModels.size();
		report["instancing"] = inst;
	}
	const LoadedMap &map = m_game->map();
	if (map.chunks.hasGlobalLighting)
	{
		const GlobalLightingData &gl = map.chunks.lighting;
		const TimeOfDayLights &tod = gl.tod[std::max(0, std::min(3, gl.timeOfDay - 1))];
		const GlobalLight &L = tod.objects[0];
		Dictionary lit;
		lit["time_of_day"] = gl.timeOfDay;
		lit["shadow_color"] = (int64_t)gl.shadowColor;
		lit["ambient"] = Color(L.ambient[0], L.ambient[1], L.ambient[2]);
		lit["diffuse"] = Color(L.diffuse[0], L.diffuse[1], L.diffuse[2]);
		lit["direction"] = Vector3(L.lightPos[0], L.lightPos[2], -L.lightPos[1]);
		// RENDER-1: the W3D shaders light every model from the light environment of the retail effects (W3DObjectLighting)
		// stop S-033: below shader LOD 2 the map's light scale reaches the object lights (RTS3DScene::updateFixedLightEnvironments, RW 0x46E009)
		W3DObjectLighting env;
		std::string lightError;
		TerrainLightScale::Scales lightScales;
		if (TerrainLightScale::resolve(gl, m_detailTiers.lod, lightScales, &lightError) && W3DObjectLightingUtil::fromMap(gl, env, &lightError, lightScales.objects))
		{
			W3D_Apply_Object_Lighting(env);
			lit["object_light_scale_applied"] = Vector3(lightScales.objects[0], lightScales.objects[1], lightScales.objects[2]);
			lit["effect_object_light0"] = Vector3(env.objects.color[0][0], env.objects.color[0][1], env.objects.color[0][2]); // the set just applied
			lit["effect_color_scale"] = env.colorScale;
			lit["effect_lights"] = (int64_t)env.objects.count;
			lit["effect_infantry_lights"] = (int64_t)env.infantry.count;
			for (const std::string &line : W3DObjectLightingUtil::stopLines())
			{
				stops.push_back(toGodot(line));
			}
			stops.push_back(toGodot(W3DStreakDrawStopLine()));
			stops.push_back(toGodot(W3DStreakRenderStopLine())); // lane PROJ-2
		}
		else
		{
			errors.push_back(toGodot(lightError));
		}
		report["lighting"] = lit;
	}
	else
	{
		errors.push_back("the map has no GlobalLighting chunk: the W3D models have no light environment (retail maps all carry one)");
	}
	{
		// camera focus points: the first horde member, the first player structure and the first unit
		Dictionary focus;
		bool haveHorde = false, haveStructure = false, haveUnit = false;
		for (const ::Object *o = m_game->logic().getFirstObject(); o; o = o->getNextObject())
		{
			if (!m_game->drawables().findByObject(o->getID()))
			{
				continue;
			}
			const Coord3D &p = *o->getPosition();
			const Vector3 g(p.x, p.z, -p.y);
			const Player *owner = o->getControllingPlayer();
			if (o->getContainedBy() && !haveHorde)
			{
				focus["horde"] = g;
				haveHorde = true;
			}
			else if (!o->getContainedBy() && o->isKindOfName("STRUCTURE") && owner && owner->hasTeamColor() && !haveStructure)
			{
				focus["structure"] = g;
				haveStructure = true;
			}
			else if (!o->getContainedBy() && o->isKindOfName("INFANTRY") && !haveUnit)
			{
				focus["unit"] = g;
				haveUnit = true;
			}
			if (haveHorde && haveStructure && haveUnit)
			{
				break;
			}
		}
		report["focus"] = focus;
	}
	timings["total"] = timing::elapsedMs(loadStartMs);
	Dictionary resources;
	resources["prototype_ms"] = profile.prototype;
	resources["mesh_ms"] = profile.mesh;
	resources["geometry_submit_ms"] = profile.geometry;
	resources["material_ms"] = profile.material;
	resources["shader_resource_ms"] = profile.shader;
	resources["texture_read_decode_ms"] = profile.decode;
	resources["texture_submit_ms"] = profile.texture;
	report["resource_timings_ms"] = resources;
	report["ok"] = errors.is_empty();
	m_report = report;
	if (!weighted) emit(100);
	return report;
}

void GameWorld::remove_view(uint32_t drawableId)
{
	if (drawableId >= m_views.size() || !m_views[drawableId].valid)
	{
		return;
	}
	W3DInstancer *dyn = instancerOf(m_dynamicId);
	for (EntryView &e : m_views[drawableId].entries)
	{
		if (e.instance >= 0 && dyn)
		{
			dyn->remove_instance(e.instance);
		}
	}
	m_views[drawableId] = DrawableView();
}

void GameWorld::prefetch_view(size_t id, size_t viewSlots) const
{
	const DrawableManager &dm = m_game->drawables();
	// lane PERF-3: the blocks of the drawables ahead (the object, its entry array and draw module, the view's entries) are fetched while this one is
	// worked on, in three steps so each step reads only what the previous one fetched (Common/Prefetch.h)
	if (id + 12 < viewSlots)
	{
		if (const Drawable *a = dm.find((DrawableID)(id + 12)))
		{
			OPENBFME_PREFETCH(&a->entries());
		}
	}
	if (id + 8 < viewSlots)
	{
		if (const Drawable *b = dm.find((DrawableID)(id + 8)))
		{
			const std::vector<DrawEntry> &en = b->entries();
			if (!en.empty())
			{
				OPENBFME_PREFETCH(&en[0].kind);
				OPENBFME_PREFETCH(&en[0].constructionOffsetZ);
			}
		}
		if (!m_views[id + 8].entries.empty())
		{
			OPENBFME_PREFETCH(&m_views[id + 8].entries[0].instance);
			OPENBFME_PREFETCH(&m_views[id + 8].entries[0].offsetZ);
		}
	}
	if (id + 4 < viewSlots)
	{
		if (const Drawable *c = dm.find((DrawableID)(id + 4)))
		{
			const std::vector<DrawEntry> &en = c->entries();
			if (!en.empty() && en[0].draw)
			{
				OPENBFME_PREFETCH(en[0].draw.get());
			}
		}
	}
}

bool GameWorld::EntryView::animKeyHolds(const W3DDrawPoseView &f, bool shown, bool houseColors, const HouseColorParams &palette, bool flagsChanged) const
{
	if (!animKeyValid || animKeyShown != shown || animKeyHouse != houseColors || animKeyKind != palette.kind || animKeyGlow != f.glow)
	{
		return false;
	}
	for (int i = 0; i < 3; ++i)
	{
		if (animKeyColors[i] != (std::uint32_t)palette.colors[i])
		{
			return false;
		}
	}
	if (!flagsChanged)
	{
		return animKeyName == f.modelName && animKeySwaps == (const void *)f.textureSwaps;
	}
	return !shown || (*f.modelName == rawModel && f.textureSwaps->empty() && !animKeySwapped);
}

// lane PERF-CLIENT: whether refresh_view of this drawable changes only its own view and its instances' per-instance state (transform, opacity, fogged
// light, shadow flag, pose request with a clip the model has resolved before): it reads what refresh_view reads and decides as it does, conservatively
// (any branch that makes, removes or rebuilds an instance, builds a model key, hides sub objects or spins bones is not local). It changes nothing.
bool GameWorld::view_is_local(size_t id, const W3DInstancer &dyn, const LogicSnapshot *presented, W3DDrawPoseView &f) const
{
	const DrawableView &v = m_views[id];
	if (!v.valid)
	{
		return true; // refresh_view returns at once
	}
	const Drawable *d = m_game->drawables().find((DrawableID)id);
	if (!d)
	{
		return false; // remove_view, or an orphan ghost's floors
	}
	if ((d->isGhost() && m_shroudDrawn) != v.ghost)
	{
		return false; // S-561: the picture is taken or let go
	}
	// A spell can change the material variant on the first and last frame.
	if (v.powerSnow || v.snowAmount > 0.0f) return false;
	if (presented && !m_streakWeather)
	{
		const auto *rec = presented->find(d->getObjectID());
		if (rec && (rec->powerSnow || (rec->structure && m_weather && m_weather->blizzardCover() > 0.0f))) return false;
	}
	const bool fogHidden = d->isPlacementPhantom() || d->presentedLook(presented, m_shroudDrawn).hidden;
	const bool flagsChanged = d->getChangeCount() != v.seenChange || fogHidden != v.fogHidden;
	const std::vector<DrawEntry> &entries = d->entries();
	for (size_t k = 0; k < entries.size() && k < v.entries.size(); ++k)
	{
		const DrawEntry &e = entries[k];
		const EntryView &ev = v.entries[k];
		if (ev.ghost)
		{
			continue;
		}
		if (e.kind == W3D_DRAWKIND_MODEL && e.draw)
		{
			if (ev.instance >= 0 && !(e.frontTireBones.empty() && e.rearTireBones.empty()) && !(ev.tireChanges == e.tireChanges && ev.tireInstance == ev.instance))
			{
				return false; // applyTires: set_instance_bone_spins_native
			}
			const bool animatedNow = e.animated && m_animations;
			const bool colorsChanged = d->customColorRevision() != ev.colorsRevision;
			if (!flagsChanged && !animatedNow && !colorsChanged && ev.posed)
			{
				continue; // transform, opacity, fogged light
			}
			e.draw->poseView(f);
			const bool shown = f.model && !e.moduleHidden && !fogHidden;
			const auto palette = Render_House_Color_Params(d->getHouseColor(), d->customColorKind(), d->customColors());
			if (!ev.animKeyHolds(f, shown, m_houseColors, palette, flagsChanged))
			{
				return false; // the model key is made again (a new model or instance may follow)
			}
			if (ev.instance >= 0)
			{
				if ((!ev.posed || animatedNow || flagsChanged) && !dyn.pose_request_is_local(ev.instance, *f.clip0, f.clipKey0, *f.clip1, f.clipKey1))
				{
					return false; // the clip is resolved through the model's cache, or the palette block moves to the animated pool
				}
				if (f.model != ev.hiddenModel || f.hiddenGeneration != ev.hiddenGeneration)
				{
					return false; // the hidden sub objects' names
				}
			}
		}
		else if (!e.staticModel.empty() && (e.conditionHidden || e.moduleHidden || fogHidden || propHidden(e.kind)))
		{
			if (ev.instance >= 0)
			{
				return false; // remove_instance
			}
		}
		else if (!e.staticModel.empty() && !e.moduleHidden)
		{
			const std::uint32_t owner = d->getHouseColor();
			const int customKind = d->customColorKind();
			const std::uint32_t *custom = d->customColors();
			if (!ev.staticKeyValid || ev.staticKeySource != e.staticModel || ev.staticKeyData != e.data || ev.staticKeyKind != (int)e.kind ||
				ev.staticKeyWeather != m_streakWeather || ev.staticKeyHouse != m_houseColors || ev.staticKeyOwner != owner ||
				ev.staticKeyCustomKind != customKind || std::memcmp(ev.staticKeyCustom, custom, sizeof(ev.staticKeyCustom)) != 0)
			{
				return false; // the key is made again
			}
			if ((ev.model != ev.staticKey && ev.instance >= 0) || !ev.posed)
			{
				return false; // the instance is removed or made
			}
		}
	}
	return true;
}

// lane TINT-1 (tests): the tint of an object's drawable and the one its first model instance is drawn with
Dictionary GameWorld::get_object_tint(int64_t object) const
{
	Dictionary out;
	const Drawable *d = m_game ? m_game->drawables().findByObject((::ObjectID)object) : nullptr;
	out["ok"] = d != nullptr;
	if (!d)
	{
		return out;
	}
	const std::shared_ptr<const LogicSnapshot> presented = m_game->presentedSnapshot();
	const RGBColor c = d->tintColor(presented ? (unsigned)presented->frame : 0u);
	out["drawable"] = Vector3(c.red, c.green, c.blue);
	out["instance"] = Vector3();
	const W3DInstancer *dyn = instancerOf(m_dynamicId);
	if (dyn && d->getID() < m_views.size())
	{
		for (const EntryView &ev : m_views[d->getID()].entries)
		{
			if (ev.instance >= 0)
			{
				out["instance"] = dyn->get_instance_tint(ev.instance);
				break;
			}
		}
	}
	return out;
}

// S-096: the current camera's position on the map (Godot x = x, z = -y), for camera_opacity
Camera3D *GameWorld::update_view_eye()
{
	Viewport *vp = get_viewport();
	Camera3D *cam = vp ? vp->get_camera_3d() : nullptr;
	m_haveViewEye = cam != nullptr;
	if (cam)
	{
		const Vector3 eye = cam->get_global_position();
		m_viewEye[0] = (float)eye.x;
		m_viewEye[1] = (float)-eye.z;
	}
	return cam;
}

// S-096: RW 0x4B52C8, the model's fade by the camera's distance. INFERENCE: it multiplies the drawable's own opacity, as the scene's alpha override
// (RW 0x47091B) does with the material opacity the fade sets; no retail template combines the two
float GameWorld::camera_opacity(const Drawable &d, const DrawEntry &e, EntryView &ev) const
{
	if (ev.cameraFadeSource != e.data)
	{
		const auto *data = dynamic_cast<const W3DModelDrawModuleData *>(e.data);
		ev.cameraFade = data ? CameraDistanceFade::Settings{ data->m_alphaCameraFadeOuterRadius, data->m_alphaCameraFadeInnerRadius, data->m_alphaCameraAtInnerRadius } : CameraDistanceFade::Settings();
		ev.cameraFadeSource = e.data;
	}
	if (!m_haveViewEye || !ev.cameraFade.active())
	{
		return 1.0f;
	}
	const Coord3D &at = *d.getPosition(); // RW 0x676711: the interpolated position, without the suspension's offset
	const float dx = m_viewEye[0] - at.x, dy = m_viewEye[1] - at.y;
	return CameraDistanceFade::opacityAt(ev.cameraFade, dx * dx + dy * dy, (int)m_effectsLod);
}

// the opacity a model is drawn with: its own animation's fade, the drawable's fade and stealth pulse, the camera distance fade
float GameWorld::model_opacity(const Drawable &d, const DrawEntry &e, EntryView &ev) const
{
	return e.draw->animationOpacity() * StealthLook::drawOpacity(d.drawOpacity(), d.stealth()) * camera_opacity(d, e, ev);
}

// S-096: whether the current camera gives a model another fade than it is drawn with
bool GameWorld::camera_fades_changed()
{
	update_view_eye();
	const DrawableManager &dm = m_game->drawables();
	for (size_t id = 1; id < m_views.size(); ++id)
	{
		DrawableView &v = m_views[id];
		const Drawable *d = nullptr;
		for (size_t k = 0; v.valid && k < v.entries.size(); ++k)
		{
			EntryView &ev = v.entries[k];
			if (ev.ghost || !ev.cameraFade.active() || ev.instance < 0 || (!d && !(d = dm.find((DrawableID)id))) || k >= d->entries().size())
			{
				continue;
			}
			if (d->entries()[k].draw && model_opacity(*d, d->entries()[k], ev) != ev.opacity)
			{
				return true;
			}
		}
	}
	return false;
}

// lane PERF-CLIENT: one drawable's view (its instances, transforms, poses): refresh_views runs it on the client job pool for the drawables
// view_is_local accepts, then in slot order on this thread for the others (f: the caller's pose request scratch)
void GameWorld::refresh_view(size_t id, W3DInstancer *dyn, const LogicSnapshot *presented, W3DDrawPoseView &f, size_t &animated)
{
	DrawableView &v = m_views[id];
	v.occlusionCalls.clear();
	if (!v.valid)
	{
		return;
	}
	Drawable *d = m_game->drawables().find((DrawableID)id);
	if (!d)
	{
		if ((v.ghost || m_shroudDrawn) && m_game->drawables().isOrphanGhost((DrawableID)id))
		{
			if (!v.ghost)
			{
				// it became fogged and died between two presented snapshots: its last drawn pose is the picture (animKeyValid: the posed branch, a model draw)
				v.ghost = true;
				v.fogLook = true;
				for (EntryView &ev : v.entries)
				{
					ev.ghost = ev.animKeyValid;
					if (ev.ghost && ev.instance >= 0)
					{
						dyn->set_instance_fogged(ev.instance, true);
						dyn->set_instance_tint(ev.instance, Vector3());
						dyn->set_instance_occlusion(ev.instance, false, 0);
						ev.opacity = ev.animationOpacity;
						dyn->set_instance_opacity(ev.instance, ev.opacity);
					}
				}
			}
			v.occlusionRec = nullptr;
			v.occlusionEligible = 0;
			// S-561: the building died in the fog; its models stay as they are, what was still live (a floor) goes with it
			v.siteVisible = false;
			for (EntryView &ev : v.entries)
			{
				if (!ev.ghost && ev.instance >= 0)
				{
					dyn->remove_instance(ev.instance);
					ev.instance = -1;
				}
			}
			return;
		}
		remove_view((uint32_t)id);
		return;
	}
	const bool ghost = d->isGhost() && m_shroudDrawn; // S-561 (GameClient/DrawableGhost.h)
	const bool takeGhost = ghost && !v.ghost;
	if (!ghost && v.ghost)
	{
		// the place is seen again: everything the live drawable changed meanwhile is applied
		for (EntryView &ev : v.entries)
		{
			ev.ghost = false;
		}
		v.ghost = false;
		v.haveXf = false;
		v.seenChange = d->getChangeCount() - 1;
	}
	float presentationBasis[9];
	Coord3D shownAt;
	d->getPresentationPose(presentationBasis, shownAt);
	const Transform3D xf = toTransform(presentationBasis, shownAt, d->getInstanceScale());
	const bool xfChanged = !v.haveXf || !(xf == v.lastXf);
	// VIS-1 / STEALTH-1 / GARRISON-1 / lane VISUAL-2: what the presented snapshot leaves undrawn and the fogged ghost's light (Drawable::presentedLook,
	// shared with the attached particle systems, the buffs and the streaks)
	const Drawable::PresentedLook look = d->presentedLook(presented, m_shroudDrawn);
	// Keep the normal instances (including floor modules), shadow and decal
	// passes off until the builder takes over. Preserve owner/shroud visibility.
	v.siteVisible = d->isPlacementPhantom() && !look.hidden;
	const bool fogHidden = d->isPlacementPhantom() || look.hidden;
	const bool fogLook = look.fogLook || (ghost && !look.hidden); // a ghost has no grace (RW 0x46F520)
	const ObjectSnapshot *stealthRec = nullptr;
	if (presented)
	{
		bool synced = false;
		stealthRec = d->syncedRecord(*presented, synced);
		if (!synced)
		{
			stealthRec = presented->find(d->getObjectID());
		}
	}
	v.occlusionRec = stealthRec; // lane OCCLUDE-1: what refresh_views' occlusion pass reads
	v.occlusionEligible = stealthRec && !fogHidden && !ghost ? stealthRec->occlusion : 0;
	const bool fogChanged = fogHidden != v.fogHidden;
	v.fogHidden = fogHidden;
	v.fogLook = fogLook; // lane BLOBSHADOW-1
	// The terrain, trees and buildings share the presentation clock, including
	// thaw. Snowbind can add coverage at its own rate above the weather layer.
	const float cover = stealthRec && stealthRec->structure && !m_streakWeather && m_weather &&
		!ghost && !d->isPlacementPhantom() ? m_weather->localCover(shownAt.x, shownAt.y) : 0.0f;
	const bool blizzard = cover > 0.0f;
	const bool snowbind = stealthRec && stealthRec->powerSnow && !ghost;
	const bool snow = snowbind || blizzard;
	const float previousSnow = v.snowAmount;
	v.snowAmount = std::clamp(previousSnow + float(snowbind ? m_snowStep : -m_snowStep), cover, 1.0f);
	// At full cover the source weight reaches zero. Keep the same mesh,
	// texture bindings and occlusion passes through the thaw.
	const bool flagsChanged = d->getChangeCount() != v.seenChange || fogChanged ||
		snow != v.powerSnow ||
		(previousSnow > 0.0f && v.snowAmount == 0.0f);
	v.powerSnow = snow;
	// lane TINT-1: RW 0x46F75A: the drawable's tint shifts the lights of everything it draws
	const RGBColor tintNow = d->tintColor(presented ? (unsigned)presented->frame : 0u);
	const Vector3 tint(tintNow.red, tintNow.green, tintNow.blue);
	auto applyTint = [&](EntryView &ev) {
		if (ev.spellSwaps) dyn->set_source_weight(ev.instance, 1.0f - v.snowAmount);
		if (ev.instance < 0 || (ev.tint == tint && (ev.tintInstance == ev.instance || tint == Vector3())))
		{
			return;
		}
		dyn->set_instance_tint(ev.instance, tint);
		ev.tint = tint;
		ev.tintInstance = ev.instance;
	};
	std::vector<DrawEntry> &entries = d->entries();
	for (size_t k = 0; k < entries.size() && k < v.entries.size(); ++k)
	{
		DrawEntry &e = entries[k];
		EntryView &ev = v.entries[k];
		if (ev.ghost)
		{
			continue;
		}
		// RENDER-2: a structure being built moves along its own Z by the draw's construction offset (RW 0x4B686D)
		Transform3D entryXf = xf;
		if (e.constructionOffsetZ != 0.0f)
		{
			entryXf = toTransform(d->getBasis(), d->entryPosition(e), d->getInstanceScale());
		}
		const bool entryXfChanged = xfChanged || e.constructionOffsetZ != ev.offsetZ;
		ev.offsetZ = e.constructionOffsetZ;
		if (e.kind == W3D_DRAWKIND_MODEL && e.draw)
		{
			// lane COMBAT-4: a W3DTruckDraw's tires (Drawable::advanceTires, RW 0x4CBFFB): the front set and the mid / rear sets turn about their Y
			auto applyTires = [&]() {
				if (ev.instance < 0 || (e.frontTireBones.empty() && e.rearTireBones.empty()) || (ev.tireChanges == e.tireChanges && ev.tireInstance == ev.instance))
				{
					return;
				}
				std::vector<std::string> bones;
				std::vector<float> angles;
				for (const std::string &b : e.frontTireBones)
				{
					bones.push_back(b);
					angles.push_back(e.tireFront);
				}
				for (const std::string &b : e.rearTireBones)
				{
					bones.push_back(b);
					angles.push_back(e.tireRear);
				}
				dyn->set_instance_bone_spins_native(ev.instance, bones, angles);
				ev.tireChanges = e.tireChanges;
				ev.tireInstance = ev.instance;
			};
			// lane VISUAL-2: RW 0x46F48E (renderOneObject): an object fogged for the local player (its last sight) is lit by the fogged light environment,
			// the lights and the ambient times FogAlpha / ClearAlpha (RW 0x46DFD0)
			auto applyFogLook = [&]() {
				if (ev.instance < 0 || (ev.fogLook == fogLook && ev.fogLookInstance == ev.instance))
				{
					return;
				}
				dyn->set_instance_fogged(ev.instance, fogLook);
				ev.fogLook = fogLook;
				ev.fogLookInstance = ev.instance;
			};
			// Per-module animation fades multiply the drawable's fade,
			// stealth pulse and camera distance fade. Reuse the instance even at zero opacity.
			auto applyOpacity = [&]() {
				const float opacity = model_opacity(*d, e, ev);
				ev.animationOpacity = e.draw->animationOpacity();
				if (opacity != ev.opacity)
				{
					dyn->set_instance_opacity(ev.instance, opacity);
					ev.opacity = opacity;
				}
			};
			const bool animatedNow = e.animated && m_animations;
			animated += animatedNow ? 1 : 0;
			// lane CAH-2: a new colour set (Drawable::setCustomColors, RW 0x6727B0) chooses another model below
			const bool colorsChanged = d->customColorRevision() != ev.colorsRevision;
			if (!flagsChanged && !animatedNow && !colorsChanged && ev.posed)
			{
				if (entryXfChanged && ev.instance >= 0)
				{
					dyn->set_instance_transform(ev.instance, entryXf);
				}
				if (ev.instance >= 0) // lane STEALTH-1: the pulse moves without a pose change, and a revealed object returns to its own opacity
				{
					applyOpacity();
				}
				applyTires();
				applyFogLook();
				applyTint(ev);
				v.occlusionCalls.push_back((std::uint32_t)k); // lane OCCLUDE-1: listed after the passes, in drawable order
				continue;
			}
			e.draw->poseView(f);
			// Retain the swapped material during thaw, but never carry it to a
			// different mesh (damage, construction) or override another skin.
			if (flagsChanged)
			{
				const auto *state = e.draw->currentModelState();
				static const int snowBit = ModelCondition::indexOf("SNOW");
				// A blizzard borrows only the texture list. Do not change the actual
				// draw state, pose, model, FX, or gameplay modifiers. Snowbind wins
				// on overlap, and either source can keep the existing blend alive.
				const auto *swaps = snow && state && state->conditions.test(snowBit) ? f.textureSwaps : nullptr;
				if (snow && blizzard && !swaps && f.model && f.textureSwaps->empty() && snowBit >= 0)
				{
					if (const auto *data = dynamic_cast<const W3DModelDrawModuleData *>(e.data))
					{
						auto flags = d->getModelConditionFlags();
						flags.set(snowBit, true);
						const auto *winter = data->findBestInfo(flags);
						if (winter && winter->conditions.test(snowBit)) swaps = &winter->textures;
					}
				}
				if (swaps && !swaps->empty())
					ev.spellSwaps = std::make_shared<std::vector<TextureSwap>>(*swaps);
				else if (snow || v.snowAmount == 0.0f || !f.textureSwaps->empty() || !f.model || ev.rawModel != *f.modelName)
					ev.spellSwaps.reset();
			}
			if (ev.spellSwaps) f.textureSwaps = ev.spellSwaps.get();
			const bool shown = f.model && !e.moduleHidden && !fogHidden;
			// Donor W3DModelDrawRva000B8FA1.cpp (BFME2 0x4B8FA1): ordinary
			// owners use kind 1; hero custom palettes keep precedence. Bake before
			// filtering, using the existing RW 0x531C77 texture recolour routine.
			const auto palette = Render_House_Color_Params(d->getHouseColor(), d->customColorKind(), d->customColors());
			ev.colorsRevision = d->customColorRevision();
			// lane PERF-HD: the model key below (the lowered name, the house colour's "#..." suffix, the swap suffix) depends only on these inputs;
			// while they hold the key is `ev.model` already, so the strings are not made and compared again (every animated troop, every frame)
			if (!ev.animKeyHolds(f, shown, m_houseColors, palette, flagsChanged))
			{
			if (shown && *f.modelName != ev.rawModel)
			{
				ev.rawModel = *f.modelName;
				ev.rawLowered = AsciiStringUtil::lowered(*f.modelName);
			}
			static const std::string kNoModel;
			std::string coloredModel;
			if (shown && m_houseColors && palette.kind > 0)
			{
				char opt[96];
				std::snprintf(opt, sizeof(opt), "#%d&%d&%d&%d", palette.kind, (int)palette.colors[0], (int)palette.colors[1], (int)palette.colors[2]);
				coloredModel = "#" + ev.rawLowered + opt;
			}
			// stop S-5015: the state's `Texture = A B` swaps (a building's SNOW state on a snowy map) make another model variant, "<model>#tex&a=b"
			std::string swappedModel;
			if (shown && !f.textureSwaps->empty())
			{
				if (ev.swapSource != f.textureSwaps || flagsChanged)
				{
					ev.swapSource = f.textureSwaps;
					ev.swapSuffix = W3DInstancer::Texture_Swap_Suffix(*f.textureSwaps); // once per state change (Sol review r1: not every frame)
				}
				swappedModel = (!coloredModel.empty() ? coloredModel : ev.rawLowered) + ev.swapSuffix;
				// Once fully covered, use the same single-texture material as
				// a winter map. Retain the swap list for the reverse transition.
				if (ev.spellSwaps) swappedModel += "|spell-snow";
			}
			const std::string &plainModel = !swappedModel.empty() ? swappedModel : !coloredModel.empty() ? coloredModel : shown ? ev.rawLowered : kNoModel;
			// lane GLOW-1 (S-5231): a draw module with GlowEnabled gets a model of its own (the glow layer is a property of the model's draws), so another
			// drawable that shows the same W3D model without the flag does not glow
			std::string glowModel;
			if (shown && f.glow != 0)
			{
				glowModel = plainModel + (f.glow == 2 ? "|glow-emissive" : "|glow");
			}
			// lane SELWALL-1: a wall top or bridge (KINDOF_WALK_ON_TOP_OF_WALL) gets a model of its own whose surfaces draw the selection decals
			std::string selModel;
			if (shown && selectionDecalReceiver(d))
			{
				selModel = (glowModel.empty() ? plainModel : glowModel) + "|sel";
			}
			const std::string &ordinary = !selModel.empty() ? selModel : glowModel.empty() ? plainModel : glowModel;
			std::string lighting, construction;
			if (shown && current_profile() == SimulationProfile::Uber)
			{
				if (const auto *data = dynamic_cast<const W3DModelDrawModuleData *>(e.data))
				{
					lighting = ConstructionLighting::settledModel(*data, e.draw->currentModelState(), d->getModelConditionFlags());
					if (!lighting.empty()) construction = ordinary + ConstructionLighting::suffix(lighting);
				}
			}
			const std::string &model = construction.empty() ? ordinary : construction;
			if (model != ev.model)
			{
				if (ev.instance >= 0)
				{
					dyn->remove_instance(ev.instance);
					ev.instance = -1;
				}
				ev.model = model;
				ev.posed = false;
				ev.hidden.clear();
				ev.hiddenModel = nullptr;
				ev.opacity = 1.0f; // a new instance starts opaque
				if (!model.empty())
				{
					auto it = m_dynamicModels.find(model);
					int64_t mid;
					if (it == m_dynamicModels.end())
					{
						const double tm = nowMs();
						if (!lighting.empty()) dyn->Set_Build_Lighting(lighting);
						if (!swappedModel.empty())
						{
							dyn->Set_Build_Texture_Swaps(*f.textureSwaps, bool(ev.spellSwaps)); // taken by the add below (and add_model_colored's)
						}
						if (!selModel.empty())
						{
							dyn->Set_Build_Selection_Decals(true); // lane SELWALL-1: taken by the add below
						}
						if (!coloredModel.empty())
						{
							PackedInt64Array colors;
							for (int i = 0; i < 3; ++i)
							{
								colors.push_back((int64_t)palette.colors[i]);
							}
							mid = dyn->add_model_colored(toGodot(*f.modelName), palette.kind, colors);
						}
						else
						{
							mid = dyn->add_model(toGodot(*f.modelName));
						}
						if (mid >= 0 && f.glow != 0)
						{
							dyn->set_model_glow(mid, f.glow == 2);
						}
						m_dynamicModels[model] = mid;
						m_lastNewModelMs = timing::sumMs(m_lastNewModelMs, timing::elapsedMs(tm));
						++m_lastNewModels;
					}
					else
					{
						mid = it->second;
					}
					if (mid >= 0)
					{
						ev.instance = dyn->add_instance(mid, entryXf, String(), 0.0, 1.0);
						if (ev.instance >= 0 && m_houseColors && d->getHouseColor() != 0 && coloredModel.empty())
						{
							dyn->set_instance_house_color(ev.instance, houseColorOf(d->getHouseColor()));
						}
						if (ev.instance >= 0 && d->isKindOfName("INFANTRY"))
						{
							dyn->set_instance_infantry_light(ev.instance, true); // RENDER-1: the infantry light set (S-390)
						}
					}
				}
			}
			ev.animKeyValid = true;
			ev.animKeyShown = shown;
			ev.animKeyHouse = m_houseColors;
			ev.animKeySwapped = !swappedModel.empty();
			ev.animKeyKind = palette.kind;
			ev.animKeyGlow = f.glow;
			for (int i = 0; i < 3; ++i)
			{
				ev.animKeyColors[i] = (std::uint32_t)palette.colors[i];
			}
			}
			ev.animKeyName = f.modelName; // the new state's, also where it makes the same key
			ev.animKeySwaps = f.textureSwaps;
			if (ev.instance >= 0)
			{
				if (entryXfChanged && ev.posed)
				{
					dyn->set_instance_transform(ev.instance, entryXf);
				}
				const ModelConditionInfo *shadowState = e.draw->currentModelState();
				if (ev.shadowInstance != ev.instance || ev.shadowState != shadowState || ev.shadowData != e.data || ev.shadowOn != d->shadowsEnabled()) // S-3304: not every frame
				{
					// TOP20 #24: a drawable whose shadows were switched off (RW 0x672D28, ShadowWhenDead No) casts none
					dyn->set_instance_shadow_caster(ev.instance, e.kind != W3D_DRAWKIND_FLOOR && d->shadowsEnabled() ?
						ObjectShadow::casterKind(d->getTemplate(), dynamic_cast<const W3DModelDrawModuleData *>(e.data), shadowState) : ObjectShadow::CASTER_NONE);
					ev.shadowOn = d->shadowsEnabled();
					ev.shadowState = shadowState;
					ev.shadowData = e.data;
					ev.shadowInstance = ev.instance;
				}
				if (!ev.posed || animatedNow || flagsChanged) // RENDER-2: a MANUAL track (the build-up) changes its frame without being "animated"
				{
					// SMOOTH-1: the native call (no Godot String round trip per animated drawable per frame; the instancer caches the clip lookups)
					dyn->set_instance_pose_keyed(ev.instance, *f.clip0, f.clipKey0, f.frame0, *f.clip1, f.clipKey1, f.frame1, f.blendPercentage); // lane PERF-3: keyed
					dyn->set_instance_pose_share(ev.instance, e.draw->poseShareDelta()); // lane PERF-HD: retail's horde pose sharing (the draw's frame delta)
					ev.posed = true;
				}
				// the names frame() gives (the model's sub objects at the hidden indices, in index order), made when the draw's hidden set or the model changed
				if (f.model != ev.hiddenModel || f.hiddenGeneration != ev.hiddenGeneration)
				{
					ev.hiddenModel = f.model;
					ev.hiddenGeneration = f.hiddenGeneration;
					std::vector<std::string> names;
					if (f.model)
					{
						for (int i : *f.hiddenSubObjects)
						{
							names.push_back(f.model->SubObjects[(size_t)i].Name);
						}
					}
					if (names != ev.hidden)
					{
						dyn->set_instance_hidden_subobjects(ev.instance, toPacked(names));
						ev.hidden = std::move(names);
					}
				}
				applyTires();
				applyFogLook();
				applyTint(ev);
				applyOpacity();
				v.occlusionCalls.push_back((std::uint32_t)k); // lane OCCLUDE-1: listed after the passes, in drawable order
			}
			else
			{
				ev.posed = true;
			}
		}
		else if (!e.staticModel.empty() && (e.conditionHidden || e.moduleHidden || fogHidden || propHidden(e.kind)))
		{
			// RENDER-2: a floor draw whose HideIfModelConditions hold (the foundation floor while the structure is built): not drawn until they clear;
			// lane STEALTH-1: nor while the object is hidden for the local player (fogged, or an enemy's invisible object: the stealth gates have floor draws);
			// lane BUILD-4: nor while a script hid the module (a wall segment's BeginScript hides its ModuleTag_DrawFloor while it is built);
			// nor a prop while the detail level's ShowProps is off (propHidden)
			if (ev.instance >= 0)
			{
				dyn->remove_instance(ev.instance);
				ev.instance = -1;
			}
			ev.posed = false;
			ev.model.clear();
			ev.animKeyValid = false; // lane PERF-HD: the posed branch's key no longer describes `model`
		}
		else if (!e.staticModel.empty() && !e.moduleHidden)
		{
			ev.animKeyValid = false; // lane PERF-HD: this branch sets `model` itself
			// A floor uses WeatherTexture rather than the model's SNOW state.
			// Only this drawable sees the temporary weather, including thaw.
			const bool spellFloor = e.kind == W3D_DRAWKIND_FLOOR && !m_streakWeather && v.snowAmount > 0.0f;
			const int weather = spellFloor ? 1 : m_streakWeather;
			// lane HCKEY-1: the key and its palette / swaps are made again only when an input changed (not every frame)
			const std::uint32_t owner = d->getHouseColor();
			const int customKind = d->customColorKind();
			const std::uint32_t *custom = d->customColors();
			if (!ev.staticKeyValid || ev.staticKeySource != e.staticModel || ev.staticKeyData != e.data || ev.staticKeyKind != (int)e.kind ||
				ev.staticKeyWeather != weather || ev.staticKeyHouse != m_houseColors || ev.staticKeyOwner != owner ||
				ev.staticKeyCustomKind != customKind || std::memcmp(ev.staticKeyCustom, custom, sizeof(ev.staticKeyCustom)) != 0)
			{
				ev.staticKeyPalette = Render_House_Color_Params(owner, customKind, custom);
				ev.staticKeyColored = m_houseColors && ev.staticKeyPalette.kind > 0;
				ev.staticKeySwaps = e.kind == W3D_DRAWKIND_FLOOR ? floorWeatherSwaps(e.data, weather) : std::vector<TextureSwap>();
				ev.staticKey = AsciiStringUtil::lowered(e.staticModel) + W3DInstancer::Texture_Swap_Suffix(ev.staticKeySwaps) + (e.kind == W3D_DRAWKIND_FLOOR ? "#floor" : "");
				ev.staticGlow = staticGlowOf(e.data); // lane GLOW-1 (S-5231): a glowing module's model is a copy of its own, as on the animated path
				if (ev.staticGlow != 0)
				{
					ev.staticKey += ev.staticGlow == 2 ? "|glow-emissive" : "|glow";
				}
				if (selectionDecalReceiver(d))
				{
					ev.staticKey += "|sel"; // lane SELWALL-1: as on the animated path
				}
				if (ev.staticKeyColored)
				{
					const HouseColorParams &pp = ev.staticKeyPalette;
					ev.staticKey += "#palette&" + std::to_string(pp.kind) + "&" + std::to_string(pp.colors[0]) + "&" + std::to_string(pp.colors[1]) + "&" + std::to_string(pp.colors[2]);
				}
				if (spellFloor && !ev.staticKeySwaps.empty()) ev.staticKey += "|spell-snow";
				ev.staticKeySource = e.staticModel;
				ev.staticKeyData = e.data;
				ev.staticKeyKind = (int)e.kind;
				ev.staticKeyWeather = weather;
				ev.staticKeyHouse = m_houseColors;
				ev.staticKeyOwner = owner;
				ev.staticKeyCustomKind = customKind;
				std::memcpy(ev.staticKeyCustom, custom, sizeof(ev.staticKeyCustom));
				ev.staticKeyValid = true;
			}
			const HouseColorParams &palette = ev.staticKeyPalette;
			const bool colored = ev.staticKeyColored;
			const std::vector<TextureSwap> &swaps = ev.staticKeySwaps;
			const std::string &model = ev.staticKey;
			if(ev.model!=model && ev.instance>=0) {dyn->remove_instance(ev.instance);ev.instance=-1;ev.posed=false;}
			if (!ev.posed)
			{
				ev.posed = true;
				auto it = m_dynamicModels.find(model);
				int64_t mid;
				if (it == m_dynamicModels.end())
				{
					const double tm = nowMs();
					dyn->Set_Build_Texture_Swaps(swaps, spellFloor && !swaps.empty());
					dyn->Set_Build_Selection_Decals(selectionDecalReceiver(d)); // lane SELWALL-1
					dyn->Set_Build_Floor(e.kind == W3D_DRAWKIND_FLOOR);
					if(colored) {
					 PackedInt64Array colors;for(auto color:palette.colors) colors.push_back((int64_t)color);
					 mid=dyn->add_model_colored(toGodot(e.staticModel),palette.kind,colors);
					} else mid = dyn->add_model(toGodot(e.staticModel));
					if (mid >= 0 && ev.staticGlow != 0)
					{
						dyn->set_model_glow(mid, ev.staticGlow == 2);
					}
					m_dynamicModels[model] = mid;
					m_lastNewModelMs = timing::sumMs(m_lastNewModelMs, timing::elapsedMs(tm));
					++m_lastNewModels;
				}
				else
				{
					mid = it->second;
				}
				if (mid >= 0)
				{
					ev.instance = dyn->add_instance(mid, entryXf, String(), 0.0, 1.0);
					ev.model = model;
					ev.opacity = 1.0f; // a new instance starts opaque
					dyn->set_instance_shadow_caster(ev.instance, e.kind != W3D_DRAWKIND_FLOOR && d->shadowsEnabled() ?
						ObjectShadow::casterKind(d->getTemplate(), dynamic_cast<const W3DModelDrawModuleData *>(e.data), nullptr) : ObjectShadow::CASTER_NONE);
				}
			}
			else if (entryXfChanged && ev.instance >= 0)
			{
				dyn->set_instance_transform(ev.instance, entryXf);
			}
			if (ev.instance >= 0 && (ev.fogLook != fogLook || ev.fogLookInstance != ev.instance)) // lane VISUAL-2: the fogged light (as above)
			{
				dyn->set_instance_fogged(ev.instance, fogLook);
				ev.fogLook = fogLook;
				ev.fogLookInstance = ev.instance;
			}
			if (ev.instance >= 0) // lane STEALTH-1: a friend's invisible object pulses, a revealed one returns to full opacity (GameClient/StealthLook)
			{
				applyTint(ev);
				if (spellFloor && !swaps.empty()) dyn->set_source_weight(ev.instance, 1.0f - v.snowAmount);
				const float opacity = d->stealthOpacity(); // lane STEALTHLOOK-1: the drawable's stepped stealth opacity (+0xB4)
				if (opacity != ev.opacity)
				{
					dyn->set_instance_opacity(ev.instance, opacity);
					ev.opacity = opacity;
				}
			}
		}
	}
	if (takeGhost)
	{
		v.ghost = true;
		for (size_t k = 0; k < entries.size() && k < v.entries.size(); ++k)
		{
			EntryView &ev = v.entries[k];
			if (entries[k].kind != W3D_DRAWKIND_MODEL || !entries[k].draw)
			{
				continue;
			}
			ev.ghost = true;
			if (ev.instance >= 0)
			{
				// no drawable, so none of its tint or fades (RW 0x46F519; INFERENCE for the opacity: the camera fade and the stealth pulse are the drawable's)
				dyn->set_instance_tint(ev.instance, Vector3());
				ev.tint = Vector3();
				ev.tintInstance = ev.instance;
				ev.opacity = entries[k].draw->animationOpacity();
				dyn->set_instance_opacity(ev.instance, ev.opacity);
			}
		}
	}
	v.lastXf = xf;
	v.haveXf = true;
	v.seenChange = d->getChangeCount();
}

bool GameWorld::note_occlusion(DrawableView &v, const W3DInstancer &dyn, const std::vector<Plane> &frustum, const Transform3D &nodeXf) const
{
	bool ordered = v.siteVisible;
	if (!v.valid)
	{
		return ordered;
	}
	for (const std::uint32_t k : v.occlusionCalls)
	{
		EntryView &ev = v.entries[k];
		if (ev.instance < 0)
		{
			continue;
		}
		// RW 0x470C71: nor does a hidden one (a camera fade or a drawable's fade at 0)
		ev.occlusionOutside = ev.opacity <= 0.0f || dyn.instance_outside(ev.instance, frustum, nodeXf);
		ordered = ordered || !ev.occlusionOutside || ev.occlusion != 0 || ev.occlusionInstance != ev.instance;
	}
	return ordered;
}

void GameWorld::refresh_views(double deltaMs, bool paused)
{
	m_snowStep = paused ? 0.0 : std::max(0.0, deltaMs) / 3000.0;
	// lane STEALTHLOOK-1: the stealth pulse steps per client frame inside DrawableManager::advance (RW 0x673114), no clock needed here
	W3DInstancer *dyn = instancerOf(m_dynamicId);
	if (!m_game || !dyn)
	{
		m_lastViewsLocal = m_lastViewsSerial = 0;
		return;
	}
	DrawableManager &dm = m_game->drawables();
	for (const DrawableManager::Event &ev : dm.takeEvents())
	{
		if (ev.id >= m_views.size())
		{
			m_views.resize((size_t)ev.id + 1 + (m_views.size() >> 1));
		}
		if (ev.created)
		{
			if (const Drawable *d = dm.find(ev.id))
			{
				m_views[ev.id] = DrawableView();
				m_views[ev.id].valid = true;
				m_views[ev.id].entries.assign(d->entries().size(), EntryView());
			}
		}
		else
		{
			remove_view(ev.id);
		}
	}
	size_t animated = 0;
	const std::shared_ptr<const LogicSnapshot> presented = m_game->presentedSnapshot(); // SMOOTH-1: the frame the drawables show
	// lane OCCLUDE-1: RTS3DScene::Visibility_Check's lists (RW 0x470B83) in drawable order, the colours of the players with occludees and the switch. The
	// GameData values come with the snapshot (reading the logic here would wait for its worker). Retail lists only what passed the camera's sphere test
	// (RW 0x470CC5, the camera's Cull_Sphere): an instance outside the camera's frustum takes no place in the lists
	const float occludedLuminanceScale = presented ? presented->occludedColorLuminanceScale : 0.5f;
	RTS3DSceneOcclusion::Budget occlusionBudget;
	std::uint32_t occlusionTable[W3D_OCCLUSION_SLOTS] = {};
	std::vector<Plane> occlusionFrustum;
	{
		Camera3D *cam = update_view_eye();
		if (cam)
		{
			const TypedArray<Plane> planes = cam->get_frustum();
			for (int64_t k = 0; k < planes.size(); ++k)
			{
				occlusionFrustum.push_back(planes[k]);
			}
		}
	}
	const Transform3D instancerXf = dyn->is_inside_tree() ? dyn->get_global_transform() : dyn->get_transform();
	const size_t viewSlots = std::min(dm.slotCount(), m_views.size());
	// lane PERF-CLIENT: the drawables whose view work stays inside their own instances (view_is_local: no instance made or removed, no model
	// built, no clip or palette block looked up in the instancer's shared tables) are refreshed on the client job pool; the others follow on
	// this thread in slot order. Each instancer call of the first pass changes only its own instance (and sets dirty flags), so the result is
	// the serial loop's
	const LogicSnapshot *presentedRaw = presented.get();
	if (m_viewSerial.size() < viewSlots)
	{
		m_viewSerial.resize(viewSlots + viewSlots / 2);
	}
	std::atomic<size_t> animatedLocal{ 0 }, refreshedLocal{ 0 };
	const bool parallel = m_parallelViews && viewSlots >= 512;
	if (parallel)
	{
		JobSystem::client().parallelFor(viewSlots, 64, [&](size_t, size_t begin, size_t end) {
			W3DDrawPoseView f;
			size_t anim = 0, refreshed = 0;
			for (size_t id = std::max<size_t>(begin, 1); id < end; ++id)
			{
				prefetch_view(id, viewSlots);
				const bool local = view_is_local(id, *dyn, presentedRaw, f);
				m_viewSerial[id] = local ? 0 : VIEW_SERIAL;
				if (local)
				{
					refreshed += m_views[id].valid ? 1 : 0;
					refresh_view(id, dyn, presentedRaw, f, anim);
					m_viewSerial[id] = note_occlusion(m_views[id], *dyn, occlusionFrustum, instancerXf) ? VIEW_ORDERED : 0;
				}
			}
			animatedLocal.fetch_add(anim, std::memory_order_relaxed);
			refreshedLocal.fetch_add(refreshed, std::memory_order_relaxed);
		});
	}
	animated += animatedLocal; // the jobs are done (parallelFor returns after the last)
	m_lastViewsLocal = refreshedLocal;
	m_lastViewsSerial = 0;
	for (size_t id = 1; id < viewSlots; ++id)
	{
		if (!parallel)
		{
			prefetch_view(id, viewSlots);
		}
		if (!parallel || (m_viewSerial[id] & VIEW_SERIAL))
		{
			m_lastViewsSerial += m_views[id].valid ? 1 : 0;
			refresh_view(id, dyn, presentedRaw, m_viewPose, animated);
			m_viewSerial[id] = note_occlusion(m_views[id], *dyn, occlusionFrustum, instancerXf) ? VIEW_ORDERED : 0;
		}
		if (deltaMs == 0.0) LoadProfile::completed(id, viewSlots - 1);
	}
	// Only the main thread creates and retires placement nodes. A cancelled
	// order or a builder reaching the site ends the preview on this frame.
	for (auto it = m_placedSites.begin(); it != m_placedSites.end();)
	{
		if (it->first >= viewSlots || !m_views[it->first].siteVisible) it = m_placedSites.erase(it);
		else ++it;
	}
	// lane OCCLUDE-1: each noted entry's render object in RTS3DScene::Visibility_Check's lists (RW 0x470D75 .. 0x470EC5), in drawable order after both
	// passes (the budget admits in that order): translucent (the drawable's opacity below 1), an occluder, an occludee drawn in its controlling player's
	// colour (slot = player index + 1) or plain
	for (size_t id = 1; id < viewSlots; ++id)
	{
		if (!(m_viewSerial[id] & VIEW_ORDERED))
		{
			continue;
		}
		DrawableView &v = m_views[id];
		if (v.siteVisible)
		{
			auto &preview = m_placedSites[id];
			if (!preview) preview = std::make_unique<PlacementGhostRenderer>(this, m_fs);
			preview->syncSite(*m_game, *dm.find((DrawableID)id), deltaMs);
		}
		if (!v.valid || v.occlusionCalls.empty())
		{
			continue;
		}
		const ObjectSnapshot *stealthRec = v.occlusionRec;
		for (const std::uint32_t k : v.occlusionCalls)
		{
			EntryView &ev = v.entries[k];
			if (ev.instance < 0)
			{
				continue;
			}
			const RTS3DSceneOcclusion::Role role = ev.occlusionOutside ? RTS3DSceneOcclusion::ROLE_NONE
				: occlusionBudget.admit(v.occlusionEligible, ev.opacity < 1.0f);
			int code = 0;
			if (role == RTS3DSceneOcclusion::ROLE_OCCLUDER)
			{
				code = 0x100;
			}
			else if (role == RTS3DSceneOcclusion::ROLE_OCCLUDEE && stealthRec->ownerIndex >= 0 && stealthRec->ownerIndex + 1 < W3D_OCCLUSION_SLOTS)
			{
				code = stealthRec->ownerIndex + 1;
				if (occlusionTable[code] == 0)
				{
					occlusionTable[code] = RTS3DSceneOcclusion::occludedColor(stealthRec->ownerColor, occludedLuminanceScale);
				}
			}
			if (code == ev.occlusion && ev.occlusionInstance == ev.instance)
			{
				continue;
			}
			dyn->set_instance_occlusion(ev.instance, (code & 0x100) != 0, code & 0xFF);
			ev.occlusion = code;
			ev.occlusionInstance = ev.instance;
		}
	}
	m_animatedDrawables = animated;
	// lane OCCLUDE-1: the colours are drawn while GameData UseBehindBuildingMarker (+ 0x68) and TheGameLogic + 0x99 are set (RW 0x470744 / 0x4707B6; the
	// shadow map test does not arise: the passes cast no shadows). A colour or switch change reaches the shaders once
	const bool occlusionOn = presented && presented->useBehindBuildingMarker && presented->showBehindBuildingMarkers;
	const bool colorsChanged = m_occlusionColors.is_null() || std::memcmp(occlusionTable, m_occlusionTable, sizeof(occlusionTable)) != 0;
	if (colorsChanged)
	{
		std::memcpy(m_occlusionTable, occlusionTable, sizeof(occlusionTable));
		PackedByteArray bytes;
		bytes.resize(W3D_OCCLUSION_SLOTS * 4);
		for (int i = 0; i < W3D_OCCLUSION_SLOTS; ++i)
		{
			bytes.set(i * 4 + 0, (uint8_t)((occlusionTable[i] >> 16) & 0xFF));
			bytes.set(i * 4 + 1, (uint8_t)((occlusionTable[i] >> 8) & 0xFF));
			bytes.set(i * 4 + 2, (uint8_t)(occlusionTable[i] & 0xFF));
			bytes.set(i * 4 + 3, (uint8_t)((occlusionTable[i] >> 24) & 0xFF));
		}
		const Ref<Image> img = Image::create_from_data(W3D_OCCLUSION_SLOTS, 1, false, Image::FORMAT_RGBA8, bytes);
		if (m_occlusionColors.is_null())
		{
			m_occlusionColors = ImageTexture::create_from_image(img);
		}
		else
		{
			m_occlusionColors->update(img);
		}
	}
	if (colorsChanged || m_occlusionOn != (occlusionOn ? 1 : 0))
	{
		m_occlusionOn = occlusionOn ? 1 : 0;
		W3D_Set_Occlusion(occlusionOn, m_occlusionColors);
	}
	update_blob_shadows(); // lane BLOBSHADOW-1: the drawables' SHADOW_DECAL blobs (client only)
	update_decal_shadows(deltaMs); // lane DRAWDECAL-1: their alpha / additive decal shadows, for the HUD
	placeBuffs(); // lane SPELL-4: their buffs' glows
	const double ts = nowMs();
	refresh_streaks(!paused);
	m_lastStreakMs = timing::elapsedMs(ts);
}

void GameWorld::advance(double delta)
{
	{
		// lane PERF-1: everything the main thread ran since the last advance (the whole previous render frame: scripts, this node, Godot's rendering)
		const double cpu = timing::threadCpuMs();
		m_lastMainCpuMs = m_mainCpuAtAdvance < 0.0 ? 0.0 : timing::spanMs(cpu, m_mainCpuAtAdvance);
		m_mainCpuAtAdvance = cpu;
	}
	if (!m_game)
	{
		return;
	}
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	// Count both heldClientWork's glow builds and refresh_views' drawable builds.
	m_lastNewModels = m_lastNewStreakMaterials = 0;
	m_lastNewModelMs = 0.0;
	prewarm_wave_tick(); // Only a settled local pause can run a speculative build.
	if (m_paused)
	{
		// the simulation and the animations stand still; the streak ribbons still face the camera of this frame (the camera moves while paused)
		if (m_clientPool)
		{
			m_clientPool->restore(); // lane PERF-CLIENT: no logic frame runs while paused, so the paused view has every thread
		}
		if (m_netSession)
		{
			// SMOOTH-1 (review r4): a network game keeps its transport and protocol pumped while paused (a presentation-only advance: no batch runs)
			if (m_netSpectating)
			{
				const NetGameSession::SpectateState st = m_netSession->spectateStep(*m_game, 0);
				m_netLoaded = st == NetGameSession::SpectateState::Following || st == NetGameSession::SpectateState::Ended;
				if (m_netSession->spectatorFailed())
				{
					m_paused = true;
				}
			}
			else
			{
				m_netSession->service();
			}
			if (!m_netSpectating || !m_netSession->spectatorFailed())
			{
				m_game->advance(0.0);
			}
		}
		refresh_streaks(false);
		if (camera_fades_changed()) // S-096: the camera moves while paused; a model's fade also decides its part in the occlusion lists
		{
			refresh_views(0.0, true);
		}
		update_blob_shadows(); // lane BLOBSHADOW-1 (review): the blob layer covers the camera's ground footprint, and the camera moves while paused
		update_decal_shadows(0.0); // lane DRAWDECAL-1 (review): turning the shadows off in the paused game's options applies at once; the fades' clock stands
		refresh_shroud(false, timing::secondsToMs(delta)); // lane FOGFX-1: a pending fade goes on while paused (retail's is wall clock)
		m_game->endClientWindow(); // RENDERWAIT-1: no frames are queued while paused
		return;
	}
	const double t0 = nowMs();
	const double dt = delta * m_timeScale;
	double logicDt = dt;
	if (m_netSession && !m_netStart.online)
	{
		// Keep pumping lockstep with zero elapsed time, including the call that clears the load barrier.
		if (!m_netLoaded)
		{
			logicDt = 0.0;
		}
		else if (m_netFirstStep && dt > 0.0)
		{
			m_netFirstStep = false;
			if (m_autoAdvance)
			{
				// Godot can still include loading time. Allow one 60 Hz frame with one tick of lead.
				logicDt = std::min(dt, m_netStart.runAhead == 1 ? 1.0 / 60.0 : 0.033);
			}
		}
	}
	if (m_netSession)
	{
		// MP-1: the network first (the frame data that arrived, late lobby datagrams), then the scripted player of a demo / test peer. SMOOTH-1: this
		// thread is the protocol owner (LiveGame::advance pumps the driver on every call, also while the worker runs a frame or the lockstep stalls)
		if (m_lan)
		{
			// lane MP-2: the LAN lobby answers a repeated GAME_START while the game runs (a lost GAME_START_ACK keeps the host waiting)
			m_lan->update(NetMilliseconds());
			m_lan->takeEvents();
		}
		if (m_netSpectating)
		{
			// lane ONLINE-3: a spectator: the catch-up runs the relay's log at full speed (about 40 ms of frames per process call); once at the log's
			// edge the step only fetches and assembles, and advance below runs the frames at the game's pace (the presentation interpolates)
			const bool catchingUp = m_netSession->spectatorAutoCatchupInProgress();
			const NetGameSession::SpectateState st = m_netSession->spectateStep(*m_game, catchingUp ? 40 : 0);
			m_netLoaded = st == NetGameSession::SpectateState::Following || st == NetGameSession::SpectateState::Ended;
		}
		else
		{
			m_netSession->service();
			if (m_netRejoining)
			{
				// lane ONLINE-3: the rejoin's catch-up: the relay's log at full speed (about 40 ms per process call), then lockstep
				const NetGameSession::RejoinState rs = m_netSession->rejoinStep(*m_game, 40);
				if (rs == NetGameSession::RejoinState::Live || rs == NetGameSession::RejoinState::Failed)
				{
					m_netRejoining = false;
					m_netLoaded = rs == NetGameSession::RejoinState::Live;
				}
			}
			else if (!m_netLoaded)
			{
				m_netLoaded = m_netSession->pollLoaded();
			}
		}
		if (m_netScript && m_game->frame() != m_netScriptFrame && m_game->logicHeld()) // RENDERWAIT-1: its commands only where the logic is held
		{
			m_netScriptFrame = m_game->frame();
			m_netScripted += ScriptedPlayer::issue(*m_game, m_netPlayer, m_netStartPos, m_game->commands());
		}
	}
	// lane ONLINE-3: rejoinStep runs the catch-up frames itself; so does spectateStep until the spectator reaches the log's edge
	const bool spectatorCatchingUp = m_netSpectating && m_netSession && m_netSession->spectatorAutoCatchupInProgress();
	const bool spectatorFailed = m_netSpectating && m_netSession && m_netSession->spectatorFailed();
	if (spectatorFailed)
	{
		m_paused = true;
	}
	// lane RENDERWAIT-1: with the logic on its worker, the client work that reads the live logic (the audio, the effects' logic part, the tree events) runs
	// in the client window, before this render frame's logic frames are queued: LiveGame::advance ends the window (the worker may then run them while
	// this thread presents and draws). A render frame without a window (the worker inside a frame) skips it; nothing here waits for the worker.
	// Single-threaded, the frames run inside advance and this work follows them, as before.
	const bool threaded = m_game->logicThread();
	m_fxPendingDt = timing::sumMs(m_fxPendingDt, dt); // seconds: a plain sum through the timing facade (the audited file's float rule)
	adaptClientPool(threaded); // lane PERF-CLIENT: between dispatches (the main thread's)
	if (threaded)
	{
		heldClientWork(dt);
	}
	m_lastLogicFrames = m_netRejoining || spectatorCatchingUp || spectatorFailed ? 0 : m_game->advance(logicDt);
	if (m_replayPlayback && m_replayPlayback->hasMismatch())
	{
		m_paused = true;
	}
	updateEndGame(); // lane END-1: the end sequence reads the presented frame
	if (!threaded)
	{
		heldClientWork(dt);
	}
	const double t1 = nowMs();
	// lane FOGFX-1: the shroud fades on the wall clock (RW 0x472CF2 reads timeGetTime), the render frame's unscaled delta (fixed under Movie Maker)
	refresh_shroud(false, timing::secondsToMs(delta));
	const double tv = nowMs();
	m_lastShroudMs = timing::spanMs(tv, t1);
	refresh_views(dt * 1000.0);
	if (m_weather)
	{
		// lane WEATHER-1: the weather follows the presented frame's TheGlobalWeatherSystem (never the live logic)
		const std::shared_ptr<const LogicSnapshot> shown = m_game->presentedSnapshot();
		if (shown && (shown->weatherDelayX || shown->weatherDelayY))
			m_weather->front = Vector3(shown->weatherDelayX, shown->weatherDelayY, shown->weatherDelayBase);
		else
			m_weather->front = Vector3();
		m_weather->advance(dt, shown ? shown->globalWeather : 0, shown ? &shown->weatherCasterSide : nullptr);
	}
	const double tf = nowMs();
	m_lastViewsMs = timing::spanMs(tf, tv);
	updateTreeTopple(dt); // lane SPELL-3
	updateTreeSway(dt);   // lane VISUAL-2
	const double t2 = nowMs();
	m_lastFxMs = timing::spanMs(t2, tf);
	if (m_textureAnimation)
	{
		m_textureClock += dt;
		if (W3DInstancer *s = instancerOf(m_staticId))
		{
			s->set_global_time(m_textureClock);
			s->update_mappers();
		}
		if (W3DInstancer *d = instancerOf(m_dynamicId))
		{
			d->set_global_time(m_textureClock);
		}
	}
	m_lastLogicMs = timing::spanMs(t1, t0);
	m_lastSyncMs = timing::spanMs(t2, t1);
	m_lastAdvanceMs = timing::elapsedMs(t0);
}

// lane RENDERWAIT-1: the render side's work that reads the live logic, at a point the logic is held (the client window, or single-threaded after the frames):
// the logic's deferred audio calls, the object sounds, the effect player's logic part and the tree events. Skipped when the logic is not held (the worker is
// inside a frame): the next held render frame does it, the effects' time is kept until then.
Dictionary GameWorld::get_buff_state() const
{
	Dictionary r;
	Array list;
	Array errors;
	static const float kIdentity[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
	const W3DInstancer *dyn = instancerOf(m_dynamicId);
	if (m_liveFX)
	{
		for (const auto &kv : m_liveFX->buffs().buffs())
		{
			const ClientBuffs::Buff &b = kv.second;
			Dictionary e;
			e["object"] = (int64_t)b.object;
			e["type"] = (int64_t)b.type;
			e["thing"] = toGodot(b.thing);
			e["model"] = toGodot(b.model);
			e["opacity"] = b.opacity;
			e["state"] = (int64_t)b.state;
			auto it = m_buffInstances.find(b.serial);
			e["instance"] = it == m_buffInstances.end() ? (int64_t)-2 : it->second;
			const Drawable *d = m_game->drawables().findByObject(b.object);
			if (dyn && d && it != m_buffInstances.end() && it->second >= 0)
			{
				// for the tests: where the glow stands, and how far that is from the drawable it belongs to (0 in every drawn frame: placeBuffs)
				const Vector3 at = dyn->get_instance_transform_native(it->second).origin;
				e["position"] = at;
				e["lag"] = at.distance_to(toTransform(kIdentity, *d->getPosition(), 1.0f).origin);
			}
			list.push_back(e);
		}
		for (const std::string &err : m_liveFX->buffErrors())
		{
			errors.push_back(toGodot(err));
		}
	}
	r["count"] = (int64_t)list.size();
	r["drawn"] = (int64_t)m_buffsDrawn;
	r["buffs"] = list;
	r["errors"] = errors;
	return r;
}

void GameWorld::syncBuffs(double dt)
{
	// lane SPELL-4 (GameClient/BuffDraw.h): TBuff::UpdateFade once per mesh of the model in a drawn frame (RotWK draws at 30 a second, S-456), the expiry on the logic frame; each
	// buff is its W3DBuffDraw model at the drawable's position (RW 0x676711) and instance scale (+ 0x200), not turned (W3DBuffBufferFill: the vertices are
	// scaled and offset only), faded through the instance opacity (S-4642). This half reads the live logic, so it runs only while the logic is held; where
	// the models stand and whether they show is placeBuffs, in every drawn frame
	W3DInstancer *dyn = instancerOf(m_dynamicId);
	ClientBuffs &buffs = m_liveFX->buffs();
	m_liveFX->updateBuffOwners(); // an object that died fades its buffs out (RW 0x68D950)
	buffs.advance(dt, m_game->logic().getFrame()); // the fade on the 30 Hz client clock (client code: GameClient/BuffDraw.cpp)
	static const float kIdentity[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
	std::set<uint64_t> live;
	std::vector<::ObjectID> gone;
	for (const auto &kv : buffs.buffs())
	{
		const ClientBuffs::Buff &b = kv.second;
		Drawable *d = m_game->drawables().findByObject(b.object);
		if (!d)
		{
			gone.push_back(b.object); // the object and its drawable are gone: so is its BuffManager
			continue;
		}
		live.insert(b.serial);
		if (!dyn)
		{
			continue;
		}
		auto inst = m_buffInstances.find(b.serial);
		if (inst == m_buffInstances.end())
		{
			auto it = m_dynamicModels.find(b.model);
			int64_t mid = it == m_dynamicModels.end() ? -1 : it->second;
			if (it == m_dynamicModels.end())
			{
				const double tm = nowMs();
				mid = dyn->add_model(toGodot(b.model)); // a model that does not build is in the instancer's report
				m_dynamicModels[b.model] = mid;
				m_lastNewModelMs = timing::sumMs(m_lastNewModelMs, timing::elapsedMs(tm));
				++m_lastNewModels;
			}
			const int64_t id = mid >= 0 ? dyn->add_instance(mid, toTransform(kIdentity, *d->getPosition(), d->getInstanceScale()), String(), 0.0, 1.0) : -1;
			inst = m_buffInstances.emplace(b.serial, id).first;
		}
	}
	for (::ObjectID id : gone)
	{
		buffs.removeObject(id);
	}
	for (auto it = m_buffInstances.begin(); it != m_buffInstances.end();)
	{
		if (live.count(it->first))
		{
			++it;
			continue;
		}
		if (dyn && it->second >= 0)
		{
			dyn->remove_instance(it->second);
		}
		it = m_buffInstances.erase(it);
	}
}

void GameWorld::placeBuffs()
{
	// the drawables have moved to the presented frame (refresh_views): the glows go with them. Only client state and the presented snapshot are read, so
	// it needs no held logic: placed in syncBuffs they stayed one drawn frame behind their drawable, and stood still while the worker was inside a frame
	W3DInstancer *dyn = instancerOf(m_dynamicId);
	if (!dyn || !m_liveFX || m_buffInstances.empty())
	{
		return;
	}
	static const float kIdentity[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
	const std::shared_ptr<const LogicSnapshot> presented = m_game->presentedSnapshot(); // lane VISUAL-2 r2
	for (const auto &kv : m_liveFX->buffs().buffs())
	{
		const ClientBuffs::Buff &b = kv.second;
		const auto inst = m_buffInstances.find(b.serial);
		if (inst == m_buffInstances.end() || inst->second < 0)
		{
			continue;
		}
		Drawable *d = m_game->drawables().findByObject(b.object);
		if (!d)
		{
			dyn->set_instance_opacity(inst->second, 0.0f); // its drawable is gone: the next held frame removes the instance
			continue;
		}
		// lane VISUAL-2 r2: a TBuff shows only while its drawable is visible: TBuff + 0x44 starts as the drawable's + 0x441 (RW 0x4D136F) and is written
		// with it every client frame (RW 0x6458C0 -> 0x67055A -> 0x670AF4 -> 0x764358): a buffed object gone into the shroud, invisible or hidden by its
		// container shows none; nor does one another buff hides (RW 0x4D1CEC), nor one whose cell is not clear for the local player, fogged too (RW 0x4D1CFB ->
		// 0x4D13F1): it has not the grace a drawable has
		const bool hidden = d->presentedLook(presented.get(), m_shroudDrawn).hidden || (m_shroudDrawn && m_liveFX->shroudStatusAt(*d->getPosition()) != (int)FX_SHROUD_CLEAR);
		dyn->set_instance_transform(inst->second, toTransform(kIdentity, *d->getPosition(), d->getInstanceScale()));
		dyn->set_instance_opacity(inst->second, hidden ? 0.0f : b.shownOpacity());
		if (!hidden && !b.suppressed)
		{
			++m_buffsDrawn;
		}
	}
}

void GameWorld::heldClientWork(double dt)
{
	if (!m_game->logicHeld())
	{
		return;
	}
	LiveGameAudio::drainDeferredAudio(); // S-814 (also without the effect player)
	applyPendingScriptAudio(); // RENDERWAIT-1 r2: the script requests' sounds taken in render frames the logic was not held in
	// A big battle: the render frame that takes over a new logic frame applies all its events, so the sounds that follow the objects' states (thousands of
	// objects looked at) wait for the next render frame. Never twice in a row, and only while the logic has nothing to run and gets nothing in this render
	// frame, so that it is held in the next one too
	const UnsignedInt audioFrame = m_game->logic().getFrame();
	constexpr size_t kManyObjects = 2000;
	const bool audioWaits = !m_audioWaited && audioFrame != m_audioFrameSeen && m_game->logicThread() && m_game->logic().getObjectCount() >= kManyObjects
		&& m_game->logicIdle() && m_game->msUntilNextFrame() > timing::secondsToMs(dt) + 1.0;
	m_audioFrameSeen = audioFrame;
	m_audioWaited = audioWaits;
	if (m_audio && audioWaits)
	{
		m_audio->beginLogFrame(); // the effects below play their sounds in the new logic frame
	}
	else if (m_audio)
	{
		m_audio->update(); // AUDIO-2: the object ambient sounds follow the frame's states (SMOOTH-1: it reads the live game)
	}
	if (m_liveFX)
	{
		// lane FX-2: the drawables' ParticleSysBone systems follow their states, then the particles step (30 Hz client steps inside FXPlayer) and redraw.
		// SMOOTH-1: the effect player reads the live objects (attached systems, the queued logic effects' playback): only while the logic is held; the time
		// of the render frames the worker was busy in is kept and stepped then
		LiveGameAudio::drainDeferredAudio(); // S-814: the logic's audio calls of the frames done (unit voices, fire sounds, Lua sounds), in call order
		m_liveFX->flushPending();
		m_liveFX->updateAttachedSystems();
		m_fxPlayer->advance(m_fxPendingDt);
		syncBuffs(m_fxPendingDt); // lane SPELL-4
	}
	m_fxPendingDt = 0.0;
	if (m_treeTopple)
	{
		// lane SPELL-3: the logic's tree events (TerrainTrees: Devastation's topple and the lumber taken) start the falls of the static layer's trees
		const std::vector<TerrainTrees::Event> &events = m_game->logic().trees().events();
		for (; m_treeEventsSeen < events.size(); ++m_treeEventsSeen)
		{
			const TerrainTrees::Event &e = events[m_treeEventsSeen];
			switch (e.kind)
			{
			case TerrainTrees::Event::TOPPLE:
				m_treeTopple->topple(e.clientId, e.direction, e.speed);
				clearFootprint(e.position, 0.0f, e.shapes, true); // lane TREES1: slot 0x4C, the props at the felled tree
				break;
			case TerrainTrees::Event::REMOVE:
				m_treeTopple->remove(e.clientId);
				break;
			case TerrainTrees::Event::REMOVE_NOW:
				m_treeTopple->removeNow(e.clientId); // lane TREES1: slot 0x58
				break;
			case TerrainTrees::Event::CLEAR_FOOTPRINT:
				clearFootprint(e.position, e.angle, e.shapes, false); // lane TREES1: slot 0x48
				break;
			}
		}
	}
}

// lane SPELL-3: the logic's tree events (TerrainTrees: Devastation's topple and the lumber taken) drive the falling trees of the static layer (TreeTopple);
// the events are read where the logic is held (heldClientWork), the fall is drawn every frame
// lane VISUAL-2: RW 0x4ED508's sway update (skipped while the game is paused: advance returns before this) with the presented breeze, then the
// vegetation effect's SwayOffsets (RW 0x4E61EE) for every rigid W3D shader (W3DVegetationSway.h, w3dshadergen.cpp)
void GameWorld::updateTreeSway(double dt)
{
	if (!m_vegSway || !m_game || !m_clientRuntime)
	{
		return;
	}
	const std::shared_ptr<const LogicSnapshot> presented = m_game->presentedSnapshot();
	if (!presented)
	{
		return;
	}
	m_vegSway->advanceSeconds(presented->breeze, m_clientRuntime->random(), dt);
	W3DVegetationSway::Vec3 sway[W3DVegetationSway::MAX_SWAY_TYPES + 1];
	m_vegSway->swayOffsets(sway, true);
	float offsets[10][3];
	for (int i = 0; i < 10; ++i)
	{
		offsets[i][0] = sway[i + 1].x;
		offsets[i][1] = sway[i + 1].y;
		offsets[i][2] = sway[i + 1].z;
	}
	W3D_Set_Sway_Offsets(offsets);
}

// lane TREES1: TheTerrainVisual slot 0x48 (the shrub buffer's RW 0x4E96D9: a cylinder of height 35, radius 14 at the shrub; the prop buffer's RW 0x4EEB15: a
// cylinder of height 5 * scale, radius 2 * scale at the prop) and slot 0x4C (the props only): every one the geometry at `pos` / `angle` overlaps (RW 0xAD2CE0)
// goes, drawn at scale 0 from then on
void GameWorld::clearFootprint(const Coord3D &pos, float angle, const std::vector<ObjectGeometry::Shape> &shapes, bool propsOnly)
{
	W3DInstancer *st = instancerOf(m_staticId);
	if (!st || shapes.empty())
	{
		return;
	}
	bool any = false;
	std::vector<ObjectGeometry::Shape> c(1);
	c[0].type = ObjectGeometry::SHAPE_CYLINDER;
	for (FootprintView &f : m_footprintViews)
	{
		if (f.removed || (propsOnly && !f.prop))
		{
			continue;
		}
		c[0].height = f.prop ? SimMath::mulf32(f.scale, 5.0f) : 35.0f;                        // RW 0xBDAE58 * scale / RW 0xBE4CB8
		c[0].majorRadius = c[0].minorRadius = f.prop ? SimMath::mulf32(f.scale, 2.0f) : 14.0f; // RW 0xBD889C * scale / RW 0xBDD368
		if (!NotifyCrushModules::geometriesOverlap(shapes, pos, angle, c, f.position, 0.0f))
		{
			continue;
		}
		f.removed = true;
		static const float identity[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
		st->set_instance_transform(f.instance, toTransform(identity, f.position, 0.0f));
		any = true;
	}
	if (any)
	{
		st->update_now();
	}
}

void GameWorld::updateTreeTopple(double dt)
{
	if (!m_treeTopple || !m_game)
	{
		return;
	}
	m_treeTopple->advance(dt);
	if (m_fxPlayer && m_fxPlayer->playback())
	{
		for (const TreeTopple::FX &fx : m_treeTopple->takeFX())
		{
			m_fxPlayer->playback()->playFXList(fx.name, fx.position, false); // ToppleFX / BounceFX at the tree (ZH FXList::doFXPos)
		}
	}
	W3DInstancer *st = instancerOf(m_staticId);
	if (!st)
	{
		return;
	}
	bool any = false;
	for (size_t i : m_treeTopple->takeChanged())
	{
		if (i >= m_treeViews.size())
		{
			continue;
		}
		const ToppleTreeView &v = m_treeViews[i];
		float b[9];
		Coord3D pos;
		m_treeTopple->placement(i, v.basis, v.position, b, pos);
		if (m_treeTopple->trees()[i].state == TreeTopple::GONE)
		{
			st->set_instance_transform(v.instance, toTransform(b, pos, 0.0f)); // sunk away: drawn at scale 0
		}
		else
		{
			st->set_instance_transform(v.instance, toTransform(b, pos, v.scale));
		}
		any = true;
	}
	if (any)
	{
		st->update_now();
	}
}

int64_t GameWorld::get_frame() const
{
	return m_game ? (int64_t)m_game->logic().getFrame() : -1; // SMOOTH-1: a live query (waits for the logic worker)
}

int64_t GameWorld::get_presented_frame() const
{
	// lane PATHPERF-1: the logic frame of the last published snapshot, without waiting for the worker (a render-frame query must never block on a
	// long logic frame: --perf-log's per-frame line used get_frame and so waited out every order frame)
	return m_game ? (int64_t)m_game->frame() : -1;
}

int64_t GameWorld::get_state_hash() const
{
	return m_game ? (int64_t)m_game->logic().computeStateHash() : -1;
}

double GameWorld::get_alpha() const
{
	return m_game ? m_game->alpha() : 0.0;
}

int64_t GameWorld::get_object_count() const
{
	return m_game ? (int64_t)m_game->logic().getObjectCount() : 0;
}

Array GameWorld::get_object_ids() const
{
	Array a;
	if (m_game)
	{
		for (const ::Object *o = m_game->logic().getFirstObject(); o; o = o->getNextObject())
		{
			a.push_back((int64_t)o->getID());
		}
	}
	return a;
}

Dictionary GameWorld::get_combat_report() const
{
	Dictionary d;
	d["ok"] = false;
	if (!m_game)
	{
		return d;
	}
	const CombatState &c = m_game->logic().combat();
	d["ok"] = true;
	d["kills"] = (int64_t)c.counters().kills;
	d["damage_applications"] = (int64_t)c.counters().damageApplications;
	d["bounty_paid"] = (int64_t)c.counters().bountyPaid;
	d["in_flight"] = (int64_t)c.inFlight();
	d["projectiles_launched"] = (int64_t)c.counters().projectilesLaunched;
	d["projectiles_detonated"] = (int64_t)c.counters().projectilesDetonated;
	d["projectile_ground_hits"] = (int64_t)c.counters().projectileGroundHits;
	d["unported_nuggets"] = (int64_t)c.counters().unportedNuggets;
	d["auto_acquire"] = c.autoAcquireEnabled();
	// lane COMBAT-2: structures that reached rubble, collapses begun / finished, delayed deaths
	d["rubble_entered"] = (int64_t)c.counters().rubbleEntered;
	d["collapses_begun"] = (int64_t)c.counters().collapsesBegun;
	d["collapses_done"] = (int64_t)c.counters().collapsesDone;
	d["delayed_deaths"] = (int64_t)c.counters().delayedDeaths;
	// lane WARG-1: the crush / trample counters (S-580), for the cavalry viewers
	d["crushes"] = (int64_t)c.counters().crushes;
	d["crush_weapon_shots"] = (int64_t)c.counters().crushWeaponShots;
	d["crush_knockbacks"] = (int64_t)c.counters().crushKnockbacks;
	d["crush_bumps"] = (int64_t)c.counters().crushBumps;
	// every castle breach (hashed); the client plays the EVA for those whose owner is its local player
	Array breaches;
	for (const CombatState::CastleBreach &b : c.castleBreaches())
	{
		Dictionary e;
		e["frame"] = (int64_t)b.frame;
		e["object"] = (int64_t)b.objectId;
		e["owner"] = b.ownerPlayerIndex;
		breaches.push_back(e);
	}
	d["castle_breaches"] = breaches;
	return d;
}

// lane COMBAT-2: a game that was not started from a skirmish setup (the HUD viewer) switches the victory rules on once its sides have their structures (RW cachePlayerPtrs
// RW 0x808B6A caches the players; from then on a player with no base and no builder is eliminated, 25 frames into the game at the earliest)
void GameWorld::start_victory_rules(const PackedStringArray &players)
{
	if (!m_game)
	{
		return;
	}
	if (players.is_empty())
	{
		m_game->logic().victory().init();
		return;
	}
	std::vector<::Player *> list;
	for (int i = 0; i < players.size(); ++i)
	{
		if (::Player *p = m_game->players().findPlayerWithName(std::string(players[i].utf8().get_data())))
		{
			list.push_back(p);
		}
	}
	m_game->logic().victory().initWithPlayers(list);
}

// lane COMBAT-2: the skirmish win / lose state the end-of-game message is made from: { ok, single_alliance, end_frame, observer, local_slot, defeated: [player index ...],
// events: [{ frame, kind ("player_defeated" | "alliance_victory"), player }], local_defeated, local_victorious }
Dictionary GameWorld::get_victory_report() const
{
	Dictionary d;
	d["ok"] = false;
	if (!m_game)
	{
		return d;
	}
	const VictoryConditions &v = static_cast<const GameLogic &>(m_game->logic()).victory(); // the client only reads: nothing here may change the simulation's hashed state
	d["ok"] = true;
	d["single_alliance"] = v.singleAllianceRemaining();
	d["end_frame"] = (int64_t)v.endFrame();
	d["observer"] = v.isObserver();
	d["local_slot"] = v.localSlot();
	Array defeated;
	for (int i = 0; i < v.cachedPlayers(); ++i)
	{
		if (v.isDefeated(i))
		{
			defeated.push_back(v.cachedPlayerIndex(i)); // the real player index, as the events carry
		}
	}
	d["defeated"] = defeated;
	Array events;
	for (const VictoryConditions::Event &e : v.events())
	{
		Dictionary ev;
		ev["frame"] = (int64_t)e.frame;
		ev["kind"] = e.kind == VictoryConditions::Event::ALLIANCE_VICTORY ? "alliance_victory" : "player_defeated";
		ev["player"] = e.playerIndex;
		const ::Player *evp = m_game->players().getNthPlayer(e.playerIndex);
		ev["player_name"] = evp ? toGodot(evp->getPlayerName()) : String();
		events.push_back(ev);
	}
	d["events"] = events;
	const Player *local = m_game->players().getLocalPlayer();
	d["local_defeated"] = local && v.hasBeenDefeated(local);
	d["local_victorious"] = local && v.hasAchievedVictory(local);
	return d;
}

// RENDER-1: W3DStreakDraw (RW 0x4CF884, stop S-391). Every render frame each streak entry of a live drawable records the drawable's
// shown (interpolated) position into its trail; the trails are drawn as camera-facing ribbons (W3DStreakStrip) in one ImmediateMesh.
// The material: the texture modulated by the vertex colour in gamma space (unshaded, converted to linear once), alpha blended, or
// added when the module is Additive (the colour then carries the opacity, RW 0x4CFA38).
void GameWorld::reset_streaks()
{
	m_streaks.clear();
	m_streakMaterials.clear();
	m_streakDiag.beginScene();
	m_streakTextures.reset();
}

Dictionary GameWorld::get_report() const
{
	Dictionary r = m_report.duplicate();
	Array streakErrors;
	for (const std::string &e : m_streakDiag.errors())
	{
		streakErrors.push_back(toGodot(e));
	}
	r["streak_errors"] = streakErrors;
	if (!streakErrors.is_empty())
	{
		Array errors = r.has("errors") ? Array(r["errors"]).duplicate() : Array();
		errors.append_array(streakErrors);
		r["errors"] = errors;
		r["ok"] = false;
	}
	return r;
}

Dictionary GameWorld::get_live_report() const
{
	Dictionary d;
	d["ok"] = false;
	if (!m_game)
	{
		return d;
	}
	const LiveGame::Report r = m_game->report(); // waits for the logic worker: the live state is read, nothing is changed
	Array errors, stops;
	for (const std::string &e : r.errors)
	{
		errors.push_back(toGodot(e));
	}
	for (const std::string &s : r.stops)
	{
		stops.push_back(toGodot(s));
	}
	Dictionary hits;
	for (const auto &kv : static_cast<const GameLogic &>(m_game->logic()).notedStopHits())
	{
		hits[toGodot(kv.first)] = (int64_t)kv.second;
	}
	Dictionary unported;
	for (const auto &kv : r.logic.unportedModules)
	{
		unported[toGodot(kv.first)] = (int64_t)kv.second.objects;
	}
	d["ok"] = true;
	d["frame"] = (int64_t)r.logic.frame;
	d["errors"] = errors;
	d["stops"] = stops;
	d["stop_hits"] = hits;
	d["unported_modules"] = unported;
	return d;
}

Ref<Shader> GameWorld::streakShader(bool additive)
{
	Ref<Shader> &shader = m_streakShader[additive ? 1 : 0];
	if (shader.is_null())
	{
		shader.instantiate();
		const String code = String("shader_type spatial;\nrender_mode unshaded, cull_disabled, depth_draw_never, shadows_disabled, ")
			+ (additive ? "blend_add" : "blend_mix")
			+ ";\nuniform sampler2D tex : hint_default_white, filter_linear_mipmap, repeat_disable;\n"
			  "void fragment() {\n\tvec4 t = texture(tex, UV) * COLOR;\n"
			  "\tALBEDO = clamp(t.rgb, 0.0, 1.0);\n" // RENDER-3 (S-831): the gamma-space transparent pass takes the gamma value
			+ String(additive ? "\tALPHA = 1.0;\n}\n" // PROJ-2: DAT 0xD9B2E4 is SRCBLEND ONE / DSTBLEND ONE: the texture's alpha does not weigh the sum
							  : "\tALPHA = t.a;\n}\n"); // DAT 0xD9B2F0: SRC_ALPHA / INV_SRC_ALPHA
		SetShaderCode(shader.ptr(), code, additive ? "W3D streak additive" : "W3D streak alpha");
	}
	return shader;
}

void GameWorld::refresh_streaks(bool record)
{
	if (!m_game)
	{
		return;
	}
	// record = false (the game is paused): the trails keep their points and only the ribbons are rebuilt, so they face the camera of THIS frame
	if (record)
	{
		for (auto &kv : m_streaks)
		{
			kv.second.seen = false;
		}
		DrawableManager &dm = m_game->drawables();
		const std::shared_ptr<const LogicSnapshot> presented = m_game->presentedSnapshot(); // lane VISUAL-2 r2
		// a big battle has thousands of drawables and a few streaks: the ones with a streak entry (or one not looked at yet) are found on the client job pool
		const size_t slots = dm.slotCount();
		m_streakVisit.assign(slots, 0);
		JobSystem::client().parallelFor(slots, slots < 1024 ? std::max<size_t>(slots, 1) : 256, [&](size_t, size_t begin, size_t end) {
			for (size_t id = std::max<size_t>(begin, 1); id < end; ++id)
			{
				const Drawable *d = dm.find((DrawableID)id);
				if (!d)
				{
					continue;
				}
				const std::vector<DrawEntry> &entries = d->entries();
				const DrawableView *view = id < m_views.size() && m_views[id].valid ? &m_views[id] : nullptr;
				for (size_t k = 0; k < entries.size() && k < 256 && !m_streakVisit[id]; ++k)
				{
					const EntryView *ev = view && k < view->entries.size() ? &view->entries[k] : nullptr;
					m_streakVisit[id] = !ev || !ev->streakKnown || ev->streakSource != entries[k].data || ev->streak ? 1 : 0;
				}
			}
		});
		for (size_t id = 1; id < slots; ++id)
		{
			const Drawable *d = m_streakVisit[id] ? dm.find((DrawableID)id) : nullptr;
			if (!d)
			{
				continue;
			}
			// lane VISUAL-2 r2: a W3DStreakDraw is a draw module: a drawable that is not drawn (in the shroud, invisible to the local player, hidden by its
			// container) neither records its trail nor shows it (its points stay for when it is drawn again)
			// lane PERF-CLIENT: the look is asked only of a drawable with a streak entry (one in thousands), once
			int hiddenState = -1;
			auto hiddenNow = [&]() {
				if (hiddenState < 0)
				{
					hiddenState = d->presentedLook(presented.get(), m_shroudDrawn).hidden ? 1 : 0;
				}
				return hiddenState == 1;
			};
			const std::vector<DrawEntry> &entries = d->entries();
			DrawableView *view = id < m_views.size() && m_views[id].valid ? &m_views[id] : nullptr;
			for (size_t k = 0; k < entries.size() && k < 256; ++k)
			{
				// lane PERF-3: the cast is made once per entry's module data (kept in the drawable's view; refresh_views keeps the views of every drawable)
				const W3DStreakDrawModuleData *data;
				if (view && k < view->entries.size())
				{
					EntryView &ev = view->entries[k];
					if (!ev.streakKnown || ev.streakSource != entries[k].data)
					{
						ev.streak = dynamic_cast<const W3DStreakDrawModuleData *>(entries[k].data);
						ev.streakSource = entries[k].data;
						ev.streakKnown = true;
					}
					data = ev.streak;
				}
				else
				{
					data = dynamic_cast<const W3DStreakDrawModuleData *>(entries[k].data);
				}
				if (!data || entries[k].moduleHidden)
				{
					continue;
				}
				const bool hidden = hiddenNow();
				StreakView &sv = m_streaks[((uint64_t)id << 8) | k];
				sv.data = data;
				sv.seen = true;
				sv.opacity = d->drawOpacity();
				sv.hidden = hidden;
				if (hidden)
				{
					continue;
				}
				const Coord3D &p = *d->getPosition();
				const float pos[3] = { p.x, p.y, p.z };
				sv.trail.update(*data, pos);
			}
		}
		for (auto it = m_streaks.begin(); it != m_streaks.end();)
		{
			it = it->second.seen ? std::next(it) : m_streaks.erase(it);
		}
	}
	if (!m_streakNode)
	{
		m_streakMesh.instantiate();
		m_streakNode = memnew(MeshInstance3D);
		m_streakNode->set_name("Streaks");
		m_streakNode->set_mesh(m_streakMesh);
		m_streakNode->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		add_child(m_streakNode);
	}
	m_streakMesh->clear_surfaces();
	if (m_streaks.empty())
	{
		return;
	}
	Viewport *vp = get_viewport();
	Camera3D *cam = vp ? vp->get_camera_3d() : nullptr;
	if (!cam)
	{
		return;
	}
	const Vector3 eg = cam->get_global_position();
	const float eye[3] = { eg.x, -eg.z, eg.y }; // Godot -> SAGE
	if (!m_streakTextures && m_fs.is_valid() && m_fs->archive_fs())
	{
		m_streakTextures.reset(new W3DMaterialFactory(*m_fs->archive_fs(), m_fs->w3dTextureCache()));
		m_streakTextures->Set_Asset_Packs(m_fs->assetPacks().empty() ? nullptr : &m_fs->assetPacks()); // lane SDK-0
	}
	// group the strips by material (lane PROJ-2: the texture of the map's weather, RW 0x4CFA9A: WeatherType NORMAL 0 / SNOWY 1)
	const int weather = m_streakWeather;
	std::map<std::string, std::vector<const StreakView *>> groups;
	for (const auto &kv : m_streaks)
	{
		if (kv.second.hidden)
		{
			continue; // lane VISUAL-2 r2
		}
		groups[std::string(kv.second.data->m_additive ? "A|" : "B|") + W3DStreakTexture(*kv.second.data, weather)].push_back(&kv.second);
	}
	for (const auto &g : groups)
	{
		const W3DStreakDrawModuleData &data0 = *g.second.front()->data;
		const std::string &texture0 = W3DStreakTexture(data0, weather);
		if (m_streakDiag.skipped(g.first))
		{
			continue; // the requested texture did not load (reported in streak_errors): not drawn with an unset sampler
		}
		Ref<ShaderMaterial> &mat = m_streakMaterials[g.first];
		if (mat.is_null())
		{
			++m_lastNewStreakMaterials;
			mat.instantiate();
			mat->set_shader(streakShader(data0.m_additive));
			std::vector<std::string> errs;
			Ref<Texture2D> tex = m_streakTextures && !texture0.empty() ? m_streakTextures->Get_Texture(texture0, errs) : Ref<Texture2D>();
			if (tex.is_valid())
			{
				mat->set_shader_parameter("tex", tex);
				for (const std::string &e : errs)
				{
					m_streakDiag.recordError("W3DStreakDraw: " + e); // a loaded texture's load messages are still reported (as before review r2)
				}
			}
			else if (!texture0.empty())
			{
				std::string why;
				for (const std::string &e : errs)
				{
					why += (why.empty() ? "" : "; ") + e;
				}
				m_streakDiag.recordFailure(g.first, "W3DStreakDraw: " + (why.empty() ? "texture " + texture0 + " did not load" : why));
				m_streakMaterials.erase(g.first);
				continue;
			}
		}
		bool begun = false;
		for (const StreakView *sv : g.second)
		{
			const std::vector<W3DStreakVertex> strip = W3DStreakStrip(sv->trail.points(), sv->data->m_width, sv->data->m_length, eye);
			if (strip.size() < 4)
			{
				continue;
			}
			if (!begun)
			{
				m_streakMesh->surface_begin(Mesh::PRIMITIVE_TRIANGLES, mat);
				begun = true;
			}
			// RW 0x4CFA25: Additive -> colour * the drawable's opacity with opacity 1, else the colour with the drawable's opacity (lane PROJ-2)
			const float op = sv->opacity;
			const Color col = sv->data->m_additive ? Color(SimMath::sseMul(sv->data->m_color.red, op), SimMath::sseMul(sv->data->m_color.green, op), SimMath::sseMul(sv->data->m_color.blue, op), 1.0f)
												   : Color(sv->data->m_color.red, sv->data->m_color.green, sv->data->m_color.blue, op);
			for (size_t i = 0; i + 3 < strip.size(); i += 2)
			{
				const W3DStreakVertex *q[6] = { &strip[i], &strip[i + 1], &strip[i + 2], &strip[i + 1], &strip[i + 3], &strip[i + 2] };
				for (const W3DStreakVertex *v : q)
				{
					m_streakMesh->surface_set_color(col);
					m_streakMesh->surface_set_uv(Vector2(v->u, v->v));
					m_streakMesh->surface_add_vertex(Vector3(v->pos[0], v->pos[2], -v->pos[1]));
				}
			}
		}
		if (begun)
		{
			m_streakMesh->surface_end();
		}
	}
}

Array GameWorld::get_projectiles() const
{
	Array out;
	if (!m_game)
	{
		return out;
	}
	for (const ::Object *o = m_game->logic().getFirstObject(); o; o = o->getNextObject())
	{
		if (!o->isKindOfName("PROJECTILE") || o->isDestroyed())
		{
			continue;
		}
		const BezierProjectileBehavior *b = nullptr;
		for (const std::unique_ptr<BehaviorModule> &m : o->modules())
		{
			if ((b = dynamic_cast<const BezierProjectileBehavior *>(m.get())) != nullptr)
			{
				break;
			}
		}
		if (!b)
		{
			continue;
		}
		Dictionary d;
		d["id"] = (int64_t)o->getID();
		d["template"] = toGodot(o->getTemplate()->getName());
		const Coord3D &p = *o->getPosition();
		d["x"] = p.x;
		d["y"] = p.y;
		d["z"] = p.z;
		// the position of the logic frame before: the path point before the one the projectile sits on (the launch point at the first)
		Coord3D prev = b->flightStart();
		const size_t step = b->currentStep();
		if (step >= 2 && step - 2 < b->flightPath().size())
		{
			prev = b->flightPath()[step - 2];
		}
		d["px"] = prev.x;
		d["py"] = prev.y;
		d["pz"] = prev.z;
		const float *basis = o->getBasis();
		d["dx"] = basis[0];
		d["dy"] = basis[3];
		d["dz"] = basis[6];
		d["step"] = (int64_t)step;
		d["segments"] = (int64_t)b->segments();
		d["in_flight"] = !b->flightPath().empty();
		d["owner"] = o->getControllingPlayer() ? toGodot(o->getControllingPlayer()->getPlayerName()) : String();
		out.push_back(d);
	}
	return out;
}

Dictionary GameWorld::get_object(int64_t id) const
{
	Dictionary d;
	d["ok"] = false;
	if (!m_game || id <= 0)
	{
		return d;
	}
	const ::Object *o = m_game->logic().findObjectByID((::ObjectID)id);
	if (!o)
	{
		return d;
	}
	d["ok"] = true;
	d["id"] = id;
	d["drawable_hidden"] = o->isDrawableHidden();
	d["template"] = toGodot(o->getTemplate()->getName());
	d["team"] = o->getTeam() ? toGodot(o->getTeam()->getName()) : String();
	d["owner"] = o->getControllingPlayer() ? toGodot(o->getControllingPlayer()->getPlayerName()) : String();
	const Coord3D &p = *o->getPosition();
	d["x"] = p.x;
	d["y"] = p.y;
	d["z"] = p.z;
	d["angle"] = o->getOrientation();
	d["construction_percent"] = o->getConstructionPercent(); // lane BUILD-1: -1 for a finished object, 0 .. 100 while it rises
	d["under_construction"] = o->isUnderConstruction();
	static const int insideCastle = ObjectTemplateInfoBuilder::objectStatusIndex("INSIDE_CASTLE");
	d["inside_castle"] = insideCastle >= 0 && o->testStatus((unsigned)insideCastle); // lane CASTLEAREA-1: the status the castle areas set (viewers' proof captions)
	if (const BodyModuleInterface *b = o->getBodyModule())
	{
		d["health"] = b->getHealth();
		d["max_health"] = b->getMaxHealth();
		d["damage_state"] = (int64_t)b->getDamageState();
	}
	d["contained_by"] = o->getContainedBy() ? (int64_t)o->getContainedBy()->getID() : (int64_t)0;
	Array members;
	if (const ContainModuleInterface *c = o->getContain())
	{
		if (const ContainModuleInterface::ContainedItemsList *l = c->getContainedItemsList())
		{
			for (const ::Object *m : *l)
			{
				members.push_back((int64_t)m->getID());
			}
		}
	}
	d["members"] = members;
	// lane IDLE-1: a horde in a melee (HordeContain + 0x2A0, its melee target; the QA harness counts its members' treadmill apart)
	if (const HordeContain *hc = dynamic_cast<const HordeContain *>(o->getContain()))
	{
		d["horde_melee"] = hc->meleeEngaged();
		// lane DEVPORT-7: the formation a horde stands in (its HordeContain's IsPorcupineFormation) and the template its formation button switches to
		d["horde_porcupine"] = hc->hordeData().m_isPorcupineFormation;
		const ThingTemplate *next = hc->alternateFormationTemplate();
		d["horde_next_formation"] = next ? toGodot(next->getName()) : String();
	}
	d["destroyed"] = o->isDestroyed();
	{
		// lane OWNERFIX-2: the attribute modifier lists the object's pool holds (a horde's are its HordeContain's: RW 0x68F1A8), in entry order
		Array lists;
		if (const AttributeModifierPool *pool = dynamic_cast<const AttributeModifierPool *>(o->findModule("AttributeModifierPoolUpdate")))
		{
			for (const std::string &n : pool->listNames())
			{
				lists.append(String(n.c_str()));
			}
		}
		d["modifiers"] = lists;
	}
	d["structure"] = o->isKindOfName("STRUCTURE");
	d["selectable"] = HudObjects::isSelectable(*o); // lane IDLE-1: the HUD's rule (a projectile, an AI marker, a ping, a NoSelect worker: a player cannot select it)
	// MOVE-1: what the movement code says about the object, and the model conditions the logic has set on it
	if (const AIUpdateInterface *ai = o->getAIUpdateInterface())
	{
		d["has_ai"] = true;
		d["moving"] = ai->isMoving();
		d["idle"] = ai->isIdle();
		d["ai_state"] = (int64_t)ai->currentStateId();
		d["speed"] = ai->curLocomotorSpeed();
		// lane BUILD-3 (U3): a builder's task as retail's idle-worker list sees it (the dozer primary machine's idle state, RW 0x88E582); "idle" stays the AI's
		if (const DozerAIUpdate *dozer = dynamic_cast<const DozerAIUpdate *>(ai))
		{
			d["dozer_task"] = (int64_t)dozer->getCurrentTask();
			d["dozer_task_pending"] = dozer->isAnyTaskPending();
			d["idle_worker"] = dozer->isIdleWorker();
		}
	}
	else
	{
		d["has_ai"] = false;
	}
	{
		Array conditions;
		const ::Object::ModelConditionBits &bits = o->getModelConditionBits();
		for (int i = 0; i < 19 * 32 && TheModelConditionNames[i]; ++i)
		{
			if ((bits[(size_t)i >> 5] >> (i & 31)) & 1u)
			{
				conditions.push_back(String(TheModelConditionNames[i]));
			}
		}
		d["conditions"] = conditions;
	}
	d["modules"] = (int64_t)o->modules().size();
	Array models;
	if (const Drawable *dr = m_game->drawables().findByObject(o->getID())) // SMOOTH-1: the render side's drawable of the object
	{
		d["drawable"] = (int64_t)dr->getID();
		for (const DrawEntry &te : dr->entries()) // lane COMBAT-4: a W3DTruckDraw's tire angles (Drawable::advanceTires)
		{
			if (!te.frontTireBones.empty() || !te.rearTireBones.empty())
			{
				d["tire_front"] = te.tireFront;
				d["tire_rear"] = te.tireRear;
				d["tire_bones"] = (int64_t)(te.frontTireBones.size() + te.rearTireBones.size());
			}
		}
		const Coord3D *dp = dr->getPosition();
		{
			int64_t live = 0, posed = 0;
			Array opacities; // lane STEALTH-1: the opacity each live instance shows
			if (dr->getID() < m_views.size())
			{
				for (const EntryView &ev : m_views[dr->getID()].entries)
				{
					live += ev.instance >= 0 ? 1 : 0;
					posed += ev.posed ? 1 : 0;
					if (ev.instance >= 0)
					{
						opacities.push_back(ev.opacity);
					}
				}
			}
			d["instance_opacities"] = opacities;
			d["instances"] = live;
			d["posed_entries"] = posed;
			// lane PROJ-2: the sub objects the instances hide (a script's / an upgrade's sub object visibility as drawn), and the models shown
			PackedStringArray hidden, shown;
			if (dr->getID() < m_views.size())
			{
				for (const EntryView &ev : m_views[dr->getID()].entries)
				{
					for (const std::string &h : ev.hidden)
					{
						hidden.push_back(toGodot(h));
					}
					if (!ev.model.empty())
					{
						shown.push_back(toGodot(ev.model));
					}
				}
			}
			d["hidden_subobjects"] = hidden;
			d["shown_models"] = shown;
		}
		d["drawable_position"] = Vector3(dp->x, dp->y, dp->z); // SAGE axes: where the drawable is drawn now
		for (const DrawEntry &e : dr->entries())
		{
			if (e.draw)
			{
				const std::string &m = e.draw->frame().modelName;
				if (!m.empty())
				{
					models.push_back(toGodot(m));
				}
			}
			else if (!e.staticModel.empty())
			{
				models.push_back(toGodot(e.staticModel));
			}
		}
	}
	d["models"] = models;
	return d;
}

bool GameWorld::destroy_object(int64_t id)
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr; // this world's stores and audio validator while it runs (several worlds may live)
	if (!m_game || id <= 0)
	{
		return false;
	}
	::Object *o = m_game->logic().findObjectByID((::ObjectID)id);
	if (!o || o->isDestroyed())
	{
		return false;
	}
	m_game->logic().destroyObject(o);
	return true;
}

int64_t GameWorld::find_object_by_template(const String &template_name) const
{
	if (!m_game)
	{
		return -1;
	}
	const std::string want = toNative(template_name);
	for (const ::Object *o = m_game->logic().getFirstObject(); o; o = o->getNextObject())
	{
		if (o->getTemplate()->getName() == want)
		{
			return (int64_t)o->getID();
		}
	}
	return -1;
}

// lane PLAY-1: the building placement ghost's look (GameClient/PlacementGhost.h, stop S-3302)
Dictionary GameWorld::get_placement_ghost(const String &template_name) const
{
	Dictionary out;
	out["model"] = String();
	Array hidden, shown, unread;
	out["hidden"] = hidden;
	out["shown"] = shown;
	out["unread"] = unread;
	if (!m_world)
	{
		return out;
	}
	const auto worldContext = m_world->enterContext();
	const ThingTemplate *tt = m_world->things().findTemplate(toNative(template_name));
	if (!tt)
	{
		return out;
	}
	const PlacementGhost::Look look = PlacementGhost::lookOf(*tt);
	out["model"] = toGodot(look.model);
	out["state"] = toGodot(look.state);
	for (const std::string &s : look.hidden)
	{
		hidden.push_back(toGodot(s));
	}
	for (const std::string &s : look.shown)
	{
		shown.push_back(toGodot(s));
	}
	for (const std::string &s : look.unread)
	{
		unread.push_back(toGodot(s));
	}
	// lane PLAY-3: a castle's ghost is its layout for the local player's faction (PlacementGhost::castleLookOf, RW 0x6A2AE5)
	const ::Player *local = m_game ? m_game->players().getLocalPlayer() : nullptr;
	if (!m_ghostCastles && m_fs.is_valid() && m_fs->archive_fs())
	{
		m_ghostCastles.reset(new CastleTemplateStore());
		m_ghostCastles->setLoader(CastleTemplateStore::fileSystemLoader(*m_fs->archive_fs()));
	}
	if (m_ghostCastles && local)
	{
		const PlacementGhost::CastleLook castle = PlacementGhost::castleLookOf(*tt, local->getSide(), *m_ghostCastles,
			[this](const std::string &name) { return m_world->things().findTemplate(name); });
		out["castle"] = castle.castle;
		out["base"] = toGodot(castle.base);
		out["castle_error"] = toGodot(castle.error);
		Array pieces;
		for (const PlacementGhost::Piece &p : castle.pieces)
		{
			Dictionary e;
			e["template"] = toGodot(p.templateName);
			e["model"] = toGodot(p.look.model);
			Array h;
			for (const std::string &n : p.look.hidden)
			{
				h.push_back(toGodot(n));
			}
			e["hidden"] = h;
			e["x"] = p.x;
			e["y"] = p.y;
			e["z"] = p.z;
			e["angle"] = p.angle;
			pieces.push_back(e);
		}
		out["pieces"] = pieces;
	}
	// lane BUILD-5: the faction bib's rectangle in the ghost's frame (PlacementGhost::bibOf; the textures by legality: bibTextureFor)
	{
		const PlacementGhost::Bib bib = PlacementGhost::bibOf(*tt);
		Dictionary b;
		b["valid"] = bib.valid;
		b["x0"] = bib.x0;
		b["y0"] = bib.y0;
		b["x1"] = bib.x1;
		b["y1"] = bib.y1;
		b["error"] = toGodot(bib.error);
		b["texture_illegal"] = String(PlacementGhost::bibTextureFor(1));
		b["texture_code9"] = String(PlacementGhost::bibTextureFor(9));
		out["bib"] = b;
	}
	return out;
}

String GameWorld::get_template_model(const String &template_name) const
{
	if (!m_world)
	{
		return String();
	}
	const auto worldContext = m_world->enterContext(); // this world's stores and audio validator
	const ThingTemplate *tt = m_world->things().findTemplate(toNative(template_name));
	if (!tt)
	{
		return String();
	}
	for (const ThingTemplate::Nugget &n : tt->getFinalOverride()->drawModules().nuggets())
	{
		const W3DModelDrawModuleData *data = dynamic_cast<const W3DModelDrawModuleData *>(n.data.get());
		if (!data || data->m_defaultState < 0 || (size_t)data->m_defaultState >= data->m_conditionStates.size())
		{
			continue;
		}
		for (const std::string &m : data->m_conditionStates[(size_t)data->m_defaultState].modelNames)
		{
			if (!m.empty() && AsciiStringUtil::compareNoCase(m, "None") != 0)
			{
				return toGodot(m);
			}
		}
	}
	return String();
}

String GameWorld::get_player_beacon_template(int64_t player_index) const
{
	// PlayerTemplate BeaconName (PlayerTemplate.cpp's field table; RotWK reads it at RW 0x6D1305 for the beacon it places): the template a player's
	// beacon is. The ping wheel draws that template's model, so a mod's own beacon shows. The template is fixed once the player is set up
	if (!m_game || player_index < 0 || player_index >= m_game->players().getPlayerCount())
	{
		return String();
	}
	const Player *p = m_game->players().getNthPlayer((int)player_index);
	const PlayerTemplate *pt = p ? p->getPlayerTemplate() : nullptr;
	return pt ? toGodot(pt->m_beaconName) : String();
}

int64_t GameWorld::create_object(const String &template_name, int64_t player, double x, double y, double angle)
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr; // this world's stores and audio validator while it runs (several worlds may live)
	if (!m_game)
	{
		m_commandErrors.push_back("create_object: no map is loaded");
		return -1;
	}
	Coord3D pos;
	pos.x = (float)x;
	pos.y = (float)y;
	pos.z = 0.0f;
	std::string error;
	::Object *o = m_game->createObject(toNative(template_name), (int)player, pos, (float)angle, &error);
	if (!o)
	{
		m_commandErrors.push_back(String("create_object: ") + String(error.c_str()));
		return -1;
	}
	return (int64_t)o->getID();
}

double GameWorld::get_ground_height(double x, double y) const
{
	return m_game ? (double)m_game->logic().getGroundHeight((float)x, (float)y) : 0.0;
}

double GameWorld::get_align_on_terrain_height(double x, double y, double z) const
{
	return m_game ? (double)m_game->logic().getAlignOnTerrainHeight((float)x, (float)y, (float)z) : 0.0;
}

void GameWorld::queue_unit(int64_t player, int64_t producer, const String &template_name, bool secondary)
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr; // this world's stores and audio validator while it runs (several worlds may live)
	if (!m_game)
	{
		m_commandErrors.push_back("queue_unit: no map is loaded");
		return;
	}
	const ThingTemplate *tt = m_world->things().findTemplate(toNative(template_name));
	if (!tt)
	{
		m_commandErrors.push_back(String("queue_unit: no template ") + template_name);
		return;
	}
	GameMessage sel(MSG_CREATE_SELECTED_GROUP, (int)player);
	sel.appendBooleanArgument(true);
	sel.appendObjectIDArgument((::ObjectID)producer);
	m_game->commands().append(sel);
	GameMessage m(MSG_QUEUE_UNIT_CREATE, (int)player);
	m.appendBooleanArgument(false);
	m.appendIntegerArgument((int)tt->getTemplateID());
	m.appendIntegerArgument(-1);
	m.appendBooleanArgument(false);
	m.appendBooleanArgument(secondary);
	m_game->commands().append(m);
}

void GameWorld::queue_upgrade(int64_t player, int64_t producer, const String &upgrade_name)
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	if (!m_game)
	{
		m_commandErrors.push_back("queue_upgrade: no map is loaded");
		return;
	}
	const UpgradeTemplate *u = m_world->upgrades().findUpgrade(toNative(upgrade_name));
	if (!u)
	{
		m_commandErrors.push_back(String("queue_upgrade: no upgrade ") + upgrade_name);
		return;
	}
	GameMessage sel(MSG_CREATE_SELECTED_GROUP, (int)player);
	sel.appendBooleanArgument(true);
	sel.appendObjectIDArgument((::ObjectID)producer);
	m_game->commands().append(sel);
	GameMessage m(MSG_QUEUE_UPGRADE, (int)player); // RW 0x77A6FD reads argument 1, the mask bit
	m.appendObjectIDArgument((::ObjectID)producer);
	m.appendIntegerArgument(u->getMaskBit());
	m_game->commands().append(m);
}

Dictionary GameWorld::get_upgrades(int64_t id) const
{
	Dictionary out;
	const ::Object *o = m_game ? m_game->logic().findObjectByID((::ObjectID)id) : nullptr;
	out["ok"] = o != nullptr && TheUpgradeCenter != nullptr;
	if (!o || !TheUpgradeCenter)
	{
		return out;
	}
	Array object, player;
	const Player *p = o->getControllingPlayer();
	for (unsigned bit = 0; bit < UpgradeMaskType::BITS; ++bit)
	{
		const UpgradeTemplate *u = TheUpgradeCenter->findUpgradeByMaskBit((int)bit);
		if (!u)
		{
			continue;
		}
		if (o->getUpgradeMask().test(bit))
		{
			object.append(String(u->getUpgradeName().c_str()));
		}
		if (p && p->hasUpgradeComplete(u))
		{
			player.append(String(u->getUpgradeName().c_str()));
		}
	}
	out["object"] = object;
	out["player"] = player;
	return out;
}

void GameWorld::cancel_unit(int64_t player, int64_t producer, const String &template_name, bool all)
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr; // this world's stores and audio validator while it runs (several worlds may live)
	if (!m_game)
	{
		m_commandErrors.push_back("cancel_unit: no map is loaded");
		return;
	}
	const ThingTemplate *tt = m_world->things().findTemplate(toNative(template_name));
	if (!tt)
	{
		m_commandErrors.push_back(String("cancel_unit: no template ") + template_name);
		return;
	}
	GameMessage sel(MSG_CREATE_SELECTED_GROUP, (int)player);
	sel.appendBooleanArgument(true);
	sel.appendObjectIDArgument((::ObjectID)producer);
	m_game->commands().append(sel);
	GameMessage m(MSG_CANCEL_UNIT_CREATE, (int)player);
	m.appendBooleanArgument(false);
	m.appendIntegerArgument((int)tt->getTemplateID());
	m.appendBooleanArgument(all);
	m_game->commands().append(m);
}

void GameWorld::set_rally_point(int64_t player, int64_t producer, double x, double y)
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr; // this world's stores and audio validator while it runs (several worlds may live)
	if (!m_game)
	{
		m_commandErrors.push_back("set_rally_point: no map is loaded");
		return;
	}
	Coord3D pos;
	pos.x = (float)x;
	pos.y = (float)y;
	pos.z = m_game->logic().getGroundHeight(pos.x, pos.y);
	GameMessage m(MSG_SET_RALLY_POINT, (int)player);
	m.appendObjectIDArgument((::ObjectID)producer);
	m.appendLocationArgument(pos);
	m.appendBooleanArgument(false);
	m.appendObjectIDArgument(INVALID_ID);
	m_game->commands().append(m);
}

Dictionary GameWorld::get_production(int64_t player, int64_t producer) const
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr; // this world's stores and audio validator while it runs (several worlds may live)
	Dictionary d;
	d["ok"] = false;
	if (!m_game)
	{
		return d;
	}
	::Player *p = m_game->players().getNthPlayer((int)player);
	::Object *o = m_game->logic().findObjectByID((::ObjectID)producer);
	if (!p || !o)
	{
		return d;
	}
	d["ok"] = true;
	d["money"] = (int64_t)p->getMoney()->countMoney();
	Array queue;
	if (ProductionUpdateInterface *pu = o->getProductionUpdate())
	{
		for (const ProductionEntry *e = pu->firstProduction(); e; e = pu->nextProduction(e))
		{
			Dictionary q;
			q["template"] = String(e->objectToProduce ? e->objectToProduce->getName().c_str() : (e->upgradeToResearch ? e->upgradeToResearch->getUpgradeName().c_str() : ""));
			q["percent"] = (double)e->percentComplete;
			q["quantity_total"] = e->quantityTotal;
			q["quantity_produced"] = e->quantityProduced;
			q["cost"] = e->cost;
			queue.push_back(q);
		}
	}
	d["queue"] = queue;
	d["errors"] = m_commandErrors;
	Array dispatchErrors;
	for (const std::string &e : m_game->dispatch().errors())
	{
		dispatchErrors.push_back(String(e.c_str()));
	}
	d["dispatch_errors"] = dispatchErrors;
	Dictionary unhandled;
	for (const auto &kv : m_game->dispatch().unhandled())
	{
		unhandled[String(GameMessageTypeName(kv.first))] = (int64_t)kv.second;
	}
	d["unhandled"] = unhandled;
	return d;
}

Dictionary GameWorld::order_move(const Array &ids, double x, double y, const Dictionary &options)
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr; // this world's stores and audio validator while it runs (several worlds may live)
	Dictionary r;
	r["ok"] = false;
	if (!m_game)
	{
		r["error"] = "no game loaded";
		return r;
	}
	std::vector<::ObjectID> objects;
	int player = -1;
	for (int64_t i = 0; i < ids.size(); ++i)
	{
		const ::Object *o = m_game->logic().findObjectByID((::ObjectID)(int64_t)ids[i]);
		if (!o || o->isDestroyed() || !o->getAIUpdateInterface())
		{
			continue;
		}
		objects.push_back(o->getID());
		if (player < 0 && o->getControllingPlayer())
		{
			player = o->getControllingPlayer()->getPlayerIndex();
		}
	}
	if (options.has("player"))
	{
		player = (int)(int64_t)options["player"];
	}
	if (objects.empty() || player < 0)
	{
		r["error"] = "no object with an AI and an owner among the ids";
		return r;
	}
	const String kind = options.has("type") ? String(options["type"]) : String("move");
	int type = MSG_DO_MOVETO;
	if (kind == "force")
	{
		type = MSG_DO_FORCEMOVETO;
	}
	else if (kind == "attack")
	{
		type = MSG_DO_ATTACKMOVETO;
	}
	else if (kind == "formation")
	{
		type = MSG_DO_MOVETO_FORMATION;
	}
	else if (kind == "waypoint")
	{
		type = MSG_ADD_WAYPOINT;
	}
	else if (kind != "move")
	{
		r["error"] = String("unknown order type '") + kind + "'";
		return r;
	}
	::GameMessage sel(MSG_CREATE_SELECTED_GROUP, player);
	sel.appendBooleanArgument(true);
	for (::ObjectID id : objects)
	{
		sel.appendObjectIDArgument(id);
	}
	m_game->commands().append(sel);
	::GameMessage mv(type, player);
	Coord3D target{ (float)x, (float)y, 0.0f };
	target.z = m_game->logic().getGroundHeight(target.x, target.y);
	mv.appendLocationArgument(target);
	if (type == MSG_DO_MOVETO_FORMATION)
	{
		mv.appendRealArgument(options.has("angle") ? (float)(double)options["angle"] : 0.0f);
		mv.appendIntegerArgument(0);
		mv.appendBooleanArgument(false);
	}
	m_game->commands().append(mv);
	r["ok"] = true;
	r["player"] = (int64_t)player;
	r["objects"] = (int64_t)objects.size();
	r["messages"] = (int64_t)2;
	return r;
}

Dictionary GameWorld::order_stop(const Array &ids)
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr; // this world's stores and audio validator while it runs (several worlds may live)
	Dictionary r;
	r["ok"] = false;
	if (!m_game)
	{
		r["error"] = "no game loaded";
		return r;
	}
	std::vector<::ObjectID> objects;
	int player = -1;
	for (int64_t i = 0; i < ids.size(); ++i)
	{
		const ::Object *o = m_game->logic().findObjectByID((::ObjectID)(int64_t)ids[i]);
		if (!o || o->isDestroyed() || !o->getAIUpdateInterface())
		{
			continue;
		}
		objects.push_back(o->getID());
		if (player < 0 && o->getControllingPlayer())
		{
			player = o->getControllingPlayer()->getPlayerIndex();
		}
	}
	if (objects.empty() || player < 0)
	{
		r["error"] = "no object with an AI and an owner among the ids";
		return r;
	}
	::GameMessage sel(MSG_CREATE_SELECTED_GROUP, player);
	sel.appendBooleanArgument(true);
	for (::ObjectID id : objects)
	{
		sel.appendObjectIDArgument(id);
	}
	m_game->commands().append(sel);
	m_game->commands().append(::GameMessage(MSG_DO_STOP, player));
	r["ok"] = true;
	r["player"] = (int64_t)player;
	r["objects"] = (int64_t)objects.size();
	return r;
}

// ---- lane BUILD-2 -------------------------------------------------------------------------------------------------------------------------------------
namespace
{
::Object *build2FirstCommandCentre(GameLogic &logic, const ::Player *player)
{
	for (::Object *o = logic.getFirstObject(); o; o = o->getNextObject())
	{
		if (o->getControllingPlayer() == player && o->isKindOfName("COMMANDCENTER") && !o->isDestroyed())
		{
			return o;
		}
	}
	return nullptr;
}
} // namespace

Dictionary GameWorld::build2_wall_hub(const String &player, const String &hub_template)
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	Dictionary r;
	r["ok"] = false;
	if (!m_game)
	{
		r["error"] = "no game loaded";
		return r;
	}
	GameLogic &logic = m_game->logic();
	::Player *p = m_game->players().findPlayerWithName(toNative(player));
	const ThingTemplate *tt = m_world->things().findTemplate(toNative(hub_template));
	::Object *centre = p ? build2FirstCommandCentre(logic, p) : nullptr;
	if (!p || !tt || !centre)
	{
		r["error"] = "no player, template or command centre";
		return r;
	}
	::Object *pad = nullptr;
	float best = -1.0f;
	for (::Object *o = logic.getFirstObject(); o; o = o->getNextObject())
	{
		if (o->getControllingPlayer() == p && o->isKindOfName("BASE_FOUNDATION"))
		{
			const float d2 = SimMath::sumSquares2(SimMath::subf32(o->getPosition()->x, centre->getPosition()->x), SimMath::subf32(o->getPosition()->y, centre->getPosition()->y));
			if (d2 > best)
			{
				best = d2;
				pad = o;
			}
		}
	}
	::Object *hub = pad ? Construction::constructOnPlot(*pad, *tt->getFinalOverride(), *pad->getPosition(), 0.0f, *p, true) : nullptr;
	if (!hub)
	{
		r["error"] = "no pad took the hub";
		return r;
	}
	r["ok"] = true;
	r["hub"] = (int64_t)hub->getID();
	r["x"] = hub->getPosition()->x;
	r["y"] = hub->getPosition()->y;
	r["cx"] = centre->getPosition()->x;
	r["cy"] = centre->getPosition()->y;
	return r;
}

Dictionary GameWorld::build2_construct_on_plot(const String &player, const String &template_name)
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	Dictionary r;
	r["ok"] = false;
	if (!m_game)
	{
		r["error"] = "no game loaded";
		return r;
	}
	GameLogic &logic = m_game->logic();
	::Player *p = m_game->players().findPlayerWithName(toNative(player));
	const ThingTemplate *tt = m_world->things().findTemplate(toNative(template_name));
	if (!p || !tt)
	{
		r["error"] = "no player or template";
		return r;
	}
	for (::Object *o = logic.getFirstObject(); o; o = o->getNextObject())
	{
		if (o->getControllingPlayer() != p || !o->isKindOfName("BASE_FOUNDATION"))
		{
			continue;
		}
		const CastleMemberBehavior *member = dynamic_cast<const CastleMemberBehavior *>(o->findModule("CastleMemberBehavior"));
		if (member && member->plotIsTaken())
		{
			continue;
		}
		if (::Object *b = Construction::constructOnPlot(*o, *tt->getFinalOverride(), *o->getPosition(), 0.0f, *p, false))
		{
			r["ok"] = true;
			r["id"] = (int64_t)b->getID();
			r["x"] = b->getPosition()->x;
			r["y"] = b->getPosition()->y;
			return r;
		}
	}
	r["error"] = "no free pad took the template";
	return r;
}

bool GameWorld::build2_wall_span(int64_t hub, const String &cap_template, double x0, double y0, double x1, double y1, int64_t options)
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	if (!m_game)
	{
		return false;
	}
	const ::Object *h = m_game->logic().findObjectByID((::ObjectID)hub);
	const ThingTemplate *cap = m_world->things().findTemplate(toNative(cap_template));
	if (!h || !cap || !h->getControllingPlayer())
	{
		return false;
	}
	::GameMessage m(MSG_WALL_HUB_CONSTRUCT_SPAN, h->getControllingPlayer()->getPlayerIndex());
	m.appendIntegerArgument((int)cap->getFinalOverride()->getTemplateID());
	Coord3D a{ (float)x0, (float)y0, 0.0f }, b{ (float)x1, (float)y1, 0.0f };
	m.appendLocationArgument(a);
	m.appendLocationArgument(b);
	m.appendIntegerArgument((int)options);
	m.appendObjectIDArgument(h->getID());
	m_game->commands().append(m);
	return true;
}

bool GameWorld::build2_damage(int64_t id, double amount)
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	::Object *o = m_game ? m_game->logic().findObjectByID((::ObjectID)id) : nullptr;
	if (!o)
	{
		return false;
	}
	DamageInfo info;
	info.m_input.m_damageType = DAMAGE_UNRESISTABLE;
	info.m_input.m_amount = (float)amount;
	o->attemptDamage(info);
	return true;
}

bool GameWorld::build2_repair(const Array &dozers, int64_t target)
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	if (!m_game || dozers.is_empty())
	{
		return false;
	}
	const ::Object *first = m_game->logic().findObjectByID((::ObjectID)(int64_t)dozers[0]);
	if (!first || !first->getControllingPlayer())
	{
		return false;
	}
	const int player = first->getControllingPlayer()->getPlayerIndex();
	::GameMessage sel(MSG_CREATE_SELECTED_GROUP, player);
	sel.appendBooleanArgument(true);
	for (int64_t i = 0; i < dozers.size(); ++i)
	{
		sel.appendObjectIDArgument((::ObjectID)(int64_t)dozers[i]);
	}
	m_game->commands().append(sel);
	::GameMessage rep(MSG_DO_REPAIR, player);
	rep.appendObjectIDArgument((::ObjectID)target);
	m_game->commands().append(rep);
	return true;
}

Dictionary GameWorld::get_stats() const
{
	Dictionary s;
	if (!m_game)
	{
		return s;
	}
	s["frame"] = (int64_t)m_game->frame();
	s["alpha"] = m_game->alpha();
	s["state_hash"] = get_state_hash();
	s["objects"] = (int64_t)m_game->logic().getObjectCount();
	s["drawables"] = (int64_t)m_game->drawables().liveCount();
	s["dropped_frames"] = (int64_t)m_game->droppedFrames();
	s["animated_drawables"] = (int64_t)m_animatedDrawables;
	s["last_advance_ms"] = m_lastAdvanceMs;
	s["last_logic_ms"] = m_lastLogicMs;
	s["last_sync_ms"] = m_lastSyncMs;
	{
		// MOVE-1: the command path and the pathfinder
		const AICommands::Stats &c = m_game->aiCommands().stats();
		Dictionary cmd;
		cmd["moves"] = (int64_t)(c.moves + c.forceMoves + c.attackMovesAsMoves);
		cmd["waypoints"] = (int64_t)c.waypoints;
		cmd["stops"] = (int64_t)c.stops;
		cmd["formation_moves"] = (int64_t)c.formationMoves;
		cmd["rejected"] = (int64_t)c.rejected;
		s["commands"] = cmd;
		s["ai_units"] = (int64_t)m_game->ai().liveAIs();
		s["pathfind_peak_tick_cells"] = (int64_t)m_game->ai().peakTickCells();
	}
	if (W3DInstancer *d = instancerOf(m_dynamicId))
	{
		s["dynamic"] = d->get_stats();
	}
	if (W3DInstancer *st = instancerOf(m_staticId))
	{
		s["static"] = st->get_stats();
	}
	return s;
}

Dictionary GameWorld::get_frame_timings() const
{
	Dictionary t;
	t["logic_ms"] = m_lastLogicMs;
	t["sync_ms"] = m_lastSyncMs;
	t["streak_ms"] = m_lastStreakMs;
	t["advance_ms"] = m_lastAdvanceMs;
	t["shroud_ms"] = m_lastShroudMs; // lane PERF-1: the parts of sync_ms and the first-use work of the frame
	t["views_ms"] = m_lastViewsMs;
	t["views_local"] = (int64_t)m_lastViewsLocal;   // lane PERF-CLIENT: the drawables the last refresh_views refreshed on the client job pool
	t["views_serial"] = (int64_t)m_lastViewsSerial; // and on the main thread
	t["client_threads"] = (int64_t)JobSystem::client().threadCount(); // the client job pool's threads now (lane PERF-CLIENT may have shrunk it), the
	                                                                  // caller included (1: everything inline)
	t["fx_ms"] = m_lastFxMs;
	t["new_models"] = (int64_t)m_lastNewModels;
	t["new_model_ms"] = m_lastNewModelMs;
	t["new_streak_materials"] = (int64_t)m_lastNewStreakMaterials;
	t["main_cpu_ms"] = m_lastMainCpuMs; // the main thread's CPU time of the last whole render frame (not inflated by other processes' load)
	t["logic_frames"] = m_lastLogicFrames;
	t["alpha"] = m_game ? m_game->alpha() : 0.0;
	if (m_game)
	{
		t["presented_alpha"] = m_game->presentedAlpha();       // SMOOTH-1: after the presentation delay and the late-frame hold
		t["worker_frame_ms"] = m_game->lastWorkerFrameMs();     // the logic worker's last frame
		// lane PERF-CLIENT: the logic worker is behind its clock (the pool is shrunk for it unless its shrunk size is the full one, or another world's
		// sizer restored it)
		t["client_pool_behind"] = m_game->workerBehind();
		t["held_presentations"] = (int64_t)m_game->heldPresentations();
		t["logic_waits"] = (int64_t)m_game->blockingWaits();     // lane PATHPERF-1: render-side waits that blocked on the worker (cumulative)
		const std::shared_ptr<const LogicSnapshot> shown = m_game->presentedSnapshot();
		t["presented_objects"] = shown ? (int64_t)shown->objects.size() : (int64_t)0; // lane PATHPERF-1: the presented frame's object count, no wait
		t["logic_wait_ms"] = m_game->blockingWaitMs();
		t["extra_delay_ms"] = m_game->presentationExtraDelayMs(); // lane SMOOTH-2: the adaptive part of the presentation delay
		t["logic_thread"] = m_game->logicThread();
		t["contended_locks"] = (int64_t)m_game->contendedPublicationLocks(); // lane RENDERWAIT-1: main-thread locks that found the worker publishing
	}
	if (W3DInstancer *d = instancerOf(m_dynamicId))
	{
		t["dyn_pose_ms"] = d->pose_ms();
		t["dyn_upload_ms"] = d->upload_ms();
		t["dyn_mapper_ms"] = d->mapper_ms();
	}
	if (W3DInstancer *st = instancerOf(m_staticId))
	{
		t["static_mapper_ms"] = st->mapper_ms();
	}
	return t;
}

Array GameWorld::get_logic_wait_sites() const
{
	Array a;
	if (!m_game)
	{
		return a;
	}
	for (const LiveGame::WaitSite &w : m_game->logicWaitSites())
	{
		Dictionary d;
		d["site"] = toGodot(w.site);
		d["count"] = (int64_t)w.count;
		d["total_ms"] = w.totalMs;
		d["worst_ms"] = w.worstMs;
		a.push_back(d);
	}
	return a;
}

void GameWorld::reset_logic_wait_sites()
{
	if (m_game)
	{
		m_game->resetLogicWaitSites();
	}
}

void GameWorld::set_render_interpolation(bool enabled)
{
	m_renderInterpolation = enabled;
	if (m_game)
	{
		m_game->setRenderInterpolation(enabled);
	}
}

bool GameWorld::get_render_interpolation() const
{
	return m_renderInterpolation;
}

// lane PERF-CLIENT: while the logic worker is behind its clock (its frames over the logic frame's budget, counted by the worker itself), the client job pool keeps a
// quarter of the hardware threads (at least 2) so the worker's single-threaded passes are not competing with the client's slices for the
// cores; it grows back once the worker is well under its clock again, and while the game is paused (ClientPoolPolicy.h has the rule and
// the numbers). The full size is the hardware's:
// the rule is off whenever OPENBFME_CLIENT_THREADS names another. The pool is resized between dispatches, on this thread, which owns every
// client dispatch. Nothing of the simulation changes: the pool's size only decides which thread runs a slice
void GameWorld::adaptClientPool(bool threaded)
{
	if (!m_clientPoolAdapt)
	{
		return;
	}
	if (!m_clientPool)
	{
		const int full = JobSystem::defaultThreadCount();
		m_clientPool = std::make_unique<ClientPoolSizer>(JobSystem::client(), full, ClientPoolPolicy::behindThreadsFor(full));
	}
	if (!threaded)
	{
		m_clientPool->restore(); // the frames run inside advance: no worker to make room for
		return;
	}
	m_clientPool->apply(m_game->workerBehind());
}

// the game is gone (or about to be): the pool has its full size for the menu and the next load, whose parallel loaders run on it
void GameWorld::restoreClientPool()
{
	m_clientPool.reset();
}

void GameWorld::set_perf3_client(bool enabled)
{
	m_perf3Client = enabled;
	if (W3DInstancer *d = instancerOf(m_dynamicId))
	{
		d->set_pose_culling(enabled);
	}
}

void GameWorld::set_draw_culling(bool enabled)
{
	m_drawCulling = enabled;
	for (uint64_t id : { m_dynamicId, m_staticId })
	{
		if (W3DInstancer *d = instancerOf(id))
		{
			d->set_draw_culling(enabled);
		}
	}
}

void GameWorld::set_logic_thread(bool enabled)
{
	m_logicThreadDefault = enabled;
	if (m_game)
	{
		m_game->setLogicThread(enabled);
	}
}

bool GameWorld::get_logic_thread() const
{
	return m_game ? m_game->logicThread() : m_logicThreadDefault;
}

Array GameWorld::get_frame_hashes() const
{
	Array out;
	if (!m_game)
	{
		return out;
	}
	for (const auto &fh : m_game->frameHashes())
	{
		Array pair;
		pair.push_back((int64_t)fh.first);
		pair.push_back((int64_t)fh.second);
		out.push_back(pair);
	}
	return out;
}

Dictionary GameWorld::get_tree_sway() const
{
	Dictionary d;
	Array counts;
	for (int64_t c : m_swayTypeCounts)
	{
		counts.push_back(c);
	}
	d["trees_by_type"] = counts;
	d["active"] = m_vegSway != nullptr;
	Array offsets;
	if (m_vegSway)
	{
		d["version"] = (int64_t)m_vegSway->version();
		W3DVegetationSway::Vec3 sway[W3DVegetationSway::MAX_SWAY_TYPES + 1];
		m_vegSway->swayOffsets(sway, true);
		for (int i = 1; i <= W3DVegetationSway::MAX_SWAY_TYPES; ++i)
		{
			offsets.push_back(Vector3(sway[i].x, sway[i].y, sway[i].z));
		}
	}
	d["offsets"] = offsets;
	return d;
}

Dictionary GameWorld::get_particles_near(double x, double y, double radius) const
{
	Dictionary d;
	long long systems = 0, particles = 0;
	if (m_fxPlayer && m_fxPlayer->playback())
	{
		m_fxPlayer->playback()->particlesNear((float)x, (float)y, (float)radius, systems, particles);
	}
	d["systems"] = (int64_t)systems;
	d["particles"] = (int64_t)particles;
	return d;
}

Dictionary GameWorld::get_render_pose(int64_t id) const
{
	// SMOOTH-1: the drawable (render side) and its object's record in the presented snapshot: no wait for the logic worker
	Dictionary d;
	d["ok"] = false;
	if (!m_game || id <= 0)
	{
		return d;
	}
	const Drawable *dr = m_game->drawables().findByObject((::ObjectID)id);
	const std::shared_ptr<const LogicSnapshot> snap = m_game->presentedSnapshot();
	const ObjectSnapshot *rec = snap ? snap->find((::ObjectID)id) : nullptr;
	if (!dr || !rec)
	{
		return d;
	}
	d["ok"] = true;
	d["x"] = dr->getPosition()->x;
	d["y"] = dr->getPosition()->y;
	d["z"] = dr->getPosition()->z;
	d["angle"] = dr->getOrientation();
	d["logic_x"] = rec->position.x;
	d["logic_y"] = rec->position.y;
	d["logic_z"] = rec->position.z;
	d["logic_angle"] = rec->angle;
	d["frame"] = (int64_t)snap->frame;
	d["presented_shrouded"] = rec->shroudedForLocal;
	const size_t view = (size_t)dr->getID();
	d["view_valid"] = view < m_views.size() && m_views[view].valid;
	d["view_hidden"] = view < m_views.size() && m_views[view].fogHidden && !m_views[view].siteVisible;
	auto preview = m_placedSites.find(view);
	if (preview != m_placedSites.end()) d["placement_preview"] = preview->second->state();
	d["fully_obscured"] = dr->shroudLook().fullyObscured; // lane VISUAL-2: RW Drawable + 0x440 (the attached particle systems do not emit)
	// lane VISUAL-2 r2: the model instances handed the fogged light (RW 0x46F48E) and the drawn ones (instance >= 0)
	int64_t fogLit = 0, drawn = 0;
	if (view < m_views.size() && m_views[view].valid)
	{
		for (const EntryView &ev : m_views[view].entries)
		{
			if (ev.instance >= 0)
			{
				++drawn;
				fogLit += ev.fogLook && ev.fogLookInstance == ev.instance ? 1 : 0;
			}
		}
	}
	d["instances"] = drawn;
	d["fog_lit_instances"] = fogLit;
	return d;
}

// lane ECON-1: what the economy overlay shows, read from the logic only
Dictionary GameWorld::get_economy() const
{
	Dictionary e;
	if (!m_game)
	{
		return e;
	}
	GameLogic &logic = m_game->logic();
	Economy &economy = logic.economy();
	e["frame"] = (int64_t)logic.getFrame();
	Array players;
	for (int i = 1; i < m_game->players().getPlayerCount(); ++i) // 0 is the neutral player
	{
		Player *p = m_game->players().getNthPlayer(i);
		Dictionary d;
		d["index"] = i;
		d["name"] = toGodot(p->getPlayerName());
		d["faction"] = toGodot(p->getPlayerTemplate() ? p->getPlayerTemplate()->getName() : std::string());
		d["playable"] = p->getPlayerTemplate() && p->getPlayerTemplate()->m_playableSide && !p->getPlayerTemplate()->m_isObserver;
		d["money"] = (int64_t)p->getMoney()->countMoney();
		d["earned"] = (int64_t)p->getScoreKeeper().moneyEarned();
		d["spent"] = (int64_t)p->getScoreKeeper().moneySpent();
		// lane HUD-7: the buildings' income paid to this player (Economy::noteIncome's log, its last 8192 payments): proofs separate it from a sale's refund
		int64_t logged = 0;
		for (const Economy::IncomeEvent &ev : economy.incomeLog())
		{
			logged += ev.playerIndex == p->getPlayerIndex() ? ev.amount : 0;
		}
		d["income_logged"] = logged;
		d["cp_used"] = p->commandPoints().getUsage();
		d["cp_limit"] = p->commandPointLimit();
		d["cp_available"] = p->commandPointsAvailable();
		d["cp_cap"] = p->commandPoints().getCap();     // lane OWNERFIX-2: + 0x10, the ceiling the lobby's Command Points factor scales (RW 0x6A7DE2)
		d["cp_base"] = p->commandPoints().getBase();   // + 4
		d["cp_bonus"] = p->commandPoints().getBonus(); // + 0xC
		d["handicap"] = p->getHandicap();              // lane OWNERFIX-2: Player + 0x29C
		players.push_back(d);
	}
	e["players"] = players;
	e["income_events"] = (int64_t)economy.incomeLog().size();
	const TerrainResourceManager &grid = economy.resources();
	Dictionary g;
	g["width"] = grid.width();
	g["height"] = grid.height();
	g["blocked"] = (int64_t)grid.blockedCells();
	g["claimants"] = (int64_t)grid.claimants().size();
	e["resource_grid"] = g;
	return e;
}

// ---- lane MP-1: LAN games ------------------------------------------------------------------------------------------------------------------------------------
Dictionary GameWorld::net_host(int64_t port, const Dictionary &message, int64_t run_ahead, int64_t crc_interval)
{
	Dictionary r;
	r["ok"] = false;
	// a slot may name its faction ("faction": "FactionMen") instead of the PlayerTemplate index
	Dictionary msg = message.duplicate(true);
	Array slots = msg.get("slots", Array());
	for (int64_t i = 0; i < slots.size(); ++i)
	{
		Dictionary sd = slots[i];
		if (sd.has("faction") && String(sd["faction"]).is_empty())
		{
			sd.erase("faction"); // a closed / open slot
		}
		else if (sd.has("faction") && m_world)
		{
			const String factionName = sd["faction"];
			const std::string want{ factionName.utf8().get_data() };
			int index = -1;
			for (int t = 0; t < m_world->setupPlayerTemplates().getPlayerTemplateCount(); ++t)
			{
				index = m_world->setupPlayerTemplates().getNthPlayerTemplate(t)->getName() == want ? t : index;
			}
			if (index < 0)
			{
				r["error"] = "unknown faction " + String(sd["faction"]);
				return r;
			}
			sd["player_template"] = index;
			sd.erase("faction");
		}
	}
	NewGameMessage m;
	std::string error;
	if (!newGameFromDictionary(msg, m, &error))
	{
		r["error"] = toGodot(error);
		return r;
	}
	int hostSlot = -1;
	for (int i = 0; i < MAX_SLOTS && hostSlot < 0; ++i)
	{
		hostSlot = m.game.slots[i].isHuman() ? i : -1;
	}
	if (hostSlot < 0)
	{
		r["error"] = "the hosted game has no human slot";
		return r;
	}
	m_netSession.reset();
	m_netClient.reset();
	m_netHost.reset();
	m_netSocket = std::make_unique<UDP>();
	if (!m_netSocket->bind(0, (std::uint16_t)port, &error))
	{
		r["error"] = toGodot(error);
		return r;
	}
	m_netHost = std::make_unique<LANLobbyHost>(*m_netSocket, m, hostSlot, (int)run_ahead, (int)crc_interval, net_profile());
	m_netStarted = false;
	r["ok"] = true;
	r["slot"] = hostSlot;
	return r;
}

Dictionary GameWorld::net_join(const String &address, const String &name)
{
	Dictionary r;
	r["ok"] = false;
	NetAddress host;
	if (!NetAddress::parse(std::string(address.utf8().get_data()), host))
	{
		r["error"] = "bad address (a.b.c.d:port): " + address;
		return r;
	}
	m_netSession.reset();
	m_netClient.reset();
	m_netHost.reset();
	m_netSocket = std::make_unique<UDP>();
	std::string error;
	if (!m_netSocket->bind(0, 0, &error))
	{
		r["error"] = toGodot(error);
		return r;
	}
	const std::string utf8(name.utf8().get_data());
	m_netClient = std::make_unique<LANLobbyClient>(*m_netSocket, host, std::u16string(utf8.begin(), utf8.end()), net_profile());
	m_netStarted = false;
	r["ok"] = true;
	return r;
}

Dictionary GameWorld::net_online(const String &start_json)
{
	// lane ONLINE-2: the START the lobby service built (GameNetwork/OnlineStart.h): the game is "started" at once; net_poll reports it like a LAN START and
	// net_begin plays it with every peer behind the relay
	Dictionary r;
	r["ok"] = false;
	if (!m_world || !m_settings)
	{
		r["error"] = "net_online needs the loaded game data";
		return r;
	}
	OnlineStart::Limits limits;
	limits.playerTemplateCount = m_world->setupPlayerTemplates().getPlayerTemplateCount();
	limits.colorCount = (int)m_settings->multiplayerColors.size();
	LobbyStart start;
	std::string error;
	const std::string json(start_json.utf8().get_data());
	if (!OnlineStart::parse(json, net_profile(), limits, start, &error))
	{
		// lane ONLINE-3: or a spectator START (the lobby's /v1/games/<id>/spectate)
		std::string spectateError;
		start = LobbyStart();
		if (!OnlineStart::parse(json, net_profile(), limits, start, &spectateError, OnlineStart::Kind::Spectate))
		{
			r["error"] = toGodot(error + " (as a spectator START: " + spectateError + ")");
			return r;
		}
	}
	if (start.spectatorIndex >= 0 && start.game.game.warOfTheRing())
	{
		r["error"] = "online War of the Ring spectators need a strategic relay log [S-4075]";
		return r;
	}
	m_netSession.reset();
	m_netClient.reset();
	m_netHost.reset();
	m_netSocket = std::make_unique<UDP>();
	if (!m_netSocket->bind(0, 0, &error))
	{
		r["error"] = toGodot(error);
		return r;
	}
	m_netStart = start;
	m_onlineWarRootId = start.game.game.warOfTheRing() && start.online ? start.onlineGameId : 0;
	m_onlineWarPhase = 0;
	m_onlineNextReady = false;
	m_netStarted = true;
	r["ok"] = true;
	r["slot"] = start.localSlot;
	r["relay"] = toGodot(start.relay.text());
	if (start.spectatorIndex >= 0)
	{
		r["spectator"] = start.spectatorIndex;
		r["delay"] = start.spectatorDelay;
	}
	return r;
}

Dictionary GameWorld::online_war_phase(const String &start_json, int64_t phase)
{
	Dictionary r;
	r["ok"] = false;
	if (!m_netStarted || !m_netStart.online || !m_netStart.game.game.warOfTheRing() ||
		(phase & 1) == m_warBattle || phase != m_onlineWarPhase + 1 || m_onlineNextReady)
	{
		r["error"] = "the next online war phase is out of order or the current relay session is not live";
		return r;
	}
	const LobbyStart &war = m_warBattle ? m_warStart : m_netStart;
	LobbyStart next;
	std::string error;
	const CharString json = start_json.utf8();
	if (!OnlineStart::parsePhase(std::string(json.get_data(), (size_t)json.length()), war, m_onlineWarRootId, (int)phase, next, &error))
	{
		r["error"] = toGodot(error);
		return r;
	}
	m_onlineNextPhase = std::move(next);
	m_onlineNextReady = true;
	r["ok"] = true;
	return r;
}

Dictionary GameWorld::online_war_map_begin()
{
	Dictionary r;
	r["ok"] = false;
	if (!m_warBattle || !m_netStart.online || !m_onlineNextReady || m_onlineWarPhase % 2 != 1)
	{
		r["error"] = "online war: a valid map-phase ticket is required before leaving the battle";
		return r;
	}
	m_netSession.reset();
	m_netStart = std::move(m_onlineNextPhase);
	m_netStarted = true;
	m_warBattle = false;
	++m_onlineWarPhase;
	m_onlineNextReady = false;
	r["ok"] = true;
	return r;
}

bool GameWorld::onlineLimits(int &factions, int &colors) const
{
	if (!m_world || !m_settings)
	{
		return false;
	}
	factions = m_world->playerTemplates().getPlayerTemplateCount();
	colors = (int)m_settings->multiplayerColors.size();
	return true;
}

int GameWorld::warRegionCount(const std::string &scenario) const
{
	if (!m_world)
	{
		return -1;
	}
	const LivingWorld::LivingWorldStores &stores = m_world->livingWorld();
	const LivingWorld::Campaign *c = stores.findCampaign(scenario);
	const LivingWorld::RegionCampaign *rc = c && c->scenario ? stores.findRegionCampaign(c->scenario->regionCampaign) : nullptr;
	return rc ? (int)rc->regions.size() : -1;
}

bool GameWorld::startPositionValid(const SkirmishGameInfo &info, int position) const
{
	return m_world && NewGame::startPositionOffered(info, m_mapCache, m_world->livingWorld(), position);
}

String GameWorld::net_profile_digest() const
{
	return toGodot(net_profile().digest); // lane ONLINE-2: what the lobby compares between players
}

Dictionary GameWorld::net_poll()
{
	Dictionary r;
	r["state"] = "lobby";
	if (!m_netStarted)
	{
		if (m_netHost && m_netHost->poll())
		{
			m_netStart = m_netHost->start();
			m_netStarted = true;
		}
		else if (m_netClient && m_netClient->poll())
		{
			m_netStart = m_netClient->start();
			m_netStarted = true;
			for (int i = 0; i < 2; ++i) // a lost START_ACK: two more (late STARTs are answered by NetGameSession::service)
			{
				const std::vector<std::uint8_t> ack = LANLobby::encodeStartAck(m_netStart.localSlot);
				m_netSocket->sendTo(m_netClient->host(), ack.data(), ack.size());
			}
		}
		else if (m_netClient && !m_netClient->error().empty())
		{
			r["state"] = "error";
			r["error"] = toGodot(m_netClient->error());
			return r;
		}
		else if (!m_netHost && !m_netClient)
		{
			r["state"] = "error";
			r["error"] = "net_host / net_join has not run";
			return r;
		}
	}
	if (m_netStarted)
	{
		r["state"] = "started";
		r["message"] = newGameToDictionary(m_netStart.game);
		r["local_slot"] = m_netStart.localSlot;
		r["run_ahead"] = m_netStart.runAhead;
		r["crc_interval"] = m_netStart.crcInterval;
	}
	return r;
}

Dictionary GameWorld::lan_strategic_begin(Object *living_world, const Array &slot_of_player, const Dictionary &options)
{
	Dictionary r;
	r["ok"] = false;
	LivingWorldGame *lw = Object::cast_to<LivingWorldGame>(living_world);
	if (!m_netStarted || !m_netSocket || !lw)
	{
		r["error"] = "lan_strategic_begin needs a started LAN game (lan_begin) and a LivingWorldGame";
		return r;
	}
	if (!m_netStart.game.game.warOfTheRing())
	{
		r["error"] = "the started game is not a War of the Ring";
		return r;
	}
	if (m_netStart.online && m_netStart.rejoinGeneration > 0)
	{
		// WOTR2 S-4075: RotWK has no reconnect (LobbyStart::holdsForRejoin); the lobby refuses a war's rejoin ticket, this is the client's own guard
		r["error"] = "a War of the Ring cannot be rejoined: RotWK has no reconnect and the war's state cannot be caught up [S-4075]";
		return r;
	}
	NetworkConfig config;
	config.localSlot = m_netStart.localSlot;
	config.runAhead = m_netStart.runAhead;
	config.crcInterval = m_netStart.crcInterval;
	config.holdForRejoin = m_netStart.holdsForRejoin(); // WOTR2 S-4075: false: a war's drop is retail's immediate hand-over, online as on a LAN
	std::string error;
	if (!m_fs.is_valid() || !NetworkSettings::load(*m_fs->archive_fs(), config.settings, &error))
	{
		r["error"] = toGodot("network settings: " + error);
		return r;
	}
	if (options.has("disconnect_ms"))
	{
		config.settings.disconnectTime = (std::uint32_t)(int64_t)options["disconnect_ms"];
	}
	if (options.has("player_timeout_ms"))
	{
		config.settings.playerTimeoutTime = (std::uint32_t)(int64_t)options["player_timeout_ms"];
	}
	for (int s = 0; s < MAX_SLOTS; ++s)
	{
		config.slotNames[(size_t)s] = m_netStart.game.game.slots[s].name;
	}
	for (int64_t p = 0; p < slot_of_player.size(); ++p)
	{
		const int slot = (int)(int64_t)slot_of_player[p];
		if (slot >= 0 && slot < MAX_SLOTS && m_netStart.networkSlot[(size_t)slot])
		{
			config.slotPlayerIndex[(size_t)slot] = (int)p; // the Living World player of the slot (RW 0x932EB8 writes it into slot + 0x4C)
		}
	}
	for (int s = 0; s < MAX_SLOTS; ++s)
	{
		if (m_netStart.networkSlot[(size_t)s] && config.slotPlayerIndex[(size_t)s] < 0)
		{
			r["error"] = toGodot("network slot " + std::to_string(s) + " has no player in the war");
			return r;
		}
	}
	Transport::Options transportOptions;
	if (m_netStart.online)
	{
		transportOptions.relay.enabled = true;
		transportOptions.relay.address = m_netStart.relay;
		transportOptions.relay.ticket = m_netStart.ticket;
		transportOptions.relay.macKey = m_netStart.macKey;
	}
	auto transport = std::make_unique<Transport>(*m_netSocket, m_netStart.localSlot, transportOptions);
	for (int s = 0; s < MAX_SLOTS; ++s)
	{
		if (m_netStart.networkSlot[(size_t)s] && s != m_netStart.localSlot)
		{
			transport->setPeer(s, m_netStart.addresses[(size_t)s]);
		}
	}
	const GameRules &rules = m_netStart.game.game.rules;
	const int timer = MpGameRules::isNone(rules) ? 0 : rules[RULE_STRATEGIC_PHASE_TIMER]; // TheGameInfo + 0x78
	const int battleChoice = MpGameRules::isNone(rules) ? 0 : rules[RULE_BATTLE_CHOICE]; // TheGameInfo + 0x80
	// [S-1342] the battle maps' start positions (wotr.gd's map key: maps/<name>/<name>.map, lower case); a map this install does not have is -2: the logic
	// reports it by name and auto-resolves its battle on every peer rather than never starting it
	lw->setMapStartCount([this](const std::string &mapName) {
		std::string lower = mapName;
		for (char &c : lower)
		{
			c = (char)std::tolower((unsigned char)c);
		}
		const std::string key = "maps/" + lower + "/" + lower + ".map";
		for (const MapCacheEntry &m : m_mapCache)
		{
			if (m.name == key)
			{
				return (int)m.numPlayers;
			}
		}
		return -2;
	});
	if (!lw->attachNetwork(std::move(transport), config, timer, battleChoice, &error))
	{
		r["error"] = toGodot(error);
		return r;
	}
	r["ok"] = true;
	r["local_player"] = config.slotPlayerIndex[(size_t)m_netStart.localSlot];
	r["timer"] = timer;
	return r;
}

void GameWorld::lan_strategic_end()
{
	m_netSession.reset();
	m_netClient.reset();
	m_netHost.reset();
	m_netSocket.reset();
	m_netStart = LobbyStart();
	m_onlineNextPhase = LobbyStart();
	m_onlineWarRootId = 0;
	m_onlineWarPhase = 0;
	m_onlineNextReady = false;
	m_netStarted = false;
	m_netLoaded = false;
	m_netScript = false;
	m_netScriptFrame = 0xFFFFFFFFu;
	m_netPlayer = -1;
	m_netStartPos = -1;
	m_netScripted = 0;
}

Dictionary GameWorld::lan_war_battle(const Dictionary &message, const Array &lobby_slot_of_battle_slot)
{
	Dictionary r;
	r["ok"] = false;
	if (!m_netStarted || !m_netSocket || !m_netStart.game.game.warOfTheRing() || m_warBattle)
	{
		r["error"] = "lan_war_battle needs a running LAN War of the Ring (lan_strategic_begin) and no battle running";
		return r;
	}
	const bool online = m_netStart.online;
	if (online && (!m_onlineNextReady || m_onlineWarPhase % 2 != 0))
	{
		r["error"] = "online war: a valid battle-phase ticket is required before parking the map";
		return r;
	}
	LobbyStart battle;
	std::string error;
	if (!newGameFromDictionary(message, battle.game, &error))
	{
		r["error"] = toGodot("the battle's start: " + error);
		return r;
	}
	if (online)
	{
		const NewGameMessage tactical = battle.game;
		battle = m_onlineNextPhase; // original relay slots, credentials and a fresh game id; never the prior phase's transport
		battle.game = tactical;
		battle.battleUsesWarSlots = true;
	}
	else
	{
		battle.runAhead = m_netStart.runAhead;
		battle.crcInterval = m_netStart.crcInterval;
		battle.profile = m_netStart.profile;
		battle.localSlot = -1;
	}
	std::uint16_t liveMask = 0;
	for (int64_t s = 0; s < lobby_slot_of_battle_slot.size() && s < MAX_SLOTS; ++s)
	{
		const int lobby = (int)(int64_t)lobby_slot_of_battle_slot[s];
		if (lobby < 0 || lobby >= MAX_SLOTS || !m_netStart.networkSlot[(size_t)lobby])
		{
			continue; // an AI or an empty battle slot
		}
		if (online)
		{
			if (liveMask & (1u << lobby))
			{
				r["error"] = "a battle's original relay seat appears twice";
				return r;
			}
			liveMask = (std::uint16_t)(liveMask | 1u << lobby);
			battle.battleSlotOfWarSlot[(size_t)lobby] = (int)s;
		}
		else
		{
			battle.networkSlot[(size_t)s] = true;
			battle.addresses[(size_t)s] = m_netStart.addresses[(size_t)lobby];
			if (lobby == m_netStart.localSlot)
				battle.localSlot = (int)s;
		}
	}
	if (online)
	{
		std::uint16_t ticketMask = 0;
		for (int s = 0; s < MAX_SLOTS; ++s)
			if (battle.networkSlot[(size_t)s]) ticketMask = (std::uint16_t)(ticketMask | 1u << s);
		if (ticketMask != liveMask)
		{
			r["error"] = "the battle's players do not match the phase ticket's original seats";
			return r;
		}
	}
	if (battle.localSlot < 0)
	{
		// RW 0x6B5E3E vs the 0x6A7 tally: a network battle is fought in real time only when every live human of the war is in it
		r["error"] = "the local player has no slot in the battle";
		return r;
	}
	m_warStart = m_netStart;
	m_netStart = battle;
	if (online)
	{
		++m_onlineWarPhase;
		m_onlineNextReady = false;
	}
	m_warBattle = true;
	m_warLeftBeforeEnd = false;
	m_warOtherDepartedBeforeEnd = false;
	r["ok"] = true;
	r["local_slot"] = battle.gameSlot(battle.localSlot);
	return r;
}

int64_t GameWorld::lan_war_battle_end_frame() const
{
	if (!m_warBattle || !m_game)
	{
		return -1;
	}
	return (int64_t)EndGameController::victoryTimerEndFrame(m_game->logic().victory().events());
}

bool GameWorld::lan_war_battle_departed() const
{
	// (Sol review wotr2m8s3r2) a departure ends the war only when it comes BEFORE the battle's end: every peer compares the same two logic frames, the slot's
	// departure frame (its leave / drop, Network::departureFrame) and T_end, the victory event's frame + the end-game timer
	// (EndGameController::victoryTimerEndFrame: no peer's timer runs out before it), once it has presented the departure's frame. A leave at or after T_end
	// is the battle's end, not a departure; the leaving client applies the same rule to its own leave (net_finish: clear_game_data's war_left_before_end)
	if (!m_warBattle || !m_netSession || !m_game)
	{
		return false;
	}
	const std::shared_ptr<const LogicSnapshot> snap = m_game->presentedSnapshot();
	if (!snap)
	{
		return false;
	}
	const long long end = snap->endGame ? EndGameController::victoryTimerEndFrame(snap->endGame->events) : -1;
	Network &net = m_netSession->network();
	for (int s = 0; s < MAX_SLOTS; ++s)
	{
		if (s == m_netStart.localSlot || !m_netStart.networkSlot[(size_t)s])
		{
			continue;
		}
		const UnsignedInt dep = net.departureFrame(s);
		if (dep == 0xFFFFFFFFu || dep > snap->frame)
		{
			continue; // none, or not presented yet: decided when this peer has run that frame
		}
		if (end < 0 || (long long)dep < end)
		{
			return true;
		}
	}
	return false;
}

void GameWorld::lan_war_battle_end()
{
	if (m_warBattle)
	{
		m_netSession.reset(); // the battle's transport releases the socket first
		m_netStart = m_warStart;
		m_netStarted = true;
		m_warBattle = false;
	}
}

Dictionary GameWorld::net_begin(const Dictionary &options)
{
	Dictionary r;
	r["ok"] = false;
	if (!m_netStarted || !m_game || !m_netSocket)
	{
		r["error"] = "net_begin needs a started lobby and a loaded game";
		return r;
	}
	NetGameSession::Options so;
	so.profile = net_profile();
	if (m_netStart.spectatorIndex >= 0)
	{
		// lane ONLINE-3: a spectator: no Network, no recording (the relay's log is the game's record), nothing of the local input reaches the game
		m_netSession = std::make_unique<NetGameSession>(*m_netSocket, m_netStart, so);
		std::string error;
		if (!m_netSession->beginSpectate(*m_game, &error))
		{
			m_netSession.reset();
			r["error"] = toGodot(error);
			return r;
		}
		m_netSpectating = true;
		m_game->enableObserverEvents();
		m_netRejoining = false;
		m_netLoaded = false;
		m_netScript = false;
		m_netPlayer = m_game->players().getLocalPlayer() ? m_game->players().getLocalPlayer()->getPlayerIndex() : -1;
		m_netStartPos = -1;
		m_netScripted = 0;
		r["ok"] = true;
		r["player"] = m_netPlayer;
		r["spectator"] = m_netStart.spectatorIndex;
		return r;
	}
	m_netSpectating = false;
	{
		// lane MP-2: GameData's network timing (the disconnect path)
		std::string nerr;
		if (!m_fs.is_valid() || !NetworkSettings::load(*m_fs->archive_fs(), so.network, &nerr))
		{
			r["error"] = toGodot("network settings: " + nerr);
			return r;
		}
		if (options.has("disconnect_ms"))
		{
			so.network.disconnectTime = (std::uint32_t)(int64_t)options["disconnect_ms"];
		}
		if (options.has("player_timeout_ms"))
		{
			so.network.playerTimeoutTime = (std::uint32_t)(int64_t)options["player_timeout_ms"];
		}
		// the desync dump (GameNetwork/DesyncDump.h): the caller's directory (game.gd: the user data directory), the local slot's name
		so.desyncDirectory = options.has("desync_dir") ? std::string(String(options["desync_dir"]).utf8().get_data()) : std::string();
		so.exeName = "openbfme";
		so.playerName = loadScreenU16ToUtf8(m_netStart.game.game.slots[m_netStart.gameSlot(m_netStart.localSlot)].name);
	}
	if (options.has("record"))
	{
		so.replayPath = std::string(String(options["record"]).utf8().get_data());
	}
	so.census = optBool(options, "census", false); // lane MP-3: the per-frame census (net_write_census)
	so.earlyOrders = optBool(options, "early_orders", true); // lane NETLAG-2: NetworkConfig::earlyOrders (false: RotWK's frame + 1 for every order)
	// lane ONLINE-3: a rejoin START (its ticket's generation) rejoins the running game instead of starting it; it records no replay (the game's start
	// was not this process's: the relay's log is the game's record, /v1/replays/<id>/log)
	m_netRejoining = m_netStart.online && m_netStart.rejoinGeneration > 0;
	if (m_netRejoining)
	{
		so.replayPath.clear();
	}
	m_netSession = std::make_unique<NetGameSession>(*m_netSocket, m_netStart, so);
	std::string error;
	if (!(m_netRejoining ? m_netSession->beginRejoin(*m_game, &error) : m_netSession->begin(*m_game, &error)))
	{
		m_netSession.reset();
		m_netRejoining = false;
		r["error"] = toGodot(error);
		return r;
	}
	m_netLoaded = false;
	m_netFirstStep = !m_netStart.online && (m_netStart.runAhead == 1 || m_netStart.runAhead == 2);
	m_netScript = optBool(options, "script", false);
	m_netScriptFrame = 0xFFFFFFFFu;
	m_netPlayer = m_netSession->config().slotPlayerIndex[(size_t)m_netStart.localSlot];
	m_netStartPos = m_start ? m_start->message.game.slots[m_netStart.gameSlot(m_netStart.localSlot)].startPos : -1;
	m_netScripted = 0;
	r["ok"] = true;
	r["player"] = m_netPlayer;
	return r;
}

Dictionary GameWorld::net_status() const
{
	Dictionary r;
	r["active"] = m_netSession != nullptr;
	if (!m_netSession || !m_game)
	{
		return r;
	}
	NetGameSession &s = *m_netSession;
	r["frame"] = (int64_t)m_game->frame();
	// lane RENDERWAIT-1: game.gd's overlay asks every render frame: the state hash is computed only where the logic is held (the client window, an idle
	// worker), else the last one is shown again; "hash_frame" is the logic frame it belongs to (never a wait for the worker).
	// lane BIGBATTLE-1: the whole state hash costs tens of ms in a big battle, and every held render frame took it again, also of a
	// frame already hashed: two or three render frames after each logic frame stalled, and the window they held made the worker's next frame late. The
	// worker's own hash of the published frame is taken when it made one (a recorded game); else the render thread hashes at most every
	// kNetHashFrames logic frames (game.gd prints it every 50). Display only: the CRC exchange of the lockstep is the driver's, on the worker
	constexpr UnsignedInt kNetHashFrames = 50;
	const std::shared_ptr<const LogicSnapshot> published = m_game->latestSnapshot();
	if (published && published->hashed)
	{
		m_netHashFrame = published->frame;
		m_netHash = published->stateHash;
	}
	else if (m_game->logicHeld())
	{
		const UnsignedInt frame = m_game->logic().getFrame();
		if (m_netHashFrame == 0 || frame < m_netHashFrame || frame >= m_netHashFrame + kNetHashFrames)
		{
			m_netHashFrame = frame;
			m_netHash = m_game->logic().computeStateHash();
		}
	}
	r["hash"] = (int64_t)m_netHash;
	r["hash_frame"] = (int64_t)m_netHashFrame;
	r["loaded"] = m_netLoaded;
	if (m_netSpectating)
	{
		// lane ONLINE-3: a spectator has no Network (no CRC vote, run-ahead, disconnect screen or pause of its own)
		const NetGameSession::SpectateReport &sr = s.spectateReport();
		static const char *const kStates[] = {"binding", "following", "ended", "failed"};
		Dictionary j;
		const int st = (int)s.spectateState();
		j["state"] = st == (int)NetGameSession::SpectateState::Following && s.spectatorAutoCatchupInProgress() ? "catching_up" :
			st == (int)NetGameSession::SpectateState::Following ? "live" : kStates[st];
		j["index"] = m_netStart.spectatorIndex;
		j["delay"] = m_netStart.spectatorDelay;
		j["frame"] = (int64_t)sr.reached;
		j["served"] = (int64_t)sr.served;
		j["log_bytes"] = (int64_t)sr.logBytes;
		j["log_complete"] = sr.logComplete;
		j["crcs_compared"] = (int64_t)sr.crcsCompared;
		j["crc_mismatches"] = (int64_t)sr.crcMismatches;
		j["catch_up_ms"] = (int64_t)(sr.caughtUpMs > sr.startedMs ? sr.caughtUpMs - sr.startedMs : 0);
		j["failure"] = toGodot(sr.failure);
		j["observed"] = net_observed_unwaiting();
		r["spectate"] = j;
		Dictionary relay;
		relay["address"] = toGodot(m_netStart.relay.text());
		relay["bound"] = s.transport().relayBound();
		relay["refusal"] = (int64_t)s.transport().relayRefusal();
		relay["spectator_refusals"] = (int64_t)s.transport().spectatorRefusals();
		r["relay"] = relay;
		Array errors, stops;
		for (const std::string &e : s.transport().errors())
		{
			errors.push_back(toGodot("transport: " + e));
		}
		for (const std::string &st2 : RelayLog::stopLines())
		{
			stops.push_back(toGodot(st2));
		}
		for (const std::string &st2 : Network::onlineStopLines())
		{
			stops.push_back(toGodot(st2));
		}
		r["errors"] = errors;
		r["desyncs"] = Array();
		r["stops"] = stops;
		return r;
	}
	r["crc_checks_passed"] = (int64_t)s.network().crcChecksPassed();
	r["commands_relayed"] = (int64_t)s.network().commandsRelayed();
	r["scripted_commands"] = (int64_t)m_netScripted;
	r["stalled_frames"] = (int64_t)m_game->stalledFrames();
	r["waiting_ms"] = (int64_t)s.driver().waitingMs();
	{
		// lane NETLAG-1: the command delay (the run-ahead in effect; each local command's frames from its issue to its batch; the wall-clock times)
		const LockstepDriver::SmoothStats &sm = s.driver().smoothStats();
		r["run_ahead"] = (int64_t)s.network().currentRunAhead();
		Array delays;
		for (std::uint32_t v : sm.commandDelayFrames)
		{
			delays.push_back((int64_t)v);
		}
		r["command_delay_frames"] = delays;
		r["command_effect_ms"] = toGodot(LockstepDriver::percentiles(sm.commandEffectMs));
		r["input_latency_ms"] = toGodot(LockstepDriver::percentiles(sm.inputLatencyMs));
	}
	Array waiting, desyncs, errors, stops;
	for (int slot : s.driver().waitingSlots())
	{
		waiting.push_back(slot);
	}
	for (const DesyncReport &d : s.network().desyncs())
	{
		desyncs.push_back(toGodot(d.text()));
	}
	for (const std::string &e : s.network().errors())
	{
		errors.push_back(toGodot(e));
	}
	for (const std::string &e : s.transport().errors())
	{
		errors.push_back(toGodot("transport: " + e));
	}
	for (const std::string &e : s.recordingErrors())
	{
		errors.push_back(toGodot("replay: " + e));
	}
	for (const std::string &st : Network::stopLines())
	{
		stops.push_back(toGodot(st));
	}
	if (m_netStart.online)
	{
		for (const std::string &st : RelayLog::stopLines())
		{
			stops.push_back(toGodot(st)); // lane ONLINE-2
		}
	}
	for (const std::string &st : Network::onlineStopLines())
	{
		stops.push_back(toGodot(st)); // lane ONLINE-3
	}
	{
		// lane ONLINE-3: the pause, the rejoin's catch-up, the held / handed-over / rejoined slots
		Dictionary pause;
		pause["paused"] = s.network().isPaused();
		pause["by_slot"] = s.network().pausedBy();
		pause["by_name"] = toGodot(loadScreenU16ToUtf8(s.network().playerName(s.network().pausedBy())));
		pause["frame"] = (int64_t)s.network().pauseFrame();
		r["pause"] = pause;
		if (m_netStart.rejoinGeneration > 0)
		{
			const NetGameSession::RejoinReport &rr = s.rejoinReport();
			Dictionary j;
			j["state"] = m_netRejoining ? "catching_up" : rr.failure.empty() ? "live" : "failed";
			j["frame"] = (int64_t)rr.framesCaughtUp;
			j["live_frame"] = (int64_t)rr.liveFrame;
			j["log_bytes"] = (int64_t)rr.logBytes;
			j["crcs_compared"] = (int64_t)rr.crcsCompared;
			j["crc_mismatches"] = (int64_t)rr.crcMismatches;
			j["catch_up_ms"] = (int64_t)(rr.liveMs > rr.startedMs ? rr.liveMs - rr.startedMs : 0);
			j["failure"] = toGodot(rr.failure);
			j["attempt"] = (int64_t)rr.startedMs; // lane ONLINEUX-1 r2: new for every beginRejoin (game.gd's rejoin watch starts afresh on it)
			r["rejoin"] = j;
		}
		Array held, handed;
		for (int sl = 0; sl < MAX_SLOTS; ++sl)
		{
			if (s.network().isHeld(sl))
			{
				held.push_back(sl);
			}
			if (s.network().isHandedOver(sl))
			{
				handed.push_back(sl);
			}
		}
		r["held_slots"] = held;
		r["handed_over_slots"] = handed;
	}
	r["waiting_slots"] = waiting;
	if (m_netStart.online)
	{
		// lane ONLINE-2: the relay link
		Dictionary relay;
		relay["address"] = toGodot(m_netStart.relay.text());
		relay["bound"] = s.transport().relayBound();
		relay["refusal"] = (int64_t)s.transport().relayRefusal();
		relay["hellos"] = (int64_t)s.transport().stats().relayHellos;
		relay["round_trip_ms"] = (int64_t)s.network().maxRoundTripMs();
		// lane ONLINEUX-1: something came from the relay within the disconnect time (Network::pingTest through the relay, ONLINE-3): false = the
		// relay link is lost (game.gd says so to the player)
		relay["heard"] = s.network().pingTest();
		// while the multiplayer load screen is up nothing is read from the relay (the map loads): the link is not judged then (DisconnectManager's
		// own rule, RW 0x8D8B82)
		relay["judged"] = !s.network().disconnectManager().loadScreenUp();
		r["relay"] = relay;
	}
	r["desyncs"] = desyncs;
	r["errors"] = errors;
	// lane MP-2: the disconnect path (GameNetwork/DisconnectManager.h): the screen's rows, the quit request, the players who left
	{
		const DisconnectManager &dm = s.network().disconnectManager();
		Dictionary d;
		d["visible"] = dm.screen().visible;
		const int capacity = m_netStart.game.game.mapStartCount;
		if (capacity > LEGACY_MAX_SLOTS) d["map_start_count"] = capacity;
		Array rows;
		for (int i = 0; i < capacity - 1; ++i)
		{
			const DisconnectManager::Screen::Row &row = dm.screen().rows[(size_t)i];
			Dictionary x;
			x["used"] = row.used && !row.removed;
			x["slot"] = row.slot;
			x["name"] = toGodot(loadScreenU16ToUtf8(row.removed ? std::u16string() : row.name));
			x["votes"] = row.votes;
			x["bar"] = row.barPercent;
			x["kick"] = row.kickShown;
			rows.push_back(x);
		}
		d["rows"] = rows;
		d["quit_requested"] = s.quitRequested();
		d["quit_reason"] = toGodot(s.quitReason());
		Array left, log;
		for (const std::u16string &n : s.network().leftGameNotices())
		{
			left.push_back(toGodot(loadScreenU16ToUtf8(n)));
		}
		for (const std::string &l : dm.log())
		{
			log.push_back(toGodot(l));
		}
		d["left"] = left;
		d["log"] = log;
		r["disconnect"] = d;
		Array dumps;
		for (const std::string &p : s.desyncDumps())
		{
			dumps.push_back(toGodot(p));
		}
		r["desync_dumps"] = dumps;
		for (const std::string &st : DisconnectManager::stopLines())
		{
			stops.push_back(toGodot(st));
		}
	}
	r["stops"] = stops;
	return r;
}

void GameWorld::net_disconnect_kick(int64_t row)
{
	// RW 0x919064: the row's slot (RW 0x8D7D90 with the local slot), then TheNetwork vslot 0x98
	if (m_netSession && !m_netSpectating)
	{
		m_netSession->network().voteForPlayerDisconnect(DisconnectManager::untranslatedSlotPosition((int)row, m_netStart.localSlot));
	}
}

void GameWorld::net_pause()
{
	if (m_netSession && !m_netRejoining && !m_netSpectating)
	{
		m_netSession->network().requestPause(); // lane ONLINE-3 (S-3901)
	}
}

namespace
{
// UTF-16 to a Godot String: a surrogate pair is one character (an emoji), a lone surrogate U+FFFD
String chatString(const std::u16string &u)
{
	String s;
	for (std::size_t i = 0; i < u.size(); ++i)
	{
		char32_t c = u[i];
		if (c >= 0xD800 && c <= 0xDBFF && i + 1 < u.size() && u[i + 1] >= 0xDC00 && u[i + 1] <= 0xDFFF)
		{
			c = 0x10000 + ((c - 0xD800) << 10) + (u[i + 1] - 0xDC00);
			++i;
		}
		else if (c >= 0xD800 && c <= 0xDFFF)
		{
			c = 0xFFFD;
		}
		s += String::chr(c);
	}
	return s;
}
} // namespace

Dictionary GameWorld::net_chat_info() const
{
	Dictionary d;
	const bool network = m_netSession && m_game && !m_netSpectating && !m_netRejoining;
	d["network"] = network;
	d["local_slot"] = (int64_t)m_netStart.localSlot;
	Array slots;
	bool localActive = false;
	if (network)
	{
		GameLogic &logic = m_game->logic();
		const std::vector<std::string> &names = m_game->startSlotPlayers();
		const ::Player *local = logic.players().getLocalPlayer();
		localActive = local && !local->isObserver() && !local->isDefeated(); // Player::isPlayerActive RW 0x6AAC52
		for (int i = 0; i < MAX_SLOTS; ++i)
		{
			Dictionary sl;
			const ::Player *p = (size_t)i < names.size() && !names[(size_t)i].empty() ? logic.players().findPlayerWithName(names[(size_t)i]) : nullptr;
			const bool isLocal = p && p == local;
			sl["player"] = p != nullptr;
			sl["local"] = isLocal;
			sl["active"] = p && !p->isObserver() && !p->isDefeated();
			// RW 0x8ECF3E: the player's relationship to the local player's team and the local player's to the player's, both ALLIES
			sl["allied"] = p && local && p->getRelationship(local->getDefaultTeam()) == ALLIES && local->getRelationship(p->getDefaultTeam()) == ALLIES;
			sl["muted"] = m_netSession->network().chatMuted(i);
			sl["name"] = chatString(m_netSession->network().playerName(i));
			sl["color"] = p ? (int64_t)(p->getPlayerColor() & 0xFFFFFFu) : (int64_t)-1;
			slots.push_back(sl);
		}
	}
	d["local_active"] = localActive;
	d["slots"] = slots;
	return d;
}

Dictionary GameWorld::net_chat_send(const String &line, int64_t mask)
{
	Dictionary r;
	r["ok"] = false;
	if (!m_netSession || m_netSpectating || m_netRejoining)
	{
		r["error"] = "not in a network game";
		return r;
	}
	std::u16string u;
	for (int i = 0; i < line.length(); ++i)
	{
		const char32_t c = line[i];
		if (c > 0xFFFF)
		{
			u.push_back((char16_t)(0xD800 + ((c - 0x10000) >> 10)));
			u.push_back((char16_t)(0xDC00 + ((c - 0x10000) & 0x3FF)));
		}
		else
		{
			u.push_back((char16_t)c);
		}
	}
	std::string error;
	if (!m_netSession->network().sendChat(u, (std::uint32_t)mask, &error))
	{
		r["error"] = toGodot(error);
		return r;
	}
	r["ok"] = true;
	return r;
}

int64_t GameWorld::net_chat_mask(int64_t mode) const
{
	const Dictionary info = net_chat_info();
	if (!(bool)info.get("network", false) || mode < 0 || mode > 4)
	{
		return 0;
	}
	std::vector<InGameChat::Slot> slots;
	const Array a = info.get("slots", Array());
	for (int i = 0; i < a.size(); ++i)
	{
		const Dictionary d = a[i];
		InGameChat::Slot sl;
		sl.player = (bool)d.get("player", false);
		sl.local = (bool)d.get("local", false);
		sl.active = (bool)d.get("active", false);
		sl.alliedBothWays = (bool)d.get("allied", false);
		sl.muted = (bool)d.get("muted", false);
		slots.push_back(sl);
	}
	return (int64_t)InGameChat::recipientMask((InGameChatMode)mode, slots);
}

Array GameWorld::net_chat_take()
{
	Array out;
	if (!m_netSession || m_netSpectating)
	{
		return out;
	}
	const std::vector<Network::ChatLine> lines = m_netSession->network().takeChat();
	if (lines.empty())
	{
		return out;
	}
	const std::vector<std::string> &names = m_game ? m_game->startSlotPlayers() : std::vector<std::string>();
	for (const Network::ChatLine &l : lines)
	{
		Dictionary d;
		d["slot"] = (int64_t)l.slot;
		d["name"] = chatString(m_netSession->network().playerName(l.slot));
		d["text"] = chatString(l.text);
		// RW 0x8D54D1: the sender's Player (by the slot's name); its colour (Player + 0x2A0); none: the plain message line
		const ::Player *p = m_game && (size_t)l.slot < names.size() && !names[(size_t)l.slot].empty()
			? m_game->logic().players().findPlayerWithName(names[(size_t)l.slot]) : nullptr;
		d["color"] = p ? (int64_t)(p->getPlayerColor() & 0xFFFFFFu) : (int64_t)-1;
		out.push_back(d);
	}
	return out;
}

void GameWorld::net_chat_set_muted(int64_t slot, bool muted)
{
	if (m_netSession)
	{
		m_netSession->network().setChatMuted((int)slot, muted);
	}
}

Dictionary GameWorld::net_disconnect_chat(const String &text)
{
	Dictionary r;
	r["ok"] = false;
	if (!m_netSession || m_netSpectating || m_netRejoining)
	{
		r["error"] = "not in a network game";
		return r;
	}
	std::u16string u;
	for (int i = 0; i < text.length(); ++i)
	{
		const char32_t c = text[i];
		if (c > 0xFFFF)
		{
			u.push_back((char16_t)(0xD800 + ((c - 0x10000) >> 10)));
			u.push_back((char16_t)(0xDC00 + ((c - 0x10000) & 0x3FF)));
		}
		else
		{
			u.push_back((char16_t)c);
		}
	}
	std::string error;
	r["ok"] = m_netSession->network().sendDisconnectChat(u, &error);
	if (!error.empty())
	{
		r["error"] = toGodot(error);
	}
	return r;
}

Array GameWorld::net_disconnect_chat_take()
{
	Array out;
	if (!m_netSession || m_netSpectating)
	{
		return out;
	}
	for (const Network::ChatLine &l : m_netSession->network().takeDisconnectChat())
	{
		Dictionary d;
		d["slot"] = (int64_t)l.slot;
		d["name"] = chatString(m_netSession->network().playerName(l.slot));
		d["text"] = chatString(l.text);
		out.push_back(d);
	}
	return out;
}

Dictionary GameWorld::net_chat_stats() const
{
	Dictionary d;
	if (!m_netSession)
	{
		return d;
	}
	const Network &n = m_netSession->network();
	d["received"] = (int64_t)n.chatReceived();
	d["dropped_flood"] = (int64_t)n.chatDroppedFlood();
	d["dropped_muted"] = (int64_t)n.chatDroppedMuted();
	d["not_addressed"] = (int64_t)n.chatNotAddressed();
	d["muted_mask"] = (int64_t)n.chatMutedMask();
	return d;
}

void GameWorld::net_resume()
{
	if (m_netSession && !m_netRejoining && !m_netSpectating)
	{
		m_netSession->network().requestResume();
	}
}

void GameWorld::net_disconnect_quit()
{
	if (m_netSession && !m_netSpectating)
	{
		m_netSession->network().quitFromDisconnectScreen(); // RW 0x9195E1
	}
}

ProfileIdentity GameWorld::profileIdentityFor(SimulationProfile profile) const
{
	return ProfileIdentity::compute(m_fs.is_valid() ? m_fs->mountedArchives() : std::vector<MountedArchive>(), RandomAlgorithm::ZH_CarryChain,
		ModEngineFeatures::identityFeatures(), profile, // lane MODS-3: the mod's engine features
		m_fs.is_valid() ? m_fs->modIdentity() : std::vector<std::string>(), // lane MODS-1
		profileSimulationData(), m_fs.is_valid() ? m_fs->packIdentity() : std::vector<std::string>(), // lane PROFILE-3: the packs, never counted
		profileEdition()); // EDITION-1
}

std::optional<GameEdition> GameWorld::profileEdition() const
{
	// the same data decide it as for the game's logic (LiveGame::load: GameLogic::setEdition); BFME1 data state none
	const ArchiveFileSystem *fs = m_fs.is_valid() ? m_fs->archive_fs() : nullptr;
	return fs ? statedEdition(*fs) : std::nullopt;
}

std::string GameWorld::profileSimulationData() const
{
	// lane PROFILE-2: the simdata line of this peer's identity. A mount whose game data cannot be read writes "error:<MD5 of its archive and mod
	// lines>" (Sol review P2: a bare "error" made two failing installs with different archives equal): such a peer matches only one with the very
	// same archives and mods that failed the same way; a working peer never (the refusal names the line). The reason goes to the log
	std::string why;
	const std::string d = m_fs.is_valid() ? m_fs->simulationData(&why) : std::string();
	if (d.empty())
	{
		UtilityFunctions::push_error(String("profile identity: ") + (m_fs.is_valid() ? why.c_str() : "no file system"));
		std::string lines;
		if (m_fs.is_valid())
		{
			for (const MountedArchive &a : m_fs->mountedArchives())
			{
				lines += a.install + ":" + a.canonicalPath + " " + a.md5 + " " + std::to_string(a.size) + "\n";
			}
			for (const std::string &l : m_fs->modIdentity())
			{
				lines += l + "\n";
			}
		}
		return "error:" + MD5::ofBytes(lines.data(), lines.size());
	}
	return d;
}

Dictionary GameWorld::net_observe_next(bool forward)
{
	Dictionary r;
	r["ok"] = false;
	if (!m_game)
	{
		r["error"] = "no game";
		return r;
	}
	// LiveGame::observeNextPlayer: retail's precondition (RW 0x6A87F5): the local player is not an active one (an observer or a defeated player)
	r["ok"] = m_game->observeNextPlayer(forward);
	if ((bool)r["ok"])
	{
		const auto context = m_world->enterContext();
		refresh_shroud(true);
		refresh_views(0);
	}
	r["observed"] = net_observed();
	return r;
}

Dictionary GameWorld::net_observed() const
{
	// lane ONLINE-3: the player whose view the observer has (RW TheControlBar + 0x218; -1: every player's, the observer's own) and its resources: money,
	// command points (used / limit), rank, skill points and spell book points (the "power")
	Dictionary d;
	const int index = m_game ? m_game->observedPlayer() : -1;
	const Player *p = index >= 0 ? m_game->players().getNthPlayer(index) : nullptr;
	d["index"] = p ? index : -1;
	if (!p)
	{
		d["all"] = true;
		return d;
	}
	d["all"] = false;
	d["name"] = toGodot(p->getPlayerName());
	d["display_name"] = toGodot(p->getPlayerDisplayName());
	d["faction"] = toGodot(p->getPlayerTemplate() ? p->getPlayerTemplate()->getName() : std::string());
	d["color"] = (int64_t)p->getPlayerColor();
	d["money"] = (int64_t)p->getMoney()->countMoney();
	d["cp_used"] = p->commandPoints().getUsage();
	d["cp_limit"] = p->commandPointLimit();
	d["rank"] = p->science().getRankLevel();
	d["skill_points"] = (double)p->science().getSkillPoints();
	d["power_points"] = p->science().getSciencePurchasePoints();
	d["defeated"] = p->isDefeated();
	m_observedRead = d;
	return d;
}

Dictionary GameWorld::net_observed_unwaiting() const
{
	// RENDERWAIT-1: _net_tick asks net_status() every render frame; net_observed() reads the observed player's live resources (players(): a wait for the
	// worker outside the client window). Every view switch (net_observe_next, caster_observe) runs where the logic is held and refreshes the read.
	const int observed = m_game ? m_game->observedPlayer() : -1;
	if (observed < 0)
	{
		Dictionary all; // the observer's own view: nothing of a player to read
		all["index"] = -1;
		all["all"] = true;
		return all;
	}
	if (m_game->logicHeld())
	{
		return net_observed(); // stores the read
	}
	if (!m_observedRead.is_empty() && (int)m_observedRead.get("index", -1) == observed)
	{
		return m_observedRead; // the last read for this player
	}
	Dictionary pending; // no read for this player yet (no held frame since the switch): named, not invented
	pending["index"] = observed;
	pending["all"] = false;
	pending["pending"] = true;
	return pending;
}

bool GameWorld::caster_observe(int64_t player, bool team)
{
	if (!m_game || (!m_replayPlayback && !m_netSpectating) || player < -1 || player > 255)
	{
		return false;
	}
	bool inGame = player == -1;
	for (const std::string &name : m_game->startSlotPlayers())
	{
		if (name.empty())
		{
			continue;
		}
		const Player *p = m_game->players().findPlayerWithName(name);
		inGame = inGame || (p && p->getPlayerIndex() == player);
	}
	if (!inGame || !m_game->observePlayer((int)player, team))
	{
		return false;
	}
	const auto context = m_world->enterContext();
	refresh_shroud(true);
	refresh_views(0);
	return true;
}

Dictionary GameWorld::caster_status() const
{
	Dictionary d;
	d["active"] = m_game && (m_replayPlayback || m_netSpectating);
	if (!(bool)d["active"])
	{
		return d;
	}
	d["live"] = m_netSpectating;
	d["observed"] = net_observed();
	d["team"] = m_game->observedTeam();
	d["camera_recorded"] = false; // Recorder and RelayLog currently have no camera channel.
	Array players;
	int slot = 0;
	for (const std::string &name : m_game->startSlotPlayers())
	{
		const Player *p = name.empty() ? nullptr : m_game->players().findPlayerWithName(name);
		if (p && !p->isObserver())
		{
			Dictionary row;
			row["slot"] = slot;
			row["index"] = p->getPlayerIndex();
			row["name"] = toGodot(p->getPlayerDisplayName());
			row["faction"] = toGodot(p->getPlayerTemplate() ? p->getPlayerTemplate()->getName() : std::string());
			row["color"] = (int64_t)p->getPlayerColor();
			row["defeated"] = p->isDefeated();
			players.push_back(row);
		}
		++slot;
	}
	d["players"] = players;
	return d;
}

ProfileIdentity GameWorld::net_profile() const
{
	// the profile identity of this peer: the mounted archives in mount order with their verified md5, the build, the RNG prepare_new_game uses
	return ProfileIdentity::compute(m_fs.is_valid() ? m_fs->mountedArchives() : std::vector<MountedArchive>(), RandomAlgorithm::ZH_CarryChain,
		ModEngineFeatures::identityFeatures(), m_choice.current, m_fs.is_valid() ? m_fs->modIdentity() : std::vector<std::string>(), // lane UBER-1: "profile uber" in the Uber mode; MODS-1: the mod
		profileSimulationData(), m_fs.is_valid() ? m_fs->packIdentity() : std::vector<std::string>(), profileEdition()); // lane PROFILE-2; PROFILE-3: the packs
}

Dictionary GameWorld::set_simulation_profile(const String &name)
{
	Dictionary r;
	r["ok"] = false;
	SimulationProfile p;
	if (name == "faithful")
	{
		p = SimulationProfile::Faithful;
	}
	else if (name == "uber")
	{
		p = SimulationProfile::Uber;
	}
	else
	{
		r["error"] = "unknown simulation profile '" + name + "' (faithful or uber)";
		return r;
	}
	std::string why;
	if (!m_choice.setOwn(p, &why))
	{
		r["error"] = toGodot(why);
		return r;
	}
	r["ok"] = true;
	return r;
}

bool GameWorld::switch_profile_for_game(SimulationProfile profile, std::string *why)
{
	return m_choice.switchForGame(profile, why);
}

void GameWorld::restore_simulation_profile()
{
	m_choice.restore();
}

Dictionary GameWorld::switch_simulation_profile_for_game(const String &name)
{
	Dictionary r;
	r["ok"] = false;
	if (name != "faithful" && name != "uber")
	{
		r["error"] = "unknown simulation profile '" + name + "' (faithful or uber)";
		return r;
	}
	std::string why;
	if (!m_choice.switchForGame(name == "uber" ? SimulationProfile::Uber : SimulationProfile::Faithful, &why))
	{
		r["error"] = toGodot(why);
		return r;
	}
	r["ok"] = true;
	return r;
}

void GameWorld::leave_lan_room_and_restore_profile()
{
	m_choice.leaveRoomAndRestore();
}

String GameWorld::simulation_profile() const
{
	return simulationProfileName(m_choice.current);
}

String GameWorld::running_simulation_profile() const
{
	return simulationProfileName(m_game ? m_game->logic().simulationProfile() : m_choice.current);
}

Dictionary GameWorld::get_census() const
{
	Dictionary d;
	if (!m_game)
	{
		return d;
	}
	const GameLogic &logic = m_game->logic();
	const FrameCensus::Counts c = FrameCensus::count(logic);
	d["troops"] = c.troops;
	d["battalions"] = c.battalions;
	d["objects"] = c.objects;
	float maxX = 0.0f, maxY = 0.0f;
	if (logic.terrain() && logic.terrain()->getExtent(0, maxX, maxY))
	{
		d["extent_x"] = maxX;
		d["extent_y"] = maxY;
	}
	return d;
}

Dictionary GameWorld::net_write_census(const String &path) const
{
	Dictionary r;
	r["ok"] = false;
	if (!m_netSession || m_netSpectating)
	{
		r["error"] = m_netSpectating ? "a spectator keeps no census" : "no network game";
		return r;
	}
	std::ofstream c(PathIO::native(path.utf8().get_data()), std::ios::binary | std::ios::trunc);
	if (!c)
	{
		r["error"] = "cannot write " + path;
		return r;
	}
	c << "frame,sim_us,battalions,troops,objects\n";
	const auto &log = m_netSession->driver().censusLog();
	for (const LockstepDriver::CensusRow &row : log)
	{
		c << row.frame << "," << row.simUs << "," << row.battalions << "," << row.troops << "," << row.objects << "\n";
	}
	r["ok"] = true;
	r["rows"] = (int64_t)log.size();
	return r;
}

void GameWorld::net_finish()
{
	if (m_netSession && m_game)
	{
		m_netSession->finish(*m_game); // the local player leaves (PLAYERLEAVE), the recording gets its end record
		if (m_warBattle)
		{
			// WOTR2 milestone 8: the rule lan_war_battle_departed applies on the other peers, on this client's own leave: its PLAYERLEAVE's frame against
			// T_end (the drained logic's victory events; [S-1343] a victory inside the leave's run-ahead window, which the leaver has not run, is not seen)
			// finish drained the worker (LiveGame::drainFrames), so the logic is held here and the read waits for nothing
			if (m_game->logicHeld())
			{
				const long long end = EndGameController::victoryTimerEndFrame(m_game->logic().victory().events());
				const UnsignedInt leave = m_netSession->leaveFrame();
				m_warLeftBeforeEnd = leave != 0xFFFFFFFFu && (end < 0 || (long long)leave < end);
				// (Sol review wotr2m8s3r3) and the other players' departures, the final check whatever the exit (the timer's, a waiting Exit): a peer whose
				// logic ran T_end knows every departure before it (the lockstep runs no frame past a leave or a drop it has not been told of), so a
				// departure the presentation had not shown yet is not missed
				m_warOtherDepartedBeforeEnd = false;
				const Network &net = m_netSession->network();
				for (int s = 0; s < MAX_SLOTS; ++s)
				{
					if (s == m_netStart.localSlot || !m_netStart.networkSlot[(size_t)s])
					{
						continue;
					}
					const UnsignedInt dep = net.departureFrame(s);
					if (dep != 0xFFFFFFFFu && (end < 0 || (long long)dep < end))
					{
						m_warOtherDepartedBeforeEnd = true;
					}
				}
			}
			else
			{
				UtilityFunctions::push_error("WotR: the battle's logic was not idle after the leave: its end frame cannot be judged; the war ends");
				m_warLeftBeforeEnd = true;
			}
		}
		const std::uint64_t t0 = NetMilliseconds();
		// lane ONLINE-3: a spectator sent nothing; lane ONLINEUX-1 r2: nor did a rejoin that never went live
		while (!m_netSpectating && !m_netSession->rejoinUnjoined() && !m_netSession->allAcked() && NetMilliseconds() - t0 < 2000)
		{
			m_netSession->service();
			NetSleepMilliseconds(2);
		}
	}
}

// ---- lane SPELL-2: the spell book screens -------------------------------------------------------------------------------------------------
// SMOOTH-1 (S-810): the spell store model keeps the player and reads it live, so its calls wait for the logic worker first
void GameWorld::waitSpellIdle(const char *file, int line)
{
	if (m_game)
	{
		m_game->holdLogic(file, line); // lane RENDERWAIT-1: no wait inside the client window
	}
}

bool GameWorld::spell_store_open(int64_t player)
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	::Player *p = m_game ? m_game->logic().players().getNthPlayer((int)player) : nullptr;
	if (!p || !m_world)
	{
		return false;
	}
	m_spellStore = std::make_unique<SpellStoreModel>();
	std::string error;
	if (!m_spellStore->open(m_world->commands(), m_game->logic(), *p, &error))
	{
		m_spellStore.reset();
		return false;
	}
	return true;
}

Dictionary GameWorld::get_spell_store()
{
	waitSpellIdle(); // SMOOTH-1 (S-810): the store model reads the live player
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	Dictionary d;
	d["open"] = m_spellStore && m_spellStore->isOpen();
	if (!m_spellStore || !m_spellStore->isOpen())
	{
		return d;
	}
	m_spellStore->refresh();
	d["set"] = toGodot(m_spellStore->commandSetName());
	d["points"] = m_spellStore->points();
	Array pending, buttons;
	for (ScienceType st : m_spellStore->pending())
	{
		pending.push_back(toGodot(TheScienceStore ? TheScienceStore->getInternalNameForScience(st) : std::string()));
	}
	static const char *const kStates[] = { "purchased", "pending", "available", "locked" };
	for (const SpellStoreModel::Button &b : m_spellStore->buttons())
	{
		Dictionary e;
		e["index"] = b.index;
		e["science"] = toGodot(b.scienceName);
		e["cost"] = b.cost;
		e["image"] = toGodot(b.image);
		e["label"] = toGodot(b.label);
		e["state"] = kStates[(int)b.state];
		Array parents;
		for (int pi : b.parents)
		{
			parents.push_back(pi);
		}
		e["parents"] = parents;
		buttons.push_back(e);
	}
	d["pending"] = pending;
	d["buttons"] = buttons;
	return d;
}

bool GameWorld::spell_store_click(int64_t index)
{
	waitSpellIdle(); // SMOOTH-1 (S-810): the store model reads the live player
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	return m_spellStore && m_spellStore->click((int)index);
}

void GameWorld::spell_store_reset()
{
	waitSpellIdle(); // SMOOTH-1 (S-810): the store model reads the live player
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	if (m_spellStore)
	{
		m_spellStore->reset();
	}
}

int64_t GameWorld::spell_store_close()
{
	waitSpellIdle(); // SMOOTH-1 (S-810): the store model reads the live player
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	if (!m_spellStore || !m_game)
	{
		return 0;
	}
	const std::vector<GameMessage> msgs = m_spellStore->close();
	for (const GameMessage &m : msgs)
	{
		m_game->commands().append(m);
	}
	m_spellStore.reset();
	return (int64_t)msgs.size();
}

Dictionary GameWorld::get_spell_bar(int64_t player)
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	Dictionary d;
	d["ok"] = false;
	::Player *p = m_game ? m_game->logic().players().getNthPlayer((int)player) : nullptr;
	if (!p || !m_world)
	{
		return d;
	}
	if (!m_spellBar)
	{
		m_spellBar = std::make_unique<InGameSpellBookModel>();
	}
	d["ok"] = m_spellBar->refresh(m_world->commands(), m_game->logic(), *p);
	d["book"] = (int64_t)m_spellBar->book();
	d["targeting"] = m_spellBar->targeting();
	d["target"] = m_spellBar->targetButton() ? m_spellBar->targetButton()->index : -1;
	Array buttons;
	for (const InGameSpellBookModel::Button &b : m_spellBar->buttons())
	{
		Dictionary e;
		e["index"] = b.index;
		e["power"] = toGodot(b.power ? b.power->getName() : std::string());
		e["image"] = toGodot(b.image);
		e["owned"] = b.owned;
		e["usable"] = b.usable;
		e["ready"] = b.ready;
		e["percent"] = b.percent;
		e["needs_position"] = b.needsPosition;
		e["radius"] = b.radius;
		e["radius_cursor"] = toGodot(b.radiusCursor);
		buttons.push_back(e);
	}
	d["buttons"] = buttons;
	return d;
}

bool GameWorld::spell_bar_press(int64_t player, int64_t index)
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	if (!m_spellBar || !m_game)
	{
		return false;
	}
	std::vector<GameMessage> out;
	const bool ok = m_spellBar->press((int)index, (int)player, out);
	for (const GameMessage &m : out)
	{
		m_game->commands().append(m);
	}
	return ok;
}

bool GameWorld::spell_bar_click_world(int64_t player, double x, double y)
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	if (!m_spellBar || !m_game || !m_spellBar->targeting())
	{
		return false;
	}
	Coord3D pos;
	pos.x = (float)x;
	pos.y = (float)y;
	pos.z = m_game->logic().getGroundHeight(pos.x, pos.y);
	std::vector<GameMessage> out;
	if (!m_spellBar->targetValid(m_game->logic(), pos)) // lane SPELL-4: RW 0x81EBE9: an invalid location issues nothing, the targeting goes on
	{
		return false;
	}
	const bool ok = m_spellBar->clickWorld(pos, (int)player, out);
	for (const GameMessage &m : out)
	{
		m_game->commands().append(m);
	}
	return ok;
}

void GameWorld::spell_bar_cancel()
{
	if (m_spellBar)
	{
		m_spellBar->cancel();
	}
}

int64_t GameWorld::debug_set_object_rank(int64_t id, int64_t rank)
{
	::Object *o = m_game ? m_game->logic().findObjectByID((::ObjectID)id) : nullptr;
	::ExperienceTracker *xp = o ? o->getExperienceTracker() : nullptr;
	if (!xp)
	{
		return -1;
	}
	UtilityFunctions::print("GAME TEST HOOK: object ", id, " gains levels to rank ", rank);
	if (rank > xp->getRank())
	{
		xp->gainLevels((int)(rank - xp->getRank()), true);
	}
	return xp->getRank();
}

int64_t GameWorld::debug_add_science_points(int64_t player, int64_t points)
{
	::Player *p = m_game ? m_game->logic().players().getNthPlayer((int)player) : nullptr;
	if (!p)
	{
		return -1;
	}
	p->science().addSciencePurchasePoints((int)points);
	return p->science().getSciencePurchasePoints();
}

bool GameWorld::debug_grant_upgrade(int64_t player, const String &upgrade)
{
	// a viewer-scenario hook only: it changes the simulation without a command, so never in a started skirmish, a network game or under the logic worker
	if (!m_game || m_start || m_netHost || m_netClient || m_netStarted || m_netSession || m_game->logicThread())
	{
		return false;
	}
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	::Player *p = m_game ? m_game->logic().players().getNthPlayer((int)player) : nullptr;
	const UpgradeTemplate *u = p ? ::Player::resolveUpgrade(upgrade.utf8().get_data(), false) : nullptr;
	if (!u)
	{
		return false;
	}
	p->addUpgrade(u, ::Player::UPGRADE_STATUS_COMPLETE);
	return true;
}

// ---- lane SPELL-1 -----------------------------------------------------------------------------------------------------------------------
bool GameWorld::purchase_science(int64_t player, const String &science)
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	if (!m_game || !TheScienceStore)
	{
		return false;
	}
	const ScienceType st = TheScienceStore->getScienceFromInternalName(science.utf8().get_data());
	if (st == SCIENCE_INVALID)
	{
		return false;
	}
	GameMessage m(MSG_PURCHASE_SCIENCE, (int)player);
	m.appendIntegerArgument((int)player);
	m.appendIntegerArgument(st);
	m_game->commands().append(m);
	return true;
}

bool GameWorld::cast_special_power(int64_t player, const String &power, double x, double y)
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	if (!m_game || !TheSpecialPowerStore)
	{
		return false;
	}
	const SpecialPowerTemplate *t = TheSpecialPowerStore->findSpecialPowerTemplate(power.utf8().get_data());
	::Player *p = m_game->logic().players().getNthPlayer((int)player);
	::Object *book = p ? SpecialPowerModules::getSpellBookObject(m_game->logic(), *p) : nullptr;
	if (!t || !book)
	{
		return false;
	}
	Coord3D pos;
	pos.x = (float)x;
	pos.y = (float)y;
	pos.z = m_game->logic().getGroundHeight(pos.x, pos.y);
	GameMessage m(MSG_DO_SPECIAL_POWER_AT_LOCATION, (int)player);
	m.appendIntegerArgument((int)t->getID());
	m.appendLocationArgument(pos);
	m.appendObjectIDArgument(INVALID_ID);
	m.appendIntegerArgument(0);
	m.appendObjectIDArgument(book->getID());
	m_game->commands().append(m);
	return true;
}

Dictionary GameWorld::get_spell_power_effect(int64_t player, const String &power) const
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	Dictionary d;
	d["ok"] = false;
	::Player *p = m_game ? m_game->logic().players().getNthPlayer((int)player) : nullptr;
	const SpecialPowerTemplate *t = TheSpecialPowerStore ? TheSpecialPowerStore->findSpecialPowerTemplate(toNative(power)) : nullptr;
	::Object *book = p ? SpecialPowerModules::findSpellBookObject(m_game->logic(), *p) : nullptr;
	SpecialPowerModuleInterface *sp = book && t ? SpecialPowerModules::findModule(*book, t) : nullptr;
	SpecialPowerModule *m = dynamic_cast<SpecialPowerModule *>(sp);
	if (!m)
	{
		return d;
	}
	d["ok"] = true;
	std::string cls = "SpecialPowerModule";
	if (const OCLSpecialPower *o = dynamic_cast<const OCLSpecialPower *>(m))
	{
		cls = "OCLSpecialPower";
		d["created"] = (int64_t)o->created().size();
		Array names;
		for (::ObjectID id : o->created())
		{
			if (const ::Object *c = m_game->logic().findObjectByID(id))
			{
				names.push_back(toGodot(c->getTemplate()->getName()));
			}
		}
		d["created_names"] = names;
		// whether the power's OCL makes an object that fires weapons (FireWeaponUpdate: the volleys, the quake, Chill Wind ...): the harness then wants damage
		bool firesWeapons = false;
		const ObjectCreationList *list = TheObjectCreationListStore ? TheObjectCreationListStore->findObjectCreationList(o->data()->m_ocl) : nullptr;
		for (const OCLNugget &n : list ? list->nuggets() : std::vector<OCLNugget>{})
		{
			for (const std::string &name : n.objectNames)
			{
				const ThingTemplate *tt = m_game->logic().things().findTemplate(name);
				for (const ThingTemplate::Nugget &bn : tt ? tt->behaviorModules().nuggets() : std::vector<ThingTemplate::Nugget>{})
				{
					firesWeapons = firesWeapons || bn.name == "FireWeaponUpdate" || bn.name == "FloodUpdate";
				}
			}
		}
		d["fires_weapons"] = firesWeapons;
	}
	else if (const PlayerHealSpecialPower *h = dynamic_cast<const PlayerHealSpecialPower *>(m))
	{
		cls = "PlayerHealSpecialPower";
		d["healed"] = (int64_t)h->lastHealed();
	}
	else if (dynamic_cast<const DevastateSpecialPower *>(m))
	{
		cls = "DevastateSpecialPower";
	}
	else if (dynamic_cast<const PlayerUpgradeSpecialPower *>(m))
	{
		cls = "PlayerUpgradeSpecialPower";
	}
	else if (const UntamedAllegianceSpecialPower *u = dynamic_cast<const UntamedAllegianceSpecialPower *>(m))
	{
		cls = "UntamedAllegianceSpecialPower";
		d["defected"] = (int64_t)u->defected();
	}
	else if (const CloudBreakSpecialPower *c = dynamic_cast<const CloudBreakSpecialPower *>(m))
	{
		cls = "CloudBreakSpecialPower";
		d["sunbeams"] = (int64_t)c->sunbeamsMade();
	}
	else if (dynamic_cast<const DarknessSpecialPower *>(m) || dynamic_cast<const FreezingRainSpecialPower *>(m))
	{
		cls = dynamic_cast<const DarknessSpecialPower *>(m) ? "DarknessSpecialPower" : "FreezingRainSpecialPower";
	}
	else if (const TaintSpecialPower *ta = dynamic_cast<const TaintSpecialPower *>(m))
	{
		cls = "TaintSpecialPower";
		d["area_object"] = ta->lastAreaObject() != INVALID_ID;
	}
	else if (const ElvenWoodSpecialPower *e = dynamic_cast<const ElvenWoodSpecialPower *>(m))
	{
		cls = "ElvenWoodSpecialPower";
		d["area_object"] = e->lastAreaObject() != INVALID_ID;
	}
	else if (const ProductionSpeedBonus *b = dynamic_cast<const ProductionSpeedBonus *>(m))
	{
		cls = "ProductionSpeedBonus";
		d["bonuses"] = (int64_t)b->bonuses().size();
	}
	else if (const ScavengerSpecialPower *sc = dynamic_cast<const ScavengerSpecialPower *>(m))
	{
		cls = "ScavengerSpecialPower";
		d["active"] = sc->active();
	}
	d["class"] = toGodot(cls);
	d["initiate_sound"] = toGodot(t->m_initiateSound);
	d["initiate_at_location_sound"] = toGodot(t->m_initiateAtLocationSound);
	d["triggers"] = (int64_t)m->triggers();
	d["victims"] = (int64_t)m->victimsAffected();
	d["applied"] = (int64_t)m->applied();
	d["unported"] = (int64_t)m->unportedEffects();
	d["has_modifier"] = !m->spData()->m_attributeModifier.empty();
	d["weather"] = (int64_t)m_game->logic().weather().weather();
	d["weather_modifier"] = toGodot(m_game->logic().weather().modifierName());
	d["trees_changed"] = m_game->logic().trees().anyChanged();
	return d;
}

Dictionary GameWorld::get_spellbook(int64_t player) const
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	Dictionary d;
	d["ok"] = false;
	if (!m_game || !TheScienceStore)
	{
		return d;
	}
	::Player *p = m_game->logic().players().getNthPlayer((int)player);
	if (!p)
	{
		return d;
	}
	const PlayerScience &s = p->science();
	d["ok"] = true;
	d["rank"] = s.getRankLevel();
	d["points"] = s.getSciencePurchasePoints();
	d["skill_points"] = s.getSkillPoints();
	Array sciences;
	for (ScienceType st : s.sciences())
	{
		sciences.append(String(TheScienceStore->getInternalNameForScience(st).c_str()));
	}
	d["sciences"] = sciences;
	::Object *book = SpecialPowerModules::findSpellBookObject(m_game->logic(), *p);
	d["book"] = book ? (int64_t)book->getID() : (int64_t)0;
	Array powers;
	if (book)
	{
		for (const auto &mod : book->modules())
		{
			SpecialPowerModuleInterface *sp = mod->getSpecialPower();
			const SpecialPowerTemplate *t = sp ? sp->getSpecialPowerTemplate() : nullptr;
			if (!t)
			{
				continue;
			}
			Dictionary pw;
			pw["name"] = String(t->getName().c_str());
			bool owned = t->getRequiredSciences().empty();
			for (ScienceType st : t->getRequiredSciences())
			{
				owned = owned || s.hasScience(st);
			}
			pw["owned"] = owned;
			pw["ready"] = sp->isReadyForDisplay(); // no shared timer is inserted by a read (Sol review r2)
			pw["percent"] = sp->getPercentReadyForDisplay();
			powers.append(pw);
		}
	}
	d["powers"] = powers;
	// lane SPELL-2: TheGlobalWeatherSystem's state (the weather-based powers)
	{
		const GlobalWeatherSystem &w = m_game->logic().weather();
		Dictionary wd;
		wd["weather"] = w.weather();
		wd["modifier"] = toGodot(w.modifierName());
		wd["modifier_frames_left"] = (int64_t)w.modifierFramesLeft();
		wd["weather_frames_left"] = (int64_t)w.weatherFramesLeft();
		d["weather"] = wd;
	}
	return d;
}

// ---- VIS-1: the shroud on the client ----------------------------------------------------------------------------------------------
// TARGET FACTS: the local player's cell edges reach the display and the radar through the shroud manager's callback (RW + 0x6C, RW 0xB52E10); GameData ClearAlpha
// (255, the constructor), FogAlpha 127 and ShroudAlpha 0 are the cell's level ("0 is opaque, 255 is clear", gamedata.ini) and ShroudColor 255 255 255.
// lane TERRAIN-SAMPLING (stop S-567), TARGET FACTS: one texel per cell, bilinear (terrain.fxo ShroudSampler: Min/Mag/Mip LINEAR, clamp); the texel is W3DShroud's A4R4G4B4
// pixel (RW 0x47266B, GameClient/ShroudTexel.h) and the effect multiplies the colour by its red channel only (`mul r0.xyz, r0.x, r1`): a 4-bit value, so the fog level 127
// reads 7/15 = 0.467, not 127 / 255. The texture holds that nibble times 17 (the byte Direct3D expands a nibble to) and the shaders' multiplier stays white, ShroudColor being
// inside the nibble. INFERENCE: the water, river and road shaders read the same red byte; a fogged object that is drawn is lit by the fogged light (lane VISUAL-2, S-4970).
// lane ZOOM-1, the border. TARGET FACTS (tier A, identical to BFME2 1.06 per tools/re/rw2decomp.py): the shroud's render body RW 0x472EF4 (BFME2 0x473628)
// fills the whole texture once with the border level (W3DShroud + 0x36, the constructor's GlobalData ShroudAlpha) through RW 0x472792 (BFME2 0x472E84, ZH
// fillBorderShroudData: the level raised to at least ShroudAlpha, the texel of RW 0x47266B / BFME2 0x472D5D) and copies the cells at texel (1, 1); W3DShroud::init
// (RW 0x472480, BFME2 0x472B72) sizes the texture numCells + 2. DONOR (ZH W3DShaderManager ST_SHROUD_TEXTURE): world (0, 0) maps to texel 1's corner, the
// texture clamps. So everything outside the playable area fades to the border level (ShroudAlpha 0: black) over one cell and stays there: the map's border
// region and the ground beyond it are dark, as the far camera (the Max zoom-out) shows them. The texture's power-of-two padding (Validate_Texture_Size)
// holds the same border level, which the clamp already gives.
void GameWorld::set_shroud_fade(bool on)
{
	m_shroudFadeOn = on;
}

void GameWorld::refresh_shroud(bool force, double dtMs)
{
	if (!m_game)
	{
		return;
	}
	// SMOOTH-1 (merge with VIS-1): the local player's shroud from the presented snapshot's view, rebuilt when its version moved (the shroud manager is
	// the logic worker's: it is never read here)
	const std::shared_ptr<const LogicSnapshot> presented = m_game->presentedSnapshot();
	const ShroudView *view = presented ? presented->shroud.get() : nullptr;
	if (!view)
	{
		return;
	}
	// lane BIGBATTLE-1: not drawn (--no-shroud: the shaders' shroud_enabled is false and never read the texture), nothing to rebuild;
	// set_shroud_drawn rebuilds it (force) when the shroud is drawn again
	if (!m_shroudDrawn && !force)
	{
		return;
	}
	const bool changed = view->version != m_shroudVersionShown || view != m_shroudViewShown;
	if (!changed && !force && !m_shroudFade.fading())
	{
		return;
	}
	const ShroudView &sm = *view;
	const int nx = sm.countX, ny = sm.countY;
	if (nx <= 0 || ny <= 0)
	{
		return;
	}
	const VisionSettings &vs = m_game->visionSettings();
	const uint8_t border = (uint8_t)sm.displayLevel(CELLSHROUD_SHROUDED); // GlobalData ShroudAlpha
	// lane FOGFX-1 (FB-0061), CLIENT ONLY: the texels fade toward their cell's level as W3DShroud's interpolateFogLevels does (RW 0x472CF2, 0.255
	// levels per ms: GameClient/ShroudFade.h). A new view version sets the final levels (RW 0x472A96 from the display callback RW 0x444913); every
	// render frame steps the current ones and uploads them while any moves. INFERENCE: a forced rebuild (the load, a loaded game, the shroud drawn
	// again, a viewer change) lands on the final levels at once (retail's current levels start at 0 at W3DShroud::init: a fade in from black).
	if (changed || force)
	{
		m_shroudVersionShown = view->version;
		m_shroudViewShown = view;
		if (m_shroudFade.width() != nx || m_shroudFade.height() != ny)
		{
			m_shroudFade.reset(nx, ny, border);
		}
		for (int y = 0; y < ny; ++y)
		{
			for (int x = 0; x < nx; ++x)
			{
				const CellShroudStatus s = sm.localPlayer >= 0 ? sm.cellStatus(x, y) : CELLSHROUD_CLEAR;
				const uint8_t level = (uint8_t)sm.displayLevel(s);
				if (level != m_shroudFade.finalLevel(x, y))
				{
					m_shroudFade.setFinal(x, y, level, border);
				}
			}
		}
		if (force)
		{
			m_shroudFade.snap();
		}
	}
	bool moved = false;
	if (!m_shroudFadeOn)
	{
		moved = m_shroudFade.fading(); // a fade pending when it was turned off lands now, and is uploaded
		m_shroudFade.snap();
	}
	moved = (!force && m_shroudFade.step(dtMs)) || moved;
	if (!changed && !force && !moved)
	{
		return;
	}
	// lane ZOOM-1: the texture is the cells plus a one-texel border at the border level (see above)
	const int tw = nx + 2, th = ny + 2;
	// RW 0x47266B: the texel is the level packed into an A4R4G4B4 pixel (ShroudTexel.h), so the byte is the red nibble times 17 (the border and every cell)
	const ShroudTexel::Colour texelColour{ vs.shroudRed, vs.shroudGreen, vs.shroudBlue };
	// and the alpha nibble beside it, which only the client-only layer reads (W3DShaderKey::ObjectShroud)
	uint8_t texels[256][2];
	for (int level = 0; level < 256; ++level)
	{
		texels[level][0] = ShroudTexel::redByte((uint8_t)level, texelColour);
		texels[level][1] = ShroudTexel::alphaByte((uint8_t)level, texelColour);
	}
	const auto putTexel = [&texels](uint8_t *to, uint8_t level) {
		to[0] = texels[level][0];
		to[1] = texels[level][1];
	};
	PackedByteArray bytes;
	bytes.resize((int64_t)tw * th * 2);
	uint8_t *w = bytes.ptrw();
	for (int64_t i = 0; i < (int64_t)tw * th; ++i)
	{
		putTexel(w + i * 2, border);
	}
	const uint8_t *cur = m_shroudFade.currentLevels().data();
	for (int y = 0; y < ny; ++y)
	{
		uint8_t *row = w + ((size_t)(y + 1) * (size_t)tw + 1) * 2;
		for (int x = 0; x < nx; ++x)
		{
			putTexel(row + (size_t)x * 2, cur[(size_t)y * (size_t)nx + (size_t)x]);
		}
	}
	Ref<Image> img = Image::create_from_data(tw, th, false, Image::FORMAT_LA8, bytes);
	bool newTexture = false;
	if (m_shroudTexture.is_null() || m_shroudTexture->get_width() != tw || m_shroudTexture->get_height() != th)
	{
		m_shroudTexture = ImageTexture::create_from_image(img);
		newTexture = true;
	}
	else
	{
		m_shroudTexture->update(img);
	}
	// lane ZOOM-1: texel 0 is the border, one cell before the grid's origin
	const Vector2 origin(SimMath::subf32(sm.originX, sm.cellSize), SimMath::subf32(sm.originY, sm.cellSize));
	const Vector2 extent(SimMath::mulf32(sm.cellSize, (float)tw), SimMath::mulf32(sm.cellSize, (float)th)); // the audited file's float rule (client values)
	if (W3DInstancer *st = instancerOf(m_staticId)) // also without a terrain of this world's own (load_map's `terrain` option)
	{
		st->set_object_shroud_texels(m_shroudTexture, m_shroudDrawn ? Vector4(origin.x, origin.y, extent.x, extent.y) : Vector4());
	}
	Node *terrain = get_node_or_null(NodePath("Terrain"));
	if (!terrain)
	{
		return;
	}
	// (lane ZOOM-1: "Terrain" is the map's root: the standing water, the rivers and the roads under it take the same parameters; their shaders use them)
	// the colour is inside the texel's red channel (RW 0x47266B; the terrain effect reads only .r), so the shaders' multiplier stays white
	const Color color(1.0f, 1.0f, 1.0f);
	// lane VISUAL-2: the fogged light fraction, RW 0x46DFD0 / 0x46F533: (float) GlobalData + 0xBE9 (FogAlpha) / (float) + 0xBE8 (ClearAlpha); a ClearAlpha of 0
	// divides by zero as retail's divss does
	W3D_Set_Fogged_Light_Frac(SimMath::divf32((float)vs.fogAlpha, (float)vs.clearAlpha));
	// lane BIGBATTLE-1: the materials keep what they were given and the texture above is updated in place, so the terrain's materials are
	// visited only when a parameter's value changes (a new texture, the grid, the colour, shroud_enabled) or on force (the load, set_shroud_drawn). Walking
	// the tree and setting five parameters on every material after each change of the shroud cost about 4 ms per logic frame in a big battle. The terrain's
	// materials are made once, by the load's build_map
	if (!force && !newTexture && m_shroudParamsSet && origin == m_shroudParamOrigin && extent == m_shroudParamExtent && color == m_shroudParamColor &&
		m_shroudDrawn == m_shroudParamEnabled)
	{
		return;
	}
	m_shroudParamsSet = true;
	m_shroudParamOrigin = origin;
	m_shroudParamExtent = extent;
	m_shroudParamColor = color;
	m_shroudParamEnabled = m_shroudDrawn;
	std::vector<Node *> stack{ terrain };
	while (!stack.empty())
	{
		Node *n = stack.back();
		stack.pop_back();
		for (int64_t i = 0; i < n->get_child_count(); ++i)
		{
			stack.push_back(n->get_child((int)i));
		}
		GeometryInstance3D *g = Object::cast_to<GeometryInstance3D>(n);
		if (!g)
		{
			continue;
		}
		std::vector<Ref<ShaderMaterial>> mats;
		if (Ref<ShaderMaterial> m = g->get_material_override(); m.is_valid())
		{
			mats.push_back(m);
		}
		if (MeshInstance3D *mi = Object::cast_to<MeshInstance3D>(n))
		{
			if (mi->get_mesh().is_valid())
			{
				for (int32_t s = 0; s < mi->get_mesh()->get_surface_count(); ++s)
				{
					Ref<ShaderMaterial> m = mi->get_active_material(s);
					if (m.is_valid())
					{
						mats.push_back(m);
					}
				}
			}
		}
		for (Ref<ShaderMaterial> &m : mats)
		{
			m->set_shader_parameter("shroud_tex", m_shroudTexture);
			m->set_shader_parameter("shroud_origin", origin);
			m->set_shader_parameter("shroud_extent", extent);
			m->set_shader_parameter("shroud_color", color);
			m->set_shader_parameter("shroud_enabled", m_shroudDrawn);
		}
	}
}

Array GameWorld::get_ai_report() const
{
	Array out;
	if (!m_game)
	{
		return out;
	}
	GameLogic &logic = m_game->logic();
	for (const auto &g : logic.skirmishAI().groups())
	{
		for (const auto &kv : g->players)
		{
			const AISkirmishPlayer &ai = *kv.second;
			const AISkirmishPlayer *owner = ai.brain.chooser ? &ai : ai.groupFirst;
			for (const AITactic &t : ai.brain.tactics)
			{
				Dictionary d;
				d["player"] = ai.playerIndex;
				d["kind"] = String(t.kind.c_str());
				d["started"] = t.started;
				d["step"] = t.step;
				d["step2"] = t.step2;
				Array teams;
				for (const AITacticTeam &team : t.teams)
				{
					Dictionary td;
					td["index"] = team.index;
					td["handed_over"] = team.handedOver;
					td["idle_frames"] = team.idleFrames;
					Array members;
					for (::ObjectID id : team.members)
					{
						members.append((int64_t)id);
					}
					td["members"] = members;
					teams.append(td);
				}
				d["teams"] = teams;
				Array wps;
				for (const Coord3D &c : t.waypoints)
				{
					wps.append(Vector2(c.x, c.y));
				}
				d["waypoints"] = wps;
				const AITarget *tg = owner && !t.targetless && t.targetIndex >= 0 && t.targetIndex < (int)owner->brain.targets.size() ? &owner->brain.targets[(size_t)t.targetIndex] : nullptr;
				d["has_target"] = tg != nullptr;
				if (tg)
				{
					d["target"] = Vector2(tg->position.x, tg->position.y);
				}
				out.append(d);
			}
		}
	}
	return out;
}

Dictionary GameWorld::get_shroud_report() const
{
	Dictionary d;
	d["ok"] = false;
	if (!m_game)
	{
		return d;
	}
	ShroudManager &sm = m_game->shroud();
	const Player *local = m_game->logic().players().getLocalPlayer();
	const int me = local ? local->getPlayerIndex() : -1;
	int64_t clear = 0, fogged = 0, shrouded = 0;
	for (int y = 0; y < sm.cellCountY(); ++y)
	{
		for (int x = 0; x < sm.cellCountX(); ++x)
		{
			const CellShroudStatus s = sm.getCellStatus(me, x, y);
			clear += s == CELLSHROUD_CLEAR ? 1 : 0;
			fogged += s == CELLSHROUD_FOGGED ? 1 : 0;
			shrouded += s == CELLSHROUD_SHROUDED ? 1 : 0;
		}
	}
	int64_t hidden = 0;
	for (const ::Object *o = m_game->logic().getFirstObject(); o; o = o->getNextObject())
	{
		hidden += (me >= 0 && sm.peekObjectStatus(*o, me) == OBJECTSHROUD_SHROUDED) ? 1 : 0;
	}
	d["ok"] = true;
	d["cells_x"] = sm.cellCountX();
	d["cells_y"] = sm.cellCountY();
	d["cell_size"] = sm.cellSize();
	d["local_player"] = me;
	d["clear"] = clear;
	d["fogged"] = fogged;
	d["shrouded"] = shrouded;
	d["hidden_objects"] = hidden;
	d["use_shroud"] = m_game->visionSettings().useShroud;
	d["pending_unlooks"] = (int64_t)sm.pendingUnlooks();
	d["looks"] = (int64_t)sm.stats().looks;
	return d;
}

int64_t GameWorld::get_shroud_status_at(double x, double y) const
{
	if (!m_game || !m_game->logic().players().getLocalPlayer())
	{
		return -1;
	}
	return (int64_t)m_game->shroud().getStatusAt(m_game->logic().players().getLocalPlayer()->getPlayerIndex(), (float)x, (float)y);
}

int64_t GameWorld::get_object_shroud_status(int64_t objectId) const
{
	if (!m_game || !m_game->logic().players().getLocalPlayer())
	{
		return -1;
	}
	const ::Object *o = m_game->logic().findObjectByID((::ObjectID)objectId);
	if (!o)
	{
		return -1;
	}
	return (int64_t)m_game->shroud().clientObjectStatus(*o, m_game->logic().players().getLocalPlayer()->getPlayerIndex());
}

void GameWorld::set_shroud_drawn(bool on)
{
	m_shroudDrawn = on;
	if (m_game)
	{
		m_game->shroud().setDisplayed(on);
	}
	refresh_shroud(true);
	refresh_views(0.0);
}

PackedByteArray GameWorld::get_shroud_cells() const
{
	PackedByteArray out;
	if (!m_game || !m_game->logic().players().getLocalPlayer())
	{
		return out;
	}
	ShroudManager &sm = m_game->shroud();
	const int me = m_game->logic().players().getLocalPlayer()->getPlayerIndex();
	out.resize((int64_t)sm.cellCountX() * sm.cellCountY());
	for (int y = 0; y < sm.cellCountY(); ++y)
	{
		for (int x = 0; x < sm.cellCountX(); ++x)
		{
			out.set((int64_t)y * sm.cellCountX() + x, (uint8_t)sm.getCellStatus(me, x, y));
		}
	}
	return out;
}

// lane FX-2: a select message and MSG_DO_ATTACK_OBJECT of the first object's controlling player (the lockstep command path, like order_stop)
Dictionary GameWorld::order_attack(const Array &ids, int64_t target)
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	Dictionary r;
	r["ok"] = false;
	if (!m_game)
	{
		r["error"] = "no game loaded";
		return r;
	}
	const ::Object *victim = m_game->logic().findObjectByID((::ObjectID)target);
	if (!victim || victim->isDestroyed())
	{
		r["error"] = "no target object";
		return r;
	}
	std::vector<::ObjectID> objects;
	int player = -1;
	for (int64_t i = 0; i < ids.size(); ++i)
	{
		const ::Object *o = m_game->logic().findObjectByID((::ObjectID)(int64_t)ids[i]);
		if (!o || o->isDestroyed() || !o->getAIUpdateInterface())
		{
			continue;
		}
		objects.push_back(o->getID());
		if (player < 0 && o->getControllingPlayer())
		{
			player = o->getControllingPlayer()->getPlayerIndex();
		}
	}
	if (objects.empty() || player < 0)
	{
		r["error"] = "no object with an AI and an owner among the ids";
		return r;
	}
	::GameMessage sel(MSG_CREATE_SELECTED_GROUP, player);
	sel.appendBooleanArgument(true);
	for (::ObjectID id : objects)
	{
		sel.appendObjectIDArgument(id);
	}
	m_game->commands().append(sel);
	::GameMessage attack(MSG_DO_ATTACK_OBJECT, player);
	attack.appendObjectIDArgument(victim->getID());
	m_game->commands().append(attack);
	r["ok"] = true;
	r["player"] = (int64_t)player;
	r["objects"] = (int64_t)objects.size();
	return r;
}

// lane FX-2
void GameWorld::set_texture_reduction(int64_t reduction)
{
	W3DMaterialFactory::Set_Texture_Reduction((int)reduction);
}

int64_t GameWorld::get_texture_reduction()
{
	return W3DMaterialFactory::Get_Texture_Reduction();
}

void GameWorld::set_detail_tiers(bool use_terrain_normal_map, int64_t terrain_lod, int64_t shader_lod, bool shader_material_replacement, bool show_props)
{
	s_detailTiers.lod.useTerrainNormalMap = use_terrain_normal_map;
	s_detailTiers.lod.terrainLOD = (int)terrain_lod;
	s_detailTiers.lod.shaderLOD = (int)shader_lod;
	s_detailTiers.shaderMaterialReplacement = shader_material_replacement;
	s_detailTiers.showProps = show_props;
}

Dictionary GameWorld::detailTiersDictionary(const DetailTiers &tiers)
{
	Dictionary d;
	d["use_terrain_normal_map"] = tiers.lod.useTerrainNormalMap;
	d["terrain_lod"] = tiers.lod.terrainLOD;
	d["shader_lod"] = tiers.lod.shaderLOD;
	d["shader_material_replacement"] = tiers.shaderMaterialReplacement;
	d["show_props"] = tiers.showProps;
	return d;
}

Dictionary GameWorld::get_detail_tiers()
{
	return detailTiersDictionary(s_detailTiers);
}

bool GameWorld::propHidden(int drawKind) const
{
	return drawKind == W3D_DRAWKIND_PROP && !m_detailTiers.showProps;
}

Node3D *GameWorld::get_fx_player() const
{
	return m_fxPlayer;
}

// lane WEATHER-1: the map's weather (GodotWeather) once the terrain and the effect player are in place. A failure leaves the game without weather and
// is reported under weather_errors (never a silent default), not counted as a failure of the start, as the terrain's errors are: a map plays without
// its weather (a game whose data the weather port does not read, BFME1's, still starts)
void GameWorld::loadWeather(const String &map_name, Dictionary &report)
{
	m_weather.reset();
	W3D_Set_Sway_Scale(1.0); // lane WEATHERFX-1: a new game starts with the retail sway
	if (!m_game || !m_fs.is_valid() || !m_fs->archive_fs())
	{
		return;
	}
	const LoadedMap &map = m_game->map();
	if (!map.hasHeightMap)
	{
		report["weather_errors"] = Array::make("weather: the map has no height map");
		return;
	}
	Node3D *terrainRoot = Object::cast_to<Node3D>(find_child("Terrain", false, false));
	std::unique_ptr<GodotWeather> w(new GodotWeather());
	std::string error;
	if (!w->load(this, *m_fs->archive_fs(), MapClassification::mapDirectory(toNative(map_name), m_game->report().mapsFolder), map.heightMap, map.chunks.hasGlobalLighting ? &map.chunks.lighting : nullptr,
			m_fxPlayer, terrainRoot, RandomAlgorithm::RotWK_GameDat_LCG,
			[world = m_world.get()](const std::string &n) { return world && world->audioEventExists(n); }, m_detailTiers.lod, &error))
	{
		report["weather_errors"] = Array::make(toGodot("weather: " + error));
		return;
	}
	m_weather = std::move(w);
	report["weather"] = m_weather->report();
}

Dictionary GameWorld::get_weather_report() const
{
	return m_weather ? m_weather->report() : Dictionary();
}

Dictionary GameWorld::get_weather_fx_state() const
{
	if (!m_weather) return {};
	Dictionary state = m_weather->fxState();
	state["front"] = m_weather->front;
	state["winter_terrain"] = m_streakWeather != 0;
	return state;
}

void GameWorld::set_storm_front(Vector3 axis, Vector3 clock, double shade, double sound)
{
	if (m_weather)
	{
		m_weather->frontShade = static_cast<float>(shade);
		if (sound >= 0 && current_profile() == SimulationProfile::Uber)
			m_weather->mixSound(static_cast<float>(sound));
		else
			m_weather->clearSound();
		m_weather->snowAxis = axis;
		m_weather->snowClock = clock;
	}
}

void GameWorld::set_weather_replacement(String owner, String system)
{
	if (m_liveFX && current_profile() == SimulationProfile::Uber)
		m_liveFX->setWeatherReplacement(owner.utf8().get_data(), system.utf8().get_data());
}

void GameWorld::set_weather_fx_cover(double amount)
{
	if (m_weather) m_weather->setBlizzardCover(static_cast<float>(std::clamp(amount, 0.0, 1.0)));
}

void GameWorld::set_weather_fx_sway(double scale)
{
	W3D_Set_Sway_Scale(scale); // the drawn offsets (GodotW3DMaterial: rendering)
}

double GameWorld::get_weather_fx_ground(double x, double y) const
{
	return m_weather ? m_weather->groundHeight(x, y) : 0.0;
}

void GameWorld::set_effects_lod(int64_t lod)
{
	m_effectsLod = lod;
	if (GlowPostEffectHost *host = Object::cast_to<GlowPostEffectHost>(ObjectDB::get_instance(m_glowHost)))
	{
		host->set_effects_lod(lod);
	}
}

Node3D *GameWorld::get_glow_host() const
{
	return Object::cast_to<GlowPostEffectHost>(ObjectDB::get_instance(m_glowHost));
}

Dictionary GameWorld::get_fx_report() const
{
	Dictionary d;
	d["ok"] = m_fxPlayer != nullptr && m_fxSetupErrors.is_empty();
	d["setup_errors"] = m_fxSetupErrors;
	if (m_liveFX)
	{
		const LiveFX::Stats &st = m_liveFX->stats();
		Dictionary played;
		for (const auto &kv : st.played)
		{
			played[toGodot(kv.first)] = (int64_t)kv.second;
		}
		Dictionary skipped;
		for (const auto &kv : st.skipped)
		{
			skipped[toGodot(kv.first)] = (int64_t)kv.second;
		}
		Array missingLists, missingSystems;
		for (const std::string &n : st.missingFXLists)
		{
			missingLists.push_back(toGodot(n));
		}
		for (const std::string &n : st.unresolvedParticleSystems)
		{
			missingSystems.push_back(toGodot(n));
		}
		d["played"] = played;
		d["skipped"] = skipped;
		d["missing_fx_lists"] = missingLists;
		Array laserErrors;
		for (const std::string &n : st.laserErrors)
		{
			laserErrors.push_back(toGodot(n));
		}
		d["laser_errors"] = laserErrors;
		d["unresolved_particle_systems"] = missingSystems; // lane FX-3: names retail also resolves to NULL (RW 0x73AECB): not played, as in retail
		d["fire_fx_at_bone"] = (int64_t)st.fireFXAtBone;
		d["fire_fx_on_object"] = (int64_t)st.fireFXOnObject;
		d["attached_live"] = (int64_t)st.attachedLive;
		d["attached_created"] = (int64_t)st.attachedCreated;
		d["attached_destroyed"] = (int64_t)st.attachedDestroyed;
		d["bone_misses"] = (int64_t)st.boneMisses;
		Array bones;
		for (const std::string &n : st.missingBones)
		{
			bones.push_back(toGodot(n));
		}
		d["missing_bones"] = bones;
		d["sounds"] = (int64_t)st.sounds;
	}
	if (m_game)
	{
		Dictionary logic;
		for (const auto &kv : m_game->logic().fxEvents().perSite())
		{
			logic[toGodot(kv.first)] = (int64_t)kv.second;
		}
		d["logic_events"] = logic;
	}
	Array stops;
	for (const std::string &line : LiveFX::stops())
	{
		stops.push_back(toGodot(line));
	}
	for (const std::string &line : visual2StopLines()) // lane VISUAL-2 (S-4970 .. S-4974)
	{
		stops.push_back(toGodot(line));
	}
	if (m_fxPlayer)
	{
		// lane RENDER-3: the renderer's own stops (S-198 fog / sorting, S-831 the gamma-space compositing remainder) reach the live report
		const PackedStringArray rendererStops = m_fxPlayer->get_unverified();
		for (int64_t i = 0; i < rendererStops.size(); ++i)
		{
			stops.push_back(rendererStops[i]);
		}
	}
	d["stops"] = stops;
	if (m_fxPlayer && m_fxPlayer->playback())
	{
		d["particles"] = m_fxPlayer->get_stats();
		// lane FEAT-BLDFX-1: the client effect state (scorches RW 0x5E0045, dynamic decals RW 0x5E05AB, light pulses RW 0x5DFAA3, camera shakers RW 0x5DFE90; the bodies are DONOR BFME2 0x67EA3 / 0x10C785 / 0x6DE3D / 0x65DAD)
		const FXPlayback &playback = *m_fxPlayer->playback();
		Dictionary scorches;
		scorches["count"] = (int64_t)playback.scorches().entries().size();
		scorches["additions"] = (int64_t)playback.scorches().additions();
		scorches["duplicates"] = (int64_t)playback.scorches().duplicates();
		scorches["evictions"] = (int64_t)playback.scorches().evictions();
		d["scorches"] = scorches;
		Dictionary decals;
		decals["count"] = (int64_t)playback.decals().size();
		d["decals"] = decals;
		Dictionary lights;
		lights["active"] = (int64_t)playback.lightPulses().enabledCount();
		lights["additions"] = (int64_t)playback.lightPulses().additions();
		lights["refused_range"] = (int64_t)playback.lightPulses().refusedRange();
		lights["overflow"] = (int64_t)playback.lightPulses().overflow();
		d["light_pulses"] = lights;
	}
	return d;
}

// ---- lane END-1: the end of the game ----------------------------------------------------------------------------------------------------------------

// lane END-2: TheGameLogic + 0x110 / + 0x114 as QuitMenu.apt reads them. A network game here starts through the skirmish path (the economy's mode may say 2);
// retail starts a LAN game with MSG_NEW_GAME whose kind is 1 (RW 0x648EED) and so mode 1 (RW 0x779CC9): a network session answers mode 1, kind 1
// lane PLAY-1: the live game PlayerTribute.apt's tribute page reads and sends to (GameClient/GUI/TributeInfo.h; the status rows are HUD-5's PlayerStatusInfo; the screen's facts are cited in AptSimpleScreens.h)
class GameWorldTribute : public TributeSource
{
public:
	explicit GameWorldTribute(GameWorld &w) : m_w(w) {}
	int rowLimit() const override
	{
		const int capacity = m_w.m_start ? m_w.m_start->message.game.mapStartCount : LEGACY_MAX_SLOTS;
		return capacity > LEGACY_MAX_SLOTS ? capacity : TributeSource::rowLimit();
	}
	bool localActive() const override
	{
		if (!m_w.m_game)
		{
			return false;
		}
		const ::Player *local = m_w.m_game->logic().players().getLocalPlayer();
		return local && !local->isObserver() && !local->isDefeated(); // RW 0x6AAC52: + 0x35A and + 0x754 clear
	}
	bool transferAllowed() const override
	{
		if (!m_w.m_game)
		{
			return false;
		}
		GameLogic &logic = m_w.m_game->logic();
		const unsigned minutes = (unsigned)logic.economy().settings().numMinutesBeforePlayersCanTransferMoney;
		return logic.getFrame() >= minutes * (unsigned)LOGICFRAMES_PER_SECOND * 60u; // RW 0x626087
	}
	std::vector<TributePlayerRow> tributePlayers() override
	{
		// RW 0x914B54: the local player, then every other active player the local one counts as ALLIES (RW 0x6ACEAF == 2), at most 7 rows
		std::vector<TributePlayerRow> out;
		if (!m_w.m_game)
		{
			return out;
		}
		GameLogic &logic = m_w.m_game->logic();
		const ::Player *local = logic.players().getLocalPlayer();
		if (!local)
		{
			return out;
		}
		auto row = [](const ::Player &p, bool isLocal) {
			TributePlayerRow r;
			r.playerIndex = p.getPlayerIndex();
			r.name = p.getPlayerDisplayName();
			r.cash = p.getMoney()->countMoney();
			r.local = isLocal;
			r.active = !p.isObserver() && !p.isDefeated();
			r.color = p.getPlayerColor();
			return r;
		};
		out.push_back(row(*local, true));
		for (int i = 0; i < logic.players().getPlayerCount() && out.size() < (size_t)rowLimit(); ++i)
		{
			const ::Player *p = logic.players().getNthPlayer(i);
			if (!p || p == local || p->isObserver() || p->isDefeated() || local->getRelationship(p) != ALLIES)
			{
				continue;
			}
			out.push_back(row(*p, false));
		}
		return out;
	}
	void send(int fromIndex, int toIndex, std::uint32_t amount) override
	{
		if (!m_w.m_game)
		{
			return;
		}
		// RW 0x914DD6: TheMessageStream -> the command list (the HUD's orders take the same path; a network game sends it on the lockstep)
		GameMessage m(MSG_GIVE_MONEY, fromIndex);
		m.appendIntegerArgument(fromIndex);
		m.appendIntegerArgument(toIndex);
		m.appendIntegerArgument((int)amount);
		m_w.m_game->commands().append(m); // (waits for the logic worker: a completed frame)
	}

private:
	GameWorld &m_w;
};

TributeSource *GameWorld::tribute_source()
{
	if (!m_tribute)
	{
		m_tribute = std::make_unique<GameWorldTribute>(*this);
	}
	return m_tribute.get();
}

Dictionary GameWorld::get_quit_menu_context()
{
	Dictionary d;
	d["in_game"] = m_game != nullptr;
	if (!m_game)
	{
		return d;
	}
	GameLogic &logic = m_game->logic();
	d["mode"] = m_netSession ? 1 : logic.economy().context().gameMode;
	d["kind"] = m_netSession ? 1 : logic.economy().context().gameKind;
	d["replay"] = false; // replays are not played back by this host
	const ::Player *local = logic.players().getLocalPlayer();
	d["local_defeated"] = local && local->isDefeated(); // Player + 0x754 (RW 0x6AAC4B)
	d["allied_victory"] = logic.victory().localAlliedVictory(); // vslot 0x48 (RW 0x921891)
	d["sandbox"] = logic.economy().context().sandbox;          // lane GAMEMODES-1: TheGameInfo vslot 0x50, isSandbox (RW 0x800C8F; Exit's test RW 0x625E5E)
	return d;
}

// lane HUD-5: the live facts of the Status page's rows (GUI/PlayerStatusInfo.h: RW 0x9151C3 / 0x915BF6). defeated: the const victory query (retail's vslot 0x40
// counts its true answers, a hashed counter: the client asks the query that changes nothing); connected: a network game's peers are taken as connected (the
// disconnect state of a peer, TheNetwork vslot 0xCC, is not read here: S-1953)
Dictionary GameWorld::get_player_status_state()
{
	Dictionary d;
	d["ok"] = false;
	if (!m_game || !m_start)
	{
		return d;
	}
	GameLogic &logic = m_game->logic();
	const SkirmishGameInfo &game = m_start->message.game;
	d["game"] = newGameToDictionary(m_start->message);
	Array orig, slots;
	const LiveGame::Report report = m_game->report();
	for (int i = 0; i < MAX_SLOTS; ++i)
	{
		Dictionary o;
		o["template"] = game.slots[i].origPlayerTemplate;
		o["color"] = game.slots[i].origColor;
		orig.push_back(o);
		Dictionary sl;
		const ::Player *p = (size_t)i < report.startSlotPlayers.size() && !report.startSlotPlayers[(size_t)i].empty()
			? logic.players().findPlayerWithName(report.startSlotPlayers[(size_t)i]) : nullptr;
		sl["has_player"] = p != nullptr;
		sl["defeated"] = p ? logic.victory().wouldBeDefeated(p) : false;
		sl["observer"] = p ? p->isObserver() : false;
		sl["connected"] = true;
		slots.push_back(sl);
	}
	// lane PLATFORMICON-1: each slot's system (PlatformKind 0 .. 3: display data from the LAN lobby / the online START, none in single player)
	Array platforms;
	for (int i = 0; i < MAX_SLOTS; ++i)
	{
		platforms.push_back(m_netStarted && m_netSession ? (int64_t)m_netStart.game.game.slots[i].platform : (int64_t)PlatformKind::None);
	}
	d["platforms"] = platforms;
	d["orig"] = orig;
	d["slots"] = slots;
	d["local_slot"] = m_start->localSlot;
	d["network"] = m_netSession != nullptr;
	d["mode"] = m_netSession ? 1 : logic.economy().context().gameMode;
	d["show_random_template"] = m_game->visionSettings().showRandomPlayerTemplate;
	d["show_random_color"] = m_game->visionSettings().showRandomColor;
	d["ok"] = true;
	return d;
}

Dictionary GameWorld::self_destruct(bool transfer)
{
	Dictionary r;
	r["ok"] = false;
	if (!m_game)
	{
		r["error"] = "no game";
		return r;
	}
	GameLogic &logic = m_game->logic();
	const ::Player *local = logic.players().getLocalPlayer();
	const int player = m_netSession ? m_netPlayer : (local ? local->getPlayerIndex() : -1);
	if (player < 0)
	{
		r["error"] = "no local player";
		return r;
	}
	// RW 0x9218A4 / 0x921A2F: TheMessageStream->appendMessage(MSG_SELF_DESTRUCT) + appendBooleanArgument; the network game carries it in the frame's commands
	GameMessage m(MSG_SELF_DESTRUCT, player);
	m.appendBooleanArgument(transfer);
	m_game->commands().append(m);
	r["ok"] = true;
	r["player"] = player;
	r["transfer"] = transfer;
	return r;
}

void GameWorld::startEndGame()
{
	m_endGameErrors.clear();
	m_endGameRequests.clear();
	m_endGameFrame = 0;
	m_endGame.reset(new EndGameController());
	GameLogic &logic = m_game->logic();
	m_endGame->start(logic.economy().context().gameMode, logic.economy().context().gameKind);
	const ::Player *local = logic.players().getLocalPlayer();
	// lane SCRIPT-1: when the logic's ScriptEngine runs the side libraries the end sequence takes their VICTORY / DEFEAT from the logic (EndGameView)
	if (local && !local->isObserver() && !local->isSkirmishAI() && !m_game->mapScriptsRunning())
	{
		// RW 0x731C69: a human side's script library is "Multiplayer_Human" (the binary's string)
		std::string error;
		if (m_endGame->scripts().load(*m_fs->archive_fs(), "Multiplayer_Human", &error))
		{
			m_endGame->setScriptsLoaded(true);
		}
		else
		{
			m_endGameErrors.push_back("end game: the human script library: " + error);
		}
	}
}

void GameWorld::updateEndGame()
{
	if (!m_endGame || !m_game)
	{
		return;
	}
	const std::shared_ptr<const LogicSnapshot> snap = m_game->presentedSnapshot();
	const EndGameView *view = nullptr;
	if (snap && snap->endGame && snap->frame != m_endGameFrame)
	{
		m_endGameFrame = snap->frame;
		view = snap->endGame.get();
	}
	m_endGame->update(view, m_endGameFrame, nowMs());
	for (EndGameRequest &r : m_endGame->takeRequests())
	{
		if (r.kind == EndGameRequest::EVA)
		{
			EndGameController::playEva(r.eva); // TheEva RW 0x5DD9EE with the predefined event (6 AllyDefeated, 7 EnemyDefeated)
		}
		m_endGameRequests.push_back(std::move(r));
	}
}

int GameWorld::hud_end_game_timer() const
{
	return m_endGame ? m_endGame->endGameTimer() : -1;
}

Dictionary GameWorld::get_end_game_state() const
{
	Dictionary d;
	d["ok"] = m_endGame != nullptr;
	if (!m_endGame || !m_game)
	{
		return d;
	}
	d["showing"] = m_endGame->endGameShowing();
	d["shown"] = m_endGame->endGameShown();
	d["victory_screen"] = m_endGame->victoryScreen();
	d["hidden"] = m_endGame->hidden();
	d["fade_to_score"] = m_endGame->fadeToScore();
	d["end_timer"] = m_endGame->endGameTimer(); // -1 not started, > 0 counting, 0 ran out (WOTR2 milestone 6: a War of the Ring battle was decided)
	d["scripts_loaded"] = m_endGame->scriptsLoaded();
	d["scripts"] = (int64_t)m_endGame->scripts().scriptCount();
	d["scripts_run"] = (int64_t)m_endGame->scripts().scriptsRun();
	Dictionary unported;
	for (const auto &kv : m_endGame->scripts().unported())
	{
		unported[toGodot(kv.first)] = (int64_t)kv.second;
	}
	d["scripts_unported"] = unported;
	Array stops;
	for (const std::string &l : EndGameController::stopLines())
	{
		stops.push_back(toGodot(l));
	}
	d["stops"] = stops;
	const std::shared_ptr<const LogicSnapshot> snap = m_game->presentedSnapshot();
	if (snap && snap->endGame)
	{
		const EndGameView &v = *snap->endGame;
		d["frame"] = (int64_t)snap->frame;
		d["single_alliance"] = v.singleAllianceRemaining;
		d["end_frame"] = (int64_t)v.endFrame;
		d["allied_victory"] = v.alliedVictory;
		d["allied_defeat"] = v.alliedDefeat;
		d["player_defeat"] = v.playerOnlyDefeat;
		d["local_player"] = v.localPlayerIndex;
		d["events"] = (int64_t)v.events.size();
	}
	return d;
}

Array GameWorld::take_end_game_requests()
{
	static const char *const kinds[] = { "show_end_game", "hide_end_game", "message", "eva", "transition", "clear_game_data" };
	Array out;
	for (const EndGameRequest &r : m_endGameRequests)
	{
		Dictionary d;
		d["kind"] = kinds[r.kind];
		d["text"] = toGodot(r.text);
		d["name"] = String::utf8(r.name.c_str());
		d["evil"] = r.evil;
		d["sound"] = toGodot(r.sound);
		d["cheer"] = toGodot(r.cheer);
		d["eva"] = r.eva;
		if (r.kind == EndGameRequest::EVA)
		{
			d["eva_name"] = toGodot(EndGameController::evaName(r.eva));
		}
		out.push_back(d);
	}
	m_endGameRequests.clear();
	return out;
}

// lane ONLINEHUB-1: the game's record as far as the engine knows it (GameClient/GameRecords.h: the host adds the id, the kind, the mode and the clock
// times): the map, the game's own duration (logic frames / 5), every occupied slot's player (its name, the faction it played: the PlayerTemplate of
// the slot's player, the team: a slot without one has its own, human or computer) and the winning team (the team of the players the score screen
// calls victorious; -1 when there are none or they are not one team). Empty when the local side was an observer or the game had no start message
Dictionary GameWorld::gameRecordBase(GameLogic &logic, const std::vector<int> &slotPlayers) const
{
	Dictionary r;
	if (m_recordLocalSlot < 0 || m_recordLocalSlot >= MAX_SLOTS || m_scoreScreen.localIsObserver)
	{
		return r;
	}
	const SkirmishGameInfo &g = m_recordMessage.game;
	std::vector<GameRecord::Player> players;
	std::vector<int> results;
	for (int s = 0; s < MAX_SLOTS; ++s)
	{
		const SkirmishGameSlot &slot = g.slots[s];
		if (!slot.isOccupied() || slot.playerTemplate == PLAYERTEMPLATE_OBSERVER)
		{
			continue;
		}
		GameRecord::Player p;
		p.slot = s;
		p.nick = OnlineLobbyClient::utf16ToUtf8(slot.name);
		p.team = slot.teamNumber;
		p.human = slot.state == SLOT_PLAYER;
		const int index = s < (int)slotPlayers.size() ? slotPlayers[(std::size_t)s] : -1;
		const ::Player *pl = index >= 0 ? logic.players().getNthPlayer(index) : nullptr;
		p.faction = pl && pl->getPlayerTemplate() ? pl->getPlayerTemplate()->getName() : std::string();
		if (p.faction.empty() && m_world)
		{
			// a slot whose player the logic no longer names (it left before the end): the start message's resolved template
			const PlayerTemplate *t = m_world->playerTemplates().getNthPlayerTemplate(slot.playerTemplate);
			p.faction = t ? t->getName() : std::string("Unknown");
		}
		int result = 3;
		for (const ScoreScreenData::Entry &e : m_scoreScreen.entries)
		{
			result = e.playerIndex == index ? e.result : result;
		}
		players.push_back(p);
		results.push_back(result);
	}
	GameRecords::normaliseTeams(players);
	int winner = -1;
	bool split = false;
	for (std::size_t i = 0; i < players.size(); ++i)
	{
		if (results[i] == 0)
		{
			split = split || (winner >= 0 && winner != players[i].team);
			winner = players[i].team;
		}
	}
	Array list;
	for (const GameRecord::Player &p : players)
	{
		Dictionary d;
		d["slot"] = p.slot;
		d["nick"] = String::utf8(p.nick.c_str());
		d["faction"] = toGodot(p.faction);
		d["team"] = p.team;
		d["human"] = p.human;
		list.push_back(d);
	}
	r["v"] = 1;
	r["map"] = toGodot(g.mapName);
	r["duration_s"] = (int64_t)(logic.getFrame() / 5);
	r["players"] = list;
	r["me"] = m_recordLocalSlot;
	r["winner_team"] = split ? -1 : winner;
	if (g.cheatModeOn())
	{
		r["cheat_mode"] = true; // lane CHEAT-1: kept, never counted nor reported (GameClient/GameRecords.h)
	}
	return r;
}

bool GameWorld::is_model_fog_enabled() const
{
	return W3D_Fog_Enabled();
}

Dictionary GameWorld::clear_game_data(bool show_score_screen, const Callable &restartFrame)
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	Dictionary out;
	out["ok"] = false;
	if (!m_game)
	{
		out["error"] = "no game";
		return out;
	}
	m_scoreScreen = ScoreScreenData();
	if (show_score_screen)
	{
		// RW 0x927898: the screen's type by the game mode (2 skirmish, 3 LAN, 4 Internet); the players by game slot (RW 0x9275EC)
		m_game->drainFrames();
		GameLogic &logic = m_game->logic(); // waits for the worker: a completed frame
		const int mode = logic.economy().context().gameMode;
		const int type = ScoreScreenData::typeFor(mode, m_netSession != nullptr); // a LAN game: the session says so (the logic's mode may be the skirmish's)
		std::vector<int> slotPlayers;
		for (const std::string &name : m_game->report().startSlotPlayers) // the slots in order (GameSlot + 0x34 -> the player of that name, RW 0x9275EC)
		{
			const ::Player *sp = name.empty() ? nullptr : logic.players().findPlayerWithName(name);
			slotPlayers.push_back(sp ? sp->getPlayerIndex() : -1);
		}
		if (slotPlayers.empty() && !m_campaignStart.campaign.empty())
		{
			// lane CAMPSAVE-1 (stop S-4902, INFERENCE): a campaign game starts from no game slots (the map's own sides); its score screen lists the local
			// player, as retail's campaign game info holds the local player's slot only
			if (const ::Player *local = logic.players().getLocalPlayer())
			{
				slotPlayers.push_back(local->getPlayerIndex());
			}
		}
		const std::vector<int> disconnected = m_netSession ? m_netSession->disconnectedPlayerIndices() : std::vector<int>(); // RW 0x90313E
		m_scoreScreen = ScoreScreenData::build(logic, type, slotPlayers, disconnected);
		m_scoreScreen.replayPlayback = m_replayPlayback != nullptr;
		if (type == 2 && m_saveLoad && m_saveLoad->state() == CommandLogLoad::State::Ready && m_pendingSave &&
			m_pendingSave->header.savePoint == 0 && m_start && !m_start->observer)
		{
			m_scoreScreen.loadedSkirmishHonors =
				SkirmishHonorsGame::fromStart(m_start->message.game, m_start->localSlot, m_start->mapPlayerCount);
		}
		// lane PLATFORMICON-1: each human's system, from the network game's start (display data; none in single player)
		if (m_netStarted && m_netSession)
		{
			for (std::size_t slot = 0; slot < slotPlayers.size() && slot < (std::size_t)MAX_SLOTS; ++slot)
			{
				for (ScoreScreenData::Entry &e : m_scoreScreen.entries)
				{
					if (slotPlayers[slot] >= 0 && e.playerIndex == slotPlayers[slot] && m_netStart.game.game.slots[slot].isHuman())
					{
						e.platform = m_netStart.game.game.slots[slot].platform;
					}
				}
			}
		}
		Dictionary sd;
		sd["type"] = m_scoreScreen.type;
		sd["frames"] = (int64_t)m_scoreScreen.frames;
		sd["local_is_observer"] = m_scoreScreen.localIsObserver;
		Array entries;
		for (const ScoreScreenData::Entry &e : m_scoreScreen.entries)
		{
			Dictionary ed;
			ed["player"] = e.playerIndex;
			ed["name"] = String::utf8(e.name.c_str());
			ed["color"] = (int64_t)e.color;
			ed["side"] = toGodot(e.side);
			ed["result"] = e.result;
			ed["local"] = e.local;
			ed["score"] = e.score;
			ed["samples"] = (int64_t)e.perFrame.size();
			ed["units_built"] = e.unitsBuilt;
			ed["units_lost"] = e.unitsLost;
			ed["units_destroyed"] = e.unitsDestroyed;
			ed["structures_built"] = e.structuresBuilt;
			ed["structures_lost"] = e.structuresLost;
			ed["structures_destroyed"] = e.structuresDestroyed;
			ed["money_earned"] = (int64_t)e.moneyEarned;
			ed["money_spent"] = (int64_t)e.moneySpent;
			ed["fortress_marks"] = (int64_t)e.fortressMarks.size();
			ed["last_score_sample"] = e.perFrame.empty() ? 0.0 : (double)e.perFrame.back().score;
			entries.push_back(ed);
		}
		sd["entries"] = entries;
		out["score_screen"] = sd;
		out["record"] = gameRecordBase(logic, slotPlayers); // lane ONLINEHUB-1
		out["state_hash"] = (int64_t)logic.computeStateHash();
	}
	m_recordLocalSlot = -1; // lane ONLINEHUB-1: a game's start message records that game only (a replay's start does not set it)
	// the teardown: the network session (the local player leaves first), the audio side, the effects, the HUD's game objects and the live game (its worker
	// joined in ~LiveGame)
	net_finish();
	// A local restart and local results can both use detached presentation data.
	// The shell pumps frames while the worker loads clean rules on the same mount.
	const bool backgroundReset = restartFrame.is_valid() && (!show_score_screen || m_scoreScreen.type == 2)
		&& !m_netStarted && !m_netSession && !m_warBattle && !m_replayPlayback;
	if (show_score_screen && restartFrame.is_valid()) restartFrame.call();
	if (backgroundReset) m_world->resetAfterGameInBackground();
	clear_scene(backgroundReset ? Callable() : restartFrame);
	// the map's hardware fog goes with the map: the globals reach every W3D model, so the War of the Ring map drew in the last battle's fog colour
	// (weather.ini sets no HardwareFogEnable: no fog without a map). Not in clear_scene: a load starts with that, after the map viewer built its terrain
	static const float noFogColor[3] = { 0.5f, 0.5f, 0.5f };
	W3D_Apply_Fog(false, noFogColor, 0.0f, 1.0f);
	m_start.reset();
	if (m_warBattle)
	{
		// WOTR2 milestone 8 (step 3): a LAN war's battle ended: the war goes on over the same socket (lan_war_battle_end, then a new strategic session)
		m_netSession.reset();
		m_netLoaded = false;
		out["war_left_before_end"] = m_warLeftBeforeEnd;
		out["war_other_departed_before_end"] = m_warOtherDepartedBeforeEnd;
		m_warLeftBeforeEnd = false;
		m_warOtherDepartedBeforeEnd = false;
		out["ok"] = true;
		return out;
	}
	// the lobby and socket owners and the network flags of the finished LAN game: the next skirmish starts as a skirmish
	m_netClient.reset();
	m_netHost.reset();
	m_netSocket.reset();
	m_netStart = LobbyStart();
	m_netStarted = false;
	m_netLoaded = false;
	m_netScript = false;
	m_netScriptFrame = 0xFFFFFFFFu;
	m_netPlayer = -1;
	m_netStartPos = -1;
	m_netScripted = 0;
	out["ok"] = true;
	return out;
}

Dictionary GameWorld::debug_kill_player_objects(const String &player, const String &keep)
{
	Dictionary out;
	out["ok"] = false;
	// a test hook: only with the start option test_hooks, never in a network game; it acts between logic frames (logic() waits for the worker)
	if (!m_game || !m_testHooks || m_netHost || m_netClient || m_netStarted || m_netSession)
	{
		out["error"] = "refused (no game, test_hooks off or a network game)";
		return out;
	}
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	GameLogic &logic = m_game->logic();
	::Player *p = logic.players().findPlayerWithName(player.utf8().get_data());
	if (!p)
	{
		out["error"] = "no such player";
		return out;
	}
	const std::string keepName = keep.utf8().get_data();
	std::vector<::Object *> victims;
	for (::Object *o = logic.getFirstObject(); o; o = o->getNextObject())
	{
		if (o->getControllingPlayer() == p && !o->isEffectivelyDead() && !o->isDestroyed() && o->getBodyModule() && (keepName.empty() || o->getTemplate()->getName() != keepName))
		{
			victims.push_back(o);
		}
	}
	for (::Object *o : victims)
	{
		o->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	}
	out["ok"] = true;
	out["killed"] = (int64_t)victims.size();
	return out;
}

Dictionary GameWorld::debug_damage_object(int64_t id, double amount, int64_t source_id)
{
	Dictionary out;
	out["ok"] = false;
	if (!m_game || !m_testHooks || m_netHost || m_netClient || m_netStarted || m_netSession)
	{
		out["error"] = "refused (no game, test_hooks off or a network game)";
		return out;
	}
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	GameLogic &logic = m_game->logic();
	::Object *o = logic.findObjectByID((::ObjectID)id);
	if (!o || !o->getBodyModule())
	{
		out["error"] = "no such object";
		return out;
	}
	DamageInfo info;
	info.m_input.m_damageType = DAMAGE_UNRESISTABLE;
	info.m_input.m_deathType = DEATH_NORMAL;
	info.m_input.m_sourceID = (unsigned)source_id; // the source scores the kill (Object::scoreTheKill)
	info.m_input.m_amount = (float)amount;
	o->getBodyModule()->attemptDamage(info);
	out["ok"] = true;
	out["health"] = o->getBodyModule()->getHealth();
	return out;
}

Array GameWorld::get_logic_trees(double x, double y, double radius) const
{
	Array out;
	if (!m_game)
	{
		return out;
	}
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	for (const TerrainTrees::Record &r : m_game->logic().trees().records())
	{
		if (r.clientId == 0 || !TreeTopple::within2D(r.position, x, y, radius))
		{
			continue;
		}
		Dictionary d;
		d["x"] = r.position.x;
		d["y"] = r.position.y;
		d["id"] = (int64_t)r.clientId;
		d["toppled"] = r.toppled;
		d["value"] = r.value;
		d["harvestable"] = r.harvestable;
		out.push_back(d);
	}
	return out;
}

Dictionary GameWorld::debug_set_object_status(int64_t id, const String &status, bool on)
{
	Dictionary out;
	out["ok"] = false;
	// a test hook: only with the start option test_hooks, never in a network game; it acts between logic frames (logic() waits for the worker)
	if (!m_game || !m_testHooks || m_netHost || m_netClient || m_netStarted || m_netSession)
	{
		out["error"] = "refused (no game, test_hooks off or a network game)";
		return out;
	}
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	::Object *o = m_game->logic().findObjectByID((::ObjectID)id);
	const int bit = ObjectTemplateInfoBuilder::objectStatusIndex(toNative(status).c_str());
	if (!o || bit < 0)
	{
		out["error"] = "no such object or status";
		return out;
	}
	o->setStatus((unsigned)bit, on);
	out["ok"] = true;
	return out;
}

Dictionary GameWorld::debug_set_use_formations(bool on)
{
	Dictionary out;
	out["ok"] = false;
	if (!m_game || !m_testHooks || m_netHost || m_netClient || m_netStarted || m_netSession)
	{
		out["error"] = "refused (no game, test_hooks off or a network game)";
		return out;
	}
	out["before"] = m_game->logic().settings().useFormations;
	m_game->logic().settings().useFormations = on;
	out["ok"] = true;
	return out;
}

Dictionary GameWorld::debug_clear_weather()
{
	Dictionary out;
	out["ok"] = false;
	if (!m_game || !m_testHooks || m_netHost || m_netClient || m_netStarted || m_netSession)
	{
		out["error"] = "refused (no game, test_hooks off or a network game)";
		return out;
	}
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	GlobalWeatherSystem &w = m_game->logic().weather();
	out["weather_before"] = (int64_t)w.weather();
	out["modifier_before"] = toGodot(w.modifierName());
	w.clear();
	w.setWeather(GlobalWeatherSystem::WEATHER_NONE, 0, 0);
	out["ok"] = true;
	return out;
}

Dictionary GameWorld::debug_set_weather(int64_t weather, int64_t frames)
{
	Dictionary out;
	out["ok"] = false;
	if (!m_game || !m_testHooks || m_netHost || m_netClient || m_netStarted || m_netSession || weather < 0 || weather > 4 || frames < 0)
	{
		out["error"] = "refused (no game, test_hooks off, a network game or a weather outside 0 .. 4)";
		return out;
	}
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	GlobalWeatherSystem &w = m_game->logic().weather();
	out["weather_before"] = (int64_t)w.weather();
	w.setWeather((int)weather, 0, (unsigned)frames);
	UtilityFunctions::print("WEATHER-1 TEST HOOK: the logic weather set to ", weather, " for ", frames, " frames");
	out["ok"] = true;
	return out;
}

Array GameWorld::get_player_objects(const String &player)
{
	Array out;
	if (!m_game)
	{
		return out;
	}
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	GameLogic &logic = m_game->logic();
	const ::Player *p = logic.players().findPlayerWithName(player.utf8().get_data());
	for (::Object *o = logic.getFirstObject(); p && o; o = o->getNextObject())
	{
		if (o->getControllingPlayer() != p || o->isEffectivelyDead() || o->isDestroyed())
		{
			continue;
		}
		Dictionary d;
		d["id"] = (int64_t)o->getID();
		d["template"] = toGodot(o->getTemplate()->getName());
		d["structure"] = o->isKindOfName("STRUCTURE");
		d["commandcenter"] = o->isKindOfName("COMMANDCENTER");
		d["dozer"] = o->isKindOfName("DOZER"); // lane GAMEMODES-1: the builders the battle's proof leaves alive
		d["x"] = o->getPosition()->x;
		d["y"] = o->getPosition()->y;
		d["z"] = o->getPosition()->z;
		out.push_back(d);
	}
	return out;
}

// ---- lane MP-2: replays -----------------------------------------------------------------------------------------------------------
void GameWorld::releaseLocalDrivers()
{
	if (m_game && m_saveLoad && m_saveLoad->state() == CommandLogLoad::State::CatchingUp)
	{
		m_game->setFrameDriver(nullptr); // lane SAVE-2: a catch-up left before it reached its frame
	}
	if (m_game && (m_localDriver || m_replayPlayback))
	{
		m_game->drainFrames();
		if (m_localWriter && m_localWriter->isOpen())
		{
			m_localWriter->close(m_game->protocolFrame(), m_game->logic().computeStateHash()); // the end record
		}
		m_game->setFrameDriver(nullptr);
	}
	m_localDriver.reset();
	m_localWriter.reset();
	m_replayPlayback.reset();
	m_replayFile.reset();
	m_saveLoad.reset(); // lane SAVE-2 (its playback was removed with the driver above)
	m_campaignStart = CampaignStart();
}

// ---- lane MP-2: the LAN lobby ---------------------------------------------------------------------------------------------------------------------------------
// WOTR2 milestone 8 (step 4): the host resumes a saved LAN war: the setup's save identity and state hash (GameInfo::resumeSave / resumeHash; the scenario
// and the slots are set as for a new war first), and the saved human seats other than the host's ([slot, the saved player's name]) the joiners must fill
Dictionary GameWorld::lan_host_set_resume(const String &save, int64_t state_hash, const Array &seats, const Dictionary &lobby)
{
	Dictionary r;
	r["ok"] = false;
	auto refuse = [&](const std::string &why) {
		r["error"] = String::utf8(why.c_str());
		return r;
	};
	if (!m_lan || !m_lan->amIHost())
	{
		return refuse("only the host of a LAN game resumes a saved war");
	}
	if (!m_lan->currentGame()->info.warOfTheRing())
	{
		return refuse("the LAN game is no War of the Ring");
	}
	// (Sol wotr2m8s4 #4) the saved lobby whole (RW 0x8182CF -> RW 0x840F3F: the saved GameInfo is the new game's): its scenario, rules and every slot as
	// saved, closed and AI slots included; the saved humans' seats are opened for their players (hostSetOptions keeps a joiner already in one)
	NewGameMessage saved;
	std::string error;
	if (!newGameFromDictionary(lobby, saved, &error))
	{
		return refuse("the save's lobby is damaged: " + error);
	}
	if (!saved.game.warOfTheRing() || !saved.game.slots[0].isHuman())
	{
		return refuse("the save's lobby is no LAN War of the Ring hosted from slot 0");
	}
	SkirmishGameInfo info = saved.game;
	for (SkirmishGameSlot &slot : info.slots)
	{
		if (slot.state == SLOT_OPEN)
		{
			slot.state = SLOT_CLOSED; // no player of the saved war sat there: only the saved humans' seats take joiners
		}
	}
	info.inProgress = false;
	info.seed = 0; // the host's choice at the start
	info.resumeSave = std::string(save.utf8().get_data());
	info.resumeHash = (std::uint32_t)state_hash;
	std::vector<LANAPI::ResumeSeat> list;
	for (int64_t i = 0; i < seats.size(); ++i)
	{
		const Array seat = seats[i];
		// (Sol wotr2m8s4 #5) the seats come from the save's session: a joiner's slot 1 .. MAX_SLOTS - 1 with the player's name, else the resume is refused
		if (seat.size() != 2 || seat[0].get_type() != Variant::INT || (int64_t)seat[0] < 1 || (int64_t)seat[0] >= MAX_SLOTS || seat[1].get_type() != Variant::STRING)
		{
			return refuse("the save's seat " + std::to_string((long long)i) + " is not a joiner's slot and a name");
		}
		LANAPI::ResumeSeat rs;
		rs.slot = (int)(int64_t)seat[0];
		const String name = String(seat[1]);
		for (int64_t k = 0; k < name.length(); ++k)
		{
			rs.name.push_back((char16_t)name[k]);
		}
		rs.saved = saved.game.slots[(size_t)rs.slot];
		if (!rs.saved.isHuman())
		{
			return refuse("the save's seat " + std::to_string(rs.slot) + " is no human slot of its lobby");
		}
		list.push_back(rs);
	}
	for (int s = 1; s < MAX_SLOTS; ++s)
	{
		const bool seat = std::any_of(list.begin(), list.end(), [&](const LANAPI::ResumeSeat &x) { return x.slot == s; });
		if (saved.game.slots[(size_t)s].isHuman() != seat)
		{
			return refuse("the save's players do not match its lobby's human slots (slot " + std::to_string(s) + ")");
		}
	}
	m_lan->hostSetResumeSeats(list, saved.game.rules);
	if (!m_lan->hostSetOptions(info))
	{
		return refuse("the host's setup refused the resume");
	}
	r["ok"] = true;
	return r;
}

Dictionary GameWorld::lan_open(const Dictionary &options)
{
	Dictionary r;
	r["ok"] = false;
	LANAPI::Options o;
	o.lobbyPortBase = (std::uint16_t)(int64_t)options.get("port_base", (int64_t)o.lobbyPortBase);
	o.lobbyPorts = (int)(int64_t)options.get("ports", (int64_t)o.lobbyPorts);
	o.broadcast = (bool)options.get("broadcast", o.broadcast);
	o.runAhead = (int)(int64_t)options.get("run_ahead", (int64_t)o.runAhead);
	o.crcInterval = (int)(int64_t)options.get("crc_interval", (int64_t)o.crcInterval);
	o.platform = localPlatform(); // lane PLATFORMICON-1: the one value told about this machine
	if (!m_world || !m_settings)
	{
		r["error"] = "lan_open needs setup() first (the faction and colour counts check the players' requests)";
		return r;
	}
	o.playerTemplateCount = m_world->setupPlayerTemplates().getPlayerTemplateCount();
	o.colorCount = (int)m_settings->multiplayerColors.size();
	// lane HERO-2: the slots' Create-a-Heroes are checked against this world's CreateAHeroSystem.ini and command buttons
	o.validateCreateAHero = [this](const CreateAHeroHero &h, std::string *why) { return m_world->createAHeroSystem().validateHero(h, m_world->commands(), why); };
	// WOTR2 milestone 8: a War of the Ring's start positions are the scenario's regions
	o.warRegionCount = [this](const std::string &scenario) { return warRegionCount(scenario); };
	// WOTR2 milestone 8 (step 4): a resumed LAN war: the script's check of this player's copy (wotr.gd resume_check: the save by its identity, loaded,
	// its state hash compared); none: every resumed war is answered "cannot look"
	if (options.has("resume_check"))
	{
		const Callable check = options["resume_check"];
		o.resumeCheck = [check](const std::string &save, std::uint32_t hash) {
			const Variant v = check.call(String(save.c_str()), (int64_t)hash);
			return v.get_type() == Variant::STRING ? std::string(String(v).utf8().get_data()) : std::string("the save check gave no answer");
		};
	}
	o.startPositionValid = [this](const SkirmishGameInfo &info, int position) { return startPositionValid(info, position); };
	const Array targets = options.get("targets", Array());
	for (int64_t i = 0; i < targets.size(); ++i)
	{
		NetAddress a;
		if (!NetAddress::parse(std::string(String(targets[i]).utf8().get_data()) + ":0", a))
		{
			r["error"] = "bad target address (a.b.c.d): " + String(targets[i]);
			return r;
		}
		o.extraTargets.push_back(a.ip);
	}
	const String name = options.get("name", String("Player"));
	std::u16string wname;
	for (int64_t i = 0; i < name.length() && wname.size() < 12; ++i) // RW 0x81606D: 12 characters
	{
		wname.push_back((char16_t)name[i]);
	}
	m_choice.lan = nullptr;
	m_lan.reset();
	auto lan = std::make_unique<LANAPI>(net_profile(), wname, o);
	std::string error;
	if (!lan->open(&error))
	{
		r["error"] = toGodot(error);
		return r;
	}
	r["lobby_port"] = (int64_t)lan->lobbyPort();
	r["game_port"] = (int64_t)lan->gameSocket().localAddress().port;
	m_lan = std::move(lan);
	m_choice.lan = m_lan.get(); // lane UBERJOIN-1: the profile follows the lobby's announcements and a held room pins it
	r["ok"] = true;
	return r;
}

void GameWorld::lan_close()
{
	m_choice.lan = nullptr;
	m_lan.reset();
	m_choice.restore(); // lane UBERJOIN-1: no room is held any more: a switch for a LAN game ends with the lobby
}

Dictionary GameWorld::lan_set_create_a_hero(const PackedByteArray &record)
{
	Dictionary r;
	r["ok"] = false;
	if (!m_lan)
	{
		r["error"] = "lan_set_create_a_hero needs lan_open first";
		return r;
	}
	std::string error;
	bool ok = false;
	if (record.is_empty())
	{
		ok = m_lan->requestSlotCreateAHero(nullptr, &error);
	}
	else
	{
		std::vector<std::uint8_t> bytes((size_t)record.size());
		for (int64_t k = 0; k < record.size(); ++k)
		{
			bytes[(size_t)k] = record[k];
		}
		SkirmishGameSlot slot;
		ok = slot.setCreateAHeroBytes(bytes, &error) && m_lan->requestSlotCreateAHero(&slot.createAHero, &error);
	}
	r["ok"] = ok;
	if (!ok)
	{
		r["error"] = toGodot(error);
	}
	return r;
}

Dictionary GameWorld::lan_begin()
{
	Dictionary r;
	r["ok"] = false;
	if (!m_lan || !m_lan->started())
	{
		r["error"] = "lan_begin needs a LAN game every player has the start of";
		return r;
	}
	std::unique_ptr<UDP> socket = m_lan->takeGameSocket();
	if (!socket)
	{
		r["error"] = "the LAN game's socket was already taken";
		return r;
	}
	m_netSession.reset();
	m_netClient.reset();
	m_netHost.reset();
	m_netSocket = std::move(socket);
	m_netStart = m_lan->start();
	m_netStarted = true;
	r["ok"] = true;
	r["message"] = newGameToDictionary(m_netStart.game);
	r["local_slot"] = m_netStart.localSlot;
	r["run_ahead"] = m_netStart.runAhead;
	r["crc_interval"] = m_netStart.crcInterval;
	return r;
}

Dictionary GameWorld::lan_status() const
{
	Dictionary r;
	r["open"] = (bool)m_lan;
	if (!m_lan)
	{
		return r;
	}
	r["in_game"] = !m_lan->inLobby();
	r["identity"] = toGodot(m_lan->profile().digest); // lane UBERJOIN-1: what the lobby announces and sends at a join
	r["host"] = m_lan->amIHost();
	r["slot"] = m_lan->localSlot();
	r["started"] = m_lan->started();
	r["games"] = (int64_t)m_lan->games().size();
	int humans = 0, accepted = 0;
	if (const LANGame *g = m_lan->currentGame())
	{
		for (int i = 0; i < MAX_SLOTS; ++i)
		{
			humans += g->info.slots[i].isHuman() ? 1 : 0;
			accepted += (i > 0 && g->info.slots[i].isHuman() && g->accepted[(size_t)i]) ? 1 : 0;
		}
		r["accepted_me"] = m_lan->localSlot() >= 0 && g->accepted[(size_t)m_lan->localSlot()];
		r["map"] = toGodot(g->info.mapName);
	}
	r["humans"] = humans;
	r["accepted"] = accepted; // the joiners' accepts (the host does not accept)
	r["players"] = (int64_t)m_lan->lobbyPlayers().size();
	r["errors"] = toPacked(m_lan->errors());
	r["log"] = toPacked(m_lan->log());
	return r;
}

Dictionary GameWorld::prepare_replay(const String &path)
{
	const auto worldContext = m_world ? m_world->enterContext() : nullptr;
	Dictionary r;
	Array errors;
	r["ok"] = false;
	r["errors"] = errors;
	if (m_fs.is_null() || !m_world || !m_settings)
	{
		errors.push_back("GameWorld.setup has not run");
		return r;
	}
	auto file = std::make_unique<ReplayFile>();
	std::string error;
	const std::string native(path.utf8().get_data());
	if (!ReplayFile::load(native, *file, &error))
	{
		errors.push_back(toGodot(error));
		return r;
	}
	// PLAN: a replay of another profile identity is refused before the game is loaded
	const std::string mismatch = file->loadRefusal(net_profile());
	if (!mismatch.empty())
	{
		// lane DEVPORT-7: a replay of the other simulation profile names both profiles; then the build that made it (save routing)
		const char *recorded = performanceModeName(file->header.profile.simulationProfile());
		const char *current = performanceModeName(net_profile().simulationProfile());
		const std::string profiles = std::string(recorded) != current ? std::string("Replay mode: ") + recorded + ". Current mode: " + current + ".\n" : std::string();
		errors.push_back(toGodot(profiles + mismatch));
		return r;
	}
	auto start = std::make_unique<NewGameStart>(file->header.algorithm);
	if (!NewGame::prepareNewGame(file->header.game, m_world->setupPlayerTemplates(), *m_settings, m_mapCache, file->header.algorithm, *start, &error))
	{
		errors.push_back(toGodot(error));
		return r;
	}
	start->localSlot = file->header.recordingSlot;
	r["resolved"] = newGameToDictionary(start->message);
	r["map"] = toGodot(start->mapName);
	r["local_slot"] = start->localSlot;
	r["final_frame"] = (int64_t)file->finalFrame;
	r["commands"] = (int64_t)file->commandCount();
	m_startMessage = file->header.game;
	m_start = std::move(start);
	m_netStarted = false;
	m_pendingReplay = std::move(file);
	m_replayPath = native;
	r["ok"] = true;
	return r;
}

Dictionary GameWorld::start_replay(const Dictionary &options)
{
	Dictionary r;
	if (!m_pendingReplay)
	{
		Array errors;
		errors.push_back("prepare_replay has not run (or failed)");
		r["ok"] = false;
		r["errors"] = errors;
		return r;
	}
	Dictionary o = options.duplicate();
	o.erase("record");
	std::unique_ptr<ReplayFile> file = std::move(m_pendingReplay);
	Dictionary report = start_new_game(o);
	if (!(bool)report.get("ok", false))
	{
		return report;
	}
	m_replayFile = std::move(file);
	m_replayPlayback = std::make_unique<ReplayPlayback>(*m_replayFile);
	RegisterLogicCRCHandler(m_game->dispatch());
	m_game->setFrameDriver(m_replayPlayback.get());
	m_game->enableReplayObserver();
	// retail playback (GameLogic::startNewGame tail, RW 0x6282F0, BFME2 decomp GameLogicInit.cpp rva0023F52C, tier B same-shape) makes the
	// "ReplayObserver" side the local player and reveals the whole map for it (RW 0x62F91A, rva002469A5, tier A): a replay opens on all vision.
	// Here the recording slot stays the local player (S-4932); only the presented view is the observer's
	m_game->observePlayer(-1);
	report["replay"] = toGodot(m_replayPath);
	report["final_frame"] = (int64_t)m_replayFile->finalFrame;
	report["commands"] = (int64_t)m_replayFile->commandCount();
	return report;
}

Dictionary GameWorld::replay_status() const
{
	Dictionary r;
	r["active"] = m_replayPlayback != nullptr;
	if (!m_replayPlayback || !m_replayFile || !m_game)
	{
		return r;
	}
	r["path"] = toGodot(m_replayPath);
	r["finished"] = m_replayPlayback->finished();
	r["frame"] = (int64_t)m_game->protocolFrame();
	r["final_frame"] = (int64_t)m_replayFile->finalFrame;
	r["complete"] = m_replayFile->complete;
	r["hashes_compared"] = (int64_t)m_replayPlayback->hashesCompared();
	r["mismatches"] = (int64_t)m_replayPlayback->mismatches();
	r["first_mismatch_frame"] = m_replayPlayback->hasMismatch() ? (int64_t)m_replayPlayback->firstMismatch().frame : (int64_t)-1;
	r["lost"] = (int64_t)m_replayFile->lost.size();
	return r;
}

static Dictionary observerCounters(const ObserverCounters &p)
{
	Dictionary row;
	row["index"] = p.player;
	row["money"] = (int64_t)p.money;
	row["cp_used"] = p.cpUsed;
	row["cp_limit"] = p.cpLimit;
	row["power_points"] = p.powerPoints;
	row["army_value"] = (int64_t)p.armyValue;
	row["army_complete"] = p.armyComplete;
	row["income"] = (int64_t)p.resourceIncome;
	row["income_complete"] = p.incomeComplete;
	row["units_lost"] = p.unitsLost;
	return row;
}

Dictionary GameWorld::caster_metrics(int64_t from_frame) const
{
	Dictionary out;
	out["active"] = m_game && (m_replayPlayback || m_netSpectating);
	if (!(bool)out["active"])
	{
		return out;
	}
	const ObserverMetrics &metrics = m_game->observerMetrics();
	out["frame"] = (int64_t)metrics.frame();
	Array players;
	for (const auto &p : metrics.players())
	{
		Dictionary row = observerCounters(p);
		Array army, production, heroes;
		for (const auto &a : p.army)
		{
			Dictionary item;
			item["name"] = toGodot(a.first);
			item["label"] = toGodot(a.second.label);
			item["count"] = a.second.count;
			army.push_back(item);
		}
		for (const auto &q : p.production)
		{
			Dictionary item;
			item["producer"] = (int64_t)q.producer;
			item["name"] = toGodot(q.name);
			item["kind"] = toGodot(q.kind);
			item["percent"] = q.percent;
			item["remaining"] = q.remaining;
			production.push_back(item);
		}
		for (const auto &h : p.heroes)
		{
			Dictionary item;
			item["object"] = (int64_t)h.object;
			item["name"] = toGodot(h.name);
			item["state"] = toGodot(h.state);
			item["rank"] = h.rank;
			item["health"] = h.health;
			item["max_health"] = h.maxHealth;
			heroes.push_back(item);
		}
		row["army"] = army;
		row["production"] = production;
		row["heroes"] = heroes;
		players.push_back(row);
	}
	out["players"] = players;
	Array history;
	for (const auto &point : metrics.history())
	{
		if ((int64_t)point.frame < from_frame)
		{
			continue;
		}
		Dictionary sample;
		sample["frame"] = (int64_t)point.frame;
		Array values;
		for (const auto &p : point.players)
		{
			values.push_back(observerCounters(p));
		}
		sample["players"] = values;
		history.push_back(sample);
	}
	out["history"] = history;
	return out;
}

Array GameWorld::caster_events(int64_t from_frame) const
{
	Array out;
	if (!m_game || (!m_replayPlayback && !m_netSpectating))
	{
		return out;
	}
	for (const ObserverEvent &event : m_game->observerTimeline().events())
	{
		if ((int64_t)event.frame < from_frame)
		{
			continue;
		}
		Dictionary item;
		item["kind"] = (int)event.kind;
		item["frame"] = (int64_t)event.frame;
		item["object"] = (int64_t)event.object;
		item["player"] = event.player;
		item["position"] = Vector2(event.position.x, event.position.y);
		item["name"] = toGodot(event.name);
		item["hero"] = event.hero;
		item["structure"] = event.structure;
		item["base"] = event.base;
		item["weight"] = event.weight;
		out.push_back(item);
	}
	return out;
}

bool GameWorld::caster_playback(bool paused, double speed)
{
	if (!m_game || (!m_replayPlayback && !m_netSpectating) || !(speed >= 0.25 && speed <= 8.0))
	{
		return false;
	}
	if (!paused && m_replayPlayback && m_replayPlayback->hasMismatch())
	{
		return false;
	}
	if (m_netSpectating)
	{
		if (!m_netSession || m_netSession->spectatorFailed())
		{
			m_paused = true;
			return false;
		}
		const auto context = m_world->enterContext();
		m_game->drainFrames();
		m_netSession->spectateStep(*m_game, 0);
		if (m_netSession->spectatorFailed())
		{
			m_paused = true;
			return false;
		}
		m_netSession->disableSpectatorAutoCatchup();
	}
	else if (paused)
	{
		m_game->drainFrames();
	}
	m_paused = paused;
	m_timeScale = speed;
	return true;
}

Dictionary GameWorld::caster_transport_status() const
{
	if (m_replayPlayback)
	{
		Dictionary r = replay_status();
		r["live"] = false;
		const bool complete = (bool)r.get("complete", false);
		const int64_t lost = (int64_t)r.get("lost", 0);
		r["seekable"] = complete && lost == 0;
		return r;
	}
	Dictionary r;
	const bool active = m_game && m_netSpectating && m_netSession;
	r["active"] = active;
	r["live"] = active;
	if (!active)
	{
		return r;
	}
	const NetGameSession::SpectateReport &sr = m_netSession->spectateReport();
	const UnsignedInt edge = m_netSession->spectatorFinalFrame();
	const UnsignedInt frame = m_game->protocolFrame();
	r["frame"] = (int64_t)frame;
	r["final_frame"] = (int64_t)edge;
	r["finished"] = sr.logComplete && frame >= edge;
	r["complete"] = sr.logComplete;
	r["seekable"] = !m_netSession->spectatorFailed();
	r["hashes_compared"] = (int64_t)sr.crcsCompared;
	r["mismatches"] = (int64_t)sr.crcMismatches;
	r["failure"] = toGodot(sr.failure);
	r["first_mismatch_frame"] = sr.firstMismatchFrame;
	r["lost"] = (int64_t)0;
	r["delay"] = m_netStart.spectatorDelay;
	r["path"] = "Live received log";
	return r;
}

Dictionary GameWorld::caster_restart_live(const Dictionary &options)
{
	Dictionary r;
	r["ok"] = false;
	if (!m_game || !m_netSpectating || !m_netSession || !m_netStarted)
	{
		r["error"] = "Live restart requires an active spectator session";
		return r;
	}
	if (m_netSession->spectatorFailed())
	{
		r["error"] = "The spectator session has failed";
		return r;
	}
	const Dictionary prepared = prepare_new_game(newGameToDictionary(m_netStart.game));
	if (!(bool)prepared.get("ok", false))
	{
		return prepared;
	}
	std::string error;
	if (!m_netSession->detachSpectator(*m_game, &error))
	{
		r["error"] = toGodot(error);
		return r;
	}
	std::unique_ptr<NetGameSession> retained = std::move(m_netSession);
	r = start_new_game(options);
	m_netSession = std::move(retained);
	if (!(bool)r.get("ok", false))
	{
		m_netLoaded = false;
		return r;
	}
	if (!m_game || !m_netSession->attachSpectator(*m_game, &error))
	{
		r["ok"] = false;
		r["error"] = toGodot(error.empty() ? "the replacement game could not attach to the spectator session" : error);
		m_netLoaded = false;
		return r;
	}
	m_game->enableObserverEvents();
	m_netSession->disableSpectatorAutoCatchup();
	m_paused = true;
	m_netLoaded = true;
	return r;
}

Dictionary GameWorld::caster_step()
{
	Dictionary out;
	out["ok"] = false;
	if (!m_game || (!m_replayPlayback && !m_netSpectating))
	{
		out["error"] = "Frame step requires a replay or live spectator";
		return out;
	}
	if (m_replayPlayback && m_replayPlayback->hasMismatch())
	{
		out["error"] = "Replay hash mismatch; playback stopped";
		return out;
	}
	if (!caster_playback(true, m_timeScale))
	{
		out["error"] = m_netSpectating ? "Spectator session failed; playback stopped" : "Replay hash mismatch; playback stopped";
		return out;
	}
	const auto context = m_world->enterContext();
	out["ok"] = m_game->stepFrame() == 1;
	out["frame"] = (int64_t)m_game->frame();
	if (m_replayPlayback && m_replayPlayback->hasMismatch())
	{
		out["ok"] = false;
		out["error"] = "Replay hash mismatch; playback stopped";
	}
	if (m_netSpectating)
	{
		m_netSession->spectateStep(*m_game, 0);
		if (m_netSession->spectatorFailed())
		{
			out["ok"] = false;
			out["error"] = "Spectator session failed; playback stopped";
		}
	}
	refresh_shroud(true);
	refresh_views(0);
	return out;
}

Dictionary GameWorld::caster_seek_step(int64_t target, int64_t budget_ms)
{
	if (!m_netSpectating)
	{
		return replay_seek_step(target, budget_ms);
	}
	Dictionary out;
	out["ok"] = false;
	out["ready"] = false;
	out["target"] = target;
	if (!m_game || !m_netSession || target < 1 || target > (int64_t)m_netSession->spectatorFinalFrame())
	{
		out["error"] = "Seek requires a received live frame";
		return out;
	}
	if (m_netSession->spectatorFailed())
	{
		out["error"] = "Spectator session failed; playback stopped";
		return out;
	}
	if (!caster_playback(true, m_timeScale))
	{
		out["error"] = "Spectator session failed; playback stopped";
		out["frame"] = (int64_t)m_game->protocolFrame();
		const auto context = m_world->enterContext();
		refresh_shroud(true);
		refresh_views(0);
		return out;
	}
	m_paused = true;
	const UnsignedInt initial = m_game->protocolFrame();
	if (target < (int64_t)initial)
	{
		out["error"] = "Backward live seeks require caster_restart_live first";
		out["frame"] = (int64_t)initial;
		return out;
	}
	const auto context = m_world->enterContext();
	const unsigned budget = (unsigned)std::max<int64_t>(1, std::min<int64_t>(budget_ms, 50));
	const std::uint64_t started = NetMilliseconds();
	std::string error;
	while ((int64_t)m_game->protocolFrame() < target && NetMilliseconds() - started < budget)
	{
		if (m_game->stepFrame() != 1)
		{
			break;
		}
		m_netSession->spectateStep(*m_game, 0);
		if (m_netSession->spectatorFailed())
		{
			error = "Spectator session failed; playback stopped";
			break;
		}
	}
	const int64_t frame = (int64_t)m_game->protocolFrame();
	out["frame"] = frame;
	out["ready"] = error.empty() && frame >= target;
	out["ok"] = error.empty();
	out["error"] = toGodot(error);
	if (!error.empty() || (bool)out["ready"])
	{
		refresh_shroud(true);
		refresh_views(0);
	}
	return out;
}

Dictionary GameWorld::replay_seek_step(int64_t target, int64_t budget_ms)
{
	Dictionary out;
	out["ok"] = false;
	if (!m_game || !m_replayPlayback || !m_replayFile || target < 0 || target > m_replayFile->finalFrame)
	{
		out["error"] = "Seek requires a recorded frame in the current replay";
		return out;
	}
	caster_playback(true, m_timeScale);
	const auto context = m_world->enterContext();
	const auto result = ReplaySeek::step(*m_game, *m_replayPlayback, *m_replayFile, (UnsignedInt)target,
		(unsigned)std::max<int64_t>(1, std::min<int64_t>(budget_ms, 50)));
	out["ok"] = result.error.empty();
	out["ready"] = result.ready;
	out["frame"] = (int64_t)result.reached;
	out["target"] = target;
	out["error"] = toGodot(result.error);
	if (result.ready || !result.error.empty())
	{
		refresh_shroud(true);
		refresh_views(0);
	}
	return out;
}

Dictionary GameWorld::recording_status() const
{
	Dictionary r;
	r["active"] = m_localWriter != nullptr && m_localWriter->isOpen();
	r["path"] = toGodot(m_recordPath);
	Array errors;
	if (m_localWriter)
	{
		for (const std::string &e : m_localWriter->errors())
		{
			errors.push_back(toGodot(e));
		}
	}
	r["errors"] = errors;
	return r;
}

Array GameWorld::list_replays(const String &directory) const
{
	// the replay files of the directory (the Replays\ folder of the user data, retail RW 0xC2EEF0), newest first, with what their header says
	Array out;
	Ref<DirAccess> dir = DirAccess::open(directory);
	if (dir.is_null())
	{
		return out;
	}
	struct Entry
	{
		String name;
		uint64_t modified;
	};
	std::vector<Entry> entries;
	dir->list_dir_begin();
	for (String f = dir->get_next(); !f.is_empty(); f = dir->get_next())
	{
		if (!dir->current_is_dir() && f.get_extension().to_lower() == "replay")
		{
			entries.push_back({ f, FileAccess::get_modified_time(directory.path_join(f)) });
		}
	}
	dir->list_dir_end();
	std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) { return a.modified != b.modified ? a.modified > b.modified : a.name < b.name; });
	for (const Entry &e : entries)
	{
		Dictionary d;
		const String full = directory.path_join(e.name);
		d["file"] = e.name;
		d["path"] = full;
		d["modified"] = (int64_t)e.modified;
		ReplayFile rf;
		std::string error;
		if (ReplayFile::load(std::string(full.utf8().get_data()), rf, &error))
		{
			d["map"] = toGodot(rf.header.game.game.mapName);
			d["final_frame"] = (int64_t)rf.finalFrame;
			d["complete"] = rf.complete;
			int players = 0;
			for (const SkirmishGameSlot &sl : rf.header.game.game.slots)
			{
				players += sl.isOccupied() ? 1 : 0;
			}
			d["players"] = players;
			d["profile_ok"] = rf.profileMismatch(net_profile()).empty();
		}
		else
		{
			d["error"] = toGodot(error);
		}
		out.push_back(d);
	}
	return out;
}


void GameWorld::net_submit_view(float cameraX, float cameraY, float cursorX, float cursorY, bool cursorOverWorld)
{
	// lane ANTICHEAT-1: see GodotGameWorld.h
	if (!m_netSession || !m_game || m_netSpectating || !m_netLoaded || !m_netStart.online)
	{
		return;
	}
	m_netSession->network().submitView(m_game->frame(), cameraX, cameraY, cursorX, cursorY, cursorOverWorld);
}

Dictionary GameWorld::set_asset_packs_used(bool used)
{
	Dictionary out;
	out["loaded"] = false;
	out["used"] = false;
	out["changed"] = false;
	if (m_fs.is_null())
	{
		return out;
	}
	AssetPacks &packs = m_fs->assetPacksMutable();
	out["loaded"] = packs.loaded();
	const bool suspend = !used;
	if (packs.loaded() && packs.suspended() != suspend)
	{
		packs.setSuspended(suspend);
		rebuildPackAssets();
		out["changed"] = true;
	}
	out["used"] = packs.loaded() && !packs.suspended();
	return out;
}

void GameWorld::rebuildPackAssets()
{
	clear_scene(); // the last game's drawables and runtime hold the asset manager that goes
	m_assets.reset();
	m_source = m_fs->renderW3DSource();
	m_assets.reset(new WW3DAssetManager(*m_source));
	if (m_fxPlayer)
	{
		m_fxPlayer->clearTextureCache();
	}
}

} // namespace godot
