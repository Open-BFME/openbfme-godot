# Lane SMOOTH-1 (smooth motion: render interpolation, animation timing, frame pacing): sources and tests of the openbfme_core library and the test executable.
# Included from engine/CMakeLists.txt so the lane's file lists stay out of the shared list.

# client-only sources (excluded from the simulation audit in tools/sim/sim_policy.json): the render pose between two logic frames
set(OPENBFME_SMOOTH_SOURCES
    src/GameClient/RenderInterpolation.cpp
    src/GameClient/ClientEvents.cpp
    src/GameClient/ObserverMetrics.cpp
    src/GameClient/LogicSnapshot.cpp
    src/GameClient/LiveGameRunner.cpp
)

# lane SMOOTH-2 (hordes and cavalry move smoothly)

# lane SMOOTH-3 (the battalions' motion, second round)

# lane MOVE-2 (FEEDBACK-1 F3 / F4: jitter, members that wander, get lost or jerk): the slot-distance report
