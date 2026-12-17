cmake_minimum_required(VERSION 3.17)

# Match the macOS GDExtension manifest; an explicit architecture list still overrides this default.
if(CMAKE_HOST_APPLE AND NOT DEFINED CMAKE_OSX_ARCHITECTURES)
    set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "macOS target architectures")
endif()
if(CMAKE_HOST_APPLE AND NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "13.0" CACHE STRING "Minimum macOS version")
endif()

# OpenBFME engine: game logic as a Godot GDExtension, device layer on Godot.
#   openbfme_core   - engine code with no Godot dependency (SAGE ports); unit-tested
#   openbfme        - the GDExtension (core + GodotDevice), written to godot/bin/
#   openbfme_tests  - doctest unit tests over openbfme_core
project(OpenBFME LANGUAGES C CXX)

include(cmake/Sanitizers.cmake)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# compile_commands.json for tools/sim/sim_audit.py: set BEFORE any subdirectory, the setting is read when a target is created
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# lane NETDIAG-1 shares this option: the network decoders' libFuzzer targets (engine/tests/fuzz_network.cpp; cmake/Online2.cmake and
# services/online/relay/CMakeLists.txt add them) build beside the data-file parser targets (cmake/Fuzz.cmake)
option(OPENBFME_FUZZ "Build Clang/libFuzzer parser targets: data files and network decoders (instrument engine libraries)" OFF)
if(OPENBFME_FUZZ)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "OPENBFME_FUZZ requires Clang (configure with CC=clang CXX=clang++)")
    endif()
    # Instrument dependencies as well as harnesses: the parsers live in openbfme_core.
    add_compile_options(-fsanitize=fuzzer-no-link,address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

if(APPLE AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    get_filename_component(OPENBFME_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." REALPATH)
    add_compile_options("-ffile-prefix-map=${OPENBFME_REPO_ROOT}/="
                        "-fdebug-prefix-map=${OPENBFME_REPO_ROOT}/="
                        "-ffile-prefix-map=${CMAKE_BINARY_DIR}/=build/"
                        "-fdebug-prefix-map=${CMAKE_BINARY_DIR}=build"
                        -fdebug-compilation-dir=.)
endif()

# Native Windows builds keep matching private symbols in every configuration,
# including optimized Release. /Z7 embeds library debug info in its object files.
if(MSVC)
    add_compile_options(/Z7)
    add_link_options(/DEBUG:FULL /INCREMENTAL:NO "/PDBALTPATH:%_PDB%"
        "$<$<NOT:$<CONFIG:Debug>>:/OPT:REF>" "$<$<NOT:$<CONFIG:Debug>>:/OPT:ICF>")
endif()

# WINCRASH-1: the llvm-mingw Windows build (tools/release/build_windows.sh) writes CodeView line tables to a PDB next to the GDExtension DLL
# (and its test executables): tools/release/archive_symbols.sh keeps it per version, so a crash report's DLL offsets map to functions and
# lines (llvm-symbolizer). It is not packaged: Godot 4.7's own Windows crash handler cannot read it (stop S-1923): it symbolizes with
# libbacktrace for its executable only (checked on the reference PC: bare DLL offsets with a PDB and with DWARF in the DLL). Line tables only (function names, files, lines; no types) keep the
# PDB small; Clang's -g is meant not to change the code (e204772c with and without it: 24135 of 24141 functions keep their size), and
# godot-cpp's release `-s` still strips the DLL (with --pdb, lld drops only the DWARF / symbol table). Set BEFORE godot-cpp so its frames
# get line tables too. No absolute build path goes into the binaries or the PDB's debug info: the repository / toolchain / build prefixes are
# remapped (__FILE__ too), the compiler command lines are left out, the DLL records only the PDB's file name (pdbaltpath). The linker still
# records the toolchain's library paths in the PDB: build_windows.sh blanks their home folder prefix (tools/release/pdb_tools.py scrub).
if(MINGW AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    get_filename_component(OPENBFME_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
    # the most specific prefix last (the last matching map wins); the build folder may lie inside the repository
    set(OPENBFME_PREFIX_MAPS "-ffile-prefix-map=${OPENBFME_REPO_ROOT}/=")
    if(LLVM_MINGW_ROOT)
        list(APPEND OPENBFME_PREFIX_MAPS "-ffile-prefix-map=${LLVM_MINGW_ROOT}/=llvm-mingw/")
    endif()
    list(APPEND OPENBFME_PREFIX_MAPS "-ffile-prefix-map=${CMAKE_BINARY_DIR}/=build/")
    add_compile_options(-gcodeview -gline-tables-only -gno-codeview-command-line -fdebug-compilation-dir=. -fcoverage-compilation-dir=.
                        ${OPENBFME_PREFIX_MAPS})
    add_link_options("-Wl,--pdb=" "-Wl,-Xlink=-pdbaltpath:%_PDB%" "-Wl,-Xlink=-pdbsourcepath:C:/openbfme")
endif()
# WINCRASH-1: a release build for Linux testers can keep the GDExtension's symbols: -DOPENBFME_LINUX_DEBUG_FILE=ON compiles with -g (paths
# remapped as above) and splits them into godot/bin/<lib>.so.debug after the link; the .so itself is stripped as godot-cpp's `-s` strips
# it and points at the file (.gnu_debuglink). The .debug stays with the builder (tools/release/archive_symbols.sh), it is not packaged.
# Off by default: -g costs compile memory (the Deck builds with -j3).
option(OPENBFME_LINUX_DEBUG_FILE "Linux: split the GDExtension's debug info into godot/bin/<lib>.so.debug" OFF)
# PUBLISH-2 r3: every Linux / macOS build remaps the repository and build folders, as the Windows build does (__FILE__ in godot-cpp's and
# the engine's error macros put 118 absolute build-host paths, its user and folder names, into the released .so: the release's asset
# audit refuses them)
if(UNIX AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    get_filename_component(OPENBFME_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
    add_compile_options("-ffile-prefix-map=${OPENBFME_REPO_ROOT}/=" "-ffile-prefix-map=${CMAKE_BINARY_DIR}/=build/")
endif()
if(OPENBFME_LINUX_DEBUG_FILE AND UNIX AND NOT APPLE)
    # the build folder bare too, for the compilation folder (DW_AT_comp_dir)
    add_compile_options(-g "-fdebug-prefix-map=${CMAKE_BINARY_DIR}=build")
endif()

# godot-cpp 10.x generates bindings for a chosen Godot API; the project targets Godot 4.7.
set(GODOTCPP_API_VERSION "4.7" CACHE STRING "Godot API version for godot-cpp bindings")
# -DOPENBFME_BUILD_GODOT=OFF builds only openbfme_core + openbfme_tests (no godot-cpp), e.g. to run the
# unit tests on Linux/WSL where the Godot toolchain is not set up.
option(OPENBFME_BUILD_GODOT "Build the godot-cpp GDExtension" ON)
if(OPENBFME_FUZZ AND OPENBFME_BUILD_GODOT)
    message(FATAL_ERROR "OPENBFME_FUZZ requires OPENBFME_BUILD_GODOT=OFF")
endif()
option(OPENBFME_BUILD_FUZZERS "Build the asset-free save and replay libFuzzer harness (Clang only)" OFF)
option(OPENBFME_BUILD_TESTS "Build the C++ unit tests (five MP3 cases require verified fixtures when run)" ON)
if(OPENBFME_BUILD_GODOT)
add_subdirectory(thirdparty/godot-cpp EXCLUDE_FROM_ALL)
include(cmake/GodotCppUnity.cmake)
if(MSVC)
    # godot-cpp exports -D_HAS_EXCEPTIONS=0 (GODOTCPP_DISABLE_EXCEPTIONS) to everything that links it. The extension's own sources would then see a different
    # std::exception than openbfme_core does, so INIException (an std::exception with a std::string) has two layouts in one DLL and the linker picks one
    # copy of its inline special members: a `catch (INIException &)` in the core read a thrown INIException's message as garbage and crashed (godot/tests/
    # ini_error_in_extension_test.gd). godot-cpp keeps the define for its own sources; only the interface copy goes.
    get_target_property(OPENBFME_GODOTCPP_DEFS godot-cpp INTERFACE_COMPILE_DEFINITIONS)
    if(OPENBFME_GODOTCPP_DEFS)
        list(FILTER OPENBFME_GODOTCPP_DEFS EXCLUDE REGEX "_HAS_EXCEPTIONS")
        set_property(TARGET godot-cpp PROPERTY INTERFACE_COMPILE_DEFINITIONS "${OPENBFME_GODOTCPP_DEFS}")
    endif()
endif()
endif()

option(OPENBFME_COVERAGE "Instrument engine tests for gcov line and branch coverage (GCC/Clang)" OFF)
if(OPENBFME_COVERAGE)
    if(MSVC OR NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        message(FATAL_ERROR "OPENBFME_COVERAGE requires GCC or Clang with gcov support")
    endif()
    add_compile_options(--coverage -O0 -g)
    add_link_options(--coverage)
endif()
# godot-cpp sets CMAKE_MSVC_RUNTIME_LIBRARY (static CRT) in the cache; every target below
# inherits it, so the core library links cleanly into the extension.

# ---- embedded engine data (retail archive policies) -------------------------------------
set(OPENBFME_DATA_FILES
    ${CMAKE_CURRENT_SOURCE_DIR}/data/retail-archives/rotwk-201-english-archives.json
    ${CMAKE_CURRENT_SOURCE_DIR}/data/retail-archives/rotwk-201-excluded-archives.json
    ${CMAKE_CURRENT_SOURCE_DIR}/data/retail-archives/bfme2-106-english-archives.json
    ${CMAKE_CURRENT_SOURCE_DIR}/data/retail-archives/bfme2-106-excluded-archives.json
    ${CMAKE_CURRENT_SOURCE_DIR}/data/retail-archives/language-archives.json
    # OBJ-1: the RotWK module registry and field-table grammar (generated by tools/rw_object_model)
    ${CMAKE_CURRENT_SOURCE_DIR}/data/rotwk-201/module-registry.json
    ${CMAKE_CURRENT_SOURCE_DIR}/data/rotwk-201/field-tables.json)
set(OPENBFME_EMBEDDED_CPP ${CMAKE_CURRENT_BINARY_DIR}/generated/EmbeddedData.gen.cpp)
add_custom_command(
    OUTPUT ${OPENBFME_EMBEDDED_CPP}
    COMMAND ${CMAKE_COMMAND} -DOUTPUT=${OPENBFME_EMBEDDED_CPP} "-DINPUTS=${OPENBFME_DATA_FILES}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedFiles.cmake
    DEPENDS ${OPENBFME_DATA_FILES} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedFiles.cmake
    COMMENT "Embedding engine data files"
    VERBATIM) # the ';'-separated INPUTS list must reach cmake as one argument (a POSIX shell split it)

# ---- core ---------------------------------------------------------------------------------
include(cmake/SimFp.cmake) # openbfme_sim_fp (the simulation floating-point contract) and the simulation manifest helpers
# openbfme_float_chars is its own static library, like openbfme_detlibm: the Lua library below the core needs it
add_library(openbfme_float_chars STATIC src/Common/System/FloatFromChars.cpp)
target_include_directories(openbfme_float_chars PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(openbfme_float_chars SYSTEM PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/fast_float/include)
set_target_properties(openbfme_float_chars PROPERTIES POSITION_INDEPENDENT_CODE ON)
openbfme_sim_register_target(openbfme_float_chars)
include(cmake/Apt.cmake) # OPENBFME_APT_SOURCES / OPENBFME_APT_TESTS (EA Apt player lane)
include(cmake/Dep2.cmake) # openbfme_detlibm: the deterministic libm of the simulation (lane DEP-2; the Lua math library uses it)
include(cmake/Lua.cmake) # openbfme_lua: Lua 4.0.1 + EA's fork (lane LUA-1)
include(cmake/Luau.cmake) # openbfme_luau: Luau 0.744, the modding SDK's scripting (lane SDK-2)
include(cmake/Fx.cmake)  # OPENBFME_FX_SOURCES / OPENBFME_FX_TESTS (FX-1: FXList, particles, emitters)
include(cmake/Production.cmake) # OPENBFME_PROD_SOURCES / OPENBFME_PROD_TESTS (lane PROD-1)
include(cmake/Audio.cmake) # OPENBFME_AUDIO_SOURCES / OPENBFME_AUDIO_TESTS (lane AUDIO-1)
include(cmake/Move.cmake) # OPENBFME_MOVE_SOURCES / OPENBFME_MOVE_TESTS (lane MOVE-1)
include(cmake/Hud.cmake) # OPENBFME_HUD_SOURCES / OPENBFME_HUD_TESTS (lane HUD-1)
include(cmake/Start.cmake)      # OPENBFME_START_SOURCES / OPENBFME_START_TESTS (lane START-1)
include(cmake/Build.cmake)      # BUILD-1: construction, castles, dozers (appends to OPENBFME_SIM_SOURCES; OPENBFME_BUILD_TEST_SOURCES)
include(cmake/Combat.cmake)
include(cmake/W3DTaintMask.cmake)
include(cmake/AIAttackCharge.cmake)     # OPENBFME_COMBAT_SOURCES / OPENBFME_COMBAT_TESTS (lane COMBAT-1)
include(cmake/DamageFieldUpdate.cmake)     # OPENBFME_COMBAT_SOURCES / OPENBFME_COMBAT_TESTS (lane COMBAT-1)
include(cmake/DeflectSpecialPower.cmake)     # OPENBFME_COMBAT_SOURCES / OPENBFME_COMBAT_TESTS (lane COMBAT-1)
include(cmake/GiveUpgradeUpdate.cmake)     # OPENBFME_COMBAT_SOURCES / OPENBFME_COMBAT_TESTS (lane COMBAT-1)
include(cmake/OCLUpdate.cmake)     # OPENBFME_COMBAT_SOURCES / OPENBFME_COMBAT_TESTS (lane COMBAT-1)
include(cmake/DetachableRiderUpdate.cmake)     # OPENBFME_COMBAT_SOURCES / OPENBFME_COMBAT_TESTS (lane COMBAT-1)
include(cmake/SplitHordeSpecialPower.cmake)     # OPENBFME_COMBAT_SOURCES / OPENBFME_COMBAT_TESTS (lane COMBAT-1)
include(cmake/CombineHordeSpecialPower.cmake)   # lane COMBINE-1: CombineHordeSpecialPower, AICombineState, HordeContain's combine (appends to OPENBFME_SIM_SOURCES)
include(cmake/FireWeaponCollide.cmake)   # lane FWCOLLIDE-1: FireWeaponCollide (appends to OPENBFME_SIM_SOURCES)
include(cmake/PartTheHeavensUpdate.cmake)
include(cmake/CivilianSpawn.cmake)
include(cmake/ShipSlowDeathBehavior.cmake)     # OPENBFME_COMBAT_SOURCES / OPENBFME_COMBAT_TESTS (lane COMBAT-1)
include(cmake/ClearanceTestingSlowDeathGeometry.cmake)
include(cmake/Structure.cmake)  # OPENBFME_STRUCTURE_SOURCES / OPENBFME_STRUCTURE_TESTS (lane COMBAT-2)
include(cmake/Spell.cmake)      # OPENBFME_SPELL_SOURCES / OPENBFME_SPELL_TESTS (lane SPELL-1)
include(cmake/Port43.cmake)     # PORT-43: GameData/PowerLimit -> GameLogic + 0x118 (issue #128; OPENBFME_PORT43_TESTS)
include(cmake/Local80.cmake)    # script rank actions and PLAYER_COMPARE_RANK (fork issue 704; OPENBFME_LOCAL80_TESTS)
include(cmake/Port330.cmake)    # PORT-330: FXList Sound / EvaEvent parse-time name checks (fork issue 847; OPENBFME_PORT330_TESTS)
include(cmake/Port93.cmake)     # PORT-93: SpecialAbilityUpdate/ActiveLoopSound, the active ability loop (OPENBFME_PORT93_TESTS)
include(cmake/Port332.cmake)    # PORT-332: TransportContain defect slots and throw-out passengers (OPENBFME_PORT332_TESTS)
include(cmake/Port117.cmake)    # PORT-117: buildObjectNow completes a HORDE without its producer, the summoned horde is whole (issue fork issue 301; OPENBFME_PORT117_TESTS)
include(cmake/Render.cmake)     # OPENBFME_RENDER_SOURCES / OPENBFME_RENDER_TESTS (lane RENDER-1, client / draw only)
include(cmake/SkirmishAI.cmake) # OPENBFME_SKIRMISH_AI_SOURCES / OPENBFME_SKIRMISH_AI_TESTS (lane AI-1)
include(cmake/Vis.cmake)        # OPENBFME_VIS_SOURCES / OPENBFME_VIS_TESTS (lane VIS-1)
include(cmake/Upgrade.cmake)    # OPENBFME_UPGRADE_SOURCES / OPENBFME_UPGRADE_TESTS (lane UPGRADE-1)
include(cmake/Render2.cmake)    # RENDER-2: launch bones, construction look (appends to OPENBFME_SIM_SOURCES; OPENBFME_RENDER2_TESTS)
include(cmake/Port164.cmake)   # PORT-164: the GiantBird contact point through getBestContactPoint mode 1 (OPENBFME_PORT164_TESTS)
include(cmake/Render3.cmake)    # OPENBFME_RENDER3_TESTS (lane RENDER-3, client / draw only)
include(cmake/Render4.cmake)    # OPENBFME_RENDER4_SOURCES / _TESTS / _GODOT_SOURCES (lane RENDER-4, client / draw only)
include(cmake/Glow1.cmake)      # OPENBFME_GLOW1_SOURCES / _TESTS / _GODOT_SOURCES (lane GLOW-1, client / draw only)
include(cmake/Path2.cmake)      # OPENBFME_PATH2_SOURCES / OPENBFME_PATH2_TESTS (lane PATH-2)
include(cmake/Net.cmake)        # OPENBFME_NET_SOURCES / OPENBFME_NET_TESTS, openbfme_peer (lane MP-1)
include(cmake/Experience.cmake) # OPENBFME_XP_SOURCES / OPENBFME_XP_TESTS (lane XP-1)
include(cmake/FactB.cmake)      # OPENBFME_FACTB_TESTS (lane FACT-B: Isengard and Mordor)
include(cmake/Port4.cmake) # OPENBFME_PORT4_TESTS
include(cmake/Play2.cmake) # OPENBFME_PLAY2_TESTS (lane PLAY-2)
include(cmake/Port166.cmake) # PORT-166: the ordered slot lock survives the shot that starts the reload (fork issue 395; OPENBFME_PORT166_TESTS)
include(cmake/Port302.cmake) # retail 2.01 InactiveBody armor flags and damage
include(cmake/Port226.cmake) # OPENBFME_PORT226_TESTS: the idle state's stance countdown
include(cmake/Port212.cmake) # PORT-212: a plot's construction applies no MaxSimultaneousOfType (OPENBFME_PORT212_TESTS)
include(cmake/Port196.cmake) # PORT-196: the AI spell book's ARMY_BREAKER decision (issue 463; OPENBFME_PORT196_TESTS)
include(cmake/Port242.cmake) # PORT-242: SpecialPowerModule RequirementsFilterStrategic (fork issue 566; OPENBFME_PORT242_TESTS)
include(cmake/Port37.cmake) # PORT-37: DamageNugget/CylinderAOE, the area shape (issue #122; OPENBFME_PORT37_TESTS)
include(cmake/Port54.cmake) # OPENBFME_PORT54_TESTS (lane PORT-54)
include(cmake/Port114.cmake) # PORT-114: GameData WeaponBonus, the global weapon bonus set (issue #298; OPENBFME_PORT114_TESTS)
include(cmake/Port8.cmake) # PORT-8: PhysicsBehavior/OrientToFlightPath (OPENBFME_PORT8_TESTS)
include(cmake/Port11.cmake) # PORT-11: SlavedUpdate/StayOnSameLayerAsMaster (OPENBFME_PORT11_TESTS)
include(cmake/Port12.cmake) # PORT-12: BuildAssistant edge margin / SupplyBuildBorder (issue #67; OPENBFME_PORT12_TESTS)
include(cmake/Port39.cmake) # PORT-39: AIData SideInfo ResourceGatherers (OPENBFME_PORT39_TESTS)
include(cmake/Port15.cmake) # PORT-15: LockWeaponCreate/Object::setWeaponLock (OPENBFME_PORT15_TESTS)
include(cmake/Port18.cmake) # PORT-18: hold fire
include(cmake/Port20.cmake) # PORT-20: GarrisonContain/onSelling (OPENBFME_PORT20_TESTS)
include(cmake/Port329.cmake) # PORT-329: the plain garrison's eviction (OPENBFME_PORT329_TESTS)
include(cmake/Port22.cmake) # PORT-22: the siege deploy's approach offset, Pathfinder::adjustMeleeOffset (OPENBFME_PORT22_TESTS)
include(cmake/Port24.cmake) # PORT-24: Object/ForceLuaRegistration (OPENBFME_PORT24_TESTS)
include(cmake/Port1.cmake) # PORT-1: AIAttackFireWeaponState/FinishAttackOnceStarted (OPENBFME_PORT1_TESTS)
include(cmake/Port6.cmake) # PORT-6: StealthDetectorUpdate/CanDetectWhileGarrisoned (OPENBFME_PORT6_TESTS)
include(cmake/Port253.cmake)   # PORT-253: Upgrade modules (issue #601; OPENBFME_PORT253_TESTS)
include(cmake/Port55.cmake) # PORT-55: SlaughterHordeContain, the citadel's cashback and CanAlwaysEnter (issue #165; OPENBFME_PORT55_TESTS)
include(cmake/Port62.cmake) # PORT-62: TransportContain/FireGrabWeaponOnVictim, the GrabWeapon fire (OPENBFME_PORT62_TESTS)
include(cmake/Port40.cmake) # PORT-40: AIData/MaxRecruitRadius (issue #125; OPENBFME_PORT40_TESTS)
include(cmake/Port78.cmake) # PORT-78: vendor grab (OPENBFME_PORT78_TESTS)
include(cmake/Port46.cmake) # PORT-46: ToggleMountedSpecialAbilityUpdate/OpacityTarget, the drawable fade (OPENBFME_PORT46_TESTS)
include(cmake/Port13.cmake) # PORT-13: AIData/AttackMoveUsesFormations and the formation attack march (OPENBFME_PORT13_TESTS)
include(cmake/Port9.cmake) # PORT-9: OpenContain/onCollide + tryToEvacuate, the collide pickup (OPENBFME_PORT9_TESTS)
include(cmake/Port7.cmake) # PORT-7: AnimalAIUpdate's enemy scan (OPENBFME_PORT7_TESTS)
include(cmake/Port58.cmake) # PORT-58: SpecialAbilityUpdate/ApproachUntilMembersInRange (OPENBFME_PORT58_TESTS)
include(cmake/Port217.cmake) # PORT-217: a builder turns to face the structure it builds or repairs (OPENBFME_PORT217_TESTS)
include(cmake/Port101.cmake) # PORT-101: Object/SelectionPriority in box selection (OPENBFME_PORT101_TESTS)
include(cmake/Port86.cmake) # PORT-86: unit voices VoiceDesperateAttack / VoiceRapidFire / VoiceCaptureBuildingComplete (OPENBFME_PORT86_TESTS)
include(cmake/Port10.cmake) # PORT-10: FlammableUpdate/RunToWater (issue #65; OPENBFME_PORT10_TESTS)
include(cmake/Port307.cmake) # PORT-307: the gates' and the wall hubs' own functions (OPENBFME_PORT307_TESTS)
include(cmake/AimWeapon.cmake) # AimWeaponBehavior (appends to OPENBFME_SIM_SOURCES; OPENBFME_AIMWEAPON_TESTS)
include(cmake/Port17.cmake) # PORT-17: ThreatFinderUpdate + the threat-finder script action (issue #73; appends to OPENBFME_SIM_SOURCES; OPENBFME_PORT17_TESTS)
include(cmake/Port45.cmake) # PORT-45: ActiveBody/DamageCreationList bound at parse (community #397; OPENBFME_PORT45_TESTS)
include(cmake/Port61.cmake) # PORT-61: FlammableUpdate/FireFXList, the effects at ignition (OPENBFME_PORT61_TESTS)
include(cmake/Port318.cmake)   # PORT-318: the AerialPathfindNoFlyZone block and the no-fly zone test of flyers (fork issue 754; OPENBFME_PORT318_TESTS)
include(cmake/Horde2.cmake)     # OPENBFME_HORDE2_SOURCES / OPENBFME_HORDE2_TESTS (lane HORDE-2)
include(cmake/Integ1.cmake)     # INTEG-1: StancesBehavior (appends to OPENBFME_SIM_SOURCES; OPENBFME_INTEG1_TESTS)
include(cmake/Fx2.cmake)        # FX-2: effects in the live game (appends to OPENBFME_SIM_SOURCES; OPENBFME_FX2_SOURCES / OPENBFME_FX2_TESTS)
include(cmake/Fx3.cmake)        # FX-3: particle and draw gaps (OPENBFME_FX3_SOURCES / OPENBFME_FX3_TESTS)
include(cmake/Fogfx1.cmake)     # FOGFX-1: the shroud's fade (OPENBFME_FOGFX1_SOURCES / OPENBFME_FOGFX1_TESTS)
include(cmake/Fx4.cmake)        # FX-4: TransitionDamageFX, the camera shake (appends to OPENBFME_SIM_SOURCES; OPENBFME_FX4_TESTS)
include(cmake/Hero.cmake)       # HERO-1: heroes (appends to OPENBFME_SIM_SOURCES; OPENBFME_HERO_TESTS)
include(cmake/Proj2.cmake)      # PROJ-2: siege projectiles (appends to OPENBFME_SIM_SOURCES; OPENBFME_PROJ2_TESTS)
include(cmake/Castle1.cmake)    # OPENBFME_CASTLE1_TESTS (lane CASTLE-1: the castle after its unpack)
include(cmake/Mod1.cmake)       # MODULES-1: the remaining behaviour modules (appends to OPENBFME_SIM_SOURCES; OPENBFME_MOD1_TESTS)
include(cmake/Mod2.cmake)       # MODULES-2: partition manager, emotions, area-scan modules (appends to OPENBFME_SIM_SOURCES; OPENBFME_MOD2_TESTS)
include(cmake/Mod3.cmake)       # MODULES-3: the emotion AI states, the safe path, the crush warning (appends to OPENBFME_SIM_SOURCES; OPENBFME_MOD3_TESTS)
include(cmake/Stealth.cmake)    # STEALTH-1: invisibility and detection (appends to OPENBFME_SIM_SOURCES; OPENBFME_STEALTH_TESTS)
include(cmake/Garrison.cmake)   # GARRISON-1: garrisons (appends to OPENBFME_SIM_SOURCES; OPENBFME_GARRISON_TESTS)
include(cmake/EvacuateDamage.cmake) # EvacuateDamage (appends to OPENBFME_SIM_SOURCES; OPENBFME_EVACUATEDAMAGE_TESTS)
include(cmake/SpecialEnemySense.cmake) # SpecialEnemySenseUpdate (appends to OPENBFME_SIM_SOURCES; OPENBFME_SPECIALENEMYSENSE_TESTS)
include(cmake/GiantBirdSlowDeath.cmake) # GiantBirdSlowDeathBehavior (appends to OPENBFME_SIM_SOURCES; OPENBFME_GIANTBIRDSLOWDEATH_TESTS)
include(cmake/SpawnUnitBehavior.cmake) # SpawnUnitBehavior: a structure presses its UnitCommand (OPENBFME_SPAWNUNIT_TESTS)
include(cmake/Transport.cmake)  # GARRISON-2: transports, siege carriers, turrets (appends to OPENBFME_SIM_SOURCES; OPENBFME_TRANSPORT_TESTS)
include(cmake/Hud2.cmake)       # OPENBFME_HUD2_SOURCES / OPENBFME_HUD2_TESTS (lane HUD-2: radar terrain picture, Palantir globe and power cap)
include(cmake/Radar1.cmake)     # OPENBFME_RADAR1_TESTS (lane RADAR-1: the radar's objects and view box as RotWK draws them)
include(cmake/Smooth.cmake)     # OPENBFME_SMOOTH_SOURCES / OPENBFME_SMOOTH_TESTS (lane SMOOTH-1, client only)
include(cmake/Occlude1.cmake)   # OPENBFME_OCCLUDE1_SOURCES / OPENBFME_OCCLUDE1_TESTS (lane OCCLUDE-1: behind-building markers, client only)
include(cmake/Phys1.cmake)      # PHYS-1: collision and separation, PhysicsBehavior (appends to OPENBFME_SIM_SOURCES; OPENBFME_PHYS1_TESTS)
include(cmake/Perf1.cmake)      # OPENBFME_PERF1_TESTS (lane PERF-1: benchmarks, optimisation determinism)
include(cmake/PathPerf1.cmake)  # PATHPERF-1: findPath's hierarchical corridor (appends to OPENBFME_SIM_SOURCES; OPENBFME_PATHPERF1_TESTS)
include(cmake/Perf2.cmake)      # PERF-2: the job system, parallel phases (appends to OPENBFME_SIM_SOURCES; OPENBFME_PERF2_TESTS)
include(cmake/Perf3.cmake)      # PERF-3: client frame-time work (OPENBFME_PERF3_TESTS)
include(cmake/Audio3.cmake)     # AUDIO-3: the sound request log, building sounds (appends to OPENBFME_SIM_SOURCES; OPENBFME_AUDIO3_TESTS)
include(cmake/Audio4.cmake)     # AUDIO-4: QA-1's sound follow-ups (OPENBFME_AUDIO4_TESTS)
include(cmake/EvaDamage1.cmake) # EVADAMAGE-1: the Eva half of the drawable damage notice (appends to OPENBFME_SIM_SOURCES; OPENBFME_EVADAMAGE1_CLIENT_SOURCES / _TESTS)
include(cmake/End1.cmake)       # END-1: the score keeper, the end sequence and the score screen (appends to OPENBFME_SIM_SOURCES; OPENBFME_END1_SOURCES / _TESTS)
include(cmake/Qa1.cmake)       # OPENBFME_QA1_SOURCES / OPENBFME_QA1_TESTS (lane QA-1: the drawn-model pick)
include(cmake/Mp2.cmake)        # MP-2: the disconnect path, a dropped player's assets (appends to OPENBFME_SIM_SOURCES; OPENBFME_MP2_TESTS)
include(cmake/Mp3.cmake)        # MP-3: the network test harness (client only; OPENBFME_MP3_CLIENT_SOURCES / OPENBFME_MP3_TESTS)
include(cmake/Online2.cmake)    # ONLINE-2: the online relay, the START from the lobby service, the relay log -> replay (client only; openbfme_online2_targets)
include(cmake/Online4.cmake)    # ONLINE-4: the online screens on the lobby service (client only; openbfme_online4_targets)
include(cmake/OnlineHub1.cmake) # ONLINEHUB-1: Quick Match, tournaments, statistics (client only; openbfme_onlinehub1_targets)
include(cmake/Online3.cmake)    # ONLINE-3: hold, rejoin, the multiplayer pause (appends to OPENBFME_SIM_SOURCES; openbfme_online3_targets)
include(cmake/MpDrop1.cmake)    # MP-DROP-1: a dropped player never freezes an online game (openbfme_mpdrop1_targets)
include(cmake/Script1.cmake)    # SCRIPT-1: the map script engine (appends to OPENBFME_SIM_SOURCES; OPENBFME_SCRIPT1_TESTS)
include(cmake/Camp1.cmake)      # CAMP-1: the campaigns (OPENBFME_CAMP1_SOURCES / OPENBFME_CAMP1_TESTS)
include(cmake/Camp2.cmake)      # CAMP-2: the movies' VP6 picture (OPENBFME_CAMP2_SOURCES / _GODOT_SOURCES / _TESTS)
include(cmake/CampSave1.cmake)  # CAMPSAVE-1: CampaignMenu.apt and the campaign's saves between missions (OPENBFME_CAMPSAVE1_SOURCES / _TESTS)
include(cmake/Bfme2Camp1.cmake) # BFME2CAMP1: the BFME2 campaigns and tutorials (OPENBFME_BFME2CAMP1_TESTS)
include(cmake/Ui1.cmake)        # UI-1: interface gaps (client only; OPENBFME_UI1_CLIENT_SOURCES / OPENBFME_UI1_TESTS)
include(cmake/Release1.cmake)   # RELEASE-1: install discovery, version, session log (client only; OPENBFME_RELEASE1_SOURCES / _GODOT_SOURCES / _TESTS)
include(cmake/Mod4.cmake)       # MOD-4: AISpecialPowerUpdate, RepairSpecialPower, ... (appends to OPENBFME_SIM_SOURCES; OPENBFME_MOD4_TESTS)
include(cmake/Aipow1.cmake)     # AIPOW-1: the AISpecialPowerUpdate decisions and the ActionManager tests (appends to OPENBFME_SIM_SOURCES; OPENBFME_AIPOW1_TESTS)
include(cmake/Ui2.cmake)        # UI-2: owner menu feedback (client only; OPENBFME_UI2_CLIENT_SOURCES / OPENBFME_UI2_TESTS)
include(cmake/Ui4.cmake)        # UI-4: owner menu / HUD findings on v0.3.0-preview.1 (client only)
include(cmake/Ui6.cmake)        # UI-6: a tester's menu findings on v0.3.0-preview.6, widescreen view (client only)
include(cmake/Ownerfix3.cmake)  # OWNERFIX-3: the map list's battle honors (client only; OPENBFME_OWNERFIX3_CLIENT_SOURCES / _TESTS)
include(cmake/Anticheat.cmake)  # ANTICHEAT-1: detector D1 over a re-simulated replay (reads the logic only; OPENBFME_ANTICHEAT_SOURCES / _TESTS)
include(cmake/Selperf1.cmake)   # SELPERF-1: the selection's frame cost (client only; OPENBFME_SELPERF1_TESTS)
include(cmake/Anim1.cmake)      # OPENBFME_ANIM1_TESTS (lane ANIM-1: combat animation)
include(cmake/Win1.cmake)       # WIN-1: the MSVCR71 real parser (appends to OPENBFME_SIM_SOURCES; OPENBFME_WIN1_TESTS: cross-OS lockstep)
include(cmake/Garrison3.cmake)  # GARRISON-3: the garrison exit (OPENBFME_GARRISON3_TESTS)
include(cmake/Backlog1.cmake)   # BACKLOG-1: garrison / enter / exit / allied clearing from the BFME2 decomp (OPENBFME_BACKLOG1_TESTS)
include(cmake/Combat3.cmake)    # COMBAT-3: cavalry charges and siege crews (OPENBFME_COMBAT3_TESTS)
include(cmake/Combat4.cmake)    # COMBAT-4: shockwaves, siege crews in motion, corpses (OPENBFME_COMBAT4_TESTS)
include(cmake/Mapcull1.cmake)    # MAPCULL-1 / SIEGEMELEE-1: the absent-slot map object cull, the melee approach's siege-tower branch (OPENBFME_MAPCULL1_TESTS)
include(cmake/Ismobile1.cmake)   # ISMOBILE-1 / ATTACKMOVE-2: the whole Object::isMobile at its RotWK callers, the attack-move retry tail (OPENBFME_ISMOBILE1_TESTS)
include(cmake/Flank1.cmake)     # FLANK-1: flank at fire time, crush contact, projectile contacts, miss scatter (OPENBFME_FLANK1_TESTS)
include(cmake/Hud4.cmake)       # HUD-4: every command reachable, every hotkey (appends to OPENBFME_SIM_SOURCES; OPENBFME_HUD4_TESTS)
include(cmake/Qa2fix.cmake)     # QA2-FIX: a player's wall span through the HUD, the lobby after a game (OPENBFME_QA2FIX_TESTS)
include(cmake/Hud5.cmake)       # HUD-5: the owner's first Windows session (OPENBFME_HUD5_CLIENT_SOURCES / OPENBFME_HUD5_TESTS)
include(cmake/Local107.cmake)
include(cmake/Autocast1.cmake)  # AUTOCAST-1: the ability autocast toggle and glow (OPENBFME_AUTOCAST1_TESTS)
include(cmake/CampUi1Stance.cmake) # CAMPUI-1: the stance toggle's radial (OPENBFME_CAMPUI1_STANCE_SOURCES / _TESTS)
include(cmake/Hud6.cmake)       # HUD-6: radial bubbles, side bar frame, help box (OPENBFME_HUD6_CLIENT_SOURCES / OPENBFME_HUD6_TESTS)
include(cmake/Hover1.cmake)     # HOVER-1: every on-hover text (OPENBFME_HOVER1_CLIENT_SOURCES / OPENBFME_HOVER1_TESTS)
include(cmake/Blobshadow1.cmake) # BLOBSHADOW-1: the SHADOW_DECAL blob shadows (client only; OPENBFME_BLOBSHADOW1_*)
include(cmake/Hud7.cmake)       # HUD-7: a tester's HUD items (OPENBFME_HUD7_TESTS)
include(cmake/Exit1.cmake)      # EXIT-1: the horde member update, stale MOVING (appends to OPENBFME_SIM_SOURCES; OPENBFME_EXIT1_TESTS)
include(cmake/Decomp2.cmake)    # DECOMP-2: stops closed with the BFME2 decomp map (OPENBFME_DECOMP2_TESTS)
include(cmake/Decomp3.cmake)    # DECOMP-3: the skirmish AI's player info record (OPENBFME_DECOMP3_TESTS)
include(cmake/Backlog6.cmake)   # BACKLOG6: the AI's fortress rebuild, builder update and AIGroup gate (OPENBFME_BACKLOG6_TESTS)
include(cmake/Decomp1.cmake)    # DECOMP-1: stops closed with the decompilation's progress (appends to OPENBFME_SIM_SOURCES; OPENBFME_DECOMP1_TESTS)
include(cmake/Play1.cmake)      # PLAY-1: the tribute, the placement ghost (appends to OPENBFME_SIM_SOURCES; OPENBFME_PLAY1_SOURCES / _TESTS)
include(cmake/Sdk0.cmake)       # SDK-0: cosmetic asset packs (client only; OPENBFME_SDK0_SOURCES / _TESTS)
include(cmake/Sdk2.cmake)       # SDK-2: Luau mod scripts (OPENBFME_SDK2_SOURCES / _TESTS)
include(cmake/Cah1.cmake)       # CAH-1: the Create-a-Hero screens (client only; OPENBFME_CAH1_SOURCES / _GODOT_SOURCES / _TESTS)
include(cmake/Uber1.cmake)      # UBER-1: the Uber performance mode (appends to OPENBFME_SIM_SOURCES; OPENBFME_UBER1_TESTS)
include(cmake/Menuwork1.cmake)  # MENUWORK-1: the menu inventory's fixes (client only; OPENBFME_MENUWORK1_SOURCES / _TESTS)
include(cmake/Rules1.cmake)     # RULES-1: the Rules tab, the game rules, Legendary Heroes (appends to OPENBFME_SIM_SOURCES; OPENBFME_RULES1_SOURCES / _TESTS)
include(cmake/Cheat1.cmake)        # CHEAT-1: the open Cheat Mode of custom games (appends to OPENBFME_SIM_SOURCES; OPENBFME_CHEAT1_TESTS)
include(cmake/Gamemodes1.cmake) # GAMEMODES-1: the game modes' tests (OPENBFME_GAMEMODES1_TESTS)
include(cmake/Move3.cmake)      # MOVE-3: horde spacing, the blocked path patch (appends to OPENBFME_SIM_SOURCES; OPENBFME_MOVE3_TESTS)
include(cmake/PathRebuild.cmake) # PATH-REBUILD: the finish of a found path, RW 0x767B0E (appends to OPENBFME_SIM_SOURCES)
include(cmake/Input1.cmake)     # INPUT-1: RotWK's input layer (OPENBFME_INPUT1_TESTS)
include(cmake/Opts2.cmake)      # OPTS-2: the Options menu (OPENBFME_OPTS2_TESTS)
include(cmake/Opts3.cmake)      # OPTS-3: the OpenBFME page of the Options screen (appends to OPENBFME_APT_SOURCES)
include(cmake/Opts6.cmake)      # OPTS-6: menu keyboard / controller navigation, the modal in-game menu (appends to OPENBFME_APT_SOURCES)
include(cmake/Play1.cmake)      # PLAY-1: the tribute, the placement ghost (appends to OPENBFME_SIM_SOURCES; OPENBFME_PLAY1_SOURCES / _TESTS)
include(cmake/Play4.cmake)      # PLAY-4: the guard machine, the tester's gameplay report (appends to OPENBFME_SIM_SOURCES; OPENBFME_PLAY4_TESTS)
include(cmake/MapReset1.cmake)  # MAPRESET-1: map.ini overrides reset before every game (OPENBFME_MAPRESET1_TESTS)
include(cmake/FactA.cmake)      # FACT-A: Men / Elves / Dwarves content through the HUD, selling (appends to OPENBFME_SIM_SOURCES; OPENBFME_FACTA_TESTS)
include(cmake/FactC.cmake)      # FACT-C: the Goblins / Angmar content through the HUD (OPENBFME_FACTC_TESTS)
include(cmake/Bugs1.cmake)      # BUGS-1: backlog bugs (production exits, hero requests; OPENBFME_BUGS1_TESTS)
include(cmake/Save2.cmake)      # SAVE-2: the command-log save (OPENBFME_SAVE2_CLIENT_SOURCES / _TESTS)
include(cmake/Save4a.cmake)     # SAVE-4a: the Xfer framework, GameState, the core blocks (appends to OPENBFME_SIM_SOURCES; OPENBFME_SAVE4A_TESTS)
include(cmake/Save4c.cmake)     # SAVE-4c: the AI, pathfinder, partition, emotions, shroud and skirmish AI blocks (appends to OPENBFME_SIM_SOURCES; OPENBFME_SAVE4C_TESTS)
include(cmake/Fly1.cmake)       # FLY-1: the GIANT_BIRD flyers (appends to OPENBFME_SIM_SOURCES; OPENBFME_FLY1_TESTS)
include(cmake/Summon1.cmake)    # SUMMON-1: the Thrall Master's summons, the OCL spawned groups (OPENBFME_SUMMON1_TESTS)
include(cmake/Backlog4.cmake)  # BACKLOG4: the teleport forms, the special power runtime, defection (OPENBFME_BACKLOG4_TESTS)
include(cmake/Ship1.cmake)      # SHIP-1: ships and hover units (OPENBFME_SHIP1_TESTS)
include(cmake/RenderWait1.cmake) # RENDERWAIT-1: the render never waits on the logic worker (OPENBFME_RENDERWAIT1_TESTS)
include(cmake/PerfClient.cmake)  # PERF-CLIENT: the client job pool's size while the logic worker is behind (OPENBFME_PERFCLIENT_TESTS)
include(cmake/Backlog2.cmake)   # BACKLOG2: castle / camp / construction ports (appends to OPENBFME_SIM_SOURCES; OPENBFME_BACKLOG2_TESTS)
include(cmake/Contrib1.cmake)   # CONTRIB-1: the known RotWK 2.01 layouts, Data1.big by its entries (OPENBFME_CONTRIB1_TESTS)
include(cmake/Netlag1.cmake)    # NETLAG-1: the command delay of a multiplayer game (OPENBFME_NETLAG1_TESTS)
include(cmake/Save4b.cmake)     # SAVE-4b: the objects, modules, scheduler and object-side subsystems (appends to OPENBFME_SIM_SOURCES; OPENBFME_SAVE4B_TESTS)
include(cmake/Save4d.cmake)     # SAVE-4d: the script engine, victory, weather and the other subsystem blocks (appends to OPENBFME_SIM_SOURCES; OPENBFME_SAVE4D_TESTS)
include(cmake/Save4e.cmake)     # SAVE-4e: the snapshot load's test probe (appends to OPENBFME_SIM_SOURCES; OPENBFME_SAVE4E_TESTS)
include(cmake/Platformicon1.cmake) # PLATFORMICON-1: each player's system beside the name (OPENBFME_PLATFORMICON1_TESTS)
include(cmake/Ownerfix1.cmake)  # OWNERFIX-1: problems the owner hit playing (OPENBFME_OWNERFIX1_TESTS)
include(cmake/B2spell1.cmake)  # B2SPELL-1: the BFME2 campaign spell book (OPENBFME_B2SPELL1_TESTS)
include(cmake/Visual2.cmake)    # VISUAL-2: the owner's fog leak, tree sway and colouring (OPENBFME_VISUAL2_SOURCES / _TESTS)
include(cmake/Ownerfix2.cmake)  # OWNERFIX-2: the owner's playtest of 2026-10-17 (OPENBFME_OWNERFIX2_CLIENT_SOURCES / _TESTS)
include(cmake/Lumber1.cmake)    # LUMBER1: the evil lumber mills' harvesting workers (appends to OPENBFME_SIM_SOURCES; OPENBFME_LUMBER1_TESTS)
include(cmake/Trees1.cmake)     # TREES1: units crush trees, construction clears them (OPENBFME_TREES1_TESTS)
include(cmake/Backlog8.cmake)   # BACKLOG-8: formations, horde wall scaling, auto ability melee position (appends to OPENBFME_SIM_SOURCES)
include(cmake/Wotr1.cmake)      # WOTR-1: War of the Ring (appends to OPENBFME_SIM_SOURCES; OPENBFME_WOTR1_TESTS)
include(cmake/Menufix1.cmake)   # MENUFIX-1: the menus, consistent and retail-looking (OPENBFME_MENUFIX1_TESTS)
include(cmake/Hudredraw1.cmake) # HUDREDRAW-1: the HUD redraws only the changed Apt levels (OPENBFME_HUDREDRAW1_TESTS)
include(cmake/Chat1.cmake)      # CHAT-1: in-game chat and beacons (OPENBFME_CHAT1_CLIENT_SOURCES / _TESTS)
include(cmake/Campui1.cmake)    # CAMPUI-1: the campaign presentation, the mission objectives (appends to OPENBFME_SIM_SOURCES; OPENBFME_CAMPUI1_TESTS)
include(cmake/Camanim1.cmake)   # CAMANIM-1: MOVE_CAMERA_BY_ANIMATION, the map's camera animations (OPENBFME_CAMANIM1_SOURCES / _TESTS)
include(cmake/Offmap1.cmake)    # OFFMAP-1: off-map map objects and horde members (OPENBFME_OFFMAP1_TESTS)
include(cmake/Wall1.cmake)      # WALL-1: walkable wall tops and ramps (appends to OPENBFME_SIM_SOURCES; OPENBFME_WALL1_TESTS)
include(cmake/MechD.cmake)      # MECH-D: wall climbing (OPENBFME_MECHD_TESTS)
include(cmake/Wall2.cmake)      # WALL-2: portals, portal modules, raised walkways (appends to OPENBFME_SIM_SOURCES; OPENBFME_WALL2_TESTS)
include(cmake/Bridge1.cmake)    # BRIDGE-1: retail bridges crossed and destroyed (OPENBFME_BRIDGE1_TESTS)
include(cmake/Siege1.cmake)     # SIEGE-1: the siege units (appends to OPENBFME_SIM_SOURCES; OPENBFME_SIEGE1_TESTS)
include(cmake/Castlearea1.cmake) # CASTLEAREA-1: the castle area triggers (OPENBFME_CASTLEAREA1_TESTS)
include(cmake/Weather1.cmake)   # WEATHER-1: snow, rain, darkness, lightning, the weather sound (client sources; OPENBFME_WEATHER1_TESTS)
include(cmake/Port64.cmake)     # PORT-64: RubbleRiseUpdate, the rubble rise of a destroyed camp or castle piece (OPENBFME_PORT64_TESTS)
include(cmake/Bldfx1.cmake)     # FEAT-BLDFX-1: the FXList nugget sinks, scorches, decals, light pulses, camera shakers (OPENBFME_BLDFX1_SOURCES / _TESTS)
include(cmake/Decompfix1109.cmake) # DECOMPFIX-1109: FLEECHASE-1, ENTERADJUST-1, REQTHROTTLE-1 (OPENBFME_DECOMPFIX1109_TESTS)
include(cmake/Port5.cmake)      # PORT-5: the bird's deferred ability target (OPENBFME_PORT5_TESTS)
include(cmake/Port256.cmake)   # PORT-256: the weapon-switching powers (OPENBFME_PORT256_TESTS)
include(cmake/Port426.cmake) # PORT-426: Shift on a production button queues five units (fork issue 426; OPENBFME_PORT426_TESTS)
include(cmake/Port439.cmake)    # PORT-439: the script action FOCAL_LENGTH_CAMERA (the view's focal length; OPENBFME_PORT439_TESTS)
include(cmake/Port222.cmake)    # PORT-222: a level grant fills a horde's experience pool (OPENBFME_PORT222_TESTS)
include(cmake/Taintarea1.cmake) # TAINTAREA-1: TheTaintManager, the taint / elven wood grid (appends to OPENBFME_SIM_SOURCES; OPENBFME_TAINTAREA1_TESTS)
include(cmake/Local94.cmake)    # LOCAL-94: the last 8 condition / action types of the script map (OPENBFME_LOCAL94_TESTS)
include(cmake/Threatlevel1.cmake) # THREATLEVEL-1: the map scripts' threat conditions and counters (appends to OPENBFME_SIM_SOURCES; OPENBFME_THREATLEVEL1_TESTS)
include(cmake/Buildclear1.cmake) # BUILDCLEAR-1: the placement's clear-of-objects test RW 0x796D37 (OPENBFME_BUILDCLEAR1_TESTS)
include(cmake/Bldgdebris1.cmake) # BLDGDEBRIS-1: the DamageCreationList debris and the siege side damage of ActiveBody (OPENBFME_BLDGDEBRIS1_TESTS)
include(cmake/Port294.cmake)    # PORT-294: ObjectCreationUpgrade's own mux slots — wouldUpgrade, postUpgradeCheck, isPermanent (OPENBFME_PORT294_TESTS)
include(cmake/Port198.cmake) # PORT-198: the SpawnBehavior order slots and Player::onUnitCreated (OPENBFME_PORT198_TESTS)
include(cmake/Port316.cmake)
include(cmake/Port301.cmake)    # PORT-301: ShareExperienceBehavior — the hero-experience-sharing switch (TheGameLogic + 0x9F) and the share counter's snapshot layout (OPENBFME_PORT301_TESTS)
include(cmake/PoisonedBehavior.cmake) # PoisonedBehavior (RW 0x008863B0; OPENBFME_POISONED_BEHAVIOR_TESTS)
include(cmake/StoreTeleportPowers.cmake) # StoreObjectsSpecialPower + TeleportToCasterSpecialPower (OPENBFME_STORE_TELEPORT_TESTS)
include(cmake/WallUpgradeUpdate.cmake) # WallUpgradeUpdate (RW 0x8AEBD3 / 0x8AEBA6; OPENBFME_WALL_UPGRADE_UPDATE_TESTS)
include(cmake/Port206.cmake) # PORT-206: WeaponBonusUpgrade PLAYER_UPGRADE writer (OPENBFME_PORT206_TESTS)
include(cmake/ReflectDamage.cmake) # ReflectDamage (RW 0x8BED43; OPENBFME_REFLECT_DAMAGE_TESTS)
include(cmake/Port113.cmake)    # PORT-113: the light points of the War of the Ring (appends to OPENBFME_SIM_SOURCES; OPENBFME_PORT113_TESTS)
add_library(openbfme_core STATIC
    ${OPENBFME_PLAY2_SOURCES}
    ${OPENBFME_APT_SOURCES}
    ${OPENBFME_AUDIO4_CLIENT_SOURCES}
    ${OPENBFME_EVADAMAGE1_CLIENT_SOURCES}
    ${OPENBFME_DECOMP2_CLIENT_SOURCES}
    ${OPENBFME_FX_SOURCES}
    ${OPENBFME_BLDFX1_SOURCES}
    ${OPENBFME_PROD_SOURCES}
    ${OPENBFME_AUDIO_SOURCES}
    ${OPENBFME_START_SOURCES}
    ${OPENBFME_MOVE_SOURCES}
    ${OPENBFME_HUD_SOURCES}
    ${OPENBFME_QA1_SOURCES}
    ${OPENBFME_HUD2_SOURCES}
    ${OPENBFME_COMBAT_SOURCES}
    ${OPENBFME_STRUCTURE_SOURCES}
    ${OPENBFME_RENDER_SOURCES}
    ${OPENBFME_RENDER4_SOURCES}
    ${OPENBFME_GLOW1_SOURCES}
    ${OPENBFME_RENDER2_SOURCES}
    ${OPENBFME_FX2_SOURCES}
    ${OPENBFME_FX3_SOURCES}
    ${OPENBFME_FOGFX1_SOURCES}
    ${OPENBFME_SMOOTH_SOURCES}
    ${OPENBFME_OCCLUDE1_SOURCES}
    ${OPENBFME_PROJ2_SOURCES}
    ${OPENBFME_STEALTH_SOURCES}
    ${OPENBFME_END1_SOURCES}
    ${OPENBFME_PLAY1_SOURCES}
    ${OPENBFME_WOTR1_SOURCES}
    ${OPENBFME_MP2_CLIENT_SOURCES}
    ${OPENBFME_SAVE2_CLIENT_SOURCES}
    ${OPENBFME_MP3_CLIENT_SOURCES}
    ${OPENBFME_UI1_CLIENT_SOURCES}
    ${OPENBFME_RELEASE1_SOURCES}
    ${OPENBFME_UI2_CLIENT_SOURCES}
    ${OPENBFME_UI4_CLIENT_SOURCES}
    ${OPENBFME_OWNERFIX2_CLIENT_SOURCES}
    ${OPENBFME_CHAT1_CLIENT_SOURCES}
    ${OPENBFME_UI6_CLIENT_SOURCES}
    ${OPENBFME_OWNERFIX3_CLIENT_SOURCES}
    ${OPENBFME_ANTICHEAT_SOURCES}
    ${OPENBFME_SCRIPT1_SOURCES}
    ${OPENBFME_CAMANIM1_SOURCES}
    ${OPENBFME_CAMP1_SOURCES}
    ${OPENBFME_HUD5_CLIENT_SOURCES}
    ${OPENBFME_HUD6_CLIENT_SOURCES}
    ${OPENBFME_HOVER1_CLIENT_SOURCES}
    ${OPENBFME_BLOBSHADOW1_CLIENT_SOURCES}
    ${OPENBFME_CAH1_SOURCES}
    ${OPENBFME_SDK0_SOURCES}
    ${OPENBFME_SDK2_SOURCES}
    ${OPENBFME_RULES1_SOURCES}
    ${OPENBFME_MENUWORK1_SOURCES}
    ${OPENBFME_CAMP2_SOURCES}
    ${OPENBFME_CAMPUI1_STANCE_SOURCES}
    ${OPENBFME_VISUAL2_SOURCES}
    ${OPENBFME_CAMPSAVE1_SOURCES}
    src/Common/AsciiString.cpp
    src/Common/ShaderVaryings.cpp
    src/Common/LogicFrameClock.cpp
    src/Common/MD5.cpp
    src/Common/MiniJson.cpp
    src/Common/System/LooseFileScan.cpp
    # OBJ-1: object model
    src/GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DModelDraw.cpp
    src/GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DDrawServices.cpp
    src/GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DModelDrawBones.cpp
    src/GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DScriptedModelDraw.cpp
    src/Libraries/file/TextFile.cpp
    src/Libraries/file/Win32Path.cpp
    src/Common/System/ArchiveFile.cpp
    src/Common/System/ArchiveFileSystem.cpp
    src/Common/System/ModMount.cpp
    src/Common/System/ModEngineFeatures.cpp
    src/Common/System/RetailArchivePolicy.cpp
    src/GameClient/MapCache.cpp
    src/GameClient/MapWeather.cpp
    src/GameClient/TGAFile.cpp
    src/GameClient/TerrainAtlas.cpp
    src/GameClient/TerrainRoads.cpp
    src/GameClient/WaterGeometry.cpp
    src/GameEngineDevice/W3DDevice/GameClient/AssetCatalog.cpp
    src/GameEngineDevice/W3DDevice/GameClient/HeightMapMesh.cpp
    src/GameEngineDevice/W3DDevice/GameClient/TerrainComposite.cpp
    src/GameEngineDevice/W3DDevice/GameClient/WorldHeightMap.cpp
    src/GameEngineDevice/W3DDevice/GameClient/WorldHeightMapUV.cpp
    src/Libraries/Compression/CompressionManager.cpp
    src/Libraries/Compression/EAC/refdecode.cpp
    src/GameEngineDevice/Win32Device/Common/ArchiveHandle.cpp
    src/GameEngineDevice/Win32Device/Common/Win32BIGFile.cpp
    src/GameEngineDevice/Win32Device/Common/Win32BIGFileSystem.cpp
    src/Libraries/WWVegas/WWLib/chunkio.cpp
    src/Libraries/WWVegas/WW3D2/assetmgr.cpp
    src/Libraries/WWVegas/WW3D2/hcanim.cpp
    src/Libraries/WWVegas/WW3D2/hlod.cpp
    src/Libraries/WWVegas/WW3D2/hrawanim.cpp
    src/Libraries/WWVegas/WW3D2/mapper.cpp
    src/Libraries/WWVegas/WW3D2/meshrender.cpp
    src/Libraries/WWVegas/WW3D2/w3dstops.cpp
    src/Libraries/WWVegas/WW3D2/w3dshadergen.cpp
    src/Libraries/WWVegas/WW3D2/fxshadergen.cpp
    src/Libraries/WWVegas/WW3D2/w3dfxconvert.cpp
    src/Libraries/WWVegas/WW3D2/textureloader.cpp
    src/GameEngineDevice/W3DDevice/GameClient/HouseColor.cpp
    src/Libraries/WWVegas/WW3D2/shader.cpp
    src/Libraries/WWVegas/WW3D2/htree.cpp
    src/Libraries/WWVegas/WW3D2/meshmdlio.cpp
    src/Libraries/WWVegas/WW3D2/motchan.cpp
    src/Libraries/WWVegas/WW3D2/part_ldr.cpp
    src/Libraries/WWVegas/WW3D2/shdmesh.cpp
    src/Libraries/WWVegas/WW3D2/w3dchunks.cpp
    ${OPENBFME_EMBEDDED_CPP})
# ---- the simulation manifest -------------------------------------------------------------------------------------------------------
# OPENBFME_SIM_SOURCES is THE list of simulation sources (code whose results enter the lockstep state hash, and the loaders of the numbers that feed it). Every
# translation unit of the build is either in it or in the reviewed exclusion list of tools/sim/sim_policy.json (UI, rendering, archive I/O, host pacing,
# each with its reason): a new source in neither fails tools/sim/sim_audit.py. A lane that adds simulation
# code appends its sources to a list(APPEND OPENBFME_SIM_SOURCES ...) block below, never to a plain target_sources(): the list is registered
# once and written to <build>/sim_manifest.json, and tools/sim/sim_audit.py (run it after configure/build) fails for a source under a
# simulation path that is not listed here, for a compile command without the flags of cmake/SimFp.cmake, and for floating-point arithmetic
# outside the numeric facade. The floating-point flags themselves are NOT per file: openbfme_sim_fp is linked PUBLIC by openbfme_core.
# ---- shared numeric facade and simulation data (the numeric state, the map, the sides, the object name index, the script data) ----
list(APPEND OPENBFME_SIM_SOURCES
    src/Common/System/NumericState.cpp
    src/GameLogic/Map/SidesList.cpp
    src/GameLogic/Map/TerrainLogic.cpp
    src/GameLogic/Map/ActiveBoundary.cpp
    src/GameLogic/Object/ObjectNameIndex.cpp
    src/GameLogic/ScriptEngine/Scripts.cpp)
# ---- data loaders that feed the simulation (INI parsers, object / module templates, map chunks, the retail object world): their numbers are simulation inputs ----
list(APPEND OPENBFME_SIM_SOURCES
    src/Common/INI/INI.cpp
    src/Common/INI/INIBlockStubs.cpp
    src/Common/INI/INIFieldParsers.cpp
    src/Common/INI/INIMacro.cpp
    src/Common/NameKeyGenerator.cpp
    src/Common/ModelState.cpp
    src/Common/System/DataChunk.cpp
    src/Common/System/Dict.cpp
    src/Common/System/SubsystemInitOrder.cpp
    src/Common/System/SubsystemLegend.cpp
    src/Common/Thing/ModuleFactory.cpp
    src/Common/Thing/RwFieldTables.cpp
    src/Common/Thing/RwGrammar.cpp
    src/Common/Thing/ThingFactory.cpp
    src/Common/Thing/ThingTemplate.cpp
    src/GameClient/MapChunks.cpp
    src/GameClient/MapStops.cpp
    src/GameClient/MapUtil.cpp
    src/GameClient/TerrainTypes.cpp
    src/GameClient/MapObjectRuntime.cpp
    src/GameClient/MapCreationHooks.cpp
    src/GameClient/MapHordeSpawn.cpp
    src/GameLogic/Object/RetailObjectWorld.cpp)
# ---- HORDE-1 sources (horde and locomotor data, kinematics, slot logic) ----
list(APPEND OPENBFME_SIM_SOURCES
    src/Common/RandomValue.cpp
    src/GameLogic/Object/Locomotor.cpp
    src/GameLogic/Object/LocomotorMove.cpp
    src/GameLogic/BitFlags.cpp
    src/GameLogic/BitFlagNames.cpp
    src/GameLogic/ObjectFilter.cpp
    src/GameLogic/Object/Contain/ContainParseHooks.cpp
    src/GameLogic/Object/Contain/OpenContain.cpp
    src/GameLogic/Object/Contain/TransportContain.cpp
    src/GameLogic/Object/Contain/HordeContain.cpp
    src/GameLogic/Object/Contain/HordeContainCore.cpp)
# ---- MAPOBJ-1 sources (the map's objects on the terrain: draw module data; client side) ----
target_sources(openbfme_core PRIVATE
    src/GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DTreeDraw.cpp
    src/GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DModelDrawVariants.cpp
    src/GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DDrawModules.cpp
    src/GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DLightDraw.cpp # lane LOCAL-28 (object lights, both editions)
    src/GameClient/DrawableLight.cpp # lane LOCAL-28: the drawable's light step and bone position (client only, excluded from the sim audit)
    src/Libraries/WWVegas/WWMath/matrix3d.cpp # lane LOCAL-25 (#430): Matrix3D::Rotate_X / _Y / _Z (client only)
    src/GameClient/DrawablePhysics.cpp # lane LOCAL-25 (#430): the drawable's presentation physics, pitch / roll / suspension (client only, excluded from the sim audit)
    src/GameClient/MapObjectDrawables.cpp
    src/GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DLuaDrawScriptHost.cpp)
# ---- LUA-1 sources (Lua scripting: XML reader, event registry, engine, bindings) ----
list(APPEND OPENBFME_SIM_SOURCES
    src/GameLogic/ScriptEngine/LuaXml.cpp
    src/GameLogic/ScriptEngine/LuaRuntime.cpp
    src/GameLogic/ScriptEngine/LuaDrawableState.cpp
    src/GameLogic/ScriptEngine/LuaScriptEvents.cpp
    src/GameLogic/ScriptEngine/LuaScriptEngine.cpp
    src/GameLogic/ScriptEngine/LuaBindings.cpp)
# ---- LOGIC-1 sources (live objects, module runtime, scheduler, players) ----
list(APPEND OPENBFME_SIM_SOURCES
    src/Common/Thing/Thing.cpp
    src/Common/Thing/ThingFactoryObjects.cpp
    src/Common/ModuleRuntime.cpp
    src/Common/PlayerTemplate.cpp
    src/Common/Player.cpp
    src/Common/PlayerList.cpp
    src/Common/Team.cpp
    src/GameLogic/GameLogic.cpp
    src/GameLogic/ObjectTemplateInfo.cpp
    src/GameLogic/Object/Object.cpp
    src/GameLogic/Module/UpdateModule.cpp
    src/GameLogic/Module/UnportedModule.cpp
    src/GameLogic/Module/SpawnUnitBehavior.cpp
    src/GameLogic/Module/ObjectHelper.cpp
    src/GameLogic/Module/ActiveBody.cpp
    src/GameLogic/Module/LogicModules.cpp
    src/GameLogic/Module/FadeAndDieOrnamentUpdate.cpp
    src/GameLogic/Object/Contain/HordeContainRuntime.cpp
    src/GameLogic/GameLogicSettings.cpp
    src/GameLogic/MapObjectLoop.cpp
    src/GameClient/Drawable.cpp
    src/GameClient/DrawableManager.cpp
    src/GameClient/LiveGame.cpp
    src/Common/Thing/KindOfTokens.cpp
    src/GameClient/LiveScripting.cpp
    src/GameClient/MapClassification.cpp)
# ---- COMBAT-1 sources (weapon sets on objects, damage, death, the attack AI, horde combat; cmake/Combat.cmake) ----
list(APPEND OPENBFME_SIM_SOURCES ${OPENBFME_COMBAT_SOURCES})
# ---- COMBAT-2 sources (structure bodies, the collapse, victory; cmake/Structure.cmake) ----
list(APPEND OPENBFME_SIM_SOURCES ${OPENBFME_STRUCTURE_SOURCES})
# ---- AI-1 sources (the skirmish AI: data, manager, players; cmake/SkirmishAI.cmake) ----
list(APPEND OPENBFME_SIM_SOURCES ${OPENBFME_SKIRMISH_AI_SOURCES})
# ---- HORDE-2 sources (crush, flanking, horde melee; cmake/Horde2.cmake) ----
list(APPEND OPENBFME_SIM_SOURCES ${OPENBFME_HORDE2_SOURCES})
# ---- SPELL-1 sources (sciences, ranks, special powers; cmake/Spell.cmake) ----
list(APPEND OPENBFME_SIM_SOURCES ${OPENBFME_SPELL_SOURCES})
# ---- VIS-1 sources (the shroud manager and its settings; cmake/Vis.cmake) ----
list(APPEND OPENBFME_SIM_SOURCES ${OPENBFME_VIS_SOURCES})
# ---- PROD-1 sources (command sets, production queues, exits, rally points, the command dispatcher; cmake/Production.cmake) ----
list(APPEND OPENBFME_SIM_SOURCES ${OPENBFME_PROD_SOURCES})
# ---- WEAPON-1 sources (weapons, armour and damage: data and the deterministic core) ----
list(APPEND OPENBFME_SIM_SOURCES
    src/GameLogic/WeaponNames.cpp
    src/GameLogic/Object/Weapon.cpp
    src/GameLogic/Object/WeaponNugget.cpp
    src/GameLogic/Object/WeaponSet.cpp
    src/GameLogic/Object/Armor.cpp
    src/GameLogic/Object/ArmorSet.cpp
    src/GameLogic/Object/DamageFX.cpp
    src/GameLogic/Object/Damage.cpp
    src/GameLogic/Object/WeaponStores.cpp
    src/GameLogic/Object/WeaponState.cpp)
# ---- ECON-1 sources (the economy: resources, income, command points, cost modifiers; the settings and filter loaders feed it) ----
list(APPEND OPENBFME_SIM_SOURCES
    src/Common/CommandPoints.cpp
    src/GameLogic/ObjectFilterMatch.cpp
    src/GameLogic/EconomySettings.cpp
    src/GameLogic/Economy.cpp
    src/GameLogic/System/TerrainResourceManager.cpp
    src/GameLogic/System/PathfinderResourceTerrain.cpp
    src/GameLogic/Module/TerrainResourceBehavior.cpp
    src/GameLogic/Module/AutoDepositUpdate.cpp
    src/GameLogic/Module/UpgradeModules.cpp
    src/GameLogic/Module/MoneyEventModules.cpp
    src/GameLogic/Module/EconomyModules.cpp)
# ---- UPGRADE-1 sources (the UpgradeCenter, the upgrade modules; cmake/Upgrade.cmake) ----
list(APPEND OPENBFME_SIM_SOURCES ${OPENBFME_UPGRADE_SOURCES})
list(APPEND OPENBFME_SIM_SOURCES ${OPENBFME_PATH2_SOURCES})
list(APPEND OPENBFME_SIM_SOURCES ${OPENBFME_NET_SOURCES}) # MP-1
# ---- XP-1 sources (experience, veterancy, attribute modifiers; cmake/Experience.cmake) ----
list(APPEND OPENBFME_SIM_SOURCES ${OPENBFME_XP_SOURCES})
# ---- PATH-1 sources (pathfinder grid, zones, A*, AI move path) ----
list(APPEND OPENBFME_SIM_SOURCES
    src/GameLogic/AI/AIPathfind.cpp
    src/GameLogic/AI/AIPathfindCell.cpp
    src/GameLogic/AI/AIPathfindZones.cpp
    src/GameLogic/AI/AIPathfindFootprints.cpp
    src/GameLogic/AI/AIPathfindUnits.cpp
    src/GameLogic/AI/AIPathfindSearch.cpp
    src/GameLogic/AI/AIPathfindPath.cpp
    src/GameLogic/AI/AIPathfindConfig.cpp
    src/GameLogic/AI/AIMove.cpp
    src/GameLogic/Map/TerrainPathfindSource.cpp
    src/GameClient/MapPathfindObjects.cpp)
include(cmake/ParticleBoneFollow.cmake)
# ---- register the manifest once (after every lane's block above) and write it for the audit ----
list(REMOVE_DUPLICATES OPENBFME_SIM_SOURCES)
target_sources(openbfme_core PRIVATE ${OPENBFME_SIM_SOURCES})
target_sources(openbfme_core PRIVATE ${OPENBFME_SPELL_CLIENT_SOURCES}) # lane SPELL-2 (client sources, Spell.cmake)
target_sources(openbfme_core PRIVATE ${OPENBFME_WEATHER1_CLIENT_SOURCES}) # lane WEATHER-1 (client sources, Weather1.cmake)
# Simulation sources of the GDExtension (they need godot-cpp, so they are registered with the `openbfme` target, not the core): GodotGameWorld.cpp calls the core
# game start (GameLogic/NewGame, a thin caller since START-1), creates the logic objects and queues the player's commands (HUD-1 moves the commands into core);
# GodotGameStart.cpp marshals the lobby's NewGameMessage between Godot Dictionaries and the logic's struct (the values the logic consumes), so it is audited too.
if(OPENBFME_BUILD_GODOT)
    set(OPENBFME_SIM_SOURCES_GODOT src/GodotDevice/GodotGameWorld.cpp src/GodotDevice/GodotGameStart.cpp src/GodotDevice/GodotGameWorldHeroes.cpp src/GodotDevice/GodotGameWorldStealth.cpp src/GodotDevice/GodotGameWorldGarrison.cpp src/GodotDevice/GodotGameWorldCah.cpp src/GodotDevice/GodotLivingWorld.cpp) # WOTR-1: the strategic game's orders; CAH-1: the builder's map mode; HERO-1: the hero commands; STEALTH-1: the stealth viewer helpers; GARRISON-1: the garrison commands
endif()
openbfme_sim_write_manifest(${CMAKE_CURRENT_BINARY_DIR}/sim_manifest.json)
# `cmake --build <dir> --target sim_audit` (after the build): the flags of every compile command, the manifest and the type-aware AST scan (tools/sim/sim_audit.py)
find_program(OPENBFME_PYTHON NAMES python3 python)
if(OPENBFME_PYTHON)
    add_custom_target(sim_audit
        COMMAND ${OPENBFME_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/../tools/sim/sim_audit.py --build ${CMAKE_BINARY_DIR}
        COMMENT "Auditing the simulation floating-point contract (tools/sim/sim_audit.py)"
        VERBATIM USES_TERMINAL)
endif()
target_include_directories(openbfme_core PUBLIC src PRIVATE thirdparty)
target_link_libraries(openbfme_core PUBLIC openbfme_float_chars)
target_link_libraries(openbfme_core PUBLIC openbfme_lua)
target_link_libraries(openbfme_core PUBLIC openbfme_luau) # lane SDK-2
if(WIN32)
    target_link_libraries(openbfme_core PRIVATE dbghelp)
endif()
# DEP-1: std::thread (LiveGameRunner) needs libpthread below glibc 2.34 (tools/release/build_linux.sh: Godot's Linux SDK, a glibc 2.28
# sysroot); on a newer glibc FindThreads adds nothing (pthread is in libc). Link-only: no compile flag, so the sim flag audit is unchanged.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(Threads REQUIRED)
    target_link_libraries(openbfme_core PUBLIC Threads::Threads)
endif()
add_dependencies(openbfme_core openbfme_build_version) # RELEASE-1: the generated BuildVersion.gen.cpp
openbfme_sim_register_target(openbfme_core)
set_target_properties(openbfme_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(openbfme_core PRIVATE /W4 /permissive- /utf-8)
    target_compile_definitions(openbfme_core PUBLIC _CRT_SECURE_NO_WARNINGS NOMINMAX)
endif()

# ---- GDExtension -------------------------------------------------------------------------
if(OPENBFME_BUILD_GODOT)
set(OPENBFME_GODOT_BIN "${CMAKE_CURRENT_SOURCE_DIR}/../godot/bin" CACHE PATH "OpenBFME Godot extension output directory")
add_library(openbfme SHARED
    src/GodotDevice/register_types.cpp
    src/GodotDevice/GodotRetailFileSystem.cpp
    src/GodotDevice/GodotW3DModelBuilder.cpp
    src/GodotDevice/GodotW3DMaterial.cpp
    src/GodotDevice/GodotW3DInstancer.cpp
    src/GodotDevice/GodotLogicClock.cpp
    src/GodotDevice/GodotMapTerrain.cpp
    src/GodotDevice/GodotMapObjectBuilder.cpp
    # APT-3: the retail menus on screen
    src/GodotDevice/GodotAptPlayer.cpp
    src/GodotDevice/GodotMouse.cpp
    src/GodotDevice/GodotInGameHud.cpp
    src/GodotDevice/GodotPlacementGhost.cpp # BUILD-5
    ${OPENBFME_BLOBSHADOW1_DEVICE_SOURCES} # BLOBSHADOW-1
    src/GodotDevice/GodotPathfindView.cpp
    src/GodotDevice/GodotGameWorldPrewarm.cpp # PERF-4: client model prewarm, excluded from the sim audit
    # FX-1: FXLists and particle systems
    src/GodotDevice/GodotFXPlayer.cpp
    src/GodotDevice/GodotShaderBudget.cpp # SHADER-BUDGET-1
    # START-1: the new-game message and the load screen as Godot data
    ${OPENBFME_START_GODOT_SOURCES}
    ${OPENBFME_RENDER3_GODOT_SOURCES}
    ${OPENBFME_RENDER4_GODOT_SOURCES}
    ${OPENBFME_GLOW1_GODOT_SOURCES}
    ${OPENBFME_AUDIO_GODOT_SOURCES}
    ${OPENBFME_SCRIPT1_GODOT_SOURCES}
    ${OPENBFME_CHEAT1_GODOT_SOURCES}
    ${OPENBFME_CAMP1_GODOT_SOURCES}
    ${OPENBFME_SAVE2_GODOT_SOURCES}
    ${OPENBFME_CAMP2_GODOT_SOURCES}
    ${OPENBFME_RELEASE1_GODOT_SOURCES}
    ${OPENBFME_UI2_GODOT_SOURCES}
    ${OPENBFME_UI4_GODOT_SOURCES}
    ${OPENBFME_UI6_GODOT_SOURCES}
    ${OPENBFME_HUD4_GODOT_SOURCES}
    ${OPENBFME_HUD6_GODOT_SOURCES}
    ${OPENBFME_CAH1_GODOT_SOURCES}
    ${OPENBFME_WEATHER1_GODOT_SOURCES})
target_sources(openbfme PRIVATE ${OPENBFME_SIM_SOURCES_GODOT}) # the simulation sources of the extension (listed in the manifest)
target_link_libraries(openbfme PRIVATE openbfme_core godot-cpp)
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    enable_language(OBJCXX)
    target_sources(openbfme PRIVATE src/GodotDevice/MacOSTrackpad.mm)
    target_compile_options(openbfme PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>) # ARC for the Objective-C++ trackpad monitor only, no per-file list
    target_link_libraries(openbfme PRIVATE "-framework AppKit")
endif()
if(UNIX AND NOT APPLE)
    # The extension links libstdc++ statically; without this its exported locale facet ids collide with the system runtime that Mesa loads into a
    # windowed Godot, and the first stream integer extraction (std::istream >> int) dispatches into the wrong codecvt and crashes (PROD-1 review r1).
    target_link_options(openbfme PRIVATE "-Wl,--exclude-libs,ALL")
    # Lane DEP-2: export the entry symbol only (the static runtime and all our symbols local), drop unreferenced sections
    target_link_options(openbfme PRIVATE "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/cmake/openbfme-linux-exports.ver" "-Wl,--gc-sections")
    set_property(TARGET openbfme APPEND PROPERTY LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/cmake/openbfme-linux-exports.ver)
    # ... and provide powf (GLIBC_2.27) and getentropy (GLIBC_2.25) itself (src/GodotDevice/LinuxRuntimeShims.cpp)
    target_sources(openbfme PRIVATE src/GodotDevice/LinuxRuntimeShims.cpp)
    target_link_options(openbfme PRIVATE "-Wl,--wrap=powf,--wrap=getentropy")
endif()
if(OPENBFME_LINUX_DEBUG_FILE AND UNIX AND NOT APPLE)
    # godot-cpp's interface holds only its release `-s` link option (cmake/common_compiler_flags.cmake): the strip happens after the split
    set_property(TARGET godot-cpp PROPERTY INTERFACE_LINK_OPTIONS "")
    find_program(OPENBFME_OBJCOPY NAMES objcopy llvm-objcopy REQUIRED)
    add_custom_command(TARGET openbfme POST_BUILD
        COMMAND "${OPENBFME_OBJCOPY}" --only-keep-debug "$<TARGET_FILE:openbfme>" "$<TARGET_FILE:openbfme>.debug"
        COMMAND "${OPENBFME_OBJCOPY}" --strip-all "$<TARGET_FILE:openbfme>"
        COMMAND "${CMAKE_COMMAND}" -E chdir "$<TARGET_FILE_DIR:openbfme>" "${OPENBFME_OBJCOPY}" "--add-gnu-debuglink=$<TARGET_FILE_NAME:openbfme>.debug"
                "$<TARGET_FILE_NAME:openbfme>"
        VERBATIM)
endif()
get_target_property(GODOTCPP_SUFFIX godot-cpp GODOTCPP_SUFFIX)
set_target_properties(openbfme PROPERTIES
    PREFIX ""
    OUTPUT_NAME "openbfme${GODOTCPP_SUFFIX}"
    LIBRARY_OUTPUT_DIRECTORY "$<1:${OPENBFME_GODOT_BIN}>"
    RUNTIME_OUTPUT_DIRECTORY "$<1:${OPENBFME_GODOT_BIN}>"
    PDB_OUTPUT_DIRECTORY "$<1:${OPENBFME_GODOT_BIN}>")
if(MSVC)
    target_compile_options(openbfme PRIVATE /utf-8)
endif()
# DEVPORT-6: godot/openbfme.gdextension names an arm64 library for Apple Silicon (the default build here, Apple Silicon only) beside the
# universal one; Godot loads the most specific entry and never falls back. A universal build (the CI Mac's env.sh) therefore also writes
# its arm64 slice under the arm64 name, so the project loads whichever way the Mac build was configured.
if(APPLE AND "arm64" IN_LIST CMAKE_OSX_ARCHITECTURES AND "x86_64" IN_LIST CMAKE_OSX_ARCHITECTURES)
    add_custom_command(TARGET openbfme POST_BUILD
        COMMAND lipo "$<TARGET_FILE:openbfme>" -thin arm64 -output "${OPENBFME_GODOT_BIN}/openbfme.macos.template_debug.arm64.dylib"
        VERBATIM)
endif()
endif()

# ---- unit tests --------------------------------------------------------------------------
if(OPENBFME_BUILD_TESTS)
include(cmake/AudioFixtures.cmake)
include(cmake/Local135.cmake)   # LOCAL-135: shared RotWK helpers (OPENBFME_LOCAL135_TESTS)
include(cmake/Local124.cmake)   # LOCAL-124: FakePathfindPortalBehaviour::xfer load re-registration (fork issue 808)
include(cmake/Local176.cmake)   # LOCAL-176: TeamDefeatCondition::isTeamDefeated (RW 0x901171; fork issue 957)
include(cmake/Local191.cmake)
add_executable(openbfme_tests
    ${OPENBFME_PARTICLEBONEFOLLOW_TESTS}
    tests/test_w3d_taint_mask.cpp
    ${OPENBFME_PORT316_TESTS}
      tests/test_ai_attack_charge.cpp
      tests/test_damage_field_update.cpp
      tests/test_modgap1_deflect.cpp
      tests/test_modgap2_give_upgrade.cpp
      tests/test_ocl_update.cpp
      tests/test_detachable_rider.cpp
      tests/test_modgap2_split.cpp
      tests/test_combine_horde.cpp
      tests/test_fire_weapon_collide.cpp
      tests/test_part_the_heavens_update.cpp
      tests/test_civilian_spawn.cpp
      tests/test_modgap2_ship_death.cpp
      tests/test_modgap2_clearance_geometry.cpp
    ${OPENBFME_PORT426_TESTS}
    ${OPENBFME_PORT330_TESTS}
    tests/test_local_98.cpp
    ${OPENBFME_PORT332_TESTS}
    ${OPENBFME_WIN1_TESTS}
    ${OPENBFME_DEP2_TESTS}
    ${OPENBFME_SMOOTH_TESTS}
    ${OPENBFME_ANIM1_TESTS}
    ${OPENBFME_UPGRADE_TESTS}
    ${OPENBFME_NET_TESTS}
    ${OPENBFME_PATH2_TESTS}
    ${OPENBFME_XP_TESTS}
    ${OPENBFME_FACTB_TESTS}
    ${OPENBFME_PORT439_TESTS}
    ${OPENBFME_PLAY2_TESTS}
    ${OPENBFME_PORT166_TESTS}
    ${OPENBFME_PORT113_TESTS}
    ${OPENBFME_PORT226_TESTS}
    ${OPENBFME_PORT212_TESTS}
    ${OPENBFME_PORT196_TESTS}
    ${OPENBFME_PORT242_TESTS}
    ${OPENBFME_PORT54_TESTS}
    ${OPENBFME_PORT64_TESTS}
    ${OPENBFME_PORT4_TESTS}
    ${OPENBFME_PORT8_TESTS}
    ${OPENBFME_PORT11_TESTS}
    ${OPENBFME_PORT12_TESTS}
    ${OPENBFME_PORT164_TESTS}
    ${OPENBFME_PORT253_TESTS}
    ${OPENBFME_PORT15_TESTS}
    ${OPENBFME_PORT18_TESTS}
    ${OPENBFME_PORT20_TESTS}
    ${OPENBFME_PORT329_TESTS}
    ${OPENBFME_PORT22_TESTS}
    ${OPENBFME_PORT37_TESTS}
    ${OPENBFME_PORT24_TESTS}
    ${OPENBFME_PORT114_TESTS}
    ${OPENBFME_PORT1_TESTS}
    ${OPENBFME_PORT6_TESTS}
    ${OPENBFME_EVACUATEDAMAGE_TESTS}
    ${OPENBFME_SPECIALENEMYSENSE_TESTS}
    ${OPENBFME_GIANTBIRDSLOWDEATH_TESTS}
    ${OPENBFME_SPAWNUNIT_TESTS}
    ${OPENBFME_PORT55_TESTS}
    ${OPENBFME_PORT62_TESTS}
    ${OPENBFME_PORT40_TESTS}
    ${OPENBFME_PORT78_TESTS}
    ${OPENBFME_PORT46_TESTS}
    ${OPENBFME_PORT61_TESTS}
    ${OPENBFME_PORT13_TESTS}
    ${OPENBFME_PORT39_TESTS}
    ${OPENBFME_PORT45_TESTS}
    ${OPENBFME_PORT9_TESTS}
    ${OPENBFME_PORT7_TESTS}
    ${OPENBFME_PORT58_TESTS}
    ${OPENBFME_PORT217_TESTS}
    ${OPENBFME_PORT101_TESTS}
    ${OPENBFME_PORT86_TESTS}
    ${OPENBFME_PORT10_TESTS}
    ${OPENBFME_PORT17_TESTS}
    ${OPENBFME_AIMWEAPON_TESTS}
    ${OPENBFME_PORT307_TESTS}
    ${OPENBFME_PORT318_TESTS}
    ${OPENBFME_PLAY4_TESTS}
    ${OPENBFME_MAPRESET1_TESTS}
    ${OPENBFME_APT_TESTS}
    ${OPENBFME_FX_TESTS}
    ${OPENBFME_PROD_TESTS}
    ${OPENBFME_AUDIO_TESTS}
    ${OPENBFME_START_TESTS}
    ${OPENBFME_MOVE_TESTS}
    ${OPENBFME_HUD_TESTS}
    ${OPENBFME_QA1_TESTS}
    ${OPENBFME_HUD2_TESTS}
    ${OPENBFME_RADAR1_TESTS}
    ${OPENBFME_COMBAT_TESTS}
    ${OPENBFME_STRUCTURE_TESTS}
    ${OPENBFME_SPELL_TESTS}
    ${OPENBFME_PORT43_TESTS}
    ${OPENBFME_LOCAL80_TESTS}
    ${OPENBFME_PORT93_TESTS}
    ${OPENBFME_PORT117_TESTS}
    ${OPENBFME_RENDER_TESTS}
    ${OPENBFME_SKIRMISH_AI_TESTS}
    ${OPENBFME_VIS_TESTS}
    ${OPENBFME_RENDER2_TESTS}
    ${OPENBFME_HORDE2_TESTS}
    ${OPENBFME_INTEG1_TESTS}
    ${OPENBFME_RENDER3_TESTS}
    ${OPENBFME_RENDER4_TESTS}
    ${OPENBFME_GLOW1_TESTS}
    ${OPENBFME_FX2_TESTS}
    ${OPENBFME_FX3_TESTS}
    ${OPENBFME_FX4_TESTS}
    ${OPENBFME_BLDFX1_TESTS}
    ${OPENBFME_FOGFX1_TESTS}
    ${OPENBFME_HERO_TESTS}
    ${OPENBFME_MOD1_TESTS}
    ${OPENBFME_MOD2_TESTS}
    ${OPENBFME_MOD3_TESTS}
    ${OPENBFME_PHYS1_TESTS}
    ${OPENBFME_PERF1_TESTS}
    ${OPENBFME_PATHPERF1_TESTS}
    ${OPENBFME_PERF2_TESTS}
    ${OPENBFME_PERF3_TESTS}
    ${OPENBFME_AUDIO3_TESTS}
    ${OPENBFME_AUDIO4_TESTS}
    ${OPENBFME_EVADAMAGE1_TESTS}
    ${OPENBFME_PROJ2_TESTS}
    ${OPENBFME_STEALTH_TESTS}
    ${OPENBFME_OCCLUDE1_TESTS}
    ${OPENBFME_GARRISON_TESTS}
    ${OPENBFME_TRANSPORT_TESTS}
    ${OPENBFME_BUILD_TEST_SOURCES}
    ${OPENBFME_CASTLE1_TESTS}
    ${OPENBFME_END1_TESTS}
    ${OPENBFME_MP2_TESTS}
    ${OPENBFME_SAVE2_TESTS}
    ${OPENBFME_SAVE4A_TESTS}
    ${OPENBFME_SAVE4C_TESTS}
    ${OPENBFME_SAVE4B_TESTS}
    ${OPENBFME_SAVE4D_TESTS}
    ${OPENBFME_SAVE4E_TESTS}
    ${OPENBFME_MP3_TESTS}
    ${OPENBFME_SCRIPT1_TESTS}
    ${OPENBFME_CAMP1_TESTS}
    ${OPENBFME_CAMP2_TESTS}
    ${OPENBFME_CAMPSAVE1_TESTS}
    ${OPENBFME_BFME2CAMP1_TESTS}
    ${OPENBFME_UI1_TESTS}
    ${OPENBFME_RELEASE1_TESTS}
    ${OPENBFME_MOD4_TESTS}
    ${OPENBFME_AIPOW1_TESTS}
    ${OPENBFME_UI2_TESTS}
    ${OPENBFME_UI4_TESTS}
    ${OPENBFME_UI6_TESTS}
    ${OPENBFME_OWNERFIX3_TESTS}
    ${OPENBFME_ANTICHEAT_TESTS}
    ${OPENBFME_PORT256_TESTS}
    ${OPENBFME_SELPERF1_TESTS}
    ${OPENBFME_GARRISON3_TESTS}
    ${OPENBFME_BACKLOG1_TESTS}
    ${OPENBFME_COMBAT3_TESTS}
    ${OPENBFME_COMBAT4_TESTS}
    ${OPENBFME_FLANK1_TESTS}
    ${OPENBFME_ISMOBILE1_TESTS}
    ${OPENBFME_MAPCULL1_TESTS}
    ${OPENBFME_HUD4_TESTS}
    ${OPENBFME_QA2FIX_TESTS}
    ${OPENBFME_EXIT1_TESTS}
    ${OPENBFME_DECOMP2_TESTS}
    ${OPENBFME_DECOMP3_TESTS}
    ${OPENBFME_BACKLOG6_TESTS}
    ${OPENBFME_DECOMP1_TESTS}
    ${OPENBFME_PLAY1_TESTS}
    ${OPENBFME_HUD5_TESTS}
    ${OPENBFME_LOCAL107_TESTS}
    ${OPENBFME_AUTOCAST1_TESTS}
    ${OPENBFME_CAMPUI1_STANCE_TESTS}
    ${OPENBFME_HUD6_TESTS}
    ${OPENBFME_HOVER1_TESTS}
    ${OPENBFME_BLOBSHADOW1_TESTS}
    ${OPENBFME_HUD7_TESTS}
    ${OPENBFME_CAH1_TESTS}
    ${OPENBFME_SDK0_TESTS}
    ${OPENBFME_SDK2_TESTS}
    ${OPENBFME_RULES1_TESTS}
    ${OPENBFME_CHEAT1_TESTS}
    ${OPENBFME_MENUWORK1_TESTS}
    ${OPENBFME_GAMEMODES1_TESTS}
    ${OPENBFME_UBER1_TESTS}
    ${OPENBFME_MOVE3_TESTS}
    ${OPENBFME_INPUT1_TESTS}
    ${OPENBFME_OPTS2_TESTS}
    ${OPENBFME_PLAY1_TESTS}
    ${OPENBFME_FACTA_TESTS}
    ${OPENBFME_FACTC_TESTS}
    ${OPENBFME_BUGS1_TESTS}
    ${OPENBFME_CAMPUI1_TESTS}
    ${OPENBFME_CAMANIM1_TESTS}
    ${OPENBFME_OFFMAP1_TESTS}
    ${OPENBFME_BACKLOG4_TESTS}
    ${OPENBFME_FLY1_TESTS}
    ${OPENBFME_SUMMON1_TESTS}
    ${OPENBFME_LUMBER1_TESTS}
    ${OPENBFME_TREES1_TESTS}
    ${OPENBFME_SHIP1_TESTS}
    ${OPENBFME_RENDERWAIT1_TESTS}
    ${OPENBFME_PERFCLIENT_TESTS}
    ${OPENBFME_BACKLOG2_TESTS}
    ${OPENBFME_CONTRIB1_TESTS}
    ${OPENBFME_NETLAG1_TESTS}
    ${OPENBFME_PLATFORMICON1_TESTS}
    ${OPENBFME_OWNERFIX1_TESTS}
    ${OPENBFME_B2SPELL1_TESTS}
    ${OPENBFME_VISUAL2_TESTS}
    ${OPENBFME_OWNERFIX2_TESTS}
    ${OPENBFME_WOTR1_TESTS}
    ${OPENBFME_MENUFIX1_TESTS}
    ${OPENBFME_HUDREDRAW1_TESTS}
    ${OPENBFME_CHAT1_TESTS}
    ${OPENBFME_WALL1_TESTS}
    ${OPENBFME_MECHD_TESTS}
    ${OPENBFME_WALL2_TESTS}
    ${OPENBFME_BRIDGE1_TESTS}
    ${OPENBFME_SIEGE1_TESTS}
    ${OPENBFME_CASTLEAREA1_TESTS}
    ${OPENBFME_WEATHER1_TESTS}
    ${OPENBFME_DECOMPFIX1109_TESTS}
    ${OPENBFME_PORT5_TESTS}
    tests/test_local_30.cpp
    ${OPENBFME_PORT222_TESTS}
    ${OPENBFME_TAINTAREA1_TESTS}
    ${OPENBFME_LOCAL94_TESTS}
    ${OPENBFME_THREATLEVEL1_TESTS}
    ${OPENBFME_BUILDCLEAR1_TESTS}
    ${OPENBFME_BLDGDEBRIS1_TESTS}
    ${OPENBFME_PORT302_TESTS}
    ${OPENBFME_PORT294_TESTS}
    ${OPENBFME_PORT198_TESTS}
    ${OPENBFME_LOCAL191_TESTS}
    ${OPENBFME_PORT301_TESTS}
    ${OPENBFME_POISONED_BEHAVIOR_TESTS}
    ${OPENBFME_STORE_TELEPORT_TESTS}
    ${OPENBFME_LOCAL135_TESTS}
    ${OPENBFME_WALL_UPGRADE_UPDATE_TESTS}
    ${OPENBFME_LOCAL124_TESTS}
    ${OPENBFME_LOCAL176_TESTS}
    ${OPENBFME_PORT206_TESTS}
    ${OPENBFME_REFLECT_DAMAGE_TESTS}
    tests/test_main.cpp
    tests/test_local_105.cpp
    tests/test_local_136.cpp
    tests/test_big_archive.cpp
    tests/test_parser_fuzz_regressions.cpp
    tests/test_archive_order.cpp
    tests/test_any_language.cpp
    tests/test_mods1_mount.cpp
    tests/test_mods1_retail.cpp
    tests/test_logic_clock.cpp
    tests/test_chunkio.cpp
    tests/test_w3d_htree.cpp
    tests/test_w3d_mesh.cpp
    tests/test_w3d_emitter_shdmesh.cpp
    tests/test_w3d_anim.cpp
    tests/test_w3d_pose.cpp
    tests/test_workerpool.cpp
    tests/test_w3d_mapper.cpp
    tests/test_w3d_shader.cpp
    tests/test_shader_varyings.cpp
    tests/test_w3d_shadergen.cpp
    tests/test_fx_shadergen.cpp
    tests/test_w3d_fxconvert.cpp
    tests/test_w3d_stops.cpp
    tests/test_w3d_render.cpp
    tests/test_w3d_hlod_bone.cpp
    tests/test_w3d_secondary_texture.cpp
    tests/test_w3d_retail_models.cpp
    tests/test_w3d_render_corpus.cpp
    tests/test_asset_catalog.cpp
    tests/test_asset_catalog_oracle.cpp
    tests/test_w3d_corpus.cpp
    tests/test_map_refpack.cpp
    tests/test_map_chunks.cpp
    tests/test_map_corpus.cpp
    tests/test_map_cache.cpp
    tests/test_map_terrain.cpp
    tests/test_map_render.cpp
    tests/test_mod5_user_maps.cpp
    tests/RetailTestMount.cpp
    tests/test_md5_json.cpp
    tests/test_md5_kernel.cpp
    tests/test_textfile.cpp
    tests/test_ini_core.cpp
    tests/test_ini_scanners.cpp
    tests/test_ini_macro.cpp
    tests/test_numeric_state.cpp
    tests/test_win32path.cpp
    tests/test_mount_handles.cpp
    tests/test_subsystem_legend.cpp
    tests/test_ini_retail_golden.cpp
    # OBJ-1
    tests/test_name_key.cpp
    tests/test_object_model.cpp
    tests/test_object_model_retail.cpp
    # ---- HORDE-1 (horde and locomotor data, kinematics, slot logic) ----
    tests/test_game_logic_random.cpp
    tests/test_locomotor.cpp
    tests/test_horde_contain_data.cpp
    tests/test_locomotor_kinematics.cpp
    tests/test_horde_contain_core.cpp
    # ---- WEAPON-1 (weapons, armour and damage) ----
    tests/test_weapon_data.cpp
    tests/test_damage_core.cpp
    tests/test_weapon_state.cpp
    tests/test_header_hygiene.cpp
    tests/test_numeric_facade.cpp
    # lane DRAW-1: model condition states and animation selection
    tests/test_modelstate.cpp
    tests/test_w3d_draw_data.cpp
    tests/W3DDrawRetail.cpp
    tests/test_w3d_draw_retail.cpp
    tests/test_w3d_draw_runtime.cpp
    tests/test_w3d_draw_retail_units.cpp
    # lane LOCAL-28 (W3DLightDraw as retail: object lights, both editions)
    tests/test_local_28.cpp
    # lane MAPOBJ-1
    tests/test_mapobj_draw_data.cpp
    tests/test_mapobj_creation.cpp
    tests/test_local_93.cpp
    tests/test_mapobj_shadergen.cpp
    tests/test_mapobj_retail.cpp
    # ---- LUA-1 (Lua scripting) ----
    tests/test_lua_runtime.cpp
    tests/test_lua_events.cpp
    tests/test_lua_engine.cpp
    tests/test_stunned_ai_update.cpp
    tests/test_lua_retail.cpp
    tests/test_lua_draw.cpp
    tests/test_lua_binary_facts.cpp
    tests/test_lua_stops.cpp
    # ---- PATH-1 (pathfinder, AI move path) ----
    tests/test_pathfind_cells.cpp
    tests/test_pathfind_grid.cpp
    tests/test_qpath1.cpp
    tests/test_pathfind_path.cpp
    tests/test_pathfind_retail.cpp
    tests/test_pathfind_retail_search.cpp
    tests/test_pathfind_move.cpp
    tests/test_pathfind_numerics.cpp
    tests/test_locodist1.cpp
    tests/test_sails1.cpp
    tests/test_airborne1.cpp # lane AIRBORNE-1
    # lane LOGIC-1
    tests/test_logic_scheduler.cpp
    tests/test_logic_objects.cpp
    tests/test_lifetime_xfer.cpp
    tests/test_logic_players.cpp
    tests/test_logic_modules.cpp
    tests/test_logic_hash.cpp
    tests/test_logic_settings.cpp
    tests/test_logic_retail.cpp
    # lane LOCAL-27 (the roads.ini Bridge block: field table RW 0xC19DC0, newBridge RW 0x6DC794)
    tests/test_local_27.cpp
    tests/test_local_120.cpp
    # lane LOCAL-8 (RespawnUpdate ButtonImage, AutoRespawnAtObjectFilter, DeathAnimationTime)
    tests/test_local_8.cpp
    # upgrade completion name in the interface and its feedback (RW 0x8A2080 .. 0x8A223B)
    tests/test_local_10.cpp
    # lane LOCAL-33 (castle gates and 'man the walls' as retail: GateProxyBehavior, ManTheWallsSpecialPower, issue #283)
    tests/test_local_33.cpp
    # lane LOCAL-62 (capturing a production building cancels and releases its queue, RW 0x69974D -> RW 0x8A1666)
    tests/test_local_62.cpp
    tests/test_local_91.cpp
    # lane LOCAL-17 (tree and shrub textures: W3DTreeDraw/TextureName)
    tests/test_local_17.cpp
    # lane LOCAL-25 (locomotor ground motion presentation: calcPitchRoll / calcPhysicsXform, RW 0x670570 / 0x67BDC0)
    tests/test_local_25.cpp
    # lane LOCAL-59 (WeaponFireSpecialAbilityUpdate makes and loads weapon in ctor, fork issue 418)
    tests/test_local_59.cpp
    # lane LOCAL-12 (command button border, ControlBarScheme)
    tests/test_local_12.cpp
    # lane LOCAL-63 (Isengard unpack buildings stay visible at 100% completion, issue #508 / P-129)
    tests/test_local_63.cpp
    # lane LOCAL-75 (issue #537, P-142 & P-145: Imladris library mages & Heldenkiller* ObjectFilter)
    tests/test_local_75.cpp
    # lane LOCAL-49 (tree and shrub foliage lighting: Vegetation.fx abs(N.L) two-sided diffuse, RW 0x4E6753)
    tests/test_local_49.cpp
    # shared numeric facade (WEAPON-1 e75dd8c, imported unchanged: wide PC24 results, SSE binary32 ops, retail integer conversions)
    tests/test_numeric_facade.cpp
    # lane ECON-1: the economy
    tests/test_econ_core.cpp
    tests/test_econ_resources.cpp
    tests/test_econ_hash.cpp
    tests/test_econ_retail.cpp
    tests/test_falsedef_retail.cpp
    tests/test_capcrash1.cpp
    # lane VISIONDEF-1: the vision height bonus's ground reference (Object + 0x1C4)
    tests/test_visiondef1_retail.cpp
    tests/test_local_81.cpp
    # lane PERF-4: the prewarm wave cap's environment contract
    tests/test_prewarm_policy.cpp)
target_sources(openbfme_tests PRIVATE
    tests/test_coverage_online_shell.cpp
    tests/test_coverage_simple_screens.cpp
    tests/test_coverage_skirmish.cpp
    tests/test_coverage_create_a_hero.cpp
    tests/test_coverage_vp6.cpp
    tests/test_coverage_in_game_hud.cpp
    tests/test_coverage_mp3.cpp
    tests/test_weapon_attribute_modifiers.cpp
    tests/test_local_87.cpp
    tests/test_coverage_online_hub.cpp)
target_link_libraries(openbfme_tests PRIVATE openbfme_core)
openbfme_online3_targets() # ONLINE-3: the rejoin, hold and pause tests
openbfme_mpdrop1_targets() # MP-DROP-1: the disconnect path's drop tests
# a separate process for the independent-process determinism test of lua_pushusertag userdata (tests/test_lua_runtime.cpp)
add_executable(openbfme_lua_probe tests/lua_userdata_probe.cpp)
target_link_libraries(openbfme_lua_probe PRIVATE openbfme_lua)
add_dependencies(openbfme_tests openbfme_lua_probe)
target_compile_definitions(openbfme_tests PRIVATE OPENBFME_LUA_PROBE_EXE="$<TARGET_FILE:openbfme_lua_probe>")
if(WIN32)
    # the real shlwapi path calls are the oracle for Win32Path (tests/test_win32path.cpp)
    target_link_libraries(openbfme_tests PRIVATE shlwapi)
endif()
if(MSVC)
    # Destructive crash cases are isolated from doctest in explicit subprocesses.
    add_executable(openbfme_crash_probe tests/windows_crash_probe.cpp)
    target_link_libraries(openbfme_crash_probe PRIVATE openbfme_core)
endif()
# golden tables written by tools/ini_macro_oracle.py (independent oracle for the INI macro tests)
target_compile_definitions(openbfme_tests PRIVATE OPENBFME_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
# 32-bit x87 hardware oracle (tools/x87_oracle/build.bat); the tests skip loudly when it is not built
get_filename_component(OPENBFME_X87_ORACLE_EXE "${CMAKE_CURRENT_SOURCE_DIR}/../tools/x87_oracle/build/x87_oracle.exe" ABSOLUTE)
target_compile_definitions(openbfme_tests PRIVATE OPENBFME_X87_ORACLE_DEFAULT="${OPENBFME_X87_ORACLE_EXE}")
# what the exe is built from ('|' separated): the tests fail with "stale helper: rebuild with ..." when it is older
get_filename_component(OPENBFME_X87_ORACLE_CPP "${CMAKE_CURRENT_SOURCE_DIR}/../tools/x87_oracle/x87_oracle.cpp" ABSOLUTE)
get_filename_component(OPENBFME_X87_ORACLE_BAT "${CMAKE_CURRENT_SOURCE_DIR}/../tools/x87_oracle/build.bat" ABSOLUTE)
target_compile_definitions(openbfme_tests PRIVATE OPENBFME_X87_ORACLE_SOURCES="${OPENBFME_X87_ORACLE_CPP}|${OPENBFME_X87_ORACLE_BAT}")
openbfme_apt_configure_tests(openbfme_tests)
target_include_directories(openbfme_tests PRIVATE thirdparty/doctest)
target_compile_definitions(openbfme_tests PRIVATE
    OPENBFME_LUA_PRISTINE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/lua-4.0.1"
    OPENBFME_LUA_PATCH_DIR="${CMAKE_CURRENT_SOURCE_DIR}/src/Libraries/Lua")
target_compile_definitions(openbfme_tests PRIVATE OPENBFME_AUDIO_FIXTURE_DIR="${OPENBFME_AUDIO_FIXTURE_DIR}")
target_compile_definitions(openbfme_tests PRIVATE OPENBFME_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data"
    OPENBFME_DOCS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../docs")
if(MSVC)
    target_compile_options(openbfme_tests PRIVATE /utf-8)
endif()
endif()

openbfme_net_targets() # MP-1: the network host sources, the headless peer
openbfme_online2_targets() # ONLINE-2: the relay sources and tests, the relay process (Linux)
openbfme_online4_targets() # ONLINE-4: the online screens, the lobby client and their tests
openbfme_onlinehub1_targets() # ONLINEHUB-1: the platform API's client, the game records, the pages and their tests

if(OPENBFME_FUZZ)
    include(cmake/Fuzz.cmake)
endif()

if(OPENBFME_BUILD_FUZZERS)
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        message(FATAL_ERROR "OPENBFME_BUILD_FUZZERS requires Clang's libFuzzer")
    endif()
    target_compile_options(openbfme_core PRIVATE -fsanitize=fuzzer-no-link,address,undefined -fno-omit-frame-pointer)
    target_link_options(openbfme_core INTERFACE -fsanitize=address,undefined)
    add_executable(openbfme_fuzz_save_replay tests/fuzz_save_replay.cpp)
    target_link_libraries(openbfme_fuzz_save_replay PRIVATE openbfme_core)
    target_compile_options(openbfme_fuzz_save_replay PRIVATE -fsanitize=fuzzer,address,undefined)
    target_link_options(openbfme_fuzz_save_replay PRIVATE -fsanitize=fuzzer,address,undefined)

    add_executable(openbfme_reader_corpus tests/fuzz_save_replay.cpp)
    target_compile_definitions(openbfme_reader_corpus PRIVATE OPENBFME_READER_CORPUS)
    target_link_libraries(openbfme_reader_corpus PRIVATE openbfme_core)
    target_compile_options(openbfme_reader_corpus PRIVATE -fsanitize=address,undefined)
endif()

# Instruction-level MD5 kernel bench. Header only: it does not link openbfme_core. Its timer is POSIX (clock_gettime), so not on Windows.
# Not in the default build (`cmake --build <dir> --target md5_kernel_bench`). It compiles Common/MD5Kernel.h, so it takes the simulation flags (sim_audit).
if(NOT WIN32)
    add_executable(md5_kernel_bench EXCLUDE_FROM_ALL tests/md5_kernel_bench.cpp)
    target_include_directories(md5_kernel_bench PRIVATE src)
    openbfme_sim_register_target(md5_kernel_bench)
endif()

# Shared simulation headers reach hundreds of test files. Save optimizer work
# on MSVC CI cache misses while keeping the engine and relay in Release mode.
if(MSVC AND TARGET openbfme_tests AND "$ENV{OPENBFME_FAST_MSVC_TESTS}" STREQUAL "ON")
    get_target_property(_test_sources openbfme_tests SOURCES)
    foreach(_source IN LISTS _test_sources)
        get_filename_component(_absolute "${_source}" ABSOLUTE)
        file(RELATIVE_PATH _relative "${CMAKE_CURRENT_SOURCE_DIR}" "${_absolute}")
        if(_relative MATCHES "^tests/test_.*[.]cpp$")
            set_property(SOURCE "${_source}" APPEND PROPERTY COMPILE_OPTIONS
                "$<$<CONFIG:Release>:/Od>" "$<$<CONFIG:Release>:/Ob0>")
        endif()
    endforeach()
endif()

# the contract holds for every target that carries simulation code or links it: nothing added to a target after its registration may override it
openbfme_sim_check_targets()