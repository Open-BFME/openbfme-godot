// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
//
// GarrisonContain / HordeGarrisonContain at runtime. See GameLogic/Object/Contain/GarrisonContainRuntime.h for the target facts and the stops. Lane GARRISON-1.

#include "GameLogic/Object/Contain/GarrisonContainRuntime.h"
#include "GameLogic/SnapshotXfer.h"

#include "Common/NumericState.h"
#include "GameLogic/AI/AIPathfind.h"
#include "Common/Player.h"
#include "Common/Upgrade.h"
#include "Common/StateHash.h"
#include "Common/Team.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/AI/AIGarrisonStates.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Combat/CombatQueries.h"
#include "GameLogic/Combat/CombatState.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/Combat/WeaponDelivery.h"
#include "GameLogic/FindPositionAround.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/GarrisonContain.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/Economy.h"
#include "GameLogic/ExperienceLevels.h"
#include "GameLogic/Object/ExperienceTracker.h"
#include "GameLogic/ScriptEngine/LuaScriptEvents.h"
#include "GameLogic/ObjectFilter.h"
#include "GameLogic/ObjectFilterMatch.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/Economy.h"
#include "GameLogic/AttributeModifiers.h"
#include "GameLogic/Object/ExperienceTracker.h"
#include "GameLogic/Object/Contain/ContainEditionRules.h"
#include "GameLogic/Weapon.h"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>

namespace
{
const char *const kStopRuntime =
	"[S-1100] GarrisonContain / HordeGarrisonContain (lane GARRISON-1): ported from RW 0x86603B / 0x87B8C5 / 0x87D0E0 (who may enter; the CHUNK_VENDOR / ROCK_VENDOR "
	"entry as the body's GrabObject, RW 0x8660F0, lane BACKLOG-1), 0x8674C2 / 0x87CFEB / 0x990DEA (enter: a horde and then its members), 0x87BEC8 / 0x87BFA6 (on "
	"containing / removing), 0x87C2B7 .. 0x87BD77 (the garrison points: the PassengerBonePrefix bones of the three damage states, the point nearest to a rider's "
	"victim, a current MeleeWeapon takes none and leaves one, RW 0x441B59), 0x87C8DF (update), 0x867120 (death: EjectPassengersOnDeath ejects through "
	"removeAllContained and its exit position search RW 0x87B3EC, else the riders are destroyed) and 0x87D3CA / 0x87CA2B (exit: ExitDelay between members, the "
	"EntryPosition with the exit cell test RW 0x6E8707 (lane GARRISON-3), the exit path to the ExitOffset), 0x87C6CE (lane GARRISON-4: the container takes its "
	"first rider's player's default team and its original team back when empty). Not ported: the door model conditions, the enter / exit "
	"sounds, ModifierToGiveOnExit, the apparent controlling player's hidden byte and indicator colour, the radar, DamagePercentToUnits' passenger damage, HealObjects, MobileGarrison, "
	"KillPassengersOnDeath's fling, the rally point (S-1620)";

const char *const kStopNotPorted =
	"[S-1103] not ported by lanes GARRISON-1 / GARRISON-2: HordeTransportContainDamage (5 templates, an unported module, S-140), the siege "
	"tower's and the ladders' docking (SiegeDeploySpecialPower, SiegeAIUpdate, SiegeDockingBehavior, DynamicPortalBehaviour; the wall layer, S-164), the bridge layer (BridgeBehavior / "
	"BridgeTowerBehavior / BridgeScaffoldBehavior, the pathfinder's bridge layers and destroyed bridges, S-362), the AI mood multipliers of the garrison range cap "
	"(RW 0x6FF44A), the garrison pips (the exit / evacuate buttons: lane UI-1, S-1260), MSG_EVACUATE_CONTESTERS";

const char *const kStopLink =
	"[S-1102] a horde in a HordeGarrisonContain (lane GARRISON-1, HordeGarrisonLink.cpp): ported from the HordeContainInterface slots RW 0x86EE1B / 0x86EBF4 / "
	"0x8757FC / 0x875DC3 / 0x876B25 / 0x875C93 (the exit's re-join, RW 0x86F18F / 0x8759FF: lane GARRISON-3, S-1620); inference: a member on the way whose object is gone leaves the map, the member pass does not run while garrisoned, the members' AI processes DISABLED_HELD (RW 0x855830) so they fight from inside";

const char *const kStopExit =
	"[S-1620] a horde leaving a garrison (lane GARRISON-3, the owner's feedback G6): ported from RW 0x87D3CA / 0x87CA2B (every member released at the "
	"EntryPosition, the cell test RW 0x6E8707 and its two fallbacks along the facing, the ExitOffset adjusted by RW 0x6F3C87, AI command 10 with the container), "
	"RW 0x86EBF4 / 0x86CF2A / 0x872D0A (a member on the way keeps its slot and rejoins unplaced), RW 0x86F18F (the horde recentred on its members) and RW "
	"0x8759FF (the members taken back, the fill-in, the re-form RW 0x877E12, the synced model conditions RW 0x86D061); the contain's rally point as the second "
	"waypoint with a regroup before it (exit slots 0x1C / 0x20, RW 0x865679 / 0x865694 / 0x87CC13, lane BACKLOG-1; its writer, Object::getObjectExitInterface's "
	"contain fallback RW 0x68BB37, is S-4320). Not ported: the layers of RW 0x68BB9D (the ground layer only, S-362), the UNDER_CONSTRUCTION branch of RW 0x8759FF "
	"(busy and the walk back RW 0x665777, the decomp's moveThroughPortalWithMicropath: a horde under construction has no member on the way into a garrison, counted). Inference: a member on the way that is "
	"gone or dead gives its slot back; the registered set of RW 0x873F30 and the map of the members on the way are kept apart (RW: one set, interface + 0x54)";

int statusBit(const char *name)
{
	return CombatNames::status(name);
}

bool maskTest(const ObjectStatusMaskType &m, int bit)
{
	return bit >= 0 && (m[(size_t)bit >> 5] >> (bit & 31)) & 1u;
}

// RW 0x6901AE / 0x69024C set and clear every bit of the mask through RW 0x68D440
void setStatusMask(Object &obj, const ObjectStatusMaskType &mask, bool on)
{
	for (int bit = 0; bit < (int)(mask.size() * 32); ++bit)
	{
		if (maskTest(mask, bit))
		{
			obj.setStatus((unsigned)bit, on);
		}
	}
}

HordeContainInterface *hordeOf(const Object &obj)
{
	ContainModuleInterface *c = obj.getContain();
	return c ? c->getHordeContainInterface() : nullptr;
}

// RW 0x87B6B2 calcDistSqr: x87 at 24 bits, ((dz * dz + dy * dy) + dx * dx); the differences are exact float subtractions
float calcDistSqr(const Coord3D &a, const Coord3D &b)
{
	const float dx = SimMath::pc24Sub(a.x, b.x);
	const float dy = SimMath::pc24Sub(a.y, b.y);
	const float dz = SimMath::pc24Sub(a.z, b.z);
	return SimMath::pc24Add(SimMath::pc24Add(SimMath::pc24Mul(dz, dz), SimMath::pc24Mul(dy, dy)), SimMath::pc24Mul(dx, dx));
}

bool sameCoord(const Coord3D &a, const Coord3D &b)
{
	return a.x == b.x && a.y == b.y && a.z == b.z; // RW 0x87B722 .. 0x87B747: ucomiss, equal only
}
} // namespace

GarrisonContain::GarrisonContain(Thing *thing, const ModuleData *data, const GarrisonContainModuleData &garrison, const DieMuxData &dieMux,
	const HordeGarrisonContainModuleData *horde)
	: OpenContain(thing, data, garrison.m_open, dieMux)
	, m_garrison(&garrison)
	, m_horde(horde)
{
	for (auto &row : m_pointPositions)
	{
		row.fill(Coord3D{ 0.0f, 0.0f, 0.0f });
	}
	// RW 0x87D334 .. 0x87D34C (HordeGarrisonContain's constructor): the object's model condition word + 0x114 bit 10 (bit 74, CONSTRUCTION_COMPLETE) when it was clear
	if (m_horde)
	{
		if (Object *obj = getObject())
		{
			const int bit = CombatNames::modelCondition("CONSTRUCTION_COMPLETE");
			if (!obj->testModelCondition(bit))
			{
				obj->setModelConditionState(bit, true);
			}
		}
	}
	setWakeFrame(getObject(), UPDATE_SLEEP_NONE); // RW 0x87C8DF answers 1: every frame
	for (const std::string &line : stopLines())
	{
		getObject()->logic().noteStop(line); // the stops of the garrisons reach GameLogic::report().stops in every game that has one
	}
	getObject()->logic().noteStop(GarrisonRules::stopLine());
}

GarrisonContain::~GarrisonContain() = default;

// BFME1 factory 0x00116D80 -> data ctor 0x0024F390, table 0x00CB0E98.
// The similarly named ctor at 0x0022B160 belongs to another registry entry.
class Bfme1SlaughterData : public HordeGarrisonContainBehaviorData
{
public:
	float cashBackPercent = 0.5f;
	static void buildFieldParse(MultiIniFieldParse &parse)
	{
		HordeGarrisonContainBehaviorData::buildFieldParse(parse);
		static const FieldParse fields[] = {
			{"CashBackPercent", INI::parsePercentToReal, nullptr, (int)offsetof(Bfme1SlaughterData, cashBackPercent)},
			{nullptr, nullptr, nullptr, 0}
		};
		parse.add(fields);
	}
};

class Bfme1SlaughterContain final : public GarrisonContain
{
public:
	bool isSlaughterContain() const override { return true; }
	Bfme1SlaughterContain(Thing *thing, const Bfme1SlaughterData *data)
		: GarrisonContain(thing, data, data->horde.m_garrison, data->m_dieMux, &data->horde), m_slaughter(data)
	{

	}
	void xfer(Xfer &x) override
	{
		GarrisonContain::xfer(x); XferVersion v{1, 1}; x.xferVersion(v);
		x.xferInt(&m_pendingCount); x.xferAsciiString(&m_pendingTemplate);
		if (m_pendingCount < 0) throw XferException("BFME1 slaughter: negative pending score count");
	}
	void crc(StateHasher &h) const override
	{
		GarrisonContain::crc(h); h.addI32(m_pendingCount); h.addString(m_pendingTemplate);
	}
	const std::type_info &xferClass() const override { return typeid(Bfme1SlaughterContain); }
	int getContainMax() const override { return m_slaughter->horde.m_maxHordeCapacity; }
	bool addToContain(Object *object) override
	{
		// BFME1 0x0024ECA0: wrapper first; members take the accounting
		// callback 0x0024ED40, not the ordinary garrison entry callback.
		if (!object || object->getContainedBy()) return false;
		if (hordeOf(*object)) return GarrisonContain::addToContain(object);
		Player *owner = object->getControllingPlayer();
		if (!owner) return false;
		Object *horde = nullptr;
		for (Object *wrapper : *getContainedItemsList())
			if (auto *contain = hordeOf(*wrapper); contain && contain->isMemberOrEntering(*object)) { horde = wrapper; break; }
		GameLogic &logic = getObject()->logic();
		int bounty = (int)Economy::templateInt(*object->getTemplate(), "BountyValue");
		if (object->isKindOf((unsigned)CombatNames::kindOf("HERO")))
			if (auto *experience = object->getExperienceTracker()) bounty *= experience->getRank(); // 0x001C9310.
		if (bounty > 0 && m_slaughter->cashBackPercent > 0.0f)
		{
			// 0x0024EDB7: floor(double x87 product), then one float store.
			float amount = SimMath::fstpDword(SimMath::floorD(SimMath::pc24MulW((double)bounty, (double)m_slaughter->cashBackPercent)));
			if (logic.economy().isMultiplayerGame())
				amount = SimMath::pc24Mul(amount, logic.economy().multiPlayMoneyMult(logic.economy().livePlayableCount(false)));
			float production = 1.0f;
			if (getObject()->attributeModifierProduct(ATTRIBUTE_PRODUCTION, nullptr, false, production)) amount = SimMath::pc24Mul(production, amount);
			const int paid = owner->applyHandicapMoney(SimMath::ceilToInt(amount));
			owner->depositMoney((unsigned)paid, true);
			// BFME1 0x0024EF91..0x0024EFD0: the refund also trains
			// the slaughterhouse, using rank and scalar multipliers.
			if (auto *experience = getObject()->getExperienceTracker(); experience && experience->isAcceptingExperiencePoints())
				experience->addExperiencePoints((float)paid, true, true, true, false);
		}
		// BFME1 0x0024F002..0x0024F07B: a nonzero cashback policy
		// retains upgrades only while the exact incoming Team is the same.
		if (m_slaughter->cashBackPercent != 0.0f)
		{
			flushScore(object);
			const TeamID team = object->getTeam() ? object->getTeam()->getID() : 0;
			bool refresh = false;
			if (originalTeamForVariant() != team)
			{
				getObject()->resetBfme1Upgrades(); originalTeamForVariant() = team; refresh = true;
			}
			if (!getObject()->getUpgradeMask().testForAll(object->getUpgradeMask()))
			{
				getObject()->friend_orUpgradeMask(object->getUpgradeMask()); refresh = true;
			}
			if (refresh) getObject()->updateUpgradeModules();
		}
		object->setDrawableHidden(true);
		if (object->testStatus((unsigned)CombatNames::status("HORDE_MEMBER")))
		{
			// 0x0024F084 -> 0x002489E0: members rejoin their
			// garrisoned horde. The final arrival destroys the whole
			// wrapper; killing arrivals individually loses this handoff.
			GarrisonContain::addToContain(object);
			finishEntry();
			if (horde && hordeOf(*horde)->allMembersEntered())
			{
				if (m_slaughter->cashBackPercent != 0.0f)
				{
					m_pendingCount = (int)horde->getContain()->getContainCount() + (int)hordeOf(*horde)->membersEntering().size();
					m_pendingTemplate = object->getTemplate()->getName();
				}
				logic.destroyObject(horde);
			}
		}
		else
		{
			// 0x0024F097..0x0024F0AE: standalone passengers die
			// immediately (NORMAL / UNRESISTABLE), then are destroyed.
			object->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
			logic.destroyObject(object);
			finishEntry();
		}
		return true;
	}
	UpdateSleepTime update() override
	{
		// BFME1 0x0024F350 -> callbacks 0x0024F2D0 / 0x0024F280:
		// each member still outside is ordered into the slaughterhouse.
		const auto wrappers = *getContainedItemsList();
		for (Object *wrapper : wrappers)
		{
			auto *horde = wrapper ? hordeOf(*wrapper) : nullptr;
			if (!horde) continue;
			std::vector<ObjectID> members;
			if (const auto *items = wrapper->getContain()->getContainedItemsList())
				for (Object *member : *items) members.push_back(member->getID());
			const auto entering = horde->membersEntering();
			members.insert(members.end(), entering.begin(), entering.end());
			for (ObjectID id : members)
				if (Object *member = getObject()->logic().findObjectByID(id))
					if (auto *ai = member->getAIUpdateInterface(); ai && ai->currentStateId() != 56 && ai->currentStateId() != 15)
						ai->aiEnter(getObject(), CMD_FROM_AI);
		}
		return GarrisonContain::update();
	}
protected:
	void onContaining(Object *object, bool selected) override
	{
		flushScore(object); // BFME1 0x0024EA60, before the owner changes.
		GarrisonContain::onContaining(object, selected);
	}
	void onRemoving(Object *object) override
	{
		GarrisonContain::onRemoving(object);
		getObject()->setModelConditionState(CombatNames::modelCondition("CONSTRUCTION_COMPLETE"), true); // BFME1 0x0024EAC0.
	}
private:
	void finishEntry()
	{
		// BFME1 0x0024F0AE..0x0024F0F6, for both horde and standalone arrivals.
		if (m_slaughter->cashBackPercent == 0.0f) return;
		if (auto *brain = getObject()->getAIUpdateInterface()) brain->aiIdle(CMD_FROM_AI);
		const ObjectID builder = getObject()->getBuilderID();
		if (builder && builder != getObject()->getID())
			if (Object *worker = getObject()->logic().findObjectByID(builder))
			{
				worker->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
				getObject()->setBuilder(nullptr);
			}
	}
	void flushScore(Object *next)
	{
		// BFME1 0x0024E990: pending troops are lost by the previous
		// house owner and destroyed by the next owner. Both native count
		// helpers are deliberately ungated. Same-player entry only clears.
		if (m_pendingCount <= 0 || m_pendingTemplate.empty() || !next) return;
		auto &logic = getObject()->logic();
		Player *oldOwner = getObject()->getControllingPlayer(), *newOwner = next->getControllingPlayer();
		const auto *type = logic.things().findTemplate(m_pendingTemplate);
		if (oldOwner && newOwner && oldOwner != newOwner && type)
		{
			oldOwner->getScoreKeeper().bfme1SlaughterLost(*type, m_pendingCount);
			newOwner->getScoreKeeper().bfme1SlaughterDestroyed(*type, oldOwner->getPlayerIndex(), m_pendingCount);
		}
		m_pendingCount = 0; m_pendingTemplate.clear();
	}
	int m_pendingCount = 0;
	std::string m_pendingTemplate;
	const Bfme1SlaughterData *m_slaughter;
};

void GarrisonContain::registerClasses(ModuleFactory &modules)
{
	modules.bindDataProc("SlaughterHordeContain", MODULETYPE_BEHAVIOR, [](INI *ini) -> std::shared_ptr<ModuleData> {
		if (ini && ini->bfme1Data())
		{
			auto data = std::make_shared<Bfme1SlaughterData>();
			ini->initFromINIMultiProc(data.get(), &Bfme1SlaughterData::buildFieldParse);
			return data;
		}
		auto data = std::make_shared<SlaughterHordeContainBehaviorData>();
		if (ini) ini->initFromINIMultiProc(data.get(), &SlaughterHordeContainBehaviorData::buildFieldParse);
		return data;
	});
	modules.bindModuleProc("SlaughterHordeContain", MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
		if (auto *typed = dynamic_cast<const Bfme1SlaughterData *>(data)) return std::make_unique<Bfme1SlaughterContain>(thing, typed);
		const auto *typed = dynamic_cast<const SlaughterHordeContainBehaviorData *>(data);
		if (!typed) throw std::logic_error("SlaughterHordeContain: module data is not typed");
		return std::make_unique<SlaughterHordeContain>(thing, typed);
	});
	modules.bindTypedData<CitadelSlaughterHordeContainBehaviorData>("CitadelSlaughterHordeContain", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("CitadelSlaughterHordeContain", MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
		const auto *typed = dynamic_cast<const CitadelSlaughterHordeContainBehaviorData *>(data);
		if (!typed) throw std::logic_error("CitadelSlaughterHordeContain: module data is not typed");
		return std::make_unique<CitadelSlaughterHordeContain>(thing, typed);
	});
	modules.bindTypedData<GarrisonContainBehaviorData>("GarrisonContain", MODULETYPE_BEHAVIOR);
	modules.bindTypedData<HordeGarrisonContainBehaviorData>("HordeGarrisonContain", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("GarrisonContain", MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
		const GarrisonContainBehaviorData *d = dynamic_cast<const GarrisonContainBehaviorData *>(data);
		if (!d)
		{
			throw std::logic_error("GarrisonContain: the module data is not typed (GarrisonContainBehaviorData)");
		}
		return std::make_unique<GarrisonContain>(thing, data, d->garrison, d->m_dieMux, nullptr);
	});
	modules.bindModuleProc("HordeGarrisonContain", MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
		const HordeGarrisonContainBehaviorData *d = dynamic_cast<const HordeGarrisonContainBehaviorData *>(data);
		if (!d)
		{
			throw std::logic_error("HordeGarrisonContain: the module data is not typed (HordeGarrisonContainBehaviorData)");
		}
		return std::make_unique<GarrisonContain>(thing, data, d->horde.m_garrison, d->m_dieMux, &d->horde);
	});
}

std::vector<std::string> GarrisonContain::stopLines()
{
	return { kStopRuntime, kStopLink, kStopNotPorted, kStopExit };
}





int GarrisonContain::getContainMax() const
{
	return openData().m_containMax; // RW 0x86584C: data + 0x70
}

// RW 0x87CEB3: the point through the container's transform, SSE order ((m[r][2] z + m[r][1] y) + m[r][0] x) + t[r]
void GarrisonContain::transformPoint(const Coord3D &local, Coord3D &out) const
{
	const Object *obj = getObject();
	const float *m = obj->getBasis();
	const Coord3D &t = *obj->getPosition();
	const float tt[3] = { t.x, t.y, t.z };
	float w[3];
	for (int r = 0; r < 3; ++r)
	{
		float v = SimMath::addf32(SimMath::mulf32(m[r * 3 + 2], local.z), SimMath::mulf32(m[r * 3 + 1], local.y));
		v = SimMath::addf32(v, SimMath::mulf32(m[r * 3 + 0], local.x));
		w[r] = SimMath::addf32(v, tt[r]);
	}
	out = Coord3D{ w[0], w[1], w[2] };
}

// slots 0x158 / 0x15C / 0x160: the horde garrison's data positions through the transform (RW 0x87D1A7 / 0x87D1E0 / 0x87D219); OpenContain's answer is the container's
// position (RW 0x8657D1 / 0x867ACD, the SHIP branch aside)
bool GarrisonContain::getEntryPosition(Coord3D &out) const
{
	if (!m_horde)
	{
		out = *getObject()->getPosition();
		return true;
	}
	transformPoint(m_horde->m_entryPosition, out);
	return true;
}

bool GarrisonContain::getEntryOffset(Coord3D &out) const
{
	if (!m_horde)
	{
		out = *getObject()->getPosition(); // RW 0x8657B6: slot 0x158's answer for a SHIP, else the position
		return true;
	}
	transformPoint(m_horde->m_entryOffset, out);
	return true;
}

bool GarrisonContain::getExitOffset(Coord3D &out) const
{
	if (!m_horde)
	{
		out = *getObject()->getPosition();
		return true;
	}
	transformPoint(m_horde->m_exitOffset, out);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------------------
// who may enter
// ---------------------------------------------------------------------------------------------------------------------------------

// RW 0x87D252 (the horde garrison's main slot 0x70): a CAN_ENTER_ANYTHING object of another player always fits; otherwise the contained count is below ContainMax
bool GarrisonContain::hasRoomFor(const Object &obj) const
{
	static const int canEnterAnything = statusBit("CAN_ENTER_ANYTHING");
	if (obj.testStatus((unsigned)canEnterAnything) && getObject()->getControllingPlayer() != obj.getControllingPlayer())
	{
		return true;
	}
	return (int)getContainCount() < getContainMax();
}

// RW 0x87B8C5 (GarrisonContain, through OpenContain's RW 0x86603B)
bool GarrisonContain::garrisonAllows(const Object &obj) const
{
	static const int sold = statusBit("SOLD");
	static const int garrisonableUntilDestroyed = CombatNames::kindOf("GARRISONABLE_UNTIL_DESTROYED");
	const Object *container = getObject();
	if (!openContainAllows(obj)) // RW 0x87B8D7: OpenContain RW 0x86603B
	{
		return false;
	}
	// ---- GarrisonContain RW 0x87B8C5 ----
	const BodyModuleInterface *body = container->getBodyModule();
	if (!body || !(body->getHealth() > 0.0f))
	{
		return false;
	}
	if (container->testStatus((unsigned)sold))
	{
		return false;
	}
	if (body->getDamageState() == BODY_REALLYDAMAGED && !container->isKindOf((unsigned)garrisonableUntilDestroyed))
	{
		return false;
	}
	return true;
}

// the contain interface's slot 0x98: GarrisonContain's wrapper RW 0x87B935, HordeGarrisonContain's RW 0x87D0E0; both ask RW 0x87B8C5 first
bool GarrisonContain::isValidContainerFor(const Object &obj, bool checkCapacity, bool checkPath) const
{
	static const CombatNames::Status &st = CombatNames::statuses();
	if (!garrisonAllows(obj))
	{
		return false;
	}
	if (!m_horde)
	{
		// RW 0x87B935 (GarrisonContain's contain interface slot 0x98, the wrapper of RW 0x87B8C5): a NO_GARRISON object (template + 0x10B bit 3, KindOf 27) never
		// enters; with checkCapacity the contained count (interface slot 0x114(0) = RW 0x865CE3: + 0x38) must be below ContainMax (slot 0x70 = RW 0x86584C), a
		// signed compare
		static const int noGarrison = CombatNames::kindOf("NO_GARRISON");
		(void)checkPath;
		if (obj.isKindOf((unsigned)noGarrison))
		{
			return false;
		}
		return !checkCapacity || (int)getContainCount() < getContainMax();
	}
	// ---- HordeGarrisonContain RW 0x87D0E0 ----
	if (checkPath)
	{
		// RW 0x87D114 .. 0x87D153: a path from the object to the EntryOffset (RW 0x87D134 -> 0x6F5BB0, no set given: the AI's; lane QPATH-1), else to the container itself (RW 0x6F5F65, lane GARRISON-2)
		const AIUpdateInterface *ai = obj.getAIUpdateInterface();
		if (ai)
		{
			Coord3D to;
			getEntryOffset(to);
			Coord3D from = *obj.getPosition();
			Pathfinder &pf = ai->world().pathfinder();
			if (!pf.quickDoesPathExist(ai->adapter(), &from, &to, nullptr) &&
				!pf.pathToObject(ai->adapter(), ai->locomotorInfo(), from, ai->world().adapterFor(*getObject())))
			{
				return false;
			}
		}
	}
	if (hordeOf(obj))
	{
		return checkCapacity ? hasRoomFor(obj) : true;
	}
	if (obj.testStatus((unsigned)st.hordeMember))
	{
		Object *horde = nullptr;
		return hordeMemberInside(obj, &horde); // RW 0x87D19A: the member's horde is inside
	}
	return hasRoomFor(obj); // RW 0x87D176: tested whatever checkCapacity says
}

// RW 0x990CB9: a contained object whose horde contain counts `obj` as a member (or one on its way in)
bool GarrisonContain::hordeMemberInside(const Object &obj, Object **horde) const
{
	for (Object *c : *getContainedItemsList()) // contain slot 0x118 (a tunnel answers its network's list)
	{
		HordeContainInterface *h = hordeOf(*c);
		if (h && h->isMemberOrEntering(obj))
		{
			*horde = c;
			return true;
		}
	}
	return false;
}

// ---------------------------------------------------------------------------------------------------------------------------------
// entering
// ---------------------------------------------------------------------------------------------------------------------------------

// RW 0x87CFEB (HordeGarrisonContain) / RW 0x8674C2 (OpenContain)
bool GarrisonContain::addToContain(Object *obj)
{
	if (!obj || obj->getContainedBy())
	{
		return false; // RW 0x87CFF1 / 0x8674E0: an object in a container is not added
	}
	if (!m_horde)
	{
		openContainAdd(obj);
		return true;
	}
	if (HordeContainInterface *h = hordeOf(*obj))
	{
		h->setGarrisoned(true); // RW 0x87D013: horde slot 0x124
		openContainAdd(obj);    // main slot 0x74 = RW 0x87CE1B: OpenContain's add ...
		// ... then RW 0x990E5F: a selected horde of the local player leaves the selection (client side), it takes UNSELECTABLE and leaves the world unless it holds the Ring
		static const int unselectable = statusBit("UNSELECTABLE");
		static const int holdingTheRing = statusBit("HOLDING_THE_RING");
		obj->setStatus((unsigned)unselectable, true);
		if (obj->isInWorld() && !obj->testStatus((unsigned)holdingTheRing))
		{
			obj->logic().friend_containLeaveWorld(*obj);
		}
		redeployOccupants(); // main slot 0x48
		return true;
	}
	Object *horde = nullptr;
	if (hordeMemberInside(*obj, &horde))
	{
		// main slot 0x78 = RW 0x87CD76 -> RW 0x990DEA: the member's horde takes it back (when the horde still waits for members) ...
		HordeContainInterface *h = hordeOf(*horde);
		bool joined = false;
		if (!h->allMembersEntered())
		{
			h->acceptMemberFromGarrison(obj);
			h->setLastMemberEnteredFrame(obj->logic().getFrame());
			if (h->allMembersEntered())
			{
				// RW 0x990E35: a global byte (RW 0xDE7744 + 0x28) is raised, the frame cleared
				h->setLastMemberEnteredFrame(0);
			}
			joined = true;
		}
		else
		{
			h->setLastMemberEnteredFrame(0);
		}
		if (joined)
		{
			++m_stats.membersEntered;
			onContaining(obj, false); // RW 0x87CD96: GarrisonContain::onContaining(member, false)
			redeployOccupants();
		}
		redeployOccupants(); // RW 0x87D024: main slot 0x48 again
		return joined;
	}
	openContainAdd(obj); // main slot 0x74
	redeployOccupants();
	return true;
}





// RW 0x87BEC8 GarrisonContain::onContaining
void GarrisonContain::onContaining(Object *obj, bool wasSelected)
{
	(void)wasSelected; // RW 0x865F9A OpenContain::onContaining: the EnterSound (client side)
	static const CombatNames::Status &st = CombatNames::statuses();
	Object *container = getObject();
	obj->setDisabled(3, (UnsignedInt)UPDATE_SLEEP_FOREVER);       // RW 0x87BEE6: DISABLED_HELD (RW 0x692432)
	obj->setStatus((unsigned)st.insideGarrison, true);            // RW 0x87BEF1
	container->setStatus((unsigned)st.canAttack, true);           // RW 0x87BEFC
	obj->setWeaponBonusCondition(0, true);                        // RW 0x87BF01: + 0x39C bit 0 (GARRISONED)
	obj->setPosition(container->getPosition());                   // RW 0x87BF0E
	if (ridersFireFromContainer())
	{
		obj->setDrawableHidden(true); // RW 0x87BF38
	}
	recalcApparentControllingPlayer(); // RW 0x87BF41: slot 0x50
	// lane GARRISONWEAPON-1, RW 0x87BF44 .. 0x87BF9D: a rider whose template has a CONTAINED weapon set (RW 0x691014(20)) takes the weapon set flag CONTAINED
	// (RW 0x691059(20): Object + 0x38C bit 20, the weapon set update, the mapped model condition), then so does every member of its horde that has one
	if (hasContainedWeaponSet(*obj))
	{
		obj->setWeaponSetFlag(kWeaponSetContained, true);
		setContainedOnHordeMembers(*obj);
	}
}

// RW 0x691014(20): the object's template has a weapon set for WeaponSetType CONTAINED
bool GarrisonContain::hasContainedWeaponSet(const Object &obj)
{
	const ObjectWeapons *w = obj.getWeapons();
	return w && w->hasWeaponSetFor(kWeaponSetContained);
}

// RW 0x87BF5D .. 0x87BF9D / 0x87C225 .. 0x87C267: the rider's horde interface (RW 0x68C866: Object + 0x258 slot 0x7C), its member list (horde slot 0x108)
// in order; each member with a CONTAINED weapon set takes the flag (RW 0x691059(20)). Both the entry and the exit SET it on the members (retail's own
// bytes); a member's own exit through onRemoving clears its flag
void GarrisonContain::setContainedOnHordeMembers(Object &rider)
{
	ContainModuleInterface *contain = rider.getContain();
	if (!contain || !contain->getHordeContainInterface())
	{
		return;
	}
	if (const ContainModuleInterface::ContainedItemsList *members = contain->getContainedItemsList())
	{
		for (Object *m : *members)
		{
			if (m && hasContainedWeaponSet(*m))
			{
				m->setWeaponSetFlag(kWeaponSetContained, true);
			}
		}
	}
}

// ---------------------------------------------------------------------------------------------------------------------------------
// leaving
// ---------------------------------------------------------------------------------------------------------------------------------

// RW 0x87D04B (HordeGarrisonContain) / RW 0x8665BE (OpenContain)
void GarrisonContain::removeFromContain(Object *obj)
{
	if (!obj)
	{
		return;
	}
	if (!m_horde)
	{
		openContainRemove(obj);
		return;
	}
	if (HordeContainInterface *h = hordeOf(*obj))
	{
		openContainRemove(obj);           // RW 0x87CE3D: OpenContain's removal ...
		Object *rider = obj;              // ... and RW 0x990EE6: back into the world, not UNSELECTABLE
		if (!rider->isInWorld())
		{
			rider->logic().friend_containEnterWorld(*rider);
		}
		static const int unselectable = statusBit("UNSELECTABLE");
		rider->setStatus((unsigned)unselectable, false);
		h->setGarrisoned(false); // horde slot 0x128
	}
	else
	{
		static const CombatNames::Status &st = CombatNames::statuses();
		if (obj->testStatus((unsigned)st.hordeMember))
		{
			// RW 0x87CDD6: a member: GarrisonContain::onRemoving, its drawable shown, back into the world
			onRemoving(obj);
			obj->setDrawableHidden(false);
			if (!obj->isInWorld())
			{
				obj->logic().friend_containEnterWorld(*obj);
			}
		}
		else
		{
			openContainRemove(obj);
			obj->setDrawableHidden(false); // RW 0x87D0A5 .. 0x87D0BF: a hidden drawable is shown
		}
	}
	m_nextExitFrame = m_horde->m_exitDelay + getObject()->logic().getFrame(); // RW 0x87D0C4: ExitDelay + now
}


// RW 0x87BFA6 GarrisonContain::onRemoving
void GarrisonContain::onRemoving(Object *obj)
{
	static const CombatNames::Status &st = CombatNames::statuses();
	Object *container = getObject();
	// RW 0x8680F4 OpenContain::onRemoving: the ExitSound, the door conditions, ModifierToGiveOnExit (S-1100)
	removeObjectFromGarrisonPoint(obj, -1);                  // RW 0x87BFCC
	obj->setWeaponBonusCondition(0, false);                  // RW 0x87BFD1
	obj->clearDisabled(3);                                   // RW 0x87BFDE: DISABLED_HELD
	obj->setStatus((unsigned)st.insideGarrison, false);      // RW 0x87BFE9
	if (getContainCount() == 0)
	{
		container->setStatus((unsigned)st.canAttack, false); // RW 0x87C024
		m_hiddenFlag = false;
		static const int garrisoned = CombatNames::modelCondition("GARRISONED");
		if (container->testModelCondition(garrisoned))
		{
			container->setModelConditionState(garrisoned, false); // RW 0x87C03C
		}
	}
	else if ((int)getContainCount() != (int)m_stealthUnitsContained)
	{
		m_hiddenFlag = false;
	}
	// RW 0x87C094 .. 0x87C0A8 (lane OCCLUDE-1): the rider's safe occlusion frame (+ 0x444) = the frame + its template's OcclusionDelay (presentation only)
	obj->setSafeOcclusionFrame(obj->logic().getFrame() + Object::occlusionDelayOf(*obj->getTemplate(), obj->logic()));
	recalcApparentControllingPlayer(); // RW 0x87C06B: slot 0x50
	// RW 0x87C0B6 calls RW 0x86588C and enters the killing branch only when it answers true (the kill-on-death byte AND KillPassengersOnDeath), together with
	// a body at 0 or below health (RW 0x87C0CE .. 0x87C0D7): there the rider is flung and killed, an ENCLOSED one destroyed (RW 0x87C0DD .. 0x87C209).
	// The sale clears the byte first (RW 0x865623), so a sold garrison's riders leave the dead structure alive (S-1980 / S-1100: the fling itself is not ported)
	if (getKillPassengersOnDeath() && container->getBodyModule() && !(container->getBodyModule()->getHealth() > 0.0f))
	{
		++m_openStats.ridersDestroyedOnDeath;
		container->logic().reportError("GarrisonContain of " + container->getTemplate()->getName() + ": the KillPassengersOnDeath branch of RW 0x87C0DD is not ported (S-1100)");
	}
	// lane GARRISONWEAPON-1, RW 0x87C20E .. 0x87C267 (both branches end here, RW 0x87C0BD / 0x87C202): a rider with a CONTAINED weapon set loses the flag
	// (RW 0x691106(20)), then its horde's members with one take it (RW 0x691059(20), as on the entry)
	if (hasContainedWeaponSet(*obj))
	{
		obj->setWeaponSetFlag(kWeaponSetContained, false);
		setContainedOnHordeMembers(*obj);
	}
}


// RW 0x87C6CE GarrisonContain::recalcApparentControllingPlayer (BFME2 0x00479432, GarrisonContain.cpp, tier B same shape),
// the ported part. Lane GARRISON-4 (the owner's 2026-10-22 report: a neutral stone tower's exit button stayed greyed after his units went in):
// RW 0x87C6D7 .. 0x87C71C: the original team's id (contain + 0xDC) is taken from the object's team (+ 0x31C, the team's id + 0x34) when it is 0 or
// TeamFactory::findTeamByID (RW 0x7A1EEE) no longer finds it, and cleared when the object has no team. With riders, the first one in the list (RW 0x865598)
// gives the container its controlling player's (RW 0x68B678) default team (Player + 0x30C) through Object::setTeam (RW 0x87C7B8 -> RW 0x69954A):
// a neutral tower becomes the garrisoning player's, so its command set is no foreign view on his control bar (RW 0x94397F). Empty, the original team
// comes back (RW 0x87C7BF .. 0x87C7D8), or its id is dropped when that team is gone. Then GARRISONED is shown (RW 0x87C86E, for the local player's own or a
// not-stealthed garrison: the logic sets it whatever the viewer, S-1100) and the points are loaded once (RW 0x87C895).
// Not ported: the hidden byte + 0x9BD's set (RW 0x87C75B .. 0x87C797: the first rider neither RW 0x693BF2 nor status 0x11 and every rider stealthed,
// slot 0x124; the port only clears it), the indicator colour of the apparent controller (RW 0x87C881 .. 0x87C8B4, client side)
Team *GarrisonContain::originalTeam() const
{
	if (m_originalTeam == 0)
		return nullptr; // RW 0x87B6A4
	return getObject()->logic().players().teams().findTeamByID(m_originalTeam); // RW 0x87B6AC
}

void GarrisonContain::setOriginalTeam(const Team *team)
{
	m_originalTeam = team ? team->getID() : 0; // RW 0x87B682 .. 0x87B691
}

void GarrisonContain::recalcApparentControllingPlayer()
{
	Object *container = getObject();
	TeamFactory &teams = container->logic().players().teams();
	if (container->getTeam() && (m_originalTeam == 0 || !teams.findTeamByID(m_originalTeam)))
	{
		m_originalTeam = container->getTeam()->getID(); // RW 0x87C6FF .. 0x87C70B
	}
	if (!container->getTeam())
	{
		m_originalTeam = 0; // RW 0x87C71C
	}
	if (getContainCount() == 0)
	{
		if (Team *original = teams.findTeamByID(m_originalTeam))
		{
			container->setTeam(original); // RW 0x87C7D8
		}
		else
		{
			m_originalTeam = 0; // RW 0x87C7DF
		}
		m_hiddenFlag = false; // RW 0x87C7E5
		return;
	}
	const ContainModuleInterface::ContainedItemsList *riders = getContainedItemsList();
	const Object *first = riders && !riders->empty() ? riders->front() : nullptr;
	if (first)
	{
		const Player *owner = first->getControllingPlayer();
		if (Team *team = owner ? owner->getDefaultTeam() : nullptr)
		{
			container->setTeam(team); // RW 0x87C7B8
		}
	}
	static const int garrisoned = CombatNames::modelCondition("GARRISONED");
	if (!container->testModelCondition(garrisoned))
	{
		container->setModelConditionState(garrisoned, true);
	}
	if (!m_pointsLoaded)
	{
		loadGarrisonPoints();
	}
}

// ---------------------------------------------------------------------------------------------------------------------------------
// the garrison points
// ---------------------------------------------------------------------------------------------------------------------------------

// RW 0x87B0F1
int GarrisonContain::findConditionIndex() const
{
	const BodyModuleInterface *body = getObject()->getBodyModule();
	const int state = body ? (int)body->getDamageState() : 0;
	if (state == 0)
	{
		return 0;
	}
	if (state == 1)
	{
		return 1;
	}
	return state > 1 && state < 4 ? 2 : -1;
}

// RW 0x87C2B7 GarrisonContain::loadGarrisonPoints
void GarrisonContain::loadGarrisonPoints()
{
	Object *container = getObject();
	for (auto &row : m_pointPositions)
	{
		row.fill(*container->getPosition());
	}
	// the bone prefix: RW 0x86630B(null) is the first PassengerBonePrefix entry's prefix, "ARROW_" (RW 0xC59988) when there is none
	const std::vector<PassengerBonePrefixEntry> &prefixes = openData().m_passengerBonePrefix;
	const std::string prefix = prefixes.empty() ? std::string("ARROW_") : prefixes.front().bonePrefix;
	// the three damage states' flags: RW 0x87C30F .. 0x87C3F8 (clear DAMAGED / REALLYDAMAGED / RUBBLE / SPECIAL_DAMAGED and set GARRISONED; clear REALLYDAMAGED /
	// RUBBLE / SPECIAL_DAMAGED and set DAMAGED; clear DAMAGED / RUBBLE / SPECIAL_DAMAGED and set REALLYDAMAGED) applied to the object's flags for the query
	static const int damaged = CombatNames::modelCondition("DAMAGED");
	static const int reallyDamaged = CombatNames::modelCondition("REALLYDAMAGED");
	static const int rubble = CombatNames::modelCondition("RUBBLE");
	static const int specialDamaged = CombatNames::modelCondition("SPECIAL_DAMAGED");
	static const int garrisoned = CombatNames::modelCondition("GARRISONED");
	const int clearBits[3][3] = { { damaged, reallyDamaged, rubble }, { reallyDamaged, rubble, specialDamaged }, { damaged, rubble, specialDamaged } };
	const int setBits[3] = { garrisoned, damaged, reallyDamaged };
	ProjectileLaunchOffsets *provider = container->logic().combat().launchOffsets();
	for (int c = 0; c < GARRISON_POINT_CONDITIONS; ++c)
	{
		Object::ModelConditionBits bits = container->getModelConditionBits();
		auto clearBit = [&bits](int b) { bits[(size_t)b >> 5] &= ~(1u << (b & 31)); };
		for (int b : clearBits[c])
		{
			clearBit(b);
		}
		if (c == 0)
		{
			clearBit(specialDamaged);
		}
		bits[(size_t)setBits[c] >> 5] |= 1u << (setBits[c] & 31);
		int count = 0;
		if (!provider)
		{
			++m_stats.boneQueriesWithoutProvider; // no W3D assets: no bones (S-460)
		}
		else
		{
			float bones[MAX_GARRISON_POINTS][12];
			count = provider->multiLogicalBones(*container, prefix, bits, MAX_GARRISON_POINTS, bones);
			for (int i = 0; i < count; ++i)
			{
				// RW 0x68C6BD: RW 0x70BCE7 convertBonePosToWorldPos, the translation through the object's transform
				transformPoint(Coord3D{ bones[i][3], bones[i][7], bones[i][11] }, m_pointPositions[c][(size_t)i]);
			}
			if (count < 0)
			{
				count = 0;
			}
		}
		m_pointCount[c] = count;
	}
	m_pointsLoaded = true; // RW 0x87C54C
	if (garrison().m_mobileGarrison)
	{
		++m_stats.mobileUnported; // RW 0x87C55D (S-1100)
	}
}

// RW slot 0x6C of the main vtable (BFME1 getObjectGarrisonPointIndex): the first point that holds `id`
int GarrisonContain::getObjectGarrisonPointIndex(ObjectID id) const
{
	if (id == INVALID_ID)
	{
		return -1;
	}
	for (int i = 0; i < MAX_GARRISON_POINTS; ++i)
	{
		if (m_points[(size_t)i].object == id)
		{
			return i;
		}
	}
	return -1;
}

// RW 0x87B6E1
int GarrisonContain::findClosestFreeGarrisonPointIndex(int condition, const Coord3D *targetPos) const
{
	if (!targetPos || m_pointsInUse == MAX_GARRISON_POINTS || condition < 0 || m_pointCount[condition] <= m_pointsInUse)
	{
		return -1;
	}
	if (sameCoord(*targetPos, *getObject()->getPosition()))
	{
		for (int i = 0; i < MAX_GARRISON_POINTS; ++i)
		{
			if (m_points[(size_t)i].object == INVALID_ID)
			{
				return i;
			}
		}
		return condition; // RW 0x87B763: the loop's fall-through answers the condition index
	}
	int best = -1;
	float bestDist = 3.4028234663852886e+38f; // RW 0xBD1910
	for (int i = 0; i < m_pointCount[condition]; ++i)
	{
		if (m_points[(size_t)i].object != INVALID_ID)
		{
			continue;
		}
		const float d = calcDistSqr(*targetPos, m_pointPositions[(size_t)condition][(size_t)i]);
		if (bestDist > d) // RW 0x87B7B0: fcompi, strictly nearer
		{
			bestDist = d;
			best = i;
		}
	}
	return best;
}

// RW 0x87B042
void GarrisonContain::putObjectAtGarrisonPoint(Object *obj, ObjectID target, int condition, int index)
{
	if (!obj || index < 0 || index >= MAX_GARRISON_POINTS || condition < 0 || condition >= GARRISON_POINT_CONDITIONS)
	{
		return;
	}
	GarrisonPoint &p = m_points[(size_t)index];
	if (p.object != INVALID_ID)
	{
		return;
	}
	Coord3D pos = m_pointPositions[(size_t)condition][(size_t)index];
	obj->setPosition(&pos);
	p.object = obj->getID();
	p.target = target;
	p.placedFrame = obj->logic().getFrame();
	++m_pointsInUse;
	++m_stats.pointsTaken;
}

// RW 0x87B123: index -1 removes `obj` from every point that holds it; else the point is freed when it holds it
void GarrisonContain::removeObjectFromGarrisonPoint(Object *obj, int index)
{
	if (!obj)
	{
		return;
	}
	if (index == -1)
	{
		for (int i = 0; i < MAX_GARRISON_POINTS; ++i)
		{
			if (m_points[(size_t)i].object == obj->getID())
			{
				removeObjectFromGarrisonPoint(obj, i);
			}
		}
		return;
	}
	if (index < 0 || index >= MAX_GARRISON_POINTS || m_points[(size_t)index].object != obj->getID())
	{
		return;
	}
	m_points[(size_t)index] = GarrisonPoint();
	--m_pointsInUse;
}

// RW 0x87B83E
void GarrisonContain::putObjectAtBestGarrisonPoint(Object *obj, Object *target, const Coord3D *targetPos)
{
	if (!obj)
	{
		return;
	}
	const Coord3D *pos = target ? target->getPosition() : targetPos;
	if (!pos)
	{
		return;
	}
	if (getObjectGarrisonPointIndex(obj->getID()) != -1)
	{
		return; // RW 0x87B86A: already on a point
	}
	const int condition = findConditionIndex();
	const int index = findClosestFreeGarrisonPointIndex(condition, pos);
	if (index == -1)
	{
		return;
	}
	putObjectAtGarrisonPoint(obj, target ? target->getID() : INVALID_ID, condition, index);
}

// RW 0x87C5D8 (tier A; the BFME2 decomp's attempt for 0x47933C): a point whose object still exists and whose current weapon (RW 0x68B58C(0)) is a MeleeWeapon
// (the weapon template's byte + 0x125, RW 0x441B59) is freed (RW 0x87B123). A point whose object is gone is not freed here (RW 0x87C5FF: no object, next point)
bool GarrisonContain::currentWeaponIsMelee(const Object &obj)
{
	const ObjectWeapons *w = obj.getWeapons();
	const Weapon *cur = w ? w->currentWeapon() : nullptr;
	return cur && cur->getTemplate() && cur->getTemplate()->m_meleeWeapon;
}

void GarrisonContain::removeInvalidObjectsFromGarrisonPoints()
{
	if (m_pointsInUse == 0)
	{
		return;
	}
	for (int i = 0; i < MAX_GARRISON_POINTS; ++i)
	{
		Object *obj = getObject()->logic().findObjectByID(m_points[(size_t)i].object);
		if (obj && currentWeaponIsMelee(*obj))
		{
			removeObjectFromGarrisonPoint(obj, i);
		}
	}
}

namespace
{
// the victim / victim position pair of RW 0x668303 / 0x664CB3 (AI getCurrentVictim / the attack position)
void victimOf(Object &obj, Object *&victim, const Coord3D *&victimPos)
{
	victim = nullptr;
	victimPos = nullptr;
	if (AIUpdateInterface *ai = obj.getAIUpdateInterface())
	{
		victim = ai->currentVictim();
	}
}
} // namespace

// RW 0x87BBE8 GarrisonContain::addValidObjectsToGarrisonPoints
void GarrisonContain::addValidObjectsToGarrisonPoints()
{
	static const int contesting = statusBit("CONTESTING_BUILDING");
	const std::vector<Object *> contained(m_contained.begin(), m_contained.end());
	for (Object *obj : contained)
	{
		if (obj->testStatus((unsigned)contesting))
		{
			continue;
		}
		HordeContainInterface *h = hordeOf(*obj);
		std::vector<Object *> riders;
		if (!obj->getContain())
		{
			riders.push_back(obj);
		}
		else if (h)
		{
			// RW 0x87BC4E .. 0x87BC7F: the horde's members (horde slot 0x108) with a current weapon (RW 0x68B58C(0)) that is not a MeleeWeapon (RW 0x441B59)
			if (const ContainedItemsList *members = obj->getContain()->getContainedItemsList())
			{
				for (Object *m : *members)
				{
					const ObjectWeapons *w = m->getWeapons();
					if (w && w->currentWeapon() && !currentWeaponIsMelee(*m))
					{
						riders.push_back(m);
					}
				}
			}
		}
		else
		{
			continue; // RW 0x87BC40: a rider with a contain that is not a horde
		}
		for (Object *r : riders)
		{
			if (!r->getAIUpdateInterface())
			{
				continue;
			}
			Object *victim = nullptr;
			const Coord3D *victimPos = nullptr;
			victimOf(*r, victim, victimPos);
			const Coord3D *pos = nullptr;
			if (!victim && !victimPos)
			{
				if (ridersFireFromContainer())
				{
					continue; // RW 0x87BCD9 / 0x87BD4D: an ENCLOSED rider without a victim takes no point
				}
				pos = r->getPosition();
			}
			else
			{
				pos = victimPos;
			}
			putObjectAtBestGarrisonPoint(r, victim, pos);
		}
	}
}

// RW 0x87C631 GarrisonContain::redeployOccupants
void GarrisonContain::redeployOccupants()
{
	Object *container = getObject();
	static const int garrisoned = CombatNames::modelCondition("GARRISONED");
	if (getContainCount() > 0 && !container->testModelCondition(garrisoned))
	{
		container->setModelConditionState(garrisoned, true); // RW 0x87C672
	}
	// RW 0x87C679 .. 0x87C6C7: the points' + 0x08 field is kept over the remove / add pass for the objects that keep a point
	std::array<GarrisonPoint, MAX_GARRISON_POINTS> saved = m_points;
	removeInvalidObjectsFromGarrisonPoints();
	addValidObjectsToGarrisonPoints();
	for (const GarrisonPoint &p : saved)
	{
		if (p.object == INVALID_ID)
		{
			continue;
		}
		const int index = getObjectGarrisonPointIndex(p.object);
		if (index != -1)
		{
			m_points[(size_t)index].placedFrame = p.placedFrame;
		}
	}
}

// RW 0x87BD77 GarrisonContain::trackTargets
void GarrisonContain::trackTargets()
{
	const int condition = findConditionIndex();
	const std::vector<Object *> contained(m_contained.begin(), m_contained.end());
	for (Object *obj : contained)
	{
		const int index = getObjectGarrisonPointIndex(obj->getID());
		if (index == -1 || !obj->getAIUpdateInterface())
		{
			continue;
		}
		Object *victim = nullptr;
		const Coord3D *victimPos = nullptr;
		victimOf(*obj, victim, victimPos);
		const Coord3D *pos = victim ? victim->getPosition() : victimPos;
		if (!pos)
		{
			continue;
		}
		const int best = findClosestFreeGarrisonPointIndex(condition, pos);
		if (best == -1)
		{
			continue;
		}
		const float toPoint = calcDistSqr(*pos, m_pointPositions[(size_t)condition][(size_t)best]);
		if (toPoint < calcDistSqr(*pos, *obj->getPosition()))
		{
			removeObjectFromGarrisonPoint(obj, index);
			putObjectAtGarrisonPoint(obj, victim ? victim->getID() : INVALID_ID, condition, best);
			++m_stats.pointsMoved;
		}
	}
}

// ---------------------------------------------------------------------------------------------------------------------------------
// update, death, creation
// ---------------------------------------------------------------------------------------------------------------------------------

void GarrisonContain::onObjectCreated()
{
	createInitialRoster();
}

// RW 0x87BA4C: InitialRoster count objects of the named template for the container's player, each added when the contain accepts it (slot 0x98(obj, 1, 0))
void GarrisonContain::createInitialRoster()
{
	if (m_rosterCreated)
	{
		return;
	}
	m_rosterCreated = true;
	const GarrisonContainModuleData &g = garrison();
	if (g.m_initialRosterCount <= 0)
	{
		return;
	}
	Object *container = getObject();
	GameLogic &logic = container->logic();
	const ThingTemplate *t = logic.things().findTemplate(g.m_initialRosterName);
	Player *owner = container->getControllingPlayer();
	if (!t || !owner)
	{
		logic.reportError("GarrisonContain of " + container->getTemplate()->getName() + ": InitialRoster " + g.m_initialRosterName + " cannot be made");
		return;
	}
	for (int i = 0; i < g.m_initialRosterCount; ++i)
	{
		Object *o = logic.newObject(t, owner->getDefaultTeam(), ObjectStatusMaskType{});
		if (o && isValidContainerFor(*o, true, false))
		{
			addToContain(o);
		}
	}
}

// RW 0x87C8DF GarrisonContain::update
UpdateSleepTime GarrisonContain::update()
{
	OpenContain::update(); // RW 0x87C8E9: OpenContain::update RW 0x86702D (the door timer, the wanters)
	const std::vector<Object *> contained(m_contained.begin(), m_contained.end());
	for (Object *obj : contained)
	{
		if (obj->isEffectivelyDead())
		{
			removeFromContain(obj); // RW 0x87C928: interface slot 0xA4(obj, false)
			// RW 0x87C93C .. 0x87C951 (lane OCCLUDE-1): + 0x444 = the frame + LOGICFRAMES_PER_SECOND (RW 0xD9F608 = 5) * 1000 (presentation only)
			obj->setSafeOcclusionFrame(obj->logic().getFrame() + 5u * 1000u);
		}
	}
	removeInvalidObjectsFromGarrisonPoints();
	addValidObjectsToGarrisonPoints();
	trackTargets();
	if (garrison().m_doHealing && !m_contained.empty())
	{
		++m_stats.healUnported; // RW 0x87BE7C (S-1100)
	}
	return UPDATE_SLEEP_NONE;
}


// RW 0x87B3EC GarrisonContain::validateRallyPoint (BFME2 decomp GarrisonContain.cpp, tier A): a valid rally point (+ 0x9DE == 1) is kept when
// findPositionAround finds a spot at it (radius 0, FPF_IGNORE_ALLY_OR_NEUTRAL_UNITS, the container ignored and the relationship object; the spot found is not
// kept), else it is no longer valid; an invalid one is searched around the container from its bounding circle radius (+ 0xB8) to 1.8 times it (RW 0xBE9B44,
// SSE) straight into + 0x9D0, valid when found. Both searches take the random start angle (the FindPositionOptions constructor's -99999.9: a logic random draw
// each). RotWK reads + 0x9D0 nowhere else but in the save (RW 0x87B65E): the exit (RW 0x87CA2B) uses the EntryPosition
void GarrisonContain::validateRallyPoint()
{
	Object *container = getObject();
	if (m_rallyValid)
	{
		FindPositionOptions options;
		options.flags = FPF_IGNORE_ALLY_OR_NEUTRAL_UNITS;
		options.ignoreObject = container;
		options.relationshipObject = container;
		Coord3D found;
		if (!FindPosition::findPositionAround(container->logic(), m_exitRallyPoint, options, found))
		{
			m_rallyValid = false;
		}
	}
	if (!m_rallyValid)
	{
		FindPositionOptions options;
		options.flags = FPF_IGNORE_ALLY_OR_NEUTRAL_UNITS;
		options.minRadius = CombatQueries::boundingCircleRadius(*container);
		options.maxRadius = SimMath::mulf32(options.minRadius, 1.8f);
		options.ignoreObject = container;
		options.relationshipObject = container;
		m_rallyValid = FindPosition::findPositionAround(container->logic(), *container->getPosition(), options, m_exitRallyPoint);
	}
}

// RW 0x87B4DC GarrisonContain::removeAllContained: with riders (slot 0x114(0)) the exit position search (RW 0x87B3EC), OpenContain's RW 0x866675 (each rider
// through RW 0x865EB6 until the list is empty), slot 0x50
void GarrisonContain::removeAllContained()
{
	if (getContainCount() == 0)
	{
		return;
	}
	validateRallyPoint(); // RW 0x87B4F0
	while (!m_contained.empty())
	{
		Object *r = m_contained.front();
		removeFromContain(r);
		if (!m_contained.empty() && m_contained.front() == r)
		{
			openContainRemove(r); // the horde garrison's removal of a member took another path: the list still holds it
		}
		++m_openStats.ejectedOnDeath;
	}
	recalcApparentControllingPlayer();
}

void GarrisonContain::onDelete()
{
	// ZH OpenContain::onDelete is not in RotWK's GarrisonContain table: the riders stay where removeAllContained / onDie left them. A container deleted with riders
	// (a destroyObject without a death) lets them go here (inference, S-1100), the parts of onRemoving that touch the riders only (the container is going away):
	// out of the contain, back in the world, shown, no longer held or INSIDE_GARRISON, a horde no longer garrisoned and its members likewise
	static const CombatNames::Status &st = CombatNames::statuses();
	auto release = [](Object *o) {
		o->clearDisabled(3);
		o->setStatus((unsigned)st.insideGarrison, false);
		o->setWeaponBonusCondition(0, false);
		o->setDrawableHidden(false);
		if (!o->isInWorld() && !o->isDestroyed())
		{
			o->logic().friend_containEnterWorld(*o);
		}
	};
	const std::vector<Object *> riders(m_contained.begin(), m_contained.end());
	m_contained.clear();
	for (Object *r : riders)
	{
		if (HordeContainInterface *h = hordeOf(*r))
		{
			h->setGarrisoned(false);
			if (const ContainedItemsList *members = r->getContain()->getContainedItemsList())
			{
				for (Object *m : *members)
				{
					release(m);
				}
			}
		}
		objectOnRemovedFrom(r);
		release(r);
	}
	m_points.fill(GarrisonPoint());
	m_pointsInUse = 0;
}

void GarrisonContain::containReactToTransformChange()
{
	// ZH OpenContain::containReactToTransformChange moves the riders with the container; a garrison does not move (MobileGarrison is not ported)
}

// ---------------------------------------------------------------------------------------------------------------------------------
// exiting
// ---------------------------------------------------------------------------------------------------------------------------------

// RW 0x991027 (the horde garrison's slot 0x80): every rider: a horde gets slot 0x84 (its AI command 0x3E), another rider with an AI gets aiExit (command 0x1A)
// RW 0x867D6A (a plain GarrisonContain's slot 0x80, contain table RW 0xC5C698 + 0x80): every rider with an AI gets aiExit, no class checks (the same body as
// OpenContain::orderAllPassengersToExit; only TunnelContain (RW 0xC5DCE0) and HordeGarrisonContain (RW 0xC5C9F0) point slot 0x80 at RW 0x87CE8F -> RW 0x991027).
// lane PORT-329: branch by the contain's class on the module data pointer (m_horde, set for the HordeGarrisonContain family only)
void GarrisonContain::orderAllPassengersToExit(int source)
{
	if (!m_horde)
	{
		OpenContain::orderAllPassengersToExit(source); // RW 0x867D6A
		return;
	}
	const ContainedItemsList &list = *getContainedItemsList(); // RW 0x991027 reads contain slot 0x118 (a tunnel answers its network's list)
	const std::vector<Object *> riders(list.begin(), list.end());
	for (Object *r : riders)
	{
		if (HordeContainInterface *h = hordeOf(*r))
		{
			h->exitContainer(getObject(), source);
		}
		else if (r->getContain())
		{
			continue;
		}
		else if (AIUpdateInterface *ai = r->getAIUpdateInterface())
		{
			ai->aiExit(getObject(), (CommandSourceType)source);
		}
	}
}


// RW 0x87CE66 (the horde garrison's exit interface slot 0): busy until the next exit frame; GarrisonContain's RW 0x9188EB is never busy
bool GarrisonContain::isExitBusy() const
{
	return m_horde && getObject()->logic().getFrame() < m_nextExitFrame;
}

// exit interface slot 4 RW 0x88B20C: door 0 (DOOR_1) for every object
int GarrisonContain::reserveDoorForExit(const Object &obj)
{
	(void)obj;
	return 0;
}

// RW 0x87D3CA (HordeGarrisonContain) / RW 0x87CA2B (GarrisonContain)
void GarrisonContain::exitObjectViaDoor(Object *obj, int door)
{
	if (!obj)
	{
		return;
	}
	HordeContainInterface *h = m_horde ? hordeOf(*obj) : nullptr;
	if (!h)
	{
		exitOneObject(obj, door);
		return;
	}
	// the horde's members: first those out of the world, then the rest, one per call when ExitDelay is set; then the horde object
	std::vector<Object *> members;
	if (const ContainedItemsList *items = obj->getContain()->getContainedItemsList())
	{
		members.assign(items->begin(), items->end());
	}
	for (Object *m : members)
	{
		if (!m->isInWorld())
		{
			h->releaseMemberForGarrison(m); // RW 0x87D434: horde slot 0xA8
			exitOneObject(m, door);
			if (m_horde->m_exitDelay != 0)
			{
				return;
			}
		}
	}
	members.clear();
	if (const ContainedItemsList *items = obj->getContain()->getContainedItemsList())
	{
		members.assign(items->begin(), items->end());
	}
	for (Object *m : members)
	{
		h->releaseMemberForGarrison(m);
		exitOneObject(m, door);
		if (m_horde->m_exitDelay != 0)
		{
			return;
		}
	}
	exitOneObject(obj, door); // RW 0x87D492: the horde object last (RW 0x87CA2B takes its members back, slot 0x10)
}

// RW 0x87CA2B (TARGET, read in full; lane GARRISON-3, the owner's feedback G6):
//   1. contain slot 0xA4(obj, false): out of the contain;
//   2. the angle is the container's (+ 0x44), the position the EntryPosition (contain slot 0x158); with an AI (+ 0x260) and a current locomotor (AI + 0x1F0) the
//      cell is tested (RW 0x6E8707 on the ground layer): a failed test moves the point back along the container's facing by its bounding circle radius
//      (+ 0xB8; x87: pos - cos(angle) * r, pos - sin(angle) * r), a second failure to the other side (pos + 2 * cos(angle) * r, the doubling `fadd st0, st0`),
//      a third to the container's position;
//   3. RW 0x696E63(pos, 1) (Object::setPosition), RW 0x70C31E(angle), RW 0x6E85E9 (the pathfinder's addObjectToPathfindMap; a unit has no footprint);
//   4. with an AI and the object not a held horde member (RW 0x6939DF): the ExitOffset (contain slot 0x160) is adjusted for the object's locomotor set (RW
//      0x6F3C87, adjustToPossibleDestination) and is the first waypoint; the second is the rally point (exit slot 0x20, RW 0x865694: interface + 0xA0 when
//      the byte + 0xAC is set) or the ExitOffset again; around the second waypoint the object's horde (RW 0x694BF8: the object itself when it is a HORDE (RW
//      0x693A1A), else its horde container) is recentred on its members (slot 0x98, RW 0x86F18F) and takes back its members on the way (slot 0x10(0), RW
//      0x8759FF), once before the rally point when there is one and once after; then AI command 10 (RW 0x87C9B8: aiFollowExitProductionPath(path, container,
//      CMD_FROM_AI)) and RW 0x68B3AB (the drawable's rally flag, client);
//   5. recalcApparentControllingPlayer (main slot 0x50).
// A member of a horde garrison comes here released (no container, no horde): it walks the exit path on its own until the horde object, which leaves last, takes it
// back and re-forms (the members then walk to their slots from where they stand). Lane BACKLOG-1: the contain's rally point (exit slots 0x1C / 0x20, RW 0x865679 /
// 0x865694) as the second waypoint. NOT PORTED (S-1620): the layer of RW 0x68BB9D (2.01 maps have the ground layer only).
void GarrisonContain::exitOneObject(Object *obj, int door)
{
	(void)door;
	Object *container = getObject();
	removeFromContain(obj); // RW 0x87CA41: slot 0xA4(obj, false)
	const float angle = container->getOrientation(); // RW 0x87CA56: + 0x44
	Coord3D pos;
	getEntryPosition(pos); // RW 0x87CA64: slot 0x158
	AIUpdateInterface *ai = obj->getAIUpdateInterface();
	if (ai && ai->curLocomotor() && ai->world().mapReady() && !OpenContain::validMovementTerrain(*ai, pos))
	{
		++m_exitStats.exitCellRetries;
		const float r = CombatQueries::boundingCircleRadius(*container); // RW 0x87CACC: + 0xB8
		double s, c;
		SimMath::sinCosDet((double)angle, s, c); // RW 0x42F4E0 / 0x42F4D0 (x87 fcos / fsin, S-167)
		pos.x = SimMath::fstpDword(SimMath::pc24SubW((double)pos.x, SimMath::pc24MulW(c, (double)r))); // fmul r; fsubr x; fstp
		pos.y = SimMath::fstpDword(SimMath::pc24SubW((double)pos.y, SimMath::pc24MulW(s, (double)r)));
		if (!OpenContain::validMovementTerrain(*ai, pos))
		{
			const double cr = SimMath::pc24MulW(c, (double)r), sr = SimMath::pc24MulW(s, (double)r);
			pos.x = SimMath::fstpDword(SimMath::pc24AddW(SimMath::pc24AddW(cr, cr), (double)pos.x)); // fmul r; fadd st0, st0; fadd x; fstp
			pos.y = SimMath::fstpDword(SimMath::pc24AddW(SimMath::pc24AddW(sr, sr), (double)pos.y));
			if (!OpenContain::validMovementTerrain(*ai, pos))
			{
				pos = *container->getPosition(); // RW 0x87CB5E: + 0x38
				++m_exitStats.exitAtContainerPosition;
			}
		}
	}
	obj->teleportTo(&pos, true); // RW 0x87CB79: RW 0x696E63(pos, 1)
	obj->setOrientation(angle); // RW 0x87CB88
	if (AIWorld *world = obj->logic().aiWorld())
	{
		world->addObjectToPathfindMap(*obj); // RW 0x87CB98: RW 0x6E85E9
	}
	static const CombatNames::Status &st = CombatNames::statuses();
	const bool heldMember = obj->testStatus((unsigned)st.hordeMember) && obj->getContainedBy(); // RW 0x6939DF
	if (ai && !heldMember)
	{
		Coord3D exitPos;
		getExitOffset(exitPos); // RW 0x87CBB9: slot 0x160
		if (ai->world().mapReady())
		{
			ai->world().pathfinder().adjustToPossibleDestination(ai->adapter(), ai->locomotorInfo(), &exitPos); // RW 0x87CBF2: RW 0x6F3C87(obj, AI + 0x1CC, &pos)
		}
		std::vector<Coord3D> path;
		path.push_back(exitPos); // RW 0x87CC0E
		HordeContainInterface *horde = nullptr;
		static const int hordeKind = CombatNames::kindOf("HORDE");
		if (obj->isKindOf((unsigned)hordeKind))
		{
			horde = hordeOf(*obj); // RW 0x694BF8 -> RW 0x693A1A(0): the object itself
		}
		else if (Object *c = obj->getContainedBy())
		{
			horde = c->isKindOf((unsigned)hordeKind) ? hordeOf(*c) : nullptr; // its horde (RW 0x693A1A: + 0x27C with the HORDE KindOf)
		}
		auto regroup = [&]() {
			if (horde)
			{
				horde->recentreOnMembers(obj); // slot 0x98(obj)
				horde->returnToFormation(false); // slot 0x10(0)
				++m_exitStats.hordeRegroups;
			}
		};
		// RW 0x87CC13 .. 0x87CC4A (lane BACKLOG-1): exit slot 0x20, the contain's rally point (RW 0x865694): when one is set it is the second waypoint, and the
		// horde regroups once before it is added (RW 0x87CC29 .. 0x87CC47); else the second waypoint is the ExitOffset again
		Coord3D second = exitPos;
		if (const Coord3D *rally = getRallyPoint())
		{
			second = *rally;
			++m_exitStats.rallyExits;
			regroup();
		}
		path.push_back(second); // RW 0x87CC57
		regroup();              // RW 0x87CC5C .. 0x87CC7F
		ai->aiFollowPath(path, container, CMD_FROM_AI, true); // RW 0x87CC8F: RW 0x87C9B8(path, container, 2), AI command 10
		++m_exitStats.exitPaths;
	}
	recalcApparentControllingPlayer(); // RW 0x87CCB7: slot 0x50
}

// ---------------------------------------------------------------------------------------------------------------------------------
void GarrisonContain::crc(StateHasher &h) const
{
	OpenContain::crc(h);
	h.addBool(m_rosterCreated);
	h.addBool(m_hiddenFlag);
	h.addU32(m_originalTeam); // lane GARRISON-4: RW + 0xDC
	for (const GarrisonPoint &p : m_points)
	{
		h.addU32(p.object);
		h.addU32(p.target);
		h.addU32(p.placedFrame);
	}
	h.addI32(m_pointsInUse);
	for (int c = 0; c < GARRISON_POINT_CONDITIONS; ++c)
	{
		h.addI32(m_pointCount[c]);
		for (int i = 0; i < m_pointCount[c]; ++i)
		{
			h.addFloat(m_pointPositions[(size_t)c][(size_t)i].x);
			h.addFloat(m_pointPositions[(size_t)c][(size_t)i].y);
			h.addFloat(m_pointPositions[(size_t)c][(size_t)i].z);
		}
	}
	h.addBool(m_pointsLoaded);
	h.addU32(m_nextExitFrame);
	h.addFloat(m_exitRallyPoint.x); // lane BACKLOG-1: RW + 0x9D0 / + 0x9DE
	h.addFloat(m_exitRallyPoint.y);
	h.addFloat(m_exitRallyPoint.z);
	h.addBool(m_rallyValid);
}

// ---- lane SAVE-4b: the snapshot (OpenBFME native, S-4190): OpenContain's, then the crc's fields (every point position slot), then the statistics ----------
void GarrisonContain::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 }; // 2: lane GARRISON-4's original team
	x.xferVersion(v);
	OpenContain::xfer(x);
	x.xferBool(&m_rosterCreated);
	x.xferBool(&m_hiddenFlag);
	if (v.current >= 2)
	{
		x.xferUnsignedInt(&m_originalTeam);
	}
	else if (x.isLoading())
	{
		m_originalTeam = 0; // a version 1 snapshot has none: the next recalc takes the container's team (RW 0x87C6FF)
	}
	for (GarrisonPoint &p : m_points)
	{
		x.xferObjectID(&p.object);
		x.xferObjectID(&p.target);
		x.xferUnsignedInt(&p.placedFrame);
	}
	x.xferInt(&m_pointsInUse);
	SnapshotXfer::checkRange(m_pointsInUse, 0, MAX_GARRISON_POINTS, "a garrison's points in use");
	for (int c = 0; c < GARRISON_POINT_CONDITIONS; ++c)
	{
		x.xferInt(&m_pointCount[c]);
		SnapshotXfer::checkRange(m_pointCount[c], 0, MAX_GARRISON_POINTS, "a garrison's point count");
		for (Coord3D &p : m_pointPositions[(size_t)c])
		{
			SnapshotXfer::coord3D(x, p);
		}
	}
	x.xferBool(&m_pointsLoaded);
	x.xferUnsignedInt(&m_nextExitFrame);
	for (unsigned long long *s : { &m_stats.membersEntered, &m_stats.pointsTaken, &m_stats.pointsMoved, &m_stats.boneQueriesWithoutProvider,
			 &m_stats.healUnported, &m_stats.mobileUnported, &m_exitStats.exitPaths, &m_exitStats.exitCellRetries, &m_exitStats.exitAtContainerPosition,
			 &m_exitStats.hordeRegroups })
	{
		SnapshotXfer::u64(x, *s);
	}
}

// RW 0x8835AB: the shared base of the two slaughter containers.
SlaughterHordeContain::SlaughterHordeContain(Thing *thing, const SlaughterHordeContainBehaviorData *data)
	: GarrisonContain(thing, data, data->horde.m_garrison, data->m_dieMux, &data->horde), m_slaughter(data)
{
}

bool SlaughterHordeContain::isValidContainerFor(const Object &obj, bool checkCapacity, bool checkPath) const
{
	// RW 0x8838C3..0x883932: CanAlwaysEnter bypasses the ordinary capacity,
	// passenger and path tests. The required status belongs to the CONTAINER.
	bool anyRequired = false, overlap = false;
	for (size_t i = 0; i < m_slaughter->statusRequired.size(); ++i)
	{
		anyRequired |= m_slaughter->statusRequired[i] != 0;
		overlap |= (m_slaughter->statusRequired[i] & getObject()->getStatusBits()[i]) != 0;
	}
	if (m_slaughter->canAlwaysEnter.flag && (!anyRequired || overlap) &&
		ObjectFilterMatch::allows(getObject()->logic(), m_slaughter->canAlwaysEnter, obj, getObject()->getControllingPlayer()))
		return true;
	return GarrisonContain::isValidContainerFor(obj, checkCapacity, checkPath);
}

void SlaughterHordeContain::payFor(Object &obj, Player &player)
{
	GameLogic &logic = getObject()->logic();
	Economy &econ = logic.economy();
	// RW 0x883B95 -> 0x68DDF1: BountyValue, NOT BuildCost or BuildCostPaid.
	int value = (int)Economy::templateInt(*obj.getTemplate(), "BountyValue");
	if (obj.isKindOfName("HERO")) // RW 0x68DE33..0x68DE49 (inside 0x68DDF1): a hero's bounty scaled by rank over its last level's rank
	{
		const ExperienceTracker *tracker = obj.getExperienceTracker();
		if (tracker && TheExperienceLevelSystem)
			if (const ExperienceLevelTemplate *last = TheExperienceLevelSystem->lastLevel(tracker->levelTargetName(), tracker->levelsForMultiplayer()))
			{
				const double fraction = NumericState::pc24DivW((double)tracker->getRank(), (double)last->m_rank);
				value = (int)NumericState::ftol2Low32(NumericState::pc24AddW(NumericState::pc24MulW(fraction, (double)value), (double)value));
			}
	}
	if (value <= 0 || !(m_slaughter->cashBackPercent > 0.0f))
		return; // RW 0x883BA7 / 0x883BC2; zero cost or nonpositive/unordered percentage
	const auto ceilInt = [](double v) {
		return NumericState::fistp32((double)NumericState::fstpDword(NumericState::ceilD(v)));
	};
	// RW 0x883BC8..0x883BF4: PC24 product -> ceil -> float -> int -> SSE float.
	float amount = SimMath::sseFromInt32(ceilInt(NumericState::pc24MulW((double)value, (double)m_slaughter->cashBackPercent)));
	if (econ.isMultiplayerGame()) // RW 0x883C02..0x883C32
		amount = NumericState::fstpDword(NumericState::pc24MulW((double)econ.multiPlayMoneyMult(econ.livePlayableCount(false)), (double)amount));
	// RW 0x883C44..0x883C92: PRODUCTION of the container; slaughter=true
	// cost modifier also tests the CONTAINER template, not the victim template.
	amount = SimMath::mulf32(amount, econ.productionMoneyProduct(*getObject())); // lane MODS-3: RW 0x883C4E is an Edain Unchained production-split hook
	const float costChange = player.getProductionCostChangeBasedOnKindOf(*getObject()->getTemplate(), true);
	const int scaled = player.applyHandicapMoney(ceilInt(NumericState::pc24MulW((double)costChange, (double)amount)));
	amount = SimMath::sseFromInt32(scaled);
	player.depositMoney(NumericState::ftol2Low32((double)amount), true); // RW 0x883CB7, the entering object's player
	econ.noteIncome(obj, player, ceilInt((double)amount)); // RW 0x883CDB..0x883DB1; presentation uses the existing income channel
	if (ExperienceTracker *tracker = getObject()->getExperienceTracker(); tracker && tracker->isAcceptingExperiencePoints())
		tracker->addExperiencePoints(SimMath::sseFromInt32(ceilInt((double)amount)), true, true, true, false); // RW 0x883DB7..0x883DFA
}

bool SlaughterHordeContain::addToContain(Object *obj)
{
	// RW 0x8836D9: only an existing container suppresses an entry here.
	// Admission belongs to the command/AI caller (slot +0x98); this wrapper
	// must not recheck capacity or filters after that caller admitted a unit.
	if (!obj || obj->getContainedBy())
		return false;
	if (hordeOf(*obj))
	{
		recordTransferLosses(*obj); // RW 0x8837E6: slot +0x74
		return GarrisonContain::addToContain(obj); // no payment for the parent
	}
	addHordeMember(*obj); // RW 0x88372F: shared main slot +0x78
	return true;
}

void SlaughterHordeContain::addHordeMember(Object &obj)
{
	Player *player = obj.getControllingPlayer();
	if (!player)
		return; // RW 0x883B75
	GameLogic &logic = obj.logic();
	const bool consume = shouldSlaughter(obj); // RW 0x883B84, citadel override 0x883A29
	if (consume)
		payFor(obj, *player);
	if (consume)
		obj.setDrawableHidden(true); // RW 0x883E19..0x883E23

	// The zero-percent capture tail also changes the container's team/upgrades.
	// RW 0x883E2B..0x883EB7 (the percentage is compared for equality with zero).
	if (m_slaughter->cashBackPercent == 0.0f)
	{
		recordTransferLosses(obj); // RW 0x883E4B, before changing the team's owner
		Object &container = *getObject();
		bool changed = false;
		// RW 0x883E50..0x883E80: the CONTAIN's stored original team (RW 0x87B69A) is compared with the entrant's team and,
		// when they differ, the container's upgrades are reset (RW 0x68E083) and the original team is set (slot + 0x54 =
		// RW 0x87B682). The container's own team follows through recalcApparentControllingPlayer (RW 0x87C7D8) when it empties.
		if (originalTeam() != obj.getTeam())
		{
			container.resetUpgrades();
			setOriginalTeam(obj.getTeam());
			changed = true;
		}
		const UpgradeMaskType before = container.getUpgradeMask();
		container.friend_orUpgradeMask(obj.getUpgradeMask());
		if (changed || !(container.getUpgradeMask() == before))
			container.updateUpgradeModules();
	}

	if (obj.testStatus((unsigned)CombatNames::statuses().hordeMember))
	{
		GarrisonContain::addToContain(&obj); // RW 0x883EC9..0x883ECC: rejoin, not kill each member
		if (consume)
			player->getScoreKeeper().addObjectLost(logic, obj); // RW 0x883EE5
	}
	else if (consume)
	{
		LuaEventArgs args;
		args.arg[0] = LuaEventArg::makeObject((int)getObject()->getID());
		logic.dispatchScriptEvent(LUAEVENT_OnSlaughtered, obj, args); // RW 0x883F2A: exactly one event, container as arg 0
		obj.kill(DAMAGE_UNRESISTABLE, DEATH_SLAUGHTERED); // RW 0x883F35: no killer credit
		logic.destroyObject(&obj); // RW 0x883F41
		player->getScoreKeeper().addObjectLost(logic, obj); // RW 0x883F50
	}
	else
	{
		GarrisonContain::addToContain(&obj);
		onNonSlaughtered(obj); // RW 0x883F73: citadel ring callback, no payout
	}

	if (m_slaughter->cashBackPercent == 0.0f) // RW 0x883F79..0x883FBE
	{
		if (auto *ai = getObject()->getAIUpdateInterface())
			ai->aiIdle(CMD_FROM_AI);
		if (Object *builder = logic.findObjectByID(getObject()->getBuilderID()); builder && builder != getObject())
		{
			builder->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
			getObject()->setBuilder(nullptr);
		}
	}

	// RW 0x883FC3..0x88403F: finish only on an actual entry, never in update.
	Object *parent = obj.getContainedBy();
	if (parent && parent != getObject())
		if (auto *horde = hordeOf(*parent); horde && horde->allMembersEntered())
		{
			if (m_slaughter->cashBackPercent == 0.0f)
			{
				m_transferredCount = parent->getContain()->getContainCount(); // RW 0x883FF0
				m_transferredTemplate = obj.getTemplate()->getName(); // RW 0x884009
			}
			if (consume)
			{
				player->getScoreKeeper().addObjectLost(logic, *parent);
				logic.destroyObject(parent);
			}
			else
				onNonSlaughtered(*parent);
		}
	// The other branches use GarrisonContain's wrapper, which already does
	// this redeploy. A consumed ordinary object never calls that wrapper.
	if (consume && !obj.testStatus((unsigned)CombatNames::statuses().hordeMember))
		OpenContain::containReactToTransformChange(); // RW 0x883732..0x883736: dispatch virtual redeploy (+0x48), not Garrison's transform no-op
}

void SlaughterHordeContain::onRemoving(Object *obj)
{
	GarrisonContain::onRemoving(obj);
	getObject()->setModelConditionState(CombatNames::modelCondition("GARRISONED"), true); // RW 0x883944..0x883956: Object+0x10C, bit 10
}

void SlaughterHordeContain::recordTransferLosses(Object &obj)
{
	// RW 0x88373F..0x8837DA: invoked by the normal add and the zero-percent
	// capture. Clear even on a same-owner entry or a missing former template.
	if (!shouldSlaughter(obj) || !m_transferredCount || m_transferredTemplate.empty()) return;
	GameLogic &logic = getObject()->logic();
	Player *ours = getObject()->getControllingPlayer();
	Player *theirs = obj.getControllingPlayer();
	if (ours != theirs && ours && theirs && logic.things().findTemplate(m_transferredTemplate))
	{
		ours->getScoreKeeper().addSlaughterTransferLost(m_transferredTemplate, m_transferredCount);
		theirs->getScoreKeeper().addSlaughterTransferDestroyed(m_transferredTemplate, *ours, m_transferredCount);
	}
	m_transferredCount = 0;
	m_transferredTemplate.clear();
}

void SlaughterHordeContain::crc(StateHasher &h) const
{
	GarrisonContain::crc(h);
	h.addU32(m_transferredCount);
	h.addString(m_transferredTemplate);
}

void SlaughterHordeContain::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	GarrisonContain::xfer(x);
	x.xferUnsignedInt(&m_transferredCount);
	x.xferAsciiString(&m_transferredTemplate); // RW 0x883525..0x88353E
}

const char *CitadelSlaughterHordeContain::stopLine()
{
	return "[S-6010] CitadelSlaughterHordeContain: ordinary entry, slaughter, cashback and CanAlwaysEnter follow the shared RotWK SlaughterHordeContain path (RW 0x883B4A); "
		   "ring delivery is retained; the inherited contain presentation stops (S-1100) and the cash text's random offset, colour and scale (S-283) remain";
}

CitadelSlaughterHordeContain::CitadelSlaughterHordeContain(Thing *thing, const CitadelSlaughterHordeContainBehaviorData *data)
	: SlaughterHordeContain(thing, data), m_citadel(data)
{
	getObject()->logic().noteStop(stopLine());
}

bool CitadelSlaughterHordeContain::hasRingStatus(const Object &obj) const
{
	// BFME2 0x4807C7: any overlap, also testing the producer of a horde member.
	for (size_t i = 0; i < m_citadel->ringStatus.size(); ++i)
		if (m_citadel->ringStatus[i] & obj.getStatusBits()[i])
			return true;
	return false;
}

bool CitadelSlaughterHordeContain::isValidContainerFor(const Object &obj, bool checkCapacity, bool checkPath) const
{
	if (SlaughterHordeContain::isValidContainerFor(obj, checkCapacity, checkPath))
		return true; // RW 0x88399E..0x8839A5: inherited entry before the special ring branch
	if (obj.getControllingPlayer() != getObject()->getControllingPlayer())
		return false;
	bool ring = hasRingStatus(obj);
	if (!ring && obj.testStatus((unsigned)CombatNames::statuses().hordeMember))
		if (const Object *producer = obj.logic().findObjectByID(obj.getProducerID()))
			ring = hasRingStatus(*producer);
	if (!ring)
		return false;
	if (checkPath)
		if (const AIUpdateInterface *ai = obj.getAIUpdateInterface())
		{
			Coord3D entry;
			getEntryOffset(entry);
			const Coord3D from = *obj.getPosition();
			Pathfinder &pf = ai->world().pathfinder();
			// RotWK's citadel test RW 0x88397F asks RW 0x6F5BB0 (RW 0x8839FF) with no set (the AI's), then RW 0x6F5F65 (lane QPATH-1)
			if (!pf.quickDoesPathExist(ai->adapter(), &from, &entry, nullptr) &&
				!pf.pathToObject(ai->adapter(), ai->locomotorInfo(), from, ai->world().adapterFor(*getObject())))
				return false;
		}
	return true;
}

bool CitadelSlaughterHordeContain::shouldSlaughter(const Object &obj) const
{
	// RW 0x883A29..0x883A80: no payment for the ring carrier or its members.
	if (hasRingStatus(obj)) return false;
	if (obj.testStatus((unsigned)CombatNames::statuses().hordeMember))
		if (const Object *producer = obj.logic().findObjectByID(obj.getProducerID()))
			return !hasRingStatus(*producer);
	return true;
}

void CitadelSlaughterHordeContain::deliverRing(Object &rider)
{
	Object *obj = &rider;
	// BFME2 CitadelSlaughterHordeContain 0x480E9A: idle, clear the configured
	// status, destroy (not kill) the closest filtered object, apply upgrades by
	// type, emit FX, and remember the carrier for next update's exit.
	if (auto *ai = obj->getAIUpdateInterface())
		ai->aiIdle(ai->lastCommandSource());
	for (unsigned bit = 0; bit < 128; ++bit)
		if (m_citadel->ringStatus[bit / 32] & (1u << (bit % 32)))
			obj->setStatus(bit, false);
	GameLogic &logic = getObject()->logic();
	PartitionFilterFn filter([&](Object &candidate) { return ObjectFilterMatch::allows(logic, m_citadel->objectToDestroy, candidate, obj->getControllingPlayer()); });
	if (Object *ring = logic.partition().getClosestObject(*getObject()->getPosition(), 9999.0f, FROM_BOUNDINGSPHERE_3D, {&filter}))
		logic.destroyObject(ring);
	for (const std::string &name : m_citadel->ringUpgrades)
	{
		const UpgradeTemplate *upgrade = Player::resolveUpgrade(name, true);
		if (upgrade->getUpgradeType() == UPGRADE_TYPE_PLAYER)
			getObject()->getControllingPlayer()->addUpgrade(upgrade, Player::UPGRADE_STATUS_COMPLETE);
		else
			getObject()->giveUpgrade(upgrade);
	}
	if (!m_citadel->ringFX.empty())
		logic.fxEvents().emit(FXEventLog::objectEvent(FXEvent::OBJECT_FX, "CitadelSlaughterHordeContain", logic.getFrame(), m_citadel->ringFX, *getObject()));
	m_ringExit = obj->getID();
}

UpdateSleepTime CitadelSlaughterHordeContain::update()
{
	// BFME2 0x480FE2: the ring carrier exits on the following update.
	if (Object *obj = getObject()->logic().findObjectByID(m_ringExit))
		if (auto *ai = obj->getAIUpdateInterface())
		{
			if (hordeOf(*obj))
				ai->aiHordeExit(getObject(), ai->lastCommandSource());
			else
				ai->aiExit(getObject(), ai->lastCommandSource());
		}
	m_ringExit = INVALID_ID;
	// RotWK's update (RW 0x884244 -> 0x8840D4) never checks for a delivery: a battalion whose last approaching member dies after the others
	// entered keeps the ring inside until it is evacuated and enters again (see addToContain)
	return GarrisonContain::update();
}

void CitadelSlaughterHordeContain::crc(StateHasher &h) const
{
	SlaughterHordeContain::crc(h);
	h.addU32(m_ringExit);
}

void CitadelSlaughterHordeContain::xfer(Xfer &x)
{
	XferVersion version{1, 2};
	x.xferVersion(version);
	if (version.current < 1 || version.current > 2) throw XferException("CitadelSlaughterHordeContain: unsupported version");
	if (version.current == 1) GarrisonContain::xfer(x); // old ring-only snapshot, no shared transfer state
	else SlaughterHordeContain::xfer(x);
	x.xferObjectID(&m_ringExit);
}
