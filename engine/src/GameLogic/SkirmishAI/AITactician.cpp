// OpenBFME. GPL-3.0. See AITactician.h (Commander v2, phase 3; not a port).

#include "GameLogic/SkirmishAI/AITactician.h"

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/SpecialPower.h"
#include "Common/StateHash.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameClient/ControlBarCommands.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/AI/AIXfer.h"
#include "GameLogic/ActionManager.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Economy.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Module/AISpecialPowerInternal.h"
#include "GameLogic/Module/AISpecialPowerUpdate.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/Module/SpecialAbilityModules.h"
#include "GameLogic/Object/Contain/HordeContainBehaviorData.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectFilterMatch.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SkirmishAI/AIActuator.h"
#include "GameLogic/SkirmishAI/AIKnowledge.h"
#include "GameLogic/SkirmishAI/AIPortfolioSearch.h"
#include "GameLogic/SkirmishAI/ArmyValue.h"

#include <algorithm>
#include <climits>

using namespace AISpecialPowerDetail;

namespace
{
bool isOwnCombatUnit(const GameLogic &logic, const Player &self, const Object &obj)
{
	if (obj.isEffectivelyDead() || obj.getControllingPlayer() != &self || obj.getContainedBy() != nullptr)
	{
		return false;
	}
	const ThingTemplate *tt = obj.getTemplate();
	if (!tt || !obj.getPosition() || !obj.getAIUpdateInterface())
	{
		return false;
	}
	if (logic.economy().templateKindOf(*tt, "STRUCTURE") || logic.economy().templateKindOf(*tt, "DOZER") || logic.economy().templateKindOf(*tt, "HORDE_MEMBER")
		|| logic.economy().templateKindOf(*tt, "IMMOBILE") || logic.economy().templateKindOf(*tt, "UNATTACKABLE"))
	{
		return false;
	}
	return logic.economy().templateKindOf(*tt, "HORDE") || logic.economy().templateKindOf(*tt, "HERO") || logic.economy().templateKindOf(*tt, "CAN_ATTACK");
}

void clampMapCoord(const GameLogic &logic, int &x, int &y)
{
	int loX = 64, loY = 64, hiX = 3936, hiY = 3936;
	float fLoX = 0.0f, fLoY = 0.0f, fHiX = 0.0f, fHiY = 0.0f;
	bool got = false;
	if (logic.terrain())
	{
		got = logic.getActiveExtent(fHiX, fHiY);
	}
	else if (const AIWorld *ai = logic.aiWorld())
	{
		if (const PathfindTerrain *pt = ai->pathfinder().terrainView())
		{
			pt->getExtent(fLoX, fLoY, fHiX, fHiY);
			got = true;
		}
	}
	if (got)
	{
		const int x0 = SimMath::truncToInt32(fLoX);
		const int y0 = SimMath::truncToInt32(fLoY);
		const int x1 = SimMath::truncToInt32(fHiX);
		const int y1 = SimMath::truncToInt32(fHiY);
		if (x1 - x0 > 200 && y1 - y0 > 200)
		{
			loX = x0 + 64;
			loY = y0 + 64;
			hiX = x1 - 64;
			hiY = y1 - 64;
		}
	}
	x = std::clamp(x, loX, std::max(loX, hiX));
	y = std::clamp(y, loY, std::max(loY, hiY));
}

// Compute a point `ahead` world units past (tx, ty) along the vector from (sx, sy) -> (tx, ty) in pure integer math
void projectPast(int sx, int sy, int tx, int ty, int ahead, int &outX, int &outY)
{
	const int dx = tx - sx;
	const int dy = ty - sy;
	const int d = AICombatModel::dist2d(sx, sy, tx, ty);
	if (d <= 0)
	{
		outX = tx + ahead;
		outY = ty;
		return;
	}
	outX = tx + (int)((long long)dx * ahead / d);
	outY = ty + (int)((long long)dy * ahead / d);
}

// Compute a point `step` world units away from (fx, fy) starting at (sx, sy) in pure integer math
void projectAway(int sx, int sy, int fx, int fy, int step, int &outX, int &outY)
{
	const int dx = sx - fx;
	const int dy = sy - fy;
	const int d = AICombatModel::dist2d(sx, sy, fx, fy);
	if (d <= 0)
	{
		outX = sx + step;
		outY = sy;
		return;
	}
	outX = sx + (int)((long long)dx * step / d);
	outY = sy + (int)((long long)dy * step / d);
}

// Pure integer check: does point (px, py) lie within `clearance` of line segment (ax, ay)-(bx, by)?
bool pointNearSegment(int ax, int ay, int bx, int by, int px, int py, int clearance)
{
	const long long vx = (long long)bx - ax;
	const long long vy = (long long)by - ay;
	const long long wx = (long long)px - ax;
	const long long wy = (long long)py - ay;
	const long long len2 = vx * vx + vy * vy;
	if (len2 <= 0)
	{
		return wx * wx + wy * wy <= (long long)clearance * clearance;
	}
	const long long dot = wx * vx + wy * vy;
	if (dot <= 0)
	{
		return wx * wx + wy * wy <= (long long)clearance * clearance;
	}
	if (dot >= len2)
	{
		const long long dx = (long long)px - bx;
		const long long dy = (long long)py - by;
		return dx * dx + dy * dy <= (long long)clearance * clearance;
	}
	const long long cross = wx * vy - wy * vx;
	if (std::abs(cross) > 2000000000LL) return false;
	return cross * cross <= (long long)clearance * clearance * len2;
}

int specialPowerAITypeOf(const Object &unit, const std::string &buttonName)
{
	const ThingTemplate *tt = unit.getTemplate();
	if (!tt) return -1;
	for (const ThingTemplate::Nugget &n : tt->getFinalOverride()->behaviorModules().nuggets())
	{
		if (const auto *ai = dynamic_cast<const AISpecialPowerUpdateModuleData *>(n.data.get()))
		{
			if (ai->m_commandButtonName == buttonName)
			{
				return ai->m_specialPowerAIType;
			}
		}
	}
	return -1;
}

bool isToggleMountPower(const Object &unit, const std::string &spName)
{
	const ThingTemplate *tt = unit.getTemplate();
	if (!tt || spName.empty()) return false;
	for (const ThingTemplate::Nugget &n : tt->getFinalOverride()->behaviorModules().nuggets())
	{
		if (const auto *tm = dynamic_cast<const ToggleMountedSpecialAbilityUpdateModuleData *>(n.data.get()))
		{
			if (tm->m_specialPowerTemplate && tm->m_specialPowerTemplate->getName() == spName) return true;
		}
	}
	return false;
}

int specialAbilityStartRange(const Object &unit, const std::string &spName)
{
	const ThingTemplate *tt = unit.getTemplate();
	if (!tt || spName.empty()) return 0;
	for (const ThingTemplate::Nugget &n : tt->getFinalOverride()->behaviorModules().nuggets())
	{
		if (const auto *sa = dynamic_cast<const SpecialAbilityUpdateModuleData *>(n.data.get()))
		{
			if (sa->m_specialPowerTemplate && sa->m_specialPowerTemplate->getName() == spName)
			{
				if (sa->m_startAbilityRange > 1.0f && sa->m_startAbilityRange < 10000.0f)
				{
					return SimMath::truncToInt32(sa->m_startAbilityRange);
				}
			}
		}
	}
	return 0;
}
} // namespace

void AITactician::pruneDeadMemos(const GameLogic &logic, const Player &self)
{
	for (auto it = m_memos.begin(); it != m_memos.end();)
	{
		const Object *o = logic.findObjectByID(it->first);
		if (!o || o->isEffectivelyDead() || o->getControllingPlayer() != &self)
		{
			it = m_memos.erase(it);
		}
		else
		{
			++it;
		}
	}
}

bool AITactician::tryUnitAbility(const GameLogic &logic, const Player &self, const AIKnowledge &known, const Object &unit, const AICombatModel::Engagement &eng, size_t ownIdx, int targetIdx,
	AIActuator &act, OrderMemo &memo)
{
	const std::uint32_t now = logic.getFrame();
	if (now < memo.abilityFrame + 25) // throttle ability scans to once per 5s per unit
	{
		return false;
	}
	if (targetIdx < 0 || (size_t)targetIdx >= eng.enemy.size()) return false;

	const AICombatModel::Squad &me = eng.own[ownIdx];
	const AICombatModel::Squad &foe = eng.enemy[(size_t)targetIdx];
	const int dTarget = AICombatModel::dist2d(me.x, me.y, foe.x, foe.y);
	if (dTarget > std::max(480, me.range + 150)) return false;

	const std::vector<AIActuator::Button> btns = act.buttons(unit.getID());

	// A. Active Special Powers (AISpecialPowerUpdate hints first, then verified active-cooldown combat powers)
	// Strictly fog-safe: only resolve live enemy Object* when AIKnowledge confirms it is Visible this frame!
	GameLogic &mutLogic = const_cast<GameLogic &>(logic);
	const AIKnowledge::Record *foeRec = known.find(foe.id);
	const Object *foeObj = (foeRec && foeRec->state == AIKnowledge::State::Visible) ? logic.findObjectByID(foe.id) : nullptr;
	const ThingTemplate *foeTmpl = foeRec ? foeRec->tmpl : nullptr;

	for (const AIActuator::Button &b : btns)
	{
		if (!b.button || b.state != ButtonState::Enabled) continue;
		const int cmd = b.button->m_command;
		if (cmd != GUI_COMMAND_SPECIAL_POWER && cmd != GUI_COMMAND_SPECIAL_POWER_FROM_COMMAND_CENTER) continue;
		const std::uint32_t opts = b.button->m_options;
		// Never press neutral-only / ally-targeted non-combat buttons (BloodThirstySacrifice) or dismount buttons!
		const bool neutralOnly = (opts & COMMAND_OPTION_NEED_TARGET_NEUTRAL_OBJECT) != 0 && (opts & COMMAND_OPTION_NEED_TARGET_ENEMY_OBJECT) == 0;
		if (neutralOnly || (opts & (COMMAND_OPTION_NEED_TARGET_ALLY_OBJECT | COMMAND_OPTION_MOUNTED_ONLY)) != 0) continue;

		const SpecialPowerTemplate *sp = TheSpecialPowerStore ? TheSpecialPowerStore->findSpecialPowerTemplate(b.button->m_specialPowerName) : nullptr;
		// Never try to CaptureBuilding (0x1A / 0x1D) on combat enemies!
		if (sp && (sp->getSpecialPowerType() == 0x1A || sp->getSpecialPowerType() == 0x1D)) continue;

		const int startRng = specialAbilityStartRange(unit, b.button->m_specialPowerName);
		const int aiType = specialPowerAITypeOf(unit, b.button->m_name);
		AIActuator::Target tgt = AIActuator::Target::none();
		bool want = false;

		if (aiType >= 0)
		{
			switch (aiType)
			{
			case AISP_BASIC_SELF_BUFF:
			case AISP_ELENDIL:
			case AISP_GOBLINKING_BATTLEFRENZY:
			case AISP_AOE_AND_BUFF:
			case AISP_GIVEXP_AOE:
			case AISP_LEGOLAS_TRAINARCHERS:
				if (dTarget <= std::max(280, me.range + 40)) want = true;
				break;
			case AISP_SELFAOEHEALHEROS:
			case AISP_HEAL_AOE:
				if (me.hp * 100 < me.maxHp * 75) want = true;
				break;
			case AISP_ENEMY_TYPE_KILLER:
			case AISP_ENEMY_TYPE_KILLER_RANGED:
			case AISP_GANDALF_WIZARD_BLAST:
			{
				const int lim = startRng > 0 ? startRng + 20 : std::max(280, me.range + 40);
				if (!foe.isStructure && foeObj && dTarget <= lim)
				{
					want = true;
					tgt = AIActuator::Target::of(foe.id);
				}
				break;
			}
			case AISP_ENEMY_TYPE_KILLER_STRUCTURES:
				if (foe.isStructure && foeObj && dTarget <= std::max(260, me.range + 40))
				{
					want = true;
					tgt = AIActuator::Target::of(foe.id);
				}
				break;
			case AISP_RANGED_AOE_ATTACK:
			case AISP_TARGETAOE_SUMMON:
			case AISP_LEGOLAS_ARROWWIND:
			case AISP_GOBLINKING_CALLOFTHEDEEP:
			case AISP_SOUL_FREEZE:
			{
				const int lim = startRng > 0 ? startRng + 30 : std::max(380, me.range + 100);
				if (dTarget <= lim)
				{
					want = true;
					tgt = AIActuator::Target::at((float)foe.x, (float)foe.y);
				}
				break;
			}
			case AISP_CHARGE:
				if (!foe.isStructure && !foe.hasCrushRevenge && dTarget >= 90 && dTarget <= 400)
				{
					want = true;
					tgt = AIActuator::Target::at((float)foe.x, (float)foe.y);
				}
				break;
			default:
				break;
			}
		}
		else if (sp)
		{
			// Skip tree/rock grab
			if ((opts & COMMAND_OPTION_ALLOW_SHRUBBERY_TARGET) != 0 || (opts & COMMAND_OPTION_ALLOW_ROCK_TARGET) != 0) continue;

			// Mount up if unmounted hero (never dismount!)
			if ((opts & COMMAND_OPTION_UNMOUNTED_ONLY) != 0 || isToggleMountPower(unit, b.button->m_specialPowerName))
			{
				if (!unit.testModelCondition(CombatNames::modelCondition("MOUNTED")))
				{
					want = true;
				}
			}
			else
			{
				int maxCast = sp->m_maxCastRange > 1.0f ? SimMath::truncToInt32(sp->m_maxCastRange) : std::max(300, me.range + 40);
				if (startRng > 0 && startRng < maxCast) maxCast = startRng + 20;
				// Never walk a ranged squad closer than its weapon range just to cast a shorter-range ability!
				if (me.isRanged && startRng > 0 && dTarget > startRng) continue;

				if ((opts & COMMAND_OPTION_NEED_TARGET_ENEMY_OBJECT) != 0)
				{
					if (!foe.isStructure && foeObj && dTarget <= maxCast && (!sp->m_objectFilter || !foeTmpl || ObjectFilterMatch::allowsTemplate(mutLogic, *sp->m_objectFilter, *foeTmpl)))
					{
						want = true;
						tgt = AIActuator::Target::of(foe.id);
					}
				}
				else if ((opts & COMMAND_OPTION_NEED_TARGET_POS) != 0)
				{
					if (!foe.isStructure && dTarget <= maxCast)
					{
						want = true;
						tgt = AIActuator::Target::at((float)foe.x, (float)foe.y);
					}
				}
				else if ((sp->getFlags() & SPF_NEEDS_TARGET) == 0 && sp->getReloadTime() >= 50 && dTarget <= std::max(260, me.range + 40))
				{
					// Targetless active cooldown buff/roar/stomp/heal (require ReloadTime >= 10s to skip zero-cooldown toggles/passives/cloaks!)
					if (b.button->m_command != GUI_COMMAND_SPECIAL_POWER_TOGGLE && b.button->m_toggleButtonName.empty())
					{
						want = true;
					}
				}
			}
		}
		if (!want) continue;

		// Validate object-targeted abilities through the exact engine ActionManager gate before dispatching
		if (tgt.object != INVALID_ID && sp)
		{
			if (!foeObj) continue;
			if (logic.shroud() && unit.getControllingPlayer())
			{
				bool unported = false;
				if (!ActionManager::canDoSpecialPowerAtObject(const_cast<Object &>(unit), const_cast<Object *>(foeObj), CMD_FROM_PLAYER, sp, opts, true, &unported) && !unported)
				{
					continue;
				}
			}
		}

		// Try pressing with the inferred target (if button actually needs no target or place, press validates cleanly)
		AIActuator::Result r = act.press({ unit.getID() }, b.slot, tgt);
		if (r == AIActuator::Result::BadTarget && tgt.object != INVALID_ID)
		{
			r = act.press({ unit.getID() }, b.slot, AIActuator::Target::at((float)foe.x, (float)foe.y));
		}
		if (r == AIActuator::Result::BadTarget && (tgt.object != INVALID_ID || tgt.hasPlace))
		{
			r = act.press({ unit.getID() }, b.slot, AIActuator::Target::none());
		}
		if (r == AIActuator::Result::Sent)
		{
			memo.abilityFrame = now;
			(void)self;
			return true;
		}
	}
	return false;
}

void AITactician::executeSquad(const GameLogic &logic, const AIKnowledge &known, const Object &unit, const AICombatModel::Engagement &eng, size_t ownIdx,
	const AICombatModel::Assignment &assign, int targetIdx, AIActuator &act, OrderMemo &memo, std::uint32_t now)
{
	const ObjectID id = unit.getID();
	const AICombatModel::Squad &me = eng.own[ownIdx];
	const AIUpdateInterface *ai = unit.getAIUpdateInterface();
	const bool idle = !ai || ai->isIdle();

	// Never interrupt a unit that is actively unpacking/channeling a special ability (player orders abort SpecialAbilityUpdate!)
	static const int kAbilityBusy = CombatNames::status("SPECIAL_ABILITY_PACKING_UNPACKING_OR_USING");
	static const int kIgnoreAi = CombatNames::status("IGNORE_AI_COMMAND");
	if ((kAbilityBusy >= 0 && unit.testStatus((unsigned)kAbilityBusy))
		|| (kIgnoreAi >= 0 && unit.testStatus((unsigned)kIgnoreAi))
		|| (ai && (ai->isBusy() || (ai->stateMachineOrNull() && ai->stateMachineOrNull()->isBusyState())))
		|| (memo.actionKind == 0 && memo.abilityFrame > 0 && now < memo.abilityFrame + 12 && ai && ai->lastCommandSource() == CMD_FROM_AI && !idle))
	{
		return;
	}

	// Sync memo.stance from the real live StancesBehavior so formation swaps/spawns never leave stale stance assumptions
	memo.stance = me.stance;

	// 1. Stance-dancing with asymmetric hysteresis: switching TO HoldGround when taking fire is fast (10 frames = 2s)
	// so focused tanks immediately gain -50%/-25% damage taken; switching OUT of HoldGround requires 25 frames (5s) so volleys never thrash!
	bool stanceChanged = false;
	if (assign.stance != memo.stance)
	{
		const bool urgentStance = memo.actionKind == 0 || assign.script == AICombatModel::Script::Retreat
			|| (assign.script == AICombatModel::Script::Trample && assign.stance == 2)
			|| (me.hasCrushRevenge && assign.stance == 3);
		const std::uint32_t cooldown = (assign.stance == 3 && me.underFire) ? 10u : 25u;
		if (urgentStance || now >= memo.stanceFrame + cooldown)
		{
			if (act.setStance({ id }, assign.stance) == AIActuator::Result::Sent)
			{
				memo.stance = assign.stance;
				memo.stanceFrame = now;
				stanceChanged = true;
			}
		}
	}

	// 2. Active combat abilities & formations (heroes & unit specials)
	if (tryUnitAbility(logic, *unit.getControllingPlayer(), known, unit, eng, ownIdx, targetIdx, act, memo))
	{
		// Clear actionKind/target so we immediately resume attacking/trampling once the ability finishes!
		memo.actionKind = 0;
		memo.target = INVALID_ID;
		memo.frame = now;
		return;
	}

	// 3. Retreat script: pull wounded hero / expensive monster / battered ranged back toward friendly rear anchor
	if (assign.script == AICombatModel::Script::Retreat)
	{
		int rx = eng.retreatX;
		int ry = eng.retreatY;
		clampMapCoord(logic, rx, ry);
		if (stanceChanged || idle || memo.actionKind != 4 || AICombatModel::dist2d(memo.dstX, memo.dstY, rx, ry) > 120 || now >= memo.frame + 15)
		{
			act.move({ id }, (float)rx, (float)ry, AIActuator::Move::Force);
			memo.script = (int)assign.script;
			memo.actionKind = 4;
			memo.target = INVALID_ID;
			memo.dstX = rx;
			memo.dstY = ry;
			memo.frame = now;
		}
		return;
	}

	if (targetIdx < 0 || (size_t)targetIdx >= eng.enemy.size()) return;
	const AICombatModel::Squad &foe = eng.enemy[(size_t)targetIdx];

	// 4. Siege minimum-range protection: if an artillery unit's target is inside minRange AND allies remain to screen, step back!
	if (me.minRange > 0 && eng.own.size() > 1)
	{
		const int dFoe = AICombatModel::dist2d(me.x, me.y, foe.x, foe.y);
		if (dFoe < me.minRange + 15)
		{
			int bx = me.x, by = me.y;
			projectAway(me.x, me.y, foe.x, foe.y, me.minRange + 80 - dFoe, bx, by);
			clampMapCoord(logic, bx, by);
			if (stanceChanged || idle || memo.actionKind != 2 || now >= memo.frame + 10)
			{
				act.move({ id }, (float)bx, (float)by, AIActuator::Move::Normal);
				memo.script = (int)assign.script;
				memo.actionKind = 2;
				memo.target = INVALID_ID;
				memo.dstX = bx;
				memo.dstY = by;
				memo.frame = now;
			}
			return;
		}
	}

	// 5. Ranged Stutter-Step Kiting: ONLY vs slow melee (speed <= 1.25x ours)! Shoot for >=12 frames (~2.4s = guaranteed full volley)
	// before stepping back 6 frames (~1.2s) toward our retreat anchor. Never kite fast cavalry (you'd just turn your back and get trampled!).
	if (assign.script == AICombatModel::Script::Kite && me.isRanged)
	{
		int closeIdx = -1;
		int closeDist = me.range * 55 / 100;
		for (size_t j = 0; j < eng.enemy.size(); ++j)
		{
			const AICombatModel::Squad &e = eng.enemy[j];
			if (e.hp <= 0 || e.isRanged || e.isStructure) continue;
			if (e.speed * 100 > me.speed * 125) continue;
			const int d = AICombatModel::dist2d(me.x, me.y, e.x, e.y);
			if (d < closeDist)
			{
				closeDist = d;
				closeIdx = (int)j;
			}
		}
		if (closeIdx >= 0)
		{
			const AICombatModel::Squad &threat = eng.enemy[(size_t)closeIdx];
			const bool doneShooting = memo.kitePhase == 0 && memo.actionKind == 1 && now >= memo.frame + 12 && closeDist < me.range * 50 / 100;
			const bool stillStepping = memo.kitePhase == 1 && now < memo.frame + 6;
			if (doneShooting || stillStepping)
			{
				int ax = me.x, ay = me.y;
				projectAway(me.x, me.y, threat.x, threat.y, 170, ax, ay);
				int kx = (ax * 65 + eng.retreatX * 35) / 100;
				int ky = (ay * 65 + eng.retreatY * 35) / 100;
				if (AICombatModel::dist2d(me.x, me.y, kx, ky) < 90)
				{
					kx = ax;
					ky = ay;
				}
				clampMapCoord(logic, kx, ky);
				if (stanceChanged || idle || memo.kitePhase != 1 || memo.actionKind != 2)
				{
					act.move({ id }, (float)kx, (float)ky, AIActuator::Move::Normal);
					memo.script = (int)assign.script;
					memo.actionKind = 2;
					memo.target = INVALID_ID;
					memo.dstX = kx;
					memo.dstY = ky;
					memo.kitePhase = 1;
					memo.frame = now;
				}
				return;
			}
			if (memo.kitePhase == 1)
			{
				memo.kitePhase = 0;
			}
		}
		else
		{
			memo.kitePhase = 0;
		}
	}

	// 6. Cavalry Trample script: fast crusher sweeps THROUGH crushable non-pike target using Move::Force!
	// If a CrushRevenge pike blocks the path, flank perpendicular around the pike instead of charging straight into it!
	if (assign.script == AICombatModel::Script::Trample && eng.canTrampleOE[ownIdx * eng.enemy.size() + (size_t)targetIdx])
	{
		const int dFoe = AICombatModel::dist2d(me.x, me.y, foe.x, foe.y);
		int blockPike = -1;
		for (size_t j = 0; j < eng.enemy.size(); ++j)
		{
			if (eng.enemy[j].hp <= 0 || !eng.enemy[j].hasCrushRevenge) continue;
			if (pointNearSegment(me.x, me.y, foe.x, foe.y, eng.enemy[j].x, eng.enemy[j].y, 100)
				|| AICombatModel::dist2d(foe.x, foe.y, eng.enemy[j].x, eng.enemy[j].y) < 85)
			{
				blockPike = (int)j;
				break;
			}
		}
		if (blockPike < 0)
		{
			int px = foe.x, py = foe.y;
			const int past = dFoe > 90 ? 150 : 170;
			projectPast(me.x, me.y, foe.x, foe.y, past, px, py);
			clampMapCoord(logic, px, py);
			const bool nearDst = AICombatModel::dist2d(me.x, me.y, memo.dstX, memo.dstY) < 85;
			if (stanceChanged || idle || memo.actionKind != 3 || memo.target != foe.id || nearDst || now >= memo.frame + 8)
			{
				act.move({ id }, (float)px, (float)py, AIActuator::Move::Force);
				memo.script = (int)assign.script;
				memo.actionKind = 3;
				memo.target = foe.id;
				memo.dstX = px;
				memo.dstY = py;
				memo.frame = now;
			}
			return;
		}
		else if (dFoe > 110)
		{
			const AICombatModel::Squad &pk = eng.enemy[(size_t)blockPike];
			const int dx = pk.x - me.x;
			const int dy = pk.y - me.y;
			const int d = std::max(1, AICombatModel::dist2d(me.x, me.y, pk.x, pk.y));
			const long long sideCross = (long long)(foe.x - me.x) * dy - (long long)(foe.y - me.y) * dx;
			const int sign = sideCross >= 0 ? 1 : -1;
			int fx = pk.x + sign * (int)((long long)dy * 190 / d);
			int fy = pk.y - sign * (int)((long long)dx * 190 / d);
			clampMapCoord(logic, fx, fy);
			if (stanceChanged || idle || memo.actionKind != 3 || now >= memo.frame + 8)
			{
				act.move({ id }, (float)fx, (float)fy, AIActuator::Move::Normal);
				memo.script = (int)assign.script;
				memo.actionKind = 3;
				memo.target = foe.id;
				memo.dstX = fx;
				memo.dstY = fy;
				memo.frame = now;
			}
			return;
		}
	}

	// 7. Standard combat focus attack (FocusBest / FocusWeak / FocusThreat / FocusNearest / Screen / Kite-shoot):
	// Deduplicate by (actionKind == 1 && target == foe.id) so changing script labels NEVER cancels an in-progress attack windup!
	if (!stanceChanged && !idle && memo.actionKind == 1 && memo.target == foe.id)
	{
		memo.script = (int)assign.script;
		return;
	}
	const AIActuator::Result r = act.attack({ id }, foe.id);
	if (r != AIActuator::Result::Sent)
	{
		if (act.move({ id }, (float)foe.x, (float)foe.y, AIActuator::Move::Attack) != AIActuator::Result::Sent)
		{
			act.move({ id }, (float)foe.x, (float)foe.y, AIActuator::Move::Normal);
		}
	}
	memo.script = (int)assign.script;
	memo.actionKind = 1;
	memo.target = foe.id;
	memo.dstX = foe.x;
	memo.dstY = foe.y;
	memo.frame = now;
}

void AITactician::updateRallyPoints(const GameLogic &logic, const Player &self, AIActuator &act, int rallyX, int rallyY, std::uint32_t now)
{
	if (now < m_lastRallyFrame + 75 && AICombatModel::dist2d(m_lastRallyX, m_lastRallyY, rallyX, rallyY) < 250)
	{
		return;
	}
	clampMapCoord(logic, rallyX, rallyY);
	bool anySent = false;
	for (const Object *o = logic.getFirstObject(); o; o = o->getNextObject())
	{
		if (o->isEffectivelyDead() || o->getControllingPlayer() != &self || o->isUnderConstruction()) continue;
		const ProductionUpdateInterface *pu = o->getProductionUpdate();
		if (!pu || pu->isFactoryDisabled()) continue;
		if (act.rally(o->getID(), (float)rallyX, (float)rallyY) == AIActuator::Result::Sent)
		{
			anySent = true;
		}
	}
	if (anySent)
	{
		m_lastRallyFrame = now;
		m_lastRallyX = rallyX;
		m_lastRallyY = rallyY;
	}
}

// a squad that lost strength since the last look is under fire, and for three seconds after
bool AITactician::feelsFire(const Object &unit, std::uint32_t now)
{
	const int curPm = std::clamp(ArmyValue::strengthOf(unit).permille(), 0, 1000);
	OrderMemo &memo = m_memos[unit.getID()];
	if (memo.actionKind != 0 && curPm < memo.lastHpPm)
	{
		memo.lastHitFrame = now;
	}
	memo.lastHpPm = curPm;
	return memo.lastHitFrame > 0 && now <= memo.lastHitFrame + 15;
}

// one group against the enemies around it: the search picks every squad's script, the squads carry them out
void AITactician::fightOut(const GameLogic &logic, const AIKnowledge &known, const std::vector<const Object *> &objs, std::vector<AICombatModel::Squad> squads,
	std::vector<AICombatModel::Squad> enemies, int retreatX, int retreatY, AIActuator &act, std::uint32_t now)
{
	const AICombatModel::Engagement eng = AICombatModel::prepare(const_cast<GameLogic &>(logic), std::move(squads), std::move(enemies), retreatX, retreatY);
	const AIPortfolioSearch::Plan plan = AIPortfolioSearch::search(eng);

	// Prepare live coordinate/HP vectors + ranged focus / melee congestion trackers for target selection
	std::vector<int> oHp(eng.own.size()), oX(eng.own.size()), oY(eng.own.size());
	std::vector<int> eHp(eng.enemy.size()), eX(eng.enemy.size()), eY(eng.enemy.size());
	for (size_t i = 0; i < eng.own.size(); ++i) { oHp[i] = eng.own[i].hp; oX[i] = eng.own[i].x; oY[i] = eng.own[i].y; }
	for (size_t j = 0; j < eng.enemy.size(); ++j) { eHp[j] = eng.enemy[j].hp; eX[j] = eng.enemy[j].x; eY[j] = eng.enemy[j].y; }

	// Compute unified primary ranged focus target: strongly prefer enemies ALREADY within weapon range of our ranged squads!
	int rangedFocusIdx = -1;
	{
		long long bestFocusSc = LLONG_MIN;
		for (int pass = 0; pass < 2 && rangedFocusIdx < 0; ++pass)
		{
			const int pad = pass == 0 ? 30 : 220;
			for (size_t j = 0; j < eng.enemy.size(); ++j)
			{
				if (eHp[j] <= 0) continue;
				long long totalRangedDps = 0;
				int inReach = 0;
				for (size_t i = 0; i < eng.own.size(); ++i)
				{
					if (!eng.own[i].isRanged) continue;
					const int d = AICombatModel::dist2d(oX[i], oY[i], eX[j], eY[j]);
					if (eng.own[i].minRange > 0 && d < eng.own[i].minRange) continue;
					const long long dps = eng.dpsOwnToEnemy[i * eng.enemy.size() + j];
					if (d <= eng.own[i].range + pad)
					{
						totalRangedDps += dps;
						++inReach;
					}
				}
				if (inReach == 0 || totalRangedDps <= 0) continue;
				// Value-rate Lanchester priority: exact gold/sec destroyed, with strong finish bonus on single-entity heroes/monsters
				// and mild finish bonus on hordes (never pulling archers onto 1-model cheap stragglers!)
				const long long fullCost = std::max(50LL, (long long)eng.enemy[j].fighter.cost);
				const long long maxHp = std::max(1LL, (long long)eng.enemy[j].maxHp);
				const long long valRate = std::max(1LL, totalRangedDps * fullCost * 100 / maxHp);
				long long finishPm = 1000;
				if (eng.enemy[j].memberCount <= 1)
				{
					finishPm = std::clamp(maxHp * 1000 / std::max(1, eHp[j]), 1000LL, 3000LL);
				}
				else
				{
					finishPm = 1000 + 350LL * (maxHp - eHp[j]) / maxHp;
					if (eHp[j] * 6 < maxHp && eng.enemy[j].value < 100000LL) finishPm = 550;
				}
				const long long sc = valRate * finishPm / 1000;
				if (sc > bestFocusSc)
				{
					bestFocusSc = sc;
					rangedFocusIdx = (int)j;
				}
			}
		}
	}

	std::vector<int> assignedMelee(eng.enemy.size(), 0);
	for (size_t i = 0; i < eng.own.size(); ++i)
	{
		const Object &unit = *objs[i];
		const AICombatModel::Assignment &a = plan.assignments[i];
		OrderMemo &memo = m_memos[unit.getID()];
		int prevTgtIdx = -1;
		if (memo.target != INVALID_ID)
		{
			for (size_t j = 0; j < eng.enemy.size(); ++j)
			{
				if (eng.enemy[j].id == memo.target)
				{
					prevTgtIdx = (int)j;
					break;
				}
			}
		}
		const int tgtIdx = a.script == AICombatModel::Script::Retreat
			? -1
			: AICombatModel::pickTarget(eng, i, a.script, oHp, eHp, oX, oY, eX, eY, &assignedMelee, rangedFocusIdx, prevTgtIdx);
		if (tgtIdx >= 0 && (size_t)tgtIdx < eng.enemy.size() && !eng.own[i].isRanged)
		{
			++assignedMelee[(size_t)tgtIdx];
		}
		executeSquad(logic, known, unit, eng, i, a, tgtIdx, act, memo, now);
	}
}

void AITactician::think(const GameLogic &logic, const Player &self, const AIKnowledge &known, AIActuator &act, bool marchWhenClear)
{
	const std::uint32_t now = logic.getFrame();
	if (now % kTickPeriod != 0)
	{
		return;
	}

	pruneDeadMemos(logic, self);

	// 1. Collect own combat squads (deterministic ObjectID order) & locate home/retreat anchor
	std::vector<const Object *> ownObjs;
	int homeX = 0, homeY = 0;
	long long homeCost = -1;
	bool hasHome = false;
	for (const Object *o = logic.getFirstObject(); o; o = o->getNextObject())
	{
		if (o->isEffectivelyDead() || o->getControllingPlayer() != &self || !o->getPosition()) continue;
		if (o->getTemplate() && logic.economy().templateKindOf(*o->getTemplate(), "STRUCTURE"))
		{
			const long long mv = ArmyValue::milliValue(*o);
			if (!hasHome || mv > homeCost)
			{
				hasHome = true;
				homeCost = mv;
				homeX = SimMath::truncToInt32(o->getPosition()->x);
				homeY = SimMath::truncToInt32(o->getPosition()->y);
			}
			continue;
		}
		if (isOwnCombatUnit(logic, self, *o))
		{
			ownObjs.push_back(o);
		}
	}
	if (ownObjs.empty())
	{
		return;
	}
	std::sort(ownObjs.begin(), ownObjs.end(), [](const Object *a, const Object *b) { return a->getID() < b->getID(); });

	// Determine retreat anchor: explicit override > Fortress/dear building > centroid of own army
	int retreatX = homeX, retreatY = homeY;
	if (m_hasAnchorOverride)
	{
		retreatX = m_anchorX;
		retreatY = m_anchorY;
	}
	else if (!hasHome)
	{
		long long sx = 0, sy = 0;
		for (const Object *o : ownObjs)
		{
			sx += SimMath::truncToInt32(o->getPosition()->x);
			sy += SimMath::truncToInt32(o->getPosition()->y);
		}
		retreatX = (int)(sx / (long long)ownObjs.size());
		retreatY = (int)(sy / (long long)ownObjs.size());
	}

	// 2. Collect strictly fog-limited enemies from AIKnowledge (Visible enemies + recently Lost units < 25s old + Remembered enemy buildings)
	// Exclude pickups and allied/neutral non-hostile buildings unless enemy player owns them!
	GameLogic &mutLogic = const_cast<GameLogic &>(logic);
	std::vector<AICombatModel::Squad> allEnemies;
	for (const auto &[eid, rec] : known.records())
	{
		if (!rec.tmpl || rec.kind == AIKnowledge::Kind::Pickup) continue;
		if (logic.economy().templateKindOf(*rec.tmpl, "HORDE_MEMBER") || logic.economy().templateKindOf(*rec.tmpl, "UNATTACKABLE")) continue;
		if (rec.owner < 0 || rec.owner >= logic.players().getPlayerCount()) continue;
		const Player *op = logic.players().getNthPlayer(rec.owner);
		if (!op || self.getRelationship(op->getDefaultTeam()) != ENEMIES) continue;
		if (rec.state == AIKnowledge::State::Lost)
		{
			if (rec.placeEmpty || now > rec.lastSeen + 125) continue; // stale lost unit (>25s)
		}
		allEnemies.push_back(AICombatModel::fromKnownEnemy(mutLogic, self, eid, rec));
	}

	// Build Squad structs for own units once & update reactive own-unit HP-drop telemetry (`underFire`)
	std::vector<AICombatModel::Squad> ownSquads;
	ownSquads.reserve(ownObjs.size());
	for (const Object *o : ownObjs)
	{
		AICombatModel::Squad sq = AICombatModel::fromOwnObject(mutLogic, self, *o);
		sq.underFire = feelsFire(*o, now);
		ownSquads.push_back(std::move(sq));
	}

	// 3. Cluster own squads into tactical army groups (connected components within kGroupRadius)
	const size_t nO = ownSquads.size();
	std::vector<int> groupOf(nO, -1);
	int numGroups = 0;
	for (size_t i = 0; i < nO; ++i)
	{
		if (groupOf[i] >= 0) continue;
		const int g = numGroups++;
		std::vector<size_t> q = { i };
		groupOf[i] = g;
		for (size_t qi = 0; qi < q.size(); ++qi)
		{
			const size_t u = q[qi];
			for (size_t v = 0; v < nO; ++v)
			{
				if (groupOf[v] >= 0) continue;
				if (AICombatModel::dist2d(ownSquads[u].x, ownSquads[u].y, ownSquads[v].x, ownSquads[v].y) <= kGroupRadius)
				{
					groupOf[v] = g;
					q.push_back(v);
				}
			}
		}
	}

	// Track largest army group's centroid for production rally points
	size_t biggestGroupSize = 0;
	int rallyX = retreatX, rallyY = retreatY;

	// 4. For each army group: run Portfolio Greedy Search if enemies are within kEngageRadius, else regroup/advance!
	for (int g = 0; g < numGroups; ++g)
	{
		std::vector<size_t> members;
		long long cx = 0, cy = 0;
		for (size_t i = 0; i < nO; ++i)
		{
			if (groupOf[i] == g)
			{
				members.push_back(i);
				cx += ownSquads[i].x;
				cy += ownSquads[i].y;
			}
		}
		if (members.empty()) continue;
		const int gX = (int)(cx / (long long)members.size());
		const int gY = (int)(cy / (long long)members.size());
		if (members.size() > biggestGroupSize)
		{
			biggestGroupSize = members.size();
			rallyX = gX;
			rallyY = gY;
		}

		// Gather enemies within kEngageRadius of any member of this group
		std::vector<AICombatModel::Squad> localEnemies;
		for (const AICombatModel::Squad &e : allEnemies)
		{
			bool near = false;
			for (size_t idx : members)
			{
				if (AICombatModel::dist2d(ownSquads[idx].x, ownSquads[idx].y, e.x, e.y) <= kEngageRadius)
				{
					near = true;
					break;
				}
			}
			if (near) localEnemies.push_back(e);
		}

		if (!localEnemies.empty())
		{
			std::vector<AICombatModel::Squad> groupSquads;
			groupSquads.reserve(members.size());
			for (size_t idx : members) groupSquads.push_back(ownSquads[idx]);

			// Retreat point for this group: step behind group toward home/retreat anchor
			int gRetX = retreatX, gRetY = retreatY;
			if (AICombatModel::dist2d(gX, gY, retreatX, retreatY) < 250)
			{
				// Compute enemy centroid and step away from it by 450 units
				long long ex = 0, ey = 0;
				for (const auto &e : localEnemies) { ex += e.x; ey += e.y; }
				projectAway(gX, gY, (int)(ex / (long long)localEnemies.size()), (int)(ey / (long long)localEnemies.size()), 450, gRetX, gRetY);
				clampMapCoord(logic, gRetX, gRetY);
			}

			std::vector<const Object *> groupObjs;
			groupObjs.reserve(members.size());
			for (size_t idx : members) groupObjs.push_back(ownObjs[idx]);
			fightOut(logic, known, groupObjs, std::move(groupSquads), std::move(localEnemies), gRetX, gRetY, act, now);
		}
		else if (marchWhenClear && !allEnemies.empty())
		{
			// No local fight right now: find nearest known enemy (or enemy building threatening home) and advance cohesively
			int bestE = -1;
			int bestScore = INT_MAX;
			for (size_t j = 0; j < allEnemies.size(); ++j)
			{
				// Strongly prioritize enemies attacking near our home base!
				const int dHome = hasHome ? AICombatModel::dist2d(allEnemies[j].x, allEnemies[j].y, homeX, homeY) : 10000;
				const int dGroup = AICombatModel::dist2d(allEnemies[j].x, allEnemies[j].y, gX, gY);
				const int sc = (dHome < 900 && !allEnemies[j].isStructure) ? dHome / 4 : dGroup;
				if (sc < bestScore)
				{
					bestScore = sc;
					bestE = (int)j;
				}
			}
			if (bestE >= 0)
			{
				const int tx = allEnemies[(size_t)bestE].x;
				const int ty = allEnemies[(size_t)bestE].y;
				for (size_t idx : members)
				{
					const Object &unit = *ownObjs[idx];
					OrderMemo &memo = m_memos[unit.getID()];
					const AIUpdateInterface *ai = unit.getAIUpdateInterface();
					const bool idle = !ai || ai->isIdle();
					if (!idle && memo.target == INVALID_ID && AICombatModel::dist2d(memo.dstX, memo.dstY, tx, ty) < 180 && now < memo.frame + 30)
					{
						continue;
					}
					if (act.move({ unit.getID() }, (float)tx, (float)ty, AIActuator::Move::Attack) != AIActuator::Result::Sent)
					{
						act.move({ unit.getID() }, (float)tx, (float)ty, AIActuator::Move::Normal);
					}
					memo.script = (int)AICombatModel::Script::FocusNearest;
					memo.actionKind = 5;
					memo.target = INVALID_ID;
					memo.dstX = tx;
					memo.dstY = ty;
					memo.frame = now;
				}
			}
		}
	}

	if (hasHome)
	{
		updateRallyPoints(logic, self, act, rallyX, rallyY, now);
	}
}

void AITactician::crc(StateHasher &h) const
{
	h.addU32((std::uint32_t)m_memos.size());
	for (const auto &[id, m] : m_memos)
	{
		h.addU32((std::uint32_t)id);
		h.addI32(m.script);
		h.addI32(m.stance);
		h.addI32(m.actionKind);
		h.addU32((std::uint32_t)m.target);
		h.addI32(m.dstX);
		h.addI32(m.dstY);
		h.addU32(m.frame);
		h.addU32(m.stanceFrame);
		h.addU32(m.abilityFrame);
		h.addI32(m.kitePhase);
		h.addI32(m.lastHpPm);
		h.addU32(m.lastHitFrame);
	}
	h.addBool(m_hasAnchorOverride);
	h.addI32(m_anchorX);
	h.addI32(m_anchorY);
	h.addU32(m_lastRallyFrame);
	h.addI32(m_lastRallyX);
	h.addI32(m_lastRallyY);
}

void AITactician::xfer(Xfer &x)
{
	std::uint32_t count = (std::uint32_t)m_memos.size();
	x.xferUnsignedInt(&count);
	AIXfer::inRange((std::int32_t)count, 0, 4096, "commander: tactician squad memo count");
	if (x.isLoading())
	{
		m_memos.clear();
		for (std::uint32_t i = 0; i < count; ++i)
		{
			ObjectID id = INVALID_ID;
			x.xferObjectID(&id);
			OrderMemo m;
			std::int32_t script = 0, stance = 1, actionKind = 0, dstX = 0, dstY = 0, kitePhase = 0, lastHpPm = 1000;
			x.xferInt(&script);
			AIXfer::inRange(script, 0, (int)AICombatModel::Script::COUNT - 1, "commander: tactician script");
			x.xferInt(&stance);
			AIXfer::inRange(stance, 1, 3, "commander: tactician stance");
			x.xferInt(&actionKind);
			AIXfer::inRange(actionKind, 0, 6, "commander: tactician actionKind");
			x.xferObjectID(&m.target);
			x.xferInt(&dstX);
			AIXfer::inRange(dstX, -kCoordBound, kCoordBound, "commander: tactician dstX");
			x.xferInt(&dstY);
			AIXfer::inRange(dstY, -kCoordBound, kCoordBound, "commander: tactician dstY");
			x.xferUnsignedInt(&m.frame);
			x.xferUnsignedInt(&m.stanceFrame);
			x.xferUnsignedInt(&m.abilityFrame);
			x.xferInt(&kitePhase);
			AIXfer::inRange(kitePhase, 0, 1, "commander: tactician kitePhase");
			x.xferInt(&lastHpPm);
			AIXfer::inRange(lastHpPm, 0, 1000, "commander: tactician lastHpPm");
			x.xferUnsignedInt(&m.lastHitFrame);
			m.script = script;
			m.stance = stance;
			m.actionKind = actionKind;
			m.dstX = dstX;
			m.dstY = dstY;
			m.kitePhase = kitePhase;
			m.lastHpPm = lastHpPm;
			m_memos[id] = m;
		}
	}
	else
	{
		for (auto &[id, m] : m_memos)
		{
			ObjectID oid = id;
			x.xferObjectID(&oid);
			std::int32_t script = m.script, stance = m.stance, actionKind = m.actionKind, dstX = m.dstX, dstY = m.dstY, kitePhase = m.kitePhase, lastHpPm = m.lastHpPm;
			x.xferInt(&script);
			AIXfer::inRange(script, 0, (int)AICombatModel::Script::COUNT - 1, "commander: tactician script");
			x.xferInt(&stance);
			AIXfer::inRange(stance, 1, 3, "commander: tactician stance");
			x.xferInt(&actionKind);
			AIXfer::inRange(actionKind, 0, 6, "commander: tactician actionKind");
			x.xferObjectID(&m.target);
			x.xferInt(&dstX);
			AIXfer::inRange(dstX, -kCoordBound, kCoordBound, "commander: tactician dstX");
			x.xferInt(&dstY);
			AIXfer::inRange(dstY, -kCoordBound, kCoordBound, "commander: tactician dstY");
			x.xferUnsignedInt(&m.frame);
			x.xferUnsignedInt(&m.stanceFrame);
			x.xferUnsignedInt(&m.abilityFrame);
			x.xferInt(&kitePhase);
			AIXfer::inRange(kitePhase, 0, 1, "commander: tactician kitePhase");
			x.xferInt(&lastHpPm);
			AIXfer::inRange(lastHpPm, 0, 1000, "commander: tactician lastHpPm");
			x.xferUnsignedInt(&m.lastHitFrame);
		}
	}
	x.xferBool(&m_hasAnchorOverride);
	std::int32_t ax = m_anchorX, ay = m_anchorY, rx = m_lastRallyX, ry = m_lastRallyY;
	x.xferInt(&ax);
	AIXfer::inRange(ax, -kCoordBound, kCoordBound, "commander: tactician anchorX");
	x.xferInt(&ay);
	AIXfer::inRange(ay, -kCoordBound, kCoordBound, "commander: tactician anchorY");
	x.xferUnsignedInt(&m_lastRallyFrame);
	x.xferInt(&rx);
	AIXfer::inRange(rx, -kCoordBound, kCoordBound, "commander: tactician rallyX");
	x.xferInt(&ry);
	AIXfer::inRange(ry, -kCoordBound, kCoordBound, "commander: tactician rallyY");
	m_anchorX = ax;
	m_anchorY = ay;
	m_lastRallyX = rx;
	m_lastRallyY = ry;
}
