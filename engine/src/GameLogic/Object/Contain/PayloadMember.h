// OpenBFME. GPL-3.0.
//
// What TransportContain's creator (RW 0x86A104, BFME2 0x866FE0) gives every object it makes for a container: a transport's payload, the men a horde is made with
// (RW 0x871B9B) and the man a horde gets back (RW 0x873AE3). Between the two steps here the creator makes the object for the container's team and runs its create
// modules' onBuildComplete (RW 0x86A17F .. 0x86A1A1), before the container takes it: a Black Rider mounts there (ToggleMountedSpecialAbilityUpdate).

#pragma once

#include "GameLogic/ObjectTypes.h"

class ContainModuleInterface;
class GameLogic;
class Object;
class ThingTemplate;

namespace PayloadMember
{
// RW 0x86A117 .. 0x86A15E (RW 0x86B24B .. 0x86B28F for an UpgradeCreationTrigger): the container is a horde, the template is no HERO and no MONSTER and AIData's
// ForceHordesToLowLOD is set: CREATE_DRAWABLE_WITH_LOW_DETAIL. The creator's other condition, GlobalData + 0xD45 clear (RW 0x86A12E), is not modelled: this
// engine has no such flag, so it always counts as clear
ObjectStatusMaskType initialStatus(GameLogic &logic, ContainModuleInterface &contain, const ThingTemplate &t);
// RW 0x86A1BA .. 0x86A1E0 (RW 0x86B2F2 .. 0x86B319 for an UpgradeCreationTrigger): an indestructible container makes the object indestructible
void shareIndestructible(const Object &container, Object &member);
} // namespace PayloadMember
