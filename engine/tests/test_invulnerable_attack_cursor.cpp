// OpenBFME. GPL-3.0.
#include "FactbRig.h"
#include "GameLogic/CommandAvailability.h"
#include "GameLogic/System/ShroudManager.h"

TEST_CASE("Attack cursor follows temporary Snowbind immunity on an enemy structure")
{
	if (!hudtest::haveWorld("attack cursor and damage immunity")) return;
	factb::HudGame g(hudtest::shared(), "FactionMen");
	g.hud->input().commandTranslator().setUseAlternateMouse(true);
	const auto home = g.home();
	const auto spot = g.rig.freeSpot(home.x, home.y, 300.0f);
	REQUIRE(g.enemy);
	REQUIRE(g.logic().shroud());
	g.logic().shroud()->revealMapForPlayerPermanently(g.rig.index());
	Object *target = g.rig.make("GondorBarracks", spot.x, spot.y, g.enemy);
	Object *fighter = g.rig.make("GondorFighter", spot.x - 150.0f, spot.y - 100.0f);
	REQUIRE(target);
	REQUIRE(fighter);
	g.step(2);
	REQUIRE(g.select(fighter));
	auto cursor = [&]() {
		const Coord3D &at = *target->getPosition();
		g.pointAt({ at.x, at.y, at.z + 10.0f });
		return g.hud->input().ui().cursor();
	};
	auto click = [&](const char *outcome) {
		const auto &counts = g.hud->input().commandTranslator().clickOutcomes();
		auto count = [&]() { return counts.count(outcome) ? counts.at(outcome) : 0u; };
		const auto before = count();
		const Coord3D &at = *target->getPosition();
		g.clickAt({ at.x, at.y, at.z + 10.0f }, HudInput::Button::Right);
		CHECK(count() == before + 1);
	};
	CHECK(cursor() == MouseCursorName::AttackObj);
	REQUIRE(CommandAvailability::canDamage(*fighter, *target));
	REQUIRE(target->addAttributeModifier("SpellBookSnowbind", -1));
	REQUIRE_FALSE(CommandAvailability::canDamage(*fighter, *target));
	CHECK(cursor() == MouseCursorName::GenericInvalid);
	click("no command on an object");
	g.hud->input().ui().setForceAttackMode(true);
	CHECK(cursor() == MouseCursorName::GenericInvalid);
	click("no command on an object");
	CHECK_FALSE(CommandAvailability::canDamage(*fighter, *target, true));
	g.hud->input().ui().setForceAttackMode(false);
	target->removeAttributeModifier("SpellBookSnowbind");
	CHECK(cursor() == MouseCursorName::AttackObj);
	click("command on an object");

	// RW 0x6C9147: only the ordinary player order vetoes a friendly target.
	target = g.rig.make("GondorBarracks", spot.x + 240.0f, spot.y);
	REQUIRE(target);
	g.step(2);
	CHECK_FALSE(CommandAvailability::canDamage(*fighter, *target));
	CHECK(CommandAvailability::canDamage(*fighter, *target, true));
	g.hud->input().ui().setForceAttackMode(true);
	CHECK(cursor() == MouseCursorName::ForceAttackObj);
	click("command on an object");
	REQUIRE(target->addAttributeModifier("SpellBookSnowbind", -1));
	CHECK_FALSE(CommandAvailability::canDamage(*fighter, *target, true));
	CHECK(cursor() == MouseCursorName::GenericInvalid);
	click("no command on an object");

	// A barricade has no direct weapon. Its archers receive the same
	// relationship rules as a directly selected attacker.
	target->removeAttributeModifier("SpellBookSnowbind");
	Object *barricade = g.rig.make("MordorBarricade", spot.x + 500.0f, spot.y + 200.0f);
	REQUIRE(barricade);
	const ObjectID barricadeId = barricade->getID();
	g.step(20);
	barricade = g.logic().findObjectByID(barricadeId);
	REQUIRE(barricade);
	CHECK_FALSE(CommandAvailability::canDamage(*barricade, *target));
	CHECK(CommandAvailability::canDamage(*barricade, *target, true));
}
