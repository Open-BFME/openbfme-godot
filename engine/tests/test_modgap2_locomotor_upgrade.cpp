// Both editions: RW 0x8B80D3 / 0x8B80F6 and BFME2 0x8B3F58 / 0x8B3F7B.
#include "doctest.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/SnapshotXfer.h"
#include "MoveTestUtil.h"
#include "Common/Upgrade.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/LocomotorSetUpgrade.h"

namespace {
const char kObjects[] =
	"Upgrade Upgrade_TestLocoSet\n Type = OBJECT\nEnd\n"
	"Object TestLocomotorUpgrade\n KindOf = INFANTRY SELECTABLE\n"
	" Behavior = AIUpdateInterface AI\n End\n"
	" Behavior = LocomotorSetUpgrade Upgrade\n TriggeredBy = Upgrade_TestLocoSet\n End\n"
	" LocomotorSet\n Locomotor = WalkerLoco\n Condition = SET_NORMAL\n Speed = 55\n End\n"
	" LocomotorSet\n Locomotor = WalkerLoco\n Condition = SET_NORMAL_UPGRADED\n Speed = 80\n End\nEnd\n"
	"Object TestKillLocomotorUpgrade\n KindOf = INFANTRY SELECTABLE\n"
	" Behavior = AIUpdateInterface AI\n End\n"
	" Behavior = LocomotorSetUpgrade Upgrade\n TriggeredBy = Upgrade_TestLocoSet\n KillLocomotorUpgrade = Yes\n End\n"
	" LocomotorSet\n Locomotor = WalkerLoco\n Condition = SET_NORMAL\n Speed = 55\n End\n"
	" LocomotorSet\n Locomotor = WalkerLoco\n Condition = SET_NORMAL_UPGRADED\n Speed = 80\n End\nEnd\n";
} // namespace

TEST_CASE("modgap2 locomotor upgrade: grant and removal switch the normal set in both editions")
{
	for (GameEdition edition : { GameEdition::RotWK201, GameEdition::BFME2_106 }) {
		movetest::MoveWorld w;
		w.logic->setEdition(edition);
		CAPTURE(gameEditionName(edition));
		const std::string error = w.w.load(kObjects);
		REQUIRE_MESSAGE(error.empty(), error);
		w.buildMap();
		Object *obj = w.spawn("TestLocomotorUpgrade", 300, 300, 0, w.teamOf("Alice"));
		REQUIRE(obj);
		AIUpdateInterface *ai = obj->getAIUpdateInterface();
		REQUIRE(ai);
		auto *mod = dynamic_cast<LocomotorSetUpgrade *>(obj->findModule("LocomotorSetUpgrade"));
		REQUIRE(mod);
		const UpgradeTemplate *upgrade = TheUpgradeCenter->findUpgrade("Upgrade_TestLocoSet");
		REQUIRE(upgrade);
		CHECK(ai->curLocomotorSet() == LOCOMOTORSET_NORMAL);
		obj->giveUpgrade(upgrade);
		CHECK(ai->curLocomotorSet() == LOCOMOTORSET_NORMAL_UPGRADED);
		CHECK(mod->isAlreadyUpgraded());

		XferSave save;
		mod->xfer(save);

		obj->removeUpgrade(upgrade);
		CHECK(ai->curLocomotorSet() == LOCOMOTORSET_NORMAL);
		CHECK_FALSE(mod->isAlreadyUpgraded());

		XferLoad load(save.data());
		mod->xfer(load);
		CHECK(mod->isAlreadyUpgraded());

		Object *killer = w.spawn("TestKillLocomotorUpgrade", 400, 300, 0, w.teamOf("Alice"));
		REQUIRE(killer);
		AIUpdateInterface *killAI = killer->getAIUpdateInterface();
		REQUIRE(killAI);
		killAI->setLocomotorUpgrade(true);
		CHECK(killAI->curLocomotorSet() == LOCOMOTORSET_NORMAL_UPGRADED);
		killer->giveUpgrade(upgrade);
		CHECK(killAI->curLocomotorSet() == LOCOMOTORSET_NORMAL);
		killer->removeUpgrade(upgrade);
		CHECK(killAI->curLocomotorSet() == LOCOMOTORSET_NORMAL);
	}
}

TEST_CASE("MODGAP-2 LocomotorSetUpgrade xfer legacy v1: loads a real UnportedBehaviorModule payload and rejects v3 (RW 0x008B80D3)")
{
	movetest::MoveWorld w;
	const std::string error = w.w.load(kObjects);
	REQUIRE_MESSAGE(error.empty(), error);
	w.buildMap();
	Object *o = w.spawn("TestLocomotorUpgrade", 300, 300, 0, w.teamOf("Alice"));
	REQUIRE(o != nullptr);
	auto *mod = dynamic_cast<LocomotorSetUpgrade *>(o->findModule("LocomotorSetUpgrade"));
	REQUIRE(mod != nullptr);
	const UpgradeTemplate *u = TheUpgradeCenter ? TheUpgradeCenter->findUpgrade("Upgrade_TestLocoSet") : nullptr;
	REQUIRE(u != nullptr);
	o->giveUpgrade(u);
	REQUIRE(mod->isAlreadyUpgraded());

	UnportedBehaviorModule legacy(o, nullptr, MODULEINTERFACE_UPGRADE);
	XferSave v1Save;
	legacy.xfer(v1Save);
	REQUIRE(!v1Save.data().empty());
	CHECK(v1Save.data().front() == 1);

	XferLoad v1Load(v1Save.data());
	mod->xfer(v1Load);
	CHECK(v1Load.atEnd());
	CHECK_FALSE(mod->isAlreadyUpgraded());

	XferSave v2Save;
	mod->xfer(v2Save);
	std::vector<std::uint8_t> future = v2Save.data();
	REQUIRE(!future.empty());
	CHECK(future.front() == 2);
	future.front() = 3;
	XferLoad bad(future);
	CHECK_THROWS_AS(mod->xfer(bad), XferException);
}
