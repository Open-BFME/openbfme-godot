# How openbfme_tests is put together for CI: two runners can each build half of it, and the programs it starts are built beside it.

# OPENBFME_TEST_HALF=0 or 1 (the CI jobs `linux`, `windows` and `msvc` set it in the environment) builds the test program with half of the test
# files; empty, the default, builds all of them. The two halves together are the whole suite: a file's half is the parity of its name's MD5, so
# every tests/test_*.cpp is in exactly one of them, and adding a test moves no other file (each half has its own compiler cache). The files every
# test may need (the doctest main, the helpers not named test_*) are in both: a function or table that two test files share belongs in such a
# helper file (or a header), else the half without its test file does not link.
set(OPENBFME_TEST_HALF "$ENV{OPENBFME_TEST_HALF}" CACHE STRING "Build one half of the unit tests: 0 or 1 (empty = all of them)")

function(openbfme_select_test_half list_name)
    if("${OPENBFME_TEST_HALF}" STREQUAL "")
        return()
    endif()
    if(NOT "${OPENBFME_TEST_HALF}" MATCHES "^[01]$")
        message(FATAL_ERROR "OPENBFME_TEST_HALF must be 0, 1 or empty, got '${OPENBFME_TEST_HALF}'")
    endif()
    set(_selected)
    foreach(_source IN LISTS ${list_name})
        get_filename_component(_name "${_source}" NAME)
        set(_half "${OPENBFME_TEST_HALF}")
        if(_name MATCHES "^test_.*[.]cpp$" AND NOT _name STREQUAL "test_main.cpp")
            string(MD5 _hash "${_name}")
            if(_hash MATCHES "[02468ace]$")
                set(_half 0)
            else()
                set(_half 1)
            endif()
        endif()
        if(_half STREQUAL "${OPENBFME_TEST_HALF}")
            list(APPEND _selected "${_source}")
        endif()
    endforeach()
    set(${list_name} "${_selected}" PARENT_SCOPE)
endfunction()

# openbfme_tests_run(<target>...): programs the tests start. They must be up to date when the tests run, not when they compile:
# add_dependencies() alone would hold back every test file until the engine library and these programs are linked. Ninja takes them as inputs
# of the test program's link instead; the other generators do not build a target for a link input, so they keep the plain dependency.
function(openbfme_tests_run)
    foreach(_program IN LISTS ARGN)
        if(CMAKE_GENERATOR MATCHES "Ninja")
            set_property(TARGET openbfme_tests APPEND PROPERTY LINK_DEPENDS "$<TARGET_FILE:${_program}>")
        else()
            add_dependencies(openbfme_tests ${_program})
        endif()
    endforeach()
endfunction()
