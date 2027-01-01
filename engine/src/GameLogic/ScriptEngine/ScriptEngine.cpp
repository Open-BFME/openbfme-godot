// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
// See GameLogic/ScriptEngine/ScriptEngine.h for the target facts and the stops.

#include "GameLogic/ScriptEngine/ScriptEngine.h"
#include "GameLogic/ScriptEngine/ScriptEngineEditionRules.h"

#include "Common/Crc32.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/StateHash.h"
#include "Common/TeamThreats.h"
#include "Common/Team.h"
#include "Common/Xfer.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Module/EmotionModules.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/AI/AIHunt.h"
#include "GameLogic/AI/AIWaypointPath.h"
#include "GameClient/MapChunks.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/PhysicsBehavior.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ScriptEngine/ScriptActions.h"
#include "GameLogic/ScriptEngine/ScriptConditions.h"
#include "GameLogic/ScriptEngine/ScriptTemplates.h"
#include "GameLogic/ScriptEngine/ScriptThreat.h"
#include "GameLogic/SkirmishAI/AITacticalAI.h"
#include "GameLogic/SkirmishAI/SkirmishAIManager.h"
#include "GameLogic/System/ThreatFinder.h"
#include "Common/Thing/ThingFactory.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/System/ShroudManager.h"
#include "GameLogic/Map/TerrainLogic.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>

namespace
{

// the engine's own action ordinals (RW 0x60C1C9)
enum EngineAction
{
	ACT_SET_FLAG = 1,
	ACT_SET_COUNTER = 2,
	ACT_NO_OP = 5,
	ACT_SET_TIMER = 6,
	ACT_ENABLE_SCRIPT = 8,
	ACT_DISABLE_SCRIPT = 9,
	ACT_CALL_SUBROUTINE = 10,
	ACT_INCREMENT_COUNTER = 15,
	ACT_DECREMENT_COUNTER = 16,
	ACT_SET_MILLISECOND_TIMER = 20,
	ACT_SET_TREE_SWAY = 103,
	ACT_CAMERA_FADE_FIRST = 124,
	ACT_CAMERA_FADE_LAST = 127,
	ACT_SET_ATTACK_PRIORITY_THING = 132,
	ACT_SET_ATTACK_PRIORITY_KIND_OF = 133,
	ACT_SET_DEFAULT_ATTACK_PRIORITY = 134,
	ACT_SET_RANDOM_TIMER = 150,
	ACT_SET_RANDOM_MSEC_TIMER = 151,
	ACT_STOP_TIMER = 152,
	ACT_RESTART_TIMER = 153,
	ACT_ADD_TO_MSEC_TIMER = 154,
	ACT_SUB_FROM_MSEC_TIMER = 155,
	ACT_SET_RANDOM_COUNTER = 373,
	ACT_SET_COUNTER_TO_COUNTER = 374,
	ACT_SET_FLAG_TO_FLAG = 375,
	ACT_SET_COUNTER_IN_SECONDS = 415,
	ACT_SET_RANDOM_COUNTER_IN_SECONDS = 416,
	ACT_SET_COUNTER_TO_UNIT_THREAT = 439,
	ACT_SET_COUNTER_TO_TEAM_THREAT = 440,
	ACT_SET_COUNTER_TO_CLIENT_RANDOM_VALUE = 508
};

// Parameter access as RotWK compiles getParameter(i): a missing parameter is a null pointer the callers dereference; the parsers guarantee the
// template's count, so an absent one is an internal error here (never invented)
const ScriptParameter &param(const std::vector<ScriptParameter> &p, size_t i)
{
	static const ScriptParameter kEmpty;
	return i < p.size() ? p[i] : kEmpty;
}

bool compareOp(int op, std::int32_t a, std::int32_t b)
{
	// RW 0x608B28 / 0x7E888B / 0x7E8954: 0 <, 1 <=, 2 ==, 3 >=, 4 >, 5 !=, anything else false
	switch (op)
	{
	case 0: return a < b;
	case 1: return a <= b;
	case 2: return a == b;
	case 3: return a >= b;
	case 4: return a > b;
	case 5: return a != b;
	default: return false;
	}
}

} // namespace

ScriptEngine::ScriptEngine(GameLogic &logic)
	: m_logic(logic)
{
	resetBreeze(); // lane VISUAL-2: the reset's values before the first reset
}

ScriptEngine::~ScriptEngine()
{
	if (m_createActionsTeams)
	{
		m_createActionsTeams->setCreateActionsHook(nullptr); // lane TEAMEVENTS-1: the factory outlives the game's logic
	}
}

// lane SKIRMISH-VALUE: RW 0x603300 (see the header)
void ScriptEngine::notifyOfObjectCreationOrDestruction()
{
	m_frameObjectCountChanged = m_logic.getFrame(); // mov eax, [0xDE412C]; mov eax, [eax + 0x40]; mov [ecx + 0x1A25C], eax
}

ScriptEngine::ConditionCache &ScriptEngine::conditionCache(const ScriptCondition &c)
{
	const void *owner = m_genericCopy ? m_genericCopy : static_cast<const void *>(m_currentScript);
	return m_conditionCaches[std::make_pair(owner, &c)];
}

std::string ScriptEngine::currentScriptName() const
{
	return m_currentScript && m_currentScript->def ? m_currentScript->def->name : std::string();
}

void ScriptEngine::reset()
{
	m_loaded = false;
	m_firstUpdate = true;
	m_musicSide = -1;
	m_musicLists.clear();
	m_gameDifficulty = 1;                  // lane CAMP-1H: RW 0x609851 (+ 0x1A5C4 = 1)
	m_objectsReceiveDifficultyBonus = true; // lane CAMP-1H: RW 0x609857 (+ 0x1A5D5 = 1)
	m_frameObjectCountChanged = 0;          // lane SKIRMISH-VALUE: RW 0x609750 (+ 0x1A25C = 0)
	m_conditionCaches.clear();              // lane SKIRMISH-VALUE: retail's conditions are parsed anew (RW 0x7B3202: + 0x44 / + 0x48 = 0)
	m_genericCopy = nullptr;
	m_sides.clear();
	m_counters.clear();
	m_flags.clear();
	m_namedObjects.clear();
	m_namedMapReveals.clear();
	m_references.clear();
	m_teamReferences.clear(); // RW 0x6097B3: + 0x191C4 emptied with + 0x191B8
	m_objectLists.clear();
	m_triggers = nullptr;
	m_runtimeTriggers.clear(); // lane HUD-5
	m_cameras = nullptr;
	m_currentPlayer = nullptr;
	m_currentSide.clear();
	m_currentScript = nullptr;
	m_clientRequests.clear();
	m_endRequests.clear();
	m_sequential.clear();
	for (size_t i = 0; i < m_acquiredSciences.size(); ++i) // donor Open-BFME-2 ScriptEngine::reset (0x00209ABE): the 20 m_acquiredSciences vectors cleared
	{
		const Player *p = m_logic.players().getNthPlayer((int)i);
		m_acquiredSciences[i].clear(p ? &p->science() : nullptr);
	}
	m_audioTimers.clear();
	for (std::vector<TriggeredSpecialPower> &l : m_triggeredSpecialPowers) // lane BACKLOG4: RW 0x607FB3
	{
		l.clear();
	}
	for (std::vector<TriggeredSpecialPower> &l : m_completedUpgrades) // lane MODCOMPAT-AI: RW 0x607FB3
	{
		l.clear();
	}
	for (std::vector<TriggeredSpecialPower> &l : m_completedSpecialPowers)
	{
		l.clear();
	}
	for (auto &m : m_objectCounts) // LOCAL-94: DONOR BFME2 0x00209ABE (ScriptEngine::reset clears the 20 m_objectCounts maps at RW + 0x1A264)
	{
		m.clear();
	}
	m_lastEvaEventPositions.clear(); // LOCAL-94: logic-side EVA event positions
	m_genericScripts.clear(); // lane CAMP-1H
	m_thisTeam = nullptr;
	m_stats = Stats();
	resetBreeze(); // lane VISUAL-2
	m_attackPriorities.reset(); // lane TARGET-1 (ZH ScriptEngine::reset empties the table; INFERENCE for RotWK, AttackPriority.h)
}

void ScriptEngine::resetBreeze()
{
	// RW 0x6097C9 .. 0x609843 (the reset's breeze stores, in this order)
	m_breeze.direction = 1.0471975803375244f;                        // 0xBF9F20: PI / 3
	m_breeze.directionX = SimMath::sinDet(m_breeze.direction);       // RW 0x42F4D0 (fsin)
	m_breeze.directionY = SimMath::cosDet(m_breeze.direction);       // RW 0x42F4E0 (fcos)
	m_breeze.intensity = 0.027488935738801956f;                       // 0xBF9F1C: 0.035f * PI / 4
	m_breeze.lean = 0.015707964077591896f;                            // 0xBF9F18: 0.02f * PI / 4
	m_breeze.breezePeriod = (std::int16_t)(LOGICFRAMES_PER_SECOND * 10); // 0xD9F608 (logic frames per second) * 10
	m_breeze.randomness = 0.2f;                                       // 0xBDAD78
	m_breeze.breezeVersion = 0;
}

void ScriptEngine::setSway(float direction, float intensity, float lean, int breezePeriod, float randomness)
{
	// RW 0x6031A9: the parameters' real / int fields; the period is stored as a short, then raised to 1
	++m_breeze.breezeVersion;
	m_breeze.direction = direction;
	m_breeze.directionX = SimMath::sinDet(direction);
	m_breeze.directionY = SimMath::cosDet(direction);
	m_breeze.intensity = intensity;
	m_breeze.lean = lean;
	m_breeze.breezePeriod = (std::int16_t)breezePeriod;
	if (m_breeze.breezePeriod < 1)
	{
		m_breeze.breezePeriod = 1;
	}
	m_breeze.randomness = randomness;
}

bool ScriptEngine::didPlayerAcquireScience(const Player &p, ScienceType st, bool consume)
{
	const int index = p.getPlayerIndex();
	if (index < 0 || index >= (int)m_acquiredSciences.size()) // RW 0x759646: -1 < index && index < 0x14
	{
		return false;
	}
	return m_acquiredSciences[(size_t)index].didAcquire(p.science(), st, consume);
}

// RW 0x60A377 / 0x60BCE5 want a list's scripts and its groups apart (ScriptList + 0x10 / + 0xC; a group's + 8 / + 4): the file's interleaved
// items are split, each kind keeping its file order
void ScriptEngine::buildGroup(const std::vector<ScriptItem> &items, const std::string &side, RGroup &out)
{
	for (const ScriptItem &it : items)
	{
		if (it.script)
		{
			std::unique_ptr<RScript> s = std::make_unique<RScript>();
			s->def = it.script.get();
			s->sideName = side;
			s->active = it.script->isActive; // RW 0x7B83CC: + 0x40 = + 0x28 = the stored active flag
			out.scripts.push_back(std::move(s));
			++m_stats.scripts;
		}
		else if (it.group)
		{
			std::unique_ptr<RGroup> g = std::make_unique<RGroup>();
			g->name = it.group->name;
			g->active = it.group->isActive;
			g->subroutine = it.group->isSubroutine;
			buildGroup(it.group->items, side, *g);
			out.groups.push_back(std::move(g));
			++m_stats.groups;
		}
	}
}

void ScriptEngine::newGame(const std::vector<SideScripts> &sides, const std::vector<TriggerArea> *triggers, const std::vector<NamedCamera> *cameras,
	bool warOfTheRing, const std::vector<const ScriptList *> &musicLists)
{
	reset();
	m_triggers = triggers;
	m_cameras = cameras;
	m_warOfTheRing = warOfTheRing;
	m_sides.resize(sides.size());
	for (size_t i = 0; i < sides.size(); ++i)
	{
		m_sides[i].name = sides[i].sideName;
		for (const ScriptList *list : sides[i].lists)
		{
			if (list)
			{
				buildGroup(list->items, sides[i].sideName, m_sides[i].root);
			}
		}
	}
	m_stats.sides = m_sides.size();
	// RW 0x73173A (BFME2 0x72FD8E): the music library belongs to the first side whose playerName is empty (none: no music)
	for (size_t i = 0; i < m_sides.size() && !musicLists.empty() && m_musicSide < 0; ++i)
	{
		if (m_sides[i].name.empty())
		{
			m_musicSide = (int)i;
			m_musicLists = musicLists;
		}
	}
	for (size_t i = 0; i < m_sides.size(); ++i)
	{
		std::set<std::string> named;
		firstEvaluationFrames(sides[i].lists, &m_sides[i].root, named);
		if ((int)i == m_musicSide)
		{
			firstEvaluationFrames(m_musicLists, nullptr, named);
		}
	}
	m_loaded = true;
	// lane TEAMEVENTS-1: from now on a new team runs its production-condition actions at once; the teams made before the scripts existed (see
	// TeamFactory::setCreateActionsHook) run theirs now, in creation order
	TeamFactory &teams = m_logic.players().teams();
	m_createActionsTeams = &teams;
	teams.setCreateActionsHook([this](TeamPrototype &proto) { return runTeamCreateActions(proto); });
	for (TeamPrototype *proto : teams.takePendingCreateActions())
	{
		runTeamCreateActions(*proto);
	}
}

// RW 0x607630 (ScriptEngine::newMap; BFME2 0x6062A8 is the per-script part, the same) walks each side's script name index: file order, every group depth, the first script of a name only (RW 0x7B72C3).
// RW 0x605E03 (checkConditionsForTeamNames) per script: DelayEvaluationSeconds (+ 0x20) < 1 -> + 0x3C = 0; else a draw of 0 .. 2 *
// LOGICFRAMES_PER_SECOND (line 0xAB4), in a War of the Ring game (RW 0x5DC46C) 0 .. the seconds (line 0xAB9). `root` null: the draws alone.
// `named` is shared across the side's own lists and its music library (retail holds one name index per side).
void ScriptEngine::firstEvaluationFrames(const std::vector<const ScriptList *> &lists, RGroup *root, std::set<std::string> &named)
{
	std::map<const Script *, RScript *> runtime;
	std::vector<RGroup *> groups;
	if (root)
	{
		groups.push_back(root);
	}
	while (!groups.empty())
	{
		RGroup *g = groups.back();
		groups.pop_back();
		for (const std::unique_ptr<RScript> &s : g->scripts)
		{
			runtime[s->def] = s.get();
		}
		for (const std::unique_ptr<RGroup> &c : g->groups)
		{
			groups.push_back(c.get());
		}
	}
	const std::function<void(const std::vector<ScriptItem> &)> walk = [&](const std::vector<ScriptItem> &items) {
		for (const ScriptItem &it : items)
		{
			if (it.group)
			{
				walk(it.group->items);
				continue;
			}
			if (!it.script || !named.insert(it.script->name).second || it.script->delayEvaluationSeconds < 1)
			{
				continue;
			}
			const int frame = m_warOfTheRing ? m_logic.random().getValue(0, it.script->delayEvaluationSeconds, "ScriptEngine.cpp", 0xAB9)
											 : m_logic.random().getValue(0, 2 * LOGICFRAMES_PER_SECOND, "ScriptEngine.cpp", 0xAB4);
			const auto found = runtime.find(it.script.get());
			if (found != runtime.end())
			{
				found->second->frameToEvaluateAt = (UnsignedInt)frame;
			}
		}
	};
	for (const ScriptList *list : lists)
	{
		if (list)
		{
			walk(list->items);
		}
	}
}

// The music library's start script runs in the logic's first script update and sets one timer from the logic generator (SET_RANDOM_MSEC_TIMER, RW 0x609092);
// its other choices draw the client's (SET_COUNTER_TO_CLIENT_RANDOM_VALUE). The value is the client's concern, the draw every peer's.
// Walks active immediate non-subroutine scripts in RW 0x60A377 / 0x60BCE5 order (scripts before child groups), following CALL_SUBROUTINE into active
// subroutines (in retail Music_MusicScripts_Single.map, ___MusicScript_InitController calls ___MusicScript_PhaseInit which runs SET_RANDOM_MSEC_TIMER 600..900).
// Conditions are not evaluated here (S-711).
void ScriptEngine::musicStartDraws()
{
	std::map<std::string, const Script *> scriptsByName;
	std::map<std::string, const ScriptGroup *> groupsByName;
	const std::function<void(const std::vector<ScriptItem> &)> index = [&](const std::vector<ScriptItem> &items) {
		for (const ScriptItem &it : items)
		{
			if (it.group)
			{
				groupsByName.emplace(it.group->name, it.group.get());
				index(it.group->items);
			}
			else if (it.script)
			{
				scriptsByName.emplace(it.script->name, it.script.get());
			}
		}
	};
	for (const ScriptList *list : m_musicLists)
	{
		if (list)
		{
			index(list->items);
		}
	}
	const auto allowedDifficulty = [&](const Script &s) {
		int difficulty = m_gameDifficulty;
		if (m_currentPlayer && m_currentPlayer->isSkirmishAI() && m_currentPlayer->getSkirmishDifficulty() >= 0)
		{
			difficulty = m_currentPlayer->getSkirmishDifficulty();
		}
		if (difficulty == 0)
		{
			return s.easy;
		}
		if (difficulty == 1)
		{
			return s.normal;
		}
		if (difficulty > 1 && difficulty < 4)
		{
			return s.hard;
		}
		return true;
	};
	std::set<const Script *> visitedScripts;
	std::set<const ScriptGroup *> visitedGroups;
	std::function<void(const Script &)> runScript;
	const std::function<void(const std::vector<ScriptItem> &)> walk = [&](const std::vector<ScriptItem> &items) {
		for (const ScriptItem &it : items)
		{
			if (it.script && !it.script->isSubroutine && it.script->delayEvaluationSeconds <= 0)
			{
				runScript(*it.script);
			}
		}
		for (const ScriptItem &it : items)
		{
			if (it.group && it.group->isActive && !it.group->isSubroutine)
			{
				walk(it.group->items);
			}
		}
	};
	runScript = [&](const Script &s) {
		if (!s.isActive || !allowedDifficulty(s) || !visitedScripts.insert(&s).second)
		{
			return;
		}
		for (const ScriptActionRec &a : s.actions)
		{
			if (a.resolved == ACT_SET_RANDOM_MSEC_TIMER)
			{
				m_logic.random().getValue(SimMath::cvttss2si(param(a.params, 1).realValue), SimMath::cvttss2si(param(a.params, 2).realValue), "ScriptEngine.cpp", 0x9FC);
			}
			else if (a.resolved == ACT_CALL_SUBROUTINE)
			{
				const std::string target = qualify(param(a.params, 0).stringValue).second;
				const auto gi = groupsByName.find(target);
				if (gi != groupsByName.end() && gi->second->isSubroutine && gi->second->isActive && visitedGroups.insert(gi->second).second)
				{
					walk(gi->second->items);
				}
				const auto si = scriptsByName.find(target);
				if (si != scriptsByName.end() && si->second->isSubroutine)
				{
					runScript(*si->second);
				}
			}
		}
	};
	for (const ScriptList *list : m_musicLists)
	{
		if (list)
		{
			walk(list->items);
		}
	}
}

bool ScriptEngine::runTeamCreateActions(TeamPrototype &proto)
{
	if (!m_loaded)
	{
		return false;
	}
	const std::string &name = proto.templateScripts().productionCondition;
	const Player *owner = proto.getControllingPlayer();
	const std::string savedSide = m_currentSide;
	m_currentSide = owner ? owner->getPlayerName() : std::string(); // RW 0x758ECB: prototype + 0x10 (the owner's name)
	const std::string scope = qualify(name).first;
	RScript *sc = findScript(name);
	if (!sc)
	{
		m_currentSide = savedSide;
		note("teamProductionCondition script not found: '" + name + "' (team " + proto.getName() + ")"); // retail: nothing runs
		return true;
	}
	Team *const savedTeam = m_thisTeam;
	Player *const savedPlayer = m_currentPlayer;
	m_currentSide = scope; // RW 0x60D053: RW 0x604243 with the side the lookup answered
	m_thisTeam = nullptr;
	m_currentPlayer = nullptr;
	executeActions(sc->def->actions, *sc);
	m_thisTeam = savedTeam;
	m_currentPlayer = savedPlayer;
	m_currentSide = savedSide;
	++m_stats.teamCreateActionsRun;
	return true;
}

// ---- names ------------------------------------------------------------------------------------------------------------------------------------

// RW 0x0072C43C (split) / RW 0x0072CDAB (DONOR BFME2 0x0032B389 Rva0032B389Join: "Side/name" join): a name without '/' belongs to the current side
std::pair<std::string, std::string> ScriptEngine::qualify(const std::string &name) const
{
	const size_t slash = name.find('/');
	if (slash != std::string::npos)
	{
		return { name.substr(0, slash), name.substr(slash + 1) };
	}
	return { m_currentSide, name };
}

const ScriptEngine::Counter *ScriptEngine::findCounter(const std::string &name) const
{
	auto it = m_counters.find(qualify(name));
	return it == m_counters.end() ? nullptr : &it->second;
}

ScriptEngine::Counter &ScriptEngine::counter(const std::string &name)
{
	return m_counters[qualify(name)];
}

// Both editions: RW 0x00608249 (DONOR BFME2 0x0020881A ScriptEngine::rva0020881A)
bool *ScriptEngine::findFlag(const std::string &name)
{
	auto it = m_flags.find(qualify(name));
	return it == m_flags.end() ? nullptr : &it->second;
}

bool &ScriptEngine::flag(const std::string &name)
{
	return m_flags[qualify(name)];
}

ScriptEngine::RSide *ScriptEngine::findSide(const std::string &name)
{
	for (RSide &s : m_sides)
	{
		if (s.name == name)
		{
			return &s;
		}
	}
	return nullptr;
}

// Both editions: RW 0x007B712D (DONOR BFME2 0x003B6633 Rva003B573E::rva003B6633) -> RW 0x007B6287 (DONOR BFME2 0x003B573E Rva003B573E::rva003B573E)
ScriptEngine::RScript *ScriptEngine::findScriptIn(RGroup &g, const std::string &name)
{
	for (std::unique_ptr<RScript> &s : g.scripts)
	{
		if (s->def->name == name)
		{
			return s.get();
		}
	}
	for (std::unique_ptr<RGroup> &c : g.groups)
	{
		if (RScript *s = findScriptIn(*c, name))
		{
			return s;
		}
	}
	return nullptr;
}

ScriptEngine::RGroup *ScriptEngine::findGroupIn(RGroup &g, const std::string &name)
{
	for (std::unique_ptr<RGroup> &c : g.groups)
	{
		if (c->name == name)
		{
			return c.get();
		}
		if (RGroup *r = findGroupIn(*c, name))
		{
			return r;
		}
	}
	return nullptr;
}

// RW 0x00604A5D: the qualified name's side list (RW 0x00604986: the player whose name key is the side part), then the script by name in it
// (RW 0x007B72C3 ScriptList::findScriptByName: the name index covers the list's scripts at every group depth; the first in file order wins).
ScriptEngine::RScript *ScriptEngine::findScript(const std::string &name)
{
	const std::pair<std::string, std::string> q = qualify(name);
	RSide *side = findSide(q.first);
	return side ? findScriptIn(side->root, q.second) : nullptr;
}

// Both editions: RW 0x007B72EC (DONOR BFME2 0x003B6911 ScriptList::rva003B6911) looks up a script group by name in the side's ScriptList.
ScriptEngine::RGroup *ScriptEngine::findGroup(const std::string &name)
{
	const std::pair<std::string, std::string> q = qualify(name);
	RSide *side = findSide(q.first);
	return side ? findGroupIn(side->root, q.second) : nullptr;
}

bool ScriptEngine::scriptActive(const std::string &name) const
{
	RScript *s = const_cast<ScriptEngine *>(this)->findScript(name);
	return s && s->active;
}

const TriggerArea *ScriptEngine::findTrigger(const std::string &name) const
{
	if (m_triggers)
	{
		for (const TriggerArea &t : *m_triggers)
		{
			if (t.name == name)
			{
				return &t;
			}
		}
	}
	return nullptr;
}

// lane HUD-5 (see ScriptEngine.h)
int ScriptEngine::addPolygonTrigger(const TriggerArea &area, TriggerCallback callback)
{
	if (m_runtimeTriggerLoad)
	{
		throw std::logic_error("ScriptEngine: a run-time polygon trigger '" + area.name + "' was added while a snapshot loads (its owner's xfer puts it back)");
	}
	RuntimeTrigger t;
	t.area = std::make_shared<TriggerArea>(area);
	t.callback = std::move(callback);
	m_runtimeTriggers.push_back(std::move(t));
	return (int)triggerAreaCount() - 1;
}

// lane CASTLEAREA-1 (see ScriptEngine.h)
void ScriptEngine::removePolygonTrigger(int index)
{
	const size_t mapCount = m_triggers ? m_triggers->size() : 0;
	if (index < 0 || (size_t)index < mapCount || (size_t)index - mapCount >= m_runtimeTriggers.size())
	{
		return;
	}
	RuntimeTrigger &t = m_runtimeTriggers[(size_t)index - mapCount];
	t.area = std::make_shared<TriggerArea>();
	t.callback = nullptr;
	for (Object *o = m_logic.getFirstObject(); o; o = o->getNextObject())
	{
		o->removeTriggerEntries(index); // RW 0x6263AF -> RW 0x68B9E9
	}
}

void ScriptEngine::beginRuntimeTriggerLoad()
{
	m_runtimeTriggers.clear();
	m_runtimeTriggerLoad = true;
}

void ScriptEngine::addPolygonTriggerAt(int index, const TriggerArea &area, TriggerCallback callback)
{
	const size_t mapCount = m_triggers ? m_triggers->size() : 0;
	if (!m_runtimeTriggerLoad)
	{
		throw std::logic_error("ScriptEngine: addPolygonTriggerAt outside a snapshot load");
	}
	// the bound: an object holds at most 7 entries, a castle a handful of areas; a saved index this far out is a corrupt snapshot, not a game's
	if (index < 0 || (size_t)index < mapCount || (size_t)index - mapCount >= 0x10000)
	{
		throw XferException("the snapshot's run-time trigger '" + area.name + "' has the index " + std::to_string(index) + " (the map has " +
			std::to_string(mapCount) + " triggers)");
	}
	const size_t slot = (size_t)index - mapCount;
	while (m_runtimeTriggers.size() <= slot)
	{
		RuntimeTrigger empty;
		empty.area = std::make_shared<TriggerArea>();
		m_runtimeTriggers.push_back(std::move(empty));
	}
	RuntimeTrigger &t = m_runtimeTriggers[slot];
	if (t.callback)
	{
		throw XferException("the snapshot gives the run-time trigger index " + std::to_string(index) + " twice");
	}
	t.area = std::make_shared<TriggerArea>(area);
	t.callback = std::move(callback);
}

void ScriptEngine::endRuntimeTriggerLoad()
{
	m_runtimeTriggerLoad = false;
}

size_t ScriptEngine::triggerAreaCount() const
{
	return (m_triggers ? m_triggers->size() : 0) + m_runtimeTriggers.size();
}

const TriggerArea &ScriptEngine::triggerAreaAt(size_t i) const
{
	const size_t mapCount = m_triggers ? m_triggers->size() : 0;
	return i < mapCount ? (*m_triggers)[i] : *m_runtimeTriggers[i - mapCount].area;
}

void ScriptEngine::triggerCallback(size_t i, Object &obj, bool entered) const
{
	const size_t mapCount = m_triggers ? m_triggers->size() : 0;
	if (!m_runtimeTriggerLoad && i >= mapCount && i - mapCount < m_runtimeTriggers.size() && m_runtimeTriggers[i - mapCount].callback)
	{
		m_runtimeTriggers[i - mapCount].callback(obj, entered); // RW 0x6E4B21 / 0x6E4B3E (the map's triggers carry no callback)
	}
}

int ScriptEngine::triggerIndex(const TriggerArea *t) const
{
	if (!m_triggers || !t || t < m_triggers->data() || t >= m_triggers->data() + m_triggers->size())
	{
		return -1;
	}
	return (int)(t - m_triggers->data());
}

const NamedCamera *ScriptEngine::findNamedCamera(const std::string &name) const
{
	if (m_cameras)
	{
		for (const NamedCamera &c : *m_cameras)
		{
			if (c.name == name)
			{
				return &c;
			}
		}
	}
	return nullptr;
}

// ---- object type lists ---------------------------------------------------------------------------------------------------------------------------

// RW 0x759D77 (list name, type name, add): RW 0x759158 finds the list (a new ObjectTypes of that name is appended when there is none); RW 0x778F6C adds
// the type (ZH ObjectTypes::addObjectType: once), RW 0x778F3A removes it; an empty list is removed (RW 0x604067)
void ScriptEngine::objectListAdd(const std::string &list, const std::string &type, bool add)
{
	size_t i = 0;
	for (; i < m_objectLists.size(); ++i)
	{
		if (m_objectLists[i].first == list)
		{
			break;
		}
	}
	if (i == m_objectLists.size())
	{
		m_objectLists.emplace_back(list, std::vector<std::string>());
	}
	std::vector<std::string> &types = m_objectLists[i].second;
	auto it = std::find(types.begin(), types.end(), type);
	if (add)
	{
		if (it == types.end())
		{
			types.push_back(type);
		}
	}
	else if (it != types.end())
	{
		types.erase(it);
	}
	if (types.empty())
	{
		m_objectLists.erase(m_objectLists.begin() + (long)i);
	}
}

const std::vector<std::string> *ScriptEngine::findObjectList(const std::string &list) const
{
	for (const auto &l : m_objectLists)
	{
		if (l.first == list)
		{
			return &l.second;
		}
	}
	return nullptr;
}

// Both editions: RW 0x00603B6A (DONOR BFME2 0x00204224 ObjectTypes::getNthInList)
std::string ScriptEngine::objectListGetNth(const std::string &list, int index) const
{
	if (index < 0)
	{
		return std::string();
	}
	const std::vector<std::string> *types = findObjectList(list);
	if (!types || static_cast<size_t>(index) >= types->size())
	{
		return std::string();
	}
	return (*types)[static_cast<size_t>(index)];
}

// ---- the named object cache ---------------------------------------------------------------------------------------------------------------------

void ScriptEngine::objectNamed(Object &obj)
{
	if (obj.getName().empty())
	{
		return;
	}
	for (auto &e : m_namedObjects)
	{
		if (e.first == obj.getName())
		{
			e.second = obj.getID();
			return;
		}
	}
	m_namedObjects.emplace_back(obj.getName(), obj.getID());
}

void ScriptEngine::setReference(const std::string &name, const Object &obj)
{
	// RW 0x608397: the key (+ 0x1A20C, name) (RW 0x42C1CC), insert-or-find (RW 0x60741E), the node's + 0x18 = the object's id
	m_references[{ m_currentSide, name }] = obj.getID();
}

void ScriptEngine::setTeamReference(const std::string &name, const Team &team)
{
	// RW 0x608627: the key (+ 0x1A20C, name) (RW 0x42C1CC), insert-or-find in + 0x191C4 (RW 0x60741E), the node's + 0x18 = the team's id (+ 0x34)
	m_teamReferences[{ m_currentSide, name }] = team.getID();
}

void ScriptEngine::copyReference(const std::string &name, const std::string &source)
{
	// RW 0x608504: an empty source returns (RW 0x60851B .. 0x608532); the source's key (RW 0x604043 -> RW 0x72C43C), find (RW 0x606EA0); found: the
	// key (+ 0x1A20C, name) (RW 0x42C1CC), insert-or-find (RW 0x60741E), the node's + 0x18 = the source node's + 0x18
	if (source.empty())
	{
		return;
	}
	const auto it = m_references.find(qualify(source));
	if (it != m_references.end())
	{
		const ObjectID id = it->second;
		m_references[{ m_currentSide, name }] = id;
	}
}

void ScriptEngine::nameInCache(const std::string &name, const Object &obj)
{
	if (name.empty())
	{
		return;
	}
	for (auto &e : m_namedObjects)
	{
		if (e.first == name)
		{
			e.second = obj.getID();
			return;
		}
	}
	m_namedObjects.emplace_back(name, obj.getID());
}

void ScriptEngine::transferObjectName(const std::string &name, Object &obj)
{
	if (name.empty())
	{
		return;
	}
	if (!obj.getName().empty())
	{
		for (auto &e : m_namedObjects) // RW 0x603912: the first entry of the object
		{
			if (e.second == obj.getID())
			{
				e.second = INVALID_ID;
				break;
			}
		}
	}
	obj.friend_setNameUncached(name); // Object + 0x88
	for (auto &e : m_namedObjects)
	{
		if (e.first == name)
		{
			e.second = obj.getID();
			return;
		}
	}
}

bool ScriptEngine::isInNamedCache(const Object &obj) const
{
	// RW 0x759601: a name (RW 0x4065AA against ""), else a reference whose id (+ 0x18) is the object's (+ 0x74)
	if (!obj.getName().empty())
	{
		return true;
	}
	for (const auto &e : m_references)
	{
		if (e.second == obj.getID())
		{
			return true;
		}
	}
	return false;
}

Object *ScriptEngine::getUnitNamed(const std::string &name) const
{
	if (name.empty())
	{
		return nullptr;
	}
	// RW 0x75A284 .. 0x75A2E5: the reference map first (find RW 0x606EA0); a hit answers with its object, null when it is gone (RW 0x449681)
	if (!m_references.empty())
	{
		const auto it = m_references.find(qualify(name));
		if (it != m_references.end())
		{
			return m_logic.findObjectByID(it->second);
		}
	}
	// RW 0x75A2FF: the named cache (+ 0x1A220)
	for (const auto &e : m_namedObjects)
	{
		if (e.first == name)
		{
			return m_logic.findObjectByID(e.second);
		}
	}
	return nullptr;
}

bool ScriptEngine::didUnitExist(const std::string &name) const
{
	for (const auto &e : m_namedObjects)
	{
		if (e.first == name)
		{
			return m_logic.findObjectByID(e.second) == nullptr;
		}
	}
	return false;
}

// ---- seconds -> frames --------------------------------------------------------------------------------------------------------------------------

// RW 0x60911C: fld [0.005f]; fmul [seconds]; fmul [1000.0f]; fstp qword; call ceil; fstp dword; fld dword; fistp (PC24, round to nearest)
std::int32_t ScriptEngine::secondsToFrames(float seconds)
{
	const double product = NumericState::pc24MulW(NumericState::pc24MulW((double)0.005f, (double)seconds), (double)1000.0f);
	const float rounded = NumericState::fstpDword(NumericState::ceilD(product));
	return NumericState::fistp32((double)rounded);
}

// ---- the frame ----------------------------------------------------------------------------------------------------------------------------------

void ScriptEngine::update()
{
	if (!m_loaded)
	{
		return;
	}
	// RW 0x60CC67 runs unless the War of the Ring per-player gate says no (not ported: a War of the Ring battle runs every frame here, S-1185)
	const bool firstUpdate = m_firstUpdate;
	if (m_firstUpdate)
	{
		// RW 0x60A3CB (createNamedCache): the cache is rebuilt from the live objects in object list order, so objects named before the game's scripts
		// were loaded are found; later names reach it through Object::setName (objectNamed)
		m_firstUpdate = false;
		m_namedObjects.clear();
		for (Object *o = m_logic.getFirstObject(); o; o = o->getNextObject())
		{
			objectNamed(*o);
		}
	}
	++m_stats.updates;
	// (the close-window / end-game timers and the fades, RW 0x1A208 / 0x1A204 / 0x1A238, belong to the client requests here: S-1182)
	// RW 0x60CDA5: every countdown counter with a value >= 0 decrements
	for (auto &kv : m_counters)
	{
		if (kv.second.countdown && kv.second.value > -1)
		{
			--kv.second.value;
		}
	}
	PlayerList &players = m_logic.players();
	for (size_t i = 0; i < m_sides.size(); ++i)
	{
		m_currentPlayer = players.getNthPlayer((int)i);
		m_currentSide = m_currentPlayer ? m_currentPlayer->getPlayerName() : m_sides[i].name;
		if (m_currentPlayer && m_currentPlayer->getPlayerName() != m_sides[i].name)
		{
			note("side " + std::to_string(i) + " '" + m_sides[i].name + "' is player '" + m_currentPlayer->getPlayerName() + "' (the lists are not aligned)");
		}
		executeScripts(m_sides[i].root.scripts);
		executeGroups(m_sides[i].root.groups);
		if (firstUpdate && (int)i == m_musicSide)
		{
			musicStartDraws();
		}
		m_currentPlayer = nullptr;
		m_currentSide.clear();
	}
	// lane CAMP-1H: RW 0x6A8541 (ThePlayerList->updateTeamStates); RW 0x862535 is not ported (S-1185); then the sequential scripts (RW 0x60C441)
	updateTeamStates();
	updateSequentialScripts();
}

// RW 0x60A377: the scripts of one list, a subroutine script skipped
void ScriptEngine::executeScripts(std::vector<std::unique_ptr<RScript>> &scripts)
{
	for (size_t i = 0; i < scripts.size(); ++i)
	{
		RScript &s = *scripts[i];
		if (!s.def->isSubroutine)
		{
			executeScript(s);
		}
	}
}

// RW 0x60BCE5: an active non-subroutine group runs its scripts, then its child groups
void ScriptEngine::executeGroups(std::vector<std::unique_ptr<RGroup>> &groups)
{
	for (size_t i = 0; i < groups.size(); ++i)
	{
		RGroup &g = *groups[i];
		if (g.active && !g.subroutine)
		{
			executeScripts(g.scripts);
			executeGroups(g.groups);
		}
	}
}

// RW 0x603878
bool ScriptEngine::shouldEvaluate(RScript &s) const
{
	if (!s.active)
	{
		return false;
	}
	// the difficulty (RW 0x6AA61B): a player with an AI (+ 0x2FC) answers its AI's difficulty (RW 0x9A5E0C: the skirmish difficulty here), any other
	// player and no player the game's (+ 0x1A5C4, setGameDifficulty); a value outside 0 .. 3 checks no flag
	int difficulty = m_gameDifficulty;
	if (m_currentPlayer && m_currentPlayer->isSkirmishAI() && m_currentPlayer->getSkirmishDifficulty() >= 0)
	{
		difficulty = m_currentPlayer->getSkirmishDifficulty();
	}
	bool allowed = true;
	if (difficulty == 0)
	{
		allowed = s.def->easy;
	}
	else if (difficulty == 1)
	{
		allowed = s.def->normal;
	}
	else if (difficulty > 1 && difficulty < 4)
	{
		allowed = s.def->hard;
	}
	if (!allowed)
	{
		return false;
	}
	return s.frameToEvaluateAt <= m_logic.getFrame();
}

// RW 0x60A15C (the condition team iteration RW 0x6099DC .. 0x609A99 is not ported: S-1183)
void ScriptEngine::executeScript(RScript &s)
{
	if (!shouldEvaluate(s))
	{
		return;
	}
	++m_stats.scriptsEvaluated;
	if (s.def->delayEvaluationSeconds > 0)
	{
		s.frameToEvaluateAt = (UnsignedInt)(5 * s.def->delayEvaluationSeconds) + m_logic.getFrame(); // RW 0xD9F608 = 5
	}
	const RScript *saved = m_currentScript;
	m_currentScript = &s;
	if (s.def->actionsFireSequentially)
	{
		// RW 0x609C3A: the conditions true -> a sequential record for the script's team / unit; neither found -> the script goes inactive at once
		if (evaluateConditions(*s.def))
		{
			++m_stats.scriptsFired;
			if (!startSequentialScript(s))
			{
				s.active = false;
				m_currentScript = saved;
				return;
			}
			if (s.def->isOneShot)
			{
				s.active = false;
			}
		}
		else if (!s.def->falseActions.empty())
		{
			s.active = false;
		}
		m_currentScript = saved;
		return;
	}
	if (evaluateConditions(*s.def))
	{
		++m_stats.scriptsFired;
		executeActions(s.def->actions, s);
		if (s.def->isOneShot)
		{
			s.active = false; // RW 0x609BF1: + 0x29 -> + 0x40 = 0 (after the actions)
		}
	}
	else if (!s.def->falseActions.empty())
	{
		++m_stats.falseFired;
		executeActions(s.def->falseActions, s);
		if (s.def->isOneShot)
		{
			s.active = false; // lane SCRIPT-3: RW 0x609C0F -> 0x609C16: the false actions end a one-shot script too
		}
	}
	m_currentScript = saved;
}

// RW 0x60930F (team, player) as executeScript calls it (RW 0x609B89 / 0x609C55: no team, no player): + 0x1A210 is cleared around the conditions (lane
// CAMP-1H: inside a team script a called script's conditions do not see its team; its actions do), the current player stays
bool ScriptEngine::evaluateConditions(const Script &s)
{
	return evaluateConditions(s, nullptr);
}

// RW 0x60930F: + 0x1A210 = team; the current player (+ 0x1A230) = the team's controlling player (RW 0x79FD6F), else unchanged; both restored after
bool ScriptEngine::evaluateConditions(const Script &s, Team *team)
{
	Team *const savedTeam = m_thisTeam;
	Player *const savedPlayer = m_currentPlayer;
	m_thisTeam = team;
	if (team && team->getControllingPlayer())
	{
		m_currentPlayer = team->getControllingPlayer();
	}
	const bool r = evaluateConditionsNoContext(s);
	m_thisTeam = savedTeam;
	m_currentPlayer = savedPlayer;
	return r;
}

bool ScriptEngine::evaluateConditionsNoContext(const Script &s)
{
	for (const OrCondition &orc : s.orConditions)
	{
		if (orc.conditions.empty())
		{
			continue;
		}
		bool all = true;
		for (const ScriptCondition &c : orc.conditions)
		{
			if (c.enabled && !evaluateCondition(c))
			{
				all = false;
				break;
			}
		}
		if (all)
		{
			return true;
		}
	}
	return false;
}

// a record of a registry entry the running edition lacks (ScriptEngineEditionRules.h) is reported, never run
void ScriptEngine::noteOtherEdition(const ScriptTemplate *t)
{
	if (t && !t->name.empty())
	{
		note("[edition] " + t->name + " is RotWK 2.01's: BFME2 1.06 has no such script command and does nothing");
	}
}

// RW 0x006092A9 (Condition::getUiFlags RW 0x007B327D -> ScriptEngine::getConditionTemplate RW 0x00603263)
bool ScriptEngine::evaluateCondition(const ScriptCondition &c)
{
	++m_stats.conditionsEvaluated;
	if (!ScriptEngineEditionRules::hasCondition(m_logic.edition(), c.resolved))
	{
		noteOtherEdition(ScriptTemplates::condition(c.resolved));
		return false; // BFME2's parser makes it a CONDITION_FALSE: false before the NOT flag
	}
	const ScriptTemplate *t = ScriptTemplates::condition(c.resolved);
	if (!t || (t->modeMask & gameMode()) == 0)
	{
		return false;
	}
	switch (c.resolved)
	{
	case 0: return false;
	case 1: return evaluateCounter(c);
	case 2: return evaluateFlag(c);
	case 3: return true;
	case 4: return evaluateTimer(c);
	default:
	{
		// lane CAMP-1: TheScriptConditions vslot 0x38 is RW 0x7ED72C (vtable RW 0xC4BE78 + 0x38), which runs RW 0x7EB7CD and inverts the answer when the
		// condition's + 0x4D (the v5 second flag, the editor's NOT) is set; the ordinals 0 .. 4 above are the engine's own and never inverted
		const bool result = ScriptConditions::evaluate(*this, c);
		return c.flagB4D ? !result : result;
	}
	}
}

// RW 0x0060C1C9 (ScriptAction::getUiFlags RW 0x007B3355 -> ScriptEngine::getActionTemplate RW 0x00603270)
void ScriptEngine::executeActions(const std::vector<ScriptActionRec> &actions, RScript &s)
{
	// lane MODS-3: opt-in diagnostic only (OPENBFME_TRACE_SCRIPTS=<side name> or "*"): every action a script of that side runs, to stderr; no
	// simulation state is read or changed beyond the names
	static const std::string traced = [] {
		const char *value = std::getenv("OPENBFME_TRACE_SCRIPTS");
		return value ? std::string(value) : std::string();
	}();
	const bool trace = !traced.empty() && (traced == "*" || traced == currentSideName());
	for (const ScriptActionRec &a : actions)
	{
		const ScriptTemplate *t = ScriptTemplates::action(a.resolved);
		if (!ScriptEngineEditionRules::hasAction(m_logic.edition(), a.resolved))
		{
			noteOtherEdition(t); // BFME2's parser makes it a NO_OP
			continue;
		}
		if (!t || (t->modeMask & gameMode()) == 0)
		{
			continue;
		}
		if (trace)
		{
			std::string line = "SCRIPTRUN frame=" + std::to_string(m_logic.getFrame()) + " side=" + currentSideName() + " script=\"" +
				(s.def ? s.def->name : std::string()) + "\" " + a.internalName + "(";
			for (const ScriptParameter &p : a.params)
			{
				line += (p.stringValue.empty() ? std::to_string(p.intValue) : p.stringValue) + ",";
			}
			std::fprintf(stderr, "%s)\n", line.c_str());
		}
		++m_stats.actionsRun;
		if (!executeEngineAction(a))
		{
			ScriptActions::execute(*this, a); // TheScriptActions vslot 0x38 (RW 0x7CAFA5)
		}
		if (trace && !a.params.empty() && a.params[0].type == 14) // a UNIT parameter: its owner after the action
		{
			const Object *o = getUnitNamed(a.params[0].stringValue);
			const Player *owner = o ? o->getControllingPlayer() : nullptr;
			std::fprintf(stderr, "SCRIPTRUN   unit %s: %s\n", a.params[0].stringValue.c_str(),
				!o ? "not found" : (owner ? owner->getPlayerName().c_str() : "no owner"));
		}
	}
}

void ScriptEngine::executeAction(const ScriptActionRec &a)
{
	const ScriptTemplate *t = ScriptTemplates::action(a.resolved);
	if (!ScriptEngineEditionRules::hasAction(m_logic.edition(), a.resolved))
	{
		noteOtherEdition(t); // BFME2's parser makes it a NO_OP
		return;
	}
	if (!t || (t->modeMask & gameMode()) == 0)
	{
		return;
	}
	++m_stats.actionsRun;
	if (!executeEngineAction(a))
	{
		ScriptActions::execute(*this, a);
	}
}

// ---- sequential scripts (lane SCRIPT-2) -------------------------------------------------------------------------------------------------------

namespace
{

// RW 0x76FCBF: every member with an AI that is alive is idle (vslot 0x1B8)
bool teamIdle(const Team &t)
{
	for (Object *o = t.getFirstMember(); o; o = o->friend_teamNext())
	{
		const AIUpdateInterface *ai = o->getAIUpdateInterface();
		if (ai && !ai->isIdle() && !o->isEffectivelyDead())
		{
			return false;
		}
	}
	return true;
}

// RW 0x76FDA1: every member dead (true for no member)
bool teamAllDead(const Team &t)
{
	for (Object *o = t.getFirstMember(); o; o = o->friend_teamNext())
	{
		if (!o->isEffectivelyDead())
		{
			return false;
		}
	}
	return true;
}

// RW 0x771F49 (an AI group of the team stops): every member's AI idles from the script
void idleTeam(Team &t)
{
	for (Object *o = t.getFirstMember(); o; o = o->friend_teamNext())
	{
		if (AIUpdateInterface *ai = o->getAIUpdateInterface())
		{
			ai->aiIdle(CMD_FROM_SCRIPT);
		}
	}
}

} // namespace

bool ScriptEngine::startSequentialScript(RScript &s)
{
	const Script &d = *s.def;
	SequentialScript r;
	if (d.sequentialTargetType == 0)
	{
		Team *t = ScriptConditions::team(*this, d.sequentialTargetName);
		if (!t)
		{
			return false;
		}
		idleTeam(*t);
		r.team = t->getID();
	}
	else
	{
		Object *o = getUnitNamed(d.sequentialTargetName);
		if (!o)
		{
			return false;
		}
		r.object = o->getID();
	}
	r.scriptName = d.name;
	r.side = m_currentSide;
	r.script = &d;
	r.loopCount = d.loopCount;
	appendSequentialScript(r);
	return true;
}

void ScriptEngine::appendSequentialScript(const SequentialScript &in)
{
	SequentialScript r = in;
	r.again = false;
	r.index = -1; // RW 0x606FDA: + 0x18 = -1, + 0x28 = 0
	for (std::vector<SequentialScript> &chain : m_sequential)
	{
		if (chain.empty())
		{
			continue;
		}
		const SequentialScript &head = chain.front();
		if ((r.object != INVALID_ID && r.object == head.object) || (r.team != 0 && r.team == head.team))
		{
			chain.push_back(r);
			return;
		}
	}
	m_sequential.push_back({ r });
}

void ScriptEngine::removeSequentialScriptsOf(ObjectID object, std::uint32_t team)
{
	for (size_t i = 0; i < m_sequential.size();)
	{
		std::vector<SequentialScript> &chain = m_sequential[i];
		if (object != INVALID_ID)
		{
			// RW 0x604C9F: the slots of that object (or null ones) are erased. Inside the update (an action of a sequential script stops a queue) the
			// slot is only emptied: the update erases an empty slot when it reaches it, so its position and the records it holds stay valid
			if (chain.empty() || chain.front().object == object)
			{
				if (m_updatingSequential)
				{
					chain.clear();
				}
				else
				{
					m_sequential.erase(m_sequential.begin() + (std::ptrdiff_t)i);
					continue;
				}
			}
		}
		else if (chain.empty() || chain.front().team == team)
		{
			chain.clear(); // RW 0x604CD9: emptied, the slot stays (the update erases it)
		}
		++i;
	}
}

void ScriptEngine::setSequentialTimer(ObjectID object, std::uint32_t team, std::int32_t frames)
{
	for (std::vector<SequentialScript> &chain : m_sequential)
	{
		if (chain.empty())
		{
			continue; // retail's null slot
		}
		SequentialScript &head = chain.front();
		if (object != INVALID_ID ? head.object == object : (team != 0 && head.team == team))
		{
			head.framesToWait = frames;
			return;
		}
	}
}

// RW 0x60C441
void ScriptEngine::updateSequentialScripts()
{
	TeamFactory &teams = m_logic.players().teams();
	struct Updating
	{
		bool &flag;
		explicit Updating(bool &f) : flag(f) { flag = true; }
		~Updating() { flag = false; }
	} updating(m_updatingSequential);
	size_t i = 0;
	size_t prev = (size_t)-1;
	int sameSlot = 0;
	while (i < m_sequential.size())
	{
		sameSlot = i == prev ? sameSlot + 1 : 0;
		if (sameSlot >= 0x15) // the same slot at most 21 times a frame
		{
			++i;
			continue;
		}
		prev = i;
		if (m_sequential[i].empty())
		{
			m_sequential.erase(m_sequential.begin() + (std::ptrdiff_t)i); // RW 0x6040B6(.., 0, 1) on a null slot
			prev = (size_t)-1;
			continue;
		}
		SequentialScript *r = &m_sequential[i].front();
		Object *obj = r->object != INVALID_ID ? m_logic.findObjectByID(r->object) : nullptr;
		Team *team = r->team != 0 ? teams.findTeamByID(r->team) : nullptr;
		if (!obj && !team)
		{
			m_sequential[i].erase(m_sequential[i].begin()); // the head goes; an emptied slot is erased
			if (m_sequential[i].empty())
			{
				m_sequential.erase(m_sequential.begin() + (std::ptrdiff_t)i);
			}
			prev = (size_t)-1;
			continue;
		}
		m_currentPlayer = obj ? obj->getControllingPlayer() : team->getControllingPlayer();
		AIUpdateInterface *ai = obj ? obj->getAIUpdateInterface() : nullptr;
		bool again = false;
		if (ai || team)
		{
			if (r->framesToWait >= 1)
			{
				--r->framesToWait;
			}
			else
			{
				// INFERENCE (S-1185): the AI's + 0x3CA (a busy flag next to isIdle) and the group form's RW 0x76FD74 read as clear
				const bool idle = (!ai || ai->isIdle()) && (!team || teamIdle(*team));
				if (idle)
				{
					if (!r->again)
					{
						++r->index;
					}
					else
					{
						r->again = false;
					}
					const Script &def = *r->script;
					if (r->index < 0 || (size_t)r->index >= def.actions.size())
					{
						// the end of the actions: a looping record is appended again (RW 0x60C930), the head goes
						if (r->loopCount != 0)
						{
							if (r->loopCount != -1)
							{
								--r->loopCount;
							}
							r->framesToWait = -1;
							const SequentialScript copy = *r;
							appendSequentialScript(copy);
						}
						m_sequential[i].erase(m_sequential[i].begin());
						if (m_sequential[i].empty())
						{
							m_sequential.erase(m_sequential.begin() + (std::ptrdiff_t)i);
						}
						prev = (size_t)-1;
						m_currentPlayer = nullptr;
						continue;
					}
					// RW 0x604243: the record's side for the action's names (restored after), the condition team / object (+ 0x1A218 / + 0x1A21C)
					const std::string savedSide = m_currentSide;
					m_currentSide = r->side;
					r->framesToWait = -1;
					const ScriptActionRec &a = def.actions[(size_t)r->index];
					const std::string actionName = ScriptTemplates::action(a.resolved) ? ScriptTemplates::action(a.resolved)->name : std::string();
					if (actionName == "SKIRMISH_WAIT_FOR_COMMANDBUTTON_AVAILABLE_ALL" || actionName == "SKIRMISH_WAIT_FOR_COMMANDBUTTON_AVAILABLE_PARTIAL" ||
						actionName == "TEAM_WAIT_FOR_NOT_CONTAINED_ALL" || actionName == "TEAM_WAIT_FOR_NOT_CONTAINED_PARTIAL" || actionName == "GATE_READY")
					{
						// RW 0x60C6F0 .. 0x60C7F0: the wait actions ask TheScriptActions' sequential interface (RW 0xDE8844 vslots 0x3C / 0x40 / 0x44) and
						// repeat (+ 0x24) while it says wait: not ported, they pass at once (S-1185)
						note("[S-1185] sequential wait action passes at once: " + actionName);
					}
					else
					{
						// RW 0x60C674: the record's team and object are the condition team / object (+ 0x1A218 / + 0x1A21C) of the action ("<This Team>")
						const std::uint32_t savedTeam = m_conditionTeam;
						m_conditionTeam = r->team;
						executeAction(a);
						m_conditionTeam = savedTeam;
					}
					// the action may have appended records (the vector may have moved) or stopped this queue (the slot is empty now: erased when the
					// loop comes back to it, as retail's null slot): the slot is fetched again
					m_currentSide = savedSide;
					if (m_sequential[i].empty())
					{
						m_currentPlayer = nullptr;
						continue;
					}
					r = &m_sequential[i].front();
					obj = r->object != INVALID_ID ? m_logic.findObjectByID(r->object) : nullptr;
					team = r->team != 0 ? teams.findTeamByID(r->team) : nullptr;
					ai = obj ? obj->getAIUpdateInterface() : nullptr;
					m_currentSide = savedSide;
					if (r->again)
					{
						++i;
						m_currentPlayer = nullptr;
						continue;
					}
					if (ai && ai->isIdle())
					{
						again = true;
					}
					if (team && teamIdle(*team))
					{
						again = true;
					}
					if (again)
					{
						const bool objDead = obj && obj->isEffectivelyDead();
						const bool teamGone = team && teamAllDead(*team) &&
							!(m_currentPlayer && m_currentPlayer->getDefaultTeam() == team);
						if (objDead || (team && !obj && teamGone) || (!obj && !team))
						{
							m_sequential.erase(m_sequential.begin() + (std::ptrdiff_t)i); // RW 0x6040B6(.., 1, 1): the whole chain
							prev = (size_t)-1;
						}
						m_currentPlayer = nullptr;
						continue;
					}
				}
			}
		}
		m_currentPlayer = nullptr;
		++i;
	}
	m_currentPlayer = nullptr;
}

// the actions RW 0x60C1C9 runs itself; false: not one of them
bool ScriptEngine::executeEngineAction(const ScriptActionRec &a)
{
	switch (a.resolved)
	{
	case ACT_SET_FLAG: // RW 0x608FCC(a, 0)
		flag(param(a.params, 0).stringValue) = param(a.params, 1).intValue != 0;
		return true;
	case ACT_SET_FLAG_TO_FLAG: // RW 0x608FCC(a, 1): the other flag's value when it exists, else false
	{
		bool &target = flag(param(a.params, 0).stringValue);
		const bool *source = findFlag(param(a.params, 1).stringValue);
		target = source ? *source : false;
		return true;
	}
	case ACT_SET_COUNTER: setCounter(a, 0, false, false); return true;
	case ACT_SET_COUNTER_IN_SECONDS: setCounter(a, 0, false, true); return true;
	case ACT_SET_RANDOM_COUNTER: setCounter(a, 1, false, false); return true;
	case ACT_SET_COUNTER_TO_COUNTER: setCounter(a, 0, true, false); return true;
	case ACT_SET_RANDOM_COUNTER_IN_SECONDS: setCounter(a, 1, false, true); return true;
	case ACT_SET_COUNTER_TO_CLIENT_RANDOM_VALUE: setCounter(a, 2, false, false); return true;
	case ACT_NO_OP: return true;
	case ACT_SET_TIMER: setTimer(a, false, false); return true;
	case ACT_SET_MILLISECOND_TIMER: setTimer(a, true, false); return true;
	case ACT_SET_RANDOM_TIMER: setTimer(a, false, true); return true;
	case ACT_SET_RANDOM_MSEC_TIMER: setTimer(a, true, true); return true;
	case ACT_ENABLE_SCRIPT: enableScript(a, true); return true;
	case ACT_DISABLE_SCRIPT: enableScript(a, false); return true;
	case ACT_CALL_SUBROUTINE: callSubroutine(a); return true;
	case ACT_INCREMENT_COUNTER: // RW 0x608EBF: counter(param 1) += param 0
		counter(param(a.params, 1).stringValue).value += param(a.params, 0).intValue;
		return true;
	case ACT_DECREMENT_COUNTER: // RW 0x608F04
		counter(param(a.params, 1).stringValue).value -= param(a.params, 0).intValue;
		return true;
	case ACT_STOP_TIMER: // RW 0x609191
		counter(param(a.params, 0).stringValue).countdown = false;
		return true;
	case ACT_RESTART_TIMER: // RW 0x6091C6
	{
		Counter &c = counter(param(a.params, 0).stringValue);
		if (c.value > 0)
		{
			c.countdown = true;
		}
		return true;
	}
	case ACT_ADD_TO_MSEC_TIMER: adjustMsecTimer(a, true, true); return true;
	case ACT_SUB_FROM_MSEC_TIMER: adjustMsecTimer(a, true, false); return true;
	case ACT_SET_TREE_SWAY: // lane VISUAL-2: RW 0x6031A9
		setSway(param(a.params, 0).realValue, param(a.params, 1).realValue, param(a.params, 2).realValue, param(a.params, 3).intValue,
			param(a.params, 4).realValue);
		return true;
	case ACT_SET_ATTACK_PRIORITY_THING:
	{
		// lane BFME2CAMP1, RW 0x605A47 (set, thing or object list, priority): an object list (RW 0x759158): each name's template (RW 0x6D1305) gets the
		// priority in the set (RW 0x6058B8, made when missing; RW 0x759E24), the walk ending at the first unknown thing or a full table; one thing: the same
		// once. A debug line for each failure (not kept)
		const std::string &setName = param(a.params, 0).stringValue, &what = param(a.params, 1).stringValue;
		const std::int32_t priority = param(a.params, 2).intValue;
		std::vector<std::string> names;
		if (const std::vector<std::string> *list = findObjectList(what))
		{
			// RW 0x00605B1B .. 0x00605B67: walks index 0 .. size - 1 via ObjectTypes::getNthInList (RW 0x00603B6A); the list is copied once, which gives the
			// same names in the same order without searching every list again for each index
			names = *list;
		}
		else
		{
			names.push_back(what);
		}
		for (const std::string &n : names)
		{
			const ThingTemplate *t = m_logic.things().findTemplate(n);
			if (!t)
			{
				// "*** Attempting to set attack priority on an unknown thing": retail stops here; the port also reports it (lane BFME2CAMP1 review)
				m_logic.reportError("SET_ATTACK_PRIORITY_THING: unknown thing '" + n + "' for the attack priority set '" + setName + "'");
				break;
			}
			AttackPriorityInfo *info = m_attackPriorities.findOrCreate(setName);
			if (!info)
			{
				// "*** Error allocating attack priority set": the table is full; reported (lane BFME2CAMP1 review)
				m_logic.reportError("SET_ATTACK_PRIORITY_THING: no room for the attack priority set '" + setName + "'");
				break;
			}
			info->setPriority(t, priority);
		}
		return true;
	}
	case ACT_SET_ATTACK_PRIORITY_KIND_OF:
	{
		// lane BFME2CAMP1, RW 0x605C78 (set, KindOf, priority): the set (RW 0x6058B8; none: a debug line), then every template of TheThingFactory's list
		// (+ 0xC, next + 0x494) of that KindOf (RW 0x444FA2) gets the priority (RW 0x759E24: keyed by its final override; each the same value, so the walk's
		// order decides nothing)
		AttackPriorityInfo *info = m_attackPriorities.findOrCreate(param(a.params, 0).stringValue);
		const std::int32_t kindOf = param(a.params, 1).intValue, priority = param(a.params, 2).intValue;
		if (!info)
		{
			m_logic.reportError("SET_ATTACK_PRIORITY_KIND_OF: no room for the attack priority set '" + param(a.params, 0).stringValue + "'"); // lane BFME2CAMP1 review
		}
		if (info && kindOf >= 0)
		{
			for (const ThingTemplate *t : m_logic.things().templates()) // the master list in creation order (RW + 0xC)
			{
				if (t && MaskTest(m_logic.templateInfo(t).kindOf, (unsigned)kindOf)) // the template's own mask (+ 0x108)
				{
					info->setPriority(t, priority);
				}
			}
		}
		return true;
	}
	case ACT_SET_DEFAULT_ATTACK_PRIORITY:
	{
		// lane BFME2CAMP1, RW 0x605D32 (set, priority): the set (RW 0x6058B8; none: a debug line) gets the default (+ 8)
		if (AttackPriorityInfo *info = m_attackPriorities.findOrCreate(param(a.params, 0).stringValue))
		{
			info->setDefaultPriority(param(a.params, 1).intValue);
		}
		else
		{
			m_logic.reportError("SET_DEFAULT_ATTACK_PRIORITY: no room for the attack priority set '" + param(a.params, 0).stringValue + "'"); // lane BFME2CAMP1 review
		}
		return true;
	}
	case ACT_SET_COUNTER_TO_UNIT_THREAT:
	case ACT_SET_COUNTER_TO_TEAM_THREAT:
		setCounterToThreat(a, a.resolved == ACT_SET_COUNTER_TO_TEAM_THREAT); // lane THREATLEVEL-1: RW 0x60C1C9 -> RW 0x608BCA(action, 440)
		return true;
	default:
		if (a.resolved >= ACT_CAMERA_FADE_FIRST && a.resolved <= ACT_CAMERA_FADE_LAST)
		{
			ScriptActions::clientRequest(*this, a); // RW 0x6030C1: the screen fade (a client effect here, S-1182)
			return true;
		}
		return false;
	}
}

// lane THREATLEVEL-1: RW 0x608BCA ScriptEngine::setCounterToThreat (tier B, BFME2 0x609003, decomp ScriptEngine.cpp:3400; executeActions RW 0x60C1C9 sends
// 439 with false and 440 with true, BFME2 0x60C5C7 ScriptEngineExecuteActions.cpp:69-70). Both editions; the threat sum itself is edition-specific
// (ScriptThreat.h).
//   * the counter of parameter 0 (RW 0x60817A; retail returns when there is none, ours is get-or-create), the radius parameter 2 (real), the value 0.0f;
//   * team (440): getTeamNamed(parameter 1) (RW 0x759FDA), then RW 0x7A6A20(radius); no team: the value stays 0;
//   * unit (439): the unit by the name of parameter 1 (RW 0x75A243; none: 0). A unit whose template has KindOf THREAT_FINDER (bit 195: template + 0x120
//     bit 3) asks the finder of the same name in TheThreatFinderManager (RW 0xDE8888 -> RW 0x7EE260; none: 0) for its controlling player's (RW 0x68B678)
//     enemies, RW 0x7EE166(out, player, 0, 0), and takes the record's first float; any other unit answers RW 0x697B41(radius);
//   * counter = cvttss2si(value) (RW 0x608CFD: truncation).
void ScriptEngine::setCounterToThreat(const ScriptActionRec &a, bool team)
{
	Counter &c = counter(param(a.params, 0).stringValue);
	const float radius = param(a.params, 2).realValue;
	const std::string &name = param(a.params, 1).stringValue;
	float value = 0.0f;
	if (team)
	{
		if (Team *t = ScriptConditions::team(*this, name))
		{
			value = ScriptThreat::getThreatInRange(m_logic, *t, radius);
		}
	}
	else if (Object *unit = getUnitNamed(name))
	{
		static const int kThreatFinder = ObjectTemplateInfoBuilder::kindOfIndex("THREAT_FINDER"); // 195
		const ThingTemplate *tt = unit->getTemplate();
		if (tt && kThreatFinder >= 0 && MaskTest(m_logic.templateInfo(tt).kindOf, (unsigned)kThreatFinder))
		{
			if (ThreatFinder *finder = m_logic.threatFinders().find(m_logic, name))
			{
				value = finder->threatForPlayer(m_logic, unit->getControllingPlayer(), 0).v[0]; // RW 0x7EE166(.., player, 0, 0)
			}
		}
		else
		{
			value = ScriptThreat::getThreatInRange(m_logic, *unit, radius);
		}
	}
	c.value = SimMath::truncToInt32(value);
}

// RW 0x608B28
bool ScriptEngine::evaluateCounter(const ScriptCondition &c)
{
	const std::int32_t value = counter(param(c.params, 0).stringValue).value; // get or create
	return compareOp(param(c.params, 1).intValue, value, param(c.params, 2).intValue);
}

// RW 0x608F49
bool ScriptEngine::evaluateFlag(const ScriptCondition &c)
{
	const bool value = flag(param(c.params, 0).stringValue); // get or create
	if ((param(c.params, 1).intValue != 0) == value)
	{
		return true;
	}
	// the UI interaction list of this frame (+ 0x1A364, NAMEKEY of the flag name): the client's UI is not in the logic here (S-1182)
	return false;
}

// RW 0x60904D
bool ScriptEngine::evaluateTimer(const ScriptCondition &c)
{
	const Counter &t = counter(param(c.params, 0).stringValue);
	return t.countdown && t.value < 1;
}

// RW 0x609092 (action, milliseconds, random)
void ScriptEngine::setTimer(const ScriptActionRec &a, bool milliseconds, bool random)
{
	Counter &c = counter(param(a.params, 0).stringValue);
	std::int32_t value = 0;
	if (!milliseconds)
	{
		value = param(a.params, 1).intValue;
		if (random)
		{
			value = m_logic.random().getValue(value, param(a.params, 2).intValue, "ScriptEngine.cpp", 0x9EA);
		}
		c.milliseconds = false;
	}
	else
	{
		float seconds = param(a.params, 1).realValue;
		if (random)
		{
			// RW 0x6090F2 .. 0x609117: cvttss2si of both bounds, the integer draw, cvtsi2ss
			const int lo = SimMath::cvttss2si(seconds), hi = SimMath::cvttss2si(param(a.params, 2).realValue);
			seconds = SimMath::sseFromInt32(m_logic.random().getValue(lo, hi, "ScriptEngine.cpp", 0x9FC));
		}
		value = secondsToFrames(seconds);
		c.milliseconds = true;
	}
	c.value = value;
	c.countdown = true;
}

// RW 0x608D0B (action, random mode 0 none / 1 logic / 2 client, from a counter, seconds)
void ScriptEngine::setCounter(const ScriptActionRec &a, int randomMode, bool fromCounter, bool seconds)
{
	Counter &c = counter(param(a.params, 0).stringValue);
	if (fromCounter)
	{
		if (const Counter *src = findCounter(param(a.params, 1).stringValue))
		{
			c.value = src->value; // the milliseconds flag is left as it was (RW 0x608EB6)
			return;
		}
	}
	if (seconds)
	{
		float s = param(a.params, 1).realValue;
		if (randomMode == 1)
		{
			s = m_logic.random().getValueReal(s, param(a.params, 2).realValue, "ScriptEngine.cpp", 0xA36);
		}
		c.value = secondsToFrames(s);
		c.milliseconds = true;
		return;
	}
	std::int32_t v = param(a.params, 1).intValue;
	if (randomMode == 1)
	{
		v = m_logic.random().getValue(v, param(a.params, 2).intValue, "ScriptEngine.cpp", 0xA48);
	}
	else if (randomMode == 2)
	{
		// RW 0x6D32E4 is the CLIENT generator: a draw of it in the logic would split lockstep peers; the port keeps the low bound and reports it
		note("[S-1184] SET_COUNTER_TO_CLIENT_RANDOM_VALUE kept its low bound (retail draws the client generator)");
	}
	c.value = v;
	c.milliseconds = false;
}

// RW 0x609200 (action, milliseconds, add): param 1 is the timer, param 0 the amount
void ScriptEngine::adjustMsecTimer(const ScriptActionRec &a, bool milliseconds, bool add)
{
	Counter &c = counter(param(a.params, 1).stringValue);
	if (!milliseconds)
	{
		const std::int32_t v = param(a.params, 0).intValue;
		c.value += add ? v : -v;
		return;
	}
	float s = param(a.params, 0).realValue;
	if (!add)
	{
		s = SimMath::sseSub(0.0f, s); // RW 0x609278: fsubr from 0
	}
	c.value += secondsToFrames(s);
}

// The team instance bookkeeping for a condition team is part of S-1183.
// Both editions: RW 0x00604ADD (enableScript) / RW 0x00604BA1 (disableScript): the group of that name, then the script of that name.
void ScriptEngine::enableScript(const ScriptActionRec &a, bool enable)
{
	const std::string &name = param(a.params, 0).stringValue;
	if (enable)
	{
		if (RGroup *g = findGroup(name))
		{
			g->active = true;
		}
		if (RScript *s = findScript(name))
		{
			s->active = true;
		}
	}
	else
	{
		if (RScript *s = findScript(name))
		{
			s->active = false;
		}
		if (RGroup *g = findGroup(name))
		{
			g->active = false;
		}
	}
}

// RW 0x60BFBD
void ScriptEngine::callSubroutine(const ScriptActionRec &a)
{
	const std::string &name = param(a.params, 0).stringValue;
	if (++m_callDepth > 64)
	{
		--m_callDepth;
		note("CALL_SUBROUTINE recursion deeper than 64: " + name);
		return;
	}
	// RW 0x60BFBD: the lookups give back the side of the qualified name, and RW 0x604243 makes it the current side (+ 0x1A20C) around the call (restored
	// after it, RW 0x60428D): the called scripts read and write that side's counters and flags and find their names there; the current player stays
	const std::string calledSide = qualify(name).first;
	const std::string savedSide = m_currentSide;
	if (RGroup *g = findGroup(name))
	{
		if (!g->subroutine)
		{
			note("***Attempting to call script that is not a subroutine: " + name);
		}
		else if (g->active)
		{
			// the group's scripts (RW 0x60A377 on + 8: a subroutine SCRIPT inside is still skipped); its child groups are not run
			m_currentSide = calledSide;
			executeScripts(g->scripts);
			m_currentSide = savedSide;
		}
	}
	else if (RScript *s = findScript(name))
	{
		if (s->def->isSubroutine)
		{
			m_currentSide = calledSide;
			executeScript(*s);
			m_currentSide = savedSide;
		}
		else
		{
			note("***Attempting to call script that is not a subroutine: " + name);
		}
	}
	else
	{
		note("***Script not defined: " + name);
	}
	--m_callDepth;
}

// ---- lane CAMP-1H: the team scripts ------------------------------------------------------------------------------------------------------------
// TARGET FACTS (rotwk201_game.exe, caveat S-001); the donor is ZH Team::updateState / updateGenericScripts (Team.cpp) and ScriptEngine::runScript,
// RotWK differs where noted.

// RW 0x60BD42 (side, name, team): the side (the team prototype's owner, prototype + 0x10, from Team::updateState) is made current (RW 0x60BDAE ->
// RW 0x604243) before the name is looked up, so a plain name is that side's script
void ScriptEngine::runScript(const std::string &side, const std::string &name, Team *team)
{
	if (name.empty() || name == "<none>")
	{
		return;
	}
	if (++m_callDepth > 64)
	{
		--m_callDepth;
		note("team script recursion deeper than 64: " + name);
		return;
	}
	Team *const savedTeam = m_thisTeam;
	Player *const savedPlayer = m_currentPlayer;
	const std::uint32_t savedConditionTeam = m_conditionTeam;
	const std::string savedSide = m_currentSide;
	m_thisTeam = team;          // + 0x1A210
	m_conditionTeam = 0;        // + 0x1A218
	if (team)
	{
		m_currentPlayer = team->getControllingPlayer(); // + 0x1A230 (RW 0x79FD6F; a team without one: none)
	}
	else
	{
		m_currentPlayer = nullptr;
	}
	m_currentSide = side;
	const std::string calledSide = qualify(name).first;
	// RW 0x6049DD (a group of that name) first, then RW 0x604A5D (a script)
	if (RGroup *g = findGroup(name))
	{
		if (!g->subroutine)
		{
			note("***Attempting to call script that is not a subroutine: " + name);
		}
		else if (g->active)
		{
			m_currentSide = calledSide; // RW 0x604243 (+ 0x1A20C)
			executeScripts(g->scripts);
		}
	}
	else if (RScript *sc = findScript(name))
	{
		if (sc->def->isSubroutine)
		{
			m_currentSide = calledSide;
			executeScript(*sc);
		}
		else
		{
			note("***Attempting to call script that is not a subroutine: " + name);
		}
	}
	else
	{
		note("***Script not defined: " + name);
	}
	m_currentSide = savedSide;
	m_currentPlayer = savedPlayer;
	m_conditionTeam = savedConditionTeam;
	m_thisTeam = savedTeam;
	--m_callDepth;
}

void ScriptEngine::updateTeamStates()
{
	// RW 0x6A8541: the 20 slots (RW 0x6ABE5B per player: Player + 0x34C, the prototypes in the order the player received them; RW 0x7A676D each
	// prototype's instance list from its head). The port's prototypes are in creation order, which is the order a player received them
	PlayerList &players = m_logic.players();
	std::unique_ptr<TeamThreats> threats; // lane UBER-MT: the walk over every team's members, on the job pool
	if (m_logic.uber() && ScriptEngineEditionRules::teamsKeepOrders(m_logic.edition()))
	{
		std::vector<Team *> all;
		for (const auto &proto : players.teams().prototypes())
		{
			all.insert(all.end(), proto->teams().begin(), proto->teams().end());
		}
		threats = std::make_unique<TeamThreats>(m_logic, all);
	}
	for (int i = 0; i < players.getPlayerCount(); ++i)
	{
		const Player *p = players.getNthPlayer(i);
		if (!p)
		{
			continue;
		}
		for (const auto &proto : players.teams().prototypes())
		{
			if (proto->getControllingPlayer() != p)
			{
				continue;
			}
			// the instance list from its head: the newest first (a team script may add instances: the ones made now are not visited in this pass)
			const std::vector<Team *> instances(proto->teams().rbegin(), proto->teams().rend());
			for (Team *t : instances)
			{
				updateTeamState(*t);
			}
		}
	}
}

namespace
{
// RW 0x7A208C's member count: a member whose contain is a horde (Object + 0x258, its slot 0x7C) counts its members (slot 0x180(0): the contain count;
// the field the horde slot adds, interface + 0x58, is taken as 0 as in HordeBanner.cpp), any other member counts 1
std::int32_t unitCount(const Object &o)
{
	const ContainModuleInterface *c = o.getContain();
	if (c && const_cast<ContainModuleInterface *>(c)->getHordeContainInterface())
	{
		return (std::int32_t)c->getContainCount();
	}
	return 1;
}

bool kindOf(const Object &o, int bit)
{
	return bit >= 0 && o.isKindOf((unsigned)bit);
}
} // namespace

// RW 0x7A208C Team::updateState
void ScriptEngine::updateTeamState(Team &t)
{
	TeamPrototype *proto = t.getPrototype();
	if (!proto)
	{
		return;
	}
	Team::ScriptState &st = t.scriptState();
	// (+ 0x5C, the entered / exited flag, is cleared here in retail; the port computes it from the members' enter / exit frames: S-1365)
	if (!st.active)
	{
		return;
	}
	const TeamTemplateScripts &ts = proto->templateScripts();
	const std::string ownerSide = proto->getControllingPlayer() ? proto->getControllingPlayer()->getPlayerName() : std::string(); // prototype + 0x10
	// the creation step (RW 0x7A20C8 .. 0x7A221B): once the team is not being built (+ 0x113) and ready (RW 0x7A09E4)
	if (st.created && !st.beingBuilt && teamReady(t))
	{
		st.created = false;
		st.ready = true;
		if (!ts.onCreate.empty())
		{
			++m_stats.teamScripts["OnCreate"];
		}
		runScript(ownerSide, ts.onCreate, &t); // + 0x1EC (TeamTemplateInfo + 0xC0)
		if (!ts.eventsList.empty())
		{
			// + 0x1F0: the event list (RW 0x7396E8) handed to every member with an AI (RW 0x662597): not ported (S-1365)
			note("[S-1365] teamEventsList '" + ts.eventsList + "' of team " + proto->getName() + " is not handed to the members");
		}
		if (!ts.onDestroyed.empty())
		{
			// + 0x208: the units now (every member, the dead too: RW 0x7A2188 .. 0x7A21C9) and the threshold (+ 0x20C real): RW 0x7A21CE .. 0x7A21E2
			// cvtsi2ss cur; mulss threshold * cur; subss cur - that; cvttss2si; clamped to [0, cur - 1]
			for (const Object *o = t.getFirstMember(); o; o = o->friend_teamNext())
			{
				st.curUnits += unitCount(*o);
			}
			const float cur = SimMath::sseFromInt32(st.curUnits);
			std::int32_t th = SimMath::cvttss2si(SimMath::sseSub(cur, SimMath::sseMul(ts.destroyedThreshold, cur)));
			if (th > st.curUnits - 1)
			{
				th = st.curUnits - 1;
			}
			if (th < 0)
			{
				th = 0;
			}
			st.destroyThreshold = th;
		}
		// RW 0x695003 per member (the object's upgrade list + 0x4B4 and veterancy + 0x4B8): the port's creators give them when they make the unit
	}
	if (!st.ready)
	{
		return;
	}
	if (!t.hadMembers() && t.getFirstMember()) // RW 0x7A2230: + 0x128 (RW 0x7A11FF: a first member)
	{
		t.setHadMembers();
	}
	// enemy sighted / all clear (RW 0x7A2252 ..): every 8th frame of this team ((team id ^ frame) & 7 == 0), a living member that sees an enemy
	if (st.checkEnemySighted && ((t.getID() ^ m_logic.getFrame()) & 7u) == 0)
	{
		st.prevSeeEnemy = st.seeEnemy;
		st.seeEnemy = false;
		static const int kInert = ObjectTemplateInfoBuilder::kindOfIndex("INERT"), kMoveOnly = ObjectTemplateInfoBuilder::kindOfIndex("MOVE_ONLY");
		for (Object *m = t.getFirstMember(); m; m = m->friend_teamNext())
		{
			if (m->isEffectivelyDead()) // + 0x458 bit 0
			{
				continue;
			}
			// ThePartitionManager's closest object (RW 0xA39090, 2D centres) within the member's vision range (RW 0x68E43B) with the filters RW 0xC1D66C
			// (canSee(o, -1) == true), RW 0x46E72F(0, 0x59, 0x86) (not INERT / MOVE_ONLY), RW 0xC0F374 (the same off-map status, Object + 0x458 bit 3:
			// INFERENCE: every object is on the map here), RW 0xC10E20 (alive), RW 0xC11DC0 (the member's relationship to it is ENEMIES)
			const float range = AIUpdateInterface::objectVisionRangeOf(*m);
			PartitionFilterFn filter([&](Object &o) {
				if (&o == m || o.isEffectivelyDead() || kindOf(o, kInert) || kindOf(o, kMoveOnly))
				{
					return false;
				}
				if (m->getRelationship(o) != ENEMIES)
				{
					return false;
				}
				return EmotionModules::canSeeObject(*m, o, range);
			});
			if (m_logic.partition().getClosestObject(*m->getPosition(), range, FROM_CENTER_2D, { &filter }))
			{
				st.seeEnemy = true;
				break;
			}
		}
		if (st.prevSeeEnemy != st.seeEnemy)
		{
			++m_stats.teamScripts[st.seeEnemy ? "EnemySighted" : "AllClear"];
			runScript(ownerSide, st.seeEnemy ? ts.enemySighted : ts.allClear, &t); // + 0xD0 / + 0xD4
		}
	}
	// the destroyed check (RW 0x7A22F0 ..): the living units now; a change at or under the threshold runs the script once
	if (!ts.onDestroyed.empty())
	{
		const std::int32_t prev = st.curUnits;
		st.curUnits = 0;
		for (const Object *o = t.getFirstMember(); o; o = o->friend_teamNext())
		{
			if (!o->isEffectivelyDead())
			{
				st.curUnits += unitCount(*o);
			}
		}
		if (st.curUnits != prev && st.curUnits <= st.destroyThreshold)
		{
			++m_stats.teamScripts["OnDestroyed"];
			runScript(ownerSide, ts.onDestroyed, &t); // + 0xDC
			st.destroyThreshold = -1;
		}
	}
	// the idle check (RW 0x7A2377 ..): every living member with an AI idle (AI vslot 0x1B8), twice in a row
	if (!ts.onIdle.empty())
	{
		bool idle = true, any = false;
		for (Object *o = t.getFirstMember(); o; o = o->friend_teamNext())
		{
			if (o->isEffectivelyDead())
			{
				continue;
			}
			if (const AIUpdateInterface *ai = o->getAIUpdateInterface())
			{
				any = true;
				if (!ai->isIdle())
				{
					idle = false;
				}
			}
		}
		if (any && idle && st.wasIdle)
		{
			++m_stats.teamScripts["OnIdle"];
			runScript(ownerSide, ts.onIdle, &t); // + 0xC8
		}
		st.wasIdle = idle;
	}
	// RW 0x7A2508 .. 0x7A2560: when every living member with an AI is SUPPORT (template + 0x123 bit 2), the team goes to its owner's default team (RW 0x7A12F4)
	if (ScriptEngineEditionRules::supportOnlyTeamJoinsDefaultTeam(m_logic.edition()))
	{
		static const int kSupport = ObjectTemplateInfoBuilder::kindOfIndex("SUPPORT");
		bool any = false, other = false;
		for (Object *o = t.getFirstMember(); o; o = o->friend_teamNext())
		{
			if (!o->isEffectivelyDead() && o->getAIUpdateInterface())
			{
				any = true;
				if (!kindOf(*o, kSupport))
				{
					other = true;
					break;
				}
			}
		}
		if (any && !other)
		{
			handTeamToDefault(t);
		}
	}
	// RW 0x7A1FB1 expires the + 0x140 registry: its record payload's + 8 / + 0xC are 0, so RW 0x79F99B answers false and nothing goes (lane RAI-POW).
	// RW 0x7A2004 expires the + 0x13C workload (an order older than 3000 frames), then vslot 0x14 (RW 0x7A59CB) writes the team's threat order: the
	// record ATTACK_HEAL_AOE (RW 0x9E691D) consumes (lane RAI-POW-4)
	if (ScriptEngineEditionRules::teamsKeepOrders(m_logic.edition()))
	{
		t.expireOrders(m_logic.getFrame());
		t.updateThreatOrder(m_logic);
	}
}

// RW 0x7A09E4: a team flagged + 0x112 (built by an AIPlayer, not ported: never set here) waits until no member is mid-creation (RW 0x44DDEC(2)) and every
// HORDE member's horde has members and is complete (horde slots 0xA4 / 0x9C)
bool ScriptEngine::teamReady(const Team &t) const
{
	return !t.scriptState().wasBuilt;
}

// RW 0x7A12F4: a team with an owner gives its members to the owner's default team (RW 0x7A0F74, not to itself); without an owner (+ 8 of the prototype)
// every member leaves its team (RW 0x69954A(null)): not ported (the port's teams always have an owner; noted)
void ScriptEngine::handTeamToDefault(Team &t)
{
	Player *owner = t.getPrototype() ? t.getPrototype()->getControllingPlayer() : nullptr;
	if (!owner)
	{
		note("[S-1365] a SUPPORT-only team without an owner (RW 0x7A12F4's null branch) keeps its members");
		return;
	}
	Team *def = owner->getDefaultTeam();
	if (!def || def == &t)
	{
		return;
	}
	while (Object *o = t.getFirstMember())
	{
		o->setTeam(def); // RW 0x7A0F74 -> RW 0x69954A
	}
}

void ScriptEngine::updateGenericScripts(Player &p)
{
	// RW 0x6AF2FA .. 0x6AF32B: a copy of Player + 0x34C, each prototype's instances from the head
	for (const auto &proto : m_logic.players().teams().prototypes())
	{
		if (proto->getControllingPlayer() != &p)
		{
			continue;
		}
		const std::vector<Team *> instances(proto->teams().rbegin(), proto->teams().rend());
		for (Team *t : instances)
		{
			updateGenericScripts(*t);
		}
	}
}

// RW 0x7A267D Team::updateGenericScripts
void ScriptEngine::updateGenericScripts(Team &t)
{
	TeamPrototype *proto = t.getPrototype();
	Team::ScriptState &st = t.scriptState();
	if (!proto || !st.ready)
	{
		return;
	}
	// RW 0x7A1759: the 32 hooks looked up once by name (RW 0x758ECB: the prototype owner's side) and duplicated (RW 0x7B7F2B)
	auto it = m_genericScripts.find(proto->getID());
	if (it == m_genericScripts.end())
	{
		std::vector<GenericCopy> copies(32);
		const TeamTemplateScripts &ts = proto->templateScripts();
		const std::string owner = proto->getControllingPlayer() ? proto->getControllingPlayer()->getPlayerName() : std::string();
		for (int i = 0; i < 32; ++i)
		{
			if (ts.generic[i].empty())
			{
				continue;
			}
			const size_t slash = ts.generic[i].find('/');
			const std::string side = slash == std::string::npos ? owner : ts.generic[i].substr(0, slash);
			const std::string name = slash == std::string::npos ? ts.generic[i] : ts.generic[i].substr(slash + 1);
			RSide *rs = findSide(side);
			RScript *sc = rs ? findScriptIn(rs->root, name) : nullptr;
			if (!sc)
			{
				note("generic script not found: '" + ts.generic[i] + "' (team " + proto->getName() + ")");
				continue;
			}
			copies[(size_t)i].def = sc->def;
			copies[(size_t)i].side = side;
			copies[(size_t)i].active = sc->active; // the duplicate's + 0x40 (copied now)
		}
		it = m_genericScripts.emplace(proto->getID(), std::move(copies)).first;
	}
	const UnsignedInt frame = m_logic.getFrame();
	for (int i = 0; i < 32; ++i)
	{
		if (!st.attemptGeneric[i])
		{
			continue;
		}
		const GenericCopy &g = it->second[(size_t)i];
		if (!g.def || !g.active)
		{
			st.attemptGeneric[i] = false;
			continue;
		}
		// the script's DelayEvaluationSeconds (+ 0x20): evaluated again from + 0x90 + 4i on
		if (g.def->delayEvaluationSeconds >= 1 && frame < st.genericNextFrame[i])
		{
			continue;
		}
		const std::string savedSide = m_currentSide;
		m_currentSide = g.side; // RW 0x609D97 / 0x60D053: RW 0x604243 with the hook's side
		m_genericCopy = &g; // lane SKIRMISH-VALUE: the copy's own condition caches (RW 0x7B7F2B duplicates the conditions)
		const bool fired = evaluateConditions(*g.def, &t); // RW 0x609D97(side, script, team, 0)
		m_genericCopy = nullptr;
		if (fired)
		{
			if (g.def->isOneShot) // + 0x29
			{
				st.attemptGeneric[i] = false;
			}
			if (!g.def->actionsFireSequentially) // + 0x10
			{
				// RW 0x60D053: the actions with + 0x1A210 = the team and its controlling player current
				Team *const savedTeam = m_thisTeam;
				Player *const savedPlayer = m_currentPlayer;
				m_thisTeam = &t;
				m_currentPlayer = t.getControllingPlayer();
				RScript tmp;
				tmp.def = g.def;
				tmp.sideName = g.side;
				tmp.active = true;
				executeActions(g.def->actions, tmp);
				m_thisTeam = savedTeam;
				m_currentPlayer = savedPlayer;
				++m_stats.genericScriptsFired;
			}
			else if (g.def->isOneShot)
			{
				// RW 0x7A2830 ..: a sequential one-shot hook becomes a sequential record of this team (RW 0x604121 / 0x606FDA); a sequential hook that is
				// not one-shot runs nothing (RW's else-if)
				SequentialScript r;
				r.team = t.getID();
				r.side = g.side;
				r.scriptName = g.def->name;
				r.script = g.def;
				r.loopCount = g.def->loopCount; // + 0x1C = script + 0x14
				appendSequentialScript(r);
				++m_stats.genericScriptsFired;
			}
		}
		m_currentSide = savedSide;
		if (g.def->delayEvaluationSeconds > 0)
		{
			st.genericNextFrame[i] = (UnsignedInt)(5 * g.def->delayEvaluationSeconds) + frame; // [0xD9F608] * + 0x20 + frame
		}
	}
}

// ---- output -------------------------------------------------------------------------------------------------------------------------------------

void ScriptEngine::addClientRequest(ScriptClientRequest r)
{
	r.frame = m_logic.getFrame();
	r.playerIndex = m_currentPlayer ? m_currentPlayer->getPlayerIndex() : -1;
	r.script = m_currentScript ? m_currentScript->def->name : std::string();
	++m_stats.clientRequests[r.action];
	m_clientRequests.push_back(std::move(r));
}

std::vector<ScriptClientRequest> ScriptEngine::takeClientRequests()
{
	std::vector<ScriptClientRequest> out;
	out.swap(m_clientRequests);
	return out;
}

void ScriptEngine::addEndRequest(bool victory, const std::string &action)
{
	EndRequest e;
	e.frame = m_logic.getFrame();
	e.playerIndex = m_currentPlayer ? m_currentPlayer->getPlayerIndex() : -1;
	e.victory = victory;
	e.action = action;
	m_endRequests.push_back(e);
}

// ---- the state hash -----------------------------------------------------------------------------------------------------------------------------

namespace
{
void crcGroup(StateHasher &h, const ScriptEngine::RGroup &g)
{
	h.addBool(g.active);
	h.addU32((std::uint32_t)g.scripts.size());
	for (const auto &s : g.scripts)
	{
		h.addBool(s->active);
		h.addU32(s->frameToEvaluateAt);
	}
	h.addU32((std::uint32_t)g.groups.size());
	for (const auto &c : g.groups)
	{
		crcGroup(h, *c);
	}
}
} // namespace

void ScriptEngine::crc(StateHasher &h) const
{
	h.addBool(m_loaded);
	h.addBool(m_firstUpdate);
	h.addI32(m_gameDifficulty);
	h.addBool(m_objectsReceiveDifficultyBonus); // lane CAMP-1H
	// lane CAMP-1H: the prototypes' generic script copies made so far (when, and with which active flag, is state)
	h.addU32((std::uint32_t)m_genericScripts.size());
	for (const auto &kv : m_genericScripts)
	{
		h.addI32(kv.first);
		for (const GenericCopy &g : kv.second)
		{
			h.addBool(g.def != nullptr);
			h.addBool(g.active);
		}
	}
	h.addU32((std::uint32_t)m_sides.size());
	for (const RSide &s : m_sides)
	{
		crcGroup(h, s.root);
	}
	h.addU32((std::uint32_t)m_counters.size());
	for (const auto &kv : m_counters)
	{
		h.addString(kv.first.first);
		h.addString(kv.first.second);
		h.addI32(kv.second.value);
		h.addBool(kv.second.countdown);
		h.addBool(kv.second.milliseconds);
	}
	h.addU32((std::uint32_t)m_flags.size());
	for (const auto &kv : m_flags)
	{
		h.addString(kv.first.first);
		h.addString(kv.first.second);
		h.addBool(kv.second);
	}
	h.addU32((std::uint32_t)m_objectLists.size());
	for (const auto &l : m_objectLists)
	{
		h.addString(l.first);
		h.addU32((std::uint32_t)l.second.size());
		for (const std::string &t : l.second)
		{
			h.addString(t);
		}
	}
	h.addU32((std::uint32_t)m_namedObjects.size());
	for (const auto &e : m_namedObjects)
	{
		h.addString(e.first);
		h.addU32(e.second);
	}
	m_attackPriorities.crc(h); // lane BFME2CAMP1: an edited table only
	if (!m_references.empty()) // lane CASTLE-UNPACK: hashed once a reference exists (the earlier hashes are unchanged)
	{
		h.addU32(0x191B8u);
		h.addU32((std::uint32_t)m_references.size());
		for (const auto &e : m_references)
		{
			h.addString(e.first.first);
			h.addString(e.first.second);
			h.addU32(e.second);
		}
	}
	if (!m_teamReferences.empty()) // SET_TEAM_REFERENCE: hashed once a team reference exists (the earlier hashes are unchanged)
	{
		h.addU32(0x191C4u);
		h.addU32((std::uint32_t)m_teamReferences.size());
		for (const auto &e : m_teamReferences)
		{
			h.addString(e.first.first);
			h.addString(e.first.second);
			h.addU32(e.second);
		}
	}
	if (!m_sequential.empty()) // lane SCRIPT-2: hashed once a sequential script exists
	{
		h.addU32(0x5E0u | ((std::uint32_t)m_sequential.size() << 12));
		for (const auto &chain : m_sequential)
		{
			h.addU32((std::uint32_t)chain.size());
			for (const SequentialScript &r : chain)
			{
				h.addU32(r.team);
				h.addU32(r.object);
				h.addString(r.side);
				h.addString(r.scriptName);
				h.addI32(r.index);
				h.addI32(r.loopCount);
				h.addI32(r.framesToWait);
				h.addBool(r.again);
			}
		}
	}
	for (const AcquiredScienceQueue &q : m_acquiredSciences) // lane AUDIO-4: every queue (review r1)
	{
		q.crc(h);
	}
	if (!m_audioTimers.empty()) // lane SCRIPT-3: hashed once a timer exists
	{
		h.addU32(0x5E1u | ((std::uint32_t)m_audioTimers.size() << 12));
		for (const AudioTimer &t : m_audioTimers)
		{
			h.addString(t.name);
			h.addU32(t.endFrame);
		}
	}
	if (!m_namedMapReveals.empty())
	{
		h.addU32(0x5E6102u);
		h.addU32((std::uint32_t)m_namedMapReveals.size());
		for (const NamedMapReveal &r : m_namedMapReveals)
		{
			h.addU32(r.nameCrc); h.addString(r.target); h.addString(r.player); h.addFloat(r.radius); h.addBool(r.trigger);
		}
	}
	for (size_t i = 0; i < m_triggeredSpecialPowers.size(); ++i) // lane BACKLOG4: hashed once a player has an entry
	{
		const std::vector<TriggeredSpecialPower> &l = m_triggeredSpecialPowers[i];
		if (!l.empty())
		{
			h.addU32(0x5B4u | ((std::uint32_t)i << 12));
			h.addU32((std::uint32_t)l.size());
			for (const TriggeredSpecialPower &e : l)
			{
				h.addU32(e.nameCrc);
				h.addU32(e.source);
			}
		}
	}
	for (size_t i = 0; i < m_completedUpgrades.size(); ++i) // lane MODCOMPAT-AI: hashed once a player has an entry (the earlier hashes are unchanged)
	{
		const std::vector<TriggeredSpecialPower> &l = m_completedUpgrades[i];
		if (!l.empty())
		{
			h.addU32(0x5B5u | ((std::uint32_t)i << 12));
			h.addU32((std::uint32_t)l.size());
			for (const TriggeredSpecialPower &e : l)
			{
				h.addU32(e.nameCrc);
				h.addU32(e.source);
			}
		}
	}
	for (size_t i = 0; i < m_completedSpecialPowers.size(); ++i)
	{
		const std::vector<TriggeredSpecialPower> &l = m_completedSpecialPowers[i];
		if (!l.empty())
		{
			h.addU32(0x5B8u | ((std::uint32_t)i << 12));
			h.addU32((std::uint32_t)l.size());
			for (const TriggeredSpecialPower &e : l)
			{
				h.addU32(e.nameCrc);
				h.addU32(e.source);
			}
		}
	}
	for (size_t i = 0; i < m_objectCounts.size(); ++i) // LOCAL-94: RW + 0x1A264, hashed once a player has an entry
	{
		const auto &m = m_objectCounts[i];
		if (!m.empty())
		{
			h.addU32(0x5B6u | ((std::uint32_t)i << 12));
			h.addU32((std::uint32_t)m.size());
			for (const auto &kv : m)
			{
				h.addU32(kv.first);
				h.addI32(kv.second);
			}
		}
	}
	if (!m_lastEvaEventPositions.empty()) // LOCAL-94: logic-side EVA positions for Condition 187
	{
		h.addU32(0x5B7u);
		h.addU32((std::uint32_t)m_lastEvaEventPositions.size());
		for (const auto &kv : m_lastEvaEventPositions)
		{
			h.addU32(kv.first);
			h.addFloat(kv.second.x);
			h.addFloat(kv.second.y);
			h.addFloat(kv.second.z);
		}
	}
	// NAMED_SET_TOPPLE_DIRECTION's points (RW + 0x1A598; saved in obfme:ScriptEngine version 10): hashed once the list has an entry (the earlier hashes
	// are unchanged). Retail checksums none of it; a later fall reads it, so a continuation has to (SAVES.md section 6)
	if (!m_toppleDirections.empty())
	{
		h.addU32(0x1A598u);
		h.addU32((std::uint32_t)m_toppleDirections.size());
		for (const ToppleDirection &e : m_toppleDirections)
		{
			h.addU32(e.nameCrc);
			h.addFloat(e.point.x);
			h.addFloat(e.point.y);
			h.addFloat(e.point.z);
		}
	}
}

// RW 0x7BC3A0 (MAP_REVEAL_AT_WAYPOINT) / 0x7C0BCF (MAP_REVEAL_IN_TRIGGER): look, then unlook at once. RW 0x7BD4C1 / 0x7BD4F3 (the permanent
// ones): createNamedMapReveal RW 0x75A344 (CRC_String of the name, RW 0x7ED86B; a name already in the list RW ScriptEngine + 0x1A59C keeps its
// record), then doNamedMapReveal RW 0x7592E1 (the first record with that CRC: type 0 a waypoint, 1 a trigger). RW 0x7BD524 (the undos):
// undoNamedMapReveal RW 0x7593A4, then the record goes (RW 0x75985D). BFME2 donor ScriptEngineNamedMapReveal.cpp (0x3577DA / 0x35789D), the same shape.
// DATA FACT: the tutorial's Map Setup uses these actions for its opening reveal. The trigger's per-cell test remains S-6102.
void ScriptEngine::executeMapReveal(const ScriptActionRec &action)
{
	ShroudManager *shroud = m_logic.shroud();
	if (!shroud) { note("[S-1180] regional map reveal: the game has no shroud manager"); return; }
	const auto &p = action.params;
	const ScriptTemplate *type = ScriptTemplates::action(action.resolved);
	if (!type) return;
	const std::string &name = type->name;
	const bool undo = name == "MAP_UNDO_REVEAL_PERMANENTLY_AT_WAYPOINT" || name == "MAP_UNDO_REVEAL_PERMANENTLY_IN_TRIGGER";
	const bool permanent = name == "MAP_REVEAL_PERMANENTLY_AT_WAYPOINT" || name == "MAP_REVEAL_PERMANENTLY_IN_TRIGGER";
	const bool trigger = name == "MAP_REVEAL_IN_TRIGGER" || name == "MAP_REVEAL_PERMANENTLY_IN_TRIGGER";
	const size_t expected = undo ? 1 : trigger ? (permanent ? 3 : 2) : (permanent ? 4 : 3);
	if (p.size() != expected) { note("[S-1180] regional map reveal: invalid parameter count"); return; }
	NamedMapReveal definition;
	auto named = m_namedMapReveals.end();
	if (undo || permanent)
	{
		const std::uint32_t crc = specialPowerNameCrc(p[undo ? 0 : expected - 1].stringValue);
		named = std::find_if(m_namedMapReveals.begin(), m_namedMapReveals.end(), [crc](const NamedMapReveal &r) { return r.nameCrc == crc; });
		if (undo && named == m_namedMapReveals.end()) return;
		if (named != m_namedMapReveals.end()) definition = *named;
		else definition.nameCrc = crc;
	}
	if (named == m_namedMapReveals.end())
	{
		definition.target = p[0].stringValue;
		definition.trigger = trigger;
		definition.radius = trigger ? 0.0f : p[1].realValue;
		definition.player = p[trigger ? 1 : 2].stringValue;
		if (permanent) m_namedMapReveals.push_back(definition);
	}
	std::uint32_t mask = 0;
	for (Player *player : ScriptConditions::players(*this, definition.player)) mask |= 1u << player->getPlayerIndex();
	if (definition.trigger) note("[S-6102] trigger reveals: the per-cell polygon test is taken as pointInTrigger (unverified)");
	auto apply = [&](bool add) {
		if (definition.trigger)
		{
			const TriggerArea *area = findTrigger(definition.target);
			if (area) shroud->revealTrigger(*area, mask, add);
			else note("regional map reveal: trigger not found: " + definition.target);
		}
		else
		{
			const Waypoint *waypoint = m_logic.terrain() ? m_logic.terrain()->findWaypointByName(definition.target) : nullptr;
			if (waypoint) shroud->revealCircle(waypoint->location.x, waypoint->location.y, definition.radius, mask, add);
			else note("regional map reveal: waypoint not found: " + definition.target);
		}
	};
	if (undo)
	{
		apply(false);
		m_namedMapReveals.erase(named);
	}
	else
	{
		apply(true);
		if (!permanent) apply(false); // reveal once leaves explored fog; permanent reveals retain a looker
	}
}

// ---- lane BACKLOG4 (S-529): the triggered special powers ---------------------------------------------------------------------------------------
// RW 0x7ED86B -> CRC_String (BFME2 decomp WWLib/realcrc_one_arg.cpp, tier A): the CRC-32 of the name's bytes, case kept; 0 for an empty name
std::uint32_t ScriptEngine::specialPowerNameCrc(const std::string &name)
{
	return name.empty() ? 0u : crc32Bytes(name.data(), name.size());
}

// RW 0x759C9C (NAMED_SET_TOPPLE_DIRECTION, case RW 0x7CDD1B: the unit's name as written, the point parameter or 0, 0, 0 for another type, RW 0x7B32DE)
void ScriptEngine::setToppleDirection(const std::string &unitName, const Coord3D *point)
{
	if (unitName.empty()) // RW 0x401E64
	{
		return;
	}
	const std::uint32_t crc = specialPowerNameCrc(unitName); // RW 0x7ED86B
	for (ToppleDirection &e : m_toppleDirections)
	{
		if (e.nameCrc == crc)
		{
			if (point)
			{
				e.point = *point; // RW 0x759CFB
			}
			return;
		}
	}
	ToppleDirection e; // RW 0x759CD5 .. 0x759CEF: appended (RW 0x75991F)
	e.nameCrc = crc;
	e.point = point ? *point : Coord3D{ 0.0f, 0.0f, 0.0f };
	m_toppleDirections.push_back(e);
}

// RW 0x758E47
void ScriptEngine::adjustToppleDirection(const Object &obj, Coord3D &dir) const
{
	const std::string &name = obj.getName(); // Object + 0x88
	if (name.empty())
	{
		return;
	}
	const std::uint32_t crc = specialPowerNameCrc(name);
	for (const ToppleDirection &e : m_toppleDirections)
	{
		if (e.nameCrc == crc)
		{
			const Coord3D &pos = *obj.getPosition(); // Object + 0x38
			dir.x = SimMath::subf32(e.point.x, pos.x);
			dir.y = SimMath::subf32(e.point.y, pos.y);
			dir.z = SimMath::subf32(e.point.z, pos.z);
			ObjectKnockback::normalize(dir); // RW 0x403175
			return;
		}
	}
}

// RW 0x75972A
void ScriptEngine::adjustToppleDirection(const Object &obj, float &x, float &y) const
{
	Coord3D dir{ x, y, 0.0f }; // retail's z is whatever the stack held; it only matters when an entry overwrites it
	adjustToppleDirection(obj, dir);
	x = dir.x;
	y = dir.y;
}

// RW 0x759986
void ScriptEngine::notifyOfTriggeredSpecialPower(int playerIndex, const std::string &name, ObjectID source)
{
	if (playerIndex < 0 || playerIndex >= kSpecialPowerListPlayers)
	{
		note("[S-529] a special power triggered by a player index outside the script engine's 20 lists (RW 0x759986 does not test it) is not recorded");
		return;
	}
	TriggeredSpecialPower e;
	e.nameCrc = specialPowerNameCrc(name);
	e.source = source;
	m_triggeredSpecialPowers[(size_t)playerIndex].push_back(e);
}

// RW 0x758CBF
bool ScriptEngine::isSpecialPowerTriggered(int playerIndex, const std::string &name, bool remove, ObjectID source)
{
	if (playerIndex < 0 || playerIndex >= kSpecialPowerListPlayers)
	{
		return false; // RW 0x758CC9 .. 0x758CCE
	}
	std::vector<TriggeredSpecialPower> &l = m_triggeredSpecialPowers[(size_t)playerIndex];
	const std::uint32_t crc = specialPowerNameCrc(name);
	for (auto it = l.begin(); it != l.end(); ++it)
	{
		if (it->nameCrc == crc && (source == 0 || source == it->source)) // RW 0x758CEB .. 0x758CF7
		{
			if (remove)
			{
				l.erase(it); // RW 0x702055
			}
			return true;
		}
	}
	return false;
}

// ---- lane MODCOMPAT-AI: the completed upgrades (RW + 0x1A458) -------------------------------------------------------------------------------------

// RW 0x759A1C (the sibling of RW 0x759986: the CRC RW 0x7ED86B, appended at the list's end RW 0x777F5C)
void ScriptEngine::notifyOfCompletedUpgrade(int playerIndex, const std::string &name, ObjectID source)
{
	if (playerIndex < 0 || playerIndex >= kSpecialPowerListPlayers)
	{
		note("[S-1180] an upgrade completed by a player index outside the script engine's 20 lists (RW 0x759A1C does not test it) is not recorded");
		return;
	}
	TriggeredSpecialPower e;
	e.nameCrc = specialPowerNameCrc(name);
	e.source = source;
	m_completedUpgrades[(size_t)playerIndex].push_back(e);
}

// RW 0x758DE5
bool ScriptEngine::isUpgradeCompleted(int playerIndex, const std::string &name, bool remove, ObjectID source)
{
	if (playerIndex < 0 || playerIndex >= kSpecialPowerListPlayers)
	{
		return false; // RW 0x758DEB .. 0x758DF4
	}
	std::vector<TriggeredSpecialPower> &l = m_completedUpgrades[(size_t)playerIndex];
	const std::uint32_t crc = specialPowerNameCrc(name);
	for (auto it = l.begin(); it != l.end(); ++it)
	{
		if (it->nameCrc == crc && (source == 0 || source == it->source)) // RW 0x758E11 .. 0x758E1D
		{
			if (remove)
			{
				l.erase(it); // RW 0x702055
			}
			return true;
		}
	}
	return false;
}

void ScriptEngine::notifyOfCompletedSpecialPower(int playerIndex, const std::string &name, ObjectID source)
{
	if (playerIndex < 0 || playerIndex >= kSpecialPowerListPlayers)
	{
		note("[S-1180] a special power completed by a player index outside the script engine's 20 lists is not recorded");
		return;
	}
	m_completedSpecialPowers[(size_t)playerIndex].push_back({ specialPowerNameCrc(name), source });
}

bool ScriptEngine::isSpecialPowerCompleted(int playerIndex, const std::string &name, bool remove, ObjectID source)
{
	if (playerIndex < 0 || playerIndex >= kSpecialPowerListPlayers)
	{
		return false;
	}
	std::vector<TriggeredSpecialPower> &list = m_completedSpecialPowers[(size_t)playerIndex];
	const std::uint32_t crc = specialPowerNameCrc(name);
	for (auto it = list.begin(); it != list.end(); ++it)
	{
		if (it->nameCrc == crc && (source == INVALID_ID || source == it->source))
		{
			if (remove)
			{
				list.erase(it);
			}
			return true;
		}
	}
	return false;
}

// ---- LOCAL-94: PLAYER_LOST_OBJECT_TYPE per-player object counts (RW + 0x1A264) & skirmish enemy ----------------------------------

// RW 0x605DB0 (DONOR BFME2 0x00206255, ScriptEngine::getObjectCount): looks up playerIndex in ThePlayerList (RW 0x6A844E), returns 0 unless
// Player::isPlayerActive (RW 0x6AAC52: !m_observer && !m_defeated), then looks up CRC_String(typeName) (RW 0x7ED86B) in m_objectCounts[playerIndex]
// (RW + 0x1A264 + playerIndex * 0xC, tree find RW 0x606F7A); returns 0 when absent.
int ScriptEngine::getObjectCount(int playerIndex, const std::string &typeName) const
{
	if (playerIndex < 0 || playerIndex >= kSpecialPowerListPlayers)
	{
		return 0;
	}
	const Player *pl = m_logic.players().getNthPlayer(playerIndex);
	if (!pl || pl->isObserver() || pl->isDefeated())
	{
		return 0;
	}
	const std::uint32_t key = specialPowerNameCrc(typeName);
	const auto &m = m_objectCounts[(size_t)playerIndex];
	const auto it = m.find(key);
	return it != m.end() ? it->second : 0;
}

// RW 0x607822 (DONOR BFME2 0x00207DF4, ScriptEngine::setObjectCount): m_objectCounts[playerIndex][CRC_String(typeName)] = newCount
// (RW 0x7ED86B, tree insert-or-find RW 0x607027).
void ScriptEngine::setObjectCount(int playerIndex, const std::string &typeName, int newCount)
{
	if (playerIndex < 0 || playerIndex >= kSpecialPowerListPlayers)
	{
		return;
	}
	m_objectCounts[(size_t)playerIndex][specialPowerNameCrc(typeName)] = newCount;
}

void ScriptEngine::recordEvaEventLocation(const std::string &eventName, const Coord3D &pos)
{
	if (eventName.empty())
	{
		return;
	}
	m_lastEvaEventPositions[specialPowerNameCrc(eventName)] = pos;
}

bool ScriptEngine::lastEvaEventLocation(const std::string &eventName, Coord3D *outPos) const
{
	if (eventName.empty())
	{
		return false;
	}
	const auto it = m_lastEvaEventPositions.find(specialPowerNameCrc(eventName));
	if (it == m_lastEvaEventPositions.end())
	{
		return false;
	}
	if (outPos)
	{
		*outPos = it->second;
	}
	return true;
}

// RW 0x758AB1 (DONOR BFME2 0x00357900, ScriptEngine::getSkirmishEnemyPlayer): m_currentPlayer's getCurrentEnemy (RW 0x6AA5F5 ->
// AISkirmishPlayer::getAiEnemy RW 0x8F47EB / AIPlayer::getAiEnemy RW 0x851E97); when null, walks ThePlayerList (RW 0x6A844E) and returns the first
// player whose playerType (+ 0x5C) is PLAYER_HUMAN (0).
Player *ScriptEngine::getSkirmishEnemyPlayer()
{
	if (!m_currentPlayer)
	{
		return nullptr;
	}
	if (AISkirmishPlayer *ai = m_logic.skirmishAI().findAI(m_currentPlayer->getPlayerIndex()))
	{
		if (const Player *enemy = AITacticalAI::enemyPlayer(m_logic, *ai))
		{
			return const_cast<Player *>(enemy);
		}
	}
	for (int i = 0; i < m_logic.players().getPlayerCount(); ++i)
	{
		Player *p = m_logic.players().getNthPlayer(i);
		if (p && p->getPlayerType() == PLAYER_HUMAN)
		{
			return p;
		}
	}
	return nullptr;
}

// ---- lane SCRIPT-3: HAS_FINISHED_AUDIO ----------------------------------------------------------------------------------------------------------

bool ScriptEngine::hasFinishedAudio(const std::string &name, bool consume)
{
	const UnsignedInt frame = m_logic.getFrame();
	auto it = std::find_if(m_audioTimers.begin(), m_audioTimers.end(), [&](const AudioTimer &t) { return t.name == name; });
	if (it == m_audioTimers.end())
	{
		std::int32_t ms = 0;
		bool picked = false;
		if (!m_host || !m_host->audioLengthMs(name, ms, picked))
		{
			note(m_host ? "HAS_FINISHED_AUDIO: an event without audio info is finished (RW 0x759BDA)"
						: "[S-1187] HAS_FINISHED_AUDIO: no audio length model (no host): finished");
			return true;
		}
		if (picked)
		{
			note("[S-1187] HAS_FINISHED_AUDIO: a multi-file sound's length is its first file's (retail draws the audio generator)");
		}
		// RW 0x759C2B: fdiv by the ms per logic frame (200.0, RW 0xD9F614), _ftol (truncation) of a non-negative whole number of ms
		AudioTimer t;
		t.name = name;
		t.endFrame = frame + (UnsignedInt)(ms / 200);
		m_audioTimers.push_back(t);
		it = m_audioTimers.end() - 1;
	}
	if (frame < it->endFrame)
	{
		return false;
	}
	if (consume)
	{
		m_audioTimers.erase(it); // RW 0x702055
	}
	return true;
}

// ---- reports ------------------------------------------------------------------------------------------------------------------------------------

std::vector<std::string> ScriptEngine::report() const
{
	std::vector<std::string> out;
	for (const auto &kv : m_stats.unportedConditions)
	{
		out.push_back("[S-1180] script condition not ported (evaluated false): " + kv.first + " x" + std::to_string(kv.second));
	}
	for (const auto &kv : m_stats.unportedActions)
	{
		out.push_back("[S-1180] script action not ported (did nothing): " + kv.first + " x" + std::to_string(kv.second));
	}
	for (const auto &kv : m_stats.notes)
	{
		out.push_back("script engine: " + kv.first + " x" + std::to_string(kv.second));
	}
	return out;
}

std::vector<std::string> ScriptEngine::stopLines()
{
	return {
		"[S-1180] map scripts: the conditions and actions without a port here evaluate false / do nothing and are counted by name (ScriptEngine::stats)",
		"[S-1181] map scripts: a side runs its own list followed by its PlayerAIType library (PlayerAITypes.ini LibraryMap) and its LibraryMaps, merged in "
		"load order; in a skirmish every human slot side runs Multiplayer_Human and the map's Player_N sides are dropped (inference); the multiplayer victory / "
		"defeat conditions and, in a LAN / Internet game, the <Local Player...> parameters answer for the current script player (lockstep; lane SCRIPT-4: a start "
		"with several human slots counts as one, as the LAN / online start leaves the mode at skirmish; a spectator of a game with one human slot still "
		"resolves its own local player)",
		"[S-1182] map scripts: camera, UI, audio, input, fade and end-screen actions are recorded as client requests; the client applies the camera moves / "
		"resets / rotations / follow / zoom / pitch / look-toward, letterbox, captions, fades, notifications, objectives and (lane SCRIPT-2) the sounds, speech "
		"and music tracks, not the rest; the RotWK camera controller's ease (W3DView + 0x280) is the ZH ParabolicEase here; the conditions that read the "
		"client (CAMERA_MOVEMENT_FINISHED ...) are unported and false, and FLAG's UI-interaction fallback is not implemented; NAMED_SELECTED / TYPE_SELECTED "
		"(lane SCRIPT-4) read the local player's logic selection (Player::selection) for TheInGameUI's list, false in a LAN / Internet game as in retail",
		"[S-1183] map scripts: a script with a condition team does not run once per team member",
		"[S-1184] map scripts: SET_COUNTER_TO_CLIENT_RANDOM_VALUE keeps its low bound (retail draws the client generator RW 0x6D32E4 inside the logic)",
		"[S-1185] map scripts: the War of the Ring per-player gate and RW 0x862535 are not ported (lane CAMP-1H: the team states, RW 0x6A8541, run); sequential scripts run "
		"(lane SCRIPT-2) without the wait actions' sequential interface (they pass at once) and the AI busy flag + 0x3CA; a War of the Ring battle runs with the ordinary game's template masks and "
		"first evaluation draws",
		"[S-1186] map scripts: the AI orders without an AI state here run as stand-ins: the attack-follow waypoint orders march (attack move) to the end of "
		"the path along each waypoint's first link, the face orders turn at once; the AI recruiting flag is not ported, nor a group "
		"attack's firing passengers and giant birds (lane SCRIPT-3: hunt, attitude, the group attack and the waypoint path states are ported, S-1188 / S-1189); "
		"lane SCRIPT-4: the location guards, the idle / guard-for orders and stand ground are ported; lane BFME2CAMP1: the area guards (UNIT_ / "
		"TEAM_GUARD_AREA[_FROM_POSITION]) and the area attacks (TEAM_ / NAMED_ATTACK_AREA) and the squad attacks (TEAM_ / "
		"NAMED_ATTACK_TEAM: AIAttackSquadState, state 0x17) are",
		"[S-1187] map scripts: HAS_FINISHED_AUDIO times an event by a logic-side length model (RW 0x759B84 / 0x4541FF: attack + main + decay file lengths "
		"from the first query); a multi-file sound list contributes its first file where retail draws the audio generator",
		huntStopLine(),
		waypointPathStopLine(),
		"[S-1190] map scripts (lane SCRIPT-4): the command-button ability actions (NAMED_ / TEAM_USE_COMMANDBUTTON_ABILITY[_ON_NAMED / _AT_WAYPOINT]) run "
		"Object::doCommandButton* (RW 0x696FD2 / 0x697890 / 0x6979D9) for the special powers, spell books, stop, weapon-set toggle, set stance and enter; "
		"the other command types with a retail case (upgrades, castle unpack / pack, fire weapon, dozer construct, attack move, self repair, gates, the "
		"message-stream commands such as the horde formation toggle and exit) do nothing and are noted by button; Object + 0xA0 bit 6 (RotWK's disabled "
		"exception) is read as clear; SET_UNIT_REFERENCE names the unit in the named cache only (the side's reference map RW + 0x191B4 and "
		"SET_UNIT_REFERENCE_TO_REFERENCE are not ported); the AI recruitable flag (AI + 0x3BE) is read as true",
	};
}
