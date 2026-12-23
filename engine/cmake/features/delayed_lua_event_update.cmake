list(APPEND OPENBFME_SIM_SOURCES
    src/GameLogic/Module/DelayedLuaEventUpdate.cpp
)

openbfme_logic_module(DelayedLuaEventUpdate GameLogic/Module/DelayedLuaEventUpdate.h)
