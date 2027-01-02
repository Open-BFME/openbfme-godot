// OpenBFME. GPL-3.0.
//
// DrawableManager: the client side of object creation and destruction (ZH GameClient / TheGameClient::friend_createDrawable, lane LOGIC-1).
// It implements ObjectClientHooks: GameLogic calls objectCreated from Object::initObject (RW 0x628882 sendObjectCreated), the manager makes the
// Drawable, binds it to the object (Object::friend_bindToDrawable) and queues a "created" event for the device layer; objectDestroyed (from
// ~Object) drops the drawable and queues "destroyed". The device layer (GodotDevice/GodotGameWorld) reads the events, keeps one instance per
// model draw and, each render frame, calls advance (animations), syncTransforms (interpolated poses) and reads the draws.
//
// What a new drawable starts with: the model condition flags of GameLogicSettings (NIGHT when the map's time of day is night and
// ForceModelsToFollowTimeOfDay, SNOW likewise; ZH Object::friend_bindToDrawable), the template Scale, and the owner player's colour. The map
// object loop then applies the per object overrides (MapObjectLoop's afterCreate callback). Problems are collected, classified as
// GameClient/MapObjectRuntime does (retail data defects such as an animation no archive holds are counted, not errors), and reported.

#pragma once

#include "GameClient/ClientEvents.h"
#include "GameClient/AnimationSoundClientBehavior.h"
#include "GameClient/ModelConditionAudioLoopClientBehavior.h"
#include "GameClient/TerrainResourceClientBehavior.h"
#include "GameClient/Drawable.h"
#include "GameClient/EvaDamage.h"
#include "GameClient/LogicSnapshot.h"
#include "GameClient/MapObjectDrawables.h"
#include "GameLogic/GameLogic.h"

#include <map>
#include <memory>
#include <set>
#include <string>
#include <functional>
#include <unordered_map>
#include <utility>
#include <vector>

class Radar;

// SMOOTH-1 (S-810): the manager lives on the render side. It no longer implements ObjectClientHooks: the simulation's calls are recorded as ordered
// ClientEvents (GameClient/ClientEvents.h) and applied here in sequence, exactly once (applyEvents); the poses come from a completed frame's snapshot
// (syncTransforms). It never touches an Object.
class DrawableManager
{
public:
	DrawableManager(WW3DAssetManager &assets, GameLogic &logic); ///< the logic gives the module factory (immutable registries) only
	~DrawableManager();

	// the simulation's client events, in order: creation, destruction, model conditions, module / sub object visibility, placement
	void applyEvents(const std::vector<ClientEvent> &events);
	void setHeroAttackedHandler(std::function<void(ObjectID)> handler) { m_heroAttackedHandler = std::move(handler); }
	// lane EVADAMAGE-1: what the EVA_DAMAGED events did (EvaDamage::apply)
	const EvaDamage::Stats &evaDamageStats() const { return m_evaDamage; }
	void setHeroFlashHandler(std::function<void(const std::string &, int)> handler) { m_heroFlashHandler = std::move(handler); }
	// lane POSTERNPLOT-1: DESELECT_LOCAL (object id, the owner's player index at the call)
	void setDeselectLocalHandler(std::function<void(ObjectID, int ownerIndex, UnsignedInt frame)> handler) { m_deselectLocalHandler = std::move(handler); }
	void setDeselectHandler(std::function<void(ObjectID, UnsignedInt frame)> handler) { m_deselectHandler = std::move(handler); } // DESELECT; frame: the event's
	// HERO_NOTICE (RW 0x6A03A9)
	void setHeroNoticeHandler(std::function<void(const ClientEvent &)> handler) { m_heroNoticeHandler = std::move(handler); }
	size_t eventsApplied() const { return m_eventsApplied; }

	Drawable *find(DrawableID id) const { return id >= 1 && id < m_slots.size() ? m_slots[id].get() : nullptr; }
	Drawable *findByObject(ObjectID id) const;
	// lane TINT-1: an FXList's TintDrawable on the object's drawable (GameClient/TintEnvelope.h). The effects of a logic frame play before that frame is
	// presented, so an object made in it has no drawable yet: its tint waits for the drawable (a second of client frames at most)
	void requestTint(ObjectID object, const RGBColor &color, unsigned attackFrames, unsigned decayFrames, unsigned sustainFrames, float frequency, float amplitude);
	void dropWaitingTints() { m_waitingTints.clear(); } ///< a loaded snapshot: the ids name other objects
	void flashDrawable(ObjectID object, int count, std::uint32_t color); ///< lane TINT-1: Drawable::setFlash on the object's drawable (none: nothing, RW 0x7BC035)
	// RW 0x71D18F: the ControlBar's DRAWABLE_ONLY marker has no simulation object (and is not saved).
	// Client modules require resolution; without the factory this entry point reports them as unsupported instead of dropping them. With it (the logic held:
	// ModuleFactory::findClientModule) the drawable has them, and its maker gives them their client updates.
	Drawable *createClientDrawable(const ThingTemplate &tt, const ModuleFactory *modules = nullptr);
	void destroyClientDrawable(DrawableID id);
	size_t dependencyUpdates() const { return m_dependencyUpdates; } ///< lane COMBAT-4 (RW 0x4BF2D8)
	size_t liveCount() const { return m_live; }
	// S-561: the drawable is gone with its object, its picture is not: the building died in the fog and the viewer still remembers it. Its "destroyed"
	// event comes with the first presented snapshot that does not list the ghost (at once for a building that died in sight)
	bool isOrphanGhost(DrawableID id) const;
	// ids are 1, 2, 3 ... in creation order; a destroyed id is never reused. Slot 0 is unused.
	size_t slotCount() const { return m_slots.size(); }
	// lane FX-2: the client effect player the draw modules call (null uninstalls)
	void setFXHost(DrawableFXHost *host) { m_services.fx = host; }
	// lane BUILD-5: the services the game's drawables share (the placement ghost's drawables are made with them, as RotWK's ThingFactory::newDrawable does)
	DrawServices &services() { return m_services; }
	// lane AUDIO-4: TheAnimationSoundModuleManager of these drawables (run at the end of syncTransforms, after the animations advanced)
	AnimationSoundModuleManager &animationSounds() { return m_animationSounds; }
	ModelConditionAudioLoops &audioLoops() { return m_audioLoops; }
	TerrainResourceClaimUsers &resourceClaimUsers() { return m_resourceClaimUsers; }
	// lane PERF-3: syncTransforms runs each drawable's prepareSync on the client job pool (default); false: the loop of syncFromSnapshot in slot order, the
	// reference the determinism test compares with
	void setParallelSync(bool on) { m_parallelSync = on; }
	// below this many slots the parallel part runs as one chunk on the calling thread (default 512; the determinism test sets 0 to cut 64-slot chunks)
	void setParallelSyncMinimum(size_t slots) { m_parallelSyncMinimum = slots; }

	struct Event
	{
		bool created = true;
		DrawableID id = 0;
	};
	// the created / destroyed events since the last call, in order
	std::vector<Event> takeEvents();

	// render side: animations by elapsed render milliseconds, then the interpolated poses (alpha in [0, 1))
	void advance(double elapsedMs);
	void syncTransforms(const LogicSnapshot &snapshot, double alpha, bool interpolate);
	// Wave 2 (#642): drives pending EvaAnnounceClientCreate ClientUpdate modules (BFME2 0x004C9A82). `presented`: the snapshot the device draws; what its shroud
	// hides counts as hidden only while that shroud is displayed (ShroudView::displayed)
	void updateEvaAnnouncements(GameLogic &logic, const Player *localPlayer, const LogicSnapshot *presented,
		const std::function<void(const std::string &, const Coord3D *)> &reportEva = {});

	// the RadarMarkerClientUpdate modules' client update (RW 0x8CE116 / BFME2 0x8C9CF7) on the HUD's radar
	void updateRadarMarkers(Radar &radar);

	struct Report
	{
		size_t created = 0, destroyed = 0, live = 0;
		size_t modelDraws = 0, animatedModelDraws = 0, staticModelDraws = 0, staticModels = 0, notDrawnEntries = 0;
		std::map<std::string, size_t> unportedClientModules;      ///< live ClientUpdate / ClientBehavior modules that are UnportedDrawableModules, by class (stop S-140)
		size_t modelsShown = 0;                                    ///< entries that show a model right now (model draws with a model + static models), not counting
		                                                           ///< a drawable the presented snapshot hides (Drawable::presentedLook without the shroud)
		std::map<std::string, size_t> byDrawClass;                 ///< entries per draw class
		std::map<std::string, size_t> distinctModels;              ///< lower-case model name -> entries (the first model of each entry)
		std::vector<std::string> errors;
		std::map<std::string, size_t> dataDefects, hideMisses;
		std::vector<std::string> stops;
		size_t scriptsRun = 0;
	};
	// presented: the snapshot the device draws (LiveGame::presentedSnapshot); a drawable it hides (the logic's drawable-hidden flag, stealth) shows no model
	Report report(const LogicSnapshot *presented = nullptr) const;
	// MapObjectLoop's afterCreate: the per object overrides of the map (initial model condition flags incl. objectTime / objectWeather, the
	// prototype scale of a directly placed object (not of a horde's member: it keeps its template's), the mirror flag)
	static void applyPlacement(Object &obj, const MapObjectDrawable &placement);
	// the S-151 line and the stops of the draw runtime that were hit
	static std::string interpolationStopLine();
	// lane PROJ-2: the S-1001 line (GameClient/DrawableFade)
	static std::string fadeStopLine();
	// lane ANIM-1: the S-1583 line (the drawable's model condition flush points this port does not reproduce)
	static std::string flushStopLine();
	// lane BUILD-4: the S-1520 line (a wall span's fade-in and the draw scripts' module visibility)
	static std::string wallFadeStopLine();
	static std::string textureSwapStopLine(); // community PR #37: S-5015

private:
	// What the draw runtimes of drawables said: classified (classifyDrawMessage), counted, never dropped. The runtime of a live drawable keeps
	// collecting (the OnCreated hooks hide sub objects after the drawable exists), so a drawable's part is read when it dies and at report().
	struct Sink
	{
		std::vector<std::string> errors;
		std::map<std::string, size_t> dataDefects, hideMisses;
		std::set<std::string> stopKeys;
		std::vector<std::string> stops;
		void message(const std::string &object, const std::string &className, const std::string &text);
	};
	static void collect(const Drawable &d, Sink &sink);
	static W3DLuaDrawScriptHost::Options hostOptions(const std::uint32_t &frame);
	void created(const ClientEvent &ev);
	void destroyed(const ClientEvent &ev);
	std::map<ObjectID, DrawableID> m_orphanGhosts; ///< S-561
	void releaseOrphanGhosts(const LogicSnapshot &snapshot);

	std::uint32_t m_scriptFrame = 0; ///< the frame the drawable Lua state reports (before m_services: its options point here)
	bool m_parallelSync = true;
	size_t m_parallelSyncMinimum = 512;
	std::vector<Drawable::SyncPrep> m_syncScratch; ///< lane PERF-3: syncTransforms' per-slot results of the parallel part (kept: no allocation per frame)
	std::vector<std::uint8_t> m_advancedScratch;   ///< lane PERF-HD: per slot, what the job pool did not finish of advance (AdvanceWork)
	/// Per slot, what is left for the ordered part of syncTransforms. Most drawables only tell their footstep module that they moved: it is found on the
	/// job pool, so the ordered part need not go through the drawable for it
	struct OrderedSync
	{
		AnimationSoundClientBehavior *listener = nullptr;
		bool full = false; ///< more than that: the drawable's own steps
	};
	std::vector<OrderedSync> m_orderedScratch;
	std::vector<std::uint8_t> m_containedScratch;  ///< lane PERF-HD: per slot, its record has a container (found on the job pool before the dependency flags)
	AnimationSoundModuleManager m_animationSounds; ///< lane AUDIO-4 (before the drawables: their modules leave its lists when they go)
	ModelConditionAudioLoops m_audioLoops;         ///< before the drawables, as m_animationSounds
	TerrainResourceClaimUsers m_resourceClaimUsers; ///< likewise
	DrawServices m_services;
	// lane PERF-CLIENT: object id -> drawable id (0: none), indexed by the object id (ids are small and dense: GameLogic hands them out in order); was a
	// std::map searched per lookup (the audio, the HUD's horde anchors, the dependency flags: tens of thousands a frame in a battle)
	std::vector<DrawableID> m_byObject;
	std::unordered_map<ObjectID, DrawableID> m_byObjectFar; ///< ids at or beyond kDenseObjectIds (a saved game's ids are kept: never expected so far)
	static constexpr ObjectID kDenseObjectIds = 1u << 22;
	void bindObject(ObjectID object, DrawableID id); ///< id 0 unbinds
	std::function<void(ObjectID)> m_heroAttackedHandler;
	EvaDamage::Stats m_evaDamage; ///< lane EVADAMAGE-1
	EvaDamage::TemplateCache m_evaTemplates;
	std::function<void(const std::string &, int)> m_heroFlashHandler;
	std::function<void(ObjectID, int, UnsignedInt)> m_deselectLocalHandler;
	std::function<void(ObjectID, UnsignedInt)> m_deselectHandler;
	std::function<void(const ClientEvent &)> m_heroNoticeHandler;
	size_t m_dependencyUpdates = 0; ///< lane COMBAT-4: dependent drawables whose shared flags changed (RW 0x4BF2D8)
	std::uint32_t m_nextSeq = 0;
	size_t m_eventsApplied = 0;
	std::vector<DrawableID> m_swayDrawables; ///< Wave 2 (#642): drawables with active SwayClientUpdate modules
	bool m_swayStepped = false;              ///< whether m_swayClientFrame is set
	unsigned m_swayClientFrame = 0;          ///< the client frame of the last sway step (one step per client frame)
	std::vector<DrawableID> m_pendingEvaAnnounces; ///< Wave 2 (#642): drawables with pending EvaAnnounceClientCreate modules
	std::vector<DrawableID> m_radarMarkerDrawables; ///< drawables with a RadarMarkerClientUpdate
	bool m_evaNotResumed = false; ///< a loaded save made such a drawable: S-7780 is to be noted
	void advanceClientFrame(double elapsedMs); ///< LOCAL-25: the 30 Hz client frame step (DrawablePhysics.cpp, client only)
	void stepTints(); ///< lane TINT-1: one client frame of every tinted drawable (TintEnvelope.cpp)
	std::vector<DrawableID> m_tinted;
	void noteTinted(DrawableID id);
	struct WaitingTint
	{
		ObjectID object = INVALID_ID;
		RGBColor color{ 0.0f, 0.0f, 0.0f };
		unsigned attackFrames = 0, decayFrames = 0, sustainFrames = 0;
		float frequency = 0.0f, amplitude = 0.0f;
		unsigned clientFrames = 0; ///< waited so far
	};
	std::vector<WaitingTint> m_waitingTints;
	void takeWaitingTint(ObjectID object);
	double m_clientClockMs = 0.0;
	unsigned m_clientFrame = 0; ///< LOCAL-25: the shared client frame counter the presentation physics steps by
	std::vector<std::unique_ptr<Drawable>> m_slots; ///< index = drawable id
	size_t m_live = 0;
	size_t m_created = 0, m_destroyed = 0;
	std::vector<Event> m_events;
	Sink m_sink; ///< the drawables that are gone, and the problems of the constructors
	std::map<std::string, bool> m_modelExists; ///< lower-case model name -> registered in the archives
};
