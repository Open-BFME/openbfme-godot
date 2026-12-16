// OpenBFME. GPL-3.0.
// The AI's combine command, AICombineState (60) and ActionManager::canCombine. See GameLogic/AI/AICombineState.h for the target facts. Lane COMBINE-1.

#include "GameLogic/AI/AICombineState.h"

#include "Common/StateHash.h"
#include "GameLogic/ActionManager.h"
#include "GameLogic/AI/AIMove.h"
#include "GameLogic/AI/AIXfer.h"
#include "GameLogic/Combat/CombatQueries.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/HordeContain.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"


namespace
{
// RW 0x68C866: the object's contain (Object + 0x258) and its horde interface (contain slot 0x7C)
HordeContain *hordeContainOf(Object *obj)
{
	ContainModuleInterface *contain = obj ? obj->getContain() : nullptr;
	return contain ? dynamic_cast<HordeContain *>(contain->getHordeContainInterface()) : nullptr;
}
} // namespace

// RW 0x82C254
bool ActionManager::canCombine(Object *a, Object *b, CommandSourceType)
{
	if (!a || !b)
	{
		return false; // RW 0x82C25C / 0x82C262
	}
	Object *hordeA = a->getHordeObject(false); // RW 0x82C269
	Object *hordeB = b->getHordeObject(false); // RW 0x82C275
	if (hordeA == hordeB)
	{
		return false; // RW 0x82C27C
	}
	if (hordeA && !hordeB)
	{
		HordeContain *contain = hordeContainOf(hordeA); // RW 0x82C288
		return contain && contain->canCombineWith(b);   // slot 0x70 (RW 0x871D41)
	}
	HordeContain *contain = hordeContainOf(hordeB); // RW 0x82C2A8
	return contain && contain->canCombineWith(a);
}

// RW 0x770F43 aiCombine (AI command 0x45) -> RW 0x66AD2A -> AI vslot 0xC8 privateCombine RW 0x664533
void AIUpdateInterface::aiCombine(Object *other, CommandSourceType source)
{
	if (!acceptCommand(source, 0x45, other))
	{
		return; // RW 0x667174: aiDoCommand's gate (lane MODULES-3) before the command
	}
	if (!ActionManager::canCombine(getObject(), other, source)) // RW 0x66454A
	{
		return;
	}
	m_machine->clear();                       // RW 0x664558: slot 0x14
	m_machine->setGoalObject(other->getID()); // RW 0x664564: slot 0x38
	setLastCommandSource(source);             // RW 0x66456A: AI + 0x48
	m_machine->setState(AI_COMBINE);          // RW 0x664571: slot 0x20 (0x3C)
	wakeUpNow();
}

// ---------------------------------------------------------------------------------------------------------------------------------
// 60 AICombineState
// ---------------------------------------------------------------------------------------------------------------------------------
namespace
{
class AICombineState : public AIState
{
public:
	explicit AICombineState(AIStateMachine &m) : AIState(m, "AICombineState") {} // RW 0x7448DE

	// RW 0x751716
	StateReturnType onEnter() override
	{
		const StateReturnType r = internalUpdate(); // RW 0x751719
		if (r != STATE_CONTINUE)
		{
			return r;
		}
		if (HordeContain *horde = hordeContainOf(&owner())) // RW 0x751729
		{
			if (horde->hordeData().m_notComboFormation) // slot 0x220 (RW 0x872B91: data + 0x25C)
			{
				horde->toggleFormation(); // slot 0x60 (RW 0x86C7F6); `horde` is gone afterwards when it swapped
			}
		}
		// RW 0x751749 .. 0x751767: the CritterDesync log line of the debug flag RW 0xDE9185 (no logic)
		m_move = std::make_unique<AIMoveToState>(ai().mover(), m_goal, false); // RW 0x751769: adjustsDestination (+ 0x48) false
		return m_move->onEnter();                                               // RW 0x751770: RW 0x74DADA
	}

	// RW 0x74D433
	StateReturnType update() override
	{
		const StateReturnType r = internalUpdate();
		if (r != STATE_CONTINUE)
		{
			return r;
		}
		if (!m_move)
		{
			return STATE_FAILURE;
		}
		return m_move->update(); // RW 0x74D442: RW 0x748E46
	}

	// RW 0x74933F -> RW 0x748D8A
	void onExit(StateExitType) override
	{
		exitMove(ai().mover(), m_move, m_goal);
	}

	void crc(StateHasher &h) const override
	{
		h.addFloat(m_goal.x);
		h.addFloat(m_goal.y);
		h.addFloat(m_goal.z);
		h.addBool(m_move != nullptr);
		if (m_move)
		{
			m_move->crc(h);
		}
	}

	// lane SAVE-4c layout (obfme:AIWorld, OpenBFME layout: stop S-4220): the goal and the move
	void xfer(Xfer &x) override
	{
		XferVersion v{ 1, 1 };
		x.xferVersion(v);
		AIXfer::coord(x, m_goal);
		xferMove(x, ai().mover(), m_move);
	}

private:
	// RW 0x747B4F (BFME2 0x74612C)
	StateReturnType internalUpdate()
	{
		Object &self = owner();
		Object *goal = machine().goalObject(); // RW 0x747B5A: RW 0x8DBACE
		if (self.isEffectivelyDead() || !goal || goal->isEffectivelyDead()) // + 0x458 bit 0
		{
			return STATE_FAILURE;
		}
		if (!ActionManager::canCombine(&self, goal, ai().lastCommandSource())) // RW 0x747B83 .. 0x747B9A: AI vslot 0x23C, RW 0x82C254
		{
			return STATE_FAILURE;
		}
		m_goal = *goal->getPosition(); // RW 0x747BA8 .. 0x747BB3: the move's goal (+ 0x20)
		if (m_move)
		{
			m_move->setGoal(m_goal);
		}
		// RW 0x747BB4: RW 0x66352C (edge distance squared in the plane), `2500 > d` (RW 0xBE5A00)
		const float d2 = CombatQueries::edgeDistanceSquared2D(self, *self.getPosition(), *goal, *goal->getPosition());
		if (!(2500.0f > d2))
		{
			return STATE_CONTINUE;
		}
		// RW 0x747BC5 .. 0x747BE1: x87 fld / fsub of the two heights, fabs on the double (RW 0xA3CF8A), `10 > |dz|` (RW 0xBD83D8)
		const double dz = SimMath::absD(SimMath::pc24SubW((double)goal->getPosition()->z, (double)self.getPosition()->z));
		if (!(10.0 > dz))
		{
			return STATE_CONTINUE;
		}
		HordeContain *horde = hordeContainOf(&self); // RW 0x747BE3
		Object *other = goal;
		if (!horde)
		{
			horde = hordeContainOf(goal); // RW 0x747BF8
			other = &self;
		}
		if (horde)
		{
			if (Object *member = horde->firstMember()) // slot 0x110 (RW 0x87055D)
			{
				horde->combine(other, member, false); // slot 0x74 (RW 0x876481)
			}
		}
		return STATE_CONTINUE;
	}

	Coord3D m_goal{ 0.0f, 0.0f, 0.0f }; ///< RW + 0x20: the move's goal position
	std::unique_ptr<AIMoveToState> m_move;
};
} // namespace

std::unique_ptr<AIState> makeCombineState(AIStateMachine &machine)
{
	return std::make_unique<AICombineState>(machine);
}
