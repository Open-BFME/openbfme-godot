// OpenBFME. GPL-3.0.
//
// AIActuator (Commander v2; OpenBFME, not a port): the commander's hands. Everything a human can order with the mouse and the keyboard, and nothing else.
//
// An order becomes the same GameMessages the user interface makes for it, handed to the same dispatcher (GameLogicDispatch) in the same row of the logic frame. The
// user interface refuses much before a message exists, and the logic does not ask again (whose object it is, whether the button is greyed out, whether the building
// can be captured, whether the site is legal): those refusals are repeated here, from the same functions where the interface has them (CommandAvailability,
// BuildPlacement, ActionManager). test_ai_actuator.cpp presses every button of every faction both ways and compares the messages.
//
// Two rules of its own:
//   * only the player's own objects take orders;
//   * a foreign object can be named only while the player SEES it (AIKnowledge, this frame). What is only remembered may be gone, and an order that behaves differently
//     when it is gone would tell: attack() marches on the remembered place instead, every other order answers NotInSight.
//
// `Sent` means that the order went out. Like a human's it may still come to nothing, and the commander finds out by looking.
//
// Not offered, because it changes nothing in the world or no human can do it in a skirmish: control groups and the order mode (state of the interface), beacons (network
// games only), "create formation" (the logic has no such order), surrender. Player scatter is not exposed to the AI.

#pragma once

#include "Common/INIDataTypes.h"
#include "Common/Science.h"
#include "GameLogic/CommandAvailability.h"
#include "GameLogic/GameMessage.h"
#include "GameLogic/ObjectTypes.h"

#include <functional>
#include <string>
#include <vector>

class AIKnowledge;
class GameLogic;
class Object;
class Player;
class SpecialPowerTemplate;
class ThingTemplate;

class AIActuator
{
public:
	typedef std::function<void(const GameMessage &)> Sink;
	typedef std::vector<ObjectID> Units;

	enum class Result
	{
		Sent,
		NoUnits,      ///< none of the units can be selected any more
		NotMine,      ///< a unit belongs to somebody else
		NotInSight,   ///< the target was never seen, is only remembered, or is gone
		BadTarget,    ///< the order does not take this target, or needs one
		BadPlace,     ///< off the map, or nothing can be built there
		NotOffered,   ///< the object has no such button
		NotNow,       ///< greyed out: a requirement, a limit, a full queue
		NotReady,     ///< still recharging
		TooExpensive,
		COUNT
	};
	static const char *name(Result r);

	// what a button is aimed at: nothing, an object, or a place (with the facing of a building)
	struct Target
	{
		ObjectID object = INVALID_ID;
		bool hasPlace = false;
		Coord3D place{};
		float angle = 0.0f;
		static Target none() { return {}; }
		static Target of(ObjectID id) { Target t; t.object = id; return t; }
		static Target at(float x, float y, float angle = 0.0f) { Target t; t.hasPlace = true; t.place = Coord3D{ x, y, 0.0f }; t.angle = angle; return t; }
	};

	AIActuator(GameLogic &logic, Player &player, const AIKnowledge &knowledge, const Sink &sink);

	// ---- units ----
	enum class Move
	{
		Normal,
		Attack,  ///< fights on the way; NotOffered when none of the units has the button for it
		Force,   ///< ignores everything on the way
		Waypoint ///< appended to the current route
	};
	Result move(const Units &units, float x, float y, Move how = Move::Normal);
	// the two-button drag: ranks at (x, y) that face `facing` (radians), as wide as a drag of `length`
	Result formation(const Units &units, float x, float y, float facing, float length, bool attack);
	Result turnFiringArc(const Units &units, float x, float y);
	Result stop(const Units &units);
	Result attack(const Units &units, ObjectID target);
	// Ctrl + click (S-1675): also what is no enemy, and the ground
	Result forceAttack(const Units &units, const Target &target);
	Result enter(const Units &units, ObjectID container);
	Result evacuate(ObjectID container);
	Result exit(ObjectID rider, ObjectID container);
	Result capture(const Units &units, ObjectID building);
	Result deploySiege(const Units &units, ObjectID wall);
	// workers: finish the player's rising structure, or repair a damaged one of the player or an ally
	Result work(const Units &workers, ObjectID structure);
	Result setStance(const Units &units, int stance); ///< 1 battle, 2 aggressive, 3 hold ground

	// ---- buildings ----
	Result rally(ObjectID producer, float x, float y);
	Result sell(ObjectID structure);
	Result cancelConstruction(ObjectID structure); ///< a structure that is being rebuilt

	// ---- the control bar ----
	struct Button
	{
		int slot = -1;
		const CommandButton *button = nullptr;
		ButtonState state = ButtonState::Hidden;
		int hero = -1; ///< a REVIVE button's hero record
		bool commandPointsShort = false; ///< why it is CantAfford: command points, not money
	};
	// every button of the player's object that a click or some paging of the bar shows, greyed out ones included, in slot order
	std::vector<Button> buttons(ObjectID source) const;
	// a left click on the button with `units` selected (its owner first), then on the target if the button waits for one. Unit production, heroes, upgrades, building
	// with a worker or on a plot, walls, castles, gates, stances, weapon switches, formations, abilities with and without a target
	Result press(const Units &units, int slot, const Target &target = Target::none());
	// whether the ghost of the building behind this button is green at the place: what a human sees before the click
	bool siteIsLegal(ObjectID builder, const ThingTemplate &what, const Target &target) const;
	Result cancelQueued(ObjectID producer, int slot, bool all = false); ///< the right click on a production or upgrade button
	Result autoAbility(ObjectID unit, int slot);                        ///< the right click on an ability button: cast by itself, or not

	// ---- the player ----
	struct Science
	{
		int slot = -1;
		ScienceType science = 0;
		int cost = 0;
		bool owned = false, available = false;
	};
	std::vector<Science> sciences() const;
	Result buyScience(int slot);
	struct Spell
	{
		int slot = -1;
		const CommandButton *button = nullptr;
		const SpecialPowerTemplate *power = nullptr;
		bool owned = false, ready = false, needsPlace = false;
	};
	std::vector<Spell> spells() const;
	Result castSpell(int slot, const Target &target = Target::none());
	Result tribute(int allyPlayerIndex, int amount);

	int messagesSent() const { return m_messagesSent; }

private:
	Object *mine(ObjectID id) const;
	Result select(const Units &units, Units &selected); ///< the living ones of `units`, selected
	Result check(const Units &units, Units &living) const;
	Object *inSight(ObjectID id) const;                 ///< own, allied, or seen this frame
	bool place(float x, float y, Coord3D &out) const;
	GameMessage message(int type) const;
	void send(const GameMessage &m);
	Result sendAt(const Units &units, int type, float x, float y);
	Result pressPower(const Units &units, const CommandButton &b, const Target &target);
	Result pressBuild(const Units &units, Object &builder, const CommandButton &b, const Target &target);
	enum class Click
	{
		None, ///< a march to the place, or nothing
		Siege,
		Enter,
		Attack,
		Capture,
		Resume,
		Repair
	};
	Click click(const Units &living, Object &target) const;
	const CommandButton *captureButton(const Units &living) const;
	bool offersAttackMove(const Units &living) const;
	bool targetAllowed(const CommandButton &b, const Object &target) const;
	void sendPower(const CommandButton &b, const Object *target, const Coord3D *where);
	std::string scienceSetName() const;

	GameLogic &m_logic;
	Player &m_player;
	const AIKnowledge &m_knowledge;
	const Sink &m_sink;
	int m_messagesSent = 0;
};
