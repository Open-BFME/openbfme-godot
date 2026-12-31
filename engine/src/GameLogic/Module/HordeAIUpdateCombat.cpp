// OpenBFME. GPL-3.0.
// HordeAIUpdate, lane COMBAT-1 part: the horde attack machine, the melee readiness rule, the Amoeba member behaviour and the rank release of a ranged horde.
// See GameLogic/Module/HordeAIUpdate.h and docs/STOPS.md S-327.
//
// TARGET FACTS (RotWK game.dat, caveat S-001; workspace/rebuild/specs/horde-and-movement.md 2.7 / 2.8 and the addresses there):
//   * the horde machine (B1 Rva001812B0AIHordeMachineCtor.cpp:194-228, RW ctor 0x00744D73): melee branch (the horde is a MELEE_HORDE and its current weapon has MeleeWeapon):
//     Squish 0xC8 -> ApproachTarget 0xC9 -> Wait 0xCB (the melee phase) / WaitPath 0xCC; otherwise Squish -> ApproachTarget -> FireWeapon 0xCA -> WaitUntilFinishedFiring 0xCB;
//   * Amoeba isTargetReady RW 0x98FA8E: R = the weapon's AttackRange, a non-structure target within |dz| <= 20, close = edgeDist^2 < max(R + 10, 0.1)^2; ready when a member is
//     attacking, or a non-attacking member exists while close; ready refreshes a cache for 15 frames (RotWK 3 * FPS, RW 0x86BE9A);
//   * Wait RW 0x74697A / 0x74ACAD / 0x746C2A: the melee ends 15 frames after the last time the readiness held; WaitPath RW 0x746AFE retries every 7 frames;
//   * Amoeba per-frame update RW 0x9902A1: candidates = members that are not IS_MELEE_ATTACKING, not UNCONTROLLABLY_SCARED and not walking, nearest to the target first; each one first
//     attacks an enemy within its weapon's reach, else runs the idle cycle (DelayUntilIdle / DelayRandomActivate), else takes the best of the 8 neighbouring 10-unit cells scored
//     10000 - FacingBonus * |turn| / pi - edgeDist, rejecting cells in the angle limit, farther than OuterRange (OuterRangeBuildings for a structure) from the horde, in the
//     history of the last 4 cells; the cell score loses the distance beyond InnerRange; a best score below 1 with an outside rejection steps to the valid cell nearest the horde;
//   * the HordeAttackNugget's release of the ranks is HordeContain::attackTargetNow (RW 0x875221, lane ARCHER-1, HordeMemberPass.cpp): each member of the released ranks
//     picks its own target among the target horde's members (RW 0x86FA87, a randomised nearest).
// DONOR: B1 for the machine shape. INFERENCE: the nearest-member choices, the cell passability (every cell is assumed passable), the nearest-enemy distance (centres, minus radii),
// the logic RNG call site of the idle cycle (its file / line is not read).

#include "GameLogic/Module/HordeAIUpdate.h"
#include "GameLogic/Module/StancesBehavior.h"

#include "Common/GameCommon.h"
#include "Common/Player.h"
#include "Common/StateHash.h"
#include "GameLogic/AI/AIXfer.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/AI/AIAttack.h"
#include "GameLogic/AI/AIAttackMelee.h"
#include "GameLogic/AI/AIEmotionStates.h"
#include "GameLogic/AI/AIApproachMath.h"
#include "GameLogic/AI/AIClosestEnemy.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Combat/CombatQueries.h"
#include "GameLogic/Combat/CombatState.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/HordeContain.h"
#include "GameLogic/Module/PhysicsBehavior.h"
#include "GameLogic/Module/BloodthirstyUpdate.h"
#include "GameLogic/Module/SquishCollide.h"
#include "GameLogic/Object/Contain/HordeContainBehaviorData.h"
#include "GameLogic/Object/Contain/HordeContainCore.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/System/InvisibilityManager.h"
#include "GameLogic/Weapon.h"

#include <algorithm>
#include <memory>
#include <vector>

namespace
{
const char *const kAmoebaCpp = "HordeMeleeAmoeba.cpp"; // RW string; the line of the draw is not read
const unsigned kWaitPathRetry = 7;                     // RotWK FPS + 2
const float kNearestMemberStart = 99999.0f;            // RW 0xBDF350 (RW 0x86FA87: the start of the nearest-member search and its range without one)
const float kCellStep = 10.0f;

HordeContain *hordeContainOf(Object &horde)
{
	return dynamic_cast<HordeContain *>(horde.getContain());
}

bool isHordeObject(const Object &o)
{
	ContainModuleInterface *c = o.getContain();
	return c && c->getHordeContainInterface();
}

// the horde a victim belongs to: itself when it is a horde, its container when it is a member, else null
Object *hordeOfTarget(Object &t)
{
	if (isHordeObject(t))
	{
		return &t;
	}
	if (Object *c = t.getContainedBy())
	{
		if (isHordeObject(*c))
		{
			return c;
		}
	}
	return nullptr;
}

// the members of a horde that are alive, in contain order
std::vector<Object *> aliveMembers(Object &horde)
{
	std::vector<Object *> out;
	if (ContainModuleInterface *c = horde.getContain())
	{
		if (const ContainModuleInterface::ContainedItemsList *l = c->getContainedItemsList())
		{
			for (Object *m : *l)
			{
				if (CombatQueries::isAlive(*m))
				{
					out.push_back(m);
				}
			}
		}
	}
	return out;
}

float edgeDistance(const Object &a, const Object &b)
{
	const float d = SimMath::length2d(SimMath::subf32(a.getPosition()->x, b.getPosition()->x), SimMath::subf32(a.getPosition()->y, b.getPosition()->y));
	const float e = SimMath::subf32(SimMath::subf32(d, CombatQueries::boundingCircleRadius(a)), CombatQueries::boundingCircleRadius(b));
	return e > 0.0f ? e : 0.0f;
}

// RW 0x6634BF (this = `self`): max(0, dist2D(p, obj) - self radius - obj radius)^2
float edgeDistance2(const Coord3D &p, const Object &self, const Object &obj)
{
	const float d = SimMath::length2d(SimMath::subf32(p.x, obj.getPosition()->x), SimMath::subf32(p.y, obj.getPosition()->y));
	const float e = SimMath::subf32(SimMath::subf32(d, CombatQueries::boundingCircleRadius(self)), CombatQueries::boundingCircleRadius(obj));
	return e >= 0.0f ? SimMath::mulf32(e, e) : 0.0f;
}

float absF(float a)
{
	return a < 0.0f ? SimMath::subf32(0.0f, a) : a;
}

// ---- the horde machine's states ------------------------------------------------------------------------------------------------
// lane HORDE-2: AIAttackMeleeSquishState (state 0xC8, the first state of the horde machine RW 0x744D73; ctor RW 0x7444DD, vtable RW 0xC28EC8), the crush attack of a crusher
// horde. TARGET FACTS (RotWK, read with Ghidra; the B1 body AI/Rva001775A0.cpp is the donor of the shape):
//   * onEnter RW 0x74F21A: SUCCESS when the horde has STAND_GROUND (68), its AI byte +0x3CC is set or its template has UseCrushAttack = No (+0x60D); FAILURE without a goal;
//     SUCCESS when crushPolicy(goal, TEST_CRUSH_OR_SQUISH) (RW 0x69519A) fails or computePath fails; else IS_MELEE_ATTACKING (28) on and AIInternalMoveTo::onEnter;
//   * computePath (vslot 0x44) RW 0x742271: refused while the AI is blocked (+0x16C > 0); true while a path is pending; without a path a re-path is forced, else at most every
//     LOGICFRAMES_PER_SECOND frames and only when the victim moved more than 1/10 of its distance (RW 0x741450: moved^2 > 0.01 * dist^2, planar); the victim resolves to its
//     container (the horde); the goal point is the victim + normalize(victim - horde) * (bounding radius * 2.0, RW 0xBD889C) and a path is requested;
//   * crushPolicy RW 0x69519A / 0x6950F3: crusherLevel(horde) > crushableLevel(victim); then RAMPAGING, FLEE_OFF_MAP or CHARGING passes; else the victim must be an ENEMY and
//     the horde's current weapon absent or a MeleeWeapon (RW 0x441B59);
//   * update RW 0x74F31F: setPathExtraDistance(50.0, RW 0xBD88C4); a horde that cannot crush now (canCrush RW 0x68D524 false) and whose melee target is ready (HordeContainInterface
//     slot 0x154 RW 0x86BEEA = isMeleeTargetReady) stops (setLocomotorGoalNone) and SUCCEEDS; a dead / FLEE_OFF_MAP goal ends in the base move update; crushPolicy false ->
//     SUCCESS; a goal NOT_IN_WORLD (51) or stealthed -> FAILURE; computePath false -> FAILURE; the move update; when the move is over: dead goal -> SUCCESS, a horde that is not
//     ARMY_OF_DEAD (template + 0x11A bit 7) -> SUCCESS, an ARMY_OF_DEAD horde re-paths through the victim again; every continuing update sets IS_MELEE_ATTACKING = canCrush(horde);
//   * onExit RW 0x74B1B7: the base onExit, then IS_MELEE_ATTACKING off.
// lane FLANK-1 (re-read of RW 0x74F21A / 0x74F31F / 0x742271, BFME2 decomp AIAttackMeleeSquishState): onEnter fails on a destroyed goal (RW 0x8DBDFF
// StateMachine::isGoalObjectDestroyed: a goal id that no longer resolves or whose object is dead) and on a goal whose PhysicsBehavior answers RW 0x792973 (model condition
// STUNNED_FLAILING 127 or FREEFALL 72: a flung victim); it zeroes the path frame (+ 0x4C) and destroys the AI's path (RW 0x66276B) before computePath. The update's dead-goal
// branch (a destroyed goal, a dead goal or one FLEE_OFF_MAP) re-acquires once per success: while the state's byte + 0x64 (1 from the ctor, never reset by onEnter) is set and
// the unit can crush, the byte clears, AI::findClosestEnemy (RW 0x701443) within AIData MeleeApproachDist (+ 0x94) with flags 2 and the AI's attack info (+ 0x70) picks a
// next victim; one that passes crushPolicy becomes the machine's goal (vslot 0x38), computePath (false: FAILURE) and the byte is set again. A goal id of 0 fails the update
// with IS_MELEE_ATTACKING = canCrush. computePath is refused while the AI is blocked (+ 0x16C > 0), forces a re-path when the AI has no path and none pending (+ 0x140,
// + 0x3B1), keeps the goal point's z (no ground snap) and normalises with RW 0x405553 (1 / len, then products).
// INFERENCE (stop S-583): the AI byte +0x3CC (its only writer clears it: taken as 0), the state's own pending byte + 0x49 (the port's internal move keeps its own wait), the
// line test of crushPolicy (RW 0x6F5BB0) is not ported (taken as passing); RW 0x701443 is lane TARGET-1's AI::findClosestEnemy (merge queue q23; FLANK-1 had the
// TargetFinder stand-in) and a zero-length direction keeps the victim's point (retail's normalise gives NaN); the stealth test of the goal is RW 0x694C0D (lane STEALTH-1).
// Reached from AIAttackState::update (RW 0x00751438 / BFME2 0x0074F758), which keeps driving the inner machine when the outer victim dies (non-ARMY_OF_DEAD).
// RW 0x008DBDFF StateMachine::isGoalObjectDestroyed: goal id 0 -> false; an id that no longer resolves -> true; else the object's dead bit (+ 0x458 bit 0)
bool goalDestroyed(const AIStateMachine &m)
{
	const ObjectID id = m.goalObjectID();
	if (id == INVALID_ID)
	{
		return false;
	}
	const Object *g = m.owner().getObject()->logic().findObjectByID(id);
	return !g || g->isEffectivelyDead();
}

bool victimDeadOrFleeing(const Object *v)
{
	static const int kFleeOffMap = CombatNames::status("FLEE_OFF_MAP");
	return !v || !CombatQueries::isAlive(*v) || v->testStatus((unsigned)kFleeOffMap);
}

struct HordeSquishState : AIState
{
	explicit HordeSquishState(AIStateMachine &m) : AIState(m, "AIAttackMeleeSquishState") {}
	std::unique_ptr<AIMoveToState> m_move;
	Coord3D m_victimPos{ 0.0f, 0.0f, 0.0f };
	unsigned m_pathFrame = 0;
	bool m_flagSet = false;
	bool m_reacquire = true; // + 0x64 (lane FLANK-1): the ctor's 1, cleared and set again only by the update's re-acquisition

	bool goalDestroyed() const { return ::goalDestroyed(machine()); }

	static Object *victimHorde(Object &v)
	{
		Object *c = v.getContainedBy();
		return c && c->getContain() && c->getContain()->getHordeContainInterface() ? c : &v;
	}
	// RW 0x69519A(victim, 2)
	static bool crushPolicy(Object &self, Object &victim)
	{
		if (!(ObjectCrush::crusherLevel(self) > 0 && ObjectCrush::crusherLevel(self) > ObjectCrush::crushableLevel(victim)))
		{
			return false;
		}
		if (self.testStatus((unsigned)CombatNames::status("RAMPAGING")) || self.testStatus((unsigned)CombatNames::status("FLEE_OFF_MAP")) ||
			self.testModelCondition(CombatNames::modelCondition("CHARGING")))
		{
			return true;
		}
		if (self.getRelationship(victim) != ENEMIES)
		{
			return false;
		}
		ObjectWeapons *w = self.getWeapons();
		Weapon *weapon = w ? w->currentWeapon() : nullptr;
		return !weapon || (weapon->getTemplate() && weapon->getTemplate()->m_meleeWeapon);
	}
	// RW 0x742271 (true: a path exists or was requested)
	bool computePath(AIUpdateInterface &h, Object &self, Object &goal, bool forceIn)
	{
		if (h.mover().blockedFrames() > 0)
		{
			return false; // RW 0x742297: AI + 0x16C > 0
		}
		// RW 0x7422B4: no path (+ 0x140) and none pending (+ 0x3B1) forces the re-path (lane FLANK-1); onEnter's destroyed path forces it too
		const bool force = forceIn || (h.mover().path() == nullptr && !h.mover().isWaitingForPath());
		if (!force && h.frame() - m_pathFrame < (unsigned)LOGICFRAMES_PER_SECOND)
		{
			return true;
		}
		m_pathFrame = h.frame();
		Object &v = *victimHorde(goal);
		const Coord3D now = *v.getPosition();
		if (!force && m_move)
		{
			const float mx = SimMath::subf32(now.x, m_victimPos.x), my = SimMath::subf32(now.y, m_victimPos.y);
			const float ox = SimMath::subf32(now.x, self.getPosition()->x), oy = SimMath::subf32(now.y, self.getPosition()->y);
			const float moved = SimMath::addf32(SimMath::mulf32(my, my), SimMath::mulf32(mx, mx));
			const float dist = SimMath::mulf32(SimMath::addf32(SimMath::mulf32(oy, oy), SimMath::mulf32(ox, ox)), 0.01f);
			if (!(moved > dist))
			{
				return true; // RW 0x741450: the same position
			}
		}
		ObjectWeapons *w = self.getWeapons();
		if (!w || !w->currentWeapon())
		{
			return false;
		}
		m_victimPos = now;
		if (!crushPolicy(self, v))
		{
			return false;
		}
		float dx = SimMath::subf32(m_victimPos.x, self.getPosition()->x), dy = SimMath::subf32(m_victimPos.y, self.getPosition()->y);
		float dz = SimMath::subf32(m_victimPos.z, self.getPosition()->z);
		const float len = (float)SimMath::length3d(dx, dy, dz);
		if (len != 0.0f)
		{
			// RW 0x405553 (lane FLANK-1): inv = 1 / len (divss), x * inv, inv * y, inv * z (mulss)
			const float inv = SimMath::divf32(1.0f, len);
			dx = SimMath::mulf32(dx, inv);
			dy = SimMath::mulf32(inv, dy);
			dz = SimMath::mulf32(inv, dz);
		}
		const float d = SimMath::mulf32(CombatQueries::boundingCircleRadius(self), 2.0f);
		// RW 0x7422E1 .. 0x742308: the point keeps its z (lane FLANK-1: the port snapped it to the ground)
		Coord3D g{ SimMath::addf32(SimMath::mulf32(dx, d), m_victimPos.x), SimMath::addf32(m_victimPos.y, SimMath::mulf32(dy, d)), SimMath::addf32(m_victimPos.z, SimMath::mulf32(dz, d)) };
		if (!m_move)
		{
			// lane IDLEMOTION-1: no destination adjustment. The state is an internal move (its onEnter ends in the move's onEnter, RW 0x74F30E -> 0x74DADA) whose
			// adjust byte + 0x48 the onEnter clears (RW 0x74F28D), and computePath requests the point itself as not final (RW 0x742425: RW 0x667ED1(point, 0)); the
			// port adjusted the point and reserved it as a final goal
			m_move = std::make_unique<AIMoveToState>(h.mover(), g, false);
		}
		else
		{
			m_move->setGoal(g);
		}
		return true;
	}
	void setFlag(Object &self, bool on)
	{
		self.setStatus((unsigned)CombatNames::statuses().isMeleeAttacking, on);
		m_flagSet = on;
	}
	StateReturnType onEnter() override
	{
		AIUpdateInterface &h = ai();
		Object &self = *h.getObject();
		if (self.testStatus((unsigned)CombatNames::status("STAND_GROUND")) || !CrushTemplateInfo::cached(self).useCrushAttack)
		{
			return STATE_SUCCESS;
		}
		if (goalDestroyed())
		{
			return STATE_FAILURE; // RW 0x74F259 (lane FLANK-1)
		}
		m_pathFrame = 0; // RW 0x74F289: + 0x4C = 0, + 0x48 = 0
		Object *goal = machine().goalObject();
		if (!goal)
		{
			return STATE_FAILURE;
		}
		// RW 0x74F29C .. 0x74F2AD (lane FLANK-1): a goal with a PhysicsBehavior that is STUNNED_FLAILING or in FREEFALL (RW 0x792973)
		static const int kFlailing = CombatNames::modelCondition("STUNNED_FLAILING"), kFreefall = CombatNames::modelCondition("FREEFALL");
		if (PhysicsBehavior::find(*goal) && (goal->testModelCondition(kFlailing) || goal->testModelCondition(kFreefall)))
		{
			return STATE_FAILURE;
		}
		if (!crushPolicy(self, *goal))
		{
			return STATE_SUCCESS;
		}
		m_victimPos = *goal->getPosition(); // RW 0x74F2BE: + 0x50 = the goal's position
		h.mover().destroyPath();             // RW 0x74F2CD: RW 0x66276B
		m_move.reset();
		if (!computePath(h, self, *goal, true))
		{
			return STATE_SUCCESS;
		}
		setFlag(self, true);
		return m_move->onEnter();
	}
	StateReturnType update() override
	{
		AIUpdateInterface &h = ai();
		Object &self = *h.getObject();
		h.setPathExtraDistance(50.0f); // RW 0xBD88C4
		Object *goal = machine().goalObject();
		// HordeContainInterface slot 0x154 of the unit itself: a lone unit (the per-unit melee machine's 0xE9, lane PHYS-1) has none
		HordeAIUpdate *horde = dynamic_cast<HordeAIUpdate *>(&h);
		if (!ObjectCrush::canCrush(self) && goal && horde && horde->isMeleeTargetReady(*goal))
		{
			h.setLocomotorGoalNone();
			return STATE_SUCCESS;
		}
		static const unsigned kFleeOffMap = (unsigned)CombatNames::status("FLEE_OFF_MAP");
		if (!goalDestroyed() && (!goal || (!goal->isEffectivelyDead() && !goal->testStatus(kFleeOffMap))))
		{
			if (!goal)
			{
				setFlag(self, ObjectCrush::canCrush(self)); // RW 0x74F4CF with FAILURE: a goal id of 0
				return STATE_FAILURE;
			}
			if (!crushPolicy(self, *goal))
			{
				return STATE_SUCCESS;
			}
			if (goal->testStatus((unsigned)CombatNames::status("NOT_IN_WORLD")) || InvisibilityManager::isStealthedAndUndetected(*goal, self.getControllingPlayer())) // RW 0x74F3F8 (lane STEALTH-1)
			{
				return STATE_FAILURE;
			}
			h.setCurrentVictim(goal);
			if (!computePath(h, self, *goal, false) || !m_move)
			{
				return STATE_FAILURE;
			}
			const StateReturnType code = m_move->update();
			if (code != STATE_CONTINUE)
			{
				if (goal->isEffectivelyDead() || !self.isKindOfName("ARMY_OF_DEAD"))
				{
					return STATE_SUCCESS;
				}
				h.mover().destroyPath(); // RW 0x74F47F: RW 0x66276B, then computePath
				if (!computePath(h, self, *goal, true))
				{
					return STATE_SUCCESS;
				}
				setFlag(self, true);
				return m_move->onEnter();
			}
			setFlag(self, ObjectCrush::canCrush(self));
			return code;
		}
		// RW 0x74F37D .. 0x74F3D5: the goal is destroyed, dead or fleeing off the map
		h.setPathExtraDistance(0.0f);
		if (m_reacquire && ObjectCrush::canCrush(self))
		{
			m_reacquire = false;
			const float range = h.world().pathfinder().config().meleeApproachDist; // AIData + 0x94
			Object *next = AI::findClosestEnemy(self, range, AI::CAN_ATTACK, h.attackInfo(), nullptr, 0); // RW 0x701443(self, range, 2, AI + 0x70, 0, 0): lane TARGET-1's port
			if (next && crushPolicy(self, *next))
			{
				machine().setGoalObject(next->getID()); // vslot 0x38
				if (!computePath(h, self, *next, false))
				{
					return STATE_FAILURE;
				}
				m_reacquire = true;
			}
		}
		if (!m_move)
		{
			return STATE_SUCCESS;
		}
		const StateReturnType code = m_move->update();
		return code == STATE_CONTINUE ? STATE_CONTINUE : code;
	}
	void onExit(StateExitType) override
	{
		if (m_move)
		{
			m_move->onExit();
			m_move.reset();
		}
		if (!ai().isDestroying())
		{
			ai().getObject()->setStatus((unsigned)CombatNames::statuses().isMeleeAttacking, false);
		}
		m_flagSet = false;
	}
	void crc(StateHasher &h) const override
	{
		h.addBool(m_move != nullptr);
		if (m_move)
		{
			m_move->crc(h);
		}
		h.addFloat(m_victimPos.x);
		h.addFloat(m_victimPos.y);
		h.addFloat(m_victimPos.z);
		h.addU32(m_pathFrame);
		h.addBool(m_flagSet);
		h.addBool(m_reacquire); // lane FLANK-1
	}
	// lane SAVE-4c (obfme:AIWorld): AIAttackMeleeSquishState::xfer RW 0x74243F is (1, 1): the internal move, a position, a cell, a frame and a bool; OpenBFME layout
	// (S-4220): crc's fields; version 2 (lane FLANK-1) adds the re-acquire byte (+ 0x64; a version 1 save keeps the ctor's 1)
	void xfer(Xfer &x) override
	{
		XferVersion v{ 1, 2 };
		x.xferVersion(v);
		xferMove(x, ai().mover(), m_move);
		AIXfer::coord(x, m_victimPos);
		x.xferUnsignedInt(&m_pathFrame);
		x.xferBool(&m_flagSet);
		if (v.current >= 2)
		{
			x.xferBool(&m_reacquire);
		}
		else
		{
			m_reacquire = true;
		}
	}
};

HordeAIUpdate &hordeAi(AIState &s)
{
	return static_cast<HordeAIUpdate &>(s.ai());
}

// AIAttackMeleeHordeApproachTargetState (state 0xC9; ctor RW 0x7443C0, vtable RW 0xC28D20), lane HORDE-2 from the RotWK bodies read with Ghidra:
//   * onEnter RW 0x74EB5C: no goal or a stealthed goal -> FAILURE; a goal that is fleeing (RW 0x7468D5) or not yet ready (HordeContainInterface slot 0x154) is approached:
//     unless the horde has STAND_GROUND / the AI byte +0x3CC, computePath (vslot 0x44 RW 0x74A594) then the move; a ready, not fleeing goal -> SUCCESS;
//   * update RW 0x74AA03: no goal -> FAILURE; a fleeing goal (it faces away from the horde and its locomotor is faster than a quarter of its maximum speed, RW 0x5E4CA7):
//     the desired speed becomes the goal's speed + the gap (centre distance less both radii; the sum >= 0, lane AIDATA-1) and RUNNING_DOWN_FROM_BEHIND (75) is set across the horde (RW 0x748650: members, then the
//     horde) while the gap is below the horde's maximum speed; else the flag is cleared when set; then setMeleeTargetID; a fleeing goal: the run-down (slot 0x158 RW 0x87631F: with RUNNING_DOWN_FROM_BEHIND every member
//     whose AI state is not active (vslot 0x1BC; lane IDLEMOTION-1) attacks the goal), else a ready goal -> setLocomotorGoalNone, SUCCESS; a goal out of the world or stealthed -> FAILURE; computePath false -> SUCCESS;
//     the move's end -> SUCCESS;
//   * computePath RW 0x74A594: the goal (its horde for a member) moved more than 1/10 of its distance (RW 0x741450) or there is no path, at most every
//     LOGICFRAMES_PER_SECOND frames; path extra distance 100; a fleeing goal is led by its facing * (bounding radius * 2 + 60); else the goal's position;
//   * onExit RW 0x74AC0C: RUNNING_DOWN_FROM_BEHIND off across the horde (RW 0x74AC39), desired speed 999999, and a horde within sqrt(12.5) of the goal point snaps onto it.
// Lane PHYS-1 (review r4) ports computePath's non-fleeing chain with inferences (see nonFleeingGoal: the 0.7 * radius pullback, RW 0x6F2F8F / 0x746783 / 0x7463E8 /
// 0x6FB67A through the port's line test, valid-position steps and destination adjustments, the progress test, the ordinary request RW 0x667ED1).
// INFERENCE (stop S-590): not ported STAND_GROUND's RW 0x6FF7FA decision, the machine-busy test and the
// snap condition AI slot 0x224 (taken as "not moving").
static bool targetFleeing(Object &horde, Object &goalIn) // RW 0x7468D5
{
	if (!CombatQueries::isAlive(goalIn))
	{
		return false;
	}
	Object *goal = &goalIn;
	if (goal->testStatus((unsigned)CombatNames::statuses().hordeMember) && goal->getContainedBy())
	{
		goal = goal->getContainedBy();
	}
	const float fx = SimMath::cosDet(goal->getOrientation()), fy = SimMath::sinDet(goal->getOrientation());
	const float dx = SimMath::subf32(goal->getPosition()->x, horde.getPosition()->x), dy = SimMath::subf32(goal->getPosition()->y, horde.getPosition()->y);
	if (!(0.0f <= SimMath::addf32(SimMath::mulf32(fy, dy), SimMath::mulf32(fx, dx))))
	{
		return false;
	}
	AIUpdateInterface *ai = goal->getAIUpdateInterface();
	Locomotor *loco = ai ? ai->curLocomotor() : nullptr;
	return loco && loco->isFasterThanQuarterSpeed(ai->locomotorHost());
}

struct HordeMeleeApproachState : AIState
{
	explicit HordeMeleeApproachState(AIStateMachine &m) : AIState(m, "AIAttackMeleeHordeApproachTargetState") {}
	std::unique_ptr<AIMoveToState> m_move;
	Coord3D m_prev{ 0.0f, 0.0f, 0.0f };
	Coord3D m_goal{ 0.0f, 0.0f, 0.0f };
	unsigned m_repathFrame = 0;

	bool m_failed = false; // RW + 0x5C: the last computePath found no progress
	// lane ATTACKPATH-1: RW + 0x5D, set by the constructor (RW 0x7443F1, vtable RW 0xC28D20), cleared by onEnter for a computer player (RW 0x74EB75) and by
	// onExit (RW 0x74AC1D). While set, computePath skips the second walk back (RW 0x746783), a refused AdjustHordeMeleeDestination still requests the path to the
	// unadjusted point and the request's end is reserved first (RW 0x68B3AB)
	bool m_firstApproach = true;
	unsigned m_keptRequests = 0; // lane PHYS-1: computePath calls that kept the existing request (RW 0x6FB67A refused)

	// lane PHYS-1: RW 0x74A594's non-fleeing chain. TARGET: the goal point starts at the target's position; d = normalize(target - horde) * (horde bounding circle * 0.7,
	// RW 0xBDE0A8); on the ground layer the pulled-back point p = goal - d replaces the goal when IsLineBlocked RW 0x6F2F8F(horde, surfaces, ground, goal, p) is
	// false; a STRUCTURE target (template + 0x108 bit 0x80) runs RW 0x746783 on it; RW 0x7463E8 must find the point reachable; then the reservation goes
	// (RW 0x68B401), RW 0x746783 again, RW 0x6FB67A adjusts it (a refusal keeps the old request: computePath true without touching the move, review r5); a point
	// that makes progress (half the 3D span |point - horde| at most the gain of the squared, clamped edge distance RW 0x6CA525, review r5) or with no path is
	// requested ordinarily; else + 0x5C is set and computePath returns false.
	// Lane ATTACKPATH-1 ported the helpers from the RotWK disassembly (BFME2 decomp byte-matched: AIPathfindHordeMelee.cpp): RW 0x6F2F8F is the port's
	// isLineBlocked (the port had the reverse line and the reverse answer), RW 0x746783 is Pathfinder::hordeMeleeStepBack (one-point IsHordeMeleeLinePassable
	// RW 0x6F2FFF tests over |goal - horde| / 20 - 1 steps of 10), RW 0x6FB67A is Pathfinder::adjustHordeMeleeDestination (the port used adjustDestination).
	// The state's + 0x5D (m_firstApproach: set by the constructor, cleared for a computer player and on exit) skips the second walk back, lets a refused
	// adjustment request the unadjusted point and reserves the point first.
	// INFERENCE (stop S-590): RW 0x7463E8 is Pathfinder::meleeBackOff (round 6, its own inferences in S-787); the container slot 0x154 test of the progress
	// branch is not read
	enum class Chain
	{
		Fail,         // RW + 0x5C, computePath false
		KeepRequest,  // RW 0x74A63F: RW 0x6FB67A refused: computePath true, the existing request / move untouched
		IssueRequest  // RW 0x74A9DF: the ordinary request RW 0x667ED1 to m_goal
	};

	Chain nonFleeingGoal(HordeAIUpdate &h, Object &self, Object &goal, const Coord3D &now)
	{
		Pathfinder &pf = h.world().pathfinder();
		PathfindObject &obj = h.adapter();
		const PathfindLocomotorInfo info = h.locomotorInfo();
		const Coord3D selfPos = *self.getPosition();
		m_goal = now;
		// lane WALLMELEE-1, RW 0x74A80D / 0x74A815: the pull-back, its line test and the STRUCTURE step-back only for a goal object on the ground layer
		// (RW 0x68BBE0(goal) == 1; the goal after the HORDE_MEMBER -> horde substitution)
		if (AIWorld::objectLayer(goal) == LAYER_GROUND)
		{
			float dx = SimMath::subf32(now.x, selfPos.x), dy = SimMath::subf32(now.y, selfPos.y), dz = SimMath::subf32(now.z, selfPos.z);
			const float len = SimMath::fstpDword(SimMath::sqrtPC24((double)SimMath::sumSquares3(dx, dy, dz)));
			if (len != 0.0f)
			{
				const float inv = SimMath::divf32(1.0f, len);
				dx = SimMath::mulf32(dx, inv);
				dy = SimMath::mulf32(dy, inv);
				dz = SimMath::mulf32(dz, inv);
			}
			const float k = SimMath::mulf32(CombatQueries::boundingCircleRadius(self), 0.7f);
			dx = SimMath::mulf32(k, dx);
			dy = SimMath::mulf32(dy, k);
			dz = SimMath::mulf32(dz, k);
			const Coord3D p{ SimMath::subf32(m_goal.x, dx), SimMath::subf32(m_goal.y, dy), SimMath::subf32(m_goal.z, dz) };
			// lane ATTACKPATH-1, TARGET RW 0x74A7A4 .. 0x74A7D0: Pathfinder::IsLineBlocked (RW 0x6F2F8F, the port's isLineBlocked) from the goal to p, with the AI's
			// surfaces (+ 0x1DC) on the ground layer; p replaces the goal when the line is NOT blocked (the port before took p when the reverse line was not passable)
			if (!pf.isLineBlocked(&obj, info.validSurfaces, LAYER_GROUND, m_goal, p))
			{
				m_goal = p;
			}
			if (goal.isKindOf((unsigned)CombatNames::kinds().structure))
			{
				pf.hordeMeleeStepBack(obj, info, &m_goal); // RW 0x746783 (lane ATTACKPATH-1)
			}
		}
		// RW 0x7463E8 (Pathfinder::meleeBackOff, round 6): the open-area test, the 20-unit back-off toward the horde and RW 0x6F3C87
		{
			ObjectWeapons *w = self.getWeapons();
			if (!pf.meleeBackOff(obj, info, w ? w->currentAttackRange() : 0.0f, &m_goal))
			{
				return Chain::Fail;
			}
		}
		pf.removeGoal(obj); // RW 0x68B401
		if (!m_firstApproach)
		{
			pf.hordeMeleeStepBack(obj, info, &m_goal); // RW 0x746783 (lane ATTACKPATH-1), only with + 0x5D clear
		}
		Coord3D q = m_goal;
		// RW 0x6FB67A Pathfinder::AdjustHordeMeleeDestination (lane ATTACKPATH-1; the port used adjustDestination); a refusal keeps the request only with + 0x5D
		// clear, else the unadjusted point goes on (RW 0x74A8F2 .. 0x74A8FE)
		const bool adjusted = !ApproachMath::forceContactRefusalForTests() && pf.adjustHordeMeleeDestination(obj, info, &q);
		if (!adjusted && !m_firstApproach)
		{
			return Chain::KeepRequest; // RW 0x74A8F2 tests AL, 0x74A63F returns success before the request
		}
		m_goal = q;
		// RW 0x74A918 / 0x74A925: the squared, clamped edge distances to the target (RW 0x6CA525) before and after; the gain against half the 3D span
		if (!ApproachMath::progressAllowsRequest(now, CombatQueries::boundingCircleRadius(goal), selfPos, m_goal, h.mover().path() != nullptr))
		{
			return Chain::Fail;
		}
		if (m_firstApproach)
		{
			// RW 0x74A9CB .. 0x74A9D5: the reservation RW 0x68B3AB before the request (lane ATTACKPATH-1); RW 0x8E28AC reserves on the goal's layer for the horde
			// (RW 0x680A75), lane WALLMELEE-1
			pf.updateGoal(obj, &m_goal, pf.getLayerAt(obj, m_goal));
		}
		return Chain::IssueRequest;
	}

	// RW 0x74A594 (true: a path exists or was requested)
	bool computePath(HordeAIUpdate &h, Object &goalIn, bool force)
	{
		Object &self = *h.getObject();
		if (!force && m_move && h.frame() - m_repathFrame < (unsigned)LOGICFRAMES_PER_SECOND)
		{
			return true;
		}
		Object *goal = &goalIn;
		if (goal->testStatus((unsigned)CombatNames::statuses().hordeMember) && goal->getContainedBy())
		{
			goal = goal->getContainedBy();
		}
		const Coord3D now = *goal->getPosition();
		if (!force && m_move)
		{
			const float mx = SimMath::subf32(now.x, m_prev.x), my = SimMath::subf32(now.y, m_prev.y);
			const float ox = SimMath::subf32(now.x, self.getPosition()->x), oy = SimMath::subf32(now.y, self.getPosition()->y);
			if (!(SimMath::addf32(SimMath::mulf32(my, my), SimMath::mulf32(mx, mx)) > SimMath::mulf32(SimMath::addf32(SimMath::mulf32(oy, oy), SimMath::mulf32(ox, ox)), 0.01f)))
			{
				return true;
			}
		}
		m_repathFrame = h.frame();
		if (!self.getWeapons() || !self.getWeapons()->currentWeapon())
		{
			return false;
		}
		m_prev = now;
		h.mover().ignoreObstacle(PATHFIND_INVALID_ID); // RW 0x74A594 calls RW 0x66831A(0) (ignoreObstacle(0)) before the path extra distance (lane ATTACKPATH-1)
		h.setPathExtraDistance(100.0f); // RW 0xBD88D8
		m_goal = now;
		m_failed = false;
		// RW 0x74A6C2 .. 0x74A6E6: the lead needs a fleeing target AND a quick path from the horde to it (RW 0x6F5BB0(horde, its position, the target's, 0):
		// Pathfinder::quickDoesPathExist with the horde and its AI's set, lane QPATH-1; lane ATTACKPATH-1: the port led every fleeing target)
		if (targetFleeing(self, *goal) &&
			(h.world().mapReady() && h.world().pathfinder().quickDoesPathExist(h.adapter(), self.getPosition(), goal->getPosition(), nullptr)))
		{
			const float lead = SimMath::addf32(SimMath::mulf32(CombatQueries::boundingCircleRadius(*goal), 2.0f), 60.0f);
			m_goal.x = SimMath::addf32(m_goal.x, SimMath::mulf32(lead, SimMath::cosDet(goal->getOrientation())));
			m_goal.y = SimMath::addf32(SimMath::mulf32(SimMath::sinDet(goal->getOrientation()), lead), m_goal.y);
			m_goal.z = self.logic().getGroundHeight(m_goal.x, m_goal.y);
			if (h.world().mapReady())
			{
				h.world().pathfinder().adjustToPossibleDestination(h.adapter(), h.locomotorInfo(), &m_goal); // RW 0x6F3C87 (lane PHYS-1)
			}
		}
		else if (h.world().mapReady())
		{
			// lane PHYS-1: RW 0x74A594's non-fleeing chain (see the S-590 note above the state): the reachable contact point, then an ordinary request (RW 0x667ED1)
			const Chain c = nonFleeingGoal(h, self, *goal, now);
			if (c == Chain::Fail)
			{
				m_failed = true; // RW + 0x5C
				return false;
			}
			if (c == Chain::KeepRequest)
			{
				++m_keptRequests;
				return true; // the existing request, path and move stay as they are (review r5)
			}
		}
		else
		{
			m_goal = now;
		}
		if (!m_move)
		{
			m_move = std::make_unique<AIMoveToState>(h.mover(), m_goal, false); // RW: + 0x48 (adjust) cleared before RW 0x667ED1(goal, 0)
		}
		else
		{
			m_move->setGoal(m_goal);
		}
		return true;
	}

	StateReturnType onEnter() override
	{
		// RW 0x74EB6A .. 0x74EB75: a computer player's horde clears + 0x5D first (lane ATTACKPATH-1)
		{
			const Player *pl = ai().getObject()->getControllingPlayer();
			if (pl && pl->getPlayerType() == PLAYER_COMPUTER)
			{
				m_firstApproach = false;
			}
		}
		Object *victim = machine().goalObject();
		if (!victim || InvisibilityManager::isStealthedAndUndetected(*victim, ai().getObject()->getControllingPlayer())) // RW 0x74EB95: a stealthed goal fails (lane STEALTH-1)
		{
			return STATE_FAILURE;
		}
		if (victimDeadOrFleeing(victim))
		{
			return STATE_SUCCESS;
		}
		HordeAIUpdate &h = hordeAi(*this);
		Object &self = *h.getObject();
		if (!targetFleeing(self, *victim) && h.isMeleeTargetReady(*victim))
		{
			return STATE_SUCCESS;
		}
		if (self.testStatus((unsigned)CombatNames::status("STAND_GROUND")))
		{
			return STATE_SUCCESS; // RW 0x6FF7FA decides (S-590)
		}
		m_move.reset();
		if (!computePath(h, *victim, true))
		{
			return STATE_FAILURE;
		}
		if (!m_move)
		{
			// lane ATTACKPATH-1, TARGET RW 0x74EC7F .. 0x74EC85: after a computePath that returned true onEnter always runs the internal move's onEnter (RW 0x74DADA,
			// + 0x48 cleared) toward the state's goal (+ 0x20): a refused contact adjustment (the request kept) still walks to the pulled-back point. The port
			// returned with no move and the horde stood (test_exit1_motion's horde at frame 1382)
			m_move = std::make_unique<AIMoveToState>(h.mover(), m_goal, false);
		}
		return m_move->onEnter();
	}
	StateReturnType update() override
	{
		HordeAIUpdate &h = hordeAi(*this);
		Object &self = *h.getObject();
		// RW 0x0074AA20..0x0074AA3F / BFME2 0x00749013: StateMachine::isGoalObjectDestroyed -> notifyVictimIsDead, STATE_FAILURE (also fail on FLEE_OFF_MAP target)
		Object *victim = machine().goalObject();
		if (goalDestroyed(machine()) || (victim && victim->testStatus((unsigned)CombatNames::status("FLEE_OFF_MAP"))))
		{
			h.notifyVictimIsDead();
			return STATE_FAILURE;
		}
		if (!victim)
		{
			return STATE_FAILURE;
		}
		const int runningDown = CombatNames::statuses().runningDownFromBehind;
		const bool fleeing = targetFleeing(self, *victim);
		if (fleeing)
		{
			// lane AIDATA-1, RW 0x74AA69 .. 0x74AADE: the GOAL's speed (RW 0x68B34C with ECX = the goal: its locomotor's current speed when above 0, else 0; the
			// port took the horde's own) plus the centre distance (RW 0x66137C x87 wide, CRT sqrt, fstp) less both bounding radii (SSE, not clamped), fadd and fst
			// under PC24; below 0 -> 0
			const Coord3D *sp = self.getPosition(), *vp = victim->getPosition();
			const double dx = SimMath::pc24SubW((double)sp->x, (double)vp->x), dy = SimMath::pc24SubW((double)sp->y, (double)vp->y);
			const float d = SimMath::fstpDword(SimMath::sqrtPC24(SimMath::pc24AddW(SimMath::pc24MulW(dx, dx), SimMath::pc24MulW(dy, dy))));
			const float e = SimMath::subf32(d, SimMath::addf32(CombatQueries::boundingCircleRadius(*victim), CombatQueries::boundingCircleRadius(self)));
			AIUpdateInterface *victimAi = victim->getAIUpdateInterface();
			const Locomotor *victimLoco = victimAi ? victimAi->curLocomotor() : nullptr;
			const float victimSpeed = victimLoco && victimLoco->speed() > 0.0f ? victimLoco->speed() : 0.0f;
			float gap = SimMath::fstpDword(SimMath::pc24AddW((double)victimSpeed, (double)e));
			gap = 0.0f > gap ? 0.0f : gap;
			Locomotor *loco = h.curLocomotor();
			const float maxSpeed = loco ? loco->getMaxSpeedForCondition(h.locomotorHost()) : 999999.0f;
			h.setDesiredSpeed(gap);
			// lane AIDATA-1: RW 0x74AB3D calls RW 0x748650(0x4B, flag), RW 0x694569 on the horde: every member, then the horde (the port set the horde's alone, so no
			// member was ever RUNNING_DOWN_FROM_BEHIND and the run-down range of RW 0x6CC07C, tested on the member, never applied)
			self.setStatusAcrossHorde((unsigned)runningDown, gap < maxSpeed);
		}
		else if (self.testStatus((unsigned)runningDown))
		{
			self.setStatusAcrossHorde((unsigned)runningDown, false); // RW 0x748650(0x4B, 0) (lane AIDATA-1)
		}
		// RW 0x74AB5A .. 0x74AB87 (lane FLEECHASE-1): setMeleeTargetID (slot 0x168) with the goal's horde id for a HORDE_MEMBER goal in a horde, else the goal's
		{
			const Object *goalHorde = victim->testStatus((unsigned)CombatNames::statuses().hordeMember) ? victim->getHordeObject(false) : nullptr;
			h.setMeleeTargetId(goalHorde ? goalHorde->getID() : victim->getID());
		}
		if (fleeing)
		{
			// RW 0x87631F: the run-down. Lane IDLEMOTION-1: a member is ordered when its AI state is not active (RW 0x87636B: AI vslot 0x1BC, RW 0x662B3C, the
			// current state's slot 0x24), so a BUSY member (AIBusyState vtable RW 0xC274F8 slot 0x24 = RW 0x9188EB, false) is ordered again and one in an attack whose
			// own machine is idle as well; the port tested "not in an attack state"
			if (self.testStatus((unsigned)runningDown))
			{
				for (Object *m : aliveMembers(self))
				{
					AIUpdateInterface *ai = m->getAIUpdateInterface();
					if (ai && !ai->isStateActive())
					{
						ai->aiAttackObject(victim, CMD_FROM_AI);
					}
				}
			}
		}
		else if (h.isMeleeTargetReady(*victim))
		{
			h.setLocomotorGoalNone();
			return STATE_SUCCESS;
		}
		if (victim->testStatus((unsigned)CombatNames::status("NOT_IN_WORLD")) || InvisibilityManager::isStealthedAndUndetected(*victim, self.getControllingPlayer())) // RW 0x74ABBC (lane STEALTH-1)
		{
			return STATE_FAILURE;
		}
		h.setCurrentVictim(victim);
		if (!computePath(h, *victim, !m_move))
		{
			return STATE_SUCCESS;
		}
		if (!m_move)
		{
			return STATE_CONTINUE; // the existing request goes on (a kept request with no move of this state)
		}
		const StateReturnType code = m_move->update();
		return code == STATE_CONTINUE ? STATE_CONTINUE : STATE_SUCCESS;
	}
	void onExit(StateExitType) override
	{
		if (m_move)
		{
			m_move->onExit();
			m_move.reset();
		}
		m_firstApproach = false; // RW 0x74AC1D (lane ATTACKPATH-1)
		if (ai().isDestroying())
		{
			return;
		}
		HordeAIUpdate &h = hordeAi(*this);
		Object &self = *h.getObject();
		if (self.isDestroyed())
		{
			return;
		}
		self.setStatusAcrossHorde((unsigned)CombatNames::statuses().runningDownFromBehind, false); // RW 0x74AC39: RW 0x748650(0x4B, 0) (lane AIDATA-1)
		h.setDesiredSpeed(999999.0f); // RW 0xC27440
		h.mover().ignoreObstacle(PATHFIND_INVALID_ID); // RW 0x74AC57: ignoreObstacle(0) (lane ATTACKPATH-1)
		const float dx = SimMath::subf32(m_goal.x, self.getPosition()->x), dy = SimMath::subf32(m_goal.y, self.getPosition()->y);
		if (!h.isMoving() && SimMath::addf32(SimMath::mulf32(dy, dy), SimMath::mulf32(dx, dx)) < 12.5f) // RW 0xC2A058
		{
			HordeContainInterface *hci = self.getContain() ? self.getContain()->getHordeContainInterface() : nullptr;
			if (hci)
			{
				hci->setLocomoting(true);
			}
			self.setPosition(&m_goal);
			if (hci)
			{
				hci->setLocomoting(false);
			}
		}
	}
	void crc(StateHasher &h) const override
	{
		h.addBool(m_move != nullptr);
		if (m_move)
		{
			m_move->crc(h);
		}
		h.addFloat(m_prev.x);
		h.addFloat(m_prev.y);
		h.addFloat(m_prev.z);
		h.addFloat(m_goal.x);
		h.addFloat(m_goal.y);
		h.addFloat(m_goal.z);
		h.addU32(m_repathFrame);
		h.addBool(m_failed); // lane PHYS-1
		h.addU32(m_keptRequests);
		h.addBool(m_firstApproach); // lane ATTACKPATH-1
	}
	void xfer(Xfer &x) override // lane SAVE-4c (obfme:AIWorld, OpenBFME layout: S-4220)
	{
		XferVersion v{ 1, 2 }; // lane ATTACKPATH-1: version 2 adds + 0x5D
		x.xferVersion(v);
		xferMove(x, ai().mover(), m_move);
		AIXfer::coord(x, m_prev);
		AIXfer::coord(x, m_goal);
		x.xferUnsignedInt(&m_repathFrame);
		x.xferBool(&m_failed);
		x.xferUnsignedInt(&m_keptRequests);
		if (v.current >= 2)
		{
			x.xferBool(&m_firstApproach);
		}
		else if (x.isLoading())
		{
			m_firstApproach = false; // a version 1 save: the port before ATTACKPATH-1 behaved as if + 0x5D were clear
		}
	}
};

// B1 AIAttackMeleeHordeWaitState: the melee phase. Lane FLEECHASE-1 (RotWK RW 0x74697A onEnter, RW 0x74ACAD update, RW 0x746C2A onExit; BFME2 0x744F57 /
// 0x7492BD, decomp AIAttackMeleeHordeWaitState.cpp:42 / AIAttackMeleeHordeWaitStateUpdate.cpp:101, the same gates: both editions):
//   * onEnter: a HORDE_MEMBER victim is replaced by its horde (RW 0x7469DB .. 0x7469F7, RW 0x693A1A(0)); a fleeing victim (RW 0x7468D5) FAILS; one that is not ready
//     (slot 0x154) must be nearer than 40 (squared footprint edge distance RW 0x66352C against 40 * 40), 60 for a SIEGE_TOWER victim (template + 0x113 bit 5) while the
//     horde is not on layer 1 (RW 0x68BBE0), and then refreshes the readiness (slot 0x164); then the melee target id (slot 0x168, + 0x16C) is the victim's, the wait
//     ends 3 * LOGICFRAMES_PER_SECOND frames from now and the melee begins (slot 0x134);
//   * update: a victim stealthed and not detected by the horde's player (RW 0x694C0D) FAILS, a fleeing one FAILS; a ready victim begins the melee again and
//     restarts the wait, else the wait running out FAILS (WaitPath). Retail sets no current victim here (the port did);
//   * onExit: unless the horde is being destroyed (Object + 0x94 bit 0), the melee ends (slot 0x138) and the melee target id is cleared (slot 0x168(0)).
struct HordeMeleeWaitState : AIState
{
	explicit HordeMeleeWaitState(AIStateMachine &m) : AIState(m, "AIAttackMeleeHordeWaitState") {}
	unsigned m_waitUntil = 0;

	StateReturnType onEnter() override
	{
		Object *goal = machine().goalObject();
		if (victimDeadOrFleeing(goal))
		{
			return STATE_SUCCESS;
		}
		HordeAIUpdate &h = hordeAi(*this);
		Object &self = *h.getObject();
		Object *victim = goal;
		if (goal->testStatus((unsigned)CombatNames::statuses().hordeMember))
		{
			if (Object *horde = goal->getHordeObject(false))
			{
				victim = horde;
			}
		}
		if (targetFleeing(self, *victim))
		{
			return STATE_FAILURE;
		}
		if (!h.isMeleeTargetReady(*victim))
		{
			static const int kSiegeTower = CombatNames::kindOf("SIEGE_TOWER");
			const int reach = victim->isKindOf((unsigned)kSiegeTower) && AIWorld::objectLayer(self) != LAYER_GROUND ? 60 : 40;
			// RW 0x746A3E .. 0x746A56: RW 0x66352C = RW 0x6634BF(the horde's position, victim, the victim's position), x87 at PC24, the horde's radius first;
			// fild reach * reach, fcompi, jbe -> FAILURE
			if (!(CombatQueries::edgeDistanceSquared2D(self, *self.getPosition(), *victim, *victim->getPosition()) < (float)(reach * reach)))
			{
				return STATE_FAILURE;
			}
			h.refreshMeleeReadiness(*victim);
		}
		h.setMeleeTargetId(victim->getID());
		m_waitUntil = h.frame() + 3u * (unsigned)LOGICFRAMES_PER_SECOND;
		h.beginMelee(*victim);
		return STATE_CONTINUE;
	}
	StateReturnType update() override
	{
		HordeAIUpdate &h = hordeAi(*this);
		Object *victim = machine().goalObject();
		if (victimDeadOrFleeing(victim))
		{
			return STATE_SUCCESS;
		}
		Object &self = *h.getObject();
		if (InvisibilityManager::isStealthedAndUndetected(*victim, self.getControllingPlayer()) || targetFleeing(self, *victim))
		{
			return STATE_FAILURE;
		}
		if (h.isMeleeTargetReady(*victim))
		{
			h.beginMelee(*victim);
			m_waitUntil = h.frame() + 3u * (unsigned)LOGICFRAMES_PER_SECOND;
		}
		else if (h.frame() >= m_waitUntil)
		{
			return STATE_FAILURE; // the contact is over: WaitPath
		}
		// lane MOVE-2 r3: the melee behaviour's update is the contain's (RW 0x872FD8 -> 0x870A1B, HordeAIUpdate::containMeleeUpdate), not this state's
		return STATE_CONTINUE;
	}
	void onExit(StateExitType) override
	{
		if (!ai().isDestroying()) // an object being deleted: the derived AI and the modules are already gone
		{
			HordeAIUpdate &h = hordeAi(*this);
			h.endMelee();
			h.setMeleeTargetId(INVALID_ID);
		}
	}
	void crc(StateHasher &h) const override { h.addU32(m_waitUntil); }
	void xfer(Xfer &x) override // lane SAVE-4c: AIAttackMeleeHordeWaitState::xfer RW 0x7420C7 is (1, 1): the frame
	{
		XferVersion v{ 1, 1 };
		x.xferVersion(v);
		x.xferUnsignedInt(&m_waitUntil);
	}
};

// B1 AIAttackMeleeHordeWaitPathState
struct HordeMeleeWaitPathState : AIState
{
	explicit HordeMeleeWaitPathState(AIStateMachine &m) : AIState(m, "AIAttackMeleeHordeWaitPathState") {}
	unsigned m_nextCheck = 0;
	int m_failures = 0;
	StateReturnType onEnter() override
	{
		m_nextCheck = hordeAi(*this).frame() + kWaitPathRetry;
		m_failures = 0;
		return STATE_CONTINUE;
	}
	StateReturnType update() override
	{
		HordeAIUpdate &h = hordeAi(*this);
		Object *victim = machine().goalObject();
		if (victimDeadOrFleeing(victim))
		{
			return STATE_SUCCESS;
		}
		if (h.frame() < m_nextCheck)
		{
			return STATE_CONTINUE;
		}
		m_nextCheck = h.frame() + kWaitPathRetry;
		++m_failures;
		if (m_failures > 5)
		{
			return STATE_SUCCESS; // about 7 seconds without a way to the target: the attack ends
		}
		return STATE_FAILURE; // a path to the target exists (open ground): approach again
	}
	void crc(StateHasher &h) const override
	{
		h.addU32(m_nextCheck);
		h.addI32(m_failures);
	}
	void xfer(Xfer &x) override // lane SAVE-4c: AIAttackMeleeHordeWaitPathState::xfer RW 0x7420F9 is (1, 2): u32, i32 (these two)
	{
		XferVersion v{ 1, 1 };
		x.xferVersion(v);
		x.xferUnsignedInt(&m_nextCheck);
		x.xferInt(&m_failures);
	}
};
} // namespace

std::unique_ptr<AIStateMachine> HordeAIUpdate::makeHordeAttackMachine(AIAttackState *att, int meleeChoice, bool *madeMelee)
{
	std::unique_ptr<AIStateMachine> m = std::make_unique<AIStateMachine>(*this, "AIHordeMachine");
	ObjectWeapons *w = getObject()->getWeapons();
	Weapon *weapon = w ? w->currentWeapon() : nullptr;
	const bool melee = meleeChoice >= 0 ? meleeChoice != 0
	                                    : getObject()->isKindOf((unsigned)CombatNames::kinds().meleeHorde) && weapon && weapon->getTemplate() && weapon->getTemplate()->m_meleeWeapon;
	if (madeMelee)
	{
		*madeMelee = melee;
	}
	m->defineState(HORDE_SQUISH, std::make_unique<HordeSquishState>(*m), HORDE_APPROACH, MACHINE_DONE_FAILURE);
	if (melee)
	{
		m->defineState(HORDE_APPROACH, std::make_unique<HordeMeleeApproachState>(*m), HORDE_WAIT, MACHINE_DONE_FAILURE);
		m->defineState(HORDE_WAIT, std::make_unique<HordeMeleeWaitState>(*m), MACHINE_DONE_SUCCESS, HORDE_WAIT_PATH);
		m->defineState(HORDE_WAIT_PATH, std::make_unique<HordeMeleeWaitPathState>(*m), MACHINE_DONE_SUCCESS, HORDE_APPROACH);
	}
	else
	{
		m->defineState(HORDE_APPROACH, std::make_unique<AIAttackApproachState>(*m, att, false), HORDE_FIRE, MACHINE_DONE_FAILURE);
		m->defineState(HORDE_FIRE, std::make_unique<AIAttackFireState>(*m, att), HORDE_WAIT, HORDE_APPROACH);
		m->defineState(HORDE_WAIT, std::make_unique<AIWaitUntilFinishedFiringState>(*m), HORDE_APPROACH, HORDE_APPROACH);
	}
	return m;
}

HordeAIUpdate::MemberRecord &HordeAIUpdate::recordOf(ObjectID id)
{
	for (MemberRecord &r : m_records)
	{
		if (r.id == id)
		{
			return r;
		}
	}
	m_records.push_back(MemberRecord());
	m_records.back().id = id;
	return m_records.back();
}

void HordeAIUpdate::resetMeleeRuntime(int kind)
{
	m_records.clear();
	for (Object *m : membersOf()) // RW 0x990B5B: resized to the members, each initialised by RW 0x98F5A5
	{
		MemberRecord r;
		r.id = m->getID();
		r.dirty = true;
		m_records.push_back(r);
	}
	m_newTarget = kind == MeleeBehaviorModuleData::AMOEBA; // RW 0x98FE62 (the other kinds' objects have no such flag)
}

std::vector<Object *> HordeAIUpdate::membersOf() const
{
	return aliveMembers(*getObject());
}

namespace
{
// Enhanced-only: the battalion owns the stance. Do not infer it from
// individual swordsmen or from another battalion attacking the same target.
// Preserve the existing joint assault for units without a stance module.
enum class BuildingApproach { Joint, Wrap, Nearest, Hold };

BuildingApproach buildingApproach(Object &horde)
{
	const auto *stances = StancesBehavior::of(horde);
	if (!stances) return BuildingApproach::Joint;
	switch (stances->getStance())
	{
	case STANCE_AGGRESSIVE: return BuildingApproach::Wrap;
	case STANCE_HOLD_GROUND:
	case STANCE_HOLD_GROUND_MOVING: return BuildingApproach::Hold;
	default: return BuildingApproach::Nearest;
	}
}

struct AssaultFront;
}
static bool jointAssault(Object &horde, Object &target, float outer, AssaultFront *front = nullptr);

// RW 0x98FA8E
bool HordeAIUpdate::isMeleeTargetReady(Object &targetIn)
{
	Object *horde = getObject();
	Object *target = hordeOfTarget(targetIn);
	Object &t = target ? *target : targetIn;
	if ((targetIn.getID() == m_cacheTarget || t.getID() == m_cacheTarget) && frame() < m_cacheExpiry) // RW 0x86BEFB .. 0x86BF2B: the target's id or its horde's
	{
		return true;
	}
	ObjectWeapons *w = horde->getWeapons();
	Weapon *weapon = w ? w->currentWeapon() : nullptr;
	if (!weapon || !weapon->getTemplate() || !weapon->getTemplate()->m_meleeWeapon)
	{
		return false;
	}
	const float range = weapon->getTemplate()->m_attackRange;
	const bool structure = t.isKindOf((unsigned)CombatNames::kinds().structure);
	if (!structure && absF(SimMath::subf32(t.getPosition()->z, horde->getPosition()->z)) > 20.0f)
	{
		return false;
	}
	const float edge = edgeDistance(*horde, t);
	float reach = SimMath::addf32(range, 10.0f);
	if (reach < 0.1f)
	{
		reach = 0.1f;
	}
	// Enhanced-only: let the files fan out before multiple leaders reach
	// the same wall. This changes the approach, never a soldier's reach.
	if (structure && horde->logic().uber() && world().mapReady() && isAttacking() &&
		AIWorld::objectLayer(t) == LAYER_GROUND && AIWorld::objectLayer(*horde) == LAYER_GROUND)
	{
		const auto *hc = hordeContainOf(*horde);
		const auto *data = hc ? hc->meleeBehaviorData() : nullptr;
		if (data && data->m_kind == MeleeBehaviorModuleData::AMOEBA)
		{
			const float outer = data->m_outerRangeBuildings;
			const bool ordered = (attackMoveActive() || lastCommandSource() == CMD_FROM_PLAYER) && horde->getRelationship(t) == ENEMIES;
			const auto approach = ordered ? buildingApproach(*horde) : BuildingApproach::Nearest;
			const float start = SimMath::mulf32(outer, approach == BuildingApproach::Nearest ? 0.5f : 0.75f);
			if (edge >= reach && edge < start && (approach == BuildingApproach::Wrap || jointAssault(*horde, t, outer))) reach = start;
		}
	}
	const bool close = SimMath::mulf32(edge, edge) < SimMath::mulf32(reach, reach);
	// RW 0x98FA8E (read with Ghidra): the members in contain order; the first decisive one answers. A member that is not attacking (AI slot 0x1BC = the state's
	// isAttack) makes the target ready while close, unless it follows a path (then not ready); an attacking member makes it ready while close or when its goal object
	// is the target, in the target, or shares the target's container
	Object *tContainer = t.getContainedBy();
	bool ready = false;
	for (Object *m : membersOf())
	{
		AIUpdateInterface *ai = m->getAIUpdateInterface();
		if (!ai)
		{
			continue;
		}
		if (!ai->isAttacking())
		{
			if (close)
			{
				if (ai->mover().path() && ai->mover().isMoving()) // RW 0x5E2DF4 (inference: the mover is moving)
				{
					return false;
				}
				ready = true;
				break;
			}
			continue;
		}
		Object *v = ai->currentVictim();
		Object *vc = v ? v->getContainedBy() : nullptr;
		if (close || (v && (v == &t || vc == &t || (tContainer && vc == tContainer))))
		{
			ready = true;
			break;
		}
	}
	// lane FLEECHASE-1: the answer writes no cache. RW 0x86BEEA (slot 0x154) answers from + 0x16C / + 0x170 and else asks the melee behaviour (+ 0x1AC slot 0x38 =
	// RW 0x98FA8E), which stores nothing; the id is written by setMeleeTargetID (slot 0x168) and the expiry by refreshMeleeReadiness (slot 0x164) alone
	return ready;
}

enum class RankStep { Battalion, Assault, Ahead };

// Enhanced-only: two-cell infantry footprints may share their outer
// reservation during a joint assault. Treat allies approaching the same
// target as transient only for distant route planning. Never step onto
// their reserved centre. Keep the normal model clearance for infantry.
// Keep a full centre cell and check the actual distance to the other body.
static bool closeRanks(Object &m, Pathfinder &pf, const Pathfinder::CrowdStepContext &crowd, const Coord3D &p, RankStep mode = RankStep::Battalion)
{
	if (!m.getContainedBy() || crowd.above != 1 || crowd.below != 1) return false;
	const ICoord2D cell = Pathfinder::worldToCellUnclamped(&p, false);
	for (int i = cell.x - 1; i <= cell.x; ++i)
	{
		for (int j = cell.y - 1; j <= cell.y; ++j)
		{
			const auto *c = pf.getCell(LAYER_GROUND, i, j);
			if (!c || !pf.validMovementPosition(crowd.mv, c)) return false;
			for (auto *node = c->occupants(OCC_GROUND_GOAL); node; node = node->next)
			{
				if (node->owner == crowd.self) continue;
				const auto *other = m.logic().findObjectByID((ObjectID)node->owner);
				if (!other || !other->getContainedBy()) return false;
				if (other->getContainedBy() != m.getContainedBy())
				{
					const auto *leader = m.getContainedBy()->getAIUpdateInterface();
					const auto *peer = other->getContainedBy()->getAIUpdateInterface();
					if (mode == RankStep::Battalion || !leader || !peer || !leader->currentVictimId() || peer->currentVictimId() != leader->currentVictimId() ||
						m.getRelationship(*other) != ALLIES) return false;
				}
				if (mode == RankStep::Ahead && other->getAIUpdateInterface() && !other->getAIUpdateInterface()->isAttacking()) continue;
				if (i == cell.x && j == cell.y) return false;
				const auto &at = *other->getPosition();
				const float distance = SimMath::sumSquares2(SimMath::subf32(p.x, at.x), SimMath::subf32(p.y, at.y));
				const auto *a = m.getAIUpdateInterface(), *b = other->getAIUpdateInterface();
				if (!a || !b) return false;
				const float radii = SimMath::addf32(a->adapter().getGeometry().majorRadius, b->adapter().getGeometry().majorRadius);
				const float gap = SimMath::mulf32(radii, mode == RankStep::Battalion ? 0.75f : 0.56f);
				if (distance < SimMath::mulf32(gap, gap)) return false;
			}
		}
	}
	return true;
}

namespace
{
// Enhanced-only: take a shared bearing from the attacking leaders to the
// building. Outer files aim beyond the centre while the middle closes on
// the near wall. With no clear direction of approach, use the closest gaps.
struct AssaultFront
{
	Coord3D centre{};
	float x = 0.0f, y = 0.0f, offset = 0.0f;
	int count = 0;
	bool active = false;
	bool hold = false;
	bool wrap = false;
	bool screened = false;
	bool recover = false;

	static const Coord3D &origin(const Object &leader)
	{
		const auto *ai = dynamic_cast<const HordeAIUpdate *>(leader.getAIUpdateInterface());
		return ai && ai->hasBuildingApproach() ? ai->buildingApproachOrigin() : *leader.getPosition();
	}

	void add(const Object &leader)
	{
		const auto &from = hold ? origin(leader) : *leader.getPosition();
		const float dx = SimMath::subf32(centre.x, from.x), dy = SimMath::subf32(centre.y, from.y);
		// Opposite approaches do not share a front.
		if (hold && count && SimMath::addf32(SimMath::mulf32(x, dx), SimMath::mulf32(y, dy)) <= 0.0f) return;
		x = SimMath::addf32(x, dx);
		y = SimMath::addf32(y, dy);
		++count;
	}

	void plan(float size, const Object &target, const Object &horde)
	{
		if (!hold && !wrap && count < 2) return;
		float length = SimMath::length2d(x, y);
		const float threshold = SimMath::mulf32(SimMath::mulf32(size, 0.35f), SimMath::sseFromInt32(count));
		if (wrap)
		{
			const auto &from = origin(horde);
			const float dx = SimMath::subf32(centre.x, from.x), dy = SimMath::subf32(centre.y, from.y);
			if (count == 1 || length <= threshold || SimMath::addf32(SimMath::mulf32(x, dx), SimMath::mulf32(y, dy)) <= 0.0f)
			{
				x = dx;
				y = dy;
				length = SimMath::length2d(x, y);
			}
		}
		if (length == 0.0f || (!hold && !wrap && length <= threshold))
		{
			hold = false;
			return;
		}
		x = SimMath::divf32(x, length);
		y = SimMath::divf32(y, length);
		// The same half-radius marks the centre lane on each side
		// and the start of the far striking zone along the approach.
		offset = SimMath::mulf32(size, 0.5f);
		if (hold && CombatQueries::isBox(target))
		{
			// A narrow building may offer no legal contact at half its diagonal.
			const auto &shape = CombatQueries::geometry(target);
			offset = std::min(offset, std::min(shape.majorRadius, shape.minorRadius));
		}
		active = !hold;
	}

	float along(const Coord3D &p) const
	{
		return SimMath::addf32(SimMath::mulf32(x, SimMath::subf32(p.x, centre.x)), SimMath::mulf32(y, SimMath::subf32(p.y, centre.y)));
	}

	// Keep the last step as well as the planned route on the approach side.
	bool permits(const Coord3D &p) const
	{
		return !hold || along(p) <= -kCellStep;
	}

	float lateral(const Coord3D &p) const
	{
		return SimMath::subf32(SimMath::mulf32(x, SimMath::subf32(p.y, centre.y)), SimMath::mulf32(y, SimMath::subf32(p.x, centre.x)));
	}

	bool outside(const Coord3D &p) const
	{
		if (!active || along(p) >= offset) return false;
		// Behind a defensive line even the centre files need to clear it.
		// Let them take the first free opening once they reach the corner.
		if (screened) return along(p) < -offset;
		return absF(lateral(p)) >= offset;
	}
};
} // namespace

static bool jointAssault(Object &horde, Object &target, float outer, AssaultFront *front)
{
	const float size = CombatQueries::boundingCircleRadius(target);
	const float radius = SimMath::addf32(size, SimMath::mulf32(2.0f, outer));
	if (front)
	{
		front->centre = *target.getPosition();
		front->add(horde);
	}
	bool joint = false;
	for (const PartitionHit &hit : horde.logic().partition().formationNeighbors(*target.getPosition(), radius, PartitionManager::FormationKind::Leaders, &horde))
	{
		const Object &other = *hit.object;
		const auto *ai = other.getAIUpdateInterface();
		if (!ai || ai->currentVictimId() != target.getID() || !ai->isAttacking() || other.isEffectivelyDead() ||
			horde.getRelationship(other) != ALLIES) continue;
		if (!front) return true;
		joint = true;
		if (!other.isKindOf((unsigned)CombatNames::kinds().meleeHorde) || AIWorld::objectLayer(other) != LAYER_GROUND) continue;
		// A wrapping battalion must not pull defensive ranks behind it.
		if (front->hold && buildingApproach(*hit.object) != BuildingApproach::Hold) continue;
		if (front->wrap && buildingApproach(*hit.object) == BuildingApproach::Hold)
		{
			const float lead = SimMath::subf32(front->along(*other.getPosition()), front->along(*horde.getPosition()));
			if (front->along(AssaultFront::origin(other)) < 0.0f &&
				edgeDistance(horde, target) > 0.0f &&
				lead > SimMath::mulf32(SimMath::mulf32(size, 0.5f), SimMath::length2d(front->x, front->y))) front->screened = true;
		}
		front->add(other);
	}
	if (front) front->plan(size, target, horde);
	return joint;
}

namespace
{
// Plan from free striking positions. Each soldier still checks the actual
// step against current reservations, and amoebaReach controls weapon range.
struct AssaultField
{
	static constexpr int radius = 24, width = 2 * radius + 1;
	static constexpr int blocked = -2, unseen = -1;
	int cost[width][width];
	// Each reachable cell inherits the index of a free striking position.
	// Only this update's earlier choices contribute to its cost.
	unsigned short goal[width][width];
	int claimed[width * width] = {};
	std::unique_ptr<AssaultField> alternate;
	ICoord2D origin;
	bool mobile = false;
	const ThingTemplate *kind = nullptr;
	const WeaponTemplate *weapon = nullptr;
	PathfindMovement movement;

	bool matches(const Object &m, const WeaponTemplate *w, const PathfindMovement &mv) const
	{
		return kind == m.getTemplate() && weapon == w && movement.surf == mv.surf && movement.b4 == mv.b4 &&
			movement.b5 == mv.b5 && movement.i8 == mv.i8 && movement.bC == mv.bC;
	}

	void build(Object &m, Object &target, const WeaponTemplate *w, Pathfinder &pf, const Pathfinder::CrowdStepContext &crowd,
		const std::vector<Object *> &defenders, const AssaultFront &front)
	{
		mobile = isHordeObject(target);
		kind = m.getTemplate();
		weapon = w;
		movement = crowd.mv;
		const Coord3D &at = *target.getPosition();
		origin = Pathfinder::worldToCellUnclamped(&at, false);
		origin.x -= radius;
		origin.y -= radius;
		ICoord2D queue[width * width];
		int count = 0;
		ObjectWeapons *weapons = m.getWeapons();
		const auto position = [&](int x, int y) {
			return Coord3D{SimMath::sseFromInt32((origin.x + x) * 10), SimMath::sseFromInt32((origin.y + y) * 10), m.getPosition()->z};
		};
		for (int x = 0; x < width; ++x)
		{
			for (int y = 0; y < width; ++y)
				cost[x][y] = front.permits(position(x, y)) &&
					closeRanks(m, pf, crowd, position(x, y), RankStep::Ahead) ? unseen : blocked;
		}

		// Enhanced-only: a horde's centre has no weapon target. Seed from
		// the living soldiers' footprints instead. Limit the expensive weapon
		// checks to their reach boxes and enqueue each striking cell once.
		const float range = weapons->currentAttackRangeNoTarget();
		const auto seed = [&](Object &victim) {
			const auto &where = *victim.getPosition();
			const float reach = SimMath::addf32(CombatQueries::boundingCircleRadius(victim), range);
			// Two footprint cells, outer ring and cell rounding.
			const float margin = SimMath::addf32(reach, 40.0f);
			const int extent = SimMath::fistp32(SimMath::mulf32(margin, 0.1f)) + 1;
			const auto centre = Pathfinder::worldToCellUnclamped(&where, false);
			const int cx = centre.x - origin.x, cy = centre.y - origin.y;
			for (int x = std::max(0, cx - extent); x <= std::min(width - 1, cx + extent); ++x)
			{
				for (int y = std::max(0, cy - extent); y <= std::min(width - 1, cy + extent); ++y)
				{
					if (cost[x][y] != unseen) continue;
					const Coord3D p = position(x, y);
					if (absF(SimMath::subf32(p.x, where.x)) > margin || absF(SimMath::subf32(p.y, where.y)) > margin) continue;
					if (front.hold && front.along(p) > -front.offset) continue;
					if (!weapons->isWithinAttackRangeFrom(p, &victim, where, 0.0f, true) || !closeRanks(m, pf, crowd, p, RankStep::Assault)) continue;
					cost[x][y] = 0;
					goal[x][y] = static_cast<unsigned short>(x * width + y);
					queue[count++] = {x, y};
				}
			}
		};
		if (mobile)
		{
			for (Object *enemy : defenders)
			{
				if (enemy->isInWorld() && CombatQueries::isAlive(*enemy) && AIWorld::objectLayer(*enemy) == LAYER_GROUND &&
					m.getRelationship(*enemy) == ENEMIES && !InvisibilityManager::isStealthedAndUndetected(*enemy, m.getControllingPlayer()))
					seed(*enemy);
			}
		}
		else seed(target);
		// The first entries in the queue are still the legal striking cells
		// after the flood. Reuse them and the terrain checks for the far side.
		flood(queue, count);
		if (front.recover)
		{
			// A late change to Hold can leave idle files past the corners.
			// Route them back to open ground on the approach side, even if
			// every striking position is taken. Never feed these routes to
			// near-side reserves or soldiers already swinging.
			alternate = std::make_unique<AssaultField>();
			alternate->origin = origin;
			int exits = 0;
			for (int x = 0; x < width; ++x)
			{
				for (int y = 0; y < width; ++y)
				{
					const auto p = position(x, y);
					if (!front.permits(p))
						alternate->cost[x][y] = closeRanks(m, pf, crowd, p, RankStep::Ahead) ? unseen : blocked;
					else if (cost[x][y] == blocked)
						alternate->cost[x][y] = blocked;
					else
					{
						alternate->cost[x][y] = 0;
						alternate->goal[x][y] = static_cast<unsigned short>(x * width + y);
						queue[exits++] = {x, y};
					}
				}
			}
			alternate->flood(queue, exits);
			return;
		}
		if (!front.active) return;
		int usable = 0;
		for (int i = 0; i < count; ++i)
		{
			const auto v = queue[i];
			if (front.along(position(v.x, v.y)) >= front.offset) queue[usable++] = v;
		}
		if (!usable) return;
		alternate = std::make_unique<AssaultField>();
		alternate->origin = origin;
		for (int x = 0; x < width; ++x)
			for (int y = 0; y < width; ++y)
				alternate->cost[x][y] = cost[x][y] == blocked ? blocked : unseen;
		for (int i = 0; i < usable; ++i)
		{
			const auto &v = queue[i];
			alternate->goal[v.x][v.y] = goal[v.x][v.y];
			alternate->cost[v.x][v.y] = 0;
		}
		alternate->flood(queue, usable);
	}

	void flood(ICoord2D *queue, int count)
	{
		for (int i = 0; i < count; ++i)
		{
			const auto &v = queue[i];
			for (int x = std::max(0, v.x - 1); x <= std::min(v.x + 1, width - 1); ++x)
			{
				for (int y = std::max(0, v.y - 1); y <= std::min(v.y + 1, width - 1); ++y)
				{
					if (cost[x][y] != unseen) continue;
					cost[x][y] = cost[v.x][v.y] + 1;
					goal[x][y] = goal[v.x][v.y];
					queue[count++] = {x, y};
				}
			}
		}
	}

	bool covers(const ICoord2D &cell) const
	{
		return std::abs(cell.x - origin.x - radius) < radius && std::abs(cell.y - origin.y - radius) < radius;
	}

	int distance(int x, int y) const
	{
		x -= origin.x;
		y -= origin.y;
		return x < 0 || y < 0 || x >= width || y >= width ? blocked : cost[x][y];
	}

	// A model can start inside another battalion's reservation. The
	// blocked marker is not a distance. Count the first reachable ring,
	// including a short step out of the occupied footprint.
	int approachDistance(const ICoord2D &p, ICoord2D &exit) const
	{
		const int here = distance(p.x, p.y);
		if (here != blocked) return here;
		for (int ring = 1; ring <= 3; ++ring)
		{
			int nearest = unseen;
			for (int x = -ring; x <= ring; ++x)
				for (int y = -ring; y <= ring; ++y)
				{
					if (std::max(std::abs(x), std::abs(y)) != ring) continue;
					const int d = distance(p.x + x, p.y + y);
					if (d < 0 || (nearest != unseen && nearest <= d + ring)) continue;
					nearest = d + ring;
					if (ring > 1) exit = {x, y};
				}
			if (nearest != unseen) return ring == 1 ? here : nearest;
		}
		return unseen;
	}

	bool leaveFootprint(Object &m, AIUpdateInterface &ai, Pathfinder &pf, const Pathfinder::CrowdStepContext &crowd,
		const AssaultFront &front, const ICoord2D &exit, Coord3D &bestPos, ICoord2D &delta) const
	{
		const auto &start = *m.getPosition();
		int best = exit.x * exit.x + exit.y * exit.y;
		bool found = false;
		for (int x = -1; x <= 1; ++x)
			for (int y = -1; y <= 1; ++y)
			{
				const int dx = exit.x - x, dy = exit.y - y;
				if (dx * dx + dy * dy >= best) continue;
				const Coord3D p{SimMath::addf32(start.x, SimMath::sseFromInt32(x * 10)),
					SimMath::addf32(start.y, SimMath::sseFromInt32(y * 10)), start.z};
				if (!front.permits(p) || !pf.crowdingAllowsStep(crowd, ai.adapter(), p) || !ai.mover().stepValid(start, p)) continue;
				best = dx * dx + dy * dy;
				bestPos = p;
				delta = {x, y};
				found = true;
			}
		return found;
	}

	bool step(Object &m, AIUpdateInterface &ai, Pathfinder &pf, const Pathfinder::CrowdStepContext &crowd, const ICoord2D &cell,
		const int history[][2], int size, Coord3D &bestPos, ICoord2D &delta, const AssaultFront *screen = nullptr)
	{
		const Coord3D &start = *m.getPosition();
		const auto &here = crowd.here;
		const int prev = distance(here.x, here.y);
		// A friendly line ahead can fill the wall long before our rear
		// files arrive. Prefer the outside shoulder within two building
		// radii. This bias is less than one step and cannot open a blocked cell.
		const float side = screen ? screen->lateral(start) : 0.0f;
		const bool peel = screen && screen->along(start) < -screen->offset &&
			absF(side) < SimMath::mulf32(screen->offset, 4.0f);
		const float *face = m.getBasis();
		int best = width * width * 128;
		bool found = false;
		for (int dx = -1; dx <= 1; ++dx)
		{
			for (int dy = -1; dy <= 1; ++dy)
			{
				if (!dx && !dy) continue;
				const int value = distance(here.x + dx, here.y + dy);
				if (value < 0 || (prev > 0 && value > prev)) continue;
				// Keep heading on equal routes. Let a file sidestep around a
				// moving line. At a stationary wall prefer forward passes to
				// avoid undoing a sideways hop when the field is rebuilt.
				const float tx = SimMath::sseFromInt32(dx), ty = SimMath::sseFromInt32(dy);
				const float ahead = SimMath::addf32(SimMath::mulf32(tx, face[0]), SimMath::mulf32(ty, face[3]));
				const float align = dx && dy ? SimMath::mulf32(ahead, 0.70710677f) : ahead;
				if (prev > 0 && value == prev && align < (mobile ? -0.1f : 0.45f)) continue;
				// One step costs 128. Prefer another gap over queuing behind a
				// file, but keep the only available route through a narrow gate.
				const int seat = goal[here.x + dx - origin.x][here.y + dy - origin.y];
				const int turn = 64 - SimMath::fistp32(SimMath::mulf32(align, 60.0f));
				// A gap on a moving line can close before a second soldier
				// arrives. Accept a one-cell detour to reach a different file.
				const int queueCost = mobile ? 176 : 96;
				int score = value * 128 + queueCost * claimed[seat] + turn;
				if (peel)
				{
					const float across = SimMath::subf32(SimMath::mulf32(screen->x, ty), SimMath::mulf32(screen->y, tx));
					const float out = side < 0.0f ? -across : across;
					score -= SimMath::fistp32(SimMath::mulf32(out, 80.0f));
				}
				if (score >= best) continue;
				bool repeated = false;
				for (int k = 0; k < size; ++k)
					if (cell.x + dx == history[k][0] && cell.y + dy == history[k][1]) repeated = true;
				if (repeated) continue;
				const Coord3D p{ SimMath::addf32(start.x, SimMath::sseFromInt32(dx * 10)), SimMath::addf32(start.y, SimMath::sseFromInt32(dy * 10)), start.z };
				if (!pf.crowdingAllowsStep(crowd, ai.adapter(), p) && !closeRanks(m, pf, crowd, p, RankStep::Assault)) continue;
				best = score;
				bestPos = p;
				// Round a forward turn inside the selected cell. Never shorten
				// the final step into range or cut through an occupied corner.
				if (value > 0 && align > 0.0f && align < 0.98f)
				{
					const float carry = SimMath::mulf32(0.4f, dx && dy ? 14.1421356f : kCellStep);
					const auto advance = [&](float at, float dir, float facing) {
						return SimMath::addf32(at, SimMath::addf32(SimMath::mulf32(dir, 6.0f), SimMath::mulf32(facing, carry)));
					};
					const Coord3D eased{advance(start.x, tx, face[0]), advance(start.y, ty, face[3]), start.z};
					const auto next = Pathfinder::worldToCellUnclamped(&eased, false);
					if (next.x == here.x + dx && next.y == here.y + dy &&
						(pf.crowdingAllowsStep(crowd, ai.adapter(), eased) || closeRanks(m, pf, crowd, eased, RankStep::Assault)))
						bestPos = eased;
				}
				delta = {dx, dy};
				found = true;
			}
		}
		if (found) ++claimed[goal[here.x + delta.x - origin.x][here.y + delta.y - origin.y]];
		return found;
	}
};
} // namespace

// Enhanced-only: spread melee soldiers around the reachable perimeter of a
// structure when working alone or beyond the shared field.
// Search in increasing step count, breaking ties by displacement and then
// fixed cell order. Each cell is visited once. Only reserve the first step,
// so the next soldier sees it and a moving guard can change the route.
static bool nextAttackStep(Object &member, Object &target, AIUpdateInterface &ai, Pathfinder &pf, const Pathfinder::CrowdStepContext &crowd,
	const Coord3D &center, float outer, Coord3D &next, ICoord2D &offset)
{
	ObjectWeapons *weapons = member.getWeapons();
	const Weapon *weapon = weapons ? weapons->currentWeapon() : nullptr;
	if (!weapon || !weapon->getTemplate() || !weapon->getTemplate()->m_meleeWeapon)
		return false;
	const Coord3D &start = *member.getPosition();
	const auto position = [&](int x, int y) {
		return Coord3D{ SimMath::addf32(start.x, SimMath::sseFromInt32(x * 10)), SimMath::addf32(start.y, SimMath::sseFromInt32(y * 10)), start.z };
	};
	constexpr int limit = 12, width = 2 * limit + 1;
	struct Node
	{
		int x, y, depth, firstX, firstY;
	};
	Node queue[width * width];
	bool seen[width][width] = {};
	queue[0] = {0, 0, 0, 0, 0};
	seen[limit][limit] = true;
	int count = 1, bestDepth = limit + 1, bestDistance = width * width;
	const float outerSqr = SimMath::mulf32(outer, outer);
	for (int i = 0; i < count; ++i)
	{
		const Node &v = queue[i];
		if (v.depth >= bestDepth) break;
		for (int dx = -1; dx <= 1; ++dx)
		{
			for (int dy = -1; dy <= 1; ++dy)
			{
				const int x = v.x + dx, y = v.y + dy;
				if (seen[limit + x][limit + y]) continue;
				seen[limit + x][limit + y] = true;
				const Coord3D p = position(x, y);
				const float sx = SimMath::subf32(p.x, center.x), sy = SimMath::subf32(p.y, center.y);
				if (SimMath::sumSquares3(sx, sy, 0.0f) > outerSqr ||
					(!pf.crowdingAllowsStep(crowd, ai.adapter(), p) && !closeRanks(member, pf, crowd, p))) continue;
				const int firstX = v.depth ? v.firstX : x, firstY = v.depth ? v.firstY : y;
				const int dist = x * x + y * y;
				if (dist < bestDistance && weapons->isWithinAttackRangeFrom(p, &target, *target.getPosition(), 0.0f, true))
				{
					bestDistance = dist;
					bestDepth = v.depth + 1;
					offset = {firstX, firstY};
				}
				else if (v.depth + 1 < limit && v.depth + 1 < bestDepth)
				{
					queue[count++] = {x, y, v.depth + 1, firstX, firstY};
				}
			}
		}
	}
	if (bestDepth > limit) return false;
	next = position(offset.x, offset.y);
	return true;
}

static bool aiSlot1B8(Object &m);
static Object *amoebaReach(Object &m, Object &target);
static std::vector<Object *> amoebaReachCandidates(Object &target);
static Object *amoebaReachAmong(Object &m, const std::vector<Object *> &cands);
static bool amoebaAttack(Object &m, Object &victim);

// RW 0x86D75E (the target changes) + Amoeba onNewTarget (RW 0x99006A)
void HordeAIUpdate::beginMelee(Object &targetIn)
{
	Object *target = hordeOfTarget(targetIn);
	Object &t = target ? *target : targetIn;
	if (m_engagedTarget == t.getID())
	{
		return;
	}
	m_engagedTarget = t.getID();
	Object *horde = getObject();
	// Enhanced-only: the leader recentres on its files every update. Retain
	// the original approach for this engagement, including a late stance change.
	m_hasBuildingApproach = horde->logic().uber() && (lastCommandSource() == CMD_FROM_PLAYER || attackMoveActive()) &&
		t.isKindOf((unsigned)CombatNames::kinds().structure) && horde->getRelationship(t) == ENEMIES &&
		AIWorld::objectLayer(*horde) == LAYER_GROUND && AIWorld::objectLayer(t) == LAYER_GROUND && StancesBehavior::of(*horde);
	if (m_hasBuildingApproach) m_buildingApproachOrigin = *horde->getPosition();
	if (HordeContain *hc = hordeContainOf(*horde))
	{
		hc->setMeleeEngaged(true);
	}
	const unsigned delayUntilIdle = [&]() -> unsigned {
		if (HordeContain *hc = hordeContainOf(*horde))
		{
			if (hc->meleeBehaviorData()) // lane INTEG-1: a stance's MeleeBehavior (slot 0x260) replaces the module data's
			{
				return hc->meleeBehaviorData()->m_delayUntilIdle;
			}
		}
		return 2u * (unsigned)LOGICFRAMES_PER_SECOND;
	}();
	// MeleeBehavior::onNewTarget: Amoeba RW 0x99006A / HoldGround RW 0x98BA04 (read with Ghidra)
	m_records.clear();
	m_newTarget = true;
	const MeleeBehaviorModuleData *mb = hordeContainOf(*horde) ? hordeContainOf(*horde)->meleeBehaviorData() : nullptr;
	const bool holdGround = mb && mb->m_kind == MeleeBehaviorModuleData::HOLD_GROUND;
	for (Object *m : membersOf())
	{
		AIUpdateInterface *ai = m->getAIUpdateInterface();
		if (!ai)
		{
			continue;
		}
		MemberRecord &r = recordOf(m->getID());
		r.dest = *m->getPosition();
		r.hasDest = true;
		r.dirty = true;
		r.historyCount = 0;
		r.timer = delayUntilIdle;
		r.idle = false;
		if (!holdGround && ai->mover().goalType() == AIGOAL_EXPLICIT_WITH_PATH && ai->mover().path())
		{
			continue; // a member following a path keeps its order
		}
		if (!m->testStatus((unsigned)CombatNames::statuses().isMeleeAttacking) && !aiSlot1B8(*m))
		{
			ai->aiIdle(CMD_FROM_AI);
		}
		if (!holdGround)
		{
			ai->setLocomotorGoalNone(); // AI slot 0x220
		}
	}
	if (holdGround)
	{
		holdGroundTick(t); // RW 0x98BA04 ends with RW 0x69675C on every member
	}
}

// RW 0x86C0F9
void HordeAIUpdate::endMelee()
{
	if (m_engagedTarget == 0)
	{
		return;
	}
	m_engagedTarget = 0;
	m_hasBuildingApproach = false;
	m_cacheTarget = 0;
	m_cacheExpiry = 0;
	m_records.clear();
	if (HordeContain *hc = hordeContainOf(*getObject()))
	{
		hc->setMeleeEngaged(false);
	}
}

// RW 0x6F2956 (the Amoeba reach check, RW 0x98F311): the enemy of `target` (its horde) nearest to `m` (RW 0x66352C: the squared nonnegative footprint edge distance) within the member's weapon range.
// RW scans pathfinder cells in rings out to floor(range * 0.1 + 0.1); INFERENCE (S-588): the candidates are the target and its members, ties to the lower id.
static Object *amoebaReach(Object &m, Object &target)
{
	ObjectWeapons *w = m.getWeapons();
	Weapon *weapon = w ? w->currentWeapon() : nullptr;
	if (!weapon || !weapon->getTemplate() || !weapon->getTemplate()->m_meleeWeapon)
	{
		return nullptr;
	}
	return amoebaReachAmong(m, amoebaReachCandidates(target));
}

// the reach check's candidates: the target's living members, then the target itself when it is alive and not a horde object
static std::vector<Object *> amoebaReachCandidates(Object &target)
{
	std::vector<Object *> cands = aliveMembers(target);
	if (CombatQueries::isAlive(target) && !isHordeObject(target))
	{
		cands.push_back(&target);
	}
	return cands;
}

static Object *amoebaReachAmong(Object &m, const std::vector<Object *> &cands)
{
	ObjectWeapons *w = m.getWeapons();
	Weapon *weapon = w ? w->currentWeapon() : nullptr;
	if (!weapon || !weapon->getTemplate() || !weapon->getTemplate()->m_meleeWeapon)
	{
		return nullptr;
	}
	Object *best = nullptr;
	float bestD = 0.0f;
	// lane UBER-3W (Uber only): the distance first, and the weapon range (its bonus, its reach: 2.5% of a one-thread 30,000-troop clash frame, once per member
	// and candidate) only for a candidate that would beat the best so far; the nearest enemy in range is the same. Uber because the range test leaves the
	// melee reach it computed in the weapon's range host, which then holds another candidate's value (every reader but a point target's sets it first)
	const bool rangeLast = m.logic().uber();
	// performance (the same answers): the weapon's bonus is the attacker's alone, so it is computed once for the candidates, not per range test
	WeaponBonus bonus;
	bool haveBonus = false;
	auto inRange = [&](Object &e) {
		if (!haveBonus)
		{
			haveBonus = true;
			if (!w->currentWeaponBonus(bonus))
			{
				return false;
			}
		}
		return w->isWithinAttackRangeWithBonus(e, bonus);
	};
	ObjectID sacrificeTarget = INVALID_ID;
	if (m.testStatus((unsigned)CombatNames::status("BLOODTHIRSTY")))
	{
		if (Object *horde = m.getHordeObject(false))
		{
			if (BloodthirstyUpdate *bloodthirsty = BloodthirstyUpdate::find(*horde))
			{
				sacrificeTarget = bloodthirsty->bestTargetID();
			}
		}
	}
	for (Object *e : cands)
	{
		// RW 0x6F2956: the recorded victim or an object it produced bypasses the relationship veto.
		const bool sacrifice = sacrificeTarget != INVALID_ID && (e->getID() == sacrificeTarget || e->getProducerID() == sacrificeTarget);
		// merge queue q24: RW 0x6F2956 finds its candidates in the pathfinder's cells, so an occupant ENCLOSED in the target (a garrison's or transport's rider,
		// out of the world: RW 0x865D3D -> 0x68C18F) is never one; the member list stands in for the cell scan of a horde only
		if (!e->isInWorld())
		{
			continue;
		}
		if (rangeLast)
		{
			if (!CombatQueries::isAlive(*e) || (!sacrifice && m.getRelationship(*e) != ENEMIES))
			{
				continue;
			}
			const float d2 = CombatQueries::edgeDistanceSquared2D(m, *m.getPosition(), *e, *e->getPosition()); // RW 0x66352C
			if (best && !(d2 < bestD || (d2 == bestD && e->getID() < best->getID())))
			{
				continue;
			}
			if (!inRange(*e))
			{
				continue;
			}
			best = e;
			bestD = d2;
			continue;
		}
		// lane UBER-2B: a candidate of a list built before this member (the Uber tick's) may have died since; a fresh list holds only living ones
		if (!CombatQueries::isAlive(*e) || (!sacrifice && m.getRelationship(*e) != ENEMIES) || !inRange(*e))
		{
			continue;
		}
		const float d2 = CombatQueries::edgeDistanceSquared2D(m, *m.getPosition(), *e, *e->getPosition()); // RW 0x66352C
		if (!best || d2 < bestD || (d2 == bestD && e->getID() < best->getID()))
		{
			best = e;
			bestD = d2;
		}
	}
	return best;
}

// AI slot 0x1B8 (RW 0x6643FC): a dead unit answers yes; a HORDE_MEMBER whose horde's AI answers yes answers yes; else the current state's slot 0x20, isIdle (the readiness
// RW 0x98FA8E pairs it with slot 0x1BC, isAttack)
static bool aiSlot1B8(Object &m)
{
	if (m.isEffectivelyDead())
	{
		return true;
	}
	if (m.testStatus((unsigned)CombatNames::statuses().hordeMember) && m.getContainedBy())
	{
		if (AIUpdateInterface *h = m.getContainedBy()->getAIUpdateInterface())
		{
			if (h->isIdle())
			{
				return true;
			}
		}
	}
	AIUpdateInterface *ai = m.getAIUpdateInterface();
	return !ai || ai->isIdle();
}

// RW 0x98F327: a member with a MeleeWeapon attacks `victim` (AI RW 0x66D658) and its locomotor goal is cleared (AI vslot 0x220)
static bool amoebaAttack(Object &m, Object &victim)
{
	AIUpdateInterface *ai = m.getAIUpdateInterface();
	ObjectWeapons *w = m.getWeapons();
	Weapon *weapon = w ? w->currentWeapon() : nullptr;
	if (!ai || !weapon || !weapon->getTemplate() || !weapon->getTemplate()->m_meleeWeapon)
	{
		return false;
	}
	// RW 0x66D658: a unit already in an attack state only changes its goal object (no restart); otherwise a new attack order. INFERENCE (S-588): the port keeps an
	// attack on the same victim untouched and restarts it for another victim (no retarget call in this tree)
	if (ai->isAttacking() && ai->currentVictim() == &victim)
	{
		return false;
	}
	const bool ok = ai->aiAttackObject(&victim, CMD_FROM_AI);
	ai->setLocomotorGoalNone();
	return ok;
}

// RW 0x86F18F (HordeContainInterface slot 0x98, called by the Amoeba update with the horde object): the horde object moves to the member nearest to the members' centroid
// whose position is valid for the horde (RW 0x6EA4E7). INFERENCE (S-588): the first list RW sums (contain + 0x54 entries) is not read; the validity test is the pathfinder's.
void HordeAIUpdate::recentreOnMembers()
{
	Object *horde = getObject();
	const std::vector<Object *> ms = membersOf();
	if (ms.empty())
	{
		return;
	}
	float sx = 0.0f, sy = 0.0f, sz = 0.0f;
	for (Object *m : ms)
	{
		sx = SimMath::addf32(m->getPosition()->x, sx);
		sy = SimMath::addf32(m->getPosition()->y, sy);
		sz = SimMath::addf32(m->getPosition()->z, sz);
	}
	const float inv = SimMath::divf32(1.0f, SimMath::sseFromInt32((int)ms.size()));
	const float cx = SimMath::mulf32(inv, sx), cy = SimMath::mulf32(sy, inv), cz = SimMath::mulf32(sz, inv);
	float best = -1.0f; // RW 0xBD19DC
	Coord3D pos = *horde->getPosition();
	PathfindLayerEnum layer = LAYER_GROUND; // lane WALLHORDE-1: the winner's layer, the ground when none wins (RW 0x86F18F)
	for (Object *m : ms)
	{
		Coord3D p = *m->getPosition();
		if (world().mapReady() && !world().pathfinder().validMovementPosition(&adapter(), locomotorInfo(), adapter().getLayer(), &p))
		{
			continue;
		}
		const float dx = SimMath::subf32(p.x, cx), dy = SimMath::subf32(p.y, cy), dz = SimMath::subf32(p.z, cz);
		const float d = SimMath::addf32(SimMath::addf32(SimMath::mulf32(dz, dz), SimMath::mulf32(dy, dy)), SimMath::mulf32(dx, dx));
		if (best < 0.0f || d < best)
		{
			best = d;
			pos = *m->getPosition();
			const AIUpdateInterface *mai = m->getAIUpdateInterface();
			layer = mai ? mai->adapter().getLayer() : LAYER_GROUND;
		}
	}
	if (best >= 0.0f)
	{
		// RW 0x70C201 (Object::setPosition): only the horde object moves; the port's contain would carry the members along unless it is told the move is the horde's own
		HordeContainInterface *hci = horde->getContain() ? horde->getContain()->getHordeContainInterface() : nullptr;
		if (hci)
		{
			hci->setLocomoting(true);
		}
		horde->setPosition(&pos);
		if (hci)
		{
			hci->setLocomoting(false);
		}
	}
	setLayer(layer); // lane WALLHORDE-1: RW 0x86F18F always sets the layer after the move (BFME2 0x86BEAC), the ground when no member qualified
}

// lane MOVE-2 r3: RW 0x870A1B (read with Ghidra)
void HordeAIUpdate::containMeleeUpdate()
{
	if (m_engagedTarget == 0)
	{
		return;
	}
	Object *target = getObject()->logic().findObjectByID(m_engagedTarget);
	if (!target)
	{
		endMelee(); // slot 0x138 (RW 0x86C0F9), + 0x2A0 = 0
		return;
	}
	meleeTick(*target); // the melee behaviour's slot 0x14
	// the horde faces the target's container when it has one (target + 0x27C), else the target: its orientation plus the relative angle (RW 0x4B3D8D, 0x70C31E)
	Object *look = target->getContainedBy() ? target->getContainedBy() : target;
	Object *horde = getObject();
	const float rel = emotionRelAngle(*horde, *look->getPosition());
	// RW 0x70C31E turns the horde object only; the port's contain would carry the members along unless it is told the move is the horde's own (as recentreOnMembers)
	HordeContainInterface *hci = horde->getContain() ? horde->getContain()->getHordeContainInterface() : nullptr;
	if (hci)
	{
		hci->setLocomoting(true);
	}
	horde->setOrientation(SimMath::addf32(rel, horde->getOrientation()));
	if (hci)
	{
		hci->setLocomoting(false);
	}
}

bool HordeAIUpdate::meleeDestination(ObjectID member, Coord3D &out) const
{
	const HordeContain *hc = hordeContainOf(*const_cast<HordeAIUpdate *>(this)->getObject());
	const MeleeBehaviorModuleData *mb = hc ? hc->meleeBehaviorData() : nullptr;
	if (!mb || mb->m_kind != MeleeBehaviorModuleData::AMOEBA)
	{
		return false; // HoldGround RW 0x8F8014 (and the unported Swarm): no destination
	}
	for (const MemberRecord &r : m_records)
	{
		if (r.id == member)
		{
			if (!r.hasDest)
			{
				return false;
			}
			out = r.dest;
			return true;
		}
	}
	return false;
}

bool HordeAIUpdate::meleeAlwaysTurns() const
{
	const HordeContain *hc = hordeContainOf(*const_cast<HordeAIUpdate *>(this)->getObject());
	const MeleeBehaviorModuleData *mb = hc ? hc->meleeBehaviorData() : nullptr;
	return mb && mb->m_kind == MeleeBehaviorModuleData::AMOEBA;
}

// Enhanced-only: a soldier waiting for a building approach can clear
// a defender in its way without changing the battalion's target.
static Object *buildingBlocker(Object &member, Object &target, float outer)
{
	using namespace SimMath;
	auto *weapons = member.getWeapons();
	auto *weapon = weapons ? weapons->currentWeapon() : nullptr;
	if (!weapon || !weapon->getTemplate() || !weapon->getTemplate()->m_meleeWeapon ||
		!member.hasRecordedTransform() || !CombatQueries::isAbleToAttack(member)) return nullptr;
	const auto &a = member.getPreviousPosition(), &b = member.getRecordedPosition();
	if (a.x != b.x || a.y != b.y || edgeDistance(member, target) > outer) return nullptr;
	const auto &here = *member.getPosition();
	const float dx = subf32(target.getPosition()->x, here.x), dy = subf32(target.getPosition()->y, here.y);
	const float lengthSqr = sumSquares2(dx, dy);
	const float own = CombatQueries::boundingCircleRadius(member);
	const float scan = addf32(weapons->currentAttackRange(), addf32(own, mulf32(2.0f, HordeContain::kMaxMemberRadius)));
	Object *best = nullptr;
	float nearest = 0.0f;
	for (const auto &hit : member.logic().partition().formationNeighbors(here, scan, PartitionManager::FormationKind::Models, &member))
	{
		auto &other = *hit.object;
		const auto *parent = other.getContainedBy();
		if (!parent || !isHordeObject(*parent) || parent->getContainedBy() ||
			!CombatQueries::isAttackable(other) || member.getRelationship(other) != ENEMIES ||
			AIWorld::objectLayer(other) != LAYER_GROUND) continue;
		const float x = subf32(other.getPosition()->x, here.x), y = subf32(other.getPosition()->y, here.y);
		const float along = addf32(mulf32(x, dx), mulf32(y, dy));
		// Only a body intersecting the approach segment qualifies.
		// Ignore enemies behind this soldier or off to either side.
		if (along <= 0.0f || along >= lengthSqr) continue;
		const float cross = subf32(mulf32(x, dy), mulf32(y, dx));
		const float gap = addf32(own, CombatQueries::boundingCircleRadius(other));
		if (mulf32(cross, cross) >= mulf32(lengthSqr, mulf32(gap, gap))) continue;
		const float d = sumSquares2(x, y);
		if (best && (d > nearest || (d == nearest && other.getID() >= best->getID()))) continue;
		if (InvisibilityManager::isStealthedAndUndetected(other, member.getControllingPlayer()) ||
			!weapons->isWithinAttackRange(other) || !weapons->canAttackObject(other, CMD_FROM_AI, false)) continue;
		best = &other;
		nearest = d;
	}
	return best;
}

// RW 0x9902A1: the Amoeba per-frame update (read with Ghidra). See the stop line S-588 for what is inference.
void HordeAIUpdate::meleeTick(Object &targetIn)
{
	Object *horde = getObject();
	Object *targetHorde = hordeOfTarget(targetIn);
	Object &target = targetHorde ? *targetHorde : targetIn;
	HordeContain *hc = hordeContainOf(*horde);
	if (!hc)
	{
		return;
	}
	const MeleeBehaviorModuleData *data = hc->meleeBehaviorData();
	const MeleeBehaviorModuleData::Kind kind = data ? data->m_kind : MeleeBehaviorModuleData::SWARM; // the contain makes Swarm without MeleeBehavior (RW 0x872A16)
	if (kind == MeleeBehaviorModuleData::HOLD_GROUND)
	{
		holdGroundTick(target);
		return;
	}
	if (kind != MeleeBehaviorModuleData::AMOEBA)
	{
		swarmTick(target);
		return;
	}
	const MeleeBehaviorModuleData &amoeba = *data;
	GameLogic &logic = horde->logic();
	const CombatNames::Status &st = CombatNames::statuses();
	recentreOnMembers(); // HordeContainInterface slot 0x98(horde)
	struct Cand
	{
		float key;
		Object *m;
	};
	std::vector<Cand> cands;
	size_t attacking = 0;
	for (Object *m : membersOf())
	{
		AIUpdateInterface *ai = m->getAIUpdateInterface();
		if (!ai || ai->locomotorHost().physicsMotionDisabled())
		{
			continue;
		}
		MemberRecord &rec = recordOf(m->getID());
		if (ai->mover().goalType() == AIGOAL_EXPLICIT_WITH_PATH && ai->mover().path())
		{
			rec.historyCount = 0; // path-busy (RW +0x10 = 0, dirty)
			rec.dirty = true;
			continue;
		}
		if (m->testStatus((unsigned)st.isMeleeAttacking))
		{
			if (ai->currentVictimId() == target.getID()) ++attacking;
			continue;
		}
		if (m->testStatus((unsigned)st.uncontrollablyScared)) continue;
		if (!aiSlot1B8(*m)) // AI slot 0x1B8
		{
			ai->aiIdle(CMD_FROM_AI);
			rec.dest = *m->getPosition();
			rec.historyCount = 0;
			rec.hasDest = true;
			rec.dirty = true;
		}
		// RW 0x6CA525 (this = the member): max(0, dist2D - member radius)^2
		float d = SimMath::subf32((float)SimMath::length2d(SimMath::subf32(m->getPosition()->x, target.getPosition()->x), SimMath::subf32(m->getPosition()->y, target.getPosition()->y)),
			CombatQueries::boundingCircleRadius(*m));
		cands.push_back(Cand{ d >= 0.0f ? SimMath::mulf32(d, d) : 0.0f, m });
	}
	// RW 0x99025B: MSVC std::sort; at most 32 entries it is an insertion sort, i.e. stable
	std::stable_sort(cands.begin(), cands.end(), [](const Cand &a, const Cand &b) { return a.key < b.key; });
	const bool newTarget = m_newTarget;
	m_newTarget = false;
	const bool structure = target.isKindOf((unsigned)CombatNames::kinds().structure);
	// Mixed battalions can alternate weapon or movement types in distance
	// order. Keep each field and its choices for the rest of this update.
	std::vector<std::unique_ptr<AssaultField>> fields;
	// Enhanced-only: on an assault, keep unengaged files
	// moving around the enemy during the usual local search's idle ticks.
	// Refresh the targets each update. A soldier already swinging keeps
	// its normal attack state and recovery.
	const bool directed = logic.uber() && !attackMoveActive() && lastCommandSource() == CMD_FROM_PLAYER &&
		horde->getRelationship(target) == ENEMIES;
	const bool surround = directed && !structure && isHordeObject(target);
	AssaultFront front;
	const bool ground = (structure || surround) && logic.uber() && world().mapReady() && !cands.empty() &&
		AIWorld::objectLayer(target) == LAYER_GROUND;
	const bool building = ground && structure && (directed || (attackMoveActive() && horde->getRelationship(target) == ENEMIES)) &&
		AIWorld::objectLayer(*horde) == LAYER_GROUND;
	const auto approach = building ? buildingApproach(*horde) : BuildingApproach::Nearest;
	front.hold = approach == BuildingApproach::Hold;
	front.wrap = approach == BuildingApproach::Wrap;
	const bool inContact = attacking != 0;
	// Enhanced-only: when at least two soldiers are already attacking
	// for each reserve, wait for a nearby place instead of repeatedly
	// reversing toward openings on the other side of a crowded wall.
	const bool crowded = building && inContact && attacking >= 2 * cands.size();
	const bool battleReserve = inContact && building && approach == BuildingApproach::Nearest;
	const bool joint = ground && jointAssault(*horde, target, structure ? amoeba.m_outerRangeBuildings : amoeba.m_outerRange,
		approach == BuildingApproach::Nearest ? nullptr : &front);
	if (front.active && std::none_of(cands.begin(), cands.end(), [&](const Cand &c) {
			return front.outside(*c.m->getPosition());
		}))
		front.active = false;
	if (front.hold)
		front.recover = std::any_of(cands.begin(), cands.end(), [&](const Cand &c) {
			return !front.permits(*c.m->getPosition()) && !c.m->getAIUpdateInterface()->isAttacking();
		});
	const auto defenders = joint && surround ? aliveMembers(target) : std::vector<Object *>{};
	for (const Cand &c : cands)
	{
		Object *m = c.m;
		AIUpdateInterface *ai = m->getAIUpdateInterface();
		MemberRecord &rec = recordOf(m->getID());
		auto clearIdle = [&]() {
			if (rec.idle)
			{
				rec.idle = false;
				rec.timer = amoeba.m_delayUntilIdle;
				++m_stats.idleCycles;
			}
		};
		Object *inRange = joint && surround ? amoebaReachAmong(*m, defenders) : amoebaReach(*m, target);
		const auto engage = [&](Object &victim) {
			clearIdle();
			rec.historyCount = 0;
			rec.dirty = true;
			if (amoebaAttack(*m, victim)) ++m_stats.orders;
		};
		const bool flank = front.outside(*m->getPosition()) && !ai->isAttacking() && ai->adapter().getLayer() == LAYER_GROUND;
		const bool returning = front.recover && !front.permits(*m->getPosition()) && !ai->isAttacking() &&
			ai->adapter().getLayer() == LAYER_GROUND;
		// Recheck the building after a single blow. Only this member
		// receives a temporary attack order, and only within melee range.
		const auto clearBlocker = [&]() {
			if (!building || !directed || inRange || returning || newTarget ||
				ai->adapter().getLayer() != LAYER_GROUND) return false;
			Object *guard = buildingBlocker(*m, target, amoeba.m_outerRangeBuildings);
			if (!guard || !ai->aiAttackObject(guard, CMD_FROM_AI, 1)) return false;
			ai->setLocomotorGoalNone();
			clearIdle();
			rec.historyCount = 0;
			rec.dirty = true;
			rec.dest = *m->getPosition();
			rec.hasDest = true;
			world().pathfinder().updateGoal(ai->adapter(), &rec.dest, LAYER_GROUND);
			++m_stats.orders;
			return true;
		};
		if (inRange && !flank && !returning)
		{
			engage(*inRange);
			continue;
		}
		if (newTarget)
		{
			rec.dirty = true;
			clearIdle();
		}
		const bool step = !inRange && amoebaIdleCycle(rec, amoeba, logic); // RW 0x990526 .. 0x9905A1
		bool moved = false;
		// The normal idle cycle still runs and consumes its usual random draw.
		const bool useField = (joint || front.hold || front.active) && ai->adapter().getLayer() == LAYER_GROUND;
		const Weapon *weapon = useField && m->getWeapons() ? m->getWeapons()->currentWeapon() : nullptr;
		const WeaponTemplate *melee = weapon ? weapon->getTemplate() : nullptr;
		if ((step || (melee && melee->m_meleeWeapon)) && world().mapReady())
		{
			Pathfinder &pf = world().pathfinder();
			ICoord2D cell{ 0, 0 };
			pf.worldToCell(m->getPosition(), &cell);
			const Coord3D mp = *m->getPosition();
			const Coord3D hp = *horde->getPosition();
			float best = 0.0f;
			bool outside = false;
			Coord3D bestPos = mp;
			ICoord2D bestCell = cell;
			bool valid[3][3] = {};
			Coord3D cellPos[3][3];
			const Pathfinder::CrowdStepContext crowd = pf.crowdStepContext(ai->adapter(), ai->locomotorInfo()); // once for the eight candidates (the same answers)
			AssaultField *field = nullptr;
			if (melee && melee->m_meleeWeapon && crowd.above == 1 && crowd.below == 1)
			{
				for (const auto &candidate : fields)
				{
					if (candidate->matches(*m, melee, crowd.mv))
					{
						field = candidate.get();
						break;
					}
				}
				if (!field)
				{
					fields.push_back(std::make_unique<AssaultField>());
					field = fields.back().get();
					field->build(*m, target, melee, pf, crowd, defenders, front);
				}
			}
			if (returning && field) field = field->alternate.get();
			// A stance change clears melee destinations. Waiting for a gap
			// must not send a reserve back to a formation slot across the wall.
			if (field && (front.hold || battleReserve) && !rec.hasDest)
			{
				rec.hasDest = true;
				rec.dest = mp;
				pf.updateGoal(ai->adapter(), &rec.dest, ai->adapter().getLayer());
			}
			// In Battle, once the battalion has contact, wait for a closer
			// opening if the detour exceeds one building radius. The first
			// attacker may still take a long route around an obstruction.
			const bool covered = field && field->covers(crowd.here);
			const bool planned = covered && m_hasBuildingApproach &&
				(joint || field->distance(crowd.here.x, crowd.here.y) == AssaultField::blocked);
			ICoord2D exit{};
			const int distance = !covered ? AssaultField::unseen : planned ? field->approachDistance(crowd.here, exit) :
				field->distance(crowd.here.x, crowd.here.y);
			const bool shared = covered && distance != AssaultField::unseen;

			const bool longDetour = planned && crowded && rec.historyCount == 4 &&
				SimMath::sseFromInt32(distance * 10) > SimMath::addf32(edgeDistance(*m, target), CombatQueries::boundingCircleRadius(target));
			const bool waitForSlot = planned && joint && (!shared || longDetour) && inContact && !inRange && !returning;
			const bool waitInFront = covered && battleReserve && (!shared || SimMath::sseFromInt32(distance * 10) >
				SimMath::addf32(edgeDistance(*m, target), CombatQueries::boundingCircleRadius(target)));
			if (waitForSlot || waitInFront || (covered && front.hold && !shared))
			{
				if (!clearBlocker() && waitForSlot)
				{
					// Hold the current cell until an opening appears. Never
					// reserve a striking cell on the far side of a closed line.
					rec.hasDest = true;
					rec.dest = mp;
					pf.updateGoal(ai->adapter(), &rec.dest, ai->adapter().getLayer());
				}
				continue;
			}
			for (int ix = -1; step && !shared && ix <= 1; ++ix)
			{
				for (int iy = -1; iy <= 1; ++iy)
				{
					if (ix == 0 && iy == 0)
					{
						continue;
					}
					Coord3D p{ SimMath::addf32(SimMath::sseFromInt32(ix * 10), mp.x), SimMath::addf32(SimMath::sseFromInt32(iy * 10), mp.y), mp.z };
					cellPos[ix + 1][iy + 1] = p;
					// lane PHYS-1: RW 0x9905F3 tests each candidate with RW 0x6F1C90 before the history test RW 0x98F371: the step must be valid (RW 0x6F1B3E) and must not
					// crowd the member into cells holding as many other units' goal reservations as its own, nor next to a blocked reserving unit (S-783)
					static const std::string kStopCrowd =
						"[S-783] amoeba: the step test of RW 0x6F1C90 is ported (Pathfinder::crowdingAllowsStep, footprint extents RW 0x6ED0A0 = N / 2 and N - N / 2 of RW 0x6EAF79, "
						"the reserving unit's blocked-frame counter for RW AI + 0x16C) and the step moves the member's goal reservation (RW 0x68B3BD); only the ground layer";
					logic.noteStop(kStopCrowd);
					if (!pf.crowdingAllowsStep(crowd, ai->adapter(), p))
					{
						continue;
					}
					const ICoord2D ci{ cell.x + ix, cell.y + iy };
					bool inHistory = false;
					for (int k = 0; k < rec.historyCount; ++k)
					{
						inHistory = inHistory || (rec.history[k][0] == ci.x && rec.history[k][1] == ci.y);
					}
					if (inHistory)
					{
						continue;
					}
					valid[ix + 1][iy + 1] = true;
					// RW 0x4B3D8D: the signed angle between the member's facing and the direction to the cell
					float turn = 0.0f;
					{
						float vx = SimMath::subf32(p.x, mp.x), vy = SimMath::subf32(p.y, mp.y);
						const float len = SimMath::length2d(vx, vy);
						if (len != 0.0f)
						{
							const float n = SimMath::divf32(1.0f, len);
							vx = SimMath::mulf32(n, vx);
							vy = SimMath::mulf32(n, vy);
							const float fx = SimMath::cosDet(m->getOrientation()), fy = SimMath::sinDet(m->getOrientation());
							float dot = SimMath::addf32(SimMath::mulf32(fx, vx), SimMath::mulf32(fy, vy));
							dot = dot < -1.0f ? -1.0f : (dot > 1.0f ? 1.0f : dot);
							turn = (float)SimMath::acosDet((double)dot);
						}
					}
					float score = NumericState::pc24SubD(10000.0, (double)NumericState::pc24Mul(NumericState::pc24Mul(turn, amoeba.m_facingBonus), 0.31836995f));
					// the enemy the cell is measured against: the target, or the target horde's member nearest to the cell (contain slot 0x48)
					Object *obj = &target;
					if (isHordeObject(target))
					{
						// lane MOVE-2 r4 (Sol r3): RW 0x86FA87 (the contain's slot 0x48, called with no status filter and no range): over the contain list in its order,
						// the member whose 3D distance to the cell point (Coord3D::length, the cell at the member's height) is strictly smallest, starting from
						// RW 0xBDF350; the port measured in the plane over the living members only
						obj = nullptr;
						float bd = kNearestMemberStart;
						if (const auto *list = target.getContain() ? target.getContain()->getContainedItemsList() : nullptr)
						{
							for (Object *e : *list)
							{
								if (!e)
								{
									continue;
								}
								const float d = (float)SimMath::length3d(SimMath::subf32(p.x, e->getPosition()->x), SimMath::subf32(p.y, e->getPosition()->y),
									SimMath::subf32(p.z, e->getPosition()->z));
								if (d < bd)
								{
									obj = e;
									bd = d;
								}
							}
						}
						if (!obj)
						{
							obj = &target;
						}
					}
					if (obj != &target || !isHordeObject(target))
					{
						// the angle test (RW 0x990738 .. 0x9908ED)
						const float ax0 = SimMath::subf32(mp.x, obj->getPosition()->x), ay0 = SimMath::subf32(mp.y, obj->getPosition()->y);
						const float na = SimMath::divf32(1.0f, SimMath::length2d(ax0, ay0));
						const float ax = SimMath::mulf32(na, ax0), ay = SimMath::mulf32(na, ay0);
						const float bx = SimMath::subf32(mp.x, p.x), by = SimMath::subf32(mp.y, p.y);
						const float nbx = SimMath::subf32(0.0f, bx);
						const float n = SimMath::divf32(1.0f, SimMath::length2d(nbx, by));
						const float u0 = SimMath::mulf32(n, nbx), u1 = SimMath::mulf32(n, by);
						const float r = CombatQueries::boundingCircleRadius(*obj);
						const float t28 = SimMath::mulf32(r, u0), t24 = SimMath::mulf32(r, u1);
						float c1y = SimMath::addf32(t28, by), c1x = SimMath::addf32(t24, bx);
						const float n1 = SimMath::divf32(1.0f, SimMath::length2d(c1x, c1y));
						c1x = SimMath::mulf32(n1, c1x);
						c1y = SimMath::mulf32(n1, c1y);
						const float c2x0 = SimMath::subf32(bx, t24), c2y0 = SimMath::subf32(by, t28);
						const float n2 = SimMath::divf32(1.0f, SimMath::length2d(c2y0, c2x0));
						const float dot1 = SimMath::addf32(SimMath::mulf32(c1y, ay), SimMath::mulf32(c1x, ax));
						if (amoeba.m_angleLimitCos > dot1)
						{
							const float dot2 = SimMath::addf32(SimMath::mulf32(SimMath::mulf32(n2, c2y0), ay), SimMath::mulf32(SimMath::mulf32(n2, c2x0), ax));
							if (amoeba.m_angleLimitCos > dot2)
							{
								continue;
							}
						}
					}
					// RW 0x6634BF (this = the member): the edge distance from the cell to obj
					{
						const float e = edgeDistance2(p, *m, *obj);
						score = NumericState::pc24SubD((double)score, SimMath::sqrtd((double)e));
					}
					const float ox = SimMath::subf32(hp.x, p.x), oy = SimMath::subf32(hp.y, p.y);
					const float d2 = SimMath::addf32(SimMath::mulf32(oy, oy), SimMath::mulf32(ox, ox));
					const float outer = obj->isKindOf((unsigned)CombatNames::kinds().structure) ? amoeba.m_outerRangeBuildings : amoeba.m_outerRange;
					if (d2 > SimMath::mulf32(outer, outer))
					{
						outside = true;
						continue;
					}
					if (d2 > SimMath::mulf32(amoeba.m_innerRange, amoeba.m_innerRange))
					{
						score = NumericState::pc24SubD((double)score, SimMath::sqrtd((double)d2));
					}
					if (best < score)
					{
						best = score;
						bestPos = p;
						bestCell = ci;
					}
				}
			}
			if (best < 1.0f && outside)
			{
				for (int ix = -1; ix <= 1; ++ix)
				{
					for (int iy = -1; iy <= 1; ++iy)
					{
						if ((ix == 0 && iy == 0) || !valid[ix + 1][iy + 1])
						{
							continue;
						}
						const Coord3D &p = cellPos[ix + 1][iy + 1];
						const float ox = SimMath::subf32(hp.x, p.x), oy = SimMath::subf32(hp.y, p.y);
						const float v = SimMath::subf32(1000000.0f, SimMath::addf32(SimMath::mulf32(oy, oy), SimMath::mulf32(ox, ox)));
						if (best < v)
						{
							best = v;
							bestPos = p;
							bestCell = ICoord2D{ cell.x + ix, cell.y + iy };
						}
					}
				}
			}
			if ((shared || (structure && step)) && logic.uber() && ai->adapter().getLayer() == LAYER_GROUND)
			{
				ICoord2D delta;
				bool found = false;
				// A cliff, a sealed passage or an expensive detour should
				// never hold up a soldier with a closer opening.
				if (shared && (exit.x || exit.y))
					found = field->leaveFootprint(*m, *ai, pf, crowd, front, exit, bestPos, delta);
				if (!found && flank && shared && field->alternate)
				{
					const auto &at = crowd.here;
					const int remaining = field->alternate->distance(at.x, at.y);
					if (remaining > 0 && remaining <= std::max(0, distance) + (front.screened ? AssaultField::radius : AssaultField::radius / 2))
						found = field->alternate->step(*m, *ai, pf, crowd, cell, rec.history, rec.historyCount, bestPos, delta, front.screened ? &front : nullptr);
				}
				if (!found && (!inRange || returning))
					found = shared
						? field->step(*m, *ai, pf, crowd, cell, rec.history, rec.historyCount, bestPos, delta)
						: nextAttackStep(*m, target, *ai, pf, crowd, hp, amoeba.m_outerRangeBuildings, bestPos, delta);
				if (found)
				{
					bestCell = {cell.x + delta.x, cell.y + delta.y};
					best = 1.0f;
				}
			}
			if (best > 0.0f && (front.permits(bestPos) || (returning && shared)))
			{
				rec.dirty = false;
				rec.dest = bestPos;
				rec.hasDest = true;
				pushHistory(rec, bestCell.x, bestCell.y);
				const Coord3D &dest = rec.dest; // MOVE-2 r3 review (Sol): retail keeps the candidate's Z, it does not snap the destination to the terrain height
				// lane MOVE-2 r3 (S-1502): RW 0x990A8C .. 0x990AB8 only stores the step in the record (destination, + 0x39 set, history) and reserves its cell: the member
				// walks there through the contain's member pass (slot 7 RW 0x877D89 -> slot 0x34 RW 0x98F819) and the move hub, not by an order given here (the port
				// ordered hordeMemberMoveExplicit at once and ran no member pass in a melee)
				// lane PHYS-1: RW 0x990AB8 calls Object::setPathfindGoalPosition (RW 0x68B3BD -> updateGoal 0x8E24D3) with the step's destination on the member's layer
				// (RW 0x68BBE0): the member's goal reservation moves with the step (before, it stayed on the old cell and RW 0x6F1C90 refused the other members' steps)
				if (world().mapReady())
				{
					world().pathfinder().updateGoal(ai->adapter(), &dest, ai->adapter().getLayer());
				}
				++m_stats.steps;
				moved = true;
			}
		}
		if (!moved && inRange && !returning)
		{
			engage(*inRange);
			continue;
		}
		if (!moved && (step || useField) && clearBlocker()) continue;
		if (!moved)
		{
			// RW asks the reach check again here (the attack branch of the first ask, above). Between the two asks the member did not move, its weapon did not
			// change and nothing joined or left the target (the idle cycle draws a random and the step search reads), so the same candidates in the same order
			// give the first ask's answer, none, and leave the same melee reach in the weapon's range host: the second ask is not repeated (performance)
			if (world().mapReady())
			{
				ICoord2D cell{ 0, 0 };
				world().pathfinder().worldToCell(m->getPosition(), &cell);
				pushHistory(rec, cell.x, cell.y); // RW 0x98F3A3 on the current cell (inference: the argument is not read)
			}
		}
	}
}

// the Amoeba idle cycle of one candidate (RW 0x990526 .. 0x9905A1): an active member whose timer ran out goes idle for random(DelayRandomActivateMin, Max) frames, and the
// SAME update runs the idle branch (RW 0x990561, review r2): the new delay counts down at once, a drawn 0 reactivates it at once with DelayUntilIdle; true: the member steps
bool HordeAIUpdate::amoebaIdleCycle(MemberRecord &rec, const MeleeBehaviorModuleData &amoeba, GameLogic &logic)
{
	bool step = false;
	if (!rec.idle)
	{
		if (rec.timer == 0)
		{
			rec.idle = true;
			rec.timer = (unsigned)logic.random().getValue((int)amoeba.m_delayRandomActivateMin, (int)amoeba.m_delayRandomActivateMax, kAmoebaCpp, 0);
		}
		else
		{
			--rec.timer;
		}
		step = !rec.idle;
	}
	// RW 0x990561 (review r2): a member that just went idle runs the idle branch in the same update: the new delay counts down at once, a drawn 0 reactivates it at once
	if (rec.idle)
	{
		if (rec.timer == 0)
		{
			rec.idle = false;
			rec.timer = amoeba.m_delayUntilIdle;
		}
		else
		{
			--rec.timer;
		}
		step = !rec.idle;
	}
	return step;
}

// RW 0x98F3A3: the last four cells, oldest first
void HordeAIUpdate::pushHistory(MemberRecord &rec, int x, int y)
{
	if (rec.historyCount == 4)
	{
		for (int i = 0; i < 3; ++i)
		{
			rec.history[i][0] = rec.history[i + 1][0];
			rec.history[i][1] = rec.history[i + 1][1];
		}
	}
	else
	{
		++rec.historyCount;
	}
	rec.history[rec.historyCount - 1][0] = x;
	rec.history[rec.historyCount - 1][1] = y;
}

// lane ARCHER-1: RW 0x69675C(member, 0) as the HordeAttackNugget's melee branch calls it (RW 0x875350); see HordeAIUpdate.h
bool HordeAIUpdate::touchAttack(Object &member, Object &target)
{
	if (Object *e = amoebaReach(member, target))
	{
		if (amoebaAttack(member, *e))
		{
			++m_stats.orders;
			return true;
		}
	}
	return false;
}

void HordeAIUpdate::crc(StateHasher &h) const
{
	AIUpdateInterface::crc(h);
	h.addU32(m_engagedTarget);
	h.addU32(m_cacheTarget);
	h.addU32(m_cacheExpiry);
	h.addU32((std::uint32_t)m_records.size());
	for (const MemberRecord &r : m_records)
	{
		h.addU32(r.id);
		h.addFloat(r.dest.x);
		h.addFloat(r.dest.y);
		h.addFloat(r.dest.z);
		h.addBool(r.hasDest);
		h.addI32(r.historyCount);
		for (int i = 0; i < 4; ++i)
		{
			h.addI32(r.history[i][0]);
			h.addI32(r.history[i][1]);
		}
		h.addU32(r.timer);
		h.addBool(r.idle);
		h.addBool(r.dirty);
	}
	h.addU64(m_stats.orders);
	h.addU64(m_stats.steps);
	h.addU64(m_stats.idleCycles);
	h.addU64(m_contactRefreshes);
	h.addBool(m_newTarget);
	h.addU64(m_swarmTicks);
	if (m_hasBuildingApproach)
	{
		h.addFloat(m_buildingApproachOrigin.x);
		h.addFloat(m_buildingApproachOrigin.y);
		h.addFloat(m_buildingApproachOrigin.z);
	}
}

const char *HordeAIUpdate::squishStopLine()
{
	return "[S-583] horde crush attack: AIAttackMeleeSquishState is the RotWK body (onEnter RW 0x74F21A, update RW 0x74F31F, computePath RW 0x742271, crushPolicy RW 0x69519A, onExit "
	       "RW 0x74B1B7; lane FLANK-1: the destroyed-goal test RW 0x8DBDFF, the flung-goal test RW 0x792973, the re-acquisition of the next victim when the goal dies, the blocked / "
	       "no-path rules of computePath; reached via AIAttackState::update RW 0x751438 / BFME2 0x74F758); NOT ported: the AI byte +0x3CC (taken as 0), crushPolicy's line test "
	       "RW 0x6F5BB0 (taken as passing), the state's pending byte + 0x49, and RW 0x701443 is lane TARGET-1's AI::findClosestEnemy (merge queue q23)";
}

const char *HordeAIUpdate::approachStopLine()
{
	return "[S-590] horde melee approach: AIAttackMeleeHordeApproachTargetState is the RotWK body (onEnter RW 0x74EB5C, update RW 0x74AA03, computePath RW 0x74A594, onExit RW 0x74AC0C: "
	       "the fleeing test RW 0x7468D5, the run-down speed and RUNNING_DOWN_FROM_BEHIND, the run-down attack orders RW 0x87631F, the re-path rule, the lead point of a fleeing goal, "
	       "the snap within sqrt(12.5), RW 0x7463E8 as Pathfinder::meleeBackOff, the goal point's helpers RW 0x6F2F8F / 0x746783 / 0x6FB67A since lane ATTACKPATH-1); NOT ported: "
	       "STAND_GROUND's RW 0x6FF7FA; INFERENCE: the snap condition (AI slot 0x224) is 'not moving'";
}

// RW 0x86BE9A
void HordeAIUpdate::refreshMeleeReadiness(Object &obj)
{
	// RW 0x86BEA7 .. 0x86BEC1: the id of the object's horde (RW 0x693A1A(0): itself when HORDE, else its HORDE container), else the object's own (lane DECOMP-1:
	// the port took any container)
	const Object *horde = obj.getHordeObject(false);
	const ObjectID container = horde ? horde->getID() : obj.getID();
	if (obj.getID() == m_cacheTarget || container == m_cacheTarget)
	{
		m_cacheExpiry = frame() + 3u * (unsigned)LOGICFRAMES_PER_SECOND;
		++m_contactRefreshes;
	}
}

// RW 0x870180
bool HordeAIUpdate::isInCurrentMelee(Object *t)
{
	if (!t || m_cacheTarget == 0 || frame() >= m_cacheExpiry)
	{
		return false;
	}
	Object *target = getObject()->logic().findObjectByID(m_cacheTarget);
	if (!target)
	{
		return false;
	}
	// RW 0x8701C5 .. 0x8701D4: RW 0x66352C(t, horde) = RW 0x6634BF, the squared nonnegative footprint edge distance (max(0, d - rA - rB))^2, compared with the float at
	// RW 0xBDE8B8, which is 10000.0f: close means an edge gap below 100 units (review r1 asked for 100.0f, i.e. 10 units; the constant in the binary is 10000)
	// RW 0x8701E0 .. 0x8701F4 (lane DECOMP-1; BFME2 decomp Rva0046CE9DFinish.cpp, tier A): both sides resolve to their horde (RW 0x693A1A(0), null outside a
	// horde) and the same answer, two nulls included, is true. Performance (every profile, the same answer): both tests only read, so the horde test goes
	// first and the distance is measured only when it fails (HordeMemberCollide asks with t the target itself)
	return t->getHordeObject(false) == target->getHordeObject(false) ||
		CombatQueries::edgeDistanceSquared2D(*t, *t->getPosition(), *getObject(), *getObject()->getPosition()) < 10000.0f;
}

// RW 0x86D614
bool HordeAIUpdate::hasMeleeAttackingMember() const
{
	for (Object *m : membersOf())
	{
		AIUpdateInterface *ai = m->getAIUpdateInterface();
		if (ai && ai->isAttacking() && m->testStatus((unsigned)CombatNames::statuses().isMeleeAttacking))
		{
			return true;
		}
	}
	return false;
}

// RW 0x98B7CC: HordeMeleeHoldGround's update: every member that is not IS_MELEE_ATTACKING attacks an enemy it touches (RW 0x69675C -> 0x6964FD, the occupants of the cells
// around the member, RW 0x6ED843). INFERENCE (S-588): the touching enemy is the reach check's enemy of the target (RW 0x6F2956 rules); no repositioning.
void HordeAIUpdate::holdGroundTick(Object &target)
{
	// lane UBER-2B (Uber only): the target's candidates once per tick instead of once per member (a list built per member and frame). Uber rule change: the
	// list is the tick's start (amoebaReachAmong still skips a soldier that died since); a soldier that joined the target during the tick waits for the next
	const bool uber = getObject()->logic().uber();
	std::vector<Object *> tickCands;
	if (uber)
	{
		tickCands = amoebaReachCandidates(target);
	}
	for (Object *m : membersOf())
	{
		if (m->testStatus((unsigned)CombatNames::statuses().isMeleeAttacking))
		{
			continue;
		}
		if (Object *e = uber ? amoebaReachAmong(*m, tickCands) : amoebaReach(*m, target))
		{
			if (amoebaAttack(*m, *e))
			{
				++m_stats.orders;
			}
		}
	}
}

// RW 0x98C6A8 HordeMeleeSwarm (the default without MeleeBehavior; no 2.01 horde uses it): NOT ported (S-588). Its members only attack the enemy in reach.
void HordeAIUpdate::swarmTick(Object &target)
{
	++m_swarmTicks;
	holdGroundTick(target);
}

const char *HordeAIUpdate::amoebaStopLine()
{
	return "[S-588] melee behaviours: HordeMeleeAmoeba's update is the RotWK body (RW 0x9902A1: the horde object recentred on the member nearest the centroid RW 0x86F18F, candidates "
	       "sorted by RW 0x6CA525, the reach check RW 0x6F2956 then the idle cycle, the 8-cell step scored 10000 - FacingBonus * |turn| / pi - edge distance (RW 0x6634BF) with the "
	       "angle test, OuterRange rejection and the full horde distance subtracted beyond InnerRange, the 1e6 - d^2 fallback, the history RW 0x98F3A3) and onNewTarget RW 0x99006A; "
	       "HoldGround's update / onNewTarget (RW 0x98B7CC / 0x98BA04) attack what the members touch; Swarm (RW 0x98C6A8, unused in 2.01) is NOT ported (its members only attack "
	       "in reach); INFERENCE: the reach scan's candidates are the target and its members (RW scans pathfinder cells), the IdleModelConditions are not set, the first list of the "
	       "recentre (contain + 0x54) is not read, the no-step history push uses the current cell, cos / sin / acos are SimMath's deterministic functions";
}

// lane PHYS-1: the per-unit melee machine (RW 0x744B71) defines its 0xE9 with the same AIAttackMeleeSquishState (ctor RW 0x7444DD, vtable RW 0xC28EC8)
std::unique_ptr<AIState> makeMeleeSquishState(AIStateMachine &m)
{
	return std::make_unique<HordeSquishState>(m);
}

bool AttackTargetFleeing(Object &self, Object &victim)
{
	return targetFleeing(self, victim);
}

bool AttackCrushPolicy(Object &self, Object &victim)
{
	return HordeSquishState::crushPolicy(self, victim);
}
