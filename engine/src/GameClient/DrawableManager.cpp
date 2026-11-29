// OpenBFME. GPL-3.0.
// See GameClient/DrawableManager.h.

#include "GameClient/DrawableManager.h"
#include "GameClient/RenderInterpolation.h"
#include "GameClient/ClientEvents.h"

#include "Common/AsciiString.h"
#include "Common/JobSystem.h"
#include "Common/Prefetch.h"
#include "Common/Player.h"
#include "Common/Team.h"
#include "GameClient/MapObjectRuntime.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Object/Object.h"

#include <algorithm>
#include <cmath>

DrawableManager::DrawableManager(WW3DAssetManager &assets, GameLogic &logic)
	: m_services(assets, logic.modules(), hostOptions(m_scriptFrame))
{
	m_slots.resize(1); // slot 0 unused
	m_services.animationSounds = &m_animationSounds; // lane AUDIO-4
	// LOCAL-25: the presentation physics samples the logic's terrain
	const GameLogic *logicPtr = &logic; // the drawables are made by the game that owns this logic and die with it
	m_services.groundHeight = [logicPtr](float x, float y, Coord3D *normal) -> float {
		if (const TerrainLogic *terrain = logicPtr->terrain())
		{
			return terrain->getGroundHeight(x, y, normal);
		}
		if (normal)
		{
			*normal = Coord3D{ 0.0f, 0.0f, 1.0f };
		}
		return 0.0f;
	};
	m_services.clientFrame = &m_clientFrame;              // LOCAL-25: the step's gate (RW 0x67BE04)
}

DrawableManager::~DrawableManager() = default;

// GetFrame of the drawable state is the logic frame (RW 0x73461B). SMOOTH-1: the frame of the event being applied (the frame whose call made it), or
// of the snapshot being drawn: never the live logic, which may be running on its own thread
W3DLuaDrawScriptHost::Options DrawableManager::hostOptions(const std::uint32_t &frame)
{
	W3DLuaDrawScriptHost::Options o;
	const std::uint32_t *f = &frame;
	o.frame = [f]() { return *f; };
	return o;
}

std::string DrawableManager::fadeStopLine()
{
	return "[S-1001] projectile fade (lane PROJ-2): a launched projectile's drawable fades as RW 0x85EE00 / 0x67309D / 0x675AB7 do (hidden for InvisibleFrames ms * 0.03 client "
		"frames, then faded in over FadeInTime ms * 0.03; a fade over the flight when only the launcher or only the end is seen, hidden when neither), counted in render "
		"time at 30 client frames per second, the fog fades last 6 client frames per logic segment (RW 0x63CF0F .. 0x63CF27: engine +0x38 = 30 / 5, constants 0xD9F60C / 0xD9F608); not ported: the launcher's stealth branch (RW 0x68FC06 / 0x7A3DAD / 0x6AAC52), the hiding of the drawable's particle systems; the look-ahead point of the update "
		"(RW 0x85F6E7) is the Catmull-Rom's P3";
}

std::string DrawableManager::flushStopLine()
{
	return "[S-1583] model condition flush (lane ANIM-1): a drawable's changed flags reach its draw modules at the end of the logic frame (RW 0x6759C4, the first "
		"client frame of a logic frame) and at the pre-fire flush (RW 0x69213E -> 0x67449C); the other callers of RW 0x67449C (object creation paths RW 0x4B3609, "
		"0x5F0EE6, 0x67651E, 0x695A06, 0x78142F, 0x793372, 0x79350E, 0x7987EE, 0x799F0F: their flags reach the draw at the end of the frame instead) and the "
		"flushes before a bone query (RW 0x674673, 0x6756A1, 0x674B1F: the launch bones are computed from the object's flags, DrawableLaunchBones) are not "
		"reproduced; the draw scripts' target record is the one at the flush event, not read live";
}

std::string DrawableManager::textureSwapStopLine()
{
	return "[S-5015] texture swaps (community PR #37): a model condition state's `Texture = A B` pairs (W3DScriptedModelDraw::poseView textureSwaps: a "
		"building's SNOW state on a snowy map) and a W3DFloorDraw's WeatherTexture of the map's weather (the first entry; it replaces every texture of the "
		"floor model) are drawn by building the model again with every texture named A (any case) loaded as B, normal maps included, before the house colour "
		"lookup; INFERENCE: retail's swap routine was not read (the match, normal maps, a floor model with several textures); MapRuntimeReport::"
		"inferredDrawFields counts the placed floors that set WeatherTexture";
}

std::string DrawableManager::wallFadeStopLine()
{
	return "[S-1520] wall span look (lane BUILD-4): each tile of a span fades in over 138 client frames (RW 0x7954A8 -> Drawable::fadeIn RW 0x670AA2, a FADE_IN client "
		"event) and a draw script's CurDrawableShowSubObject / HideSubObject with a draw module's tag shows / hides that module (RW 0x734EF4 -> Drawable::showModule "
		"RW 0x6789B4: a wall segment's floor while it is built); not read: whether the fade's opacity (Drawable + 0xB0) reaches the drawable's particle systems (the "
		"construction dust of a waiting tile is drawn at full strength from the span's frame on) - the port fades the models only; no retail recording of a wall "
		"going up was compared";
}

std::string DrawableManager::interpolationStopLine()
{
	return "[S-151] render interpolation and logic pacing: the drawn pose is retail's (RW 0x674B1F gather, RW 0x6765B9 Catmull-Rom / slerp, SMOOTH-1) from the snapshot of the last completed frame, one logic frame behind the logic; a logic frame runs as one atomic step (retail spreads its six phases over six client ticks; LiveGame's six_tick_pacing does too)";
}

void DrawableManager::Sink::message(const std::string &object, const std::string &className, const std::string &text)
{
	const DrawMessageClass c = classifyDrawMessage(text);
	switch (c.kind)
	{
	case DrawMessageClass::HIDE_MISS: ++hideMisses[c.subObject]; break;
	case DrawMessageClass::DATA_DEFECT: ++dataDefects[className.empty() ? text : className + ": " + text]; break;
	default: errors.push_back(object + (className.empty() ? std::string() : " " + className) + ": " + text); break;
	}
}

void DrawableManager::collect(const Drawable &d, Sink &sink)
{
	const std::string &object = d.getTemplate()->getName();
	for (const DrawEntry &e : d.entries())
	{
		if (!e.draw)
		{
			continue;
		}
		for (const std::string &err : e.draw->errors())
		{
			sink.message(object, e.className, err);
		}
		for (const W3DStopHit &s : e.draw->stops())
		{
			if (sink.stopKeys.insert(s.Id).second)
			{
				sink.stops.push_back(s.Message);
			}
		}
	}
}

Drawable *DrawableManager::findByObject(ObjectID id) const
{
	if (id < m_byObject.size())
	{
		return find(m_byObject[id]); // 0: none (find(0) is null)
	}
	if (id < kDenseObjectIds || m_byObjectFar.empty())
	{
		return nullptr;
	}
	auto it = m_byObjectFar.find(id);
	return it == m_byObjectFar.end() ? nullptr : find(it->second);
}

void DrawableManager::bindObject(ObjectID object, DrawableID id)
{
	if (object >= kDenseObjectIds)
	{
		if (id)
		{
			m_byObjectFar[object] = id;
		}
		else
		{
			m_byObjectFar.erase(object);
		}
		return;
	}
	if (object >= m_byObject.size())
	{
		if (!id)
		{
			return;
		}
		// never past kDenseObjectIds: findByObject trusts the vector for every id it covers, and the ids from there on live in m_byObjectFar
		m_byObject.resize(std::min<size_t>(kDenseObjectIds, std::max<size_t>((size_t)object + 1, m_byObject.size() + m_byObject.size() / 2)), 0);
	}
	m_byObject[object] = id;
}

Drawable *DrawableManager::createClientDrawable(const ThingTemplate &tt)
{
	const ThingTemplate *final = tt.getFinalOverride();
	for (ModuleType type : { MODULETYPE_CLIENT_UPDATE, MODULETYPE_CLIENT_BEHAVIOR })
	{
		if (!final->moduleList(type).nuggets().empty())
		{
			const std::string error = final->getName() + ": client-only drawable requires client module resolution";
			if (std::find(m_sink.errors.begin(), m_sink.errors.end(), error) == m_sink.errors.end())
			{
				m_sink.errors.push_back(error);
			}
			return nullptr;
		}
	}
	const DrawableID id = (DrawableID)m_slots.size();
	std::vector<std::string> problems;
	std::unique_ptr<Drawable> d(new Drawable(m_services, final, id, INVALID_ID, {}, problems));
	for (const std::string &p : problems)
	{
		m_sink.message(final->getName(), std::string(), p);
	}
	m_slots.push_back(std::move(d));
	++m_live;
	++m_created;
	m_events.push_back({ true, id });
	return m_slots[id].get();
}

void DrawableManager::destroyClientDrawable(DrawableID id)
{
	Drawable *d = find(id);
	if (!d || d->getObjectID() != INVALID_ID)
	{
		return;
	}
	collect(*d, m_sink);
	m_slots[id].reset();
	--m_live;
	++m_destroyed;
	m_events.push_back({ false, id });
}

void DrawableManager::created(const ClientEvent &ev)
{
	const DrawableID id = (DrawableID)m_slots.size();
	std::vector<std::string> problems;
	std::unique_ptr<Drawable> d(new Drawable(m_services, ev.tmpl, id, ev.object, ev.clientModules, problems));
	for (const std::string &p : problems)
	{
		m_sink.message(ev.tmpl->getName(), std::string(), p);
	}
	// ZH Object::friend_bindToDrawable: new drawables follow the map's time of day and weather (the flags the recorder took from the settings)
	if (ev.flags.any())
	{
		d->setModelConditionFlags(ev.flags);
	}
	if (ev.hasHouseColor)
	{
		d->setHouseColor(ev.houseColor);
	}
	d->setOrientation(ev.angle);
	d->setPosition(&ev.position);
	d->setKindOf(ev.kindOf);
	m_slots.push_back(std::move(d));
	bindObject(ev.object, id);
	++m_live;
	++m_created;
	m_events.push_back({ true, id });
	m_slots[id]->friend_boundToObject();
}

void DrawableManager::destroyed(const ClientEvent &ev)
{
	DrawableID id = 0;
	if (ev.object < kDenseObjectIds)
	{
		id = ev.object < m_byObject.size() ? m_byObject[ev.object] : 0;
	}
	else
	{
		auto it = m_byObjectFar.find(ev.object);
		id = it == m_byObjectFar.end() ? 0 : it->second;
	}
	if (id == 0)
	{
		return;
	}
	bindObject(ev.object, 0);
	if (Drawable *d = find(id))
	{
		collect(*d, m_sink);
	}
	m_slots[id].reset();
	--m_live;
	++m_destroyed;
	m_events.push_back({ false, id });
}

void DrawableManager::applyEvents(const std::vector<ClientEvent> &events)
{
	for (const ClientEvent &ev : events)
	{
		if (ev.seq != m_nextSeq)
		{
			// exactly once, in order: a gap or a repeat is a defect of the publication, never skipped silently
			m_sink.errors.push_back("client event " + std::to_string(ev.seq) + " applied out of order (expected " + std::to_string(m_nextSeq) + ")");
		}
		m_nextSeq = ev.seq + 1;
		m_scriptFrame = ev.frame;
		++m_eventsApplied;
		switch (ev.kind)
		{
		case ClientEvent::CREATED: created(ev); break;
		case ClientEvent::DESTROYED: destroyed(ev); break;
		case ClientEvent::REPLACED: // lane STEALTH-2 (RW 0x776F03): the old drawable goes, a new one of the event's template comes
			destroyed(ev);
			created(ev);
			break;
		case ClientEvent::MODEL_CONDITION:
			if (Drawable *d = findByObject(ev.object))
			{
				d->storeModelCondition(ev.bit, ev.on); // lane ANIM-1: stored, applied by the next MODEL_FLUSH (RW 0x679512)
			}
			break;
		case ClientEvent::MODEL_CONDITIONS: // lane SAVE-4e: a loaded object's whole set, applied by the MODEL_FLUSH after it
			if (Drawable *d = findByObject(ev.object))
			{
				d->storeModelConditions(ev.flags);
			}
			break;
		case ClientEvent::MODEL_FLUSH:
			if (Drawable *d = findByObject(ev.object))
			{
				if (ev.hasHouseColor) d->setHouseColor(ev.houseColor);
				d->setScriptTarget(ev.scriptTarget); // lane FX-3: before the flush runs the state scripts
				d->flushModelConditions(ev.hasWeaponTiming, ev.weaponTimingFrames);
				if (!ev.deferredSubObjects.empty() || ev.hasDeferredHouseColor)
				{
					std::vector<Drawable::DeferredSubObject> subs;
					subs.reserve(ev.deferredSubObjects.size());
					for (const auto &s : ev.deferredSubObjects)
					{
						subs.push_back({ s.name, s.visible, s.permanent });
					}
					d->applyOrDeferCapturePresentation(std::move(subs), ev.hasDeferredHouseColor, ev.deferredHouseColor);
				}
			}
			break;
		case ClientEvent::CUSTOM_COLORS: // lane CAH-2 (RW 0x80AF0B -> 0x6727B0)
			if (Drawable *d = findByObject(ev.object))
			{
				d->setCustomColors(ev.customKind, ev.customColors);
			}
			break;
		case ClientEvent::RELEASE_CONTAINER_BONE:
			if (Drawable *d = findByObject(ev.object)) d->releaseContainerBone(ev.scale);
			break;
		case ClientEvent::FADE_IN: // lane BUILD-4 (RW 0x670AA2)
			if (Drawable *d = findByObject(ev.object))
			{
				d->fadeIn((double)ev.fadeFrames);
			}
			break;
		case ClientEvent::FADE_OUT: // lane PORTERFOG-1 (RW 0x670A50)
			if (Drawable *d = findByObject(ev.object))
			{
				d->fadeOut((double)ev.fadeFrames);
			}
			break;
		case ClientEvent::SET_SHADOWS: // TOP20 #24 (RW 0x672D28)
			if (Drawable *d = findByObject(ev.object))
			{
				d->setShadowsEnabled(ev.shadowsOn);
			}
			break;
		case ClientEvent::SET_OPACITY: // lane PORT-46 (RW 0x8B11F0 / 0x8B44F0, the packing fades; reset by RW 0x8B1219 / 0x8B125F)
			if (Drawable *d = findByObject(ev.object))
			{
				d->setDrawableOpacity(ev.opacity);
			}
			break;
		case ClientEvent::SHOW_MODULE:
			if (Drawable *d = findByObject(ev.object))
			{
				d->showModule(ev.name, ev.visible, ev.permanent);
			}
			break;
		case ClientEvent::UPGRADE_TEXTURE:
			if (Drawable *d = findByObject(ev.object))
			{
				d->upgradeTexture(ev.textureSwap, ev.on);
			}
			break;
		case ClientEvent::SHOW_SUB_OBJECT:
			if (Drawable *d = findByObject(ev.object))
			{
				d->showSubObject(ev.name, ev.visible, ev.permanent);
			}
			break;
		case ClientEvent::PLACEMENT:
			if (Drawable *d = findByObject(ev.object))
			{
				if (ev.setFlags)
				{
					d->setModelConditionFlags(ev.flags);
				}
				if (ev.setScale)
				{
					d->setInstanceScale(ev.scale);
				}
				d->setDrawsInMirror(ev.mirror);
			}
			break;
		case ClientEvent::CAH_STATISTICS: // consumed by LiveGame profile statistics, not a drawable event
			break;
		case ClientEvent::HERO_ATTACKED:
			if (m_heroAttackedHandler)
			{
				m_heroAttackedHandler(ev.object);
			}
			break;
		case ClientEvent::HERO_FLASH:
			if (m_heroFlashHandler)
			{
				m_heroFlashHandler(ev.name, ev.flashFrames);
			}
			break;
		case ClientEvent::EVA_DAMAGED: // lane EVADAMAGE-1 (RW 0x67B4B7's Eva half)
			EvaDamage::apply(ev, *this, m_evaDamage);
			break;
		case ClientEvent::DESELECT_LOCAL: // lane POSTERNPLOT-1 (RW 0x85834C)
			if (m_deselectLocalHandler)
			{
				m_deselectLocalHandler(ev.object, ev.ownerIndex);
			}
			break;
		}
	}
}

std::vector<DrawableManager::Event> DrawableManager::takeEvents()
{
	std::vector<Event> out;
	out.swap(m_events);
	return out;
}

void DrawableManager::prefetchAhead(size_t i) const
{
	const size_t n = m_slots.size();
	if (i + 12 < n && m_slots[i + 12])
	{
		OPENBFME_PREFETCH(&m_slots[i + 12]->entries());
	}
	if (i + 8 < n && m_slots[i + 8])
	{
		const Drawable &b = *m_slots[i + 8];
		if (!b.entries().empty())
		{
			OPENBFME_PREFETCH(&b.entries()[0].draw);
		}
		if (!b.clientModules().empty())
		{
			OPENBFME_PREFETCH(&b.clientModules()[0]);
		}
	}
	if (i + 4 < n && m_slots[i + 4])
	{
		const Drawable &c = *m_slots[i + 4];
		if (!c.entries().empty() && c.entries()[0].draw)
		{
			OPENBFME_PREFETCH(c.entries()[0].draw.get());
		}
		if (!c.clientModules().empty())
		{
			OPENBFME_PREFETCH(c.clientModules()[0].get());
		}
	}
}

void DrawableManager::advance(double elapsedMs)
{
	// lane PERF-HD: a drawable whose animations only step their own tracks (Drawable::advanceIsLocal: no state selection, no script) advances on the client
	// job pool; the others, and every fade, follow on this thread in slot order as before. A drawable's fade still comes after its animations
	const size_t slots = m_slots.size();
	if (m_advancedScratch.size() < slots)
	{
		m_advancedScratch.resize(slots + slots / 2);
	}
	JobSystem::client().parallelFor(slots, slots < m_parallelSyncMinimum ? std::max<size_t>(slots, 1) : 64, [&](size_t, size_t begin, size_t end) {
		for (size_t i = begin; i < end; ++i)
		{
			Drawable *d = i > 0 ? m_slots[i].get() : nullptr;
			m_advancedScratch[i] = 0;
			if (d && m_parallelSync && d->advanceIsLocal())
			{
				d->advanceAnimationLocal(elapsedMs);
				m_advancedScratch[i] = 1;
			}
		}
	});
	for (size_t i = 1; i < slots; ++i)
	{
		prefetchAhead(i); // lane PERF-3
		if (Drawable *d = m_slots[i].get())
		{
			if (!m_advancedScratch[i])
			{
				d->advanceAnimation(elapsedMs);
			}
			d->updateFade(elapsedMs); // lane PROJ-2: RW 0x675AB7 (DrawableFade.cpp)
			// lane STEALTHLOOK-1: RW 0x673114 (GameClient/StealthLook.cpp, updateDrawable RW 0x675996): the horde parent's drawable or the step
			d->updateStealthLook(d->stealthParentId() != INVALID_ID ? findByObject(d->stealthParentId()) : nullptr);
		}
	}

	advanceClientFrame(elapsedMs); // LOCAL-25: DrawablePhysics.cpp (client only)
}

void DrawableManager::syncTransforms(const LogicSnapshot &snapshot, double alpha, bool interpolate)
{
	m_scriptFrame = snapshot.frame;
	// lane COMBAT-4: RW 0x4BF2D8 (W3DModelDraw::replaceModelConditionState): a model draw with DependencySharedModelFlags hands the flags of that set to its dependent
	// drawables (+ 0xA8, by drawable id; RW 0x67651E clearAndSet on each): Grond's MOVING / TURN_* / BACKING_UP reach its troll crew, whose pushing AnimationStates
	// need them. INFERENCE (stop S-1791): the dependents are the drawables of the objects the container holds (its riders and crew); the writer of the list is not read
	// lane PERF-HD: which slots the walk can change is found on the client job pool (the snapshot and the slots do not change here; a horde's ten
	// thousand members mostly carry its shared bits already); the flags are then applied on this thread in slot order, to those slots only
	const size_t slotCount = m_slots.size();
	if (m_containedScratch.size() < slotCount)
	{
		m_containedScratch.resize(slotCount + slotCount / 2);
	}
	JobSystem::client().parallelFor(slotCount, slotCount < m_parallelSyncMinimum ? std::max<size_t>(slotCount, 1) : 256, [&](size_t, size_t begin, size_t end) {
		for (size_t i = begin; i < end; ++i)
		{
			const Drawable *d = i > 0 ? m_slots[i].get() : nullptr;
			const ObjectSnapshot *rec = d ? snapshot.find(d->getObjectID()) : nullptr;
			std::uint8_t mark = 0;
			if (rec && rec->containedBy != INVALID_ID)
			{
				// a container's shared set changes during the walk below only when its own flags do, which needs it to be contained itself (a horde
				// member's horde is not): such a container, or one sharing flags now, keeps the slot for the walk
				const Drawable *container = findByObject(rec->containedBy);
				if (container)
				{
					const ObjectSnapshot *crec = snapshot.find(container->getObjectID());
					if (crec && crec->containedBy != INVALID_ID)
					{
						mark = 1; // a container that is contained itself: its flags may change in the walk
					}
					else
					{
						// the container's flags hold through the walk, so the change applyDependencyFlags would make is known now: only a real change
						// is walked (most horde members already carry their horde's shared bits)
						const ModelConditionFlags shared = container->dependencySharedModelFlags();
						if (shared.any())
						{
							const std::uint32_t *own = d->getModelConditionFlags().words(), *sh = shared.words(),
												*cf = container->getModelConditionFlags().words();
							for (int w = 0; w < ModelConditionFlags::NUM_WORDS && !mark; ++w)
							{
								mark = ((own[w] & ~sh[w]) | (cf[w] & sh[w])) != own[w] ? 1 : 0;
							}
						}
					}
				}
			}
			m_containedScratch[i] = mark;
		}
	});
	for (size_t i = 1; i < slotCount; ++i)
	{
		if (!m_containedScratch[i])
		{
			continue;
		}
		Drawable *d = m_slots[i].get();
		const ObjectSnapshot *rec = d ? snapshot.find(d->getObjectID()) : nullptr;
		if (!rec || rec->containedBy == INVALID_ID)
		{
			continue;
		}
		Drawable *container = findByObject(rec->containedBy);
		if (!container)
		{
			continue;
		}
		const ModelConditionFlags shared = container->dependencySharedModelFlags();
		if (shared.any() && d->applyDependencyFlags(shared, container->getModelConditionFlags()))
		{
			++m_dependencyUpdates;
		}
	}
	// lane PERF-3: the part of every drawable's sync that reads only the drawable and its record (the interpolated pose and its trigonometry, the construction
	// look) runs on the client job pool, each chunk writing only its own slots; then, in slot order on this thread, what reaches shared state (the projectile
	// fade's first sight, the transform and its reaction: the footstep manager's lists). Per drawable the result is syncFromSnapshot's.
	const size_t slots = m_slots.size();
	if (!m_parallelSync)
	{
		for (size_t i = 1; i < slots; ++i)
		{
			if (Drawable *d = m_slots[i].get())
			{
				const ObjectSnapshot *rec = snapshot.find(d->getObjectID());
				d->setSyncedRecord(&snapshot, rec);
				if (rec)
				{
					d->startProjectileFade(*rec, snapshot);
					d->syncStealthLook(*rec); // lane STEALTHLOOK-1: RW 0x6760F9 when the snapshot's look changed
					d->syncFromSnapshot(*rec, snapshot.frame, alpha, interpolate);
				}
			}
		}
		syncContainerBones(snapshot);
		m_animationSounds.update();
		return;
	}
	if (m_syncScratch.size() < slots)
	{
		m_syncScratch.resize(slots + slots / 2);
	}
	// below m_parallelSyncMinimum slots (512) the work is one chunk, run on this thread (waking the pool would cost more than it saves)
	JobSystem::client().parallelFor(slots, slots < m_parallelSyncMinimum ? slots : 64, [&](size_t, size_t begin, size_t end) {
		for (size_t i = begin; i < end; ++i)
		{
			Drawable::SyncPrep &prep = m_syncScratch[i];
			prep.rec = nullptr;
			Drawable *d = i > 0 ? m_slots[i].get() : nullptr;
			if (!d)
			{
				continue;
			}
			const ObjectSnapshot *rec = snapshot.find(d->getObjectID());
			d->setSyncedRecord(&snapshot, rec); // lane PERF-3: the render side's lookup of the same record
			if (rec)
			{
				d->prepareSync(*rec, snapshot.frame, alpha, interpolate, prep);
				// lane PERF-HD: without a projectile record startProjectileFade returns at once, so the commit writes this drawable and, through the
				// transform's reaction, its client modules (the animation sound's toDirty, the only one: shared lists). The transform is set here with
				// the reaction held back; the ordered pass below then makes the reaction, once (toDirty is idempotent), in slot order as before
				prep.committed = false;
				if (!rec->projectile)
				{
					d->setReactionMuted(true);
					d->commitSync(prep);
					d->setReactionMuted(false);
					prep.committed = true;
				}
			}
		}
	});
	for (size_t i = 1; i < slots; ++i)
	{
		prefetchAhead(i); // lane PERF-3
		Drawable *d = m_slots[i].get();
		const Drawable::SyncPrep &prep = m_syncScratch[i];
		if (d && prep.rec)
		{
			// lane STEALTHLOOK-1: RW 0x6760F9 when the snapshot's look changed; the ordered pass because the setter draws the phase from the shared client random
			d->syncStealthLook(*prep.rec);
			if (prep.committed)
			{
				if (!d->clientModules().empty())
				{
					d->reactToTransformChange(d->getPosition(), d->getOrientation()); // the modules ignore the old transform (AnimationSoundClientBehavior)
				}
				d->applyPhysicsXform(*prep.rec, prep.pose); // LOCAL-25: the ordered pass (the step draws the shared client random), once per client frame
				continue;
			}
			d->startProjectileFade(*prep.rec, snapshot); // lane PROJ-2: RW 0x85EE00 for a launch the drawable has not seen (DrawableFade.cpp)
			d->commitSync(prep);
			d->applyPhysicsXform(*prep.rec, prep.pose); // LOCAL-25
		}
	}
	syncContainerBones(snapshot);
	// lane AUDIO-4: TheAnimationSoundModuleManager's client update (RW 0x83F321), after the animations advanced and the drawables moved
	m_animationSounds.update();
}

void DrawableManager::applyPlacement(Object &obj, const MapObjectDrawable &placement)
{
	// RENDER-2 (review r1): the logic owns (and hashes) what the launch-bone query reads; the drawable copies it
	if (placement.flags.any())
	{
		Object::ModelConditionBits bits{};
		for (int b = 0; b < 19 * 32; ++b)
		{
			if (placement.flags.test(b))
			{
				bits[(size_t)b >> 5] |= 1u << (b & 31);
			}
		}
		obj.setPlacementConditionBits(bits);
	}
	if (obj.getContainedBy() == nullptr)
	{
		obj.setInstanceScale(placement.scale);
	}
	// SMOOTH-1: the drawable's part (flags, scale, mirror) is a client event
	if (ClientEventRecorder *r = dynamic_cast<ClientEventRecorder *>(obj.clientHooks()))
	{
		r->placement(obj, placement);
	}
}

DrawableManager::Report DrawableManager::report(const LogicSnapshot *presented) const
{
	Report r;
	r.created = m_created;
	r.destroyed = m_destroyed;
	r.live = m_live;
	Sink sink = m_sink;
	for (size_t i = 1; i < m_slots.size(); ++i)
	{
		if (const Drawable *d = m_slots[i].get())
		{
			collect(*d, sink);
		}
	}
	r.errors = sink.errors;
	r.dataDefects = sink.dataDefects;
	r.hideMisses = sink.hideMisses;
	r.stops = sink.stops;
	r.stops.push_back(interpolationStopLine());
	r.stops.push_back(fadeStopLine()); // lane PROJ-2
	r.stops.push_back(flushStopLine()); // lane ANIM-1
	r.stops.push_back(wallFadeStopLine()); // lane BUILD-4
	r.stops.push_back(textureSwapStopLine()); // community PR #37
	for (const std::string &l : RenderInterpolation::stopLines())
	{
		r.stops.push_back(l); // SMOOTH-1
	}
	size_t unportedClient = 0;
	for (size_t i = 1; i < m_slots.size(); ++i)
	{
		if (const Drawable *d = m_slots[i].get())
		{
			for (const std::unique_ptr<DrawableModule> &m : d->clientModules())
			{
				unportedClient += m->isUnported() ? 1 : 0;
			}
		}
	}
	if (unportedClient)
	{
		r.stops.push_back("[S-140] client modules: " + std::to_string(unportedClient) + " live ClientUpdate / ClientBehavior modules are UnportedDrawableModules that do nothing (sway, beacon pulses, resource trees ...)");
	}
	r.scriptsRun = m_services.host.scriptsRun();
	for (const std::string &f : m_services.host.failures())
	{
		r.errors.push_back("BeginScript failed: " + f);
	}
	for (const LuaReportSink::Entry &e : m_services.host.reports().entries())
	{
		r.stops.push_back("[" + e.stop + "] " + e.text);
	}
	for (size_t i = 1; i < m_slots.size(); ++i)
	{
		const Drawable *d = m_slots[i].get();
		if (!d)
		{
			continue;
		}
		for (const std::unique_ptr<DrawableModule> &m : d->clientModules())
		{
			if (m->isUnported())
			{
				++r.unportedClientModules[m->getModuleClassName()];
			}
		}
		// the device draws nothing for a drawable the logic hides (GodotGameWorld's sync skips it, Drawable::presentedLook): an occupied build plot
		// (Construction::constructOnPlot, community PR #48), a rider of an ENCLOSED container, an invisible enemy. The shroud is the view's, not counted here
		const bool hidden = d->presentedLook(presented, false).hidden;
		for (const DrawEntry &e : d->entries())
		{
			++r.byDrawClass[e.className];
			if (e.kind == W3D_DRAWKIND_MODEL)
			{
				++r.modelDraws;
				(e.animated ? r.animatedModelDraws : r.staticModelDraws) += 1;
				if (e.draw)
				{
					const W3DDrawFrame f = e.draw->frame();
					if (f.model && !f.modelName.empty() && !e.moduleHidden)
					{
						++r.distinctModels[AsciiStringUtil::lowered(f.modelName)];
						r.modelsShown += hidden ? 0 : 1;
					}
				}
			}
			else if (!e.staticModel.empty() && !e.moduleHidden)
			{
				++r.staticModels;
				r.modelsShown += hidden ? 0 : 1;
				++r.distinctModels[AsciiStringUtil::lowered(e.staticModel)];
			}
			else
			{
				++r.notDrawnEntries;
			}
		}
	}
	return r;
}

// BFME1 0x007629F0: use the parent's CURRENT client bone, not the
// pristine pose used by lockstep. Never called from a simulation worker.
bool Drawable::currentContainerBone(const std::string &name, Matrix3D &world) const
{
	for (const DrawEntry &entry : entries())
	{
		if (!entry.draw || entry.moduleHidden) continue;
		W3DDrawPoseView view;
		entry.draw->poseView(view);
		const RenderObjPrototype *model = view.model;
		if (!model) continue;
		const HTreeClass &tree = model->Tree ? *model->Tree : model->DefaultTree;
		const int bone = tree.Get_Bone_Index(name);
		if (bone < 0) continue;
		HTreePose pose;
		const auto *clip0 = static_cast<const HAnimClass *>(view.clipKey0);
		const auto *clip1 = static_cast<const HAnimClass *>(view.clipKey1);
		// BFME1 0x007629F0 attaches to the current client model; LOCAL-25's physics is part of that rendered root (RW 0x67BE90).
		float basis[9]; Coord3D position; getPresentationPose(basis, position);
		Matrix3D root;
		for (int r = 0; r < 3; ++r)
			for (int c = 0; c < 3; ++c) root.Row[r][c] = basis[r * 3 + c] * getInstanceScale();
		root.Set_Translation(Vector3(position.x, position.y, position.z));
		if (clip0 && clip1) tree.Blend_Pose(root, clip0, view.frame0, clip1, view.frame1, view.blendPercentage, pose);
		else if (clip0) tree.Anim_Pose(root, clip0, view.frame0, pose);
		else tree.Base_Pose(root, pose);
		if (bone < pose.Num_Pivots()) { world = pose.Transform[(size_t)bone]; return true; }
	}
	return false;
}

void Drawable::syncContainerBone(const Drawable *parent, const std::string &bone, const ObjectSnapshot *record)
{
	// applyPhysicsXform has already produced the ordinary client pose. The release blends toward that pose, including its suspension.
	float ordinaryBasis[9]; Coord3D ordinaryPosition; getPresentationPose(ordinaryBasis, ordinaryPosition);
	Matrix3D target;
	if (parent && parent->currentContainerBone(bone, target))
	{
		// BFME1 0x007629F0 -> 0x0075F210 / 0x0075B550. The
		// aiming latch is client-only and steps by 0.1 rad per 30 Hz tick.
		const float boneAngle = std::atan2(target.Row[1][0], target.Row[0][0]);
		if (record && record->containerBoneCanAim)
		{
			const float desired = record->containerBoneHasTarget
				? std::atan2(record->containerBoneTarget.y - record->position.y, record->containerBoneTarget.x - record->position.x) : boneAngle;
			while (m_containerAimFrames >= 1.0)
			{
				if (m_containerAimAngle > desired)
				{
					if (m_containerAimAngle - desired > 3.14159274f) m_containerAimAngle += 0.1f;
					else if (m_containerAimAngle - desired > 0.1f) m_containerAimAngle -= 0.1f;
					else m_containerAimAngle = desired;
				}
				else if (m_containerAimAngle < desired)
				{
					if (desired - m_containerAimAngle > 3.14159274f) m_containerAimAngle -= 0.1f;
					else if (desired - m_containerAimAngle > 0.1f) m_containerAimAngle += 0.1f;
					else m_containerAimAngle = desired;
				}
				if (m_containerAimAngle > 3.14159274f) m_containerAimAngle -= 6.28318548f;
				if (m_containerAimAngle < -3.14159274f) m_containerAimAngle += 6.28318548f;
				m_containerAimFrames -= 1.0;
			}
			const float delta = m_containerAimAngle - boneAngle, c = std::cos(delta), sn = std::sin(delta);
			for (int r = 0; r < 3; ++r)
			{
				const float x = target.Row[r][0], y = target.Row[r][1];
				target.Row[r][0] = x * c + y * sn;
				target.Row[r][1] = y * c - x * sn;
			}
		}
		else m_containerAimFrames = 0.0;
		m_containerLastPose = target;
		m_containerHadPose = true;
		m_containerRelease = 1.0f;
		m_containerClientFrames = 0.0;
	}
	else if (m_containerHadPose && m_containerRelease < 1.0f)
	{
		// BFME1 adjustTransformMtx 0x007629F0: Matrix3D::Lerp from the
		// last attachment to the ordinary rendered pose, +1/30 each client tick.
		const auto &a = m_containerLastPose;
		float from[9], to[9], blended[9];
		const float scale = std::sqrt(a.Row[2][0] * a.Row[2][0] + a.Row[2][1] * a.Row[2][1] + a.Row[2][2] * a.Row[2][2]);
		const float divisor = std::fabs(scale - 1.0f) > 0.000001f ? scale : 1.0f;
		for (int r = 0; r < 3; ++r)
			for (int c = 0; c < 3; ++c)
			{
				from[r * 3 + c] = a.Row[r][c] / divisor;
				to[r * 3 + c] = ordinaryBasis[r * 3 + c] / divisor;
			}
		RenderInterpolation::slerpBasis(from, to, m_containerRelease, blended);
		const float position[3] = {ordinaryPosition.x, ordinaryPosition.y, ordinaryPosition.z};
		for (int r = 0; r < 3; ++r)
		{
			for (int c = 0; c < 3; ++c) target.Row[r][c] = blended[r * 3 + c] * divisor;
			target.Row[r][3] = (position[r] - a.Row[r][3]) * m_containerRelease + a.Row[r][3];
		}
	}
	else { m_containerHadPose = false; m_containerAimFrames = 1.0; return; }
	float basis[9];
	for (int r = 0; r < 3; ++r)
		for (int c = 0; c < 3; ++c) basis[r * 3 + c] = target.Row[r][c];
	const Coord3D position{target.Row[0][3], target.Row[1][3], target.Row[2][3]};
	setTransform(&position, basis);
	if (m_hasPhysicsXform)
	{
		// Publish the final attachment to the renderer too. Preserve the physics step/cache: the next sync reapplies it from the fresh ordinary pose.
		std::copy(basis, basis + 9, m_presentationBasis);
		m_presentationPosition = position;
	}
}

void DrawableManager::syncContainerBones(const LogicSnapshot &snapshot)
{
	// Run after both serial and parallel sync have committed every parent.
	// Recurse by dependency, so creation order does not change nested attachments.
	std::vector<std::uint8_t> visited(m_slots.size());
	std::function<void(DrawableID)> sync = [&](DrawableID id) {
		if (!id || id >= m_slots.size() || visited[id]) return;
		visited[id] = 1;
		Drawable *drawable = find(id);
		if (!drawable) return;
		const ObjectSnapshot *record = snapshot.find(drawable->getObjectID());
		if (!record) return;
		Drawable *parent = findByObject(record->containerBoneParent);
		if (parent) sync(parent->getID());
		if (record->containerBoneParent != INVALID_ID)
		{
			Matrix3D bone;
			if (!parent || !parent->currentContainerBone(record->containerBone, bone))
			{
				const auto key = "bfme1-container-bone:" + record->containerBone;
				if (m_sink.stopKeys.insert(key).second)
					m_sink.stops.push_back("[S-5017] BFME1 client attachment: missing passenger bone " + record->containerBone);
			}
		}
		drawable->syncContainerBone(parent, record->containerBone, record);
	};
	for (DrawableID id = 1; id < m_slots.size(); ++id) sync(id);
}
