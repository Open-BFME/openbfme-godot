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
# On MSVC CI (OPENBFME_FAST_MSVC_TESTS=ON), keep full /Z7 + /DEBUG:FULL on the
# engine and GDExtension, but omit debug info on openbfme_tests to prevent
# multi-GiB ccache bloat and multi-minute test-runner PDB links.
if(MSVC)
    if("$ENV{OPENBFME_FAST_MSVC_TESTS}" STREQUAL "ON")
        add_compile_options("$<$<NOT:$<STREQUAL:$<TARGET_PROPERTY:NAME>,openbfme_tests>>:/Z7>")
        add_link_options("$<$<NOT:$<STREQUAL:$<TARGET_PROPERTY:NAME>,openbfme_tests>>:/DEBUG:FULL>"
            "$<$<NOT:$<STREQUAL:$<TARGET_PROPERTY:NAME>,openbfme_tests>>:/PDBALTPATH:%_PDB%>"
            "$<$<STREQUAL:$<TARGET_PROPERTY:NAME>,openbfme_tests>:/DEBUG:NONE>"
            /INCREMENTAL:NO
            "$<$<AND:$<NOT:$<CONFIG:Debug>>,$<NOT:$<STREQUAL:$<TARGET_PROPERTY:NAME>,openbfme_tests>>>:/OPT:REF>"
            "$<$<AND:$<NOT:$<CONFIG:Debug>>,$<NOT:$<STREQUAL:$<TARGET_PROPERTY:NAME>,openbfme_tests>>>:/OPT:ICF>"
            "$<$<STREQUAL:$<TARGET_PROPERTY:NAME>,openbfme_tests>:/OPT:NOREF>"
            "$<$<STREQUAL:$<TARGET_PROPERTY:NAME>,openbfme_tests>:/OPT:NOICF>")
    else()
        add_compile_options(/Z7)
        add_link_options(/DEBUG:FULL /INCREMENTAL:NO "/PDBALTPATH:%_PDB%"
            "$<$<NOT:$<CONFIG:Debug>>:/OPT:REF>" "$<$<NOT:$<CONFIG:Debug>>:/OPT:ICF>")
    endif()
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
    if("$ENV{OPENBFME_FAST_CI_TESTS}" STREQUAL "ON")
        # CI cross-build: keep full CodeView line tables and PDB on the shipped GDExtension DLL
        # (WINCRASH-1), but skip debug info on openbfme_tests to keep ccache well under GitHub's 10 GiB cap.
        add_compile_options("$<$<NOT:$<STREQUAL:$<TARGET_PROPERTY:NAME>,openbfme_tests>>:-gcodeview>"
                            "$<$<NOT:$<STREQUAL:$<TARGET_PROPERTY:NAME>,openbfme_tests>>:-gline-tables-only>"
                            -gno-codeview-command-line -fdebug-compilation-dir=. -fcoverage-compilation-dir=.
                            ${OPENBFME_PREFIX_MAPS})
        add_link_options("$<$<NOT:$<STREQUAL:$<TARGET_PROPERTY:NAME>,openbfme_tests>>:-Wl,--pdb=>"
                         "$<$<NOT:$<STREQUAL:$<TARGET_PROPERTY:NAME>,openbfme_tests>>:-Wl,-Xlink=-pdbaltpath:%_PDB%>"
                         "$<$<NOT:$<STREQUAL:$<TARGET_PROPERTY:NAME>,openbfme_tests>>:-Wl,-Xlink=-pdbsourcepath:C:/openbfme>")
    else()
        add_compile_options(-gcodeview -gline-tables-only -gno-codeview-command-line -fdebug-compilation-dir=. -fcoverage-compilation-dir=.
                            ${OPENBFME_PREFIX_MAPS})
        add_link_options("-Wl,--pdb=" "-Wl,-Xlink=-pdbaltpath:%_PDB%" "-Wl,-Xlink=-pdbsourcepath:C:/openbfme")
    endif()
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
include(cmake/Apt.cmake)
include(cmake/Dep2.cmake) # openbfme_detlibm: the deterministic libm of the simulation (lane DEP-2; the Lua math library uses it)
include(cmake/Lua.cmake) # openbfme_lua: Lua 4.0.1 + EA's fork (lane LUA-1)
include(cmake/Fx.cmake)
include(cmake/Production.cmake)
include(cmake/Audio.cmake)
include(cmake/Move.cmake)
include(cmake/Hud.cmake)
include(cmake/Start.cmake)
include(cmake/Build.cmake)      # BUILD-1: construction, castles, dozers (appends to OPENBFME_SIM_SOURCES; OPENBFME_BUILD_TEST_SOURCES)
include(cmake/Combat.cmake)
include(cmake/W3DTaintMask.cmake)
include(cmake/AIAttackCharge.cmake)
include(cmake/DetachableRiderUpdate.cmake)
include(cmake/CivilianSpawn.cmake)
include(cmake/ClearanceTestingSlowDeathGeometry.cmake)
include(cmake/Structure.cmake)
include(cmake/Spell.cmake)
include(cmake/Render.cmake)
include(cmake/SkirmishAI.cmake)
include(cmake/Vis.cmake)
include(cmake/Upgrade.cmake)
include(cmake/Render2.cmake)
include(cmake/Render3.cmake)
include(cmake/Render4.cmake)
include(cmake/EnhancedGraphics.cmake)
include(cmake/Glow1.cmake)
include(cmake/Path2.cmake)
include(cmake/Net.cmake)
include(cmake/Experience.cmake)
include(cmake/FactB.cmake)
include(cmake/Play2.cmake)
include(cmake/AimWeapon.cmake)
include(cmake/Port17.cmake)
include(cmake/Horde2.cmake)
include(cmake/Integ1.cmake)
include(cmake/Fx2.cmake)
include(cmake/Fx3.cmake)
include(cmake/Fogfx1.cmake)
include(cmake/Fx4.cmake)
include(cmake/Hero.cmake)
include(cmake/Proj2.cmake)
include(cmake/Mod1.cmake)
include(cmake/Mod2.cmake)
include(cmake/Mod3.cmake)
include(cmake/Stealth.cmake)
include(cmake/Garrison.cmake)
include(cmake/EvacuateDamage.cmake)
include(cmake/SpecialEnemySense.cmake)
include(cmake/GiantBirdSlowDeath.cmake)
include(cmake/Transport.cmake)
include(cmake/Hud2.cmake)
include(cmake/Smooth.cmake)
include(cmake/Occlude1.cmake)
include(cmake/Phys1.cmake)
include(cmake/PathPerf1.cmake)
include(cmake/Perf2.cmake)
include(cmake/Audio3.cmake)
include(cmake/Audio4.cmake)
include(cmake/EvaDamage1.cmake)
include(cmake/End1.cmake)
include(cmake/Qa1.cmake)
include(cmake/Mp2.cmake)
include(cmake/Mp3.cmake)
include(cmake/Online2.cmake)    # ONLINE-2: the online relay, the START from the lobby service, the relay log -> replay (client only; openbfme_online2_targets)
include(cmake/Online4.cmake)    # ONLINE-4: the online screens on the lobby service (client only; openbfme_online4_targets)
include(cmake/OnlineHub1.cmake) # ONLINEHUB-1: Quick Match, tournaments, statistics (client only; openbfme_onlinehub1_targets)
include(cmake/Online3.cmake)    # ONLINE-3: hold, rejoin, the multiplayer pause (appends to OPENBFME_SIM_SOURCES; openbfme_online3_targets)
include(cmake/Script1.cmake)
include(cmake/Camp1.cmake)
include(cmake/Camp2.cmake)
include(cmake/CampSave1.cmake)
include(cmake/Bfme2Camp1.cmake)
include(cmake/Ui1.cmake)
include(cmake/Release1.cmake)
include(cmake/Mod4.cmake)
include(cmake/Aipow1.cmake)
include(cmake/Ui2.cmake)
include(cmake/Ui4.cmake)        # UI-4: owner menu / HUD findings on v0.3.0-preview.1 (client only)
include(cmake/Ui6.cmake)        # UI-6: a tester's menu findings on v0.3.0-preview.6, widescreen view (client only)
include(cmake/Ownerfix3.cmake)
include(cmake/Anticheat.cmake)
include(cmake/Win1.cmake)
include(cmake/Hud4.cmake)
include(cmake/Hud5.cmake)
include(cmake/CampUi1Stance.cmake)
include(cmake/Hud6.cmake)
include(cmake/Hover1.cmake)
include(cmake/Blobshadow1.cmake) # BLOBSHADOW-1: the SHADOW_DECAL blob shadows (client only; OPENBFME_BLOBSHADOW1_*)
include(cmake/Exit1.cmake)
include(cmake/Decomp2.cmake)
include(cmake/Decomp1.cmake)
include(cmake/Play1.cmake)
include(cmake/Sdk0.cmake)
include(cmake/Cah1.cmake)
include(cmake/Menuwork1.cmake)
include(cmake/Rules1.cmake)
include(cmake/Cheat1.cmake)
include(cmake/Move3.cmake)
include(cmake/PathRebuild.cmake) # PATH-REBUILD: the finish of a found path, RW 0x767B0E (appends to OPENBFME_SIM_SOURCES)
include(cmake/Input1.cmake)
include(cmake/Opts3.cmake)      # OPTS-3: the OpenBFME page of the Options screen (appends to OPENBFME_APT_SOURCES)
include(cmake/Opts6.cmake)      # OPTS-6: menu keyboard / controller navigation, the modal in-game menu (appends to OPENBFME_APT_SOURCES)
include(cmake/Play1.cmake)
include(cmake/Play4.cmake)
include(cmake/FactA.cmake)
include(cmake/FactC.cmake)
include(cmake/Save2.cmake)
include(cmake/Save4a.cmake)
include(cmake/Save4c.cmake)
include(cmake/Fly1.cmake)
include(cmake/Ship1.cmake)
include(cmake/Backlog2.cmake)
include(cmake/Save4b.cmake)
include(cmake/Save4d.cmake)
include(cmake/Save4e.cmake)
include(cmake/Visual2.cmake)
include(cmake/Ownerfix2.cmake)
include(cmake/Lumber1.cmake)
include(cmake/Backlog8.cmake)   # BACKLOG-8: formations, horde wall scaling, auto ability melee position (appends to OPENBFME_SIM_SOURCES)
include(cmake/Wotr1.cmake)
include(cmake/Chat1.cmake)
include(cmake/Campui1.cmake)
include(cmake/Camanim1.cmake)
include(cmake/Wall1.cmake)
include(cmake/Wall2.cmake)
include(cmake/Siege1.cmake)
include(cmake/Weather1.cmake)
include(cmake/Bldfx1.cmake)
include(cmake/Taintarea1.cmake)
include(cmake/Threatlevel1.cmake)
include(cmake/PoisonedBehavior.cmake)
include(cmake/StoreTeleportPowers.cmake)
include(cmake/WallUpgradeUpdate.cmake)
include(cmake/Port206.cmake)
include(cmake/ReflectDamage.cmake)
include(cmake/Port113.cmake)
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
    src/GameLogic/Object/DrawableParts.cpp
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
# ---- features: one file per feature in cmake/features/, included by name (cmake/Features.cmake). New code goes there, not into the lists above ----
include(cmake/Features.cmake)
# ---- register the manifest once (after every lane's block above) and write it for the audit ----
list(REMOVE_DUPLICATES OPENBFME_SIM_SOURCES)
target_sources(openbfme_core PRIVATE ${OPENBFME_SIM_SOURCES})
target_sources(openbfme_core PRIVATE ${OPENBFME_CLIENT_SOURCES}) # the features' sources that are not simulation (each needs its reviewed exclusion, tools/sim/sim_policy.d/)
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
    src/GodotDevice/GodotRenderThread.cpp
    src/GodotDevice/GodotShaderWarmup.cpp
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
    src/GodotDevice/GodotParticleObjects.cpp # its DRAWABLE particles' models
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
    ${OPENBFME_WEATHER1_GODOT_SOURCES}
    ${OPENBFME_ENHANCED_GFX_GODOT_SOURCES})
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
include(cmake/TestProgram.cmake) # OPENBFME_TEST_HALF, openbfme_tests_run()
# Every .cpp of tests/ is built into the test program, so a new test file needs no entry here (the glob is checked again at every build). The ones named
# below are programs of their own.
file(GLOB OPENBFME_TEST_SOURCES CONFIGURE_DEPENDS RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} tests/*.cpp)
list(REMOVE_ITEM OPENBFME_TEST_SOURCES tests/audio_decode_cli.cpp tests/fuzz_network.cpp tests/fuzz_save_replay.cpp tests/lua_userdata_probe.cpp tests/md5_kernel_bench.cpp tests/process_probe.cpp tests/windows_crash_probe.cpp)
if(UNIX AND NOT APPLE)
    # the GDExtension's own powf / getentropy (linked into the extension with --wrap; the tests call the __wrap_ functions directly)
    list(APPEND OPENBFME_TEST_SOURCES src/GodotDevice/LinuxRuntimeShims.cpp)
else()
    list(REMOVE_ITEM OPENBFME_TEST_SOURCES tests/test_linux_runtime_shims.cpp)
endif()
openbfme_select_test_half(OPENBFME_TEST_SOURCES)
add_executable(openbfme_tests ${OPENBFME_TEST_SOURCES})
target_link_libraries(openbfme_tests PRIVATE openbfme_core)
# a separate process for the independent-process determinism test of lua_pushusertag userdata (tests/test_lua_runtime.cpp)
add_executable(openbfme_lua_probe tests/lua_userdata_probe.cpp)
target_link_libraries(openbfme_lua_probe PRIVATE openbfme_lua)
openbfme_tests_run(openbfme_lua_probe)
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
# on CI cache misses while keeping the engine, GDExtension, and relay in Release mode.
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
if((UNIX OR MINGW) AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT OPENBFME_COVERAGE
   AND TARGET openbfme_tests AND "$ENV{OPENBFME_FAST_CI_TESTS}" STREQUAL "ON")
    get_target_property(_test_sources openbfme_tests SOURCES)
    foreach(_source IN LISTS _test_sources)
        get_filename_component(_absolute "${_source}" ABSOLUTE)
        file(RELATIVE_PATH _relative "${CMAKE_CURRENT_SOURCE_DIR}" "${_absolute}")
        if(_relative MATCHES "^tests/test_.*[.]cpp$")
            set_property(SOURCE "${_source}" APPEND PROPERTY COMPILE_OPTIONS
                "$<$<CONFIG:Release>:-O1>")
        endif()
    endforeach()
endif()

# Commander v2: the match harness (docs/COMMANDER-V2-SPEC.md), built by name only and part of no shipped build
add_executable(openbfme_eval_harness EXCLUDE_FROM_ALL ../tools/ai_v2/eval_harness.cpp tests/RetailTestMount.cpp tests/StartTestUtil.cpp)
target_link_libraries(openbfme_eval_harness PRIVATE openbfme_core)
target_include_directories(openbfme_eval_harness PRIVATE src tests)
target_compile_definitions(openbfme_eval_harness PRIVATE OPENBFME_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
openbfme_sim_register_target(openbfme_eval_harness)
# the fights AIArsenal is fitted to, also by name only
add_executable(openbfme_ai_duel EXCLUDE_FROM_ALL ../tools/ai_v2/duel.cpp tests/RetailTestMount.cpp tests/StartTestUtil.cpp)
target_link_libraries(openbfme_ai_duel PRIVATE openbfme_core)
target_include_directories(openbfme_ai_duel PRIVATE src tests)
target_compile_definitions(openbfme_ai_duel PRIVATE OPENBFME_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
openbfme_sim_register_target(openbfme_ai_duel)
# phase 3 combat estimator + portfolio search arena (calls the same AITactician code as CommanderBrain)
add_executable(openbfme_combat_arena EXCLUDE_FROM_ALL ../tools/ai_v2/combat_arena.cpp tests/RetailTestMount.cpp tests/StartTestUtil.cpp)
target_link_libraries(openbfme_combat_arena PRIVATE openbfme_core)
target_include_directories(openbfme_combat_arena PRIVATE src tests)
target_compile_definitions(openbfme_combat_arena PRIVATE OPENBFME_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
openbfme_sim_register_target(openbfme_combat_arena)

# the contract holds for every target that carries simulation code or links it: nothing added to a target after its registration may override it
openbfme_sim_check_targets()