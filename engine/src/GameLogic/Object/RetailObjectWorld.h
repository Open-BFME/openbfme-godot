// OpenBFME. GPL-3.0.
//
// RetailObjectWorld: the retail object templates of a mounted install, loaded the way RotWK loads them at startup, plus the per-map
// map.ini / solo.ini overrides (lane MAPOBJ-1). It is the production counterpart of the fixture the object-model retail tests build:
// the subsystem INI load with the real Object / ChildObject / ObjectReskin parsers (OBJ-1), the typed draw module data classes bound
// into the ModuleFactory (DRAW-1 and MAPOBJ-1), the Locomotor store, and recording stubs for every other block (their parsers belong to
// other lanes; the load report says so).
//
// TARGET RW 0x627224 / 0x627290 (loadMapINI, the caller of INI::load with load type 2): the map's directory is the map path up to its
// last separator; "<dir>\map.ini" is loaded when it exists, then "<dir>\solo.ini" when it exists, both with load type 2
// (INI_LOAD_CREATE_OVERRIDES), then "<dir>\map.str". ZH GameLogic.cpp loadMapINI is the same. Stop S-116: only the object blocks of a
// map.ini take effect here.

#pragma once
#include "GameLogic/AI/AerialNoFlyZone.h"
#include "GameClient/FormationAssistant.h"

#include "Common/BfmeGame.h"
#include "Common/ArchiveFileSystem.h"
#include "Common/INI.h"
#include "Common/INI/INIBlockStubs.h"
#include "Common/NameKeyGenerator.h"
#include "Common/PlayerTemplate.h"
#include "Common/SubsystemLegend.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/RwGrammar.h"
#include "Common/Thing/ThingFactory.h"
#include "Common/Upgrade.h"
#include "GameClient/ControlBarCommands.h"
#include "GameClient/ControlBarScheme.h"
#include "GameClient/LinearCampaign.h"
#include "GameEngineDevice/W3DDevice/GameClient/GlowEffect.h"
#include "GameLogic/AttributeModifiers.h"
#include "GameLogic/CreateAHeroSystem.h"
#include "GameLogic/ExperienceLevels.h"
#include "GameLogic/LivingWorld/LivingWorldData.h" // WOTR-1
#include "GameLogic/Locomotor.h"
#include "GameLogic/ProductionSettings.h"
#include "GameLogic/ScriptEngine/MissionObjectiveTracker.h"
#include "GameLogic/SkirmishAI/SkirmishAIData.h"
#include "GameLogic/SpellStores.h"
#include "GameLogic/Module/StancesBehavior.h"
#include "GameLogic/System/EmotionSystem.h"
#include "GameLogic/UpgradeTypes.h"
#include "GameLogic/WeaponStores.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// Common/Audio/AudioIni.h pulls GameLogic/ObjectFilter.h (another ModelConditionFlags than Common/ModelState.h): forward declared here.
class AudioIniState;
class FXListParseServices;
// GameClient/MapChunks.h's polygon trigger: the map's trigger list a map.ini block looks its TriggerArea up in (applyMapIni)
struct TriggerArea;

class RetailObjectWorld
{
public:
	explicit RetailObjectWorld(ArchiveFileSystem &fs);
	~RetailObjectWorld();
	RetailObjectWorld(const RetailObjectWorld &) = delete;
	RetailObjectWorld &operator=(const RetailObjectWorld &) = delete;

	// Runs the subsystem INI load. INI errors are collected in report().errors (retail would stop at the first); returns false only when
	// the load could not run at all (*error says why). Call once (reload() loads again).
	bool load(std::string *error);
	bool loaded() const { return m_loaded; }
	const SubsystemLoadReport &report() const { return state()->m_report; }
	double loadSeconds() const { return state()->m_seconds; }

	ArchiveFileSystem &fileSystem() const { return m_fs; } // lane WOTR-2: the War of the Ring setup reads GameData's economy (EconomySettings::load)
	ThingFactory &things() { return *state()->m_things; }
	const ThingFactory &things() const { return *state()->m_things; } // lane WOTR-2
	WeaponStores &weaponStores() { return state()->m_weaponStores; } // WEAPON-1
	// lane GLOW-1: the GlowEffect block (environment.ini, and a map.ini's override while its map is the loaded one) - the device's glow pass reads active()
	GlowEffectStore &glowEffect() { return state()->m_glow; }
	const GlowEffectStore &glowEffect() const { return state()->m_glow; }
	// SPELL-1: the Science, Rank and SpecialPower blocks are parsed for real into these stores
	SpellStores &spellStores() { return *state()->m_spellStores; }
	const SpellStores &spellStores() const { return *state()->m_spellStores; }
	ModuleFactory &modules() { return *state()->m_modules; }
	NameKeyGenerator &nameKeys() { return state()->m_keys; }
	// LOGIC-1: the PlayerTemplate blocks (data\\ini\\playertemplate.ini) are parsed for real; the runtime classes of GameLogic/Module/LogicModules.h are bound
	PlayerTemplateStore &playerTemplates() { return *state()->m_playerTemplates; }
	// PROD-1: the control bar's CommandButton / CommandSet store (loaded after the objects, RW 0x71CE3A)
	CommandStore &commands() { return state()->m_commands; }
	// AI-1: SkirmishAIData / ArmyDefinition / AIBase / AIDozerAssignment (Default\\SkirmishAIData.ini) and PlayerAIType, parsed for real
	SkirmishAIStore &skirmishAI() { return *state()->m_skirmishAI; }
	const SkirmishAIStore &skirmishAI() const { return *state()->m_skirmishAI; }
	// PROD-1: the GameData numbers of the build arithmetic and command points, and the Upgrade types (loaded by load(); a failure is in report().errors)
	const ProductionSettings &productionSettings() const { return state()->m_productionSettings; }
	const UpgradeTypeTable &upgradeTypes() const { return state()->m_upgradeTypes; }
	// UPGRADE-1: TheUpgradeCenter of this world (the Upgrade blocks of the subsystem load; installed as TheUpgradeCenter with the world's context)
	UpgradeCenter &upgrades() { return state()->m_upgrades; }
	const UpgradeCenter &upgrades() const { return state()->m_upgrades; }
	// XP-1: TheExperienceLevelSystem (the ExperienceLevel / ExperienceScalarTable blocks) and TheAttributeModifierStore (the ModifierList blocks)
	ExperienceLevelSystem &experienceLevels() { return state()->m_experienceLevels; }
	const ExperienceLevelSystem &experienceLevels() const { return state()->m_experienceLevels; }
	AttributeModifierStore &attributeModifiers() { return state()->m_attributeModifiers; }
	const AttributeModifierStore &attributeModifiers() const { return state()->m_attributeModifiers; }
	const StanceTemplateStore &stances() const { return state()->m_stances; } // INTEG-1
	const EmotionSystem &emotions() const { return state()->m_emotions; }     // MODULES-2: TheEmotionSystem (the EmotionNugget blocks)
	bool bfme1Data() const { return isBfme1Data(m_fs); } // community PR #36 (Common/BfmeGame.h)
	const FormationAssistant &formations() const { return state()->m_formations; }
	const LinearCampaignManager &linearCampaigns() const { return state()->m_linearCampaigns; } // CAMP-1: TheLinearCampaignManager (the LinearCampaign blocks)
	const CreateAHeroSystem &createAHeroSystem() const { return state()->m_createAHero; } // HERO-2: TheCreateAHeroSystem (Data\INI\CreateAHeroSystem.ini)
	// lane CAMPUI-1: the MissionObjectiveList of the last applyMapIni's map.ini / solo.ini (MissionObjectiveTracker::parseList, RW 0x836497); `parsed` false
	// when the map has none. The game's tracker takes it at the start (LiveGame)
	const std::vector<MissionObjective> &mapObjectives() const { return state()->m_mapObjectives; }
	bool hasMapObjectives() const { return state()->m_mapObjectivesParsed; }
	// MOVE-1: the INI macro table the object templates were loaded with (a LocomotorSet block's Speed may be a macro: AIWorld parses those blocks at runtime)
	const INIMacroTable &iniMacros() const { return state()->m_env.macros; }
	// WOTR-1: the War of the Ring stores (LivingWorldPlayerTemplate, LivingWorldBuilding, LivingWorldPlayerArmy, LivingWorldRegionCampaign,
	// LivingWorldCampaign, LivingWorldMapInfo, LivingWorldAITemplate, LivingWorldRegionEffects), filled by the subsystem load
	LivingWorld::LivingWorldStores &livingWorld() { return *state()->m_livingWorld; }
	const LivingWorld::LivingWorldStores &livingWorld() const { return *state()->m_livingWorld; }
	// lane WOTR-2: the stores of this load, shared: every game reloads the state (reload(), MAPRESET-1), and a War of the Ring campaign plays across
	// many games (its battles), so the strategic game holds the stores it started with rather than a reference into a state a reload frees
	std::shared_ptr<const LivingWorld::LivingWorldStores> livingWorldShared() const { return state()->m_livingWorld; }

	struct MapIniResult
	{
		bool mapIniFound = false, soloIniFound = false;
		std::vector<std::string> errors;        ///< "file: message" per INI error (a failing file stops there, as in retail)
		size_t blocksRecorded = 0;              ///< blocks of other kinds, consumed by the stubs and not applied (S-116)
		std::vector<std::string> definitions;   ///< "Kind Name" of the object blocks the files defined or overrode
	};
	// Loads <mapDir>\map.ini and <mapDir>\solo.ini (load type 2) into a world as a fresh load makes it: when an earlier map or game changed
	// this world, it is reloaded first (reload()). mapDir is the map's directory (MapClassification::mapDirectory), e.g. "maps\\map wor fangorn"
	// in the archives or a user map's folder (lane MOD-5). `mapTriggers` is the trigger list of the map being applied (its TriggerAreas chunk: the
	// list LiveGame hands the ScriptEngine at newGame, and the list RW's TerrainLogic holds at RW 0xDA21FC); the AerialPathfindNoFlyZone block looks
	// its TriggerArea up there (RW 0x6825F6). Null/absent: no block finds a trigger. Throws
	// std::logic_error before load() and while a game of this world whose map is applied is live.
	MapIniResult applyMapIni(const std::string &mapDir, const std::vector<TriggerArea> *mapTriggers = nullptr);
	// PORT-318: hands over the no-fly zones the last applyMapIni parsed (pointers into that call's `mapTriggers`) and leaves this world's list empty:
	// the game of that map keeps them (GameLogicSettings::noFlyZones), and no pointer into a map's trigger list stays behind in the world
	std::vector<AerialPathfinder::NoFlyZone> takeNoFlyZones();

	// Lane MAPRESET-1 (stop S-3808, the owner's decision of 2026-10-12: a deliberate departure from RotWK, whose PlayerTemplateStore and
	// SkirmishAIManager keep a map's map.ini blocks for the session: their reset is the empty RW 0x63F3BF, and GameLogic::reset drops only
	// TheGlobalData's overrides, RW 0x62D3F7). Every game starts from a freshly loaded world: reload() discards everything the INI load made
	// (every store, registry, counter, name key, macro, parse record) and runs the startup load again (about 1 s warm). Every reference into the
	// old stores (templates, buttons, upgrades ...) is invalid afterwards; the RetailObjectWorld object itself stays. applyMapIni() reloads a
	// world an earlier map or game changed, and the end of a game reloads its world (endGame), so the next game and its setup see a fresh load.
	// Throws std::logic_error before load() and while a game of this world is live.
	void reload();
	// whether a map or a game changed this world since its last (re)load
	bool changedSinceLoad() const { return m_dirty; }
	// One live game per world (LiveGame::load / ~LiveGame): beginGame fails with *error ("a game of this world is still live") while one is;
	// endGame reloads the world the game changed. Two games at once need two worlds.
	bool beginGame(std::string *error);
	void endGame();
	// Local score screens use independent setup copies. Opt in only for the
	// next endGame, on the owner thread, with the archive mount kept fixed.
	void resetAfterGameInBackground() { m_deferReset = m_gameLive; }
	int resetProgress() const; // 0..99 during the worker, 100 when safe to join
	bool resetPending() const { return m_reset != nullptr; }
	// Why the last background reset failed (the owner's thread loaded the rules again then), once; empty when none did
	std::string takeBackgroundResetError() { return std::exchange(m_resetError, std::string()); }
	// Only the owner destroying both game and world may retire the world.
	// The last claim still releases its overrides but no successor needs fresh stores.
	void retire() { m_retired = true; }
	bool gameLive() const { return m_gameLive; }
	// Setup data: the PlayerTemplate store and the CreateAHeroSystem as the load made them, copies kept outside the reloaded state (refreshed in
	// place by every reload, so the shell's screens may keep them across games). Game setup (NewGame::prepareNewGame, the lobbies' faction lists
	// and limits, the Create-a-Hero screens) reads them, so a live game's map.ini (the shell map's) never reaches the next game's setup
	const PlayerTemplateStore &setupPlayerTemplates() const { return *m_setupTemplates; }
	const CreateAHeroSystem &setupCreateAHeroSystem() const { return *m_setupCreateAHero; }
	// lane MAPRESET-1 (tests): the INI environment the map.ini blocks are parsed with (applyMapIni's INI), and the FX stores the INI load filled
	INIEnvironment &iniEnvironment() { return state()->m_env; }
	const ControlBarSchemeStore &schemes() const { return state()->m_schemes; }
	ControlBarSchemeStore &schemes() { return state()->m_schemes; }
	const FXListStore &fxLists() const { return *state()->m_recorder.fxLists; }
	// PORT-330 (S-190): the FXList block's parse-time name checks, answered from this world's TheAudio / TheEva tables (FXListParseServices.cpp). The
	// world's own load installs them on its FXList store; the client's FX player (FXPlayback, which parses the FX files again) takes them from here,
	// as retail has one TheAudio and one TheEva for both loads. The services belong to the WORLD, not to the state reload() replaces, so a player
	// that took this pointer keeps a valid one across a reload (they answer from the current state's tables).
	FXListParseServices *fxListParseServices() const { return m_fxParseServices.get(); }
	const FXParticleSystem::FXParticleSystemTemplateStore *fxParticleSystems() const { return state()->m_recorder.fxParticleSystems.get(); }

	std::vector<std::string> acceptanceStops() const;
	// lane MODS-2: what the load skipped silently as retail does (AIBase layouts with no .bse file, unknown SubUpgradeTemplateNames), one line each
	std::vector<std::string> loadNotes() const;
	// AUDIO-1: the audio / EVA blocks the INI load parsed (TheAudio / TheEva files, retail order)
	const AudioIniState &audio() const;
	// lane WEATHER-1: an audio event of that name exists in TheAudio's parsed event table (the "Invalid Sound" check, RW 0x73AA94), for INI loaders
	// outside the world (the client's WeatherSettingStore)
	bool audioEventExists(const std::string &name) const;

	// The process-wide parsing context this world owns: TheLocomotorStore, TheCommandStore, the weapon / armor / damage-FX stores and the audio
	// validator of the contain parse hooks. They are registered, selected and removed TOGETHER as removable owner registrations
	// (Common/GlobalOwnerChain.h), so any number of worlds can live and die in any order. load() leaves this world's context selected;
	// applyMapIni() selects it for the duration of the parse and then selects the context that was live before.
	bool isCurrentContext() const;
	// the world whose context is selected, nullptr when none (while the selected world is reset in the background: the next one, which stands in for it)
	static const RetailObjectWorld *currentContext();

	// Selects this world's context for a scope and, on exit (normal or exception), puts it back in its place among the loaded worlds, so the context
	// that was live before is selected again, if that world still lives (a world loaded inside the scope stays selected). Runtime code that reads the
	// process-wide stores (stepping the logic, queueing production, creating objects) holds one while several worlds exist; with one world it changes
	// nothing. The world outlives the scope, and scopes of one world end in the reverse order of their beginning.
	class ContextScope
	{
	public:
		explicit ContextScope(RetailObjectWorld &world);
		~ContextScope();
		ContextScope(const ContextScope &) = delete;
		ContextScope &operator=(const ContextScope &) = delete;

	private:
		RetailObjectWorld &m_world;
		std::uint64_t m_place; ///< the world's place before the scope
	};
	std::unique_ptr<ContextScope> enterContext() { return std::unique_ptr<ContextScope>(new ContextScope(*this)); }

private:
	void registerContext(); ///< register (or move to the top of every chain) this world's context
	void registerContext(std::uint64_t place); ///< register (or move to that place of every chain, Common/GlobalOwnerChain.h) this world's context
	void unregisterContext();
	std::uint64_t contextPlace() const; ///< this world's place in the chains, or the one it takes when its pending reset is done; 0 when not registered
	void setContextPlace(std::uint64_t place);
	bool loadState(std::string *error); ///< the startup INI load into m_s (registers the context; kept on success)
	void reloadState();                 ///< reload() without its checks (applyMapIni for a game being loaded, endGame)

	// lane MAPRESET-1: everything the INI load makes, discarded and made again as a whole by reload()
	struct State
	{
		explicit State(ArchiveFileSystem &fs);
		ArchiveFileSystem &m_fs;
		NameKeyGenerator m_keys;
		std::unique_ptr<RwGrammar> m_grammar;
		std::unique_ptr<ModuleFactory> m_modules;
		std::unique_ptr<ThingFactory> m_things;
		std::unique_ptr<PlayerTemplateStore> m_playerTemplates;
		INIEnvironment m_env;
		INIBlockRecorder m_recorder;
		SubsystemLegend m_legend;
		LocomotorStore m_locomotors;
		CommandStore m_commands;
		ControlBarSchemeStore m_schemes;
		ProductionSettings m_productionSettings;
		UpgradeTypeTable m_upgradeTypes;
		UpgradeCenter m_upgrades; // UPGRADE-1
		ExperienceLevelSystem m_experienceLevels;     // XP-1
		AttributeModifierStore m_attributeModifiers;  // XP-1
		StanceTemplateStore m_stances;                // INTEG-1
		EmotionSystem m_emotions;                     // MODULES-2
		FormationAssistant m_formations;
		LinearCampaignManager m_linearCampaigns;      // CAMP-1
		CreateAHeroSystem m_createAHero;              // HERO-2
		std::vector<MissionObjective> m_mapObjectives; // lane CAMPUI-1: map.ini's MissionObjectiveList
		bool m_mapObjectivesParsed = false;
		const std::vector<TriggerArea> *m_mapTriggers = nullptr; // PORT-318: the trigger list the map.ini being applied is parsed against
		std::vector<AerialPathfinder::NoFlyZone> m_noFlyZones;   // PORT-318: the last applied map.ini's AerialPathfindNoFlyZone pairs (takeNoFlyZones)
		std::unique_ptr<AudioIniState> m_audio;
		std::unique_ptr<SkirmishAIStore> m_skirmishAI;
		WeaponStores m_weaponStores; // WEAPON-1: the Weapon, Armor and DamageFX blocks have real parsers
		std::unique_ptr<SpellStores> m_spellStores; // SPELL-1
		std::shared_ptr<LivingWorld::LivingWorldStores> m_livingWorld; // WOTR-1 (shared: livingWorldShared)
		GlowEffectStore m_glow;                     // GLOW-1: RW 0xDA28C0 / 0xDA28E4
		SubsystemLoadReport m_report;
		std::size_t m_baseFiles = 0;
		double m_seconds = 0.0;
		~State();
	};
	void refreshSetup(); ///< lane MAPRESET-1: the setup copies from the (re)loaded state
	ArchiveFileSystem &m_fs;
	std::unique_ptr<State> m_s;
	struct PendingReset;
	std::unique_ptr<PendingReset> m_reset;
	bool m_deferReset = false;
	std::string m_resetError; ///< takeBackgroundResetError
	void startReset();
	State *finishReset();
	// A simulation worker can only start after beginGame on the owning
	// thread has joined any pending reset. A live game never takes this path.
	State *state() const { return m_s ? m_s.get() : const_cast<RetailObjectWorld *>(this)->finishReset(); }
	NameKeyGenerator m_setupKeys; ///< the loaded names, for the setup PlayerTemplate store's lookups
	std::unique_ptr<PlayerTemplateStore> m_setupTemplates;
	std::unique_ptr<CreateAHeroSystem> m_setupCreateAHero;
	bool m_loaded = false;
	bool m_retired = false;
	bool m_dirty = false;          ///< lane MAPRESET-1: a map or a game changed the state since its (re)load
	bool m_gameLive = false;       ///< lane MAPRESET-1: beginGame .. endGame
	bool m_gameMapApplied = false; ///< the live game's map.ini is applied
	// PORT-330 (S-190): the FXList block's parse-time name checks. RW resolves them through two GLOBAL tables whose subsystem inits (TheAudio
	// RW 0x4538DA, TheEva RW 0x5DE837) run before TheFXListStore's own load: a `Sound` nugget's name is asked of TheAudio (RW 0x73B217 ->
	// RW 0x73AA94, `Invalid Sound '%s'`) and an `EvaEvent*` name of TheEva (RW 0x5DE588 -> RW 0x5DE0D8, `Expected a recognized Eva event name or
	// 'None'`). The world owns the two tables (the state's m_audio), so it answers for them; the FXList store keeps a bare pointer to this.
	// Held here rather than in State: reload() destroys State, and the client's FX player holds the pointer across reloads.
	std::unique_ptr<FXListParseServices> m_fxParseServices;
	void installFxParseServices(); ///< builds m_fxParseServices for the current state's tables (the constructor, and reload() when it is kept)
};
