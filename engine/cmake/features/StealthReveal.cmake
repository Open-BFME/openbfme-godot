# S-2452: the notification of a revealed hidden object (the simulation records it; the client's radar shows and says it)
list(APPEND OPENBFME_SIM_SOURCES
  src/GameLogic/System/StealthRevealNotice.cpp
)
list(APPEND OPENBFME_CLIENT_SOURCES
  src/GameClient/RadarStealthReveals.cpp
)
