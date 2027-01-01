// OpenBFME. GPL-3.0.
//
// InGameHud (lane HUD-1): the in-game interface of one live game and its local player, as ONE component the live game installs (lane START-1 owns the game scene and
// the start flow; this class is what it creates after the loading screen). It owns
//   * the input stack (HudInput: raw input -> translators -> lockstep command list),
//   * the control bar model (ControlBar: the selection's CommandSet, the button states, the production queue, money and command points),
//   * the Palantir (Palantir.apt in a WindowManager: AptPalantir with its callbacks, the command button frames, the text records and the render components),
//   * the radar (Radar: the map picture, the object blips, the view box, clicking it),
// and exposes what the device layer needs: raw input entry points in window pixels, update(seconds), the Apt player to draw, and the list of native draws (the
// clips of the movie whose content the engine renders: the radar, the command button images, timer overlays, the portrait).
//
// THE LOCKSTEP RULE: nothing in here changes the simulation. Every player action ends as a GameMessage appended to the CommandList of the live game
// (GameLogicDispatch); the HUD reads the logic (selection, production queue, money) and the client views.

#pragma once

#include "GameClient/GUI/AptScreens/AptPalantir.h"
#include "GameLogic/ScriptEngine/ScriptEngine.h"
#include "GameClient/GUI/AptScreens/AptSpellStore.h"
#include "GameClient/SpellBookUI.h"
#include "GameClient/GUI/Shell/Shell.h"
#include "GameClient/GUI/ShellEnvironment.h"
#include "GameClient/GUI/ShellServices.h"
#include "GameClient/GUI/WindowManager.h"
#include "GameClient/ControlBar.h"
#include "GameClient/ControlBarRadialMenu.h"
#include "GameClient/CommandButtonHelp.h"
#include "GameClient/InGameHelpBox.h"
#include "GameClient/GUI/GameWindowManager.h"
#include "GameClient/GUI/Image.h"
#include "GameClient/DrawGroupInfo.h"
#include "GameClient/DrawableIconUI.h"
#include "GameClient/HudInput.h"
#include "GameClient/HeroNotices.h"
#include "GameClient/InGameHeroSelect.h"
#include "GameClient/InGameChat.h"
#include "GameClient/InGameUIMessages.h"
#include "GameClient/SelectionDecals.h"
#include "GameClient/Radar.h"
#include "GameClient/RadiusCursor.h"
#include "GameClient/TerrainResourceFeedback.h"
#include "GameClient/FloatingText.h"
#include "GameClient/UnitVoiceResponse.h"
#include "GameLogic/Object/RetailObjectWorld.h"
#include "GameLogic/GameLogicDispatch.h"
#include "Libraries/Source/Apt/AptLoad.h"

#include <map>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

class ArchiveFileSystem;
class GameTextSource;
class LiveGame;
class Player;
class RetailObjectWorld;

class InGameHud : public ScriptLocalView
{
public:
	struct Config
	{
		LiveGame &game;
		RetailObjectWorld &world;      ///< the retail templates and the command store
		ArchiveFileSystem &fs;
		ShellServices &services;       ///< sounds, cursor tooltip (the device implements them)
		TacticalView &view;
		MouseSettings mouse;
		const MetaMap &metaMap;
		GameTextSource *gameText = nullptr;
		// The shell-hosted form (lane START-1's game scene): the window manager and shell that already run the game's movies, with Palantir.apt pushed through the screen factory
		// table (AptScreenFactories: "Palantir.apt" -> AptPalantir). The HUD then finds that screen instead of making its own, and the owner steps the window manager.
		WindowManager *windows = nullptr;
		Shell *shell = nullptr;
		std::function<int()> endGameTimer; ///< RW 0x80786B; the host owns EndGameController, absent before a game starts.
	};
	explicit InGameHud(Config config);
	// the retail world's context (its command store, locomotor / weapon stores, audio validator) for a scope: every entry point below holds one, because the control bar and the
	// translators read the process-wide stores (TheCommandStore in BuildAssistant::canMakeUnit) and other live worlds may be the top owner; a caller that reaches into
	// controlBar() / input() directly holds its own (lane BUILD-1: the order-dependent failure of the Palantir press test)
	// SMOOTH-1 (S-810): every entry point is also where the HUD takes the live game: it waits until the logic worker finished its frame (LiveGame::waitIdle)
	// lane RENDERWAIT-1: `file` / `line` name the caller in LiveGame's wait log (filled in by the compiler)
	std::unique_ptr<RetailObjectWorld::ContextScope> enterContext(const char *file = __builtin_FILE(), int line = __builtin_LINE());
	~InGameHud();
	InGameHud(const InGameHud &) = delete;
	InGameHud &operator=(const InGameHud &) = delete;

	// Loads the HUD's resources and Palantir.apt; false + *error when something fails (no silent default).
	bool boot(std::string *error);

	// seconds of render time: the Apt player steps, the control bar and the radar refresh
	void update(double seconds);

	// the window size in pixels the stage (1024 x 768) is stretched to
	void setWindowSize(int width, int height);
	void updateRadarEvents(); ///< lane RADAR-1
	int windowWidth() const { return m_windowW; } ///< lane RADAR-1: TheDisplay's width (the view box band, RW 0x503CDA)
	int windowHeight() const { return m_windowH; } ///< lane OWNERFIX-2: the placement text's clamp (updateStringPos)

	// ---- raw input in window pixels; the HUD decides whether the pointer is over its own movie (then the movie gets the event) or over the world ----
	void mouseMove(int x, int y, int keyState = 0);
	void mouseButton(HudInput::Button button, bool down, int x, int y, int keyState, int timeMs, bool doubleClick = false);
	// the wheel at a window pixel: over the Palantir it belongs to the movie, over the world it zooms the tactical camera (the LookAt translator)
	void mouseWheel(int delta, int x, int y);
	void key(int keyCode, int keyState, char32_t character = 0); // lane INPUT-1: the layout's character (the command button hotkeys)
	// true when the pointer is over the Palantir (a button of the movie, the radar or the frame): the world does not get that click
	bool isOverGui(int x, int y);
	// lane OPTS-6: a shell screen covers the whole stage over the game (Options.apt: WindowManager::capturesMouse): the world's decorations (health bars,
	// veterancy marks, floating texts, the drag box) are not drawn over it (the owner, 2026-10-15: health bars on top of the settings panel)
	bool menuCoversStage() const { return m_booted && m_wm && m_wm->capturesMouse(); }
	// lane OPTS-6 (not retail): a menu is the input's top over the game (the quit menu and what it opens, Options, the tribute screen): the pointer reaches the
	// menus' movies and gadgets only, never the world (no selection, order, drag, edge scroll, radar click or wheel zoom behind it); entering it cancels what
	// the world held (HudInput::cancelHeld), the host releases the buttons it saw down first
	void setModal(bool modal);
	bool modal() const { return m_modal; }
	// the radar picture's square in window pixels (the largest square inside the movie's RenderRadar clip, centred); false before the movie shows it
	bool radarSquare(float out[4]);
	void setBroadcastClean(bool clean) { m_broadcastClean = clean; }
	// a click at a window pixel inside the radar square: the left button moves the view there, the right button orders the selection to that ground point (MSG_DO_MOVETO) when it is
	// controllable. True when the click was the radar's.
	bool radarClick(HudInput::Button button, int x, int y, int timeMs);
	// the ping wheel (not retail): whether window point (x, y) is on the radar, and the map point radarClick's mapping gives it (`hasPoint` false while the
	// radar shows nothing: radarClick's own gates). No click, no camera move: a read
	bool radarPoint(int x, int y, bool &hasPoint, float &wx, float &wy);

	WindowManager &windows() { return *m_wm; }
	Apt &apt() { return m_wm->apt(); }
	AptPalantir *palantir() { return m_palantirRef; }
	HudInput &input() { return *m_input; }
	ControlBar &controlBar() { return *m_bar; }
	std::uint32_t rallyPointDrawableId() const { return m_rallyPointDrawable; }
	Radar &radar() { return *m_radar; }
	// the gate of the radar's picture, view box and clicks (RW 0x44FE0B, 0x803CF2): the local player has a radar (RadarUpgrade), or Radar::drawn's forced state
	bool radarDrawn() const;
	// AUDIO-2: the unit voices of the local player's selection and commands (through the installed audio manager and Eva)
	UnitVoiceResponse &voice() { return *m_voice; }
	// ---- lane CHAT-1: the InGameUI message lines (GameClient/InGameUIMessages.h) and the chat window's model (GameClient/InGameChat.h) ----
	InGameUIMessages &messageLines() { return m_messageLines; }
	const InGameUIMessages &messageLines() const { return m_messageLines; }
	InGameChat &chat() { return m_chat; }
	GameTextSource *gameText() const { return m_config.gameText; } ///< lane CHAT-1: the chat's labels (APT:TeamChat ...)
	// InGameUI::message / messageColor at the logic frame the HUD saw last (`rgb` 0x00RRGGBB, null: the alternating colours)
	void addMessageText(const std::u16string &text, const std::uint32_t *rgb) { m_messageLines.addMessageText(text, rgb, m_messageFrame); }
	// CHAT_ALLIES (false) / CHAT_EVERYONE (true) presses since the last call, for the host's chat window
	std::vector<bool> takeChatRequests() { return m_input->ui().takeChatRequests(); }
	// the GUI labels (InGameUI::message) shown so far as message lines, and the labels the game text did not have
	unsigned long long guiMessagesShown() const { return m_guiMessagesShown; }
	// lane CHAT-1: the multiplayer beacons this client presented (GameLogic::beaconNotices): placed / refused notices handled, beacons hidden here, pulses
	struct BeaconStats
	{
		unsigned long long placed = 0, tooMany = 0, failed = 0, hidden = 0, pulses = 0;
	};
	const BeaconStats &beaconStats() const { return m_beaconStats; }
	const std::set<ObjectID> &beacons() const { return m_beaconObjects; }
	const std::vector<std::string> &missingMessageLabels() const { return m_missingMessageLabels; }
	const std::vector<std::string> &errors() const { return m_errors; }
	std::vector<HeroNotice> takeHeroNotices() { return std::exchange(m_heroNotices, {}); } ///< since the last call, for the notification box
	std::vector<std::string> stops() const;

	// ---- lane OWNERFIX-1: the map scripts' DISABLE_INPUT / ENABLE_INPUT (the in-game cutscenes): InGameUI::applyScriptInput ----
	void scriptInput(bool enable);
	// lane CAMPUI-1: the objectives screen is up (the Palantir's flag stops flashing, RW 0x6D7647), and a script's FLASH_*_BUTTON(seconds) (RW 0x6D455F)
	void setObjectivesScreenOpen(bool open) { m_objectivesScreenOpen = open; }
	// lane BFME2CAMP1: the script engine's client view (ScriptLocalView; registered with the game while the HUD lives): the attached camera's scroll total
	// (TacticalCamera::scrollDistance, W3DView + 0x24F4) and the objectives screen above
	float cameraScrollDistance() const override;
	bool objectivesScreenOpen() const override { return m_objectivesScreenOpen; }
	void flashPalantirButton(int slot, int seconds);
	bool palantirObjectivesFlashing() const;
	bool scriptMouseHidden() const { return m_input->ui().scriptMouseHidden(); } ///< DISABLE_INPUT's Mouse::setVisibility(false): the device shows no pointer

	// ---- lane SPELL-2: the spell book (the Palantir's InGameSpellBook and the SpellStore.apt screen) ----
	// the cast bar's press (the movie's OnAptInGameSpellBookButtonPressed, by command set slot): a no-target power casts, a NEED_TARGET_POS one starts the
	// targeting (the next left click on the ground casts there, a right click cancels)
	bool pressSpell(int buttonIndex);
	const InGameSpellBookModel &spellBar() const { return m_spellBar; }
	// the store (AptPalantir::OnBttnSpellStore): SpellStore.apt in a window slot over the Palantir, bound to the local player; closing sends the purchases
	bool openSpellStore(std::string *error = nullptr);
	void closeSpellStore();
	void cancelSpellStore();
	AptSpellStore *spellStore() { return m_store.get(); }
	const PlayerMessageLog &playerMessages() const { return m_playerMessages; }
	// lane CHEAT-1: a line of text (not a game text label) in the message log, as InGameUI::message's handler adds one: the Cheat Mode announcements
	void addPlayerMessageText(const std::u16string &text);
	// lane SPELL-4: the aiming marker of a spell book or selected-unit ground power waiting for its target (GameClient/RadiusCursor.h), updated each update(); the device draws it
	const RadiusCursor &radiusCursor() const { return m_radiusCursor; }
	const RadiusCursorTemplates &radiusCursorTemplates() const { return m_radiusTemplates; }
	// lane OWNERFIX-2: the resource claim feedback (GameClient/TerrainResourceFeedback.h): the placement's claimable percentage and decal, the selected
	// resource building's claim decals and outlines
	const TerrainResourceFeedback &resourceFeedback() const { return m_resourceFeedback; }
	// lane UI-4: the selection markers of this frame (SelectionDecals.h); the device gives GameData's settings and draws them
	void setSelectionDecalSettings(const SelectionDecalSettings &s) { m_decalSettings = s; }
	const std::vector<SelectionDecal> &selectionDecals() const { return m_selectionDecals; }
	const std::vector<SelectionDecal> &tornadoDecals() const { return m_tornadoDecals; } ///< W3DTornadoDraw.h
	unsigned long long selectionDecalsVersion() const { return m_decalVersion; } ///< lane SELPERF-1: changes whenever the list or a decal in it changes
	const SelectionDecalSettings &selectionDecalSettings() const { return m_decalSettings; }
	// lane UI-4: the Palantir's hero bar (InGameHeroSelect.h)
	InGameHeroSelect *heroSelect() { return m_heroSelect.get(); }
	// lane SELPERF-1: the wall time of update()'s parts in its last full run (milliseconds; the frame-cost report of tests/selperf and --perf)
	struct UpdateParts
	{
		double input = 0, bar = 0, windows = 0, palantir = 0, heroes = 0, icons = 0, decals = 0, radar = 0;
	};
	const UpdateParts &updateParts() const { return m_updateParts; }
	// lane HUD-5: the drawable decorations (health bars, construction text, veterancy marks, GameClient/DrawableIconUI.h): the device gives the settings (GameData,
	// Options.ini, its mapped images, the camera's zoom) and draws the ops of the last update under the Palantir
	void setIconUISettings(const IconUISettings &s) { m_iconSettings = s; }
	const IconUISettings &iconSettings() const { return m_iconSettings; }
	const std::vector<IconUIOp> &iconOps() const { return m_iconOps; }
	const FloatingTextList &floatingText() const { return m_floatingText; }
	// lane PLAY-3: the drag selection box of this render frame (W3DInGameUI::drawSelectionRegion, RW 0x48ECF4): an OPEN_RECT over the region the
	// SelectionTranslator's drag holds (InGameUI's area select hint), drawn while the drag lasts; false when there is none. Computed from the client
	// state on every call (no logic frame needed: the box follows the pointer even while the logic worker runs)
	bool selectionRegionOp(IconUIOp &out) const { return selectionRegionOp(m_input->ui(), out); }
	static bool selectionRegionOp(const InGameUI &ui, IconUIOp &out);
	const DrawableIconUI &iconUI() const { return m_iconUI; }
	// lane PLAY-1: the Palantir's powers button presses (OnBttnSpellStore) and why the last one opened no store ("" when it did); never silent
	unsigned spellStoreRequests() const { return m_storeRequests; }
	const std::string &spellStoreError() const { return m_storeError; }
	// the native image of a RenderImage clip of the store ("" none), for the device's draw hook
	std::string storeImageForClip(const std::string &clipPath) const { return m_store ? m_store->imageForClip(clipPath) : std::string(); }
	// SMOOTH-1: render frames whose update was skipped because the logic worker was busy
	unsigned long long skippedUpdates() const { return m_skippedUpdates; }
	unsigned long long deferredPresses() const { return m_deferredPressCount; } ///< RENDERWAIT-1: movie presses that waited for a held update

	// ---- lane HUD-6 (InGameHudHud6.cpp): the radial command bubbles, the help box ----
	ControlBarRadialMenu &radialMenu() { return m_radial; }
	InGameHelpBox &helpBox() { return m_helpBox; }
	const HelpBoxSettings &helpBoxSettings() const { return m_helpSettings; }
	// the device's mapped images (the overlays' and icons' sizes) and font metrics (the help's text); without metrics the help measures with the
	// headless stand-in (S-176)
	void setMappedImages(const MappedImageCollection *images) { m_hud6Images = images; m_input->context().images = images; }
	void setFontMetrics(FontMetricsSource *metrics) { m_hud6Metrics = metrics; }
	// the device draws the help box's content clip (its `_type` is helpBox().renderName()) at (x, y, w, h) window pixels: RW 0x92E2AC
	void helpBoxRender(float x, float y, float w, float h, std::vector<HelpDrawOp> &out);
	int tooltipDelayMs() const { return m_tooltipDelayMs; }
	// lane HOVER-2: the mouse-over tool tip of this frame (MouseoverTooltip.h; "" none), also handed to the window manager's world tool tip
	const UnicodeString &mouseoverTooltip() const { return m_mouseoverTooltip; }
	// lane DEVPORT-8 (FALSEDEF-1): ControlBar.wnd:WinUAttack, the window of the control bar's under-attack blink (ControlBar::AttackFlash; RW 0x71E1E7 keeps
	// it at ControlBar + 0x2A0), read from window\controlbar.wnd at boot: its SCREENRECT, STATUS and the first image of its enabled / disabled draw data
	// ("NoImage" = none, as the WND loader reads it). Its look is the default draw's image branch (W3DGameWinDefaultDraw, ZH): the enabled or the
	// disabled image at the rect; RotWK's file (BFME2's window.big) gives NoImage in both, so the blink draws nothing there
	struct AttackWindow
	{
		bool present = false;      ///< the file has the window
		bool imageStatus = false;  ///< STATUS has IMAGE (the default draw's image branch)
		bool enabledStatus = false; ///< STATUS has ENABLED (the blink's start state)
		bool hidden = false;       ///< STATUS has HIDDEN
		int x0 = 0, y0 = 0, x1 = 0, y1 = 0; ///< SCREENRECT in its CREATIONRESOLUTION
		int resX = 800, resY = 600;
		std::string enabledImage, disabledImage;
	};
	const AttackWindow &attackWindow() const { return m_attackWindow; }
	// the image the window shows now ("" nothing): the default draw's image branch for the blink's enabled state; and its rect in window pixels
	std::string attackWindowImage() const;
	bool attackWindowRect(int width, int height, int &x, int &y, int &w, int &h) const;
	unsigned long long attackFlashRequests() const { return m_attackFlashRequests; }

private:
	bool m_objectivesScreenOpen = false; // lane CAMPUI-1
	void bootHud6();
	void updateHud6(ObjectID context, const std::string &faction, double seconds);
	bool hud6OverGui(int x, int y) const;
	bool aptButtonAt(int x, int y); // lane INTEG-6: an Apt button (the window manager's) under the pointer
	void hud6MouseMove(int x, int y);
	bool hud6MouseButton(HudInput::Button button, bool down, int x, int y);
	void hud6Stops(std::vector<std::string> &out) const;
	bool hoveredAptButton(InGameHelpBox::Provider &p, ControlBarButton &b);
	// lane HOVER-1: the spell book's slots (RW 0x930DC4), the hero bar's buttons (RW 0x92BF34 / 0x92C265) and the Palantir's portrait (RW 0x93099D) under
	// the pointer; `unit` is a portrait's object; `context` the control bar's object (the portrait's)
	bool hoveredHelpButton(InGameHelpBox::Provider &p, ControlBarButton &b, ObjectID &unit, ObjectID context);
	ControlBarRadialMenu m_radial;
	InGameHelpBox m_helpBox;
	HelpBoxSettings m_helpSettings;
	const MappedImageCollection *m_hud6Images = nullptr;
	FontMetricsSource *m_hud6Metrics = nullptr;
	DefaultFontMetrics m_hud6DefaultMetrics;
	std::uint32_t m_hud6ClockMs = 0;
	int m_tooltipDelayMs = 0;
	AttackWindow m_attackWindow;
	unsigned long long m_attackFlashRequests = 0;
	std::vector<std::string> m_hud6Errors;
	unsigned long long m_skippedUpdates = 0;
	// lane RENDERWAIT-1: movie presses that came while the logic was not held (replayed in order by the next update that holds it)
	std::vector<std::function<void()>> m_deferredPresses;
	unsigned long long m_deferredPressCount = 0;
	void whenHeld(std::function<void()> f);
	Config m_config;
	void updateRallyPoint();
	std::uint32_t m_rallyPointDrawable = 0;
	ObjectID m_rallyPointSource = INVALID_ID;
	float m_downwindAngle = 0.0f;
	bool m_haveDownwindAngle = false;
	bool m_rallyPointConstruction = false;
	AptArchiveFileSource m_source;
	ShellEnvironment m_environment;
	AptScreenFactoryTable m_factories;
	std::unique_ptr<WindowManager> m_ownedWindows;
	std::unique_ptr<Shell> m_ownedShell;
	WindowManager *m_wm = nullptr;
	Shell *m_shellRef = nullptr;
	std::unique_ptr<AptPalantir> m_ownedPalantir;
	AptPalantir *m_palantirRef = nullptr;
	std::unique_ptr<HudInput> m_input;
	std::unique_ptr<ControlBar> m_bar;
	std::unique_ptr<Radar> m_radar;
	unsigned m_clientFrames = 0; ///< lane HUD-4
	AudioApiVoiceSink m_voiceSink;
	std::unique_ptr<UnitVoiceResponse> m_voice;
	std::vector<std::string> m_errors;
	HeroNoticeSettings m_heroNoticeSettings;
	std::vector<HeroNotice> m_heroNotices;
	// lane CHAT-1
	InGameUIMessages m_messageLines;
	InGameChat m_chat;
	std::uint32_t m_messageFrame = 0;
	std::size_t m_messageLabelsSeen = 0; ///< lane CHAT-1: InGameUI::messages() shown so far
	unsigned long long m_guiMessagesShown = 0;
	std::vector<std::string> m_missingMessageLabels;
	std::uint32_t m_beaconNoticeSeen = 0;
	std::uint32_t m_upgradeCompleteNoticeSeen = 0;
	std::set<ObjectID> m_beaconObjects;    ///< the beacons the notices made (live ones; pruned when gone)
	std::uint32_t m_beaconPulseFrame = 0xFFFFFFFFu;
	BeaconStats m_beaconStats;
	void presentBeacons();              ///< lane CHAT-1: the notices and the pulses (logic held)
	void presentUpgradeComplete();      ///< RW 0x8A2080 .. 0x8A223B: the local player's completed upgrade feedback
	void showMessageLabel(const std::string &label, const std::u16string *argument);

	InGameSpellBookModel m_spellBar;          // lane SPELL-2
	std::unique_ptr<AptSpellStore> m_store;   // lane SPELL-2
	std::unique_ptr<InGameHeroSelect> m_heroSelect; // lane UI-4: the Palantir's hero bar
	unsigned m_heroTrackFrame = ~0u;               // lane UI-4: the logic frame the hero bar's object list was taken at
	unsigned m_heroTrackLoads = 0;                 // LiveGame::snapshotLoads() then
	bool m_heroHotkeysSelectAll = false;           // lane UI-4: the select-all key is registered
	std::set<std::string> m_heroCommands;          // lane UI-4: the hero bar command prefixes registered
	SelectionDecalSettings m_decalSettings;        // lane UI-4
	std::vector<SelectionDecal> m_selectionDecals; // lane UI-4
	std::vector<SelectionDecal> m_tornadoDecals;
	UpdateParts m_updateParts;                     // lane SELPERF-1
	// lane SELPERF-1: what m_selectionDecals was built for (rebuilt when any changes, else refreshed)
	unsigned m_decalLogicFrame = ~0u;
	unsigned m_radarLogicFrame = ~0u; ///< the logic frame noteAttacks / noteLogicEvents last read (their state moves once per logic frame)
	std::uint32_t m_radarLogicWrites = 0; ///< GameLogic::radarLogicWrites() at that read; a later write in the same logic frame reads again
	const Player *m_radarLocalPlayer = nullptr; ///< the local player at that read (noteAttacks keeps only that player's attacks)
	std::vector<ObjectID> m_decalSelection;
	SelectionDecalSettings m_decalBuiltSettings;
	const GameLogic *m_decalLogic = nullptr;
	unsigned long long m_decalBuilds = 0;
	unsigned long long m_decalVersion = 0;
	void markRaisedSelectionDecals(); // lane SELWALL-1
	unsigned m_decalClientFrame = ~0u;              // the client frame the markers were last refreshed in
	DrawableIconUI m_iconUI;                  // lane HUD-5
	IconUISettings m_iconSettings;
	DrawGroupInfo m_groupInfo;                // drawgroupinfo.ini (S-1950)
	bool m_haveGroupInfo = false;
	std::vector<IconUIOp> m_iconOps;
	// the money texts of the paying buildings (GameClient/FloatingText.h), fed from the economy's income log
	void updateFloatingText(const TacticalView &view, bool shroudDrawn);
	FloatingTextList m_floatingText;
	unsigned long long m_incomeSeen = 0;
	const GameLogic *m_incomeLogic = nullptr;
	std::map<std::string, float> m_floatingTextHeights; ///< a template's geometry top (TerrainResourceBehavior's text height), once per template
	std::vector<std::string> m_floatingTextErrors;      ///< settings that did not load, geometry rows that do not parse: reported as [S-283]
	unsigned m_spellToggleSeen = 0;           // lane INPUT-1: the SPELL_STORE metas done
	unsigned m_diplomacySeen = 0;             // lane INPUT-1: the DIPLOMACY metas done
	unsigned m_hotkeyVersion = ~0u;           // lane INPUT-1: the control bar version the hotkeys were registered for
	void registerHotkeys();
	unsigned m_storeRequests = 0;             // lane PLAY-1
	std::string m_storeError;
	void syncSpellBook();
	// lane SPELL-4: InGameUI's radius cursor for spell-book and selected-unit targeting (RW 0x6A3B77 -> RW 0x6A077A, RadiusDecal::update RW 0x732926)
	void updateRadiusCursor();
	void updateResourceFeedback(); // lane OWNERFIX-2
	// lane HOVER-2: InGameUI::createMouseoverHint's tool tip (RW 0x69F637, MouseoverTooltip.h) for the object under the pointer
	void updateMouseoverTooltip();
	UnicodeString m_mouseoverTooltip;
	bool m_debugAI = false, m_haveDebugAI = false; ///< GameData DebugAI (GlobalData + 0x9B8)
	std::set<std::string> m_mouseoverUnported;    ///< what the tool tips met that is not ported (S-7187), once each
	TerrainResourceFeedback m_resourceFeedback;
	PlayerMessageLog m_playerMessages;
	unsigned m_messageClientFrame = 0;
	RadiusCursorTemplates m_radiusTemplates;
	RadiusCursor m_radiusCursor;
	int m_pointerX = 0, m_pointerY = 0;
	bool m_pointerSeen = false;
	bool m_modal = false; // lane OPTS-6
	bool m_targetingCursor = false; ///< power targeting set the pointer (it is given back at its end)
	// Presentation-only cache for updateRadiusCursor() so stationary frames between 5 Hz ticks skip
	// ray-marching screenToTerrain() and ActionManager::canDoSpecialPowerAtLocation() partition queries.
	struct RadiusPickCache
	{
		bool valid = false;
		bool hit = false;
		bool spell = false;
		bool spellReady = false;
		const GameLogic *logic = nullptr;
		ObjectID source = INVALID_ID;
		const SpecialPowerTemplate *power = nullptr;
		unsigned options = 0;
		unsigned frame = 0;
		int pointerX = 0, pointerY = 0;
		Coord3D rayOrigin{}, rayDir{};
		Coord3D at{};
		InGameSpellBookModel::Target verdict = InGameSpellBookModel::Target::INVALID;
	};
	RadiusPickCache m_radiusPickCache;
	void send(const std::vector<GameMessage> &msgs);
	int m_windowW = 1024, m_windowH = 768;
	bool m_booted = false;
	int m_keyState = 0;
	bool m_broadcastClean = false;
	bool m_rightPosted = false;                    // lane AUTOCAST-1: a right press went into the Apt (its release follows it)
	bool commandContentAt(int x, int y);           // lane AUTOCAST-1: a Palantir command button content is under the window point
	std::uint64_t m_radarClipEpoch = 0;
	bool m_radarClipCached = false;
	bool m_radarClipFound = false;
	AptMatrix m_radarClipMatrix;
	float m_radarClipBounds[4] = {};
};
