// OpenBFME. GPL-3.0.
//
// Lane HUD-5 (the owner's report: clicking a gate on Helm's Deep does not open it): GateOpenAndCloseBehavior, AIGateUpdate, the gate messages
// MSG_OPEN_GATE / MSG_CLOSE_GATE and the gate command buttons.
//
// TARGET FACTS (RotWK game.dat, caveat S-001; BFME2 decomp map: the module's functions are tier A / B with byte-matched C++ in
// Code/GameEngine/Source/GameLogic/Object/Behavior/GateOpenAndCloseBehavior*.cpp, read as the donor; RotWK's offsets and edits taken from the disassembly):
//   * the module data (constructor BFME2 0x898E2E, field table RW 0xC07D08): OpenByDefault (parseBool, +8, false), ResetTimeInMilliseconds
//     (parseDurationUnsignedInt, +0xC, 50 frames), PercentOpenForPathing (parseUnsignedInt RW 0x42ECB2, +0x10, 50), Proxy (parseAsciiString, +0x14),
//     RepelCollidingUnits (parseBool, +0x18, true: RotWK's constructor RW 0x89C5DD stores 1, as BFME2's 0x898E2E), GeometryForOpen / GeometryForClosed (parseAsciiStringVectorAppend RW 0x42E59E, +0x2C / +0x38, the
//     constructor's {"OpenLeft", "OpenRight"} / {"Closed"}), the sounds SoundOpeningGateLoop / SoundFinishedOpeningGate / SoundClosingGateLoop /
//     SoundFinishedClosingGate (RW 0x73B217, +0x1C .. +0x28), TimeBeforePlayingOpenSound / TimeBeforePlayingClosedSound (parseDurationUnsignedInt, +0x44 /
//     +0x48, -1 = the reset time);
//   * the module (constructor RW 0x89C04B): the state (+0x28) starts open (1) with OpenByDefault, else closed (3); settled (+0x30) true; percent 100; the
//     state frame now; the geometry state (+0x2C) 0, the want-open request (+0x40) -1. States: 0 opening, 1 open, 2 closing, 3 closed;
//   * the primary interface (vtable RW 0xC668E0, a collide interface: slot 0 onCollide RW 0x89C6F5, slot 1 wouldLikeToCollideWith RW 0x89C35E): slot 6 isOpen (state == 1, RW 0x8DC9AB), slot 7 open (RW 0x89C97A: when settled and not open: the push-out
//     scan, state 0, unsettled, percent 0, the state frame now), slot 8 close (RW 0x89C9BA: the same when settled and open, state 2), slot 9 toggle
//     (RW 0x89BFB5), slot 10 settled (RW 0x86277F: + 0x30); changeWantOpenCount (RW 0x89BFE0: +-1 only; a request below 0 starts from 0);
//   * the update (RW 0x89CC29, every frame): under construction (status 2): unsettled. Dead: a non-open gate becomes opening at 100 %, the OPEN geometry, its
//     sound removed, the gate list entry dropped, unsettled, done. A request >= 0 toggles a settled gate whose isOpen differs from (request > 0) (a request of
//     0 then becomes -1). Then by state: closed (3): 100 %, settled, model condition DOOR_1_CLOSING on / DOOR_1_OPENING off, the CLOSED geometry; closing (2):
//     percent = elapsed frames / reset time * 100 (x87 PC24), at >= 100 the state becomes closed, above 100 - PercentOpenForPathing the CLOSED geometry, the
//     finished sound once elapsed > TimeBeforePlayingClosedSound, unsettled, DOOR_1_CLOSING on; open (1): 100 %, settled, DOOR_1_OPENING on / DOOR_1_CLOSING
//     off, the OPEN geometry; opening (0): the percent, at >= 100 open, above PercentOpenForPathing the OPEN geometry, the open sound after
//     TimeBeforePlayingOpenSound, unsettled, DOOR_1_OPENING on. Under construction again at the end: unsettled.
//   * the push-out scan (RW 0x89C759, BFME2 0x898FAA tier A, GateOpenAndCloseBehavior.cpp): a GeometryInfo (RW 0x450429: CYLINDER, not small, height 30,
//     both radii the template's bounding circle radius, template + 0xB0); its centre the gate's position moved along the gate's unit direction (RW 0x70BA23: cos /
//     sin of the angle) by offset = circle (+0x10) * 0.66 (double RW 0xBDE9C8, x87 fmul, fstp dword; the direction products and sums SSE floats; z unchanged);
//     ThePartitionManager's range query (RW 0xA39340) around it, radius sphere (+0x14) * 1.1f (RW 0xBE4398, mulss), distance type 3 (FROM_BOUNDINGSPHERE_3D),
//     order 0, the filter chain in order: not DESTROYED (+0x458 bit 0, vtable RW 0xC10E20 -> 0x660E71), has an AI (+0x260, RW 0xC2E65C -> 0x660E5F), KindOf none of INERT / BASE_FOUNDATION /
//     WALK_ON_TOP_OF_WALL / IMMOBILE (0x59 / 0x68 / 0x3C / 2, RW 0x46E771 -> 0x445139), status not HORDE_MEMBER (0x26, RW 0x6267C7 -> 0x76A28D), and the
//     would-collide filter (ctor RW 0x67C5F3, vtable RW 0xC112C8 -> allow RW 0x66139C = BFME2 0x661603: the cylinder at the gate's angle overlaps the object's
//     geometry, wanted true). Each hit (RW 0x89C5A2): with an AI that is not already moving away from the gate (RW 0x662B80), aiMoveAwayFromUnit(gate, the
//     gate's position, CMD_FROM_AI) (RW 0x66C66E);
//   * the collide interface: onCollide (RW 0x89C6F5): with RepelCollidingUnits, the CLOSED geometry (+0x2C == 1) and RW 0x89C33A(other) (not IMMOBILE, template
//     KindOf byte + 0x108 bit 2, and on the ground layer, RW 0x68BBE0 == 1), unless other's AI goal object (AI + 0x30 machine, RW 0x8DBACE) or current victim
//     (RW 0x668303) is the gate: the hit's move-away (RW 0x89C5A2). wouldLikeToCollideWith (RW 0x89C35E): the CLOSED geometry and RW 0x89C33A(other);
//   * the geometry (RW 0x89C9FA closed / RW 0x89CA84 open): when it changes, the push-out scan, the object leaves the pathfinder's map (RW 0x6E861E), its
//     shapes named in GeometryForOpen go active (open) or inactive (closed) and those in GeometryForClosed the other way (GeometryInfo::setActive RW 0xAD3520),
//     the object's geometry refresh RW 0x68B244(1) runs (Object::geometryChanged: shroud and partition dirty, out of and into the pathfinder's map; lane
//     MODCOMPAT-MOD1) and it enters the map again (RW 0x6E85E9);
//   * MSG_OPEN_GATE (1079) / MSG_CLOSE_GATE (1081) (dispatcher RW 0x779A3D, cases RW 0x77BF7B / 0x77C037): argument 0's object; its GateOpenAndCloseBehavior,
//     else its GateProxyBehavior; open when not open and settled / close when open and settled. No owner test;
//   * the buttons (processCommandUI RW 0x9410D7): TOGGLE_GATE on the context object with a settled gate: MSG_CLOSE_GATE when open, else MSG_OPEN_GATE, the
//     object id as the argument (RW 0x94152F); OPEN_GATE / CLOSE_GATE send their message (RW 0x9410AB). Availability (RW 0x9436E9): restricted (0) under
//     construction, dead, without a gate module or unsettled; TOGGLE_GATE active (2); OPEN_GATE active when not open, CLOSE_GATE active when open;
//   * AIGateUpdate (update RW 0x8B4D34, an edited BFME2 0x8B0C27): only while the gate's controlling player has a skirmish AI (TheSkirmishAIManager's AI
//     groups, RW 0x6A950B) and the gate has a GateOpenAndCloseBehavior (RW 0x89BEE0): once, a polygon trigger "AIGateUpdateTrigger_%d" (RW 0x8B4BB7) of the
//     box TriggerWidthX x TriggerWidthY (parseReal, +8 / +0xC; none when either is not > 0) around the gate, turned by its angle (RW 0x8B4B31: x' = pos.x +
//     (c x - s y), y' = pos.y + (c y + s x), CRT sin / cos), corners (hx, hy), (hx, -hy), (-hx, -hy), (-hx, hy); its callback (RW 0x8B4AF4) counts the objects
//     entering / leaving it by the gate's relationship to them: allies (+0x28), enemies (+0x2C). Each update with a settled gate: an open gate with no ally
//     inside closes (RotWK dropped BFME2's "and an enemy inside"), a closed gate with an ally inside opens.
//   * the skirmish AI's gate list (TheSkirmishAIManager + 0xA74, RW 0x8ED6DC / 0x8ED726): the gate module registers itself in the manager's vector at
//     construction (RW 0x89C04B -> 0x8EDA39, a duplicate is not appended) and removes itself at destruction (RW 0x8ED772) and when its update's dead path
//     runs (RW 0x89CD4D .. 0x89CD59). Each AI group update, before its AIs run, walks the list (RW 0x8ED6DC): a gate whose OPEN (passable) geometry is the
//     one in the pathfinder's map (RW 0x89C12F: opening above PercentOpenForPathing, open always, closing until above 100 - PercentOpenForPathing, closed
//     never) and whose owner is the AI player's ENEMY (RW 0x89C18E -> Player::getRelationship, 0) gets the CLOSED geometry (RW 0x89C9FA(0)); after the AIs
//     (and the group's tasks) it walks it again (RW 0x8ED726) and gives those gates the OPEN geometry (RW 0x89CA84(1, 0), forced: it re-runs even when the
//     geometry is already open). Both walks change the geometry only through setGeometry, so they take lane WALLFOOT-1's keeping removal (RW 0x6E861E).
//     Both walks end with the pathfinder's portal refresh RW 0x6E85B0.
// INFERENCE / NOT PORTED (stop S-1940): the repel (RW 0x89C6F5) runs when the collision manager hands the gate a contact; Enhanced mode's units' pass pairs AI
// units only (S-581), so there the gates get their own contact pass (lane GATECOLLIDE-1, AIWorld::processGateContacts: RotWK's collision manager holds the gate,
// RW 0x68E31F, and pairs it with any registered non-IMMOBILE object whose shapes overlap its active ones, RW 0xB6D730 / 0xAD2CE0 / 0xB6D060; INFERENCE: the port's pass takes the objects with an AI only, S-780); the layer of RW 0x68BBE0 is the pathfinder adapter's (ground without one, as EmotionModules); GateProxyBehavior and the Proxy link (onObjectCreated RW 0x89CB19), the
// object interface call RW 0x68C3E6 -> vslot 2 at the start of the update and the AI notification RW 0x68BE59(9) are not ported (FakePathfindPortalBehaviour: lane
// WALL-2, PortalModules.h). Lane WALLFOOT-1: the pathfinder's "keeping gate flags" removal (RW 0x6E861E) runs at each geometry change: the previous geometry's box
// cells keep bit 17 (CanPathThroughGates) until a plain removal. RW 0x6E85B0 (the AI gate walk's pathfinder portal refresh) has nothing to do here because
// add / removeObjectFromPathfindMap apply at once.

#pragma once

#include "Common/INI.h"
#include "GameLogic/Module/CollideModule.h"
#include "GameLogic/Module/OpenContain.h"
#include "GameLogic/Module/UpdateModule.h"

#include <string>
#include <vector>

class GameLogicDispatch;
class ModuleFactory;
class MultiIniFieldParse;
class Object;
class Player;

class GateOpenAndCloseBehaviorModuleData : public ModuleData
{
public:
	bool m_openByDefault = false;                 ///< +8
	unsigned m_resetTime = 50;                    ///< +0xC (frames)
	unsigned m_percentOpenForPathing = 50;        ///< +0x10
	std::string m_proxy;                          ///< +0x14
	bool m_repelCollidingUnits = true;            ///< +0x18
	StoreReference m_soundOpeningLoop, m_soundFinishedOpening, m_soundClosingLoop, m_soundFinishedClosing; ///< +0x1C .. +0x28
	std::vector<std::string> m_geometryForOpen{ "OpenLeft", "OpenRight" }; ///< +0x2C
	std::vector<std::string> m_geometryForClosed{ "Closed" };             ///< +0x38
	unsigned m_timeBeforeOpenSound = 0xFFFFFFFFu;  ///< +0x44 (-1: the reset time)
	unsigned m_timeBeforeClosedSound = 0xFFFFFFFFu; ///< +0x48
	static void buildFieldParse(MultiIniFieldParse &p);
};

class GateOpenAndCloseBehavior : public UpdateModule, public CollideModuleInterface
{
public:
	OBFME_MODULE_XFER(GateOpenAndCloseBehavior) // lane SAVE-4b
	enum State
	{
		OPENING = 0,
		OPEN = 1,
		CLOSING = 2,
		CLOSED = 3
	};
	enum GeometryState
	{
		GEOMETRY_NONE = 0,
		GEOMETRY_CLOSED = 1,
		GEOMETRY_OPEN = 2
	};
	GateOpenAndCloseBehavior(Thing *thing, const GateOpenAndCloseBehaviorModuleData *data);
	~GateOpenAndCloseBehavior() override;
	UpdateSleepTime update() override;
	void crc(StateHasher &hasher) const override;

	virtual bool isOpen() const { return m_state == OPEN; } // slot 6
	virtual bool isSettled() const { return m_settled; }    // slot 10
	// RW 0x654FD1 (the update interface RW 0xC667E0 slot 1; the base class's slot 1 is RW 0x8B3313, `*out = 0`): the gate overrides the empty mask with ONE
	// bit, bit 3 of the second byte = 0x800 = DISABLED_USER_FROZEN (11) of the name table RW 0xDAD904. A frozen gate therefore keeps running its update
	// (an open / close under way still advances); every other disabled type skips it, exactly as the base's empty mask does. RW 0x654FD1 zeroes the 4-byte
	// buffer (RW 0xA3CF28 = memset), ORs 8 at buffer + 1 and answers it; the logic's scheduler (RW 0x62EA46 .. 0x62EA7A) runs an update while the object's
	// disabled mask is empty or shares a bit with this one.
	DisabledMaskType getDisabledTypesToProcess() const override { return (DisabledMaskType)(1u << DISABLED_USER_FROZEN); }
	virtual void open();                                     // slot 7
	virtual void close();                                    // slot 8
	virtual void toggle();                                   // slot 9
	void changeWantOpenCount(int delta);             // RW 0x89BFE0
	// RW 0x89C12F: true while the gate's OPEN (passable) geometry is the one in the pathfinder's map (the AI gate list's test)
	bool openGeometryInPathfindMap() const;
	// RW 0x89C18E: the relationship of `player` to the gate's owner (NEUTRAL without one)
	Relationship relationshipTo(const Player &player) const;
	// RW 0x89C9FA (closed) / RW 0x89CA84 (open); `force` is RW 0x89CA84's first argument: an already-open gate runs the change again (the AI gate
	// walk passes it; every other caller leaves it false, as the port's update's redundant open call must not re-run the push-out scan every frame)
	void setGeometry(bool openGeometry, bool scan, bool force = false);

	void onObjectCreated() override; // RW 0x89CB19: link to proxy if Proxy named

	// the collide interface (vtable RW 0xC668E0 slots 0 / 1)
	CollideModuleInterface *getCollide() override { return this; }
	void onCollide(Object *other, const Coord3D *loc, const Coord3D *normal) override; // RW 0x89C6F5: the repel
	bool wouldLikeToCollideWith(const Object &other) const override;                 // RW 0x89C35E
	// RW 0x89C759: the push-out scan (open / close and each geometry change run it); the number of units it asked to move away so far
	void pushOut();
	unsigned pushOutRequests() const { return m_pushOutRequests; }

	virtual State state() const { return (State)m_state; }
	virtual GeometryState geometryState() const { return (GeometryState)m_geometryState; }
	virtual float percent() const { return m_percent; }
	int wantOpenRequest() const { return m_request; }
	// the sounds the gate has started, in order: "opening", "closing", "opened", "closed" (saved, not hashed)
	const std::vector<std::string> &soundRequests() const { return m_sounds; }
	const GateOpenAndCloseBehaviorModuleData *data() const { return m_data; }

	ObjectID linkedObjectID() const { return m_linkedObjectId; } // RW +0x24 (+0x20 in UpdateModule)
	void setLinkedObjectID(ObjectID id) { m_linkedObjectId = id; }

	// the gate interface of an object (its GateOpenAndCloseBehavior or GateProxyBehavior), null without one
	static GateOpenAndCloseBehavior *findGate(const Object &obj);

protected:
	ObjectID m_linkedObjectId = 0;   ///< +0x24 (+0x20 in UpdateModule)

private:
	void setOpenCloseState(int state); // RW 0x89C261
	void playFinishedSound();          // RW 0x89C1A4
	void startLoopSound(const std::string &eventName);
	void stopLoopSound();
	float elapsedPercent() const;
	bool moveAway(Object &unit);       // RW 0x89C5A2: true when the unit was asked

	const GateOpenAndCloseBehaviorModuleData *m_data;
	int m_state = CLOSED;            ///< +0x28
	int m_geometryState = GEOMETRY_NONE; ///< +0x2C
	bool m_settled = true;           ///< +0x30
	float m_percent = 100.0f;        ///< +0x34
	UnsignedInt m_stateFrame = 0;    ///< +0x3C
	int m_request = -1;              ///< +0x40
	bool m_soundPlayed = false;      ///< +0x48
	std::vector<std::string> m_sounds;
	// whether the audio side may hold a sound for this gate (+0x44's handle, AudioApi::HELD_GATE_LOOP). Not hashed or saved: a gate loaded in mid-move does not
	// start its sound again, its finished sound plays on time
	bool m_loopHeld = false;
	unsigned m_pushOutRequests = 0; ///< diagnostics (not retail state, not hashed or saved)
};

class GateProxyBehaviorModuleData : public GateOpenAndCloseBehaviorModuleData
{
public:
	static void buildFieldParse(MultiIniFieldParse &p); // RW 0x653CCA
};

// RW 0x64DFA5 (DONOR BFME2 0x0024E2CC)
class GateProxyBehavior : public GateOpenAndCloseBehavior
{
public:
	OBFME_MODULE_XFER(GateProxyBehavior) // lane SAVE-4b
	GateProxyBehavior(Thing *thing, const GateProxyBehaviorModuleData *data);
	~GateProxyBehavior() override = default;

	UpdateSleepTime update() override; // RW 0x64DF74: returns UPDATE_SLEEP_FOREVER
	void crc(StateHasher &hasher) const override;

	bool isOpen() const override;      // slot 6 (RW 0x656747)
	bool isSettled() const override;   // slot 10 (RW 0x656760)
	void open() override;              // slot 7 (RW 0x65667C)
	void close() override;             // slot 8 (RW 0x656719)
	void toggle() override;            // slot 9 (RW 0x656730)
	State state() const override;
	GeometryState geometryState() const override;
	float percent() const override;    // slots 11 / 12 (RW 0x656779 / 0x6567A1)

	// onObjectCreated: the proxy's slot (RW 0x89CC24) is a jump to the gate's RW 0x89CB19, which runs with the proxy's own (empty) Proxy name: the
	// link is made only from the gate's side, when the gate is created after its named proxy (map objects are named after their creation, RW 0x695A06)

private:
	bool resolveTarget() const;        // RW 0x656693 (DONOR BFME2 0x00256996)
	mutable GateOpenAndCloseBehavior *m_targetGate = nullptr;
};

class AIGateUpdateModuleData : public ModuleData
{
public:
	float m_triggerWidthX = 0.0f; ///< +8
	float m_triggerWidthY = 0.0f; ///< +0xC
	static void buildFieldParse(MultiIniFieldParse &p);
};

class AIGateUpdate : public UpdateModule
{
public:
	OBFME_MODULE_XFER(AIGateUpdate) // lane SAVE-4b
	AIGateUpdate(Thing *thing, const AIGateUpdateModuleData *data);
	~AIGateUpdate() override;
	UpdateSleepTime update() override;
	void crc(StateHasher &hasher) const override;
	// the trigger's callback (RW 0x8B4AF4)
	void onTrigger(Object &obj, bool entered);
	int alliesInside() const { return m_allies; }
	int enemiesInside() const { return m_enemies; }
	int triggerIndex() const { return m_trigger; }

private:
	void loadTrigger(int savedIndex = -1); // RW 0x8B4BB7
	const AIGateUpdateModuleData *m_data;
	int m_trigger = -1;     ///< the trigger's index in the script engine's list (+0x24 holds its id)
	int m_allies = 0;       ///< +0x28
	int m_enemies = 0;      ///< +0x2C
	bool m_loaded = false;  ///< +0x30
	bool m_enabled = false; ///< +0x31
};

namespace GateModules
{
void registerAll(ModuleFactory &modules);
// MSG_OPEN_GATE / MSG_CLOSE_GATE (RW 0x77BF7B / 0x77C037)
void registerHandlers(GameLogicDispatch &dispatch);
std::vector<std::string> acceptanceStops();
} // namespace GateModules
