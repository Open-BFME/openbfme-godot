// OpenBFME. GPL-3.0.
// See GameLogic/Construction.h for the sources of every rule.

#include "GameLogic/Construction.h"
#include "GameLogic/ConstructionSite.h"


#include "Common/BuildAssistant.h"
#include "Common/Player.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/BitFlags.h"
#include "GameLogic/BuildPlacement.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/ScriptEngine/ScriptEngine.h"
#include "GameLogic/Map/TerrainTrees.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Module/CastleModules.h"
#include "GameLogic/Module/ConstructionModules.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/ObjectGeometry.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/StructureEditionRules.h"
#include "GameLogic/SkirmishAI/SkirmishAIManager.h"

#include <cstring>
#include <map>
#include <stdexcept>
#include <variant>

namespace
{
bool templateKindOf(GameLogic &logic, const ThingTemplate &tt, const char *name)
{
	const int bit = ObjectTemplateInfoBuilder::kindOfIndex(name);
	return bit >= 0 && MaskTest(logic.templateInfo(tt.getFinalOverride()).kindOf, (unsigned)bit);
}

// the template's PlacementViewAngle (RW tt + 0x4E0, parseAngleReal); 0 when the template has none
float placementViewAngle(const ThingTemplate &tt)
{
	if (const FieldValue *v = tt.findField("PlacementViewAngle"))
	{
		if (const float *f = std::get_if<float>(v))
		{
			return *f;
		}
	}
	return 0.0f;
}

// RW 0x644FD0 / BFME2 0x638954 (ZH normalizeAngle): into (-pi, pi]
float normalizeAngle(float a)
{
	const float pi = 3.14159265f, twoPi = 6.2831853f;
	while (a > pi)
	{
		a = SimMath::subf32(a, twoPi);
	}
	while (a <= -pi)
	{
		a = SimMath::addf32(a, twoPi);
	}
	return a;
}

Object::ModelConditionBits maskOf(const std::vector<const char *> &names)
{
	Object::ModelConditionBits bits{};
	for (const char *n : names)
	{
		const int i = Construction::modelConditionIndex(n);
		bits[(size_t)i >> 5] |= 1u << (i & 31);
	}
	return bits;
}

Object *makeStructure(GameLogic &logic, const ThingTemplate &what, Player &owner, const ObjectStatusMaskType &status)
{
	if (!owner.getDefaultTeam())
	{
		logic.reportError("Construction: player '" + owner.getPlayerName() + "' has no default team");
		return nullptr;
	}
	return logic.newObject(&what, owner.getDefaultTeam(), status);
}

// the model flags of a structure that has just been placed and starts to rise (RW 0x858931 ff)
void startRise(Object &obj)
{
	obj.setConstructionPercent(0.0f);
	obj.setStatus(OBJECT_STATUS_UNDER_CONSTRUCTION, true);
	Construction::setModelConditions(obj, { "AWAITING_CONSTRUCTION" }, { "PARTIALLY_CONSTRUCTED", "ACTIVELY_BEING_CONSTRUCTED" });
}

bool hasGettingBuilt(Object &obj, const ThingTemplate &what)
{
	// lane BUILD-2: the structure's GettingBuiltBehavior runs on its own from its constructor (RW 0x857399): nothing to start. Without one nothing builds a plot's
	// structure (retail: it stays a foundation); reported
	if (!obj.findModule("GettingBuiltBehavior"))
	{
		obj.logic().reportError("Construction: '" + what.getName() + "' has no GettingBuiltBehavior, so nothing builds it [S-302]");
		return false;
	}
	return true;
}

// RW 0x85895D ff: a rising foundation's body starts at 1.0 health: internalChangeHealth((float)(1.0 - health)) (x87; body slots 0x10 / 0x84)
void startAtOneHealth(Object &obj)
{
	if (ActiveBody *body = dynamic_cast<ActiveBody *>(obj.getBodyModule()))
	{
		body->internalChangeHealth(SimMath::fstpDword(SimMath::pc24SubW(1.0, (double)body->getHealth())));
	}
}
} // namespace

int Construction::modelConditionIndex(const char *name)
{
	static std::map<std::string, int> cache;
	auto it = cache.find(name);
	if (it != cache.end())
	{
		return it->second;
	}
	for (int i = 0; TheModelConditionNames[i]; ++i)
	{
		if (std::strcmp(TheModelConditionNames[i], name) == 0)
		{
			cache[name] = i;
			return i;
		}
	}
	throw std::logic_error(std::string("Construction: '") + name + "' is not a model condition of the binary's table");
}

void Construction::setModelConditions(Object &obj, const std::vector<const char *> &clear, const std::vector<const char *> &set)
{
	obj.clearAndSetModelConditionFlags(maskOf(clear), maskOf(set));
}

void Construction::onStructureCreated(Player &player, Object *builder, Object &structure)
{
	// RW 0x6AAF3B (stdcall over builder, structure; BFME2 decomp PlayerRva002ABD1D.cpp:Rva002AA559, tier A): the command points follow RW 0x693D51 in
	// Object::friend_initObject and the completion (S-302). Lane PLAY-4: with a builder that is a BASE_FOUNDATION (template + 0x114 & 0x100: a plot or a castle)
	// or a DOZER (+ 0x109 & 0x40), the structure's behavior slot 0x80 interface (RW 0x68C3E6: GettingBuiltBehavior) is told. A BASE_FOUNDATION builder's
	// FoundationAIUpdate interface (RW 0x68C3C3) first records the structure (slot 2, RW 0x8582DE: the port's CastleMemberBehavior occupant, set by the callers),
	// then the structure's + 0x36 flag is set (slot 10 with 1) and it spawns its worker or starts building itself (slot 1 with force 1); a DOZER builder only
	// sets the flag
	(void)player;
	if (!builder)
	{
		return;
	}
	const bool foundation = builder->isKindOfName("BASE_FOUNDATION"), dozer = builder->isKindOfName("DOZER");
	if (!foundation && !dozer)
	{
		return;
	}
	GettingBuiltBehavior *gb = dynamic_cast<GettingBuiltBehavior *>(structure.findModule("GettingBuiltBehavior"));
	if (!gb)
	{
		return;
	}
	bool foundationInterface = false;
	for (const std::unique_ptr<BehaviorModule> &m : builder->modules())
	{
		// RW 0x68C3C3: the first module answering slot 0x98 (a plot's FoundationAIUpdate; a castle's CastleBehavior is one, vtable RW 0xC30DE8)
		foundationInterface = foundationInterface || m->getFoundationAIUpdate() != nullptr;
	}
	if (foundation && foundationInterface)
	{
		gb->setForceComplete(true);
		gb->spawnWorkerOrStart(true);
	}
	if (dozer)
	{
		gb->setForceComplete(true);
	}
}

bool Construction::setFoundationOccupant(Object &foundation, ObjectID id)
{
	// RW 0x8582DE (BFME2 decomp FoundationAIUpdate.cpp rva0045527A, tier A). The occupant's home is the port's (S-952): the CastleMemberBehavior's occupant
	if (foundation.findModule("CastleBehavior"))
	{
		return false; // a castle's occupant is its keep (CastleBehavior::occupantOf); no retail caller hands a castle another id
	}
	CastleMemberBehavior *member = dynamic_cast<CastleMemberBehavior *>(foundation.findModule("CastleMemberBehavior"));
	if (!member)
	{
		return false;
	}
	if (member->occupantId() == id)
	{
		return true; // RW 0x8582E5
	}
	member->setOccupantId(id); // RW 0x8582F5: + 0x28
	static const int unselectable = ObjectTemplateInfoBuilder::objectStatusIndex("UNSELECTABLE");
	if (unselectable < 0)
	{
		throw std::logic_error("Construction::setFoundationOccupant: the object status UNSELECTABLE is not in the table");
	}
	// RW 0x85830B / 0x858393: template + 0x11A & 0x40 (the same bit as + 0x118 & 0x400000): KindOf WALL_UPGRADE
	const bool wallUpgrade = foundation.isKindOfName("WALL_UPGRADE");
	// the drawable's calls (RW 0x70E013 getDrawable; each guarded by a drawable) are the client's: the object's bound hooks stand for the drawable (S-810)
	ObjectClientHooks *client = foundation.clientHooks();
	if (id != INVALID_ID)
	{
		if (!wallUpgrade)
		{
			foundation.setStatus((unsigned)unselectable, true); // RW 0x858318: setStatus(3, 1)
			if (client)
			{
				// RW 0x858329: Drawable::setSelectable(false) (RW 0x6719FA): the port's selection follows UNSELECTABLE (Object::isSelectable RW 0x68DE58),
				// the drawable keeps no flag of its own; RW 0x858332: fadeOut(10)
				client->fadeOut(foundation, 10);
			}
		}
		else if (client)
		{
			// RW 0x85834C .. 0x858389: for the local player's object (ThePlayerList + 0x10), MSG_REMOVE_FROM_SELECTED_GROUP (0x3ED) with the object's id
			// (+ 0x74), then TheInGameUI's deselectDrawable (vslot 0x10C): the client tests the local player (it alone knows it)
			client->deselectLocal(foundation);
		}
		return true;
	}
	if (!wallUpgrade)
	{
		foundation.setStatus((unsigned)unselectable, false); // RW 0x85839F: setStatus(3, 0)
		if (client)
		{
			client->fadeIn(foundation, 30); // RW 0x8583C4: setSelectable(true) (see above), RW 0x8583CD: fadeIn(30)
		}
	}
	return true;
}

void Construction::onStructureConstructionComplete(Player &player, Object *builder, Object &structure, bool fromRebuild)
{
	// RW 0x6AA72B -> 0x6AA7A8 -> 0x68E0C2: the structure's command points join the player's pool (once: the object remembers). Lane PLAY-4: before that the
	// structure's behavior slot 0x80 interface (RW 0x68C3E6: GettingBuiltBehavior) is told the build is done (RW 0x6AA796: slot 3, finishConstruction(builder)),
	// which enables its production again
	(void)player;
	(void)fromRebuild;
	structure.logic().scriptEngine().notifyOfObjectCreationOrDestruction(); // lane SKIRMISH-VALUE: RW 0x6AA735, first
	if (GettingBuiltBehavior *gb = dynamic_cast<GettingBuiltBehavior *>(structure.findModule("GettingBuiltBehavior")))
	{
		gb->finishConstruction(builder);
	}
	structure.addToPlayerCommandPoints();
}

void Construction::completeConstruction(Object &structure, Object *builder)
{
	structure.setConstructionPercent(-1.0f);
	structure.setStatus(OBJECT_STATUS_UNDER_CONSTRUCTION, false);
	// Both editions (RW 0x88DEFD..0x88DF51; DONOR BFME2 1.06 0x88AC08..0x88AC5C, DozerAIUpdateCtor.cpp:2358-2369):
	// structures with CastleBehavior clear only AWAITING_CONSTRUCTION and hold PARTIALLY_CONSTRUCTED +
	// ACTIVELY_BEING_CONSTRUCTED for 5 logic frames via SMCHelper so DefaultModelConditionState { Model = None }
	// does not flash invisible before the castle unpacks.
	if (structure.findModule("CastleBehavior") != nullptr)
	{
		setModelConditions(structure, { "AWAITING_CONSTRUCTION" }, { "CONSTRUCTION_COMPLETE" });
		structure.setSpecialModelConditionState(modelConditionIndex("PARTIALLY_CONSTRUCTED"), LOGICFRAMES_PER_SECOND);
		structure.setSpecialModelConditionState(modelConditionIndex("ACTIVELY_BEING_CONSTRUCTED"), LOGICFRAMES_PER_SECOND);
	}
	else
	{
		setModelConditions(structure, { "AWAITING_CONSTRUCTION", "PARTIALLY_CONSTRUCTED", "ACTIVELY_BEING_CONSTRUCTED" }, { "CONSTRUCTION_COMPLETE" });
	}
	// Both editions: the dozer explicitly refreshes the body's visual condition before notifying the player (RW 0x88DF6B, body slot 0x94;
	// clean BFME2 1.06 0x88AC76, slot 0x90; DozerAIUpdateCtor.cpp:Rva0048A69E). Health changes during construction suppress this refresh, so a
	// stale REALLYDAMAGED flag from placement must not survive until GettingBuiltBehavior's next update. Preserve actual damage at completion.
	if (ActiveBody *body = dynamic_cast<ActiveBody *>(structure.getBodyModule()))
	{
		body->evaluateVisualCondition();
	}
	if (Player *owner = structure.getControllingPlayer())
	{
		onStructureConstructionComplete(*owner, builder, structure, false);
	}
	// AUDIO-2: the building-complete voice (RW 0x857DBA, 0x7E2) is emitted by GettingBuiltBehavior::checkCompletion (its m_completedOnce is retail's +0x33
	// guard); not here, so a structure completes with one announcement
	structure.friend_onBuildComplete();
	// Both editions (RW 0x88DF9A..0x88DFA5; DONOR BFME2 1.06 DozerAIUpdateCtor.cpp:2401): flush model conditions to drawable immediately.
	structure.flushDrawableModelConditions();
}

Object *Construction::constructOnFoundation(Object &plot, const FoundationAIUpdate &foundation, const ThingTemplate &what, const Coord3D &pos, float angle, Player &owner, bool instant)
{
	GameLogic &logic = plot.logic();
	CastleMemberBehavior *member = dynamic_cast<CastleMemberBehavior *>(plot.findModule("CastleMemberBehavior"));
	Object *obj = makeStructure(logic, what, owner, ObjectStatusMaskType{});
	if (!obj)
	{
		return nullptr;
	}
	logic.friend_containLeaveWorld(*obj); // RW 0x8587DD -> 0x68C18F: out of the world until it stands at its place
	obj->setProducer(&plot); // RW 0x8587E7
	const bool needsBase = templateKindOf(logic, what, "NEED_BASE_FOUNDATION"), isBase = templateKindOf(logic, what, "BASE_FOUNDATION");
	// RW 0x8587EC .. 0x8588FD / BFME2 0x855788 .. 0x855899: the angle
	if (templateKindOf(logic, what, "FACE_AWAY_FROM_CASTLE_KEEP"))
	{
		// from the keep (the foundation's CastleMemberBehavior + 0x14) to the foundation, unless the castle (+ 0x18) has DisableStructureRotation (RW 0x85887E)
		const Object *keep = member && member->keepId() != INVALID_ID ? logic.findObjectByID(member->keepId()) : nullptr;
		const Object *castle = keep && member->castleId() != INVALID_ID ? logic.findObjectByID(member->castleId()) : nullptr;
		const CastleBehavior *rules = castle ? dynamic_cast<const CastleBehavior *>(castle->findModule("CastleBehavior")) : nullptr;
		if (keep && !(rules && rules->data()->m_disableStructureRotation))
		{
			const double a = SimMath::atan2d(SimMath::subf32(plot.getPosition()->y, keep->getPosition()->y), SimMath::subf32(plot.getPosition()->x, keep->getPosition()->x));
			angle = SimMath::addf32(placementViewAngle(what), normalizeAngle((float)a)); // RW 0x8588C0 normalizeAngle, 0x8588D3
		}
	}
	else if (needsBase)
	{
		angle = SimMath::addf32(placementViewAngle(what), plot.getOrientation());
	}
	const bool rises = !instant && needsBase && !isBase;
	if (rises)
	{
		startRise(*obj); // RW 0x858924 ff
		startAtOneHealth(*obj);
	}
	switch (foundation.foundationData()->m_buildVariation)
	{
		case 1: setModelConditions(*obj, {}, { "BUILD_VARIATION_ONE" }); break;
		case 2: setModelConditions(*obj, {}, { "BUILD_VARIATION_TWO" }); break;
		default: break;
	}
	const Coord3D p = pos;
	obj->teleportTo(&p, false); // RW 0x8589C5: an object with an AI is sent idle, which draws its look-around delay
	obj->setOrientation(angle);
	obj->teleportTo(&p, false); // RW 0x8589DF
	logic.friend_containEnterWorld(*obj); // RW 0x8589F4 -> 0x68E31F: the partition has it at its place at once (the push out after the build finds it)
	onStructureCreated(owner, &plot, *obj); // RW 0x858A50, before the footprint enters the pathfinder's map
	AIWorld *ai = logic.aiWorld();
	if (instant)
	{
		obj->setStatus(OBJECT_STATUS_UNDER_CONSTRUCTION, false);
		obj->setConstructionPercent(-1.0f);
		// lane WALL-2: RW 0x858A82 .. 0x858A8B: an instant build enters the pathfinder's map whatever its kind, a WALK_ON_TOP_OF_WALL piece too (its wall
		// top and ramps: the castles' walls)
		if (ai)
		{
			ai->addObjectToPathfindMap(*obj);
		}
	}
	obj->friend_onMapPlacement(nullptr); // lane WALL-2: RW 0x858A90 .. 0x858A94, Object RW 0x694692(null): the behaviour modules' slot 45
	if (ai && !templateKindOf(logic, what, "WALK_ON_TOP_OF_WALL"))
	{
		ai->addObjectToPathfindMap(*obj); // RW 0x858AAD (an instant build a second time: the port's add is idempotent)
	}
	CastleMemberBehavior *theirs = dynamic_cast<CastleMemberBehavior *>(obj->findModule("CastleMemberBehavior"));
	if (member && theirs)
	{
		theirs->setKeepId(member->keepId());     // RW 0x858ADF / BFME2 0x855A7B: + 0x14, which updateUpgradeModules below reads
		theirs->setCastleId(member->castleId()); // RW 0x858AE5 / BFME2 0x855A81: + 0x18
	}
	if (!instant && member && theirs)
	{
		// lane BACKLOG2: RW 0x858AB3 .. 0x858AE8: the price is paid only when the new object and the plot both have a CastleMemberBehavior (the name key
		// RW 0xDE8E50 = "CastleMemberBehavior", RW 0xC0BE84): a structure without one built on a castle (an economy plot's explicit unpack, RW 0x79B98B) was
		// paid by the castle's unpack (RW 0x797B06)
		const int cost = BuildAssistant::calcCostToBuild(what, &owner, &plot, -1);
		owner.withdrawMoney((std::uint32_t)cost, true);
		owner.getScoreKeeper().addMoneySpentByKind(logic, &what, cost); // RW 0x858B1E (lane END-2)
		obj->setBuildCostPaid((float)cost);
	}
	obj->friend_orUpgradeMask(plot.getUpgradeMask()); // RW 0x858B67: the foundation's own upgrades pass to the structure
	obj->updateUpgradeModules();                      // RW 0x858B6E
	if (rises)
	{
		hasGettingBuilt(*obj, what);
	}
	if (instant)
	{
		// RW 0x858B7B. There is no Player::onStructureConstructionComplete here (RW 0x6AA72B is not among the calls): the structure's GettingBuiltBehavior,
		// told by onStructureCreated above, finishes by itself (its worker leaves when it is idle)
		obj->friend_onBuildComplete();
	}
	return obj;
}

Object *Construction::constructOnPlot(Object &plot, const ThingTemplate &what, const Coord3D &pos, float angle, Player &owner, bool instant)
{
	GameLogic &logic = plot.logic();
	if (plot.isDestroyed())
	{
		return nullptr; // RW 0x85873D: status bit 0
	}
	FoundationAIUpdate *foundation = nullptr;
	CastleMemberBehavior *member = dynamic_cast<CastleMemberBehavior *>(plot.findModule("CastleMemberBehavior"));
	for (const std::unique_ptr<BehaviorModule> &m : plot.modules())
	{
		if (FoundationAIUpdate *f = m->getFoundationAIUpdate())
		{
			foundation = f;
			break;
		}
	}
	if (!foundation)
	{
		logic.reportError("Construction: object " + std::to_string(plot.getID()) + " is not a build plot (no FoundationAIUpdate)");
		return nullptr;
	}
	if (!instant && member && member->plotIsTaken())
	{
		return nullptr; // RW 0x858787: the plot already holds a structure
	}
	Object *obj = constructOnFoundation(plot, *foundation, what, pos, angle, owner, instant);
	if (!obj)
	{
		return nullptr;
	}
	if (member)
	{
		member->setOccupantId(obj->getID());
	}
	// the plot's pad is drawn away once something stands on it (the pad's own CONSTRUCTION_COMPLETE model state is `Model = None`)
	setModelConditions(plot, {}, { "CONSTRUCTION_COMPLETE" });
	// OpenBFME presentation fix: an occupied build plot is hidden and unselectable, including fortress expansion pads.
	// FoundationAIUpdate restores it when its occupant is removed. This extends the BFME1 presentation fix (S-5017).
	if ((plot.isKindOfName("BASE_FOUNDATION") || plot.isKindOfName("BASE_DEFENSE_FOUNDATION") || plot.isKindOfName("EXPANSION_PAD")) && member)
	{
		plot.setDrawableHidden(true);
		const int unselectable = ObjectTemplateInfoBuilder::objectStatusIndex("UNSELECTABLE");
		if (unselectable >= 0) plot.setStatus((unsigned)unselectable, true);
		foundation->wakeFromInterface(UPDATE_SLEEP_NONE); // awake already, but in a game loaded from a save written while the module slept
	}
	return obj;
}

Object *Construction::constructByDozer(Object &dozer, const ThingTemplate &what, const Coord3D &pos, float angle, Player &owner, bool isRebuild)
{
	// lane FBSIM-1 (FB-0039), TARGET FACTS (DozerAIUpdate slot 0x64 RW 0x88D272, caveat S-001): the structure is made as a phantom: ThingFactory::newObject with only
	// PENDING_CONSTRUCTION and PHANTOM_STRUCTURE (0x57 / 0x58, RW 0x88D29B .. 0x88D2C9; not UNDER_CONSTRUCTION: the placement sets it), the PHANTOM_STRUCTURE model
	// condition (Object + 0x118 bit 13 = condition 109, RW 0x88D2DB), producer and builder the dozer, the price paid, the position and orientation (no pathfinder
	// footprint: RW 0x88D44F registers it), Player::onStructureCreated; its drawable is shown at 0.4 opacity (RW 0xBE0DE4) to its owner when that is the local
	// player (RW 0x6AA7B2) and hidden for everyone else (the client's: LogicSnapshot::phantomStructure); then makePhantomStructureInert (RW 0x88D0D8): effectively
	// dead (RW 0x68D950(1)) and out of the world (RW 0x68C18F) until the dozer arrives (DozerAIUpdate::placeUnplacedStructure -> placePhantomStructure)
	GameLogic &logic = dozer.logic();
	ObjectStatusMaskType status{};
	static const int pending = ObjectTemplateInfoBuilder::objectStatusIndex("PENDING_CONSTRUCTION");
	static const int phantom = ObjectTemplateInfoBuilder::objectStatusIndex("PHANTOM_STRUCTURE");
	MaskSet(status, (unsigned)pending, true);
	MaskSet(status, (unsigned)phantom, true);
	Object *obj = makeStructure(logic, what, owner, status);
	if (!obj)
	{
		return nullptr;
	}
	const bool structure = templateKindOf(logic, what, "STRUCTURE");
	setModelConditions(*obj, {}, { "PHANTOM_STRUCTURE" });
	obj->setProducer(&dozer);
	obj->setBuilder(&dozer); // RW 0x88D307
	if (!isRebuild) // RW 0x88D2F9: the dozer's + 0x4D0 (lane BFME2CAMP1)
	{
		const int cost = BuildAssistant::calcCostToBuild(what, &owner, &dozer, -1);
		owner.withdrawMoney((std::uint32_t)cost, true);
		owner.getScoreKeeper().addMoneySpentByKind(logic, &what, cost); // RW 0x88D34A (lane END-2)
		obj->setBuildCostPaid((float)cost);
	}
	Coord3D p = pos;
	p.z = logic.getGroundHeight(p.x, p.y);
	obj->setPosition(&p);
	obj->setOrientation(angle);
	onStructureCreated(owner, &dozer, *obj);
	if (structure)
	{
		obj->setConstructionPercent(0.0f);
		hasGettingBuilt(*obj, what); // the dozer builds it (DozerAIUpdate::workOnBuild, RW 0x88DE43)
	}
	else
	{
		obj->friend_onBuildComplete();
	}
	obj->friend_setEffectivelyDead(true); // RW 0x88D0D8: RW 0x68D950(1)
	if (obj->isInWorld())
	{
		logic.friend_containLeaveWorld(*obj); // RW 0x68C18F
	}
	return obj;
}

bool Construction::placePhantomStructure(Object &dozer, Object &obj, bool isRebuild)
{
	// lane FBSIM-1 (FB-0039), TARGET FACTS (DozerAIUpdate slot 0x68 RW 0x88D44F, caveat S-001). The site must still be legal (BuildAssistant::isLocationLegalToBuild
	// flags 0x15 with the dozer as builder, RW 0x88D4C9; skipped for a computer player (+ 0x5C == 1) no skirmish AI runs, RW 0x88D4A4 .. 0x88D4B4), else false: the
	// caller removes the structure (slot 0x6C, the price back). Then makePhantomStructureNotInert (RW 0x88D123): back in the world (RW 0x68E31F), not effectively
	// dead; unless the template is NO_COLLIDE or DO_NOT_CLASSIFY the site is cleared (clearRemovableForConstruction RW 0x796576, moveObjectsForConstruction RW
	// 0x797465); the PHANTOM_STRUCTURE condition cleared, the health set to 1 (body vslots 0x10 / 0x84), the position put on the ground, UNDER_CONSTRUCTION set,
	// PENDING_CONSTRUCTION and PHANTOM_STRUCTURE cleared (RW 0x88D61B .. 0x88D63A), the pathfinder footprint registered (RW 0x6E85E9). Not ported: RW 0x684CBA
	// (TerrainLogic work over the footprint, not identified: S-304; RW 0x684BCA is lane TREES1's removeTreesForConstruction, run above). The dozer interface's + 0x28 byte
	// is the rebuild flag (DozerAIUpdate + 0x4D0, set by construct RW 0x88C217; lane BFME2CAMP1): it skips the legality test and adds RECONSTRUCTING (status 21)
	GameLogic &logic = dozer.logic();
	const ThingTemplate &what = *static_cast<const ThingTemplate *>(obj.getTemplate());
	Player *owner = dozer.getControllingPlayer();
	const bool scriptComputer = owner && owner->getPlayerType() == PLAYER_COMPUTER && !logic.skirmishAI().findAI(owner->getPlayerIndex());
	if (!isRebuild && !scriptComputer && // RW 0x88D47C: the rebuild flag skips the test
		BuildPlacement::isLocationLegalToBuild(logic, *obj.getPosition(), *what.getFinalOverride(), obj.getOrientation(), 0x15u, &dozer, nullptr) != LBC_OK)
	{
		return false;
	}
	if (!obj.isInWorld())
	{
		logic.friend_containEnterWorld(obj); // RW 0x68E31F
	}
	obj.friend_setEffectivelyDead(false); // RW 0x68D950(0)
	if (!templateKindOf(logic, what, "NO_COLLIDE") && !templateKindOf(logic, what, "DO_NOT_CLASSIFY"))
	{
		ConstructionSite::clearRemovableForConstruction(logic, what, *obj.getPosition(), obj.getOrientation());
		if (Player *structureOwner = obj.getControllingPlayer())
		{
			ConstructionSite::moveObjectsForConstruction(logic, what, *obj.getPosition(), obj.getOrientation(), *structureOwner);
		}
		// lane TREES1 (community fork issue 105): RW 0x684BCA is removeTreesForConstruction, with the structure's position, geometry and angle (RW 0x88D4F4 .. 0x88D533):
		// the trees, shrubs and props under it go
		logic.trees().removeTreesForConstruction(*obj.getPosition(), ObjectGeometry::shapesOf(*what.getFinalOverride()), obj.getOrientation());
	}
	setModelConditions(obj, { "PHANTOM_STRUCTURE" }, {});
	startAtOneHealth(obj); // RW 0x88D53A
	Coord3D p = *obj.getPosition();
	p.z = logic.getGroundHeight(p.x, p.y);
	obj.setPosition(&p);
	static const int pending = ObjectTemplateInfoBuilder::objectStatusIndex("PENDING_CONSTRUCTION");
	static const int phantom = ObjectTemplateInfoBuilder::objectStatusIndex("PHANTOM_STRUCTURE");
	obj.setStatus(OBJECT_STATUS_UNDER_CONSTRUCTION, true);
	if (isRebuild)
	{
		static const int reconstructing = ObjectTemplateInfoBuilder::objectStatusIndex("RECONSTRUCTING");
		obj.setStatus((unsigned)reconstructing, true); // RW 0x88D5F0 .. 0x88D601: mask bit 0x200000 with UNDER_CONSTRUCTION
	}
	obj.setStatus((unsigned)pending, false);
	obj.setStatus((unsigned)phantom, false);
	if (AIWorld *ai = logic.aiWorld())
	{
		ai->addObjectToPathfindMap(obj);
	}
	return true;
}

Object *Construction::buildObjectNow(GameLogic &logic, Object *builder, const ThingTemplate &what, const Coord3D &pos, float angle, Player &owner)
{
	// lane BACKLOG2: RW 0x7977C9 .. 0x79780C: the site is cleared and the units moved off it first (ConstructionSite::prepareSite: not for a DOZER builder, a
	// NO_COLLIDE or DO_NOT_CLASSIFY template); retail reads the builder unchecked, the port's callers without one skip it
	if (builder)
	{
		ConstructionSite::prepareSite(logic, *builder, what, pos, angle, owner);
	}
	ObjectStatusMaskType status{};
	const bool structure = templateKindOf(logic, what, "STRUCTURE");
	if (structure)
	{
		MaskSet(status, OBJECT_STATUS_UNDER_CONSTRUCTION, true);
	}
	Object *obj = makeStructure(logic, what, owner, status);
	if (!obj)
	{
		return nullptr;
	}
	if (builder)
	{
		obj->setProducer(builder);
	}
	Coord3D p = pos;
	p.z = logic.getGroundHeight(p.x, p.y);
	obj->setPosition(&p);
	obj->setOrientation(angle);
	if (AIWorld *ai = logic.aiWorld())
	{
		ai->addObjectToPathfindMap(*obj);
	}
	if (structure)
	{
		onStructureCreated(owner, builder, *obj);
		obj->setStatus(OBJECT_STATUS_UNDER_CONSTRUCTION, false);
		onStructureConstructionComplete(owner, builder, *obj, false);
	}
	// lane PORT-117 (issue fork issue 301, P-57): RW 0x7979D4 .. 0x797A02. A KindOf HORDE object is completed WITHOUT its producer. RotWK reads the new object's
	// template (Object + 4) KindOf word + 0x114 for bit 0x2000 (RW 0x7979DC: KindOf bit 109 = HORDE in the name table RW 0xDA0E68) and, when it is set, calls
	// Object::setProducer(NULL) (RW 0x7979E8 -> RW 0x68B6A1), then Object::onBuildComplete (RW 0x7979EF -> RW 0x68D252), then tests the bit again
	// (RW 0x7979F7) and gives the producer back with the same builder argument (RW 0x797A02). HordeContain's create slot 1 (RW 0x8718ED) makes the
	// InitialPayload only for an object that has no producer (RW 0x871BAB .. 0x871BB3, else RW 0x871BBB -> RW 0x86A1FA), so a horde built here stands with
	// all its members when this function returns. The port kept the producer set, the horde started empty and its banner carrier (RW 0x89ACE4, one member
	// per IdleSpawnRate) filled it one soldier at a time: the Thrall Master's summon (RW 0x8B2302 calls this function, BuildAssistant slot 0x38).
	// DONOR BFME2 0x7952D8 (Open-BFME-2 Code/GameEngine/Source/Common/System/BuildAssistant.cpp, buildObjectNow) has no such step: it is RotWK's own, so BFME2 1.06
	// completes the horde with its producer (StructureEditionRules.h).
	const bool horde = StructureEditionRules::buildCompletesHordeWithoutProducer(logic.edition()) && templateKindOf(logic, *obj->getTemplate(), "HORDE");
	if (horde)
	{
		obj->setProducer(nullptr); // RW 0x7979E4 .. 0x7979E8
	}
	obj->friend_onBuildComplete(); // RW 0x7979EF
	if (horde)
	{
		obj->setProducer(builder); // RW 0x7979FF .. 0x797A02: the builder argument as it came in (NULL leaves no producer)
	}
	return obj;
}

std::vector<std::string> Construction::stopLines()
{
	return {
		"[S-302] construction: the foundation creation follows RW 0x858701 / 0x797796 (plot and dozer builds; a plot's foundation starts at 1.0 health, RW 0x85895D); the rate is retail's "
		"(lane BUILD-2): RotWK's GettingBuiltBehavior (RW 0x857E77) builds a structure without a WorkerName by healing its body MaxHealth / calcTimeToBuild per frame (the percent is health / "
		"MaxHealth * 100, damage sets it back and pauses the build for 4 s), else spawns the worker, whose dozer AI adds 100 / calcTimeToBuild per frame of work (RW 0x88DE43), as does a Porter; "
		"what is still open is listed in S-650 .. S-656 (the build-up animation is drawn: S-461)",
		"[S-650] GettingBuiltBehavior (RW 0x857E77 and its interface RW 0xC56BF0) is ported with these gaps (lane PLAY-4 found the writer of module + 0x36, RW 0x6AAF3B, and the production slot 0x60, setFactoryDisabled); "
		"the recent-damage test asks the body only (RW 0x68C933 asks the module at Object + 0x258 first); a castle member's + 0x24 byte is taken as 0 (RW 0x8561C0); the player "
		"notification that counts a self-built structure's command points is inferred (BUILD-1's completion); RotWK's "
		"dozer makes its structure an inert phantom and places it on arrival with 1 hit point (RW 0x88D272 / 0x88D44F, lane FBSIM-1); "
		"BUILD-1's dozer completion sets CONSTRUCTION_COMPLETE, which RW 0x88DEE0 does not",
		"[S-652] Object::attemptHealingFromSoleBenefactor (RW 0x690584): the tail behind the template byte + 0x642 (RUBBLE cleared, a dead object revived) is not ported: the field is not identified",
		"[S-653] GettingBuiltBehavior: calls not identified and not ported: Player + 0x3DC's RW 0x79F0E1(object, 1) and Object + 0x456 at a rebuild's start, the body's slot "
		"0x94 after a heal (RW 0x8C1D53), RW 0x68C3A3's slot 0x28 at a build's end (RW 0x8569C7; the production update's slot 0x60 before it is setFactoryDisabled(false), "
		"lane PLAY-4): noted at runtime where reached. Lane BACKLOG2 ported BuildAssistant::moveObjectsForConstruction RW 0x797465 (the rebuild's start RW 0x85679D, a "
		"wall segment crossing 20 % health RW 0x85805E, buildObjectNow RW 0x797807 with clearRemovableForConstruction RW 0x796576 for the plots' builds); its "
		"inference: an object's own geometry is its template's shapes with its active flags",
		"[S-654] RebuildWhenDead: the DisallowRebuildFilter scan (RW 0x857873) asks the partition manager (distance type 1, any match blocks); a template without the "
		"filter row blocks nothing (RW's default filter at data + 0x40 was not read: inference); what keeps a dead structure in the world is its own die modules (KeepObjectDie)",
		"[S-656] repair: MSG_DO_REPAIR sends the selected dozers to repair (DozerAIUpdate::repair, the heal of RW 0x88DC46, free). RotWK's MSG_START_SELF_REPAIR "
		"(RW 0x77C3CF) starts a paid repair through GettingBuiltBehavior slot 4 without force. The separate neighborhood repair commands and BFME2 edition's self-repair are unverified",
		// lane PORT-117 (issue fork issue 301): what buildObjectNow's HORDE step leaves open
		"[S-7317] buildObjectNow (lane PORT-117): a KindOf HORDE object is completed without its producer (RW 0x7979D4 .. 0x797A02: ported, the horde's InitialPayload is made in the call, "
		"RW 0x871BAB / 0x86A1FA); not ported: the banner carrier RotWK's HordeContain makes in that same call when the horde has no producer and its BannerCarrierMinLevel is 0 "
		"(RW 0x8718F5 .. 0x87190E -> RW 0x870204): the port's carrier comes from HordeContain::bannerCheck on the horde's update (RW 0x8719E4, S-587), after the call",
	};
}
