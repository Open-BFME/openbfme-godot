// OpenBFME unit tests. GPL-3.0.
// Lane PROD-1: the synthetic barracks (ProdTestUtil.h) that several test files load.

#include "doctest.h"
#include "ProdTestUtil.h"

namespace prodtest
{
const char kBarracksObjects[] =
	"Object Soldier\n"
	"  BuildCost = 100\n"
	"  BuildTime = 10.0\n"
	"  CommandPoints = 4\n"
	"  KindOf = SELECTABLE INFANTRY\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"  End\n"
	"End\n"
	"Object Archer\n"
	"  BuildCost = 150\n"
	"  BuildTime = 7.5\n"
	"  KindOf = SELECTABLE INFANTRY\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"  End\n"
	"End\n"
	"Object Barracks\n"
	"  KindOf = STRUCTURE SELECTABLE\n"
	"  CommandSet = BarracksSet\n"
	"  Behavior = ProductionUpdate ModuleTag_PU\n"
	"    NumDoorAnimations = 1\n"
	"    DoorOpeningTime = 600\n"
	"    DoorWaitOpenTime = 600\n"
	"    DoorCloseTime = 400\n"
	"    ConstructionCompleteDuration = 1000\n"
	"    MaxQueueEntries = 3\n"
	"  End\n"
	"  Behavior = QueueProductionExitUpdate ModuleTag_Q\n"
	"    UnitCreatePoint = X:0.0 Y:-20.0 Z:0.0\n"
	"    NaturalRallyPoint = X:30.0 Y:-50.0 Z:0.0\n"
	"    ExitDelay = 400\n"
	"  End\n"
	"End\n";
const char kBarracksCommands[] =
	"CommandButton Command_BuildSoldier\n  Command = UNIT_BUILD\n  Object = Soldier\n  Options = CANCELABLE\nEnd\n"
	"CommandButton Command_BuildArcher\n  Command = UNIT_BUILD\n  Object = Archer\n  Options = NEED_UPGRADE CANCELABLE\n  NeededUpgrade = Upgrade_Barracks2\nEnd\n"
	"CommandSet BarracksSet\n  1 = Command_BuildSoldier\n  2 = Command_BuildArcher\nEnd\n";
} // namespace prodtest
