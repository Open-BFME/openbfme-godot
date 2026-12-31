// OpenBFME. GPL-3.0.
//
// ClientEventRecorder (lane SMOOTH-1): see ClientEvents.h. Runs on the simulation owner's thread; it reads the object (template, owner, transform)
// and writes only its own event list, never simulation state.

#include "GameClient/ClientEvents.h"
#include "GameClient/InGameHeroSelect.h"
#include "GameClient/LogicSnapshot.h"
#include "GameLogic/Module/AIUpdate.h"

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "GameLogic/CreateAHeroSystem.h"
#include "GameLogic/Economy.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameClient/MapObjectDrawables.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/Object/DrawableParts.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"

void ClientEventRecorder::observerEvent(Object &obj, ObserverEvent::Kind kind, const Coord3D *at, const std::string &name, float weight)
{
	if (!m_observing)
	{
		return;
	}
	ObserverEvent event;
	event.kind = kind;
	event.frame = m_logic.getFrame();
	event.object = obj.getID();
	event.player = obj.getControllingPlayer() ? obj.getControllingPlayer()->getPlayerIndex() : -1;
	event.position = at ? *at : *obj.getPosition();
	event.name = name.empty() ? obj.getTemplate()->getName() : name;
	event.hero = obj.isKindOfName("HERO");
	event.structure = obj.isKindOfName("STRUCTURE");
	event.base = obj.isKindOfName("COMMANDCENTER") || obj.isKindOfName("CASTLE_KEEP");
	event.weight = weight;
	m_timeline.add(event);
}

ClientEvent &ClientEventRecorder::push(ClientEvent::Kind kind, const Object &obj)
{
	m_events.emplace_back();
	ClientEvent &e = m_events.back();
	e.kind = kind;
	e.frame = m_logic.getFrame();
	e.seq = m_seq++;
	e.object = obj.getID();
	return e;
}

static void addObjectConditions(ModelConditionFlags &conditions, const Object &obj)
{
	const Object::ModelConditionBits &carried = obj.getModelConditionBits();
	std::uint32_t *flags = conditions.words();
	for (int w = 0; w < ModelConditionFlags::NUM_WORDS && w < (int)carried.size(); ++w)
	{
		flags[w] |= carried[w];
	}
}

void ClientEventRecorder::objectCreated(Object &obj)
{
	if (obj.isKindOfName("CAPTUREFLAG")) m_animationConditions[obj.getID()] = obj.getModelConditionBits();
	ClientEvent &e = push(ClientEvent::CREATED, obj);
	e.fromSnapshot = m_logic.creatingSnapshotObjects();
	e.tmpl = obj.getTemplate();
	// RW 0x690F02 Object::friend_bindToDrawable: the new drawable takes the object's WHOLE model condition set at bind time — one
	// buffer of bits to set and one of bits to clear (RW 0x690F22 / 0x690F2E: two 0x4C-byte sets), filled from the object's own bits
	// (RW 0x690F40 .. 0x690F89: for each of the 0x68 slots the table RW 0xC16958 maps to a drawable bit, -1 for none) — and then handed
	// to RW 0x68D607 -> RW 0x679512 (RW 0x690FD5 .. 0x690FE2). Without it a condition the object already carried before its drawable
	// existed (set in the constructor / onCreate, RW 0x6D168B's steps 2 and 3, before sendObjectCreated RW 0x628882 in step 4) never
	// reaches the draw modules at all: the drawable shows the default state until the next change of that bit.
	addObjectConditions(e.flags, obj);
	// the same call's time-of-day and weather part (RW 0x690F8B .. 0x690FD0): NIGHT when GlobalData + 0x13E (forceModelsToFollowTimeOfDay)
	// holds and + 0x134 == 4; SNOW when + 0x13F and + 0x138 == 1
	const GameLogicSettings &settings = m_logic.settings();
	if (settings.forceModelsToFollowTimeOfDay && settings.night)
	{
		e.flags.set(ModelCondition::indexOf("NIGHT"));
	}
	if (settings.forceModelsToFollowWeather && settings.snowy)
	{
		e.flags.set(ModelCondition::indexOf("SNOW"));
	}
	if (const Player *p = obj.getControllingPlayer())
	{
		if (p->hasTeamColor())
		{
			e.hasHouseColor = true;
			// lane WEATHER-1: Drawable::friend_bindToObject (RW 0x674566) colours the drawable with Object::getNightIndicatorColor (RW 0x68B71F: the
			// player's + 0x2A4) when TheGlobalData's time of day is NIGHT (+ 0x134 == 4), else getIndicatorColor (RW 0x68B6F5, + 0x2A0)
			e.houseColor = settings.night ? p->getPlayerNightColor() : p->getPlayerColor();
		}
	}
	// the client modules of the drawable, resolved here on the logic owner in the drawable's creation order (review r2: the render side must not
	// intern into the logic's name keys or count in its factory; the key allocation order is the one the synchronous drawable constructor had)
	for (ModuleType type : { MODULETYPE_CLIENT_UPDATE, MODULETYPE_CLIENT_BEHAVIOR })
	{
		for (const ThingTemplate::Nugget &n : obj.getTemplate()->moduleList(type).nuggets())
		{
			ClientEvent::ClientModule cm;
			cm.name = n.name;
			cm.data = n.data.get();
			cm.resolved = m_logic.modules().resolveClientModule(n.name, type);
			e.clientModules.push_back(std::move(cm));
		}
	}
	e.position = *obj.getPosition();
	e.kindOf = obj.getKindOf();
	e.angle = obj.getOrientation();
	obj.friend_bindToClient(this);
}

void ClientEventRecorder::objectDestroyed(Object &obj)
{
	m_waitingMembers.erase(obj.getID());
	m_animationConditions.erase(obj.getID());
	if (obj.clientHooks() != this)
	{
		return; // never bound (the object died before it was announced)
	}
	undirty(obj.getID()); // lane ANIM-1: a drawable that goes needs no flush
	push(ClientEvent::DESTROYED, obj);
}

// lane STEALTH-2 (RW 0x776F03): the drawable of `tmpl` replaces the object's, with the object's model conditions (RW 0x444D7D / 0x68D64A), position and angle
void ClientEventRecorder::fadeIn(Object &obj, UnsignedInt frames)
{
	ClientEvent &e = push(ClientEvent::FADE_IN, obj);
	e.fadeFrames = frames;
}

void ClientEventRecorder::fadeOut(Object &obj, UnsignedInt frames)
{
	ClientEvent &e = push(ClientEvent::FADE_OUT, obj);
	e.fadeFrames = frames;
}

void ClientEventRecorder::setShadowsEnabled(Object &obj, bool enabled)
{
	ClientEvent &e = push(ClientEvent::SET_SHADOWS, obj);
	e.shadowsOn = enabled;
}

// lane PORT-46 (RW 0x8B11F0 / 0x8B44F0, reset by RW 0x8B1219 / 0x8B125F): the ability module's opacity for this frame -> Drawable::setDrawableOpacity
// (drawable + 0xB0). Retail writes the drawable directly from the logic frame; the port's client applies the event on its own thread (INFERENCE, S-810)
void ClientEventRecorder::setDrawableOpacity(Object &obj, float opacity)
{
	ClientEvent &e = push(ClientEvent::SET_OPACITY, obj);
	e.opacity = opacity;
}

void ClientEventRecorder::setCustomColors(Object &obj, int kind, std::uint32_t c0, std::uint32_t c1, std::uint32_t c2)
{
	ClientEvent &e = push(ClientEvent::CUSTOM_COLORS, obj);
	e.customKind = kind;
	e.customColors[0] = c0;
	e.customColors[1] = c1;
	e.customColors[2] = c2;
}

void ClientEventRecorder::heroAttacked(Object &obj)
{
	push(ClientEvent::HERO_ATTACKED, obj);
}

// lane EVADAMAGE-1: RW 0x67B4B7's Eva half, the logic's part (EvaDamageNotice.h); the report goes to TheEva at the object's position (+ 0x38)
void ClientEventRecorder::evaDamaged(Object &obj, const EvaDamageNotice &notice)
{
	ClientEvent &e = push(ClientEvent::EVA_DAMAGED, obj);
	e.position = *obj.getPosition();
	e.eva = notice;
}

// lane POSTERNPLOT-1 (RW 0x85834C .. 0x858389): retail tests the local player at the call; the event keeps the owner of that moment for the client's test
void ClientEventRecorder::deselectLocal(Object &obj)
{
	ClientEvent &e = push(ClientEvent::DESELECT_LOCAL, obj);
	const Player *owner = obj.getControllingPlayer();
	e.ownerIndex = owner ? owner->getPlayerIndex() : -1;
}

// RW 0x6A03A9 (from RW 0x6A1C9E / 0x6A1CC0 / 0x6A1CE2): only a template of kind HERO (its KindOf + 0x108, bit 90) is announced. Retail tests the local player at the
// call; the event keeps the controlling player of that moment for the client's test
void ClientEventRecorder::heroNotice(Object &obj, const char *type)
{
	if (!obj.isKindOfName("HERO"))
	{
		return;
	}
	ClientEvent &e = push(ClientEvent::HERO_NOTICE, obj);
	e.name = type;
	const Player *owner = obj.getControllingPlayer();
	e.ownerIndex = owner ? owner->getPlayerIndex() : -1;
	// the name (RW 0x68FA0F) and the image (RW 0x73D0BA) are taken at the call: the object may be gone when the client reads the event
	e.tmpl = obj.getTemplate();
	e.heroImage = InGameHeroSelect::buttonImage(obj);
	if (owner && obj.isKindOfName("CREATE_A_HERO"))
	{
		if (const CreateAHeroHero *own = m_logic.createAHeroes().heroOf(*owner))
		{
			e.heroName = own->name;
		}
	}
}

void ClientEventRecorder::announceBirth(Object &obj)
{
	heroNotice(obj, "HeroInitialSpawn");
}

void ClientEventRecorder::announceRespawn(Object &obj)
{
	heroNotice(obj, "HeroRespawn");
}

void ClientEventRecorder::announceDeath(Object &obj)
{
	heroNotice(obj, "HeroDeath");
}

void ClientEventRecorder::stopSway(Object &obj)
{
	push(ClientEvent::STOP_SWAY, obj);
}

void ClientEventRecorder::flashHeroButton(const std::string &templateName, int frames)
{
	m_events.emplace_back();
	ClientEvent &e = m_events.back();
	e.kind = ClientEvent::HERO_FLASH;
	e.frame = m_logic.getFrame();
	e.seq = m_seq++;
	e.name = templateName;
	e.flashFrames = frames;
}

void ClientEventRecorder::flashDrawable(Object &obj, int count, std::uint32_t color)
{
	ClientEvent &e = push(ClientEvent::DRAWABLE_FLASH, obj);
	e.flashCount = count;
	e.flashColor = color;
}

void ClientEventRecorder::replaceDrawable(Object &obj, const ThingTemplate *tmpl, bool hasColor, std::uint32_t color)
{
	if (!tmpl)
	{
		return;
	}
	ClientEvent &e = push(ClientEvent::REPLACED, obj);
	if (obj.drawableParts())
	{
		obj.friend_drawableParts() = DrawableParts(); // the new drawable starts without the old one's requests
	}
	e.tmpl = tmpl;
	for (int bit = 0; bit < 19 * 32 && bit < e.flags.size(); ++bit)
	{
		if (obj.testModelCondition(bit))
		{
			e.flags.set(bit);
		}
	}
	e.hasHouseColor = hasColor;
	e.houseColor = color;
	for (ModuleType type : { MODULETYPE_CLIENT_UPDATE, MODULETYPE_CLIENT_BEHAVIOR })
	{
		for (const ThingTemplate::Nugget &n : tmpl->moduleList(type).nuggets())
		{
			ClientEvent::ClientModule cm;
			cm.name = n.name;
			cm.data = n.data.get();
			cm.resolved = m_logic.modules().resolveClientModule(n.name, type);
			e.clientModules.push_back(std::move(cm));
		}
	}
	e.position = *obj.getPosition();
	e.kindOf = obj.getKindOf();
	e.angle = obj.getOrientation();
}

void ClientEventRecorder::modelConditionChanged(Object &obj, int bit, bool on)
{
	ClientEvent &e = push(ClientEvent::MODEL_CONDITION, obj);
	e.bit = bit;
	e.on = on;
	if (m_dirtyMark.try_emplace(obj.getID(), m_nextDirtyMark).second) // lane ANIM-1: RW 0x679612 .. 0x67961F, the drawable is dirty until its flags are flushed
	{
		m_dirty.push_back({ obj.getID(), m_nextDirtyMark++ });
	}
}

bool ClientEventRecorder::undirty(ObjectID id)
{
	const auto it = m_dirtyMark.find(id);
	if (it == m_dirtyMark.end())
	{
		return false;
	}
	m_dirtyMark.erase(it); // its m_dirty entry is stale from here
	return true;
}

// lane ANIM-1: the flush of one drawable (RW 0x67449C with force 0: nothing when it is not dirty)
void ClientEventRecorder::flushModelConditions(Object &obj)
{
	if (!undirty(obj.getID()))
	{
		return;
	}
	pushFlush(obj);
}

void ClientEventRecorder::loadedObjects()
{
	// S-5011: the load built its objects anew, and their construction may have asked for lasting parts; for an object whose block has the saved requests those
	// are the state (a request undone in the saved game is not among them), so the construction's go. The queue's numbers stay without a gap
	size_t kept = 0;
	const std::uint32_t first = m_seq - (std::uint32_t)m_events.size();
	for (size_t i = 0; i < m_events.size(); ++i)
	{
		const ClientEvent &e = m_events[i];
		if (e.kind == ClientEvent::SHOW_MODULE || (e.kind == ClientEvent::SHOW_SUB_OBJECT && e.permanent) || e.kind == ClientEvent::UPGRADE_TEXTURE)
		{
			const Object *o = m_logic.findObjectByID(e.object);
			if (o && o->drawableParts())
			{
				continue;
			}
		}
		if (kept != i)
		{
			m_events[kept] = std::move(m_events[i]);
		}
		m_events[kept].seq = first + (std::uint32_t)kept;
		++kept;
	}
	m_events.resize(kept);
	m_seq = first + (std::uint32_t)kept;
	for (Object *o = m_logic.getFirstObject(); o; o = o->getNextObject())
	{
		loadedObject(*o);
	}
}

void ClientEventRecorder::loadedObject(Object &obj)
{
	m_waitingMembers.erase(obj.getID());
	if (obj.clientHooks() != this)
	{
		return; // never bound
	}
	ClientEvent &e = push(ClientEvent::MODEL_CONDITIONS, obj);
	for (int bit = 0; bit < 19 * 32 && bit < e.flags.size(); ++bit)
	{
		if (obj.testModelCondition(bit))
		{
			e.flags.set(bit);
		}
	}
	undirty(obj.getID()); // the flush below covers the changes recorded before (the O(1) dirty marks, lane BIGBATTLE-1)
	const DrawableParts parts = obj.drawableParts() ? *obj.drawableParts() : DrawableParts();
	pushFlush(obj);
	// S-5011: the lasting parts requests after the flush, so they win over what the entered states' scripts ask, as when they were made in the game
	for (const DrawableParts::Part &p : parts.parts)
	{
		if (p.module)
		{
			showModule(obj, p.name, p.visible, true);
		}
		else
		{
			showSubObject(obj, p.name, p.visible, true);
		}
	}
	for (const TextureSwap &swap : parts.textures)
	{
		upgradeTexture(obj, swap, true);
	}
}

void ClientEventRecorder::pushFlush(Object &obj)
{
	// A move can abort a hero ability before handlePackingProcessing clears
	// its animation bits. finishAbility clears the busy status (RW 0x8530BA).
	// Mirror the phase only while busy, so stopping cannot replay its entry FX.
	// Reassert true on a subsequent cast even if the logic bit never toggled.
	static const int packing = CombatNames::modelCondition("PACKING");
	static const int unpacking = CombatNames::modelCondition("UNPACKING");
	static const int busy = CombatNames::status("SPECIAL_ABILITY_PACKING_UNPACKING_OR_USING");
	if ((obj.testModelCondition(packing) || obj.testModelCondition(unpacking)) && obj.findModule("HeroModeSpecialAbilityUpdate"))
	{
		for (int phase : { packing, unpacking })
		{
			if (!obj.testModelCondition(phase)) continue;
			ClientEvent &phaseEvent = push(ClientEvent::MODEL_CONDITION, obj);
			phaseEvent.bit = phase;
			phaseEvent.on = obj.testStatus(busy);
		}
	}
	static const int captureFlagKind = ObjectTemplateInfoBuilder::kindOfIndex("CAPTUREFLAG");
	const bool captureFlag = captureFlagKind >= 0 && obj.isKindOf((unsigned)captureFlagKind);
	bool deferCapturePresentation = false;
	bool recaptureTransition = false;
	std::vector<ClientEvent::DeferredSubObject> deferredSubObjects;
	if (captureFlag)
	{
		auto &before = m_animationConditions[obj.getID()];
		auto bitOn = [](const std::array<std::uint32_t, 19> &bits, int bit) {
			return (bits[(size_t)(bit >> 5)] & (1u << (bit & 31))) != 0;
		};
		// RW 0x4BF1DE -> 0x4BF214: when a captured flag starts a re-capture (CAPTURED -> START_CAPTURE, TRANS_FlagDown)
		// or cancels (CANCEL_CAPTURE, TRANS_FlagDownCancel), OnStateEnter fires after the lowering transition ends.
		constexpr int kMcStartCapture = 0x6E;
		constexpr int kMcCancelCapture = 0x6F;
		constexpr int kMcCaptured = 0x77;
		const bool hadCaptured = bitOn(before, kMcCaptured);
		const bool startingCapture = obj.testModelCondition(kMcStartCapture) && !bitOn(before, kMcStartCapture);
		const bool cancellingCapture = obj.testModelCondition(kMcCancelCapture) && !bitOn(before, kMcCancelCapture);
		recaptureTransition = hadCaptured && startingCapture;
		deferCapturePresentation = hadCaptured && (startingCapture || cancellingCapture);
		const size_t subObjStart = m_events.size();
		const std::uint64_t seqStart = m_seq;
		// Dispatch before pushing the flush: Lua can append subobject events.
		if (before != obj.getModelConditionBits()) m_logic.animationConditionEvents(obj, before);
		before = obj.getModelConditionBits();
		if (deferCapturePresentation && m_events.size() > subObjStart)
		{
			std::vector<ClientEvent> kept;
			kept.reserve(m_events.size() - subObjStart);
			for (size_t i = subObjStart; i < m_events.size(); ++i)
			{
				if (m_events[i].kind == ClientEvent::SHOW_SUB_OBJECT && m_events[i].object == obj.getID())
				{
					deferredSubObjects.push_back({ m_events[i].name, m_events[i].visible, m_events[i].permanent });
				}
				else
				{
					kept.push_back(std::move(m_events[i]));
				}
			}
			m_events.resize(subObjStart);
			m_seq = seqStart;
			for (auto &ev : kept)
			{
				ev.seq = m_seq++;
				m_events.push_back(std::move(ev));
			}
		}
	}
	ClientEvent &e = push(ClientEvent::MODEL_FLUSH, obj);
	if (captureFlag)
	{
		// RW 0x853D31's capture colour: the raising flag belongs visually to the
		// capturer before ownership transfers. Cancel returns to the current owner.
		const Object *capturer = m_logic.findObjectByID(obj.getCapturerID());
		const Player *player = capturer ? capturer->getControllingPlayer() : obj.getControllingPlayer();
		if (deferCapturePresentation)
		{
			e.deferredSubObjects = std::move(deferredSubObjects);
			e.hasDeferredHouseColor = true;
			e.deferredHouseColor = player ? player->getPlayerColor() : 0;
			if (recaptureTransition)
			{
				const Player *owner = obj.getControllingPlayer();
				e.hasHouseColor = true;
				e.houseColor = owner ? owner->getPlayerColor() : 0;
			}
		}
		else
		{
			e.hasHouseColor = true;
			e.houseColor = player ? player->getPlayerColor() : 0;
		}
	}
	e.scriptTarget = DrawableScriptTarget::capture(m_logic, obj); // lane FX-3: what the state scripts this flush starts ask about (RW 0x73667D / 0x734A75)
	if (const ObjectWeapons *w = obj.getWeapons())
	{
		e.hasWeaponTiming = w->drawWeaponTimingFrames(e.weaponTimingFrames); // lane ANIM-1: read when the draw applies the flags (RW 0x4BEE31)
	}
}

bool ClientEventRecorder::templateHasDrawModuleTag(const ThingTemplate &tt, const std::string &tag)
{
	for (const ThingTemplate::Nugget &n : tt.drawModules().nuggets())
	{
		if (n.tag == tag)
		{
			return true;
		}
	}
	return false;
}

bool ClientEventRecorder::showModule(Object &obj, const std::string &tag, bool visible, bool permanent)
{
	if (!templateHasDrawModuleTag(*obj.getTemplate(), tag))
	{
		return false; // RW 0x6789B4: no module has the tag, nothing changes
	}
	ClientEvent &e = push(ClientEvent::SHOW_MODULE, obj);
	e.name = tag;
	e.visible = visible;
	e.permanent = permanent;
	obj.friend_drawableParts().show(true, tag, visible); // S-5011: for the snapshot
	return true;
}

void ClientEventRecorder::showSubObject(Object &obj, const std::string &name, bool visible, bool permanent)
{
	ClientEvent &e = push(ClientEvent::SHOW_SUB_OBJECT, obj);
	e.name = name;
	e.visible = visible;
	e.permanent = permanent;
	if (permanent)
	{
		obj.friend_drawableParts().show(false, name, visible); // S-5011: for the snapshot
	}
}

void ClientEventRecorder::placement(Object &obj, const MapObjectDrawable &placement)
{
	ClientEvent &e = push(ClientEvent::PLACEMENT, obj);
	if (placement.flags.any())
	{
		e.setFlags = true;
		e.flags = placement.flags;
		// PLACEMENT replaces the drawable set after CREATED. Carry the object's bits here too.
		addObjectConditions(e.flags, obj);
	}
	if (obj.getContainedBy() == nullptr)
	{
		e.setScale = true;
		e.scale = placement.scale;
	}
	e.mirror = placement.drawsInMirror;
}

// Enhanced only. A marching or fighting horde can reissue a blocked
// slot order while a soldier waits. Keep that intent in the simulation.
// The drawable waits for a step or a change of activity.
void ClientEventRecorder::resolveMemberWalks(const LogicSnapshot &snapshot)
{
	const bool enhanced = m_logic.uber();
	if (m_waitingMembers.empty() && (!enhanced || m_events.empty())) return;
	static const int moving = AIUpdateInterface::modelConditionBit("MOVING");
	if (moving < 0) return;
	static const int hordeBit = ObjectTemplateInfoBuilder::kindOfIndex("HORDE");
	// Capture flags have gameplay callbacks on flush. Never add a flush for one.
	static const int captureBit = ObjectTemplateInfoBuilder::kindOfIndex("CAPTUREFLAG");
	const auto waiting = [&](const Object &member) {
		const ObjectSnapshot *s = snapshot.find(member.getID());
		const Object *horde = member.getContainedBy();
		if (!s || !horde || s->effectivelyDead || s->teleported ||
			hordeBit < 0 || !horde->isKindOf((unsigned)hordeBit) || !enhanced ||
			(captureBit >= 0 && member.isKindOf((unsigned)captureBit))) return false;
		const auto *ai = member.getAIUpdateInterface();
		const auto *owner = horde->getAIUpdateInterface();
		if (!ai || !owner || ai->isAttacking() || ai->attackMoveActive() || ai->mover().path()) return false;
		// An assault can reissue an explicit melee position every tick.
		// Keep idle explicit poses and turn-in-place animations intact.
		const bool unchanged = s->lastMovedFrame != snapshot.frame;
		if (ai->mover().goalType() == AIGOAL_EXPLICIT) return unchanged && owner->isAttacking();
		if (ai->mover().goalType() != AIGOAL_EXPLICIT_WITH_PATH || owner->attackMoveActive()) return false;
		if (owner->isAttacking()) return unchanged && !ai->isMoving();
		// isMoving can reflect a goal and lastMovedFrame also counts
		// turns. For a formation slot, only a step across the ground
		// warrants playing the walk cycle.
		if (!s->hasRecorded) return unchanged && !ai->isMoving();
		return s->recordedPos.x == s->position.x && s->recordedPos.y == s->position.y;
	};

	for (ClientEvent &e : m_events)
	{
		// Snapshot loads replace all drawable flags together. A soldier
		// already walking in the save may never send another MOVING edge.
		const bool loaded = e.kind == ClientEvent::MODEL_CONDITIONS;
		if (loaded ? !e.flags.test(moving) : (e.kind != ClientEvent::MODEL_CONDITION || e.bit != moving || !e.on)) continue;
		const Object *member = m_logic.findObjectByID(e.object);
		if (member && member->testModelCondition(moving) && waiting(*member))
		{
			if (loaded) e.flags.clearBit(moving);
			else e.on = false;
			m_waitingMembers.insert(e.object);
		}
		else
		{
			m_waitingMembers.erase(e.object); // a new walk order already supplies the event
		}
	}

	// A successful step need not change the simulation flag. In that case
	// the drawable still needs one event to resume. Iterate in object order.
	for (auto it = m_waitingMembers.begin(); it != m_waitingMembers.end();)
	{
		if (Object *member = m_logic.findObjectByID(*it); member && member->testModelCondition(moving))
		{
			if (waiting(*member))
			{
				++it;
				continue;
			}
			modelConditionChanged(*member, moving, true);
		}
		it = m_waitingMembers.erase(it);
	}
}

std::vector<ClientEvent> ClientEventRecorder::take(bool endOfFrame)
{
	// lane ANIM-1: the end of the logic frame, RW 0x6759C4: every dirty drawable's flags reach its draw modules once
	if (endOfFrame)
	{
		// Lua callbacks can append dirty objects; never retain vector iterators (an entry is copied: an append may move the vector)
		for (size_t i = 0; i < m_dirty.size(); ++i)
		{
			const DirtyEntry d = m_dirty[i];
			const auto live = m_dirtyMark.find(d.id);
			if (live == m_dirtyMark.end() || live->second != d.mark)
			{
				continue; // flushed or destroyed since (a later entry, if any, is its live one)
			}
			if (Object *o = m_logic.findObjectByID(d.id))
			{
				pushFlush(*o);
			}
		}
		m_dirty.clear();
		m_dirtyMark.clear();
		m_nextDirtyMark = 0;
	}
	std::vector<ClientEvent> out;
	out.swap(m_events);
	return out;
}

void ClientEventRecorder::createAHeroKill(Object &killer, Object &victim)
{
	// TARGET RW 0x69560B: only the locally controlled hero; RW 0x80B1D4
	// excludes replays. No relation/IGNORED_IN_GUI/scoreType gate precedes this.
	const int mode = m_logic.economy().context().gameMode;
	if (mode == EconomyContext::MODE_REPLAY || killer.getControllingPlayer() != m_logic.players().getLocalPlayer() || !TheCreateAHeroSystem) return;
	const auto *hero = m_logic.createAHeroes().heroOfObject(killer.getID());
	if (!hero || !hero->valid) return;
	const auto *sub = TheCreateAHeroSystem->subClass(hero->classIndex, hero->subClassIndex);
	if (!sub) return;
	std::vector<std::string> names;
	for (const auto &name : sub->stats)
		if (const auto *stat = TheCreateAHeroSystem->awardSystem.stat(name))
			if (stat->isContributor(victim, mode == EconomyContext::MODE_LAN || mode == EconomyContext::MODE_INTERNET)) names.push_back(name);
	if (names.empty()) return;
	auto &event = push(ClientEvent::CAH_STATISTICS, killer);
	event.heroUniqueID = hero->uniqueID;
	event.heroStatistics = std::move(names);
}

void ClientEventRecorder::upgradeTexture(Object &obj, const TextureSwap &swap, bool enabled)
{
	auto &event = push(ClientEvent::UPGRADE_TEXTURE, obj);
	event.textureSwap = swap;
	event.on = enabled;
	obj.friend_drawableParts().upgradeTexture(swap, enabled); // S-5011: for the snapshot
}
