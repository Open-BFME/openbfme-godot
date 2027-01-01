// OpenBFME. GPL-3.0.
// See GameLogic/Module/GateModules.h for the target facts and the addresses.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/GateModules.h"
#include "GameLogic/SnapshotXfer.h"

#include "Common/AsciiString.h"
#include "Common/Audio/AudioRequests.h"
#include "Common/Player.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameClient/MapChunks.h"
#include "GameLogic/AI/AIPathfindHost.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/GameLogicDispatch.h"
#include "GameLogic/GameMessage.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/NotifyCrushModules.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/ObjectGeometry.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/ScriptEngine/ScriptEngine.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/StructureEditionRules.h"
#include "GameLogic/SkirmishAI/SkirmishAIManager.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>

// Common/ModelState.h (the name table of the model conditions) cannot be included next to GameLogic/BitFlags.h (as UpgradeModule.cpp)
namespace ModelCondition
{
int indexOf(const std::string &name);
}

namespace
{
const FieldParse kGateOpenAndClose[] = {
	{ "OpenByDefault", INI::parseBool, nullptr, (int)offsetof(GateOpenAndCloseBehaviorModuleData, m_openByDefault) },
	{ "ResetTimeInMilliseconds", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(GateOpenAndCloseBehaviorModuleData, m_resetTime) },
	{ "PercentOpenForPathing", INI::parseUnsignedInt, nullptr, (int)offsetof(GateOpenAndCloseBehaviorModuleData, m_percentOpenForPathing) },
	{ "Proxy", INI::parseAsciiString, nullptr, (int)offsetof(GateOpenAndCloseBehaviorModuleData, m_proxy) },
	{ "RepelCollidingUnits", INI::parseBool, nullptr, (int)offsetof(GateOpenAndCloseBehaviorModuleData, m_repelCollidingUnits) },
	{ "GeometryForOpen", INI::parseAsciiStringVectorAppend, nullptr, (int)offsetof(GateOpenAndCloseBehaviorModuleData, m_geometryForOpen) },
	{ "GeometryForClosed", INI::parseAsciiStringVectorAppend, nullptr, (int)offsetof(GateOpenAndCloseBehaviorModuleData, m_geometryForClosed) },
	{ "SoundOpeningGateLoop", OpenContainModuleData::parseAudioEvent, nullptr, (int)offsetof(GateOpenAndCloseBehaviorModuleData, m_soundOpeningLoop) },
	{ "SoundFinishedOpeningGate", OpenContainModuleData::parseAudioEvent, nullptr, (int)offsetof(GateOpenAndCloseBehaviorModuleData, m_soundFinishedOpening) },
	{ "SoundClosingGateLoop", OpenContainModuleData::parseAudioEvent, nullptr, (int)offsetof(GateOpenAndCloseBehaviorModuleData, m_soundClosingLoop) },
	{ "SoundFinishedClosingGate", OpenContainModuleData::parseAudioEvent, nullptr, (int)offsetof(GateOpenAndCloseBehaviorModuleData, m_soundFinishedClosing) },
	{ "TimeBeforePlayingOpenSound", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(GateOpenAndCloseBehaviorModuleData, m_timeBeforeOpenSound) },
	{ "TimeBeforePlayingClosedSound", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(GateOpenAndCloseBehaviorModuleData, m_timeBeforeClosedSound) },
	{ nullptr, nullptr, nullptr, 0 }
};

const FieldParse kAIGateUpdate[] = {
	{ "TriggerWidthX", INI::parseReal, nullptr, (int)offsetof(AIGateUpdateModuleData, m_triggerWidthX) },
	{ "TriggerWidthY", INI::parseReal, nullptr, (int)offsetof(AIGateUpdateModuleData, m_triggerWidthY) },
	{ nullptr, nullptr, nullptr, 0 }
};

int doorOpening()
{
	static const int bit = ModelCondition::indexOf("DOOR_1_OPENING"); // bit 21: Object + 0x10C word 0, 0x200000
	return bit;
}
int doorClosing()
{
	static const int bit = ModelCondition::indexOf("DOOR_1_CLOSING"); // bit 22: 0x400000
	return bit;
}

// the decomp's clearAndSetModelConditionState(clear, set) with single bits (RW 0x89CDDB ..: nothing when the set bit is on and the clear bit off)
void clearAndSet(Object &obj, int clearBit, int setBit)
{
	if (obj.testModelCondition(setBit) && !obj.testModelCondition(clearBit))
	{
		return;
	}
	obj.setModelConditionState(clearBit, false);
	obj.setModelConditionState(setBit, true);
}

// template + 0xB0: the geometry's bounding circle radius (GeometryInfo + 0x10, RW 0xAD2860), as ReplaceSelfUpgrade reads it
float templateBoundingCircle(const ThingTemplate &tt)
{
	PathfindGeometry g;
	ObjectGeometry::fillPathfindGeometry(*tt.getFinalOverride(), g);
	return g.boundingCircleRadius();
}

// RW 0x68BBE0 (inference, as EmotionModules: the AI's pathfinder layer; ground when the object has none)
int layerOf(Object &obj)
{
	return (int)AIWorld::objectLayer(obj);
}

// RW 0x89C33A: not IMMOBILE (template KindOf byte + 0x108 bit 2) and on the ground layer
bool repelsUnit(const Object &unit)
{
	static const int immobile = ObjectTemplateInfoBuilder::kindOfIndex("IMMOBILE");
	return !unit.isKindOf((unsigned)immobile) && layerOf(const_cast<Object &>(unit)) == (int)LAYER_GROUND;
}

template <class Runtime, class Data>
void bind(ModuleFactory &modules, const char *name)
{
	modules.bindTypedData<Data>(name, MODULETYPE_BEHAVIOR);
	modules.bindModuleProc(name, MODULETYPE_BEHAVIOR, [name](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
		const Data *typed = dynamic_cast<const Data *>(data);
		if (!typed)
		{
			throw std::logic_error(std::string(name) + ": the module data is not typed");
		}
		return std::make_unique<Runtime>(thing, typed);
	});
}
} // namespace

void GateOpenAndCloseBehaviorModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kGateOpenAndClose); // RW 0xC07D08
}

void GateProxyBehaviorModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kGateOpenAndClose); // RW 0xC07D08
}

void AIGateUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kAIGateUpdate); // RW 0xC6D0C4
}

// ---- GateOpenAndCloseBehavior -------------------------------------------------------------------------------------------------------
// RW 0x89C04B
GateOpenAndCloseBehavior::GateOpenAndCloseBehavior(Thing *thing, const GateOpenAndCloseBehaviorModuleData *data)
	: UpdateModule(thing, data)
	, m_data(data)
{
	m_state = data->m_openByDefault ? OPEN : CLOSED;
	m_settled = true;
	m_percent = 100.0f;
	m_stateFrame = getObject() ? getObject()->logic().getFrame() : 0;
	m_geometryState = GEOMETRY_NONE;
	m_request = -1;
	m_soundPlayed = false;
	// RW 0x89C0F1: the manager's gate list (+ 0xA74) takes the module (RW 0x8EDA39, no duplicate)
	if (getObject())
	{
		getObject()->logic().skirmishAI().registerGate(*this);
	}
}

// RW 0x8ED772 (the manager's gate list drops the module; RW 0x89BF87 in the destructor). Retail's destructor leaves the sound's handle; here the audio side
// keeps it for the object, so it goes with the module
GateOpenAndCloseBehavior::~GateOpenAndCloseBehavior()
{
	if (getObject())
	{
		stopLoopSound();
		getObject()->logic().skirmishAI().unregisterGate(*this);
	}
}

// RW 0x89C12F: true while the gate's OPEN (passable) geometry is the one in the pathfinder's map, so the AI walks RW 0x8ED6DC / 0x8ED726 only close a gate
// whose geometry is currently passable and restore it after the group's AIs. Opening: the open shapes are active from above PercentOpenForPathing percent;
// open: always; closing: until the percent is above 100 - PercentOpenForPathing; closed: never.
bool GateOpenAndCloseBehavior::openGeometryInPathfindMap() const
{
	switch (m_state)
	{
		case OPENING:
			return m_percent > (float)m_data->m_percentOpenForPathing;
		case OPEN:
			return true;
		case CLOSING:
			return m_percent <= (float)(100u - m_data->m_percentOpenForPathing);
		case CLOSED:
			return false;
		default:
			return false;
	}
}

// RW 0x89C18E: Player::getRelationship(gate object) (RW 0x6ADC43; an object without a controlling player is NEUTRAL)
Relationship GateOpenAndCloseBehavior::relationshipTo(const Player &player) const
{
	const Object *obj = getObject();
	const Player *owner = obj ? obj->getControllingPlayer() : nullptr;
	return owner ? player.getRelationship(owner) : NEUTRAL;
}

GateOpenAndCloseBehavior *GateOpenAndCloseBehavior::findGate(const Object &obj)
{
	if (auto *gate = dynamic_cast<GateOpenAndCloseBehavior *>(obj.findModule("GateOpenAndCloseBehavior"))) // RW 0x6974B1
	{
		return gate;
	}
	return dynamic_cast<GateOpenAndCloseBehavior *>(obj.findModule("GateProxyBehavior")); // RW 0x6974D6
}

// RW 0x89CB19 (DONOR BFME2 0x0049936A)
void GateOpenAndCloseBehavior::onObjectCreated()
{
	if (!getObject())
	{
		return;
	}
	if (getObject()->isEffectivelyDead())
	{
		// RW 0x89CB41 .. 0x89CB5B
		setGeometry(true, true, true);
		getObject()->logic().skirmishAI().unregisterGate(*this);
	}
	if (m_data->m_proxy.empty())
	{
		return;
	}
	GameLogic &logic = getObject()->logic();
	for (Object *cand = logic.getFirstObject(); cand; cand = cand->getNextObject())
	{
		if (cand->getName() == m_data->m_proxy)
		{
			if (auto *other = dynamic_cast<GateOpenAndCloseBehavior *>(cand->findModule("GateProxyBehavior")))
			{
				other->setLinkedObjectID(getObject()->getID()); // RW 0x89CC00
				setLinkedObjectID(cand->getID());               // RW 0x89CC06
			}
			break;
		}
	}
}

// RW 0x89C97A
void GateOpenAndCloseBehavior::open()
{
	if (isSettled() && !isOpen())
	{
		pushOut(); // RW 0x89C759
		setOpenCloseState(OPENING);
		m_settled = false;
		m_percent = 0.0f;
		m_stateFrame = getObject()->logic().getFrame();
	}
}

// RW 0x89C9BA
void GateOpenAndCloseBehavior::close()
{
	if (isSettled() && isOpen())
	{
		pushOut(); // RW 0x89C759
		setOpenCloseState(CLOSING);
		m_settled = false;
		m_percent = 0.0f;
		m_stateFrame = getObject()->logic().getFrame();
	}
}

// RW 0x89BFB5
void GateOpenAndCloseBehavior::toggle()
{
	if (isOpen())
	{
		close();
	}
	else
	{
		open();
	}
}

// RW 0x89BFE0
void GateOpenAndCloseBehavior::changeWantOpenCount(int delta)
{
	if (delta == -1 || delta == 1)
	{
		if (m_request < 0)
		{
			m_request = 0;
		}
		m_request += delta;
	}
}

// RW 0x89C261
void GateOpenAndCloseBehavior::setOpenCloseState(int state)
{
	if (m_state == state)
	{
		return;
	}
	switch (state)
	{
		case OPENING:
			if (!m_data->m_soundOpeningLoop.name.empty())
			{
				m_sounds.push_back("opening");
				startLoopSound(m_data->m_soundOpeningLoop.name); // RW 0x89C2E6
			}
			m_soundPlayed = false;
			break;
		case CLOSING:
			if (!m_data->m_soundClosingLoop.name.empty())
			{
				m_sounds.push_back("closing");
				startLoopSound(m_data->m_soundClosingLoop.name); // RW 0x89C2AF
			}
			m_soundPlayed = false;
			break;
		case OPEN:
		case CLOSED:
			if (!m_soundPlayed)
			{
				playFinishedSound();
			}
			break;
	}
	m_state = state;
}

// the player of an event of an object is the object's controlling player (RW 0x6DB566); the manager's player / allies / enemies filter asks for it
static int owningPlayerIndex(const Object &gate)
{
	const Player *p = gate.getControllingPlayer();
	return p ? p->getPlayerIndex() : -1;
}

// RW 0x89C1A4: the finished sound of the state (opening / open: the opened sound, closing / closed: the closed one); the loop's handle is removed first
void GateOpenAndCloseBehavior::playFinishedSound()
{
	stopLoopSound(); // RW 0x89C1BD
	if ((m_state == OPENING || m_state == OPEN) && !m_data->m_soundFinishedOpening.name.empty())
	{
		m_sounds.push_back("opened");
		AudioApi::playSoundForObject(m_data->m_soundFinishedOpening.name, getObject()->getID(), owningPlayerIndex(*getObject())); // RW 0x89C214
	}
	else if ((m_state == CLOSING || m_state == CLOSED) && !m_data->m_soundFinishedClosing.name.empty())
	{
		m_sounds.push_back("closed");
		AudioApi::playSoundForObject(m_data->m_soundFinishedClosing.name, getObject()->getID(), owningPlayerIndex(*getObject())); // RW 0x89C1DC
	}
	m_soundPlayed = true;
}

// RW 0x89C2B6 .. 0x89C31B: the event of the gate object (RW 0x6DB5B3) goes to TheAudio (vslot 0x64), its handle to + 0x44
void GateOpenAndCloseBehavior::startLoopSound(const std::string &eventName)
{
	AudioApi::postHeldSound(AudioApi::HELD_GATE_LOOP, eventName, getObject()->getID(), getObject()->getID(), owningPlayerIndex(*getObject()));
	m_loopHeld = true;
}

// TheAudio's vslot 0x6C with the handle at + 0x44; retail calls it for the handle 1 of a gate that never moved too, which removes nothing
void GateOpenAndCloseBehavior::stopLoopSound()
{
	if (m_loopHeld)
	{
		AudioApi::stopHeldSound(AudioApi::HELD_GATE_LOOP, getObject()->getID());
		m_loopHeld = false;
	}
}

// RW 0x89C759 (BFME2 0x898FAA, GateOpenAndCloseBehavior.cpp): see GateModules.h
void GateOpenAndCloseBehavior::pushOut()
{
	Object *us = getObject();
	if (!us)
	{
		return;
	}
	GameLogic &logic = us->logic();
	const float radius = templateBoundingCircle(*us->getTemplate()); // template + 0xB0
	PathfindGeometry cylinder; // RW 0x450429(CYLINDER, not small, 30, radius, radius)
	cylinder.type = PATHFIND_GEOMETRY_CYLINDER;
	cylinder.isSmall = false;
	cylinder.height = 30.0f; // RW 0xBDAE54
	cylinder.majorRadius = radius;
	cylinder.minorRadius = radius;
	// RW 0x89C7C5: fld circle (+0x10); fmul double 0.66 (RW 0xBDE9C8); fstp dword
	const float offset = SimMath::fstpDword(SimMath::pc24MulW((double)cylinder.boundingCircleRadius(), 0.66));
	const float angle = us->getOrientation();
	const float dirX = SimMath::cosDet(angle); // RW 0x70BA23 -> 0x70B9E0
	const float dirY = SimMath::sinDet(angle);
	Coord3D pos = *us->getPosition();
	pos.x = SimMath::addf32(pos.x, SimMath::mulf32(dirX, offset)); // mulss / addss; z stays
	pos.y = SimMath::addf32(pos.y, SimMath::mulf32(dirY, offset));
	const float range = SimMath::mulf32(cylinder.boundingSphereRadius(), 1.1f); // + 0x14, mulss RW 0xBE4398

	static const int inert = ObjectTemplateInfoBuilder::kindOfIndex("INERT");                             // 0x59
	static const int baseFoundation = ObjectTemplateInfoBuilder::kindOfIndex("BASE_FOUNDATION");          // 0x68
	static const int walkOnTopOfWall = ObjectTemplateInfoBuilder::kindOfIndex("WALK_ON_TOP_OF_WALL");     // 0x3C
	static const int immobile = ObjectTemplateInfoBuilder::kindOfIndex("IMMOBILE");                       // 2
	static const int hordeMember = ObjectTemplateInfoBuilder::objectStatusIndex("HORDE_MEMBER");          // 0x26
	ObjectGeometry::Shape shape;
	shape.type = ObjectGeometry::SHAPE_CYLINDER;
	shape.height = cylinder.height;
	shape.majorRadius = radius;
	shape.minorRadius = radius;
	const std::vector<ObjectGeometry::Shape> shapes = { shape };
	PartitionFilterFn alive([](Object &o) { return !o.isDestroyed(); });                  // RW 0x660E71
	PartitionFilterFn hasAI([](Object &o) { return o.getAIUpdateInterface() != nullptr; }); // RW 0x660E5F
	PartitionFilterFn kinds([](Object &o) {                                                 // RW 0x445139
		return !o.isKindOf((unsigned)inert) && !o.isKindOf((unsigned)baseFoundation) && !o.isKindOf((unsigned)walkOnTopOfWall) && !o.isKindOf((unsigned)immobile);
	});
	PartitionFilterFn status([](Object &o) { return !o.testStatus((unsigned)hordeMember); }); // RW 0x76A28D
	PartitionFilterFn wouldCollide([&](Object &o) { // RW 0x67C5F3 (vtable RW 0xC112C8 -> 0x66139C): the overlap equals the filter's flag (true)
		return NotifyCrushModules::geometriesOverlap(shapes, pos, angle, o.geometryShapes(), *o.getPosition(), o.getOrientation());
	});
	const PartitionHits hits = logic.partition().iterateObjectsInRange(pos, range, FROM_BOUNDINGSPHERE_3D, { &alive, &hasAI, &kinds, &status, &wouldCollide }, ITER_FASTEST);
	for (const PartitionHit &h : hits)
	{
		moveAway(*h.object);
	}
}

// RW 0x89C5A2: a unit with an AI not already moving away from the gate (RW 0x662B80) is asked to (RW 0x66C66E, CMD_FROM_AI)
bool GateOpenAndCloseBehavior::moveAway(Object &unit)
{
	Object *us = getObject();
	AIUpdateInterface *ai = unit.getAIUpdateInterface();
	if (!us || !ai || ai->isMovingAwayFrom(us->getID()))
	{
		return false;
	}
	ai->aiMoveAwayFromUnit(us, *us->getPosition(), CMD_FROM_AI);
	++m_pushOutRequests;
	return true;
}

// RW 0x89C6F5
void GateOpenAndCloseBehavior::onCollide(Object *other, const Coord3D *, const Coord3D *)
{
	if (!other || !m_data->m_repelCollidingUnits || m_geometryState != GEOMETRY_CLOSED || !repelsUnit(*other))
	{
		return;
	}
	const ObjectID us = getObject()->getID();
	if (AIUpdateInterface *ai = other->getAIUpdateInterface())
	{
		const AIStateMachine *machine = ai->stateMachineOrNull();
		if ((machine && machine->goalObjectID() == us) || ai->currentVictimId() == us) // RW 0x8DBACE / 0x668303
		{
			return;
		}
	}
	moveAway(*other); // the float argument (RW 0xC669AC) is unused
}

// RW 0x89C35E
bool GateOpenAndCloseBehavior::wouldLikeToCollideWith(const Object &other) const
{
	return m_geometryState == GEOMETRY_CLOSED && repelsUnit(other);
}

// RW 0x89CA84 (open geometry) / RW 0x89C9FA (closed geometry). `scan`: the push-out scan RW 0x89C759 runs first
void GateOpenAndCloseBehavior::setGeometry(bool openGeometry, bool scan, bool force)
{
	const int wanted = openGeometry ? GEOMETRY_OPEN : GEOMETRY_CLOSED;
	// RW 0x89C9FA (closed) always returns for its state; RW 0x89CA84 (open) only when its first argument is 0
	if (m_geometryState == wanted && (!openGeometry || !force))
	{
		return;
	}
	if (scan)
	{
		pushOut();
	}
	Object *obj = getObject();
	AIWorld *ai = obj->logic().aiWorld();
	if (ai)
	{
		ai->removeObjectFromPathfindMapKeepGateFlag(*obj); // RW 0x6E861E (lane WALLFOOT-1: the keeping removal, the box's bit 17 stays)
	}
	m_geometryState = wanted;
	for (const std::string &n : m_data->m_geometryForOpen)
	{
		obj->setGeometryActive(n, openGeometry); // RW 0xAD3520
	}
	for (const std::string &n : m_data->m_geometryForClosed)
	{
		obj->setGeometryActive(n, !openGeometry);
	}
	obj->geometryChanged(true); // RW 0x68B244(1) (closed RW 0x89CA6A, the open twin in RW 0x89CA84) (shroud and partition dirty, pathfinder map out / in; lane MODCOMPAT-MOD1)
	if (ai)
	{
		ai->addObjectToPathfindMap(*obj); // RW 0x6E85E9 (after the refresh, as retail: a second insert)
	}
}

// RW 0x89CE0F .. 0x89CE33: (frame - state frame) / reset time * 100 at the x87's PC24 precision (fild of the signed elapsed frames, fild of the unsigned reset
// time with the 2^32 correction, fdivp, fmul 100.0f RW 0xBD88D8, fst dword)
float GateOpenAndCloseBehavior::elapsedPercent() const
{
	// the state frame is a past frame (set by open / close / the constructor), so the signed fild of the difference equals its unsigned value
	const UnsignedInt elapsed = getObject()->logic().getFrame() - m_stateFrame;
	const double q = SimMath::pc24DivW(SimMath::fildU32(elapsed), SimMath::fildU32(m_data->m_resetTime));
	return SimMath::fstpDword(SimMath::pc24MulW(q, 100.0));
}

// RW 0x89CC29
UpdateSleepTime GateOpenAndCloseBehavior::update()
{
	Object *obj = getObject();
	if (!obj)
	{
		return UPDATE_SLEEP_NONE;
	}
	if (obj->isUnderConstruction()) // status 2
	{
		m_settled = false;
	}
	if (obj->isEffectivelyDead())
	{
		// RW 0x89CC6B .. 0x89CD59: a non-open gate becomes opening at 100 %, the geometry opens inline with the "already open" early-out (the force 0
		// call; the object-created open call RW 0x89CB4A with force 1 is not this path), and the module leaves the manager's gate list
		if (m_state != OPEN)
		{
			m_state = OPENING;
			m_percent = 100.0f;
		}
		setGeometry(true, true, false);
		stopLoopSound(); // RW 0x89CD3F .. 0x89CD4A
		obj->logic().skirmishAI().unregisterGate(*this); // RW 0x89CD4D .. 0x89CD59 -> 0x8ED772
		m_settled = false;
		return UPDATE_SLEEP_NONE;
	}
	if (m_request >= 0 && isSettled() && isOpen() != (m_request > 0))
	{
		toggle();
		if (m_request == 0)
		{
			m_request = -1;
		}
	}
	const UnsignedInt elapsed = obj->logic().getFrame() - m_stateFrame;
	switch (m_state)
	{
		case CLOSED:
			m_percent = 100.0f;
			m_settled = true;
			clearAndSet(*obj, doorOpening(), doorClosing());
			setGeometry(false, true);
			break;
		case CLOSING:
		{
			m_percent = elapsedPercent();
			if (!(m_percent < 100.0f)) // RW 0x89CE3E: fcompi, jb skips
			{
				setOpenCloseState(CLOSED);
			}
			if (m_percent > (float)SimMath::fstpDword(SimMath::fildU32(100u - m_data->m_percentOpenForPathing)))
			{
				setGeometry(false, true);
			}
			const unsigned soundTime = m_data->m_timeBeforeClosedSound == 0xFFFFFFFFu ? m_data->m_resetTime : m_data->m_timeBeforeClosedSound; // RW 0x89BED1
			if (elapsed > soundTime && !m_soundPlayed)
			{
				playFinishedSound();
			}
			m_settled = false;
			clearAndSet(*obj, doorOpening(), doorClosing());
			break;
		}
		case OPEN:
			m_percent = 100.0f;
			m_settled = true;
			clearAndSet(*obj, doorClosing(), doorOpening());
			setGeometry(true, true);
			break;
		case OPENING:
		{
			m_percent = elapsedPercent();
			if (!(m_percent < 100.0f))
			{
				setOpenCloseState(OPEN);
			}
			if (m_percent > (float)SimMath::fstpDword(SimMath::fildU32(m_data->m_percentOpenForPathing)))
			{
				setGeometry(true, true);
			}
			const unsigned soundTime = m_data->m_timeBeforeOpenSound == 0xFFFFFFFFu ? m_data->m_resetTime : m_data->m_timeBeforeOpenSound; // RW 0x89BEC2
			if (elapsed > soundTime && !m_soundPlayed)
			{
				playFinishedSound();
			}
			m_settled = false;
			clearAndSet(*obj, doorClosing(), doorOpening());
			break;
		}
	}
	if (obj->isUnderConstruction())
	{
		m_settled = false;
	}
	return UPDATE_SLEEP_NONE;
}

void GateOpenAndCloseBehavior::crc(StateHasher &hasher) const
{
	UpdateModule::crc(hasher);
	hasher.addU32((std::uint32_t)m_state);
	hasher.addU32((std::uint32_t)m_geometryState);
	hasher.addBool(m_settled);
	hasher.addFloat(m_percent);
	hasher.addU32(m_stateFrame);
	hasher.addU32((std::uint32_t)m_request);
	hasher.addBool(m_soundPlayed);
	hasher.addU32((std::uint32_t)m_linkedObjectId); // Local 33: the proxy link is logic state
}

// ---- GateProxyBehavior --------------------------------------------------------------------------------------------------------------
// RW 0x64DFA5 (DONOR BFME2 0x0024E2CC)
GateProxyBehavior::GateProxyBehavior(Thing *thing, const GateProxyBehaviorModuleData *data)
	: GateOpenAndCloseBehavior(thing, data)
{
}

// RW 0x656693 (DONOR BFME2 0x00256996)
bool GateProxyBehavior::resolveTarget() const
{
	if (m_linkedObjectId == 0 || !getObject())
	{
		m_targetGate = nullptr;
		return false;
	}
	Object *obj = getObject()->logic().findObjectByID(m_linkedObjectId);
	if (!obj)
	{
		m_targetGate = nullptr;
		return false;
	}
	m_targetGate = dynamic_cast<GateOpenAndCloseBehavior *>(obj->findModule("GateOpenAndCloseBehavior"));
	return m_targetGate != nullptr;
}

bool GateProxyBehavior::isOpen() const // slot 6 (RW 0x656747)
{
	return resolveTarget() ? m_targetGate->isOpen() : false;
}

bool GateProxyBehavior::isSettled() const // slot 10 (RW 0x656760)
{
	return resolveTarget() ? m_targetGate->isSettled() : false;
}

void GateProxyBehavior::open() // slot 7 (RW 0x65667C)
{
	if (resolveTarget())
	{
		m_targetGate->open();
	}
}

void GateProxyBehavior::close() // slot 8 (RW 0x656719)
{
	if (resolveTarget())
	{
		m_targetGate->close();
	}
}

void GateProxyBehavior::toggle() // slot 9 (RW 0x656730)
{
	if (resolveTarget())
	{
		m_targetGate->toggle();
	}
}

GateOpenAndCloseBehavior::State GateProxyBehavior::state() const
{
	return resolveTarget() ? m_targetGate->state() : CLOSED;
}

GateOpenAndCloseBehavior::GeometryState GateProxyBehavior::geometryState() const
{
	return resolveTarget() ? m_targetGate->geometryState() : GEOMETRY_NONE;
}

float GateProxyBehavior::percent() const // slots 11 / 12 (RW 0x656779 / 0x6567A1)
{
	return resolveTarget() ? m_targetGate->percent() : 0.0f;
}

UpdateSleepTime GateProxyBehavior::update() // RW 0x64DF74
{
	return UPDATE_SLEEP_FOREVER;
}

void GateProxyBehavior::crc(StateHasher &hasher) const
{
	UpdateModule::crc(hasher);
	hasher.addU32((std::uint32_t)m_linkedObjectId);
}

// ---- AIGateUpdate ------------------------------------------------------------------------------------------------------------------------
AIGateUpdate::AIGateUpdate(Thing *thing, const AIGateUpdateModuleData *data)
	: UpdateModule(thing, data)
	, m_data(data)
{
}

// RW 0x008B490F (~AIGateUpdate), RW 0x008B4A33 (scalar deleting dtor), RW 0x006E4A7F (PolygonTrigger::getPolygonTriggerByID):
// when the gate is destroyed, remove its runtime polygon trigger from the global list (RW 0x6E4ABE) and clear every object's trigger entries (RW 0x6263AF).
AIGateUpdate::~AIGateUpdate()
{
	if (m_trigger >= 0)
	{
		if (Object *obj = getObject())
		{
			obj->logic().scriptEngine().removePolygonTrigger(m_trigger);
		}
		m_trigger = -1;
	}
}

// RW 0x8B4BB7 (the corners RW 0x8B4B31). lane CASTLEAREA-1: savedIndex >= 0 is a snapshot load's (the trigger goes back at the index it had)
void AIGateUpdate::loadTrigger(int savedIndex)
{
	const float zero = 0.0f;
	if (m_data->m_triggerWidthX > zero && m_data->m_triggerWidthY > zero)
	{
		Object *obj = getObject();
		const float hx = SimMath::mulf32(m_data->m_triggerWidthX, 0.5f); // RW 0xBD869C
		const float hy = SimMath::mulf32(m_data->m_triggerWidthY, 0.5f);
		const float angle = obj->getOrientation();
		const float s = SimMath::sinf32(angle);
		const float c = SimMath::cosf32(angle);
		const Coord3D &pos = *obj->getPosition();
		TriggerArea area;
		static int s_counter = 0; // RW 0xA03D80 (a process-wide counter in retail: the name only, not the logic)
		area.name = "AIGateUpdateTrigger_" + std::to_string(s_counter++);
		const float corners[4][2] = { { hx, hy }, { hx, -hy }, { -hx, -hy }, { -hx, hy } };
		for (const auto &k : corners)
		{
			Point2F p;
			p.x = SimMath::addf32(pos.x, SimMath::subf32(SimMath::mulf32(c, k[0]), SimMath::mulf32(s, k[1])));
			p.y = SimMath::addf32(pos.y, SimMath::addf32(SimMath::mulf32(c, k[1]), SimMath::mulf32(s, k[0])));
			area.points.push_back(p);
		}
		GameLogic &logic = obj->logic();
		const ObjectID gateId = obj->getID();
		auto callback = [&logic, gateId](Object &other, bool entered) {
			Object *gate = logic.findObjectByID(gateId);
			AIGateUpdate *u = gate ? dynamic_cast<AIGateUpdate *>(gate->findModule("AIGateUpdate")) : nullptr;
			if (u)
			{
				u->onTrigger(other, entered);
			}
		};
		if (savedIndex >= 0)
		{
			logic.scriptEngine().addPolygonTriggerAt(savedIndex, area, callback);
		}
		else
		{
			m_trigger = logic.scriptEngine().addPolygonTrigger(area, callback);
		}
	}
	else if (savedIndex >= 0)
	{
		throw XferException("the snapshot's AI gate " + std::to_string(getObject()->getID()) + " has a trigger, its data makes none");
	}
	m_loaded = true;
}

// RW 0x8B4AF4: the gate's relationship to the object: ALLIES counts +0x28, ENEMIES +0x2C
void AIGateUpdate::onTrigger(Object &obj, bool entered)
{
	const Relationship r = getObject()->getRelationship(obj);
	const int d = entered ? 1 : -1;
	if (r == ALLIES)
	{
		m_allies += d;
	}
	else if (r == ENEMIES)
	{
		m_enemies += d;
	}
}

// RW 0x8B4D34 / BFME2 0x8B0C27
UpdateSleepTime AIGateUpdate::update()
{
	Object *obj = getObject();
	GateOpenAndCloseBehavior *gate = obj ? GateOpenAndCloseBehavior::findGate(*obj) : nullptr; // RW 0x008B4A4F (getGateInterface) -> RW 0x89BEE0
	if (!m_enabled)
	{
		const Player *owner = obj ? obj->getControllingPlayer() : nullptr;
		m_enabled = owner && obj->logic().skirmishAI().findAI(owner->getPlayerIndex()) != nullptr && gate != nullptr; // RW 0x6A950B
		if (!m_enabled)
		{
			return UPDATE_SLEEP_FOREVER;
		}
	}
	if (!m_loaded)
	{
		loadTrigger();
	}
	if (gate && gate->isSettled())
	{
		if (gate->isOpen())
		{
			// RW 0x8B4DA6: no ally inside; BFME2 1.06 wants an enemy inside as well (BFME2 0x8B0C9E)
			if (m_allies == 0 && (m_enemies > 0 || StructureEditionRules::aiGateClosesWithoutEnemy(obj->logic().edition())))
			{
				gate->close();
			}
		}
		else if (m_allies > 0)
		{
			gate->open();
		}
	}
	return UPDATE_SLEEP_NONE;
}

void AIGateUpdate::crc(StateHasher &hasher) const
{
	UpdateModule::crc(hasher);
	hasher.addU32((std::uint32_t)m_trigger);
	hasher.addU32((std::uint32_t)m_allies);
	hasher.addU32((std::uint32_t)m_enemies);
	hasher.addBool(m_loaded);
	hasher.addBool(m_enabled);
}

// ---- registration, messages ----------------------------------------------------------------------------------------------------------
void GateModules::registerAll(ModuleFactory &modules)
{
	bind<GateOpenAndCloseBehavior, GateOpenAndCloseBehaviorModuleData>(modules, "GateOpenAndCloseBehavior");
	bind<GateProxyBehavior, GateProxyBehaviorModuleData>(modules, "GateProxyBehavior");
	// RW 0x008B4983 (getModuleName -> "AIGateUpdate"), RW 0x008B4989 (getModuleNameKey)
	bind<AIGateUpdate, AIGateUpdateModuleData>(modules, "AIGateUpdate");
}

void GateModules::registerHandlers(GameLogicDispatch &dispatch)
{
	// RW 0x77BF7B / 0x77C037: argument 0's object, its gate; no owner test
	for (const int type : { (int)MSG_OPEN_GATE, (int)MSG_CLOSE_GATE })
	{
		dispatch.registerHandler(type, "HUD-5", [type](GameLogic &logic, const GameMessage &m) {
			const GameMessageArgument *a = m.getArgument(0);
			Object *obj = a && a->type == ARGUMENTDATATYPE_OBJECTID ? logic.findObjectByID(a->objectID) : nullptr;
			GateOpenAndCloseBehavior *gate = obj ? GateOpenAndCloseBehavior::findGate(*obj) : nullptr;
			if (!gate)
			{
				return true;
			}
			if (type == MSG_OPEN_GATE)
			{
				if (!gate->isOpen() && gate->isSettled())
				{
					gate->open();
				}
			}
			else if (gate->isOpen() && gate->isSettled())
			{
				gate->close();
			}
			return true;
		});
	}
}

std::vector<std::string> GateModules::acceptanceStops()
{
	return {
		"[S-1940] gates (HUD-5): GateOpenAndCloseBehavior's states, timing, model conditions and open / closed geometry (RW 0x89CC29), MSG_OPEN_GATE / MSG_CLOSE_GATE "
		"(RW 0x77BF7B / 0x77C037), the gate buttons (RW 0x9410D7 / 0x9436E9), AIGateUpdate (RW 0x8B4D34), the push-out scan of the units in the gate's way "
		"(RW 0x89C759, lane GATEPUSH-1) and the skirmish AI's gate list (TheSkirmishAIManager + 0xA74, RW 0x89C04B / 0x8ED6DC / 0x8ED726 / 0x89C12F / 0x89C18E) run; "
		"the collide interface's repel (RW 0x89C6F5, RepelCollidingUnits) gets its contacts from the collision manager (Enhanced mode: from the gates' own "
		"contact pass, AIWorld::processGateContacts, lane GATECOLLIDE-1; the units' pass pairs AI units only, S-581); not ported: the object interface call RW 0x68C3E6 at the start of the "
		"update and the AI notification RW 0x68BE59(9); the pathfinder's gate-flag keeping removal (RW 0x6E861E) runs since lane WALLFOOT-1 and "
		"FakePathfindPortalBehaviour since lane WALL-2 (PortalModules.h)",
		"[S-1941] GateProxyBehavior and the Proxy link of GateOpenAndCloseBehavior (onObjectCreated RW 0x89CB19, Orthanc) are ported (Local 33: retail fallback and proxy forwarding run)",
	};
}

// ---- lane SAVE-4b: the snapshots (OpenBFME native, S-4190; retail's AIGateUpdate::xfer RW 0x8B4A69 (1, 2) holds two more ints) ----------------------
void GateOpenAndCloseBehavior::xfer(Xfer &x)
{
	// Local 33: version 2 adds the proxy link (+0x24); version 1 had none
	XferVersion version{ 1, 2 };
	x.xferVersion(version);
	xferUpdateModule(x);
	SnapshotXfer::enumIn(x, m_state, OPENING, CLOSED, "a gate's state");
	SnapshotXfer::enumIn(x, m_geometryState, GEOMETRY_NONE, GEOMETRY_OPEN, "a gate's geometry state");
	x.xferBool(&m_settled);
	x.xferReal(&m_percent);
	x.xferUnsignedInt(&m_stateFrame);
	x.xferInt(&m_request); // -1: no request, else the count of open requests
	if (m_request < -1)
	{
		throw XferException("a gate's open request count " + std::to_string(m_request) + " is below -1");
	}
	x.xferBool(&m_soundPlayed);
	SnapshotXfer::strings(x, m_sounds);
	if (version.current >= 2)
	{
		x.xferObjectID(&m_linkedObjectId);
	}
	else if (x.isLoading())
	{
		m_linkedObjectId = 0;
	}
}

// OpenBFME version 2: the UpdateModule block and the link (+0x24). Version 1 is the block of the unported shell that saves from before LOCAL-33
// hold (UnportedUpdateModule::xfer: the UpdateModule block and the shell's call count): the count is read and dropped, and the proxy loads
// unlinked, as it was in such a game.
void GateProxyBehavior::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	xferUpdateModule(x);
	if (v.current < 2)
	{
		std::uint32_t legacyCalls = 0;
		x.xferUnsignedInt(&legacyCalls);
		m_linkedObjectId = 0;
		m_targetGate = nullptr;
		return;
	}
	x.xferObjectID(&m_linkedObjectId);
	m_targetGate = nullptr; // resolved again from the id (RW 0x656693 looks it up at every call)
}

// RW 0x008B4A69 (AIGateUpdate::xfer, retail version 1..2; OpenBFME native layout S-4190)
void AIGateUpdate::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	xferUpdateModule(x);
	x.xferInt(&m_trigger);
	SnapshotXfer::checkRange(m_trigger, -1, 0x7FFFFFFF, "an AI gate's trigger"); // -1: none; else the script engine's polygon trigger (SAVE-4d)
	x.xferInt(&m_allies);
	x.xferInt(&m_enemies);
	x.xferBool(&m_loaded);
	x.xferBool(&m_enabled);
	if (x.isLoading() && m_loaded && m_trigger >= 0)
	{
		loadTrigger(m_trigger); // lane CASTLEAREA-1: the trigger back in the script engine's list (the transform is loaded before the modules)
	}
}
