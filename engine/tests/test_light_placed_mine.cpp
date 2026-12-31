// OpenBFME retail tests: a player lights his own placed mine. GPL-3.0.
//
// Isengard's mine carrier leaves an IsengardDeployedExplosiveMine (KindOf MINE IMMOBILE). RotWK's Object::getRelationship (RW 0x68D7AB, BFME2 0x68D156) makes such
// a mine an ENEMY, its own player's too, of a MINE_TRIGGER with a lit torch (the Berserker) and of an ARCHER, or a horde of them, whose weapon deals FLAME damage
// (fire arrows): that is how a player orders it lit. Everything here goes through the player's input: clicks on the units, presses of their buttons, the right
// click that orders (RotWK's default mouse setup). The tests SKIP without the installs.

#include "FactbRig.h"

#include "GameClient/GameTextTableSource.h"
#include "GameLogic/Damage.h"
#include "GameLogic/Module/GateModules.h"

using namespace hudtest;

namespace
{
const char *const kPlaced = "IsengardDeployedExplosiveMine";

GameTextSource *retailText()
{
	static GameTextTableSource text;
	static bool loaded = false;
	std::string error;
	loaded = loaded || text.table.loadRetail(*shared().mount->fs, &error);
	REQUIRE_MESSAGE(loaded, error);
	return &text;
}

struct MineGame : factb::HudGame
{
	explicit MineGame(bool started = false, const char *map = "map mp fall back 4p", int localStart = 0)
		: factb::HudGame(shared(), "FactionIsengard", started, map, localStart, retailText())
	{
		hud->input().commandTranslator().setUseAlternateMouse(true); // the right click orders (RW 0x642A4B)
	}
	bool pressNamed(Object *o, const char *name)
	{
		ControlBarButton b;
		return select(o) && reveal(o, [&](const CommandButton &c) { return c.m_name == name; }, b) && b.state == ButtonState::Enabled && press(b);
	}
	void hotkey(int code, char32_t ch)
	{
		hud->key(code, KEY_STATE_DOWN, ch);
		step(1);
		hud->key(code, KEY_STATE_UP, ch);
		step(1);
	}
	// the mine the carrier leaves at `at`, by its Deploy Mine button and a click on the ground
	Object *place(Object *carrier, const Coord3D &at)
	{
		const ObjectID before = highestID();
		REQUIRE(pressNamed(carrier, "Command_DeployMine"));
		clickAt(at);
		Object *mine = nullptr;
		for (int f = 0; f < 200 && !mine; ++f)
		{
			step(1);
			mine = newestOf(kPlaced, before);
		}
		return mine;
	}
	static Coord3D bodyOf(const Object &o) { return { o.getPosition()->x, o.getPosition()->y, o.getPosition()->z + 5.0f }; }
	// the cursor over the mine and the order a right click on it gives
	std::string cursorOver(const Object &mine)
	{
		pointAt(bodyOf(mine));
		return hud->input().ui().cursor();
	}
	std::string orderOnto(const Object &mine)
	{
		const size_t before = hud->input().messageLog().size();
		clickAt(bodyOf(mine), HudInput::Button::Right);
		const std::vector<std::string> &log = hud->input().messageLog();
		std::string orders;
		for (size_t i = before; i < log.size(); ++i)
		{
			orders += log[i].substr(0, log[i].find(' ')) + ";";
		}
		return orders;
	}
	// the frames until the mine is gone, -1 when it is still there after `limit`
	int goneAfter(ObjectID mine, int limit)
	{
		for (int f = 1; f <= limit; ++f)
		{
			step(1);
			const Object *o = logic().findObjectByID(mine);
			if (!o || o->isEffectivelyDead())
			{
				return f;
			}
		}
		return -1;
	}
};
} // namespace

TEST_CASE("light placed mine retail: a Berserker with a lit torch is ordered onto his player's own placed mine by a right click and sets it off; without the torch he is not")
{
	if (!haveWorld("light placed mine torch"))
	{
		return;
	}
	MineGame g;
	const Coord3D home = g.home();
	const Coord3D at = g.rig.freeSpot(home.x, home.y, 300.0f);
	Object *carrier = g.rig.make("IsengardExplosiveMine", at.x, at.y);
	Object *berserker = g.rig.make("IsengardBeserker", at.x - 150.0f, at.y - 100.0f);
	g.step(10);
	Object *mine = g.place(carrier, { at.x + 60.0f, at.y, at.z });
	REQUIRE(mine);
	REQUIRE(mine->getControllingPlayer() == g.rig.local);
	g.step(30); // the carrier fades
	REQUIRE(g.select(berserker));
	CHECK(berserker->getRelationship(*mine) == ALLIES);
	CHECK(g.cursorOver(*mine) != MouseCursorName::AttackObj);
	g.hotkey(KEY_T, U't'); // "Light &Torch"
	g.step(35); // ToggleOnSleepFrames 25
	REQUIRE(g.select(berserker));
	CHECK(berserker->getRelationship(*mine) == ENEMIES);
	CHECK(g.cursorOver(*mine) == MouseCursorName::AttackObj);
	CHECK(g.orderOnto(*mine) == "MSG_DO_ATTACK_OBJECT;");
	CHECK(g.goneAfter(mine->getID(), 200) > 0); // tolerance: the frame depends on the walk; what counts is that it goes off (-1: it did not)
}

TEST_CASE("light placed mine retail: a crossbow horde sets its player's own placed mine off with fire arrows only")
{
	if (!haveWorld("light placed mine arrows"))
	{
		return;
	}
	MineGame g;
	const Coord3D home = g.home();
	const Coord3D at = g.rig.freeSpot(home.x, home.y, 300.0f);
	Object *carrier = g.rig.make("IsengardExplosiveMine", at.x, at.y);
	Object *horde = g.rig.make("IsengardUrukCrossbowHorde", at.x - 150.0f, at.y - 100.0f);
	g.step(10);
	Object *mine = g.place(carrier, { at.x + 60.0f, at.y, at.z });
	REQUIRE(mine);
	g.step(30);
	REQUIRE(g.select(horde));
	CHECK(horde->getRelationship(*mine) == ALLIES);
	CHECK(g.cursorOver(*mine) != MouseCursorName::AttackObj);
	horde->giveUpgrade(std::string("Upgrade_IsengardFireArrows"));
	g.step(5);
	REQUIRE(g.select(horde));
	// the archers see an enemy; the horde object, whose own weapon is a range finder, does not and asks through its men (RW 0x68D71F .. 0x68D78B)
	CHECK(horde->getContain()->getContainedItemsList()->front()->getRelationship(*mine) == ENEMIES);
	CHECK(horde->getRelationship(*mine) == ALLIES);
	CHECK(g.cursorOver(*mine) == MouseCursorName::AttackObj);
	CHECK(g.orderOnto(*mine) == "MSG_DO_ATTACK_OBJECT;");
	CHECK(g.goneAfter(mine->getID(), 200) > 0); // tolerance: the frame depends on the walk; what counts is that it goes off (-1: it did not)
}

TEST_CASE("light placed mine retail: at Helm's Deep Isengard's carrier is ordered onto the culvert, the Berserker onto the mine it leaves, and the culvert falls")
{
	if (!haveWorld("light placed mine culvert"))
	{
		return;
	}
	MineGame g(true, "map wor helms deep", 1); // start 1: before the wall
	g.rig.game->shroud().revealMapForPlayerPermanently(g.rig.index());
	Object *culvert = nullptr;
	for (Object *o = g.logic().getFirstObject(); o; o = o->getNextObject())
	{
		if (GateOpenAndCloseBehavior *gate = GateOpenAndCloseBehavior::findGate(*o))
		{
			gate->close(); // the fortress is shut
		}
		culvert = o->getName() == "Culvert" ? o : culvert;
	}
	REQUIRE(culvert);
	g.step(100); // the gates settle
	Object *carrier = g.rig.make("IsengardExplosiveMine", 1705.0f, 2688.0f);
	Object *berserker = g.rig.make("IsengardBeserker", 1665.0f, 2648.0f);
	g.step(10);
	const ObjectID before = g.highestID(), target = culvert->getID();
	REQUIRE(g.select(carrier));
	const Coord3D at = *culvert->getPosition();
	const Coord3D aim{ at.x + 60.0f, at.y, at.z + 45.0f };
	g.pointAt(aim);
	CHECK(g.hud->input().ui().cursor() == MouseCursorName::AttackObj);
	g.clickAt(aim, HudInput::Button::Right);
	Object *mine = nullptr;
	for (int f = 0; f < 200 && !mine; ++f)
	{
		g.step(1);
		mine = g.newestOf(kPlaced, before);
	}
	REQUIRE(mine);
	REQUIRE(g.pressNamed(berserker, "Command_SpecialAbilityLightTorch"));
	g.step(35);
	REQUIRE(g.select(berserker));
	CHECK(g.cursorOver(*mine) == MouseCursorName::AttackObj);
	CHECK(g.orderOnto(*mine) == "MSG_DO_ATTACK_OBJECT;");
	CHECK(g.goneAfter(mine->getID(), 200) > 0); // tolerance: the frame depends on the walk; what counts is that it goes off (-1: it did not)
	g.step(5);
	const Object *left = g.logic().findObjectByID(target);
	CHECK((!left || left->isEffectivelyDead()));
}
