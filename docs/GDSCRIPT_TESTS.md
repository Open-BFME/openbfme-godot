# GDScript test inventory

Use Python 3.13, `tools/requirements-test.txt` and Godot 4.7.2 (`GODOT` names
the editor executable). The full tools suite additionally needs Capstone and
pefile (see `tools/README.md`).

```sh
python -m pytest -n 6 --dist worksteal -q -p no:cacheprovider tools --durations=20 -ra
python -m pytest -q -rs tools/test_gdscript.py
```

## Mission-script manual checks

| Script | Scheduling | Coverage |
|---|---|---|
| `godot/tests/buff_glow_follow_test.gd` | Manual only; no generic pytest runner | Denied here: GPU/window/render readback required (some also need retail assets). |
| `godot/tests/mission_script_presentation_test.gd` | Manual: mounted retail data; rendered capture optional | Opening reveal reaches terrain shroud; additive marker lifecycle |
| `godot/tests/tutorial_builders_test.gd` | Manual: mounted retail data | Both authored porters create and complete tower construction |

## Scheduling policy

The manual native HUD grayscale fixture is separate from the GDScript runner:

```sh
python godot/tests/hud_grayscale_test.py --bindings-build engine/build --scratch workspace/gray-check --godot "$GODOT"
```

On macOS with a configured native bindings build, it compiles a scratch extension
and executes the production `grayTextureFor` body using real Godot CPU Images.
A recording texture boundary checks that grayscale requests cause one grayscale
upload and no color upload/readback; exact luminance/alpha, source immutability,
cache identity, both request orders, mipmaps and missing/empty images are checked.
Synthetic BC3/DXT5 mip blocks also pin exact decompressed grayscale/alpha bytes
and verify that the cached compressed image's format and bytes stay unchanged.
`--source-ref <old-ref>` runs the same assertions against a prior revision (the
pre-fix code fails the upload/readback checks). No retail files or GPU are used;
this is neither a rendered HUD test nor a GPU timing benchmark. It reuses only
the bindings archive and never replaces the game extension. Logs and results
remain under the requested new scratch directory.

The manual packed-texture CPU oracle is also separate from the GDScript runner:

```sh
python godot/tests/packed_texture_merge_test.py --build-dir engine/build --scratch workspace/packed-merge-check --godot "$GODOT"
```

On macOS, Linux and Windows it reuses the configured godot-cpp archive and builds a scratch extension
containing the actual packed loader. Use a native build for the same host/architecture
and a matching Godot executable; compile flags come from `compile_commands.json`.
GNU-style compilers and MSVC/clang-cl are supported. `--bindings-library <archive>`
selects a specific matching archive when `build/bin` contains several configurations.
No normal build or post-build commands run, and outputs stay in the new scratch
directory. All 65,536 channel pairs are compared with
Godot's previous C++ `get_pixel`/`set_pixel` Color operations, including PNG alpha
replacement. Full JPEG/PNG loads at 256, 512 and 1024 pixels compare exact output
bytes, RGB-only masks and nearest resizing. Direct short/oversized mask checks
require a named error and unchanged image/mask bytes at the internal RGBA8 boundary. Read counters require supplied JPEG
bytes to avoid rereading the file; invalid supplied bytes must fail even when a
valid file exists. Valid/corrupt DDS precedence, missing JPEGs and corrupt or
unreadable companions are checked. Rounded RGB and multiplied-alpha alternatives
must differ from the original oracle. `--baseline-ref <pre-change-ref>` loads the
exact earlier loader, adding only an ignored fourth argument for the probe; the
default counterfactual restores its per-pixel loop and JPEG reread. An optional
`--bindings-source <godot-cpp-dir>` repairs moved bindings include paths.

This manual fixture needs no retail files, window or GPU. It isolates HOME/XDG
and game user directories, records commands/results under a new scratch folder,
and never replaces the game's extension. Expected corrupt-image decoder errors
are allowed explicitly; other engine/script errors fail. Diagnostic timings cover
synthetic CPU decode/merge work only, with no performance threshold or gameplay
frame-time claim. Both editions use this presentation path; the existing S-1482
retail-merge inference remains unchanged. `packed_model_texture_test.gd` remains
manual with private assets and covers model-builder/material-factory integration,
corrupt JPEG/PNG retry and the S-1482 report.

The launcher coverage gap is closed by the existing release pytest runners,
including the resource-limited write-failure regression and the argument-aware
social/OAuth fixtures. Every launcher entry point is listed below.

For the game, **inventory is not permission to execute**. `ALLOWLIST`,
`CI_GATES` and `DENYLIST` in `tools/test_gdscript.py` are explicit and disjoint.
Only the five allowlisted game scripts are parametrized by that runner.
They need no private retail assets, window, GPU, pixel readback or guessed
frame delays. Bundled source resources (e.g. application icons) and the built
host GDExtension are still required. Missing Godot/native-build prerequisites
are loud skips. Each subprocess has a **20-second timeout**, with a separate
30-second editor-import budget. An allowlisted script printing SKIP, returning
77, reporting an engine/script error or exiting nonzero **fails**, not skips.

The reviewer's 12 existing CI Godot gates are explicitly denied here: smoke,
start, end, net_end, stealth_gate, audio, opts1, opts2, saveui1, opts6,
new_game_loading_art and menufix2. Their existing CI runner supplies their
own prerequisites; do not duplicate them in plain pytest. `run_tests.bat`
also invokes the smoke gate locally.

Other retail, rendered, mixed-phase and destructive scripts are inventoried as
**manual only**, with a reason. These are not automated coverage and do not
inflate pytest's skip count. Installing retail files, setting DISPLAY or
`OPENBFME_CRASH_TESTS`, or passing a window option cannot enable them in this
runner. The old `--gdscript-window` option and generic crash subprocess
collection have been removed. For an intentional manual run, use the command
in the individual script's header (normally `godot --path godot --script
res://tests/<file>`), on a host with its stated prerequisites. In particular,
do not invoke the Windows crash probe except in a dedicated Windows debug
crash/minidump validation session with explicit opt-in.

The game runner strips BFME1_INSTALL, BFME2_INSTALL, ROTWK_INSTALL, DISPLAY and
WAYLAND_DISPLAY from its isolated subprocess environment. Existing specialized
fixture runners are retained, not wrapped or duplicated. Support scripts,
scene helpers and rendered walks remain owned by their listed consumer.

`test_every_gdscript_is_inventoried` runs without Godot. It rejects missing,
stale or duplicate classifications, missing documentation rows, broken fixture
references and exclusions without reasons. Adding a file requires an explicit
scheduling/ownership decision; it is never automatically promoted to execution.

## Launcher inventory

| Script | Runner | Coverage/prerequisites |
| --- | --- | --- |
| `launcher/tests/aio_progress_test.gd` | `tools/release/test_aio.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/background_play_test.gd` | `tools/release/test_launcher.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/bfme1_assets_test.gd` | `tools/release/test_aio.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/bfme1_offer_test.gd` | `tools/release/test_aio.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/bounded_read_test.gd` | `tools/release/test_onezip.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/crypto_test.gd` | `tools/release/test_launcher.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/external_open_test.gd` | `tools/release/test_external_open.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/first_run_test.gd` | `launcher/tests/test_first_run.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/install_paths_test.gd` | `tools/release/test_install_paths.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/instance_lock_parser_test.gd` | `tools/release/test_instance_lock.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/instance_lock_test.gd` | `tools/release/test_instance_lock.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/layout_test.gd` | `tools/release/test_launcher.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/l10n_test.gd` | `tools/l10n/test_l10n.py` | The text catalog's runtime on the generated catalog and synthetic patterns; no game files. |
| `launcher/tests/lobby_list_test.gd` | `tools/release/test_launcher.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/crash_upload_test.gd` | `tools/release/test_crash_upload.py` | Lane CRASHACT-1: the launcher's crash reports; the runner supplies a fake loopback crash service and the game's Options.ini folder. |
| `launcher/tests/log_privacy_test.gd` | `tools/release/test_launcher.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/macos_cache_test.gd` | `tools/release/test_macplay.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/macos_helper_probe_test.gd` | `tools/release/test_macplay.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/macos_platform_test.gd` | `tools/release/test_macos_platform.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/macos_preview_test.gd` | `tools/release/test_launcher.py` | Portable checks run; native macOS-only phase is an explicit skip elsewhere. |
| `launcher/tests/macplay_test.gd` | `tools/release/test_macplay.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/mod_catalog_test.gd` | `tools/release/test_mods.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/mods_window_test.gd` | `tools/release/test_mods.py` | Offline Mods screen with a test catalogue. Reopening Mods and returning focus both refresh the shared presentation switches. |
| `launcher/tests/christmas_patch_test.gd` | `tools/release/test_christmas_patch.py` | Builds the Christmas pack from a patch and invented game archives; changed game files, damaged patches, cancel, links and foreign folders leave the old pack alone. |
| `launcher/tests/openbfme_mod_packs_test.gd` | `tools/release/test_mods.py` | Christmas card counts, missing and unmarked packs, legacy folder and shared selection. |
| `launcher/tests/openbfme_mods_test.gd` | `tools/release/test_mods.py` | Presentation mod discovery, reserved and duplicate IDs, links, editions, script failures and launch arguments. |
| `launcher/tests/oauth_integration_test.gd` | `tools/release/test_launcher.py` | Delegates to test_launcher_oauth.py; loopback provider/SQLite fixtures; loud skip without Node. |
| `launcher/tests/oauth_test.gd` | `tools/release/test_launcher.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/replay_association_test.gd` | `tools/release/test_replay_open.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/replay_open_test.gd` | `tools/release/test_replay_open.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/self_restart_test.gd` | `tools/release/test_launcher_restart.py` | When an open launcher window may close itself for a newer launcher, and what keeps it open. A waiting process stands in for the update helper. |
| `launcher/tests/social_client_test.gd` | `tools/release/test_launcher.py` | Delegates to test_launcher_social.py; loopback social fixture. |
| `launcher/tests/social_launch_test.gd` | `tools/release/test_launcher.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/social_ui_test.gd` | `tools/release/test_launcher.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/unit_test.gd` | `tools/release/test_launcher.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/update_fault_test.gd` | `tools/release/test_launcher_updates.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/update_status_test.gd` | `tools/release/test_launcher.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/verifyfiles_test.gd` | `tools/test_verifyfiles.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/verifyfiles_window_test.gd` | `tools/test_verifyfiles_window.py` | Existing launcher fixture/arguments and platform prerequisites retained. |
| `launcher/tests/write_failure_test.gd` | `tools/release/test_launcher.py` | Linux RLIMIT_FSIZE=4096 subprocess, ignored SIGXFSZ, --write-limited; both assertions must pass. |
| `launcher/tests/display_test.gd` | `tools/release/test_launcher_display.py` | Isolated launcher UI signals, shared game display reader, safe edits, refresh, fullscreen viewport sizing and Cancel. No retail assets. |

The OAuth integration's missing-Node reason starts with **SKIP LOUDLY: launcher
OAuth integration needs Node.js with node:sqlite support**, and explains how to
set NODE/PATH. Run pytest with `-ra` or `-rs` to display it. The regression
`test_oauth_without_node_skips_loudly` empties PATH and removes NODE before
calling the actual collection wrapper; it must skip before starting fixtures.
When Node is available, this remains the real integration, not a mock pass.

## Game inventory

“Existing CI Godot gate” below means the already-scheduled gate identified by
the reviewer, not a new pytest invocation. “Manual only” means no automated
runner is claimed. All paths below are relative to the repository root.

| Script | Runner/consumer | Scheduling decision |
| --- | --- | --- |
| `godot/tests/app_icon_test.gd` | `tools/test_gdscript.py::test_game_script` | Allowlisted: bundled application icon resources; headless, 20 s timeout. |
| `godot/tests/apt_view3d_visibility_test.gd` | Manual only; no generic pytest runner | Both editions: native paired View3D viewport visibility, retained cached/partial/empty canvas, tree exit/reentry, hidden pose uploads with unchanged instancer clocks, child-first teardown; private RotWK/BFME2 data, headless supported. |
| `godot/tests/apt_canvas_pixel_test.gd` | Manual only; no generic pytest runner | Denied here: GPU/window/render readback required (some also need retail assets). |
| `godot/tests/asset_pack_house_color_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup; `godot --headless --path godot --script res://tests/asset_pack_house_color_test.gd` (a pack's team-colour mask is the one recoloured). |
| `godot/tests/audio_stress_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/audio_test.gd` | Existing CI Godot gate | Denied here: already scheduled by CI; use its existing asset/window setup. |
| `godot/tests/backlog3_focus_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/building_damage_fx_test.gd` | Manual only; no generic pytest runner | Denied here: GPU/window/render readback required (some also need retail assets). |
| `godot/tests/bfme1_castle_path_test.gd` | Manual only; no generic pytest runner | Denied here: needs a private BFME1 installation. |
| `godot/tests/bfme1_hud_test.gd` | Manual only; no generic pytest runner | Denied here: needs a private BFME1 installation. |
| `godot/tests/bfme1_launch_args_test.gd` | `tools/test_gdscript.py::test_game_script` | Allowlisted: command-line parsing only; no game is started; headless, 20 s timeout. |
| `godot/tests/bfme1_map_memory_test.gd` | Manual only; no generic pytest runner | Denied here: needs a private BFME1 installation. |
| `godot/tests/bfme1_plot_test.gd` | Manual only; no generic pytest runner | Denied here: needs a private BFME1 installation. |
| `godot/tests/bfme1_quit_test.gd` | Manual only; no generic pytest runner | Denied here: needs a private BFME1 installation. |
| `godot/tests/bfme1_skirmish_ui_test.gd` | Manual only; no generic pytest runner | Denied here: needs private BFME1 assets; GPU run captures the retail skirmish and dropdowns. |
| `godot/tests/bfme1_test.gd` | Manual only; no generic pytest runner | Denied here: needs a private BFME1 installation. |
| `godot/tests/bfme1_menu_backdrop_test.gd` | Manual only; no generic pytest runner | Denied here: needs `BFME1_INSTALL` and GPU rendering; checks JPEG/PNG textures, the looping alpha movie, logo composition at four resolutions, repeated Skirmish/Options returns, and gameplay/menu transitions. |
| `godot/tests/building_render_test.gd` | Manual only; no generic pytest runner | Denied here: GPU/window/render readback required (some also need retail assets). |
| `godot/tests/buildperf_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/cah_awards_display_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/cah_camera_retail_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/cah_camera_test.gd` | `tools/test_gdscript.py::test_game_script` | Allowlisted: camera geometry against synthetic bounds; headless, 20 s timeout. |
| `godot/tests/cheat_panel_test.gd` | `tools/test_gdscript.py::test_game_script` | Allowlisted: local Cheat Mode selections with a synthetic roster and temporary settings; headless, 20 s timeout. |
| `godot/tests/camp2_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/bfme2camp1_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/camera_distance_fade_test.gd` | Manual only; no generic pytest runner | Denied here: GPU/window/render readback required (some also need retail assets). |
| `godot/tests/campsave1_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/caster_director_test.gd` | `tools/caster/test_caster_godot.py` | Existing argument-aware fixture runner; its prerequisites still apply. |
| `godot/tests/caster_director_walk.gd` | `godot/scripts/game_replay.gd` | Support/opt-in walk, not an independently scheduled test. |
| `godot/tests/caster_end_fixture.gd` | `tools/caster/test_caster_godot.py` | Existing argument-aware fixture runner; its prerequisites still apply. |
| `godot/tests/caster_live_walk.gd` | `godot/scripts/game.gd` | Support/opt-in walk, not an independently scheduled test. |
| `godot/tests/caster_overlay_test.gd` | `tools/caster/test_caster_godot.py` | Existing argument-aware fixture runner; its prerequisites still apply. |
| `godot/tests/caster_overlay_walk.gd` | `godot/scripts/game_replay.gd` | Support/opt-in walk, not an independently scheduled test. |
| `godot/tests/caster_pip_walk.gd` | `godot/scripts/game_replay.gd` | Support/opt-in walk, not an independently scheduled test. |
| `godot/tests/caster_transport_walk.gd` | `godot/scripts/game_replay.gd` | Support/opt-in walk, not an independently scheduled test. |
| `godot/tests/caster_vision_test.gd` | `tools/caster/test_caster_godot.py` | Existing argument-aware fixture runner; its prerequisites still apply. |
| `godot/tests/child_output.gd` | `godot/tests/opts2_test.gd` | Fixture of its runner; not scheduled separately by pytest. The text of a child process with the same line ends on every system; every test that compares a child's lines uses it. |
| `godot/tests/child_output_test.gd` | `tools/test_gdscript.py::test_game_script` | Allowlisted: asset-free; Windows, Linux and macOS line ends of a child's output, and a real child (Godot's `--version`). |
| `godot/tests/controller_main_menu_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/controller_menu_test.gd` | `tools/test_gdscript.py::test_game_script` | Allowlisted: controller menu mapping against a stub shell; headless, 20 s timeout. |
| `godot/tests/controller_routing_test.gd` | `tools/test_gdscript.py::test_game_script` | Allowlisted: controller input routing and scaled, letterboxed pointer motion/clicks; headless, 20 s timeout. |
| `godot/tests/crash_upload_test.gd` | `tools/release/test_crash_upload.py` | Lane CRASHACT-1: crash report filtering, queue, toggle and upload; the runner supplies `--stage`, `--options-file` and a fake loopback crash service. |
| `godot/tests/crash_log_test.gd` | `tools/release/test_launcher.py` | Existing argument-aware fixture runner; its prerequisites still apply. |
| `godot/tests/end_test.gd` | Existing CI Godot gate | Denied here: already scheduled by CI; use its existing asset/window setup. |
| `godot/tests/external_open_test.gd` | `tools/release/test_external_open.py` | Existing argument-aware fixture runner; its prerequisites still apply. |
| `godot/tests/floating_money_text_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/formation_placement_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/friends_walk.gd` | `godot/scripts/online_walk.gd` | Support/opt-in walk, not an independently scheduled test. |
| `godot/tests/fx_batch_capacity_test.gd` | Manual only, headless or rendered | Requires private RotWK/BFME2 assets for FXPlayer setup. Checks capacity and visible counts through particle growth and decay. |
| `godot/tests/fx_render_test.gd` | Manual only; no generic pytest runner | Denied here: GPU/window/render readback required (some also need retail assets). |
| `godot/tests/game_world_free_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/gamma_composite_test.gd` | Manual only; no generic pytest runner | Denied here: GPU/window/render readback required (some also need retail assets). |
| `godot/tests/glow_test.gd` | Manual only; no generic pytest runner | Denied here: GPU/window/render readback required (some also need retail assets). |
| `godot/tests/hero_radius_cursor_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/hud_image_mode_pixel_test.gd` | Manual only; no generic pytest runner | Denied here: GPU/window/render readback required (some also need retail assets). |
| `godot/tests/hud_globe_visibility_test.gd` | Manual only; no generic pytest runner | Both editions: native Palantir viewport movie/player/HUD hide/reveal, cached canvas, empty canvas, visible teardown, shared-shell attach/detach and continued rendering, unchanged simulation; private RotWK/BFME2 data, headless supported. |
| `godot/tests/hudredraw_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/install_paths_test.gd` | `tools/release/test_install_paths.py` | Existing argument-aware fixture runner; its prerequisites still apply. |
| `godot/tests/instance_tint_test.gd` | Manual only; no generic pytest runner | Denied here: GPU/window/render readback required (some also need retail assets). |
| `godot/tests/language_warning_test.gd` | `tools/release/test_language_warning.py` | The unchecked-language warning box (#77): text, Copy details, the per-install dismissal and hostile `%` sequences; headless. |
| `godot/tests/match_ring_handoff_test.gd` | `tools/test_gdscript.py::test_game_script` | Allowlisted for the Skirmish backdrop handoff with a synthetic mount and shell. Headless, 20 s timeout. |
| `godot/tests/menu_backdrop_resize_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and GPU/window/render readback; run both `BACKDROP_TEST_STYLE=rotwk` and `BACKDROP_TEST_STYLE=bfme2` explicitly. |
| `godot/tests/menu_backdrop_return_test.gd` | Manual only, with RotWK and BFME2 installed | Checks that returning to the main menu keeps the backdrop through skipped renders and plays its fade. |
| `godot/tests/menufix2_test.gd` | Existing CI Godot gate | Denied here: already scheduled by CI; use its existing asset/window setup. |
| `godot/tests/menustyle_native_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/menustyle_settings_test.gd` | `tools/test_gdscript.py::test_game_script` | Allowlisted: temporary Options.ini and shell/game spies; headless, 20 s timeout. |
| `godot/tests/menustyle_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/mixed_formation_placement_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/net_end_test.gd` | Existing CI Godot gate | Denied here: already scheduled by CI; use its existing asset/window setup. |
| `godot/tests/net_score_continue_test.gd` | `tools/test_gdscript.py::test_game_script` | Allowlisted: score transitions against shell/audio stubs; headless, 20 s timeout. |
| `godot/tests/net_uber_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/netlag1_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/new_game_loading_art_host.gd` | `godot/tests/new_game_loading_art_test.gd` | CI gate's helper/child; not scheduled separately by pytest. |
| `godot/tests/new_game_loading_art_test.gd` | Existing CI Godot gate | Denied here: already scheduled by CI; use its existing asset/window setup. |
| `godot/tests/object_corpus_sweep.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/object_shadow_building_test.gd` | Manual only; no generic pytest runner | Denied here: GPU/window/render readback required (some also need retail assets). |
| `godot/tests/object_shadow_instances_test.gd` | Manual only; no generic pytest runner | Denied here: GPU/window/render readback required (some also need retail assets). |
| `godot/tests/detail_tiers_test.gd` | `tools/test_gdscript.py::test_game_script` | Allowlisted: Options' Terrain and Shader Detail reach GameWorld and the terrain shader; synthetic detail levels and shell/game stubs; headless, 20 s timeout. |
| `godot/tests/object_shadow_margin_test.gd` | `tools/test_gdscript.py::test_game_script` | Allowlisted: W3DInstancer shadow pose margin and object_shadows.gd LOD wiring without retail assets; headless, 20 s timeout. |
| `godot/tests/object_shadow_render_test.gd` | Manual only; no generic pytest runner | Denied here: GPU/window/render readback required (some also need retail assets). |
| `godot/tests/occlude1_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets (a retail model in W3DInstancer); `godot --headless --path godot --script res://tests/occlude1_test.gd`. |
| `godot/tests/online16_fix_bridge_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/online_branding_test.gd` | Manual only; no generic pytest runner | Denied here: GPU/window/render readback required (some also need retail assets). |
| `godot/tests/online_hostile_test.gd` | `tools/net/test_online_hostile.py` | Existing argument-aware fixture runner; its prerequisites still apply. |
| `godot/tests/online_identity_test.gd` | `tools/net/test_online_identity.py` | Existing argument-aware fixture runner; its prerequisites still apply. |
| `godot/tests/online_invite_test.gd` | `tools/net/test_online_invite.py` | Existing argument-aware fixture runner; its prerequisites still apply. |
| `godot/tests/online_list_client_test.gd` | `tools/test_gdscript.py::test_game_script` | Allowlisted: the native list client against synthetic responses; headless, 20 s timeout. |
| `godot/tests/online_list_test.gd` | `tools/test_gdscript.py::test_game_script` | Allowlisted: online list parsing and paging against synthetic responses; headless, 20 s timeout. |
| `godot/tests/online_lobby_redirect_test.gd` | `tools/net/test_online_lobby_redirect.py` | Existing argument-aware fixture runner; its prerequisites still apply. |
| `godot/tests/online_reports_test.gd` | `tools/net/test_online_reports.py` | Existing argument-aware fixture runner; its prerequisites still apply. |
| `godot/tests/online_social_node.gd` | `godot/tests/online_social_node.tscn` | Scene helper; tools/net/test_online_social_node.py drives this scene. |
| `godot/tests/online_social_test.gd` | `tools/net/test_online_social_ui.py` | Existing argument-aware fixture runner; its prerequisites still apply. |
| `godot/tests/online_stats_test.gd` | `tools/net/test_online_stats.py` | Existing argument-aware fixture runner; its prerequisites still apply. |
| `godot/tests/online_war_phase_test.gd` | `tools/test_gdscript.py::test_game_script` | Allowlisted: asset-free battle seat selection keeps AI tactical participants out of relay tickets; headless, 20 s timeout. |
| `godot/tests/online_war_walk.gd` | `godot/scripts/online_walk.gd` | Two-peer relay war fixture; `tools/net/online_war_test.sh` supplies the local lobby, relay and game data. Not a generic pytest game test. |
| `godot/tests/http_timed_test.gd` | `tools/net/test_http_timed.py` | Argument-aware fixture runner (a fake server that answers late or never); needs Godot. |
| `godot/tests/opts1_test.gd` | Existing CI Godot gate | Denied here: already scheduled by CI; use its existing asset/window setup. Checks both RotWK and BFME2 presentation sources in menus and a live game. |
| `godot/tests/options_open_test.gd` | Manual only; no generic pytest runner | Denied here: needs the built GDExtension and private BFME1 and/or RotWK/BFME2 installations; boots audio and checks settings entry, tabs, hidden controls, footer actions and persistence. Headless runs are supported; optional `OPTIONS_OPEN_SHOTS` captures need a window/GPU. |
| `godot/tests/opts2_test.gd` | Existing CI Godot gate | Denied here: already scheduled by CI; use its existing asset/window setup. |
| `godot/tests/opts4_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/opts5_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/opts6_test.gd` | Existing CI Godot gate | Denied here: already scheduled by CI; use its existing asset/window setup. |
| `godot/tests/opts6_wait_test.gd` | `tools/release/test_external_open.py` | Existing argument-aware fixture runner; its prerequisites still apply. |
| `godot/tests/p16_ui_dictionary_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/p16_ui_legacy_shape_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/model_levels_battle_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets, a display and a GPU; two worlds fight the same battle, with and without the lighter model versions. |
| `godot/tests/model_levels_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets, a display and a GPU (the version is chosen at `frame_pre_draw`). |
| `godot/tests/packed_model_texture_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/parallel_loading_test.gd` | Manual only | Requires RotWK/BFME2 assets. Run headless with one and three client threads to compare serial and parallel Skirmish loads, progress and state hashes. |
| `godot/tests/pathperf1_render_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/perf3_cull_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/perfclient_views_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup; `godot --headless --path godot --script res://tests/perfclient_views_test.gd` (the parallel and the serial view refresh leave identical instancers). |
| `godot/tests/pose_buffer_cull_query_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and an extension build; run by `godot/tests/pose_buffer_regression.py`. |
| `godot/tests/pose_buffer_query_trigger_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and an extension build; run by `godot/tests/pose_buffer_regression.py`. |
| `godot/tests/pose_buffer_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and an extension build; run by `godot/tests/pose_buffer_regression.py`. |
| `godot/tests/pingwheel_test.gd` | Manual only; no generic pytest runner | Denied here: mixed UI/timer checks and retail skirmish/hash runs; not wholly asset-free. |
| `godot/tests/platformicon1_test.gd` | `tools/platformicon/test_make_icons.py` | Existing argument-aware fixture runner; its prerequisites still apply. |
| `godot/tests/play3_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/player_house_color_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/player_message_log_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/pro_camera_bokeh_test.gd` | Manual only; no generic pytest runner | Denied here: generated bokeh scene requires a GPU, window and render readback. |
| `godot/tests/pro_camera_test.gd` | Manual only; no generic pytest runner | Denied here: GPU/window/render readback required (some also need retail assets). |
| `godot/tests/radial_background_test.gd` | Manual only; no generic pytest runner | Denied here: GPU/window/render readback required (some also need retail assets). |
| `godot/tests/client_layer_shroud_test.gd` | Manual only; no generic pytest runner | Denied here: GPU/window/render readback required (some also need retail assets). |
| `godot/tests/raised_overlay_test.gd` | Manual only; no generic pytest runner | Denied here: GPU/window/render readback required (some also need retail assets). |
| `godot/tests/rejoin_watch_test.gd` | `tools/net/test_rejoin_watchdog.py` | Existing argument-aware fixture runner; its prerequisites still apply. |
| `godot/tests/release_message_test.gd` | `tools/release/test_release_tools.py` | Existing argument-aware fixture runner; its prerequisites still apply. |
| `godot/tests/render4_test.gd` | Manual only; no generic pytest runner | Denied here: GPU/window/render readback required (some also need retail assets). |
| `godot/tests/render_thread_effects_test.gd` | Manual only; no generic pytest runner | Denied here: GPU/window/render readback required (some also need retail assets). |
| `godot/tests/renderwait1_teardown_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/replay_args_test.gd` | `tools/release/test_replay_open.py` | Existing argument-aware fixture runner; its prerequisites still apply. |
| `godot/tests/replay_refusal_test.gd` | Manual only; no generic pytest runner | Denied here: mixed stub checks and retail replay subprocess; not wholly asset-free. |
| `godot/tests/road_shader_test.gd` | Manual only; no generic pytest runner | Denied here: GPU/window/render readback required (some also need retail assets). |
| `godot/tests/road_shading_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/save4e_flow_test.gd` | `tools/save/test_save_flow.py` | Existing argument-aware fixture runner; its prerequisites still apply. |
| `godot/tests/save_route_game.gd` | `godot/tests/save_replay_test.gd` | Fixture of its runner; not scheduled separately by pytest. |
| `godot/tests/save_route_game.gd` | `godot/tests/save_route_test.gd` | Fixture of its runner; not scheduled separately by pytest. |
| `godot/tests/save_route_test.gd` | `tools/release/test_replay_open.py` | Existing argument-aware fixture runner; its prerequisites still apply. |
| `godot/tests/saveui1_test.gd` | Existing CI Godot gate | Denied here: already scheduled by CI; use its existing asset/window setup. |
| `godot/tests/selperf_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/shader_test.gd` | Manual only; no generic pytest runner | Denied here: GPU/window/render readback required (some also need retail assets). |
| `godot/tests/shader_warmup_test.gd` | Manual only; no generic pytest runner | Denied here: GPU/window/render readback required (some also need retail assets). |
| `godot/tests/shellfb1_cursor_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/shellfb1_spell_store_escape_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/shellfix1_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/smoke_checks.gd` | `godot/tests/smoke_test.gd` | CI gate's helper/child; not scheduled separately by pytest. |
| `godot/tests/smoke_test.gd` | Existing CI Godot gate | Denied here: already scheduled by CI; use its existing asset/window setup. |
| `godot/tests/social_privacy_walk.gd` | `godot/tests/social_walk.gd` | Support/opt-in walk, not an independently scheduled test. |
| `godot/tests/social_walk.gd` | `godot/scripts/online_walk.gd` | Support/opt-in walk, not an independently scheduled test. |
| `godot/tests/spellbook_reload_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/spellbook_rightclick_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/start_test.gd` | Existing CI Godot gate | Denied here: already scheduled by CI; use its existing asset/window setup. |
| `godot/tests/stealth_gate_test.gd` | Existing CI Godot gate | Denied here: already scheduled by CI; use its existing asset/window setup. |
| `godot/tests/tangent_convention_test.gd` | Manual only; no generic pytest runner | Denied here: GPU/window/render readback required (some also need retail assets). |
| `godot/tests/terrain_lighting_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/hero_notices_test.gd` | `tools/test_gdscript.py::test_game_script` | Allowlisted: the hero notices go to the notification box, with a stub shell and HUD; headless, 20 s timeout. |
| `godot/tests/timeline_markers_test.gd` | `tools/test_gdscript.py::test_game_script` | Allowlisted: score timeline markers against a stub shell; headless, 20 s timeout. |
| `godot/tests/unit_upgrade_visuals_test.gd` | Manual only; no generic pytest runner | Denied here: GPU readback of real unit upgrade materials and forged-blade visibility; needs the retail files. |
| `godot/tests/wotr_preview_visibility_test.gd` | `tools/test_gdscript.py::test_game_script` | Allowlisted: hidden War of the Ring preview rendering and reveal; synthetic shell, no retail assets or readback; headless, 20 s timeout. |
| `godot/tests/wotr_setup_dialog_test.gd` | Manual | Retail RotWK and BFME2 presentation: historical versus freeform selection, Start refusal, modal preview hiding/input blocking and restoration; synthetic preview, private installs and built extension required; no GPU readback. |
| `godot/tests/wotr_hud_viewport_test.gd` | Manual | Retail RotWK and BFME2 strategic HUD through AptMenuPlayer: GPU artwork comparison against 4:3, repeated widescreen resizing, Fit, and fixed window-space END PHASE input including before tick/render. Requires both installs and a GPU; exits 77 without them. |
| `godot/tests/save_failure_menu_test.gd` | `tools/test_gdscript.py::test_game_script` | Allowlisted: late save refusals resume the shell and replace the loading canvas; synthetic world and shell; headless, 20 s timeout. |
| `godot/tests/uberjoin1_lan_test.gd` | `godot/tests/start_test.gd` | CI gate's helper/child; not scheduled separately by pytest. |
| `godot/tests/uberjoin1_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/ui4_resize_test.gd` | Manual only; no generic pytest runner | Denied here: needs private RotWK/BFME2 assets and game/frame setup. |
| `godot/tests/update_handover_test.gd` | `tools/release/test_onezip.py` | Existing argument-aware fixture runner; its prerequisites still apply. |
| `godot/tests/weatherfx_test.gd` | `tools/test_gdscript.py::test_game_script` | Allowlisted: the Enhanced weather's effects against a stub GameWorld and synthetic images (lane WEATHERFX-2: no weather outside a live game, the menus' Original / Enhanced check; lane INGAMEBG-1: the in-game panels' backdrop check); headless, 20 s timeout. |
| `godot/tests/christmas_lockstep_test.gd` | Manual | Compare 3,000 RotWK frames in solo and mixed loopback games with a local pack and a plain client. See the [Christmas README](../godot/openbfme-mods/christmas/README.md). |
| `godot/tests/christmas_mod_test.gd` | `tools/test_gdscript.py::test_game_script` | Menu exit and return, the game's own menu music, no sound of its own, weather detail, sleigh mesh, flyby and teardown. Also runs with a display and Dummy audio. |
| `godot/tests/openbfme_mod_packs_test.gd` | `tools/test_gdscript.py::test_game_script` | Restart-only Options, CLI suppression, safe migration, inventory and edition checks, script activation and mod ID conflicts. |
| `godot/tests/windows_crash_test.gd` | Manual only; no generic pytest runner | Denied here: destructive Windows debug crash/minidump probe; explicit opt-in required. |
| `godot/tests/water_normal_test.gd` | Manual only; no generic pytest runner | GPU rendering; synthetic textures, no retail assets. |
| `godot/tests/w3d_fade_test.gd` | Manual only | Rendered RotWK with retail assets. Checks intermediate opacity against both endpoints, AA settings, sorting bounds and return to solid rendering. |
| `godot/tests/w3d_shader_reuse_test.gd` | `godot/tests/w3d_shader_reuse_test.py` | Dedicated scratch native extension; real material factories, resource identity, sampler/permutation isolation, independent uniforms and owner lifetimes. Headless; no retail assets or GPU required. |
| `godot/tests/darkness_front_test.gd` | Manual only; no generic pytest runner | GPU readback of Darkness, Cloud Break and light shafts at two camera heights. |
| `godot/tests/rain_front_test.gd` | Manual only; no generic pytest runner | GPU readback of precipitation overlap as the weather front passes. |
| `godot/tests/draw_cull_test.gd` | Manual only; no generic pytest runner | GPU rendering and a frame_pre_draw; retail soldier models. |
| `godot/tests/moving_texture_cull_test.gd` | Manual only; no generic pytest runner | A display (frame_pre_draw); a retail well with running water. Out of view its materials are left alone, in view again they hold what an instancer without culling holds. |
| `godot/tests/shadow_caster_cull_test.gd` | Manual only; no generic pytest runner | GPU rendering; retail soldier models. The picture is byte for byte the same with and without the shadow casters `W3DInstancer.set_shadow_light_direction` leaves out. |
| `godot/tests/standing_water_test.gd` | Manual only; no generic pytest runner | Private retail assets and GPU water rendering. |
| `godot/tests/ini_error_in_extension_test.gd` | Manual only; no generic pytest runner | Private retail assets; a synthetic mod object INI over a retail map. |
| `godot/tests/map_fog_cleared_test.gd` | Manual only; no generic pytest runner | Private retail assets; the hardware fog of a map ends with its game (`clear_game_data`); headless supported. |
| `godot/tests/map_water_ini_error_test.gd` | Manual only; no generic pytest runner | Private retail assets; a synthetic mod `water.ini` over a retail map. |
| `godot/tests/macos_trackpad_test.gd` | Manual retail | Pan, pinch, rotation adapter, HUD/input guards and simulation hash; windowed macOS also checks native monitor installation. See `docs/MACOS_TRACKPAD.md`. |
| `godot/tests/map_weather_ini_error_test.gd` | Manual only; no generic pytest runner | Private retail assets; a synthetic mod `weather.ini` over a retail map. |

| `godot/tests/fortress_exit_test.gd` | Manual only; no generic pytest runner | Private retail assets and a live skirmish. |
| `godot/tests/edainfactions1_test.gd` | Manual only; no generic pytest runner | Needs the Edain 4.8.5.3 install (OPENBFME_EDAIN_INSTALL, OPENBFME_EDAIN_ASSETS_INSTALL); without them it only parses. Runs the Dwarven clan choices and the Dwarven AI in real skirmishes. |
| `godot/tests/lan_start_clock_test.gd` | Manual only with `--headless --fixed-fps 10` | Private retail assets and fixed deltas across the LAN load barrier. |

| `godot/tests/harlindon_creep_combat_test.gd` | Manual only; no generic pytest runner | Private retail assets and a live skirmish. |

## OAuth readiness regression

Friend seeding can trigger `SocialClient`'s inbox-driven friends refresh. Creating a recovery code while that action owns the client emits `action_done("recovery", false)` and does not emit `recovery_ready`. The old integration ignored the rejection and waited for a code until timeout; no OAuth callback had run yet.

The test now waits for a signed-in, populated, idle social client, connects both terminal signals before issuing the request, and checks successful completion and a nonempty code. A controlled busy-client probe holds readiness until explicitly released, proves no request was sent while busy, and then proves exactly one successful request. There is no fixed sleep or larger timeout. The real Node/SQLite integration still exercises both Discord rounds and all callback, restore, unlink and offline-provider assertions.

## W3D shader resource ownership regression

After building the current native source, set `GODOT` and `NINJA` to the executable
paths and `BASELINE_COMMIT` to a commit before shader sharing, then run the isolated
factory test (macOS/Linux). Each scratch directory must
be new. The runner compiles one test translation unit and relinks into scratch;
it does not rebuild or replace the installed game extension.

```sh
python3 godot/tests/w3d_shader_reuse_test.py --build-dir engine/build --scratch workspace/shader-reuse-fixed --godot "$GODOT" --ninja "$NINJA"
python3 godot/tests/w3d_shader_reuse_test.py --build-dir engine/build --scratch workspace/shader-reuse-baseline --godot "$GODOT" --ninja "$NINJA" --baseline-ref "$BASELINE_COMMIT"
```

The baseline invocation must fail the cross-factory resource-sharing assertion;
that expected negative control makes the runner succeed. The probe checks 128
permutation/sampler combinations for sharing, complete generated text and release,
as well as independent material parameters and shaders retained beyond a factory.
Neither invocation needs retail files, a window or GPU rendering. `--window`
creates a real rendering device for the same resource checks; it does not draw
or compare pixels. Resource sharing alone is not a claim that live first-use
frame stalls have been eliminated.
