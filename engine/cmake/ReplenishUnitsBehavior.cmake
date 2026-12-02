# ReplenishUnitsBehavior (RW 0x887616): sources and tests of the openbfme_core library and the test executable. Included from engine/CMakeLists.txt.

# simulation sources (sim audit manifest): the module scans the partition and restores riders
list(APPEND OPENBFME_SIM_SOURCES
    src/GameLogic/Module/ReplenishUnitsBehavior.cpp
)
set(OPENBFME_REPLENISHUNITS_TESTS
    tests/test_replenish_units_behavior.cpp
)
