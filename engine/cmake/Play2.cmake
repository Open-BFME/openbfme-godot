# PLAY-2 (the force-attack commands, the Options Advanced page): tests for the openbfme_tests executable. The lane's engine changes are in files other
# lists already carry (AICommands, AIGroup, AIUpdateCombat, AIAttack).

# client only (the Options screen's advanced page): listed in tools/sim/sim_policy.json's exclusions
set(OPENBFME_PLAY2_SOURCES
    src/GameClient/GameLODManager.cpp)
