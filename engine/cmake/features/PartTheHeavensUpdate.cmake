list(APPEND OPENBFME_SIM_SOURCES
  src/Common/FunctionCurve.cpp
  src/GameClient/ProjectedShadowManager.cpp
  src/GameLogic/Module/PartTheHeavensUpdate.cpp
)
openbfme_logic_module(PartTheHeavensUpdate GameLogic/Module/PartTheHeavensUpdate.h)
