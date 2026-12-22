# Commander v2: what the AI may know (AIFair), what things are worth (ArmyValue) and what counters what (AICompetence). Nothing in the retail AI calls them.
list(APPEND OPENBFME_SIM_SOURCES
  src/GameLogic/SkirmishAI/AICompetence.cpp
  src/GameLogic/SkirmishAI/AIFair.cpp
  src/GameLogic/SkirmishAI/ArmyValue.cpp
)
