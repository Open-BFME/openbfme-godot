// Both editions: RW 0x861AA9 / 0x861B45, BFME2 0x85EA66 / 0x85EB02.
// The first roll/pitch rotation's Y-axis diagonal does not depend on the two
// random signs; the fixture's destruction delay is 50 logic frames.
#include "doctest.h"
#include "GameLogic/Module/ShipSlowDeathBehavior.h"
#include "GameLogic/Module/UnportedModule.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/SnapshotXfer.h"
#include "CombatTestUtil.h"
#include "GameLogic/Module/CombatModules.h"
#include "GameLogic/SimMath.h"

TEST_CASE("modgap2 ship death: a sinking ship rotates its basis while the slow death runs")
{
    const char objects[] =
        "Object TestSinkingShip\n KindOf = SHIP SELECTABLE\n"
        " Body = ActiveBody BodyTag\n MaxHealth = 100\n End\n"
        " Behavior = ShipSlowDeathBehavior DeathTag\n DeathTypes = ALL\n SinkDelay = 0\n SinkRate = 12.0\n DestructionDelay = 10000\n End\nEnd\n";
    for (GameEdition edition : { GameEdition::RotWK201, GameEdition::BFME2_106 }) {
        combattest::CombatWorld w(objects);
        w.logic->setEdition(edition);
        CAPTURE(gameEditionName(edition));
        Object *ship = w.unit("TestSinkingShip", 'A', 300, 300);
        REQUIRE(ship);
        REQUIRE(dynamic_cast<SlowDeathBehavior *>(ship->findModule("ShipSlowDeathBehavior")));
        CHECK(ship->getBasis()[4] == 1.0f);
        ship->kill(DAMAGE_UNRESISTABLE, 0);
        w.frames(1);
        const float rate = SimMath::mulf32(SimMath::divf32(3.14159274f, 50.0f), 0.5f);
        CHECK(ship->getBasis()[4] == SimMath::cosf32(rate));
        const ObjectID id = ship->getID();
        std::vector<std::uint8_t> saved;
        std::string error;
        REQUIRE_MESSAGE(w.logic->saveSnapshot(saved, &error), error);
        w.frames(3);
        const std::uint32_t expectedHash = w.logic->computeStateHash();
        const float expectedBasis = ship->getBasis()[4];
        REQUIRE_MESSAGE(w.logic->loadSnapshot(saved, &error), error);
        ship = w.logic->findObjectByID(id);
        REQUIRE(ship);
        w.frames(3);
        CHECK(ship->getBasis()[4] == expectedBasis);
        CHECK(w.logic->computeStateHash() == expectedHash);
    }
}

TEST_CASE("modgap2 ship death xfer legacy v1: loads a real UnportedUpdateModule payload and rejects v3")
{
	const char *objects =
		"Object TestSinkingShipV1\n KindOf = SHIP SELECTABLE\n"
		" Body = ActiveBody BodyTag\n MaxHealth = 100\n End\n"
		" Behavior = ShipSlowDeathBehavior DeathTag\n DeathTypes = ALL\n SinkDelay = 0\n SinkRate = 12.0\n DestructionDelay = 10000\n End\nEnd\n";
	combattest::CombatWorld w(objects);
	Object *ship = w.unit("TestSinkingShipV1", 'A', 300, 300);
	REQUIRE(ship != nullptr);
	auto *mod = dynamic_cast<ShipSlowDeathBehavior *>(ship->findModule("ShipSlowDeathBehavior"));
	REQUIRE(mod != nullptr);

	UnportedUpdateModule legacy(ship, nullptr, MODULEINTERFACE_UPDATE);
	legacy.update();
	XferSave v1Save;
	legacy.xfer(v1Save);
	REQUIRE(!v1Save.data().empty());
	CHECK(v1Save.data().front() == 1);

	XferLoad v1Load(v1Save.data());
	mod->xfer(v1Load);
	CHECK(v1Load.atEnd());

	XferSave v2Save;
	mod->xfer(v2Save);
	std::vector<std::uint8_t> future = v2Save.data();
	REQUIRE(!future.empty());
	CHECK(future.front() == 2);
	future.front() = 3;
	XferLoad bad(future);
	CHECK_THROWS_AS(mod->xfer(bad), XferException);
}

TEST_CASE("modgap2 ship death: variance cannot supply the base rotation divisor")
{
    const char objects[] =
        "Object ZeroDelayShip\n KindOf = SHIP SELECTABLE\n"
        " Body = ActiveBody BodyTag\n MaxHealth = 100\n End\n"
        " Behavior = ShipSlowDeathBehavior DeathTag\n DeathTypes = ALL\n"
        " DestructionDelay = 0\n DestructionDelayVariance = 10000\n End\nEnd\n";
    for (GameEdition edition : { GameEdition::RotWK201, GameEdition::BFME2_106 }) {
        combattest::CombatWorld w(objects);
        w.logic->setEdition(edition);
        Object *ship = w.unit("ZeroDelayShip", 'A', 300, 300);
        REQUIRE(ship);
        CHECK_THROWS_WITH(ship->kill(DAMAGE_UNRESISTABLE, 0),
                          "ShipSlowDeathBehavior requires a positive DestructionDelay");
    }
}
