// OpenBFME. GPL-3.0.
//
// LogicSnapshot (lane SMOOTH-1): see LogicSnapshot.h. Reads the completed logic state, writes only the new snapshot.

#include "GameClient/LogicSnapshot.h"
#include "GameLogic/ScriptEngine/ScriptEngine.h"

#include "GameClient/EndGame.h"

#include "GameLogic/Module/ProjectileModules.h"

#include "Common/BuildAssistant.h"
#include "Common/ModelState.h"
#include "Common/Player.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/GlobalWeatherSystem.h"
#include "GameClient/WeatherSetting.h"
#include "GameClient/HudObjects.h"
#include "GameClient/Radar.h"
#include "GameClient/RTS3DSceneOcclusion.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/AttributeModifierPool.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/System/InvisibilityManager.h"

#include "Common/PlayerList.h"
#include "Common/JobSystem.h"           // lane PERF-SNAP: the records on the logic job pool
#include "Common/Thing/ThingTemplate.h" // lane PERF-SNAP: the templates' final overrides, warmed in the caches before the pool reads them
#include "GameLogic/AI/AIWorld.h"       // lane PERF-SNAP: the AIWorld whose movement info the radar's bounding radii read
#include "GameLogic/Combat/CombatQueries.h" // lane PERF-SNAP: the bounding radii warmed before the pool reads them
#include "GameLogic/Object/PristinePose.h"  // lane PERF-SNAP: the canonical floating-point environment for the pool's build

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

CellShroudStatus ShroudView::cellStatus(int cx, int cy) const
{
	if (cx < 0 || cy < 0 || cx >= countX || cy >= countY || (localPlayer < 0 && localPlayer != -2))
	{
		return CELLSHROUD_SHROUDED;
	}
	return (CellShroudStatus)status[(size_t)cy * (size_t)countX + (size_t)cx];
}

CellShroudStatus ShroudView::statusAt(float x, float y) const
{
	if (!(cellSize > 0.0f))
	{
		return CELLSHROUD_SHROUDED;
	}
	// ShroudManager::worldToCell: floor((p - lo) * inverse) (client values: the drawn shroud only)
	const float inv = 1.0f / cellSize;
	return cellStatus((int)std::floor((x - originX) * inv), (int)std::floor((y - originY) * inv));
}

const ObjectSnapshot *LogicSnapshot::find(ObjectID id) const
{
	if (!idToIndex.empty() && !GameLogic::isTreeObjectID(id))
	{
		if (id >= idToIndex.size())
		{
			return nullptr;
		}
		const int ix = idToIndex[id];
		if (ix < 0 || (size_t)ix >= objects.size() || objects[(size_t)ix].id != id)
		{
			return nullptr;
		}
		return &objects[(size_t)ix];
	}
	auto it = std::lower_bound(objects.begin(), objects.end(), id, [](const ObjectSnapshot &o, ObjectID v) { return o.id < v; });
	return (it != objects.end() && it->id == id) ? &*it : nullptr;
}

namespace
{
// lane PERF-SNAP: the record pass's grain, 256 records a chunk (a record is about 300 bytes of reads; 30,000 records make about 120 chunks)
constexpr size_t kRecordGrain = 256;

// RW 0x68B34C: the current locomotor's speed per logic frame (AI +0x260, its current locomotor +0x1F0, +0x40), 0 (RW 0xC1B594) when there is none or it is not
// positive. Client read of the completed state (the snapshot is built between frames)
float locomotorSpeedOf(const Object &o)
{
	const AIUpdateInterface *ai = o.getAIUpdateInterface();
	const Locomotor *l = ai ? ai->curLocomotor() : nullptr;
	if (!l || !(l->speed() > 0.0f))
	{
		return 0.0f;
	}
	return l->speed();
}

// RW 0x4B67D4 .. 0x4B683A: the object's speed, else (exactly 0) its horde's (RW 0x693A1A(0): itself when HORDE, else its container when that is a HORDE)
float drawSpeedOf(const Object &o)
{
	static const int kHorde = ObjectTemplateInfoBuilder::kindOfIndex("HORDE");
	const float own = locomotorSpeedOf(o);
	if (own != 0.0f || kHorde < 0)
	{
		return own;
	}
	const Object *horde = o.isKindOf((unsigned)kHorde) ? &o : nullptr;
	if (!horde)
	{
		const Object *c = o.getContainedBy();
		horde = (c && c->isKindOf((unsigned)kHorde)) ? c : nullptr;
	}
	return horde ? locomotorSpeedOf(*horde) : 0.0f;
}

bool sameTransform(const ObjectSnapshot &a, const ObjectSnapshot &b)
{
	return std::memcmp(a.basis, b.basis, sizeof(a.basis)) == 0 && a.position.x == b.position.x && a.position.y == b.position.y &&
		a.position.z == b.position.z;
}
} // namespace

std::shared_ptr<const LogicSnapshot> LogicSnapshot::build(GameLogic &logic, const LogicSnapshot *previous, bool hashed, std::uint32_t stateHash, int viewPlayer,
	bool teamVision)
{
	// lane PERF-SNAP: the records are filled on the logic job pool, which checks the dispatching thread's floating-point environment; the canonical
	// one for this build, the caller's restored after it (the client's view switch and the tests call from the main thread)
	const PristinePose::CanonicalEnvironment fp;
	static const int kActivelyBeingConstructed = ModelCondition::indexOf("ACTIVELY_BEING_CONSTRUCTED");
	auto snap = std::make_shared<LogicSnapshot>();
	snap->frame = logic.getFrame();
	snap->showBehindBuildingMarkers = logic.getShowBehindBuildingMarkers(); // lane OCCLUDE-1
	snap->showDrawableIconUI = logic.getShowDrawableIconUI();               // LOCAL-94
	snap->particleCapMode = logic.getParticleCapMode();                     // LOCAL-94
	snap->useBehindBuildingMarker = logic.settings().useBehindBuildingMarker;
	snap->occludedColorLuminanceScale = logic.settings().occludedColorLuminanceScale;
	const UnsignedInt occlusionFrame = RTS3DSceneOcclusion::occlusionFrame(snap->frame, logic.settings().defaultOcclusionDelay); // RW 0x470C15 .. 0x470C38
	snap->nextObjectId = logic.getNextObjectID();
	if (logic.uber() && logic.weather().weather() != 0)
	{
		if (const Player *caster = logic.weather().maskPlayer())
		{
			snap->weatherCasterSide = caster->getSide();
			const auto *terrain = logic.terrain();
			const int slot = caster->getMultiplayerStartIndex();
			const Waypoint *start = terrain && slot >= 0 ? terrain->findWaypointByName("Player_" + std::to_string(slot + 1) + "_Start") : nullptr;
			float width, height;
			if (start && terrain->getExtent(0, width, height) && width > 0 && height > 0)
			{
				const auto &p = start->location;
				if (std::min(p.x, width - p.x) <= std::min(p.y, height - p.y))
				{
					snap->weatherDelayX = (p.x <= width / 2 ? 12.f : -12.f) / width;
					snap->weatherDelayBase = p.x <= width / 2 ? 0.f : 12.f;
				}
				else
				{
					snap->weatherDelayY = (p.y <= height / 2 ? 12.f : -12.f) / height;
					snap->weatherDelayBase = p.y <= height / 2 ? 0.f : 12.f;
				}
			}
		}
		// Enhanced presentation: SUNNY clears the modifier owner. Give a
		// standalone clearing a map-relative sweep even without a caster.
		if (logic.weather().weather() == WEATHER_TYPE_SUNNY && logic.terrain())
		{
			float width, height;
			if (logic.terrain()->getExtent(0, width, height) && width > 0)
				snap->weatherDelayX = 12.f / width;
		}
	}
	snap->globalWeather = logic.weather().weather(); // lane WEATHER-1: TheGlobalWeatherSystem + 0x10, what the client weather reads (WeatherClient)
	snap->hashed = hashed;
	snap->stateHash = stateHash;
	// the local player's shroud (merge with VIS-1): a new copy when its version moved
	ShroudManager *sm = logic.shroud();
	const Player *local = logic.players().getLocalPlayer();
	const bool allVision = viewPlayer == -2;
	if (viewPlayer >= 0)
	{
		local = logic.players().getNthPlayer(viewPlayer);
		if (local)
		{
			snap->observedSelection = local->selection();
		}
	}
	else if (allVision)
	{
		local = nullptr;
	}
	std::vector<int> visionPlayers;
	if (local)
	{
		visionPlayers.push_back(local->getPlayerIndex());
		if (teamVision)
		{
			for (int i = 0; i < logic.players().getPlayerCount(); ++i)
			{
				const Player *p = logic.players().getNthPlayer(i);
				if (p && p != local && !p->isObserver() && local->getRelationship(p->getDefaultTeam()) == ALLIES)
				{
					visionPlayers.push_back(i);
				}
			}
		}
	}
	int shroudLocal = -1;
	if (sm)
	{
		const int li = allVision ? -2 : local ? local->getPlayerIndex() : -1;
		const unsigned long long version = sm->stats().edges * 2 + (sm->displayed() ? 1 : 0);
		const ShroudView *pv = previous ? previous->shroud.get() : nullptr;
		if (pv && pv->version == version && pv->localPlayer == li && pv->visionPlayers == visionPlayers &&
			pv->countX == sm->cellCountX() && pv->countY == sm->cellCountY())
		{
			snap->shroud = previous->shroud;
		}
		else
		{
			auto v = std::make_shared<ShroudView>();
			v->displayed = sm->displayed() && !allVision;
			v->localPlayer = li;
			v->visionPlayers = visionPlayers;
			v->countX = sm->cellCountX();
			v->countY = sm->cellCountY();
			v->cellSize = sm->cellSize();
			v->originX = sm->originX();
			v->originY = sm->originY();
			v->version = version;
			for (int k = 0; k < 3; ++k)
			{
				v->levels[k] = sm->displayLevel((CellShroudStatus)k);
			}
			v->status.assign((size_t)std::max(0, v->countX) * (size_t)std::max(0, v->countY),
				(std::uint8_t)(allVision ? CELLSHROUD_CLEAR : CELLSHROUD_SHROUDED));
			for (int y = 0; li >= 0 && y < v->countY; ++y)
			{
				for (int x = 0; x < v->countX; ++x)
				{
					std::uint8_t &cell = v->status[(size_t)y * (size_t)v->countX + (size_t)x];
					for (int p : visionPlayers)
					{
						cell = std::min(cell, (std::uint8_t)sm->getCellStatus(p, x, y));
					}
				}
			}
			snap->shroud = v;
		}
		if (sm->displayed() && li >= 0)
		{
			shroudLocal = li;
			for (const ShroudManager::Ghost &g : sm->ghosts()) // S-561
			{
				if (sm->ghostStands(g, visionPlayers))
				{
					snap->ghosts.push_back(g.id);
				}
			}
		}
	}
	{
		auto pv = std::make_shared<PlayerView>();
		PlayerList &players = logic.players();
		pv->localIndex = local ? local->getPlayerIndex() : -1;
		pv->count = players.getPlayerCount();
		pv->relationship.assign((size_t)pv->count * (size_t)pv->count, (std::int8_t)NEUTRAL);
		for (int a = 0; a < pv->count; ++a)
		{
			const Player *pa = players.getNthPlayer(a);
			for (int b = 0; pa && b < pv->count; ++b)
			{
				if (const Player *pb = players.getNthPlayer(b))
				{
					pv->relationship[(size_t)a * (size_t)pv->count + (size_t)b] = (std::int8_t)pa->getRelationship(pb);
				}
			}
		}
		snap->players = pv;
	}
	// lane END-1: the victory state and the local player's answers (GameClient/EndGame.h); the previous view is shared when nothing changed
	{
		// lane VISUAL-2: the breeze as the tree buffer reads it each client frame (RW 0x4ED566: TheScriptEngine + 0x1A5A8)
		const ScriptEngine::BreezeInfo &b = logic.scriptEngine().getBreezeInfo();
		snap->breeze.direction = b.direction;
		snap->breeze.directionX = b.directionX;
		snap->breeze.directionY = b.directionY;
		snap->breeze.intensity = b.intensity;
		snap->breeze.lean = b.lean;
		snap->breeze.randomness = b.randomness;
		snap->breeze.breezePeriod = b.breezePeriod;
		snap->breeze.breezeVersion = b.breezeVersion;
	}
	snap->endGame = EndGameView::build(logic, previous ? previous->endGame : std::shared_ptr<const EndGameView>());
	// lane PERF-SNAP: the records are filled on the logic job pool, one object per slot in list order (the sort below sees the order the serial
	// loop made). Every per-object read is a read of the frame's state except the caches a first read fills, which are filled here, on this
	// thread, so the pool only finds: the template's info (GameLogic::templateInfo, through Radar::captureObject) for every object, and for the
	// radar's WALL_SEGMENT and COMMANDCENTER shapes, exactly where captureObject reads a bounding radius, CombatQueries::boundingCircleRadius
	// (the template's movement info, its geometry source's, and the object's own geometry copy), as ShroudManager::update warms its lookers
	// (review of #62). Nothing else is made: the movement info of a template the simulation never asked for would add its errors to the
	// AIWorld's. The pool's workers run the simulation's floating-point environment, as this thread does
	static const int kStructure = ObjectTemplateInfoBuilder::kindOfIndex("STRUCTURE");
	static const int kPhantom = ObjectTemplateInfoBuilder::objectStatusIndex("PHANTOM_STRUCTURE");
	static const int kBurned = ObjectTemplateInfoBuilder::objectStatusIndex("BURNED");
	static const int kWallSegment = ObjectTemplateInfoBuilder::kindOfIndex("WALL_SEGMENT");
	static const int kCommandCenter = ObjectTemplateInfoBuilder::kindOfIndex("COMMANDCENTER");
	std::vector<Object *> list;
	list.reserve(previous ? previous->objects.size() + 16 : 256);
	AIWorld *aiWorld = logic.aiWorld();
	for (Object *o = logic.getFirstObject(); o; o = o->getNextObject())
	{
		list.push_back(o);
		const ThingTemplate *tt = o->getTemplate();
		if (!tt)
		{
			continue;
		}
		const KindOfMaskType &kind = logic.templateInfo(tt->getFinalOverride()).kindOf;
		const bool radarShape = (kWallSegment >= 0 && MaskTest(kind, (unsigned)kWallSegment)) || (kCommandCenter >= 0 && MaskTest(kind, (unsigned)kCommandCenter));
		if (aiWorld && radarShape)
		{
			// every object captureObject might read a radius for (it skips some of them: dead, NOT_ON_RADAR, a neutral structure, a HERO; the superset is
			// harmless, the movement info is the template's); the object's own geometry copy is per object (Object::ownPathfindGeometry)
			CombatQueries::boundingCircleRadius(*o);
		}
	}
	snap->objects.resize(list.size());
	const bool checkPowerSnow = logic.uber() && !logic.settings().snowy;
	static const int snow = CombatNames::modelCondition("SNOW");
	const auto fill = [&](size_t index) {
		Object *o = list[index];
		ObjectSnapshot &s = snap->objects[index];
		s.id = o->getID();
		s.tmpl = o->getTemplate();
		std::memcpy(s.basis, o->getBasis(), sizeof(s.basis));
		s.angle = o->getOrientation();
		s.position = *o->getPosition();
		s.hasRecorded = o->hasRecordedTransform();
		s.teleported = o->wasTeleportGatheredAt(snap->frame); // lane BACKLOG4: RW 0x674B1F(1) ran in this frame
		if (s.hasRecorded)
		{
			// RW 0x6725C9 / 0x68EF2F / 0x6725DC: the recorded transform, its translation, the previous translation (+0x1A5 is set with every record)
			std::memcpy(s.recordedBasis, o->getRecordedBasis(), sizeof(s.recordedBasis));
			s.recordedAngle = o->getRecordedOrientation();
			s.recordedPos = o->getRecordedPosition();
			s.previousPos = o->getPreviousPosition();
		}
		else
		{
			std::memcpy(s.recordedBasis, s.basis, sizeof(s.basis));
			s.recordedAngle = s.angle;
			s.recordedPos = s.position;
			s.previousPos = s.position;
		}
		// RW 0x5E3BD1: the pending position when it was set during this frame (retail clears it with every recordTransform), else the position
		s.nextPos = s.position;
		if (const AIUpdateInterface *ai = o->getAIUpdateInterface())
		{
			s.hasNext = ai->pendingPositionOfFrame(snap->frame, s.nextPos);
		}
		else
		{
			// lane PROJ-2: a projectile's look-ahead point (RW 0x85F6E7 .. 0x85F71E) and its launch (an object without AI; ZH getProjectileUpdateInterface)
			for (const std::unique_ptr<BehaviorModule> &m : o->modules())
			{
				if (const ProjectileUpdateInterface *pi = m->getProjectileUpdateInterface())
				{
					s.hasNext = pi->projectilePendingPositionOfFrame(snap->frame, s.nextPos);
					const ProjectileUpdateInterface::ClientInfo ci = pi->projectileClientInfo();
					s.projectile = ci.fireFrame != 0;
					s.projectileFireFrame = ci.fireFrame;
					s.projectileLauncher = ci.launcher;
					s.projectileEnd = ci.end;
					s.projectileSegments = ci.segments;
					break;
				}
			}
		}
		s.instanceScale = o->getInstanceScale();
		s.moveSpeed = drawSpeedOf(*o); // lane SMOOTH-3
		if (const AIUpdateInterface *ai = o->getAIUpdateInterface())
		{
			if (const Locomotor *l = ai->curLocomotor())
			{
				s.locomotorTemplate = &l->getTemplate();
			}
			s.aboveTerrain = ai->adapter().isSignificantlyAboveTerrain(); // RW 0x70C55D
		}
		s.scriptTarget = DrawableScriptTarget::capture(logic, *o); // lane FX-3
		// the radar's inputs (Radar::blips: retail's live test of the same conditions)
		if (const Player *owner = o->getControllingPlayer())
		{
			s.ownerIndex = owner->getPlayerIndex();
			s.ownerColor = owner->getPlayerColor();
			s.radarBlip = !o->isDestroyed() && !o->getContainedBy() && owner->hasTeamColor() && HudObjects::isSelectable(*o);
		}
		s.structure = kStructure >= 0 && o->isKindOf((unsigned)kStructure);
		Radar::captureObject(logic, *o, local, s.radar); // lane RADAR-1
		if (shroudLocal >= 0)
		{
			ObjectShroudStatus os = sm->clientObjectStatus(*o, shroudLocal);
			for (int p : visionPlayers)
			{
				os = std::min(os, sm->clientObjectStatus(*o, p));
			}
			s.shroudedForLocal = os == OBJECTSHROUD_SHROUDED;
			s.objectShroud = (int)os;
			s.shroudRecord = sm->hasRecord(*o); // lane VISUAL-2 r2
		}
		s.drawableHidden = o->isDrawableHidden(); // lane GARRISON-1
		s.phantomStructure = kPhantom >= 0 && o->testStatus((unsigned)kPhantom); // lane FBSIM-1
		if (s.phantomStructure && o->getControllingPlayer() != logic.players().getLocalPlayer())
		{
			s.drawableHidden = true; // RW 0x88D3B2 .. 0x88D3DB: not the local player's phantom (RW 0x6AA7B2; the owner's + 0x35A byte, RW 0x6AAC44, is not ported)
		}
		if (checkPowerSnow && o->testModelCondition(snow))
		{
			constexpr int spell = 3; // TheAntiCategoryNames (RW 0xD9FA40)
			const auto *pool = static_cast<const AttributeModifierPool *>(o->attributeModifierPoolModule());
			s.powerSnow = pool && pool->hasActiveModelCondition(spell, snow);
		}
		s.effectivelyDead = o->isEffectivelyDead(); // lane VISUAL-2
		s.burned = kBurned >= 0 && o->testStatus((unsigned)kBurned); // Wave 2 (#642): SwayClientUpdate
		s.occlusion = RTS3DSceneOcclusion::eligibility(RTS3DSceneOcclusion::factsOf(*o), occlusionFrame); // lane OCCLUDE-1 (RW 0x470DD2 .. 0x470EC5)
		s.containedBy = o->getContainedBy() ? o->getContainedBy()->getID() : (ObjectID)INVALID_ID; // lane COMBAT-4
		s.stealthLook = InvisibilityManager::clientLook(*o, local); // lane STEALTH-1
		if (teamVision && s.stealthLook == 5)
		{
			for (int p : visionPlayers)
			{
				const int look = InvisibilityManager::clientLook(*o, logic.players().getNthPlayer(p));
				if (look != 5)
				{
					s.stealthLook = look;
					break;
				}
			}
		}
		if (s.radar.stealth == Radar::STEALTH_LEFT_OUT && (!local || (teamVision && s.stealthLook != 5)))
		{
			s.radar.stealth = Radar::STEALTH_BLINKS; // a spectator of every player or of a whole side (no retail counterpart) sees what they see
		}
		logic.invisibility().clientOpacityRange(*o, &s.stealthOpacityMin, &s.stealthOpacityMax, &s.stealthCycleSeconds); // lane STEALTHLOOK-1: every look
		if (const Object *horde = o->getHordeObject(false); horde && horde != o) // lane STEALTHLOOK-1: the drawable imitates (RW 0x673114)
		{
			s.stealthParent = horde->getID();
		}
		s.constructionPercent = o->getConstructionPercent();
		const bool building = s.constructionPercent >= 0.0f || (kActivelyBeingConstructed >= 0 && o->testModelCondition(kActivelyBeingConstructed));
		if (building)
		{
			if (const Player *owner = o->getControllingPlayer())
			{
				s.buildFrames = BuildAssistant::calcTimeToBuild(*o->getTemplate(), owner, nullptr, -1, logic.productionSettings(), logic); // RW 0x68BD71
			}
		}
	};
	JobSystem::logic().parallelFor(list.size(), kRecordGrain, [&fill](size_t, size_t begin, size_t end) {
		for (size_t i = begin; i < end; ++i)
		{
			fill(i);
		}
	});
	// lane PERF-HD: the records by id. stable_sort copied every record (about 300 bytes; 11,700 of them in a big battle) through its buffer on every merge
	// pass, every frame; ids are unique, so sorting (id, index) pairs and moving each record once gives the same order. Nothing moves when it is sorted.
	const auto byId = [](const ObjectSnapshot &a, const ObjectSnapshot &b) { return a.id < b.id; };
	if (!std::is_sorted(snap->objects.begin(), snap->objects.end(), byId))
	{
		std::vector<std::pair<ObjectID, std::uint32_t>> order;
		order.reserve(snap->objects.size());
		for (size_t i = 0; i < snap->objects.size(); ++i)
		{
			order.emplace_back(snap->objects[i].id, (std::uint32_t)i);
		}
		std::sort(order.begin(), order.end());
		std::vector<ObjectSnapshot> sorted;
		sorted.reserve(snap->objects.size());
		for (const auto &e : order)
		{
			sorted.push_back(std::move(snap->objects[e.second]));
		}
		snap->objects.swap(sorted);
	}
	// Direct id lookup for the render frame (syncTransforms calls find twice per drawable). The index dies with this snapshot.
	{
		ObjectID hi = snap->nextObjectId;
		for (const ObjectSnapshot &o : snap->objects)
		{
			if (o.id >= hi && !GameLogic::isTreeObjectID(o.id)) // the four trees' fixed ids are found by the binary search
			{
				hi = o.id + 1;
			}
		}
		// A runaway id would make the table enormous; those snapshots keep the binary search.
		if (hi > 0 && hi <= 4000000u)
		{
			snap->idToIndex.assign((size_t)hi, -1);
			for (size_t i = 0; i < snap->objects.size(); ++i)
			{
				if (!GameLogic::isTreeObjectID(snap->objects[i].id))
				{
					snap->idToIndex[snap->objects[i].id] = (int)i;
				}
			}
		}
	}
	// RW 0x69355D: the frame of the last transform change (a new object counts as changed now)
	JobSystem::logic().parallelFor(snap->objects.size(), kRecordGrain, [&snap, previous](size_t, size_t begin, size_t end) {
		for (size_t i = begin; i < end; ++i) // lane PERF-SNAP: each record reads the previous snapshot (immutable) and writes its own frame
		{
			ObjectSnapshot &s = snap->objects[i];
			const ObjectSnapshot *before = previous ? previous->find(s.id) : nullptr;
			s.lastMovedFrame = (before && sameTransform(*before, s)) ? before->lastMovedFrame : snap->frame;
		}
	});
	return snap;
}
