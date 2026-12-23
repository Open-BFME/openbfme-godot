// OpenBFME unit tests. GPL-3.0.
// LocomotorSetUpgrade::xfer (RW 0x8BC857 / BFME2 0x8B8710) and the saves made while the class was an UnportedModule: their version 1 block holds the
// BehaviorModule block alone.

#include "doctest.h"

#include "MoveTestUtil.h"

#include "Common/Upgrade.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/Module/LocomotorSetUpgrade.h"
#include "GameLogic/Module/UnportedModule.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace
{
const char kLocoUpgradeObjects[] =
	"Upgrade Upgrade_TestLocoSet\n Type = OBJECT\nEnd\n"
	"Object TestLocoUpgrade\n KindOf = INFANTRY SELECTABLE\n"
	" Behavior = AIUpdateInterface AI\n End\n"
	" Behavior = LocomotorSetUpgrade Upgrade\n  TriggeredBy = Upgrade_TestLocoSet\n End\n"
	" LocomotorSet\n  Locomotor = WalkerLoco\n  Condition = SET_NORMAL\n  Speed = 55\n End\n"
	" LocomotorSet\n  Locomotor = WalkerLoco\n  Condition = SET_NORMAL_UPGRADED\n  Speed = 80\n End\nEnd\n";
} // namespace

TEST_CASE("locomotor set upgrade old save: the unported shell's block loads not executed and the next upgrade walk runs the upgrade; a later version is refused")
{
	movetest::MoveWorld w;
	const std::string error = w.w.load(kLocoUpgradeObjects);
	REQUIRE_MESSAGE(error.empty(), error);
	w.buildMap();
	Object *o = w.spawn("TestLocoUpgrade", 300, 300);
	AIUpdateInterface *ai = o->getAIUpdateInterface();
	REQUIRE(ai);
	auto *m = dynamic_cast<LocomotorSetUpgrade *>(o->findModule("LocomotorSetUpgrade"));
	REQUIRE(m);
	const UpgradeTemplate *upgrade = TheUpgradeCenter->findUpgrade("Upgrade_TestLocoSet");
	REQUIRE(upgrade);
	o->giveUpgrade(upgrade);
	REQUIRE(m->isAlreadyUpgraded());

	XferSave now;
	m->xfer(now);
	REQUIRE_FALSE(now.data().empty());
	CHECK((int)now.data().front() == 2);

	// the state an older save holds: the object has the upgrade, the shell did nothing with it
	UnportedBehaviorModule shell(o, nullptr, MODULEINTERFACE_UPGRADE);
	XferSave old;
	shell.xfer(old);
	REQUIRE_FALSE(old.data().empty());
	CHECK((int)old.data().front() == 1);
	ai->setLocomotorUpgrade(false);
	REQUIRE(ai->curLocomotorSet() == LOCOMOTORSET_NORMAL);
	XferLoad load(old.data());
	m->xfer(load);
	CHECK(load.atEnd());
	CHECK_FALSE(m->isAlreadyUpgraded());
	o->updateUpgradeModules();
	CHECK(m->isAlreadyUpgraded());
	CHECK(ai->curLocomotorSet() == LOCOMOTORSET_NORMAL_UPGRADED);

	XferLoad load2(now.data());
	m->setUpgradeExecuted(false);
	m->xfer(load2);
	CHECK(load2.atEnd());
	CHECK(m->isAlreadyUpgraded());

	std::vector<std::uint8_t> later = now.data();
	later.front() = 3;
	XferLoad load3(later);
	CHECK_THROWS_AS(m->xfer(load3), XferException);
}

TEST_CASE("locomotor set upgrade old save: a whole game saved with the unported shell loads with the held upgrade applied, and without it unapplied")
{
	for (bool held : { true, false })
	{
		CAPTURE(held);
		movetest::MoveWorld w;
		std::string error = w.w.load(kLocoUpgradeObjects);
		REQUIRE_MESSAGE(error.empty(), error);
		w.buildMap();
		Object *o = w.spawn("TestLocoUpgrade", 300, 300);
		const ObjectID id = o->getID();
		// the game as it was before the port: the shell in the module's place, the upgrade granted to no effect
		auto *ported = dynamic_cast<LocomotorSetUpgrade *>(o->findModule("LocomotorSetUpgrade"));
		REQUIRE(ported);
		o->friend_replaceModule(ported, std::make_unique<UnportedBehaviorModule>(o, ported->getModuleData(), MODULEINTERFACE_UPGRADE));
		if (held)
		{
			o->giveUpgrade(TheUpgradeCenter->findUpgrade("Upgrade_TestLocoSet"));
		}
		REQUIRE(o->getAIUpdateInterface()->curLocomotorSet() == LOCOMOTORSET_NORMAL);
		std::vector<std::uint8_t> saved;
		REQUIRE_MESSAGE(w.logic->saveSnapshot(saved, &error), error);

		REQUIRE_MESSAGE(w.logic->loadSnapshot(saved, &error), error);
		o = w.logic->findObjectByID(id); // the load makes the objects again
		REQUIRE(o);
		auto *m = dynamic_cast<LocomotorSetUpgrade *>(o->findModule("LocomotorSetUpgrade"));
		REQUIRE(m);
		CHECK(m->isAlreadyUpgraded() == held);
		CHECK(o->getAIUpdateInterface()->curLocomotorSet() == (held ? LOCOMOTORSET_NORMAL_UPGRADED : LOCOMOTORSET_NORMAL));
		// a save of the loaded game is the port's own layout and changes nothing more
		REQUIRE_MESSAGE(w.logic->saveSnapshot(saved, &error), error);
		REQUIRE_MESSAGE(w.logic->loadSnapshot(saved, &error), error);
		o = w.logic->findObjectByID(id);
		REQUIRE(o);
		CHECK(o->getAIUpdateInterface()->curLocomotorSet() == (held ? LOCOMOTORSET_NORMAL_UPGRADED : LOCOMOTORSET_NORMAL));
	}
}
