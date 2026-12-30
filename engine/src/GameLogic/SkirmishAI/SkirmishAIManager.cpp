// OpenBFME. GPL-3.0.
//
// TheSkirmishAIManager (lane AI-1, step 1). See SkirmishAIManager.h for the binary facts; each function cites the RW function it ports.

#include "GameLogic/SkirmishAI/SkirmishAIManager.h"
#include "GameLogic/SkirmishAI/AIUpgrade.h"
#include "GameLogic/Module/GateModules.h"

#include <algorithm>
#include <iterator>

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/PlayerTemplate.h"
#include "Common/StateHash.h"
#include "Common/Team.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/Thing/KindOfTokens.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Module/AIUpdate.h"                 // lane PORT-39: the supply truck interface (RW 0x8F8862 -> vslot 0x17C)
#include "GameLogic/Module/SupplyTruckAIUpdate.h"      // lane PORT-39: SupplyTruckAIInterface::getPreferredDockID (RW 0x8F8882)
#include "GameLogic/SkirmishAI/CommanderBrain.h"
#include "GameLogic/SkirmishAI/SkirmishAIData.h"

namespace
{
const std::uint32_t kLogicFramesPerSecond = 5; // RW 0xD9F608
const std::uint32_t kFirstAIFrame = 10;        // RW 0x6A96B6: cmp [TheGameLogic + 0x40], 0xA; jb
} // namespace

bool SkirmishAIManager::countsAsAI(const Player &p) const
{
	// RW 0x8EDAAB / 0x8EDADE: COMPUTER, or SkirmishAIData MakeAllSkirmishSidesAIControlled (manager + 0x96C)
	return p.getPlayerType() == PLAYER_COMPUTER || (m_store && m_store->data().makeAllSkirmishSidesAIControlled);
}

int SkirmishAIManager::newGame(bool skirmishOrMultiplayer, bool loadingSave, const std::string &mapFileName)
{
	m_mapFileName = mapFileName;
	// RW 0x6AA03F .. 0x6AA076
	if (!skirmishOrMultiplayer || loadingSave)
	{
		return 0;
	}
	m_commanders.newGame();
	for (const AICommanders::Commander &c : m_commanders.all())
	{
		m_commanders.setBrain(c.player, std::make_unique<CommanderBrain>());
	}
	if (!m_store || !m_store->dataBlockSeen())
	{
		m_errors.push_back("[S-410] skirmish ai: no SkirmishAIData was loaded (Default\\SkirmishAIData.ini): the computer players have no AI");
		return 0;
	}
	m_started = true;
	// INFERENCE: map objects precede this port's hooks. Seed their registration order by ObjectID; later flags use event order.
	// Donor: BFME2 AITargetHeuristicTechBuilding.cpp's historical list. RW 0x6A9D9C appends each CAPTUREFLAG once;
	// ownership changes and destruction do not erase it (RW 0x6A99CB).
	for (Object *o = m_logic.getFirstObject(); o; o = o->getNextObject())
	{
		if (o->isKindOfName("CAPTUREFLAG")) { m_captureFlags.push_back(o->getID()); }
	}
	std::sort(m_captureFlags.begin(), m_captureFlags.end());
	m_captureFlags.erase(std::unique(m_captureFlags.begin(), m_captureFlags.end()), m_captureFlags.end());
	// RW 0x8F11D2 clears the global RW 0xDE9F04 (its users are not ported: S-412)
	int made = 0;
	PlayerList &players = m_logic.players();
	for (int i = 0; i < players.getPlayerCount(); ++i)
	{
		Player *p = players.getNthPlayer(i);
		// RW 0x6AAC66: template && template->PlayableSide
		if (!p || !p->getPlayerTemplate() || !p->getPlayerTemplate()->m_playableSide)
		{
			continue;
		}
		if (countsAsAI(*p))
		{
			if (addAIPlayer(*p))
			{
				++made;
			}
		}
		else
		{
			m_infoPlayers.push_back(p->getPlayerIndex()); // RW 0x6AA0B7 .. 0x6AA0EE: map[+0xA3C][index] = new info(p)
			makeRecord(*p);
		}
	}
	// RW 0x8EF287 -> 0x8EEBAC: the first AI's economy builder makes the farm site pool (the map's FarmTemplate objects)
	if (made > 0 && m_farmSites.empty())
	{
		m_farmSites = AIBaseBuilder::makeFarmSites(m_logic);
	}
	for (auto &g : m_groups)
	{
		AISkirmishPlayer *first = nullptr;
		for (auto &kv : g->players)
		{
			first = kv.second->firstOfGroup ? kv.second.get() : first;
		}
		for (auto &kv : g->players)
		{
			kv.second->farmSites = &m_farmSites;
			kv.second->groupFirst = first;
		}
	}
	// RW 0x6AA10B .. 0x6AA123: every group's AIs are initialised (RW 0x8EDBE1 -> RW 0x6C7581), then RW 0x6A9E48
	for (auto &g : m_groups)
	{
		for (auto &kv : g->players)
		{
			AISkirmishPlayer &ai = *kv.second;
			if (ai.disabled)
			{
				continue; // RW 0x6C7584
			}
			// RW 0x8F02CC AIPlayer::init: the base builder (+ 4) first; its DisableBaseBuilding flag (RW 0x8F0315); the other sub systems are S-412
			AIBaseBuilder::init(m_logic, ai, mapFileName, m_store->data().anyTypeTemplateDisabledSlots, m_errors);
			ai.build.baseBuilderDisabled = m_store->data().disableBaseBuilding;
			ai.build.units.disabled = m_store->data().disableUnitBuilding; // RW 0x8F033F -> + 0x3C
			ai.build.economy.disabled = m_store->data().disableEconomyBuilding; // RW 0x8F02CC -> + 0xC4
			AIUpgrade::init(ai, m_store->data()); // RW 0x8F02DD .. 0x8F030B: the listeners (unit upgrader, upgrade builder) and their Disable flags (lane AI5)
			// RW 0x9A10D8 (unit builder init): copies the army's HeroBuildOrder (AIBaseBuilder::init, lane DECOMP-2)
			// lane PORT-39: the gatherer counts, from the side's SideInfo and the player's difficulty. Retail runs RW 0x8F736E from RW 0x8F7D71 (AIPlayer's
			// update, the player-info-record walk) and RW 0x8F858E; INFERENCE (S-4194): those two callers are not ported, so the port runs the counts at
			// the one place the game knows them, this AI's init — the same values, one frame earlier than a retail AI's first update
			initResourceGatherers(ai);
		}
	}
	// RW 0x6A9E48: every playable player's default team's members (Player + 0x30C, Team::iterate_TeamMemberList RW 0x66362D, BFME2 decomp
	// TeamIterateTeamMemberList.cpp tier A) pass through the object event RW 0x6A9D9C (lane AI-2), no INERT test. Lane DECOMP-3: RW's member list is built by
	// Team::prependTo_TeamMemberList (RW 0x68AE08, tier A, from Object's team change RW 0x697C09), so it walks the newest member first; the port's team keeps
	// insertion order and is walked backwards (INFERENCE S-890: the port's join order is RW's). Objects of the player's other teams get no event here.
	for (int i = 0; i < players.getPlayerCount(); ++i)
	{
		Player *p = players.getNthPlayer(i);
		if (!p || !p->getPlayerTemplate() || !p->getPlayerTemplate()->m_playableSide)
		{
			continue;
		}
		std::vector<Object *> members;
		for (Object *o = p->getDefaultTeam() ? p->getDefaultTeam()->getFirstMember() : nullptr; o; o = o->friend_teamNext())
		{
			members.push_back(o);
		}
		for (auto it = members.rbegin(); it != members.rend(); ++it)
		{
			objectAdded(**it);
		}
	}
	if (m_worldHooks == 0)
	{
		m_worldHooks = m_logic.addWorldHooks([this](Object &o) { objectEnteredWorld(o); }, [this](Object &o) { objectLeftWorld(o); }, true, true);
	}
	return made;
}

bool SkirmishAIManager::groupAccepts(const AISkirmishGroup &g, const Player &player) const
{
	// RW 0x8EDBB0: the group's first player by key (std::map begin) and the relationship of the NEW player to it
	if (g.players.empty())
	{
		return false;
	}
	const Player *first = m_logic.players().getNthPlayer(g.players.begin()->first);
	return player.getRelationship(first) == ALLIES;
}

AISkirmishPlayer *SkirmishAIManager::addAIPlayer(Player &player)
{
	// RW 0x6A9EAD
	AISkirmishGroup *group = nullptr;
	for (auto &g : m_groups)
	{
		if (groupAccepts(*g, player))
		{
			group = g.get();
			break;
		}
	}
	if (!group)
	{
		m_groups.push_back(std::make_unique<AISkirmishGroup>());
		group = m_groups.back().get();
	}
	// RW 0x8EDF09: the AI, keyed by player index; the member list; the group active
	const ArmyDefinition *army = m_store->findArmy(player.getSide());
	auto ai = std::make_unique<AISkirmishPlayer>();
	ai->playerIndex = player.getPlayerIndex();
	ai->army = army;
	ai->armySide = player.getSide();
	ai->firstOfGroup = group->players.empty();
	ai->brain.chooser = ai->firstOfGroup; // RW 0x6C6DB1: only the group's first AI makes the target chooser
	ai->creationFrame = m_logic.getFrame();
	ai->retryTimer = kLogicFramesPerSecond * 30;
	ai->store = m_store;
	AISkirmishPlayer *raw = ai.get();
	AITacticalAI::makeGenerator(m_logic, *raw); // lane AI-2 r3: the brain's tactics generator is made in the AI's constructor (RW 0x6C6DB1 -> RW 0x90CADA)
	group->players[player.getPlayerIndex()] = std::move(ai);
	group->members.push_back(player.getPlayerIndex());
	group->active = true;
	// RW 0x6A9F46 .. 0x6A9F96
	if (army)
	{
		if (const std::string *dozer = m_store->findDozer(player.getSide()))
		{
			raw->dozerTemplate = *dozer; // RW 0x8F04F7
		}
	}
	else
	{
		raw->disabled = true; // RW 0x6A9F96: AI + 0x168 = 1
		m_errors.push_back("skirmish ai: side '" + player.getSide() + "' of player " + std::to_string(player.getPlayerIndex()) +
			" has no ArmyDefinition: its AI is disabled (RW 0x6A9F96)");
	}
	m_infoPlayers.push_back(player.getPlayerIndex()); // RW 0x6A9F9D .. 0x6A9FDD
	makeRecord(player);
	return raw;
}

int SkirmishAIManager::liveAICount(const AISkirmishGroup &g) const
{
	// RW 0x8EDA8E: members not defeated (Player + 0x754) that count as AI
	int n = 0;
	for (int index : g.members)
	{
		const Player *p = m_logic.players().getNthPlayer(index);
		if (p && !p->isDefeated() && countsAsAI(*p))
		{
			++n;
		}
	}
	return n;
}

Player *SkirmishAIManager::firstAIMember(const AISkirmishGroup &g) const
{
	// RW 0x8EDACE: the first member (join order) that counts as AI; defeat is not tested here
	for (int index : g.members)
	{
		Player *p = m_logic.players().getNthPlayer(index);
		if (p && countsAsAI(*p))
		{
			return p;
		}
	}
	return nullptr;
}

void SkirmishAIManager::update()
{
	// RW 0x6A96A0
	if (m_groups.empty() || m_logic.getFrame() < kFirstAIFrame)
	{
		++m_counters.gatedUpdates;
		return;
	}
	++m_counters.managerUpdates;
	// the player info records in player index order (std::map at + 0xA3C); of their update RW 0x8E3CF3 the army list's idle-army record RW 0x99E63B is ported
	// (lane AI-3: read by the best-target gate RW 0x90B2A0; the AIs' records, no other reader); the rest is S-412
	m_counters.playerInfoUpdates += m_infoPlayers.size();
	for (auto &kv : m_records)
	{
		kv.second->update(m_logic); // lane DECOMP-3: RW 0x8E3CF3's list pruning (RW 0x65BD07), before the idle army record it feeds
	}
	for (auto &g : m_groups)
	{
		for (auto &kv : g->players)
		{
			AITacticalAI::updateIdleArmy(m_logic, *kv.second);
		}
	}
	for (auto &g : m_groups)
	{
		updateGroup(*g);
	}
}

void SkirmishAIManager::updateGroup(AISkirmishGroup &g)
{
	// RW 0x8EDDF6
	if (!g.active)
	{
		return;
	}
	++m_counters.groupUpdates;
	int live = 0;
	if (!g.members.empty())
	{
		Player *first = firstAIMember(g);
		if (!first)
		{
			g.active = false; // RW 0x8EDE3F
		}
		else
		{
			live = liveAICount(g);
			++m_counters.sharedBrainUpdates; // RW 0x6C6397 on the first AI's brain + 0x14 (not ported)
		}
	}
	if (!g.active)
	{
		return;
	}
	g.lastLiveCount = live;
	// RW 0x8EDE50 .. 0x8EDE5B: the manager's gate list temporarily closes the enemy gates whose OPEN geometry is the one in the pathfinder's map, before
	// the group's AIs run
	Player *first = firstAIMember(g);
	if (first)
	{
		updateGates(true, *first);
		traceGateWalk(true);
	}
	// RW 0x8EDE60 .. 0x8EDE86: every AI by player index, then RW 0x8EDB2C (the group's tasks), then RW 0x8ED726 (the gates reopen)
	for (auto &kv : g.players)
	{
		updateAI(*kv.second, g);
	}
	updateTasks(g);
	if (first)
	{
		updateGates(false, *first);
		traceGateWalk(false);
	}
}

// diagnostics only (setGateWalkTrace): the listed gates' geometry states after a walk, in list order
void SkirmishAIManager::traceGateWalk(bool before)
{
	if (!m_gateWalkTrace)
	{
		return;
	}
	for (GateOpenAndCloseBehavior *gate : m_gates)
	{
		if (gate)
		{
			m_gateWalkTrace->push_back({ before, gate, (int)gate->geometryState() });
		}
	}
}

// RW 0x8ED6DC / RW 0x8ED726: the manager + 0xA74's vector, in registration order. `before`: every gate whose OPEN (passable) geometry is the one in the
// pathfinder's map (RW 0x89C12F) and whose owner is the AI player's ENEMY (RW 0x89C18E: Player::getRelationship, ENEMIES) gets the CLOSED geometry
// (RW 0x89C9FA(0)); after the group's AIs the same gates get the OPEN geometry (RW 0x89CA84(1, 0), forced even when already open). Both walks change the
// geometry only through GateOpenAndCloseBehavior::setGeometry, so they take lane WALLFOOT-1's keeping removal (RW 0x6E861E). The pathfinder's portal refresh
// RW 0x6E85B0 follows each walk; the port's add / removeObjectFromPathfindMap apply at once, so it has nothing left to do.
void SkirmishAIManager::updateGates(bool before, Player &player)
{
	for (GateOpenAndCloseBehavior *gate : m_gates)
	{
		if (!gate || !gate->openGeometryInPathfindMap() || gate->relationshipTo(player) != ENEMIES)
		{
			continue;
		}
		gate->setGeometry(!before, false, true);
	}
}

void SkirmishAIManager::registerGate(GateOpenAndCloseBehavior &gate)
{
	// RW 0x8EDA39: a duplicate is not appended
	if (std::find(m_gates.begin(), m_gates.end(), &gate) == m_gates.end())
	{
		m_gates.push_back(&gate);
	}
}

void SkirmishAIManager::unregisterGate(GateOpenAndCloseBehavior &gate)
{
	// RW 0x8ED772: the first entry of the pointer is erased
	m_gates.erase(std::remove(m_gates.begin(), m_gates.end(), &gate), m_gates.end());

}

// RW 0x8EDB2C: the group's task vector (+ 0x18) in order. A finished entry (RW 0x8EDA5E: state 2 or 3) is deleted; an active one runs its tick (RW 0x99EEF4).
void SkirmishAIManager::updateTasks(AISkirmishGroup &g)
{
	for (auto it = g.tasks.begin(); it != g.tasks.end();)
	{
		AIGroupTask &task = *it;
		if (task.state == AIGroupTask::TASK_DONE || task.state == AIGroupTask::TASK_FAILED)
		{
			it = g.tasks.erase(it);
			continue;
		}
		if (task.state == AIGroupTask::TASK_ACTIVE)
		{
			// RW 0x99EEF4: the money transfer: a missing player fails the task (state 3); the payer's cash, the per-update cap and what is left bound the
			// payment; 0 pays nothing and leaves the task active; the last payment completes it (state 2)
			Player *from = m_logic.players().getNthPlayer(task.fromPlayer);
			Player *to = m_logic.players().getNthPlayer(task.toPlayer);
			if (!from || !to)
			{
				task.state = AIGroupTask::TASK_FAILED;
			}
			else
			{
				std::uint32_t amount = std::min(from->getMoney()->countMoney(), task.perUpdate);
				if (amount != 0)
				{
					amount = std::min(amount, task.remaining);
					if (amount != 0)
					{
						from->getMoney()->withdraw(amount, &from->getScoreKeeper(), true); // RW 0x7B17EF
						to->getMoney()->deposit(amount, &to->getScoreKeeper(), true);      // RW 0x7B18B8
						task.remaining -= amount;
					}
					if (task.remaining == 0)
					{
						task.state = AIGroupTask::TASK_DONE;
					}
				}
			}
		}
		++it;
	}
}

AISkirmishPlayer *SkirmishAIManager::groupFirstAI(AISkirmishGroup &g) const
{
	for (auto &kv : g.players)
	{
		if (kv.second->firstOfGroup)
		{
			return kv.second.get();
		}
	}
	return nullptr;
}

void SkirmishAIManager::updateAI(AISkirmishPlayer &ai, AISkirmishGroup &g)
{
	// RW 0x6C7946
	++m_counters.aiUpdates;
	if (ai.disabled)
	{
		// RW 0x6C79A1 .. 0x6C79D0: the brain still runs (RW 0x90CD00 on + 0x164) while the group has > 1 live AI, or exactly 1 and this AI has an army.
		// Lane AI-3 (QA-1 U22): a defeated AI's tactics must keep running: its teams lose their members, the tactics end and give their slots on the group's
		// shared targets back (RW 0x8F28DD -> 0x8F2006); without it a partner's target kept the dead AI's team count and the partner never attacked again
		const int live = liveAICount(g);
		if (live > 1 || (live == 1 && ai.army))
		{
			AITacticalAI::updateBrain(m_logic, ai, groupFirstAI(g));
			++m_counters.brainUpdates;
		}
		else
		{
			++m_counters.disabledSkips;
		}
		return;
	}
	const Player *p = m_logic.players().getNthPlayer(ai.playerIndex);
	if (p && p->isDefeated())
	{
		// RW 0x6C7981 .. 0x6C7998: the shutdown variant by + 0x178, then disabled
		++m_counters.shutdowns;
		ai.shutdownFrame = m_logic.getFrame();
		ai.disabled = true;
		return;
	}
	// RW 0x6C7961 .. 0x6C797A: RW 0x6C75B5 (+ 0x178 != -1; not ported), the game phase RW 0x6C7677, AIPlayer::update RW 0x8F0EB4 (step 2: the in-progress list, the
	// base builder and the request processor; the other sub systems are S-412), then the brain (S-412)
	// lane PORT-39: AIPlayer + 0x34 (RW 0x8F858E) — the gatherer count and the order for one more (S-4194: the order is reported, the port makes no unit)
	updateResourceGatherers(ai);
	AIBaseBuilder::updatePhase(m_logic, ai);
	AIBaseBuilder::update(m_logic, ai);
	// the team builder (+ 0x90, RW 0x9A3366) runs inside AIPlayer::update after the unit builder; it draws no random value and touches only the tactic teams,
	// so running it after the request processor keeps the retail order of every observable effect
	AITacticalAI::updateTeamBuilder(m_logic, ai);
	++m_counters.aiPlayerUpdates;
	// the brain (+ 0x164, RW 0x6C74C2); the group's first AI owns the target chooser the others share (+ 0x18)
	AITacticalAI::updateBrain(m_logic, ai, groupFirstAI(g));
	++m_counters.brainUpdates;
}

// lane PORT-39, RW 0x8F736E(AI, object): RW's arguments are the AI (arg 1, ebx) and an object whose controlling player (RW 0x68BDA5 ->
// `[obj + 0x10] + 0x58`, the side name) and difficulty (`[obj + 0x30]`, the player's + 0x2FC AI's AIPlayer + 0x30, RW 0x6AA61B) select the entry. The
// port reads the same two values from the AI's own player (the AI is made for that player, RW 0x6C7C27's + 0x15C), so it needs no object:
//   RW 0x8F73D2: `byte [ai + 0x46] = 1`;
//   RW 0x8F73D6 .. 0x8F7422: `[0xDE4B40] + 0x18` (TheAI's data) `+ 0xF4` is the SideInfo list; walk it (`[entry + 0x1BC]` next) and `strcmp`
//   (RW 0x4065AA) the object's side against the entry's `+ 0x4`; on a match take `[eax + 0x30]` (the difficulty) and read the entry's `+ 0x8`
//   (0), `+ 0xC` (1) or `+ 0x10` (2) — `+ 0x8` also when the difficulty is neither 0 nor 1 (RW 0x8F7407);
//   RW 0x8F7424: `[ai + 0x7C] = -1`; RW 0x8F7428 .. 0x8F742D: `[ai + 0x78] = count + 1`, and `[ai + 0x46] = 1` again.
// A side with no entry leaves the AI's `+ 0x46` clear (the caller's early-outs), as retail does (no loop body runs).
void SkirmishAIManager::initResourceGatherers(AISkirmishPlayer &ai)
{
	const Player *p = m_logic.players().getNthPlayer(ai.playerIndex);
	if (!p)
	{
		return;
	}
	int difficulty = p->getSkirmishDifficulty(); // RW 0x6AA61B
	if (difficulty < 0)
	{
		// outside a skirmish game the player has no AI and no difficulty: the port's -1 means "none" (Player::getSkirmishDifficulty)
		difficulty = 0; // INFERENCE (S-4194): retail's `[obj + 0x30]` there is TheGameLogic's difficulty ([0xDE3BAC] + 0x1A5C4, RW 0x64501B)
	}
	for (const GameLogicSettings::AISideInfo &info : m_logic.settings().sideInfos)
	{
		if (info.side != p->getSide()) // RW 0x4065AA: strcmp, exact
		{
			continue;
		}
		const int index = difficulty == 1 ? 1 : (difficulty == 2 ? 2 : 0); // RW 0x8F740A / 0x8F7412
		ai.hasSideInfo = true;
		ai.needsResourceGatherers = true;      // RW 0x8F73D2 / 0x8F7429
		ai.resourceGatherersHave = -1;         // RW 0x8F7424
		ai.resourceGatherersWanted = info.resourceGatherers[index] + 1; // RW 0x8F7428 / 0x8F742D
		return;
	}
}

// lane PORT-39, RW 0x8F858E (AIPlayer + 0x34 of AIPlayer::update RW 0x8F0EB4; also called at RW 0x8F949C before the dozer bookkeeping and at RW 0x8F8802):
//   RW 0x8F867A: `byte [ai + 0x46]` clear -> out;
//   RW 0x8F8689 .. 0x8F8692: `[ai + 0x7C] < [ai + 0x78]` -> RW 0x8F88F7 (count the gatherers and order another);
//   RW 0x8F88F7 .. 0x8F88E9: walk the player's teams (`[player + 0x34C]`) and every team's member list (RW 0x66362D), and for each member with the
//   object status bit 1 (`[obj + 0x10A] & 1`, the port's OBJECT_STATUS_..., taken here as "alive and on the map") and an AI (`[obj + 0x260]`, the
//   port's Object::getAIUpdateInterface) whose vslot 0x17C (the supply truck interface, RW 0x8AD2B2) is set — count it; the result goes to
//   `[ai + 0x7C]` (RW 0x8F88EF). RW 0x8F8882 also keeps only the trucks whose vslot 0x3C (the preferred dock id) is the AI's `+ 0x74`, the economy sub
//   system's supply center: S-4194, that sub system is not ported, so every live truck counts;
//   RW 0x8F89EF: `[ai + 0x78] * 3 <= counted` -> RW 0x8F8B56 (a third of the wanted count in reserve ends the pass);
//   RW 0x8F89FE .. 0x8F8B4A: the player's `+ 0x358` byte is remembered and set, then every object of TheObjectFactory's list (`[0xDE4A40] + 0xC`, the
//   port's object list) with the status bit 1 goes through RW 0x8F5347(ai, 0, 0), the builder's "make me one of these" — the first object that accepts
//   is the maker; RW 0x8F8B69: `[ai + 0x7C]++` and the object's AI vslot 0x14 takes the order (RW 0x66C609); RW 0x8F8B4A restores the byte.
// What the port does (S-4194): the count is RW's and goes to the same field. The order is not made — the object RW 0x8F5347 asks for is the base
// builder's business (the base builder lane) — so the port only tallies that the AI asked (AISkirmishPlayer::gathererRequests, a diagnostic: not hashed, not saved) and
// leaves `[ai + 0x7C]` at the count RW would have after its own pass with no maker. Returns whether the AI is short of gatherers.
bool SkirmishAIManager::updateResourceGatherers(AISkirmishPlayer &ai)
{
	if (!ai.needsResourceGatherers) // RW 0x8F867A
	{
		return false;
	}
	if (ai.resourceGatherersHave >= 0 && ai.resourceGatherersHave >= ai.resourceGatherersWanted) // RW 0x8F868C (`jl`)
	{
		return false;
	}
	const Player *p = m_logic.players().getNthPlayer(ai.playerIndex);
	if (!p)
	{
		return false;
	}
	// RW 0x8F88F7: the live supply trucks of the player (RW 0x8F8862 the object's AI, RW 0x8F886E vslot 0x17C the supply truck interface).
	// S-4194: RW 0x8F8882 keeps only the trucks whose preferred dock (vslot 0x3C) is `[ai + 0x74]`, the economy sub system's supply center; the port has no
	// such choice (the AIPlayer's economy sub system is not ported), so every live truck counts. The count is RW's otherwise.
	int counted = 0;
	for (Object *o = m_logic.getFirstObject(); o; o = o->getNextObject())
	{
		if (!o->getControllingPlayer() || o->getControllingPlayer()->getPlayerIndex() != ai.playerIndex || o->isDestroyed()) // RW 0x8F8859 / 0x8F8941
		{
			continue;
		}
		AIUpdateInterface *update = o->getAIUpdateInterface(); // RW 0x8F8862
		if (!update || !update->getSupplyTruckAIInterface())   // RW 0x8F886E
		{
			continue;
		}
		++counted;
	}
	ai.resourceGatherersHave = counted; // RW 0x8F88EF
	// RW 0x8F89EF: the reserve check
	if (ai.resourceGatherersWanted * 3 <= counted)
	{
		return false;
	}
	// RW 0x8F8B69's order: the maker is the base builder lane's, so the port records the ask and leaves `[ai + 0x7C]` at RW's value for a pass where no
	// object accepted (retail's `inc` runs only on the accepting object's branch, RW 0x8F8A39)
	++ai.gathererRequests;
	return true;
}

namespace
{
// RW 0x6A9DA3 / 0x6A99D0: Object + 0x4D0, set while a dozer's planned building waits out of the world (DozerAIUpdate::makePhantomStructureInert
// RW 0x88D0D8, cleared by NotInert RW 0x88D123). The port keeps no byte: the status PHANTOM_STRUCTURE is there from its making to its placement
// (Construction::constructByDozer / placePhantomStructure), and between them it is out of the world
bool plannedBuilding(const Object &obj)
{
	static const int phantom = ObjectTemplateInfoBuilder::objectStatusIndex("PHANTOM_STRUCTURE");
	return phantom >= 0 && obj.testStatus((unsigned)phantom) && !obj.isInWorld();
}
} // namespace

SkirmishAIManager::~SkirmishAIManager()
{
	// GameLogic's destructor resets (and so removes the hooks) while its hook list is alive; nothing is left to remove here
}

AISkirmishPlayer *SkirmishAIManager::eventAI(const Object &obj)
{
	// RW 0x6A950B: the AI of the object's controlling player (RW 0x68B678); RW 0x6C7779 / 0x6C778A: nothing for a disabled AI
	if (!m_started)
	{
		return nullptr;
	}
	const Player *p = obj.getControllingPlayer();
	if (!p)
	{
		return nullptr;
	}
	for (auto &g : m_groups)
	{
		auto it = g->players.find(p->getPlayerIndex());
		if (it != g->players.end())
		{
			return it->second->disabled ? nullptr : it->second.get();
		}
	}
	return nullptr;
}

void SkirmishAIManager::objectEnteredWorld(Object &obj)
{
	// RW 0x68E31F: an INERT template (+ 0x110 bit 25) leaves before RW 0x68E42D
	static const int inert = KindOfTokens::indexOf("INERT");
	if (inert >= 0 && obj.isKindOf((unsigned)inert))
	{
		return;
	}
	addObject(obj); // a planned building enters as it is made and as it is placed: not inert at either time (see plannedBuilding)
}

void SkirmishAIManager::objectLeftWorld(Object &obj)
{
	// a destroyed object is out of the id lookup before its destructor runs (GameLogic::processDestroyList, GameLogic::reset). A former owner's record can
	// still hold it: the capture lists a building twice and a later owner change takes one entry away
	if (!m_logic.findObjectByID(obj.getID()))
	{
		for (auto &kv : m_records)
		{
			kv.second->objectDestroyed(m_logic, obj.getID());
		}
	}
	objectRemoved(obj); // RW 0x68C205, unconditional
}

void SkirmishAIManager::objectAdded(Object &obj)
{
	if (!plannedBuilding(obj)) // RW 0x6A9DA3
	{
		addObject(obj);
	}
}

void SkirmishAIManager::addObject(Object &obj)
{
	if (obj.isKindOfName("CAPTUREFLAG") && std::find(m_captureFlags.begin(), m_captureFlags.end(), obj.getID()) == m_captureFlags.end())
	{
		m_captureFlags.push_back(obj.getID());
	}
	// RW 0x6A9D9C: the AI first (RW 0x6C7779), then the player info record (RW 0x6A9999 -> RW 0x8E4591)
	m_counters.objectAdds += m_started ? 1u : 0u;
	if (m_eventTrace && m_started)
	{
		m_eventTrace->push_back(ObjectEvent{ true, obj.getID(), obj.getTemplate() ? obj.getTemplate()->getName() : std::string(), obj.getControllingPlayer() ? obj.getControllingPlayer()->getPlayerIndex() : -1 });
	}
	if (AISkirmishPlayer *ai = eventAI(obj))
	{
		AIBaseBuilder::onObjectEntered(m_logic, *ai, obj);
	}
	if (AIStatCollector *r = m_started && obj.getControllingPlayer() ? record(obj.getControllingPlayer()->getPlayerIndex()) : nullptr)
	{
		// lane AI5: the record's listeners (RW 0x8E3D4C) are its player's AI sub systems; they listen from AIPlayer::init on (a disabled AI's too)
		const unsigned lists = r->registerObject(obj);
		if (AISkirmishPlayer *ai = lists ? listenerAI(r->playerIndex()) : nullptr)
		{
			AIUpgrade::onRegister(m_logic, *ai, obj, lists);
		}
	}
	// lane SAVE-4c (review r3 .. r5): an object that becomes another player's (a capture, RW 0x854712 / 0x85474D, or any change of owner: Object::joinTeam
	// runs objectRemoved with the old owner, then this) is out of every other AI's tactic teams (in retail a Team object: the owner change takes the unit
	// out of it, and the brain, which a shut-down AI still runs, orders members by id) and free dozers (the port's: the old owner's AI gives it no more
	// build orders). The unit and dozer factories and the info records follow the owner change through the events (RW 0x8F0C69, RW 0x8F0C47, RW 0x8E480C)
	if (m_started && obj.getControllingPlayer())
	{
		const int owner = obj.getControllingPlayer()->getPlayerIndex();
		const ObjectID id = obj.getID();
		for (auto &g : m_groups)
		{
			for (auto &kv : g->players)
			{
				if (kv.first == owner)
				{
					continue;
				}
				AIBuildState &b = kv.second->build;
				b.freeDozers.erase(std::remove(b.freeDozers.begin(), b.freeDozers.end(), id), b.freeDozers.end());
				for (AITactic &tac : kv.second->brain.tactics)
				{
					for (AITacticTeam &team : tac.teams)
					{
						team.members.erase(std::remove(team.members.begin(), team.members.end(), id), team.members.end());
					}
				}
			}
		}
	}
}

void SkirmishAIManager::objectRemoved(Object &obj)
{
	if (plannedBuilding(obj)) // RW 0x6A99D0
	{
		return;
	}
	// RW 0x6A99CB: the AI (RW 0x6C778A), then the record (RW 0x8E480C)
	m_counters.objectRemoves += m_started ? 1u : 0u;
	if (m_eventTrace && m_started)
	{
		m_eventTrace->push_back(ObjectEvent{ false, obj.getID(), obj.getTemplate() ? obj.getTemplate()->getName() : std::string(), obj.getControllingPlayer() ? obj.getControllingPlayer()->getPlayerIndex() : -1 });
	}
	if (AISkirmishPlayer *ai = eventAI(obj))
	{
		AIBaseBuilder::onObjectLeft(m_logic, *ai, obj);
	}
	if (AIStatCollector *r = m_started && obj.getControllingPlayer() ? record(obj.getControllingPlayer()->getPlayerIndex()) : nullptr)
	{
		const unsigned lists = r->unRegisterObject(obj); // RW 0x8E3D77 (lane AI5)
		if (AISkirmishPlayer *ai = lists ? listenerAI(r->playerIndex()) : nullptr)
		{
			AIUpgrade::onUnRegister(m_logic, *ai, obj, lists);
		}
	}
}

AISkirmishPlayer *SkirmishAIManager::listenerAI(int playerIndex)
{
	for (auto &g : m_groups)
	{
		auto it = g->players.find(playerIndex);
		if (it != g->players.end())
		{
			return it->second.get();
		}
	}
	return nullptr;
}

void SkirmishAIManager::makeRecord(const Player &player)
{
	m_records[player.getPlayerIndex()] = std::make_unique<AIStatCollector>(player.getPlayerIndex()); // RW 0x8E46D9
}

AIStatCollector *SkirmishAIManager::record(int playerIndex)
{
	auto it = m_records.find(playerIndex);
	return it == m_records.end() ? nullptr : it->second.get();
}

const AIStatCollector *SkirmishAIManager::record(int playerIndex) const
{
	auto it = m_records.find(playerIndex);
	return it == m_records.end() ? nullptr : it->second.get();
}

void SkirmishAIManager::dozerIdle(Object &dozer)
{
	// RW 0x88BF4E: the dozer's controlling player's AI (no disabled test on this path)
	if (!m_started || !dozer.getControllingPlayer())
	{
		return;
	}
	for (auto &g : m_groups)
	{
		auto it = g->players.find(dozer.getControllingPlayer()->getPlayerIndex());
		if (it != g->players.end())
		{
			AIBaseBuilder::onDozerIdle(m_logic, *it->second, dozer);
			return;
		}
	}
}

void SkirmishAIManager::structureBuilt(Object &builder, Object &structure)
{
	// RW 0x86C1ED: the AI of the structure's controlling player; RW 0x6C77E4: nothing for a disabled AI
	if (AISkirmishPlayer *ai = eventAI(structure))
	{
		AIBaseBuilder::onStructureBuilt(m_logic, *ai, builder, structure, true);
	}
}

void SkirmishAIManager::unitCreated(Object &builder, Object &unit)
{
	// PORT-198: RW 0x6AA6B2 -> RW 0x6A950B picks the AI of the unit's controlling player, RW 0x6C77C9 skips a disabled one, then
	// RW 0x8F06FF(builder, unit, 0) completes an in-progress request with that factory and template. eventAI holds both the AI lookup
	// and the disabled gate (RW 0x6C7779); ON_UNIT_CREATED is the false branch of onStructureBuilt (RW 0x8F0733 onwards).
	if (AISkirmishPlayer *ai = eventAI(unit))
	{
		AIBaseBuilder::onStructureBuilt(m_logic, *ai, builder, unit, false);
	}
}

void SkirmishAIManager::reset()
{
	if (m_worldHooks != 0)
	{
		m_logic.removeWorldHooks(m_worldHooks);
		m_worldHooks = 0;
	}
	m_commanders.reset();
	m_groups.clear();
	m_infoPlayers.clear();
	m_captureFlags.clear();
	m_gates.clear(); // every gate unregisters in its destructor (RW 0x89BF87); a reset has none left
	m_records.clear();
	m_farmSites.clear();
	m_started = false;
	m_errors.clear();
	m_counters = Counters();
	m_attackedAtIds = 0; // RW 0x6A922D
	m_expansionHeuristicFrames = 0;
	m_assistTimers.clear();
	m_armyBreakerTimers.clear();
}

const AISkirmishPlayer *SkirmishAIManager::findAI(int playerIndex) const
{
	for (const auto &g : m_groups)
	{
		auto it = g->players.find(playerIndex);
		if (it != g->players.end())
		{
			return it->second.get();
		}
	}
	return nullptr;
}

const AISkirmishGroup *SkirmishAIManager::findGroup(int playerIndex) const
{
	// RW 0x6A957E: the group whose map has the player
	for (const auto &g : m_groups)
	{
		if (g->players.count(playerIndex) != 0)
		{
			return g.get();
		}
	}
	return nullptr;
}

void SkirmishAIManager::crc(StateHasher &h) const
{
	h.addU32(0x534B4149u); // "SKAI"
	h.addBool(m_started);
	h.addU32(m_attackedAtIds);
	h.addU32(m_expansionHeuristicFrames);
	h.addU32((std::uint32_t)m_assistTimers.size());
	for (const std::pair<int, unsigned> &t : m_assistTimers)
	{
		h.addI32(t.first);
		h.addU32(t.second);
	}
	// lane PORT-196: the ARMY_BREAKER taken-player timer list (RW 0xDEC168 / 0xDEC16C): the caster's player index and the frame it is free again. The delay
	// bounds are RW's constants (RW 0xBCA418 / 0xBCA42F: LOGICFRAMES_PER_SECOND * 15 / * 30) in both ports, so only the list is state. Hashed only while it
	// holds an entry, behind a marker word (the rule the newer state follows: Player's supply centers 0x5C and light points 0x338), so a game whose AI never
	// took ARMY_BREAKER keeps the hash this manager had before the lane (the perf1 / uber1 vectors among them)
	if (!m_armyBreakerTimers.empty())
	{
		h.addU32(0x9E92CAu); // RW 0x9E92CA, the decision that fills the list
		h.addU32((std::uint32_t)m_armyBreakerTimers.size());
		for (const std::pair<int, unsigned> &t : m_armyBreakerTimers)
		{
			h.addI32(t.first);
			h.addU32(t.second);
		}
	}
	if (!m_commanders.empty())
	{
		h.addU32(0x434D4452u); // "CMDR"
		m_commanders.crc(h);
	}
	// the data the AI decides from (SkirmishAIData, armies, bases and their layouts, dozers, PlayerAITypes): a peer with other data diverges here
	h.addBool(m_store != nullptr);
	if (m_store)
	{
		m_store->crc(h);
	}
	h.addU32((std::uint32_t)m_infoPlayers.size());
	for (int i : m_infoPlayers)
	{
		h.addI32(i);
	}
	h.addU32((std::uint32_t)m_records.size());
	for (const auto &kv : m_records)
	{
		kv.second->crc(h);
	}
	// Only AI groups can use the capture registry; keep no-AI and empty-registry hashes unchanged.
	if (!m_groups.empty() && !m_captureFlags.empty())
	{
		h.addU32((std::uint32_t)m_captureFlags.size());
		for (ObjectID id : m_captureFlags) { h.addU32(id); }
	}
	h.addU32((std::uint32_t)m_farmSites.size());
	for (const auto &f : m_farmSites)
	{
		AIBaseBuilder::crcRequest(*f, h);
	}
	h.addU32((std::uint32_t)m_groups.size());
	for (const auto &g : m_groups)
	{
		h.addBool(g->active);
		h.addI32(g->lastLiveCount);
		h.addU32((std::uint32_t)g->members.size());
		for (int m : g->members)
		{
			h.addI32(m);
		}
		// only a non-empty list is hashed: retail's AI code never fills it, so a live game's hash is the same as before this port
		if (!g->tasks.empty())
		{
			h.addU32((std::uint32_t)g->tasks.size());
			for (const AIGroupTask &t : g->tasks)
			{
				h.addI32(t.state);
				h.addI32(t.fromPlayer);
				h.addI32(t.toPlayer);
				h.addU32(t.remaining);
				h.addU32(t.perUpdate);
			}
		}
		for (const auto &kv : g->players)
		{
			const AISkirmishPlayer &ai = *kv.second;
			h.addI32(ai.playerIndex);
			h.addString(ai.armySide);
			h.addBool(ai.army != nullptr);
			h.addBool(ai.firstOfGroup);
			h.addBool(ai.disabled);
			h.addFloat(ai.field170);
			h.addU32(ai.creationFrame);
			h.addI32(ai.field178);
			h.addString(ai.dozerTemplate);
			h.addU32(ai.shutdownFrame);
			h.addU32(ai.retryTimer);
			if (ai.enemyIndex != -1 || ai.enemyRefreshFrame != 0) // lane RAI-POW-2: the enemy cache (RW 0x8F47EB), only once it holds a value
			{
				h.addI32(ai.enemyIndex);
				h.addU32(ai.enemyRefreshFrame);
			}
			// lane PORT-39: the gatherer bookkeeping (AIPlayer + 0x46 / + 0x78 / + 0x7C). Only an AI whose side has a SideInfo entry is hashed, so every
			// game whose data has none keeps its hash (retail's aidata.ini has the blocks; the recipes without AIData do not)
			if (ai.needsResourceGatherers || ai.resourceGatherersWanted != 0 || ai.resourceGatherersHave != -1)
			{
				h.addBool(ai.needsResourceGatherers);
				h.addI32(ai.resourceGatherersWanted);
				h.addI32(ai.resourceGatherersHave);
			}
			AIBaseBuilder::crc(ai.build, h);
			AITacticalAI::crc(ai.brain, h);
		}
	}
}

std::vector<std::string> SkirmishAIManager::stopLines()
{
	return {
		"[S-410] skirmish ai data: SkirmishAIData / ArmyDefinition / AIBase / AIDozerAssignment / PlayerAIType parse with the binary's tables; RW's "
		"tables have no terminating row, so an unknown field crashes retail where the port reports it; a CombatChainDefinition without Unit writes "
		"before RW's table (the port rejects it, S-411)",
		"[S-412] skirmish ai: TheSkirmishAIManager's creation rules, groups and update cadence are ported (RW 0x6AA030, 0x6A9EAD, 0x6A96A0, 0x8EDDF6, "
		"0x6C7946); the manager's gate list (+ 0xA74, RW 0x8ED6DC / 0x8ED726: every gate registers at construction, RW 0x89C04B -> 0x8EDA39, and the group update "
		"closes the passable enemy gates (their open geometry in the pathfinder map, RW 0x89C12F) before its AIs and reopens them after) is ported; the group's "
		"tasks (+ 0x18, RW 0x8EDB2C: the money task RW 0x99EEF4 with the finished test RW 0x8EDA5E, a missing player fails it, the payer's "
		"cash / the per-update cap / what is left bound each payment) are ported; the bodies they call are not: "
		"AISkirmishPlayer RW 0x6C75B5 / the shutdown, the wall builder (RW 0x8F0EB4's + 0xE4); a computer player builds its base (S-413), trains its army "
		"(S-415) builds farms (S-419), attacks with its tactic teams (S-417) and (lane AI5) buys its units' and structures' upgrades and its plots' expansions "
		"(+ 0x108 AIUnitUpgrader, + 0x12C AIUpgradeScienceBuilder, the player info record's listeners: S-1876); lane BACKLOG6: AIPlayer::update RW 0x8F0EB4 is checked against the BFME2 "
		"byte-matched source (RotWK adds the code 9 failure RW 0x8F1048): a request left in the queue gives up its producer; its last call, the money saver "
		"RW 0x8F0502, is ported by lane AI5 (S-413)",
		"[S-417] skirmish ai tactical layer: the enemy manager, the targets and their ENEMY_STRUCTURE heuristics, the best target, the difficulty gate, the 10 "
		"offensive prototypes' applicability, team counts and team sizes (RW 0x90BE31: SimpleAttack x2, FormationAttack x2, FlankAttack, PincerAttack, FeintAttack, "
		"AIBasePenetrationTroopsTactic, SimpleSiege, SiegeGates) with the pick's draw, the SimpleAttack body, the team builder and (lane AI-2) the started "
		"tactic's idle counters, position and idle end (RW 0x8F28DD / 0x8F135E / 0x8F27AD / 0x8F175A / 0x9B4DE7) and (r5) the bodies of FormationAttack, "
		"FlankAttack, PincerAttack, FeintAttack and AIBasePenetrationTroopsTactic with their draws (FlankAttack RW 0x9B4642 / 0x9B4720, PincerAttack RW 0x9B4067, "
		"FeintAttack RW 0x9B398D / 0x9B3A5A / 0x9B3AE4) are ported; lane BACKLOG6: AIGroup's stealth delay draw RW 0x774CEB is ported for the groups the formation "
		"manager does not take (S-895); not ported: the siege bodies, the end's merge into a nearby AI team with its draw RW 0x8F1F08 (the units are released), "
		"the tech-building OPPORTUNITY heuristic (only the One Ring OPPORTUNITY heuristic is "
		"ported), the targetless tactics other than FarmKillSquad and FlagCaptureSquad, RW 0x90CCCB, the AI team objects; "
		"lane RAI-DEF ported the DEFENSIVE heuristic (RW 0x97D74F, the player info record's position sampler groups) and the DEFENSIVE tactic (RW 0x90C436, "
		"SimpleDefense RW 0x9B4F8F / 0x9B4EF0 / 0x9B4EB7, the recruit order RW 0x9A2CA5); "
		"lane AIEXPAND-1 ported the EXPANSION heuristic (RW 0x97D035 / 0x97D191: the nearest free Player_N_Start as a position target; its frame "
		"counter is per game, retail's runs on across a process's games) and the EXPANSION tactic (RW 0x90C50C, SimpleExpansion RW 0x9B5190 / 0x9B52BD: "
		"a MenFortress request at the target, then a second base, RW 0x9B5020); "
		"lane AI-3 ported the threat finder (S-1300), the targets' threat, the retreat (RW 0x8F2784 / 0x8F243A), the failed end's threat move (RW 0x6C644C), "
		"each team's AIGroup step (RW 0x8F144C -> 0x774F2B, S-1301), a defeated AI's brain (RW 0x6C79A1), the end's merge (RW 0x8F1D88), RW 0x6C7344 and the "
		"best target's threat gate (RW 0x90B2A0, S-1302)",
		"[S-419] skirmish ai economy builder (+ 0xC0, RW 0x8EEF8F): farms on the map's FarmTemplate sites (RW 0x8EEC71), the farm decision (RW 0x8EE765), the "
		"difficulty gate (RW 0x99327C), the farm priority growth (RW 0x99F313) and the unit request's effective priority (RW 0x9EDA17) are ported; inference: the "
		"farm site pool is made at newGame in object list order (lane DECOMP-3: the economy structure count is the player info record's economy list)",
		"[S-1876] skirmish ai upgrades (lane AI5, AIUpgrade.h): AIUnitUpgrader (+ 0x108: Register RW 0x9A155C, update RW 0x9A1696), "
		"AIUpgradeScienceBuilder (+ 0x12C: Register RW 0x9A018B, update RW 0x9A0023 with RW 0x99FCC4 / 0x99FD0E / 0x99FE74 / 0x99FAEF), the upgrade and expansion "
		"requests (RW 0x99F88B / 0x99F7EF, RW 0x9ED764 / 0x9ED8C4), the heuristics IMPORTANT, BOILINGOIL, FACTORY_UNITUNLOCK and FORTRESS and the record's "
		"listeners (RW 0x8E3D4C / 0x8E3D77) and the money saver / reserve (RW 0x8F0502, 0x99E766, 0x99E79A, the wrappers RW 0x961975 / 0x96190B, "
		"S-413) are ported; not ported: the SUMMON_ANTI* heuristics (answer 3, counted), RW 0x695338's WALL_UPGRADE body test; INFERENCE: a plot's occupant is the port's CastleMemberBehavior occupant (S-952)",
		"[S-420] skirmish ai vs ai: games end through the fortress fall, the spawned worker's fade on its structure's delete (RW 0x85750D -> 0x85730B) and "
		"unfinished structures as targets (lane DECOMP-2: RW's AI::findClosestEnemy RW 0x701443 -> 0x7006D7 and its attack test RW 0x68D6A6 / 0x6C9147 / "
		"0x6C8652 never test UNDER_CONSTRUCTION); INFERENCE: the worker kill runs at the port's delete point, the defeat frames are engine pins",
		"[S-418] skirmish ai tactical layer inference: (lane DECOMP-3: the player info record AIStatCollector RW 0x8E46D9 is ported and filled by the object "
		"events RW 0x6A9D9C / 0x6A99CB, so its lists keep RW's event order; its position sampler (RW 0x8E4042, AIPositionSampler) is ported, its listeners are not; newGame's pass walks the port's "
		"default team backwards as RW's prepended member list); (lane DECOMP-2: the team builder's recruit test "
		"RW 0x9A24FC, the SUPPORT rule, the hand-over at the minimum when DEFENSIVE, full or meeting the target's threat RW 0x9A26A1, the pooled defaults and the "
		"idle dispatch RW 0x9A3040 are ported; its unit list is taken as the army list) a unit in another team is never taken (RW's priority and DEFENSIVE-target branches), a member counts until it is destroyed, the threat sum runs "
		"newest member first; RW 0x9EF9AF's path check is RW 0x6F5F65 (the target object) or RW 0x6F5BB0 (its position); the enemy score root is the double root of the float sum",
		"[S-415] skirmish ai unit builder (+ 0x38, RW 0x9A1196): the factories by unit (RW 0x9A0838, BuildAssistant slot 0x68), the composition from the "
		"ArmyDefinition percentages blended by the phase fraction (RW 0x9A0E2B / 0x82FCAB), the request list (RW 0x9A0D4F), one new request per frame among "
		"the members below their share of the command point limit with a free factory (RW 0x9A0BC0 / 0x9A0B26, one logic random draw), priority 500 in Rush "
		"else DefaultUnitPriority, and the unit request's check / queue through PROD-1 (RW 0x9EDBC6 / 0x9EDB44) and (lane DECOMP-2) the heroes "
		"(HeroBuildOrder: RW 0x9A03A1 / 0x9A0993 / 0x9A05DB, the hero factories RW 0x9A08E8, the hero list index of the check / queue) are ported; not "
		"ported: the HeroBuildOrder's CreateAHero entry of a slot with a Create-a-Hero, the money reserve (+ 0x21, cost >= 1000; a hero's "
		"money test RW 0x99E766 reads the player's money alone; S-413), the living world part (RW 0x9A0426), RotWK's second unit check RW 0x9ED764 (a "
		"GetGameLogicRandomValue(600, 1000) money floor; its request class is not identified); lane BACKLOG6: the effective priority RW 0x9EDA17 (S-419) "
		"agrees with the BFME2 byte-matched source, RotWK's row offset + 0xC4",
		"[S-416] skirmish ai unit builder inference: (lane SAVE-4c r5: a structure enters the factory map in its object event, RW 0x8F06BF -> 0x9A0838, and "
		"leaves it in its leave event, RW 0x8F0C69 -> 0x9A051D, both ported) a unit request is complete when its factory no longer holds its queue entry (RW: the production event), the phase blend of RW 0x82FCAB is computed in double "
		"for the x87 chain; (lane DECOMP-3: the owned count is the player info record's per-template count RW 0x8E3FD6, kept by Register / UnRegister)",
		"[S-413] skirmish ai base builder: the game phase (RW 0x6C7677), the start position, the angle facing the map centre, the layout choice (RW 0x9BCA8E, one "
		"logic random draw), the slots, the structure requests, the request order and processor (RW 0x8F0F7E ..) and the check / execute path through BUILD-1 "
		"(canMakeUnit, legality options 0x85, DozerAIUpdate::construct) are ported; lane AI-2: the dozer manager (RW 0x9A23A4 / 0x9A221E / 0x9A19E0: dozers queued "
		"at the DOZER_FACTORY structures), the object events (RW 0x8F069A / 0x8F0C47 / 0x8F0BBC / 0x8F0660 / 0x8F06FF) and the rebuild of a lost structure "
		"(RW 0x90D16A); lane BACKLOG6: the fortress rebuild task (AIBase + 0x28, RW 0x9BC882 / 0x9BCA33: past the Rush phase, with a free dozer and no "
		"DOZER_FACTORY within 350 of the base, the player template's StartingBuilding is requested at the base with FortressRebuildPriority); not ported: the "
		"money reserve (RotWK only: the saver RW 0x8F0502 moves PercentToSave / (3 - difficulty) of the money into the player info record every 2 seconds up to "
		"max(unit builder + 0x48, difficulty * 5000) once the AI has more than 2 economy structures; a request with + 0x21 is checked with the reserve added "
		"(RW 0x9ED82A) and draws its shortfall at the execution, RW 0x96190B / 0x9ED951 / 0x9A1AA2 -> 0x99E79A), expansions (bases after the first); "
		"INFERENCE: the game slot's player template (RW 0x90CE35) is the player's own",
		"[S-414] skirmish ai base builder inference: RW 0x97DAFC (TheFireLogicSystem's burning cells within 150 of the site -> 9) never objects: the terrain fire "
		"system is not ported (S-191); the CRT acos / sin / cos of the angle and the rotation are SimMath's deterministic versions (S-167)",
		"[S-890] skirmish ai dozer manager inference (lane AI-2): a dozer is free again whenever its task ends (RW 0x88BF4E's notification is found only on the "
		"repair-complete branch RW 0x88DBCE); the starting objects are registered in object list order (RW 0x6A9E48 walks each player's own list); the phantom "
		"structure flag that RW 0x6A9D9C / 0x6A99CB test (object + 0x4D0) is read from the PHANTOM_STRUCTURE status of an object out of the world; the "
		"created-structure call (RW 0x6AA688 -> RW 0x8F06FF(0)) is not made because the port creates a dozer's structure at the order (RW: PENDING_CONSTRUCTION, which that call skips)",
		"[S-892] horde member hub busy rule (lane AI-2; lane MOVE-2 r2 applied it in full): RW's move hub (RW 0x87468B) makes a member busy (AI command 0x31) "
		"unless both it and its horde are active, when its HORDE moves or it is idle (RW 0x874749: the isMoving is the horde's), unless it is busy; the member "
		"order's leash (RW 0x877B4F, edge distance RW 0x66352C) and active-member rule (RW 0x877B69) are applied with their prerequisite, the horde command "
		"hand-off (RW 0x89E169 -> slot 0x14 RW 0x87594C, S-1501); open: H + 0x2A0 is taken as the melee freeze and its branch (RW 0x874967: a member neither idle "
		"nor active gets aiIdle) is not run (no member pass in a melee)",
		"[S-1500] horde member slot destination inference (lane MOVE-2): RW 0x6F0889 (via RW 0x871897) is ported for the ground layer; pathfinder + 0x48, which "
		"it clears first, is taken as the ignored obstacle id; a cell of another layer than the horde's fails (the raised-layer tests RW 0x6E82B3 / 0x5E2F24 are "
		"not ported: S-4856); the wall-scaling branch RW 0x86E214 is ported (lane BACKLOG-8, HordeContain::wallScalingMemberPosition) and taken while the horde keeps "
		"a wall to scale (S-4461)",
		"[S-1501] horde command hand-off inference (lane MOVE-2 r2): RW 0x89E169's container test (the container's contain vslot 0x10) is taken as \"the horde "
		"is contained\"; its porcupine / stance branch (contain vslots 0xF0 / 0x5C / 0x60, RW 0x89DE81 / 0x89DF11) is not read; slot 0x10 RW 0x8759FF(0) is "
		"run as acceptMemberFromGarrison for every member on its way (no re-form snap); the port's move variants without an identified RotWK command number "
		"(a group move with a final angle, a queued waypoint) count as moves; a wall scaler's ground placement RW 0x70C0AD is a full setPosition",
		"[S-1502] horde melee member pass (lane MOVE-2 r3, community feedback G2): ported from RW 0x872EFC / 0x870A1B / 0x877D89 / 0x98F819: while the horde "
		"melees the contain runs the melee behaviour's update (Amoeba RW 0x9902A1: steps are stored in the member records) and turns the horde to its target, "
		"then the member pass moves every member to its record's destination (else its formation slot) through the move hub (an explicit goal, the "
		"Amoeba's always-turn near arm). INFERENCE: HoldGround's record turn states (its slots 0x20 / 0x28 / 0x2C) are not modelled (the 10 degree rule), and "
		"the horde's turn is kept from carrying the members (the port's contain would place them); G2 measured, not solved: GondorFighterHorde engages 20 % of "
		"its members on average against MordorFighterHorde (test_move2_slot_distance's MOVE2 MELEE report)",
		"[S-893] skirmish ai targetless tactics (lane AI-2 r3): the 11 prototypes, FarmKillSquad's constructor draw, the per-frame pick RW 0x90C5E2 and FarmKillSquad's "
		"applicability, setup, cleanup and update flow are ported, as is FlagCaptureSquad (RW 0x9BC39F / 0x9BC1A0 / 0x9BBFDC / 0x9BC3F4); the other 9 prototypes' applicability and bodies are not; FarmKillSquad's farm and production "
		"target choice (RW 0x9BBA51 / 0x9BB5E4 and their draws, lane RAI-TL) is ported",
		"[S-894] produced member of a destroyed horde (lane AI-2 r4): a member the queue exit hands to a horde that is already destroyed is destroyed with it "
		"(HordeContain::acceptCreatedMember); RW's acceptance slot for a destroyed horde is not read",
		"[S-895] skirmish ai offensive tactic bodies (lane AI-2 r5): Formation, Flank, Pincer, Feint and BasePenetration launch / update with their draws "
		"are ported; lane BACKLOG6: AIGroup RW 0x774897's generic path (the held-member filter, the stealth delay draw AIGroup.cpp 0x874 with the mood check "
		"write RW 0x662E01, whose byte + 0x3BC clear is not ported), its gate to the formation group manager (more than one unit, the player's source, no "
		"waypoint / target / formation type, AIData UseFormations), the manager's member filter RW 0x76FFF0, its FormationPriority test and the distance and "
		"extent refusals of the group ground path RW 0x76F115 and the tactics' command sources (RW 0x8F18AA: 0, FormationAttack RW 0x9B4D64: 2) are "
		"ported; not ported (a group they do not refuse is taken as accepted, an inference): the manager's other refusals (the ground path's terrain tests, "
		"the nearby enemy test, Pathfinder::FindGroundPath), its formation (createFormation RW 0x94FCBA, moveFormationToPos "
		"RW 0x77348C), the formation type branch (TheFormationAssistant RW 0x83320B / 0x8345F4 / 0x831CB0 / 0x834CA4, FormationAttack's layout), the "
		"click-to-gather tighten move (GameData GroupMoveClickToGatherAreaFactor, RW 0x771C3D), the amphibious branch (RW 0x68F3F2), the siege bodies and the "
		"end's merge's formation move (lane AI-3 ported the merge RW 0x8F1D88 with its draw AITactic.cpp 0x3FC; a candidate whose tactic has no target, "
		"RW 0x8F14C1, is skipped and counted)",
		"[S-1300] skirmish ai threat finder inference (lane AI-3): RW 0x7EE057 / 0x7EE166 / 0x68F0EC, the ThreatBreakdown categories (an object without one counts "
		"twice in the total, RW 0x7EDB72) and the counter table RW 0x7EDC2F / 0x7ED963 are ported; object + 0x4B8 is taken as its constructor value 1 (its writer "
		"RW 0x691A2F is not ported); an InactiveBody's health ratio is taken as 0; the ThreatBreakdown block is read from the template's raw lines (S-071): an "
		"unknown AIKindOf (a load error in retail) leaves the category -1",
		"[S-1301] skirmish ai team group step (lane AI-3): RW 0x774F2B's idle helpers (RW 0x7728E8) and the group's speed matching "
		"RW 0x77005F(1) (AIGroup::cohereMoveSpeed: the leader bands, the slowest member's speed, x0.7 ahead, x0.769 behind) are ported; Object::isAbleToAttack "
		"(RW 0x691269) is ported in full (lane DECOMP-3)",
		"[S-1302] skirmish ai best target threat gate inference (lane AI-3): RW 0x90B2A0 (the attacked-at records RW 0x6C7344 / 0x6C720A / 0x6C6F01, RW 0x6C6743, "
		"the idle army record RW 0x99E63B, the counter table RW 0x7EDC2F, the draw AITargetChooser.cpp 0xF7) is ported; inference: RW 0x6C7344 walks the "
		"player's teams in its team list order (the port: the tactics in list order, offensive before targetless, each by team index); the target finder's "
		"scan RW 0x6C6743 may reuse (RW 0x7EE166) is taken as a new scan; the idle army record reads the player info record's army list (lane DECOMP-3)",
		"[S-4194] skirmish ai gatherers (lane PORT-39): AIData's SideInfo is read (row RW 0xC1CCF0 -> parser RW 0x70011F, whose entry table RW 0xC1D7D8 .. "
		"0xC1D7F8 gives ResourceGatherersEasy / Normal / Hard through parseInt RW 0x42EC5E); RW 0x8F736E sets the AI's + 0x46 / + 0x78 / + 0x7C from its "
		"side's entry and its difficulty (0 / 1 / 2 -> + 0x8 / + 0xC / + 0x10, any other difficulty -> + 0x8), and RW 0x8F858E counts the player's live "
		"supply trucks (the objects whose AI answers vslot 0x17C, RW 0x8F886E) and orders one more while the count is short. Not ported: the order itself "
		"(RW 0x8F89FE .. 0x8F8B4A, the 0x8F5347 walk over TheObjectFactory that asks the base builder; the base builder / dozer lane owns it - the "
		"port counts, records the order in AISkirmishPlayer::gathererRequests and builds nothing), the preferred-dock filter of the count (RW 0x8F8882: "
		"the AIPlayer economy sub system's supply center is not ported) and the block's other rows (BaseDefenseStructure1 + 0x1B8, SkillSet1 .. 5, recorded "
		"by name and consumed like the AIData catch-all's). INFERENCE: the counts run at the AI's init in newGame instead of AIPlayer RW 0x8F7D71 / "
		"RW 0x8F0EB4's call sites, and a player without a skirmish difficulty (-1) takes the Easy count where retail reads TheGameLogic's difficulty "
		"(RW 0x64501B)",
	};
}

std::vector<std::string> SkirmishAIManager::report() const
{
	std::vector<std::string> out = m_errors;
	if (m_started)
	{
		size_t ais = 0;
		for (const auto &g : m_groups)
		{
			ais += g->players.size();
		}
		out.push_back("[S-412] skirmish ai: " + std::to_string(ais) + " AI player(s) in " + std::to_string(m_groups.size()) + " group(s); " +
			std::to_string(m_counters.aiUpdates) + " AI updates ran with unported bodies (AIPlayer " + std::to_string(m_counters.aiPlayerUpdates) +
			", brain " + std::to_string(m_counters.brainUpdates) + ", player info " + std::to_string(m_counters.playerInfoUpdates) + ")");
		unsigned long long draws = 0, rejects = 0, retreats = 0, merges = 0;
		for (const auto &g : m_groups)
		{
			for (const auto &kv : g->players)
			{
				draws += kv.second->brain.gateDraws;
				rejects += kv.second->brain.gateRejects;
				retreats += kv.second->brain.retreats;
				merges += kv.second->brain.merges;
			}
		}
		out.push_back("[S-1302] skirmish ai: the best-target threat gate (RW 0x90B2A0) drew " + std::to_string(draws) + " time(s) and refused " +
			std::to_string(rejects) + " target(s) (the attacked-at records' team order is inferred); " + std::to_string(retreats) + " tactic retreat(s) (RW 0x8F243A), " +
			std::to_string(merges) + " team merge(s) (RW 0x8F1D88)");
	}
	return out;
}
