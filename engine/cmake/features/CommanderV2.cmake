# Commander v2: what a button allows (CommandAvailability, shared with the control bar), what the AI may know (AIFair) and has seen (AIKnowledge), what it can order
# (AIActuator), the players it plays (AICommanders), what things are worth (ArmyValue) and what counters what (AICompetence). Nothing in the retail AI calls them.
list(APPEND OPENBFME_SIM_SOURCES
  src/GameLogic/CommandAvailability.cpp
  src/GameLogic/SkirmishAI/AIActuator.cpp
  src/GameLogic/SkirmishAI/AICommander.cpp
  src/GameLogic/SkirmishAI/AICompetence.cpp
  src/GameLogic/SkirmishAI/AIFair.cpp
  src/GameLogic/SkirmishAI/AIKnowledge.cpp
  src/GameLogic/SkirmishAI/ArmyValue.cpp
)
