# The bridge, cave, mineshaft and special container modules, with the shared systems they need
list(APPEND OPENBFME_SIM_SOURCES
  src/GameLogic/Map/LogicBridge.cpp
  src/GameLogic/Map/PointInTriangle2D.cpp
  src/GameLogic/Module/BridgeBehavior.cpp
  src/GameLogic/Module/BridgeScaffoldBehavior.cpp
  src/GameLogic/Module/BridgeTowerBehavior.cpp
  src/GameLogic/Module/MineshaftPortalBehaviour.cpp
  src/GameLogic/Module/MineshaftPortalNetworkManager.cpp
  src/GameLogic/Object/Contain/CaveContain.cpp
  src/GameLogic/Object/Contain/HealContain.cpp
  src/GameLogic/Object/Contain/RiderChangeContain.cpp
  src/GameLogic/ScriptEngine/ScriptActionsCave.cpp
  src/GameLogic/System/CaveSystem.cpp
)
openbfme_logic_module(BridgeBehavior GameLogic/Module/BridgeBehavior.h)
openbfme_logic_module(BridgeScaffoldBehavior GameLogic/Module/BridgeScaffoldBehavior.h)
openbfme_logic_module(BridgeTowerBehavior GameLogic/Module/BridgeTowerBehavior.h)
openbfme_logic_module(CaveContain GameLogic/Object/Contain/CaveContain.h)
openbfme_logic_module(HealContain GameLogic/Object/Contain/HealContain.h)
openbfme_logic_module(MineshaftPortalBehaviour GameLogic/Module/MineshaftPortalBehaviour.h)
openbfme_logic_module(RiderChangeContain GameLogic/Object/Contain/RiderChangeContain.h)
