# ReplenishUnitsBehavior (RW 0x887616): the closest own object with the statii gets its FX and its rider back
list(APPEND OPENBFME_SIM_SOURCES
  src/GameLogic/Module/ReplenishUnitsBehavior.cpp
)
openbfme_logic_module(ReplenishUnitsBehavior GameLogic/Module/ReplenishUnitsBehavior.h)
