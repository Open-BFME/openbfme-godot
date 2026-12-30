// OpenBFME. GPL-3.0.
//
// openbfme_ai_duel (Commander v2, phase 2): small fights on a flat field, played by the engine, next to what AIArsenal expects of them. The fit of AIArsenal::Tuning and
// the proof that the commander's idea of a unit's worth has something to do with the game.
//
//   openbfme_ai_duel --units                 every unit the loaded factions can make: name, cost, and what AIArsenal reads of it
//   openbfme_ai_duel --fights N --seed S     N random fights of two kinds of units at about equal cost, one JSON line each
//       --tuning A,B,C,D                     other numbers for AIArsenal::Tuning
//       --paper                              the same fights, not played: the seed and what AIArsenal expects with every --tuning given
//
// Both sides attack-move at each other from 500 units apart and are told again when they stand idle. `left` is each side's value at the end in per mille of its value at
// the start (ArmyValue), `trade` what AIArsenal expected of side 0 (1000 even). Needs ROTWK_INSTALL and BFME2_INSTALL.

#include "../../engine/tests/HordeCompleteTestUtil.h"
#include "../../engine/tests/StartTestUtil.h"

#include "Common/NumericState.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/PlayerTemplate.h"
#include "Common/Team.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/Upgrade.h"
#include "GameClient/ControlBarCommands.h"
#include "GameEngineDevice/Win32Device/Common/Win32BIGFileSystem.h"
#include "GameLogic/AI/AICommands.h"
#include "GameLogic/AI/AIPathfindHost.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/AI/WeaponCommands.h"
#include "GameLogic/Armor.h"
#include "GameLogic/Damage.h"
#include "GameLogic/Economy.h"
#include "GameLogic/EconomySettings.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/GameLogicDispatch.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/PlayerCommands.h"
#include "GameLogic/SkirmishAI/AIActuator.h"
#include "GameLogic/SkirmishAI/AIArsenal.h"
#include "GameLogic/SkirmishAI/AICatalog.h"
#include "GameLogic/SkirmishAI/AIKnowledge.h"
#include "GameLogic/SkirmishAI/ArmyValue.h"
#include "GameLogic/WeaponNugget.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace
{
class FlatField : public PathfindTerrain
{
public:
	static constexpr float kSize = 1600.0f;
	void getMaximumPathfindExtent(float &loX, float &loY, float &hiX, float &hiY) const override
	{
		loX = loY = 0.0f;
		hiX = hiY = kSize;
	}
	void getExtent(float &loX, float &loY, float &hiX, float &hiY) const override { getMaximumPathfindExtent(loX, loY, hiX, hiY); }
	bool isCliffCell(float, float) const override { return false; }
	bool impassableToPlayers(float, float) const override { return false; }
	bool extraPass(float, float) const override { return false; }
	bool thirdPlane(float, float) const override { return false; }
	float getGroundHeight(float, float) const override { return 0.0f; }
	bool isUnderwater(float, float, float *waterZ, float *terrainZ) const override
	{
		if (waterZ) *waterZ = 0.0f;
		if (terrainZ) *terrainZ = 0.0f;
		return false;
	}
};

struct Field
{
	std::unique_ptr<RetailObjectWorld::ContextScope> context;
	TeamFactory teams;
	PlayerList players;
	GameLogic logic;
	AIWorldConfig cfg;
	FlatField ground;
	std::unique_ptr<AIWorld> ai;
	std::string error;

	Field(starttest::Shared &s, unsigned seed)
		: context(s.world->enterContext())
		, players(s.world->nameKeys(), s.world->playerTemplates(), teams)
		, logic(s.world->things(), s.world->modules(), players, RandomAlgorithm::ZH_CarryChain)
	{
		SkirmishSetup setup;
		setup.startingMoney = 0;
		setup.players.push_back({ "A", "FactionMen", true, 0, 0, 1 });
		setup.players.push_back({ "B", "FactionMordor", false, 1, 0, 2 });
		const std::vector<std::string> errors = players.setupSkirmish(setup);
		if (!errors.empty() || !GameLogicSettingsLoader::load(*s.mount->fs, logic.settings(), &error) || !EconomySettings::load(*s.mount->fs, logic.economy().settings(), &error)
			|| !AIWorldConfigLoader::load(*s.mount->fs, cfg, &error))
		{
			error = errors.empty() ? error : errors.front();
			return;
		}
		logic.random().seedRandom(seed);
		logic.economy().initAllCommandPoints();
		ai = std::make_unique<AIWorld>(logic, cfg, s.world->iniMacros());
		ai->attach();
		ai->newMap(ground);
	}
	~Field()
	{
		logic.reset();
		ai.reset();
	}
	Player *player(int i) { return players.findPlayerWithName(i == 0 ? "A" : "B"); }
};

struct Kind
{
	std::string name;
	int cost = 0;
	bool hero = false;
	std::vector<std::string> upgrades; ///< what its own buttons sell and its levels bring
};

// what every playable faction can make, once each, in the order found
std::vector<Kind> allKinds(Field &f, const PlayerTemplateStore &store)
{
	std::vector<Kind> kinds;
	for (int i = 0; i < store.getPlayerTemplateCount(); ++i)
	{
		const PlayerTemplate *side = store.getNthPlayerTemplate(i);
		if (!side || !side->m_playableSide)
		{
			continue;
		}
		AICatalog catalog;
		catalog.build(f.logic, *side, {});
		for (size_t k = 0; k < catalog.items().size(); ++k)
		{
			const AICatalog::Item &item = catalog.items()[k];
			if (item.structure || item.worker || item.cost <= 0 || item.commandPoints <= 0 || item.makers.empty()
				|| std::any_of(kinds.begin(), kinds.end(), [&](const Kind &o) { return o.name == item.tmpl->getName(); }))
			{
				continue;
			}
			Kind kind{ item.tmpl->getName(), item.cost, item.hero, {} };
			for (const auto &[name, u] : catalog.upgrades())
			{
				if (!u.ofPlayer && std::any_of(u.sellers.begin(), u.sellers.end(), [&](const AICatalog::Offer &o) { return o.at == (int)k; }))
				{
					kind.upgrades.push_back(name);
				}
			}
			kinds.push_back(kind);
		}
	}
	return kinds;
}

UpgradeMaskType maskOf(const std::vector<std::string> &names)
{
	UpgradeMaskType m;
	for (const std::string &n : names)
	{
		if (const UpgradeTemplate *u = TheUpgradeCenter->findUpgrade(n))
		{
			m.set((unsigned)u->getMaskBit());
		}
	}
	return m;
}

struct Army
{
	const Kind *kind = nullptr;
	int count = 0;
	bool upgraded = false;
	std::vector<ObjectID> ids;
	long long start = 0;
};

long long valueOf(GameLogic &logic, const Army &army)
{
	long long sum = 0;
	for (ObjectID id : army.ids)
	{
		const Object *o = logic.findObjectByID(id);
		sum += o && !o->isEffectivelyDead() ? ArmyValue::milliValue(*o) : 0;
	}
	return sum;
}

struct Match
{
	Army side[2];
};

Match draw(const std::vector<Kind> &kinds, unsigned seed)
{
	std::mt19937 rng(seed);
	auto pick = [&rng](int n) { return (int)(rng() % (unsigned)n); };
	Match m;
	Army *side = m.side;
	const int budget = 600 + 300 * pick(7);
	for (int i = 0; i < 2; ++i)
	{
		do
		{
			side[i].kind = &kinds[(size_t)pick((int)kinds.size())];
		} while (side[i].kind->cost > budget * 3 / 2 || (side[i].kind->hero && pick(3) != 0));
		side[i].count = side[i].kind->hero ? 1 : std::clamp((budget + side[i].kind->cost / 2) / side[i].kind->cost, 1, 8);
		side[i].upgraded = !side[i].kind->upgrades.empty() && pick(3) == 0;
	}
	return m;
}

int expected(Field &f, const Match &m, const AIArsenal::Tuning &tuning)
{
	const AIArsenal::Fighter paper[2] = {
		AIArsenal::read(f.logic, *f.logic.things().findTemplate(m.side[0].kind->name), m.side[0].upgraded ? maskOf(m.side[0].kind->upgrades) : UpgradeMaskType{}, f.player(0)->getPlayerTemplate()->m_evil),
		AIArsenal::read(f.logic, *f.logic.things().findTemplate(m.side[1].kind->name), m.side[1].upgraded ? maskOf(m.side[1].kind->upgrades) : UpgradeMaskType{}, f.player(1)->getPlayerTemplate()->m_evil) };
	return AIArsenal::trade(f.logic, paper[0], paper[1], tuning);
}

void fight(starttest::Shared &world, const std::vector<Kind> &kinds, unsigned seed, bool trace, const AIArsenal::Tuning &tuning)
{
	Field f(world, seed);
	Match m = draw(kinds, seed);
	Army *side = m.side;
	const int trade = expected(f, m, tuning);
	for (int i = 0; i < 2; ++i)
	{
		for (int n = 0; n < side[i].count; ++n)
		{
			Object *o = f.logic.newObject(f.logic.things().findTemplate(side[i].kind->name), f.player(i)->getDefaultTeam(), ObjectStatusMaskType{});
			Coord3D at{ FlatField::kSize / 2 + (i ? 250.0f : -250.0f) + (i ? 90.0f : -90.0f) * (float)(n / 4), FlatField::kSize / 2 + 90.0f * (float)(n % 4) - 45.0f * (float)std::min(3, side[i].count - 1), 0.0f };
			o->setPosition(&at);
			o->setOrientation(i ? 3.14159f : 0.0f);
			testutil::completeAsTrained(*o);
			side[i].ids.push_back(o->getID());
			if (side[i].upgraded)
			{
				for (const std::string &name : side[i].kind->upgrades)
				{
					if (const UpgradeTemplate *u = TheUpgradeCenter->findUpgrade(name))
					{
						o->giveUpgrade(u);
					}
				}
			}
		}
	}
	PlayerCommands groups;
	AICommands orders;
	GameLogicDispatch dispatch(f.logic);
	orders.registerHandlers(dispatch);
	groups.registerHandlers(dispatch);
	WeaponCommands::registerHandlers(dispatch);
	AIKnowledge known[2];
	const AIActuator::Sink sink = [&dispatch](const GameMessage &m) { dispatch.dispatch(m); };
	AIActuator hands[2] = { AIActuator(f.logic, *f.player(0), known[0], sink), AIActuator(f.logic, *f.player(1), known[1], sink) };
	side[0].start = std::max(1LL, valueOf(f.logic, side[0]));
	side[1].start = std::max(1LL, valueOf(f.logic, side[1]));
	int frame = 0;
	long long left[2] = { side[0].start, side[1].start };
	for (; frame < 1200 && left[0] > 0 && left[1] > 0; ++frame)
	{
		if (frame % 10 == 0)
		{
			for (int i = 0; i < 2; ++i)
			{
				known[i].update(f.logic, *f.player(i));
				for (ObjectID id : side[i].ids)
				{
					const Object *o = f.logic.findObjectByID(id);
					const Object *target = nullptr;
					float nearest = 0.0f;
					for (ObjectID e : side[1 - i].ids)
					{
						const Object *enemy = f.logic.findObjectByID(e);
						if (!o || o->isEffectivelyDead() || !enemy || enemy->isEffectivelyDead())
						{
							continue;
						}
						const float dx = enemy->getPosition()->x - o->getPosition()->x, dy = enemy->getPosition()->y - o->getPosition()->y, d = dx * dx + dy * dy;
						if (!target || d < nearest)
						{
							target = enemy;
							nearest = d;
						}
					}
					const AIUpdateInterface *mind = o ? o->getAIUpdateInterface() : nullptr;
					if (!target || (frame > 0 && mind && !mind->isIdle()))
					{
						continue;
					}
					const AIActuator::Result moved = hands[i].move({ id }, target->getPosition()->x, target->getPosition()->y, AIActuator::Move::Attack);
					const AIActuator::Result attacked = moved != AIActuator::Result::Sent ? hands[i].attack({ id }, target->getID()) : AIActuator::Result::COUNT;
					if (trace)
					{
						std::fprintf(stderr, "%d side %d %u at %.0f,%.0f nearest %.0f: %s, %s\n", frame, i, (unsigned)id, (double)o->getPosition()->x, (double)o->getPosition()->y, (double)nearest, AIActuator::name(moved),
							attacked == AIActuator::Result::COUNT ? "-" : AIActuator::name(attacked));
					}
				}
			}
		}
		NumericState::normalizeFloatingPointEnvironment();
		f.logic.runLogicFrame();
		left[0] = valueOf(f.logic, side[0]);
		left[1] = valueOf(f.logic, side[1]);
	}
	std::printf("{\"seed\":%u,\"a\":\"%s\",\"na\":%d,\"ua\":%d,\"b\":\"%s\",\"nb\":%d,\"ub\":%d,\"costa\":%d,\"costb\":%d,\"frames\":%d,\"left\":[%lld,%lld],\"trade\":%d}\n", seed, side[0].kind->name.c_str(),
		side[0].count, side[0].upgraded ? 1 : 0, side[1].kind->name.c_str(), side[1].count, side[1].upgraded ? 1 : 0, side[0].kind->cost * side[0].count, side[1].kind->cost * side[1].count, frame,
		left[0] * 1000 / side[0].start, left[1] * 1000 / side[1].start, trade);
	std::fflush(stdout);
}

void printUnits(Field &f, const std::vector<Kind> &kinds)
{
	for (const Kind &k : kinds)
	{
		const AIArsenal::Fighter plain = AIArsenal::read(f.logic, *f.logic.things().findTemplate(k.name), UpgradeMaskType{}, false);
		std::printf("%s%s cost %d health %d speed %d range %d\n", k.name.c_str(), k.hero ? " HERO" : "", k.cost, plain.health(), plain.speed, plain.range);
		for (const AIArsenal::Man &m : plain.men)
		{
			std::printf("  %d x %s health %d armor %s crusher %d crushable %d\n", m.count, m.tmpl->getName().c_str(), m.health, m.armor ? m.armor->m_name.c_str() : "-", m.crusher, m.crushable);
			for (const AIArsenal::Weapon &w : m.weapons)
			{
				std::printf("    every %d.%d frames range %d%s:", w.cycle / 10, w.cycle % 10, w.range, w.melee ? " melee" : "");
				for (const AIArsenal::Hurt &h : w.hurts)
				{
					std::printf(" %d %s r%.0f", h.milli / 1000, TheDamageNames[h.nugget->m_damageType], (double)h.nugget->m_radius);
				}
				std::printf("\n");
			}
		}
	}
}
} // namespace

int main(int argc, char **argv)
{
	bool units = false, trace = false, paperOnly = false;
	int fights = 0;
	unsigned seed = 1;
	std::vector<AIArsenal::Tuning> tunings;
	for (int i = 1; i < argc; ++i)
	{
		const std::string a = argv[i];
		units = units || a == "--units";
		trace = trace || a == "--trace";
		paperOnly = paperOnly || a == "--paper";
		if (a == "--tuning" && i + 1 < argc)
		{
			AIArsenal::Tuning t;
			if (std::sscanf(argv[++i], "%d,%d,%d,%d", &t.menApart, &t.meleeShare, &t.trampleFrames, &t.freeShots) != 4)
			{
				std::fprintf(stderr, "--tuning menApart,meleeShare,trampleFrames,freeShots\n");
				return 1;
			}
			tunings.push_back(t);
		}
		if (a == "--fights" && i + 1 < argc) fights = std::atoi(argv[++i]);
		else if (a == "--seed" && i + 1 < argc) seed = (unsigned)std::strtoul(argv[++i], nullptr, 10);
	}
	if (tunings.empty())
	{
		tunings.emplace_back();
	}
	starttest::Shared *world = starttest::shared();
	if (!world || !world->world)
	{
		std::fprintf(stderr, "no game data: %s\n", world ? world->error.c_str() : "set ROTWK_INSTALL and BFME2_INSTALL");
		return 1;
	}
	std::vector<Kind> kinds;
	{
		Field f(*world, 1);
		if (!f.error.empty())
		{
			std::fprintf(stderr, "%s\n", f.error.c_str());
			return 1;
		}
		kinds = allKinds(f, world->world->playerTemplates());
		if (units)
		{
			printUnits(f, kinds);
		}
	}
	if (paperOnly)
	{
		Field f(*world, 1);
		for (int i = 0; i < fights; ++i)
		{
			const Match m = draw(kinds, seed + (unsigned)i);
			std::printf("%u", seed + (unsigned)i);
			for (const AIArsenal::Tuning &t : tunings)
			{
				std::printf(" %d", expected(f, m, t));
			}
			std::printf("\n");
		}
		return 0;
	}
	for (int i = 0; i < fights; ++i)
	{
		try
		{
			fight(*world, kinds, seed + (unsigned)i, trace, tunings.front());
		}
		catch (const std::exception &e)
		{
			std::printf("{\"seed\":%u,\"error\":\"%s\"}\n", seed + (unsigned)i, e.what());
		}
	}
	return 0;
}
