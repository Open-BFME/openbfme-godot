# COMBAT-1 (units fight: weapon sets on objects, damage and death, the attack AI, horde combat): sources and tests for the openbfme_core library.
# Included from engine/CMakeLists.txt so the lane's file lists stay out of the shared list. Every source here is simulation code (the audit manifest).

set(OPENBFME_COMBAT_SOURCES
    src/GameLogic/Combat/CombatNames.cpp
    src/GameLogic/Combat/CombatQueries.cpp
    src/GameLogic/Combat/CombatLineOfSight.cpp
    src/GameLogic/Combat/CombatState.cpp
    src/GameLogic/Combat/TargetFinder.cpp
    src/GameLogic/AI/AIClosestEnemy.cpp
    src/GameLogic/ScriptEngine/AttackPriority.cpp
    src/GameLogic/Combat/ObjectWeapons.cpp
    src/GameLogic/Combat/WeaponDelivery.cpp
    src/GameLogic/AI/AIAttack.cpp
    src/GameLogic/Module/AIUpdateCombat.cpp
    src/GameLogic/Module/HordeAIUpdateCombat.cpp
    src/GameLogic/Module/CombatModules.cpp
    src/GameLogic/Combat/BezierSegment.cpp
    src/GameLogic/Combat/ProjectileLauncher.cpp
    src/GameLogic/Module/ProjectileModules.cpp)
