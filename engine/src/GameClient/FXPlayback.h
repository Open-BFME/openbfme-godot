// OpenBFME. GPL-3.0.
//
// FXPlayback: the FX stack wired together without Godot (stores, simulator, services) so the viewer, the smoke test and the
// unit tests drive the same code. It loads the retail FXParticleSystem.ini and FXList.ini through the INI system, owns the
// ParticleSystemManager and a ParticleEnvironment / FXServices implementation for a flat test world, and steps the simulator at
// the fixed client rate of RW (30 Hz, RW 0x449d48 once per Display::draw under the 30 FPS limit).
//
// This is the lane's interface for the rest of the engine too: other lanes replace the world (terrain, shroud, objects, drawables)
// by implementing ParticleEnvironment and FXServices; they never see Object classes from this lane.

#pragma once

#include "Common/ArchiveFileSystem.h"
#include "Common/INI.h"
#include "GameClient/ClientEffects.h"
#include "GameClient/FXList.h"
#include "GameClient/FXParticleSystem.h"
#include "GameClient/ParticleSys.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DDrawServices.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"
#include "Libraries/WWVegas/WW3D2/part_emt.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

// A stand-in object for FXList::doFXObj in the viewer and the tests: everything an FXObject must answer, with fixed values.
class FXDummyObject : public FXObject
{
public:
	std::uint32_t id = 1;
	Coord3D pos;
	Matrix3D mtx;
	ModelConditionFlags conditions;
	float radius = 20.0f;

	std::uint32_t objectId() const override { return id; }
	Coord3D position() const override { return pos; }
	Matrix3D transform() const override { return mtx; }
	ModelConditionFlags modelConditions() const override { return conditions; }
	bool passesObjectFilter(const ObjectFilter &) const override { return true; }
	bool hasDrawable() const override { return false; }
	float boundingCircleRadius() const override { return radius; }
	int controllingPlayerIndex() const override { return 0; }
	bool isControlledByLocalPlayer() const override { return true; }
	int relationshipToLocalPlayer() const override { return 2; }
	bool hasKindOf(const char *) const override { return false; }
	bool isHorde() const override { return false; }
};

// The world a live game puts under the FX stack (lane FX-2: GameClient/LiveFX implements it over a LiveGame). Without one, FXPlayback is the flat test world
// of FX-1 (ground at setGroundHeight, nothing attached, sounds noted as events).
class FXPlaybackWorld
{
public:
	virtual ~FXPlaybackWorld() = default;
	virtual std::uint32_t logicFrame() const = 0;                                ///< RW TheGameLogic +0x40 (the FXList cull window)
	virtual float groundHeight(float x, float y) = 0;                            ///< RW TerrainLogic vtbl+0x18
	virtual bool isWater(float x, float y) = 0;
	virtual int shroudStatusAt(const Coord3D &pos) = 0;                         ///< 0 clear, 1 fogged, 2 shrouded for the local player
	virtual bool objectShroudedForLocalPlayer(const FXObject &obj) = 0;
	virtual FXParticleSystem::ParticleAttachInfo attachedDrawable(std::uint32_t drawableId, const std::string &boneName) = 0;
	virtual FXParticleSystem::ParticleAttachInfo attachedObject(std::uint32_t objectId, const std::string &boneName, int localPlayerIndex) = 0;
	virtual bool boneWorldMatrix(const FXObject &obj, const std::string &boneName, Matrix3D &out) = 0;
	virtual std::vector<FXBoneTransform> boneWorldTransforms(const FXObject &obj, const std::string &boneName, int startIndex, int maxBones) = 0;
	// a Sound nugget (RW 0x5DF7F3 / 0x5DF85E): true when the world played it (else it is noted as an event)
	virtual bool playSound(const std::string &eventName, const Coord3D *pos, int playerIndex) = 0;
	// lane SPELL-4: a non-complex BuffNugget's buff (Drawable::TurnOnBuff RW 0x671E56) / its turn-off (RW 0x671EC6): true when the world drew it (else it is
	// noted as an event, as before)
	virtual bool turnOnBuff(const FXObject &, int /*type*/, const std::string & /*thingTemplate*/, int /*lifeFrames*/) { return false; }
	virtual bool turnOffBuff(const FXObject &, int /*type*/) { return false; }
	// lane TINT-1: a TintDrawable nugget (RW 0x5E0108 -> RW 0x671A73): true when the world tinted the object's drawable (else it is noted as an event, as before)
	virtual bool tintDrawable(const FXObject &, const RGBColor &, unsigned /*attackFrames*/, unsigned /*decayFrames*/, unsigned /*sustainFrames*/, float /*frequency*/,
		float /*amplitude*/) { return false; }
	// lane FX-4: a ViewShake nugget (RW 0x5DFF32 -> TheTacticalView vslot 0x1AC = W3DView::shake RW 0x486D86) with the angle already drawn from the client stream:
	// true when the world shook its camera (else it is noted as an event, as before)
	virtual bool viewShake(const Coord3D & /*epicenter*/, int /*type*/, float /*angle*/) { return false; }
	// a Laser nugget's laser (FXServices::laser): true when the world took it (else it is noted as an event)
	virtual bool laser(const std::string & /*laserTemplate*/, const FXObject * /*parent*/, const Coord3D * /*start*/, const Coord3D * /*end*/,
		const FXObject * /*secondary*/) { return false; }
	// one client frame, before its particle systems move (RW GameClient::update runs the drawables' client updates first)
	virtual void clientStep() {}
	// lane WEATHER-1: the map's weather the FXList nuggets filter on (RW TheWritableGlobalData + 0x138: 0 NORMAL, 1 SNOWY; the map's WorldInfo "weather")
	virtual int mapWeather() const = 0;
};

class FXPlayback
{
public:
	// One engine call a nugget made that this lane does not present (audio, tint, attached models, lasers ...). TerrainScorch,
	// DynamicDecal, LightPulse and CameraShakerVolume have real state since lane FEAT-BLDFX-1 (ClientEffects.h) and do not add events.
	struct Event
	{
		std::string kind;   ///< "sound", "eva", "viewShake", "cameraShaker", "lightPulse", "scorch", "decal", "tint", "buff", "rayEffect", ...
		std::string detail;
		Coord3D pos;
		std::uint32_t frame = 0;
	};

	// `random` has no default: the caller names the client generator (S-093).
	FXPlayback(ArchiveFileSystem &fs, RandomAlgorithm random);
	~FXPlayback();

	// Defines the GameData macros, then loads Data\INI\FXParticleSystem.ini and Data\INI\FXList.ini (the files of the retail
	// subsystem legend). Returns the errors (empty = success); nothing is silently skipped.
	std::vector<std::string> loadRetailData();
	// PORT-330 (S-190): the parse-time answers of the game's TheAudio / TheEva tables (MakeWorldFXListParseServices), installed on this
	// playback's FXList store before the FX files are parsed; the live game sets it right after its object world's load. Unset: the store keeps
	// the names unvalidated and reports them (FXListStore::unverified). Not owned; must outlive the parse.
	void setParseServices(FXListParseServices *services) { m_lists.setParseServices(services); }
	// The same with the #define table retail's FX files see (SubsystemLoadReport::macrosBeforeFX of the game's object world) in place of the GameData
	// macros: a mod may define the macros its FX use in any file loaded before them (the live game passes it)
	std::vector<std::string> loadRetailData(const INIMacroTable &macrosBeforeFX);

	// Loads INI text (FXParticleSystem / FXList blocks) as a file named `name` into the stores (tests, mods); returns the errors.
	std::vector<std::string> loadIniText(const std::string &name, const std::string &text);

	FXParticleSystem::FXParticleSystemTemplateStore &particleTemplates() { return m_templates; }
	FXListStore &fxLists() { return m_lists; }
	FXParticleSystem::ParticleSystemManager &particles() { return *m_manager; }
	// lane VISUAL-2 (scripts, proof captures): the live systems whose position is within `radius` of (x, y), and their particles
	void particlesNear(float x, float y, float radius, long long &systems, long long &particles) const;
	const FXParticleSystem::ParticleSystemManager &particles() const { return *m_manager; }
	ArchiveFileSystem &fileSystem() { return m_fs; }

	void seedClientRandom(std::uint32_t seed) { m_random.seed(seed); }
	std::uint32_t clientFrame() const { return m_frame; }

	// SAGE world space (x east, y north, z up). The flat test world is the plane z = groundZ.
	void setGroundHeight(float z) { m_groundZ = z; }
	float groundHeight(float x, float y) const { return m_world ? m_world->groundHeight(x, y) : m_groundZ; }
	// lane FX-2: the live world (null: the flat test world). Not owned; must outlive its use.
	void setWorld(FXPlaybackWorld *world) { m_world = world; }
	FXPlaybackWorld *world() const { return m_world; }
	// the services the nuggets call (the live game plays FXLists on its own objects through FXList::doFXObj / doFXPos with these)
	FXServices &services();

	// Creates a system from a template name at a position (RW createParticleSystem + setPosition). 0 when the template is unknown.
	FXParticleSystem::ParticleSystemID playParticleSystem(const std::string &name, const Coord3D &pos);
	// Plays an FXList by name: at a position (doFXPos, filters of object nuggets skipped) or on a dummy object at the position (doFXObj).
	// false when the list is unknown. Goes through the static wrappers (cull test, superseded redirect, shroud).
	bool playFXList(const std::string &name, const Coord3D &pos, bool asObject);

	// W3D model emitters (WW3D2 ParticleEmitterClass): loads art\w3d\<first two>\<stem>.w3d, takes its emitter (the file must hold exactly
	// one) and starts it at `pos` (the emitter transform is a translation; a bone attachment calls setEmitterTransform each frame).
	// Returns the instance, or nullptr with *error set when the file is missing or malformed (never a silent skip).
	ParticleEmitterInstance *playW3DEmitter(const std::string &stem, const Coord3D &pos, std::string *error);
	W3DEmitterWorld &emitters() { return m_emitterWorld; }
	const W3DEmitterWorld &emitters() const { return m_emitterWorld; }

	// ---- lane FEAT-BLDFX-1: the client effect state the nugget sinks leave behind (ClientEffects.h) ----
	const ScorchBuffer &scorches() const { return m_scorches; }
	const std::vector<DecalFx> &decals() const { return m_decals; }
	const LightPulsePool &lightPulses() const { return m_lightPulses; }
	LightPulsePool &lightPulsesMutable() { return m_lightPulses; }
	// the CameraShakerVolume calls since the last take, for the view (the HUD forwards them to TacticalCamera and steps them there)
	std::vector<CameraShakerFx> takeCameraShakers()
	{
		std::vector<CameraShakerFx> out;
		out.swap(m_pendingShakers);
		return out;
	}
	// DynamicDecal's decals (the sink adds them at the client frame it is called on)
	std::uint32_t addDecal(const FXDecalDesc &desc);
	void clearProjectedDecals();
	void addProjectedShadow(const class Shadow &shadow);
	// the map's Scorch objects (S-117) enter the same 500-entry buffer at map load
	void addMapScorch(const Coord3D &pos, float radius, int type) { m_scorches.add(pos, radius, type); }
	void clearClientEffects();

	// One client step: the frame advances, then the manager updates (RW 0x632431 / 0x449d48). The W3D emitter clock advances by
	// 33 ms per step (WW3D::Sync, notes fx-w3d-emitters.md section 3) and the emitters emit.
	void step();

	const std::vector<Event> &events() const { return m_events; }
	void clearEvents() { m_events.clear(); }

	// Every acceptance-stop line of the FX stack (S-093, S-190 .. S-193 ...), for the report.
	std::vector<std::string> unverified() const;

	// The client stream (also used by the renderer's per-draw samples through a separate instance, never this one).
	W3DDrawRandom &clientRandom() { return m_random; }

private:
	class Environment;
	class Services;

	std::vector<std::string> loadRetailData(const INIMacroTable *macrosBeforeFX); // null: the GameData macros

	ArchiveFileSystem &m_fs;
	INIEnvironment m_iniEnv;
	FXParticleSystem::FXParticleSystemTemplateStore m_templates;
	FXListStore m_lists;
	W3DClientRandom m_random;
	std::uint32_t m_frame = 0;
	float m_groundZ = 0.0f;
	FXPlaybackWorld *m_world = nullptr;
	std::vector<Event> m_events;
	W3DEmitterWorld m_emitterWorld;
	ScorchBuffer m_scorches;             // lane FEAT-BLDFX-1 (TARGET RW 0x5E0045 / DONOR BFME2 0x67EA3)
	std::vector<DecalFx> m_decals;      // lane FEAT-BLDFX-1 (TARGET RW 0x5E05AB / DONOR BFME2 0x330A37 / 0x10C785)
	LightPulsePool m_lightPulses;       // lane FEAT-BLDFX-1 (TARGET RW 0x5DFAA3 / DONOR BFME2 0x4423C / 0x6DE3D)
	std::vector<CameraShakerFx> m_pendingShakers; // lane FEAT-BLDFX-1 (TARGET RW 0x5DFE90 / DONOR BFME2 0x65DAD), taken by the view
	std::map<std::string, std::shared_ptr<W3DFileContents>> m_emitterFiles;
	std::unique_ptr<Environment> m_env;
	std::unique_ptr<Services> m_services;
	std::unique_ptr<FXParticleSystem::ParticleSystemManager> m_manager;
};
