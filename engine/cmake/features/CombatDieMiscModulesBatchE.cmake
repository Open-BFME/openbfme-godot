list(APPEND OPENBFME_SIM_SOURCES
    src/GameLogic/CrateSystem.cpp
    src/GameLogic/Module/AssistedTargetingUpdate.cpp
    src/GameLogic/Module/AutoFindHealingUpdate.cpp
    src/GameLogic/Module/BoneFXDamage.cpp
    src/GameLogic/Module/BoneFXUpdate.cpp
    src/GameLogic/Module/CallHelpOnDamage.cpp
    src/GameLogic/Module/CreateCrateDie.cpp
    src/GameLogic/Module/FloatUpdate.cpp
    src/GameLogic/Module/HeightDieUpdate.cpp
    src/GameLogic/Module/PreorderCreate.cpp
    src/GameLogic/Module/RadiusDecalUpdate.cpp
    src/GameLogic/Module/SpecialPowerCompletionDie.cpp
)

openbfme_logic_module(AssistedTargetingUpdate GameLogic/Module/AssistedTargetingUpdate.h)
openbfme_logic_module(AutoFindHealingUpdate GameLogic/Module/AutoFindHealingUpdate.h)
openbfme_logic_module(BoneFXDamage GameLogic/Module/BoneFXDamage.h)
openbfme_logic_module(BoneFXUpdate GameLogic/Module/BoneFXUpdate.h)
openbfme_logic_module(CallHelpOnDamage GameLogic/Module/CallHelpOnDamage.h)
openbfme_logic_module(CreateCrateDie GameLogic/Module/CreateCrateDie.h)
openbfme_logic_module(FloatUpdate GameLogic/Module/FloatUpdate.h)
openbfme_logic_module(HeightDieUpdate GameLogic/Module/HeightDieUpdate.h)
openbfme_logic_module(PreorderCreate GameLogic/Module/PreorderCreate.h)
openbfme_logic_module(RadiusDecalUpdate GameLogic/Module/RadiusDecalUpdate.h)
openbfme_logic_module(SpecialPowerCompletionDie GameLogic/Module/SpecialPowerCompletionDie.h)
