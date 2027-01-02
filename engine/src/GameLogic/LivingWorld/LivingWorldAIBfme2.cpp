// OpenBFME. GPL-3.0.
//
// The strategic AI's four planning steps in BFME2 1.06 (LivingWorldEditionRules.h aiPlansByTreasury is false); RotWK's are in the files LivingWorldAI.h
// names. The phase dispatcher, the world information, the order executors and the queries are shared.
//
// TARGET FACTS (BFME2 1.06, read from game.dat's disassembly; the public Open-BFME/BFME2-Rebuild names the classes):
//   * no money: the producer may spend the world command points still free (limit - used), the builder plans farms and barracks from the points, and
//     each step adds what it ordered to the AI's used points or limit (BFME2 0x8FB27E, 0x8FB2C1).
//   * seven AutoResolveUnitTypes and INVALID (slot 7 there, AR_INVALID here). The tallies add ArmySummary keys, as in RotWK.
//   * step 1, the producer BFME2 0x99DD3F: want[t] = max(max((int)(weight * total), 1) - tally, 0); at level > 3 the regions are selection-sorted
//     (unsigned, strict) by BFME2 0x99D8A5: 10 when an allied hero army is nearer than 3 steps, 10 more for an enemy's; per region with a spawning
//     building: at level > 2 with foreign armies 1 .. 2 regions away the counter recruit BFME2 0x99DB48, else (or when it ordered nothing) the needed
//     troops BFME2 0x99D90C. No hero recruit, no region command-point test and no limit of one hero a turn.
//   * step 2, the builder BFME2 0x99D2DA: no draw. Farms wanted: the points missing for one army per barracks, else the limit's own head room, over a
//     farm's points; barracks wanted: the free points over an average army. Barracks win a tie.
//   * step 3, the garrison mover BFME2 0x99BB50: no draw. A garrison with a hero army in reach hands its members over (BFME2 0x99B8FD, the same as RotWK's),
//     else it goes one region towards the nearest allied hero army.
//   * step 4, the army mover BFME2 0x99C93C: the capital's defence, at difficulty > 2 always the region bonus pass, then each hero army's best neighbour.
//     It scores no building spots, forts, legendary or fertile regions; an order is one region far (the next on the way, BFME2 0x9009AA).

#include "GameLogic/LivingWorld/LivingWorldAI.h"

#include "Common/NumericState.h"
#include "GameLogic/LivingWorld/LivingWorldLogic.h"
#include "GameLogic/SimMath.h"

#include <algorithm>

namespace LivingWorld
{

namespace
{
const char *const kInfoFile = "C:\\projects\\bfme2patch103\\bfme2\\Code\\GameEngine\\Source\\GameLogic\\System\\LivingWorld\\LivingWorldAISupport\\LivingWorldAIInformation.cpp"; // BFME2 0xC63B50

// BFME2's eight unit slots as the engine's types
constexpr int kSlots = 8;
constexpr int slotType(int slot)
{
	return slot < 7 ? slot : (int)AR_INVALID;
}

AIArmyOrder moveOrder(int armyId, int region)
{
	AIArmyOrder o;
	o.armyId = armyId;
	o.flag = true;
	o.region = region;
	return o;
}

bool hasOrder(const std::vector<AIArmyOrder> &orders, int armyId)
{
	return std::any_of(orders.begin(), orders.end(), [&](const AIArmyOrder &o) { return o.armyId == armyId; }); // BFME2 0x99BD85
}

// 32-bit counters as retail's (they may wrap: a barracks count from an average of 0 points is 0x80000000)
int wrapAdd(int a, int b)
{
	return (int)((std::uint32_t)a + (std::uint32_t)b);
}
} // namespace

// ---- step 1: the troop producer ----

int LivingWorldAI::commandPointsOf(const AISpawnRef &unit) const
{
	const SpawnArmy *s = spawnOf(unit);
	const PlayerArmy *pa = s && !s->playerArmy.empty() ? m_logic.stores().findPlayerArmy(s->playerArmy) : nullptr;
	return pa ? m_logic.recruitCommandPoints(*pa) : 0;
}

unsigned LivingWorldAI::regionPriorityBfme2(int player, int region) const
{
	int distance = 9999;
	closestAlliedHero(player, region, &distance);
	unsigned priority = distance < 3 ? 10u : 0u;
	priority += closestEnemyHeroDistance(player, region) < 3 ? 10u : 0u;
	return priority;
}

void LivingWorldAI::neededTroopsBfme2(PlayerAI &ai, const AIRegionInfo &ri, int budget, int *points)
{
	for (const std::vector<int> *list : { &ri.spawnOnly, &ri.spawnPlus })
	{
		for (int b : *list)
		{
			const std::string key = buildingTemplateOf(b);
			int highest = -100, best = AR_INVALID;
			for (int slot = 0; slot < kSlots; ++slot)
			{
				const int type = slotType(slot);
				if (ai.want[type] > highest && hasUnitOfType(ai, type, key)) // BFME2 0x8FF8DA
				{
					highest = ai.want[type];
					best = type;
				}
			}
			if (best == AR_INVALID || highest >= 8)
			{
				continue;
			}
			--ai.want[best]; // before the test: the want goes down even when the army does not fit
			const std::vector<AISpawnRef> &units = ai.bt.spawner(key)->byCategory[(size_t)best];
			const AISpawnRef unit = units[(size_t)this->random(0, (int)units.size() - 1, kInfoFile, 246)]; // BFME2 0x8FF910, heroes too
			const int cp = commandPointsOf(unit);
			if (cp < budget - *points)
			{
				ai.spawnOrders.push_back({ b, unit });
				*points += cp;
			}
		}
	}
}

bool LivingWorldAI::counterTroopsBfme2(PlayerAI &ai, int player, const AIRegionInfo &ri, int budget, int *points)
{
	int own[10];
	tallyAround(ri.regionId, player, true, 3, own);
	int order[kSlots];
	for (int i = 0; i < kSlots; ++i)
	{
		order[i] = slotType(i);
	}
	for (int i = 0; i < kSlots; ++i)
	{
		for (int j = i + 1; j < kSlots; ++j)
		{
			if (ai.foreignTally[order[j]] > ai.foreignTally[order[i]])
			{
				std::swap(order[i], order[j]);
			}
		}
	}
	bool ordered = false;
	for (const std::vector<int> *list : { &ri.spawnOnly, &ri.spawnPlus })
	{
		for (int b : *list)
		{
			const AIBuildingTypes::Spawner *sp = ai.bt.spawner(buildingTemplateOf(b));
			for (int type : order)
			{
				const std::vector<int> chains = sp ? fightCandidates(*sp, type) : std::vector<int>();
				if (chains.empty())
				{
					continue;
				}
				// BFME2 0x90010D and 0x90024C: two draws each, a chain and one of its armies; the first pair is thrown away
				AISpawnRef unit;
				for (const int line : { 217, 291 })
				{
					const int chain = chains[(size_t)this->random(0, (int)chains.size() - 1, kInfoFile, line)];
					std::vector<const AISpawnRef *> range;
					for (const auto &x : sp->byChain)
					{
						if (x.first == chain)
						{
							range.push_back(&x.second);
						}
					}
					unit = *range[(size_t)this->random(0, (int)range.size() - 1, kInfoFile, line + 7)];
				}
				const int kind = unitKind(unit);
				if (own[kind] > ai.foreignTally[type])
				{
					continue;
				}
				const int cp = commandPointsOf(unit);
				if (cp < budget - *points)
				{
					ai.spawnOrders.push_back({ b, unit });
					*points += cp;
					--ai.want[kind];
				}
				ordered = true; // the building is done, also when its army did not fit
				break;
			}
		}
	}
	return ordered;
}

void LivingWorldAI::producerBfme2(int player, PlayerAI &ai)
{
	const int budget = ai.limitCP - ai.usedCP;
	const int level = ai.level;
	int points = 0;
	int tally[10];
	tallyPlayerUnits(player, tally);
	int total = 0;
	for (int slot = 0; slot < kSlots; ++slot)
	{
		total += tally[slotType(slot)];
	}
	for (int slot = 0; slot < kSlots; ++slot)
	{
		const int type = slotType(slot);
		const int desired = SimMath::truncToInt32(SimMath::mulf32(ai.weight[type], (float)total));
		ai.want[type] = std::max(std::max(desired, 1) - tally[type], 0);
	}
	std::vector<int> regions = m_info.regionsOf(player);
	if (level > 3)
	{
		for (size_t i = 0; i < regions.size(); ++i)
		{
			unsigned best = regionPriorityBfme2(player, regions[i]);
			for (size_t j = i + 1; j < regions.size(); ++j)
			{
				const unsigned priority = regionPriorityBfme2(player, regions[j]);
				if (priority > best)
				{
					std::swap(regions[i], regions[j]);
					best = priority;
				}
			}
		}
	}
	for (int r : regions)
	{
		const AIRegionInfo &ri = m_info.regions[(size_t)r];
		if (ri.spawnOnly.empty() && ri.spawnPlus.empty())
		{
			continue;
		}
		const int foreign = tallyAround(r, player, false, 2, ai.foreignTally);
		if (level <= 2 || foreign == 0 || !counterTroopsBfme2(ai, player, ri, budget, &points))
		{
			neededTroopsBfme2(ai, ri, budget, &points);
		}
	}
	ai.usedCP += points;
}

// ---- step 2: the builder ----

float LivingWorldAI::farmScoreBfme2(const PlayerAI &ai, int player, int n, int region) const
{
	const float s = n > 0 ? (float)ai.wFarm : 0.0f;
	if (!(s > 0.0f))
	{
		return s;
	}
	return SimMath::mulf32(SimMath::mulf32((float)closestEnemyHeroDistance(player, region), s), 1.5f);
}

float LivingWorldAI::barracksScoreBfme2(const PlayerAI &ai, int player, int n, int region) const
{
	const float s = (float)(n > 0 ? ai.wBarracks : 0);
	if (!(s > 0.0f))
	{
		return s;
	}
	const int enemy = closestEnemyHeroDistance(player, region);
	int ally = 9999;
	closestAlliedHero(player, region, &ally);
	if (n > 3)
	{
		return SimMath::mulf32((float)(int)((std::uint32_t)n * 5u), s);
	}
	const float a = SimMath::subf32((float)enemy, 2.5f);
	const float base = SimMath::mulf32(SimMath::subf32(3.0f, SimMath::mulf32(SimMath::mulf32(a, a), 0.5f)), s);
	return SimMath::mulf32(base, SimMath::subf32(3.0f, SimMath::mulf32((float)ally, 0.5f)));
}

float LivingWorldAI::armoryScoreBfme2(const PlayerAI &ai, int player, int region) const
{
	int ally = 9999;
	closestAlliedHero(player, region, &ally);
	const float h = SimMath::mulf32((float)ally, 0.5f);
	return SimMath::mulf32(SimMath::subf32(3.0f, SimMath::mulf32(h, h)), SimMath::mulf32((float)ai.wArmory, 1.5f));
}

float LivingWorldAI::castleScoreBfme2(const PlayerAI &ai, int player, const AIRegionInfo &ri) const
{
	float s = (float)ai.wCastle;
	const float each = SimMath::subf32(1.0f, SimMath::mulf32(ai.bt.castleArmor, 0.1f));
	for (size_t i = 0; i < ri.strengthen.size(); ++i)
	{
		s = SimMath::mulf32(each, s);
	}
	const int enemy = closestEnemyHeroDistance(player, ri.regionId);
	int ally = 9999;
	closestAlliedHero(player, ri.regionId, &ally);
	if (enemy >= 6)
	{
		return SimMath::mulf32(s, 0.1f);
	}
	s = SimMath::mulf32(SimMath::mulf32((float)enemy, castleLog(enemy < 0 ? 0 : enemy)), s);
	if (s > 0.0f && ally > 0)
	{
		s = SimMath::mulf32(SimMath::addf32(SimMath::divf32(2.0f, (float)(ally + 1)), 0.5f), s);
	}
	return s;
}

float LivingWorldAI::heldCastleScoreBfme2(const PlayerAI &ai, int player, const AIRegionInfo &ri) const
{
	const int enemy = closestEnemyHeroDistance(player, ri.regionId);
	if (enemy >= 3)
	{
		return castleScoreBfme2(ai, player, ri);
	}
	float s = (float)ai.wCastle;
	const float each = SimMath::subf32(1.0f, SimMath::mulf32(ai.bt.castleArmor, 0.1f));
	for (size_t i = 1; i < ri.strengthen.size(); ++i)
	{
		s = SimMath::mulf32(each, s);
	}
	return SimMath::mulf32((float)((5 - enemy) * (5 - enemy)), s);
}

void LivingWorldAI::builderBfme2(int player, PlayerAI &ai)
{
	const AIBuildingTypes &types = ai.bt;
	ai.buildOrders.clear();
	if (types.farmCP == 0)
	{
		m_logic.log("[S-1330] the AI's faction has no building with world command points (retail divides by its amount): no building orders");
		return;
	}
	const std::vector<int> range = m_info.regionsOf(player);
	int barracks = 0;
	for (int r : range)
	{
		barracks += (int)m_info.regions[(size_t)r].spawnOnly.size();
	}
	const int used = ai.usedCP, limit = ai.limitCP;
	const int demand = SimMath::truncToInt32(SimMath::mulf32((float)barracks, types.averageArmyCP));
	int nFarm = (demand + used > limit ? demand - limit + used : ai.maxCP - limit) / types.farmCP;
	int nBarracks = SimMath::truncToInt32(SimMath::addf32(SimMath::divf32((float)(limit - demand - used), types.averageArmyCP), 0.5f));
	int added = 0; // the command points the farms of this turn's orders add to the limit
	for (int r : range)
	{
		const AIRegionInfo &ri = m_info.regions[(size_t)r];
		const RegionState &rs = m_logic.regions()[(size_t)r];
		const int finished = (int)std::count_if(rs.buildings.begin(), rs.buildings.end(), [](const Building &b) { return b.turnsLeft == 0; });
		if (ri.freePlots + finished < (int)m_logic.regionCampaign().regions[(size_t)r].buildingSpots.size())
		{
			continue; // a building under construction
		}
		const float farm = canBuild(r, types.farmKey, player) ? farmScoreBfme2(ai, player, nFarm, r) : 0.0f;
		const float spawn = canBuild(r, types.barracksKey, player) ? barracksScoreBfme2(ai, player, nBarracks, r) : 0.0f;
		const float armory = canBuild(r, types.armoryKey, player) ? armoryScoreBfme2(ai, player, r) : 0.0f;
		const float castle = canBuild(r, types.castleKey, player) ? castleScoreBfme2(ai, player, ri) : 0.0f;
		auto orderBest = [&]() {
			AIBuildOrder o;
			o.region = r;
			if (spawn >= farm && spawn >= armory && spawn >= castle)
			{
				o.buildingTemplate = types.barracksKey;
				nBarracks = wrapAdd(nBarracks, -1);
			}
			else if (farm >= armory && farm >= castle)
			{
				o.buildingTemplate = types.farmKey;
				added += types.farmCP;
				--nFarm;
			}
			else
			{
				o.buildingTemplate = armory >= castle ? types.armoryKey : types.castleKey;
			}
			ai.buildOrders.push_back(o);
		};
		if (ri.freePlots > 0 && !m_logic.constructionUnderway(r)) // BFME2 0x7F07CE
		{
			orderBest();
			continue;
		}
		// full: a building is replaced when the best new score beats the best standing one by more than half
		const float heldFarm = !ri.worldCP.empty() ? farmScoreBfme2(ai, player, nFarm + 1, r) : -1.0f;
		const float heldSpawn = !ri.spawnOnly.empty() ? barracksScoreBfme2(ai, player, wrapAdd(nBarracks, 1), r) : -1.0f;
		const float heldArmory = !ri.upgrade.empty() ? armoryScoreBfme2(ai, player, r) : -1.0f;
		const float heldCastle = !ri.strengthen.empty() ? heldCastleScoreBfme2(ai, player, ri) : -1.0f;
		const float best = std::max(std::max(std::max(castle, armory), spawn), farm);
		const float held = std::max(std::max(std::max(heldCastle, heldArmory), heldSpawn), heldFarm);
		if (!(best > SimMath::mulf32(held, 1.5f)) || !(best > 20.0f) || !(held >= 0.0f))
		{
			continue;
		}
		AIBuildOrder remove;
		remove.destroy = true;
		remove.region = r;
		if (heldSpawn >= heldFarm && heldSpawn >= heldArmory && heldSpawn >= heldCastle)
		{
			remove.buildingId = ri.spawnOnly.front();
			nBarracks = wrapAdd(nBarracks, 1);
		}
		else if (heldFarm >= heldArmory && heldFarm >= heldCastle)
		{
			remove.buildingId = ri.worldCP.front();
			added -= types.farmCP;
			++nFarm;
		}
		else
		{
			remove.buildingId = heldArmory >= heldCastle ? ri.upgrade.front() : ri.strengthen.front();
		}
		ai.buildOrders.push_back(remove);
		orderBest();
	}
	ai.limitCP += added;
}

// ---- step 3: the garrison mover ----

void LivingWorldAI::garrisonMoverBfme2(int player, PlayerAI &ai)
{
	const std::vector<AIArmyInfo> garrisons = m_info.players[(size_t)player].unnamed;
	for (const AIArmyInfo &g : garrisons)
	{
		const Army *army = m_logic.findArmy(g.armyId);
		if (!army || army->members.empty())
		{
			continue;
		}
		const std::vector<int> heroes = ownHeroesWithin(player, 1, g.region);
		if (!heroes.empty())
		{
			distributeMembers(ai, player, g, heroes);
			continue;
		}
		int distance = 9999;
		const AIArmyInfo *nearest = closestAlliedHero(player, g.region, &distance);
		const Army *hero = nearest ? m_logic.findArmy(nearest->armyId) : nullptr;
		if (!hero || !m_info.hasRow(g.region))
		{
			continue; // [INFERENCE S-1330] no allied hero army is left: retail reads through null
		}
		for (const auto &e : m_info.distances[(size_t)g.region].byDistance)
		{
			if (e.first == 1 && allied(player, m_info.regions[(size_t)e.second].ownerId) && m_info.regionDistance(hero->region, e.second) < distance)
			{
				AIArmyOrder o;
				o.armyId = g.armyId;
				o.region = e.second;
				ai.armyOrders.push_back(o);
				break;
			}
		}
	}
}

// ---- step 4: the army mover ----

int LivingWorldAI::nextRegionOnPath(int from, int to) const
{
	const int distance = m_info.dist(from, to);
	if (m_info.hasRow(from))
	{
		for (const auto &e : m_info.distances[(size_t)from].byDistance)
		{
			if (e.first == 1 && m_info.hasRow(e.second) && distance - m_info.dist(e.second, to) == 1)
			{
				return e.second;
			}
		}
	}
	return from;
}

void LivingWorldAI::defendHomeBfme2(PlayerAI &ai, int player)
{
	std::vector<int> regions;
	defeatCapitals(player, regions); // the team's own defeat conditions (BFME2 0x8FD533) name no region
	for (int r : regions)
	{
		const int enemy = closestEnemyHeroDistance(player, r);
		int distance = 9999;
		const AIArmyInfo *hero = closestAlliedHero(player, r, &distance);
		if (hero && (enemy < distance + 1 || enemy == 1))
		{
			ai.armyOrders.push_back(moveOrder(hero->armyId, nextRegionOnPath(hero->region, r)));
		}
	}
}

void LivingWorldAI::regionBonusBfme2(PlayerAI &ai, int player, int difficulty)
{
	using namespace NumericState;
	const RegionCampaign &rc = m_logic.regionCampaign();
	std::vector<int> bestRegions;
	float bestScore = 0.0f;
	for (const ConcurrentRegionBonus &b : rc.concurrentRegionBonuses)
	{
		std::vector<int> ids;
		for (const std::string &name : b.regions)
		{
			ids.push_back(rc.regionIndex(name));
		}
		unsigned held = 0;
		for (int r : ids)
		{
			const int owner = r >= 0 ? m_info.regions[(size_t)r].ownerId : -1;
			if (owner == player)
			{
				++held;
			}
			else if (allied(player, owner))
			{
				held = 0; // an ally holds a part of it: no claim (the count stops here)
				break;
			}
		}
		const unsigned count = (unsigned)ids.size();
		if (count == 0)
		{
			continue; // 0 / 0 in retail, which no comparison takes
		}
		float s = pc24Add(pc24MulD((double)b.experienceBonus, (double)ai.prefExperience), pc24MulD((double)b.defenseBonus, (double)ai.prefDefense));
		s = pc24Mul(pc24Add(s, pc24MulD((double)b.attackBonus, (double)ai.prefAttack)), 0.01f);
		s = pc24Add(s, pc24DivD((double)held, (double)count));
		if (s > bestScore && held < count)
		{
			bestScore = s;
			bestRegions = ids;
		}
	}
	int target = -1;
	size_t chosen = 0;
	float best = 0.0f;
	const std::vector<AIArmyInfo> &armies = m_info.players[(size_t)player].named;
	for (size_t i = 0; i < armies.size(); ++i)
	{
		if (hasOrder(ai.armyOrders, armies[i].armyId))
		{
			continue;
		}
		float value = 0.0f; // carried from one region to the next
		for (int r : bestRegions)
		{
			if (r < 0)
			{
				++m_info.lookupMisses; // an unknown region name (retail: a null record)
				continue;
			}
			const int owner = m_info.regions[(size_t)r].ownerId;
			if (owner != player)
			{
				const unsigned n = (unsigned)m_info.regionDistance(armies[i].region, r) * (unsigned)armies[i].units.size();
				value = pc24DivD(1.0, (double)n);
				if (owner != -1 && winTestBattle(r, 1, player, armies[i].armyId, difficulty) != 0)
				{
					value = 0.0f;
				}
			}
			if (value > best)
			{
				target = r;
				best = value;
				chosen = i;
			}
		}
	}
	if (best > 0.0f)
	{
		ai.armyOrders.push_back(moveOrder(armies[chosen].armyId, nextRegionOnPath(armies[chosen].region, target)));
	}
}

void LivingWorldAI::armyMoverBfme2(int player, PlayerAI &ai)
{
	const int difficulty = ai.level;
	defendHomeBfme2(ai, player);
	if (difficulty > 2)
	{
		regionBonusBfme2(ai, player, difficulty);
	}
	std::vector<int> targets = victoryRegions(m_logic.players()[(size_t)player].team);
	for (size_t i = 0; i < m_logic.players().size(); ++i)
	{
		if (!allied((int)i, player))
		{
			defeatCapitals((int)i, targets);
		}
	}
	const std::vector<AIArmyInfo> heroes = m_info.players[(size_t)player].named;
	for (const AIArmyInfo &rec : heroes)
	{
		if (!m_logic.findArmy(rec.armyId) || hasOrder(ai.armyOrders, rec.armyId))
		{
			continue;
		}
		const int from = rec.region;
		if (!m_info.hasRow(from))
		{
			++m_info.lookupMisses; // a hero in a disabled region (retail copies the table's end node)
			continue;
		}
		const AIRegionInfo &here = m_info.regions[(size_t)from];
		int enemyDist = 9999;
		const int enemyRegion = closestEnemyRegion(player, from, &enemyDist);
		int target = -1, targetDist = 9999;
		for (int t : targets)
		{
			const int d = m_info.regionDistance(from, t);
			if (d < targetDist && !allied(player, m_logic.regions()[(size_t)t].owner))
			{
				targetDist = d;
				target = t;
			}
		}
		int bestRegion = -1; // stay
		int bestScore = here.strategicValue + 3 * (int)here.upgrade.size();
		if (enemyHeroWithin(player, 1, from))
		{
			bestScore += 5 + 5 * (int)here.strengthen.size();
		}
		for (const auto &e : m_info.distances[(size_t)from].byDistance)
		{
			if (e.first != 1)
			{
				continue;
			}
			const int rid = e.second;
			const AIRegionInfo &r = m_info.regions[(size_t)rid];
			const int outcome = winTestBattle(rid, 1, player, rec.armyId, difficulty);
			const int nearerEnemy = m_info.regionDistance(rid, enemyRegion) < enemyDist ? 10 : 0;
			const int nearerTarget = target != -1 && m_info.regionDistance(rid, target) < targetDist ? 15 : 0;
			int score = r.strategicValue;
			if (!m_logic.regions()[(size_t)rid].enabled)
			{
				score = 0;
			}
			else if (r.ownerId == -1)
			{
				score += 10 + nearerEnemy + nearerTarget + (outcome != 2 ? 10 : 0);
			}
			else if (allied(player, r.ownerId))
			{
				score += 5 + 3 * (int)r.upgrade.size() + nearerEnemy + nearerTarget;
				if (enemyHeroWithin(player, 2, rid))
				{
					score += (outcome != 2 ? 10 : 0) + 5 * (int)r.strengthen.size();
				}
			}
			else
			{
				score += nearerTarget;
				score = outcome == 0 ? score + 40 : outcome == 1 ? score + 25 : score >= 10 ? score - 10 : 0;
			}
			if (outcome != 1)
			{
				for (const AIArmyOrder &o : ai.armyOrders)
				{
					if (o.armyId != rec.armyId && o.flag && o.region == rid)
					{
						score >>= 1; // another army goes there already
					}
				}
			}
			if (score > bestScore)
			{
				bestScore = score;
				bestRegion = rid;
			}
		}
		if (bestRegion >= 0)
		{
			ai.armyOrders.push_back(moveOrder(rec.armyId, bestRegion));
		}
	}
}

} // namespace LivingWorld
