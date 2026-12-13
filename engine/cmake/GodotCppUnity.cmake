# The MSVC CI job opts in through build.bat's environment. Only the generated
# class wrappers share translation units. Keep the hand-written library,
# variant implementations, extension, engine and tests compiled separately.
option(OPENBFME_GODOTCPP_UNITY "Batch generated godot-cpp class bindings" "$ENV{OPENBFME_GODOTCPP_UNITY}")
if(OPENBFME_GODOTCPP_UNITY)
    if(CMAKE_VERSION VERSION_LESS 3.18)
        message(FATAL_ERROR "OPENBFME_GODOTCPP_UNITY needs CMake 3.18 or newer for TARGET_DIRECTORY")
    endif()
    get_target_property(_godotcpp_separate godot-cpp SOURCES)
    list(FILTER _godotcpp_separate EXCLUDE REGEX "/gen/src/classes/[^/]+[.]cpp$")
    set_source_files_properties(${_godotcpp_separate} TARGET_DIRECTORY godot-cpp PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
    set_target_properties(godot-cpp PROPERTIES UNITY_BUILD ON UNITY_BUILD_BATCH_SIZE 12)
endif()
