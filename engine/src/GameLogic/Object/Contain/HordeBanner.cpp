// OpenBFME. GPL-3.0.
// Lane HORDE-2: a horde's banner carrier and the replenishment through it. See GameLogic/Module/BannerCarrierUpdate.h.
//
// TARGET FACTS (RotWK game.dat, caveat S-001; read with Ghidra):
//   * HordeContain::update calls RW 0x8719E4(force = 0) every update (RW 0x8730A5; also from the contained state RW 0x871A6F): with an AI, the countdown H+0x27C is
//     decremented when not 0; at 0, with no carrier (H+0x26C) and BannerCarrierMinLevel (data + 0x27C, a byte) < the horde's veterancy level (object + 0x26C -> + 0x24), and
//     the horde not busy (RW 0x8B50A5 on object + 0x254, not ported): unless forced, nothing while frame - 4 * LOGICFRAMES_PER_SECOND <= the horde's last shot frame (firing
//     tracker + 0x44, RW 0x68B645); else RW 0x870204;
//   * RW 0x870204: with no carrier and BannerCarriersAllowed (data + 0x218) not empty, the first name's template is made on the horde's team (the original team for a
//     TEMPORARILY_DEFECTED horde) with the horde's transform; a horde under construction with a producer's exit interface hands it to the exit, else it stands at the
//     horde's position; it joins the horde (HordeContainInterface slot 0x74) and the countdown becomes its BannerCarrierUpdate's MeleeFreeBannerReSpawnTime (data + 0x14);
//   * BannerCarrierUpdate::update RW 0x89ACE4 and the member spawn RW 0x89A392 / 0x873AE3: see BannerCarrierUpdate.h.
// INFERENCE (stop S-587): the carrier id is cleared by RW 0x871915 (lane BANNER-1: a removal, not a garrison release); the producer's exit is not ported. The
// rank is XP-1's ExperienceTracker rank (lane INTEG-1); BannerCarrierMinLevel defaults to 1 (2.01
// hordes without the field get a carrier at rank 2), the Angmar hordes set 0 (a carrier at rank 1, from the start) or 6. A horde's rank gain calls bannerCheck(1)
// (RW 0x873ACF, HordeContainExperience.cpp).

#include "GameLogic/Module/BannerCarrierUpdate.h"
#include "GameLogic/SnapshotXfer.h"

#include "Common/GameCommon.h"
#include "Common/Player.h"
#include "Common/ScoreKeeper.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/EmotionModules.h"
#include "GameLogic/Module/HeroAbilityModules.h"
#include "GameLogic/Module/UpgradeModule.h"
#include "GameLogic/Module/HordeContain.h"
#include "GameLogic/Object/Contain/HordeContainBehaviorData.h"
#include "GameLogic/Object/Contain/HordeContainCore.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Contain/OpenContainRuntime.h"
#include "GameLogic/Object/Contain/PayloadMember.h"
#include "GameLogic/Module/StructureModules.h"
#include "GameLogic/Object/AttributeModifierPool.h"
#include "GameLogic/Object/ExperienceTracker.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/SimMath.h"

#include <algorithm>
#include <cstring>
#include <sstream>
#include <stdexcept>

namespace
{
const char *const kStop =
	"[S-587] banner carriers: the spawn (RW 0x8719E4 / 0x870204: countdown, BannerCarrierMinLevel below the veterancy level, no shot for 4 seconds, BannerCarriersAllowed[0], "
	"the countdown from MeleeFreeBannerReSpawnTime; the rank is XP-1's ExperienceTracker rank, and a horde's rank gain forces the check, RW 0x873ACF) and BannerCarrierUpdate's "
	"replenishment (RW 0x89ACE4: the emotion gate RW 0x8B50A5, the container's last shot and its horde's attackedWithin RW 0x86EE52 over MeleeFreeUnitSpawnTime; "
	"RW 0x89A392: capacity, AllowBannerSpawnUpgrade RW 0x89A308, the score keeper off, UnitSpawnFX; RW 0x873AE3: the kind of man drawn from the free places, the "
	"defection, the carrier's matrix, the horde's container, weapon set flags 0x18 .. 0x1A, the template's experience pool, the upgrades, the attribute modifiers, "
	"the lifetime and the formation modifiers), the DISABLED_HELD update (RW 0x855830) and the carrier's "
	"removal RW 0x871915 (DiedRespawnTime; not on a garrison release; its H+0x264 branch clears the leader, lane COMBINE-1) are ported, as is nearby replenishment (RW 0x89AB8F: allied "
	"hordes in distance order, capacity, one/all, shroud/UnitSpawnFX, expedited banner countdown); NOT ported: RW 0x8719E4's RW 0x8B50A5, "
	"the producer's exit, in RW 0x873AE3 the creator's entry test (RW 0x86C758), the War of the Ring army id of the new man (RW 0x625E0A) and the horde's id in "
	"his PillageModule (RW 0x873D08; its handler RW 0x88826E does not read it), the ExpLevelDraw grammar (raw tokens); INFERENCE: a new man walks to "
	"his place at once (RW 0x8759FF leaves the reform flag clear), a carrier lost on its way into a garrison is cleared as by RW 0x871915";

bool temporarilyDefected(const Object &horde)
{
	static const int status = CombatNames::status("TEMPORARILY_DEFECTED"); // 0x3E
	return horde.testStatus((unsigned)status);
}

// Preflight Object::shareDefectionWith + TemporarilyDefectUpdate::startDefection so bannerCheck does not create
// and immediately destroy a carrier every frame while a defected horde's carrier cannot take the horde's defection.
bool canShareDefectionWith(const Object &horde, const ThingTemplate &carrierTemplate)
{
	const TemporarilyDefectUpdate *const mine = TemporarilyDefectUpdate::of(const_cast<Object &>(horde));
	if (!mine)
	{
		return false;
	}
	const Object *const dominator = horde.logic().findObjectByID(mine->dominator());
	if (!dominator || !dominator->getTeam() || dominator->getTeam() != horde.getTeam())
	{
		return false;
	}
	const auto &nuggets = carrierTemplate.getFinalOverride()->behaviorModules().nuggets();
	return std::any_of(nuggets.begin(), nuggets.end(), [](const ThingTemplate::Nugget &n) {
		return dynamic_cast<const TemporarilyDefectUpdateModuleData *>(n.data.get()) != nullptr;
	});
}

// the horde's weapon set flags 0x18 .. 0x1A (RW 0x68DEEC) are its new man's too (RW 0x691059)
void shareWeaponSetFlags(const Object &horde, Object &man)
{
	const WeaponConditionFlags &flags = horde.getWeaponSetFlags();
	for (int bit = 0x18; bit <= 0x1A; ++bit)
	{
		if (((flags[(size_t)bit >> 5] >> (bit & 31)) & 1u) != 0)
		{
			man.setWeaponSetFlag(bit, true);
		}
	}
}

// RW 0x86CC84: the transport or garrison the horde is in takes its new man in as well
void enterContainerOf(const Object &horde, Object &man)
{
	const Object *const outer = horde.getContainedBy();
	if (OpenContain *const contain = outer ? dynamic_cast<OpenContain *>(outer->getContain()) : nullptr)
	{
		contain->takeInNewMan(man);
	}
}

// RW 0x79DC9E: the player's score (ScoreKeeper + 0x110) does not count a man made to fill a horde up
class ScoreKeeperPause
{
public:
	explicit ScoreKeeperPause(Player *player) : m_keeper(player ? &player->getScoreKeeper() : nullptr), m_counting(m_keeper && m_keeper->counting())
	{
		if (m_keeper)
		{
			m_keeper->setCounting(false);
		}
	}
	~ScoreKeeperPause()
	{
		if (m_keeper)
		{
			m_keeper->setCounting(m_counting);
		}
	}
	ScoreKeeperPause(const ScoreKeeperPause &) = delete;
	ScoreKeeperPause &operator=(const ScoreKeeperPause &) = delete;

private:
	ScoreKeeper *const m_keeper;
	const bool m_counting;
};

HordeContain *hordeContainOf(Object *o)
{
	if (!o)
	{
		return nullptr;
	}
	ContainModuleInterface *c = o->getContain();
	return c && c->getHordeContainInterface() ? dynamic_cast<HordeContain *>(c) : nullptr;
}

const FieldParse kBannerParse[] = {
	{ "IdleSpawnRate", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(BannerCarrierUpdateModuleData, m_idleSpawnRate) },
	{ "MeleeFreeUnitSpawnTime", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(BannerCarrierUpdateModuleData, m_meleeFreeUnitSpawnTime) },
	{ "DiedRespawnTime", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(BannerCarrierUpdateModuleData, m_diedRespawnTime) },
	{ "MeleeFreeBannerReSpawnTime", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(BannerCarrierUpdateModuleData, m_meleeFreeBannerReSpawnTime) },
	{ "MorphCondition", BannerCarrierUpdateModuleData::parseRawLine, nullptr, (int)offsetof(BannerCarrierUpdateModuleData, m_morphConditions) },
	{ "ExpLevelDraw", BannerCarrierUpdateModuleData::parseRawLine, nullptr, (int)offsetof(BannerCarrierUpdateModuleData, m_expLevelDraws) },
	{ "BannerMorphFX", INI::parseAsciiString, nullptr, (int)offsetof(BannerCarrierUpdateModuleData, m_bannerMorphFX) },
	{ "UnitSpawnFX", INI::parseAsciiString, nullptr, (int)offsetof(BannerCarrierUpdateModuleData, m_unitSpawnFX) },
	{ "ReplenishNearbyHorde", INI::parseBool, nullptr, (int)offsetof(BannerCarrierUpdateModuleData, m_replenishNearbyHorde) },
	{ "ReplenishAllNearbyHordes", INI::parseBool, nullptr, (int)offsetof(BannerCarrierUpdateModuleData, m_replenishAllNearbyHordes) },
	{ "ScanHordeDistance", INI::parseReal, nullptr, (int)offsetof(BannerCarrierUpdateModuleData, m_scanHordeDistance) },
	{ "UpgradeRequired", INI::parseAsciiString, nullptr, (int)offsetof(BannerCarrierUpdateModuleData, m_upgradeRequired) },
	{ nullptr, nullptr, nullptr, 0 }
};
} // namespace

void BannerCarrierUpdateModuleData::parseRawLine(INI *ini, void *, void *store, const void *)
{
	std::string line;
	for (const char *tok = ini->getNextTokenOrNull(); tok; tok = ini->getNextTokenOrNull())
	{
		line += (line.empty() ? "" : " ") + std::string(tok);
	}
	static_cast<std::vector<std::string> *>(store)->push_back(line);
}

void BannerCarrierUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kBannerParse); // RW table 0xC66090
}

const char *BannerCarrierUpdate::stopLine()
{
	return kStop;
}

BannerCarrierUpdate::BannerCarrierUpdate(Thing *thing, const BannerCarrierUpdateModuleData *data)
	: UpdateModule(thing, data)
	, m_data(data)
{
	setWakeFrame(getObject(), UPDATE_SLEEP((int)(data->m_idleSpawnRate > 0 ? data->m_idleSpawnRate : 1)));
	// INFERENCE, stop S-587 (lane SPELLFIX-1): retail's ctor RW 0x89A258 is the UpdateModule ctor (RW 0x653114: next call frame + 0x14 = 0) and the vtables,
	// no wake of its own, so retail's first update runs at once. Porting that alone lets an Angmar horde's carrier (BannerCarrierMinLevel 0: a carrier from
	// the start) spawn a member while production still adds the horde's own members one by one, overfilling AngmarNecromancerHorde (8 of 7 Slots); how
	// retail's member production keeps the horde within its Slots is not read yet. Until it is, the first update waits IdleSpawnRate, and Heal's replenish
	// ping (DeletionUpdate 1 s, IdleSpawnRate 2 s) dies before it refills a horde (SPELLFIX-1's should_fail test)
}

void BannerCarrierUpdate::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<BannerCarrierUpdateModuleData>("BannerCarrierUpdate", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("BannerCarrierUpdate", MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
		const BannerCarrierUpdateModuleData *typed = dynamic_cast<const BannerCarrierUpdateModuleData *>(data);
		if (!typed)
		{
			throw std::logic_error("BannerCarrierUpdate: the module data is not typed");
		}
		return std::make_unique<BannerCarrierUpdate>(thing, typed);
	});
}

namespace
{
// RW 0x693A1A(false): the object itself when its template is a HORDE (template + 0x114 bit 13), else its container when that is a HORDE, else none
Object *hordeObjectOf(Object *o)
{
	if (o->isKindOfName("HORDE"))
	{
		return o;
	}
	Object *c = o->getContainedBy();
	return c && c->isKindOfName("HORDE") ? c : nullptr;
}

// RW 0x8B50A5 on Object + 0x254 (the EmotionTrackerUpdate): the running nugget's type (nugget + 4 -> + 4) is one of RW 0x8B4F39's 3 .. 7 and 10 (POINT, FEAR,
// UNCONTROLLABLE_FEAR, TERROR, DOOM, BRACE_FOR_BEING_CRUSHED)
bool emotionBusy(Object &o)
{
	const EmotionTrackerUpdate *t = EmotionTrackerUpdate::of(o);
	if (!t || !t->current())
	{
		return false;
	}
	switch (t->current()->type())
	{
	case EMOTION_POINT:
	case EMOTION_FEAR:
	case EMOTION_UNCONTROLLABLE_FEAR:
	case EMOTION_TERROR:
	case EMOTION_DOOM:
	case EMOTION_BRACE_FOR_BEING_CRUSHED:
		return true;
	default:
		return false;
	}
}

// RW 0x89A308: the carrier's outermost container (Object + 0x27C chain), when its template is a GARRISON (template + 0x116 bit 6), refuses while it has an
// AllowBannerSpawnUpgrade module (found by name, RW 0x68BDA5; ExtraUpgradeModules.h) whose mux is not upgraded (slot 0): retail's two GarrisonTowerExpansions
bool bannerSpawnAllowed(Object &carrier)
{
	Object *top = &carrier;
	while (Object *c = top->getContainedBy())
	{
		top = c;
	}
	if (!top->isKindOfName("GARRISON"))
	{
		return true;
	}
	const BehaviorModule *m = top->findModule("AllowBannerSpawnUpgrade");
	if (!m)
	{
		return true;
	}
	const UpgradeModule *u = dynamic_cast<const UpgradeModule *>(m);
	if (!u)
	{
		throw std::logic_error("BannerCarrierUpdate: AllowBannerSpawnUpgrade of " + top->getTemplate()->getName() + " is not an upgrade module");
	}
	return u->isAlreadyUpgraded();
}
// the value after `key` in a raw MorphCondition line (the grammar RW 0x89A90F: UnitType:<template> [Locomotor:<set>] ModelState:"<states>"), quotes removed
std::string morphValue(const std::string &line, const char *key)
{
	const size_t p = line.find(key);
	if (p == std::string::npos)
	{
		return std::string();
	}
	const size_t b = line.find_first_not_of(" \t", p + std::strlen(key));
	if (b == std::string::npos)
	{
		return std::string();
	}
	if (line[b] == '"')
	{
		const size_t e = line.find('"', b + 1);
		return line.substr(b + 1, e == std::string::npos ? std::string::npos : e - b - 1);
	}
	const size_t e = line.find_first_of(" \t;", b);
	return line.substr(b, e == std::string::npos ? std::string::npos : e - b);
}

void setBit(Object::ModelConditionBits &bits, int bit)
{
	bits[(size_t)bit >> 5] |= 1u << (bit & 31);
}

// the 81 model conditions a carrier's look is made of (the table RW 0xC65D88): MOUNTED, PASSENGER_VARIATION_1 .. 5, USER_1 .. USER_75
const Object::ModelConditionBits &morphConditions()
{
	static const Object::ModelConditionBits all = [] {
		Object::ModelConditionBits bits{};
		setBit(bits, CombatNames::modelCondition("MOUNTED"));
		for (int i = 1; i <= 5; ++i)
		{
			setBit(bits, CombatNames::modelCondition(("PASSENGER_VARIATION_" + std::to_string(i)).c_str()));
		}
		for (int i = 1; i <= 75; ++i)
		{
			setBit(bits, CombatNames::modelCondition(("USER_" + std::to_string(i)).c_str()));
		}
		return bits;
	}();
	return all;
}
} // namespace

// RW 0x89A5C5 (BFME2 0x00496E05)
void BannerCarrierUpdate::morph(const std::string &unitType, bool playFX)
{
	Object *obj = getObject();
	const std::string *line = nullptr; // RW 0x89A503 / 0x89A563: the first line whose UnitType is the template's name
	for (const std::string &l : m_data->m_morphConditions)
	{
		if (morphValue(l, "UnitType:") == unitType)
		{
			line = &l;
			break;
		}
	}
	Object::ModelConditionBits look{};
	if (line)
	{
		std::istringstream states(morphValue(*line, "ModelState:"));
		for (std::string state; states >> state;)
		{
			setBit(look, CombatNames::modelCondition(state.c_str()));
		}
	}
	else
	{
		setBit(look, CombatNames::modelCondition("USER_1")); // RW 0x89A53A: 0xB8
	}
	obj->clearAndSetModelConditionFlags(morphConditions(), look); // RW 0x89A657: RW 0x68D607
	const Coord3D *at = obj->getPosition();
	if (at->x != 0.0f || at->y != 0.0f || at->z != 0.0f) // RW 0x89A65F .. 0x89A66C: the position's length is above 0
	{
		obj->updateShroudNow(); // RW 0x89A670: RW 0x68C7E9
	}
	if (playFX && FXEventLog::isFXName(m_data->m_bannerMorphFX)) // RW 0x89A675 .. 0x89A684
	{
		GameLogic &logic = obj->logic();
		logic.fxEvents().emit(FXEventLog::objectEvent(FXEvent::OBJECT_FX, "BannerCarrierUpdate BannerMorphFX", logic.getFrame(), m_data->m_bannerMorphFX, *obj));
	}
	const std::string locomotor = line ? morphValue(*line, "Locomotor:") : std::string();
	if (!locomotor.empty()) // RW 0x89A69A .. 0x89A6CD: AI vslot 0x238
	{
		if (AIUpdateInterface *ai = obj->getAIUpdateInterface())
		{
			ai->chooseLocomotorSet(INI::scanIndexList(locomotor.c_str(), TheLocomotorSetNames));
		}
	}
}

// RW 0x89ACE4 (BFME2 BannerCarrierUpdate::update 0x897524, byte-matched C++ in Open-BFME-2 BannerCarrierUpdate.cpp)
UpdateSleepTime BannerCarrierUpdate::update()
{
	Object *obj = getObject();
	const UpdateSleepTime sleep = UPDATE_SLEEP((int)(m_data->m_idleSpawnRate > 0 ? m_data->m_idleSpawnRate : 1));
	if (!m_data->m_upgradeRequired.empty() && !obj->hasUpgrade(m_data->m_upgradeRequired))
	{
		return sleep;
	}
	if (obj->testModelCondition(0x45) || obj->testStatus(0x57) || obj->testModelCondition(0x220) || obj->testStatus(0x3E))
	{
		return sleep;
	}
	if (AIUpdateInterface *ai = obj->getAIUpdateInterface())
	{
		if (ai->isMoving() || ai->mover().isWaitingForPath())
		{
			return sleep;
		}
	}
	// RW 0x89ADA3 .. 0x89ADC1 (lane BANNER-1): the horde object's emotion tracker (the carrier's own when it is in no horde)
	{
		Object *h = hordeObjectOf(obj);
		if (emotionBusy(h ? *h : *obj))
		{
			return sleep;
		}
	}
	if (m_data->m_replenishNearbyHorde)
	{
		Player *owner = obj->getControllingPlayer();
		if (!owner)
		{
			return sleep;
		}
		GameLogic &logic = obj->logic();
		PartitionFilterFn allies([&](Object &o) {
			return o.isKindOfName("HORDE") && owner->getRelationship(o.getTeam()) == ALLIES;
		});
		const auto hits = logic.partition().iterateObjectsInRange(*obj->getPosition(), m_data->m_scanHordeDistance,
			FROM_CENTER_2D, { &allies }, ITER_SORTED_NEAR_TO_FAR); // RW 0x89AB8F
		for (const PartitionHit &hit : hits)
		{
			Object *target = hit.object;
			HordeContain *hc = hordeContainOf(target);
			if (!hc || target->testStatus(2)) // UNDER_CONSTRUCTION
			{
				continue;
			}
			if ((int)hc->payloadCount() < hc->getSlotCapacity())
			{
				if (Object *member = hc->spawnReplacementMember(*target->getPosition(), target->getOrientation())) // RW 0x89AC6E: the target horde's matrix
				{
					member->updateShroudNow();
					if (FXEventLog::isFXName(m_data->m_unitSpawnFX))
					{
						logic.fxEvents().emit(FXEventLog::objectEvent(FXEvent::OBJECT_FX,
							"BannerCarrierUpdate UnitSpawnFX", logic.getFrame(), m_data->m_unitSpawnFX, *member));
					}
					++m_spawned;
				}
				if (!m_data->m_replenishAllNearbyHordes)
				{
					break;
				}
			}
			else
			{
				hc->expediteBannerRespawn();
			}
		}
		return sleep;
	}
	if (obj->testModelCondition(0x25) || obj->testModelCondition(0x3D)) // ATTACKING / MOVING
	{
		return sleep;
	}
	const unsigned frame = obj->logic().getFrame();
	Object *container = obj->getContainedBy();
	// RW 0x89ADF7 .. 0x89AE13 (lane BANNER-1): the CONTAINER's last shot (RW 0x68B645 on Object + 0x27C: its firing tracker + 0x44, 0 without one), unsigned
	// `ja`: no member while it fired after frame - MeleeFreeUnitSpawnTime. HORDE-2 read the carrier's own weapons here
	if (container)
	{
		const unsigned lastShot = container->getWeapons() ? container->getWeapons()->firingTracker().lastShotFrame() : 0u;
		if (lastShot > frame - m_data->m_meleeFreeUnitSpawnTime)
		{
			return sleep;
		}
	}
	// RW 0x89AE15 .. 0x89AE58 (lane BANNER-1): the container's horde (RW 0x693A1A) asks its HordeContainInterface slot 0x90 (RW 0x86EE52, HordeContain::attackedWithin:
	// a member removed within MeleeFreeUnitSpawnTime, or a member damaged within 4 seconds). HORDE-2's stand-in (a member IS_ATTACKING, or damaged within
	// MeleeFreeUnitSpawnTime) held the refill back while the members merely stood in their attack state
	if (container)
	{
		if (Object *h = hordeObjectOf(container))
		{
			if (HordeContain *hc = hordeContainOf(h))
			{
				ObjectID attacker = INVALID_ID;
				if (hc->attackedWithin(m_data->m_meleeFreeUnitSpawnTime, attacker))
				{
					return sleep;
				}
			}
		}
	}
	if (spawnMember())
	{
		++m_spawned;
	}
	return sleep;
}

// RW 0x89A392 (BFME2 0x896BD2): the member of the carrier's horde
bool BannerCarrierUpdate::spawnMember()
{
	Object *obj = getObject();
	Object *container = obj->getContainedBy();
	HordeContain *hc = hordeContainOf(container);
	if (!hc)
	{
		return false;
	}
	// RW 0x89A3CE .. 0x89A3E4 (lane INTEG-1): a member is made only while the horde's slot 0x188 (slot 0x180(0) RW 0x8706DF: the contain count plus the field at
	// interface + 0x58; minus slot 0x184 RW 0x86C085: one for each of H+0x264 and the banner carrier H+0x26C) is below slot 0x17C (RW 0x86C8DE: the contain's Slots,
	// module data + 0x98). HORDE-2's port only asked for a free RankInfo position, so a horde with more positions than Slots (AngmarNecromancerHorde: 15 / 7) grew
	// past its capacity once real carriers appeared (XP-1's rank). Lane BANNER-1: interface + 0x58 is the size of the map at + 0x54 (RW 0x86EE52 walks its head at
	// + 0x54: the members on their way into a garrison), so slot 0x188 is payloadCount(), as the nearby path already counted. Lane COMBINE-1: H+0x264 is the leader (LeadersAllowed, RW 0x871D41 / 0x876481)
	if ((int)hc->payloadCount() >= hc->getSlotCapacity())
	{
		return false;
	}
	if (!bannerSpawnAllowed(*obj)) // RW 0x89A3E9
	{
		return false;
	}
	const ScoreKeeperPause pause(container->getControllingPlayer()); // RW 0x89A3F2 .. 0x89A40E / 0x89A447
	// RW 0x89A415: slot 0x18C with the carrier's matrix (Object + 8): the member starts where the carrier stands, facing its way
	Object *member = hc->spawnReplacementMember(*obj->getPosition(), obj->getOrientation());
	if (member)
	{
		member->updateShroudNow(); // RW 0x89A42F: RW 0x68C7E9 (the nearby path's call too)
		GameLogic &logic = obj->logic();
		if (FXEventLog::isFXName(m_data->m_unitSpawnFX)) // RW 0x89A434 .. 0x89A43F: UnitSpawnFX (data + 0x34) at the member (FXList::doFXObj RW 0x4B1B5A)
		{
			logic.fxEvents().emit(FXEventLog::objectEvent(FXEvent::OBJECT_FX, "BannerCarrierUpdate UnitSpawnFX", logic.getFrame(), m_data->m_unitSpawnFX, *member));
		}
	}
	return member != nullptr;
}

void BannerCarrierUpdate::crc(StateHasher &h) const
{
	UpdateModule::crc(h);
	h.addU64(m_spawned);
}

// ---- HordeContain's side ------------------------------------------------------------------------------------------------------------------------------------------------
// RW 0x8719E4
void HordeContain::bannerCheck(bool force)
{
	Object *horde = getObject();
	if (!horde->getAIUpdateInterface())
	{
		return;
	}
	if (m_bannerCountdown != 0)
	{
		--m_bannerCountdown;
	}
	const HordeContainModuleData &data = m_data->horde;
	if (m_bannerCountdown != 0 || m_bannerCarrier != 0)
	{
		return;
	}
	// RW 0x871A1B: the horde object's ExperienceTracker (object + 0x26C, read without a null test: every object has one, RW 0x69A606) rank (+ 0x24, lane XP-1),
	// `jle`: a carrier needs BannerCarrierMinLevel < rank (lane INTEG-1 connected XP-1's tracker here)
	const ExperienceTracker *tracker = horde->getExperienceTracker();
	if (!tracker)
	{
		throw std::logic_error("HordeContain::bannerCheck: the horde object has no ExperienceTracker (every object is made with one, RW 0x69A606)");
	}
	if (!((int)data.m_bannerCarrierMinLevel < tracker->getRank()))
	{
		return;
	}
	const unsigned frame = horde->logic().getFrame();
	if (!force)
	{
		const unsigned lastShot = horde->getWeapons() ? horde->getWeapons()->firingTracker().lastShotFrame() : 0u;
		if ((unsigned)(frame - 4u * (unsigned)LOGICFRAMES_PER_SECOND) <= lastShot)
		{
			return;
		}
	}
	// RW 0x870204
	if (data.m_bannerCarriersAllowed.empty())
	{
		return;
	}
	const ThingTemplate *tt = horde->logic().things().findTemplate(data.m_bannerCarriersAllowed[0]);
	if (!tt)
	{
		return;
	}
	if (data.m_bannerCarrierPosition.empty())
	{
		// RW 0x876418 -> 0x86D66D returns -1 without BannerCarrierPosition, so combine() declines to join the carrier.
		// Report once and return before spawning an unjoined orphan or arming m_bannerCountdown.
		horde->logic().reportError("HordeContain::bannerCheck: '" + horde->getTemplate()->getName() +
		                           "' lists BannerCarriersAllowed without BannerCarrierPosition; cannot join a banner carrier (RW 0x86D66D -> 0x876420)");
		return;
	}
	if (temporarilyDefected(*horde) && !canShareDefectionWith(*horde, *tt))
	{
		// combineSlotAccepts (RW 0x86C854) rejects an undefected carrier for a TEMPORARILY_DEFECTED horde; skip creation
		// until defection ends rather than creating and destroying a carrier every frame.
		horde->logic().reportError("HordeContain::bannerCheck: '" + horde->getTemplate()->getName() + "' is TEMPORARILY_DEFECTED but banner carrier '" +
		                           tt->getName() + "' cannot share defection; deferring spawn (RW 0x86C854)");
		return;
	}
	Team *const team = temporarilyDefected(*horde) ? horde->getOriginalTeam() : horde->getTeam(); // RW 0x870293
	if (!team)
	{
		return;
	}
	Object *carrier = nullptr;
	{
		const ScoreKeeperPause pause(horde->getControllingPlayer()); // RW 0x87027C .. 0x8702F6
		carrier = horde->logic().newObject(tt, team, ObjectStatusMaskType{});
	}
	if (!carrier)
	{
		return;
	}
	shareWeaponSetFlags(*horde, *carrier);
	if (temporarilyDefected(*horde))
	{
		horde->shareDefectionWith(*carrier);
	}
	carrier->setPosition(horde->getPosition());
	carrier->setOrientation(horde->getOrientation());
	combine(carrier, horde, true); // slot 0x74: the first BannerCarrierPosition's place, the horde's rank and modifiers
	if (carrier->getContainedBy() != horde)
	{
		// combine() declined for another reason (e.g. BannerCarriersAllowed[0] is a HORDE template):
		// report once, destroy the unjoined carrier, and arm a retry countdown so HordeContain::update does not
		// create and destroy a carrier every frame while the condition persists.
		horde->logic().reportError("HordeContain::bannerCheck: '" + horde->getTemplate()->getName() + "' created banner carrier '" + tt->getName() +
		                           "' but combine() declined to join it (RW 0x876481)");
		unsigned retry = (unsigned)LOGICFRAMES_PER_SECOND;
		if (const BannerCarrierUpdate *b = dynamic_cast<const BannerCarrierUpdate *>(carrier->findModule("BannerCarrierUpdate")))
		{
			if (b->data().m_meleeFreeBannerReSpawnTime != 0)
			{
				retry = b->data().m_meleeFreeBannerReSpawnTime;
			}
		}
		m_bannerCountdown = retry;
		horde->logic().destroyObject(carrier);
		return;
	}
	enterContainerOf(*horde, *carrier);
	if (BannerCarrierUpdate *b = dynamic_cast<BannerCarrierUpdate *>(carrier->findModule("BannerCarrierUpdate")))
	{
		m_bannerCountdown = b->data().m_meleeFreeBannerReSpawnTime;
	}
}

// RW 0x871915. Lane COMBINE-1: the H + 0x264 branch (RW 0x87192A .. 0x871937): the leader (LeadersAllowed, RW 0x876394 writes it) leaving clears the id, nothing
// else. With BannerCarrierDestroyHordeOnDeath (module data
// + 0x224, RW 0x871950) retail keeps the carrier id (H + 0x26C is not cleared, so no new carrier) and kills every member of the contain list copy that
// has a body (RW 0x871983 .. 0x87199B: Object::kill RW 0x698EC3 with DAMAGE_UNRESISTABLE and the BannerCarrierHordeDeathType word, + 0x228, as the death
// type). Without the flag the id is cleared as before
void HordeContain::bannerCarrierRemoved(const Object &member)
{
	if (member.getID() == m_core->otherNonSlotId() && member.getID() != INVALID_ID)
	{
		m_core->setOtherNonSlotId(INVALID_ID); // RW 0x871934
		return;
	}
	if (member.getID() != m_bannerCarrier || m_bannerCarrier == 0)
	{
		return;
	}
	if (m_data->horde.m_bannerCarrierDestroyHordeOnDeath)
	{
		// RW 0x872AB5 -> 0x865598 copies the contain list (RW 0x76CB49) before the kills remove their members from it
		const std::vector<Object *> members(m_members.begin(), m_members.end());
		for (Object *m : members)
		{
			if (m && m->getBodyModule())
			{
				m->kill(DAMAGE_UNRESISTABLE, (int)m_data->horde.m_bannerCarrierHordeDeathType);
			}
		}
		return;
	}
	m_bannerCarrier = 0; // RW 0x8719B5
	if (m_core->bannerCarrierId() == member.getID())
	{
		m_core->setBannerCarrierId(INVALID_ID); // lane COMBINE-1: the core's copy of H + 0x26C, written by RW 0x876394 (HordeCombine.cpp)
	}
	// RW 0x8719BC .. 0x8719CE: RW 0x86BF43 finds the carrier's BannerCarrierUpdate; the countdown H + 0x27C = its data + 0x10 (DiedRespawnTime)
	if (const BannerCarrierUpdate *b = dynamic_cast<const BannerCarrierUpdate *>(member.findModule("BannerCarrierUpdate")))
	{
		m_bannerCountdown = b->data().m_diedRespawnTime;
	}
}

// RW 0x873AE3 (interface slot 0x18C)
Object *HordeContain::spawnReplacementMember(const Coord3D &pos, float orientation)
{
	Object *horde = getObject();
	GameLogic &logic = horde->logic();
	if (m_deleting || horde->isDestroyed())
	{
		return nullptr; // INFERENCE: a destroyed horde takes no man (S-894, acceptCreatedMember's rule)
	}
	const std::string name = m_core->chooseRandomFreeSlotUnitType(); // RW 0x873B20
	const ThingTemplate *tt = name.empty() ? nullptr : logic.things().findTemplate(name);
	Object *m = tt ? logic.newObject(tt, horde->getTeam(), PayloadMember::initialStatus(logic, *this, *tt)) : nullptr; // RW 0x873B4A: the creator RW 0x86A104
	if (!m)
	{
		returnToFormation(false); // RW 0x873D14: with no man to make, too
		applyFormationModifiers();
		return nullptr;
	}
	m->friend_onBuildComplete();
	PayloadMember::shareIndestructible(*horde, *m);
	addToContain(m);
	if (temporarilyDefected(*horde)) // RW 0x873B4E .. 0x873B61
	{
		horde->shareDefectionWith(*m);
	}
	m->setPosition(&pos); // RW 0x873B7D: the matrix; he walks to his slot from there
	m->setOrientation(orientation);
	enterContainerOf(*horde, *m);     // RW 0x873B89
	shareWeaponSetFlags(*horde, *m); // RW 0x873B92 .. 0x873BCB
	// RW 0x873BD3 .. 0x873C35: the experience pool of the member's template (interface + 0x13C, keyed by template + 0x5E8), else 1.0f (RW 0xBD1908)
	{
		const auto it = m_experiencePools.find(static_cast<const ThingTemplate *>(m->getTemplate())->getTemplateID());
		const float xp = it != m_experiencePools.end() ? it->second : 1.0f;
		ExperienceTracker *tracker = m->getExperienceTracker();
		if (!tracker)
		{
			throw std::logic_error("HordeContain::spawnReplacementMember: the member has no ExperienceTracker (every object is made with one, RW 0x69A606)");
		}
		tracker->setExperienceAndLevel(xp, false);
	}
	handDownUpgrades(); // RW 0x873C4B: the forged blades, the heavy armour, ...
	// RW 0x873C53 .. 0x873C5F: the horde's AttributeModifierPoolUpdate (RW 0x68C4A6) hands every entry to the member (RW 0x804F02)
	if (const AttributeModifierPool *pool = static_cast<const AttributeModifierPool *>(horde->findModule("AttributeModifierPoolUpdate")))
	{
		pool->handDownTo(*m);
	}
	// RW 0x873C83 .. 0x873CC5: the horde's remaining lifetime (LifetimeUpdate, found by name on both) becomes the member's (RW 0x7A7E41 with min = max)
	if (const LifetimeUpdate *hordeLife = static_cast<const LifetimeUpdate *>(horde->findModule("LifetimeUpdate")))
	{
		if (LifetimeUpdate *memberLife = static_cast<LifetimeUpdate *>(m->findModule("LifetimeUpdate")))
		{
			const unsigned left = hordeLife->dieFrame() - logic.getFrame();
			memberLife->setLifetimeRange(left, left);
		}
	}
	returnToFormation(false);  // RW 0x873D28: men on their way into or out of a garrison come back
	applyFormationModifiers(); // RW 0x873D2F: the formation's AttributeModifiers go to every man again, the new one included
	// INFERENCE (S-587): RW 0x8759FF leaves the flag clear when nobody was on his way, and what then walks the new man of a standing horde to his place is not read
	m_dirty = true;
	return m;
}

unsigned HordeContain::payloadCount() const
{
	// slot 0x184 (RW 0x86C085): one for each of the leader H + 0x264 (lane COMBINE-1) and the banner carrier H + 0x26C
	return (unsigned)(m_members.size() + m_garrisonEntering.size()) - (m_bannerCarrier != 0 ? 1u : 0u) - (m_core->otherNonSlotId() != 0 ? 1u : 0u);
}

Object *HordeContain::firstMemberNotKindOf(unsigned kindOfBit) const
{
	for (Object *member : m_members) // RW 0x8705BC: the contained list (slot 0x118)
	{
		if (!member->isKindOf(kindOfBit)) // RW 0x444FA2: template + 0x108
		{
			return member;
		}
	}
	if (!m_members.empty())
	{
		return m_members.front(); // RW 0x8705E9
	}
	GameLogic &logic = getObject()->logic();
	for (ObjectID id : m_garrisonEntering) // RW 0x8705F3 .. 0x87062C
	{
		Object *member = logic.findObjectByID(id);
		if (member && !member->isKindOf(kindOfBit))
		{
			return member;
		}
	}
	return m_garrisonEntering.empty() ? nullptr : logic.findObjectByID(*m_garrisonEntering.begin()); // RW 0x87062E .. 0x87064C
}

unsigned HordeContain::lastMemberDamageFrame() const
{
	unsigned last = 0xFFFFFFFFu;
	const auto read = [&](const Object *member) {
		if (member)
		{
			if (const auto *body = dynamic_cast<const ActiveBody *>(member->getBodyModule()))
			{
				const unsigned frame = body->lastDamageFrame();
				if (last == 0xFFFFFFFFu || last < frame)
				{
					last = frame;
				}
			}
		}
	};
	for (const Object *member : m_members)
	{
		read(member);
	}
	for (ObjectID id : m_garrisonEntering)
	{
		read(getObject()->logic().findObjectByID(id));
	}
	return last;
}

// ---- lane SAVE-4b: the snapshot (OpenBFME native, S-4190) ---------------------------------------------------------------------------------------------------
void BannerCarrierUpdate::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	xferUpdateModule(x);
	SnapshotXfer::u64(x, m_spawned);
}
