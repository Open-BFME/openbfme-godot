// OpenBFME. GPL-3.0. See AICombatModel.h (Commander v2, phase 3; not a port).

#include "GameLogic/SkirmishAI/AICombatModel.h"

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/PlayerTemplate.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/AttributeModifiers.h"
#include "GameLogic/Economy.h"
#include "GameLogic/ExperienceLevels.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/SquishCollide.h"
#include "GameLogic/Module/StancesBehavior.h"
#include "GameLogic/Object/Contain/HordeContainBehaviorData.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/ExperienceTracker.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SkirmishAI/AIFair.h"
#include "GameLogic/SkirmishAI/ArmyValue.h"

#include <algorithm>
#include <climits>

namespace
{
int thousandths(float v)
{
	return SimMath::truncToInt32(SimMath::mulf32(v, 1000.0f));
}

// Read actual damage & armor multipliers for Battle/Aggressive/HoldGround from StanceTemplate (data-driven, works across mods)
void fillStanceModifiers(const ThingTemplate &tt, const AIArsenal::Fighter &fighter, AICombatModel::Squad &sq)
{
	sq.stanceDmgPm = { 1000, 1000, 1250, 900 };
	sq.stanceTakenPm = { 1000, 1000, 1250, 750 };
	if (!TheStanceTemplateStore || !TheAttributeModifierStore) return;

	auto findTemplateName = [](const ThingTemplate &t) -> std::string {
		for (const ThingTemplate::Nugget &n : t.getFinalOverride()->behaviorModules().nuggets())
		{
			if (const auto *sb = dynamic_cast<const StancesBehaviorModuleData *>(n.data.get()))
			{
				if (!sb->m_stanceTemplate.empty()) return sb->m_stanceTemplate;
			}
		}
		return {};
	};

	std::string stName = findTemplateName(tt);
	if (stName.empty() && !fighter.men.empty() && fighter.men[0].tmpl)
	{
		stName = findTemplateName(*fighter.men[0].tmpl);
	}
	if (stName.empty())
	{
		// Units without StancesBehavior (some monsters/summons/siege) do not gain stance buffs
		sq.stanceDmgPm = { 1000, 1000, 1000, 1000 };
		sq.stanceTakenPm = { 1000, 1000, 1000, 1000 };
		return;
	}
	const StanceTemplate *st = TheStanceTemplateStore->find(stName);
	if (!st) return;

	const StanceType slots[3] = { STANCE_BATTLE, STANCE_AGGRESSIVE, STANCE_HOLD_GROUND };
	for (int k = 0; k < 3; ++k)
	{
		const int idx = k + 1;
		int dmg = 1000;
		int armorBonus = 0;
		const std::string &modName = st->entries[(size_t)slots[k]].attributeModifier;
		if (const ModifierListTemplate *list = !modName.empty() ? TheAttributeModifierStore->find(modName) : nullptr)
		{
			for (const ModifierListTemplate::Modifier &m : list->m_modifiers)
			{
				if (m.type == ATTRIBUTE_DAMAGE_MULT)
				{
					dmg = (int)((long long)dmg * thousandths(m.value) / 1000);
				}
				else if (m.type == ATTRIBUTE_ARMOR && m.names.empty())
				{
					armorBonus += thousandths(m.value);
				}
			}
		}
		sq.stanceDmgPm[(size_t)idx] = std::clamp(dmg, 250, 3000);
		sq.stanceTakenPm[(size_t)idx] = std::clamp(1000 - armorBonus, 250, 2500);
	}
	// Check whether HoldGround switches HordeContain's MeleeBehavior to HOLD_GROUND (RW 0x98B7CC: zero soldier repositioning in melee!)
	const auto &hgMb = st->entries[(size_t)STANCE_HOLD_GROUND].meleeBehavior;
	sq.holdGroundFreezesMelee = (hgMb && hgMb->m_kind == MeleeBehaviorModuleData::HOLD_GROUND);
}

void fillCrushAndFlags(const GameLogic &logic, const ThingTemplate &tt, AICombatModel::Squad &sq)
{
	sq.maxHp = std::max(1, sq.fighter.health());
	sq.range = sq.fighter.range;
	sq.speed = sq.fighter.speed;
	sq.isRanged = sq.range >= AICombatModel::kRangedMin;
	sq.isStructure = sq.fighter.structure;
	sq.room = logic.economy().templateKindOf(tt, "COMMANDCENTER") ? AICombatModel::kRoomAtFortress : AICombatModel::kRoomAtBuilding;
	sq.isHero = logic.economy().templateKindOf(tt, "HERO");

	int totalMen = 0;
	int maxCrusher = 0;
	int minCrushable = 127;
	int bestMinRange = 0;
	bool anyNonChargeCrusher = false;
	for (const AIArsenal::Man &m : sq.fighter.men)
	{
		totalMen += std::max(0, m.count);
		if (m.crusher > maxCrusher) maxCrusher = m.crusher;
		if (m.crushable < minCrushable) minCrushable = m.crushable;
		if (m.crusher > 0 && !m.crushOnlyWhileCharging) anyNonChargeCrusher = true;
		for (const AIArsenal::Weapon &w : m.weapons)
		{
			if (w.ground && w.range >= sq.range && w.minRange > bestMinRange)
			{
				bestMinRange = w.minRange;
			}
		}
	}
	// If unit ALSO has a close-range backup weapon with minRange == 0 that hurts ground, effective minRange is 0
	if (bestMinRange > 0)
	{
		for (const AIArsenal::Man &m : sq.fighter.men)
		{
			for (const AIArsenal::Weapon &w : m.weapons)
			{
				if (w.ground && w.minRange == 0 && !w.hurts.empty())
				{
					bestMinRange = 0;
				}
			}
		}
	}
	// Note: almost every basic infantry/archer has a tiny chip CrushRevengeWeapon (~5 dmg); true anti-cav crush revenge is PIKE
	// (or computed dynamically per crusher/victim pair via AIArsenal::crushRevengeDamage in prepare())
	const bool isPike = logic.economy().templateKindOf(tt, "PIKE");
	sq.memberCount = std::max(1, totalMen);
	sq.minRange = bestMinRange;
	sq.crusher = maxCrusher;
	sq.crushable = minCrushable;
	sq.hasCrushRevenge = isPike;
	sq.canTrample = anyNonChargeCrusher && !sq.isStructure && !sq.isRanged && (sq.speed >= AICombatModel::kTrampleMinSpeed || maxCrusher >= 3);
	fillStanceModifiers(tt, sq.fighter, sq);
}

// Live DPS fraction in per mille: single-entity heroes/monsters deal 100% DPS until dead; hordes scale by discrete living soldiers!
int liveDpsPm(int hp, int maxHp, int memberCount)
{
	if (hp <= 0) return 0;
	if (memberCount <= 1) return 1000;
	const int liveMen = std::clamp((int)(((long long)hp * memberCount + maxHp - 1) / std::max(1, maxHp)), 1, memberCount);
	return liveMen * 1000 / memberCount;
}

int stepMoveDist(int speed)
{
	return std::max(0, speed * AICombatModel::kStepFrames / 100);
}

void moveToward(int &x, int &y, int tx, int ty, int stepDist)
{
	if (stepDist <= 0) return;
	const int dx = tx - x;
	const int dy = ty - y;
	const int d = AICombatModel::dist2d(x, y, tx, ty);
	if (d <= 0) return;
	if (d <= stepDist)
	{
		x = tx;
		y = ty;
		return;
	}
	x += (int)((long long)dx * stepDist / d);
	y += (int)((long long)dy * stepDist / d);
}

void moveAway(int &x, int &y, int fx, int fy, int stepDist)
{
	if (stepDist <= 0) return;
	const int dx = x - fx;
	const int dy = y - fy;
	const int d = AICombatModel::dist2d(x, y, fx, fy);
	if (d <= 0)
	{
		x += stepDist;
		return;
	}
	x += (int)((long long)dx * stepDist / d);
	y += (int)((long long)dy * stepDist / d);
}

int stanceOfObject(const Object &obj)
{
	const StancesBehavior *sb = dynamic_cast<const StancesBehavior *>(obj.findModule("StancesBehavior"));
	if (!sb) return 1;
	switch (sb->getStance())
	{
	case STANCE_AGGRESSIVE:
		return 2;
	case STANCE_HOLD_GROUND:
	case STANCE_HOLD_GROUND_MOVING:
	case STANCE_PORCUPINE:
		return 3;
	default:
		return 1;
	}
}
} // namespace

int AICombatModel::isqrt64(long long v)
{
	if (v <= 0) return 0;
	unsigned long long x = (unsigned long long)v;
	unsigned long long r = 0;
	unsigned long long bit = 1ULL << 62;
	while (bit > x) bit >>= 2;
	while (bit != 0)
	{
		if (x >= r + bit)
		{
			x -= r + bit;
			r = (r >> 1) + bit;
		}
		else
		{
			r >>= 1;
		}
		bit >>= 2;
	}
	return (int)std::min<unsigned long long>(r, (unsigned long long)INT_MAX);
}

int AICombatModel::dist2d(int x0, int y0, int x1, int y1)
{
	const long long dx = (long long)x1 - (long long)x0;
	const long long dy = (long long)y1 - (long long)y0;
	return isqrt64(dx * dx + dy * dy);
}

int AICombatModel::fromWay(int px, int py, int ax, int ay, int bx, int by)
{
	const long long dx = bx - ax, dy = by - ay, length = dx * dx + dy * dy;
	const long long along = length > 0 ? std::clamp(((px - ax) * dx + (py - ay) * dy) * 1000 / length, 0LL, 1000LL) : 0;
	return dist2d(px, py, (int)(ax + dx * along / 1000), (int)(ay + dy * along / 1000));
}

AICombatModel::Squad AICombatModel::fromOwnObject(GameLogic &logic, const Player &self, const Object &obj)
{
	Squad sq;
	sq.id = obj.getID();
	if (const Coord3D *p = obj.getPosition())
	{
		sq.x = SimMath::truncToInt32(p->x);
		sq.y = SimMath::truncToInt32(p->y);
	}
	const ThingTemplate *tt = obj.getTemplate();
	if (!tt) return sq;

	UpgradeMaskType held = obj.getUpgradeMask();
	held.orWith(self.getCompletedUpgradeMask());
	const ExperienceTracker *xp = obj.getExperienceTracker();
	const int rank = std::max(1, xp ? xp->getRank() : 1);
	const bool evil = self.getPlayerTemplate() && self.getPlayerTemplate()->m_evil;
	sq.fighter = AIArsenal::read(logic, *tt, held, evil, rank);
	fillCrushAndFlags(logic, *tt, sq);

	const ArmyValue::Strength st = ArmyValue::strengthOf(obj);
	const int pm = std::clamp(st.permille(), 0, 1000);
	sq.hp = std::max(1, (int)((long long)sq.maxHp * pm / 1000));
	sq.value = ArmyValue::milliValue(obj);
	if (sq.value <= 0)
	{
		sq.value = (long long)sq.fighter.cost * pm;
	}
	// Refresh live crusher level (handles mounted heroes like Eomer/Theoden and mounted Black Riders!)
	int liveCrusher = ObjectCrush::crusherLevel(obj);
	if (const ContainModuleInterface *c = obj.getContain())
	{
		if (const auto *members = c->getContainedItemsList())
		{
			for (const Object *m : *members)
			{
				if (m && !m->isEffectivelyDead())
				{
					liveCrusher = std::max(liveCrusher, ObjectCrush::crusherLevel(*m));
					break;
				}
			}
		}
	}
	if (liveCrusher > sq.crusher)
	{
		sq.crusher = liveCrusher;
		for (AIArsenal::Man &m : sq.fighter.men)
		{
			if (liveCrusher > m.crusher) m.crusher = liveCrusher;
		}
		sq.canTrample = !sq.isStructure && !sq.isRanged && (sq.speed >= AICombatModel::kTrampleMinSpeed || sq.crusher >= 3);
	}
	sq.stance = stanceOfObject(obj);
	return sq;
}

AICombatModel::Squad AICombatModel::fromKnownEnemy(GameLogic &logic, const Player &self, ObjectID id, const AIKnowledge::Record &rec)
{
	Squad sq;
	sq.id = id;
	sq.x = SimMath::truncToInt32(rec.position.x);
	sq.y = SimMath::truncToInt32(rec.position.y);
	if (!rec.tmpl) return sq;

	int stance = 1;
	bool evil = false;
	if (rec.owner >= 0 && rec.owner < logic.players().getPlayerCount())
	{
		const Player *op = logic.players().getNthPlayer(rec.owner);
		if (op && op->getPlayerTemplate()) evil = op->getPlayerTemplate()->m_evil;
	}
	// Strictly fog-safe: only read the live stance when the record is Visible this frame
	if (rec.state == AIKnowledge::State::Visible)
	{
		if (const Object *obj = logic.findObjectByID(id))
		{
			if (!obj->isEffectivelyDead() && AIFair::knowledgeOf(logic, self, *obj) == AIFair::Knowledge::Visible)
			{
				stance = stanceOfObject(*obj);
			}
		}
	}

	const int rank = std::max(1, rec.rank);
	sq.fighter = AIArsenal::read(logic, *rec.tmpl, rec.upgrades, evil, rank);
	fillCrushAndFlags(logic, *rec.tmpl, sq);
	sq.maxHp = rec.hitPoints > 0 ? rec.hitPoints : sq.maxHp;

	const int pm = std::clamp(rec.permille > 0 ? rec.permille : 1000, 1, 1000);
	sq.hp = std::max(1, (int)((long long)sq.maxHp * pm / 1000));
	sq.value = rec.milliValue > 0 ? rec.milliValue : (long long)sq.fighter.cost * pm;
	sq.stance = stance;
	return sq;
}

AICombatModel::Squad AICombatModel::fromTestObject(GameLogic &logic, const Object &obj)
{
	const Player *owner = obj.getControllingPlayer();
	if (owner)
	{
		return fromOwnObject(logic, *owner, obj);
	}
	Squad sq;
	sq.id = obj.getID();
	if (const Coord3D *p = obj.getPosition())
	{
		sq.x = SimMath::truncToInt32(p->x);
		sq.y = SimMath::truncToInt32(p->y);
	}
	if (const ThingTemplate *tt = obj.getTemplate())
	{
		sq.fighter = AIArsenal::read(logic, *tt, obj.getUpgradeMask(), false, 1);
		fillCrushAndFlags(logic, *tt, sq);
		const ArmyValue::Strength st = ArmyValue::strengthOf(obj);
		const int pm = std::clamp(st.permille(), 0, 1000);
		sq.hp = std::max(1, (int)((long long)sq.maxHp * pm / 1000));
		sq.value = ArmyValue::milliValue(obj);
		sq.stance = stanceOfObject(obj);
	}
	return sq;
}

AICombatModel::Engagement AICombatModel::prepare(GameLogic &logic, std::vector<Squad> own, std::vector<Squad> enemy, int retreatX, int retreatY, const AIArsenal::Tuning &tuning)
{
	Engagement eng;
	eng.own = std::move(own);
	eng.enemy = std::move(enemy);
	eng.retreatX = retreatX;
	eng.retreatY = retreatY;

	const size_t nO = eng.own.size();
	const size_t nE = eng.enemy.size();
	eng.dpsOwnToEnemy.assign(nO * nE, 0);
	eng.dpsEnemyToOwn.assign(nE * nO, 0);
	eng.canTrampleOE.assign(nO * nE, 0);
	eng.canTrampleEO.assign(nE * nO, 0);
	eng.trampleBurstOE.assign(nO * nE, 0);
	eng.trampleBurstEO.assign(nE * nO, 0);
	eng.crushRevengeEO.assign(nE * nO, 0);
	eng.crushRevengeOE.assign(nO * nE, 0);

	for (size_t i = 0; i < nO; ++i)
	{
		for (size_t j = 0; j < nE; ++j)
		{
			// Pure weapon DPS per 5-frame step (excludes trample so trample & CrushRevenge are never double-counted)
			const long long dOE = AIArsenal::weaponDamagePerFrame(logic, eng.own[i].fighter, eng.enemy[j].fighter, -1, tuning);
			const long long dEO = AIArsenal::weaponDamagePerFrame(logic, eng.enemy[j].fighter, eng.own[i].fighter, -1, tuning);
			eng.dpsOwnToEnemy[i * nE + j] = std::max(0LL, dOE * kStepFrames / 1000);
			eng.dpsEnemyToOwn[j * nO + i] = std::max(0LL, dEO * kStepFrames / 1000);

			if (eng.own[i].canTrample && eng.own[i].crusher > eng.enemy[j].crushable && !eng.enemy[j].isStructure)
			{
				const long long rev = AIArsenal::crushRevengeDamage(logic, eng.enemy[j].fighter, eng.own[i].fighter, tuning);
				const bool lethalRevenge = eng.enemy[j].hasCrushRevenge || (rev * 100 >= (long long)eng.own[i].maxHp * 18);
				eng.crushRevengeEO[j * nO + i] = rev;
				if (!lethalRevenge)
				{
					const long long burst = AIArsenal::tramplePassDamage(logic, eng.own[i].fighter, eng.enemy[j].fighter, tuning);
					if (burst > 0)
					{
						eng.canTrampleOE[i * nE + j] = 1;
						eng.trampleBurstOE[i * nE + j] = burst;
					}
				}
			}
			if (eng.enemy[j].canTrample && eng.enemy[j].crusher > eng.own[i].crushable && !eng.own[i].isStructure)
			{
				const long long rev = AIArsenal::crushRevengeDamage(logic, eng.own[i].fighter, eng.enemy[j].fighter, tuning);
				const bool lethalRevenge = eng.own[i].hasCrushRevenge || (rev * 100 >= (long long)eng.enemy[j].maxHp * 18);
				eng.crushRevengeOE[i * nE + j] = rev;
				if (!lethalRevenge)
				{
					const long long burst = AIArsenal::tramplePassDamage(logic, eng.enemy[j].fighter, eng.own[i].fighter, tuning);
					if (burst > 0)
					{
						eng.canTrampleEO[j * nO + i] = 1;
						eng.trampleBurstEO[j * nO + i] = burst;
					}
				}
			}
		}
	}
	return eng;
}

int AICombatModel::pickTarget(const Engagement &eng, size_t ownIdx, Script script, const std::vector<int> &ownHp, const std::vector<int> &enemyHp, const std::vector<int> &ownX,
	const std::vector<int> &ownY, const std::vector<int> &enemyX, const std::vector<int> &enemyY, const std::vector<int> *assignedMelee, int rangedFocusIdx, int prevTargetIdx)
{
	const size_t nO = eng.own.size();
	const size_t nE = eng.enemy.size();
	if (ownIdx >= nO || nE == 0) return -1;

	const Squad &me = eng.own[ownIdx];
	const int myX = ownX[ownIdx];
	const int myY = ownY[ownIdx];
	const int myMove = std::max(1, stepMoveDist(me.speed));

	int bestIdx = -1;
	long long bestScore = LLONG_MIN;

	if (script == Script::Screen)
	{
		// Intercept the enemy closest to any friendly ranged/siege/hero squad (pikes strongly prefer enemy cavalry!)
		int bestThreatDist = INT_MAX;
		for (size_t j = 0; j < nE; ++j)
		{
			if (enemyHp[j] <= 0 || eng.enemy[j].isStructure) continue;
			for (size_t a = 0; a < nO; ++a)
			{
				if (ownHp[a] <= 0 || a == ownIdx) continue;
				if (!eng.own[a].isRanged && !eng.own[a].isHero) continue;
				int d = dist2d(enemyX[j], enemyY[j], ownX[a], ownY[a]);
				if (eng.enemy[j].canTrample && me.hasCrushRevenge) d = d / 3;
				if (d < bestThreatDist)
				{
					bestThreatDist = d;
					bestIdx = (int)j;
				}
			}
		}
		if (bestIdx >= 0) return bestIdx;
		script = Script::FocusBest;
	}

	// Check if any valid enemy is ALREADY in weapon reach:
	//  * Ranged: never walk archers forward into enemy melee just to chase a slightly higher-value backline target.
	//  * Melee: never turn your back on an active melee opponent (giving them free flank hits!) just to chase a distant squad!
	bool anyEnemyInRange = false;
	bool anyMeleeInContact = false;
	if (script != Script::FocusNearest)
	{
		for (size_t j = 0; j < nE; ++j)
		{
			if (enemyHp[j] <= 0) continue;
			const long long dps = eng.dpsOwnToEnemy[ownIdx * nE + j];
			if (dps <= 0) continue;
			const int d = dist2d(myX, myY, enemyX[j], enemyY[j]);
			if (me.isRanged)
			{
				if (d <= me.range + 20 && (me.minRange == 0 || d >= me.minRange))
				{
					anyEnemyInRange = true;
					break;
				}
			}
			else if (script != Script::Trample && d <= me.range + 75)
			{
				anyMeleeInContact = true;
				break;
			}
		}
	}

	for (size_t j = 0; j < nE; ++j)
	{
		if (enemyHp[j] <= 0) continue;
		const long long dps = eng.dpsOwnToEnemy[ownIdx * nE + j];
		const int d = dist2d(myX, myY, enemyX[j], enemyY[j]);
		const bool insideMinRange = me.minRange > 0 && d < me.minRange;
		const int walkSteps = d > me.range ? (d - me.range + myMove - 1) / myMove : 0;

		// Effective offensive power against j (include trample burst if safe crusher)
		const long long effDps = dps + (eng.canTrampleOE[ownIdx * nE + j] ? eng.trampleBurstOE[ownIdx * nE + j] / 3 : 0);
		// Heavy penalty if we are a crusher charging straight into a lethal anti-cav pike!
		const bool lethalRevenge = eng.enemy[j].hasCrushRevenge || eng.crushRevengeEO[j * nO + ownIdx] * 100 >= (long long)me.maxHp * 18;
		const long long revengePen = (me.canTrample && lethalRevenge) ? 4 : 1;

		long long sc = 0;
		switch (script)
		{
		case Script::FocusNearest:
			sc = -d;
			if (effDps <= 0 || insideMinRange) sc -= 100000;
			// Natural battle-line spreading: on attack-move, melee hordes spawned side-by-side don't all funnel onto 1 single enemy horde
			if (!me.isRanged && assignedMelee && j < assignedMelee->size() && (*assignedMelee)[j] >= 2)
			{
				sc -= (*assignedMelee)[j] * 120;
			}
			break;
		case Script::FocusWeak:
		{
			if (effDps <= 0)
			{
				sc = -1000000 - d;
			}
			else
			{
				// Cap HP floor for hordes so 1-soldier remnants of cheap squads never pull the whole army across the battlefield
				const int effHp = eng.enemy[j].memberCount > 1 ? std::max(eng.enemy[j].maxHp / 3, enemyHp[j]) : enemyHp[j];
				const long long ttk = (long long)effHp * 10 * revengePen / std::max(1LL, effDps) + (long long)walkSteps * (me.isRanged ? 10 : 18);
				sc = -ttk - (insideMinRange ? 5000 : 0);
			}
			break;
		}
		case Script::FocusThreat:
		{
			long long threat = 0;
			for (size_t a = 0; a < nO; ++a)
			{
				if (ownHp[a] <= 0) continue;
				threat += eng.dpsEnemyToOwn[j * nO + a];
			}
			const long long liveThreat = threat * liveDpsPm(enemyHp[j], eng.enemy[j].maxHp, eng.enemy[j].memberCount) / 1000;
			sc = (effDps > 0 && !insideMinRange ? (liveThreat * 100 / (10 + walkSteps * (me.isRanged ? 3 : 6)) + effDps) / revengePen : -1000000) - d / 10;
			break;
		}
		case Script::Trample:
		{
			if (eng.canTrampleOE[ownIdx * nE + j])
			{
				const long long liveCost = std::max(50LL, eng.enemy[j].value / 1000);
				sc = 1000000 + eng.trampleBurstOE[ownIdx * nE + j] * std::min(600LL, liveCost) / (10 + walkSteps * 4) + (eng.enemy[j].isRanged ? 80000 : 0) - d;
			}
			else
			{
				const long long pen = (me.canTrample && lethalRevenge) ? -500000 : 0;
				sc = pen + dps * 10 / (10 + walkSteps * 3) - d;
			}
			break;
		}
		case Script::FocusBest:
		case Script::Kite:
		default:
		{
			if (effDps <= 0)
			{
				sc = -1000000 - d;
			}
			else if (insideMinRange)
			{
				sc = -500000 - d;
			}
			else
			{
				// Value-rate Lanchester kill priority: exact resource value destroyed per step (effDps * fullCost / maxHp).
				// Single-entity heroes/monsters keep 100% DPS until dead -> strong finish bonus (up to 3x); hordes scale DPS linearly
				// with living soldiers -> mild finish bonus (up to 1.35x), never 30x chasing 1 stray goblin!
				const long long fullCost = std::max(50LL, (long long)eng.enemy[j].fighter.cost);
				const long long maxHp = std::max(1LL, (long long)eng.enemy[j].maxHp);
				const long long valRate = std::max(1LL, effDps * fullCost * 100 / maxHp);
				long long finishPm = 1000;
				if (eng.enemy[j].memberCount <= 1)
				{
					finishPm = std::clamp(maxHp * 1000 / std::max(1, enemyHp[j]), 1000LL, 3000LL);
				}
				else
				{
					finishPm = 1000 + 350LL * (maxHp - enemyHp[j]) / maxHp;
					if (enemyHp[j] * 6 < maxHp && eng.enemy[j].value < 100000LL)
					{
						finishPm = 550; // don't pull squads away from full-strength enemies to chase 1-2 cheap stragglers
					}
				}
				const long long reachFactor = 1000 / (10 + walkSteps * (me.isRanged ? 4 : 8));
				sc = (valRate * finishPm / 1000) * reachFactor / revengePen;
			}
			break;
		}
		}

		// Coordination & stickiness modifiers (only for tactical scripts, never distorting FocusNearest baseline!)
		if (script != Script::FocusNearest && sc > -400000)
		{
			if (me.isRanged && anyEnemyInRange && d > me.range + 30)
			{
				// Strongly discourage walking archers forward toward out-of-range targets while enemies are already in range!
				sc = sc > 0 ? sc / 4 : sc * 4;
			}
			else if (!me.isRanged && anyMeleeInContact && d > me.range + 115)
			{
				// Strongly discourage melee units from turning their backs on active melee enemies to chase distant targets!
				sc = sc > 0 ? sc / 4 : sc * 4;
			}
			if (me.isRanged && rangedFocusIdx == (int)j && !insideMinRange && (!anyEnemyInRange || d <= me.range + 30))
			{
				// Strong ranged focus-fire coordination (zero body-blocking -> delete one enemy squad at a time!)
				sc = sc > 0 ? sc * 165 / 100 : sc * 60 / 100;
			}
			else if (!me.isRanged && assignedMelee && j < assignedMelee->size())
			{
				const int piled = (*assignedMelee)[j];
				// Discourage 3+ melee hordes body-blocking each other on one regular horde
				if (piled >= 2 && !eng.enemy[j].isHero && eng.enemy[j].memberCount > 1)
				{
					sc = sc > 0 ? sc / piled : sc * piled;
				}
			}
			// Target stickiness: finish killing current live target rather than switching mid-fight and resetting attack windup
			if (prevTargetIdx == (int)j && !insideMinRange && !(me.canTrample && lethalRevenge))
			{
				sc = sc > 0 ? sc * 135 / 100 : sc * 75 / 100;
			}
		}

		if (sc > bestScore)
		{
			bestScore = sc;
			bestIdx = (int)j;
		}
	}
	return bestIdx;
}

AICombatModel::Outcome AICombatModel::simulate(const Engagement &eng, const std::vector<Assignment> &ownAssign, int horizonSteps, Aftermath *after)
{
	Outcome out;
	const size_t nO = eng.own.size();
	const size_t nE = eng.enemy.size();
	if (after) *after = Aftermath{};
	if (nO == 0 && nE == 0) return out;

	std::vector<int> oHp(nO), oX(nO), oY(nO), oTrampleCd(nO, 0), oRevengeCd(nO, 0), oLastTgt(nO, -1);
	std::vector<int> eHp(nE), eX(nE), eY(nE), eTrampleCd(nE, 0), eRevengeCd(nE, 0), eLastTgt(nE, -1);
	for (size_t i = 0; i < nO; ++i)
	{
		oHp[i] = eng.own[i].hp;
		oX[i] = eng.own[i].x;
		oY[i] = eng.own[i].y;
		out.ownStartMilli += eng.own[i].value;
	}
	for (size_t j = 0; j < nE; ++j)
	{
		eHp[j] = eng.enemy[j].hp;
		eX[j] = eng.enemy[j].x;
		eY[j] = eng.enemy[j].y;
		out.enemyStartMilli += eng.enemy[j].value;
	}

	std::vector<long long> dmgToE(nE, 0);
	std::vector<long long> dmgToO(nO, 0);
	std::vector<int> meleeOnE(nE, 0);
	std::vector<int> meleeOnO(nO, 0);
	std::vector<int> roomAtE(nE, 0);
	std::vector<int> roomAtO(nO, 0);
	// per mille of this squad that finds something to hit of the building
	auto finds = [&eng](const Squad &who, const Squad &building, int &taken) -> long long {
		const int needs = roomTaken(who);
		if (!eng.crowds || !building.isStructure || needs == 0)
		{
			return 1000;
		}
		const int room = std::clamp(building.room - taken, 0, needs);
		taken += needs;
		return 1000LL * room / needs;
	};

	int step = 0;
	for (; step < horizonSteps; ++step)
	{
		bool anyO = false, anyE = false;
		for (size_t i = 0; i < nO; ++i) anyO = anyO || oHp[i] > 0;
		for (size_t j = 0; j < nE; ++j) anyE = anyE || eHp[j] > 0;
		if (!anyO || !anyE) break;
		if (after)
		{
			bool mobile = false;
			for (size_t j = 0; j < nE; ++j) mobile = mobile || (eHp[j] > 0 && !eng.enemy[j].isStructure);
			after->foesDown += mobile ? 1 : 0;
		}

		std::fill(dmgToE.begin(), dmgToE.end(), 0);
		std::fill(dmgToO.begin(), dmgToO.end(), 0);
		std::fill(meleeOnE.begin(), meleeOnE.end(), 0);
		std::fill(meleeOnO.begin(), meleeOnO.end(), 0);
		std::fill(roomAtE.begin(), roomAtE.end(), 0);
		std::fill(roomAtO.begin(), roomAtO.end(), 0);

		int rangedFocus = -1;

		// ---- Own side step ----
		for (size_t i = 0; i < nO; ++i)
		{
			if (oHp[i] <= 0) continue;
			if (oTrampleCd[i] > 0) --oTrampleCd[i];
			if (oRevengeCd[i] > 0) --oRevengeCd[i];
			const Assignment a = i < ownAssign.size() ? ownAssign[i] : Assignment{ Script::FocusBest, eng.own[i].stance };
			const Squad &me = eng.own[i];
			const int stIdx = std::clamp(a.stance, 1, 3);
			const int mv = stepMoveDist(me.speed);

			if (a.script == Script::Retreat)
			{
				moveToward(oX[i], oY[i], eng.retreatX, eng.retreatY, mv);
				continue;
			}

			// Ranged kite: only step back against slow melee threats (speed <= 1.25x ours) on a 2:1 shoot:step cadence!
			if (a.script == Script::Kite && me.isRanged)
			{
				int closeE = -1;
				int closeD = me.range * 55 / 100;
				for (size_t j = 0; j < nE; ++j)
				{
					if (eHp[j] <= 0 || eng.enemy[j].isRanged || eng.enemy[j].isStructure) continue;
					if (eng.enemy[j].speed * 100 > me.speed * 125) continue;
					const int d = dist2d(oX[i], oY[i], eX[j], eY[j]);
					if (d < closeD)
					{
						closeD = d;
						closeE = (int)j;
					}
				}
				if (closeE >= 0 && (step % 3 == 0))
				{
					moveAway(oX[i], oY[i], eX[(size_t)closeE], eY[(size_t)closeE], mv);
					continue;
				}
			}

			const int tIdx = pickTarget(eng, i, a.script, oHp, eHp, oX, oY, eX, eY, &meleeOnE, rangedFocus, oLastTgt[i]);
			if (tIdx < 0) continue;
			const size_t j = (size_t)tIdx;
			if (oLastTgt[i] != tIdx)
			{
				// Switching to a fresh target resets charge crush cooldown!
				oTrampleCd[i] = 0;
				oLastTgt[i] = tIdx;
			}
			if (me.isRanged && rangedFocus < 0) rangedFocus = tIdx;
			if (!me.isRanged) ++meleeOnE[j];

			const int d = dist2d(oX[i], oY[i], eX[j], eY[j]);
			const int foeStIdx = std::clamp(eng.enemy[j].stance, 1, 3);
			const int myLive = liveDpsPm(oHp[i], me.maxHp, me.memberCount);
			const int foeLive = liveDpsPm(eHp[j], eng.enemy[j].maxHp, eng.enemy[j].memberCount);

			if (me.minRange > 0 && d < me.minRange)
			{
				moveAway(oX[i], oY[i], eX[j], eY[j], mv);
				continue;
			}

			// Microed cavalry trample pass-through: Move::Force keeps full speed crushing every ~2s PLUS rider melee strikes!
			if (a.script == Script::Trample && eng.canTrampleOE[i * nE + j])
			{
				if (d > 65)
				{
					moveToward(oX[i], oY[i], eX[j], eY[j], mv);
				}
				else
				{
					if (oTrampleCd[i] == 0)
					{
						const long long burst = eng.trampleBurstOE[i * nE + j] * myLive / 1000 * me.stanceDmgPm[(size_t)stIdx] / 1000 * eng.enemy[j].stanceTakenPm[(size_t)foeStIdx] / 1000;
						dmgToE[j] += burst;
						if (eng.crushRevengeEO[j * nO + i] > 0)
						{
							dmgToO[i] += eng.crushRevengeEO[j * nO + i] * foeLive / 1000 * me.stanceTakenPm[(size_t)stIdx] / 1000;
						}
						oTrampleCd[i] = 2; // 2s repeat sweep through the horde
					}
					moveToward(oX[i], oY[i], eX[j] + (eX[j] - oX[i]), eY[j] + (eY[j] - oY[i]), mv);
				}
				continue;
			}

			if (d > std::max(30, me.range))
			{
				moveToward(oX[i], oY[i], eX[j], eY[j], mv);
				if (dist2d(oX[i], oY[i], eX[j], eY[j]) > std::max(30, me.range)) continue;
			}

			// Melee contact: attack-move crushers crush through non-pikes on contact (or take CrushRevenge on initial pike collision)
			if (me.canTrample && dist2d(oX[i], oY[i], eX[j], eY[j]) <= 65)
			{
				if (eng.canTrampleOE[i * nE + j] && oTrampleCd[i] == 0)
				{
					const long long burst = eng.trampleBurstOE[i * nE + j] * myLive / 1000 * me.stanceDmgPm[(size_t)stIdx] / 1000 * eng.enemy[j].stanceTakenPm[(size_t)foeStIdx] / 1000;
					dmgToE[j] += burst * 750 / 1000;
					if (eng.crushRevengeEO[j * nO + i] > 0)
					{
						dmgToO[i] += eng.crushRevengeEO[j * nO + i] * foeLive / 1000 * me.stanceTakenPm[(size_t)stIdx] / 1000;
					}
					oTrampleCd[i] = 5;
				}
				else if (!eng.canTrampleOE[i * nE + j] && eng.crushRevengeEO[j * nO + i] > 0 && oRevengeCd[i] == 0)
				{
					const long long rev = eng.crushRevengeEO[j * nO + i] * foeLive / 1000 * me.stanceTakenPm[(size_t)stIdx] / 1000;
					dmgToO[i] += rev;
					oRevengeCd[i] = 9; // attack-move stops after colliding, does not keep crushing every 4s
				}
			}

			const long long baseDps = eng.dpsOwnToEnemy[i * nE + j];
			const long long crowdPm = (!me.isRanged && meleeOnE[j] > 2 && eng.enemy[j].memberCount > 1) ? 700 : finds(me, eng.enemy[j], roomAtE[j]);
			const long long holdFreezePm = (!me.isRanged && stIdx == 3 && me.holdGroundFreezesMelee) ? 450 : 1000;
			const long long dmg = baseDps * myLive / 1000 * crowdPm / 1000 * holdFreezePm / 1000 * me.stanceDmgPm[(size_t)stIdx] / 1000 * eng.enemy[j].stanceTakenPm[(size_t)foeStIdx] / 1000;
			dmgToE[j] += dmg;
		}

		// ---- Enemy side step (attack-move / nearest enemy baseline with natural frontline spreading) ----
		for (size_t j = 0; j < nE; ++j)
		{
			if (eHp[j] <= 0) continue;
			if (eTrampleCd[j] > 0) --eTrampleCd[j];
			if (eRevengeCd[j] > 0) --eRevengeCd[j];
			const Squad &foe = eng.enemy[j];
			const int foeStIdx = std::clamp(foe.stance, 1, 3);
			const int mv = stepMoveDist(foe.speed);

			int bestO = -1;
			long long bestSc = LLONG_MIN;
			int bestD = INT_MAX;
			for (size_t i = 0; i < nO; ++i)
			{
				if (oHp[i] <= 0) continue;
				const int d = dist2d(eX[j], eY[j], oX[i], oY[i]);
				if (foe.minRange > 0 && d < foe.minRange) continue;
				long long sc = -d;
				if (!foe.isRanged && meleeOnO[i] >= 2) sc -= meleeOnO[i] * 120;
				if (sc > bestSc)
				{
					bestSc = sc;
					bestO = (int)i;
					bestD = d;
				}
			}
			if (bestO < 0) continue;
			const size_t i = (size_t)bestO;
			if (eLastTgt[j] != bestO)
			{
				eTrampleCd[j] = 0;
				eLastTgt[j] = bestO;
			}
			if (!foe.isRanged) ++meleeOnO[i];

			if (bestD > std::max(30, foe.range))
			{
				moveToward(eX[j], eY[j], oX[i], oY[i], mv);
				if (dist2d(eX[j], eY[j], oX[i], oY[i]) > std::max(30, foe.range)) continue;
			}
			const int ownStIdx = std::clamp(i < ownAssign.size() ? ownAssign[i].stance : eng.own[i].stance, 1, 3);
			const int foeLive = liveDpsPm(eHp[j], foe.maxHp, foe.memberCount);
			const int myLive = liveDpsPm(oHp[i], eng.own[i].maxHp, eng.own[i].memberCount);

			if (foe.canTrample && dist2d(eX[j], eY[j], oX[i], oY[i]) <= 65)
			{
				if (eng.canTrampleEO[j * nO + i] && eTrampleCd[j] == 0)
				{
					const long long burst = eng.trampleBurstEO[j * nO + i] * foeLive / 1000 * foe.stanceDmgPm[(size_t)foeStIdx] / 1000 * eng.own[i].stanceTakenPm[(size_t)ownStIdx] / 1000;
					dmgToO[i] += burst * 750 / 1000;
					if (eng.crushRevengeOE[i * nE + j] > 0)
					{
						dmgToE[j] += eng.crushRevengeOE[i * nE + j] * myLive / 1000 * foe.stanceTakenPm[(size_t)foeStIdx] / 1000;
					}
					eTrampleCd[j] = 5;
				}
				else if (!eng.canTrampleEO[j * nO + i] && eng.crushRevengeOE[i * nE + j] > 0 && eRevengeCd[j] == 0)
				{
					const long long rev = eng.crushRevengeOE[i * nE + j] * myLive / 1000 * foe.stanceTakenPm[(size_t)foeStIdx] / 1000;
					dmgToE[j] += rev;
					eRevengeCd[j] = 9;
				}
			}

			const long long baseDps = eng.dpsEnemyToOwn[j * nO + i];
			const long long crowdPm = (!foe.isRanged && meleeOnO[i] > 2 && eng.own[i].memberCount > 1) ? 700 : finds(foe, eng.own[i], roomAtO[i]);
			const long long dmg = baseDps * foeLive / 1000 * crowdPm / 1000 * foe.stanceDmgPm[(size_t)foeStIdx] / 1000 * eng.own[i].stanceTakenPm[(size_t)ownStIdx] / 1000;
			dmgToO[i] += dmg;
		}

		// Apply damage simultaneously
		for (size_t i = 0; i < nO; ++i) oHp[i] = std::max(0, (int)(oHp[i] - dmgToO[i]));
		for (size_t j = 0; j < nE; ++j) eHp[j] = std::max(0, (int)(eHp[j] - dmgToE[j]));
	}

	for (size_t i = 0; i < nO; ++i)
	{
		out.ownEndMilli += eng.own[i].value * oHp[i] / std::max(1, eng.own[i].hp);
	}
	for (size_t j = 0; j < nE; ++j)
	{
		out.enemyEndMilli += eng.enemy[j].value * eHp[j] / std::max(1, eng.enemy[j].hp);
	}

	const long long oStart = std::max(1LL, out.ownStartMilli);
	const long long eStart = std::max(1LL, out.enemyStartMilli);
	out.ownSurvivedPermille = (int)std::clamp(out.ownEndMilli * 1000 / oStart, 0LL, 1000LL);
	out.enemySurvivedPermille = (int)std::clamp(out.enemyEndMilli * 1000 / eStart, 0LL, 1000LL);
	out.ownWins = out.ownSurvivedPermille > out.enemySurvivedPermille;

	const long long enemyLost = std::max(0LL, out.enemyStartMilli - out.enemyEndMilli);
	const long long ownLost = std::max(0LL, out.ownStartMilli - out.ownEndMilli);
	out.ratioPermille = (int)std::clamp((enemyLost + 50000) * 1000 / std::max(50000LL, ownLost + 50000), 50LL, 20000LL);

	out.score = (enemyLost - ownLost) / 100 + (long long)(out.ownSurvivedPermille - out.enemySurvivedPermille) * 100;
	if (after)
	{
		after->ownHp = std::move(oHp);
		after->enemyHp = std::move(eHp);
		after->steps = step;
	}
	return out;
}

AICombatModel::Outcome AICombatModel::estimate(const Engagement &eng, int horizonSteps, Aftermath *after)
{
	std::vector<Assignment> base(eng.own.size());
	for (size_t i = 0; i < eng.own.size(); ++i)
	{
		base[i] = Assignment{ Script::FocusNearest, eng.own[i].stance };
	}
	return simulate(eng, base, horizonSteps, after);
}
