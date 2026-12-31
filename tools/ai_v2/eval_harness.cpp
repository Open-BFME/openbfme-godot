// OpenBFME. GPL-3.0.
//
// openbfme_eval_harness (Commander v2, phase 0): plays full skirmish matches headless, one against one or up to eight players in teams, and reports what happened, one JSON line per match. It decides nothing about
// strength: run_eval.py schedules the pairs, runs many workers and does the statistics.
//
//   openbfme_eval_harness --list      the playable factions, the 2-player maps of the loaded data, and the maps by their number of players, as one JSON line
//   openbfme_eval_harness --catalog   what each faction can make (AICatalog), as text
//   openbfme_eval_harness --serve     jobs from stdin, one per line, "key=value" separated by TABs:
//       id=TEXT  map=MAP  seed=N  f0=FACTION f1=FACTION  c0=CONTROLLER c1=CONTROLLER   and so on up to f7 and c7
//       team0=N team1=N ...     who plays together: 0 .. 3, or -1 for nobody's friend (default: everybody alone); start0=N ...: the start position (default: the seat)
//       frames=N      the match limit in logic frames (5 a game second)
//       cash=N        starting resources (default 1000)
//       hash=N        the state hash is chained every N frames, and at the end (0: only at the end)
//       audit=N       every N frames AIFair is compared with what the client draws for each player (0: off)
//       save=N        the game is saved at frame N; when it is over, a new one loads the save and plays the rest again: the hashes of every frame must agree (0: off)
//       eco=N         what each side did with its economy, sampled every N frames (EconomyLog.h; 0: off)
//       film=N        where everything of the players stood, every N frames (MatchFilm.h; 0: off)
//       plan0=TEXT plan1=TEXT ...   other numbers for the plan of a v2 commander, "name:value,name:value" (AIPlan)
//       journal=1     what the v2 commanders bought and why, line by line
//
// The match is over when all who are left are friends; "winner" is the first seat of those who are left (-1: the limit came first), "defeatedAt" when each fell (-1: never).
// Controllers: idle (a player who gives no order), easy, medium, hard, brutal (the retail skirmish AI),
// commander (AICommanders without a brain: it looks and remembers), drill (a commander that gives random orders of every kind: CommanderDrill.h),
// v2 (the commander that plays: CommanderBrain).
//
// Status "ok" is a match that was played. Anything else ("load_failed", "save_failed", "bad_job") is a match that did not happen; it must never be counted as a draw.
//
// Losses are measured, not inferred: every frame, each living man of a horde and each single object is known by id with its share of the build cost (ArmyValue). One
// that is dead or gone in the next frame is a loss at its full share; a building under a sell order is booked apart.
//
// Needs ROTWK_INSTALL and BFME2_INSTALL. Set OPENBFME_LOGIC_THREADS=1 when several workers share a machine.

#include "../../engine/tests/StartTestUtil.h"
#include "CommanderDrill.h"
#include "EconomyLog.h"
#include "MatchFilm.h"

#include "Common/NumericState.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/PlayerTemplate.h"
#include "GameClient/ClientEvents.h"
#include "GameClient/GUI/Skirmish/IniSkirmishSetupSource.h"
#include "GameClient/LiveGame.h"
#include "GameClient/LogicSnapshot.h"
#include "GameClient/StealthLook.h"
#include "GameEngineDevice/Win32Device/Common/Win32BIGFileSystem.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/NewGame/NewGame.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SkirmishAI/AICatalog.h"
#include "GameLogic/SkirmishAI/AIFair.h"
#include "GameLogic/SkirmishAI/ArmyValue.h"
#include "GameLogic/SkirmishAI/CommanderBrain.h"
#include "GameLogic/SkirmishAI/SkirmishAIManager.h"
#include "GameLogic/System/InvisibilityManager.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{
using Clock = std::chrono::steady_clock;

double msSince(Clock::time_point t)
{
	return std::chrono::duration<double, std::milli>(Clock::now() - t).count();
}

std::string quoted(const std::string &s)
{
	std::string out = "\"";
	for (const char c : s)
	{
		if (c == '"' || c == '\\')
		{
			out += '\\';
			out += c;
		}
		else if ((unsigned char)c < 0x20)
		{
			out += ' ';
		}
		else
		{
			out += c;
		}
	}
	return out + "\"";
}

long residentMiB()
{
	long pages = 0, resident = 0;
	if (std::FILE *f = std::fopen("/proc/self/statm", "r"))
	{
		if (std::fscanf(f, "%ld %ld", &pages, &resident) != 2)
		{
			resident = 0;
		}
		std::fclose(f);
	}
	return resident * 4 / 1024;
}

constexpr int kMostPlayers = 8;

struct Seat
{
	std::string faction, controller, plan;
	int team = -1, start = -1;
};

struct Job
{
	std::string id, map;
	std::vector<Seat> seats;
	std::uint32_t seed = 0;
	int frames = 0, cash = 1000, hashEvery = 25, auditEvery = 0, saveAt = 0, economyEvery = 0, filmEvery = 0;
	bool journal = false;
};

bool wholeNumber(const std::string &text, long long lo, long long hi, long long &out)
{
	char *end = nullptr;
	out = std::strtoll(text.c_str(), &end, 10);
	return !text.empty() && *end == '\0' && out >= lo && out <= hi;
}

bool parseJob(const std::string &line, Job &job, std::string &error)
{
	// the seat whose number stands at the end of the key; null: there is no such seat
	auto seatOf = [&job](const std::string &key, size_t at) -> Seat * {
		const int seat = key.size() == at + 1 ? key[at] - '0' : -1;
		if (seat < 0 || seat >= kMostPlayers)
		{
			return nullptr;
		}
		job.seats.resize(std::max(job.seats.size(), (size_t)seat + 1));
		return &job.seats[(size_t)seat];
	};
	std::istringstream in(line);
	std::string item;
	while (std::getline(in, item, '\t'))
	{
		const size_t eq = item.find('=');
		const std::string key = item.substr(0, eq), value = eq == std::string::npos ? std::string() : item.substr(eq + 1);
		long long n = 0;
		bool ok = true;
		if (key == "id") job.id = value;
		else if (key == "map") job.map = value;
		else if (key.size() == 2 && key[0] == 'f' && seatOf(key, 1)) seatOf(key, 1)->faction = value;
		else if (key.size() == 2 && key[0] == 'c' && seatOf(key, 1)) seatOf(key, 1)->controller = value;
		else if (key.compare(0, 4, "plan") == 0 && seatOf(key, 4)) seatOf(key, 4)->plan = value;
		else if (key.compare(0, 4, "team") == 0 && seatOf(key, 4)) { ok = wholeNumber(value, -1, 3, n); seatOf(key, 4)->team = (int)n; }
		else if (key.compare(0, 5, "start") == 0 && seatOf(key, 5)) { ok = wholeNumber(value, 0, kMostPlayers - 1, n); seatOf(key, 5)->start = (int)n; }
		else if (key == "seed") { ok = wholeNumber(value, 0, 0xFFFFFFFFLL, n); job.seed = (std::uint32_t)n; }
		else if (key == "frames") { ok = wholeNumber(value, 1, 1000000, n); job.frames = (int)n; }
		else if (key == "cash") { ok = wholeNumber(value, 0, 1000000, n); job.cash = (int)n; }
		else if (key == "hash") { ok = wholeNumber(value, 0, 1000000, n); job.hashEvery = (int)n; }
		else if (key == "audit") { ok = wholeNumber(value, 0, 1000000, n); job.auditEvery = (int)n; }
		else if (key == "save") { ok = wholeNumber(value, 0, 1000000, n); job.saveAt = (int)n; }
		else if (key == "eco") { ok = wholeNumber(value, 0, 1000000, n); job.economyEvery = (int)n; }
		else if (key == "film") { ok = wholeNumber(value, 0, 1000000, n); job.filmEvery = (int)n; }
		else if (key == "journal") { ok = wholeNumber(value, 0, 1, n); job.journal = n != 0; }
		else ok = false;
		if (!ok)
		{
			error = "bad item '" + item + "'";
			return false;
		}
	}
	if (job.map.empty() || job.frames == 0 || job.seats.size() < 2 || std::any_of(job.seats.begin(), job.seats.end(), [](const Seat &s) { return s.faction.empty() || s.controller.empty(); }))
	{
		error = "map, frames, and f and c of every seat (two at least) are required";
		return false;
	}
	for (size_t i = 0; i < job.seats.size(); ++i)
	{
		job.seats[i].start = job.seats[i].start < 0 ? (int)i : job.seats[i].start;
	}
	return true;
}

// the slot a controller plays in; false for an unknown name
bool slotOf(const std::string &controller, SlotState &out)
{
	static const std::map<std::string, SlotState> states = { { "idle", SLOT_PLAYER }, { "easy", SLOT_EASY_AI }, { "medium", SLOT_MED_AI }, { "hard", SLOT_HARD_AI },
		{ "brutal", SLOT_BRUTAL_AI }, { "commander", SLOT_COMMANDER_AI }, { "drill", SLOT_COMMANDER_AI },
		{ "v2", SLOT_COMMANDER_AI } };
	const auto it = states.find(controller);
	if (it == states.end())
	{
		return false;
	}
	out = it->second;
	return true;
}

// "name:value,name:value" into the plan; false if it cannot be read
bool readPlan(const std::string &text, AIPlan &plan)
{
	std::istringstream in(text);
	std::string item;
	while (std::getline(in, item, ','))
	{
		const size_t colon = item.find(':');
		const auto &fields = AIPlan::fields();
		const auto field = std::find_if(fields.begin(), fields.end(), [&](const AIPlan::Field &f) { return item.compare(0, colon, f.name) == 0; });
		long long n = 0;
		if (colon == std::string::npos || field == fields.end() || !wholeNumber(item.substr(colon + 1), 0, AIPlan::kMost, n))
		{
			return false;
		}
		plan.*(field->value) = (int)n;
	}
	return true;
}

int factionIndex(const PlayerTemplateStore &store, const std::string &name)
{
	for (int i = 0; i < store.getPlayerTemplateCount(); ++i)
	{
		if (store.getNthPlayerTemplate(i)->getName() == name)
		{
			return i;
		}
	}
	return -1;
}

// what each side lost, by the ids of the living
class LossLedger
{
public:
	struct Side
	{
		long long army = 0, structures = 0, soldStructures = 0; ///< thousandths of a resource
		int men = 0, heroes = 0, buildings = 0;
	};

	LossLedger(GameLogic &logic, const std::vector<const Player *> &players) : m_logic(logic), m_players(players), m_side(players.size()) {}

	void scan()
	{
		static const int sold = ObjectTemplateInfoBuilder::objectStatusIndex("SOLD");
		++m_stamp;
		for (Object *o = m_logic.getFirstObject(); o; o = o->getNextObject())
		{
			const Player *owner = o->getControllingPlayer();
			const auto seat = std::find(m_players.begin(), m_players.end(), owner);
			if (!owner || seat == m_players.end())
			{
				continue;
			}
			const int side = (int)(seat - m_players.begin());
			const ArmyValue::Kind kind = ArmyValue::kindOf(*o);
			if (kind == ArmyValue::Kind::None)
			{
				continue;
			}
			const long long share = ArmyValue::milliPerMember(*o);
			const HordeContain *horde = dynamic_cast<const HordeContain *>(o->getContain());
			if (!horde)
			{
				note(*o, side, share, kind, sold >= 0 && o->testStatus((unsigned)sold));
				continue;
			}
			for (const Object *m : *horde->getContainedItemsList())
			{
				note(*m, side, share, kind, false);
			}
			for (const ObjectID id : horde->membersEntering())
			{
				if (const Object *m = m_logic.findObjectByID(id))
				{
					note(*m, side, share, kind, false);
				}
			}
		}
		for (auto it = m_living.begin(); it != m_living.end();)
		{
			if (it->second.stamp == m_stamp)
			{
				++it;
				continue;
			}
			const Object *o = m_logic.findObjectByID(it->first);
			if (!o || o->isEffectivelyDead())
			{
				book(it->second);
			}
			it = m_living.erase(it); // still alive but not worth anything to this player any more: converted, not lost
		}
	}

	const Side &side(int i) const { return m_side[(size_t)i]; }

private:
	struct Living
	{
		int side = 0;
		long long share = 0;
		ArmyValue::Kind kind = ArmyValue::Kind::None;
		bool sold = false;
		unsigned stamp = 0;
	};
	void note(const Object &o, int side, long long share, ArmyValue::Kind kind, bool sold)
	{
		if (!o.isEffectivelyDead())
		{
			m_living[o.getID()] = Living{ side, share, kind, sold, m_stamp };
		}
	}
	void book(const Living &l)
	{
		Side &s = m_side[(size_t)l.side];
		if (l.kind != ArmyValue::Kind::Structure)
		{
			s.army += l.share;
			++(l.kind == ArmyValue::Kind::Hero ? s.heroes : s.men);
		}
		else if (l.sold)
		{
			s.soldStructures += l.share;
		}
		else
		{
			s.structures += l.share;
			++s.buildings;
		}
	}

	GameLogic &m_logic;
	std::vector<const Player *> m_players;
	std::vector<Side> m_side;
	std::unordered_map<ObjectID, Living> m_living; // only looked up and erased from; nothing depends on its order
	unsigned m_stamp = 0;
};

// AIFair against the picture the client draws for the same player (LogicSnapshot, the renderer's own input): the oracle shares no code with AIFair beyond the
// engine's shroud and stealth state itself
struct FairAudit
{
	long long samples = 0;    ///< living objects of another player asked about
	long long visible = 0, remembered = 0;
	long long leaks = 0;      ///< known to the AI, not drawn for a human: must be 0
	long long blind = 0;      ///< drawn for a human, not known to the AI: unfair to the AI only
	long long hiddenInside = 0, hiddenByStealth = 0; ///< how often each kept an object the shroud shows from the AI
	std::string firstLeak, firstBlind;

	void run(GameLogic &logic, const Player &viewer)
	{
		const std::shared_ptr<const LogicSnapshot> drawn = LogicSnapshot::build(logic, nullptr, false, 0, viewer.getPlayerIndex());
		for (const Object *o = logic.getFirstObject(); o; o = o->getNextObject())
		{
			const Player *owner = o->getControllingPlayer();
			if (o->isEffectivelyDead() || !owner || owner == &viewer || viewer.getRelationship(owner) == ALLIES)
			{
				continue;
			}
			const ContainModuleInterface *c = o->getContain();
			if (c && dynamic_cast<const HordeContain *>(c))
			{
				continue; // never drawn; its men are asked one by one
			}
			++samples;
			const ObjectSnapshot *s = drawn->find(o->getID());
			const bool stealthed = s && hiddenByLook(*drawn, *s, *o);
			const bool inside = !o->isInWorld() || (s && s->drawableHidden); // a keep's men stay in the world with a hidden drawable
			const bool shown = s && !s->shroudedForLocal && !stealthed && !inside;
			hiddenInside += inside && s && !s->shroudedForLocal ? 1 : 0;
			hiddenByStealth += stealthed && !s->shroudedForLocal ? 1 : 0;
			const AIFair::Knowledge k = AIFair::knowledgeOf(logic, viewer, *o);
			visible += k == AIFair::Knowledge::Visible ? 1 : 0;
			remembered += k == AIFair::Knowledge::Remembered ? 1 : 0;
			// in sight for the AI but in the fog for the client is a leak too: the client draws a building there, not its state
			const bool inSight = shown && s->objectShroud <= (int)OBJECTSHROUD_PARTIAL_CLEAR;
			if ((k != AIFair::Knowledge::Hidden && !shown) || (k == AIFair::Knowledge::Visible && !inSight))
			{
				note(leaks, firstLeak, logic, viewer, *o, k, s);
			}
			else if (k == AIFair::Knowledge::Hidden && shown)
			{
				note(blind, firstBlind, logic, viewer, *o, k, s);
			}
		}
	}

private:
	// StealthLook::setLook / imitate: look 5 hides a drawable unless one of its models ignores stealth; a horde's man takes the look of his horde's drawable
	static bool hiddenByLook(const LogicSnapshot &drawn, const ObjectSnapshot &s, const Object &o)
	{
		const Object *parent = s.stealthParent != INVALID_ID ? o.logic().findObjectByID(s.stealthParent) : nullptr;
		const ObjectSnapshot *look = parent ? drawn.find(parent->getID()) : &s;
		if (!look || look->stealthLook != 5)
		{
			return false;
		}
		for (const ThingTemplate::Nugget &n : (parent ? *parent : o).getTemplate()->getFinalOverride()->drawModules().nuggets())
		{
			if (!StealthLook::moduleDataAffectedByStealth(n.data.get()))
			{
				return false;
			}
		}
		return true;
	}

	static void note(long long &count, std::string &first, GameLogic &logic, const Player &viewer, const Object &o, AIFair::Knowledge k, const ObjectSnapshot *s)
	{
		if (count++ == 0)
		{
			std::ostringstream text;
			text << o.getTemplate()->getName() << " at frame " << logic.getFrame() << ": AI " << (int)k << ", client ";
			if (s)
			{
				text << "shroud " << s->objectShroud << " stealth " << s->stealthLook << " (its horde " << (s->stealthParent != INVALID_ID ? InvisibilityManager::clientLook(*logic.findObjectByID(s->stealthParent), &viewer) : -1) << ")" << " hidden " << s->drawableHidden << " in world " << o.isInWorld();
			}
			else
			{
				text << "does not have it";
			}
			first = text.str();
		}
	}
};

const Player *playerAtStart(GameLogic &logic, int start)
{
	for (int i = 0; i < logic.players().getPlayerCount(); ++i)
	{
		const Player *p = logic.players().getNthPlayer(i);
		if (p && p->getPlayerTemplate() && p->getPlayerTemplate()->m_playableSide && p->getMultiplayerStartIndex() == start)
		{
			return p;
		}
	}
	return nullptr;
}

std::string failure(const Job &job, const char *status, const std::string &error)
{
	return "{\"id\":" + quoted(job.id) + ",\"status\":\"" + status + "\",\"error\":" + quoted(error) + "}";
}

struct EngineStop : std::runtime_error
{
	using std::runtime_error::runtime_error;
};

// the hash of a frame in its parts, to say where two games come apart
class StateOfFrame
{
public:
	explicit StateOfFrame(const GameLogic &logic)
	{
		std::vector<GameLogic::StateHashSection> sections;
		std::vector<GameLogic::ObjectStateHash> objects;
		logic.computeStateHashBreakdown(sections, &objects);
		for (const GameLogic::StateHashSection &section : sections)
		{
			m_sections.push_back(section.value);
		}
		for (const GameLogic::ObjectStateHash &object : objects)
		{
			m_objects.emplace_back(object.id, object.value);
		}
	}
	// "" when `other` is in the same state
	std::string difference(const GameLogic &other) const
	{
		const StateOfFrame o(other);
		const std::vector<std::string> names = other.stateHashSectionNames();
		std::string out;
		for (size_t i = 0; i < m_sections.size(); ++i)
		{
			if (m_sections[i] != o.m_sections.at(i))
			{
				out += (out.empty() ? "" : ", ") + names.at(i);
			}
		}
		if (out.empty())
		{
			return out;
		}
		int named = 0;
		for (size_t i = 0; i < std::min(m_objects.size(), o.m_objects.size()) && named < 5; ++i)
		{
			if (m_objects[i] != o.m_objects[i])
			{
				const Object *obj = other.findObjectByID(m_objects[i].first);
				out += "; object " + std::to_string(m_objects[i].first) + " " + (obj ? obj->getTemplate()->getName() : std::string("(gone)"));
				++named;
			}
		}
		return out;
	}

private:
	std::vector<std::uint32_t> m_sections;
	std::vector<std::pair<ObjectID, std::uint32_t>> m_objects;
};

// one running game of a job
class Match
{
public:
	typedef std::map<int, long long> Orders; ///< message type -> how many a commander sent

	Match(starttest::Shared &s) : m_source(*s.mount->fs), m_assets(m_source), m_start(RandomAlgorithm::ZH_CarryChain), m_game(*s.world, *s.mount->fs, m_assets, s.options) {}

	// "" or why there is no game
	std::string load(starttest::Shared &s, const std::vector<MapCacheEntry> &maps, const NewGameMessage &m, const Job &job)
	{
		std::string error;
		if (!NewGame::prepareNewGame(m, s.world->playerTemplates(), s.settings, maps, RandomAlgorithm::ZH_CarryChain, m_start, &error))
		{
			return "prepareNewGame: " + error;
		}
		LiveGame::Options options;
		options.start = &m_start;
		if (!m_game.load(options, &error))
		{
			return "load: " + error;
		}
		if (!m_game.report().startErrors.empty())
		{
			return "start: " + m_game.report().startErrors.front();
		}
		m_unseen = std::make_unique<ClientEventRecorder>(logic());
		logic().setClientHooks(m_unseen.get());
		AICommanders &commanders = logic().skirmishAI().commanders();
		journal.resize(job.seats.size());
		for (size_t i = 0; i < job.seats.size(); ++i)
		{
			const Seat &seat = job.seats[i];
			const Player *player = playerAtStart(logic(), seat.start);
			if (!player || std::find(players.begin(), players.end(), player) != players.end())
			{
				return "start position " + std::to_string(seat.start) + (player ? " is given twice" : " has no player");
			}
			players.push_back(player);
			if (seat.controller == "commander")
			{
				commanders.setBrain(player->getPlayerIndex(), nullptr);
			}
			else if (seat.controller == "drill")
			{
				commanders.setBrain(player->getPlayerIndex(), std::make_unique<CommanderDrill>(job.seed * 2u + (std::uint32_t)i));
			}
			else if (seat.controller == "v2")
			{
				auto brain = std::make_unique<CommanderBrain>();
				if (!readPlan(seat.plan, brain->quartermaster.plan))
				{
					return "bad plan '" + seat.plan + "'";
				}
				if (job.journal)
				{
					brain->quartermaster.setJournal([this, i](const std::string &line) { journal[i].push_back(line); });
					brain->strategist.setJournal([this, i](const std::string &line) { journal[i].push_back(line); });
				}
				commanders.setBrain(player->getPlayerIndex(), std::move(brain));
			}
		}
		GameLogicDispatch &dispatch = m_game.dispatch();
		commanders.setSink([this, &dispatch](const GameMessage &order) {
			++orders[order.getPlayerIndex()][order.getType()];
			dispatch.dispatch(order);
		});
		return std::string();
	}
	void step()
	{
		NumericState::normalizeFloatingPointEnvironment(); // as LiveGame::advance does before a frame
		try
		{
			logic().runLogicFrame();
		}
		catch (const std::exception &e) // a stop the engine reports itself: a fault of the game, not a result
		{
			throw EngineStop(std::string(e.what()) + " (frame " + std::to_string(logic().getFrame()) + ")");
		}
		m_unseen->take(false);
	}
	LiveGame &game() { return m_game; }
	GameLogic &logic() { return m_game.logic(); }

	std::vector<const Player *> players; ///< by seat
	std::map<int, Orders> orders;        ///< by player index
	std::vector<std::vector<std::string>> journal;

private:
	ArchiveW3DFileSource m_source;
	WW3DAssetManager m_assets;
	NewGameStart m_start;
	// What the objects tell a client about their looks (all but those of the first frame). Nobody looks at a match: without the take after every frame a long one kept
	// 3 GB of it. The answers the logic gets are LiveGame's own recorder's. Outlives the game, whose objects say goodbye to it
	std::unique_ptr<ClientEventRecorder> m_unseen;
	LiveGame m_game;
};

std::string play(starttest::Shared &s, const std::vector<MapCacheEntry> &maps, const Job &job)
{
	const Clock::time_point t0 = Clock::now();
	NewGameMessage m;
	m.game.mapName = job.map;
	m.game.seed = job.seed;
	m.game.startingCash = job.cash;
	const int seats = (int)job.seats.size();
	const bool alone = std::all_of(job.seats.begin(), job.seats.end(), [](const Seat &seat) { return seat.team < 0; });
	for (int i = 0; i < seats; ++i)
	{
		const Seat &seat = job.seats[(size_t)i];
		SkirmishGameSlot &slot = m.game.slots[i];
		if (!slotOf(seat.controller, slot.state))
		{
			return failure(job, "bad_job", "unknown controller " + seat.controller);
		}
		slot.playerTemplate = factionIndex(s.world->playerTemplates(), seat.faction);
		if (slot.playerTemplate < 0)
		{
			return failure(job, "bad_job", "unknown faction " + seat.faction);
		}
		slot.name = u"Player";
		slot.name += (char16_t)(u'0' + i);
		slot.startPos = seat.start;
		slot.color = i;
		slot.teamNumber = alone && seats == 2 ? i : seat.team;
	}
	auto match = std::make_unique<Match>(s);
	if (const std::string why = match->load(s, maps, m, job); !why.empty())
	{
		return failure(job, "load_failed", why);
	}
	GameLogic &logic = match->logic();
	const std::vector<const Player *> players = match->players;
	const double loadMs = msSince(t0);

	LossLedger losses(logic, players);
	FairAudit audit;
	std::vector<std::unique_ptr<EconomyLog>> economy;
	for (const Player *p : players)
	{
		economy.push_back(std::make_unique<EconomyLog>(logic, *p, job.economyEvery));
	}
	MatchFilm film(logic, players, job.filmEvery);
	losses.scan();
	std::uint32_t chain = 2166136261u;
	auto chainHash = [&chain, &logic] {
		std::uint32_t h = logic.computeStateHash();
		for (int byte = 0; byte < 4; ++byte, h >>= 8)
		{
			chain = (chain ^ (h & 255u)) * 16777619u;
		}
	};
	std::vector<int> defeatedAt((size_t)seats, -1);
	// all who are left are friends (or nobody is)
	auto over = [&] {
		const Player *first = nullptr;
		for (size_t i = 0; i < players.size(); ++i)
		{
			if (defeatedAt[i] < 0 && first && first->getRelationship(players[i]) != ALLIES)
			{
				return false;
			}
			first = defeatedAt[i] < 0 && !first ? players[i] : first;
		}
		return true;
	};
	int frames = 0;
	std::vector<std::uint8_t> save;
	std::vector<StateOfFrame> sinceSave; // the frame of the save first
	while (frames < job.frames && !over())
	{
		match->step();
		++frames;
		if (job.saveAt > 0 && frames >= job.saveAt)
		{
			std::string error;
			if (frames == job.saveAt && !logic.saveSnapshot(save, &error))
			{
				return failure(job, "save_failed", error);
			}
			sinceSave.emplace_back(logic);
		}
		losses.scan();
		if (job.economyEvery > 0)
		{
			for (const auto &e : economy)
			{
				e->frame();
			}
		}
		film.frame();
		if (job.hashEvery > 0 && frames % job.hashEvery == 0)
		{
			chainHash();
		}
		if (job.auditEvery > 0 && frames % job.auditEvery == 0)
		{
			for (const Player *p : players)
			{
				audit.run(logic, *p);
			}
		}
		for (size_t i = 0; i < players.size(); ++i)
		{
			defeatedAt[i] = defeatedAt[i] < 0 && players[i]->isDefeated() ? frames : defeatedAt[i];
		}
	}
	chainHash();

	const auto left = std::find(defeatedAt.begin(), defeatedAt.end(), -1);
	const int winner = over() && left != defeatedAt.end() ? (int)(left - defeatedAt.begin()) : -1;
	const char *end = left == defeatedAt.end() ? "both_defeated" : (winner >= 0 ? "defeat" : "limit");
	auto listOf = [&job](const std::function<std::string(size_t)> &item) {
		std::string all;
		for (size_t i = 0; i < job.seats.size(); ++i)
		{
			all += (i ? "," : "") + item(i);
		}
		return all;
	};
	std::ostringstream out;
	out << "{\"id\":" << quoted(job.id) << ",\"status\":\"ok\",\"map\":" << quoted(job.map) << ",\"seed\":" << job.seed << ",\"factions\":["
		<< listOf([&](size_t i) { return quoted(job.seats[i].faction); }) << "],\"controllers\":[" << listOf([&](size_t i) { return quoted(job.seats[i].controller); })
		<< "],\"teams\":[" << listOf([&](size_t i) { return std::to_string(job.seats[i].team); }) << "],\"starts\":[" << listOf([&](size_t i) { return std::to_string(job.seats[i].start); })
		<< "],\"defeatedAt\":[" << listOf([&](size_t i) { return std::to_string(defeatedAt[i]); }) << "],\"winner\":" << winner << ",\"end\":\"" << end
		<< "\",\"frames\":" << frames << ",\"chain\":" << chain << ",\"finalHash\":" << logic.computeStateHash() << ",\"sides\":[";
	for (int i = 0; i < seats; ++i)
	{
		const ArmyValue::Totals t = ArmyValue::totalsOf(logic, *players[(size_t)i]);
		const LossLedger::Side &l = losses.side(i);
		out << (i ? "," : "") << "{\"army\":" << t.armyMilli() / 1000 << ",\"structures\":" << t.structureMilli / 1000 << ",\"units\":" << t.units << ",\"heroes\":" << t.heroes
			<< ",\"buildings\":" << t.structures << ",\"lostArmy\":" << l.army / 1000 << ",\"lostStructures\":" << l.structures / 1000 << ",\"soldStructures\":"
			<< l.soldStructures / 1000 << ",\"lostMen\":" << l.men << ",\"lostHeroes\":" << l.heroes << ",\"lostBuildings\":" << l.buildings << ",\"earned\":"
			<< players[(size_t)i]->getScoreKeeper().moneyEarned() << ",\"cash\":" << players[(size_t)i]->getMoney()->countMoney() << "}";
	}
	out << "]";
	if (job.auditEvery > 0)
	{
		out << ",\"fair\":{\"samples\":" << audit.samples << ",\"visible\":" << audit.visible << ",\"remembered\":" << audit.remembered << ",\"leaks\":" << audit.leaks
			<< ",\"blind\":" << audit.blind << ",\"hiddenInside\":" << audit.hiddenInside << ",\"hiddenByStealth\":" << audit.hiddenByStealth << ",\"firstLeak\":"
			<< quoted(audit.firstLeak) << ",\"firstBlind\":" << quoted(audit.firstBlind) << "}";
	}
	if (job.economyEvery > 0)
	{
		out << ",\"economy\":[" << listOf([&](size_t i) { return economy[i]->json(); }) << "]";
	}
	if (job.filmEvery > 0)
	{
		out << ",\"film\":" << film.json();
	}
	if (!logic.skirmishAI().commanders().empty())
	{
		out << ",\"commanders\":[";
		for (int i = 0; i < seats; ++i)
		{
			const int who = players[(size_t)i]->getPlayerIndex();
			const AICommanders::Commander *c = logic.skirmishAI().commanders().find(who);
			out << (i ? "," : "");
			if (!c)
			{
				out << "null";
				continue;
			}
			out << "{\"messages\":" << c->messages << ",\"known\":" << c->knowledge.records().size() << ",\"orders\":{";
			const char *comma = "";
			for (const auto &[type, times] : match->orders[who])
			{
				out << comma << quoted(GameMessageTypeName(type)) << ":" << times;
				comma = ",";
			}
			out << "},\"tally\":{";
			comma = "";
			if (const CommanderDrill *drill = dynamic_cast<const CommanderDrill *>(c->brain.get()))
			{
				for (const auto &[what, times] : drill->tally())
				{
					out << comma << quoted(what) << ":" << times;
					comma = ",";
				}
			}
			out << "},\"journal\":[";
			comma = "";
			for (const std::string &line : match->journal[(size_t)i])
			{
				out << comma << quoted(line);
				comma = ",";
			}
			out << "]}";
		}
		out << "],\"unhandled\":{";
		const char *comma = "";
		for (const auto &[type, times] : match->game().dispatch().unhandled())
		{
			out << comma << quoted(GameMessageTypeName(type)) << ":" << times;
			comma = ",";
		}
		const std::vector<std::string> &errors = match->game().dispatch().errors();
		out << "},\"dispatchErrors\":" << errors.size() << ",\"firstDispatchError\":" << quoted(errors.empty() ? std::string() : errors.front());
	}
	const double playMs = msSince(t0) - loadMs;
	if (!save.empty())
	{
		// a new game of the same setup takes the save and plays the rest again (one world holds one game at a time)
		match.reset();
		match = std::make_unique<Match>(s);
		std::string error = match->load(s, maps, m, job);
		if (!error.empty() || !match->game().loadSnapshot(save, &error))
		{
			return failure(job, "save_failed", error);
		}
		int differsAt = -1;
		std::string difference;
		for (size_t i = 0; i < sinceSave.size() && differsAt < 0; ++i)
		{
			if (i > 0)
			{
				match->step();
			}
			difference = sinceSave[i].difference(match->logic());
			differsAt = difference.empty() ? -1 : job.saveAt + (int)i;
		}
		out << ",\"save\":{\"bytes\":" << save.size() << ",\"frames\":" << sinceSave.size() - 1 << ",\"differsAt\":" << differsAt << ",\"difference\":" << quoted(difference) << "}";
	}
	out << ",\"loadMs\":" << (long)loadMs << ",\"playMs\":" << (long)playMs << ",\"rssMiB\":" << residentMiB() << "}";
	return out.str();
}

void list(const starttest::Shared &s, const std::vector<MapCacheEntry> &maps)
{
	std::string out = "{\"factions\":[";
	const PlayerTemplateStore &store = s.world->playerTemplates();
	bool first = true;
	for (int i = 0; i < store.getPlayerTemplateCount(); ++i)
	{
		const PlayerTemplate *p = store.getNthPlayerTemplate(i);
		if (p && p->m_playableSide && !p->m_side.empty())
		{
			out += (first ? "" : ",") + quoted(p->getName());
			first = false;
		}
	}
	auto mapsFor = [&maps](int players) {
		std::string all;
		for (const MapCacheEntry &e : maps)
		{
			if (e.isOfficial && e.isMultiplayer && !e.isScenarioMP && e.numPlayers == players)
			{
				all += (all.empty() ? "" : ",") + quoted(e.name);
			}
		}
		return "[" + all + "]";
	};
	out += "],\"maps\":" + mapsFor(2) + ",\"mapsByPlayers\":{";
	for (int players = 2; players <= kMostPlayers; ++players)
	{
		out += (players > 2 ? ",\"" : "\"") + std::to_string(players) + "\":" + mapsFor(players);
	}
	std::printf("%s}}\n", out.c_str());
}

void printCatalog(starttest::Shared &s, const std::vector<MapCacheEntry> &maps, const std::string &map, int faction)
{
	Job job;
	job.map = map;
	job.seats = { Seat{ {}, "idle", {}, 0, 0 }, Seat{ {}, "idle", {}, 1, 1 } };
	NewGameMessage m;
	m.game.mapName = map;
	m.game.startingCash = 1000;
	for (int i = 0; i < 2; ++i)
	{
		SkirmishGameSlot &slot = m.game.slots[i];
		slot.state = SLOT_PLAYER;
		slot.playerTemplate = faction;
		slot.name = i == 0 ? u"Player0" : u"Player1";
		slot.startPos = slot.color = slot.teamNumber = i;
	}
	Match match(s);
	if (const std::string why = match.load(s, maps, m, job); !why.empty())
	{
		std::printf("faction %d: %s\n", faction, why.c_str());
		return;
	}
	for (int i = 0; i < 10; ++i)
	{
		match.step();
	}
	GameLogic &logic = match.logic();
	const Player &me = *match.players[0];
	const PlayerTemplate *side = me.getPlayerTemplate();
	std::vector<std::string> roots;
	std::map<std::string, int> owned;
	for (const Object *o = logic.getFirstObject(); o; o = o->getNextObject())
	{
		if (o->getControllingPlayer() == &me && ++owned[o->getTemplate()->getName()] == 1)
		{
			roots.push_back(o->getTemplate()->getName());
		}
	}
	std::printf("==== %s  cash %u  command points %d / %d\n  starts with", side->getName().c_str(), me.getMoney()->countMoney(), me.commandPoints().getUsage(), me.commandPointLimit());
	for (const std::string &name : roots)
	{
		std::printf(" %s x%d", name.c_str(), owned[name]);
	}
	std::printf("\n  each further resource building counts");
	for (const int percent : side->m_resourceModifierValues)
	{
		std::printf(" %d", percent);
	}
	std::printf(" %%\n");
	AICatalog catalog;
	catalog.build(logic, *side, roots);
	for (size_t i = 0; i < catalog.items().size(); ++i)
	{
		const AICatalog::Item &item = catalog.items()[i];
		std::printf("%3zu %s%s%s%s%s%s cost %d  %d s  cp %d%+d", i, item.tmpl->getName().c_str(), item.structure ? " STRUCTURE" : "", item.worker ? " WORKER" : "", item.hero ? " HERO" : "",
			item.horde ? " HORDE" : "", item.wall ? " WALL" : "", item.cost, item.seconds, item.commandPoints, item.commandPointBonus);
		for (const AICatalog::Income &in : item.income)
		{
			std::printf("  income %d / %u frames radius %.0f%s%s%s x%.2f", in.amount, in.interval, in.radius, in.highPriority ? " first" : "", in.upgrade.empty() ? "" : " upgrade ", in.upgrade.c_str(), in.upgradeFactor);
		}
		std::printf("\n");
		for (const AICatalog::Offer &o : item.makers)
		{
			if (item.hero)
			{
				break; // every hero button of the fortress stands for every hero
			}
			std::printf("      from %s [%s %d]", catalog.items()[(size_t)o.at].tmpl->getName().c_str(), o.set.c_str(), o.slot);
			for (const std::string &need : o.button->m_neededUpgrade)
			{
				std::printf(" needs %s", need.c_str());
			}
			std::printf("%s\n", o.button->m_neededUpgradeAny ? " (any)" : "");
		}
	}
	for (const auto &[name, u] : catalog.upgrades())
	{
		std::printf("  U %s %s cost %d %.0f s\n", name.c_str(), u.ofPlayer ? "PLAYER" : "OBJECT", u.tmpl->getBuildCost(), u.tmpl->getBuildTimeSeconds());
		for (const AICatalog::Offer &o : u.sellers)
		{
			std::printf("      from %s [%s %d] %s", catalog.items()[(size_t)o.at].tmpl->getName().c_str(), o.set.c_str(), o.slot, GUICommandName(o.button->m_command));
			for (const std::string &need : o.button->m_neededUpgrade)
			{
				std::printf(" needs %s", need.c_str());
			}
			std::printf("%s\n", o.button->m_neededUpgradeAny ? " (any)" : "");
		}
		for (const auto &[at, rank] : u.earned)
		{
			std::printf("      %s at rank %d\n", catalog.items()[(size_t)at].tmpl->getName().c_str(), rank);
		}
	}
	for (const std::string &problem : catalog.problems())
	{
		std::printf("  ! %s\n", problem.c_str());
	}
}
} // namespace

int main(int argc, char **argv)
{
	const std::string mode = argc == 2 ? argv[1] : "";
	if (mode != "--list" && mode != "--serve" && mode != "--catalog")
	{
		std::fprintf(stderr, "usage: openbfme_eval_harness --list | --catalog | --serve\n");
		return 2;
	}
	starttest::Shared *s = starttest::shared();
	if (!s || !s->mount || !s->mount->fs || !s->world)
	{
		std::fprintf(stderr, "eval_harness: the game data did not load (ROTWK_INSTALL / BFME2_INSTALL): %s\n", s ? s->error.c_str() : "not set");
		return 1;
	}
	const auto context = s->world->enterContext();
	std::vector<MapCacheEntry> maps;
	std::string error;
	if (!IniSkirmishSetupSource::loadMapCache(*s->mount->fs, maps, &error))
	{
		std::fprintf(stderr, "eval_harness: map cache: %s\n", error.c_str());
		return 1;
	}
	if (mode == "--list")
	{
		list(*s, maps);
		return 0;
	}
	if (mode == "--catalog")
	{
		const auto flat = std::find_if(maps.begin(), maps.end(), [](const MapCacheEntry &e) { return e.isOfficial && e.isMultiplayer && !e.isScenarioMP && e.numPlayers == 2; });
		if (flat == maps.end())
		{
			std::fprintf(stderr, "eval_harness: --catalog needs an official map for two players, and the game data has none\n");
			return 1;
		}
		const std::vector<int> factions = s->world->playerTemplates().playableSideIndices(); // a copy: each game sets the templates up again
		for (const int faction : factions)
		{
			printCatalog(*s, maps, flat->name, faction);
		}
		return 0;
	}
	std::printf("{\"ready\":true}\n");
	std::fflush(stdout);
	std::string line;
	while (std::getline(std::cin, line))
	{
		Job job;
		std::string result;
		bool stopped = false;
		try
		{
			result = parseJob(line, job, error) ? play(*s, maps, job) : failure(job, "bad_job", error);
		}
		catch (const EngineStop &e)
		{
			result = failure(job, "engine_error", e.what());
			stopped = true;
		}
		std::printf("%s\n", result.c_str());
		std::fflush(stdout);
		if (stopped)
		{
			return 3; // the frame was left half done: no further match in this process
		}
	}
	return 0;
}
