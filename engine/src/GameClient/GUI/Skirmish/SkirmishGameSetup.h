// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
//
// The headless model of the Skirmish lobby: the slot logic of ZH SkirmishGameOptionsMenu.cpp (SkirmishGameOptionsMenuInit, handlePlayerSelection,
// handleColorSelection, handlePlayerTemplateSelection, handleTeamSelection, handleStartPositionSelection, startPressed, reallyDoStart), the combo
// contents of ZH GameNetwork/GUIUtil.cpp (PopulateColorComboBox, PopulatePlayerTemplateComboBox, PopulateTeamComboBox, the player type entries
// of SkirmishGameInfo) and the GameInfo / GameSlot methods they call (GameSlot::setState, GameInfo::setMap / setMapCRC / setMapSize /
// closeOpenSlots / getNumPlayers / startGame).  BFME1 SkirmishScreenState* (RefreshPlayerTypeCombo 0x00527220: Open / Closed / EasyAI /
// MediumAI / HardAI entries tagged with their SlotState) is the donor of the GUI side that AptSkirmish wires to this model.
//
// Nothing here knows about gadgets or Apt: the screen reads the entry lists, calls the setters and re-reads.

#pragma once

#include "Common/GameEdition.h"
#include "GameClient/GUI/GameTextSource.h"
#include "GameClient/GUI/Skirmish/SkirmishSetup.h"

#include <string>
#include <vector>

// One combo box entry: the text, its colour (0xAARRGGBB) and its item data.
struct SkirmishComboEntry
{
	std::u16string text;
	std::uint32_t color = 0xFFFFFFFFu; // the text colour, for an image entry the tint
	int itemData = 0;
	std::string image;                 // the mapped image of an ImageComboBox entry (empty: a text entry)
};

class SkirmishGameSetup
{
public:
	SkirmishGameSetup(const SkirmishSetupSource &source, const GameTextSource *text);

	// the mounted data's edition: the start check's rules (GameNetwork/NetworkEditionRules.h)
	void setEdition(GameEdition edition) { m_edition = edition; }

	// ZH SkirmishGameOptionsMenuInit: the game info is reset, slot 0 is the player (SLOT_PLAYER, `userName`, no colour / template chosen), slot 1
	// is an easy AI (honors.getWins() <= 5), every other slot closed (GameInfo::clearSlotList), the seed and the starting cash are set and
	// the map is `mapName` (empty: the first multiplayer map of the cache, ZH SkirmishPreferences::getPreferredMap's default).
	// False (and `error` set) when the cache has no such map.
	bool init(const std::u16string &userName, std::uint32_t seed, const std::string &mapName, std::string *error);

	// Lane UI-6: AptSkirmish::InitTheGame's kept game (RW 0x9288D0: SkirmishPreferences' record read at 0x9289AD, RW 0x821C29, skips the defaults): the
	// record's slots and rules (ParseSkirmishGameInfo, SkirmishGameRecord.h), a new seed (RW 0x928B71: setSeed(GetTickCount())), and the map the "Map"
	// entry names (setMap of getPreferredMap, RW 0x822451; empty: the record's) with the cache's CRC and size. The start positions are the record's (the
	// lobby's map change resets them, InitTheGame's setMap does not). False, the setup unchanged and `error` set when the map is not in the cache or slot 0
	// is not a human (INFERENCE S-3701: retail would keep a record with an unknown map, CRC and size 0)
	bool restoreSaved(const SkirmishGameInfo &saved, const std::string &preferredMap, std::uint32_t seed, std::string *error);

	const SkirmishGameInfo &info() const { return m_info; }
	const SkirmishSetupSource &source() const { return m_source; }
	const std::string &lastError() const { return m_error; }

	// getDefaultMap(TRUE): the map a lobby without a "Map" preference starts on (empty when the cache has no multiplayer map).
	std::string defaultMapName() const;

	// ---- the combo contents (GUIUtil.cpp Populate*) -----------------------------------------------------------------------------------------
	// SkirmishScreenState::refreshPlayerTypeCombo (BFME1 0x00527220): the local slot gets one blank entry, the others Open, Closed and (when
	// the map allows AI) EasyAI, MediumAI, HardAI, BrutalAI (RotWK 0x841xxx: four AI levels, item data 2..5).  The map allows AI when one of its player records has the flag at +0x11 (not in MapCache's
	// fields: every cached multiplayer map is taken to allow AI [S-178]).
	std::vector<SkirmishComboEntry> playerEntries(int slot) const;
	std::vector<SkirmishComboEntry> slotStateEntries() const; // Open, Closed and the computer players
	// OpenBFME (Commander v2): the AI that plays by a human's rules is one more entry when the environment has OPENBFME_COMMANDER (it builds and buys, but does not
	// fight yet), never in a network game: the online lobby's server does not know the state.
	// BFME1 is left out: it builds on plots only, and its data has no farm ground (S-5017)
	bool commanderOffered() const;
	// RotWK MpGameSetup faction population (0x844BD4, S-001 caveat): Random, then the store's templates in store order whose PlayableSide is true (+0x151)
	// and IsObserver false (+0x150), the text the template's DisplayName label (accessor 0x62772D), item data = the store index.  The read body does not
	// need a StartingBuilding, a "SIDE:" label or one entry per side; its mode / map / start and hero restrictions are not recovered [S-178].
	std::vector<SkirmishComboEntry> templateEntries() const;
	// RotWK colour population (0x8440C7): every configured colour is available; only in strategic mode (the flag at MpGameSetup+0x7C == 1, set here by
	// setStrategicMode) the AvailableInWotR = No colours are dropped.  Entries are image cells (BFME colour combos: AptRandomColor for random, AptWhiteBox
	// tinted with the colour); item data = colour index, -1 for random.  A colour another slot holds is not offered (ZH PopulateColorComboBox).
	std::vector<SkirmishComboEntry> colorEntries(int slot) const;
	// PopulateTeamComboBox: "Team:0" (item data -1) then "Team:1".. "Team:4" (item data 0..3), MAX_SLOTS / 2 of them.
	std::vector<SkirmishComboEntry> teamEntries() const;
	// lane OWNERFIX-2: the Handicap combo (RW 0x840B9D = BFME2 decomp MpGameSetupSlots.cpp AptMpGameSetup::rva0043E253, tier A): 0, -5 .. -95 formatted with
	// u"%d%%" (RW 0xC53FB8), item data the value, the text colour TheMultiplayerSettings->getColor(-1) (the random colour definition: white, as the colour
	// combo's random entry)
	std::vector<SkirmishComboEntry> handicapEntries() const;
	// MapMetaData::bfme_getBaseDisplayName / bfme_getDisplayName / getDescription / bfme_getDescriptionFirstLine (open-bfme-2 GUI/MapMetaData_*.cpp,
	// target RotWK 0x00300AEA / 0x00300C7E / 0x003009CD): the cache's displayName and description are game text labels ("$Map:Camera_Demo": the
	// `$` marks a label of the map's own map.str).  An unknown label falls back to the file name without ".map" (`$` labels) or to the label.
	std::u16string mapBaseDisplayName(const MapCacheEntry &map) const;
	std::u16string mapDisplayName(const MapCacheEntry &map, bool includePlayerCount) const; // " (n)" appended from two players
	std::u16string mapDescription(const MapCacheEntry &map) const;
	std::u16string mapDescriptionFirstLine(const MapCacheEntry &map) const;
	// the cache's entry of a map key (case-insensitive; null when the player does not have the map). Lane ONLINE-4: the online game list's lookup
	const MapCacheEntry *findMap(const std::string &mapName) const;
	// populateMapListboxNoReset (open-bfme-2 MapUtil.cpp:814): the multiplayer maps with a display name, by player count then display name
	// (case-insensitive).  Indexes into source().maps().
	std::vector<int> listedMaps() const;
	// PopulateStartingCashComboBox: one entry per choice, the text "GUI:StartingMoneyFormat" with the amount, item data = the amount.
	std::vector<SkirmishComboEntry> startingCashEntries() const;

	// ---- the handlers (SkirmishGameOptionsMenu.cpp handle*Selection) ----------------------------------------------------------------------
	// handlePlayerSelection: slot 0 and out of range are ignored; GameSlot::setState (name = the game text of the state).
	bool setSlotState(int slot, SlotState state, const std::u16string &title);
	// handleColorSelection: refused (false) when another slot has the colour.
	bool setSlotColor(int slot, int color);
	bool setSlotTemplate(int slot, int playerTemplate);
	bool setSlotTeam(int slot, int team);
	// lane OWNERFIX-2: RW 0x840485 (BFME2 decomp Rva0043E0C5.cpp, tier B same-shape) hands the combo's item data to the owner's MpOwnerSelectHandicap (vslot 5):
	// the slot's + 0x20. False for a slot out of range or a value the combo never offers
	bool setSlotHandicap(int slot, int handicap);
	bool setSlotPreorder(int slot, bool preorder);
	// lane CAH-1: the slot's Create-a-Hero from the lobby's Hero combo (BFME2 0x43DD34 stores the choice on the GameSlot; the record travels whole,
	// SkirmishGameSlot::setCreateAHero); null clears it. False + *error when the record does not fit the setup
	bool setSlotCreateAHero(int slot, const CreateAHeroHero *hero, std::string *error);
	// handleStartPositionSelection: refused when another slot has the position.
	bool setSlotStartPos(int slot, int position);
	void resetStartSpots(); ///< GameInfo::resetStartSpots (vslot + 0x3C; BFME2 RVA 0x3FF39E): no slot has a start position
	bool setStartingCash(int cash);
	// SkirmishMapSelectMenu OK: GameInfo::setMap + setMapCRC + setMapSize + the start positions reset.  False when the cache has no such map.
	bool setMap(const std::string &mapName);
	// GameInfo::adjustSlotsForMap (RW 0x80171A, BFME2 0x80052C), called when a LAN / online host makes its game or chooses another map (RW 0x847BC4,
	// 0x9AA3D3): in slot order every slot nobody has is opened while the map has more starts than slots in use, and closed after that. A player or a
	// computer in a slot stays, also one the new map has no start for. War of the Ring (+ 0x5C == 1): opened only up to two humans. A map the cache does not
	// have changes nothing. `maxPlayers` (OpenBFME): an online challenge room is its two players' own
	void adjustSlotsForMap(SkirmishGameInfo &info, int maxPlayers = MAX_SLOTS) const;
	void adjustSlotsForMap(int maxPlayers = MAX_SLOTS) { adjustSlotsForMap(m_info, maxPlayers); }
	// MpGameSetup+0x7C: strategic (War of the Ring) mode.  Filters the colours to AvailableInWotR; slots 6 and 7 are hidden by the screen.
	// lane RULES-1: a change of mode resets the rules to the new mode's defaults (AptSkirmish::InitTheGame RW 0x9288D0 takes the mode's defaults)
	void setStrategicMode(bool strategic);
	bool strategicMode() const { return m_strategic; }
	// WOTR2 milestone 8: the GameInfo's game mode (+ 0x5C: 1 in strategic mode) and scenario (+ 0x58, the LivingWorldCampaign's name; "" in open play), so a
	// LAN game's options carry them to every player
	void setWarScenario(const std::string &name)
	{
		m_info.gameMode = m_strategic ? 1 : 0;
		m_info.scenario = m_strategic ? name : std::string();
	}
	// lane WOTR-2: the War of the Ring scenario the start check reads (the setup's + 0x68 -> + 0x29C -> + 0x1C, a LivingWorldCampaign's Scenario record):
	// MaxPlayers (+ 0x10, RW 0x9758E3), MinPlayers (+ 0x14, RW 0x97597F) and DisabledFactions (+ 0x40, RW 0x9012D7 / 0x90182D). Cleared: no scenario
	// (retail's maximum is then 0: the start silently does not happen)
	struct StrategicScenario
	{
		int maxPlayers = 0;
		int minPlayers = 0;
		std::vector<std::string> disabledFactions; ///< PlayerTemplate names
	};
	void setStrategicScenario(const StrategicScenario &scenario)
	{
		m_scenario = scenario;
		m_haveScenario = true;
	}
	void clearStrategicScenario() { m_haveScenario = false; }
	// Slot 0's name (the profile name).
	void setPlayerName(const std::u16string &name);

	// ---- lane RULES-1: the Rules tab (AptMpGameRules, Common/MpGameRules.h) ----
	// the rule tables' mode: RULES_MODE_WOTR in strategic mode, else RULES_MODE_SKIRMISH
	int rulesMode() const { return m_strategic ? RULES_MODE_WOTR : RULES_MODE_SKIRMISH; }
	// a combo row's entries (AptMpGameRules::PopulateComboBoxes RW 0x986B1C): the choice label's text formatted with the value (UnicodeString::format,
	// one %d), the default choice followed by the text of "VALUE:Default"; item data = the value
	std::vector<SkirmishComboEntry> ruleComboEntries(const MpRuleCombo &combo) const;
	// the rule's display name (RW 0x960B14: the game text of its tag; "Invalid Rule" for a rule >= 10)
	std::u16string ruleName(int rule) const;
	// the host's change of one rule (AptMpGameRules message handler RW 0x986776 stores the gadget's value; the panel's ruleChanged RW 0x8421E0 copies the
	// block into the game). AllowCustomHeroes 0 also clears every slot's Create-a-Hero: RW 0x842A85 disables each hero combo and selects its first entry
	// ("-", no hero) through the hero handler. False for a rule >= 10
	bool setRule(int rule, int value);
	// AptMpGameRules::Reset (RW 0x98674C): the mode's defaults (RW 0x960A74); OpenBFME's Legendary Heroes goes back to Off with them
	void resetRules();
	// OpenBFME's Legendary Heroes factor (1 off .. 4); false for a factor the rule does not offer
	bool setLegendaryHeroes(int factor);
	// OpenBFME's Command Point Scaling rule (mode 0 only): false = Cap only (retail RW 0x6A7DE2), true = Base + Gained + Cap
	bool setScaleCommandPoints(bool scaleAll);
	// lane UBER-1: the simulation profile of the games this setup starts (the player's OpenBFME option; kept through init / reset)
	void setSimulationProfile(SimulationProfile profile)
	{
		m_simulationProfile = profile;
		m_info.simulationProfile = profile;
	}
	// lane CHEAT-1: OpenBFME's Cheat Mode (GameLogic/CheatMode.h): on puts the cheat seat on this setup's local slot (the host's: only the host's screen calls
	// it); off clears it. False in strategic mode (the rule is mode 0's) or when the local slot is not a human slot
	bool setCheatMode(bool on);
	// the Legendary Heroes combo's entries: Off, 2x, 3x, 4x (item data = the factor; Off carries the " *" default mark like a retail row)
	std::vector<SkirmishComboEntry> legendaryHeroesEntries() const;
	// the Command Point Scaling combo's entries: Cap only (Default), Base + Gained + Cap (item data = 0 / 1)
	std::vector<SkirmishComboEntry> scaleCommandPointsEntries() const;

	// ---- lane MP-2: the LAN game setup (AptLanLobby) ----
	// a network game: the local player is `localSlot` and every human slot is a player (its combo shows the name, never the slot states)
	void setNetwork(int localSlot)
	{
		m_network = true;
		m_localSlot = localSlot;
	}
	bool network() const { return m_network; }
	int localSlot() const { return m_localSlot; }
	// the network's setup replaces the model's (the host's options, LANAPI)
	void replaceInfo(const SkirmishGameInfo &info) { m_info = info; }
	// the slot's player combo shows the player's name (the local slot, or a human of a network game)
	bool slotShowsName(int slot) const { return slot == m_localSlot || (m_network && slot >= 0 && slot < MAX_SLOTS && m_info.slots[slot].isHuman()); }

	// ---- start (startPressed, reallyDoStart) -----------------------------------------------------------------------------------------------
	// lane GAMEMODES-1: RotWK's start check, AptMpGameSetup RW 0x8431B8 (BFME2 0x840BDF, decomp AptMpGameSetupRva00440BDF.cpp and
	// GUI/AptMpGameSetupRva00440BDF.cpp: recovered, not byte-matching; RotWK added LAN:TooFewPlayers and GUI:DisabledFaction). The owner's lines go out through
	// its vslot 0x44 with a kind (0 / 1 / 2); a refusal is RW 0x8406DB's (vslot 0x44 kind 1). In order:
	//   no map in the cache -> LAN:NoMapSelected; the map's player limits (RW 0x9758E3: MapCache + 0x20 clamped to 8 (RW 0xC53F2C); RW 0x97597F: 0 outside the
	//   War of the Ring) with no maximum -> refused silently; per slot: a human without the map (no transfer) -> GUI:PlayerNoMap (kind 2), a human not accepted,
	//   a non-observer human's clan tag (none here: counted missing); an occupied non-observer slot counts as a user (a human one also as a human), its team
	//   (-1: a random team), its start position (-1: none); then the (flags 0x10 or War of the Ring enemy) gate on humans <= 1 -> GUI:NeedHumanPlayers (kind 0),
	//   a missing map -> GUI:CouldNotTransferMap, users > maximum -> LAN:TooManyPlayers, users < minimum -> LAN:TooFewPlayers, GlobalData + 0xA44 (the
	//   command line's minimum players, RW 0x7BA380; 0) with no human -> GUI:NeedHumanPlayers, War of the Ring: GUI:DisabledFaction / GUI:NeedStartSpots,
	//   users < + 0xA44 -> GUI:NeedHumanPlayers, teams + random teams < + 0xA44 -> LAN:NeedMoreTeams, teams + random teams < 2 -> the War of the Ring
	//   enemy flag: GUI:NeedWOTREnemy, else GUI:SandboxMode (kind 0) and the game goes on as a SANDBOX; the clan game rule (rule 1 == 1): the clan errors;
	//   flags 0x20 with a human not accepted -> GUI:NotifiedStartIntent; the NAT check (the owner's vslot 0x5C: a skirmish / LAN owner is ready).
	struct StartCheck
	{
		bool ok = false;
		std::u16string refusal;              ///< the refusal's text (empty when ok, or for the silent refusal of a map without players)
		std::string refusalLabel;            ///< its game text label
		struct Line
		{
			std::u16string text;
			int kind = 0; ///< the owner's vslot 0x44 kind: 0 a local line, 1 the refusal (RW 0x8406DB), 2 a line to every player
		};
		std::vector<Line> lines; ///< every vslot 0x44 call in order: GUI:PlayerNoMap (2), GUI:SandboxMode (0), the refusal's (1 and / or 2, or 0)
		bool sandbox = false;                ///< GUI:SandboxMode was shown: one team (GameInfo::isSandbox decides in the game)
		int numHumans = 0;                   ///< + 0x3A8 for the countdown
		std::vector<std::string> stops;      ///< "[S-3610] ..." when the check met what it does not port
	};
	// `flags` is the setup's + 0x3A4 (0x10 needs two humans, 0x20 notifies the start intent, 0x100 the War of the Ring needs an enemy: none of them in a
	// skirmish); `willTransfer` RW 0x702617 (the map can be sent to a player without it)
	StartCheck checkStart(int flags = 0, bool willTransfer = false) const;
	// the skirmish lobby's form: true when the game may start; otherwise false and `title` / `text` hold the message box of the skirmish owner's vslot 0x44
	// (RW 0x928482: only kind 1 shows, MessageBoxOk(L"", text) RW 0x84ED5D: an empty title); `text` is empty for a refusal without a kind 1 line
	bool validateStart(std::u16string &title, std::u16string &text) const;
	// reallyDoStart: GameInfo::startGame -> closeOpenSlots; the message ZH appends (MSG_NEW_GAME).
	NewGameMessage makeNewGameMessage();

	// The text of a slot state (GameSlot::setState): GUI:Open, GUI:Closed, GUI:EasyAI, GUI:MediumAI, GUI:HardAI, GUI:BrutalAI.
	std::u16string stateText(SlotState state) const;
	// The faction a template index names (null for random / observer / out of range).
	const SkirmishFaction *faction(int playerTemplate) const;

private:
	void setSlotStateInternal(SkirmishGameSlot &slot, SlotState state, const std::u16string &name);
	std::u16string label(const std::string &label) const { return fetchOrMissing(m_text, label); }

	const SkirmishSetupSource &m_source;
	const GameTextSource *m_text;
	SkirmishGameInfo m_info;
	SimulationProfile m_simulationProfile = SimulationProfile::Faithful; ///< lane UBER-1
	std::string m_error;
	bool m_strategic = false;
	StrategicScenario m_scenario; // lane WOTR-2
	bool m_haveScenario = false;
	GameEdition m_edition = GameEdition::RotWK201;
	bool m_network = false; // lane MP-2
	int m_localSlot = 0;
};
