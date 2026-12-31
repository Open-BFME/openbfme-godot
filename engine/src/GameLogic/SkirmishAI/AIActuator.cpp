// OpenBFME. GPL-3.0. See AIActuator.h (Commander v2; not a port).

#include "GameLogic/SkirmishAI/AIActuator.h"

#include "Common/BuildAssistant.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/PlayerTemplate.h"
#include "Common/Science.h"
#include "Common/SpecialPower.h"
#include "Common/Team.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/Upgrade.h"
#include "GameClient/ControlBarCommands.h"
#include "GameClient/FormationAssistant.h"
#include "GameLogic/AI/AIGarrisonStates.h"
#include "GameLogic/AI/AIGuard.h"
#include "GameLogic/ActionManager.h"
#include "GameLogic/BuildPlacement.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Economy.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Module/BloodthirstyUpdate.h"
#include "GameLogic/Module/CastleModules.h"
#include "GameLogic/Module/GateModules.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/Module/SpecialPowerModules.h"
#include "GameLogic/Module/StancesBehavior.h"
#include "GameLogic/Object/Contain/OpenContainRuntime.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/RetailObjectWorld.h"
#include "GameLogic/ObjectFilterMatch.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/PlayerCommands.h"
#include "GameLogic/SkirmishAI/AIKnowledge.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace
{
const unsigned kObjectTargets = COMMAND_OPTION_NEED_TARGET_ENEMY_OBJECT | COMMAND_OPTION_NEED_TARGET_NEUTRAL_OBJECT | COMMAND_OPTION_NEED_TARGET_ALLY_OBJECT;
const unsigned kAnyTarget = kObjectTargets | COMMAND_OPTION_NEED_TARGET_POS | COMMAND_OPTION_CONTEXTMODE_COMMAND;

const UpgradeTemplate *upgradeOf(const CommandButton &b)
{
	return TheUpgradeCenter && !b.m_upgradeName.empty() ? TheUpgradeCenter->findUpgrade(b.m_upgradeName) : nullptr;
}

const CommandSet *commandSetOf(const Object &obj)
{
	const std::string name = obj.getCommandSetName();
	return TheCommandStore && !name.empty() ? TheCommandStore->findCommandSet(name) : nullptr;
}

// what makes the ghost of a new building red
constexpr unsigned kGhostRules =
	LLF_TERRAIN_RESTRICTIONS | LLF_CLEAR_PATH | LLF_NO_OBJECT_OVERLAP | LLF_USE_QUICK_PATHFIND | LLF_UNREAD_0x10 | LLF_IGNORE_FOGGED | LLF_PENDING_STRUCTURES;

const FormationAssistant *formations()
{
	const RetailObjectWorld *world = RetailObjectWorld::currentContext();
	return world && !world->formations().templates.empty() ? &world->formations() : nullptr;
}

AIActuator::Result refusal(ButtonState state)
{
	switch (state)
	{
	case ButtonState::Enabled:
	case ButtonState::Active: return AIActuator::Result::Sent;
	case ButtonState::CantAfford: return AIActuator::Result::TooExpensive;
	case ButtonState::NotReady: return AIActuator::Result::NotReady;
	case ButtonState::Hidden: return AIActuator::Result::NotOffered;
	default: return AIActuator::Result::NotNow;
	}
}
} // namespace

const char *AIActuator::name(Result r)
{
	static const char *const names[] = { "sent", "no units", "not mine", "not in sight", "bad target", "bad place", "not offered", "not now", "not ready", "too expensive" };
	static_assert(sizeof(names) / sizeof(names[0]) == (size_t)Result::COUNT, "a name for every result");
	return names[(size_t)r];
}

AIActuator::AIActuator(GameLogic &logic, Player &player, const AIKnowledge &knowledge, const Sink &sink)
	: m_logic(logic), m_player(player), m_knowledge(knowledge), m_sink(sink)
{
}

// ---- who, what, where ------------------------------------------------------------------------------------------------------------------------

Object *AIActuator::mine(ObjectID id) const
{
	Object *o = m_logic.findObjectByID(id);
	return o && o->getControllingPlayer() == &m_player && !o->getContainedBy() && PlayerCommands::isSelectable(*o) ? o : nullptr;
}

AIActuator::Result AIActuator::check(const Units &units, Units &living) const
{
	Units found; // `living` may be `units` itself
	for (const ObjectID id : units)
	{
		const Object *o = m_logic.findObjectByID(id);
		if (o && o->getControllingPlayer() != &m_player && inSight(id)) // out of sight it is like one that does not exist: another answer would tell that it lives
		{
			return Result::NotMine;
		}
		if (mine(id) && std::find(found.begin(), found.end(), id) == found.end())
		{
			found.push_back(id);
		}
	}
	living = std::move(found);
	return living.empty() ? Result::NoUnits : Result::Sent;
}

AIActuator::Result AIActuator::select(const Units &units, Units &selected)
{
	const Result r = check(units, selected);
	if (r != Result::Sent || m_player.selection() == selected)
	{
		return r;
	}
	GameMessage m = message(MSG_CREATE_SELECTED_GROUP_NO_SOUND);
	m.appendBooleanArgument(true);
	for (const ObjectID id : selected)
	{
		m.appendObjectIDArgument(id);
	}
	send(m);
	return Result::Sent;
}

Object *AIActuator::inSight(ObjectID id) const
{
	Object *o = m_logic.findObjectByID(id);
	if (!o || o->isDestroyed() || o->isEffectivelyDead())
	{
		return nullptr;
	}
	const Player *owner = o->getControllingPlayer();
	if (owner && (owner == &m_player || m_player.getRelationship(owner) == ALLIES))
	{
		return o;
	}
	const AIKnowledge::Record *r = m_knowledge.find(id);
	return r && r->state == AIKnowledge::State::Visible ? o : nullptr;
}

bool AIActuator::place(float x, float y, Coord3D &out) const
{
	float maxX = 0.0f, maxY = 0.0f;
	if (!std::isfinite(x) || !std::isfinite(y) || (m_logic.terrain() && m_logic.terrain()->getLargestExtent(maxX, maxY) && (x < 0.0f || y < 0.0f || x > maxX || y > maxY)))
	{
		return false;
	}
	out = Coord3D{ x, y, m_logic.getGroundHeight(x, y) }; // what a click on the terrain gives
	return true;
}

GameMessage AIActuator::message(int type) const
{
	return GameMessage(type, m_player.getPlayerIndex());
}

void AIActuator::send(const GameMessage &m)
{
	++m_messagesSent;
	m_sink(m);
}

AIActuator::Result AIActuator::sendAt(const Units &units, int type, float x, float y)
{
	Units living;
	Coord3D where;
	if (const Result r = check(units, living); r != Result::Sent)
	{
		return r;
	}
	if (!place(x, y, where))
	{
		return Result::BadPlace;
	}
	select(living, living);
	GameMessage m = message(type);
	m.appendLocationArgument(where);
	send(m);
	return Result::Sent;
}

// ---- units ----------------------------------------------------------------------------------------------------------------------------------

// RotWK has no key for it (CommandTranslator::issueMove): the button of the unit on the bar gives the whole selection its attack-move
bool AIActuator::offersAttackMove(const Units &living) const
{
	return std::any_of(living.begin(), living.end(), [&](ObjectID id) {
		Object &o = *m_logic.findObjectByID(id);
		const CommandSet *set = commandSetOf(o);
		for (int i = 0; set && i < CommandSet::MAX_BUTTONS; ++i)
		{
			const CommandButton *b = set->getCommandButton(i);
			bool unused = false;
			if (b && b->m_command == GUI_COMMAND_ATTACK_MOVE && b->m_showButton && CommandAvailability::evaluate(*b, o, unused) == ButtonState::Enabled)
			{
				return true;
			}
		}
		return false;
	});
}

AIActuator::Result AIActuator::move(const Units &units, float x, float y, Move how)
{
	if (how == Move::Attack)
	{
		Units living;
		if (const Result r = check(units, living); r != Result::Sent)
		{
			return r;
		}
		if (!offersAttackMove(living))
		{
			return Result::NotOffered;
		}
	}
	const int type = how == Move::Attack ? MSG_DO_ATTACKMOVETO : how == Move::Force ? MSG_DO_FORCEMOVETO : how == Move::Waypoint ? MSG_ADD_WAYPOINT : MSG_DO_MOVETO;
	return sendAt(units, type, x, y);
}

AIActuator::Result AIActuator::formation(const Units &units, float x, float y, float facing, float length, bool attack)
{
	// FormationPlacement::eligible / aim / commit
	const FormationAssistant *data = formations();
	Units living;
	Coord3D where;
	if (const Result r = check(units, living); r != Result::Sent)
	{
		return r;
	}
	if (!data || (attack && !offersAttackMove(living)))
	{
		return Result::NotOffered;
	}
	if (!place(x, y, where) || !std::isfinite(length) || !(facing >= -6.2831855f && facing <= 6.2831855f))
	{
		return Result::BadPlace;
	}
	Units able;
	for (const ObjectID id : living)
	{
		Object *o = m_logic.findObjectByID(id);
		const AIUpdateInterface *ai = o->getAIUpdateInterface();
		if (ai && !ai->isImmobile() && ObjectFilterMatch::allows(m_logic, data->valid, *o, nullptr))
		{
			able.push_back(id);
		}
	}
	const int type = data->choose(length, able.size());
	if (able.empty() || data->layout(m_logic, able, type, where).empty())
	{
		return Result::NotOffered;
	}
	select(living, living);
	GameMessage m = message(MSG_DO_MOVETO_FORMATION);
	m.appendLocationArgument(where);
	m.appendRealArgument(facing);
	m.appendIntegerArgument(type);
	m.appendBooleanArgument(attack);
	send(m);
	return Result::Sent;
}

AIActuator::Result AIActuator::turnFiringArc(const Units &units, float x, float y)
{
	return sendAt(units, MSG_DO_ROTATE_FIRINGARC, x, y);
}

AIActuator::Result AIActuator::stop(const Units &units)
{
	Units living;
	if (const Result r = select(units, living); r != Result::Sent)
	{
		return r;
	}
	send(message(MSG_DO_STOP));
	return Result::Sent;
}

// CommandTranslator::evaluateContextCommand: what a click on `target` with `living` selected means, in its order. A click means one thing: whoever may enter a building
// does not repair it, and who can put a ladder to a wall does not shoot at it (but forceAttack does)
AIActuator::Click AIActuator::click(const Units &living, Object &target) const
{
	auto anyone = [&](auto &&can) { return std::any_of(living.begin(), living.end(), [&](ObjectID id) { return can(*m_logic.findObjectByID(id)); }); };
	if (CommandAvailability::canSiegeDeploy(living, target))
	{
		return Click::Siege;
	}
	if (target.getContain() && anyone([&](Object &o) { return &o != &target && GarrisonRules::canEnterObject(o, &target, CMD_FROM_PLAYER, 0, false); }))
	{
		return Click::Enter;
	}
	if (target.isKindOfName("CRATE"))
	{
		return Click::None; // a march to it
	}
	// an enemy that can be attacked at all (RW 0x6C91FA / 0x6C9207)
	const bool walkableWall = target.isKindOfName("WALK_ON_TOP_OF_WALL") && !target.isKindOfName("WALL_UPGRADE");
	if (target.getTeam() && m_player.getRelationship(target.getTeam()) == ENEMIES && !target.isKindOf((unsigned)CombatNames::kinds().unattackable)
		&& !target.testStatus((unsigned)CombatNames::statuses().unattackable) && anyone([](const Object &o) { return CommandAvailability::canAttackAnything(o); })
		&& (!walkableWall || anyone([&](Object &o) { return CommandAvailability::canDamage(o, target); })))
	{
		return Click::Attack;
	}
	if (captureButton(living) && anyone([&](const Object &o) { return CommandAvailability::canCapture(o, target); }))
	{
		return Click::Capture;
	}
	if (target.isKindOfName("STRUCTURE"))
	{
		if (target.isUnderConstruction() && !target.isEffectivelyDead())
		{
			const bool builder = anyone([&](const Object &o) { return &o != &target && o.isKindOfName("DOZER"); });
			return builder && target.getControllingPlayer() == &m_player ? Click::Resume : Click::None;
		}
		if (anyone([&](const Object &o) { return &o != &target && ActionManager::canRepairObject(o, target, CMD_FROM_PLAYER); }))
		{
			return Click::Repair;
		}
	}
	return Click::None;
}

// CommandTranslator::evaluateCapture: the first one's command set has the button, shown or not
const CommandButton *AIActuator::captureButton(const Units &living) const
{
	const CommandSet *set = commandSetOf(*m_logic.findObjectByID(living.front()));
	for (int i = 0; set && i < CommandSet::MAX_BUTTONS; ++i)
	{
		const CommandButton *b = set->getCommandButton(i);
		const SpecialPowerTemplate *power = b && b->m_command == GUI_COMMAND_SPECIAL_POWER ? CommandAvailability::specialPowerOf(*b) : nullptr;
		if (power && (power->getSpecialPowerType() == 0x1A || power->getSpecialPowerType() == 0x1D))
		{
			return b;
		}
	}
	return nullptr;
}

AIActuator::Result AIActuator::attack(const Units &units, ObjectID target)
{
	Units living;
	if (const Result r = check(units, living); r != Result::Sent)
	{
		return r;
	}
	Object *victim = inSight(target);
	if (!victim)
	{
		const AIKnowledge::Record *r = m_knowledge.find(target);
		if (!r || r->state != AIKnowledge::State::Remembered)
		{
			return Result::NotInSight;
		}
		return move(living, r->position.x, r->position.y, offersAttackMove(living) ? Move::Attack : Move::Normal);
	}
	if (click(living, *victim) != Click::Attack)
	{
		return Result::BadTarget;
	}
	select(living, living);
	GameMessage m = message(MSG_DO_ATTACK_OBJECT);
	m.appendObjectIDArgument(target);
	send(m);
	return Result::Sent;
}

AIActuator::Result AIActuator::forceAttack(const Units &units, const Target &target)
{
	Units living;
	if (const Result r = check(units, living); r != Result::Sent)
	{
		return r;
	}
	if (!CommandAvailability::canAttackAnything(*m_logic.findObjectByID(living.front()))) // CommandTranslator::evaluateForceAttack: the first one decides
	{
		return Result::BadTarget;
	}
	if (target.object == INVALID_ID)
	{
		return target.hasPlace ? sendAt(living, MSG_DO_FORCE_ATTACK_GROUND, target.place.x, target.place.y) : Result::BadTarget;
	}
	const Object *victim = inSight(target.object);
	if (!victim)
	{
		return Result::NotInSight;
	}
	select(living, living);
	GameMessage m = message(MSG_DO_FORCE_ATTACK_OBJECT);
	m.appendObjectIDArgument(target.object);
	m.appendLocationArgument(*victim->getPosition());
	send(m);
	return Result::Sent;
}

AIActuator::Result AIActuator::enter(const Units &units, ObjectID container)
{
	Units living;
	if (const Result r = check(units, living); r != Result::Sent)
	{
		return r;
	}
	Object *into = inSight(container);
	if (!into)
	{
		return Result::NotInSight;
	}
	if (click(living, *into) != Click::Enter)
	{
		return Result::BadTarget;
	}
	const ObjectID enterer = *std::find_if(living.begin(), living.end(), [&](ObjectID id) {
		return id != container && GarrisonRules::canEnterObject(*m_logic.findObjectByID(id), into, CMD_FROM_PLAYER, 0, false);
	});
	select(living, living);
	GameMessage m = message(MSG_ENTER);
	m.appendObjectIDArgument(enterer);
	m.appendObjectIDArgument(container);
	send(m);
	return Result::Sent;
}

AIActuator::Result AIActuator::evacuate(ObjectID container)
{
	Units living;
	if (const Result r = check({ container }, living); r != Result::Sent)
	{
		return r;
	}
	ContainModuleInterface *c = m_logic.findObjectByID(container)->getContain();
	if (!c || c->getHordeContainInterface())
	{
		return Result::NotOffered;
	}
	if (c->getContainCount() == 0)
	{
		return Result::NotNow;
	}
	select(living, living);
	send(message(MSG_EVACUATE));
	return Result::Sent;
}

AIActuator::Result AIActuator::exit(ObjectID rider, ObjectID container)
{
	Units living;
	if (const Result r = check({ container }, living); r != Result::Sent)
	{
		return r;
	}
	// ControlBar::doTransportInventoryUI / structureInventory: the riders are shown on the bar of a transport, or of a garrison without a command set
	Object *outer = m_logic.findObjectByID(container);
	ContainModuleInterface *c = outer->getContain();
	const OpenContain *open = dynamic_cast<const OpenContain *>(c);
	const bool shown = c && (outer->getCommandSetName().empty() ? c->isGarrisonable() : c->isDisplayedOnControlBar() && (!open || open->isEnabled()));
	if (!shown)
	{
		return Result::NotOffered;
	}
	const ContainModuleInterface::ContainedItemsList *riders = c->getContainedItemsList();
	const Object *inner = m_logic.findObjectByID(rider);
	if (!inner || !riders || std::find(riders->begin(), riders->end(), inner) == riders->end())
	{
		return Result::BadTarget;
	}
	select(living, living);
	GameMessage m = message(MSG_EXIT);
	m.appendObjectIDArgument(rider);
	m.appendObjectIDArgument(container);
	send(m);
	return Result::Sent;
}

AIActuator::Result AIActuator::capture(const Units &units, ObjectID building)
{
	Units living;
	if (const Result r = check(units, living); r != Result::Sent)
	{
		return r;
	}
	Object *target = inSight(building);
	if (!target)
	{
		return Result::NotInSight;
	}
	const CommandButton *button = captureButton(living);
	if (!button)
	{
		return Result::NotOffered;
	}
	if (click(living, *target) != Click::Capture)
	{
		return Result::BadTarget;
	}
	select(living, living);
	sendPower(*button, target, target->getPosition());
	return Result::Sent;
}

AIActuator::Result AIActuator::deploySiege(const Units &units, ObjectID wall)
{
	Units living;
	if (const Result r = check(units, living); r != Result::Sent)
	{
		return r;
	}
	Object *target = inSight(wall);
	if (!target)
	{
		return Result::NotInSight;
	}
	// CommandTranslator::evaluateSiegeDeploy sends this button for ladders too
	const CommandButton *b = TheCommandStore ? TheCommandStore->findCommandButton("Command_SpecialAbilitySiegeDeploy") : nullptr;
	const SpecialPowerTemplate *power = b ? CommandAvailability::specialPowerOf(*b) : nullptr;
	if (!power || click(living, *target) != Click::Siege)
	{
		return Result::BadTarget;
	}
	select(living, living);
	GameMessage m = message(MSG_DO_SPECIAL_POWER_AT_OBJECT);
	m.appendIntegerArgument((int)power->getID());
	m.appendObjectIDArgument(wall);
	m.appendIntegerArgument((int)b->m_options);
	m.appendObjectIDArgument(INVALID_ID);
	m.appendLocationArgument(*target->getPosition());
	send(m);
	return Result::Sent;
}

AIActuator::Result AIActuator::work(const Units &workers, ObjectID structure)
{
	Units living;
	if (const Result r = check(workers, living); r != Result::Sent)
	{
		return r;
	}
	Object *site = m_logic.findObjectByID(structure);
	if (!site || site->isDestroyed() || !site->isKindOfName("STRUCTURE"))
	{
		return Result::BadTarget;
	}
	const BodyModuleInterface *body = site->getBodyModule();
	if (!site->isUnderConstruction() && !(body && body->getHealth() < body->getMaxHealth()))
	{
		return Result::NotNow; // nothing to do
	}
	const Click what = click(living, *site);
	if (what != Click::Resume && what != Click::Repair)
	{
		return Result::BadTarget;
	}
	select(living, living);
	GameMessage m = message(what == Click::Resume ? MSG_RESUME_CONSTRUCTION : MSG_DO_REPAIR);
	m.appendObjectIDArgument(structure);
	send(m);
	return Result::Sent;
}

AIActuator::Result AIActuator::setStance(const Units &units, int stance)
{
	Units living;
	if (stance < 1 || stance > 3)
	{
		return Result::BadTarget;
	}
	if (const Result r = check(units, living); r != Result::Sent)
	{
		return r;
	}
	if (std::none_of(living.begin(), living.end(), [&](ObjectID id) { return StancesBehavior::of(*m_logic.findObjectByID(id)) != nullptr; }))
	{
		return Result::NotOffered;
	}
	select(living, living);
	GameMessage m = message(MSG_CHANGE_STANCE);
	m.appendIntegerArgument(stance);
	send(m);
	return Result::Sent;
}

// ---- buildings ------------------------------------------------------------------------------------------------------------------------------

AIActuator::Result AIActuator::rally(ObjectID producer, float x, float y)
{
	Units living;
	Coord3D where;
	if (const Result r = check({ producer }, living); r != Result::Sent)
	{
		return r;
	}
	Object *o = m_logic.findObjectByID(producer);
	if (!o->getProductionUpdate() || !o->getObjectExitInterface())
	{
		return Result::NotOffered;
	}
	if (!place(x, y, where))
	{
		return Result::BadPlace;
	}
	select(living, living);
	GameMessage m = message(MSG_SET_RALLY_POINT);
	m.appendObjectIDArgument(producer);
	m.appendLocationArgument(where);
	m.appendBooleanArgument(false);
	m.appendObjectIDArgument(INVALID_ID);
	send(m);
	return Result::Sent;
}

AIActuator::Result AIActuator::sell(ObjectID structure)
{
	// the button, or the key: MSG_SELL asks for no button (CMSG_META_SELL)
	Units living;
	if (const Result r = select({ structure }, living); r != Result::Sent)
	{
		return r;
	}
	send(message(MSG_SELL));
	return Result::Sent;
}

AIActuator::Result AIActuator::cancelConstruction(ObjectID structure)
{
	// ControlBar::populateUnderConstruction
	Units living;
	if (const Result r = check({ structure }, living); r != Result::Sent)
	{
		return r;
	}
	const Object *o = m_logic.findObjectByID(structure);
	if (!CommandAvailability::isUnderConstructionContext(*o) || o->isKindOfName("DONT_USE_CANCEL_BUILD_BUTTON"))
	{
		return Result::NotOffered;
	}
	select(living, living);
	send(message(MSG_DOZER_CANCEL_CONSTRUCT));
	return Result::Sent;
}

// ---- the control bar ------------------------------------------------------------------------------------------------------------------------

std::vector<AIActuator::Button> AIActuator::buttons(ObjectID source) const
{
	std::vector<Button> out;
	Object *obj = mine(source);
	const CommandSet *set = obj && !CommandAvailability::isUnderConstructionContext(*obj) ? commandSetOf(*obj) : nullptr;
	if (!set)
	{
		return out;
	}
	// the first page, and every page a button of a page opens
	std::set<int> slots;
	std::set<std::pair<int, int>> opened;
	std::vector<CommandAvailability::SlotRange> pages{ CommandAvailability::visibleSlots(*set, 0, CommandSet::MAX_BUTTONS, true) };
	while (!pages.empty())
	{
		const CommandAvailability::SlotRange page = pages.back();
		pages.pop_back();
		for (int slot = page.first; slot < page.end; ++slot)
		{
			const CommandButton *b = set->getCommandButton(slot);
			if (!b || !b->m_showButton)
			{
				continue;
			}
			slots.insert(slot);
			if (b->m_command == GUI_COMMAND_PUSH_VISIBLE_COMMAND_RANGE && opened.emplace(b->m_commandRangeStart, b->m_commandRangeCount).second)
			{
				pages.push_back(CommandAvailability::visibleSlots(*set, b->m_commandRangeStart, b->m_commandRangeCount, false));
			}
		}
	}
	for (const int slot : slots)
	{
		Button b;
		b.slot = slot;
		b.button = set->getCommandButton(slot);
		if (b.button->m_command == GUI_COMMAND_REVIVE)
		{
			b.hero = CommandAvailability::reviveIndexOf(*set, slot, *obj);
			const CommandAvailability::Revive revive = b.hero >= 0 ? CommandAvailability::reviveAvailability(*b.button, b.hero, m_player, *obj) : CommandAvailability::Revive();
			b.state = b.hero >= 0 ? revive.state : ButtonState::Hidden;
			b.commandPointsShort = revive.commandPointsShort;
		}
		else
		{
			b.state = CommandAvailability::evaluate(*b.button, *obj, b.commandPointsShort);
		}
		if (b.state == ButtonState::Hidden || (b.state == ButtonState::Restricted && b.button->hasOption(CommandAvailability::OPTION_HIDE_WHILE_DISABLED)))
		{
			continue;
		}
		out.push_back(b);
	}
	return out;
}

bool AIActuator::targetAllowed(const CommandButton &b, const Object &target) const
{
	const Relationship rel = target.getTeam() ? m_player.getRelationship(target.getTeam()) : NEUTRAL;
	return b.hasOption(rel == ENEMIES ? COMMAND_OPTION_NEED_TARGET_ENEMY_OBJECT : rel == NEUTRAL ? COMMAND_OPTION_NEED_TARGET_NEUTRAL_OBJECT : COMMAND_OPTION_NEED_TARGET_ALLY_OBJECT);
}

AIActuator::Result AIActuator::press(const Units &units, int slot, const Target &target)
{
	Units living;
	if (const Result r = check(units, living); r != Result::Sent)
	{
		return r;
	}
	const std::vector<Button> shown = buttons(living.front());
	const auto found = std::find_if(shown.begin(), shown.end(), [slot](const Button &b) { return b.slot == slot; });
	if (found == shown.end() || !found->button->m_isClickable || found->button->hasOption(COMMAND_OPTION_NONPRESSABLE))
	{
		return Result::NotOffered;
	}
	if (const Result r = found->commandPointsShort ? Result::NotNow : refusal(found->state); r != Result::Sent)
	{
		return r;
	}
	const CommandButton &b = *found->button;
	Object &source = *m_logic.findObjectByID(living.front());
	Coord3D where;
	if (target.hasPlace && !place(target.place.x, target.place.y, where))
	{
		return Result::BadPlace;
	}
	Object *aim = nullptr;
	if (target.object != INVALID_ID && !(aim = inSight(target.object)))
	{
		return Result::NotInSight;
	}
	// a message without arguments, or with the source object alone
	auto plain = [&](int type, bool withSource) {
		select(living, living);
		GameMessage m = message(type);
		if (withSource)
		{
			m.appendObjectIDArgument(source.getID());
		}
		send(m);
		return Result::Sent;
	};
	switch (b.m_command)
	{
	case GUI_COMMAND_UNIT_BUILD:
	case GUI_COMMAND_REVIVE:
	{
		const ThingTemplate *what = b.m_command == GUI_COMMAND_UNIT_BUILD ? b.getThingTemplate() : nullptr;
		if (what && BuildAssistant::canMakeUnit(source, what, -1) != CANMAKE_OK)
		{
			return Result::NotNow;
		}
		select(living, living);
		GameMessage m = message(MSG_QUEUE_UNIT_CREATE);
		m.appendBooleanArgument(!what);
		m.appendIntegerArgument(what ? (int)what->getTemplateID() : found->hero);
		m.appendIntegerArgument(-1);
		m.appendBooleanArgument(false);
		m.appendBooleanArgument(false);
		send(m);
		return Result::Sent;
	}
	case GUI_COMMAND_DOZER_CONSTRUCT:
		return pressBuild(living, source, b, target);
	case GUI_COMMAND_FOUNDATION_CONSTRUCT:
	{
		const ThingTemplate *what = b.getThingTemplate();
		if (!what)
		{
			return Result::NotOffered;
		}
		select(living, living);
		GameMessage m = message(MSG_FOUNDATION_CONSTRUCT);
		m.appendIntegerArgument((int)what->getTemplateID());
		m.appendLocationArgument(*source.getPosition());
		m.appendRealArgument(0.0f);
		send(m);
		return Result::Sent;
	}
	case GUI_COMMAND_OBJECT_UPGRADE:
	case GUI_COMMAND_PLAYER_UPGRADE:
	case GUI_COMMAND_CASTLE_UPGRADE:
	{
		const UpgradeTemplate *upgrade = upgradeOf(b);
		if (b.m_command == GUI_COMMAND_CASTLE_UPGRADE)
		{
			const ProductionUpdateInterface *queue = source.getProductionUpdate();
			const CastleMemberBehavior *member = dynamic_cast<const CastleMemberBehavior *>(source.findModule("CastleMemberBehavior"));
			if ((queue && queue->canQueueUpgrade(upgrade) == 4) || source.hasUpgrade(upgrade) || !member || !m_logic.findObjectByID(member->castleId()))
			{
				return Result::NotNow;
			}
		}
		select(living, living);
		GameMessage m = message(MSG_QUEUE_UPGRADE);
		m.appendObjectIDArgument(source.getID());
		m.appendIntegerArgument(upgrade->getMaskBit());
		send(m);
		return Result::Sent;
	}
	case GUI_COMMAND_SPECIAL_POWER:
		return pressPower(living, b, target);
	case GUI_COMMAND_FIRE_WEAPON:
	{
		if (!(b.m_options & kAnyTarget))
		{
			select(living, living);
			GameMessage m = message(MSG_DO_WEAPON);
			m.appendIntegerArgument(b.m_weaponSlot);
			m.appendIntegerArgument(b.m_maxShotsToFire);
			send(m);
			return Result::Sent;
		}
		const bool atObject = aim && targetAllowed(b, *aim);
		if (b.hasOption(COMMAND_OPTION_CONTEXTMODE_COMMAND) || (!atObject && !(target.hasPlace && b.hasOption(COMMAND_OPTION_NEED_TARGET_POS))))
		{
			return Result::BadTarget;
		}
		select(living, living);
		GameMessage m = message(atObject ? MSG_DO_WEAPON_AT_OBJECT : MSG_DO_WEAPON_AT_LOCATION);
		m.appendIntegerArgument(b.m_weaponSlot);
		if (atObject)
		{
			m.appendObjectIDArgument(aim->getID());
		}
		else
		{
			m.appendLocationArgument(where);
		}
		m.appendIntegerArgument(b.m_maxShotsToFire);
		send(m);
		return Result::Sent;
	}
	case GUI_COMMAND_BLOODTHIRSTY:
	{
		// CommandTranslator::evaluateContextCommand (RW 0x81E60B)
		const BloodthirstyUpdate *module = BloodthirstyUpdate::find(source);
		const Object *own = source.getHordeObject(false), *other = aim ? aim->getHordeObject(false) : nullptr;
		if (!module || !own || !other || own == other || !BloodthirstyUpdate::relationshipAllowed(b, m_player, *aim) || !module->canSacrifice(aim))
		{
			return Result::BadTarget;
		}
		select(living, living);
		GameMessage m = message(MSG_SACRIFICE);
		m.appendObjectIDArgument(aim->getID());
		send(m);
		return Result::Sent;
	}
	case GUI_COMMAND_GUARD:
	case GUI_COMMAND_GUARD_WITHOUT_PURSUIT:
	case GUI_COMMAND_GUARD_FLYING_UNITS_ONLY:
	{
		const int mode = b.m_command == GUI_COMMAND_GUARD ? GUARDMODE_NORMAL
			: b.m_command == GUI_COMMAND_GUARD_WITHOUT_PURSUIT ? GUARDMODE_GUARD_WITHOUT_PURSUIT : GUARDMODE_GUARD_FLYING_UNITS_ONLY;
		const bool atObject = aim && targetAllowed(b, *aim);
		if (!atObject && b.hasOption(COMMAND_OPTION_NEED_TARGET_POS) && !target.hasPlace)
		{
			return Result::BadTarget;
		}
		const Coord3D post = b.hasOption(COMMAND_OPTION_NEED_TARGET_POS) ? where : *source.getPosition();
		select(living, living);
		GameMessage m = message(atObject ? MSG_DO_GUARD_OBJECT : MSG_DO_GUARD_POSITION);
		if (atObject)
		{
			m.appendObjectIDArgument(aim->getID());
		}
		else
		{
			m.appendLocationArgument(post);
		}
		m.appendIntegerArgument(mode);
		send(m);
		return Result::Sent;
	}
	case GUI_COMMAND_ATTACK_MOVE:
		return target.hasPlace ? move(living, target.place.x, target.place.y, Move::Attack) : Result::BadTarget;
	case GUI_COMMAND_SET_RALLY_POINT:
		return target.hasPlace ? rally(source.getID(), target.place.x, target.place.y) : Result::BadTarget;
	case GUI_COMMAND_SET_STANCE:
		return b.m_stances.empty() ? Result::NotOffered : setStance(living, b.m_stances.front());
	case GUI_COMMAND_STOP:
		return plain(MSG_DO_STOP, false);
	case GUI_COMMAND_SELL:
		return plain(MSG_SELL, false);
	case GUI_COMMAND_EVACUATE:
		return plain(MSG_EVACUATE, false);
	case GUI_COMMAND_START_SELF_REPAIR:
		return plain(MSG_START_SELF_REPAIR, false);
	case GUI_COMMAND_CASTLE_UNPACK:
		return plain(MSG_CASTLE_UNPACK, false);
	case GUI_COMMAND_CASTLE_PACK:
		return plain(MSG_CASTLE_PACK, false);
	case GUI_COMMAND_CASTLE_UNPACK_EXPLICIT_OBJECT:
	{
		select(living, living);
		GameMessage m = message(MSG_CASTLE_UNPACK_EXPLICIT_OBJECT);
		m.appendIntegerArgument((int)b.getThingTemplate()->getTemplateID());
		send(m);
		return Result::Sent;
	}
	case GUI_COMMAND_TOGGLE_WEAPONSET:
		return plain(MSG_WEAPONSET_TOGGLE, true);
	case GUI_COMMAND_TOGGLE_NO_AUTO_ACQUIRE:
		return plain(MSG_TOGGLE_NO_AUTO_ACQUIRE, true);
	case GUI_COMMAND_HORDE_TOGGLE_FORMATION:
		return plain(MSG_HORDE_TOGGLE_FORMATION, true); // of the first unit; a human's press with several hordes makes them alike, which is one press each here
	case GUI_COMMAND_OPEN_GATE:
		return plain(MSG_OPEN_GATE, true);
	case GUI_COMMAND_CLOSE_GATE:
		return plain(MSG_CLOSE_GATE, true);
	case GUI_COMMAND_TOGGLE_GATE:
		return plain(GateOpenAndCloseBehavior::findGate(source)->isOpen() ? MSG_CLOSE_GATE : MSG_OPEN_GATE, true);
	default:
		return Result::NotOffered; // paging the bar, or a button nobody handles (ControlBar::unportedPresses)
	}
}

bool AIActuator::siteIsLegal(ObjectID builder, const ThingTemplate &what, const Target &target) const
{
	Object *with = mine(builder);
	Coord3D where;
	return with && target.hasPlace && std::isfinite(target.angle) && place(target.place.x, target.place.y, where)
		&& BuildPlacement::isLocationLegalToBuild(m_logic, where, *what.getFinalOverride(), target.angle, kGhostRules, with, nullptr) == LBC_OK;
}

// PlaceEventTranslator::leftClick
AIActuator::Result AIActuator::pressBuild(const Units &units, Object &builder, const CommandButton &b, const Target &target)
{
	const ThingTemplate *what = b.getThingTemplate();
	Coord3D where;
	if (!what)
	{
		return Result::NotOffered;
	}
	if (!target.hasPlace)
	{
		return Result::BadTarget;
	}
	if (!std::isfinite(target.angle) || !place(target.place.x, target.place.y, where))
	{
		return Result::BadPlace;
	}
	if (BuildAssistant::canMakeUnit(builder, what, -1) != CANMAKE_OK)
	{
		return Result::NotNow;
	}
	const ThingTemplate &final = *what->getFinalOverride();
	Units living = units;
	if (BuildAssistant::isLineBuildTemplate(m_logic, what, &builder))
	{
		select(living, living);
		GameMessage m = message(MSG_WALL_HUB_CONSTRUCT_SPAN);
		m.appendIntegerArgument((int)final.getTemplateID());
		m.appendLocationArgument(*builder.getPosition());
		m.appendLocationArgument(where);
		m.appendIntegerArgument((int)b.m_options);
		m.appendObjectIDArgument(builder.getID());
		send(m);
		return Result::Sent;
	}
	if (BuildPlacement::isLocationLegalToBuild(m_logic, where, final, target.angle, kGhostRules, &builder, nullptr) != LBC_OK)
	{
		return Result::BadPlace;
	}
	float angle = target.angle;
	static const int port = ObjectTemplateInfoBuilder::kindOfIndex("PORT");
	if (port >= 0 && MaskTest(m_logic.templateInfo(&final).kindOf, (unsigned)port))
	{
		float shoreAngle = 0.0f;
		Coord3D shore;
		if (BuildPlacement::getPortTransform(m_logic, where, final, angle, shoreAngle, shore))
		{
			where = shore;
			angle = shoreAngle;
		}
	}
	select(living, living);
	GameMessage m = message(builder.isKindOfName("BASE_FOUNDATION") ? MSG_FOUNDATION_CONSTRUCT : MSG_DOZER_CONSTRUCT);
	m.appendIntegerArgument((int)final.getTemplateID());
	m.appendLocationArgument(where);
	m.appendRealArgument(angle);
	send(m);
	return Result::Sent;
}

// ControlBar::pressButton without a target, CommandTranslator::evaluateGUISpecialPower with one
AIActuator::Result AIActuator::pressPower(const Units &units, const CommandButton &b, const Target &target)
{
	const SpecialPowerTemplate *power = CommandAvailability::specialPowerOf(b);
	Units living = units;
	if (!power)
	{
		return Result::NotOffered;
	}
	if (!(b.m_options & kAnyTarget))
	{
		select(living, living);
		GameMessage m = message(MSG_DO_SPECIAL_POWER);
		m.appendIntegerArgument((int)power->getID());
		m.appendIntegerArgument((int)b.m_options);
		m.appendObjectIDArgument(living.front());
		send(m);
		return Result::Sent;
	}
	// an answer the port does not know counts as yes, as for a human (S-2000)
	auto anyone = [&](auto &&asks) {
		return std::any_of(living.begin(), living.end(), [&](ObjectID id) {
			bool unported = false;
			return asks(*m_logic.findObjectByID(id), unported) || unported;
		});
	};
	Object *aim = target.object != INVALID_ID ? inSight(target.object) : nullptr;
	if (aim && (b.m_options & kObjectTargets) && targetAllowed(b, *aim)
		&& anyone([&](Object &source, bool &unported) { return ActionManager::canDoSpecialPowerAtObject(source, aim, CMD_FROM_PLAYER, power, b.m_options, true, &unported, true); }))
	{
		select(living, living);
		sendPower(b, aim, aim->getPosition());
		return Result::Sent;
	}
	const bool atPlace = b.hasOption(COMMAND_OPTION_NEED_TARGET_POS);
	const bool contextOnly = b.hasOption(COMMAND_OPTION_CONTEXTMODE_COMMAND) && !(b.m_options & (kObjectTargets | COMMAND_OPTION_NEED_TARGET_POS));
	Coord3D where;
	if (!target.hasPlace || !(atPlace || contextOnly))
	{
		return Result::BadTarget;
	}
	if (!place(target.place.x, target.place.y, where))
	{
		return Result::BadPlace;
	}
	if (!anyone([&](Object &source, bool &unported) {
			return contextOnly ? ActionManager::canDoSpecialPower(source, power) : ActionManager::canDoSpecialPowerAtLocation(source, where, power, b.m_options, &unported);
		}))
	{
		return Result::BadPlace;
	}
	select(living, living);
	sendPower(b, nullptr, &where);
	return Result::Sent;
}

// CommandTranslator::issueSpecialPower (RW 0x81E147)
void AIActuator::sendPower(const CommandButton &b, const Object *target, const Coord3D *where)
{
	const SpecialPowerTemplate &power = *CommandAvailability::specialPowerOf(b);
	if ((b.m_options & kObjectTargets) && target)
	{
		GameMessage m = message(MSG_DO_SPECIAL_POWER_AT_OBJECT);
		m.appendIntegerArgument((int)power.getID());
		m.appendObjectIDArgument(target->getID());
		m.appendIntegerArgument((int)b.m_options);
		m.appendObjectIDArgument(INVALID_ID);
		m.appendLocationArgument(where ? *where : *target->getPosition());
		send(m);
		return;
	}
	if (b.hasOption(COMMAND_OPTION_NEED_TARGET_POS) && where)
	{
		auto at = [&](const SpecialPowerTemplate &t, unsigned options) {
			GameMessage m = message(MSG_DO_SPECIAL_POWER_AT_LOCATION);
			m.appendIntegerArgument((int)t.getID());
			m.appendLocationArgument(*where);
			m.appendObjectIDArgument(target ? target->getID() : INVALID_ID);
			m.appendIntegerArgument((int)options);
			m.appendObjectIDArgument(INVALID_ID);
			send(m);
		};
		at(power, b.m_options);
		for (const std::string &name : b.m_commandTrigger)
		{
			const CommandButton *chained = TheCommandStore ? TheCommandStore->findCommandButton(name) : nullptr;
			const SpecialPowerTemplate *t = chained && chained->m_command == GUI_COMMAND_SPECIAL_POWER ? CommandAvailability::specialPowerOf(*chained) : nullptr;
			if (t)
			{
				at(*t, chained->m_options);
			}
		}
		return;
	}
	GameMessage m = message(MSG_DO_SPECIAL_POWER);
	m.appendIntegerArgument((int)power.getID());
	m.appendIntegerArgument((int)b.m_options);
	m.appendObjectIDArgument(INVALID_ID);
	m.appendObjectIDArgument(INVALID_ID);
	send(m);
}

// ControlBar::cancelQueued
AIActuator::Result AIActuator::cancelQueued(ObjectID producer, int slot, bool all)
{
	Units living;
	if (const Result r = check({ producer }, living); r != Result::Sent)
	{
		return r;
	}
	const std::vector<Button> shown = buttons(producer);
	const auto found = std::find_if(shown.begin(), shown.end(), [slot](const Button &b) { return b.slot == slot; });
	const ProductionUpdateInterface *queue = m_logic.findObjectByID(producer)->getProductionUpdate();
	if (found == shown.end() || !queue || !found->button->m_isClickable || !found->button->hasOption(COMMAND_OPTION_CANCELABLE))
	{
		return Result::NotOffered;
	}
	const CommandButton &b = *found->button;
	const ThingTemplate *what = b.m_command == GUI_COMMAND_UNIT_BUILD ? b.getThingTemplate() : nullptr;
	const UpgradeTemplate *upgrade = upgradeOf(b);
	bool queued = false;
	for (const ProductionEntry *e = queue->firstProduction(); e; e = queue->nextProduction(e))
	{
		queued = queued || (what && e->type == PRODUCTION_UNIT && e->objectToProduce && BuildAssistant::isEquivalentTo(e->objectToProduce, what))
			|| (upgrade && e->type == PRODUCTION_UPGRADE && e->upgradeToResearch == upgrade);
	}
	if (b.m_command == GUI_COMMAND_REVIVE)
	{
		const HeroRecord *hero = m_player.heroes().at(found->hero);
		queued = hero && hero->startFrame != -1;
	}
	if (!queued)
	{
		return Result::NotNow;
	}
	select(living, living);
	if (b.m_command == GUI_COMMAND_UNIT_BUILD || b.m_command == GUI_COMMAND_REVIVE)
	{
		GameMessage m = message(MSG_CANCEL_UNIT_CREATE);
		m.appendBooleanArgument(!what);
		m.appendIntegerArgument(what ? (int)what->getTemplateID() : found->hero);
		m.appendBooleanArgument(all && what && BuildAssistant::maxSimultaneousOfType(*what) == 0);
		send(m);
		return Result::Sent;
	}
	GameMessage m = message(MSG_CANCEL_UPGRADE);
	m.appendIntegerArgument(upgrade->getMaskBit());
	send(m);
	return Result::Sent;
}

// ControlBar::rightPressButton
AIActuator::Result AIActuator::autoAbility(ObjectID unit, int slot)
{
	Units living;
	if (const Result r = check({ unit }, living); r != Result::Sent)
	{
		return r;
	}
	const std::vector<Button> shown = buttons(unit);
	const auto found = std::find_if(shown.begin(), shown.end(), [slot](const Button &b) { return b.slot == slot; });
	if (found == shown.end() || !found->button->m_isClickable || found->button->hasOption(COMMAND_OPTION_NONPRESSABLE)
		|| !(found->button->m_autoAbility || found->button->hasOption(COMMAND_OPTION_CANCELABLE))
		|| (found->button->m_command != GUI_COMMAND_SPECIAL_POWER && found->button->m_command != GUI_COMMAND_FIRE_WEAPON))
	{
		return Result::NotOffered;
	}
	const CommandButton &b = *found->button;
	if (found->state != ButtonState::NotReady && !b.hasOption(COMMAND_OPTION_CANCELABLE))
	{
		if (const Result r = refusal(found->state); r != Result::Sent)
		{
			return r;
		}
	}
	const SpecialPowerTemplate *power = CommandAvailability::specialPowerOf(b);
	if (b.m_command == GUI_COMMAND_SPECIAL_POWER && !power)
	{
		return Result::NotOffered;
	}
	select(living, living);
	GameMessage m = message(power ? MSG_DO_AUTO_ABILITY : MSG_DO_AUTO_ABILITY_WEAPON);
	m.appendIntegerArgument(power ? (int)power->getID() : b.m_weaponSlot);
	m.appendObjectIDArgument(unit);
	send(m);
	return Result::Sent;
}

// ---- the player -----------------------------------------------------------------------------------------------------------------------------

std::string AIActuator::scienceSetName() const
{
	return m_player.getPlayerTemplate() && TheCommandStore ? m_logic.players().templates().purchaseScienceCommandSetFor(m_player, TheCommandStore) : std::string();
}

// SpellStoreModel (SpellBookUI.h): the 20 buttons of the store
std::vector<AIActuator::Science> AIActuator::sciences() const
{
	std::vector<Science> out;
	const CommandSet *set = TheCommandStore && TheScienceStore ? TheCommandStore->findCommandSet(scienceSetName()) : nullptr;
	const bool skirmish = m_player.science().mode().skirmishOrMultiplayer;
	for (int i = 0; set && i < 20; ++i)
	{
		const CommandButton *b = set->getCommandButton(i);
		const ScienceType science = b && !b->m_science.empty() ? TheScienceStore->getScienceFromInternalName(b->m_science.front()) : SCIENCE_INVALID;
		if (science == SCIENCE_INVALID || m_player.isScienceDisabled(science) || m_player.isScienceHidden(science))
		{
			continue;
		}
		Science s;
		s.slot = i;
		s.science = science;
		s.cost = TheScienceStore->getSciencePurchaseCost(science, skirmish);
		s.owned = m_player.science().hasScience(science);
		s.available = !s.owned && TheScienceStore->playerHasRootPrereqsAndCanPurchase(m_player.science(), science, skirmish);
		out.push_back(s);
	}
	return out;
}

AIActuator::Result AIActuator::buyScience(int slot)
{
	const std::vector<Science> all = sciences();
	const auto found = std::find_if(all.begin(), all.end(), [slot](const Science &s) { return s.slot == slot; });
	if (found == all.end())
	{
		return Result::NotOffered;
	}
	if (!found->available)
	{
		return !found->owned && found->cost > m_player.science().getSciencePurchasePoints() ? Result::TooExpensive : Result::NotNow;
	}
	const CommandButton *b = TheCommandStore->findCommandSet(scienceSetName())->getCommandButton(slot);
	GameMessage m = message(MSG_PURCHASE_SCIENCE);
	m.appendIntegerArgument(m_player.getPlayerIndex());
	m.appendIntegerArgument(found->science);
	send(m);
	for (const std::string &name : b->m_commandTrigger)
	{
		const CommandButton *trigger = TheCommandStore->findCommandButton(name);
		if (const SpecialPowerTemplate *power = trigger ? CommandAvailability::specialPowerOf(*trigger) : nullptr)
		{
			GameMessage cast = message(MSG_DO_SPELLBOOK_SPECIAL_POWER);
			cast.appendIntegerArgument((int)power->getID());
			cast.appendIntegerArgument((int)trigger->m_options);
			cast.appendObjectIDArgument(INVALID_ID);
			send(cast);
		}
	}
	return Result::Sent;
}

// InGameSpellBookModel (SpellBookUI.h)
std::vector<AIActuator::Spell> AIActuator::spells() const
{
	std::vector<Spell> out;
	const Object *book = SpecialPowerModules::findSpellBookObject(m_logic, m_player);
	const CommandSet *set = book ? commandSetOf(*book) : nullptr;
	for (int i = 0; set && i < CommandSet::MAX_BUTTONS; ++i)
	{
		const CommandButton *b = set->getCommandButton(i);
		const SpecialPowerTemplate *power = b ? CommandAvailability::specialPowerOf(*b) : nullptr;
		if (!power)
		{
			continue;
		}
		const std::vector<ScienceType> &needed = power->getRequiredSciences();
		SpecialPowerModuleInterface *module = SpecialPowerModules::findModule(*book, power);
		Spell s;
		s.slot = i;
		s.button = b;
		s.power = power;
		s.owned = needed.empty() || std::any_of(needed.begin(), needed.end(), [&](ScienceType st) { return m_player.science().hasScience(st); });
		s.ready = s.owned && module && module->isReadyForDisplay() && SpecialPowerModules::canUseSpecialPower(*book, power);
		s.needsPlace = b->hasOption(COMMAND_OPTION_NEED_TARGET_POS);
		out.push_back(s);
	}
	return out;
}

AIActuator::Result AIActuator::castSpell(int slot, const Target &target)
{
	const std::vector<Spell> all = spells();
	const auto found = std::find_if(all.begin(), all.end(), [slot](const Spell &s) { return s.slot == slot; });
	if (found == all.end() || !found->owned)
	{
		return Result::NotOffered;
	}
	if (!found->ready)
	{
		return Result::NotReady;
	}
	Object *book = SpecialPowerModules::findSpellBookObject(m_logic, m_player);
	if (!found->needsPlace)
	{
		GameMessage m = message(MSG_DO_SPECIAL_POWER);
		m.appendIntegerArgument((int)found->power->getID());
		m.appendIntegerArgument(0);
		m.appendObjectIDArgument(book->getID());
		send(m);
		return Result::Sent;
	}
	Coord3D where;
	bool unported = false;
	if (!target.hasPlace)
	{
		return Result::BadTarget;
	}
	if (!place(target.place.x, target.place.y, where)
		|| (!ActionManager::canDoSpecialPowerAtLocation(*book, where, found->power, found->button->m_options, &unported) && !unported))
	{
		return Result::BadPlace;
	}
	GameMessage m = message(MSG_DO_SPECIAL_POWER_AT_LOCATION);
	m.appendIntegerArgument((int)found->power->getID());
	m.appendLocationArgument(where);
	m.appendObjectIDArgument(INVALID_ID);
	m.appendIntegerArgument(0);
	m.appendObjectIDArgument(book->getID());
	send(m);
	return Result::Sent;
}

// the diplomacy screen's tribute rows (RW 0x914B54) and its time gate (RW 0x626087)
AIActuator::Result AIActuator::tribute(int allyPlayerIndex, int amount)
{
	const Player *ally = m_logic.players().getNthPlayer(allyPlayerIndex);
	if (amount <= 0 || !ally || ally == &m_player || ally->isObserver() || ally->isDefeated() || m_player.getRelationship(ally) != ALLIES)
	{
		return Result::BadTarget;
	}
	const unsigned minutes = (unsigned)m_logic.economy().settings().numMinutesBeforePlayersCanTransferMoney;
	if (m_logic.getFrame() < minutes * (unsigned)LOGICFRAMES_PER_SECOND * 60u)
	{
		return Result::NotNow;
	}
	if ((std::uint32_t)amount > m_player.getMoney()->countMoney())
	{
		return Result::TooExpensive;
	}
	GameMessage m = message(MSG_GIVE_MONEY);
	m.appendIntegerArgument(m_player.getPlayerIndex());
	m.appendIntegerArgument(allyPlayerIndex);
	m.appendIntegerArgument(amount);
	send(m);
	return Result::Sent;
}
