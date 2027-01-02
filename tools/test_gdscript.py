"""Inventory every launcher/game script; run only fast, asset-free headless game checks.

Existing CI gates, retail/rendered tests and destructive probes are NOT scheduled
here, even when their prerequisites happen to be installed. See docs/GDSCRIPT_TESTS.md.
"""
from __future__ import annotations

import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

REPO = Path(__file__).resolve().parents[1]
GAME = REPO / "godot"

# These need fixture arguments or synthetic servers supplied by an existing runner.
GAME_OWNERS = {
    **dict.fromkeys(("caster_director_test.gd", "caster_end_fixture.gd", "caster_overlay_test.gd", "caster_vision_test.gd"),
                    "tools/caster/test_caster_godot.py"),
    "online_hostile_test.gd": "tools/net/test_online_hostile.py",
    "crash_log_test.gd": "tools/release/test_launcher.py",
    "crash_upload_test.gd": "tools/release/test_crash_upload.py",
    "external_open_test.gd": "tools/release/test_external_open.py",
    "install_paths_test.gd": "tools/release/test_install_paths.py",
    "language_warning_test.gd": "tools/release/test_language_warning.py",
    "opts6_wait_test.gd": "tools/release/test_external_open.py",
    "release_message_test.gd": "tools/release/test_release_tools.py",
    "replay_args_test.gd": "tools/release/test_replay_open.py",
    "save_replay_test.gd": "tools/release/test_replay_open.py",
    "save_route_test.gd": "tools/release/test_replay_open.py",
    "online_identity_test.gd": "tools/net/test_online_identity.py",
    "online_invite_test.gd": "tools/net/test_online_invite.py",
    "online_lobby_redirect_test.gd": "tools/net/test_online_lobby_redirect.py",
    "online_reports_test.gd": "tools/net/test_online_reports.py",
    "online_social_test.gd": "tools/net/test_online_social_ui.py",
    "online_stats_test.gd": "tools/net/test_online_stats.py",
    "http_timed_test.gd": "tools/net/test_http_timed.py",
    "rejoin_watch_test.gd": "tools/net/test_rejoin_watchdog.py",
    "platformicon1_test.gd": "tools/platformicon/test_make_icons.py",
    "update_handover_test.gd": "tools/release/test_onezip.py",
    "save4e_flow_test.gd": "tools/save/test_save_flow.py",
}
LAUNCHER_OWNERS = {
    "display_test.gd": "tools/release/test_launcher_display.py",
    **dict.fromkeys(("background_play_test.gd", "crypto_test.gd", "layout_test.gd", "macos_preview_test.gd", "oauth_test.gd",
                    "social_launch_test.gd", "social_ui_test.gd", "unit_test.gd", "write_failure_test.gd",
                    "oauth_integration_test.gd", "social_client_test.gd"), "tools/release/test_launcher.py"),
    "crash_upload_test.gd": "tools/release/test_crash_upload.py",
    "aio_progress_test.gd": "tools/release/test_aio.py",
    "bfme1_assets_test.gd": "tools/release/test_aio.py",
    "bfme1_offer_test.gd": "tools/release/test_aio.py",
    "bounded_read_test.gd": "tools/release/test_onezip.py",
    "instance_lock_test.gd": "tools/release/test_instance_lock.py",
    "instance_lock_parser_test.gd": "tools/release/test_instance_lock.py",
    "macos_cache_test.gd": "tools/release/test_macplay.py",
    "macos_helper_probe_test.gd": "tools/release/test_macplay.py",
    "macos_platform_test.gd": "tools/release/test_macos_platform.py",
    "macplay_test.gd": "tools/release/test_macplay.py",
    "external_open_test.gd": "tools/release/test_external_open.py",
    "first_run_test.gd": "launcher/tests/test_first_run.py",
    "install_paths_test.gd": "tools/release/test_install_paths.py",
    "l10n_test.gd": "tools/l10n/test_l10n.py",
    "lobby_list_test.gd": "tools/release/test_launcher.py",
    "log_privacy_test.gd": "tools/release/test_launcher.py",
    "mod_catalog_test.gd": "tools/release/test_mods.py",
    "mods_window_test.gd": "tools/release/test_mods.py",
    "christmas_patch_test.gd": "tools/release/test_christmas_patch.py",
    "openbfme_mods_test.gd": "tools/release/test_mods.py",
    "openbfme_mod_packs_test.gd": "tools/release/test_mods.py",
    "replay_association_test.gd": "tools/release/test_replay_open.py",
    "replay_open_test.gd": "tools/release/test_replay_open.py",
    "self_restart_test.gd": "tools/release/test_launcher_restart.py",
    "update_fault_test.gd": "tools/release/test_launcher_updates.py",
    "update_status_test.gd": "tools/release/test_launcher.py",
    "verifyfiles_test.gd": "tools/test_verifyfiles.py",
    "verifyfiles_window_test.gd": "tools/test_verifyfiles_window.py",
}
# Fixtures, opt-in rendered walks, and the LAN child launched by start_test.gd.
SUPPORT = {
    "caster_live_walk.gd": "godot/scripts/game.gd",
    "child_output.gd": "godot/tests/opts2_test.gd",
    **dict.fromkeys(("caster_transport_walk.gd", "caster_director_walk.gd", "caster_overlay_walk.gd",
                    "caster_pip_walk.gd"),
                   "godot/scripts/game_replay.gd"),
    **dict.fromkeys(("friends_walk.gd", "social_walk.gd", "online_war_walk.gd"),
                   "godot/scripts/online_walk.gd"),
    "social_privacy_walk.gd": "godot/tests/social_walk.gd",
    "new_game_loading_art_host.gd": "godot/tests/new_game_loading_art_test.gd",
    "online_social_node.gd": "godot/tests/online_social_node.tscn",
    "smoke_checks.gd": "godot/tests/smoke_test.gd",
    "uberjoin1_lan_test.gd": "godot/tests/start_test.gd",
    "save_route_game.gd": "godot/tests/save_route_test.gd",
}


def scripts(names: str) -> set[str]:
    return {name + "_test.gd" for name in names.split()}


# Allowlist: complete checks with no retail data, renderer readback, window or
# frame-delay assumptions. Each must finish within 20 s on a 6-core/6-GiB host.
ALLOWLIST = {
    "app_icon_test.gd": "bundled application icon resources",
    "child_output_test.gd": "a child process's line ends on every system; synthetic lines and Godot's own --version",
    "bfme1_launch_args_test.gd": "command-line parsing only; no game is started",
    "cheat_panel_test.gd": "local Cheat Mode selections with a synthetic roster and temporary settings",
    "cah_camera_test.gd": "camera geometry against synthetic bounds",
    "detail_tiers_test.gd": "Options' Terrain and Shader Detail reach GameWorld and the terrain shader; synthetic detail levels and shell/game stubs",
    "match_ring_handoff_test.gd": "Skirmish backdrop handoff with a synthetic mount and shell",
    "menustyle_settings_test.gd": "temporary Options.ini and shell/game spies",
    "net_score_continue_test.gd": "score transitions against shell/audio stubs",
    "object_shadow_margin_test.gd": "W3DInstancer shadow pose margin and object_shadows.gd LOD wiring without retail assets",
    "controller_menu_test.gd": "controller menu mapping against a stub shell",
    "controller_routing_test.gd": "controller input routing and scaled, letterboxed pointer motion/clicks",
    "online_list_test.gd": "online list parsing and paging against synthetic responses",
    "online_list_client_test.gd": "the native list client against synthetic responses",
    "online_war_phase_test.gd": "battle relay tickets name only human original seats while tactical seats retain AI",
    "hero_notices_test.gd": "the hero notices reach the notification box; stub shell, HUD and audio",
    "timeline_markers_test.gd": "score timeline markers against a stub shell",
    "wotr_preview_visibility_test.gd": "hidden War of the Ring preview rendering and reveal; synthetic shell, no retail assets or readback",
    "save_failure_menu_test.gd": "late save refusals resume the shell and replace the loading canvas; synthetic world and shell",
    "weatherfx_test.gd": "the Enhanced weather's effects against a stub GameWorld and synthetic images",
    "christmas_mod_test.gd": "Christmas menu, sleigh, snowfall and teardown through the actual mod host",
    "openbfme_mod_packs_test.gd": "Shared activation, model pack discovery, migration and Options with isolated fixtures",
}
SCRIPT_TIMEOUT = 20

# Denylist part 1: the reviewer's existing 12 CI Godot gates. The external CI
# runner supplies their assets/window/setup; pytest must never duplicate them.
CI_GATES = scripts("""
    smoke start end net_end stealth_gate audio opts1 opts2 saveui1 opts6
    new_game_loading_art menufix2
""")

# Denylist part 2: manual dedicated invocations only, not pytest skips. Having
# retail paths, a GPU or an opt-in environment variable must not schedule these.
DENYLIST = {
    "christmas_lockstep_test.gd": "manual: private installed game files and a locally built W3D pack, paired solo or loopback runs",
    "wotr_hud_viewport_test.gd": "manual: private RotWK/BFME2 assets, built extension and GPU readback; strategic HUD viewport/render/window-input regression",
    "tutorial_builders_test.gd": "manual: installed tutorial construction and dozer pathfinding",
    "mission_script_presentation_test.gd": "manual: mounted retail tutorials and GPU/rendered marker checks",
    "wotr_setup_dialog_test.gd": "manual: needs private RotWK/BFME2 assets and the built extension; checks retail setup dialog coverage and picks with a synthetic preview",
    "options_open_test.gd": "manual: needs a private BFME1 installation and/or private RotWK/BFME2 assets, the built GDExtension and audio setup; optional screenshots require a window/GPU",
    "w3d_fade_test.gd": "manual: needs private RotWK/BFME2 assets and a rendered viewport for opacity and depth checks",
    "w3d_shader_reuse_test.gd": "manual: requires the isolated native test extension built by w3d_shader_reuse_test.py; no retail assets",
    "lan_start_clock_test.gd": "manual: requires private retail assets and a fixed 10 FPS clock",
    "harlindon_creep_combat_test.gd": "manual: requires private retail assets and a live skirmish",
    "fortress_exit_test.gd": "manual: requires private retail assets and a live skirmish",
    "darkness_front_test.gd": "manual: GPU readback of Darkness, Cloud Break and light shafts",
    "rain_front_test.gd": "manual: GPU readback of precipitation across a moving weather front",
    "water_normal_test.gd": "manual: requires GPU rendering for fixed-input water normals",
    "draw_cull_test.gd": "manual: requires GPU rendering and a frame_pre_draw for the draw-cull compaction",
    "moving_texture_cull_test.gd": "manual: needs private RotWK/BFME2 assets and a frame_pre_draw; the moving textures of a model that leaves and enters the view",
    "shadow_caster_cull_test.gd": "manual: needs private RotWK/BFME2 assets and GPU rendering; compares the picture with and without the shadow casters left out",
    "model_levels_battle_test.gd": "manual: needs private RotWK/BFME2 assets and GPU rendering; two worlds fight the same battle, with and without lighter model versions",
    "model_levels_test.gd": "manual: needs private RotWK/BFME2 assets, GPU rendering and a frame_pre_draw for the choice of a model's version",
    "standing_water_test.gd": "manual: requires private retail assets and GPU water rendering",
    "ini_error_in_extension_test.gd": "manual: requires private retail assets (a synthetic mod INI over a retail map)",
    "map_fog_cleared_test.gd": "manual: requires private retail assets (the fog of a retail map)",
    "map_water_ini_error_test.gd": "manual: requires private retail assets (a synthetic mod water.ini over a retail map)",
    "map_weather_ini_error_test.gd": "manual: requires private retail assets (a synthetic mod weather.ini over a retail map)",
    **dict.fromkeys(scripts("bfme1_hud bfme1_map_memory bfme1_plot bfme1_quit bfme1_castle_path bfme1_skirmish_ui bfme1_menu_backdrop bfme1"),
                    "manual: needs a private BFME1 installation"),
    **dict.fromkeys(scripts("""
        asset_pack_house_color audio_stress backlog3_focus bfme2camp1 buildperf cah_awards_display camp2 campsave1 floating_money_text fx_batch_capacity
        apt_view3d_visibility game_world_free hero_radius_cursor hudredraw hud_globe_visibility menustyle_native menustyle net_uber netlag1 occlude1 opts4 opts5
        macos_trackpad menu_backdrop_return packed_model_texture parallel_loading pathperf1_render perf3_cull perfclient_views play3 player_house_color player_message_log
        pose_buffer pose_buffer_cull_query pose_buffer_query_trigger
        renderwait1_teardown road_shading selperf shellfix1 spellbook_reload terrain_lighting uberjoin1 ui4_resize
        controller_main_menu formation_placement mixed_formation_placement online16_fix_bridge p16_ui_dictionary
        p16_ui_legacy_shape spellbook_rightclick cah_camera_retail shellfb1_cursor shellfb1_spell_store_escape
    """) | {"object_corpus_sweep.gd"}, "manual: needs private RotWK/BFME2 assets and game/frame setup"),
    **dict.fromkeys(scripts("""
        apt_canvas_pixel buff_glow_follow building_damage_fx building_render camera_distance_fade client_layer_shroud fx_render gamma_composite glow hud_image_mode_pixel instance_tint
        menu_backdrop_resize object_shadow_building object_shadow_instances object_shadow_render online_branding
        pro_camera pro_camera_bokeh radial_background raised_overlay render_thread_effects render4 road_shader shader shader_warmup tangent_convention
    """), "manual: GPU/window/render readback required (some also need retail assets)"),
    "pingwheel_test.gd": "manual: mixed UI/timer checks and retail skirmish/hash runs; not wholly asset-free",
    "replay_refusal_test.gd": "manual: mixed stub checks and retail replay subprocess; not wholly asset-free",
    "windows_crash_test.gd": "manual: destructive Windows debug crash/minidump probe; explicit opt-in required",
    "edainfactions1_test.gd": "manual: needs the Edain 4.8.5.3 install (OPENBFME_EDAIN_INSTALL); without it the script only parses",
    "unit_upgrade_visuals_test.gd": "manual: GPU readback of real unit upgrade materials; needs the retail files",
}
ENGINE_ERRORS = re.compile(r"(?m)^\s*(?:SCRIPT ERROR|ERROR):")


def test_every_gdscript_is_inventoried():
    inventory = (REPO / "docs/GDSCRIPT_TESTS.md").read_text(encoding="utf-8")
    for project, owners in (("launcher", LAUNCHER_OWNERS), ("godot", GAME_OWNERS)):
        found = {p.name for p in (REPO / project / "tests").glob("*.gd")}
        groups = [set(owners)] if project == "launcher" else [set(owners), set(SUPPORT), set(ALLOWLIST), CI_GATES, set(DENYLIST)]
        owned = set().union(*groups)
        assert found == owned, f"{project}: uninventoried={sorted(found - owned)}, stale={sorted(owned - found)}"
        assert sum(map(len, groups)) == len(owned), "a script has more than one owner"
        for name in found:
            assert f"| `{project}/tests/{name}` |" in inventory, f"undocumented script: {project}/{name}"
        for name, runner in owners.items():
            source = (REPO / runner).read_text(encoding="utf-8")
            # Launcher integration entry points delegate to their argument-aware CLI runners.
            if name in {"oauth_integration_test.gd", "social_client_test.gd"}:
                delegate = "test_launcher_oauth.py" if name.startswith("oauth") else "test_launcher_social.py"
                assert delegate in source
                source = (REPO / "tools/release" / delegate).read_text(encoding="utf-8")
            assert name in source, f"{runner} no longer invokes {name}"
    for name, consumer in SUPPORT.items():
        assert name in (REPO / consumer).read_text(encoding="utf-8"), f"unused fixture: {name}"
    assert "res://tests/online_social_node.tscn" in (REPO / "tools/net/test_online_social_node.py").read_text()
    assert all(DENYLIST.values()), "every exclusion needs a reason"
    for name in ALLOWLIST:
        assert re.search(r"^extends SceneTree\s*$", (GAME / "tests" / name).read_text(), re.MULTILINE), name


@pytest.fixture(scope="module")
def godot(tmp_path_factory):
    binary = shutil.which(os.environ.get("GODOT", "godot"))
    if not binary:
        pytest.skip("SKIP LOUDLY: Godot 4.7.2 is required")
    version = subprocess.run([binary, "--version"], capture_output=True, text=True, timeout=15, check=True).stdout
    if not version.startswith("4.7.2."):
        pytest.skip(f"SKIP LOUDLY: Godot 4.7.2 required; found {version.strip()}")
    extension = {"linux": "openbfme.linux.template_debug.x86_64.so", "win32": "openbfme.windows.template_debug.x86_64.dll",
                 "darwin": "openbfme.macos.template_debug.universal.dylib"}.get(sys.platform)
    libraries = [GAME / "bin" / extension] if extension else []
    if sys.platform == "darwin":
        libraries.append(GAME / "bin/openbfme.macos.template_debug.arm64.dylib")
    if not any(path.is_file() for path in libraries):
        pytest.skip("SKIP LOUDLY: build the host OpenBFME GDExtension before running game scripts")
    result = subprocess.run([binary, "--headless", "--path", str(GAME), "--editor", "--import"],
                            env=isolated_environment(tmp_path_factory.mktemp("gdscript-import")),
                            capture_output=True, text=True, timeout=30, check=False)
    output = result.stdout + result.stderr
    assert result.returncode == 0 and not ENGINE_ERRORS.search(output), output
    return binary


def isolated_environment(tmp_path):
    env = dict(os.environ, HOME=str(tmp_path), USERPROFILE=str(tmp_path), XDG_DATA_HOME=str(tmp_path / "data"),
               XDG_CONFIG_HOME=str(tmp_path / "config"), XDG_CACHE_HOME=str(tmp_path / "cache"),
               APPDATA=str(tmp_path / "appdata"), LOCALAPPDATA=str(tmp_path / "localappdata"),
               OPENBFME_GAME_USER_DIR=str(tmp_path / "game-user"))
    for name in ("BFME1_INSTALL", "BFME2_INSTALL", "ROTWK_INSTALL", "DISPLAY", "WAYLAND_DISPLAY"):
        env.pop(name, None)
    return env


def check_result(result):
    output = result.stdout + result.stderr
    # A Godot assert/parse error can otherwise leave a process exiting zero.
    assert not ENGINE_ERRORS.search(output), output
    assert result.returncode == 0 and not re.search(r"\bSKIP\b", output), output


@pytest.mark.parametrize("script", sorted(ALLOWLIST))
def test_game_script(script, godot, tmp_path):
    command = [godot, "--headless", "--path", str(GAME), "--script", f"res://tests/{script}"]
    result = subprocess.run(command, env=isolated_environment(tmp_path), capture_output=True, text=True,
                            timeout=SCRIPT_TIMEOUT, check=False)
    check_result(result)


def test_game_environment_excludes_retail_and_window(monkeypatch, tmp_path):
    names = ("BFME1_INSTALL", "BFME2_INSTALL", "ROTWK_INSTALL", "DISPLAY", "WAYLAND_DISPLAY")
    for name in names:
        monkeypatch.setenv(name, "must-not-be-used")
    assert not set(names) & isolated_environment(tmp_path).keys()


@pytest.mark.parametrize(("status", "output"), [(1, "FAIL"), (0, "SCRIPT ERROR: assertion failed"),
                                             (77, "SCRIPT ERROR: parse failed\nSKIP"), (0, "SKIP: incomplete checks"), (77, "SKIP")])
def test_game_failure_is_not_a_skip(status, output):
    with pytest.raises(AssertionError):
        check_result(subprocess.CompletedProcess([], status, output, ""))


def test_hud_install_gates_playing_state_and_caster_seek():
    src = (GAME / "scripts" / "game.gd").read_text(encoding="utf-8")

    def extract_func(name: str) -> str:
        m = re.search(rf"^func {re.escape(name)}\([^\n]*\n(?:(?:[ \t].*|)\n)*", src, re.M)
        assert m, f"missing func {name}"
        return m.group(0)

    enter_game = extract_func("_enter_game")
    install_hud = extract_func("_install_hud")
    caster_seek = extract_func("_caster_seek")

    # _install_hud must return bool and fail + free hud on both missing camera_start and attach failure.
    assert install_hud.splitlines()[0].endswith("-> bool:")
    assert "if not start.has(\"camera_start\"):\n\t\thud.queue_free()\n\t\t_fail(" in install_hud
    assert "if not r.ok:\n\t\thud.queue_free()\n\t\t_fail(" in install_hud
    assert "\treturn true\n" in install_hud

    # _enter_game must gate auto-advance and State.PLAYING on _install_hud(rep).
    hud_idx = enter_game.find("if not _install_hud(rep):")
    adv_idx = enter_game.find("_world.set_auto_advance(true)")
    play_idx = enter_game.find("_state = State.PLAYING")
    assert hud_idx != -1 and adv_idx != -1 and play_idx != -1
    assert hud_idx < adv_idx and hud_idx < play_idx

    # _caster_seek must guard _hud after replay restart's _enter_game(rep).
    restart_idx = caster_seek.find("_enter_game(rep)")
    guard_idx = caster_seek.find("if _state != State.PLAYING or _hud == null:", restart_idx)
    free_cam_idx = caster_seek.find("_hud.set_free_camera(", restart_idx)
    assert restart_idx != -1 and guard_idx != -1 and free_cam_idx != -1
    assert restart_idx < guard_idx < free_cam_idx


def test_options_screen_save_failure_keeps_page_open_and_omits_success_log():
    src = (GAME / "scripts" / "openbfme_options_screen.gd").read_text(encoding="utf-8")
    m = re.search(r"^func close\(keep: bool\) -> void:\n(?:(?:[ \t].*|)\n)*", src, re.M)
    assert m, "missing func close(keep: bool)"
    close_body = m.group(0)

    # Display save failure must return before mutating shared settings, logging "accepted and saved", or closing.
    disp_err = close_body.find("if not changed.is_empty() and not settings_path.is_empty() and not _pending.save_keys(settings_path, changed):")
    disp_mutate = close_body.find("settings.from_dict(values)")
    disp_ok = close_body.find('print("GAME DISPLAY accepted and saved:')
    assert disp_err != -1 and disp_mutate != -1 and disp_ok != -1 and disp_err < disp_mutate < disp_ok
    disp_block = close_body[disp_err:disp_mutate]
    assert "\t\t\treturn\n" in disp_block
    assert "_save_error =" in disp_block

    # Options.ini commit failure must return before logging "accepted and saved" or closing the page.
    opt_err = close_body.find("if not w.get(\"ok\", false):")
    opt_ok = close_body.find('print("GAME OPTIONS accepted and saved:')
    assert opt_err != -1 and opt_ok != -1 and opt_err < opt_ok
    opt_block = close_body[opt_err:opt_ok]
    assert "\t\t\t\treturn\n" in opt_block
    assert "_save_error =" in opt_block

    # _spec() must surface _save_error in the note shown on the page.
    assert "if not _save_error.is_empty():" in src
