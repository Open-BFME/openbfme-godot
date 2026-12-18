# PLAY-4 (the Discord tester's gameplay report: production under construction, structure model states, the heroes' attacks, the stances): tests for the
# openbfme_tests executable. The lane's engine changes are in files other lists already carry.

# simulation sources (sim audit manifest): RotWK's AI guard machine (the stances' guard, RW 0x662A21 / 0x949A10)
list(APPEND OPENBFME_SIM_SOURCES
    src/GameLogic/AI/AIGuard.cpp
)
