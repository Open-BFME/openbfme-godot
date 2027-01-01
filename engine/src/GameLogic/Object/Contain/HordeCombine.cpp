// OpenBFME. GPL-3.0.
//
// Lane COMBINE-1: HordeContain's half of CombineHordeSpecialPower and AICombineState (GameLogic/Module/CombineHordeSpecialPower.h, GameLogic/AI/AICombineState.h):
// may an object join this horde (HordeContainInterface slot 0x70) and the join itself (slot 0x74).
//
// TARGET FACTS (RotWK game.dat, caveat S-001; H = the HordeContain module, its horde interface is H + 0x11C, its vtable RW 0xC5B1F8):
//   * canCombineWith RW 0x871D41(other): false for no other, an effectively dead other (+ 0x458 bit 0), an other with the status DEPLOYED (0x3B) or
//     TEMPORARILY_DEFECTED (0x3E), a horde object TEMPORARILY_DEFECTED, a disabled other (RW 0x9325B4), an other with the model condition JUST_BUILT (0xDA,
//     RW 0x46E918), and another controlling player (RW 0x68B678). An other in no horde (RW 0x693A1A(0)): slot 0x6C with the leader H + 0x264 and LeadersAllowed
//     (data + 0x1F4) -> true; slot 0x6C with the banner carrier H + 0x26C and BannerCarriersAllowed (+ 0x218) and the horde object's rank (ExperienceTracker
//     + 0x24) at most 1 -> true; MachineAllowed (+ 0x240), the other's template KindOf MACHINE (+ 0x109 bit 3) and its name MachineType (+ 0x244) -> true;
//     else false. An other in a horde: its horde is this one -> false; no ComboHorde row (+ 0x198, RW 0x87043B) whose Target is the other horde's template
//     name -> false; either horde object with the status UNDER_CONSTRUCTION (2) or UNSELECTABLE (3) -> false; else true;
//   * slot 0x6C RW 0x86C81E(other, holder, list, flag): a holder already set -> false; the other or the horde object TEMPORARILY_DEFECTED: unless flag, the
//     same team (Object + 0x31C) and both defected -> false; then true when a template of the list (RW 0x6D1305) has the other's template id (+ 0x5E8);
//   * combine RW 0x876481(other, member, flag): nothing without an other; an other held by a container (+ 0x27C) is replaced by that container; the slot table is
//     built when it is not (H + 0x198, contain slot 0x84(1)); the byte H + 0x121 is set; an other held by a container or of KindOf HORDE goes to the merge
//     RW 0x87658B; slot 0x6C with H + 0x264 and LeadersAllowed (flag 0) -> RW 0x876394(other, &H + 0x264, H + 0x268); slot 0x6C with H + 0x26C,
//     BannerCarriersAllowed and `flag`, then (unless flag) the horde's rank at most 1 -> RW 0x876406(other, member, flag, H + 0x2B4 == 0); else, with
//     MachineAllowed, the merge RW 0x87658B: an other with a horde contain, or a machine named MachineType, goes on to RW 0x8765B4 (an object is made: not read);
//   * RW 0x876394(other, &holder, slot): holder = the other's id; memberIndex[other] = slot (RW 0x873655 on H + 0x17C); the drawable's selectable off / on around
//     the contain's add (slot 0x9C: HordeContain::onContaining keeps the slot memberIndex holds); the melee behaviour (H + 0x2C8) vslot 8(slot + 1); the formation's
//     AttributeModifiers to the other (interface slot 0x30, RW 0x86C997: Object RW 0x68F1A8(name, -1)); the formation's model conditions and armor set (RW 0x86DA02);
//   * RW 0x876406(other, member, flag, b): RW 0x86D66D(member) picks the BannerCarrierPosition record (H + 0x270: a horde member -> the first; else the first
//     whose UnitType template is the member's, else the first; no record -> -1: nothing); RW 0x876394(other, &H + 0x26C, its slot); the carrier's morph RW 0x86BF96
//     (its BannerCarrierUpdate RW 0x89A5C5(UnitType template, b)); unless flag the horde object's ExperienceTracker gainExpForLevel(1, true, false) (RW 0x79DA0A);
//     then the carrier's gainLevels(horde rank - carrier rank, false) (RW 0x79D7E5).
// NOT PORTED (stop S-6005, noted at each join): H + 0x121, the drawable's selectable toggle (client), the melee behaviour's vslot 8.
// The ComboHorde / machine merge RW 0x8765B4 is not ported (stop S-6006, counted).

#include "GameLogic/Object/Contain/HordeContainRuntime.h"

#include "Common/Thing/ThingFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/BannerCarrierUpdate.h"
#include "GameLogic/Module/HordeContain.h"
#include "GameLogic/Object/Contain/HordeContainBehaviorData.h"
#include "GameLogic/Object/Contain/HordeContainCore.h"
#include "GameLogic/Object/ExperienceTracker.h"
#include "GameLogic/Object/Object.h"

namespace
{
const char *const kJoinStop =
	"[S-6005] HordeContain::combine (RW 0x876481 -> 0x876394 / 0x876406): the leader / banner carrier joins; NOT ported: the byte H + 0x121 (not identified), the "
	"drawable's selectable toggle around the add (RW 0x8763B3 / 0x8763CF, client), the melee behaviour's vslot 8 (H + 0x2C8, slot + 1)";
const char *const kMergeStop =
	"[S-6006] HordeContain::combine (RW 0x876481): the ComboHorde / machine merge (RW 0x87658B -> 0x8765B4: a horde, a contained object or the MachineType "
	"machine joins and an object is made) is not ported: nothing happens";

int rankOf(const Object &obj)
{
	const ExperienceTracker *tracker = obj.getExperienceTracker(); // Object + 0x26C (every object has one, RW 0x69A606)
	return tracker ? tracker->getRank() : 0;                         // + 0x24
}
} // namespace

const char *HordeContain::combineStopLine()
{
	return kJoinStop;
}

ObjectID HordeContain::leader() const
{
	return m_core->otherNonSlotId();
}

// RW 0x86C81E (HordeContainInterface slot 0x6C)
bool HordeContain::combineSlotAccepts(const Object &other, ObjectID holder, const std::vector<std::string> &allowed, bool flag) const
{
	if (holder != INVALID_ID)
	{
		return false; // RW 0x86C826
	}
	static const int kDefected = CombatNames::status("TEMPORARILY_DEFECTED"); // 0x3E
	const Object *self = getObject();
	const bool otherDefected = other.testStatus((unsigned)kDefected);
	const bool selfDefected = self->testStatus((unsigned)kDefected);
	if (otherDefected || selfDefected)
	{
		// RW 0x86C854 .. 0x86C86B: with the flag, the same team (Object + 0x31C) and both defected go on
		if (!flag || other.getTeam() != self->getTeam() || otherDefected != selfDefected)
		{
			return false;
		}
	}
	const unsigned short id = other.getTemplate()->getTemplateID(); // RW 0x86C874: template + 0x5E8
	for (const std::string &name : allowed)
	{
		const ThingTemplate *tt = self->logic().things().findTemplate(name); // RW 0x86C886: RW 0x6D1305
		if (tt && tt->getTemplateID() == id)
		{
			return true;
		}
	}
	return false;
}

// RW 0x871D41 (HordeContainInterface slot 0x70)
bool HordeContain::canCombineWith(Object *other) const
{
	if (!other || other->isEffectivelyDead()) // RW 0x871D52 / 0x871D5E: + 0x458 bit 0
	{
		return false;
	}
	static const int kDeployed = CombatNames::status("DEPLOYED");             // 0x3B
	static const int kDefected = CombatNames::status("TEMPORARILY_DEFECTED"); // 0x3E
	static const int kJustBuilt = CombatNames::modelCondition("JUST_BUILT");   // 0xDA
	Object *self = getObject();
	if (other->testStatus((unsigned)kDeployed) || other->testStatus((unsigned)kDefected) || self->testStatus((unsigned)kDefected))
	{
		return false; // RW 0x871D6B .. 0x871D9F
	}
	if (other->getDisabledMask() != DISABLEDMASK_NONE || other->testModelCondition(kJustBuilt))
	{
		return false; // RW 0x871DA5 (RW 0x9325B4) / 0x871DB8 (RW 0x46E918)
	}
	Object *otherHorde = other->getHordeObject(false); // RW 0x871DD0
	if (self->getControllingPlayer() != other->getControllingPlayer())
	{
		return false; // RW 0x871DEC
	}
	const HordeContainModuleData &data = m_data->horde;
	if (!otherHorde)
	{
		if (combineSlotAccepts(*other, m_core->otherNonSlotId(), data.m_leadersAllowed, false)) // RW 0x871E1A: H + 0x264, data + 0x1F4
		{
			return true;
		}
		if (combineSlotAccepts(*other, m_bannerCarrier, data.m_bannerCarriersAllowed, false) && rankOf(*self) <= 1) // RW 0x871E35: H + 0x26C, + 0x218; `jle`
		{
			return true;
		}
		static const int kMachine = CombatNames::kindOf("MACHINE"); // template + 0x109 bit 3
		return data.m_machineAllowed && other->isKindOf((unsigned)kMachine) && other->getTemplate()->getName() == data.m_machineType; // RW 0x871E4E .. 0x871E7C
	}
	if (otherHorde == self)
	{
		return false; // RW 0x871E92
	}
	// RW 0x871EBB: RW 0x87043B, the ComboHorde row whose Target (its first string) is the other horde's template name
	const std::string &name = otherHorde->getTemplate()->getName();
	bool combo = false;
	for (const ComboHordeEntry &entry : data.m_comboHorde)
	{
		if (entry.target == name)
		{
			combo = true;
			break;
		}
	}
	if (!combo)
	{
		return false;
	}
	static const int kUnderConstruction = CombatNames::status("UNDER_CONSTRUCTION"); // 2
	static const int kUnselectable = CombatNames::status("UNSELECTABLE");            // 3
	for (const Object *h : { (const Object *)otherHorde, (const Object *)self })     // RW 0x871ECE .. 0x871F02
	{
		if (h->testStatus((unsigned)kUnderConstruction) || h->testStatus((unsigned)kUnselectable))
		{
			return false;
		}
	}
	return true;
}

// RW 0x86D66D: the slot of the BannerCarrierPosition record (H + 0x270, one per entry, RW 0x8776BB) for `member`, and the record's UnitType template; -1 without
// records
int HordeContain::bannerCarrierPositionSlot(const Object *member, const ThingTemplate **unitType) const
{
	const std::vector<BannerCarrierPositionEntry> &entries = m_data->horde.m_bannerCarrierPosition;
	if (entries.empty() || m_data->horde.m_bannerCarriersAllowed.empty()) // RW 0x86D683 (the records exist with BannerCarriersAllowed only)
	{
		return -1;
	}
	static const int kHorde = CombatNames::kindOf("HORDE"); // template + 0x115 bit 0x20
	const ThingFactory &things = getObject()->logic().things();
	size_t entry = 0;
	if (member && !member->isKindOf((unsigned)kHorde)) // RW 0x86D68C: a HORDE takes the first record
	{
		for (size_t k = 0; k < entries.size(); ++k)
		{
			// RW 0x86D6B9: the record's template (RW 0x6D1305 at the build) is the member's; INFERENCE: compared by template id, which a template's override keeps
			const ThingTemplate *tt = things.findTemplate(entries[k].unitType);
			if (tt && tt->getTemplateID() == member->getTemplate()->getTemplateID())
			{
				entry = k;
				break;
			}
		}
	}
	if (unitType)
	{
		*unitType = things.findTemplate(entries[entry].unitType);
	}
	return m_core->bannerSlot(entry);
}

// RW 0x876394
void HordeContain::joinNonSlotMember(Object &other, bool asLeader, int slot)
{
	if (asLeader)
	{
		m_core->setOtherNonSlotId(other.getID()); // H + 0x264
	}
	else
	{
		m_bannerCarrier = other.getID(); // H + 0x26C (the runtime's id and the core's, RW 0x86C4BE reads it when the carrier leaves)
		m_core->setBannerCarrierId(other.getID());
	}
	getObject()->logic().noteStop(kJoinStop); // S-6005: counted for each join that happens
	m_core->setMemberSlot(other.getID(), slot); // RW 0x8763AE: RW 0x873655, memberIndex (H + 0x17C)
	// RW 0x8763B3 .. 0x8763DA: Drawable::setSelectable(false), the add, setSelectable(true): the drawable is the client's (S-6005)
	m_joiningNonSlot = true;
	addToContain(&other); // contain slot 0x9C: onContaining keeps the slot memberIndex holds (RW 0x872D87)
	m_joiningNonSlot = false;
	// RW 0x8763DF .. 0x8763E9: the melee behaviour (H + 0x2C8) vslot 8(slot + 1): not ported (S-6005)
	for (const std::string &name : m_data->horde.m_attributeModifiers) // RW 0x8763F5: interface slot 0x30, RW 0x86C997 (data + 0x22C)
	{
		other.addAttributeModifier(name, -1); // RW 0x68F1A8
	}
	applyMemberFormationState(other); // RW 0x8763FB: RW 0x86DA02
	m_dirty = true; // INFERENCE: the member pass walks the new member to its slot (onContaining's placement is skipped for a held slot)
}

// RW 0x86BF96: the carrier's BannerCarrierUpdate (RW 0x86BF43) morphs for the BannerCarrierPosition record's UnitType, with its FX unless H + 0x2B4 is set
void HordeContain::morphBannerCarrier(Object &carrier, const ThingTemplate *unitType)
{
	BannerCarrierUpdate *update = dynamic_cast<BannerCarrierUpdate *>(carrier.findModule("BannerCarrierUpdate"));
	if (update && unitType)
	{
		update->morph(unitType->getName(), !m_quietMorph);
	}
}

// RW 0x876406
void HordeContain::joinAsBannerCarrier(Object &other, Object *member, bool flag)
{
	const ThingTemplate *unitType = nullptr;
	const int slot = bannerCarrierPositionSlot(member, &unitType); // RW 0x876418
	if (slot == -1)
	{
		return; // RW 0x876420
	}
	joinNonSlotMember(other, false, slot); // RW 0x876431
	morphBannerCarrier(other, unitType);   // RW 0x87643F
	Object *self = getObject();
	if (!flag)
	{
		if (ExperienceTracker *tracker = self->getExperienceTracker())
		{
			tracker->gainExpForLevel(1, true, false); // RW 0x876459: RW 0x79DA0A(1, 1, 0)
		}
	}
	raiseToOwnRank(other); // RW 0x87645E .. 0x876476
}

// RW 0x79D7E5(the horde's rank - his, 0)
void HordeContain::raiseToOwnRank(Object &man) const
{
	if (ExperienceTracker *tracker = man.getExperienceTracker())
	{
		tracker->gainLevels(rankOf(*getObject()) - tracker->getRank(), false);
	}
}

// RW 0x876481 (HordeContainInterface slot 0x74)
void HordeContain::combine(Object *other, Object *member, bool flag)
{
	if (!other)
	{
		return; // RW 0x8764A4
	}
	if (Object *container = other->getContainedBy()) // RW 0x8764AA: + 0x27C
	{
		other = container;
	}
	if (!m_core->built())
	{
		m_core->buildSlots(true); // RW 0x8764B9: H + 0x198, contain slot 0x84(1)
	}
	GameLogic &logic = getObject()->logic();
	static const int kHorde = CombatNames::kindOf("HORDE"); // template + 0x115 bit 0x20
	const HordeContainModuleData &data = m_data->horde;
	bool merge = other->getContainedBy() != nullptr || other->isKindOf((unsigned)kHorde); // RW 0x8764D3 / 0x8764E4
	if (!merge)
	{
		if (combineSlotAccepts(*other, m_core->otherNonSlotId(), data.m_leadersAllowed, false)) // RW 0x87650A
		{
			joinNonSlotMember(*other, true, m_core->leaderSlot()); // RW 0x87651F: (other, &H + 0x264, H + 0x268)
			return;
		}
		if (combineSlotAccepts(*other, m_bannerCarrier, data.m_bannerCarriersAllowed, flag) && (flag || rankOf(*getObject()) <= 1)) // RW 0x876541 / 0x87655A
		{
			joinAsBannerCarrier(*other, member, flag); // RW 0x876578 (no BannerCarrierPosition record: no join, RW 0x876420)
			return;
		}
		if (!data.m_machineAllowed)
		{
			return; // RW 0x876586
		}
	}
	// RW 0x87658B: an other with a horde contain (RW 0x68C866), or MachineAllowed and the other's name MachineType, goes on to the merge RW 0x8765B4
	ContainModuleInterface *contain = other->getContain();
	const bool hordeContain = contain && contain->getHordeContainInterface();
	if (hordeContain || (data.m_machineAllowed && other->getTemplate()->getName() == data.m_machineType))
	{
		logic.noteStop(kMergeStop); // S-6006: not ported, counted (GameLogic::Report::stopHits)
	}
}
