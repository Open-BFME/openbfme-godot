// OpenBFME. GPL-3.0. See GameClient/LiveFX.h.

#include "GameClient/LiveFX.h"
#include "Common/JobSystem.h"

#include "Common/AsciiString.h"
#include "Common/Audio/AudioEntryPoints.h"
#include "Common/Audio/AudioEventRTS.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/Thing/ThingFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameClient/AnimatedParticleSysBoneClientUpdate.h"
#include "GameClient/LiveGame.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DBuffDraw.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DModelDrawBones.h"
#include "GameLogic/System/InvisibilityManager.h"
#include "GameLogic/Combat/CombatQueries.h"
#include "GameLogic/Combat/CombatState.h"
#include "GameLogic/Combat/WeaponDelivery.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/ObjectGeometry.h"
#include "GameLogic/ObjectFilterMatch.h"
#include "GameLogic/ObjectTemplateInfo.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <iterator>

namespace
{
Matrix3D thingMatrix(const Coord3D &pos, const float *basis)
{
	Matrix3D m;
	for (int r = 0; r < 3; ++r)
	{
		m.Row[r][0] = basis[r * 3 + 0];
		m.Row[r][1] = basis[r * 3 + 1];
		m.Row[r][2] = basis[r * 3 + 2];
	}
	m.Row[0][3] = pos.x;
	m.Row[1][3] = pos.y;
	m.Row[2][3] = pos.z;
	return m;
}

ModelConditionFlags toFlags(const std::array<std::uint32_t, 19> &bits)
{
	ModelConditionFlags f;
	for (int w = 0; w < 19; ++w)
	{
		std::uint32_t v = bits[(size_t)w];
		for (int b = 0; v != 0; ++b, v >>= 1)
		{
			if (v & 1u)
			{
				f.set(w * 32 + b);
			}
		}
	}
	return f;
}

const char *kNoneBone = "none";

// An object as the FXList nuggets see it: the values of the call (the snapshot of the event) and the live object for the questions only it can answer.
class LiveFXObject : public FXObject
{
public:
	LiveFXObject(GameLogic &logic, Object *obj, ObjectID id, const Coord3D &pos, const Matrix3D &mtx, const ModelConditionFlags &flags)
		: m_logic(logic), m_obj(obj), m_id(id), m_pos(pos), m_mtx(mtx), m_flags(flags)
	{
	}
	static LiveFXObject of(GameLogic &logic, Object &obj)
	{
		return LiveFXObject(logic, &obj, obj.getID(), *obj.getPosition(), thingMatrix(*obj.getPosition(), obj.getBasis()), toFlags(obj.getModelConditionBits()));
	}
	std::uint32_t objectId() const override { return m_id; }
	Coord3D position() const override { return m_pos; }
	Matrix3D transform() const override { return m_mtx; }
	ModelConditionFlags modelConditions() const override { return m_flags; }
	bool passesObjectFilter(const ObjectFilter &filter) const override
	{
		return m_obj && ObjectFilterMatch::allows(m_logic, filter, *m_obj, m_logic.players().getLocalPlayer());
	}
	bool hasDrawable() const override { return m_obj && m_obj->clientHooks() != nullptr; } // SMOOTH-1: a client-bound object has its drawable
	float boundingCircleRadius() const override { return m_obj ? CombatQueries::boundingCircleRadius(*m_obj) : 0.0f; }
	int controllingPlayerIndex() const override
	{
		const Player *p = m_obj ? m_obj->getControllingPlayer() : nullptr;
		return p ? p->getPlayerIndex() : -1;
	}
	bool isControlledByLocalPlayer() const override
	{
		const Player *p = m_obj ? m_obj->getControllingPlayer() : nullptr;
		return p && p == m_logic.players().getLocalPlayer();
	}
	int relationshipToLocalPlayer() const override
	{
		const Player *local = m_logic.players().getLocalPlayer();
		return (m_obj && local) ? (int)local->getRelationship(m_obj->getTeam()) : (int)NEUTRAL;
	}
	bool hasKindOf(const char *kindOfName) const override { return m_obj && m_obj->isKindOfName(kindOfName); }
	bool isHorde() const override { return m_obj && m_obj->isKindOfName("HORDE"); }

private:
	GameLogic &m_logic;
	Object *m_obj;
	ObjectID m_id;
	Coord3D m_pos;
	Matrix3D m_mtx;
	ModelConditionFlags m_flags;
};

// SMOOTH-1 (merge with FX-2): what a nugget reads of an object, captured at the logic's call on the simulation owner. The object filters are evaluated for
// the filters of the FXLists the call can play (the list, or every choice of a list call); a filter that was not captured fails and is counted.
struct CapturedFXObject : public FXObject
{
	std::uint32_t id = 0;
	Coord3D pos;
	Matrix3D mtx;
	ModelConditionFlags flags;
	bool drawable = false;
	float radius = 0.0f;
	int owner = -1;
	bool localControlled = false;
	int relationship = (int)NEUTRAL;
	KindOfMaskType kindOf{};
	bool horde = false;
	std::map<const ObjectFilter *, bool> filters;
	mutable unsigned long long *uncapturedFilters = nullptr;

	std::uint32_t objectId() const override { return id; }
	Coord3D position() const override { return pos; }
	Matrix3D transform() const override { return mtx; }
	ModelConditionFlags modelConditions() const override { return flags; }
	bool passesObjectFilter(const ObjectFilter &filter) const override
	{
		auto it = filters.find(&filter);
		if (it == filters.end())
		{
			if (uncapturedFilters)
			{
				++*uncapturedFilters;
			}
			return false;
		}
		return it->second;
	}
	bool hasDrawable() const override { return drawable; }
	float boundingCircleRadius() const override { return radius; }
	int controllingPlayerIndex() const override { return owner; }
	bool isControlledByLocalPlayer() const override { return localControlled; }
	int relationshipToLocalPlayer() const override { return relationship; }
	bool hasKindOf(const char *kindOfName) const override
	{
		const int bit = ObjectTemplateInfoBuilder::kindOfIndex(kindOfName);
		return bit >= 0 && MaskTest(kindOf, (unsigned)bit);
	}
	bool isHorde() const override { return horde; }
};

LiveFXObject eventPrimary(GameLogic &logic, Object *obj, const FXEvent &e)
{
	Matrix3D m;
	for (int r = 0; r < 3; ++r)
	{
		for (int c = 0; c < 4; ++c)
		{
			m.Row[r][c] = e.transform[r * 4 + c];
		}
	}
	return LiveFXObject(logic, obj, e.primary, e.position, m, toFlags(e.conditions));
}
} // namespace

LiveFX::LiveFX(LiveGame &game, FXPlayback &playback) : m_game(game), m_mapWeather(game.logic().settings().snowy ? 1 : 0), m_playback(playback)
{
	m_playback.setWorld(this);
	m_game.logic().fxEvents().setSink(this);
	m_game.drawables().setFXHost(this);
	// lane LOCAL-28: the dynamic lights of the draw modules (W3DLightDraw) go to the same pool the FXList LightPulse sinks use (S-687)
	m_game.drawables().services().lightPulses = &m_playback.lightPulsesMutable();
}

LiveFX::~LiveFX()
{
	for (DrawableID id : m_lasers)
	{
		m_game.drawables().destroyClientDrawable(id); // their particle systems are this playback's
	}
	m_game.drawables().services().lightPulses = nullptr;
	m_game.drawables().setFXHost(nullptr);
	if (m_game.logic().fxEvents().sink() == this)
	{
		m_game.logic().fxEvents().setSink(nullptr);
	}
	if (m_playback.world() == this)
	{
		m_playback.setWorld(nullptr);
	}
}

std::vector<std::string> LiveFX::stops()
{
	std::vector<std::string> out = FXEventLog::stops();
	out.push_back("[S-682] live FX: ParticleSysBone systems follow their animated bone only for a draw module whose ParticlesAttachedToAnimatedBones is on and "
			 "only where the draw's pose defines the bone (RW 0x4C7795 -> RW 0x4B6D5F); the fire FX of a weapon, the FXEvent bones and the pristine bones still come "
			 "from the model's bind pose; ParticleSysBone FXTrigger / Persist / PersistID / HouseColor are ignored and OnlyIfOnWater systems are not created; the shooter's "
			 "stealth (RW 0x694C0D, NULL viewer) is read when the effect plays, not at the shot (lane STEALTH-1); muzzle flashes and recoil are not drawn; isWater is false (the shroud: S-4971)");
	out.push_back("[S-686] TransitionDamageFX: runs in the logic since lane FX-4 (RW 0x8BE077: the FXLists, OCLs and attached particle systems of a worse damage "
				  "state, the sub objects of every state); not ported: the rubble neighbours (RW 0x8BDF08, S-342), the OCL's secondary position (S-530), an OCL "
				  "call without a damage source (retail reads an invalid pointer); the drawable of RW 0x8BDDAC is taken as present; FXList and particle system "
				  "names are not checked at parse time (TransitionDamageFX::stops() counts the calls)");
	out.push_back(LaserUpdate::stopLine());
	out.push_back("[S-687] FXList nugget sinks (lane FEAT-BLDFX-1): TerrainScorch (RW 0x5E0045 -> donor BFME2 0x67EA3; the 500-entry buffer and the 3 x 3 atlas), DynamicDecal "
				  "(RW 0x5E05AB -> donor BFME2 0x1E0E43 / 0x330A37 / 0x10C785), LightPulse (RW 0x5DFAA3 -> donor BFME2 0x4423C -> 0x6DF81 / 0x6DE3D) and "
				  "CameraShakerVolume (RW 0x5DFE90 -> donor BFME2 0x65DAD -> 0x65B09) are presented by "
				  "the client (GameClient/ClientEffects.h, the device's terrain decals, the object shaders' four dynamic lights); INFERENCE: the light pulse adds a "
				  "linear-attenuation point light to the object shading (the D3D light's exact attenuation scale was not decoded), at most four pulses reach the "
				  "shader at once, and the camera shaker's random fudge uses a private fixed-seed generator (WWMath::Random_Float's state is not reproduced). Not "
				  "presented: AttachedModel (RW 0x5DFFA8), RayEffect (RW 0x5DF95D) and CursorParticleSystem (RW 0x5E0441) are noted as events (no retail "
				  "FXList uses RayEffect or CursorParticleSystem; two use AttachedModel); Laser is S-7800's; "
				  "EvaEvent plays through TheEva (RW 0x5DD9EE, AudioApi::reportEva) and is noted only when no Eva is installed; W3DLightDraw is still not drawn (S-113)");
	// lane SPELL-4
	out.push_back("[S-4642] BuffNugget buffs (GameClient/BuffDraw.h): BuffManager / BuffInstance / TBuff are ported (RW 0x671E56, 0x764483, 0x7641A2, 0x707FFF, "
				  "0x4D3376, 0x4D12FA, 0x4D1417, the refresh 0x7644EC, the suppression 0x7643F9, death 0x68D950), and the draw states and colour of "
				  "W3DBuffBuffer (RW 0x4D20C6 / 0x4D1ACD: W3D_Apply_Buff_Pass); the glow model is drawn by the live object instancer, so its order among the "
				  "blended surfaces is the renderer's and a mesh's offset is scaled with the drawable; an FX shader material keeps its own look; a paused game keeps the glow (RW 0x4D20F6 draws none); "
				  "IsComplexBuff (the glow outline) is unsupported in retail too");
	return out;
}

unsigned LiveFX::buffMeshCount(WW3DAssetManager &assets, const std::string &model, std::string &error)
{
	const RenderObjPrototype *proto = assets.Create_Render_Obj(model, &error);
	if (!proto)
	{
		error = "its model " + model + " does not load: " + error;
		return 0;
	}
	// RW 0x4D2817: the draw's loop over the sub objects; one without a mesh is passed over (RW 0x4D2878)
	const auto meshes = std::count_if(proto->SubObjects.begin(), proto->SubObjects.end(), [](const RenderSubObject &sub) { return sub.Mesh != nullptr; });
	if (meshes == 0)
	{
		error = "its model " + model + " has no mesh";
	}
	return (unsigned)meshes;
}

namespace
{
// a buff template's W3DBuffDraw; null with `error` set when BuffLogic::addBuff refuses the template
const W3DBuffDrawModuleData *buffDrawOf(const ThingTemplate &t, const std::string &thingTemplate, std::string &error)
{
	const ThingTemplate::ModuleInfo &draws = t.drawModules();
	const ThingTemplate::Nugget *first = draws.nuggets().empty() ? nullptr : &draws.nuggets().front();
	const W3DBuffDrawModuleData *data = first ? dynamic_cast<const W3DBuffDrawModuleData *>(first->data.get()) : nullptr;
	if (!first)
	{
		error = "No draw module specified for Buff! In Buff (" + thingTemplate + ")";
	}
	else if (!data)
	{
		error = "Buff " + thingTemplate + " requires a W3DBuffDrawModule.";
	}
	else if (data->m_modelName.empty())
	{
		error = "Buff " + thingTemplate + ": its W3DBuffDraw has no ModelName";
		return nullptr;
	}
	return data;
}
} // namespace

std::vector<std::pair<std::string, bool>> LiveFX::buffModels()
{
	std::set<std::string> templates;
	const FXListStore &lists = m_playback.fxLists();
	for (const std::string &name : lists.listNames())
	{
		const FXList *list = lists.findFXList(name);
		for (size_t i = 0; list && i < list->nuggets().size(); ++i)
		{
			const BuffFXNugget *buff = dynamic_cast<const BuffFXNugget *>(list->nuggets()[i].get());
			if (buff && !buff->m_isComplexBuff)
			{
				templates.insert({ buff->m_buffThingTemplate, buff->m_buffOrcTemplate, buff->m_buffInfantryTemplate, buff->m_buffCavalryTemplate,
					buff->m_buffTrollTemplate, buff->m_buffMumakilTemplate, buff->m_buffShipTemplate, buff->m_buffMonsterTemplate });
			}
		}
	}
	std::set<std::pair<std::string, bool>> models;
	for (const std::string &name : templates)
	{
		const ThingTemplate *t = m_game.logic().things().findTemplate(name);
		std::string error;
		if (const W3DBuffDrawModuleData *data = t ? buffDrawOf(*t, name, error) : nullptr)
		{
			models.insert({ data->m_modelName, data->m_preDraw });
		}
	}
	return { models.begin(), models.end() };
}

const LiveFX::BuffModel *LiveFX::buffModelOf(const std::string &thingTemplate)
{
	// BuffLogic::addBuff (RW 0x707FFF): the template's first draw module data must be a W3DBuffDraw's, its ModelName the model (W3DBuffDrawModuleData,
	// W3DBuffDraw.h)
	auto cached = m_buffModels.find(thingTemplate);
	if (cached == m_buffModels.end())
	{
		BuffModel model;
		const ThingTemplate *t = m_game.logic().things().findTemplate(thingTemplate);
		if (!t)
		{
			return nullptr;
		}
		std::string error;
		const W3DBuffDrawModuleData *data = buffDrawOf(*t, thingTemplate, error);
		if (!data)
		{
			m_buffErrors.insert(error);
		}
		else
		{
			model.name = data->m_modelName;
			model.preDraw = data->m_preDraw;
			model.meshCount = buffMeshCount(m_game.assets(), model.name, error);
			if (model.meshCount == 0)
			{
				m_buffErrors.insert("Buff " + thingTemplate + ": " + error);
				model.name.clear();
			}
		}
		cached = m_buffModels.emplace(thingTemplate, model).first;
	}
	return &cached->second;
}

bool LiveFX::turnOnBuff(const FXObject &obj, int type, const std::string &thingTemplate, int lifeFrames)
{
	// BuffNugget (BFME2 decomp BuffNuggetFXNugget.cpp): TheThingFactory->findTemplate (none: no buff, nothing to note); Drawable::TurnOnBuff -> MakeNormalBuff ->
	// BuffLogic::addBuff; a model refused there is in buffErrors
	const BuffModel *model = buffModelOf(thingTemplate);
	if (model && !model->name.empty())
	{
		m_buffs.turnOn(obj.objectId(), type, thingTemplate, model->name, lifeFrames < 0 ? 0u : (unsigned)lifeFrames, m_game.logic().getFrame(), model->meshCount,
			model->preDraw);
	}
	return true;
}

ClientSaveState LiveFX::saveClientState(std::string *notSaved)
{
	flushPending(); // the effects of the frames just run: a repair among them ends a fire the save would keep for good, its damage state being in the snapshot
	ClientSaveState out;
	for (const auto &kv : m_buffs.buffs())
	{
		if (object(kv.second.object)) // else gone in the frames just run: its drawable and BuffManager go with it at the next client frame
		{
			out.buffs.push_back(ClientBuffs::saved(kv.second));
		}
	}
	std::map<FXParticleSystem::ParticleSystemID, std::uint32_t> slots; // system -> TransitionDamageFX's slot
	for (const auto &kv : m_transitionSystems)
	{
		slots[kv.second] = kv.first.second;
	}
	for (auto &s : m_playback.particles().savedSystems([this](std::uint32_t id) { return object(id) != nullptr; }))
	{
		const auto slot = slots.find(s.first);
		s.second.hasSlot = slot != slots.end() && s.second.object != INVALID_ID;
		s.second.slot = s.second.hasSlot ? slot->second : 0;
		out.systems.push_back(std::move(s.second));
	}
	// a value the reader refuses (a mod's wind whose start and end are the same angle: 0 / 0) would make a save nobody can load: it goes without the systems
	ClientSaveState again;
	std::string why;
	if (!ClientSaveState::parse(out.encode(), again, &why))
	{
		out.systems.clear();
		if (notSaved)
		{
			*notSaved = "the particle systems are not saved: " + why;
		}
	}
	return out;
}

std::vector<std::string> LiveFX::loadClientState(const ClientSaveState &saved)
{
	std::vector<std::string> leftOut;
	size_t more = 0;
	const auto leaveOut = [&](const auto &b, const std::string &why, const char *what = "buff") {
		if (leftOut.size() < kMaxLeftOutLines)
		{
			leftOut.push_back(std::string("the saved ") + what + " " + b.thing + " of object " + std::to_string((unsigned)b.object) + ": " + why);
		}
		else
		{
			++more;
		}
	};
	// what the loaded game's drawables queued when they were made (EnteringStateFX) had played before the save: what is left of it is in the save. Not so for a
	// state the last logic frame before the save set and no drawn frame had shown yet: its effect is lost (S-5011)
	discardPending();
	m_buffs.clear();
	for (const ClientSaveState::Buff &b : saved.buffs)
	{
		const BuffModel *model = object(b.object) ? buffModelOf(b.thing) : nullptr;
		if (!object(b.object))
		{
			leaveOut(b, "no such object");
		}
		else if (!model)
		{
			leaveOut(b, "no such template");
		}
		else if (model->name.empty())
		{
			leaveOut(b, "its template has no usable model");
		}
		else if (!m_buffs.restore(b, model->name, model->meshCount, model->preDraw))
		{
			leaveOut(b, "its model has 1000 buffs already");
		}
	}
	m_buffs.restoredAll();
	// which systems come back, before one is made: a slave emits with its master only, so it goes with one that is left out (masters are after their slaves)
	std::vector<bool> there(saved.systems.size(), true);
	for (size_t i = saved.systems.size(); i-- > 0;)
	{
		const ClientSaveState::System &s = saved.systems[i];
		if (there[i])
		{
			const std::string why = s.object != INVALID_ID && !object(s.object) ? "no such object" : m_playback.particles().whyNotRestored(s);
			if (!why.empty())
			{
				there[i] = false;
				leaveOut(s, why, "particle system");
			}
		}
		if (!there[i] && s.slave > 0 && s.slave <= i)
		{
			there[s.slave - 1] = false;
		}
	}
	std::vector<FXParticleSystem::ParticleSystemID> ids(saved.systems.size(), FXParticleSystem::INVALID_PARTICLE_SYSTEM_ID);
	for (size_t i = 0; i < saved.systems.size(); ++i)
	{
		const ClientSaveState::System &s = saved.systems[i];
		if (!there[i])
		{
			continue;
		}
		ids[i] = m_playback.particles().restoreSystem(s, s.slave > 0 && s.slave <= i ? ids[s.slave - 1] : FXParticleSystem::INVALID_PARTICLE_SYSTEM_ID);
		if (s.hasSlot)
		{
			m_transitionSystems[std::make_pair(s.object, s.slot)] = ids[i];
		}
	}
	if (more > 0)
	{
		leftOut.push_back("and " + std::to_string(more) + " more");
	}
	return leftOut;
}

void LiveFX::updateBuffOwners()
{
	std::vector<ObjectID> owners;
	for (const auto &kv : m_buffs.buffs())
	{
		if (owners.empty() || owners.back() != kv.first.first) // ordered by object
		{
			owners.push_back(kv.first.first);
		}
	}
	for (ObjectID id : owners)
	{
		const Object *o = object(id);
		if (o && o->isEffectivelyDead())
		{
			m_buffs.ownerDead(id);
		}
	}
}

bool LiveFX::turnOffBuff(const FXObject &obj, int type)
{
	m_buffs.turnOff(obj.objectId(), type, false); // RW 0x671EC6: not immediate (fades out)
	return true;
}

bool LiveFX::tintDrawable(const FXObject &obj, const RGBColor &color, unsigned attackFrames, unsigned decayFrames, unsigned sustainFrames, float frequency, float amplitude)
{
	m_game.drawables().requestTint(obj.objectId(), color, attackFrames, decayFrames, sustainFrames, frequency, amplitude);
	return true;
}

Object *LiveFX::object(ObjectID id) const
{
	return id != INVALID_ID ? m_game.logic().findObjectByID(id) : nullptr;
}

std::uint32_t LiveFX::logicFrame() const
{
	return m_game.logic().getFrame();
}

float LiveFX::groundHeight(float x, float y)
{
	return m_game.logic().getGroundHeight(x, y);
}

bool LiveFX::viewShake(const Coord3D &epicenter, int type, float angle)
{
	if (m_viewShakes.size() >= 64)
	{
		m_viewShakes.erase(m_viewShakes.begin());
		++m_stats.viewShakesDropped;
	}
	m_viewShakes.push_back(ViewShake{ epicenter, type, angle });
	++m_stats.viewShakes;
	return true;
}

bool LiveFX::playSound(const std::string &eventName, const Coord3D *pos, int playerIndex)
{
	AudioManager *audio = AudioApi::current();
	if (!audio)
	{
		return false; // noted as an FXPlayback event, and AudioApi counts nothing: no manager is a wiring state, not a call
	}
	++m_stats.sounds;
	// RW 0x5DF85E: the event carries the controlling player of the object the nugget played on (-1: none)
	AudioEventRTS event = pos ? AudioEventRTS(eventName, *pos) : AudioEventRTS(eventName);
	event.setPlayerIndex(playerIndex);
	audio->addAudioEvent(event);
	return true;
}

// the bone's transform in the model's bind pose, the drawable scale applied to the whole matrix (ZH scales the root transform before reading the bone).
// `subObjects`: also accept a sub object of that name (the FX paths, ZH doSingleBoneName); false for ParticleSysBone, whose lookup is bones only (lane FX-3:
// RW 0x4C6514 asks the render object's vtable +0xC8 with the bone name, at 0x4C671A .. 0x4C6728, and tests the returned index against 0; INFERENCE from ZH
// rendobj.h's virtual order and the +0xCC call that takes that index: Get_Bone_Index, which an HLod answers from its HTree's pivots alone)
bool LiveFX::modelBone(const RenderObjPrototype *proto, const std::string &bone, float scale, Matrix3D &out, bool subObjects)
{
	if (!proto || !proto->Tree || bone.empty() || bone == kNoneBone)
	{
		return false;
	}
	auto key = std::make_pair(proto, (subObjects ? "s:" : "b:") + bone);
	auto it = m_boneCache.find(key);
	if (it == m_boneCache.end())
	{
		std::pair<bool, Matrix3D> v(false, Matrix3D());
		// ZH doSingleBoneName: the bone (0 = not found: ZH treats the root as not found), else a sub object of that name and the bone it hangs on
		int index = proto->Tree->Get_Bone_Index(bone);
		if (index <= 0 && subObjects)
		{
			const int sub = W3DFindSubObjectByName(*proto, bone);
			index = sub >= 0 ? proto->SubObjects[(size_t)sub].BoneIndex : -1;
		}
		if (index > 0)
		{
			HTreePose pose;
			proto->Tree->Base_Pose(Matrix3D(), pose);
			if ((size_t)index < pose.Transform.size())
			{
				v = std::make_pair(true, pose.Transform[(size_t)index]);
			}
		}
		if (!v.first && m_stats.missingBones.size() < 200)
		{
			m_stats.missingBones.insert(proto->Name + ":" + bone);
		}
		it = m_boneCache.emplace(key, v).first;
	}
	if (!it->second.first)
	{
		return false;
	}
	out = it->second.second;
	if (scale != 1.0f)
	{
		for (int r = 0; r < 3; ++r)
		{
			for (int c = 0; c < 4; ++c)
			{
				out.Row[r][c] *= scale;
			}
		}
	}
	return true;
}

namespace
{
// lane VISUAL-2: the presented snapshot's shroud view while a shroud is displayed for a local player (VIS-1: a bare map load, an all-vision observer
// and a game without a displayed shroud see everything)
const ShroudView *displayedShroud(const LogicSnapshot *snap)
{
	const ShroudView *v = snap ? snap->shroud.get() : nullptr;
	return v && v->displayed && v->localPlayer >= 0 ? v : nullptr;
}
} // namespace

// lane VISUAL-2 (S-682's shroud part). TARGET FACTS: the FX and particle code asks the local player's cell status at a point (RW 0xB4D990 / 0xB4D9A0: 0
// clear, 1 fogged, 2 shrouded; FXList::doFXPos skips a list without PlayEvenIfShrouded unless clear, RW 0x5E21D8 area; a ShroudEmitter particle is not
// created where the cell is SHROUDED: RW 0x5FC39A `cmp eax, 1; jg`, a fogged cell still creates it, ParticleSys.cpp). INFERENCE (S-4971): it reads the presented snapshot's view, the one the drawn shroud shows (GodotGameWorld::
// refresh_shroud), not the logic's live cells (a logic frame may be ahead of the picture); the view holds the local player's cells (and an observed
// player's allies', CASTER-1)
int LiveFX::shroudStatusAt(const Coord3D &pos)
{
	const std::shared_ptr<const LogicSnapshot> snap = m_game.presentedSnapshot();
	const ShroudView *v = displayedShroud(snap.get());
	return v ? (int)v->statusAt(pos.x, pos.y) : (int)FX_SHROUD_CLEAR;
}

// RW 0x5E2282 (FXList::doFXObj's test): the object's status for the local player (RW 0x68D8F7) above PARTIAL_CLEAR; an object without partition data
// (Object + 0x4E4 == 0) asks its position's cell, not CLEAR: skipped (RW 0x5E22C4 .. 0x5E22F9). INFERENCE (S-4971): the status is the
// presented record's (ObjectSnapshot::shroudRecord stands for the partition data); an object the presented snapshot does not hold yet (created this
// frame) asks its position's cell
bool LiveFX::objectShroudedForLocalPlayer(const FXObject &obj)
{
	const std::shared_ptr<const LogicSnapshot> snap = m_game.presentedSnapshot();
	const ShroudView *v = displayedShroud(snap.get());
	if (!v)
	{
		return false;
	}
	const ObjectSnapshot *rec = snap->find(obj.objectId());
	if (rec && rec->shroudRecord)
	{
		return rec->objectShroud > (int)OBJECTSHROUD_PARTIAL_CLEAR;
	}
	const Coord3D p = obj.position();
	return v->statusAt(p.x, p.y) != CELLSHROUD_CLEAR;
}

FXParticleSystem::ParticleAttachInfo LiveFX::attachedDrawable(std::uint32_t drawableId, const std::string &boneName)
{
	FXParticleSystem::ParticleAttachInfo info;
	Drawable *d = m_game.drawables().find(drawableId);
	if (!d)
	{
		return info;
	}
	info.found = true;
	// lane VISUAL-2, RW 0x5FA2CE: a system on a drawable does not emit while the drawable is fully obscured by the shroud (+0x440, RW 0x64849E's
	// grace-adjusted >= FOGGED: GameClient/DrawableShroud.h) or not visible (+0x441 == 0, RW 0x5FA380: r2, Drawable::presentedLook: a drawable a
	// container hid, an enemy's invisible object, one in the shroud)
	info.shrouded = d->shroudLook().fullyObscured;
	{
		const std::shared_ptr<const LogicSnapshot> snap = m_game.presentedSnapshot();
		info.hidden = d->presentedLook(snap.get(), displayedShroud(snap.get()) != nullptr).hidden;
	}
	info.position = *d->getPosition();
	info.transform = thingMatrix(info.position, d->getBasis());
	if (!boneName.empty())
	{
		for (const DrawEntry &e : d->entries())
		{
			if (e.draw && modelBone(e.draw->frame().model, boneName, d->getInstanceScale(), info.boneTransform))
			{
				info.hasBone = true;
				break;
			}
		}
	}
	return info;
}

FXParticleSystem::ParticleAttachInfo LiveFX::attachedObject(std::uint32_t objectId, const std::string &boneName, int)
{
	FXParticleSystem::ParticleAttachInfo info;
	Object *o = object(objectId);
	if (!o || o->isDestroyed())
	{
		return info;
	}
	info.found = true;
	info.position = *o->getPosition();
	info.transform = thingMatrix(info.position, o->getBasis());
	// lane VISUAL-2, RW 0x5FA2CE: a system on an object does not emit while the object's status for the local player is FOGGED or SHROUDED (no grace);
	// the presented record's status, else (not presented yet) its position's cell (S-4971). RW 0x68D8F7 answers CLEAR for an object without partition
	// data (a contained one, record status 0 here); its drawable's visible byte decides then (below)
	const std::shared_ptr<const LogicSnapshot> snap = m_game.presentedSnapshot();
	const ShroudView *v = displayedShroud(snap.get());
	if (v)
	{
		const ObjectSnapshot *rec = snap->find(o->getID());
		info.shrouded = rec ? rec->objectShroud >= (int)OBJECTSHROUD_FOGGED : v->statusAt(info.position.x, info.position.y) != CELLSHROUD_CLEAR;
	}
	const Drawable *od = m_game.drawables().findByObject(o->getID());
	// r2, RW 0x5FA6DD .. 0x5FA6F2: the object's drawable (RW 0x70E013) not visible (+0x441 == 0): hidden (Drawable::presentedLook)
	if (od)
	{
		info.hidden = od->presentedLook(snap.get(), v != nullptr).hidden;
	}
	if (!boneName.empty() && od)
	{
		for (const DrawEntry &e : od->entries())
		{
			if (e.draw && modelBone(e.draw->frame().model, boneName, od->getInstanceScale(), info.boneTransform))
			{
				info.hasBone = true;
				break;
			}
		}
	}
	return info;
}

bool LiveFX::boneWorldMatrix(const FXObject &obj, const std::string &boneName, Matrix3D &out)
{
	const Drawable *d = m_game.drawables().findByObject(obj.objectId()); // the render side's drawable (SMOOTH-1)
	return d && drawableBoneWorldMatrix(*d, boneName, out);
}

bool LiveFX::drawableBoneWorldMatrix(const Drawable &d, const std::string &boneName, Matrix3D &out)
{
	std::string lower = boneName;
	for (char &c : lower)
	{
		c = (char)std::tolower((unsigned char)c);
	}
	for (const DrawEntry &e : d.entries())
	{
		Matrix3D bone;
		if (e.draw && modelBone(e.draw->frame().model, lower, d.getInstanceScale(), bone))
		{
			Matrix3D::Multiply(thingMatrix(*d.getPosition(), d.getBasis()), bone, &out);
			return true;
		}
	}
	return false;
}

std::vector<FXBoneTransform> LiveFX::boneWorldTransforms(const FXObject &obj, const std::string &boneName, int startIndex, int maxBones)
{
	// RW 0x672AEE: the plain name for index 0, else NAME01.. until the first miss
	std::vector<FXBoneTransform> out;
	for (int i = startIndex; (int)out.size() < maxBones && i <= (startIndex != 0 ? 99 : 0); ++i)
	{
		char buffer[300];
		if (i == 0)
		{
			std::snprintf(buffer, sizeof(buffer), "%s", boneName.c_str());
		}
		else
		{
			std::snprintf(buffer, sizeof(buffer), "%s%02d", boneName.c_str(), i);
		}
		FXBoneTransform t;
		if (!boneWorldMatrix(obj, buffer, t.transform))
		{
			break;
		}
		const Vector3 p = t.transform.Get_Translation();
		t.position = Coord3D{ p.X, p.Y, p.Z };
		out.push_back(t);
	}
	return out;
}

bool LiveFX::laser(const std::string &laserTemplate, const FXObject *parent, const Coord3D *start, const Coord3D *end, const FXObject *secondary)
{
	// RW 0x5DFC5A .. 0x5DFCB7: no such template or no LaserUpdate on its drawable: retail does nothing more (the drawable of the second stays for good)
	const ThingTemplate *tt = m_game.logic().things().findTemplate(laserTemplate);
	if (!tt)
	{
		m_stats.laserErrors.insert(laserTemplate + ": no such template");
		return true;
	}
	Drawable *d = m_game.drawables().createClientDrawable(*tt, &m_game.logic().modules());
	LaserUpdate *update = nullptr;
	for (size_t i = 0; d && !update && i < d->clientModules().size(); ++i)
	{
		update = dynamic_cast<LaserUpdate *>(d->clientModules()[i].get());
	}
	if (!update)
	{
		m_stats.laserErrors.insert(laserTemplate + ": its drawable has no LaserUpdate");
		if (d)
		{
			m_game.drawables().destroyClientDrawable(d->getID());
		}
		return true;
	}
	const auto drawableOf = [this](const FXObject &o) -> std::uint32_t {
		const Drawable *od = m_game.drawables().findByObject(o.objectId());
		return od ? od->getID() : 0;
	};
	const std::uint32_t parentObject = parent ? parent->objectId() : 0;
	const bool lives = secondary && parent ? update->initLaserBetween(*this, parentObject, drawableOf(*parent), drawableOf(*secondary))
										   : update->initLaser(*this, parentObject, start, end);
	if (!lives)
	{
		m_game.drawables().destroyClientDrawable(d->getID());
		return true;
	}
	m_lasers.push_back(d->getID());
	return true;
}

void LiveFX::clientStep()
{
	// the lasers' client updates, in the order they were made; one that is over goes
	DrawableManager &drawables = m_game.drawables();
	const auto over = [&](DrawableID id) {
		const Drawable *d = drawables.find(id);
		if (!d)
		{
			return true;
		}
		for (const std::unique_ptr<DrawableModule> &m : d->clientModules())
		{
			auto *update = dynamic_cast<LaserUpdate *>(m.get());
			if (update && !update->clientUpdate(*this))
			{
				drawables.destroyClientDrawable(id);
				return true;
			}
		}
		return false;
	};
	m_lasers.erase(std::remove_if(m_lasers.begin(), m_lasers.end(), over), m_lasers.end());
}

const FXParticleSystem::ParticleSystemTemplate *LiveFX::laserParticleTemplate(const std::string &name)
{
	const FXParticleSystem::ParticleSystemTemplate *t = m_playback.particleTemplates().findTemplate(name);
	if (!t)
	{
		m_stats.unresolvedParticleSystems.insert(name);
	}
	return t;
}

bool LiveFX::laserLogicBone(std::uint32_t parentObject, const std::string &bone, bool onTurret, Coord3D &out)
{
	const Object *o = object(parentObject);
	ProjectileLaunchOffsets *bones = m_game.logic().combat().launchOffsets();
	float m[12];
	if (onTurret || !o || !bones || !bones->singleLogicalBone(*o, bone, m)) // on a turret (RW 0x68E807): S-7800
	{
		m_stats.laserErrors.insert("no laser: " + std::string(onTurret ? "ParentFireBoneOnTurret is not ported (S-7800), bone " : "the parent has no one bone ") + bone);
		return false;
	}
	out = ConvertBonePosToWorldPos(*o, Coord3D{ m[3], m[7], m[11] }); // RW 0x68C5AF
	return true;
}

bool LiveFX::laserDrawablePosition(std::uint32_t drawable, Coord3D &out)
{
	const Drawable *d = m_game.drawables().find(drawable);
	if (d)
	{
		out = *d->getPosition();
	}
	return d != nullptr;
}

bool LiveFX::laserDrawableBone(std::uint32_t drawable, const std::string &bone, Coord3D &out)
{
	const Drawable *d = m_game.drawables().find(drawable);
	Matrix3D m;
	if (!d || !drawableBoneWorldMatrix(*d, bone, m))
	{
		return false;
	}
	const Vector3 t = m.Get_Translation();
	out = Coord3D{ t.X, t.Y, t.Z };
	return true;
}

bool LiveFX::laserObjectHeight(std::uint32_t drawable, float &out)
{
	const Drawable *d = m_game.drawables().find(drawable);
	const Object *o = d ? object(d->getObjectID()) : nullptr;
	if (o)
	{
		out = ObjectGeometry::maxHeightAbovePosition(o->geometryShapes());
	}
	return o != nullptr;
}

// DONOR ZH W3DModelDraw::handleWeaponFireFX through RW 0x671402 (every model draw in list order, the first that takes it wins)
bool LiveFX::handleWeaponFireFX(const Drawable &shooter, const FXEvent &e, const FXList *fx)
{
	const Drawable *d = &shooter;
	for (const DrawEntry &entry : d->entries())
	{
		if (!entry.draw)
		{
			continue;
		}
		const W3DDrawFrame f = entry.draw->frame();
		const ModelConditionInfo *state = f.modelState;
		if (!state || e.weaponSlot < 0 || (size_t)e.weaponSlot >= state->weaponFireFXBone.size())
		{
			continue;
		}
		const std::string &boneName = state->weaponFireFXBone[(size_t)e.weaponSlot];
		if (boneName.empty())
		{
			continue; // no barrel for the slot in this module: retail's barrel list is empty, the module does not take it
		}
		// the barrel's fire FX bone: NAME01.. (barrel + 1), else the plain name (ZH validateWeaponBarrelInfo's numbered then plain lookup)
		char numbered[300];
		std::snprintf(numbered, sizeof(numbered), "%s%02d", boneName.c_str(), e.barrel + 1);
		Matrix3D bone;
		const float scale = d->getInstanceScale();
		const bool found = modelBone(f.model, numbered, scale, bone) || modelBone(f.model, boneName, scale, bone);
		Matrix3D world = thingMatrix(*d->getPosition(), d->getBasis());
		if (found)
		{
			Matrix3D::Multiply(thingMatrix(*d->getPosition(), d->getBasis()), bone, &world);
		}
		else
		{
			++m_stats.boneMisses;
		}
		const Vector3 t = world.Get_Translation();
		const Coord3D pos{ t.X, t.Y, t.Z };
		FXList::doFXPos(fx, m_playback.services(), m_playback.fxLists(), &pos, &world, e.weaponSpeed, &e.secondaryPosition);
		++m_stats.fireFXAtBone;
		return true;
	}
	return false;
}

struct LiveFX::Captured : public CapturedFXObject
{
};

void LiveFX::onFXEvent(const FXEvent &e)
{
	// on the simulation owner: capture, never play (the playback, the drawables and the audio belong to the render side)
	GameLogic &logic = m_game.logic(); // on the simulation owner: LiveGame::logic does not wait there
	std::vector<const FXList *> lists;
	auto addList = [&](const std::string &n) {
		if (const FXList *fx = m_playback.fxLists().findFXList(n))
		{
			lists.push_back(fx);
		}
	};
	if (e.kind != FXEvent::OBJECT_SOUND && e.kind != FXEvent::ATTACH_PARTICLE_SYSTEM && e.kind != FXEvent::DESTROY_PARTICLE_SYSTEM)
	{
		if (e.choices)
		{
			for (const std::string &n : *e.choices)
			{
				addList(n);
			}
		}
		else if (e.fxList)
		{
			addList(*e.fxList);
		}
	}
	const Player *local = logic.players().getLocalPlayer();
	auto capture = [&](ObjectID id, bool primary) -> std::shared_ptr<Captured> {
		Object *o = object(id);
		if (!o)
		{
			return nullptr;
		}
		auto c = std::make_shared<Captured>();
		c->id = o->getID();
		c->pos = *o->getPosition();
		c->mtx = thingMatrix(*o->getPosition(), o->getBasis());
		c->flags = toFlags(o->getModelConditionBits());
		c->drawable = o->clientHooks() != nullptr;
		c->radius = CombatQueries::boundingCircleRadius(*o);
		const Player *p = o->getControllingPlayer();
		c->owner = p ? p->getPlayerIndex() : -1;
		c->localControlled = p && p == local;
		c->relationship = local ? (int)local->getRelationship(o->getTeam()) : (int)NEUTRAL;
		c->kindOf = o->getKindOf();
		c->horde = o->isKindOfName("HORDE");
		for (const FXList *fx : lists)
		{
			for (const std::unique_ptr<FXNugget> &n : fx->nuggets())
			{
				const ObjectFilter *f = primary ? n->m_sourceObjectFilter.get() : n->m_objectFilter.get();
				if (f && !c->filters.count(f))
				{
					c->filters[f] = ObjectFilterMatch::allows(logic, *f, *o, local);
				}
			}
		}
		c->uncapturedFilters = &m_stats.uncapturedFilters;
		return c;
	};
	Pending p;
	p.event = e;
	p.primary = capture(e.primary, true);
	p.secondary = capture(e.secondary, false);
	m_pending.push_back(std::move(p));
}

// Retail binds an object's drawable while it creates the object (GameClient::sendObjectCreated RW 0x628882: the drawable is made at 0x6288D3 and bound at
// 0x6288DC -> RW 0x625AA4 -> Object::friend_bindToDrawable RW 0x690F02), so an effect played on the object later in the same frame finds it. Here the
// drawable is made when the presentation reaches the frame of the creation (LiveGame::present), which can be after the effect's flush.
bool LiveFX::waitsForDrawable(const Pending &p, UnsignedInt shownFrame) const
{
	const FXEvent &e = p.event;
	const bool readsDrawable = e.kind == FXEvent::OBJECT_FX || e.kind == FXEvent::WEAPON_FIRE_FX
		|| (e.kind == FXEvent::POSITION_FX && (e.drawablePosition || e.drawableMatrix));
	// once the effect's own frame is shown the object's creation is applied too: no drawable then means none is coming (a dead object's), and the wait ends
	if (!readsDrawable || shownFrame >= e.frame)
	{
		return false;
	}
	const auto missing = [&](const std::shared_ptr<Captured> &o) { return o && o->drawable && !m_game.drawables().findByObject(o->id); };
	// doFXObj reads bones of the second object too (ParticleSystem's CreateBoneAtTarget and TargetBoneOverride, RW 0x5E1270); a weapon's fire effect is a doFXObj(source, victim) too
	// when no draw module takes the shot (RW 0x4B1B5A)
	return missing(p.primary) || (e.kind != FXEvent::POSITION_FX && missing(p.secondary));
}

void LiveFX::flushPending()
{
	// the render side at a worker-idle point (the live drawables and the logic may be read; nothing runs beside it)
	std::vector<Pending> events, waiting;
	events.swap(m_pending);
	const std::shared_ptr<const LogicSnapshot> shown = m_game.presentedSnapshot();
	for (Pending &p : events)
	{
		if (shown && waitsForDrawable(p, shown->frame))
		{
			waiting.push_back(std::move(p));
			continue;
		}
		play(p);
	}
	m_pending.insert(m_pending.begin(), std::make_move_iterator(waiting.begin()), std::make_move_iterator(waiting.end()));
	std::vector<std::pair<DrawableID, std::string>> states;
	states.swap(m_pendingStates);
	for (const auto &st : states)
	{
		playEnteringStateFX(st.first, st.second);
	}
}

void LiveFX::play(const Pending &pending)
{
	const FXEvent &e = pending.event;
	// a list call: the pick is a client draw (RW 0x6D32E4) made here, in the call order of the logic's synchronous events
	const std::string *name = e.fxList;
	if (e.choices)
	{
		const int pick = m_playback.clientRandom().value(0, (int)e.choices->size() - 1);
		name = &(*e.choices)[(size_t)pick];
		if (!FXEventLog::isFXName(*name) || (e.kind == FXEvent::OBJECT_SOUND && AsciiStringUtil::compareNoCase(*name, "NoSound") == 0))
		{
			++m_stats.skipped["picked None"];
			return;
		}
	}
	// AUDIO-3: the request log names the FX call site, the list and the object it played on
	AudioLog::Scope logScope([&] { return std::string("fx ") + e.site + " " + *name + " obj " + std::to_string((unsigned)e.primary); });
	if (e.kind == FXEvent::OBJECT_SOUND)
	{
		// RW 0x860AD5 -> 0x6DB5B3: retain the object ID for the audio owner's position query.
		if (AudioApi::playSoundForObject(*name, e.primary, pending.primary ? pending.primary->owner : -1))
		{
			++m_stats.played[e.site];
		}
		else
		{
			++m_stats.skipped["no audio manager"];
		}
		return;
	}
	if (e.kind == FXEvent::ATTACH_PARTICLE_SYSTEM || e.kind == FXEvent::DESTROY_PARTICLE_SYSTEM)
	{
		playTransitionSystem(e);
		return;
	}
	const FXList *fx = m_playback.fxLists().findFXList(*name);
	if (!fx)
	{
		m_stats.missingFXLists.insert(*name);
		++m_stats.skipped["unknown FXList"];
		return;
	}
	// SMOOTH-1: the objects as they were at the call (captured), the event's own position / transform / conditions for the primary
	CapturedFXObject primaryView;
	if (pending.primary)
	{
		primaryView = *pending.primary;
	}
	primaryView.id = e.primary;
	primaryView.pos = e.position;
	{
		Matrix3D m;
		for (int r = 0; r < 3; ++r)
		{
			for (int c = 0; c < 4; ++c)
			{
				m.Row[r][c] = e.transform[r * 4 + c];
			}
		}
		primaryView.mtx = m;
	}
	primaryView.flags = toFlags(e.conditions);
	primaryView.uncapturedFilters = &m_stats.uncapturedFilters;
	const CapturedFXObject *secondaryObj = pending.secondary.get();
	const Drawable *primaryDrawable = m_game.drawables().findByObject(e.primary);
	switch (e.kind)
	{
	case FXEvent::POSITION_FX:
	{
		// Local 22 (#163): the primary's drawable pose (RW 0x70E013 Object::getDrawable). AIGiantBirdAttackState::onEnter skips the call without a
		// drawable (RW 0x76B85D). Weapon::preFireWeapon (RW 0x6CEA25) and WeaponFireSpecialAbilityUpdate::startUnpacking (RW 0x895FF3) do not test it
		// (retail would dereference null); INFERENCE: the port skips there too, so a logic-only object without a drawable gets no call.
		if (e.drawablePosition || e.drawableMatrix)
		{
			if (!pending.primary || !pending.primary->drawable || !primaryDrawable)
			{
				++m_stats.skipped["PositionFX without a drawable"];
				return;
			}
		}
		// RW 0x676711 .. 0x67679A (Drawable::getPosition, DONOR BFME2 0x002759A5 DrawableGetPosition.cpp): the drawable's interpolated position.
		const Coord3D *pos = e.drawablePosition ? primaryDrawable->getPosition() : &e.position;
		// RW 0x6765B9 .. 0x676706 (Drawable::getTransformMatrix, DONOR BFME2 0x002759A5 DrawableGetPosition.cpp): the drawable's interpolated matrix.
		Matrix3D m;
		const bool hasMtx = e.drawableMatrix || e.hasTransform;
		if (e.drawableMatrix)
		{
			m = thingMatrix(*primaryDrawable->getPosition(), primaryDrawable->getBasis());
		}
		else if (e.hasTransform)
		{
			m = primaryView.transform();
		}
		// RW 0x494615 -> RW 0x5E21D8 (DONOR BFME2 0x00094C29 -> 0x001E296E): FXList::doFXPos forwards (pos, mtx, primarySpeed, secondary) to each nugget's
		// doFXPos (RW 0x5E2257 .. 0x5E2268). When drawablePosition && hasSecondaryPosition (RW 0x6CEA40 .. 0x6CEA50, RW 0x89600E .. 0x89601E), secondary is
		// also d->getPosition().
		const Coord3D *secondary = e.hasSecondaryPosition ? (e.drawablePosition ? primaryDrawable->getPosition() : &e.secondaryPosition) : nullptr;
		FXList::doFXPos(fx, m_playback.services(), m_playback.fxLists(), pos, hasMtx ? &m : nullptr, e.weaponSpeed, secondary);
		break;
	}
	case FXEvent::OBJECT_FX:
	{
		const CapturedFXObject &p = primaryView;
		if (e.bone && pending.primary && primaryDrawable)
		{
			// lane INTEG-1, RW 0x821236 .. 0x8212CF (a LevelUpFx entry with a bone on an object with a drawable): the transform starts as the identity and takes
			// the bone's world transform from the first draw module that has it (RW 0x672B5B, the result is not tested: a miss plays at the identity);
			// doFXPos(fx, its translation, it, 0, null)
			Matrix3D m;
			if (!boneWorldMatrix(p, *e.bone, m))
			{
				++m_stats.boneMisses;
			}
			const Vector3 t = m.Get_Translation();
			const Coord3D pos{ t.X, t.Y, t.Z };
			FXList::doFXPos(fx, m_playback.services(), m_playback.fxLists(), &pos, &m, 0.0f, nullptr);
			break;
		}
		FXList::doFXObj(fx, m_playback.services(), m_playback.fxLists(), &p, secondaryObj);
		break;
	}
	case FXEvent::OBJECT_SOUND:
		break; // handled above
	case FXEvent::WEAPON_FIRE_FX:
	{
		// RW 0x6CC915: no drawable on the shooter, no fire FX block at all
		if (!pending.primary || !pending.primary->drawable || !primaryDrawable)
		{
			++m_stats.skipped["FireFX without a drawable"];
			return;
		}
		// RW 0x6CC915 (lane STEALTH-1): the block runs when the shooter is the local player's (RW 0x68B749), or not stealthed and undetected (RW 0x6CCB91 calls
		// RW 0x694C0D with a NULL viewer), or the weapon has PlayFXWhenStealthed (+0x135)
		if (const Object *shooter = object(e.primary))
		{
			const Player *local = m_game.logic().players().getLocalPlayer();
			if ((!local || shooter->getControllingPlayer() != local) && !e.playWhenStealthed && InvisibilityManager::isStealthedAndUndetected(*shooter, nullptr))
			{
				++m_stats.skipped["FireFX of a shooter stealthed for the local player"];
				return;
			}
		}
		if (!handleWeaponFireFX(*primaryDrawable, e, fx))
		{
			// RW 0x4B1B5A: doFXObj(fx, source, victim)
			FXList::doFXObj(fx, m_playback.services(), m_playback.fxLists(), &primaryView, secondaryObj);
			++m_stats.fireFXOnObject;
		}
		break;
	}
	}
	++m_stats.played[e.site];
}

// lane FX-4, TransitionDamageFX (RW 0x8BE077): the systems the logic module keeps per slot. ATTACH: createParticleSystem (RW 0x5F526A; RW 0x73AECB stored
// NULL for a name the FXParticleSystem store lacks: nothing is made), setPosition with the model-space position (RW 0x5F2F2D), attachToObject (RW 0x5F32D7),
// the ID kept in the slot (an earlier ID there is overwritten, as retail's slot is). DESTROY: the slot's system, if it still exists, is destroyed
// (RW 0x5F5379: it stops emitting, its particles live out) and the slot cleared
void LiveFX::playTransitionSystem(const FXEvent &e)
{
	const std::pair<ObjectID, std::uint32_t> key(e.primary, e.slot);
	if (e.kind == FXEvent::DESTROY_PARTICLE_SYSTEM)
	{
		auto it = m_transitionSystems.find(key);
		if (it == m_transitionSystems.end())
		{
			return;
		}
		if (FXParticleSystem::ParticleSystem *s = m_playback.particles().findParticleSystemByID(it->second))
		{
			s->destroy();
			++m_stats.transitionSystemsDestroyed;
		}
		m_transitionSystems.erase(it);
		++m_stats.played[e.site];
		return;
	}
	const FXParticleSystem::ParticleSystemTemplate *t = m_playback.particleTemplates().findTemplate(*e.fxList);
	if (!t)
	{
		m_stats.unresolvedParticleSystems.insert(*e.fxList);
		return;
	}
	const FXParticleSystem::ParticleSystemID id = m_playback.particles().createParticleSystem(t, true);
	FXParticleSystem::ParticleSystem *sys = m_playback.particles().findParticleSystemByID(id);
	if (!sys)
	{
		return; // refused (cap / LOD)
	}
	sys->setPosition(e.position);
	sys->attachToObject(e.primary);
	m_transitionSystems[key] = id;
	++m_stats.transitionSystemsCreated;
	++m_stats.played[e.site];
}

bool LiveFX::enteringStateFX(DrawableID id, const std::string &name)
{
	// SMOOTH-1: called while the render side applies the client events (the worker may be running): queued, played at the next idle point
	if (!m_game.drawables().find(id))
	{
		return false;
	}
	m_pendingStates.emplace_back(id, name);
	return true;
}

bool LiveFX::playEnteringStateFX(DrawableID id, const std::string &name)
{
	Drawable *d = m_game.drawables().find(id);
	Object *o = d ? object(d->getObjectID()) : nullptr;
	if (!o)
	{
		return false;
	}
	const FXList *fx = m_playback.fxLists().findFXList(name);
	if (!fx)
	{
		m_stats.missingFXLists.insert(name);
		return false;
	}
	const LiveFXObject p = LiveFXObject::of(m_game.logic(), *o);
	FXList::doFXObj(fx, m_playback.services(), m_playback.fxLists(), &p, nullptr);
	++m_stats.played["EnteringStateFX"];
	return true;
}

void LiveFX::destroySystems(const ParticleBoneFollow::Record *first, const ParticleBoneFollow::Record *last)
{
	for (; first != last; ++first)
	{
		if (FXParticleSystem::ParticleSystem *s = m_playback.particles().findParticleSystemByID(first->system))
		{
			s->destroy(); // ZH stopClientParticleSystems: the system stops emitting, its particles live out
			++m_stats.attachedDestroyed;
		}
	}
}

// RW 0x4C6514 is a draw module's own: its change flag (+0x48), its states (+0x14, +0x18) and its systems (+0x64). A module whose states stayed keeps its
// systems when another module of the drawable changes: Sharku's one-shot rings (BloodHuntEffects) do not start again with every animation of his body.
void LiveFX::replaceSystems(Drawable &d, Attached &a, const std::vector<const void *> &states)
{
	const bool sameModules = a.states.size() == states.size();
	std::vector<bool> changed(d.entries().size(), false);
	size_t at = 0;
	for (size_t k = 0; k < changed.size(); ++k)
	{
		if (d.entries()[k].draw)
		{
			changed[k] = !sameModules || a.states[at] != states[at] || a.states[at + 1] != states[at + 1];
			at += 2;
		}
	}
	a.states = states;
	const auto gone = std::stable_partition(a.records.begin(), a.records.end(), [&](const ParticleBoneFollow::Record &r) { return !changed[r.entry]; });
	destroySystems(a.records.data() + (gone - a.records.begin()), a.records.data() + a.records.size());
	a.records.erase(gone, a.records.end());
	followAnimatedBones(d, a, 1); // the modules that stayed take the clean end (RW 0x4C6D73) in this draw too
	for (size_t k = 0; k < changed.size(); ++k)
	{
		if (changed[k])
		{
			createSystems(d, k, a.records);
		}
	}
	std::stable_sort(a.records.begin(), a.records.end(), [](const ParticleBoneFollow::Record &x, const ParticleBoneFollow::Record &y) { return x.entry < y.entry; });
}

void LiveFX::createSystems(Drawable &d, size_t entryIndex, std::vector<ParticleBoneFollow::Record> &out)
{
	const float scale = d.getInstanceScale();
	const DrawEntry &e = d.entries()[entryIndex];
	const W3DDrawFrame f = e.draw->frame();
	// RW 0x4C6733 takes the module data ([ebx + 4]) and reads its +0x12A (ParticleBonesCheckDrawable) per record; the record stores it (the per-frame
	// walk's branch, RW 0x4B6DE2)
	const W3DModelDrawModuleData *data = e.data ? dynamic_cast<const W3DModelDrawModuleData *>(e.data) : nullptr;
	const bool checkDrawable = data && data->m_particleBonesCheckDrawable;
	for (const std::vector<ParticleSysBoneInfo> *list : { f.modelState ? &f.modelState->particleSysBones : nullptr, f.animationState ? &f.animationState->particleSysBones : nullptr })
	{
		if (!list)
		{
			continue;
		}
		for (const ParticleSysBoneInfo &info : *list)
		{
			if (info.onlyIfOnWater)
			{
				continue; // S-682: no water query
			}
			// RW 0x73AECB (the ParticleSysBone parser's template field): the name is looked up in TheFXParticleSystemManager alone (findTemplate
			// RW 0x5F889B); "None" (any case, RW 0xBD3BF8) and an unknown name store NULL, and RW 0x4C6514 skips a NULL template (0x4C6603) without a
			// word. Retail never loads Data\INI\ParticleSystem.ini (lane FX-3, see LiveFX.h), so a name defined only there plays nothing in retail
			// either; the name is listed for the report, not played
			if (AsciiStringUtil::compareNoCase(info.systemName, "None") == 0)
			{
				continue;
			}
			const FXParticleSystem::ParticleSystemTemplate *t = m_playback.particleTemplates().findTemplate(info.systemName);
			if (!t)
			{
				m_stats.unresolvedParticleSystems.insert(info.systemName);
				continue;
			}
			const FXParticleSystem::ParticleSystemID id = m_playback.particles().createParticleSystem(t, true);
			FXParticleSystem::ParticleSystem *sys = m_playback.particles().findParticleSystemByID(id);
			if (!sys)
			{
				continue; // refused (cap / LOD)
			}
			// RW 0x4C671A .. 0x4C6728: the render object's slot +0xC8 (Get_Bone_Index) gives the bone index the record stores at +4, and 0 means
			// "no such bone" (the by-index follow skips such a record, RW 0x4B6E57)
			const int boneIndex = f.model && f.model->Tree && !info.boneName.empty() ? f.model->Tree->Get_Bone_Index(info.boneName) : 0;
			Coord3D pos{ 0.0f, 0.0f, 0.0f };
			float rotation = 0.0f;
			Matrix3D bone;
			// RW 0x4C6514: a bone index of 0 (no such bone; IBUrukPit_A's CONSTDUSTBONE01, a retail data defect) leaves the position at (0, 0, 0)
			// and the rotation at 0 (0x4C6644 .. 0x4C665B), and the system is still created and attached: it plays at the drawable's origin
			if (modelBone(f.model, info.boneName, scale, bone, false))
			{
				const Vector3 v = bone.Get_Translation();
				pos = Coord3D{ v.X, v.Y, v.Z };
				rotation = std::atan2(bone.Row[1][0], bone.Row[0][0]); // Matrix3D::Get_Z_Rotation
			}
			else if (!info.boneName.empty() && info.boneName != kNoneBone)
			{
				++m_stats.boneMisses;
			}
			sys->setPosition(pos);
			sys->rotateLocalTransformZ(rotation);
			sys->attachToDrawable(d.getID());
			sys->setSaveable(false); // RW 0x4C6B35: a loaded drawable makes its own
			++m_stats.attachedCreated;
			// retail's tracker node (RW 0x4C6BAD .. 0x4C6C39: the record copy RW 0x4B6CDD {bone +0, boneIndex +4, followBone +0x10} and the system's
			// id, pushed to the draw module's list at +0x64). The per-frame walk (ParticleBoneFollow::followFrame, RW 0x4B6D5F) reads it
			ParticleBoneFollow::Record record;
			record.system = id;
			record.entry = entryIndex;
			record.boneName = info.boneName;
			record.boneIndex = boneIndex;
			record.followBone = info.followBone;
			record.checkDrawable = checkDrawable;
			out.push_back(record);
		}
	}
}

// RW 0x4C7795 -> RW 0x4B6D5F: the per-frame follow of a drawable's ParticleSysBone systems. Retail makes this call from W3DModelDraw::doDrawModule;
// the port makes it here, once per client frame for every drawable with live systems, which is the same point of the frame (the drawables' poses
// were just synced). The gate (ParticlesAttachedToAnimatedBones, +0x108) is read per draw entry inside ParticleBoneFollow::followFrame.
void LiveFX::followAnimatedBones(Drawable &d, Attached &a, int callArg)
{
	if (a.records.empty() || d.entries().empty())
	{
		return;
	}
	// one pose per draw entry: the entry's draw module (its pose request) and the drawable's own transform (the render object's)
	std::vector<ParticleBoneFollow::Pose> &poses = m_bonePoses;
	poses.assign(d.entries().size(), ParticleBoneFollow::Pose());
	const Matrix3D world = thingMatrix(*d.getPosition(), d.getBasis());
	const float scale = d.getInstanceScale();
	for (size_t i = 0; i < d.entries().size(); ++i)
	{
		const DrawEntry &e = d.entries()[i];
		if (!e.draw)
		{
			continue;
		}
		poses[i].draw = e.draw.get();
		poses[i].scale = scale;
		poses[i].world = world;
		const W3DModelDrawModuleData *data = e.data ? dynamic_cast<const W3DModelDrawModuleData *>(e.data) : nullptr;
		poses[i].follow = data && ParticleBoneFollow::wantsFollow(*data);
	}
	if (callArg == 0 && AnimatedParticleSysBoneClientUpdate::on(d))
	{
		// RW 0x8CD472 (BFME2 0x8C9053): the module makes the first model draw's systems follow too, whatever that draw's data says
		const auto first = std::find_if(poses.begin(), poses.end(), [](const ParticleBoneFollow::Pose &p) { return p.draw != nullptr; });
		if (first != poses.end())
		{
			first->follow = true;
		}
	}
	m_boneCounters = ParticleBoneFollow::Counters();
	ParticleBoneFollow::followFrame(a.records, m_playback.particles(), poses.data(), poses.size(), &m_boneCounters, callArg);
	m_stats.bonesFollowed += m_boneCounters.followed;
	m_stats.bonesMissed += m_boneCounters.missed;
	m_stats.bonesStarted += m_boneCounters.started;
	m_stats.bonesStopped += m_boneCounters.stopped;
}

// RW 0x4B337B: did the animation pass `frame` between the previous and the current integer frame? It reads the track's mode (+0x10) and direction (+0x14):
// the loop modes treat a step against their direction as the wrap, the once / manual modes follow the direction, ping pong wraps at its reflection.
bool LiveFX::framePassed(int prev, int cur, int frame, int mode, int direction)
{
	if (prev == cur)
	{
		return false;
	}
	if (cur == frame)
	{
		return true;
	}
	switch (mode)
	{
	case W3D_ANIM_MODE_LOOP:
		return prev < cur ? (prev < frame && frame < cur) : (frame > prev || frame < cur);
	case W3D_ANIM_MODE_ONCE:
	case W3D_ANIM_MODE_PLAY_TO_FRAME:
	case W3D_ANIM_MODE_ONCE_BACKWARDS:
		return direction == 1 ? (prev < frame && frame < cur) : (cur < frame && frame < prev);
	case W3D_ANIM_MODE_LOOP_PINGPONG:
		if (direction == 1)
		{
			return prev < cur ? (prev < frame && frame < cur) : frame < prev;
		}
		return cur < prev ? (cur < frame && frame < prev) : frame > prev;
	case W3D_ANIM_MODE_LOOP_BACKWARDS:
		return cur < prev ? (cur < frame && frame < prev) : (frame < prev || frame > cur);
	default:
		return false;
	}
}

// RW 0x4BABBA: the event's FX at the drawable's object, or at the bone
void LiveFX::fireFrameEvent(Drawable &d, const FXEventInfo &ev, const RenderObjPrototype *model)
{
	const FXList *fx = m_playback.fxLists().findFXList(ev.fxListName);
	if (!fx)
	{
		m_stats.missingFXLists.insert(ev.fxListName);
		return;
	}
	++m_stats.frameEventsFired;
	++m_stats.played["FXEvent"];
	if (ev.bone.empty())
	{
		if (Object *o = object(d.getObjectID()))
		{
			const LiveFXObject p = LiveFXObject::of(m_game.logic(), *o);
			FXList::doFXObj(fx, m_playback.services(), m_playback.fxLists(), &p, nullptr);
		}
		return;
	}
	std::string lower = ev.bone;
	for (char &c : lower)
	{
		c = (char)std::tolower((unsigned char)c);
	}
	Matrix3D world = thingMatrix(*d.getPosition(), d.getBasis());
	Matrix3D bone;
	if (modelBone(model, lower, d.getInstanceScale(), bone))
	{
		Matrix3D::Multiply(thingMatrix(*d.getPosition(), d.getBasis()), bone, &world);
	}
	else
	{
		++m_stats.boneMisses;
	}
	const Vector3 t = world.Get_Translation();
	const Coord3D pos{ t.X, t.Y, t.Z };
	FXList::doFXPos(fx, m_playback.services(), m_playback.fxLists(), &pos, &world, 0.0f, nullptr);
}

// RW 0x4BCE68, the first loop (see the header comment)
void LiveFX::frameEvents(Drawable &d, size_t entryIndex, const DrawEntry &e, FrameEventMap::iterator &pos)
{
	const AnimationStateInfo *as = e.draw->currentAnimationState();
	const auto key = std::make_pair(d.getID(), entryIndex);
	while (pos != m_frameEvents.end() && pos->first < key)
	{
		++pos; // keys the walk passes are kept (as the lookup by key left them)
	}
	const bool found = pos != m_frameEvents.end() && pos->first == key;
	if (!as || as->fxEvents.empty())
	{
		if (found)
		{
			pos = m_frameEvents.erase(pos);
			--m_attachedSlots[d.getID()].frameEvents;
		}
		return;
	}
	e.draw->frame(m_eventFrame);
	const W3DDrawFrame &f = m_eventFrame;
	if (f.trackCount < 1)
	{
		return;
	}
	const int cur = (int)f.tracks[0].frame;
	const int prev = (int)f.tracks[0].prevFrame;
	if (!found)
	{
		pos = m_frameEvents.emplace_hint(pos, key, FrameEventState());
		++m_attachedSlots[d.getID()].frameEvents;
	}
	FrameEventState &st = pos->second;
	if (st.animState == as && st.lastFrame == cur)
	{
		return; // evaluated for this integer frame already
	}
	st.animState = as;
	st.lastFrame = cur;
	for (const FXEventInfo &ev : as->fxEvents)
	{
		const int frame = ev.frame, step = ev.frameStep, stop = ev.frameStop;
		bool fire = false;
		if (!ev.fireWhenSkipped)
		{
			fire = (frame <= cur && (cur <= stop || cur == frame)) || (frame < 0 && (step == 0 || cur % step == 0));
		}
		else if (stop < 1)
		{
			if (frame < 0)
			{
				if (step == 0 || step == 1)
				{
					fire = true;
				}
				else
				{
					// every skipped frame that is a multiple of the step, in the animation's direction
					if (f.tracks[0].direction == 1)
					{
						for (int i = prev + 1; i <= cur; ++i)
						{
							if (i % step == 0)
							{
								fireFrameEvent(d, ev, f.model);
							}
						}
					}
					else
					{
						for (int i = prev - 1; i >= cur; --i)
						{
							if (i % step == 0)
							{
								fireFrameEvent(d, ev, f.model);
							}
						}
					}
				}
			}
			else
			{
				fire = framePassed(prev, cur, frame, f.tracks[0].mode, f.tracks[0].direction); // RW 0x4B337B
			}
		}
		else
		{
			fire = (frame <= cur && cur <= stop) || (prev < frame && stop < cur);
		}
		if (fire)
		{
			fireFrameEvent(d, ev, f.model);
		}
	}
}

void LiveFX::updateAttachedSystems()
{
	DrawableManager &dm = m_game.drawables();
	const size_t slotCount = dm.slotCount();
	if (m_attachedSlots.size() < slotCount)
	{
		m_attachedSlots.resize(slotCount + slotCount / 2);
	}
	// drawables that are gone
	for (size_t id = 1; id < m_attachedSlots.size(); ++id)
	{
		AttachedSlot &slot = m_attachedSlots[id];
		if ((!slot.attached && slot.frameEvents == 0) || dm.find((DrawableID)id))
		{
			continue;
		}
		if (slot.attached)
		{
			const std::vector<ParticleBoneFollow::Record> &records = slot.attached->records;
			m_attachedLive -= records.size();
			destroySystems(records.data(), records.data() + records.size());
			m_attached.erase((DrawableID)id);
		}
		m_frameEvents.erase(m_frameEvents.lower_bound({ (DrawableID)id, 0 }), m_frameEvents.lower_bound({ (DrawableID)id + 1, 0 }));
		slot = AttachedSlot();
	}
	// lane FX-4: the transition systems that are gone (their object died, or they ran out)
	for (auto it = m_transitionSystems.begin(); it != m_transitionSystems.end();)
	{
		it = m_playback.particles().findParticleSystemByID(it->second) ? std::next(it) : m_transitionSystems.erase(it);
	}
	// lane PERF-3: the drawables are visited in id order and both maps are in key order: their entries are found by walking them along (no search per
	// drawable and entry); the calls and their order are those of the lookups by key
	std::vector<const void *> &states = m_states;
	const std::shared_ptr<const LogicSnapshot> presented = m_game.presentedSnapshot();
	const bool shroudShown = displayedShroud(presented.get()) != nullptr;
	// Logic is held during updateAttachedSystems. Copy values only, never emitter pointers, into playback.
	m_playback.clearProjectedDecals();
	for (const auto &shadow : m_game.logic().projectedShadows().shadows())
	{
		const Drawable *owner = dm.findByObject(shadow->m_objectId);
		if (!owner || owner->shroudLook().fullyObscured || owner->presentedLook(presented.get(), shroudShown).hidden)
		{
			continue;
		}
		m_playback.addProjectedShadow(*shadow);
	}
	// Most of a battle's drawables have nothing here: the same states as before, no system that follows a bone and no animation event. Which ones is found
	// on the client job pool (only reads); the walk below passes over them.
	constexpr size_t kParallelMinimum = 1024;
	JobSystem::client().parallelFor(slotCount, slotCount < kParallelMinimum ? std::max<size_t>(slotCount, 1) : 128, [&](size_t, size_t begin, size_t end) {
		for (size_t id = std::max<size_t>(begin, 1); id < end; ++id)
		{
			AttachedSlot &slot = m_attachedSlots[id];
			const Drawable *d = slot.attached && slot.attached->records.empty() && slot.frameEvents == 0 ? dm.find((DrawableID)id) : nullptr;
			slot.quiet = d != nullptr;
			size_t n = 0;
			for (size_t k = 0; slot.quiet && k < d->entries().size(); ++k)
			{
				const DrawEntry &e = d->entries()[k];
				if (!e.draw)
				{
					continue;
				}
				const std::vector<const void *> &had = slot.attached->states;
				const AnimationStateInfo *animation = e.draw->currentAnimationState();
				slot.quiet = n + 2 <= had.size() && had[n] == e.draw->currentModelState() && had[n + 1] == animation && !(animation && !animation->fxEvents.empty());
				n += 2;
			}
			slot.quiet = slot.quiet && n == slot.attached->states.size();
		}
	});
	FrameEventMap::iterator events = m_frameEvents.begin();
	auto attached = m_attached.begin();
	for (DrawableID id = 1; id < (DrawableID)dm.slotCount(); ++id)
	{
		if (m_attachedSlots[id].quiet)
		{
			continue;
		}
		Drawable *d = dm.find(id);
		if (!d)
		{
			continue;
		}
		states.clear();
		for (const DrawEntry &e : d->entries())
		{
			if (e.draw)
			{
				states.push_back(e.draw->currentModelState());
				states.push_back(e.draw->currentAnimationState());
			}
		}
		// lane FOGFX-1 (FB-0056): the animation's FXEvents fire from W3DModelDraw::doDrawModule (RW 0x4C72BE -> 0x4BCE68), which a drawable that is
		// not drawn never reaches: BFME2's RTS3DScene::Visibility_Check (retail 0x00071245) drops a drawable with the fully obscured byte (+0x440) from
		// the render list (donor ZH Drawable::draw: return when hidden or fully obscured by the shroud). Their keys stay (the walk below passes them).
		if (!d->shroudLook().fullyObscured && !d->presentedLook(presented.get(), shroudShown).hidden)
		{
			for (size_t k = 0; k < d->entries().size(); ++k)
			{
				if (d->entries()[k].draw)
				{
					frameEvents(*d, k, d->entries()[k], events);
				}
			}
		}
		while (attached != m_attached.end() && attached->first < id)
		{
			++attached;
		}
		auto it = attached;
		if (it != m_attached.end() && it->first == id && it->second.states == states)
		{
			// the same states, so the systems stay; their bones still move. doDrawModule calls RW 0x4C6514 every draw (RW 0x4C7790); without a state
			// change (+0x48 clear) it goes straight to its clean end RW 0x4C6D73, the walk with argument 1 for EVERY module data (RW 0x4C6D78: the
			// FollowBone systems up to the first record without it), then RW 0x4C5CC5. Only then RW 0x4C7795 makes the gated per-frame walk (argument 0)
			followAnimatedBones(*d, it->second, 1);
			followAnimatedBones(*d, it->second, 0);
			continue;
		}
		if (it == m_attached.end() || it->first != id)
		{
			it = attached = m_attached.emplace_hint(attached, id, Attached());
			m_attachedSlots[id].attached = &it->second; // (a node of the map: it stays put)
		}
		m_attachedLive -= it->second.records.size();
		replaceSystems(*d, it->second, states);
		m_attachedLive += it->second.records.size();
		// the frame's pose right away, not one frame late: the dirty path of RW 0x4C6514 returns through RW 0x4C6D6D without the argument-1 walk (the
		// modules that stayed had theirs in replaceSystems); only the gated per-frame walk (RW 0x4C7795) follows the creation in that draw
		followAnimatedBones(*d, it->second, 0);
	}
	m_stats.attachedLive = m_attachedLive;
}
