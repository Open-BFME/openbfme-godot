// OpenBFME unit tests. GPL-3.0.
//
// AIActuator (Commander v2) orders what a player's hands order, and nothing else. For every template a faction can reach, the object is selected on the screen and
// every button of its command set is pressed twice: with the mouse (the control bar, the translators, the command list: FactATestUtil's rig) and by the actuator.
// Neither press reaches the logic, so both see the same game. The same buttons must be offered in the same state, and the same messages must come out; where the
// user interface sends nothing, the actuator must refuse. The direct orders (a click on the ground, on an enemy, on a building) are compared the same way.
// SKIPs without ROTWK_INSTALL / BFME2_INSTALL. ACTUATOR_ONLY=<faction> keeps one faction, ACTUATOR_VERBOSE=1 prints every press.

#include "doctest.h"

#include "FactATestUtil.h"

#include "GameClient/SpellBookUI.h"
#include "GameLogic/AI/AIGarrisonStates.h"
#include "GameLogic/CommandAvailability.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Module/SpecialPowerModules.h"
#include "GameLogic/Module/StancesBehavior.h"
#include "GameLogic/Object/Contain/OpenContainRuntime.h"
#include "GameLogic/Object/ExperienceTracker.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SkirmishAI/AIActuator.h"
#include "GameLogic/SkirmishAI/AIKnowledge.h"
#include "GameLogic/System/ShroudManager.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace facta;

namespace
{
typedef std::vector<GameMessage> Messages;

const char *stateName(ButtonState s)
{
	switch (s)
	{
	case ButtonState::Hidden: return "Hidden";
	case ButtonState::Enabled: return "Enabled";
	case ButtonState::Restricted: return "Restricted";
	case ButtonState::CantAfford: return "CantAfford";
	case ButtonState::NotReady: return "NotReady";
	case ButtonState::Active: return "Active";
	case ButtonState::Purchased: return "Purchased";
	}
	return "?";
}

bool isSelection(const GameMessage &m)
{
	return m.getType() == MSG_CREATE_SELECTED_GROUP || m.getType() == MSG_CREATE_SELECTED_GROUP_NO_SOUND || m.getType() == MSG_DESTROY_SELECTED_GROUP;
}

// what the logic does not read of a message, and where the two differ: the place behind a power aimed at an object (SpellCommands::doSpecialPower, kind 2: {id, target,
// options, source}) and behind a forced attack on one (AICommands::attackObject) is the clicked point for the interface and the target's for the actuator; the object of a
// power aimed at a place (kind 1, castWithGroup) is whatever lies under the pointer for the interface
bool unread(const GameMessage &m, size_t argument)
{
	return (m.getType() == MSG_DO_SPECIAL_POWER_AT_OBJECT && argument == 4) || (m.getType() == MSG_DO_FORCE_ATTACK_OBJECT && argument == 1)
		|| (m.getType() == MSG_DO_SPECIAL_POWER_AT_LOCATION && argument == 2);
}

std::string text(const GameMessage &m)
{
	std::ostringstream out;
	out << GameMessageTypeName(m.getType()) << "[" << m.getPlayerIndex() << "]";
	for (size_t i = 0; i < m.getArgumentCount(); ++i)
	{
		if (unread(m, i))
		{
			out << " (unread)";
			continue;
		}
		const GameMessageArgument &a = *m.getArgument(i);
		out << " ";
		switch (a.type)
		{
		case ARGUMENTDATATYPE_INTEGER: out << a.integer; break;
		case ARGUMENTDATATYPE_REAL: out << std::hexfloat << a.real << std::defaultfloat << "r"; break;
		case ARGUMENTDATATYPE_BOOLEAN: out << (a.boolean ? "yes" : "no"); break;
		case ARGUMENTDATATYPE_OBJECTID: out << "#" << a.objectID; break;
		// the height is the ground's under the point for both: the interface's comes out of the view's ray, so it is compared apart (sameHeights)
		case ARGUMENTDATATYPE_LOCATION: out << std::hexfloat << "(" << a.location.x << "," << a.location.y << ")" << std::defaultfloat; break;
		default: out << "?" << (int)a.type; break;
		}
	}
	return out.str();
}

std::string text(const Messages &all)
{
	std::string out;
	for (const GameMessage &m : all)
	{
		out += (out.empty() ? "" : "; ") + text(m);
	}
	return out.empty() ? "nothing" : out;
}

struct Hands
{
	FactRig r;
	AIKnowledge known;
	Messages out;
	AIActuator::Sink sink;
	// what the buttons are aimed at: hordes and buildings of both sides, a damaged and a rising one of the player's, the flag of an inn nobody has taken, an enemy's wall; and a free place
	Object *enemyHorde = nullptr, *ownHorde = nullptr, *ownBuilding = nullptr, *ownFarm = nullptr, *ownSite = nullptr, *enemyBuilding = nullptr, *flag = nullptr, *inn = nullptr, *enemyWall = nullptr, *ownArchers = nullptr;
	struct Prop
	{
		const char *what;
		Object *Hands::*object;
		std::string name;
		Coord3D place; // about here; where it was put, once it was
		float clear;
		Player *owner;
		ObjectID id;
	};
	std::vector<Prop> props;
	int replaced = 0;
	Coord3D ground{};
	Coord3D under{};    // the ground under the last click
	float ghost = 0.0f; // the facing of the building that hung at the pointer then
	int presses = 0, sent = 0, refused = 0, objects = 0;
	std::map<std::string, int> commands; // how often a command type went out, equal both ways
	std::vector<std::string> wrong, unselectable;

	explicit Hands(const char *faction) : r(hudtest::shared(), faction)
	{
		sink = [this](const GameMessage &m) { out.push_back(m); };
		ShroudManager *shroud = r.logic().shroud();
		REQUIRE(shroud != nullptr);
		shroud->revealMapForPlayerPermanently(r.local()->getPlayerIndex()); // the targets stay in sight wherever they stand
		r.local()->getMoney()->deposit(1000000);
		r.local()->commandPoints().setFromScript(5000, 5000);
	}
	void prop(const char *what, Object *Hands::*object, const std::string &name, float x, float y, float clear, Player *owner)
	{
		props.push_back({ what, object, name, Coord3D{ x, y, 0.0f }, clear, owner, INVALID_ID });
	}
	// the game goes on between the comparisons: a prop that has fallen, or walked off, is put up again
	void setUp()
	{
		bool changed = false;
		for (Prop &p : props)
		{
			Object *o = r.logic().findObjectByID(p.id);
			const bool stands = o && !o->isDestroyed() && !o->isEffectivelyDead();
			if (stands && o->getControllingPlayer() == p.owner && std::hypot(o->getPosition()->x - p.place.x, o->getPosition()->y - p.place.y) < 60.0f)
			{
				continue;
			}
			if (p.id == INVALID_ID)
			{
				p.place = p.object == &Hands::inn ? Coord3D{ flag->getPosition()->x + 120.0f, flag->getPosition()->y, 0.0f } : r.spot(p.place.x, p.place.y, p.clear);
			}
			replaced += p.id != INVALID_ID ? 1 : 0;
			if (stands)
			{
				r.logic().destroyObject(o);
			}
			o = r.make(p.name, p.place, p.owner);
			REQUIRE_MESSAGE(o != nullptr, p.name);
			this->*p.object = o;
			if (std::getenv("ACTUATOR_VERBOSE"))
			{
				std::printf("  prop %s: %s #%u at (%.0f, %.0f), wanted (%.0f, %.0f)\n", p.what, p.name.c_str(), (unsigned)o->getID(), o->getPosition()->x, o->getPosition()->y, p.place.x, p.place.y);
			}
			p.id = o->getID();
			changed = true;
		}
		if (changed)
		{
			r.frames(5);
			for (Object *o : { ownBuilding, ownFarm })
			{
				ActiveBody &hurt = dynamic_cast<ActiveBody &>(*o->getBodyModule());
				if (!(hurt.getHealth() < hurt.getMaxHealth()))
				{
					hurt.internalChangeHealth(-50.0f); // something to repair
				}
			}
			ownSite->setStatus((unsigned)ObjectTemplateInfoBuilder::objectStatusIndex("UNDER_CONSTRUCTION"), true); // nobody works on it
		}
	}
	AIActuator hands() { return AIActuator(r.logic(), *r.local(), known, sink); }
	void look() { known.update(r.logic(), *r.local()); }

	// client frames without a logic frame: what the interface sends stays in the command list
	void client(int n = 1)
	{
		for (int i = 0; i < n; ++i)
		{
			r.hud->update(0.1);
		}
	}
	Messages fromInterface()
	{
		client();
		Messages all;
		for (const GameMessage &m : r.rig.game->commands().messages())
		{
			if (!isSelection(m))
			{
				all.push_back(m);
			}
		}
		r.rig.game->commands().reset();
		return all;
	}
	Messages fromActuator()
	{
		Messages all;
		for (const GameMessage &m : out)
		{
			if (!isSelection(m))
			{
				all.push_back(m);
			}
		}
		out.clear();
		return all;
	}
	void forget()
	{
		r.hud->input().ui().placeBuildAvailable(std::string(), INVALID_ID);
		r.hud->input().ui().setGUICommand(nullptr);
		(void)fromInterface();
		out.clear();
	}
	bool waiting() { return r.hud->input().ui().getGUICommand() != nullptr || r.hud->input().ui().isPlacing(); }

	void click(const Coord3D &p, HudInput::Button button, int keys = 0)
	{
		r.rig.lookAt(p);
		client(2);
		const ICoord2D s = r.rig.screenOf(p);
		r.hud->mouseMove(s.x, s.y, keys);
		client(3); // the ghost of a building is judged on every other client frame
		REQUIRE(r.rig.view.screenToTerrain(s, r.logic(), under));
		ghost = r.hud->input().ui().placeAngle();
		r.rig.timeMs += 300;
		r.hud->mouseButton(button, true, s.x, s.y, keys, r.rig.timeMs);
		r.rig.timeMs += 40;
		r.hud->mouseButton(button, false, s.x, s.y, keys, r.rig.timeMs);
		r.rig.timeMs += 300;
	}

	// the first arguments of their kind: what the interface's click came to
	static const Coord3D *placeOf(const Messages &all)
	{
		for (const GameMessage &m : all)
		{
			const bool span = m.getType() == MSG_WALL_HUB_CONSTRUCT_SPAN; // from the hub, to the click
			for (size_t i = span ? 2 : 0; i < m.getArgumentCount(); ++i)
			{
				if (m.getArgument(i)->type == ARGUMENTDATATYPE_LOCATION)
				{
					return &m.getArgument(i)->location;
				}
			}
		}
		return nullptr;
	}
	static float angleOf(const Messages &all)
	{
		for (const GameMessage &m : all)
		{
			for (size_t i = 0; i < m.getArgumentCount(); ++i)
			{
				if (m.getArgument(i)->type == ARGUMENTDATATYPE_REAL)
				{
					return m.getArgument(i)->real;
				}
			}
		}
		return 0.0f;
	}
	static bool sameHeights(const Messages &a, const Messages &b)
	{
		for (size_t m = 0; m < std::min(a.size(), b.size()); ++m)
		{
			for (size_t i = 0; i < std::min(a[m].getArgumentCount(), b[m].getArgumentCount()); ++i)
			{
				const GameMessageArgument &x = *a[m].getArgument(i), &y = *b[m].getArgument(i);
				if (!unread(a[m], i) && x.type == ARGUMENTDATATYPE_LOCATION && y.type == ARGUMENTDATATYPE_LOCATION
					&& std::fabs(x.location.z - y.location.z) > 1.0f) // tolerance: the view's ray meets the terrain's triangles, the logic reads the height at the point
				{
					return false;
				}
			}
		}
		return true;
	}

	void compare(const std::string &what, const Messages &ui, AIActuator::Result result)
	{
		const Messages ai = fromActuator();
		++presses;
		const bool same = text(ui) == text(ai) && sameHeights(ui, ai) && (result == AIActuator::Result::Sent) == !ui.empty();
		if (same && !ui.empty())
		{
			++sent;
			for (const GameMessage &m : ui)
			{
				++commands[GameMessageTypeName(m.getType())];
			}
		}
		refused += same && ui.empty() ? 1 : 0;
		if (!same || std::getenv("ACTUATOR_VERBOSE"))
		{
			const std::string line = what + ": the interface sends " + text(ui) + ", the actuator says " + AIActuator::name(result) + " and sends " + text(ai);
			if (!same)
			{
				wrong.push_back(line);
			}
			std::printf("%s %s\n", same ? "  ok   " : "  WRONG", line.c_str());
		}
	}
};
} // namespace

namespace
{
// the bar's pages: the buttons of the first one and of every one a button opens, by slot, with the way there
struct Shown
{
	ControlBarButton button;
	std::vector<int> way; // the slots of the paging buttons
};

const ControlBarButton *atSlot(FactRig &r, int slot, std::vector<ControlBarButton> &keep)
{
	keep = r.shown();
	for (const ControlBarButton &b : keep)
	{
		if (b.slot == slot && b.button)
		{
			return &b;
		}
	}
	return nullptr;
}

bool openPage(Hands &h, const std::vector<int> &way)
{
	std::vector<ControlBarButton> keep;
	for (int i = 0; i < 8 && h.r.bar().visibleRangeStart() != 0; ++i)
	{
		const ControlBarButton *back = nullptr;
		keep = h.r.shown();
		for (const ControlBarButton &b : keep)
		{
			back = b.button && b.button->m_command == GUI_COMMAND_POP_VISIBLE_COMMAND_RANGE ? &b : back;
		}
		if (!back)
		{
			return false;
		}
		h.r.bar().pressButton(back->slot, back->inPalantir);
		h.client();
	}
	for (const int slot : way)
	{
		const ControlBarButton *b = atSlot(h.r, slot, keep);
		if (!b || !h.r.bar().pressButton(b->slot, b->inPalantir))
		{
			return false;
		}
		h.client();
	}
	return true;
}

std::map<int, Shown> everyPage(Hands &h)
{
	std::map<int, Shown> all;
	std::set<std::pair<int, int>> opened;
	std::vector<std::vector<int>> ways{ {} };
	while (!ways.empty())
	{
		const std::vector<int> way = ways.back();
		ways.pop_back();
		REQUIRE(openPage(h, way));
		for (const ControlBarButton &b : h.r.shown())
		{
			if (!b.button || b.state == ButtonState::Hidden)
			{
				continue;
			}
			all.emplace(b.slot, Shown{ b, way });
			if (b.button->m_command == GUI_COMMAND_PUSH_VISIBLE_COMMAND_RANGE && opened.emplace(b.button->m_commandRangeStart, b.button->m_commandRangeCount).second)
			{
				std::vector<int> next = way;
				next.push_back(b.slot);
				ways.push_back(next);
			}
		}
	}
	REQUIRE(openPage(h, {}));
	return all;
}

bool paging(const CommandButton &b)
{
	return b.m_command == GUI_COMMAND_PUSH_VISIBLE_COMMAND_RANGE || b.m_command == GUI_COMMAND_POP_VISIBLE_COMMAND_RANGE;
}

typedef std::set<std::string> Pressed;

// `pressed`: the buttons an earlier round has pressed in the state they are still in
void compareButtons(Hands &h, Object &source, Pressed &pressed)
{
	const std::string name = source.getTemplate()->getName();
	const ObjectID id = source.getID();
	h.forget();
	const std::map<int, Shown> ui = everyPage(h);
	std::map<int, AIActuator::Button> ai;
	for (const AIActuator::Button &b : h.hands().buttons(id))
	{
		ai[b.slot] = b;
	}
	for (const auto &[slot, s] : ui)
	{
		const auto found = ai.find(slot);
		const std::string shown = name + " slot " + std::to_string(slot) + " " + s.button.button->m_name + " " + stateName(s.button.state);
		if (found == ai.end() || found->second.button != s.button.button || found->second.state != s.button.state || found->second.hero != s.button.reviveIndex)
		{
			h.wrong.push_back(shown + ", for the actuator " + (found == ai.end() ? "no button" : found->second.button->m_name + " " + stateName(found->second.state)));
			std::printf("  WRONG %s\n", h.wrong.back().c_str());
		}
	}
	for (const auto &[slot, b] : ai)
	{
		if (!ui.count(slot))
		{
			h.wrong.push_back(name + " slot " + std::to_string(slot) + ": the actuator offers " + b.button->m_name + ", the bar does not show it");
			std::printf("  WRONG %s\n", h.wrong.back().c_str());
		}
	}
	struct Aim
	{
		const char *name;
		Object *object;
	};
	std::vector<Aim> aims{ { "the ground", nullptr } };
	for (const Hands::Prop &p : h.props)
	{
		aims.push_back({ p.what, h.*p.object });
	}
	for (const auto &[slot, s] : ui)
	{
		const CommandButton &b = *s.button.button;
		if (paging(b) || !pressed.insert(std::to_string(slot) + b.m_name + stateName(s.button.state)).second)
		{
			continue;
		}
		const std::string what = name + " " + b.m_name + " (" + GUICommandName(b.m_command) + ", " + stateName(s.button.state) + ")";
		auto press = [&]() {
			h.forget();
			h.r.hud->input().ui().mirrorSelection({ id });
			h.client();
			std::vector<ControlBarButton> keep;
			const ControlBarButton *shown = openPage(h, s.way) ? atSlot(h.r, slot, keep) : nullptr;
			REQUIRE_MESSAGE(shown != nullptr, what);
			h.r.bar().pressButton(shown->slot, shown->inPalantir);
		};
		press();
		if (!h.waiting())
		{
			const Messages sent = h.fromInterface();
			const AIActuator::Result result = h.hands().press({ id }, slot);
			if (!sent.empty() && h.out.empty()
				&& ((s.button.state == ButtonState::Purchased && result == AIActuator::Result::NotNow) || (b.m_command == GUI_COMMAND_SET_STANCE && !StancesBehavior::of(source))))
			{
				continue; // the interface sends what the logic makes nothing of: an upgrade it has already, a stance for an object without stances
			}
			h.compare(what, sent, result);
			continue;
		}
		CHECK_MESSAGE(h.hands().press({ id }, slot) != AIActuator::Result::Sent, what << " waits for a target");
		h.out.clear();
		for (const Aim &aim : aims)
		{
			press();
			if (!h.waiting())
			{
				continue;
			}
			h.click(aim.object ? FactRig::clickPoint(*aim.object) : h.ground, HudInput::Button::Left);
			const Messages sent = h.fromInterface();
			const Coord3D *hit = Hands::placeOf(sent);
			AIActuator::Target target;
			target.object = aim.object ? aim.object->getID() : (ObjectID)INVALID_ID;
			target.hasPlace = true;
			target.place = hit ? *hit : h.under;
			target.angle = hit ? Hands::angleOf(sent) : h.ghost;
			h.compare(what + " at " + aim.name, sent, h.hands().press({ id }, slot, target));
		}
	}
	h.forget();
}

// the highest level, and every upgrade its buttons ask for
void unlock(Hands &h, Object &source)
{
	if (ExperienceTracker *experience = source.getExperienceTracker())
	{
		experience->gainLevels(20, false);
	}
	for (const AIActuator::Button &b : h.hands().buttons(source.getID()))
	{
		for (const std::string &name : b.button->m_neededUpgrade)
		{
			const UpgradeTemplate *u = TheUpgradeCenter->findUpgrade(name);
			REQUIRE_MESSAGE(u != nullptr, name);
			if (u->getUpgradeType() == UPGRADE_TYPE_PLAYER)
			{
				h.r.local()->addCompletedUpgrade(name);
			}
			else
			{
				source.giveUpgrade(u);
			}
		}
	}
}

const CommandButton *attackMoveButton(Hands &h, const std::vector<ObjectID> &units)
{
	for (const ObjectID id : units)
	{
		for (const AIActuator::Button &b : h.hands().buttons(id))
		{
			if (b.button->m_command == GUI_COMMAND_ATTACK_MOVE && b.state == ButtonState::Enabled)
			{
				return b.button;
			}
		}
	}
	return nullptr;
}

// the orders given with the mouse on the world alone
void compareClicks(Hands &h, Object &source)
{
	typedef AIActuator::Move Move;
	const std::string name = source.getTemplate()->getName();
	const ObjectID id = source.getID();
	InGameUI &ui = h.r.hud->input().ui();
	const HudInput::Button order = h.r.hud->input().commandTranslator().useAlternateMouse() ? HudInput::Button::Right : HudInput::Button::Left;
	auto click = [&](const Coord3D &at) {
		h.forget();
		ui.mirrorSelection({ id });
		h.client();
		return at;
	};
	auto placeOr = [](const Messages &sent, const Coord3D &other) {
		const Coord3D *hit = Hands::placeOf(sent);
		return hit ? *hit : other;
	};
	const bool moves = source.getAIUpdateInterface() && !source.getAIUpdateInterface()->isImmobile();
	if (source.getProductionUpdate() && !moves)
	{
		h.click(click(h.ground), order);
		const Messages sent = h.fromInterface();
		const Coord3D at = placeOr(sent, h.ground);
		if (!sent.empty() && sent.front().getType() == MSG_SET_RALLY_POINT)
		{
			h.compare(name + ": a click on the ground", sent, h.hands().rally(id, at.x, at.y));
		}
	}
	if (!moves)
	{
		return;
	}
	const std::pair<const char *, Move> ways[] = { { "a click on the ground", Move::Normal }, { "force-move", Move::Force }, { "a waypoint", Move::Waypoint } };
	for (const auto &[what, how] : ways)
	{
		const Coord3D aim = click(h.ground);
		ui.setForceMoveToMode(how == Move::Force);
		ui.setWaypointMode(how == Move::Waypoint);
		h.click(aim, order);
		const Messages sent = h.fromInterface();
		ui.setForceMoveToMode(false);
		ui.setWaypointMode(false);
		const Coord3D at = placeOr(sent, h.ground);
		h.compare(name + ": " + what, sent, h.hands().move({ id }, at.x, at.y, how));
	}
	// attack-move is a button (compareButtons presses it): without one there is none
	const AIActuator::Result march = h.hands().move({ id }, h.ground.x, h.ground.y, Move::Attack);
	CHECK_MESSAGE(march == (attackMoveButton(h, { id }) ? AIActuator::Result::Sent : AIActuator::Result::NotOffered), name);
	h.out.clear();
	// a click on an object is one of these, or a move, or nothing: the verb of the message the interface sent goes out alike, every other one is refused
	for (const Hands::Prop &prop : h.props)
	{
		const std::string what = prop.what;
		Object *target = h.*prop.object;
		h.click(click(FactRig::clickPoint(*target)), order);
		const Messages sent = h.fromInterface();
		const int type = sent.empty() ? 0 : sent.front().getType();
		const ObjectID at = target->getID();
		auto verb = [&](const char *of, bool mine, auto &&give) {
			const AIActuator::Result result = give();
			if (mine)
			{
				h.compare(name + ": a click on " + what, sent, result);
				return;
			}
			if (result == AIActuator::Result::Sent)
			{
				h.wrong.push_back(name + ": a click on " + what + " sends " + text(sent) + ", the actuator would " + of + " it: " + text(h.fromActuator()));
				std::printf("  WRONG %s\n", h.wrong.back().c_str());
			}
			h.out.clear();
		};
		verb("attack", type == MSG_DO_ATTACK_OBJECT, [&] { return h.hands().attack({ id }, at); });
		verb("enter", type == MSG_ENTER, [&] { return h.hands().enter({ id }, at); });
		verb("work on", type == MSG_DO_REPAIR || type == MSG_RESUME_CONSTRUCTION, [&] { return h.hands().work({ id }, at); });
		const bool siege = target == h.enemyWall; // both are a power at an object
		verb("capture", type == MSG_DO_SPECIAL_POWER_AT_OBJECT && !siege, [&] { return h.hands().capture({ id }, at); });
		verb("put its ladder to", type == MSG_DO_SPECIAL_POWER_AT_OBJECT && siege, [&] { return h.hands().deploySiege({ id }, at); });
		h.commands["(clicks: " + what + ")"] += type != 0 && type != MSG_DO_MOVETO ? 1 : 0;
	}
	// Ctrl: force attack, on the ground, a friend and an enemy
	const std::pair<const char *, Object *> forced[] = { { "the ground", nullptr }, { "an own horde", h.ownHorde }, { "an enemy horde", h.enemyHorde } };
	for (const auto &[what, target] : forced)
	{
		const Coord3D aim = click(target ? FactRig::clickPoint(*target) : h.ground);
		ui.setForceAttackMode(true);
		h.click(aim, order);
		const Messages sent = h.fromInterface();
		ui.setForceAttackMode(false);
		AIActuator::Target to = AIActuator::Target::at(placeOr(sent, h.ground).x, placeOr(sent, h.ground).y);
		if (target)
		{
			to = AIActuator::Target::of(target->getID());
		}
		h.compare(name + ": force attack on " + what, sent, h.hands().forceAttack({ id }, to));
	}
	h.forget();
}

// a key: what the translators make of it
Messages key(Hands &h, const std::vector<ObjectID> &selected, int meta)
{
	h.forget();
	h.r.hud->input().ui().mirrorSelection(selected);
	h.client();
	h.r.hud->input().stream().append(meta);
	return h.fromInterface();
}

// what the logic would find to cancel: the interface sends the cancel of an upgrade or a hero that is not queued too, the actuator says so instead
bool queued(FactRig &r, Object &source, const ControlBarButton &b)
{
	const ProductionUpdateInterface *queue = source.getProductionUpdate();
	const UpgradeTemplate *upgrade = TheUpgradeCenter && !b.button->m_upgradeName.empty() ? TheUpgradeCenter->findUpgrade(b.button->m_upgradeName) : nullptr;
	for (const ProductionEntry *e = queue ? queue->firstProduction() : nullptr; e; e = queue->nextProduction(e))
	{
		if (upgrade && e->type == PRODUCTION_UPGRADE && e->upgradeToResearch == upgrade)
		{
			return true;
		}
	}
	const HeroRecord *hero = b.reviveIndex >= 0 ? r.local()->heroes().at(b.reviveIndex) : nullptr;
	return b.button->m_command == GUI_COMMAND_UNIT_BUILD ? b.queued > 0 : hero && hero->startFrame != -1;
}

// the right clicks on the bar: an ability cast by itself, a queued unit or upgrade taken back
void compareRightClicks(Hands &h, Object &source)
{
	const std::string name = source.getTemplate()->getName();
	const ObjectID id = source.getID();
	h.forget();
	h.r.hud->input().ui().mirrorSelection({ id });
	h.client();
	for (const auto &[slot, s] : everyPage(h))
	{
		const CommandButton &b = *s.button.button;
		if (paging(b))
		{
			continue;
		}
		const bool ability = b.m_command == GUI_COMMAND_SPECIAL_POWER || b.m_command == GUI_COMMAND_FIRE_WEAPON;
		for (const bool shift : { false, true })
		{
			h.forget();
			std::vector<ControlBarButton> keep;
			const ControlBarButton *shown = openPage(h, s.way) ? atSlot(h.r, slot, keep) : nullptr;
			REQUIRE_MESSAGE(shown != nullptr, name << " " << b.m_name);
			h.r.bar().rightPressButton(shown->slot, shown->inPalantir, shift);
			const Messages sent = h.fromInterface();
			const AIActuator::Result result = ability ? h.hands().autoAbility(id, slot) : h.hands().cancelQueued(id, slot, shift);
			if (!ability && !sent.empty() && !queued(h.r, source, *shown))
			{
				if (result != AIActuator::Result::NotNow || !h.out.empty())
				{
					h.wrong.push_back(name + ": the right click on " + b.m_name + " with nothing queued: the actuator says " + AIActuator::name(result));
					std::printf("  WRONG %s\n", h.wrong.back().c_str());
				}
				h.out.clear();
				continue;
			}
			h.compare(name + ": the " + (shift ? "Shift + " : "") + "right click on " + b.m_name, sent, result);
		}
	}
	h.forget();
}

// the keys and the drag, for one object or several
void compareUnits(Hands &h, const std::string &name, const std::vector<ObjectID> &units)
{
	typedef AIActuator::Result Result;
	const Messages stopped = key(h, units, CMSG_META_STOP);
	h.compare(name + ": stop", stopped, h.hands().stop(units));
	bool any = false;
	for (const ObjectID id : units)
	{
		any = any || StancesBehavior::of(*h.r.logic().findObjectByID(id)) != nullptr;
	}
	for (const int stance : { 1, 2, 3 })
	{
		h.forget();
		h.r.hud->input().ui().mirrorSelection(units);
		h.client();
		h.r.bar().sendChangeStance(stance);
		const Messages sent = h.fromInterface();
		const Result result = h.hands().setStance(units, stance);
		if (any)
		{
			h.compare(name + ": stance " + std::to_string(stance), sent, result);
		}
		else
		{
			CHECK_MESSAGE(result == Result::NotOffered, name); // the interface has no stance button to press for it
			CHECK_MESSAGE(h.out.empty(), name);
		}
	}
	// the two-button drag: from the ground, 200 to the right and 50 up; with the attack-move button pressed before it if there is one
	const CommandButton *march = attackMoveButton(h, units);
	for (const bool attack : { false, true })
	{
		if (attack && !march)
		{
			CHECK_MESSAGE(h.hands().formation(units, h.ground.x, h.ground.y, 0.0f, 200.0f, true) == Result::NotOffered, name);
			continue;
		}
		h.forget();
		InGameUI &ui = h.r.hud->input().ui();
		ui.mirrorSelection(units);
		h.r.rig.lookAt(h.ground);
		h.client(2);
		const ICoord2D from = h.r.rig.screenOf(h.ground), to = h.r.rig.screenOf(Coord3D{ h.ground.x + 200.0f, h.ground.y + 50.0f, h.ground.z });
		FormationPlacement &drag = h.r.hud->input().formationPlacement();
		const bool started = drag.begin(from);
		float facing = 0.0f, length = 0.0f;
		Coord3D anchor = h.ground;
		if (started)
		{
			drag.aim(to);
			facing = ui.formationAngle;
			length = ui.formationDragLength;
			anchor = ui.formationAnchor;
			ui.setGUICommand(attack ? march : nullptr);
			drag.commit();
		}
		const Messages sent = h.fromInterface();
		h.compare(name + (attack ? ": a drag that attacks" : ": a drag"), sent, h.hands().formation(units, anchor.x, anchor.y, facing, length, attack));
	}
	h.forget();
}

// several at once: a horde, a hero and whoever else the faction has
void compareGroup(Hands &h, const std::vector<ObjectID> &units)
{
	InGameUI &ui = h.r.hud->input().ui();
	const HudInput::Button order = h.r.hud->input().commandTranslator().useAlternateMouse() ? HudInput::Button::Right : HudInput::Button::Left;
	compareUnits(h, "a group", units);
	const std::pair<const char *, Coord3D> aims[] = { { "the ground", h.ground }, { "an enemy horde", FactRig::clickPoint(*h.enemyHorde) } };
	for (const auto &[what, aim] : aims)
	{
		h.forget();
		ui.mirrorSelection(units);
		h.client();
		h.click(aim, order);
		const Messages sent = h.fromInterface();
		const Coord3D at = Hands::placeOf(sent) ? *Hands::placeOf(sent) : aim;
		h.compare(std::string("a group: a click on ") + what, sent, what == aims[0].first ? h.hands().move(units, at.x, at.y) : h.hands().attack(units, h.enemyHorde->getID()));
	}
	// they are selected together before the order goes out: exactly these, in this order
	h.r.local()->selection().clear();
	h.out.clear();
	REQUIRE(h.hands().stop(units) == AIActuator::Result::Sent);
	REQUIRE(h.out.size() == 2);
	std::string expected = std::string(GameMessageTypeName(MSG_CREATE_SELECTED_GROUP_NO_SOUND)) + "[" + std::to_string(h.r.local()->getPlayerIndex()) + "] yes";
	for (const ObjectID id : units)
	{
		expected += " #" + std::to_string(id);
	}
	CHECK(text(h.out.front()) == expected);
	h.forget();
}

// a building with two units and an upgrade in its queue: taking them back
void compareQueue(Hands &h)
{
	FactRig &r = h.r;
	REQUIRE(r.select(h.ownBuilding));
	h.look();
	int units = 0, upgrades = 0;
	for (const AIActuator::Button &b : h.hands().buttons(h.ownBuilding->getID()))
	{
		int &count = b.button->m_command == GUI_COMMAND_UNIT_BUILD ? units : upgrades;
		const bool wanted = (b.button->m_command == GUI_COMMAND_UNIT_BUILD && units < 1) || (b.button->m_command == GUI_COMMAND_OBJECT_UPGRADE && upgrades < 1);
		for (int i = 0; wanted && i < (b.button->m_command == GUI_COMMAND_UNIT_BUILD ? 2 : 1); ++i)
		{
			if (h.hands().press({ h.ownBuilding->getID() }, b.slot) == AIActuator::Result::Sent)
			{
				count += i == 0 ? 1 : 0;
			}
			for (const GameMessage &m : h.fromActuator())
			{
				r.rig.game->commands().append(m); // for real this time
			}
			r.frames(1);
		}
	}
	REQUIRE(units == 1);
	const int before = h.commands["MSG_CANCEL_UNIT_CREATE"];
	compareRightClicks(h, *h.ownBuilding);
	CHECK(h.commands["MSG_CANCEL_UNIT_CREATE"] == before + 2); // the click and the Shift + click on the queued unit
	CHECK((upgrades == 0 || h.commands["MSG_CANCEL_UPGRADE"] >= 2)); // tolerance: a factory whose first level has no upgrade button queues none
}

// a horde inside a building or a siege tower: out by its own button, and everybody out
void compareRiders(Hands &h, Object &container)
{
	FactRig &r = h.r;
	const std::string name = container.getTemplate()->getName();
	Object *rider = GarrisonRules::canEnterObject(*h.ownHorde, &container, CMD_FROM_PLAYER, 0, false) ? h.ownHorde : h.ownArchers;
	if (!GarrisonRules::canEnterObject(*rider, &container, CMD_FROM_PLAYER, 0, false) || !rider->getAIUpdateInterface()->aiEnter(&container, CMD_FROM_SCRIPT))
	{
		return;
	}
	const ObjectID riderId = rider->getID();
	for (int i = 0; i < 900 && (rider = r.logic().findObjectByID(riderId)) != nullptr && rider->getContainedBy() != &container; ++i)
	{
		r.frames(1);
	}
	if (!rider || rider->getContainedBy() != &container)
	{
		return; // a citadel takes hordes in and gives money for them
	}
	r.frames(20);
	REQUIRE(r.select(&container));
	h.look();
	const ObjectID id = container.getID();
	int out = 0;
	for (const ControlBarButton &b : r.shown())
	{
		if (b.button && b.button->m_command == GUI_COMMAND_EXIT_CONTAINER && b.rider != INVALID_ID)
		{
			h.forget();
			h.r.bar().pressButton(b.slot, b.inPalantir);
			const Messages sent = h.fromInterface();
			h.compare(name + ": the rider's button", sent, h.hands().exit(b.rider, id));
			++out;
		}
		if (b.button && b.button->m_command == GUI_COMMAND_EVACUATE)
		{
			h.forget();
			h.r.bar().pressButton(b.slot, b.inPalantir);
			const Messages sent = h.fromInterface();
			h.compare(name + ": everybody out", sent, h.hands().evacuate(id));
			++out;
		}
	}
	h.commands["(containers with a rider)"] += out > 0 ? 1 : 0;
	h.forget();
	// out before the building goes: nobody has finished it, so a tunnel is in no network and would leave its riders behind
	container.getContain()->removeFromContain(r.logic().findObjectByID(riderId));
	r.frames(5);
}

// the powers: the store and the book, every one of them
void comparePowers(Hands &h, const char *faction)
{
	typedef AIActuator::Result Result;
	FactRig &r = h.r;
	const PlayerTemplate *pt = r.local()->getPlayerTemplate();
	if (!SpecialPowerModules::findSpellBookObject(r.logic(), *r.local()))
	{
		r.make(pt->m_spellBookMp, r.spot(800.0f, 800.0f, 50.0f));
		r.frames(2);
	}
	auto store = [&](SpellStoreModel &model) {
		std::string error;
		REQUIRE_MESSAGE(model.open(*TheCommandStore, r.logic(), *r.local(), &error), error);
	};
	// bought one by one: with the points of the start, then with plenty
	bool rich = false;
	for (int round = 0; round < 40; ++round)
	{
		SpellStoreModel model;
		store(model);
		const std::vector<AIActuator::Science> mine = h.hands().sciences();
		REQUIRE(mine.size() == model.buttons().size());
		int buy = -1;
		for (size_t i = 0; i < mine.size(); ++i)
		{
			const SpellStoreModel::Button &b = model.buttons()[i];
			INFO(faction << " " << b.scienceName);
			CHECK(mine[i].slot == b.index);
			CHECK(mine[i].science == b.science);
			CHECK(mine[i].cost == b.cost);
			CHECK(mine[i].owned == (b.state == SpellStoreModel::STATE_PURCHASED));
			CHECK(mine[i].available == (b.state == SpellStoreModel::STATE_AVAILABLE));
			SpellStoreModel one;
			store(one);
			const bool clicked = one.click(b.index);
			const Messages sent = one.close();
			h.compare(std::string(faction) + " store: " + b.scienceName, sent, h.hands().buyScience(b.index));
			buy = clicked ? b.index : buy;
		}
		if (buy < 0)
		{
			if (rich)
			{
				break;
			}
			rich = true;
			r.local()->science().addSciencePurchasePoints(500);
			continue;
		}
		REQUIRE(h.hands().buyScience(buy) == Result::Sent);
		for (const GameMessage &m : h.fromActuator())
		{
			r.rig.game->commands().append(m);
		}
		r.frames(2);
	}
	// the book: at once (still charging), and when everything is ready
	int owned = 0;
	for (const bool ready : { false, true })
	{
		if (ready)
		{
			Object *book = SpecialPowerModules::findSpellBookObject(r.logic(), *r.local());
			for (const AIActuator::Spell &s : h.hands().spells())
			{
				if (SpecialPowerModuleInterface *module = s.owned ? SpecialPowerModules::findModule(*book, s.power) : nullptr)
				{
					module->setReadyFrame(r.logic().getFrame());
				}
			}
			r.frames(2);
			h.look();
		}
		InGameSpellBookModel model;
		REQUIRE(model.refresh(*TheCommandStore, r.logic(), *r.local()));
		const std::vector<AIActuator::Spell> mine = h.hands().spells();
		REQUIRE(mine.size() == model.buttons().size());
		for (size_t i = 0; i < mine.size(); ++i)
		{
			const InGameSpellBookModel::Button &b = model.buttons()[i];
			INFO(faction << " " << b.button->m_name);
			CHECK(mine[i].slot == b.index);
			CHECK(mine[i].power == b.power);
			CHECK(mine[i].owned == b.owned);
			CHECK(mine[i].needsPlace == b.needsPosition);
			CHECK(mine[i].ready == (b.owned && b.usable && b.ready));
			owned += ready && b.owned ? 1 : 0;
			for (const Coord3D &at : { h.ground, *h.enemyHorde->getPosition(), *h.ownBuilding->getPosition() })
			{
				InGameSpellBookModel one;
				REQUIRE(one.refresh(*TheCommandStore, r.logic(), *r.local()));
				Messages sent;
				one.press((int)i, r.local()->getPlayerIndex(), sent);
				if (one.targeting() && one.targetValid(r.logic(), at))
				{
					one.clickWorld(at, r.local()->getPlayerIndex(), sent);
				}
				h.compare(std::string(faction) + " book: " + b.button->m_name + (ready ? "" : " (charging)"), sent, h.hands().castSpell(b.index, AIActuator::Target::at(at.x, at.y)));
			}
		}
	}
	h.commands["(powers owned)"] = owned;
	CHECK(owned == (int)h.hands().spells().size()); // the whole tree was bought
}

bool templateIs(FactRig &r, const std::string &name, const char *kind)
{
	const ThingTemplate *tt = r.logic().things().findTemplate(name);
	REQUIRE_MESSAGE(tt != nullptr, name);
	return MaskTest(r.logic().templateInfo(tt->getFinalOverride()).kindOf, (unsigned)ObjectTemplateInfoBuilder::kindOfIndex(kind));
}

void everyObjectOf(const char *faction)
{
	if (!hudtest::haveWorld("the commander's hands") || (std::getenv("ACTUATOR_ONLY") && std::string(std::getenv("ACTUATOR_ONLY")) != faction))
	{
		return;
	}
	Hands h(faction);
	FactRig &r = h.r;
	r.frames(3);
	const std::vector<std::string> names = reachableTemplates(r);
	const Coord3D stage = r.spot(1200.0f, 1200.0f, 150.0f);
	h.ground = r.spot(stage.x + 400.0f, stage.y, 120.0f);
	// the faction's first horde, its first building that trains a unit and has an upgrade, and its first building that takes nobody in
	std::string horde, archers, factory, farm;
	for (const std::string &name : names)
	{
		if (horde.empty() && templateIs(r, name, "HORDE"))
		{
			horde = name;
		}
		if (archers.empty() && templateIs(r, name, "HORDE") && templateIs(r, name, "ARCHER"))
		{
			archers = name;
		}
		if ((!factory.empty() && !farm.empty()) || !templateIs(r, name, "STRUCTURE") || templateIs(r, name, "CASTLE_KEEP") || templateIs(r, name, "BASE_FOUNDATION"))
		{
			continue;
		}
		Object *o = r.make(name, r.spot(stage.x, stage.y, 100.0f));
		const ObjectID id = o->getID();
		r.frames(3);
		if ((o = r.logic().findObjectByID(id)) == nullptr)
		{
			continue;
		}
		bool trains = false, upgrades = false;
		for (const AIActuator::Button &b : h.hands().buttons(id))
		{
			trains = trains || (b.button->m_command == GUI_COMMAND_UNIT_BUILD && b.state == ButtonState::Enabled);
			upgrades = upgrades || (b.button->m_command == GUI_COMMAND_OBJECT_UPGRADE && b.state == ButtonState::Enabled);
		}
		if (factory.empty() && trains && upgrades)
		{
			factory = name;
		}
		if (farm.empty() && !o->getContain() && o->getBodyModule() && !h.hands().buttons(id).empty())
		{
			farm = name;
		}
		r.logic().destroyObject(o);
		r.frames(1);
	}
	REQUIRE(!horde.empty());
	REQUIRE(!archers.empty());
	REQUIRE(!factory.empty());
	REQUIRE(!farm.empty());
	Player *mine = r.local(), *enemy = r.enemy(), *nobody = r.rig.game->players().getNeutralPlayer();
	h.prop("an enemy horde", &Hands::enemyHorde, "MordorFighterHorde", stage.x, stage.y + 1000.0f, 100.0f, enemy);
	h.prop("an own horde", &Hands::ownHorde, horde, stage.x + 1000.0f, stage.y, 100.0f, mine);
	h.prop("own archers", &Hands::ownArchers, archers, stage.x + 1000.0f, stage.y - 400.0f, 100.0f, mine);
	h.prop("an own building", &Hands::ownBuilding, factory, stage.x + 1000.0f, stage.y + 1000.0f, 150.0f, mine);
	h.prop("an own farm", &Hands::ownFarm, farm, stage.x - 600.0f, stage.y + 1000.0f, 150.0f, mine);
	h.prop("an own site", &Hands::ownSite, farm, stage.x - 600.0f, stage.y + 400.0f, 150.0f, mine);
	h.prop("an enemy building", &Hands::enemyBuilding, farm, stage.x + 500.0f, stage.y + 1500.0f, 150.0f, enemy);
	h.prop("a flag", &Hands::flag, "CaptureFlag", stage.x + 1500.0f, stage.y + 500.0f, 100.0f, nobody);
	h.prop("an inn", &Hands::inn, "Inn", 0.0f, 0.0f, 0.0f, nobody); // next to the flag: the two belong together
	h.prop("an enemy wall", &Hands::enemyWall, "MenWallSegmentSmall", stage.x + 1500.0f, stage.y + 1300.0f, 150.0f, enemy);
	int ridden = 0;
	for (const std::string &name : names)
	{
		if (std::getenv("ACTUATOR_OBJECT") && name != std::getenv("ACTUATOR_OBJECT"))
		{
			continue;
		}
		h.setUp();
		Object *o = r.make(name, r.spot(stage.x, stage.y, 100.0f));
		const ObjectID id = o->getID();
		r.frames(5);
		o = r.logic().findObjectByID(id);
		if (!o || !r.select(o))
		{
			h.unselectable.push_back(name);
		}
		else
		{
			++h.objects;
			h.look();
			Pressed pressed;
			compareButtons(h, *o, pressed);
			unlock(h, *o);
			r.frames(3);
			o = r.logic().findObjectByID(id);
			REQUIRE_MESSAGE(o != nullptr, name);
			h.look();
			compareButtons(h, *o, pressed);
			compareRightClicks(h, *o);
			compareClicks(h, *o);
			if (o->getAIUpdateInterface() && !o->getAIUpdateInterface()->isImmobile())
			{
				compareUnits(h, name, { id });
			}
			else
			{
				const Messages sold = key(h, { id }, CMSG_META_SELL);
				h.compare(name + ": the sell key", sold, h.hands().sell(id));
			}
			if (ridden < 3 && o->getContain() && !o->getContain()->getHordeContainInterface())
			{
				const int before = h.commands["(containers with a rider)"];
				compareRiders(h, *o);
				ridden += h.commands["(containers with a rider)"] - before;
			}
		}
		if (o)
		{
			r.logic().destroyObject(o);
		}
		r.frames(2);
	}
	if (!std::getenv("ACTUATOR_OBJECT"))
	{
		h.setUp();
		std::vector<ObjectID> group;
		for (const char *kind : { "HORDE", "HERO", "SIEGEENGINE", "DOZER" }) // the first one of each kind, side by side
		{
			for (const std::string &name : names)
			{
				if (templateIs(r, name, kind) && !templateIs(r, name, "STRUCTURE") && std::find(h.unselectable.begin(), h.unselectable.end(), name) == h.unselectable.end())
				{
					group.push_back(r.make(name, r.spot(stage.x + 100.0f * (float)group.size(), stage.y, 60.0f))->getID());
					break;
				}
			}
		}
		r.frames(5);
		REQUIRE(group.size() >= 3); // tolerance: every faction has hordes, heroes and builders; not each has siege engines of its own
		REQUIRE(r.select(r.logic().findObjectByID(group.front())));
		h.look();
		compareGroup(h, group);
		for (const ObjectID id : group)
		{
			r.logic().destroyObject(r.logic().findObjectByID(id));
		}
		r.frames(2);
		h.setUp();
		compareQueue(h);
		h.setUp();
		h.look();
		comparePowers(h, faction);
		// tolerance: how many buildings of a faction take a horde is the data's. Mordor can make none: its towers refuse its first horde and its first archers
		CHECK((ridden > 0) == (std::string(faction) != "FactionMordor"));
	}
	std::string counts, left;
	for (const auto &[command, times] : h.commands)
	{
		counts += " " + command + "=" + std::to_string(times);
	}
	for (const std::string &name : h.unselectable)
	{
		left += " " + name;
	}
	std::printf("commander's hands %s: %d objects, %d orders compared, %d sent alike, %d refused alike, %d differ, %d props replaced;%s\n  not selectable:%s\n", faction, h.objects, h.presses, h.sent, h.refused,
		(int)h.wrong.size(), h.replaced, counts.c_str(), left.c_str());
	CHECK(h.wrong.empty());
	CHECK(h.sent > 0); // tolerance: the exact count is the data's; every order is compared above
}
} // namespace

TEST_CASE("AIActuator retail: the commander's hands do what a player's do, for every object of the Men") { everyObjectOf("FactionMen"); }
TEST_CASE("AIActuator retail: the commander's hands do what a player's do, for every object of the Elves") { everyObjectOf("FactionElves"); }
TEST_CASE("AIActuator retail: the commander's hands do what a player's do, for every object of the Dwarves") { everyObjectOf("FactionDwarves"); }
TEST_CASE("AIActuator retail: the commander's hands do what a player's do, for every object of Isengard") { everyObjectOf("FactionIsengard"); }
TEST_CASE("AIActuator retail: the commander's hands do what a player's do, for every object of Mordor") { everyObjectOf("FactionMordor"); }
TEST_CASE("AIActuator retail: the commander's hands do what a player's do, for every object of the Goblins") { everyObjectOf("FactionWild"); }
TEST_CASE("AIActuator retail: the commander's hands do what a player's do, for every object of Angmar") { everyObjectOf("FactionAngmar"); }
