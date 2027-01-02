// OpenBFME. GPL-3.0.
//
// ClientEvents (lane SMOOTH-1, stop S-810): what the simulation tells its client, as ordered, data-only events.
//
// The simulation calls ObjectClientHooks (GameLogic/GameLogic.h) at the points where ZH / RotWK call the Drawable directly: the object's creation
// (RW 0x628882 sendObjectCreated: the drawable is made and bound), its destruction, every changed model condition bit (ZH Object::setModelConditionFlags
// -> Drawable), the module / sub object visibility requests of upgrades and Lua (RW 0x6789B4 / 0x672823), and the map placement of a map object.
// ClientEventRecorder implements the hooks by appending one event per call, numbered (logic frame, sequence) in call order, holding only owned data
// (object ids, template pointers - immutable for the loaded game -, flags, names), never an Object pointer. The render side applies the events in
// sequence, each exactly once (DrawableManager::applyEvents), on its own thread and at its own time.
//
// The one hook that answers the simulation, showModule, answers from the template's draw module tags: the drawable makes every draw module of its
// template (RW 0x679FD7, S-114) and RW 0x6789B4 returns true when one of them has the tag, so the template gives the same answer the drawable would,
// independent of when (or whether) a renderer consumed the creation event.
//
// INFERENCE (port structure, not a retail fact): retail calls the drawable synchronously on one thread; the event order here is that call order, so a
// renderer that applies every event in sequence reaches the state retail's drawable had after the same calls.
//
// Lane ANIM-1, TARGET: a model condition change does NOT reach the draw modules at once. RW 0x68D607 hands the object's whole new flag set to
// Drawable::replaceModelConditionFlags (RW 0x679512), which stores it (+0x258) and sets the dirty byte +0x443; the draw modules' replaceModelConditionState
// runs when the dirty flags are flushed: in Drawable::updateDrawable on the first client frame of a logic frame (RW 0x6759C4 .. 0x675A11, gated by
// RW 0x63252F), before a bone query (RW 0x674673 / 0x6756A1 / 0x674B1F) and where the logic calls RW 0x67449C (the pre-fire RW 0x69213E, object creation
// paths). So MODEL_CONDITION only updates the drawable's flags and MODEL_FLUSH applies them: one draw state selection per logic frame with the frame's
// net flags, not one per changed bit (a cleared FIRING bit and a set RELOADING bit used to select the idle state in between).

#pragma once

#include "Common/GameCommon.h"
#include "GameClient/ObserverMetrics.h"
#include "Common/INIDataTypes.h"
#include "Common/ModelState.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/ObjectTypes.h"
#include "GameLogic/Object/EvaDamageNotice.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameClient/DrawableScriptTarget.h"
#include "GameClient/ObserverTimeline.h"

#include <array>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

class ThingTemplate;
struct MapObjectDrawable;
struct LogicSnapshot;

struct ClientEvent
{
	enum Kind : std::uint8_t
	{
		CREATED,         ///< tmpl, flags (time of day / weather), house colour, position, angle
		DESTROYED,
		MODEL_CONDITION, ///< bit, on
		SHOW_MODULE,     ///< name (the module tag), visible, permanent
		UPGRADE_TEXTURE, ///< upgrade texture and excluded subobjects
		SHOW_SUB_OBJECT, ///< name, visible, permanent
		PLACEMENT,       ///< flags (when setFlags), scale (when setScale), mirror
		REPLACED,        ///< lane STEALTH-2 (RW 0x776F03): the drawable made again as CREATED's fields say (tmpl: the look, flags: the object's conditions)
		MODEL_FLUSH,     ///< lane ANIM-1 (RW 0x67449C / 0x6759C4): the drawable's changed flags reach its draw modules; scriptTarget, weapon timing
		FADE_IN,         ///< lane BUILD-4 (RW 0x670AA2): fadeFrames client frames
		FADE_OUT,        ///< lane PORTERFOG-1 (RW 0x670A50): fadeFrames client frames
		SET_SHADOWS,     ///< TOP20 #24 (RW 0x672D28): shadowsOn
		SET_OPACITY,     ///< lane PORT-46 (RW 0x8B11F0 / 0x8B44F0 / 0x8B1219 / 0x8B125F): opacity, the drawable's + 0xB0
		CUSTOM_COLORS,   ///< lane CAH-2 (RW 0x80AF0B -> 0x6727B0): customKind and customColors, the drawable's house colour set
		HERO_ATTACKED,   ///< RW 0x67B78C: the local hero-select bar's attacked effect
		HERO_FLASH,      ///< RW 0x7BDD7A: name = exact template name, flashFrames = signed client-frame duration
		CAH_STATISTICS,   ///< hero unique id and the matching statistic names, client profile data
		MODEL_CONDITIONS, ///< lane SAVE-4e: flags, the object's whole set stored (Drawable::replaceModelConditionFlags RW 0x679512 takes a whole set)
		EVA_DAMAGED,      ///< lane EVADAMAGE-1 (RW 0x67B4B7's Eva half): position (the object's, + 0x38), eva (the logic's part of the choice)
		DESELECT_LOCAL,   ///< lane POSTERNPLOT-1 (RW 0x85834C): ownerIndex = the object's controlling player at the call (-1: none)
		DESELECT,         ///< RW 0x6257D3 .. 0x6257E8 (GameLogic::deselectObject's client half): the object's drawable leaves the selection
		HERO_NOTICE,      ///< RW 0x6A03A9: name = the notification type (HeroInitialSpawn, HeroRespawn, HeroDeath), ownerIndex = the controlling player at the call (-1: none)
		DRAWABLE_FLASH,   ///< lane TINT-1 (RW 0x7BC068): flashCount and flashColor, the drawable's + 0x168 / + 0x16C
		STOP_SWAY,        ///< RW 0x8ABB78 .. 0x8ABBC4 (StructureToppleUpdate::applyTopplingForce): stops SwayClientUpdate on the drawable
	};
	std::string heroUniqueID;
	std::vector<std::string> heroStatistics;
	Kind kind = CREATED;
	UnsignedInt frame = 0;   ///< the logic frame that made it (0 during the load)
	std::uint32_t seq = 0;   ///< call order over the whole game
	ObjectID object = INVALID_ID;
	int ownerIndex = -1;     ///< DESELECT_LOCAL: the controlling player's index when the logic made the call
	const ThingTemplate *tmpl = nullptr;
	ModelConditionFlags flags;
	bool hasHouseColor = false;
	std::uint32_t houseColor = 0;
	Coord3D position;
	float angle = 0.0f;
	KindOfMaskType kindOf{};   ///< CREATED: the object's KindOf bits (what the device layer asks of a drawable, e.g. INFANTRY's light set)
	// CREATED: the drawable's ClientUpdate / ClientBehavior modules in creation order, resolved on the logic owner (ModuleFactory::resolveClientModule)
	struct ClientModule
	{
		std::string name;
		const ModuleData *data = nullptr;
		ModuleFactory::ResolvedModule resolved;
	};
	std::vector<ClientModule> clientModules;
	bool fromSnapshot = false; ///< CREATED: a loaded save makes the object again (GameLogic::creatingSnapshotObjects)
	int bit = -1;
	bool on = false;
	DrawableScriptTarget scriptTarget; ///< MODEL_FLUSH (lane FX-3 / ANIM-1): the object's target record when the flags reach the draw, for the state scripts they start
	bool hasWeaponTiming = false;      ///< MODEL_FLUSH (lane ANIM-1): the object has a current weapon (RW 0x68B58C(0)); weaponTimingFrames is its cycle
	int weaponTimingFrames = 0;        ///< ObjectWeapons::drawWeaponTimingFrames (RW 0x4BEE31 .. 0x4BEE91), what UseWeaponTiming animations divide by
	TextureSwap textureSwap;
	std::string name;
	bool visible = false, permanent = false;
	// RW 0x4BF1DE -> 0x4BF214: CAPTUREFLAG transition-deferred OnStateEnter sub-objects and house colour.
	struct DeferredSubObject
	{
		std::string name;
		bool visible = false;
		bool permanent = false;
	};
	std::vector<DeferredSubObject> deferredSubObjects;
	bool hasDeferredHouseColor = false;
	std::uint32_t deferredHouseColor = 0;
	bool setFlags = false, setScale = false, mirror = false;
	float scale = 1.0f;
	UnsignedInt fadeFrames = 0;
	bool shadowsOn = true; ///< SET_SHADOWS
	float opacity = 1.0f; ///< SET_OPACITY (lane PORT-46)
	int flashFrames = 0;
	int flashCount = 0;           ///< DRAWABLE_FLASH
	std::uint32_t flashColor = 0; ///< DRAWABLE_FLASH
	int customKind = 0;                             ///< CUSTOM_COLORS (lane CAH-2)
	std::uint32_t customColors[3] = { 0u, 0u, 0u }; ///< CUSTOM_COLORS: ARGB
	std::u16string heroName; ///< HERO_NOTICE: the player's own hero's name (Create-a-Hero), "" for the template's
	std::string heroImage;   ///< HERO_NOTICE: the button image (RW 0x73D0BA)
	EvaDamageNotice eva;                            ///< EVA_DAMAGED (lane EVADAMAGE-1)
};

class ClientEventRecorder : public ObjectClientHooks
{
public:
	explicit ClientEventRecorder(GameLogic &logic) : m_logic(logic) {}
	void observe() { m_observing = true; captureObserverFrame(); }
	void captureObserverFrame() { if (m_observing) { m_metrics.capture(m_logic); } }
	const ObserverMetrics &observerMetrics() const { return m_metrics; }
	void observerEvent(Object &obj, ObserverEvent::Kind kind, const Coord3D *at, const std::string &name, float weight) override;
	const ObserverTimeline &observerTimeline() const { return m_timeline; }

	void objectCreated(Object &obj) override;
	void objectDestroyed(Object &obj) override;
	void modelConditionChanged(Object &obj, int bit, bool on) override;
	void flushModelConditions(Object &obj) override;
	bool showModule(Object &obj, const std::string &tag, bool visible, bool permanent) override;
	void upgradeTexture(Object &obj, const TextureSwap &swap, bool enabled) override;
	void showSubObject(Object &obj, const std::string &name, bool visible, bool permanent) override;
	void replaceDrawable(Object &obj, const ThingTemplate *tmpl, bool hasColor, std::uint32_t color) override;
	void fadeIn(Object &obj, UnsignedInt frames) override;
	void fadeOut(Object &obj, UnsignedInt frames) override;
	void setShadowsEnabled(Object &obj, bool enabled) override;
	void setDrawableOpacity(Object &obj, float opacity) override; // lane PORT-46 (RW 0x8B11F0 / 0x8B44F0)
	void setCustomColors(Object &obj, int kind, std::uint32_t c0, std::uint32_t c1, std::uint32_t c2) override; // lane CAH-2
	void createAHeroKill(Object &killer, Object &victim) override;
	void heroAttacked(Object &obj) override;
	void evaDamaged(Object &obj, const EvaDamageNotice &notice) override; // lane EVADAMAGE-1
	void flashHeroButton(const std::string &templateName, int frames) override;
	void flashDrawable(Object &obj, int count, std::uint32_t color) override; // lane TINT-1 (RW 0x7BC068)
	void deselectLocal(Object &obj) override; // lane POSTERNPLOT-1 (RW 0x85834C)
	void announceBirth(Object &obj) override;
	void announceRespawn(Object &obj) override;
	void announceDeath(Object &obj) override;
	void heroNotice(Object &obj, const char *type); ///< RW 0x6A03A9
	void deselectDrawable(Object &obj) override; // RW 0x6257D3
	void stopSway(Object &obj) override;      // RW 0x8ABB78 .. 0x8ABBC4 (StructureToppleUpdate)
	// MapObjectLoop's afterCreate for a map object (DrawableManager::applyPlacement): the client part of the placement
	void placement(Object &obj, const MapObjectDrawable &placement);
	// lane SAVE-4e: a snapshot load set the object's model conditions without the hooks (Object::xfer): its whole set goes to the drawable
	// (MODEL_CONDITIONS), then a flush (MODEL_FLUSH), so the drawable shows the loaded state. Not a retail path (retail's load makes the drawables
	// from the loaded objects, ZH GameClient::xfer): INFERENCE that the stored set + flush gives the same draw state
	void loadedObjects(); ///< every object of the loaded world, after the parts requests their construction left in the queue are dropped (S-5011)
	void loadedObject(Object &obj);

	// Presentation only. Resolve idle horde members before publishing the frame.
	void resolveMemberWalks(const LogicSnapshot &snapshot);

	// the events since the last take, in order (called by the simulation owner when it publishes a frame). Lane ANIM-1: with `endOfFrame` the objects whose
	// flags changed since their last flush get their MODEL_FLUSH first, in the order of their first change (the end of the logic frame: RW 0x6759C4); the
	// render side's take of what the main thread caused between frames passes false, so the flushes do not depend on when (or whether) it ran
	std::vector<ClientEvent> take(bool endOfFrame = true);
	size_t pending() const { return m_events.size(); }
	std::uint32_t recorded() const { return m_seq; }

	// RW 0x6789B4's answer from the template: a draw module of `tt` has the tag
	static bool templateHasDrawModuleTag(const ThingTemplate &tt, const std::string &tag);

private:
	ClientEvent &push(ClientEvent::Kind kind, const Object &obj);
	void pushFlush(Object &obj);
	// S-090: last flushed capture-flag conditions, separate from the AI snapshot.
	std::map<ObjectID, std::array<std::uint32_t, 19>> m_animationConditions;

	// lane ANIM-1: the objects whose MODEL_CONDITION events have not been flushed (RW Drawable + 0x443), in the order of their first change
	// (a flush or a destroy drops an object by erasing its mark, O(1); its m_dirty entry stays behind, stale, and only entries whose mark is the object's current
	// one count: a drawable dirtied again after a flush is in the order of that new change, as when the entry was erased)
	struct DirtyEntry
	{
		ObjectID id;
		std::uint32_t mark;
	};
	std::set<ObjectID> m_waitingMembers; // client only, restored on the first step or change of order
	std::vector<DirtyEntry> m_dirty;
	std::unordered_map<ObjectID, std::uint32_t> m_dirtyMark; // the dirty objects -> the mark of their live m_dirty entry
	std::uint32_t m_nextDirtyMark = 0;
	bool undirty(ObjectID id); ///< false when `id` was not dirty

	GameLogic &m_logic;
	bool m_observing = false;
	ObserverTimeline m_timeline;
	ObserverMetrics m_metrics;
	std::vector<ClientEvent> m_events;
	static constexpr std::size_t kReservedEvents = 65536; ///< lane UBER-MT: the most take() makes room for ahead
	std::uint32_t m_seq = 0;
};
