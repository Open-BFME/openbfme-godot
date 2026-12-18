# Lane PHYS-1 (solid collision between units and structures, PhysicsBehavior): sources and tests. Included from engine/CMakeLists.txt so the lane's file lists
# stay out of the shared list.

# simulation sources (sim audit manifest): RotWK's PhysicsBehavior (the fling flight)
list(APPEND OPENBFME_SIM_SOURCES
    src/GameLogic/Module/PhysicsBehavior.cpp
    src/GameLogic/AI/AIPathfindCrowd.cpp
    src/GameLogic/AI/AIPathfindAttack.cpp
    src/GameLogic/AI/AIPathfindAttackView.cpp
    src/GameLogic/AI/AIPathfindHordeMelee.cpp
    src/GameLogic/AI/AIPathfindMoveAway.cpp
    src/GameLogic/AI/AIPathfindMelee.cpp
    src/GameLogic/AI/AIAttackMelee.cpp
    src/GameLogic/Module/AIUpdateAllies.cpp
)
