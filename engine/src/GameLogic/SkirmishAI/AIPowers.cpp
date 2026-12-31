// OpenBFME. GPL-3.0. See AIPowers.h (Commander v2, phase 4; not a port).

#include "GameLogic/SkirmishAI/AIPowers.h"

#include "Common/SpecialPower.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameClient/ControlBarCommands.h"
#include "GameLogic/ActionManager.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AISpecialPowerInternal.h"
#include "GameLogic/Module/AISpecialPowerUpdate.h"
#include "GameLogic/Module/SpecialAbilityModules.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectFilterMatch.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SkirmishAI/AIActuator.h"
#include "GameLogic/SkirmishAI/AIKnowledge.h"

#include <algorithm>

using namespace AISpecialPowerDetail;

namespace
{
constexpr int kAround = 280;       // what a power without a circle reaches from its owner
constexpr int kCircle = 100;       // the circle of a power at a place that shows none
constexpr int kReach = 300;        // the range of one that has none
constexpr int kSquadHalf = 40;     // a horde whose middle is this far outside is half inside
constexpr int kStep = 60;          // so far he walks for it
constexpr int kLongRange = 10000;  // the data's "no limit"
constexpr int kLeastNeed = 150;    // resources
constexpr int kShortReload = 300;  // frames: a strike this quick is used on the men of a horde as well
constexpr int kLastStand = 40;     // percent of his health: from here he uses what he has
constexpr int kLastStandNeed = 400;
constexpr int kDearest = 1500;     // resources: no blow takes more than this
constexpr int kHordeWounds = 250;  // per mille of a horde's loss that healing gives back: the dead stay dead

struct Power
{
	const AIActuator::Button *button = nullptr;
	const SpecialPowerTemplate *power = nullptr;
	AIPowers::Use use = AIPowers::Use::None;
	bool archers = false; // Teach: they alone learn from it
	bool atOnce = true;   // no ability module: nothing is unpacked, nobody walks
	int radius = 0;
	int range = 0;
};

int whole(float v)
{
	return SimMath::truncToInt32(v);
}

int apart(const AICombatModel::Squad &a, const AICombatModel::Squad &b)
{
	return AICombatModel::dist2d(a.x, a.y, b.x, b.y);
}

Power read(const Object &unit, const AIActuator::Button &b)
{
	using Use = AIPowers::Use;
	Power p;
	p.button = &b;
	if (!b.button || b.state != ButtonState::Enabled || (b.button->m_command != GUI_COMMAND_SPECIAL_POWER && b.button->m_command != GUI_COMMAND_SPECIAL_POWER_FROM_COMMAND_CENTER) || !TheSpecialPowerStore)
	{
		return p;
	}
	p.power = TheSpecialPowerStore->findSpecialPowerTemplate(b.button->m_specialPowerName);
	const std::uint32_t asks = b.button->m_options;
	if (!p.power || (asks & (COMMAND_OPTION_NONPRESSABLE | COMMAND_OPTION_ALLOW_SHRUBBERY_TARGET | COMMAND_OPTION_ALLOW_ROCK_TARGET)) != 0)
	{
		return p;
	}
	const bool enemy = (asks & COMMAND_OPTION_NEED_TARGET_ENEMY_OBJECT) != 0, place = (asks & COMMAND_OPTION_NEED_TARGET_POS) != 0;
	const bool other = (asks & (COMMAND_OPTION_NEED_TARGET_NEUTRAL_OBJECT | COMMAND_OPTION_NEED_TARGET_ALLY_OBJECT)) != 0;
	int hint = -1;
	bool mounts = false;
	for (const ThingTemplate::Nugget &n : unit.getTemplate()->getFinalOverride()->behaviorModules().nuggets())
	{
		if (const auto *ai = dynamic_cast<const AISpecialPowerUpdateModuleData *>(n.data.get()); ai && ai->m_commandButtonName == b.button->m_name)
		{
			hint = ai->m_specialPowerAIType;
			p.radius = std::max(p.radius, whole(ai->m_specialPowerRadius));
			p.range = ai->m_specialPowerRange > 0.0f ? whole(ai->m_specialPowerRange) : p.range;
		}
		if (const auto *own = dynamic_cast<const SpecialAbilityUpdateModuleData *>(n.data.get()); own && own->m_specialPowerTemplate && own->m_specialPowerTemplate->getName() == p.power->getName())
		{
			p.atOnce = false;
			mounts = mounts || dynamic_cast<const ToggleMountedSpecialAbilityUpdateModuleData *>(own);
			if (p.range == 0 && own->m_startAbilityRange < (float)kLongRange)
			{
				p.range = whole(own->m_startAbilityRange);
			}
		}
	}
	if (p.power->getRadiusCursorRadius() > 0.0f) // the circle that the player sees
	{
		p.radius = whole(p.power->getRadiusCursorRadius());
	}
	if (p.power->m_maxCastRange > 0.0f)
	{
		p.range = whole(p.power->m_maxCastRange);
	}
	if (p.power->getSpecialPowerType() == 0x1A || p.power->getSpecialPowerType() == 0x1D) // takes a building
	{
		return p;
	}
	if (mounts)
	{
		return p;
	}
	switch (hint)
	{
	case AISP_GIVEXP_AOE:
	case AISP_LEGOLAS_TRAINARCHERS:
		p.use = Use::Teach;
		p.archers = hint == AISP_LEGOLAS_TRAINARCHERS;
		break;
	case AISP_SELFAOEHEALHEROS:
	case AISP_HEAL_AOE:
		p.use = Use::Heal;
		break;
	case AISP_ENEMY_TYPE_KILLER_STRUCTURES:
		p.use = Use::Break;
		break;
	case AISP_TARGETAOE_SUMMON:
	case AISP_GOBLINKING_CALLOFTHEDEEP:
		p.use = Use::Call;
		break;
	case AISP_SPELLBOOK_SHROUD_REVEAL:
	case AISP_TAME_THE_BEAST:
	case AISP_DOMINATE_TROLL:
	case AISP_TOGGLE_MOUNTED: // not a horse: a disguise
	case AISP_TOGGLE_MELEE_AND_RANGE:
	case AISP_TOGGLE_SIEGE:
	case AISP_CAPTURE_BUILDING:
		break;
	default:
		if (enemy)
		{
			p.use = p.radius > 0 ? Use::Blast : Use::Strike;
		}
		else if (place)
		{
			p.use = Use::Blast;
		}
		else if (!other && b.button->m_command != GUI_COMMAND_SPECIAL_POWER_TOGGLE && b.button->m_toggleButtonName.empty() && p.power->getReloadTime() >= 50)
		{
			p.use = Use::Rouse;
		}
		break;
	}
	return p;
}

// resources of those of `squads` whose middle is in the circle, or nearly
template <typename Worth> long long inCircle(const AIPowers::Squads &squads, int x, int y, int radius, Worth worth)
{
	long long sum = 0;
	for (const AICombatModel::Squad *s : squads)
	{
		if (AICombatModel::dist2d(s->x, s->y, x, y) <= radius + (s->memberCount > 1 ? kSquadHalf : 0))
		{
			sum += worth(*s);
		}
	}
	return sum;
}

long long wounds(const AICombatModel::Squad &s)
{
	const long long lost = (long long)s.fighter.cost * std::max(0, s.maxHp - s.hp) / std::max(1, s.maxHp);
	return s.memberCount > 1 ? lost * kHordeWounds / 1000 : lost;
}
} // namespace

AIPowers::Pressed AIPowers::use(const GameLogic &logic, const AIKnowledge &known, const Object &unit, const AICombatModel::Squad &me, const Squads &own, const Squads &foes, const Tuning &tuning, AIActuator &act)
{
	if (!unit.getTemplate())
	{
		return Pressed::Nothing;
	}
	const std::vector<AIActuator::Button> buttons = act.buttons(unit.getID());
	auto worth = [](const AICombatModel::Squad &s) { return s.isStructure ? 0LL : s.value / 1000; };
	const bool lastStand = me.maxHp > 0 && (long long)me.hp * 100 < (long long)me.maxHp * kLastStand && me.memberCount <= 1;

	int best = -1;
	bool atOnce = false;
	long long bestGain = 0;
	AIActuator::Target bestTarget;
	for (const AIActuator::Button &b : buttons)
	{
		const Power p = read(unit, b);
		if (p.use == Use::None)
		{
			continue;
		}
		const long long reload = (long long)p.power->getReloadTime();
		long long need = (kLeastNeed + reload * 2 / 3) * tuning.need / 1000;
		if (lastStand && p.use != Use::Teach)
		{
			need = need * kLastStandNeed / 1000;
		}
		const int reach = (p.range > 0 ? p.range : kReach) + kStep, circle = p.radius > 0 ? p.radius : kCircle;
		const std::uint32_t asks = b.button->m_options;
		const bool takesPlace = (asks & COMMAND_OPTION_NEED_TARGET_POS) != 0;
		long long gain = 0;
		AIActuator::Target target;
		auto consider = [&](long long value, const AIActuator::Target &at) {
			if (value > gain)
			{
				gain = value;
				target = at;
			}
		};
		auto strikes = [&](const AICombatModel::Squad &foe) { // the button turns green over him
			const AIKnowledge::Record *seen = known.find(foe.id);
			Object *live = seen && seen->state == AIKnowledge::State::Visible ? logic.findObjectByID(foe.id) : nullptr;
			bool unported = false;
			return live && (ActionManager::canDoSpecialPowerAtObject(const_cast<Object &>(unit), live, CMD_FROM_PLAYER, p.power, asks, true, &unported) || unported);
		};
		switch (p.use)
		{
		case Use::Rouse:
			gain = inCircle(foes, me.x, me.y, std::max({ p.radius, me.range, kAround }), worth);
			need = std::min(need, std::max<long long>(kLeastNeed, me.value / 2000)); // most of them are for himself alone: enough for him to fight
			break;
		case Use::Call:
		{
			const AICombatModel::Squad *nearest = nullptr;
			for (const AICombatModel::Squad *f : foes)
			{
				if (!f->isStructure && (!nearest || apart(me, *f) < apart(me, *nearest)))
				{
					nearest = f;
				}
			}
			if (nearest && apart(me, *nearest) <= kAround + kReach)
			{
				gain = inCircle(foes, me.x, me.y, kAround + kReach, worth);
				const int d = std::max(1, apart(me, *nearest)), walk = std::min(d / 2, std::max(0, reach - 2 * kStep));
				target = AIActuator::Target::at((float)(me.x + (nearest->x - me.x) * walk / d), (float)(me.y + (nearest->y - me.y) * walk / d));
			}
			break;
		}
		case Use::Strike:
			for (const AICombatModel::Squad *f : foes)
			{
				const long long all = std::min<long long>(worth(*f), kDearest), value = f->memberCount > 1 && me.memberCount <= 1 ? all / f->memberCount : all; // a volley of many hits many
				if (value > gain && apart(me, *f) <= reach && (f->memberCount <= 1 || reload <= kShortReload) && strikes(*f))
				{
					consider(value, AIActuator::Target::of(f->id));
				}
			}
			need = std::min<long long>(need, reload <= kShortReload ? 1 : kLeastNeed);
			break;
		case Use::Blast:
			for (const AICombatModel::Squad *f : foes)
			{
				if (f->isStructure || apart(me, *f) > reach)
				{
					continue;
				}
				const long long value = inCircle(foes, f->x, f->y, circle, worth);
				if (value > gain && (takesPlace || strikes(*f)))
				{
					consider(value, takesPlace ? AIActuator::Target::at((float)f->x, (float)f->y) : AIActuator::Target::of(f->id));
				}
			}
			break;
		case Use::Break:
			for (const AICombatModel::Squad *f : foes)
			{
				if (f->isStructure && apart(me, *f) <= reach + 2 * kStep && f->fighter.cost > gain && strikes(*f))
				{
					consider(f->fighter.cost, AIActuator::Target::of(f->id));
				}
			}
			need = std::min<long long>(need, kLeastNeed);
			break;
		case Use::Teach:
		case Use::Heal:
		{
			auto value = [&](const AICombatModel::Squad &s) {
				return p.use == Use::Heal ? wounds(s) : &s == &me || (p.archers && !s.isRanged) ? 0LL : s.value / 1000;
			};
			if (!takesPlace)
			{
				gain = inCircle(own, me.x, me.y, p.radius > 0 ? p.radius : kAround, value);
			}
			for (const AICombatModel::Squad *s : own)
			{
				if (takesPlace && apart(me, *s) <= reach)
				{
					consider(inCircle(own, s->x, s->y, circle, value), AIActuator::Target::at((float)s->x, (float)s->y));
				}
			}
			break;
		}
		default:
			break;
		}
		if (gain >= need && gain * 1000 / std::max(1LL, need) > bestGain)
		{
			bestGain = gain * 1000 / std::max(1LL, need);
			best = b.slot;
			atOnce = p.atOnce;
			bestTarget = target;
		}
	}
	if (best < 0 || act.press({ unit.getID() }, best, bestTarget) != AIActuator::Result::Sent)
	{
		return Pressed::Nothing;
	}
	return atOnce ? Pressed::AtOnce : Pressed::TakesTime;
}
