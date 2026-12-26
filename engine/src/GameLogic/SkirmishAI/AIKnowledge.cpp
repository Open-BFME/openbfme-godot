// OpenBFME. GPL-3.0. See AIKnowledge.h (Commander v2; not a port).

#include "GameLogic/SkirmishAI/AIKnowledge.h"

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/StateHash.h"
#include "Common/Thing/ThingFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/AI/AIXfer.h"
#include "GameLogic/Economy.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Object/ExperienceTracker.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SkirmishAI/AIFair.h"
#include "GameLogic/SkirmishAI/ArmyValue.h"

#include <cmath>
#include <set>

namespace
{
// what a player would call a thing of the game: false for scenery, projectiles, markers and the men of a horde
bool kindOf(const Object &obj, AIKnowledge::Kind &out)
{
	static const int crate = ObjectTemplateInfoBuilder::kindOfIndex("CRATE"), selectable = ObjectTemplateInfoBuilder::kindOfIndex("SELECTABLE"),
					 structure = ObjectTemplateInfoBuilder::kindOfIndex("STRUCTURE"), hero = ObjectTemplateInfoBuilder::kindOfIndex("HERO");
	auto is = [&obj](int kind) { return kind >= 0 && obj.isKindOf((unsigned)kind); };
	if (is(crate))
	{
		out = AIKnowledge::Kind::Pickup;
		return true;
	}
	if (!is(selectable))
	{
		return false;
	}
	if (is(structure))
	{
		out = AIKnowledge::Kind::Structure;
		return true;
	}
	if (!obj.getAIUpdateInterface())
	{
		return false;
	}
	if (const Object *horde = obj.getHordeObject(false); horde && horde != &obj)
	{
		return false;
	}
	out = is(hero) ? AIKnowledge::Kind::Hero : AIKnowledge::Kind::Unit;
	return true;
}

bool stands(AIKnowledge::Kind kind)
{
	return kind == AIKnowledge::Kind::Structure || kind == AIKnowledge::Kind::Pickup;
}
} // namespace

const AIKnowledge::Record *AIKnowledge::find(ObjectID id) const
{
	const auto it = m_records.find(id);
	return it != m_records.end() ? &it->second : nullptr;
}

void AIKnowledge::update(const GameLogic &logic, const Player &viewer)
{
	const std::uint32_t now = logic.getFrame();
	std::set<ObjectID> met; // the records whose object the player sees or remembers this frame
	for (const Object *o = logic.getFirstObject(); o; o = o->getNextObject())
	{
		Kind kind = Kind::Unit;
		if (!kindOf(*o, kind))
		{
			continue;
		}
		const Player *owner = o->getControllingPlayer();
		if (owner && (owner == &viewer || viewer.getRelationship(owner) == ALLIES))
		{
			m_records.erase(o->getID()); // ours now (captured, converted)
			continue;
		}
		const AIFair::Knowledge known = AIFair::knowledgeOf(logic, viewer, *o);
		if (known == AIFair::Knowledge::Hidden)
		{
			continue;
		}
		met.insert(o->getID());
		const auto [it, isNew] = m_records.try_emplace(o->getID());
		Record &r = it->second;
		if (isNew)
		{
			r.firstSeen = now;
		}
		if (known == AIFair::Knowledge::Remembered && !isNew)
		{
			r.state = State::Remembered; // what is known of it is what was seen, not what it is
			continue;
		}
		r.tmpl = o->getTemplate();
		r.owner = owner ? owner->getPlayerIndex() : -1;
		r.kind = kind;
		r.position = *o->getPosition();
		r.angle = o->getOrientation();
		r.placeEmpty = false;
		if (known == AIFair::Knowledge::Remembered)
		{
			r.state = State::Remembered; // drawn in the fog and never looked at: that it stands there, and no more
			continue;
		}
		const ArmyValue::Strength strength = ArmyValue::strengthOf(*o);
		const ExperienceTracker *experience = o->getExperienceTracker();
		r.state = State::Visible;
		r.underConstruction = o->isUnderConstruction();
		r.men = strength.living;
		r.permille = strength.permille();
		r.milliValue = ArmyValue::milliValue(*o);
		r.hitPoints = kind == Kind::Structure && o->getBodyModule() ? std::max(1, SimMath::truncToInt32(o->getBodyModule()->getMaxHealth())) : 0;
		r.earning = kind == Kind::Structure ? std::clamp(SimMath::truncToInt32(SimMath::mulf32(logic.economy().productionMoneyProduct(*o), 1000.0f)), 0, kMostEarning) : 1000;
		r.rank = experience ? experience->getRank() : 0;
		r.upgrades = o->getUpgradeMask();
		r.lastSeen = now;
	}
	for (auto it = m_records.begin(); it != m_records.end();)
	{
		Record &r = it->second;
		if (met.count(it->first) != 0)
		{
			++it;
			continue;
		}
		const bool looking = AIFair::isCellClear(logic, viewer, r.position.x, r.position.y);
		if (r.state == State::Visible)
		{
			// in sight a frame ago. It ended in sight only if its place is still looked at; else it slipped away, whatever became of it
			const Object *o = logic.findObjectByID(it->first);
			if (looking && (!o || o->isDestroyed() || o->isEffectivelyDead()))
			{
				it = m_records.erase(it);
				continue;
			}
			r.state = stands(r.kind) ? State::Remembered : State::Lost;
		}
		else if (looking)
		{
			if (stands(r.kind))
			{
				it = m_records.erase(it); // somebody looks, and it is not there any more
				continue;
			}
			r.placeEmpty = true;
		}
		++it;
	}
}

void AIKnowledge::crc(StateHasher &h) const
{
	h.addU32((std::uint32_t)m_records.size());
	for (const auto &[id, r] : m_records)
	{
		h.addU32(id);
		h.addU32(r.tmpl->getTemplateID());
		h.addI32(r.owner);
		h.addU32((std::uint32_t)r.kind | (std::uint32_t)r.state << 8 | (r.underConstruction ? 1u << 16 : 0u) | (r.placeEmpty ? 1u << 17 : 0u));
		h.addFloat(r.position.x);
		h.addFloat(r.position.y);
		h.addFloat(r.position.z);
		h.addFloat(r.angle);
		h.addI32(r.men);
		h.addI32(r.permille);
		h.addU64((std::uint64_t)r.milliValue);
		h.addI32(r.hitPoints);
		h.addI32(r.earning);
		h.addI32(r.rank);
		for (unsigned i = 0; i < UpgradeMaskType::activeWords(); ++i)
		{
			h.addU32(r.upgrades.words[i]);
		}
		h.addU32(r.firstSeen);
		h.addU32(r.lastSeen);
	}
}

void AIKnowledge::xfer(Xfer &x, const GameLogic &logic)
{
	AIXfer::map(x, m_records, 75 + 4 * UpgradeMaskType::activeWords(), [&](ObjectID &id, Record &r) {
		AIXfer::objectId(x, id, "commander: a known object");
		std::string name = r.tmpl ? r.tmpl->getName() : std::string();
		x.xferAsciiString(&name);
		x.xferInt(&r.owner);
		AIXfer::enumIn(x, r.kind, 0, (int)Kind::Pickup, "commander: a known object's kind");
		AIXfer::enumIn(x, r.state, 0, (int)State::Lost, "commander: a known object's state");
		AIXfer::coord(x, r.position);
		x.xferReal(&r.angle);
		x.xferBool(&r.underConstruction);
		x.xferInt(&r.men);
		x.xferInt(&r.permille);
		std::int64_t value = r.milliValue;
		x.xferInt64(&value);
		r.milliValue = value;
		x.xferInt(&r.hitPoints);
		x.xferInt(&r.earning);
		x.xferInt(&r.rank);
		xferUpgradeMask(x, r.upgrades, "commander: a known object's upgrades");
		x.xferUnsignedInt(&r.firstSeen);
		x.xferUnsignedInt(&r.lastSeen);
		x.xferBool(&r.placeEmpty);
		if (x.isLoading())
		{
			if (!std::isfinite(r.position.x) || !std::isfinite(r.position.y) || !std::isfinite(r.position.z) || !std::isfinite(r.angle))
			{
				throw XferException("commander: a known object's place is not a number");
			}
			r.tmpl = logic.things().findTemplate(name);
			if (!r.tmpl)
			{
				throw XferException("commander: a known object is a '" + name + "', which this game's data does not have");
			}
			AIXfer::inRange(r.owner, -1, logic.players().getPlayerCount() - 1, "commander: a known object's owner");
			AIXfer::inRange(r.men, 0, 0x7FFFFFFF, "commander: a known object's men");
			AIXfer::inRange(r.permille, 0, 0x7FFFFFFF, "commander: a known object's strength");
			AIXfer::inRange(r.hitPoints, 0, 0x7FFFFFFF, "commander: a known object's hit points");
			AIXfer::inRange(r.earning, 0, kMostEarning, "commander: a known object's production");
		}
	});
}
