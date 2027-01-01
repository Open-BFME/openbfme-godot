list(APPEND OPENBFME_SIM_SOURCES
  src/GameLogic/Module/BattlePlanUpdate.cpp
  src/GameLogic/Module/OpenContainBehaviorModule.cpp
  src/GameLogic/Module/DemoTrapUpdate.cpp
  src/GameLogic/Module/HijackerUpdate.cpp
  src/GameLogic/Module/MonsterDockUpdate.cpp
  src/GameLogic/Module/MissileUpdate.cpp
  src/GameLogic/Module/PropagandaTowerBehavior.cpp
  src/GameLogic/Module/RadarUpdate.cpp
  src/GameLogic/Module/RepairDockUpdate.cpp
)
openbfme_logic_module(BattlePlanUpdate GameLogic/Module/BattlePlanUpdate.h)
openbfme_logic_module(OpenContain GameLogic/Module/OpenContainBehaviorModule.h)
openbfme_logic_module(DemoTrapUpdate GameLogic/Module/DemoTrapUpdate.h)
openbfme_logic_module(HijackerUpdate GameLogic/Module/HijackerUpdate.h)
openbfme_logic_module(MonsterDockUpdate GameLogic/Module/MonsterDockUpdate.h)
openbfme_logic_module(MissileUpdate GameLogic/Module/MissileUpdate.h)
openbfme_logic_module(PropagandaTowerBehavior GameLogic/Module/PropagandaTowerBehavior.h)
openbfme_logic_module(RadarUpdate GameLogic/Module/RadarUpdate.h)
openbfme_logic_module(RepairDockUpdate GameLogic/Module/RepairDockUpdate.h)
