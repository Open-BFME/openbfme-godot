// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
//
// Drawable (ZH Include/GameClient/Drawable.h, Source/GameClient/Drawable.cpp:349-505, 4162-4186), lane LOGIC-1: the client half of a live
// Object. It owns the draw modules of the object's template (built from the merged draw runtime: W3DScriptedModelDraw / W3DHordeModelDraw
// for model draws, static model names for tree / prop / floor draws), the object's model condition flags, its instance scale, its
// house colour and a RENDER transform that follows the object.
//
// TARGET FACTS (RotWK game.dat, caveat S-001): the Drawable constructor RW 0x679FD7 makes the draw modules in template list order, each
// skipped only when the GameLOD module gate is on and its minimum LOD is above the static LOD (S-114: every module is created here); the
// instance scale starts as the template's Scale; the Object binds the drawable (RW 0x628882 sendObjectCreated -> Object::friend_bindToDrawable,
// which calls onDrawableBoundToObject on every module). DONOR (ZH Object::friend_bindToDrawable, Object.cpp:2975-3010): with GameData
// ForceModelsToFollowTimeOfDay / ForceModelsToFollowWeather a new drawable gets NIGHT / SNOW when the map's time of day / weather is.
//
// RENDER INTERPOLATION (stops S-151, S-810 .. S-813, lane SMOOTH-1). Retail records the object's transform in logic phase 2 (Object::recordTransform,
// RW 0x6260E1), gathers the drawable's interpolation inputs in phase 1 of the next frame (RW 0x674B1F, the "drawableCallback" row) and draws RW 0x6765B9:
// a Catmull-Rom position through the previous, recorded, current and pending positions and a slerped rotation, by the client alpha. This port gathers the
// same inputs into the immutable snapshot of a completed frame (GameClient/LogicSnapshot) and draws RenderInterpolation::retailPose from it
// (syncFromSnapshot). The drawable knows its object by id only and never reads or writes logic state; it consumes no simulation randomness (the draw
// modules use their own client random, W3DClientRandom).
// What the draw modules do not do yet: bones (turrets, barrels, particle bones are not built: S-095 / S-097), the Lua BeginScript bodies run
// on LUA-1's real Lua (W3DLuaDrawScriptHost; what its api cannot answer is S-126), the draw variants' own motion (S-112), effect draws (S-113).

#pragma once

#include "Common/Module.h"
#include "Common/ModelState.h"
#include "Common/Thing/Thing.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameClient/ClientEvents.h"
#include "GameClient/DrawableGhost.h"
#include "GameClient/DrawableShroud.h"
#include "GameClient/EvaSighting.h"
#include "GameClient/LogicSnapshot.h"
#include "GameClient/RenderInterpolation.h"
#include "GameClient/StealthLook.h"
#include "GameClient/TintEnvelope.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DDrawModules.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DDrawServices.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DLightDraw.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DLuaDrawScriptHost.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DScriptedModelDraw.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"
#include "Libraries/WWVegas/WWMath/matrix3d.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

class Object;
struct LocomotorTemplate;

typedef std::uint32_t DrawableID;

// The services every draw module of a game shares (one per DrawableManager).
class ModuleFactory;
class AnimationSoundModuleManager;
class ModelConditionAudioLoops;
class TerrainResourceClaimUsers;
class LightPulsePool;

// lane FX-2: the client effect player the draw modules call (GameClient/LiveFX). Read at call time, so drawables made before the player was installed use it too.
class DrawableFXHost
{
public:
	virtual ~DrawableFXHost() = default;
	// RW 0x4BF222: a model draw of drawable `id` entered an animation state with EnteringStateFX `fx`; true when it played
	virtual bool enteringStateFX(DrawableID id, const std::string &fx) = 0;
};

struct DrawServices
{
	DrawServices(WW3DAssetManager &a, ModuleFactory &m, const W3DLuaDrawScriptHost::Options &hostOptions)
		: assets(a)
		, modules(m)
		, drawAssets(a)
		, random(RandomAlgorithm::ZH_CarryChain)
		, host(hostOptions)
	{
		random.seed(1); // a fixed client seed (the retail initial client seed is S-093)
	}
	// Pending sites and the cursor can run separate draw scripts at the same time.
	DrawableID nextSiteIcon = 0x7FFEFFFFu; // below PlacementIcons' reserved cursor IDs, descending
	WW3DAssetManager &assets;
	ModuleFactory &modules;  ///< makes the ClientUpdate / ClientBehavior modules (every class registered; unported ones are explicit)
	WW3DDrawAssets drawAssets;
	W3DClientRandom random;
	W3DLuaDrawScriptHost host; ///< the real Lua of the drawable state (lane LUA-1): BeginScript bodies of every draw module
	DrawableFXHost *fx = nullptr; ///< lane FX-2 (null: EnteringStateFX and ParticleSysBone stay S-095)
	AnimationSoundModuleManager *animationSounds = nullptr; ///< lane AUDIO-4: TheAnimationSoundModuleManager of the game's drawables
	ModelConditionAudioLoops *audioLoops = nullptr; ///< the audio ModelConditionAudioLoopClientBehavior plays on
	TerrainResourceClaimUsers *resourceClaimUsers = nullptr; ///< the TerrainResourceClientBehavior modules that show their feedback
	LightPulsePool *lightPulses = nullptr; ///< lane FEAT-BLDFX-1 / LOCAL-28: the game's dynamic light pool (W3DLightDraw's and FXList LightPulse's lights), null before the client effects exist
	// LOCAL-25: terrain height and normal sampler for presentation physics (calcPitchRoll / suspension)
	std::function<float(float x, float y, Coord3D *normal)> groundHeight;
	// LOCAL-25: TheGameClient's frame (30 a second, RW vslot 0x7C of 0xDE4388), the gate of the presentation physics step (RW 0x67BDF6 .. 0x67BE17).
	// Null (a test without the manager): every call steps
	const unsigned *clientFrame = nullptr;
};

// One draw module of a drawable.
struct DrawEntry
{
	std::string className;
	std::string tag;
	W3DDrawKind kind = W3D_DRAWKIND_NOT_DRAWN;
	const ModuleData *data = nullptr;
	std::string staticModel;          ///< tree / prop / floor kinds: the model the module shows ("" when none)
	std::string notDrawnReason;       ///< why a non-model entry draws nothing
	std::unique_ptr<W3DScriptedModelDraw> draw; ///< MODEL kind
	std::unique_ptr<W3DLightDraw> lightDraw;    ///< lane LOCAL-28: the W3DLightDraw runtime of a NOT_DRAWN entry whose data is a W3DLightDrawModuleData (lights are not a model)
	bool animated = false;            ///< advance() would change the draw (W3DScriptedModelDraw::needsAdvance, set at creation and on every flag change, never lowered by an advance: the pose after a blend's promotion is still pushed): advance() each render frame
	bool missingModel = false;        ///< the model is not in the mounted archives (a retail data defect): not drawn
	std::string lastModel;            ///< the model last handed to the device layer (the device layer keeps its own handle)
	bool moduleHidden = false;        ///< a CurDrawableHideModule / ObjectHideModule request of a script hid this module (Drawable::showModule, RW 0x6789B4): not drawn
	float constructionOffsetZ = 0.0f; ///< RENDER-2: the model's move along its own Z while being built (RW 0x4B686D, ADJUST_HEIGHT_BY_CONSTRUCTION_PERCENT)
	bool conditionHidden = false;     ///< RENDER-2: a W3DFloorDraw whose HideIfModelConditions match the drawable's flags (the foundation floor while being built)
	std::vector<ModelConditionFlags> hideIf; ///< RENDER-2: that floor draw's HideIfModelConditions (one set per line)
	// lane COMBAT-4: a W3DTruckDraw's tire spin (RW 0x4CBFFB): the front and rear wheel angles (W3DTruckDraw + 0x310 / + 0x314; the mid tires take the front's / the
	// rear's: + 0x318 / + 0x31C) and the bones they turn (the module data's tire bone names; the front set, then the rear set)
	float tireFront = 0.0f, tireRear = 0.0f;
	std::vector<std::string> frontTireBones, rearTireBones;
	unsigned tireChanges = 0; ///< bumped when an angle changed (the device layer re-poses the instance)
	// advanceTires: dynamic_cast once per entry. A rebuilt entry is a new DrawEntry, so this starts unset; a replaced data pointer misses the cache.
	const ModuleData *truckData = nullptr;
	bool truckChecked = false;
	bool isTruck = false;
};

// LOCAL-25: client presentation physics state (retail Drawable + 0x13C, RW 0x67BDC0 / donor 0x00270098)
struct DrawableLocoInfo
{
	float m_pitch = 0.0f;
	float m_pitchRate = 0.0f;
	float m_roll = 0.0f;
	float m_rollRate = 0.0f;
	float m_yaw = 0.0f;
	float m_accelerationPitch = 0.0f;
	float m_accelerationPitchRate = 0.0f;
	float m_accelerationRoll = 0.0f;
	float m_accelerationRollRate = 0.0f;
	float m_overlapZVel = 0.0f;
	float m_overlapZ = 0.0f;
	float m_wobble = 0.0f;
	float m_yawModulator = 0.0f;
	float m_pitchModulator = 0.0f;
	// TWheelInfo (suspension wheel heights, donor 0x00276CFB):
	float m_frontLeftHeightOffset = 0.0f;
	float m_frontRightHeightOffset = 0.0f;
	float m_rearLeftHeightOffset = 0.0f;
	float m_rearRightHeightOffset = 0.0f;
	float m_wheelAngle = 0.0f;
	int m_framesAirborneCounter = 0;
	int m_framesAirborne = 0;
	// Giant bird roll (retail +0x140, RW 0x670E09 / donor 0x00270B0F):
	float m_giantBirdRoll = 0.0f;

	void springStep(float &rate, float position, float stiffness, float damping); // DrawablePhysics.cpp (client only)
};

// LOCAL-25: presentation physics transform angles and translation (retail Drawable::PhysicsXformInfo, RW 0x67BDC0)
struct PhysicsXformInfo
{
	float m_totalPitch = 0.0f;
	float m_totalRoll = 0.0f;
	float m_totalYaw = 0.0f;
	float m_totalZ = 0.0f;
};

class Drawable : public Thing
{
public:
	// Builds the draw modules of `tt` (a final override). Problems are appended to `problems` ("class: message"), never dropped.
	// SMOOTH-1: the drawable knows its object by id only (it lives on the render side; the object belongs to the simulation's thread)
	// `clientModules`: the template's ClientUpdate / ClientBehavior modules as the logic owner resolved them (ClientEvent::clientModules; review r2:
	// the drawable never interns into the logic's name keys)
	Drawable(DrawServices &services, const ThingTemplate *tt, DrawableID id, ObjectID objectId, const std::vector<ClientEvent::ClientModule> &clientModules,
		std::vector<std::string> &problems);

	Drawable *asDrawable() override { return this; }
	DrawableID getID() const { return m_id; }
	ObjectID getObjectID() const { return m_objectId; }
	// SMOOTH-1: the object's KindOf bits as the creation event carried them (Object::isKindOfName for the render side)
	void setKindOf(const KindOfMaskType &kindOf);
	bool isKindOfName(const char *name) const;
	// lane SELWALL-1: the same by the bit's index (ObjectTemplateInfoBuilder::kindOfIndex; -1: false), for a per-frame test without the name lookup
	bool isKindOfIndex(int bit) const;
	// lane FX-3: the object's target record as the latest event or snapshot carried it (what the draw scripts ask: DrawableScriptTarget.h)
	void setScriptTarget(const DrawableScriptTarget &t) { m_scriptTarget = t; }
	const DrawableScriptTarget &scriptTarget() const { return m_scriptTarget; }

	// ZH Drawable::setModelConditionState / clearModelConditionState and the whole-set form this layer needs
	const ModelConditionFlags &getModelConditionFlags() const { return m_flags; }
	// lane COMBAT-4, RW 0x4BF2D8 (W3DModelDraw::replaceModelConditionState): the union of the model draws' DependencySharedModelFlags (+ 0xBC of the module data)
	ModelConditionFlags dependencySharedModelFlags() const;
	// the dependent's half of RW 0x4BF2D8: the container's flags within `shared` are set, the shared ones it lacks cleared (RW 0x67651E clearAndSet on the dependent
	// drawable); the draw modules take the result at once when it changed. True when it changed
	bool applyDependencyFlags(const ModelConditionFlags &shared, const ModelConditionFlags &containerFlags);
	void setModelConditionFlags(const ModelConditionFlags &flags);
	void setModelCondition(int bit, bool on);
	// lane ANIM-1, RW 0x679512 / 0x67449C (see ClientEvents.h): a changed bit is stored and marks the drawable dirty; flushModelConditions hands the
	// stored flags to the draw modules (setModelConditionFlags) when dirty, with the object's weapon cycle for UseWeaponTiming as the flush event carried it
	void storeModelCondition(int bit, bool on);
	void storeModelConditions(const ModelConditionFlags &flags); ///< lane SAVE-4e: the whole set (RW 0x679512's argument), dirty when it differs
	void flushModelConditions(bool hasWeaponTiming, int weaponTimingFrames);
	bool modelConditionsDirty() const { return m_flagsDirty; }
	// the weapon cycle the last flush carried (-1: the object had no current weapon), what UseWeaponTiming animations divide by
	int weaponTimingFrames() const { return m_hasWeaponTiming ? m_weaponTimingFrames : -1; }
	// incremented whenever the model condition flags are set: the device layer re-reads the draw frames of a drawable whose count changed
	unsigned getChangeCount() const { return m_changeCount; }

	float getInstanceScale() const { return m_scale; }
	void setInstanceScale(float scale) { m_scale = scale; }
	// 0xAARRGGBB of the owner's colour, 0 when the owner has none
	std::uint32_t getHouseColor() const { return m_houseColor; }
	void setHouseColor(std::uint32_t argb) { m_houseColor = argb; }
	// lane CAH-2 (RW 0x6727B0): the house colour set the draw modules recolour with (kind 0 none, 1 .. 3 colours, HouseColor.h); the revision moves on
	// every set so the device layer re-applies it
	void setCustomColors(int kind, const std::uint32_t colors[3])
	{
		m_customKind = kind;
		for (int i = 0; i < 3; ++i)
		{
			m_customColors[i] = colors[i];
		}
		++m_customRevision;
	}
	int customColorKind() const { return m_customKind; }
	const std::uint32_t *customColors() const { return m_customColors; }
	std::uint32_t customColorRevision() const { return m_customRevision; }
	bool drawsInMirror() const { return m_drawsInMirror; }
	void setDrawsInMirror(bool v) { m_drawsInMirror = v; }
	// Wave 2 (#642): local sway rotation matrix driven by SwayClientUpdate (BFME2 0x004C923B)
	Matrix3D &swayMatrix() { return m_swayMatrix; }
	const Matrix3D &swayMatrix() const { return m_swayMatrix; }
	bool hasSwayXform() const { return m_hasSwayXform; }
	// after each change of swayMatrix(): a pose with a physics part is composed again, the sway under it
	void setHasSwayXform(bool v)
	{
		m_hasSwayXform = v;
		if (m_hasPhysicsXform)
		{
			composePhysicsPose();
		}
	}

	std::vector<DrawEntry> &entries() { return m_entries; }
	const std::vector<DrawEntry> &entries() const { return m_entries; }
	// The ClientUpdate and ClientBehavior modules of the template, in list order (ZH Drawable.cpp:349-505: ClientUpdate modules follow the draw
	// modules; RotWK's ClientBehavior list is the fourth module list). A class that is not ported is an UnportedDrawableModule (stop S-140).
	const std::vector<std::unique_ptr<DrawableModule>> &clientModules() const { return m_clientModules; }
	// ZH Object::friend_bindToDrawable -> Drawable: calls onDrawableBoundToObject on the client modules
	void friend_boundToObject();
	// lane AUDIO-4: the client modules hear every transform change (Thing::setPosition / setOrientation / setTransform)
	void reactToTransformChange(const Coord3D *oldPos, float oldAngle) override;
	// RW 0x672ED1 / 0x672F0D: the selection feedback of the client modules (the callers' rules: GameClient/TerrainResourceClientBehavior.h)
	void createSelectionFeedback();
	void removeSelectionFeedback();
	DrawServices &drawServices() { return m_services; }
	DrawServices &drawServices() const { return m_services; }
	bool hasAnimatedEntry() const;
	// steps every model draw's animations by `elapsedMs` of render time
	void advanceAnimation(double elapsedMs);
	// lane PERF-HD: every animated draw's advance is advanceIsLocal (and the tires are this drawable's): advanceAnimation touches only this drawable
	bool advanceIsLocal() const;
	void advanceAnimationLocal(double elapsedMs); ///< advanceAnimation without the host's chunk name (nothing it runs reports through the host)
	// RW 0x4BF1DE -> 0x4BF214: defer CAPTUREFLAG OnStateEnter sub-objects and colour until TRANS_FlagDown / TRANS_FlagDownCancel completes.
	struct DeferredSubObject
	{
		std::string name;
		bool visible = false;
		bool permanent = false;
	};
	bool hasPendingAnimationTransition() const;
	void applyOrDeferCapturePresentation(std::vector<DeferredSubObject> subObjects, bool hasHouse, std::uint32_t house);
	void flushPendingCapturePresentation();
	void advanceTires(DrawEntry &e, double elapsedMs); ///< lane COMBAT-4: W3DTruckDraw's tire spin (RW 0x4CBFFB)
	void stepLightDraw(DrawEntry &e, double elapsedMs); ///< lane LOCAL-28: the W3DLightDraw entry's flicker / pulse step (DrawableLight.cpp)

	// RW 0x6789B4 Drawable::showModule: the draw module whose tag is `name` (exact, case sensitive) takes the request (true: a module exists; the
	// module-first rule: no fall through to a sub object of the same name) and its entry is hidden / shown (DrawEntry::moduleHidden).
	// RW 0x672823 Drawable::showSubObject: every model draw module hides / shows the sub object `name` (permanent: the script's permanent form).
	// Both bump the change count so the device layer re-reads the draws.
	bool showModule(const std::string &name, bool visible, bool permanent);
	// lane BUILD-4: a draw module's state script asked for a module's visibility (RW 0x734EF4 -> 0x6789B4); while the constructor still makes the modules the
	// request waits until all exist
	void scriptModuleVisible(const std::string &name, bool visible);
	void showSubObject(const std::string &name, bool visible, bool permanent);
 void upgradeTexture(const TextureSwap &swap, bool enabled);
	// lane LOCAL-28: the world position of the bone `boneName` of the first model entry that has it (RW 0x672B5B Drawable::getBonePosition: the pose of the
	// current animation state, scaled by the instance scale and rotated by the drawable's orientation); false when no model entry has the bone
	bool boneWorldPosition(const std::string &boneName, Coord3D &outPos) const;

	// The render transform from the object's record in a completed logic frame's snapshot (SMOOTH-1: RenderInterpolation::retailPose, RW 0x6765B9;
	// `interpolate` false: the record's current transform, the stepped look). Then the construction look (updateConstruction).
	void syncFromSnapshot(const ObjectSnapshot &s, UnsignedInt snapshotFrame, double alpha, bool interpolate);
	// lane PERF-3: syncFromSnapshot in two parts, for DrawableManager::syncTransforms to run the first on the client job pool. prepareSync reads only this
	// drawable and the record and writes only this drawable's own state (the construction look, the move speed, the script target) and `out` (the pose,
	// with the cos / sin of a rotation about Z); commitSync then sets the transform, whose reaction (the footstep manager's lists) needs the drawables'
	// order. prepareSync then commitSync leave the state syncFromSnapshot leaves.
	struct SyncPrep
	{
		const ObjectSnapshot *rec = nullptr;
		RenderInterpolation::Pose pose;
		bool sameBasis = false; ///< a rotation about Z already set on this basis: no new orientation
		float c = 0.0f, s = 0.0f;
		bool committed = false; ///< lane PERF-HD: commitSync ran on the job pool with the reaction held back (DrawableManager::syncTransforms)
		bool stealthSynced = false;  ///< syncStealthLookLocal ran on the job pool
		bool physicsApplied = false; ///< applyPhysicsXformLocal ran on the job pool
	};
	// lane PERF-HD: while muted, a transform change does not reach the client modules (syncTransforms makes the reaction afterwards, in slot order)
	void setReactionMuted(bool muted) { m_reactionMuted = muted; }
	void prepareSync(const ObjectSnapshot &rec, UnsignedInt snapshotFrame, double alpha, bool interpolate, SyncPrep &out);
	void commitSync(const SyncPrep &prep);

	// LOCAL-25: presentation physics (RW 0x67BDC0 calcPhysicsXform, RW 0x67BE90 applyPhysicsXform, RW 0x670570 calcPitchRoll)
	bool calcPitchRoll(const Coord3D &pos, const Coord3D &dir, const LocomotorTemplate *loco, float &pitch, float &roll);
	bool calcPhysicsXform(const ObjectSnapshot &rec, const RenderInterpolation::Pose &pose, PhysicsXformInfo &info);
	void applyPhysicsXform(const ObjectSnapshot &rec, const RenderInterpolation::Pose &pose);
	// The same where it touches nothing but this drawable (no locomotor, no step due, or a locomotor without a physics part: every soldier on foot), so
	// several drawables may run it at once. False, and nothing done, for the others: they draw the shared client random or read the terrain
	bool applyPhysicsXformLocal(const ObjectSnapshot &rec, const RenderInterpolation::Pose &pose);
	void getPresentationPose(float outBasis[9], Coord3D &outPos) const;
	Coord3D getPresentationPosition() const;
	bool hasPhysicsXform() const { return m_hasPhysicsXform; }
	const PhysicsXformInfo &lastPhysicsInfo() const { return m_lastPhysicsInfo; }
	const DrawableLocoInfo *locoInfo() const { return m_locoInfo.get(); }
	// lane PERF-3: the record DrawableManager::syncTransforms found for this drawable in `snapshot` (null: none), so the render side asks the same snapshot
	// again without a search. syncedRecord answers only for the snapshot (and frame) of the last sync; otherwise `found` is false
	// Returns whether the shroud uncovered it (EvaSighting.h); it stays marked until takeUncovered
	bool setSyncedRecord(const LogicSnapshot *snapshot, const ObjectSnapshot *rec)
	{
		m_syncSnapshot = snapshot;
		m_syncFrame = snapshot ? snapshot->frame : 0;
		m_syncRec = rec;
		// lane VISUAL-2: RW 0x64849E's per-frame shroud look (GameClient/DrawableShroud.h) from the presented record
		const ShroudView *view = snapshot ? snapshot->shroud.get() : nullptr;
		const bool dead = rec && rec->effectivelyDead;
		if (dead && !m_presentedDead)
		{
			m_evaSighting.onDeath(); // RW 0x699077, at the presented death
		}
		m_presentedDead = dead;
		const bool uncovered = m_shroudLook.update(rec ? rec->objectShroud : 0, dead, m_syncFrame,
			view ? DrawableShroudLook::viewerKeyOf(view->localPlayer, view->visionPlayers) : 0);
		m_uncovered = m_uncovered || (uncovered && rec);
		return m_uncovered;
	}
	// S-561: the drawable's models are drawn as last seen (GameClient/DrawableGhost.h)
	bool isGhost() const { return m_ghost.active; }
	// ... or would be, had the snapshot in which it became fogged been presented before it died (DrawableManager::destroyed)
	bool mayLeaveGhost() const { return m_makesGhost && m_ghost.mayOutlive(); }
	bool uncoveredPending() const { return m_uncovered; } ///< uncovered, but its takeUncovered has not come yet
	bool takeUncovered()
	{
		const bool uncovered = m_uncovered;
		m_uncovered = false;
		return uncovered;
	}
	EvaSightingMarks &evaSighting() { return m_evaSighting; }
	const EvaSightingMarks &evaSighting() const { return m_evaSighting; }
	// lane VISUAL-2: the shroud look of the last sync: fullyObscured is RW Drawable +0x440 (attached particle systems do not emit), hidden: not drawn
	const DrawableShroudLook &shroudLook() const { return m_shroudLook; }
	// lane EVADAMAGE-1: RW Drawable +0x388 (0 at creation), the logic frame until which a damage Eva event here is "near the first" (EvaDamage.h); RW 0x671DFD
	// raises it, never lowers it
	UnsignedInt evaDamageFarFrame() const { return m_evaDamageFarFrame; }
	void raiseEvaDamageFarFrame(UnsignedInt frame) { m_evaDamageFarFrame = frame > m_evaDamageFarFrame ? frame : m_evaDamageFarFrame; }
	// lane VISUAL-2 r2: whether the device layer draws this drawable for the presented snapshot `presented` (null: none yet), in one place for the models,
	// the attached particle systems (RW 0x5FA2CE reads the drawable's visible byte +0x441), the buffs (TBuff's visible = +0x441, RW 0x4D12FA) and the
	// streaks. `hidden`: not drawn (the grace-adjusted SHROUDED status while `shroudDrawn`, an enemy's invisible object, a drawable a container hid);
	// `fogLook`: drawn fully obscured (the fogged light, RW 0x46F48E). INFERENCE (S-4971): +0x441 is the render's visible byte; the port's renderer
	// draws exactly what is not `hidden` (no view frustum test)
	struct PresentedLook
	{
		bool hidden = false;
		bool fogLook = false;
	};
	PresentedLook presentedLook(const LogicSnapshot *presented, bool shroudDrawn) const;
	// lane CHAT-1: this client's own hiding (ZH Drawable::setDrawableHidden from BeaconClientUpdate::hideBeacon, RW 0x6718FB + 0x43D): an enemy's beacon
	void setClientHidden(bool hidden) { m_clientHidden = hidden; }
	bool clientHidden() const { return m_clientHidden; }
	// TOP20 #24, RW 0x672D28 setShadowsEnabled: status bit 2 (+ 0x114) set when on, cleared when off; every draw module's vslot 0x30 takes the same answer (the
	// port's renderer reads shadowsEnabled() for each module's instance)
	void setShadowsEnabled(bool on) { m_shadowsEnabled = on; }
	bool shadowsEnabled() const { return m_shadowsEnabled; }
	const ObjectSnapshot *syncedRecord(const LogicSnapshot &snapshot, bool &found) const
	{
		found = m_syncSnapshot == &snapshot && m_syncFrame == snapshot.frame;
		return found ? m_syncRec : nullptr;
	}
	// RENDER-2, once per client frame: RW 0x675996 Drawable::updateDrawable -> RW 0x6730E1: while the flags hold ACTIVELY_BEING_CONSTRUCTED every model draw's
	// RW 0x4B51B5 (the build-up animation frame from the object's construction percent), and every model draw's RW 0x4B686D height adjustment. `alpha` is
	// the client sub-frame fraction; the cached percent is refreshed on the first client frame of a new logic frame (RW 0x63252F). The rate is
	// 1 / the build frames of the object's GettingBuiltBehavior (RW 0x68BD71 recomputes calcTimeToBuild with no producer: INFERENCE, the same number unless
	// a producer changes it). Bumps the change count when a frame or an offset changed.
	void updateConstruction(const ObjectSnapshot &s, UnsignedInt snapshotFrame, double alpha);
	// RENDER-2: where entry `e`'s model is drawn: the render position moved along the drawable's own Z axis by the entry's construction offset (times the instance
	// scale, as the offset is in model units)
	Coord3D entryPosition(const DrawEntry &e) const;

	// ---- lane PROJ-2: the drawable's fade (GameClient/DrawableFade.cpp; RW Drawable +0x128 mode, +0x12C counter, +0x130 target, +0x134 the fade-in after
	// the invisible frames, +0x37C the client frame of the last step, +0xB0 opacity, +0x43D hidden) ----
	struct Fade
	{
		int mode = 0;           ///< 0 none, 1 fading in, 2 fading out, 3 / 4 / 5 delayed (5: hidden, then fade in: RW 0x67309D)
		double counter = 0.0;   ///< client frames (30 per second, retail's client frame rate) since the fade started, at most `target`
		double target = 0.0;    ///< client frames
		double fadeIn = 0.0;    ///< mode 5: the fade-in that follows, client frames
		float opacity = 1.0f;
		bool hidden = false;
		UnsignedInt seenFire = 0; ///< the projectile launch (ObjectSnapshot::projectileFireFrame) the fade was started for
	};
	// RW 0x85EE00 .. 0x85EF31: a projectile launched (or bounced) in the snapshot's frame starts its drawable's fade: InvisibleFrames / FadeInTime when the
	// local player sees the launcher and the end of the flight, a fade over the flight when only one of them is seen, hidden when neither is
	void startProjectileFade(const ObjectSnapshot &rec, const LogicSnapshot &snapshot);
	// RW 0x675AB7 .. 0x675BBF (Drawable::updateDrawable): one step of the fade by `elapsedMs` of render time
	void updateFade(double elapsedMs);
	const Fade &fade() const { return m_fade; }
	// RW 0x670AA2 Drawable::fadeIn(frames): 0 shows at once; else the opacity rises from 0 over `frames` client frames (lane BUILD-4: public, the
	// simulation's FADE_IN request for a wall span's tile)
	void fadeIn(double frames);
	void fadeOut(double frames); ///< RW 0x670A50 (lane PORTERFOG-1: public, the simulation's FADE_OUT request for a porter at work)
	// what the device layer draws: 0 while hidden, else the fade's opacity (1 without a fade)
	float drawOpacity() const { return m_fade.hidden ? 0.0f : m_fade.opacity; }
	// lane BUILD-5: ZH Drawable::setDrawableOpacity, the opacity at Drawable + 0xB0 (the field the fade steps): the placement ghost's 0.45 (RW 0x69C714)
	void setDrawableOpacity(float opacity) { m_fade.opacity = opacity; }
	// lane FBSIM-1: the phantom structure's opacity (ObjectSnapshot::phantomStructure)
	void updatePhantomLook(const ObjectSnapshot &rec);
	bool isPlacementPhantom() const { return m_phantomLook; }

	// ---- lane STEALTHLOOK-1: the drawable's stealth look (GameClient/StealthLook.h; RW 0x6760F9 setter and the per-client-frame step RW 0x673114) ----
	// the snapshot's look drives the setter (retail's callers hand it (look, min, max, cycle) unconditionally); the object's HORDE parent
	// (ObjectSnapshot::stealthParent, RW 0x693A1A) makes the drawable imitate instead. `mgr` resolves the parent drawable
	void syncStealthLook(const ObjectSnapshot &rec);
	// The same where it touches nothing but this drawable, so several drawables may run it at once. False, and nothing done, when it would draw the pulse's
	// phase from the shared client random or reach the game's light pool
	bool syncStealthLookLocal(const ObjectSnapshot &rec);
	// Whether the client frame's fade step and stealth step (updateFade, updateStealthLook) would both change nothing; `parent` as updateStealthLook has
	// it. Holds for the whole of DrawableManager::advance, whatever the order: a parent that is itself about to step answers false
	bool clientStepIsIdle(const Drawable *parent) const;
	// lane LOCAL-28: the light modules take the drawable's hidden state of this record right away (ZH Drawable::updateHiddenStatus -> setHidden,
	// RW 0x4CF29D): hidden by stealth (its own look or the imitated parent's), by the logic (ObjectSnapshot::drawableHidden) or by this client.
	// syncStealthLook ends with it, after the record's look is set (DrawableLight.cpp)
	void syncLightHidden(const ObjectSnapshot &rec);
	// RW 0x673114, once per client frame: imitate the stealth parent or step the pulse / blend. `parent` is the drawable of stealthParent (null: none / early out)
	void updateStealthLook(const Drawable *parent);
	ObjectID stealthParentId() const { return m_stealthParentId; }
	const StealthLook::State &stealth() const { return m_stealth; }
	float stealthOpacity() const { return m_stealth.opacity; }
	bool stealthHidden() const { return m_stealth.hidden; }
	// RW +0x3AB: a draw module's data is not affected by stealth (the drawable cannot hide for look 5)
	bool cannotHideByStealth() const { return m_cannotHideByStealth; }

	// ---- lane TINT-1: the drawable's colour tint (GameClient/TintEnvelope.h; RW Drawable + 0x68, the request + 0x6C .. + 0x88) ----
	// RW 0x671A73: an FXList's TintDrawable; the next client frame starts the envelope. The counts are client frames (30 per second)
	void requestTint(const RGBColor &color, unsigned attackFrames, unsigned decayFrames, unsigned sustainFrames, float frequency, float amplitude);
	// RW 0x7BC068 (the scripts' NAMED_FLASH_WHITE): `count` flashes of the colour (0x00RRGGBB), one every 15 client frames; 0 or less ends a running series
	void setFlash(int count, std::uint32_t color);
	bool stepTint(unsigned clientFrame); ///< one client frame (RW 0x675D46 .. 0x675F79); false: at rest, nothing left to step
	RGBColor tintColor(unsigned logicFrame) const; ///< RW 0x672F9A: what the scene adds to the lights and the ambient (RW 0x46F75A); black without a tint

private:
	void addEntry(DrawServices &services, const ThingTemplate::Nugget &nugget, std::vector<std::string> &problems);

	DrawServices &m_services;
	DrawableID m_id;
	ObjectID m_objectId;
	KindOfMaskType m_kindOf{};
	ModelConditionFlags m_flags;
	float m_scale = 1.0f;
	std::uint32_t m_houseColor = 0;
	int m_customKind = 0;                              // lane CAH-2
	std::uint32_t m_customColors[3] = { 0u, 0u, 0u };
	std::uint32_t m_customRevision = 0;
	unsigned m_changeCount = 0;
	bool m_drawsInMirror = false;
	bool m_hasSwayXform = false;
	Matrix3D m_swayMatrix;
	unsigned m_constructionLogicFrame = ~0u; ///< RENDER-2: the logic frame the cached construction percents were refreshed in
	float m_geometryHeight = -1.0f;          ///< RENDER-2: RW 0xAD1920 of the template's shapes (computed on first use)
	std::vector<DrawEntry> m_entries;
	std::vector<std::unique_ptr<DrawableModule>> m_clientModules;
	bool m_boundToObject = false; ///< friend_boundToObject ran: the client modules hear the model conditions
	void replaceClientModelConditions(); ///< RW 0x67449C for the client modules of the list + 0x158
	bool m_clientHidden = false; ///< lane CHAT-1
	bool m_hasLightDraw = false;      ///< lane LOCAL-28: an entry is a W3DLightDraw (syncLightHidden has work)
	bool m_logicHiddenForLight = false; ///< lane LOCAL-28: the last synced record's drawableHidden (stepLightDraw keeps the light hidden by it)
	bool m_shadowsEnabled = true; ///< RW Drawable +0x114 bit 2 (TOP20 #24)
	bool m_phantomLook = false;  ///< lane FBSIM-1: pending dozer site, shown with its placement preview
	Fade m_fade; ///< lane PROJ-2
	struct Tint
	{
		TintEnvelope envelope;
		bool requested = false; ///< status bit 0x20
		RGBColor color{ 0.0f, 0.0f, 0.0f };
		unsigned attackFrames = 0, decayFrames = 0, sustainFrames = 0;
		float frequency = 0.0f, amplitude = 0.0f;
		int flashCount = 0;              ///< + 0x168
		std::uint32_t flashColor = 0;    ///< + 0x16C
	};
	std::unique_ptr<Tint> m_tint; ///< lane TINT-1: null until the first request or flash, then kept (RW + 0x68)
	StealthLook::State m_stealth;            ///< lane STEALTHLOOK-1: RW Drawable +0xB4 .. +0xD4, +0x164, +0x358, +0x43E
	bool m_cannotHideByStealth = false;      ///< lane STEALTHLOOK-1: RW +0x3AB, set at construction (GameClient/StealthLook.cpp)
	ObjectID m_stealthParentId = INVALID_ID; ///< lane STEALTHLOOK-1: the imitated parent's object (ObjectSnapshot::stealthParent)
	bool m_buildingEntries = false;                                     ///< lane BUILD-4: the constructor is making the draw modules
	std::vector<std::pair<std::string, bool>> m_pendingModuleRequests; ///< lane BUILD-4: script module requests made meanwhile
	float m_moveSpeed = 0.0f; ///< lane SMOOTH-3: the presented record's moveSpeed (the Distance animations' speed sync)
	DrawableScriptTarget m_scriptTarget; ///< lane FX-3
	// lane PERF-3: the angle whose rotation basis syncFromSnapshot last set and that basis; a render frame that presents the same angle (bit for bit) on that
	// basis skips setOrientation's trigonometry (its result would be these same values)
	const LogicSnapshot *m_syncSnapshot = nullptr; ///< lane PERF-3: setSyncedRecord
	UnsignedInt m_syncFrame = 0;
	const ObjectSnapshot *m_syncRec = nullptr;
	DrawableShroudLook m_shroudLook; ///< lane VISUAL-2
	DrawableGhost m_ghost;           ///< S-561
	void syncGhost(const ObjectSnapshot &rec); ///< with this record's stealth look: syncStealthLook ends with it
	bool m_makesGhost = false;       ///< ShroudManager::makesGhost (set with the kind-of bits)
	EvaSightingMarks m_evaSighting;  ///< EvaSighting.h
	bool m_uncovered = false;        ///< the shroud uncovered it since the last takeUncovered
	bool m_presentedDead = false;
	UnsignedInt m_evaDamageFarFrame = 0; ///< lane EVADAMAGE-1: RW + 0x388
	bool m_zBasisCached = false;
	bool m_reactionMuted = false; ///< lane PERF-HD: see setReactionMuted
	float m_zCachedAngle = 0.0f;
	float m_zCachedBasis[9] = {};
	bool m_flagsDirty = false;           ///< lane ANIM-1: RW Drawable + 0x443
	bool m_hasWeaponTiming = false;      ///< lane ANIM-1: the last flush's weapon cycle (RW 0x4BEE31 reads the object's when the draw applies the flags)
	int m_weaponTimingFrames = 0;
	// LOCAL-25: presentation physics helpers and state (RW 0x67BDC0 / RW 0x67BE90)
	void calcPhysicsXformWheels(const LocomotorTemplate *loco, const ObjectSnapshot &rec, const RenderInterpolation::Pose &pose, PhysicsXformInfo &info);
	void calcPhysicsXformTreads(const LocomotorTemplate *loco, const ObjectSnapshot &rec, const RenderInterpolation::Pose &pose, PhysicsXformInfo &info);
	void calcPhysicsXformHugeFourLegs(const LocomotorTemplate *loco, const ObjectSnapshot &rec, const RenderInterpolation::Pose &pose, PhysicsXformInfo &info);
	void calcPhysicsXformShip(const LocomotorTemplate *loco, const ObjectSnapshot &rec, const RenderInterpolation::Pose &pose, PhysicsXformInfo &info);
	void calcPhysicsXformGiantBird(const LocomotorTemplate *loco, const ObjectSnapshot &rec, const RenderInterpolation::Pose &pose, PhysicsXformInfo &info);

	std::unique_ptr<DrawableLocoInfo> m_locoInfo; ///< +0x13C
	bool m_hasPhysicsXform = false;
	bool m_physicsStepped = false;      ///< a step was made for m_physicsClientFrame
	unsigned m_physicsClientFrame = 0;  ///< retail's stamp at the locomotor info + 0xAC (RW 0x67BE04 / 0x67BE17)
	PhysicsXformInfo m_lastPhysicsInfo;
	float m_presentationBasis[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
	float m_physicsBaseBasis[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 }; ///< the interpolated pose the physics part is applied to
	Coord3D m_physicsBasePosition{ 0.0f, 0.0f, 0.0f };
	void composePhysicsPose(); ///< interpolated x sway (Drawable::m_instance) x physics (docs/MAINLOOP.md 6.5) into the presentation pose
	Coord3D m_presentationPosition;

	struct PendingCapturePresentation
	{
		bool active = false;
		std::vector<DeferredSubObject> subObjects;
		bool hasHouseColor = false;
		std::uint32_t houseColor = 0;
	};
	PendingCapturePresentation m_pendingCapturePresentation;
	void applyCapturePresentationNow(const std::vector<DeferredSubObject> &subObjects, bool hasHouse, std::uint32_t house);
	void setFadeHidden(bool hidden); ///< RW 0x6718FB (bumps the change count when it changes)
};
