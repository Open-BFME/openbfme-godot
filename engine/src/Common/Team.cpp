// OpenBFME. GPL-3.0.
// See Common/Team.h.

#include "Common/Team.h"

#include <algorithm>

#include "Common/JobSystem.h"
#include "Common/Player.h"
#include "Common/SpecialPower.h"
#include "Common/StateHash.h"
#include "Common/TeamThreats.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/Xfer.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SnapshotXfer.h"

#include <functional>
#include <stdexcept>

const std::string &Team::getName() const
{
	return m_proto->getName();
}

Player *Team::getControllingPlayer() const
{
	return m_proto->getControllingPlayer();
}

std::uint32_t Team::enemyLayerMask() const
{
	const Player *owner = getControllingPlayer();
	if (!owner || !m_teamRelations.empty() || owner->hasTeamRelationships())
	{
		return 0xFFFFFFFFu;
	}
	// getRelationship below with that team's overrides absent: this team's override for player k, else the controlling player's view of player k
	std::uint32_t mask = 0;
	for (int k = 0; k < 32; ++k)
	{
		auto it = m_playerRelations.find(k);
		const Relationship r = it != m_playerRelations.end() ? it->second : owner->relationshipToPlayerIndex(k);
		if (r == ENEMIES)
		{
			mask |= 1u << k;
		}
	}
	return mask;
}

// ZH Team.cpp:1471-1499
Relationship Team::getRelationship(const Team *that) const
{
	if (!m_teamRelations.empty() && that != nullptr)
	{
		auto it = m_teamRelations.find(that->getID());
		if (it != m_teamRelations.end())
		{
			return it->second;
		}
	}
	if (!m_playerRelations.empty() && that != nullptr)
	{
		const Player *thatPlayer = that->getControllingPlayer();
		if (thatPlayer != nullptr)
		{
			auto it = m_playerRelations.find(thatPlayer->getPlayerIndex());
			if (it != m_playerRelations.end())
			{
				return it->second;
			}
		}
	}
	return getControllingPlayer()->getRelationship(that);
}

void Team::setTeamRelationship(const Team *that, Relationship r)
{
	if (that)
	{
		m_teamRelations[that->getID()] = r;
	}
}

void Team::setPlayerRelationship(const Player *that, Relationship r)
{
	if (that)
	{
		m_playerRelations[that->getPlayerIndex()] = r;
	}
}

void Team::friend_addMember(Object *obj)
{
	obj->friend_setTeamLinks(m_tail, nullptr);
	if (m_tail)
	{
		m_tail->friend_setTeamLinks(m_tail->friend_teamPrev(), obj);
	}
	else
	{
		m_head = obj;
	}
	m_tail = obj;
	++m_count;
}

void Team::friend_removeMember(Object *obj)
{
	Object *prev = obj->friend_teamPrev(), *next = obj->friend_teamNext();
	if (prev)
	{
		prev->friend_setTeamLinks(prev->friend_teamPrev(), next);
	}
	else
	{
		m_head = next;
	}
	if (next)
	{
		next->friend_setTeamLinks(prev, next->friend_teamNext());
	}
	else
	{
		m_tail = prev;
	}
	obj->friend_setTeamLinks(nullptr, nullptr);
	--m_count;
}

// RW 0x7A3EF5
Object *Team::findSpecialPowerRecord(int powerType, const Object *caster, GameLogic &logic) const
{
	for (const SpecialPowerRecord &r : m_specialPowers)
	{
		if (r.powerType != powerType)
		{
			continue;
		}
		if (!caster)
		{
			return logic.findObjectByID(r.caster); // the first matching record only, even when its caster is gone
		}
		if (r.caster == caster->getID())
		{
			return const_cast<Object *>(caster);
		}
		// retail loops forever on this path (RW 0x7A3F1B skips its only advance); both retail callers pass null
	}
	return nullptr;
}

// RW 0x7A5582: the record joins the end of the team's list
void Team::addSpecialPowerRecord(int powerType, std::uint32_t frame, ObjectID caster)
{
	m_specialPowers.push_back(SpecialPowerRecord{ powerType, frame, caster });
}

// ---- lane RAI-POW-4: the team's threat-order list (Team + 0x13C, see Team.h) ----------------------------------------------------------------

namespace
{
// RW 0x8C1D91 (body slot 0x18): the body's health minus its max health, a negative number (a body without one counts 0, as RW 0x7A0237's null test)
float healthDeficit(const Object &o)
{
	const BodyModuleInterface *body = o.getBodyModule();
	return body ? SimMath::subf32(body->getHealth(), body->getMaxHealth()) : 0.0f;
}

// RW 0x87127D (horde interface slot 0x22C): the average position of the horde's contained members (retail also adds the members on their way into
// a garrison, the ids at interface + 0x54; the port's contain list does not hold them: INFERENCE for that one frame)
Coord3D hordeCenter(const ContainModuleInterface &contain)
{
	Coord3D center{};
	const ContainModuleInterface::ContainedItemsList *list = contain.getContainedItemsList();
	if (!list || list->empty())
	{
		return center;
	}
	float n = 0.0f;
	for (const Object *member : *list)
	{
		if (!member)
		{
			continue;
		}
		const Coord3D &p = *member->getPosition();
		center.x = SimMath::addf32(center.x, p.x);
		center.y = SimMath::addf32(center.y, p.y);
		center.z = SimMath::addf32(center.z, p.z);
		n = SimMath::addf32(n, 1.0f);
	}
	if (n == 0.0f)
	{
		return Coord3D{};
	}
	const float inv = SimMath::divf32(1.0f, n);
	return Coord3D{ SimMath::mulf32(center.x, inv), SimMath::mulf32(center.y, inv), SimMath::mulf32(center.z, inv) };
}

// RW 0x7A0141: the team's most damaged member (or horde): a member that is not dead (RW 0x7A0183's + 0x458 bit 0) or destroyed (+ 0x94 bit 0), has an
// AI (+ 0x260) and a current victim (RW 0x668303) is measured by its body's health minus max health (slot 0x18). A HORDE member (RW 0x693A1A(0)) is
// measured by its horde interface's summed member deficits (slot 0x268) and its centre (slot 0x22C), a soldier inside a horde not at all; a horde with a free slot (slot 0x17C's capacity above
// slot 0x180(0)'s count) counts up `outCount`. The most negative deficit wins (strictly; the first member on a tie); its id and position are the
// order's target. RW 0x7A01E8 / 0x7A0249 accumulate a separate total, returned at RW 0x7A0291 (zero with no eligible members).
float teamThreatTarget(Team &team, GameLogic &logic, Coord3D &outPos, ObjectID &outTarget, int &outCount)
{
	outCount = 0;
	outTarget = INVALID_ID;
	outPos = Coord3D{};
	float total = 0.0f;
	float best = -0.00024402147391811013f; // RW 0xC31518
	// RW 0x66362D / 0x6632C9: retail's member list is newest first (RW 0x68AD89 links at the head), the port's is its reverse
	for (Object *m = team.getLastMember(); m; m = m->friend_teamPrev())
	{
		if (m->isEffectivelyDead() || m->isDestroyed())
		{
			continue;
		}
		AIUpdateInterface *ai = m->getAIUpdateInterface();
		if (!ai || !ai->currentVictim())
		{
			continue;
		}
		float value = 0.0f;
		Coord3D position{};
		// RW 0x693A1A(0): the HORDE itself or a member inside one. RW 0x68C866 then asks the member's own contain, so a soldier in the team (no contain)
		// adds nothing to the total and never wins (RW 0x7A01CE jumps to the compare with a value that cannot be below the best)
		if (m->getHordeObject(false))
		{
			ContainModuleInterface *contain = m->getContain();
			HordeContainInterface *horde = contain ? contain->getHordeContainInterface() : nullptr;
			if (horde)
			{
				value = 0.0f;
				if (contain->getContainedItemsList())
				{
					for (const Object *member : *contain->getContainedItemsList())
					{
						if (member)
						{
							value = SimMath::addf32(value, healthDeficit(*member)); // RW 0x86EAD0: the members' deficits, fadd each
						}
					}
				}
				// RW 0x86EB1D..0x86EB56: contained list first, then entering IDs in tree order.
				for (ObjectID id : horde->membersEntering())
				{
					if (const Object *member = logic.findObjectByID(id))
					{
						value = SimMath::addf32(value, healthDeficit(*member));
					}
				}
				if (horde->getSlotCapacity() > (int)horde->countWithEntering()) // RW 0x86C8DE > RW 0x8706DF
				{
					++outCount;
				}
				position = hordeCenter(*contain);
			}
			else
			{
				continue; // RW 0x7A01CE: no horde interface reads the initialized 0 and never wins
			}
		}
		else
		{
			value = healthDeficit(*m);
			position = *m->getPosition();
		}
		total = SimMath::addf32(total, value); // RW 0x7A01E8 / 0x7A0249: PC24 add and float store per member
		if (best > value)
		{
			best = value;
			outTarget = m->getID();
			outPos = position;
		}
	}
	return total;
}

thread_local const TeamThreats *t_threats = nullptr;
} // namespace

TeamThreat TeamThreat::of(Team &team, GameLogic &logic)
{
	TeamThreat t;
	t.total = teamThreatTarget(team, logic, t.position, t.target, t.openHordes);
	return t;
}

TeamThreats::TeamThreats(GameLogic &logic, const std::vector<Team *> &teams)
	: m_outer(t_threats)
{
	for (Team *t : teams)
	{
		if (t->getFirstMember())
		{
			m_threats.emplace_back(t, TeamThreat());
		}
	}
	JobSystem::logic().parallelFor(m_threats.size(), 1, [this, &logic](size_t, size_t begin, size_t end) {
		for (size_t i = begin; i < end; ++i)
		{
			m_threats[i].second = TeamThreat::of(*const_cast<Team *>(m_threats[i].first), logic);
		}
	});
	std::sort(m_threats.begin(), m_threats.end(), [](const auto &a, const auto &b) { return std::less<const Team *>()(a.first, b.first); }); // for find alone
	t_threats = this;
}

TeamThreats::~TeamThreats()
{
	t_threats = m_outer;
}

const TeamThreat *TeamThreats::find(const Team &team)
{
	if (!t_threats)
	{
		return nullptr;
	}
	const auto &all = t_threats->m_threats;
	const auto it = std::lower_bound(all.begin(), all.end(), &team, [](const auto &a, const Team *t) { return std::less<const Team *>()(a.first, t); });
	return it != all.end() && it->first == &team ? &it->second : nullptr;
}

// RW 0x7A1C5E: the list node at `index` goes (the registry is not touched)
void Team::eraseOrder(std::size_t index)
{
	if (index < m_orders.size())
	{
		m_orders.erase(m_orders.begin() + (long)index);
	}
}

// RW 0x7A2004: node + 0x14 (the timestamp) + 0xBB8 (3000 frames) below the frame => erased
void Team::expireOrders(std::uint32_t frame)
{
	for (size_t i = m_orders.size(); i-- > 0;)
	{
		if (m_orders[i].timestamp + 0xBB8u < frame)
		{
			m_orders.erase(m_orders.begin() + (long)i);
		}
	}
}

// RW 0x7A59CB (the team's vslot 0x14, called at the end of Team::updateState RW 0x7A208C): the threat record. The 0x11 orders are the ones RW
// 0x9E691D (ATTACK_HEAL_AOE) consumes; 0x1A is the lighter / larger-team order. A matching order already in the list (same type near the position within
// 300.0, RW 0x7A14EE; or same type and target id, RW 0x7A159B) is not added again.
void Team::updateThreatOrder(GameLogic &logic)
{
	const TeamThreat *prepared = TeamThreats::find(*this); // lane UBER-MT: made before the pass in an Enhanced game
	const TeamThreat threat = prepared ? *prepared : TeamThreat::of(*this, logic);
	const Coord3D position = threat.position;
	const ObjectID target = threat.target;
	const int count = threat.openHordes;
	const float value = threat.total;
	Order order; // RW 0x7A0060: + 4 type 0, + 8 0xFF, + 0xA 0x2004, the rest 0
	order.flags = 0xFF;
	if (!(value >= -2500.0f)) // RW 0x7A5A16's ja: -2500 > value, i.e. a deficit above 2500
	{
		order.command = 0x1A;
		order.flags = 0;
	}
	else if (count > 6)
	{
		order.command = 0x1A;
		order.flags = 0;
	}
	else if (!(value >= -1500.0f)) // RW 0x7A5A2A: -1500 > value
	{
		order.command = 0x1A;
		order.flags = 0x0F;
	}
	else if (count > 3)
	{
		order.command = 0x1A;
		order.flags = 0x0F;
	}
	else if (!(value >= -50.0f)) // RW 0x7A5A3E's jbe: -50 <= value answers no
	{
		order.command = 0x11;
		order.flags = 0xFF;
	}
	else
	{
		return;
	}
	order.flagsWord = 0x2004; // RW 0x7A0060, then RW 0x7A5A62's | 0x10
	order.flagsWord |= 0x10;
	if (target != INVALID_ID)
	{
		for (const Order &o : m_orders) // RW 0x7A159B: the same type against the same target id
		{
			if (o.command == order.command && o.hasTarget() && o.target == target)
			{
				return;
			}
		}
		order.flagsWord = (order.flagsWord & 0x1FFF) | 0x4000; // RW 0x7A5AE6: replace the payload kind
		order.target = target;
	}
	else
	{
		const float radius = 300.0f; // RW 0xBD9E90
		for (const Order &o : m_orders) // RW 0x7A14EE: the same type near the position
		{
			if (o.command != order.command || !o.hasPosition())
			{
				continue;
			}
			const float dx = SimMath::subf32(o.position.x, position.x), dy = SimMath::subf32(o.position.y, position.y),
				dz = SimMath::subf32(o.position.z, position.z);
			const float d2 = SimMath::addf32(SimMath::addf32(SimMath::mulf32(dz, dz), SimMath::mulf32(dy, dy)), SimMath::mulf32(dx, dx));
			if (SimMath::mulf32(radius, radius) > d2)
			{
				return;
			}
		}
		order.flagsWord = (order.flagsWord & 0x1FFF) | 0x8000; // RW 0x7A5AA3: replace the payload kind
		order.position = position;
	}
	m_orders.push_back(order); // RW 0x7A5568
}

void Team::crc(StateHasher &h) const
{
	h.addU32(m_id);
	h.addI32(m_proto ? m_proto->getID() : 0); // the team-to-prototype association (ids are handed out in creation order)
	h.addU32(m_count);
	for (const Object *o = m_head; o; o = o->friend_teamNext())
	{
		h.addU32(o->getID());
	}
	h.addU32((std::uint32_t)m_teamRelations.size());
	for (const auto &kv : m_teamRelations)
	{
		h.addU32(kv.first);
		h.addI32((int)kv.second);
	}
	h.addU32((std::uint32_t)m_playerRelations.size());
	for (const auto &kv : m_playerRelations)
	{
		h.addI32(kv.first);
		h.addI32((int)kv.second);
	}
	if (m_hadMembers)
	{
		h.addU32(0x128u); // lane CAMP-1: + 0x128, hashed when set
	}
	if (m_scriptThreatDeadline != 0)
	{
		h.addU32(0x120u); // lane THREATLEVEL-1: + 0x120 / + 0x124, hashed once a refresh armed the deadline (a game without threat scripts keeps its hash)
		h.addU32(m_scriptThreatDeadline);
		h.addFloat(m_scriptThreat);
	}
	if (m_script.active) // lane CAMP-1H: the script state, hashed once the team is active (an inactive team never changes it)
	{
		h.addBool(m_script.created);
		h.addBool(m_script.ready);
		h.addBool(m_script.checkEnemySighted);
		h.addBool(m_script.seeEnemy);
		h.addBool(m_script.prevSeeEnemy);
		h.addBool(m_script.wasIdle);
		h.addI32(m_script.destroyThreshold);
		h.addI32(m_script.curUnits);
		for (int i = 0; i < 32; ++i)
		{
			h.addBool(m_script.attemptGeneric[i]);
			h.addU32(m_script.genericNextFrame[i]);
		}
	}
	if (!m_state.empty() || !m_customStates.empty()) // lane SCRIPT-2: hashed once a script set them
	{
		h.addString(m_state);
		h.addU32((std::uint32_t)m_customStates.size());
		for (const std::string &c : m_customStates)
		{
			h.addString(c);
		}
	}
	if (m_teamTarget != 0) // lane SCRIPT-3: hashed once a hunt set it
	{
		h.addU32(0x114u);
		h.addU32(m_teamTarget);
	}
	if (m_currentWaypoint != -1) // lane SCRIPT-3: hashed once a team path set it
	{
		h.addU32(0x6Cu);
		h.addI32(m_currentWaypoint);
	}
	if (!m_specialPowers.empty()) // lane RAI-POW: + 0x140, hashed once a power registered (games that never cast it keep their hash)
	{
		h.addU32(0x140u);
		h.addU32((std::uint32_t)m_specialPowers.size());
		for (const SpecialPowerRecord &r : m_specialPowers)
		{
			h.addI32(r.powerType);
			h.addU32(r.frame);
			h.addU32(r.caster);
		}
	}
	if (!m_orders.empty()) // lane RAI-POW-4: + 0x13C, hashed once an order exists (a game whose teams never fought keeps its hash)
	{
		h.addU32(0x13Cu);
		h.addU32((std::uint32_t)m_orders.size());
		for (const Order &o : m_orders)
		{
			h.addI32(o.command);
			h.addU32(o.flags);
			h.addU32(o.flagsWord);
			h.addU32(o.timestamp);
			h.addFloat(o.position.x);
			h.addFloat(o.position.y);
			h.addFloat(o.position.z);
			h.addU32(o.target);
		}
	}
	if (m_aiRecruitableOverrideSet) // lane PORT-40: + 0x110 / + 0x111, hashed once a script action set them (RW 0x7C199C / RW 0x7C0C3E)
	{
		h.addU32(0x110u);
		h.addBool(m_aiRecruitableOverride);
	}
}

// ---- TeamFactory ------------------------------------------------------------------------------------------------------
void TeamFactory::clear()
{
	m_teams.clear();
	m_prototypes.clear();
	m_byName.clear();
	m_nextTeamID = 1;
	m_nextPrototypeID = 1;
	m_pendingCreateActions.clear();
}

TeamPrototype *TeamFactory::initTeam(const std::string &name, Player *owner, bool singleton, const Dict *dict)
{
	if (findTeamPrototype(owner ? owner->getPlayerName() : std::string(), name))
	{
		throw std::runtime_error("TeamFactory::initTeam: team '" + name + "' already exists"); // ZH DEBUG_ASSERTCRASH "team already exists"
	}
	m_prototypes.push_back(std::make_unique<TeamPrototype>(name, owner, singleton, m_nextPrototypeID++, dict));
	TeamPrototype *tp = m_prototypes.back().get();
	m_byName.emplace(name, m_prototypes.size() - 1);
	if (singleton)
	{
		createTeam(tp); // ZH createInactiveTeam(name)
	}
	return tp;
}

Team *TeamFactory::createTeam(TeamPrototype *proto, bool activate)
{
	if (proto->getIsSingleton() && !proto->m_teams.empty())
	{
		Team *t = proto->m_teams.front(); // a singleton prototype has exactly one team
		runCreateActions(proto); // lane TEAMEVENTS-1: RW 0x7A6ED8 .. 0x7A6F21
		if (activate)
		{
			t->setActive();
		}
		return t;
	}
	m_teams.emplace_back(proto, m_nextTeamID++);
	Team *t = &m_teams.back();
	proto->m_teams.push_back(t);
	// lane CAMP-1H: the constructor (RW 0x7A6C91 -> RW 0x7A6E0D): + 0x60 when the prototype has an EnemySighted (+ 0x1FC) or AllClear (+ 0x200) script
	const TeamTemplateScripts &ts = proto->templateScripts();
	t->scriptState().checkEnemySighted = !ts.enemySighted.empty() || !ts.allClear.empty();
	runCreateActions(proto); // lane TEAMEVENTS-1: RW 0x7A6F65 .. 0x7A6FB2
	if (activate)
	{
		t->setActive();
	}
	return t;
}

// lane TEAMEVENTS-1: RW 0x7A6E8E's "if (prototype + 0x240) { script = RW 0x758ECB(owner, + 0x23C); if (script) RW 0x60D053(...) }"
void TeamFactory::runCreateActions(TeamPrototype *proto)
{
	if (!proto->templateScripts().executeActionsOnCreate)
	{
		return;
	}
	if (!m_createActionsHook || !m_createActionsHook(*proto))
	{
		m_pendingCreateActions.push_back(proto);
	}
}

std::vector<TeamPrototype *> TeamFactory::takePendingCreateActions()
{
	std::vector<TeamPrototype *> out;
	out.swap(m_pendingCreateActions);
	return out;
}

const TeamTemplateScripts &TeamPrototype::templateScripts() const
{
	if (!m_scripts)
	{
		// RW 0x7A2C96: a missing key leaves the field empty / 0 (the AsciiString / int / real reads RW 0x714E6D / 0x714A98 / 0x714ACA)
		auto ts = std::make_unique<TeamTemplateScripts>();
		ts->onCreate = m_dict.getAsciiString("teamOnCreateScript");
		ts->eventsList = m_dict.getAsciiString("teamEventsList");
		ts->onIdle = m_dict.getAsciiString("teamOnIdleScript");
		ts->initialIdleFrames = m_dict.getInt("teamInitialIdleSeconds") * 5; // RW 0x7A373B: x [0xD9F608] (5 frames a second)
		ts->enemySighted = m_dict.getAsciiString("teamEnemySightedScript");
		ts->allClear = m_dict.getAsciiString("teamAllClearScript");
		ts->onUnitDestroyed = m_dict.getAsciiString("teamOnUnitDestroyedScript");
		ts->onDestroyed = m_dict.getAsciiString("teamOnDestroyedScript");
		ts->destroyedThreshold = m_dict.getReal("teamDestroyedThreshold");
		for (int i = 0; i < 32; ++i)
		{
			ts->generic[i] = m_dict.getAsciiString("teamGenericScriptHook" + std::to_string(i)); // "%s%d" (RW 0xC1222C)
		}
		ts->productionCondition = m_dict.getAsciiString("teamProductionCondition"); // lane TEAMEVENTS-1: RW 0x7A389E
		ts->executeActionsOnCreate = m_dict.getBool("teamExecutesActionsOnCreate"); // RW 0x7A38D0
		m_scripts = std::move(ts);
	}
	return *m_scripts;
}

TeamPrototype *TeamFactory::findTeamPrototype(const std::string &name) const
{
	auto it = m_byName.find(name); // the first of that name (multimap: insertion order among equal keys)
	return it == m_byName.end() ? nullptr : m_prototypes[it->second].get();
}

TeamPrototype *TeamFactory::findTeamPrototype(const std::string &ownerName, const std::string &name) const
{
	const auto range = m_byName.equal_range(name);
	for (auto it = range.first; it != range.second; ++it)
	{
		TeamPrototype *tp = m_prototypes[it->second].get();
		const Player *owner = tp->getControllingPlayer();
		if ((owner ? owner->getPlayerName() : std::string()) == ownerName)
		{
			return tp;
		}
	}
	return nullptr;
}

// TARGET RW 0x7A7483 (TeamFactory::findTeam): the name is split at the first '/' (RW 0x72C643) into an owner part and a team part and the
// prototype is looked up by both (RW 0x7A7147): the maps write an object's originalOwner as "Owner/teamName" (e.g. "PlyrCivilian/
// teamPlyrCivilian", "/team" for the neutral player's team). A name without '/' is the plain prototype name (ZH; used for the per-player
// default team "team" + name). The lookup compares the owner part with the prototype's owner NAME; retail's exact comparison (case) is
// not recovered, a case-sensitive one is used (NAMEKEY identity, stop S-150).
// ZH TeamFactory::findTeam (Team.cpp:394-407): the first team of the prototype; a NON-singleton prototype with no team yet gets one made
// (createInactiveTeam), so an object owned by a script team ("IC - Area 1 - Mordor - A") has a real team owned by the prototype's player.
Team *TeamFactory::findTeam(const std::string &name)
{
	const size_t slash = name.find('/');
	const std::string teamName = slash == std::string::npos ? name : name.substr(slash + 1);
	TeamPrototype *tp = slash == std::string::npos ? findTeamPrototype(teamName) : findTeamPrototype(name.substr(0, slash), teamName);
	if (!tp)
	{
		return nullptr;
	}
	// lane CAMP-1: RW 0x759FDA answers the prototype's list head (+ 0x334), the newest instance (a reinforcement team made by a script, not an older one)
	Team *t = tp->getNewestTeam();
	if (!t && !tp->getIsSingleton())
	{
		t = createTeam(tp);
	}
	return t;
}

Team *TeamFactory::findTeamByID(TeamID id) const
{
	if (id == TEAM_ID_INVALID)
	{
		return nullptr;
	}
	for (const Team &t : m_teams)
	{
		if (t.getID() == id)
		{
			return const_cast<Team *>(&t);
		}
	}
	return nullptr;
}

void TeamFactory::crc(StateHasher &h) const
{
	// the id counters are state (the next team / prototype created gets them); the prototype's dict is configuration, immutable after initTeam
	h.addU32(m_nextTeamID);
	h.addI32(m_nextPrototypeID);
	h.addU32((std::uint32_t)m_prototypes.size());
	for (const auto &p : m_prototypes)
	{
		h.addI32(p->getID());
		h.addString(p->getName());
		h.addI32(p->getControllingPlayer() ? p->getControllingPlayer()->getPlayerIndex() : -1);
		h.addBool(p->getIsSingleton());
		if (!p->attackPriorityName().empty()) // lane BFME2CAMP1: hashed once set
		{
			h.addString(p->attackPriorityName());
		}
		h.addU32((std::uint32_t)p->teams().size()); // the prototype's teams, in creation order
		for (const Team *t : p->teams())
		{
			h.addU32(t->getID());
		}
	}
	h.addU32((std::uint32_t)m_teams.size());
	for (const Team &t : m_teams)
	{
		t.crc(h);
	}
}

// ---- lane SAVE-4a: the teams' snapshot --------------------------------------------------------------------------------------------------------
// OpenBFME native layout: retail's TeamFactory::xfer (RW 0x7A634B, tier B, (1, 3)) and TeamPrototype::xfer (RW 0x7A7184, tier D, (1, 2)) transfer RotWK's
// team instances with their AI and script fields; this Team is the port's subset (no AI recruit pool, no AI attack state), so the blocks are native. The
// relation maps are retail's sub-records (xferRelationMaps). Members are ids (ZH Team::xfer saves the member ids and Team::loadPostProcess finds them).
void Team::xfer(Xfer &x)
{
	// version 2 (lane RAI-POW): the special-power registry (+ 0x140); version 3 (lane RAI-POW-4): the threat-order list (+ 0x13C); version 4
	// (lane PORT-40): the AI-recruitable override (+ 0x110 / + 0x111); version 5 (lane THREATLEVEL-1): the script threat cache (+ 0x120 / + 0x124, RW
	// 0x7A5C06). Each is written only once it has an entry, so a game whose teams never cast / fought / were flagged / were asked for their threat keeps
	// version 1's (or 2's / 3's / 4's) block
	const bool threat = m_scriptThreatDeadline != 0 || m_scriptThreat != 0.0f;
	XferVersion v{ 1, (std::uint8_t)(x.isLoading() ? 5
		: (threat ? 5 : (m_aiRecruitableOverrideSet ? 4 : (!m_orders.empty() ? 3 : (!m_specialPowers.empty() ? 2 : 1))))) };
	x.xferVersion(v);
	xferRelationMaps(x, m_teamRelations, m_playerRelations);
	x.xferAsciiString(&m_state);
	std::uint32_t n = (std::uint32_t)m_customStates.size();
	x.xferCount(&n, 1, sizeof(std::string) + Xfer::kNodeBytes);
	if (!x.isLoading())
	{
		for (const std::string &c : m_customStates)
		{
			std::string s = c;
			x.xferAsciiString(&s);
		}
	}
	else
	{
		m_customStates.clear();
		for (std::uint32_t i = 0; i < n; ++i)
		{
			std::string s;
			x.xferAsciiString(&s);
			m_customStates.insert(s);
		}
	}
	x.xferUnsignedInt(&m_teamTarget);
	x.xferInt(&m_currentWaypoint);
	x.xferBool(&m_hadMembers);
	x.xferBool(&m_script.active);
	x.xferBool(&m_script.created);
	x.xferBool(&m_script.ready);
	x.xferBool(&m_script.checkEnemySighted);
	x.xferBool(&m_script.seeEnemy);
	x.xferBool(&m_script.prevSeeEnemy);
	x.xferBool(&m_script.wasIdle);
	x.xferInt(&m_script.destroyThreshold);
	x.xferInt(&m_script.curUnits);
	x.xferBool(&m_script.beingBuilt);
	x.xferBool(&m_script.wasBuilt);
	for (int i = 0; i < 32; ++i)
	{
		x.xferBool(&m_script.attemptGeneric[i]);
		x.xferUnsignedInt(&m_script.genericNextFrame[i]);
	}
	// the members, head to tail (the list order is state: AIPOW-1 walks it)
	std::vector<ObjectID> members;
	for (const Object *o = m_head; o; o = o->friend_teamNext())
	{
		members.push_back(o->getID());
	}
	x.xferVectorSize(members, 4);
	for (ObjectID &id : members)
	{
		x.xferObjectID(&id);
	}
	if (x.isLoading())
	{
		m_loadedMembers = members;
	}
	if (v.current < 2)
	{
		if (x.isLoading())
		{
			m_specialPowers.clear(); // a version 1 snapshot has no registry
		}
	}
	else
	{
		std::uint32_t count = (std::uint32_t)m_specialPowers.size();
		x.xferCount(&count, 12, sizeof(SpecialPowerRecord));
		if (x.isLoading())
		{
			m_specialPowers.clear();
		}
		for (std::uint32_t i = 0; i < count; ++i)
		{
			SpecialPowerRecord r = x.isLoading() ? SpecialPowerRecord{} : m_specialPowers[i];
			x.xferInt(&r.powerType); // retail RW 0x7A5C06 saves the type word as an int
			x.xferUnsignedInt(&r.frame);
			x.xferObjectID(&r.caster);
			if (x.isLoading())
			{
				m_specialPowers.push_back(r);
			}
		}
	}
	if (v.current < 3)
	{
		if (x.isLoading())
		{
			m_orders.clear(); // a version 1 / 2 snapshot has no order list
			m_aiRecruitableOverrideSet = false; // nor the override (version 4's block)
			m_aiRecruitableOverride = false;
			m_scriptThreat = 0.0f; // nor the threat cache (version 5's)
			m_scriptThreatDeadline = 0;
		}
		return;
	}
	std::uint32_t orders = (std::uint32_t)m_orders.size();
	x.xferCount(&orders, 4u + 4u + 4u + 4u + 12u + 4u, sizeof(Order));
	std::vector<Order> loaded;
	for (std::uint32_t i = 0; i < orders; ++i)
	{
		Order o = x.isLoading() ? Order{} : m_orders[i];
		std::uint32_t flags = o.flags, flagsWord = o.flagsWord;
		x.xferInt(&o.command);
		x.xferUnsignedInt(&flags);
		x.xferUnsignedInt(&flagsWord);
		x.xferUnsignedInt(&o.timestamp);
		x.xferReal(&o.position.x);
		x.xferReal(&o.position.y);
		x.xferReal(&o.position.z);
		x.xferObjectID(&o.target);
		if (x.isLoading())
		{
			SnapshotXfer::checkRange(flags, 0, 0xFF, "a team threat order's flag byte");      // node + 0x10, a byte
			SnapshotXfer::checkRange(flagsWord, 0, 0xFFFF, "a team threat order's flag word"); // node + 0x12, a word
			o.flags = (std::uint8_t)flags;
			o.flagsWord = (std::uint16_t)flagsWord;
			loaded.push_back(o);
		}
	}
	if (x.isLoading())
	{
		m_orders = std::move(loaded);
	}
	if (v.current < 4)
	{
		if (x.isLoading())
		{
			m_aiRecruitableOverrideSet = false; // a version 3 snapshot has no override
			m_aiRecruitableOverride = false;
			m_scriptThreat = 0.0f; // nor the threat cache (version 5's)
			m_scriptThreatDeadline = 0;
		}
		return;
	}
	x.xferBool(&m_aiRecruitableOverrideSet); // lane PORT-40: + 0x110 / + 0x111
	x.xferBool(&m_aiRecruitableOverride);
	if (v.current < 5)
	{
		if (x.isLoading())
		{
			m_scriptThreat = 0.0f; // a version 4 snapshot has no threat cache: the constructor's pair (RW 0x7A6C91)
			m_scriptThreatDeadline = 0;
		}
		return;
	}
	x.xferReal(&m_scriptThreat); // lane THREATLEVEL-1: RW 0x7A5C06 xferReal + 0x120, then xferUnsignedInt + 0x124
	x.xferUnsignedInt(&m_scriptThreatDeadline);
}

void TeamFactory::xfer(Xfer &x)
{
	// version 2 (lane BFME2CAMP1): each prototype's attack priority set name (+ 0x318), written only when a prototype has one (every other snapshot is
	// version 1's)
	const bool names = std::any_of(m_prototypes.begin(), m_prototypes.end(), [](const std::unique_ptr<TeamPrototype> &p) { return !p->attackPriorityName().empty(); });
	XferVersion v{ 1, (std::uint8_t)(x.isLoading() || names ? 2 : 1) };
	x.xferVersion(v);
	x.xferUnsignedInt(&m_nextTeamID);
	x.xferInt(&m_nextPrototypeID);
	// the prototypes: the map and the START made them (initTeam), so they are checked, never created
	std::uint32_t count = (std::uint32_t)m_prototypes.size();
	x.xferCount(&count, 7, 0); // id, two empty names, the singleton flag; checked, nothing allocated
	if (count != m_prototypes.size())
	{
		throw XferException("the snapshot has " + std::to_string(count) + " team prototypes, this game " + std::to_string(m_prototypes.size()));
	}
	for (const std::unique_ptr<TeamPrototype> &tp : m_prototypes)
	{
		std::int32_t id = tp->getID();
		std::string name = tp->getName();
		std::string owner = tp->getControllingPlayer() ? tp->getControllingPlayer()->getPlayerName() : std::string();
		bool singleton = tp->getIsSingleton();
		x.xferInt(&id);
		x.xferAsciiString(&name);
		x.xferAsciiString(&owner);
		x.xferBool(&singleton);
		const std::string ownNow = tp->getControllingPlayer() ? tp->getControllingPlayer()->getPlayerName() : std::string();
		if (id != tp->getID() || name != tp->getName() || owner != ownNow || singleton != tp->getIsSingleton())
		{
			throw XferException("the snapshot's team prototype " + std::to_string(id) + " '" + owner + "/" + name + "' is not this game's "
				+ std::to_string(tp->getID()) + " '" + ownNow + "/" + tp->getName() + "'");
		}
		std::string priorityName = tp->attackPriorityName();
		if (v.current >= 2)
		{
			x.xferAsciiString(&priorityName);
		}
		if (x.isLoading())
		{
			tp->setAttackPriorityName(v.current >= 2 ? priorityName : std::string());
		}
	}
	// every team in creation order: (id, prototype id); a team past the game's own is created with its saved id (ZH TeamPrototype::xfer creates a team
	// it does not find)
	// lane SAVE-4e review r2: while a load that trims the later teams is pending (its post-process removes them), a save of the factory (the Objects
	// block's copy of the core blocks, reloaded mid-load) holds the snapshot's teams only, so that reload keeps them pending too
	const size_t saved = m_loadedTeamCount != (size_t)-1 && m_loadedTeamCount < m_teams.size() ? m_loadedTeamCount : m_teams.size();
	std::uint32_t teams = (std::uint32_t)saved;
	x.xferCount(&teams, 8, sizeof(Team)); // (id, prototype id); each team's own state follows after the list
	// lane SAVE-4e: a snapshot with fewer teams than this game (an older moment of the same game: a refused load's put-back, LiveGame::loadSnapshot) loads
	// too: its teams must be this game's first ones; the later ones lose their state now and are removed by the post-process (they must hold no
	// member by then: the snapshot's objects never name them)
	if (x.isLoading())
	{
		m_loadedTeamCount = (size_t)teams; // a save keeps a pending trim (the Objects block saves the core blocks mid-load)
	}
	for (std::uint32_t i = 0; i < teams; ++i)
	{
		std::uint32_t id = i < m_teams.size() ? m_teams[i].getID() : 0;
		std::int32_t proto = i < m_teams.size() ? m_teams[i].getPrototype()->getID() : 0;
		x.xferUnsignedInt(&id);
		x.xferInt(&proto);
		if (!x.isLoading())
		{
			continue;
		}
		if (i < m_teams.size())
		{
			if (id != m_teams[i].getID() || proto != m_teams[i].getPrototype()->getID())
			{
				throw XferException("the snapshot's team " + std::to_string(i) + " is " + std::to_string(id) + " of prototype " + std::to_string(proto)
					+ ", this game's is " + std::to_string(m_teams[i].getID()) + " of prototype " + std::to_string(m_teams[i].getPrototype()->getID()));
			}
			continue;
		}
		TeamPrototype *tp = nullptr;
		for (const std::unique_ptr<TeamPrototype> &p : m_prototypes)
		{
			tp = p->getID() == proto ? p.get() : tp;
		}
		if (!tp || id == TEAM_ID_INVALID || findTeamByID(id) || (tp->getIsSingleton() && !tp->m_teams.empty()))
		{
			throw XferException("the snapshot's team " + std::to_string(id) + " of prototype " + std::to_string(proto) + " cannot be created");
		}
		m_teams.emplace_back(tp, id);
		tp->m_teams.push_back(&m_teams.back());
	}
	if (x.isLoading()) // lane SAVE-4e (closed sets): the id counters are past every team and prototype (a lower one would issue an id twice)
	{
		for (size_t i = 0; i < m_teams.size() && i < teams; ++i)
		{
			if (m_teams[i].getID() >= m_nextTeamID)
			{
				throw XferException("the snapshot's next team id " + std::to_string(m_nextTeamID) + " is not past team " + std::to_string(m_teams[i].getID()));
			}
		}
		for (const std::unique_ptr<TeamPrototype> &tp : m_prototypes)
		{
			if (tp->getID() >= m_nextPrototypeID)
			{
				throw XferException("the snapshot's next team prototype id " + std::to_string(m_nextPrototypeID) + " is not past prototype "
					+ std::to_string(tp->getID()));
			}
		}
	}
	size_t stated = 0;
	for (Team &t : m_teams)
	{
		if (stated >= teams) // a load: a team past the snapshot's; a save: past the pending load's (see above)
		{
			if (x.isLoading())
			{
				t.m_loadedMembers.clear(); // a team past the snapshot's (removed by the post-process)
			}
			continue;
		}
		t.xfer(x);
		++stated;
	}
}

void TeamFactory::loadPostProcess(const std::function<Object *(ObjectID)> &findObject)
{
	// review r1: every saved link is validated before any list is touched (a member listed twice, in one team or in two, would make the intrusive
	// list loop): each id names an existing object, whose own team is the listing team, listed once in all
	std::vector<std::vector<Object *>> members(m_teams.size());
	std::map<ObjectID, TeamID> listedIn;
	size_t i = 0;
	for (Team &t : m_teams)
	{
		const std::string team = "team " + std::to_string(t.getID()) + " '" + t.getName() + "'";
		for (ObjectID id : t.m_loadedMembers)
		{
			const auto seen = listedIn.find(id);
			if (seen != listedIn.end())
			{
				throw XferException(team + ": its member object " + std::to_string(id) + " is listed twice (also in team " + std::to_string(seen->second) + ")");
			}
			listedIn[id] = t.getID();
			Object *o = findObject(id);
			if (!o)
			{
				throw XferException(team + ": its member object " + std::to_string(id) + " does not exist");
			}
			if (o->getTeam() != &t)
			{
				throw XferException(team + ": its member object " + std::to_string(id) + " belongs to another team");
			}
			members[i].push_back(o);
		}
		++i;
	}
	// then every list emptied and each team's members linked in their saved order
	for (Team &t : m_teams)
	{
		while (Object *o = t.getFirstMember())
		{
			t.friend_removeMember(o);
		}
	}
	i = 0;
	for (Team &t : m_teams)
	{
		for (Object *o : members[i])
		{
			t.friend_addMember(o);
		}
		t.m_loadedMembers.clear();
		++i;
	}
	// lane SAVE-4e: the teams past the snapshot's (see xfer) go, last first; each must be empty
	while (m_loadedTeamCount != (size_t)-1 && m_teams.size() > m_loadedTeamCount)
	{
		Team &t = m_teams.back();
		if (t.getFirstMember())
		{
			throw XferException("team " + std::to_string(t.getID()) + " '" + t.getName() + "', past the snapshot's teams, still has a member");
		}
		std::vector<Team *> &list = t.getPrototype()->m_teams;
		list.erase(std::remove(list.begin(), list.end(), &t), list.end());
		m_teams.pop_back();
	}
	m_loadedTeamCount = (size_t)-1;
}

// ---- lane SAVE-4b (see Team.h) ------------------------------------------------------------------------------------------------------------------------------
std::vector<std::vector<ObjectID>> TeamFactory::friend_loadedMembers() const
{
	std::vector<std::vector<ObjectID>> out;
	for (const Team &t : m_teams)
	{
		out.push_back(t.m_loadedMembers);
	}
	return out;
}

void TeamFactory::friend_setLoadedMembers(const std::vector<std::vector<ObjectID>> &members)
{
	if (members.size() != m_teams.size())
	{
		throw XferException("the teams' loaded members are of " + std::to_string(members.size()) + " teams, the game has " + std::to_string(m_teams.size()));
	}
	size_t i = 0;
	for (Team &t : m_teams)
	{
		t.m_loadedMembers = members[i++];
	}
}
