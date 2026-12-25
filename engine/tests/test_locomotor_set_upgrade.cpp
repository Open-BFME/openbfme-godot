// OpenBFME unit tests. GPL-3.0.
// LocomotorSetUpgrade (RW 0x64FCCD / RW 0xC08844; BFME2 0x004B3F58 / 0x004B3F7B / 0x004B8710):
// granting/removing upgrades switches AIUpdateInterface between SET_NORMAL and SET_NORMAL_UPGRADED,
// KillLocomotorUpgrade = Yes clears upgraded locomotors, objects without AI do not crash, and xfer round-trips.

#include "doctest.h"

#include "CombatTestUtil.h"

#include "Common/Upgrade.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/LocomotorSetUpgrade.h"
#include "GameLogic/Object/Object.h"

#include <cstdint>
#include <string>
#include <vector>

namespace
{
const char kLocomotorUpgradeINI[] =
	"Upgrade Upgrade_ClimbWalls\n"
	"  Type = OBJECT\n"
	"End\n"
	"Upgrade Upgrade_KillClimb\n"
	"  Type = OBJECT\n"
	"End\n"
	"Object TestClimber\n"
	"  KindOf = INFANTRY SELECTABLE\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 200\n"
	"  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"  End\n"
	"  Behavior = LocomotorSetUpgrade ModuleTag_Enable\n"
	"    TriggeredBy = Upgrade_ClimbWalls\n"
	"  End\n"
	"  Behavior = LocomotorSetUpgrade ModuleTag_Kill\n"
	"    TriggeredBy = Upgrade_KillClimb\n"
	"    KillLocomotorUpgrade = Yes\n"
	"  End\n"
	"  LocomotorSet\n"
	"    Locomotor = WalkerLoco\n"
	"    Condition = SET_NORMAL\n"
	"    Speed = 30\n"
	"  End\n"
	"  LocomotorSet\n"
	"    Locomotor = WalkerLoco\n"
	"    Condition = SET_NORMAL_UPGRADED\n"
	"    Speed = 60\n"
	"  End\n"
	"End\n"
	"Object TestNoAI\n"
	"  KindOf = STRUCTURE SELECTABLE\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 200\n"
	"  End\n"
	"  Behavior = LocomotorSetUpgrade ModuleTag_Enable\n"
	"    TriggeredBy = Upgrade_ClimbWalls\n"
	"  End\n"
	"End\n";

struct LocomotorUpgradeWorld : combattest::CombatWorld
{
	LocomotorUpgradeWorld()
	{
		const std::string err = w.load(kLocomotorUpgradeINI);
		REQUIRE_MESSAGE(err.empty(), err);
	}
};

LocomotorSetUpgrade *firstLocomotorUpgrade(Object &o)
{
	for (const std::unique_ptr<BehaviorModule> &m : o.modules())
	{
		if (auto *u = dynamic_cast<LocomotorSetUpgrade *>(m.get()))
		{
			return u;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("LocomotorSetUpgrade: switches between SET_NORMAL and SET_NORMAL_UPGRADED on grant, kill, and removal")
{
	LocomotorUpgradeWorld world;
	Object *unit = world.spawn("TestClimber", 0, 50.0f, 50.0f);
	REQUIRE(unit != nullptr);
	AIUpdateInterface *ai = unit->getAIUpdateInterface();
	REQUIRE(ai != nullptr);

	// Starts on SET_NORMAL with speed 30.
	CHECK(ai->curLocomotorSet() == LOCOMOTORSET_NORMAL);
	CHECK(ai->locomotorSetSpeed() == 30.0f);

	const UpgradeTemplate *climb = TheUpgradeCenter->findUpgrade("Upgrade_ClimbWalls");
	const UpgradeTemplate *kill = TheUpgradeCenter->findUpgrade("Upgrade_KillClimb");
	REQUIRE(climb != nullptr);
	REQUIRE(kill != nullptr);

	// Granting Upgrade_ClimbWalls (KillLocomotorUpgrade = No default) switches to SET_NORMAL_UPGRADED (speed 60).
	unit->giveUpgrade(climb);
	CHECK(ai->curLocomotorSet() == LOCOMOTORSET_NORMAL_UPGRADED);
	CHECK(ai->locomotorSetSpeed() == 60.0f);

	// Removing Upgrade_ClimbWalls clears upgraded locomotors back to SET_NORMAL (speed 30).
	unit->removeUpgrade(climb);
	CHECK(ai->curLocomotorSet() == LOCOMOTORSET_NORMAL);
	CHECK(ai->locomotorSetSpeed() == 30.0f);

	// Re-granting Upgrade_ClimbWalls restores SET_NORMAL_UPGRADED, then KillLocomotorUpgrade = Yes clears it.
	unit->giveUpgrade(climb);
	CHECK(ai->curLocomotorSet() == LOCOMOTORSET_NORMAL_UPGRADED);
	CHECK(ai->locomotorSetSpeed() == 60.0f);

	unit->giveUpgrade(kill);
	CHECK(ai->curLocomotorSet() == LOCOMOTORSET_NORMAL);
	CHECK(ai->locomotorSetSpeed() == 30.0f);
}

TEST_CASE("LocomotorSetUpgrade: object without AIUpdateInterface is a safe no-op and xfer round-trips")
{
	LocomotorUpgradeWorld world;
	Object *building = world.spawn("TestNoAI", 0, 80.0f, 80.0f);
	REQUIRE(building != nullptr);
	CHECK(building->getAIUpdateInterface() == nullptr);

	LocomotorSetUpgrade *mod = firstLocomotorUpgrade(*building);
	REQUIRE(mod != nullptr);
	CHECK(mod->isAlreadyUpgraded() == false);

	const UpgradeTemplate *climb = TheUpgradeCenter->findUpgrade("Upgrade_ClimbWalls");
	REQUIRE(climb != nullptr);

	building->giveUpgrade(climb);
	CHECK(mod->isAlreadyUpgraded() == true);

	// Save executed state via xfer, reset, then load back.
	XferSave saver;
	mod->xfer(saver);
	const std::vector<std::uint8_t> bytes = saver.data();

	building->removeUpgrade(climb);
	CHECK(mod->isAlreadyUpgraded() == false);

	XferLoad loader(bytes);
	mod->xfer(loader);
	CHECK(loader.atEnd() == true);
	CHECK(mod->isAlreadyUpgraded() == true);
}
