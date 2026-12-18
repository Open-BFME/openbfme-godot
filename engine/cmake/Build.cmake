# Lane BUILD-1 (construction, the starting fortress, build plots, dozers, the castle base layouts of Bases.big): sources and tests of the openbfme_core library and the
# test executable. Included from engine/CMakeLists.txt so the lane's file lists stay out of the shared list.

# simulation sources (sim audit manifest): placement legality, the construction flow, the command handlers and the construction / castle / dozer modules
list(APPEND OPENBFME_SIM_SOURCES
    src/GameLogic/BuildPlacement.cpp
    src/GameLogic/Construction.cpp
    src/GameLogic/BuildCommands.cpp
    src/GameLogic/BuildStops.cpp
    src/GameLogic/Map/CastleTemplates.cpp
    src/GameLogic/Module/ConstructionModules.cpp
    src/GameLogic/Module/CastleModules.cpp
    src/GameLogic/Module/DozerAIUpdate.cpp
    src/GameLogic/WallSpan.cpp # lane BUILD-2
    src/GameLogic/FindPositionAround.cpp # lane BUILD-3
)
