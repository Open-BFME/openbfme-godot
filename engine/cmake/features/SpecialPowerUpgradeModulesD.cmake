list(APPEND OPENBFME_SIM_SOURCES
  src/GameLogic/Module/WeaponSetSpecialAbilityUpdate.cpp
  src/GameLogic/Module/ScaleWallSpecialAbilityUpdate.cpp
  src/GameLogic/Module/GiveOrRestoreUpgradeSpecialPower.cpp
  src/GameLogic/Module/EvacuateGarrisonSpecialPower.cpp
  src/GameLogic/Module/DefectorSpecialPower.cpp
  src/GameLogic/Module/CashHackSpecialPower.cpp
  src/GameLogic/Module/DelayedUpgrade.cpp
  src/GameLogic/Module/DelayedWeaponSetUpgradeUpdate.cpp
  src/GameLogic/Module/GarrisonUpgrade.cpp
  src/GameLogic/Module/RadarUpgrade.cpp
)
openbfme_logic_module(WeaponSetSpecialAbilityUpdate GameLogic/Module/WeaponSetSpecialAbilityUpdate.h)
openbfme_logic_module(ScaleWallSpecialAbilityUpdate GameLogic/Module/ScaleWallSpecialAbilityUpdate.h)
openbfme_logic_module(GiveOrRestoreUpgradeSpecialPower GameLogic/Module/GiveOrRestoreUpgradeSpecialPower.h)
openbfme_logic_module(EvacuateGarrisonSpecialPower GameLogic/Module/EvacuateGarrisonSpecialPower.h)
openbfme_logic_module(DefectorSpecialPower GameLogic/Module/DefectorSpecialPower.h)
openbfme_logic_module(CashHackSpecialPower GameLogic/Module/CashHackSpecialPower.h)
openbfme_logic_module(DelayedUpgrade GameLogic/Module/DelayedUpgrade.h)
openbfme_logic_module(DelayedWeaponSetUpgradeUpdate GameLogic/Module/DelayedWeaponSetUpgradeUpdate.h)
openbfme_logic_module(GarrisonUpgrade GameLogic/Module/GarrisonUpgrade.h)
openbfme_logic_module(RadarUpgrade GameLogic/Module/RadarUpgrade.h)
