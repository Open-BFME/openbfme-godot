// OpenBFME. GPL-3.0.
// See GameLogic/Object/RetailObjectWorld.h.

#include "GameLogic/Object/RetailObjectWorld.h"

#include "GameLogic/AI/AerialPathfinder.h" // the AerialPathfindNoFlyZone block (RW 0x60095C)

#include "Common/Audio/AudioIni.h"
#include "Common/GlobalOwnerChain.h"
#include "GameLogic/SpellStops.h"
#include "GameLogic/HeroSystem.h"
#include "GameLogic/Module/AISpecialPowerUpdate.h"
#include "GameLogic/Module/Mod4Stops.h"
#include "GameLogic/Module/GeometryUpgrade.h"
#include "GameLogic/Module/RebuildHoleModules.h"
#include "GameLogic/Module/PickupStuffUpdate.h"
#include "GameLogic/Module/AutoPickUpUpdate.h"
#include "GameLogic/Module/BoredUpdate.h"
#include "GameLogic/Module/ThreatFinderUpdate.h"
#include "GameLogic/ActionManager.h"
#include "GameLogic/Module/SlavedUpdate.h"
#include "GameLogic/Module/SpawnBehavior.h"
#include "GameLogic/Module/SpecialAbilityModules.h"
#include "GameLogic/Module/SpellBookPowers.h"
#include "Common/INIException.h"
#include "GameLogic/ContainParseHooks.h"
#include "GameLogic/Weapon.h"
#include "GameClient/FXList.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DDrawModules.h"
#include "GameClient/MapHordeSpawn.h"
#include "GameLogic/Module/LogicModules.h"
#include "GameLogic/ProductionStops.h"

#include "Common/BfmeGame.h"
#include "Common/GameEdition.h"

#include "Common/IniLoadProgress.h"

#include <algorithm>
#include <chrono>
#include <atomic>
#include <thread>
#include <system_error>
#include <stdexcept>

namespace
{
const RwBinaryData &bfme1Grammar()
{
	static const RwBinaryData data = [] {
		auto result = RwBinaryData::embedded();
		constexpr unsigned line = 0xbf100001;
		result.functions[line] = RwFunction();
		const std::map<std::string, std::vector<std::string>> fields = {
			{"DynamicPortalBehaviour", {"AllowKindOf", "RejectKindOf", "AllowEnemies"}},
			{"BloodthirstyUpdate", {"NumToSacrifice", "InitiateVoice2"}},
			{"SlaughterHordeContain", {"MaxHordeCapacity"}},
		};
		for (auto &cls : result.classes)
		{
			auto found = fields.find(cls.name);
			if (found == fields.end()) continue;
			RwTable table;
			table.id = "bfme1-" + cls.name;
			for (const auto &name : found->second) table.rows.push_back({name, line});
			result.tables[table.id] = table;
			cls.tables.push_back({table.id});
		}
		// BFME1 RandomSoundSelectorFieldParse.cpp: SoundState's voice table.
		const char *voices[] = {"VoiceSelect2", "VoiceSelectGroup2", "VoiceMove2", "VoiceAttack2", "VoiceAmbushed", "VoiceSelectBattle2", "SoundAmbientReallyDamaged2"};
		for (auto &entry : result.tables)
		{
			auto &rows = entry.second.rows;
			if (std::none_of(rows.begin(), rows.end(), [](const RwRow &r) { return r.name == "VoiceSelect"; })) continue;
			for (const auto *name : voices)
				if (std::none_of(rows.begin(), rows.end(), [name](const RwRow &r) { return r.name == name; })) rows.push_back({name, line});
		}
		for (auto &entry : result.tables)
		{
			auto &rows = entry.second.rows;
			if (std::any_of(rows.begin(), rows.end(), [](const RwRow &r) { return r.name == "InitiateSound"; }) &&
				std::none_of(rows.begin(), rows.end(), [](const RwRow &r) { return r.name == "InitiateSound2"; })) rows.push_back({"InitiateSound2", line});
		}
		return result;
	}();
	return data;
}
}

RetailObjectWorld::State::State(ArchiveFileSystem &fs)
	: m_fs(fs)
{
	m_keys.init();
	// community PR #36: BFME1 data (Common/BfmeGame.h: its legend without BFME2's expansion legend) reads BFME1's legacy rows; anything else is RotWK's
	m_grammar = std::make_unique<RwGrammar>(isBfme1Data(m_fs) ? bfme1Grammar() : RwBinaryData::embedded());
	m_modules = std::make_unique<ModuleFactory>(m_keys, *m_grammar);
	m_modules->init();
	W3DDrawModules::registerTypedDrawModuleData(*m_modules);
	// the horde contain data of the map's horde objects (their members are the drawables of a horde)
	MapHordeSpawn::bindHordeContainData(*m_modules);
	LogicModules::registerAll(*m_modules); // LOGIC-1: ActiveBody and HordeContain run for real, every other class is an UnportedModule (S-140)
	m_things = std::make_unique<ThingFactory>(m_keys, *m_modules, *m_grammar, isBfme1Data(m_fs));
	m_playerTemplates = std::make_unique<PlayerTemplateStore>(m_keys);
	m_spellStores = std::make_unique<SpellStores>(m_keys);
	m_audio = std::make_unique<AudioIniState>();
	m_skirmishAI = std::make_unique<SkirmishAIStore>(m_keys);
	m_livingWorld = std::make_shared<LivingWorld::LivingWorldStores>(isBfme1Data(m_fs));
	m_env.fileSystem = &m_fs;
	m_legend.registerBlock(m_env.blocks);
	m_things->registerBlocks(m_env.blocks);
	m_playerTemplates->registerBlock(m_env.blocks);
	// every other block: recording stubs (their parsers belong to other port steps; the Locomotor store is the one other real parser)
	std::vector<std::string> skip = { "LoadSubsystem", "Object", "ObjectReskin", "ChildObject", "PlayerTemplate", "CommandButton", "CommandSet", "ControlBarScheme", "Upgrade",
		"ExperienceLevel", "ExperienceScalarTable", "ModifierList", // XP-1: these three are parsed for real
		"StanceTemplate", // INTEG-1: TheStanceTemplateStore (RW 0x835967)
		"EmotionNugget", // MODULES-2: TheEmotionSystem (RW 0x8E0D59)
		"CreateAHeroSystem", "AwardSystem", // HERO-2: TheCreateAHeroSystem (its own file, RW 0x61A10F)
		"LinearCampaign", // CAMP-1: TheLinearCampaignManager (RW 0x5ECCB9)
		"MissionObjectiveList", // CAMPUI-1: TheMissionObjectiveTracker's block (RW 0x836497)
		"AerialPathfindNoFlyZone", // TheAerialPathfinder's block (RW 0x60095C -> RW 0x777F76)
		"GlowEffect" }; // GLOW-1: RW 0x70B734 (GlowEffectStore)
	// AUDIO-1: the audio blocks (AudioEvent, DialogEvent, MusicTrack, ..., EvaEvent, AudioSettings, MiscAudio) are parsed for real
	skip.insert(skip.end(), AudioIniState::blockKeywords().begin(), AudioIniState::blockKeywords().end());
	// AI-1: the skirmish AI blocks are parsed for real (GameLogic/SkirmishAI/SkirmishAIData.h)
	skip.insert(skip.end(), SkirmishAIStore::blockKeywords().begin(), SkirmishAIStore::blockKeywords().end());
	for (const char *const *k = SpellStores::blockKeywords(); *k; ++k)
	{
		skip.push_back(*k); // SPELL-1: Science, Rank, SpecialPower, ObjectCreationList; PORT-113: LightPointLevel
	}
	// Only replace recording handlers for the selected Living World data mode.
	// BFME1 campaigns remain explicitly unavailable (S-5017).
	skip.insert(skip.end(), m_livingWorld->blockKeywords().begin(), m_livingWorld->blockKeywords().end());
	RegisterRecordingBlockStubs(m_env.blocks, m_recorder, skip, StubExtent::Lenient);
	m_audio->registerBlocks(m_env.blocks);
	m_skirmishAI->registerBlocks(m_env.blocks);
	m_livingWorld->registerBlocks(m_env.blocks); // WOTR-1
	// PROD-1: the control bar's two block parsers (RW 0x5DA711 / 0x7205B9) replace their recording stubs
	m_env.blocks.registerBlock("CommandButton", [](INI *ini) { CommandStore::parseCommandButtonDefinitionGlobal(ini); });
	m_env.blocks.registerBlock("CommandSet", [](INI *ini) { CommandStore::parseCommandSetDefinitionGlobal(ini); });
	m_env.blocks.registerBlock("ControlBarScheme", [](INI *ini) { ControlBarSchemeStore::parseSchemeDefinitionGlobal(ini); });
	// UPGRADE-1: TheUpgradeCenter (RW 0xDE45A0): the veterancy upgrades exist before any INI (RW 0x66FDD3), the Upgrade block is RW 0x66FCDA. Its sound and Eva
	// fields are validated against this world's audio / Eva tables, which the legend loads first (TheAudio, TheEva precede TheUpgradeCenter)
	m_upgrades.init();
	m_upgrades.registerBlock(m_env.blocks);
	UpgradeParseServices upgradeServices;
	upgradeServices.audioEventExists = [this](const std::string &name) { return !name.empty() && m_audio->infos.contains(name); };
	upgradeServices.evaEventIndex = [this](const std::string &name) { return m_audio->eva.findIndex(name, false); };
	m_upgrades.setParseServices(upgradeServices);
	// XP-1: TheExperienceLevelSystem (RW 0xDE4704; ExperienceLevel RW 0x68A928, ExperienceScalarTable RW 0x689920) and TheAttributeModifierStore (RW 0xDE3C14;
	// ModifierList RW 0x6149AB)
	m_recorder.fxLists = std::make_shared<FXListStore>(); // XP-1: allocated before the load, selected as TheFXListStore with this world's context
	m_experienceLevels.registerBlocks(m_env.blocks);
	m_attributeModifiers.registerBlock(m_env.blocks);
	m_stances.registerBlock(m_env.blocks); // INTEG-1: TheStanceTemplateStore (RW 0xDE8C80; StanceTemplate RW 0x835967)
	m_emotions.registerBlock(m_env.blocks); // MODULES-2: TheEmotionSystem (RW 0xDE8C88; EmotionNugget RW 0x8E0D59)
	m_createAHero.registerBlock(m_env.blocks); // HERO-2: TheCreateAHeroSystem (RW 0xDE3D84)
	m_glow.registerBlock(m_env.blocks);        // GLOW-1: the GlowEffect block (RW 0x70B734)
	SpellStores::registerBlocks(m_env.blocks); // SPELL-1
	m_linearCampaigns.registerBlock(m_env.blocks); // CAMP-1
	m_env.blocks.registerBlock("MissionObjectiveList", [this](INI *ini) { MissionObjectiveTracker::parseList(ini, m_mapObjectives, m_mapObjectivesParsed); });
	// TheAerialPathfinder's no-fly zone block (RW 0x60095C), parsed into the subsystem's list (RW 0x777F76) with its TriggerArea looked up in the
	// trigger list of the map whose map.ini this is (RW 0x6825F6 over RW 0xDA21FC); applyMapIni selects that list for the parse
	m_env.blocks.registerBlock("AerialPathfindNoFlyZone", [this](INI *ini) { AerialPathfinder::parseNoFlyZoneBlock(ini, m_mapTriggers, m_noFlyZones); });
}

const AudioIniState &RetailObjectWorld::audio() const
{
	return *state()->m_audio;
}

bool RetailObjectWorld::audioEventExists(const std::string &name) const
{
	return !name.empty() && state()->m_audio->infos.contains(name);
}

namespace
{
using AudioExists = std::function<bool(const std::string &)>;

// one chain per thread; the main thread's is never destroyed (a world may outlive static destruction order), a worker's goes with it
GlobalOwnerChain<LocomotorStore *> &locomotorChain()
{
	static thread_local ThreadOwnerChain<LocomotorStore *> chain(TheLocomotorStore);
	return chain.get();
}
GlobalOwnerChain<CommandStore *> &commandChain()
{
	static thread_local ThreadOwnerChain<CommandStore *> chain(TheCommandStore);
	return chain.get();
}
GlobalOwnerChain<ControlBarSchemeStore *> &schemeChain()
{
	static thread_local ThreadOwnerChain<ControlBarSchemeStore *> chain(TheControlBarSchemeStore);
	return chain.get();
}
GlobalOwnerChain<UpgradeCenter *> &upgradeChain()
{
	static thread_local ThreadOwnerChain<UpgradeCenter *> chain(TheUpgradeCenter);
	return chain.get();
}
GlobalOwnerChain<ExperienceLevelSystem *> &experienceChain()
{
	static thread_local ThreadOwnerChain<ExperienceLevelSystem *> chain(TheExperienceLevelSystem);
	return chain.get();
}
GlobalOwnerChain<AttributeModifierStore *> &attributeModifierChain()
{
	static thread_local ThreadOwnerChain<AttributeModifierStore *> chain(TheAttributeModifierStore);
	return chain.get();
}
GlobalOwnerChain<StanceTemplateStore *> &stanceChain()
{
	static thread_local ThreadOwnerChain<StanceTemplateStore *> chain(TheStanceTemplateStore); // SMOOTH-1: per thread
	return chain.get();
}
GlobalOwnerChain<EmotionSystem *> &emotionChain()
{
	static thread_local ThreadOwnerChain<EmotionSystem *> chain(TheEmotionSystem); // MODULES-2: per thread, as the stances
	return chain.get();
}
GlobalOwnerChain<LinearCampaignManager *> &linearCampaignChain()
{
	static thread_local ThreadOwnerChain<LinearCampaignManager *> chain(TheLinearCampaignManager); // CAMP-1: per thread, as the stances
	return chain.get();
}
GlobalOwnerChain<CreateAHeroSystem *> &createAHeroChain()
{
	static thread_local ThreadOwnerChain<CreateAHeroSystem *> chain(TheCreateAHeroSystem); // HERO-2: per thread, as the stances
	return chain.get();
}
GlobalOwnerChain<FXListStore *> &fxListChain()
{
	static thread_local ThreadOwnerChain<FXListStore *> chain(TheFXListStore);
	return chain.get();
}
GlobalOwnerChain<AudioExists> &audioChain()
{
	static thread_local ThreadOwnerChain<AudioExists> chain(TheContainParseHooks().audioEventExists);
	return chain.get();
}
GlobalOwnerChain<AudioExists> &weaponTemplateChain()
{
	static thread_local ThreadOwnerChain<AudioExists> chain(TheContainParseHooks().weaponTemplateExists);
	return chain.get();
}
using EvaIndex = std::function<int(const std::string &)>;
GlobalOwnerChain<EvaIndex> &evaChain()
{
	static thread_local ThreadOwnerChain<EvaIndex> chain(TheContainParseHooks().evaEventIndex);
	return chain.get();
}
// The place of a world that is selected now on this thread: above all the others, whose places are lower. Never 0, the place of a world that is not registered
std::uint64_t nextPlace()
{
	static thread_local std::uint64_t place = 0;
	return ++place;
}
} // namespace

void RetailObjectWorld::registerContext()
{
	registerContext(nextPlace());
}

void RetailObjectWorld::registerContext(std::uint64_t place)
{
	if (!m_s) finishReset();
	locomotorChain().install(this, &m_s->m_locomotors, place); // the Locomotor block has a real parser (HORDE-1) that needs the store
	commandChain().install(this, &m_s->m_commands, place);     // PROD-1: CommandButton / CommandSet
	schemeChain().install(this, &m_s->m_schemes, place);       // LOCAL-12: ControlBarScheme
	upgradeChain().install(this, &m_s->m_upgrades, place);     // UPGRADE-1: the Upgrade block and every upgrade mask field of the object modules
	experienceChain().install(this, &m_s->m_experienceLevels, place);      // XP-1
	attributeModifierChain().install(this, &m_s->m_attributeModifiers, place); // XP-1
	stanceChain().install(this, &m_s->m_stances, place);                       // INTEG-1
	emotionChain().install(this, &m_s->m_emotions, place);                     // MODULES-2
	linearCampaignChain().install(this, &m_s->m_linearCampaigns, place);       // CAMP-1
	createAHeroChain().install(this, &m_s->m_createAHero, place);              // HERO-2
	fxListChain().install(this, m_s->m_recorder.fxLists.get(), place);         // XP-1: the FXList blocks fill this world's store; LevelUpFx / ModifierList FX validate against it
	// AUDIO-1: object parsing (OpenContain / HordeContain sound fields) asks whether an audio event exists. No AudioManager exists at INI time,
	// so the predicate is AudioApi::isValidEvent's own (a non-empty name present in the parsed event table), applied to THIS world's table.
	audioChain().install(this, [this](const std::string &name) { return !name.empty() && m_s->m_audio->infos.contains(name); }, place);
	// #642: the Eva names of object modules (EvaAnnounceClientCreate RW 0x5DE588 -> 0x5DE0D8, S-083): this world's TheEva table, as the upgrades' names
	evaChain().install(this, [this](const std::string &name) { return m_s->m_audio->eva.findIndex(name, false); }, place);
	m_s->m_weaponStores.install(place); // WEAPON-1
	m_s->m_spellStores->install(place); // SPELL-1
	// GARRISON-2: TransportContain's GrabWeapon / ThrowOutPassengersLandingWarhead resolve through TheWeaponStore (RW 0x73AE79 -> 0x6CC5DF: an unknown name is a
	// null pointer, no error); the store is the current one, this world's while it is selected
	weaponTemplateChain().install(this, [](const std::string &name) { return TheWeaponStore && TheWeaponStore->findWeaponTemplate(name) != nullptr; }, place);
}

void RetailObjectWorld::unregisterContext()
{
	if (!m_s) return; // already detached for a background reset
	locomotorChain().remove(this);
	commandChain().remove(this);
	schemeChain().remove(this);
	upgradeChain().remove(this);
	experienceChain().remove(this);
	attributeModifierChain().remove(this);
	stanceChain().remove(this);
	emotionChain().remove(this);
	linearCampaignChain().remove(this);
	createAHeroChain().remove(this);
	fxListChain().remove(this);
	audioChain().remove(this);
	evaChain().remove(this);
	weaponTemplateChain().remove(this);
	m_s->m_weaponStores.uninstall();
	m_s->m_spellStores->uninstall();
}

bool RetailObjectWorld::isCurrentContext() const
{
	return audioChain().current() == this && commandChain().current() == this && schemeChain().current() == this && upgradeChain().current() == this && locomotorChain().current() == this && WeaponStores::currentOwner() == &m_s->m_weaponStores
		&& SpellStores::currentOwner() == m_s->m_spellStores.get();
}

const RetailObjectWorld *RetailObjectWorld::currentContext()
{
	return static_cast<const RetailObjectWorld *>(audioChain().current());
}

// MAPRESET-1 (S-3808, test_mapreset1_retail.cpp): retail keeps player and
// skirmish AI overrides across maps (empty resets at RW 0x63F3BF). OpenBFME
// intentionally starts every game with fresh rules. Move that same reload
// off the score screen's thread and join before live access to the stores.
// No Godot or live-game objects cross this boundary. The owner unregisters
// the old stores before handing them off. Synchronize publication with join.
struct RetailObjectWorld::PendingReset
{
	std::unique_ptr<State> stores;
	std::atomic<bool> stopping{ false };
	std::atomic<int> progress{ 0 };
	// The world's place among the loaded ones (GlobalOwnerChain.h). It has no stores to register until the reset is done, so the next world stands in for it;
	// then it is registered at this place again. OpenBFME's own (S-3808): RotWK has one set of these stores and does not load it again after a game
	// (GameLogic::reset drops TheGlobalData's overrides alone, RW 0x62D3F7)
	std::uint64_t place = 0;
	std::string error; ///< why the worker left no stores; read after the join
	std::thread worker;
	~PendingReset()
	{
		stopping = true;
		if (worker.joinable()) worker.join();
	}
};

std::uint64_t RetailObjectWorld::contextPlace() const
{
	return m_reset ? m_reset->place : audioChain().placeOf(this);
}

void RetailObjectWorld::setContextPlace(std::uint64_t place)
{
	if (m_reset) m_reset->place = place; // no stores to register now: finishReset does it
	else if (place) registerContext(place);
	else unregisterContext();
}

RetailObjectWorld::ContextScope::ContextScope(RetailObjectWorld &world)
	: m_world(world), m_place(world.contextPlace())
{
	m_world.registerContext();
}

RetailObjectWorld::ContextScope::~ContextScope()
{
	if (m_world.contextPlace()) // a world whose reload failed inside the scope is on no chain and stays off them
	{
		m_world.setContextPlace(m_place);
	}
}

RetailObjectWorld::RetailObjectWorld(ArchiveFileSystem &fs)
	: m_fs(fs), m_s(std::make_unique<State>(fs))
{
	installFxParseServices();
}

// PORT-330 (S-190): the world's FXList blocks (and the client's FX player, which parses the FX files again) check a `Sound` nugget's name against
// TheAudio (RW 0x73B217 -> RW 0x73AA94) and an `EvaEvent*` name against TheEva (RW 0x5DE588 -> RW 0x5DE0D8) while the block parses. Both tables are
// this world's (m_s->m_audio), and their subsystem inits (RW 0x4538DA, RW 0x5DE837) precede TheFXListStore's own (RW 0x63AF2D onward).
void RetailObjectWorld::installFxParseServices()
{
	// built once and kept across reloads: the FX player holds the pointer, the state it answers from is swapped under it
	if (!m_fxParseServices)
	{
		m_fxParseServices = MakeWorldFXListParseServices(*this);
	}
	m_s->m_recorder.fxLists->setParseServices(m_fxParseServices.get());
}

RetailObjectWorld::State::~State() = default;

void RetailObjectWorld::refreshSetup()
{
	m_setupKeys = m_s->m_keys;
	if (!m_setupTemplates)
	{
		m_setupTemplates = std::make_unique<PlayerTemplateStore>(m_setupKeys);
	}
	m_setupTemplates->assignFrom(*m_s->m_playerTemplates);
	if (!m_setupCreateAHero)
	{
		m_setupCreateAHero = std::make_unique<CreateAHeroSystem>(m_s->m_createAHero);
	}
	else
	{
		*m_setupCreateAHero = m_s->m_createAHero; // in place: the shell's screens keep the object
	}
}

RetailObjectWorld::~RetailObjectWorld()
{
	m_reset.reset(); // join before any references to the mount can expire
	unregisterContext();
}

int RetailObjectWorld::resetProgress() const
{
	// Only the owner inspects m_reset. finishReset still joins before reading stores.
	return m_reset ? m_reset->progress.load() : 100;
}

void RetailObjectWorld::startReset()
{
	const std::uint64_t before = contextPlace();
	m_reset = std::make_unique<PendingReset>();
	m_reset->place = before;
	unregisterContext();
	m_reset->stores = std::move(m_s);
	try
	{
		m_reset->worker = std::thread([job = m_reset.get(), fs = &m_fs]() {
			// Keep the one-state memory bound. The new world's parsing context
			// is thread-local and its stores are never exposed mid-load.
			struct Completion
			{
				PendingReset *job;
				~Completion() { job->progress = 100; }
			} completion{ job };
			const std::size_t expected = job->stores->m_baseFiles;
			job->stores.reset();
			if (job->stopping) return;
			try
			{
				// Destruction has finished. Leave the last part for the stores'
				// post-load work. Only publish a number, never touch the shell.
				job->progress = 10;
				const auto first = IniLoadProgress::completedFiles();
				IniLoadProgress files([&]() {
					const auto done = IniLoadProgress::completedFiles() - first;
					if (expected) job->progress = 10 + int(85 * std::min(done, expected) / expected);
				});
				RetailObjectWorld fresh(*fs);
				if (!fresh.load(&job->error)) return;
				fresh.unregisterContext();
				job->stores = std::move(fresh.m_s);
			}
			catch (const std::exception &e)
			{
				job->error = e.what();
			}
		});
	}
	catch (const std::system_error &)
	{
		m_s = std::move(m_reset->stores);
		m_reset.reset();
		setContextPlace(before);
		reloadState();
	}
}

RetailObjectWorld::State *RetailObjectWorld::finishReset()
{
	m_reset->worker.join();
	const std::uint64_t before = m_reset->place;
	m_s = std::move(m_reset->stores);
	const std::string error = m_reset->error;
	m_reset.reset();
	if (!m_s)
	{
		// The owner loads again, with its own error handling. The first failure is kept for takeBackgroundResetError.
		m_resetError = error.empty() ? "no reason given" : error;
		reloadState();
	}
	else
	{
		// The FX player holds the original world's service address across
		// matches. Replace the worker's temporary parser before first use.
		installFxParseServices();
		refreshSetup();
		m_dirty = false;
	}
	setContextPlace(before);
	return m_s.get();
}

namespace
{
const char *const kGameLive = "RetailObjectWorld: a game of this world is still live (S-3808: every game starts from a freshly loaded world; two games at once need two worlds)";
}

void RetailObjectWorld::reload()
{
	if (m_reset) finishReset();
	if (!m_loaded)
	{
		throw std::logic_error("RetailObjectWorld::reload: the world is not loaded");
	}
	if (m_gameLive)
	{
		throw std::logic_error(kGameLive);
	}
	reloadState();
}

void RetailObjectWorld::reloadState()
{
	const std::uint64_t before = contextPlace();
	unregisterContext();
	m_s.reset(); // every store the INI load made goes (the old one first: no two states in memory)
	m_s = std::make_unique<State>(m_fs);
	installFxParseServices(); // PORT-330: the new state's FXList store, and the answers from its TheAudio / TheEva tables
	std::string error;
	if (!loadState(&error)) // selects this world's context, as load() does
	{
		throw std::runtime_error("RetailObjectWorld::reload: " + error);
	}
	setContextPlace(before); // the order of the chains as before
	m_dirty = false;
}

bool RetailObjectWorld::beginGame(std::string *error)
{
	if (m_retired)
	{
		if (error) *error = "RetailObjectWorld: the world is shutting down";
		return false;
	}
	if (m_gameLive)
	{
		if (error)
		{
			*error = kGameLive;
		}
		return false;
	}
	if (m_reset) finishReset();
	m_gameLive = true;
	m_gameMapApplied = false;
	return true;
}

void RetailObjectWorld::endGame()
{
	if (!m_gameLive)
	{
		throw std::logic_error("RetailObjectWorld::endGame: no game of this world is live");
	}
	m_gameLive = false;
	m_gameMapApplied = false;
	m_s->m_commands.clearControlBarOverrides(); // the scripts' control bar overrides end with their game (GameLogic::reset RW 0x62D258), whichever world is selected
	const bool background = m_deferReset;
	m_deferReset = false;
	if (m_dirty && !m_retired)
	{
		if (background) startReset();
		else reloadState();
	}
}

bool RetailObjectWorld::loadState(std::string *error)
{
	const auto filesBefore = IniLoadProgress::completedFiles();
	m_s->m_commands.setThingFactory(m_s->m_things.get());
	registerContext(); // selected for the whole load; kept when it succeeds, rolled back when it fails (an error return or an exception)
	bool ok = false;
	const std::shared_ptr<void> rollback(nullptr, [this, &ok](void *) {
		if (!ok)
		{
			unregisterContext();
		}
	});
	INI ini(m_s->m_env);
	SubsystemLoadOptions options;
	options.collectErrors = true;
	options.bfme1 = isBfme1Data(m_fs);
	options.bfme2 = isBfme2Data(m_fs); // lane BFME2MODE-0 (Common/GameEdition.h)
	options.cinematics = true; // the census counts the Cinematic folder (338 templates), like the object-model retail test
	const auto t0 = std::chrono::steady_clock::now();
	try
	{
		RunSubsystemIniLoad(m_s->m_legend, ini, options, m_s->m_report);
		// lane BFME2CAMP1 (OpenBFME addition, SubsystemLegend.h): BFME2's GOOD / EVIL_CAMPAIGN from BFME2's own legend, after RotWK's campaigns
		if (!options.bfme1)
		{
			LoadBfme2CampaignsFromLegend(m_s->m_legend, ini, options, m_s->m_report);
		}
	}
	catch (const std::exception &e)
	{
		if (error)
		{
			*error = std::string("subsystem INI load failed: ") + e.what();
		}
		unregisterContext();
		return false;
	}
	// AI-1: TheBaseTemplateLibrary's post-load (RW 0x82FA98) reads every AIBase's .bse layout; its errors reach the report like the legend's
	{
		std::vector<std::string> layoutErrors;
		m_s->m_skirmishAI->loadBaseLayouts(m_fs, &layoutErrors);
		for (const std::string &e : layoutErrors)
		{
			SubsystemLoadReport::FileError fe;
			fe.file = "TheBaseTemplateLibrary";
			fe.code = 0;
			fe.message = e;
			m_s->m_report.errors.push_back(fe);
		}
	}
	// PR #88 review fix 8 (no fallbacks, CLAUDE.md): BFME2 and RotWK ship Data\INI\FormationAssistant.ini; a missing or unreadable file is an
	// error in the report, never a silent skip. BFME1 has no formation assistant (the two-button gesture is BFME2's): its data is exempt.
	if (!options.bfme1)
	{
		std::string formationError;
		if (!m_s->m_formations.load(m_fs, &formationError))
		{
			SubsystemLoadReport::FileError fe;
			fe.file = "Data\\INI\\FormationAssistant.ini";
			fe.code = 3;
			fe.message = formationError;
			m_s->m_report.errors.push_back(fe);
		}
	}
	// INTEG-1: TheStanceTemplateStore's init (RW 0x83568D) loads Data\INI\Stances.ini itself (INI::load, type 1), not through the legend; an error reaches the report
	if (!options.bfme1) try
	{
		INI stancesIni(m_s->m_env);
		stancesIni.load("Data\\INI\\Stances.ini", INI_LOAD_OVERWRITE); // RW 0xC536E4
	}
	catch (const INIException &e)
	{
		SubsystemLoadReport::FileError fe;
		fe.file = "Data\\INI\\Stances.ini";
		fe.code = e.code();
		fe.message = e.what();
		m_s->m_report.errors.push_back(fe);
	}
	// PROD-1: the ControlBar loads its own three files after the objects (RW 0x71CE3A); its errors reach the report like the legend's
	std::vector<std::string> commandErrors;
	m_s->m_commands.loadFromFiles(m_s->m_env, &commandErrors);
	for (const std::string &e : commandErrors)
	{
		SubsystemLoadReport::FileError fe;
		fe.file = "ControlBar";
		fe.code = 0;
		fe.message = e;
		m_s->m_report.errors.push_back(fe);
	}
	// LOCAL-12: the ControlBar loads its schemes (RW 0x721BA1)
	std::vector<std::string> schemeErrors;
	m_s->m_schemes.loadFromFiles(m_s->m_env, &schemeErrors);
	for (const std::string &e : schemeErrors)
	{
		SubsystemLoadReport::FileError fe;
		fe.file = "ControlBarScheme";
		fe.code = 0;
		fe.message = e;
		m_s->m_report.errors.push_back(fe);
	}
	// HERO-2: TheCreateAHeroSystem's init (RW 0x61A10F) loads Data\INI\CreateAHeroSystem.ini itself (type 1) once the upgrades and the control bar are loaded
	if (!options.bfme1) try
	{
		m_s->m_createAHero.load(m_s->m_env);
		// AwardSystemManager::parseThingStat donor RVA 0x40BC7C validates all
		// included/excluded template references after finishing each statistic.
		for (const auto &stat : m_s->m_createAHero.awardSystem.statistics)
		{
			for (const auto *names : { &stat.included, &stat.excluded })
				for (const auto &name : *names)
					if (!m_s->m_things->findTemplate(name)) throw INIException(3, "ThingStat %s references unknown template %s", stat.name.c_str(), name.c_str());
		}
		for (const auto &cls : m_s->m_createAHero.classes()) for (const auto &sub : cls.subClasses)
		{
			for (const auto &name : sub.awards)
				if (!m_s->m_createAHero.awardSystem.award(name)) throw INIException(3, "Create-a-Hero subclass references unknown award %s", name.c_str());
			for (const auto &name : sub.stats)
				if (!m_s->m_createAHero.awardSystem.stat(name)) throw INIException(3, "Create-a-Hero subclass references unknown statistic %s", name.c_str());
		}
		if (!m_s->m_createAHero.loaded())
		{
			throw INIException(3, "Data\\INI\\CreateAHeroSystem.ini has no CreateAHeroSystem block");
		}
	}
	catch (const INIException &e)
	{
		SubsystemLoadReport::FileError fe;
		fe.file = "Data\\INI\\CreateAHeroSystem.ini";
		fe.code = e.code();
		fe.message = e.what();
		m_s->m_report.errors.push_back(fe);
	}
	std::string perr;
	if (!ProductionSettings::load(m_fs, m_s->m_productionSettings, &perr))
	{
		SubsystemLoadReport::FileError fe;
		fe.file = "ProductionSettings";
		fe.code = 0;
		fe.message = perr;
		m_s->m_report.errors.push_back(fe);
	}
	// UPGRADE-1: the sub upgrade names resolve once every Upgrade block is known; production's type table is the center's
	perr.clear();
	if (!m_s->m_upgrades.resolveSubUpgrades(&perr))
	{
		SubsystemLoadReport::FileError fe;
		fe.file = "UpgradeCenter";
		fe.code = 0;
		fe.message = perr;
		m_s->m_report.errors.push_back(fe);
	}
	m_s->m_upgrades.resolveTemplates(*m_s->m_things);
	m_s->m_upgradeTypes.assign(m_s->m_upgrades);
	refreshSetup(); // lane MAPRESET-1: game setup's copies
	m_s->m_baseFiles = IniLoadProgress::completedFiles() - filesBefore;
	m_s->m_seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
	ok = true;
	return true;
}

bool RetailObjectWorld::load(std::string *error)
{
	if (m_loaded)
	{
		if (error)
		{
			*error = "RetailObjectWorld::load called twice";
		}
		return false;
	}
	if (!loadState(error))
	{
		return false;
	}
	m_loaded = true;
	return true;
}

std::vector<AerialPathfinder::NoFlyZone> RetailObjectWorld::takeNoFlyZones()
{
	std::vector<AerialPathfinder::NoFlyZone> zones;
	zones.swap(state()->m_noFlyZones);
	return zones;
}

RetailObjectWorld::MapIniResult RetailObjectWorld::applyMapIni(const std::string &mapDir, const std::vector<TriggerArea> *mapTriggers)
{
	MapIniResult result;
	if (m_reset) finishReset();
	if (!m_loaded)
	{
		throw std::logic_error("RetailObjectWorld::applyMapIni: the world is not loaded");
	}
	if (m_gameLive && m_gameMapApplied)
	{
		throw std::logic_error(kGameLive);
	}
	// lane MAPRESET-1 (S-3808): a world an earlier map or game changed is loaded again: the map.ini applies to a fresh load. (Before, the
	// previous map's ThingFactory / Weapon / ExperienceLevel / Science / Rank / SpecialPower overrides were dropped here as ZH's resets do,
	// and everything else stayed: PLAY-4's S-3808)
	if (m_dirty)
	{
		reloadState(); // also for a game being loaded: it holds nothing of the world before its map.ini
	}
	m_dirty = true;
	m_gameMapApplied = m_gameLive;
	// The no-fly zones are map state of TheAerialPathfinder (RW 0xDE7958, the list at + 0x10): the subsystem reset clears the list (DONOR BFME2
	// 0x0022C9D2) and this load's blocks fill it again (RW 0x60095C -> RW 0x777F76). The world's list is only the parse's output: the game of this
	// map takes it (takeNoFlyZones, LiveGame::load), so two games never share a list and no pointer outlives its trigger list here. The trigger list
	// of the map being applied is the one the block parser looks names up in (RW 0x6825F6).
	const std::vector<TriggerArea> *const triggersBefore = m_s->m_mapTriggers;
	m_s->m_mapTriggers = mapTriggers;
	m_s->m_noFlyZones.clear();
	const size_t defsBefore = m_s->m_things->definitions().size();
	const size_t recordsBefore = m_s->m_recorder.records.size();
	ContextScope context(*this); // this world's stores AND audio validator for the whole parse; the previous live context returns on exit
	for (const char *file : { "map.ini", "solo.ini" }) // RW 0x627224, 0x627290
	{
		const std::string path = mapDir + "\\" + file;
		if (!m_fs.doesFileExist(path))
		{
			continue;
		}
		(file[0] == 'm' ? result.mapIniFound : result.soloIniFound) = true;
		INI ini(m_s->m_env);
		try
		{
			ini.load(path, INI_LOAD_CREATE_OVERRIDES);
		}
		catch (const INIException &e)
		{
			result.errors.push_back(path + ": " + e.what());
		}
		catch (const std::exception &e)
		{
			result.errors.push_back(path + ": " + e.what());
		}
	}
	const auto &defs = m_s->m_things->definitions();
	for (size_t i = defsBefore; i < defs.size(); ++i)
	{
		result.definitions.push_back(defs[i].kind + " " + defs[i].name);
	}
	result.blocksRecorded = m_s->m_recorder.records.size() - recordsBefore;
	m_s->m_mapTriggers = triggersBefore; // no map.ini of a later load looks names up in a map that is gone (every INI error above was caught)
	return result;
}

std::vector<std::string> RetailObjectWorld::acceptanceStops() const
{
	std::vector<std::string> out = state()->m_things->acceptanceStops();
	for (const std::string &line : state()->m_livingWorld->acceptanceStops())
	{
		out.push_back(line);
	}
	for (const std::string &u : state()->m_playerTemplates->unverified())
	{
		out.push_back(u);
	}
	for (const std::string &l : ProductionStops::lines())
	{
		out.push_back(l);
	}
	for (const std::string &l : CommandStore::acceptanceStops())
	{
		out.push_back(l);
	}
	for (const std::string &l : SpellStops::lines()) // SPELL-1
	{
		out.push_back(l);
	}
	for (const std::string &l : SpellBookPowers::stopLines()) // SPELL-2
	{
		out.push_back(l);
	}
	for (const std::string &l : HeroSystem::stopLines()) // HERO-1
	{
		out.push_back(l);
	}
	for (const std::string &l : SpecialAbilityModules::hero2StopLines()) // HERO-2
	{
		out.push_back(l);
	}
	for (const std::string &l : AISpecialPowerUpdate::stopLines()) // MOD-4, AIPOW-1
	{
		out.push_back(l);
	}
	for (const std::string &l : ActionManager::stopLines()) // AIPOW-1
	{
		out.push_back(l);
	}
	for (const std::string &l : Mod4Stops::lines()) // MOD-4
	{
		out.push_back(l);
	}
	for (const std::string &l : GeometryUpgrade::stopLines()) // MODCOMPAT-MOD1 (S-1423)
	{
		out.push_back(l);
	}
	for (const std::string &l : RebuildHoleBehavior::acceptanceStops()) // MODCOMPAT-MOD1
	{
		out.push_back(l);
	}
	for (const std::string &l : ThreatFinderUpdate::stopLines()) // PORT 17 (issue #73, S-7184)
	{
		out.push_back(l);
	}
	for (const std::string &l : PickupStuffUpdate::stopLines()) // MODCOMPAT-MOD1 (S-1422)
	{
		out.push_back(l);
	}
	for (const std::string &l : AutoPickUpUpdate::stopLines()) // MODCOMPAT-MOD1 (S-7160)
	{
		out.push_back(l);
	}
	for (const std::string &l : BoredUpdate::stopLines()) // MODCOMPAT-MOD1 (S-7161)
	{
		out.push_back(l);
	}
	for (const std::string &l : SpawnBehavior::stopLines()) // MOD-4
	{
		out.push_back(l);
	}
	for (const std::string &l : SlavedUpdate::stopLines()) // MOD-4
	{
		out.push_back(l);
	}
	// lane PLAY-4 r2 found it; lane MAPRESET-1: the owner's decision (2026-10-12) to depart from RotWK here
	out.push_back("[S-3808] deliberate departure from RotWK: every game starts from a freshly loaded world. A world a map.ini or a game changed "
				  "is discarded and loaded again (reload: the startup INI load, about 1 s warm) before the next map's map.ini and when its game ends; "
				  "one game per world may be live; game setup reads the load's PlayerTemplates. RotWK keeps a map's PlayerTemplate and skirmish AI "
				  "blocks (and the other stores' map additions) for the session: its PlayerTemplateStore and SkirmishAIManager resets are empty "
				  "(RW 0x63F3BF) and GameLogic::reset drops TheGlobalData's overrides alone (RW 0x62D3F7), so in retail a game after Helm's Deep or "
				  "Minas Tirith places the starting units at those maps' offsets and two peers whose sessions played different maps start with "
				  "different data. A retail session that played such a map before differs from this engine's game; not compared with retail");
	out.push_back("[S-116] map.ini / solo.ini: only the Object / ChildObject / ObjectReskin / CommandButton / CommandSet / ExperienceLevel / ModifierList blocks are applied (load type 2); every other block is consumed by a recording stub");
	for (const std::string &l : state()->m_experienceLevels.stopLines()) // XP-1
	{
		out.push_back(l);
	}
	return out;
}

std::vector<std::string> RetailObjectWorld::loadNotes() const
{
	std::vector<std::string> out = state()->m_upgrades.unknownSubUpgrades();
	const std::vector<std::string> &bases = state()->m_skirmishAI->missingLayouts();
	out.insert(out.end(), bases.begin(), bases.end());
	return out;
}
