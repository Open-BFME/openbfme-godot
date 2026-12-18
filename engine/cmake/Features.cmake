# One file per feature: every cmake/features/*.cmake is included, in name order, before the simulation manifest is registered. Two changes that add a
# feature each add their own file, so they never edit the same list. A feature file may use:
#
#   list(APPEND OPENBFME_SIM_SOURCES src/...)      simulation code (audited by tools/sim/sim_audit.py)
#   list(APPEND OPENBFME_CLIENT_SOURCES src/...)   code that is not simulation; it needs a reviewed exclusion in tools/sim/sim_policy.d/
#   openbfme_logic_module(Class Header)            a logic module class: Class::registerClass(ModuleFactory &), declared in Header (relative to src/)
#
# Tests need no entry: every tests/test_*.cpp is built. The modules are registered after the ones of LogicModules.cpp, in name order; a class whose
# registration must replace another one's (an AI class of its own) stays in LogicModules.cpp, where the order is written down.

set(OPENBFME_CLIENT_SOURCES)
set(_openbfme_modules)
set(_openbfme_module_includes)
set(_openbfme_module_calls)

macro(openbfme_logic_module class header)
    if("${class}" IN_LIST _openbfme_modules)
        message(FATAL_ERROR "${CMAKE_CURRENT_LIST_FILE}: the module ${class} is registered by another feature already")
    endif()
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/${header}")
        message(FATAL_ERROR "${CMAKE_CURRENT_LIST_FILE}: openbfme_logic_module(${class}): there is no src/${header}")
    endif()
    list(APPEND _openbfme_modules "${class}")
    string(APPEND _openbfme_module_includes "#include \"${header}\"\n")
    string(APPEND _openbfme_module_calls "\t${class}::registerClass(modules);\n")
endmacro()

file(GLOB _openbfme_features CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/cmake/features/*.cmake")
list(SORT _openbfme_features)
foreach(_openbfme_feature IN LISTS _openbfme_features)
    include("${_openbfme_feature}")
endforeach()

set(OPENBFME_FEATURE_MODULES_CPP ${CMAKE_CURRENT_BINARY_DIR}/generated/FeatureModules.gen.cpp)
configure_file(cmake/FeatureModules.cpp.in ${OPENBFME_FEATURE_MODULES_CPP} @ONLY NEWLINE_STYLE LF)
target_sources(openbfme_core PRIVATE ${OPENBFME_FEATURE_MODULES_CPP})
