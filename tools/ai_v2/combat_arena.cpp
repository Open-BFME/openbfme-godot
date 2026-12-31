// OpenBFME. GPL-3.0.
//
// openbfme_combat_arena (Commander v2, phase 3): multi-squad mixed-composition combat gate & benchmark calling the EXACT SAME
// AICombatModel + AIPortfolioSearch + AITactician code that CommanderBrain runs in live games.
//
//   openbfme_combat_arena --estimate N --seed S   Gate 3A: winner prediction accuracy of AICombatModel on N uneven multi-squad held-out fights
//   openbfme_combat_arena --bench N --seed S      Gate 3B: N paired swapped-seat equal-cost fights across all 7 factions (AITactician vs attack-move)
//       --faction FactionName                     restrict --bench to one faction (default: round-robin across all 7)
//   openbfme_combat_arena --duels COST            one squad against one, all pairs of units up to that price: what the model expects of the first, what is left of it when
//                                                 both attack-move, and what is left when AITactician leads it (per mille; one line per pair)
//       --only NAME                               only the pairs with this unit in them
//   openbfme_combat_arena --raze COST             squads against buildings (each faction's farm, first production building and fortress): the seconds AIArsenal's numbers
//                                                 promise, and those it takes
//   openbfme_combat_arena --worth MONEY --fights N   what so much more money is worth in each kind of soldiers: N times a random army led by AITactician against a random enemy, and the same fight
//                                                 again with that money in one kind of unit; one line per fight and kind: what more is killed and less is lost, in the engine and in the model
//       --jobs J                                  run N fights across J worker threads (not used internally: single-threaded deterministic worker;
//                                                 use --offset K --stride M or tools/ai_v2/gate_combat.py for multi-process parallelism)
//
// Runs multiple fights per loaded world over both open plains and deterministic terrain obstacles (chokepoints / pillars), using ArmyValue's exact
// integer milli-resource accounting. Needs ROTWK_INSTALL and BFME2_INSTALL.

#include "../../engine/tests/HordeCompleteTestUtil.h"
#include "../../engine/tests/StartTestUtil.h"

#include "Common/NumericState.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/PlayerTemplate.h"
#include "Common/SpecialPower.h"
#include "Common/Team.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/Upgrade.h"
#include "GameEngineDevice/Win32Device/Common/Win32BIGFileSystem.h"
#include "GameLogic/AI/AICommands.h"
#include "GameLogic/AI/AIPathfindHost.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/AI/WeaponCommands.h"
#include "GameLogic/Combat/CombatQueries.h"
#include "GameLogic/Combat/CombatState.h"
#include "GameLogic/Economy.h"
#include "GameLogic/EconomySettings.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/GameLogicDispatch.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/AISpecialPowerUpdate.h"
#include "GameLogic/Module/HeroAbilityModules.h"
#include "GameLogic/Module/StancesBehavior.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/ExperienceTracker.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/PlayerCommands.h"
#include "GameLogic/SpellCommands.h"
#include "GameLogic/System/ShroudManager.h"
#include "GameLogic/WeaponSetToggle.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SkirmishAI/AIActuator.h"
#include "GameLogic/SkirmishAI/AIArsenal.h"
#include "GameLogic/SkirmishAI/AIBattlefield.h"
#include "GameLogic/SkirmishAI/AICatalog.h"
#include "GameLogic/SkirmishAI/AICombatModel.h"
#include "GameLogic/SkirmishAI/AIKnowledge.h"
#include "GameLogic/SkirmishAI/AITactician.h"
#include "GameLogic/SkirmishAI/ArmyValue.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace
{

// Open field with optional deterministic obstacle pillars/chokepoints so combat is tested over varied terrain
class VariedField : public PathfindTerrain
{
public:
	static constexpr float kSize = 2000.0f;
	int layout = 0; // 0 = open plain, 1 = central rock pillar, 2 = flanking chokepoint walls

	explicit VariedField(int l = 0) : layout(l) {}

	void getMaximumPathfindExtent(float &loX, float &loY, float &hiX, float &hiY) const override
	{
		loX = loY = 0.0f;
		hiX = hiY = kSize;
	}
	void getExtent(float &loX, float &loY, float &hiX, float &hiY) const override { getMaximumPathfindExtent(loX, loY, hiX, hiY); }
	bool isCliffCell(float x, float y) const override { return blocked(x, y); }
	bool impassableToPlayers(float x, float y) const override { return blocked(x, y); }
	bool extraPass(float, float) const override { return false; }
	bool thirdPlane(float, float) const override { return false; }
	float getGroundHeight(float, float) const override { return 0.0f; }
	bool isUnderwater(float, float, float *waterZ, float *terrainZ) const override
	{
		if (waterZ) *waterZ = 0.0f;
		if (terrainZ) *terrainZ = 0.0f;
		return false;
	}

private:
	bool blocked(float x, float y) const
	{
		if (layout == 1)
		{
			// Central 120x120 obstacle forcing flanking routes
			return x >= 940.0f && x <= 1060.0f && y >= 940.0f && y <= 1060.0f;
		}
		if (layout == 2)
		{
			// Twin flanking rocks creating a 240-wide central chokepoint
			const bool top = x >= 950.0f && x <= 1050.0f && y >= 1120.0f && y <= 1320.0f;
			const bool bot = x >= 950.0f && x <= 1050.0f && y >= 680.0f && y <= 880.0f;
			return top || bot;
		}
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
	VariedField ground;
	std::unique_ptr<AIWorld> ai;
	std::unique_ptr<ShroudManager> shroud;
	std::string error;

	Field(starttest::Shared &s, const std::string &sideA, const std::string &sideB, unsigned seed, int layout)
		: context(s.world->enterContext())
		, players(s.world->nameKeys(), s.world->playerTemplates(), teams)
		, logic(s.world->things(), s.world->modules(), players, RandomAlgorithm::ZH_CarryChain)
		, ground(layout)
	{
		SkirmishSetup setup;
		setup.startingMoney = 0;
		setup.players.push_back({ "A", sideA, true, 0, 0, 1 });
		setup.players.push_back({ "B", sideB, false, 1, 0, 2 });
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
		shroud = std::make_unique<ShroudManager>(logic);
		shroud->init(40.0f, 1);
		shroud->setExtent(0.0f, 0.0f, VariedField::kSize, VariedField::kSize);
		shroud->attach();
		const Player *pA = player(0);
		const Player *pB = player(1);
		if (pA && pB)
		{
			const std::uint32_t mask = (1u << pA->getPlayerIndex()) | (1u << pB->getPlayerIndex());
			shroud->revealCircle(1000.0f, 1000.0f, 1500.0f, mask, true);
		}
	}
	~Field()
	{
		logic.reset();
		shroud.reset();
		ai.reset();
	}
	Player *player(int i) { return players.findPlayerWithName(i == 0 ? "A" : "B"); }
};

struct UnitEntry
{
	std::string name;
	int cost = 0;
	bool hero = false;
	bool ranged = false;
	bool cav = false;
	std::vector<std::string> upgrades;
};

struct FactionRoster
{
	std::string name;
	std::vector<UnitEntry> units;
	std::vector<UnitEntry> heroes;
};

std::vector<FactionRoster> discoverRosters(starttest::Shared &s)
{
	Field probe(s, "FactionMen", "FactionMordor", 1, 0);
	std::vector<FactionRoster> out;
	const auto &store = s.world->playerTemplates();
	for (int i = 0; i < store.getPlayerTemplateCount(); ++i)
	{
		const PlayerTemplate *side = store.getNthPlayerTemplate(i);
		if (!side || !side->m_playableSide) continue;
		AICatalog catalog;
		catalog.build(probe.logic, *side, {});
		FactionRoster r;
		r.name = side->getName();
		for (size_t k = 0; k < catalog.items().size(); ++k)
		{
			const AICatalog::Item &item = catalog.items()[k];
			const bool isBuildableHero = item.hero
				&& std::find(side->m_buildableHeroesMP.begin(), side->m_buildableHeroesMP.end(), item.tmpl->getName()) != side->m_buildableHeroesMP.end();
			if (item.structure || item.worker || item.cost <= 0) continue;
			if (!isBuildableHero && (item.commandPoints <= 0 || item.makers.empty())) continue;
			// Skip flying-only monsters/heroes in ground-skirmish arena if they cannot be hit by ground melee (keep fair ground/mixed fights)
			if (probe.logic.economy().templateKindOf(*item.tmpl, "AIRCRAFT")) continue;
			const AIArsenal::Fighter f = AIArsenal::read(probe.logic, *item.tmpl, UpgradeMaskType{}, side->m_evil);
			// Skip pure transports / zero-damage siege towers that can't deal damage to units
			bool canHurtUnits = false;
			for (const AIArsenal::Man &m : f.men)
			{
				for (const AIArsenal::Weapon &w : m.weapons)
				{
					if (w.ground && !w.hurts.empty()) canHurtUnits = true;
				}
			}
			if (!canHurtUnits) continue;

			UnitEntry u;
			u.name = item.tmpl->getName();
			u.cost = item.cost;
			u.hero = item.hero;
			u.ranged = f.range >= AICombatModel::kRangedMin;
			u.cav = f.speed >= AICombatModel::kTrampleMinSpeed;
			for (const auto &[uname, up] : catalog.upgrades())
			{
				if (!up.ofPlayer && std::any_of(up.sellers.begin(), up.sellers.end(), [&](const AICatalog::Offer &o) { return o.at == (int)k; }))
				{
					u.upgrades.push_back(uname);
				}
			}
			if (u.hero) r.heroes.push_back(std::move(u));
			else r.units.push_back(std::move(u));
		}
		if (r.units.size() >= 3)
		{
			out.push_back(std::move(r));
		}
	}
	return out;
}

struct SpawnSpec
{
	UnitEntry unit;
	bool upgraded = false;
};

struct Scenario
{
	int factionIdx[2] = { 0, 0 };
	int layout = 0;
	std::vector<SpawnSpec> army[2];
	int totalCost[2] = { 0, 0 };
};

// Build a mixed-composition army near `targetBudget` from `roster`
std::vector<SpawnSpec> sampleMixedArmy(const FactionRoster &roster, int targetBudget, bool allowHero, std::mt19937 &rng, int &outCost)
{
	std::vector<SpawnSpec> list;
	outCost = 0;
	auto pick = [&](int n) { return (int)(rng() % (unsigned)n); };

	if (allowHero && !roster.heroes.empty() && targetBudget >= 1400 && pick(3) == 0)
	{
		// Pick an affordable hero (<= 60% of budget)
		std::vector<size_t> ok;
		for (size_t i = 0; i < roster.heroes.size(); ++i)
		{
			if (roster.heroes[i].cost <= targetBudget * 60 / 100) ok.push_back(i);
		}
		if (!ok.empty())
		{
			const UnitEntry &h = roster.heroes[ok[(size_t)pick((int)ok.size())]];
			list.push_back({ h, false });
			outCost += h.cost;
		}
	}

	// Fill remaining budget with 2..6 mixed hordes, striving for close budget match
	for (int guard = 0; guard < 18 && list.size() < 6; ++guard)
	{
		const int rem = targetBudget - outCost;
		if (list.size() >= 2 && rem < 200) break;
		int bestIdx = -1;
		int bestDiff = 1000000;
		const int wantEach = std::max(250, std::min(rem, targetBudget / 4));
		for (int t = 0; t < 4; ++t)
		{
			const int idx = pick((int)roster.units.size());
			const int c = roster.units[(size_t)idx].cost;
			if (c > rem + 200 && list.size() >= 2) continue;
			const int diff = std::abs(c - wantEach);
			if (diff < bestDiff)
			{
				bestDiff = diff;
				bestIdx = idx;
			}
		}
		if (bestIdx < 0) bestIdx = pick((int)roster.units.size());
		const UnitEntry &u = roster.units[(size_t)bestIdx];
		const bool upg = !u.upgrades.empty() && pick(4) == 0;
		list.push_back({ u, upg });
		outCost += u.cost;
		if (outCost >= targetBudget * 93 / 100) break;
	}
	return list;
}

Scenario makeScenario(const std::vector<FactionRoster> &rosters, unsigned seed, bool equalCost, int forcedFactionA, bool mirror = false)
{
	std::mt19937 rng(seed);
	auto pick = [&](int n) { return (int)(rng() % (unsigned)n); };

	Scenario sc;
	sc.factionIdx[0] = forcedFactionA >= 0 ? forcedFactionA : pick((int)rosters.size());
	sc.factionIdx[1] = mirror ? sc.factionIdx[0] : pick((int)rosters.size());
	sc.layout = (pick(10) < 6) ? 0 : (1 + pick(2)); // 60% open, 40% obstacle/chokepoint

	const int baseBudget = 1200 + 250 * pick(7); // 1200 .. 2700
	int budgetA = baseBudget;
	int budgetB = baseBudget;
	if (!equalCost && !mirror)
	{
		// Deliberately vary relative strength (0.6x .. 1.6x) so Gate 3A covers both clear and close uneven fights
		const int pct = 60 + pick(101);
		budgetB = std::max(600, baseBudget * pct / 100);
	}
	sc.army[0] = sampleMixedArmy(rosters[(size_t)sc.factionIdx[0]], budgetA, true, rng, sc.totalCost[0]);
	if (mirror)
	{
		sc.army[1] = sc.army[0];
		sc.totalCost[1] = sc.totalCost[0];
	}
	else
	{
		sc.army[1] = sampleMixedArmy(rosters[(size_t)sc.factionIdx[1]], equalCost ? sc.totalCost[0] : budgetB, true, rng, sc.totalCost[1]);
	}
	return sc;
}

struct FightStats
{
	long long startMilli[2] = { 0, 0 };
	long long endMilli[2] = { 0, 0 };
	int frames = 0;
	AICombatModel::Outcome predicted;
	long long heroEndMilli = 0;         ///< of the first side
	std::map<std::string, int> pressed; ///< special powers the first side ordered, by name
};

struct HeroTest
{
	int level = 1;
	int need = 1000; ///< AIPowers::Tuning; 0: nobody of the first side presses a button of his own
	const char *name = "";
};

long long liveArmyMilli(GameLogic &logic, const std::vector<ObjectID> &ids)
{
	long long sum = 0;
	for (ObjectID id : ids)
	{
		const Object *o = logic.findObjectByID(id);
		if (o && !o->isEffectivelyDead())
		{
			sum += ArmyValue::milliValue(*o);
		}
	}
	return sum;
}

// Run one real-engine fight: controlA / controlB = 0 (attack-move baseline) or 1 (AITactician)
FightStats playFight(starttest::Shared &world, const std::vector<FactionRoster> &rosters, const Scenario &sc, unsigned seed, int controlA, int controlB, int maxFrames, bool trace = false, const HeroTest *heroes = nullptr)
{
	FightStats st;
	Field f(world, rosters[(size_t)sc.factionIdx[0]].name, rosters[(size_t)sc.factionIdx[1]].name, seed, sc.layout);
	if (!f.error.empty())
	{
		std::fprintf(stderr, "Field init failed: %s\n", f.error.c_str());
		return st;
	}

	std::vector<ObjectID> ids[2];
	const int anchorX[2] = { 420, 1580 };
	const int anchorY[2] = { 1000, 1000 };

	for (int s = 0; s < 2; ++s)
	{
		const int count = (int)sc.army[s].size();
		for (int i = 0; i < count; ++i)
		{
			const SpawnSpec &sp = sc.army[s][(size_t)i];
			const ThingTemplate *tt = f.logic.things().findTemplate(sp.unit.name);
			if (!tt) continue;
			// shooters stand a little behind, on both sides alike
			const float backOff = sp.unit.ranged ? (s ? 70.0f : -70.0f) : 0.0f;
			const float x = (s ? 1280.0f : 720.0f) + backOff;
			const float y = 1000.0f + ((float)i - 0.5f * (float)(count - 1)) * 95.0f;
			Object *o = f.logic.newObject(tt, f.player(s)->getDefaultTeam(), ObjectStatusMaskType{});
			if (!o) continue;
			Coord3D pos{ x, y, 0.0f };
			o->setPosition(&pos);
			o->setOrientation(s ? 3.14159f : 0.0f);
			testutil::completeHorde(o);
			if (sp.upgraded)
			{
				for (const std::string &uname : sp.unit.upgrades)
				{
					if (const UpgradeTemplate *u = TheUpgradeCenter->findUpgrade(uname))
					{
						o->giveUpgrade(u);
					}
				}
			}
			if (heroes && sp.unit.hero && heroes->level > 1 && o->getExperienceTracker())
			{
				o->getExperienceTracker()->gainExpForLevel(heroes->level - 1, false);
			}
			ids[s].push_back(o->getID());
		}
	}

	PlayerCommands groups;
	AICommands orders;
	SpellCommands spells;
	GameLogicDispatch dispatch(f.logic);
	orders.registerHandlers(dispatch);
	groups.registerHandlers(dispatch);
	WeaponCommands::registerHandlers(dispatch);
	StancesBehavior::registerHandlers(dispatch);
	HordeCommands::registerHandlers(dispatch);
	WeaponSetToggle::registerHandlers(dispatch);
	HeroAbilityModules::registerHandlers(dispatch);
	spells.registerHandlers(dispatch);

	AIKnowledge known[2];
	const AIActuator::Sink sink = [&dispatch](const GameMessage &m) { dispatch.dispatch(m); };
	const AIActuator::Sink first = [&](const GameMessage &m) {
		if (m.getType() == MSG_DO_SPECIAL_POWER || m.getType() == MSG_DO_SPECIAL_POWER_AT_LOCATION || m.getType() == MSG_DO_SPECIAL_POWER_AT_OBJECT)
		{
			const SpecialPowerTemplate *power = TheSpecialPowerStore->findSpecialPowerTemplateByID((unsigned)m.getArgument(0)->integer);
			++st.pressed[power ? power->getName() : "?"];
		}
		sink(m);
	};
	AIActuator hands[2] = {
		AIActuator(f.logic, *f.player(0), known[0], first),
		AIActuator(f.logic, *f.player(1), known[1], sink)
	};
	AITactician tact[2];
	tact[0].m_powers.need = heroes ? heroes->need : tact[0].m_powers.need;
	tact[0].setRetreatAnchor(anchorX[0], anchorY[0]);
	tact[1].setRetreatAnchor(anchorX[1], anchorY[1]);

	// Let 2 frames settle horde formations before measuring initial value and predicting outcome
	for (int k = 0; k < (heroes ? 6 : 2); ++k)
	{
		NumericState::normalizeFloatingPointEnvironment();
		f.logic.runLogicFrame();
	}

	st.startMilli[0] = std::max(1LL, liveArmyMilli(f.logic, ids[0]));
	st.startMilli[1] = std::max(1LL, liveArmyMilli(f.logic, ids[1]));

	// Evaluate AICombatModel prediction on the initial engagement
	{
		std::vector<AICombatModel::Squad> sqA, sqB;
		for (ObjectID id : ids[0])
		{
			if (const Object *o = f.logic.findObjectByID(id); o && !o->isEffectivelyDead())
			{
				sqA.push_back(AICombatModel::fromOwnObject(f.logic, *f.player(0), *o));
			}
		}
		for (ObjectID id : ids[1])
		{
			if (const Object *o = f.logic.findObjectByID(id); o && !o->isEffectivelyDead())
			{
				sqB.push_back(AICombatModel::fromOwnObject(f.logic, *f.player(1), *o));
			}
		}
		const AICombatModel::Engagement eng = AICombatModel::prepare(f.logic, std::move(sqA), std::move(sqB), anchorX[0], anchorY[0]);
		st.predicted = AICombatModel::estimate(eng);
	}

	const int ctrl[2] = { controlA, controlB };
	long long live[2] = { st.startMilli[0], st.startMilli[1] };

	for (int frame = 0; frame < maxFrames && live[0] > 0 && live[1] > 0; ++frame)
	{
		for (int s = 0; s < 2; ++s)
		{
			known[s].update(f.logic, *f.player(s));
			if (ctrl[s] == 1)
			{
				tact[s].think(f.logic, *f.player(s), known[s], hands[s], true);
			}
			else if (frame % 10 == 0)
			{
				// Fair attack-move baseline: attack-move toward nearest live enemy whenever idle (or at frame 0)
				for (ObjectID id : ids[s])
				{
					const Object *o = f.logic.findObjectByID(id);
					if (!o || o->isEffectivelyDead()) continue;
					const AIUpdateInterface *mind = o->getAIUpdateInterface();
					if (frame > 0 && mind && !mind->isIdle()) continue;
					const Object *nearest = nullptr;
					float bestD2 = 0.0f;
					for (ObjectID eid : ids[1 - s])
					{
						const Object *e = f.logic.findObjectByID(eid);
						if (!e || e->isEffectivelyDead() || !e->getPosition()) continue;
						const float dx = e->getPosition()->x - o->getPosition()->x;
						const float dy = e->getPosition()->y - o->getPosition()->y;
						const float d2 = dx * dx + dy * dy;
						if (!nearest || d2 < bestD2)
						{
							nearest = e;
							bestD2 = d2;
						}
					}
					if (!nearest) continue;
					if (hands[s].move({ id }, nearest->getPosition()->x, nearest->getPosition()->y, AIActuator::Move::Attack) != AIActuator::Result::Sent)
					{
						hands[s].attack({ id }, nearest->getID());
					}
				}
			}
		}

		NumericState::normalizeFloatingPointEnvironment();
		f.logic.runLogicFrame();
		st.frames = frame + 1;
		live[0] = liveArmyMilli(f.logic, ids[0]);
		live[1] = liveArmyMilli(f.logic, ids[1]);
		if (trace && (frame % 15 == 0 || live[0] == 0 || live[1] == 0))
		{
			std::fprintf(stderr, "    t=%3d crushes=%llu liveA=%lld liveB=%lld\n", frame, (unsigned long long)f.logic.combat().counters().crushes, live[0] / 1000, live[1] / 1000);
			for (int s = 0; s < 2; ++s)
			{
				std::fprintf(stderr, "      S%d(%s):", s, ctrl[s] == 1 ? "TACT" : "AMOV");
				for (ObjectID id : ids[s])
				{
					const Object *o = f.logic.findObjectByID(id);
					if (!o || o->isEffectivelyDead()) continue;
					const StancesBehavior *sb = dynamic_cast<const StancesBehavior *>(o->findModule("StancesBehavior"));
					const int realSt = sb ? (int)sb->getStance() : 0;
					const AIUpdateInterface *uai = o->getAIUpdateInterface();
					const unsigned stIdAi = uai ? uai->currentStateId() : 999u;
					const int isId = uai ? (int)uai->isIdle() : 1;
					const int pm = ArmyValue::strengthOf(*o).permille();
					if (ctrl[s] == 1)
					{
						auto it = tact[s].memos().find(id);
						const int scId = it != tact[s].memos().end() ? it->second.script : -1;
						const int ak = it != tact[s].memos().end() ? it->second.actionKind : -1;
						const ObjectID tid = it != tact[s].memos().end() ? it->second.target : INVALID_ID;
						const Object *to = tid != INVALID_ID ? f.logic.findObjectByID(tid) : nullptr;
						std::fprintf(stderr, " #%u:%s(hp=%d,st=%d,ai=%u/%d,sc=%d,ak=%d,tgt=#%u:%s,pos=%d,%d)",
							(unsigned)id, o->getTemplate()->getName().c_str(), pm, realSt, stIdAi, isId, scId, ak,
							(unsigned)tid, (to && to->getTemplate()) ? to->getTemplate()->getName().c_str() : "-",
							(int)o->getPosition()->x, (int)o->getPosition()->y);
					}
					else
					{
						std::fprintf(stderr, " #%u:%s(hp=%d,st=%d,ai=%u/%d,pos=%d,%d)",
							(unsigned)id, o->getTemplate()->getName().c_str(), pm, realSt, stIdAi, isId,
							(int)o->getPosition()->x, (int)o->getPosition()->y);
					}
				}
				std::fprintf(stderr, "\n");
			}
		}
	}

	st.endMilli[0] = live[0];
	st.endMilli[1] = live[1];
	for (size_t i = 0; i < ids[0].size() && heroes; ++i)
	{
		if (const Object *o = f.logic.findObjectByID(ids[0][i]); o && !o->isEffectivelyDead() && o->isKindOfName("HERO"))
		{
			st.heroEndMilli += ArmyValue::milliValue(*o);
		}
	}
	return st;
}

// what stands on the foundation of a fortress; the catalogue knows only that
const ThingTemplate *citadelOf(GameLogic &logic, const std::string &side)
{
	for (const auto &[faction, name] : { std::pair("FactionMen", "MenFortressCitadel"), std::pair("FactionElves", "ElvenCitadel"), std::pair("FactionDwarves", "DwarvenFortressCitadel"),
		std::pair("FactionIsengard", "IsengardFortressCitadel"), std::pair("FactionMordor", "MordorFortressCitadel"), std::pair("FactionWild", "WildFortressCitadel"),
		std::pair("FactionAngmar", "AngmarFortressCitadel") })
	{
		if (side == faction)
		{
			return logic.things().findTemplate(name);
		}
	}
	return nullptr;
}

// what the squads of the strategist will find: name, faction index
std::vector<std::pair<std::string, int>> razeTargets(starttest::Shared &s, const std::vector<FactionRoster> &rosters)
{
	Field probe(s, "FactionMen", "FactionMordor", 1, 0);
	std::vector<std::pair<std::string, int>> out;
	for (size_t r = 0; r < rosters.size(); ++r)
	{
		const PlayerTemplate *side = s.world->playerTemplates().findPlayerTemplate(rosters[r].name);
		AICatalog catalog;
		catalog.build(probe.logic, *side, {});
		const AICatalog::Item *farm = nullptr, *factory = nullptr;
		for (const AICatalog::Item &item : catalog.items())
		{
			if (!item.structure || item.cost <= 0 || item.cost >= 2000)
			{
				continue;
			}
			const AICatalog::Item *&kind = !item.income.empty() && item.claimRadius > 0.0f ? farm : factory;
			if ((&kind != &factory || item.factory) && (!kind || item.cost < kind->cost))
			{
				kind = &item;
			}
		}
		for (const ThingTemplate *tt : { farm ? farm->tmpl : nullptr, factory ? factory->tmpl : nullptr, citadelOf(probe.logic, rosters[r].name) })
		{
			if (tt)
			{
				out.emplace_back(tt->getName(), (int)r);
			}
		}
	}
	return out;
}

void playRaze(starttest::Shared &world, const std::vector<FactionRoster> &rosters, int faction, const UnitEntry &unit, int count, const std::string &building, int owner, unsigned seed, int maxFrames)
{
	Field f(world, rosters[(size_t)faction].name, rosters[(size_t)owner].name, seed, 0);
	const ThingTemplate *tt = f.logic.things().findTemplate(unit.name), *bt = f.logic.things().findTemplate(building);
	if (!f.error.empty() || !tt || !bt)
	{
		std::fprintf(stderr, "%s against %s: not played: %s\n", unit.name.c_str(), building.c_str(), f.error.c_str());
		return;
	}
	Object *b = f.logic.newObject(bt, f.player(1)->getDefaultTeam(), ObjectStatusMaskType{});
	Coord3D pos{ 1000.0f, 1000.0f, 0.0f };
	b->setPosition(&pos);
	f.ai->addObjectToPathfindMap(*b); // nobody walks through it
	std::vector<ObjectID> ids;
	for (int i = 0; i < count; ++i)
	{
		Object *o = f.logic.newObject(tt, f.player(0)->getDefaultTeam(), ObjectStatusMaskType{});
		Coord3D at{ 600.0f - (float)(i / 6) * 90.0f, 1000.0f + ((float)(i % 6) - 0.5f * (float)(std::min(count, 6) - 1)) * 95.0f, 0.0f };
		o->setPosition(&at);
		testutil::completeHorde(o);
		ids.push_back(o->getID());
	}
	PlayerCommands groups;
	AICommands orders;
	GameLogicDispatch dispatch(f.logic);
	orders.registerHandlers(dispatch);
	groups.registerHandlers(dispatch);
	StancesBehavior::registerHandlers(dispatch);
	HordeCommands::registerHandlers(dispatch);
	AIKnowledge known;
	const AIActuator::Sink sink = [&dispatch](const GameMessage &m) { dispatch.dispatch(m); };
	AIActuator hand(f.logic, *f.player(0), known, sink);
	auto step = [&] {
		NumericState::normalizeFloatingPointEnvironment();
		f.logic.runLogicFrame();
		known.update(f.logic, *f.player(0));
	};
	step();
	step();
	const AIArsenal::Fighter target = AIArsenal::read(f.logic, *bt, UpgradeMaskType{}, false);
	long long hurt = 0; // thousandths in a frame
	for (ObjectID id : ids)
	{
		hurt += AIArsenal::weaponDamagePerFrame(f.logic, AICombatModel::fromOwnObject(f.logic, *f.player(0), *f.logic.findObjectByID(id)).fighter, target);
	}
	const ObjectID house = b->getID();
	const int wide = SimMath::truncToInt32(CombatQueries::boundingCircleRadius(*b));
	auto health = [&]() -> int {
		const Object *o = f.logic.findObjectByID(house);
		return o && !o->isEffectivelyDead() && o->getBodyModule() ? (int)o->getBodyModule()->getHealth() : 0;
	};
	const int full = health();
	hand.setStance(ids, 2);
	const AIActuator::Result order = hand.attack(ids, house);
	int first = -1, frame = 0, left = full;
	for (; frame < maxFrames && left > 0; ++frame)
	{
		step();
		left = health();
		first = first < 0 && left < full ? frame : first;
	}
	if (first < 0)
	{
		const Object *o = f.logic.findObjectByID(ids.front());
		std::fprintf(stderr, "%s against %s: never hurt; the order: %s; now at %d,%d, %s\n", unit.name.c_str(), building.c_str(), AIActuator::name(order), o ? (int)o->getPosition()->x : 0, o ? (int)o->getPosition()->y : 0,
			o && o->getAIUpdateInterface() && o->getAIUpdateInterface()->isIdle() ? "idle" : "busy");
	}
	const int spent = first < 0 ? 0 : frame - first;
	std::printf("%s\t%s\t%d\t%d\t%s\t%d\t%d\t%lld\t%d\t%d\t%lld\n", rosters[(size_t)faction].name.c_str(), unit.name.c_str(), unit.cost, count, building.c_str(), wide, full, hurt > 0 ? (long long)full * 1000 / hurt / 5 : -1LL,
		first / 5, left, spent > 0 ? (long long)full * spent / 5 / std::max(1, full - left) : -1LL);
	std::fflush(stdout);
}

// An army against a fortress with armed buildings around it and no soldiers: what AIForecast promises (the same model, the same horizon) and what is left of the army.
// The fortress of `owner` and `towers` of its cheapest armed buildings, 170 units from it on the side the army comes from.
void playSiege(starttest::Shared &world, const std::vector<FactionRoster> &rosters, int faction, const UnitEntry &unit, int count, int owner, int towers, unsigned seed, int maxFrames)
{
	Field f(world, rosters[(size_t)faction].name, rosters[(size_t)owner].name, seed, 0);
	const ThingTemplate *tt = f.logic.things().findTemplate(unit.name);
	if (!f.error.empty() || !tt)
	{
		std::fprintf(stderr, "%s: not played: %s\n", unit.name.c_str(), f.error.c_str());
		return;
	}
	AICatalog catalog;
	catalog.build(f.logic, *world.world->playerTemplates().findPlayerTemplate(rosters[(size_t)owner].name), {});
	const AICatalog::Item *tower = nullptr;
	const ThingTemplate *fortress = citadelOf(f.logic, rosters[(size_t)owner].name);
	for (const AICatalog::Item &item : catalog.items())
	{
		if (!item.structure || item.cost <= 0)
		{
			continue;
		}
		const AIArsenal::Fighter body = AIArsenal::read(f.logic, *item.tmpl, UpgradeMaskType{}, false);
		const bool armed = std::any_of(body.men.begin(), body.men.end(), [](const AIArsenal::Man &m) {
			return std::any_of(m.weapons.begin(), m.weapons.end(), [](const AIArsenal::Weapon &w) { return w.ground && !w.hurts.empty(); });
		});
		if (armed && !item.factory && item.income.empty() && (!tower || item.cost < tower->cost))
		{
			tower = &item;
		}
	}
	if (!fortress || (towers > 0 && !tower))
	{
		std::fprintf(stderr, "%s: no fortress or no tower\n", rosters[(size_t)owner].name.c_str());
		return;
	}
	std::vector<ObjectID> houses, ids;
	auto put = [&](const ThingTemplate &bt, float x, float y) {
		Object *b = f.logic.newObject(&bt, f.player(1)->getDefaultTeam(), ObjectStatusMaskType{});
		Coord3D pos{ x, y, 0.0f };
		b->setPosition(&pos);
		f.ai->addObjectToPathfindMap(*b);
		houses.push_back(b->getID());
	};
	put(*fortress, 1200.0f, 1000.0f);
	for (int i = 0; i < towers; ++i)
	{
		put(*tower->tmpl, 1030.0f, 1000.0f + ((float)i - 0.5f * (float)(towers - 1)) * 170.0f);
	}
	for (int i = 0; i < count; ++i)
	{
		Object *o = f.logic.newObject(tt, f.player(0)->getDefaultTeam(), ObjectStatusMaskType{});
		Coord3D at{ 500.0f - (float)(i / 6) * 90.0f, 1000.0f + ((float)(i % 6) - 0.5f * (float)(std::min(count, 6) - 1)) * 95.0f, 0.0f };
		o->setPosition(&at);
		testutil::completeHorde(o);
		ids.push_back(o->getID());
	}
	PlayerCommands groups;
	AICommands orders;
	GameLogicDispatch dispatch(f.logic);
	orders.registerHandlers(dispatch);
	groups.registerHandlers(dispatch);
	StancesBehavior::registerHandlers(dispatch);
	HordeCommands::registerHandlers(dispatch);
	AIKnowledge known;
	const AIActuator::Sink sink = [&dispatch](const GameMessage &m) { dispatch.dispatch(m); };
	AIActuator hand(f.logic, *f.player(0), known, sink);
	auto step = [&] {
		NumericState::normalizeFloatingPointEnvironment();
		f.logic.runLogicFrame();
		known.update(f.logic, *f.player(0));
	};
	step();
	step();
	auto stands = [&](ObjectID id) {
		const Object *o = f.logic.findObjectByID(id);
		return o && !o->isEffectivelyDead();
	};
	auto worth = [&]() {
		long long sum = 0;
		for (ObjectID id : ids)
		{
			sum += stands(id) ? AICombatModel::fromOwnObject(f.logic, *f.player(0), *f.logic.findObjectByID(id)).value : 0;
		}
		return sum;
	};
	std::vector<AICombatModel::Squad> own, foes;
	for (ObjectID id : ids)
	{
		own.push_back(AICombatModel::fromOwnObject(f.logic, *f.player(0), *f.logic.findObjectByID(id)));
	}
	for (ObjectID id : houses)
	{
		foes.push_back(AICombatModel::fromTestObject(f.logic, *f.logic.findObjectByID(id)));
	}
	const long long before = worth();
	const AICombatModel::Engagement field = AICombatModel::prepare(f.logic, own, foes, 500, 1000);
	AICombatModel::Aftermath after;
	AICombatModel::estimate(field, 200, &after);
	long long promised = 0;
	int standing = 0;
	for (size_t i = 0; i < own.size(); ++i)
	{
		promised += own[i].value * after.ownHp[i] / std::max(1, own[i].hp);
	}
	for (int hp : after.enemyHp)
	{
		standing += hp > 0 ? 1 : 0;
	}
	hand.setStance(ids, 2);
	size_t next = 0;
	int frame = 0;
	const std::vector<ObjectID> order = [&] { // the towers first
		std::vector<ObjectID> out(houses.begin() + 1, houses.end());
		out.push_back(houses.front());
		return out;
	}();
	for (; frame < maxFrames && next < order.size() && worth() > 0; ++frame)
	{
		if (!stands(order[next]))
		{
			++next;
			continue;
		}
		if (frame % 25 == 0)
		{
			hand.attack(ids, order[next]);
		}
		step();
	}
	int left = 0;
	for (ObjectID id : houses)
	{
		left += stands(id) ? 1 : 0;
	}
	std::printf("%s\t%d\t%lld\t%s\t%s\t%d\t%lld\t%d\t%d\t%lld\t%d\t%d\n", unit.name.c_str(), count, before / 1000, fortress->getName().c_str(), towers > 0 ? tower->tmpl->getName().c_str() : "-", towers,
		promised * 1000 / std::max(1LL, before), standing, after.steps, worth() * 1000 / std::max(1LL, before), left, frame / 5);
	std::fflush(stdout);
}

// `budget` in squads of what a barracks makes: no heroes, nothing dearer than 700, no artillery
std::vector<SpawnSpec> sampleSoldiers(const std::vector<const UnitEntry *> &kinds, int budget, std::mt19937 &rng)
{
	std::vector<SpawnSpec> list;
	while (budget > 0 && list.size() < 14)
	{
		const UnitEntry &u = *kinds[rng() % (unsigned)kinds.size()];
		list.push_back({ u, false });
		budget -= u.cost;
	}
	return list;
}

void playWorth(starttest::Shared &world, const std::vector<FactionRoster> &rosters, int money, int fights, const std::string &only, unsigned seedBase, int offset, int stride, int maxFrames, int led)
{
	std::vector<std::vector<const UnitEntry *>> kinds(rosters.size());
	std::map<std::string, AIArsenal::Fighter> bodies;
	{
		Field probe(world, "FactionMen", "FactionMordor", 1, 0);
		for (size_t r = 0; r < rosters.size(); ++r)
		{
			const PlayerTemplate *side = world.world->playerTemplates().findPlayerTemplate(rosters[r].name);
			for (const UnitEntry &u : rosters[r].units)
			{
				const AIArsenal::Fighter f = AIArsenal::read(probe.logic, *probe.logic.things().findTemplate(u.name), UpgradeMaskType{}, side && side->m_evil);
				const bool artillery = std::any_of(f.men.begin(), f.men.end(), [](const AIArsenal::Man &m) { return std::any_of(m.weapons.begin(), m.weapons.end(), [](const AIArsenal::Weapon &w) { return w.ground && w.minRange > 0; }); });
				if (u.cost <= 700 && !artillery && !probe.logic.economy().templateKindOf(*probe.logic.things().findTemplate(u.name), "SIEGEENGINE"))
				{
					kinds[r].push_back(&u);
					bodies[u.name] = f;
				}
			}
		}
	}
	std::map<std::pair<std::string, std::string>, long long> trades;
	{ // every kind against every other: harm in a frame, thousandths of a hit point
		Field probe(world, "FactionMen", "FactionMordor", 1, 0);
		for (const auto &[name, a] : bodies)
		{
			for (const auto &[other, b] : bodies)
			{
				trades[{ name, other }] = AICombatModel::isqrt64((long long)AIArsenal::trade(probe.logic, a, b) * 1000);
				std::fprintf(stderr, "HARM\t%s\t%s\t%lld\t%lld\t%d\t%d\t%d\t%d\n", name.c_str(), other.c_str(), (long long)AIArsenal::damagePerFrame(probe.logic, a, b), (long long)AIArsenal::weaponDamagePerFrame(probe.logic, a, b), a.health(), a.cost, a.range, a.speed);
			}
		}
	}
	std::printf("fight\tfaction\tenemy\tunit\tcost\tranged\tspent\tours\this\tengine\tmodel\tduels\tbase left\tbase enemy left\tleft\tenemy left\tmodel base left\tmodel base enemy left\tseconds\tarmy\tenemies\n");
	auto listOf = [](const std::vector<SpawnSpec> &army) {
		std::string text;
		for (const SpawnSpec &s : army)
		{
			text += (text.empty() ? "" : ",") + s.unit.name;
		}
		return text;
	};
	auto gain = [](long long own0, long long own1, long long foe0, long long foe1) { return ((foe0 - foe1) - (own0 - own1)) / 1000; };
	for (int i = offset; i < fights; i += stride)
	{
		const int fa = i % (int)rosters.size();
		if (!only.empty() && rosters[(size_t)fa].name != only)
		{
			continue;
		}
		std::mt19937 rng(seedBase + (unsigned)i);
		Scenario sc;
		sc.factionIdx[0] = fa;
		sc.factionIdx[1] = (int)(rng() % (unsigned)rosters.size());
		const int budget = 1500 + 500 * (int)(rng() % 5u);
		sc.army[0] = sampleSoldiers(kinds[(size_t)fa], budget, rng);
		sc.army[1] = sampleSoldiers(kinds[(size_t)sc.factionIdx[1]], budget * (10 + (int)(rng() % 9u)) / 10, rng);
		const FightStats base = playFight(world, rosters, sc, seedBase + (unsigned)i, led, 0, maxFrames);
		for (const UnitEntry *u : kinds[(size_t)fa])
		{
			Scenario more = sc;
			int spent = 0;
			while (spent + u->cost / 2 < money)
			{
				more.army[0].push_back({ *u, false });
				spent += u->cost;
			}
			const FightStats f = playFight(world, rosters, more, seedBase + (unsigned)i, led, 0, maxFrames);
			const long long engine = gain(f.startMilli[0], f.endMilli[0], f.startMilli[1], f.endMilli[1]) - gain(base.startMilli[0], base.endMilli[0], base.startMilli[1], base.endMilli[1]);
			const long long model = gain(f.predicted.ownStartMilli, f.predicted.ownEndMilli, f.predicted.enemyStartMilli, f.predicted.enemyEndMilli)
				- gain(base.predicted.ownStartMilli, base.predicted.ownEndMilli, base.predicted.enemyStartMilli, base.predicted.enemyEndMilli);
			long long duels = 0, worth = 0; // as AIArmyPlanner::strength has it
			for (const SpawnSpec &foe : sc.army[1])
			{
				duels += trades.at({ u->name, foe.unit.name }) * foe.unit.cost;
				worth += foe.unit.cost;
			}
			std::printf("%d\t%s\t%s\t%s\t%d\t%d\t%d\t%lld\t%lld\t%lld\t%lld\t%lld\t%lld\t%lld\t%lld\t%lld\t%d\t%d\t%d\t%s\t%s\n", i, rosters[(size_t)fa].name.c_str(), rosters[(size_t)sc.factionIdx[1]].name.c_str(), u->name.c_str(), u->cost, (int)u->ranged, spent,
				base.startMilli[0] / 1000, base.startMilli[1] / 1000, engine * 1000 / spent, model * 1000 / spent, duels / std::max(1LL, worth),
				base.endMilli[0] / 1000, base.endMilli[1] / 1000, f.endMilli[0] / 1000, f.endMilli[1] / 1000, base.predicted.ownSurvivedPermille, base.predicted.enemySurvivedPermille, f.frames / 5, listOf(sc.army[0]).c_str(), listOf(sc.army[1]).c_str());
			std::fflush(stdout);
		}
	}
}

// The same fight without more, with the price of each hero in soldiers, with the hero who presses nothing, and with him as he is
void playHeroes(starttest::Shared &world, const std::vector<FactionRoster> &rosters, const std::vector<int> &levels, int fights, const std::string &only, const std::string &onlyHero, unsigned seedBase, int offset, int stride, int maxFrames)
{
	std::vector<std::vector<const UnitEntry *>> kinds(rosters.size());
	{
		Field probe(world, "FactionMen", "FactionMordor", 1, 0);
		for (size_t r = 0; r < rosters.size(); ++r)
		{
			for (const UnitEntry &u : rosters[r].units)
			{
				const AIArsenal::Fighter f = AIArsenal::read(probe.logic, *probe.logic.things().findTemplate(u.name), UpgradeMaskType{}, false);
				const bool artillery = std::any_of(f.men.begin(), f.men.end(), [](const AIArsenal::Man &m) { return std::any_of(m.weapons.begin(), m.weapons.end(), [](const AIArsenal::Weapon &w) { return w.ground && w.minRange > 0; }); });
				if (u.cost <= 700 && !artillery && !probe.logic.economy().templateKindOf(*probe.logic.things().findTemplate(u.name), "SIEGEENGINE"))
				{
					kinds[r].push_back(&u);
				}
			}
		}
	}
	std::printf("fight\tfaction\tenemy\tunit\tcost\tlevel\thow\tspent\tours\this\tkilled\tlost\thero left\tseconds\tpressed\n");
	auto killed = [](const FightStats &f) { return (f.startMilli[1] - f.endMilli[1]) / 1000; };
	auto lost = [](const FightStats &f) { return (f.startMilli[0] - f.endMilli[0]) / 1000; };
	int job = 0;
	for (int i = 0; i < fights; ++i)
	{
		for (size_t fa = 0; fa < rosters.size(); ++fa)
		{
			if (!only.empty() && rosters[fa].name != only)
			{
				continue;
			}
			std::mt19937 rng(seedBase + (unsigned)i * 16u + (unsigned)fa);
			Scenario sc;
			sc.factionIdx[0] = (int)fa;
			sc.factionIdx[1] = (int)(rng() % (unsigned)rosters.size());
			const int budget = 1500 + 500 * (int)(rng() % 5u);
			sc.army[0] = sampleSoldiers(kinds[fa], budget, rng);
			sc.army[1] = sampleSoldiers(kinds[(size_t)sc.factionIdx[1]], budget * (12 + (int)(rng() % 9u)) / 10, rng);
			const unsigned seed = rng();
			if (job++ % stride != offset)
			{
				continue;
			}
			auto tell = [&](const UnitEntry *u, int level, const char *how, int spent, const FightStats &f) {
				std::string text;
				for (const auto &[name, n] : f.pressed)
				{
					text += (text.empty() ? "" : ",") + name + ":" + std::to_string(n);
				}
				std::printf("%d\t%s\t%s\t%s\t%d\t%d\t%s\t%d\t%lld\t%lld\t%lld\t%lld\t%lld\t%d\t%s\n", i, rosters[fa].name.c_str(), rosters[(size_t)sc.factionIdx[1]].name.c_str(), u ? u->name.c_str() : "-", u ? u->cost : 0, level, how, spent,
					f.startMilli[0] / 1000, f.startMilli[1] / 1000, killed(f), lost(f), f.heroEndMilli / 1000, f.frames / 5, text.c_str());
				std::fflush(stdout);
			};
			const HeroTest plain;
			tell(nullptr, 0, "base", 0, playFight(world, rosters, sc, seed, 1, 0, maxFrames, false, &plain));
			if (onlyHero == "-") // squads alone
			{
				for (const HeroTest &how : { HeroTest{ 1, 0, "base mute" }, HeroTest{ 1, 400, "base eager" } })
				{
					tell(nullptr, 0, how.name, 0, playFight(world, rosters, sc, seed, 1, 0, maxFrames, false, &how));
				}
			}
			std::map<int, FightStats> soldiers; // by price
			for (const UnitEntry &u : rosters[fa].heroes)
			{
				if (!onlyHero.empty() && u.name != onlyHero)
				{
					continue;
				}
				Scenario more = sc;
				const std::vector<SpawnSpec> extra = sampleSoldiers(kinds[fa], u.cost, rng);
				int spent = 0;
				for (const SpawnSpec &e : extra)
				{
					spent += e.unit.cost;
				}
				more.army[0].insert(more.army[0].end(), extra.begin(), extra.end());
				tell(&u, 0, "soldiers", spent, playFight(world, rosters, more, seed, 1, 0, maxFrames, false, &plain));
				more = sc;
				more.army[0].push_back({ u, false });
				for (int level : levels)
				{
					for (const HeroTest &how : { HeroTest{ level, 0, "mute" }, HeroTest{ level, 1000, "own" }, HeroTest{ level, 400, "eager" } })
					{
						tell(&u, level, how.name, u.cost, playFight(world, rosters, more, seed, 1, 0, maxFrames, false, &how));
					}
				}
			}
		}
	}
}

} // namespace

int main(int argc, char **argv)
{
	int estimateN = 0;
	int benchN = 0;
	unsigned seedBase = 10000;
	int maxFrames = 750; // 150s max per skirmish battle
	int offset = 0;
	int stride = 1;
	bool verbose = false;
	bool dumpUnits = false;
	bool trace = false;
	bool mirror = false;
	int duels = 0; // price
	int razes = 0;
	int sieges = 0; // squads
	int worths = 0; // money
	int fights = 70;
	std::vector<int> levels; // of the heroes
	std::string onlyFaction, onlyUnit;

	for (int i = 1; i < argc; ++i)
	{
		const std::string a = argv[i];
		if (a == "--estimate" && i + 1 < argc) estimateN = std::atoi(argv[++i]);
		else if (a == "--bench" && i + 1 < argc) benchN = std::atoi(argv[++i]);
		else if (a == "--seed" && i + 1 < argc) seedBase = (unsigned)std::strtoul(argv[++i], nullptr, 10);
		else if (a == "--max-frames" && i + 1 < argc) maxFrames = std::atoi(argv[++i]);
		else if (a == "--offset" && i + 1 < argc) offset = std::atoi(argv[++i]);
		else if (a == "--stride" && i + 1 < argc) stride = std::max(1, std::atoi(argv[++i]));
		else if (a == "--verbose") verbose = true;
		else if (a == "--dump") dumpUnits = true;
		else if (a == "--trace") trace = true;
		else if (a == "--mirror") mirror = true;
		else if (a == "--duels" && i + 1 < argc) duels = std::atoi(argv[++i]);
		else if (a == "--only" && i + 1 < argc) onlyUnit = argv[++i];
		else if (a == "--raze" && i + 1 < argc) razes = std::atoi(argv[++i]);
		else if (a == "--siege" && i + 1 < argc) sieges = std::atoi(argv[++i]);
		else if (a == "--worth" && i + 1 < argc) worths = std::atoi(argv[++i]);
		else if (a == "--heroes" && i + 1 < argc)
		{
			for (const char *p = argv[++i]; *p; p += *p == ',')
			{
				levels.push_back((int)std::strtol(p, const_cast<char **>(&p), 10));
			}
		}
		else if (a == "--fights" && i + 1 < argc) fights = std::atoi(argv[++i]);
		else if (a == "--faction" && i + 1 < argc) onlyFaction = argv[++i];
	}
	if (estimateN == 0 && benchN == 0 && duels == 0 && razes == 0 && sieges == 0 && worths == 0 && levels.empty() && !dumpUnits)
	{
		std::fprintf(stderr, "Usage: openbfme_combat_arena (--estimate N | --bench N | --duels COST | --raze COST | --siege SQUADS | --worth MONEY [--fights N]) [--seed S] [--faction Name] [--max-frames F]\n");
		return 1;
	}

	const auto t0 = std::chrono::steady_clock::now();
	starttest::Shared *s = starttest::shared();
	if (!s || !s->mount || !s->mount->fs || !s->world)
	{
		std::fprintf(stderr, "Failed to load retail world: %s\n", s ? s->error.c_str() : "unset");
		return 1;
	}
	const std::vector<FactionRoster> rosters = discoverRosters(*s);
	const double loadSecs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
	std::fprintf(stderr, "[combat_arena] Loaded retail world in %.2fs (%zu playable factions)\n", loadSecs, rosters.size());
	for (const auto &r : rosters)
	{
		std::fprintf(stderr, "  %-18s units=%2zu heroes=%2zu\n", r.name.c_str(), r.units.size(), r.heroes.size());
	}

	if (dumpUnits)
	{
		Field f(*s, "FactionMen", "FactionMordor", 1, 0);
		AIKnowledge kn;
		AIActuator act(f.logic, *f.player(0), kn, [](const GameMessage &) {});
		const ThingTemplate *dummy = f.logic.things().findTemplate("GondorArcherHorde");
		const AIArsenal::Fighter archF = dummy ? AIArsenal::read(f.logic, *dummy, UpgradeMaskType{}, false) : AIArsenal::Fighter{};
		for (const auto &r : rosters)
		{
			if (!onlyFaction.empty() && r.name != onlyFaction) continue;
			std::printf("=== %s ===\n", r.name.c_str());
			auto dumpList = [&](const std::vector<UnitEntry> &list, const char *tag) {
				for (const auto &u : list)
				{
					const ThingTemplate *tt = f.logic.things().findTemplate(u.name);
					if (!tt) continue;
					Object *o = f.logic.newObject(tt, f.player(0)->getDefaultTeam(), ObjectStatusMaskType{});
					if (!o) continue;
					testutil::completeHorde(o);
					const AICombatModel::Squad sq = AICombatModel::fromOwnObject(f.logic, *f.player(0), *o);
					const long long dpsArch = dummy ? AIArsenal::weaponDamagePerFrame(f.logic, sq.fighter, archF) * 5 / 1000 : 0;
					const long long trArch = dummy ? AIArsenal::tramplePassDamage(f.logic, sq.fighter, archF) : 0;
					std::string btnStr;
					for (const auto &b : act.buttons(o->getID()))
					{
						if (b.button && b.state == ButtonState::Enabled && b.button->m_command != GUI_COMMAND_ATTACK_MOVE
							&& b.button->m_command != GUI_COMMAND_STOP && b.button->m_command != GUI_COMMAND_GUARD
							&& b.button->m_command != GUI_COMMAND_TOGGLE_STANCE)
						{
							if (!btnStr.empty()) btnStr += ",";
							btnStr += b.button->m_name + "(" + std::to_string(b.button->m_command) + ")";
						}
					}
					std::printf("  [%s] %-30s cost=%4d hp=%5d men=%2d spd=%4d rng=%3d/%3d cr=%d/%d tr=%d rev=%d hgf=%d stDmg=%d/%d/%d stTk=%d/%d/%d dps=%lld tr=%lld btns=[%s]\n",
						tag, u.name.c_str(), u.cost, sq.maxHp, sq.memberCount, sq.speed, sq.minRange, sq.range,
						sq.crusher, sq.crushable, (int)sq.canTrample, (int)sq.hasCrushRevenge, (int)sq.holdGroundFreezesMelee,
						sq.stanceDmgPm[1], sq.stanceDmgPm[2], sq.stanceDmgPm[3],
						sq.stanceTakenPm[1], sq.stanceTakenPm[2], sq.stanceTakenPm[3], dpsArch, trArch, btnStr.c_str());
				}
			};
			dumpList(r.units, "U");
			dumpList(r.heroes, "H");
		}
		return 0;
	}

	if (!levels.empty() && fights == 0) // every button of every hero at that level
	{
		Field f(*s, "FactionMen", "FactionMordor", 1, 0);
		AIKnowledge kn;
		AIActuator act(f.logic, *f.player(0), kn, [](const GameMessage &) {});
		std::vector<std::pair<const UnitEntry *, ObjectID>> all;
		for (const auto &r : rosters)
		{
			for (const UnitEntry &u : r.heroes)
			{
				Object *o = f.logic.newObject(f.logic.things().findTemplate(u.name), f.player(0)->getDefaultTeam(), ObjectStatusMaskType{});
				Coord3D pos{ 200.0f + 60.0f * (float)(all.size() % 20), 300.0f + 100.0f * (float)(all.size() / 20), 0.0f };
				o->setPosition(&pos);
				if (levels[0] > 1)
				{
					o->getExperienceTracker()->gainExpForLevel(levels[0] - 1, false);
				}
				all.emplace_back(&u, o->getID());
			}
		}
		for (int k = 0; k < 20; ++k)
		{
			NumericState::normalizeFloatingPointEnvironment();
			f.logic.runLogicFrame();
		}
		std::printf("hero\trank\tbutton\tcommand\tstate\tpower\ttype\treload\trange\toptions\thint\n");
		for (const auto &[u, id] : all)
		{
			const Object *o = f.logic.findObjectByID(id);
			for (const auto &b : act.buttons(id))
			{
				if (!b.button || b.button->m_specialPowerName.empty())
				{
					continue;
				}
				const SpecialPowerTemplate *sp = TheSpecialPowerStore->findSpecialPowerTemplate(b.button->m_specialPowerName);
				int hint = -1;
				for (const ThingTemplate::Nugget &n : o->getTemplate()->getFinalOverride()->behaviorModules().nuggets())
				{
					const auto *ai = dynamic_cast<const AISpecialPowerUpdateModuleData *>(n.data.get());
					if (ai && ai->m_commandButtonName == b.button->m_name)
					{
						hint = ai->m_specialPowerAIType;
					}
				}
				std::printf("%s\t%d\t%s\t%d\t%d\t%s\t%d\t%d\t%d\t%x\t%d\n", u->name.c_str(), o->getExperienceTracker()->getRank(), b.button->m_name.c_str(), b.button->m_command, (int)b.state, b.button->m_specialPowerName.c_str(),
					sp ? (int)sp->getSpecialPowerType() : -1, sp ? (int)sp->getReloadTime() : -1, sp ? (int)sp->m_maxCastRange : -1, (unsigned)b.button->m_options, hint);
			}
		}
		return 0;
	}

	if (!levels.empty())
	{
		playHeroes(*s, rosters, levels, fights, onlyFaction, onlyUnit, seedBase, offset, stride, maxFrames);
		return 0;
	}

	if (worths > 0)
	{
		playWorth(*s, rosters, worths, fights, onlyFaction, seedBase, offset, stride, maxFrames, mirror ? 0 : 1);
		return 0;
	}

	if (sieges > 0)
	{
		std::printf("unit\tsquads\tworth\tfortress\ttower\ttowers\tpromised left\tpromised standing\tsteps\tleft\tstanding\tseconds\n");
		int i = 0;
		for (size_t r = 0; r < rosters.size(); ++r)
		{
			for (const UnitEntry &u : rosters[r].units)
			{
				for (size_t owner = 0; owner < rosters.size(); ++owner)
				{
					for (int towers : { 0, 3 })
					{
						if ((onlyFaction.empty() || rosters[r].name == onlyFaction) && i++ % stride == offset)
						{
							playSiege(*s, rosters, (int)r, u, sieges, (int)owner, towers, seedBase, maxFrames);
						}
					}
				}
			}
		}
		return 0;
	}

	if (razes > 0)
	{
		const std::vector<std::pair<std::string, int>> targets = razeTargets(*s, rosters);
		std::printf("faction\tunit\tcost\tsquads\tbuilding\tradius\thit points\tpromised\tfirst hit after\thit points left\tseconds for all\n");
		int i = 0;
		for (size_t r = 0; r < rosters.size(); ++r)
		{
			for (const UnitEntry &u : rosters[r].units)
			{
				for (const auto &[building, owner] : targets)
				{
					const bool mine = u.cost <= razes && i++ % stride == offset;
					for (int count : { 1, 4, 12 })
					{
						if (mine)
						{
							playRaze(*s, rosters, (int)r, u, count, building, owner, seedBase, maxFrames);
						}
					}
				}
			}
		}
		return 0;
	}

	if (duels > 0)
	{
		std::vector<std::pair<int, const UnitEntry *>> all;
		for (size_t r = 0; r < rosters.size(); ++r)
		{
			for (const UnitEntry &u : rosters[r].units)
			{
				if (u.cost <= duels)
				{
					all.emplace_back((int)r, &u);
				}
			}
		}
		std::printf("faction\tunit\tcost\tenemy faction\tenemy\tenemy cost\tpredicted\tpredicted enemy\tleft\tenemy left\tseconds\tled left\tled enemy left\n");
		for (int i = offset; i < (int)(all.size() * all.size()); i += stride)
		{
			const auto &[fa, a] = all[(size_t)i / all.size()];
			const auto &[fb, b] = all[(size_t)i % all.size()];
			if (!onlyUnit.empty() && a->name != onlyUnit && b->name != onlyUnit)
			{
				continue;
			}
			Scenario sc;
			sc.factionIdx[0] = fa;
			sc.factionIdx[1] = fb;
			sc.army[0] = { { *a, false } };
			sc.army[1] = { { *b, false } };
			const FightStats plain = playFight(*s, rosters, sc, seedBase + (unsigned)i, 0, 0, maxFrames), led = playFight(*s, rosters, sc, seedBase + (unsigned)i, 1, 0, maxFrames);
			auto left = [](const FightStats &f, int side) { return (int)(f.endMilli[side] * 1000 / std::max(1LL, f.startMilli[side])); };
			std::printf("%s\t%s\t%d\t%s\t%s\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\n", rosters[(size_t)fa].name.c_str(), a->name.c_str(), a->cost, rosters[(size_t)fb].name.c_str(), b->name.c_str(), b->cost,
				plain.predicted.ownSurvivedPermille, plain.predicted.enemySurvivedPermille, left(plain, 0), left(plain, 1), plain.frames / 5, left(led, 0), left(led, 1));
			std::fflush(stdout);
		}
		return 0;
	}

	if (estimateN > 0)
	{
		const auto ts = std::chrono::steady_clock::now();
		int total = 0, correctAll = 0;
		int uneven = 0, correctUneven = 0;
		int clearPred = 0, correctClearPred = 0;

		for (int i = offset; i < estimateN; i += stride)
		{
			const unsigned seed = seedBase + (unsigned)i;
			const Scenario sc = makeScenario(rosters, seed, false, -1);
			const FightStats r = playFight(*s, rosters, sc, seed, 0, 0, maxFrames);
			const int survA = (int)(r.endMilli[0] * 1000 / std::max(1LL, r.startMilli[0]));
			const int survB = (int)(r.endMilli[1] * 1000 / std::max(1LL, r.startMilli[1]));
			if (verbose)
			{
				std::string lists[2]; // one line a fight: what was left of both sides, what the model promised, and who fought
				for (int side = 0; side < 2; ++side)
				{
					for (const auto &sp : sc.army[side])
					{
						lists[side] += (lists[side].empty() ? "" : ",") + sp.unit.name + (sp.upgraded ? "+" : "");
					}
				}
				std::fprintf(stderr, "FIGHT\t%u\t%s\t%s\t%d\t%d\t%d\t%d\t%d\t%s\t%s\n", seed, rosters[(size_t)sc.factionIdx[0]].name.c_str(), rosters[(size_t)sc.factionIdx[1]].name.c_str(), survA, survB,
					r.predicted.ownSurvivedPermille, r.predicted.enemySurvivedPermille, r.frames, lists[0].c_str(), lists[1].c_str());
			}
			if (survA == survB) continue; // exact tie
			const bool actualAWins = survA > survB;
			const bool predAWins = r.predicted.ownWins;
			++total;
			if (actualAWins == predAWins) ++correctAll;

			// Uneven fight: actual margin >= 15% of army surviving
			if (std::abs(survA - survB) >= 150)
			{
				++uneven;
				if (actualAWins == predAWins) ++correctUneven;
				else if (verbose)
				{
					std::string aList, bList;
					for (const auto &sp : sc.army[0]) aList += (aList.empty() ? "" : ",") + sp.unit.name;
					for (const auto &sp : sc.army[1]) bList += (bList.empty() ? "" : ",") + sp.unit.name;
					std::fprintf(stderr, "  MISS seed=%u layout=%d A(%s:%d [%s]) vs B(%s:%d [%s]) actual=%d/%d pred=%d/%d frames=%d\n",
						seed, sc.layout, rosters[(size_t)sc.factionIdx[0]].name.c_str(), sc.totalCost[0], aList.c_str(),
						rosters[(size_t)sc.factionIdx[1]].name.c_str(), sc.totalCost[1], bList.c_str(),
						survA, survB, r.predicted.ownSurvivedPermille, r.predicted.enemySurvivedPermille, r.frames);
				}
			}
			// Clear prediction: predicted margin >= 15%
			if (std::abs(r.predicted.ownSurvivedPermille - r.predicted.enemySurvivedPermille) >= 150)
			{
				++clearPred;
				if (actualAWins == predAWins) ++correctClearPred;
			}
		}
		const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - ts).count();
		std::printf("{\"mode\":\"estimate\",\"fights\":%d,\"decided\":%d,\"correct_all\":%d,\"acc_all\":%.4f,\"uneven\":%d,\"correct_uneven\":%d,\"acc_uneven\":%.4f,\"clear_pred\":%d,\"correct_clear\":%d,\"acc_clear_pred\":%.4f,\"seconds\":%.2f}\n",
			estimateN, total, correctAll, total > 0 ? (double)correctAll / total : 0.0,
			uneven, correctUneven, uneven > 0 ? (double)correctUneven / uneven : 0.0,
			clearPred, correctClearPred, clearPred > 0 ? (double)correctClearPred / clearPred : 0.0, secs);
		return 0;
	}

	if (benchN > 0)
	{
		int forcedIdx = -1;
		if (!onlyFaction.empty())
		{
			for (size_t i = 0; i < rosters.size(); ++i)
			{
				if (rosters[i].name == onlyFaction) forcedIdx = (int)i;
			}
			if (forcedIdx < 0)
			{
				std::fprintf(stderr, "Unknown faction: %s\n", onlyFaction.c_str());
				return 1;
			}
		}

		struct FactionAcc
		{
			int games = 0;
			int wins = 0;
			long long killedMilli = 0;
			long long lostMilli = 0;
		};
		std::map<std::string, FactionAcc> byFaction;
		FactionAcc totalAcc;
		const auto ts = std::chrono::steady_clock::now();

		for (int i = offset; i < benchN; i += stride)
		{
			const unsigned seed = seedBase + (unsigned)i;
			const int fA = forcedIdx >= 0 ? forcedIdx : (i % (int)rosters.size());
			const Scenario sc = makeScenario(rosters, seed, true, fA, mirror);

			// Swapped-seat pair: Game 1 (Tactician on A vs Attack-Move on B), Game 2 (Attack-Move on A vs Tactician on B)
			for (int seat = 0; seat < 2; ++seat)
			{
				const FightStats r = playFight(*s, rosters, sc, seed, seat == 0 ? 1 : 0, seat == 1 ? 1 : 0, maxFrames, trace);
				const int me = seat;
				const int foe = 1 - seat;
				const long long lost = std::max(0LL, r.startMilli[me] - r.endMilli[me]);
				const long long killed = std::max(0LL, r.startMilli[foe] - r.endMilli[foe]);
				const int mySurv = (int)(r.endMilli[me] * 1000 / std::max(1LL, r.startMilli[me]));
				const int foeSurv = (int)(r.endMilli[foe] * 1000 / std::max(1LL, r.startMilli[foe]));
				const bool won = mySurv > foeSurv;

				const std::string &fName = rosters[(size_t)sc.factionIdx[me]].name;
				if (verbose)
				{
					std::string mList, eList;
					for (const auto &sp : sc.army[me]) mList += (mList.empty() ? "" : ",") + sp.unit.name;
					for (const auto &sp : sc.army[foe]) eList += (eList.empty() ? "" : ",") + sp.unit.name;
					std::fprintf(stderr, "  BENCH seed=%u seat=%d layout=%d %s [%s] vs %s [%s] -> %s killed=%.0f lost=%.0f surv=%d/%d frames=%d\n",
						seed, seat, sc.layout, fName.c_str(), mList.c_str(), rosters[(size_t)sc.factionIdx[foe]].name.c_str(), eList.c_str(),
						won ? "WIN" : "LOSS", (double)killed / 1000.0, (double)lost / 1000.0, mySurv, foeSurv, r.frames);
				}
				auto &fa = byFaction[fName];
				++fa.games;
				if (won) ++fa.wins;
				fa.killedMilli += killed;
				fa.lostMilli += lost;

				++totalAcc.games;
				if (won) ++totalAcc.wins;
				totalAcc.killedMilli += killed;
				totalAcc.lostMilli += lost;
			}
		}
		const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - ts).count();
		const double overallTrade = totalAcc.lostMilli > 0 ? (double)totalAcc.killedMilli / (double)totalAcc.lostMilli : 0.0;
		std::printf("{\"mode\":\"bench\",\"pairs\":%d,\"games\":%d,\"wins\":%d,\"win_rate\":%.4f,\"killed\":%.1f,\"lost\":%.1f,\"trade\":%.4f,\"seconds\":%.2f,\"by_faction\":{",
			benchN, totalAcc.games, totalAcc.wins, totalAcc.games > 0 ? (double)totalAcc.wins / totalAcc.games : 0.0,
			(double)totalAcc.killedMilli / 1000.0, (double)totalAcc.lostMilli / 1000.0, overallTrade, secs);
		bool first = true;
		for (const auto &[fn, fa] : byFaction)
		{
			const double tr = fa.lostMilli > 0 ? (double)fa.killedMilli / (double)fa.lostMilli : 0.0;
			std::printf("%s\"%s\":{\"games\":%d,\"wins\":%d,\"win_rate\":%.4f,\"killed\":%.1f,\"lost\":%.1f,\"trade\":%.4f}",
				first ? "" : ",", fn.c_str(), fa.games, fa.wins, fa.games > 0 ? (double)fa.wins / fa.games : 0.0,
				(double)fa.killedMilli / 1000.0, (double)fa.lostMilli / 1000.0, tr);
			first = false;
		}
		std::printf("}}\n");
		return 0;
	}
	return 0;
}
