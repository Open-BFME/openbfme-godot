// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
//
// ControlBar (ZH Include/GameClient/ControlBar.h, Source/GameClient/GUI/ControlBar/ControlBar.cpp, ControlBarCommand.cpp getCommandAvailability / populateCommand,
// ControlBarCommandProcessing.cpp processCommandUI; B1 the same files), lane HUD-1: the UI model of the selection's commands. It reads the local player's selection, finds the
// object's CommandSet, evaluates each command button (hidden / enabled / restricted / can't afford) and the production queue, and turns a pressed button into the messages
// of the lockstep command stream or into a GUI command mode waiting for a target (InGameUI::setGUICommand). It draws nothing: AptPalantir shows it, tests read it.
//
// TARGET FACTS (RotWK game.dat, caveat S-001; spec production.md): a CommandSet is the object's override name, else its template's CommandSet field (RW 0x69156B, Object::
// getCommandSetName); the set holds 33 slots and InitialVisible (RW 0x7205B9, ControlBarCommands.h); PUSH_VISIBLE_COMMAND_RANGE / POP_VISIBLE_COMMAND_RANGE buttons carry
// CommandRangeStart / CommandRangeCount (RW +0x22C / +0x230); a UNIT_BUILD press queues through MSG_QUEUE_UNIT_CREATE with the RotWK argument layout (GameLogicDispatch.h);
// BuildAssistant::canMakeUnit (RW 0x793ECB) answers the build conditions.
// TARGET FACTS (lane HUD-4, the placement; caveat S-001): the control bar has 33 command windows (ControlBar + 0xDC, made by RW 0x71E1E7); populate (RW 0x943D6F)
// gives window i the button of slot rangeStart + i for i < rangeCount (the range stack at ControlBar + 0x2B0; empty: (0, InitialVisible) is pushed, RW 0x97D718).
// The Palantir arc (PalantirCommandUI update RW 0x930035 / 0x92FF5C) shows windows 0 .. 5, each only when its button is InPalantir (CommandButton + 0x102); the
// side command bar (RW 0x92F082) walks all 33 windows in order and packs the buttons whose Radial (+ 0x101) is set into its frames (at most 15; the movie has 12).
// A button can show in both (the Forge Works' build buttons) or in neither (a horde's Attack-Move / Stop at slots 13 / 14: retail reaches them by hotkey).
// INFERENCE (stop S-289): the windows a hidden or unavailable button leaves are not re-packed in the arc (the window stays empty).
// NOT PORTED (stop S-290): the availability rules that need ports of other lanes (special power ready / cooldown, science purchase, castle and gate commands, weapon toggles,
// stances, horde formations beyond the toggle message, hero revive, spell book), the single use and script status bits, disabled objects; those buttons show as restricted and
// their presses are counted by unportedPresses(), never dropped.

#pragma once

#include "GameClient/ControlBarCommands.h"
#include "GameClient/ControlBarScheme.h"
#include "GameClient/HudContext.h"
#include "GameLogic/CommandAvailability.h"
#include "GameLogic/ObjectTypes.h"

#include <functional>
#include <map>

class Player;
class ProductionUpdateInterface;
struct HeroRecord;
#include <string>
#include <vector>

struct ControlBarButton
{
	int slot = -1;                          ///< 0-based CommandSet slot
	const CommandButton *button = nullptr;
	ButtonState state = ButtonState::Hidden;
	bool inPalantir = false;
	std::string image;                      ///< the ButtonImage name of `imageIndex`
	int imageIndex = 0;                     ///< RW CommandButton + 0xFC: which image, labels and voice a toggle button uses now (0 for any other button)
	std::string textLabel, descriptLabel;   ///< game text labels (tooltip)
	int cost = -1;                          ///< the build cost for the local player, -1 when the button has none
	int queued = 0;                         ///< units of the button's template in the producer's queue
	float timer = -1.0f;                    ///< 0..1 progress of the first queue entry of the template (-1: none)
	// the clock in whole percents for the keys that tell a change, -1 without one. A recharge whose ready frame has passed while the power is still not ready
	// gives a value far below zero (RW 0x991434 takes the frame difference as unsigned), which no int holds
	int timerPercent() const { return timer >= 0.0f ? (int)(timer * 100.0f) : -1; }
	int hotkey = 0;                         ///< the KEY_ code of the `&` accelerator of the label, 0 none
	int reviveIndex = -1;                   ///< lane HERO-1: a REVIVE button's hero record index
	ObjectID rider = INVALID_ID;            ///< lane UI-1: an EXIT_CONTAINER button's rider (MSG_EXIT's argument 0); a rider's extra slots carry it too, disabled
	int position = -1;                      ///< lane HUD-4: the arc's window (slot - range start, 0 .. 5) or the side bar's packed position (0 ..)
	bool autoAbility = false;               ///< lane AUTOCAST-1: the glow (RW 0x9D2D0E -> SetAutoAbilityOverlayState): the source object's AutoAbilityBehavior auto casts this button
	int productionCount = 0;                ///< lane OWNERFIX-3: the count the window shows (RW 0x729D9A; 0 none): ShowProductionCount buttons only
	bool commandPointsShort = false;        ///< a CantAfford UNIT_BUILD / REVIVE button is RotWK's availability 7 (command points short, RW 0x942F47), not 6
	int borderType = 0;                     ///< lane LOCAL-12 (RW 0x75CBA5): BUTTON_BORDER_* (0 NONE, 1 BUILD, 2 UPGRADE, 3 ACTION, 4 SYSTEM, 5 ALTERED)
	bool drawBorder = false;                ///< lane LOCAL-12 (RW 0x71C4F4 / 0x4A579C): true for non-radial button with valid border color
	Color borderColor = 0x00FFFFFF;         ///< lane LOCAL-12 (RW 0x71C62F / 0x7206D5): color from ControlBarScheme
};

struct ControlBarQueueEntry
{
	std::string templateName;
	std::string image;       ///< the button image of the first button that builds it
	float percent = 0.0f;    ///< 0..100
	int quantityTotal = 0, quantityProduced = 0;
	int cost = 0;
};

class ControlBar
{
public:
	explicit ControlBar(HudContext &ctx) : m_ctx(ctx) {}

	// Re-evaluates everything from the selection and the logic (call once per client frame).
	void update();

	// ---- the evaluated state ----
	ObjectID sourceObject() const { return m_source; }
	const std::string &commandSetName() const { return m_setName; }
	const std::vector<ControlBarButton> &palantirButtons() const { return m_palantir; }
	const std::vector<ControlBarButton> &sideButtons() const { return m_side; }
	// lane HUD-4: the visible buttons that neither the arc nor the side bar shows (retail too: InPalantir beyond window 5, or neither InPalantir nor Radial);
	// the hotkeys (STOP, TOGGLE_ATTACKMOVE, STANCE_*) and the context commands reach their commands
	const std::vector<ControlBarButton> &offBarButtons() const { return m_offBar; }
	enum
	{
		kPalantirWindows = 6 ///< RW 0x930035: PalantirCommandUI reads the control bar's command windows 0 .. 5 (ControlBar + 0xDC)
	};
	// the bars that show the button of `slot` with the visible range starting at `rangeStart` (RW 0x92FF5C: InPalantir in windows 0 .. 5; RW 0x92F082: Radial)
	struct Placement
	{
		bool arc = false, side = false;
		int window = -1;
	};
	static Placement placementOf(const CommandButton &b, int slot, int rangeStart);
	const std::vector<ControlBarQueueEntry> &queue() const { return m_queue; }
	std::uint32_t money() const { return m_money; }
	int commandPointsUsed() const { return m_cpUsed; }
	int commandPointsLimit() const { return m_cpLimit; }
	int visibleRangeStart() const { return m_rangeStack.back().first; }
	int visibleRangeCount() const { return m_rangeStack.back().second; }
	// the portrait image name of the source object ("" none), its display name label
	const std::string &portrait() const { return m_portrait; }
	const std::string &displayNameLabel() const { return m_displayName; }
	// a counter bumped whenever the visible buttons or their states change (the Palantir redraws on a change)
	unsigned version() const { return m_version; }
	// lane PLAY-4: the selection is in RotWK's under-construction context (evaluateContextUI RW 0x71EBDA -> switchToContext(6) -> populateUnderConstruction
	// RW 0x944EFB): the command set is not shown, only the cancel construction button
	bool underConstruction() const { return m_underConstruction; }
	// lane OWNERFIX-3: the source object is another player's while the local player is active (RW 0x94397F's view): its command set is shown, every button
	// disabled, and presses are refused
	bool foreignView() const { return m_foreignView; }
	static bool localPlayerActive(const Player *local);
	// RW 0x729D9A: the production count of a command window showing `b` for an object with the production interface `pu` (0: none shown)
	static int productionCountOf(const CommandButton &b, const ProductionUpdateInterface *pu);
	// RW 0x71EE67 .. 0x71EF1E: the object's GettingBuiltBehavior (behavior slot 0x80, RW 0x68C3E6) rebuilds it (+ 0x35, slot 14 RW 0x71C2EA) or has + 0x36 set
	// (slot 11 RW 0x8227A4) while it is UNDER_CONSTRUCTION, or has + 0x36 set when it is not; or the object has the model condition BASE_BUILD (RW 0x46E918(0xDB))
	static bool isUnderConstructionContext(const Object &obj);
	// lane PLAY-4: StanceToButtonSlot (RW InGameToggleStanceCommandButton, BFME2 0x567807): the index of the object's StancesBehavior stance in the button's
	// Stances list, -1 when it is not there (or the object has no stances)
	static int stanceSlotOf(const CommandButton &b, Object &obj);

	// ---- input ----
	// ZH ControlBar::processCommandUI: the press of the button in `slot`. Returns false when the slot has no usable button (counted, reported through ui messages).
	// PORT-426: `shift` is Keyboard::isShift (RW 0x63F122, called at RW 0x940BB3). RW 0x940BC2..0x940BE2 turns it into the batch flag of
	// MSG_QUEUE_UNIT_CREATE (RW 0x940C3E); the right press has carried the same state since lane HUD-6 (RW 0x940CD0).
	bool pressButton(int slot, bool inPalantir, bool shift = false);
	// lane CAMPUI-1: the stance toggle's SetStance (RW 0x96F53C): MSG_CHANGE_STANCE with `stance` (a stance item of the Palantir's radial, a SET_STANCE button)
	bool sendChangeStance(int stance, const char *site = "ControlBar:SET_STANCE");
	// the whole of RW 0x96F53C for an item of the Palantir's stance radial: the message, then the toggle's voice for the new stance
	bool pressStanceItem(int stance);
	// processCommandUI's unit voice (RW 0x9407AE .. 0x940862): `voiceEvent` is UnitVoiceResponse's VOICE_EVENT_BUTTON_PRESS / AUTO_ABILITY_ON / _OFF, spoken by
	// the selection; `index` picks the sound of the button's list
	typedef std::function<void(int voiceEvent, const CommandButton &button, int index)> ButtonVoiceHandler;
	void setButtonVoiceHandler(ButtonVoiceHandler handler) { m_buttonVoice = std::move(handler); }
	// RW 0x75D22E (with its second argument 0: the state as it is now): the index of a TOGGLE_IMAGE_ON_* button, 0 for any other. A formation toggle of several
	// selected objects goes by the majority (RW 0x94460D .. 0x944698)
	static int imageIndexOf(const CommandButton &b, const Object &obj);
	int formationImageIndex(const CommandButton &b, const Object &obj) const;
	// right press on a build button: cancels one queued unit, or all with Shift and no MaxSimultaneousOfType (RW 0x940CD0); on a REVIVE button the hero record by
	// its index (RW 0x940C57); on a PLAYER / OBJECT / CASTLE_UPGRADE button MSG_CANCEL_UPGRADE { mask bit } (RW 0x940E77 / 0x940FB3, lane FBSIM-1)
	bool cancelQueued(int slot, bool inPalantir, bool shift = false);
	// lane AUTOCAST-1: the right press of a command button: the clip's gate (RW 0x9D28D4: a _disabled / _cantAfford button only when CANCELABLE) and
	// processCommandUI's right press (RW 0x940435 with its second argument 0): an AutoAbility (+ 0x10C) or CANCELABLE button of the source object sends
	// MSG_DO_AUTO_ABILITY { power id, object } (SPECIAL_POWER / SPECIAL_POWER_TOGGLE, RW 0x941511 / 0x9418F7) or MSG_DO_AUTO_ABILITY_WEAPON { weapon slot,
	// object } (FIRE_WEAPON, RW 0x941391); a CANCELABLE build button cancels (cancelQueued); a target-needing button without either cancels the GUI command mode
	// (RW 0x94089C with null). true when a message went out
	bool rightPressButton(int slot, bool inPalantir, bool shift = false);
	unsigned autoAbilityToggles() const { return m_autoToggles; }
	const std::map<std::string, unsigned> &unportedPresses() const { return m_unported; }

	// ---- lane DEVPORT-8 (FALSEDEF-1): the under-attack blink of the control bar ----
	// TARGET FACTS (RotWK game.dat, caveat S-001; BFME2 decomp ControlBar.cpp, tier B same-shape: RotWK's fields
	// are + 0x298 / + 0x29C / + 0x2A0 where BFME2 has + 0x290 / + 0x294 / + 0x298; checked in Ghidra):
	//   * the window (+ 0x2A0) is ControlBar.wnd:WinUAttack, looked up by name when the control bar is made (RW 0x71E1E7 at RW 0x71E8C4); no window, no blink
	//   * start (RW 0x71C7E4, called only by Radar::tryUnderAttackEvent RW 0x6D9BF3 after a new UNDER_ATTACK event): the flag (+ 0x298) set, the count
	//     (+ 0x29C) 150, and the window disabled when its status has ENABLED (bit 3)
	//   * tick (RW 0x71C81A, the first call of ControlBar::update RW 0x71FC08, once per client frame): with the flag and the window: --count; at <= 0 the
	//     flag cleared and the window enabled; else on count % 15 == 0 the window's ENABLED status toggled
	// The window's look is its WND draw data (the default draw: the enabled / disabled image of its state); InGameHud reads the window, the device draws it.
	struct AttackFlash
	{
		bool window = false;        ///< ControlBar.wnd:WinUAttack exists (RW + 0x2A0 non-null)
		bool windowEnabled = true;  ///< the window's WIN_STATUS_ENABLED
		bool on = false;            ///< + 0x298
		int count = 0;              ///< + 0x29C
		unsigned starts = 0;        ///< RW 0x71C7E4 calls that found the window (OpenBFME's count, for the report)
		unsigned toggles = 0;       ///< the window's enabled state changes (OpenBFME's count)
	};
	void setAttackFlashWindow(bool present, bool enabled)
	{
		m_flash.window = present;
		m_flash.windowEnabled = enabled;
	}
	void startAttackFlash(); ///< RW 0x71C7E4
	void tickAttackFlash();  ///< RW 0x71C81A (one client frame)
	const AttackFlash &attackFlash() const { return m_flash; }

	// ---- lane LOCAL-12: border colours and schemes (RW 0x71C62F / 0x7206D5 / 0x71C4F4) ----
	void setCommandBarBorderColors(Color build, Color action, Color upgrade, Color system, Color altered); // RW 0x71C62F
	void setScheme(const ControlBarScheme *scheme); // RW 0x7206D5
	bool setSchemeByName(const std::string &name);  // RW 0x71D350
	bool setSchemeBySide(const std::string &side);  // RW 0x7216B6
	void setCommandBarBorder(GameWindow *window, int borderType); // RW 0x71C4F4
	Color borderColorForType(int borderType, bool *draw = nullptr) const;
	void populateOCLTimerSellButton(GameWindow *sellWindow, bool show); // RW 0x944D54
	void setControlCommand(GameWindow *window, const CommandButton *button); // RW 0x71CF3E

	Color borderBuildColor() const { return m_borderBuildColor; }
	Color borderActionColor() const { return m_borderActionColor; }
	Color borderUpgradeColor() const { return m_borderUpgradeColor; }
	Color borderSystemColor() const { return m_borderSystemColor; }
	Color borderAlteredColor() const { return m_borderAlteredColor; }
	Color commandBarBorderColor() const { return m_commandBarBorderColor; }
	const std::string &schemeName() const { return m_schemeName; }

	static std::vector<std::string> acceptanceStops();

private:
	void playButtonVoice(int voiceEvent, const CommandButton &b, int index) const;
	void setAttackWindowEnabled(bool enabled);
	// lane FACT-C: the castle object of a castle member (its CastleMemberBehavior's castle id, module + 0x18; RW 0x943140 .. 0x94318E), or null
	static Object *castleOfMember(Object &obj);
	std::string heroRecordImage(const HeroRecord &r, const Player &player);
	bool reviveButton(ControlBarButton &cb, int n, Player &player, Object &producer);
	// lane UI-1: the riders on the EXIT_CONTAINER buttons of the object's command set (RW 0x94251F), and the inventory of a garrison without a command set
	// (evaluateContextUI RW 0x71EBDA -> context 2 -> RW 0x94518D)
	void doTransportInventoryUI(Object &obj);
	bool structureInventory(Object &obj, Player *local);
	static std::string templateButtonImage(const ThingTemplate *tt);
	void resetRanges() { m_rangeStack.assign(1, { 0, CommandSet::MAX_BUTTONS }); }
	// lane HUD-4: the window of a button (RW 0x943D6F: window i shows slot rangeStart + i) decides the arc, its Radial flag the side bar (RW 0x92F082)
	void place(ControlBarButton cb, int rangeStart);
	const ControlBarButton *find(int slot, bool inPalantir) const;
	void emitStateKey();
	// RW 0x944EFB: window 0 shows Command_CancelConstruction (RW 0xC80400) unless the template is DONT_USE_CANCEL_BUILD_BUTTON (+ 0x122 & 4); enabled for the
	// object's controller
	void populateUnderConstruction(Object &obj, bool mine);
	void foreignDisable(ControlBarButton &cb) const;

	HudContext &m_ctx;
	ObjectID m_source = INVALID_ID;
	std::string m_setName;
	std::vector<ControlBarButton> m_palantir, m_side, m_offBar;
	std::vector<ControlBarQueueEntry> m_queue;
	std::uint32_t m_money = 0;
	int m_cpUsed = 0, m_cpLimit = 0;
	std::string m_portrait, m_displayName;
	std::vector<std::pair<int, int>> m_rangeStack{ { 0, CommandSet::MAX_BUTTONS } };
	std::string m_lastKey;
	unsigned m_version = 0;
	std::map<std::string, unsigned> m_unported;
	unsigned m_autoToggles = 0;
	ButtonVoiceHandler m_buttonVoice;
	bool m_underConstruction = false;
	AttackFlash m_flash;
	bool m_foreignView = false;
	Color m_borderBuildColor = 0x00FFFFFF;
	Color m_borderActionColor = 0x00FFFFFF;
	Color m_borderUpgradeColor = 0x00FFFFFF;
	Color m_borderSystemColor = 0x00FFFFFF;
	Color m_borderAlteredColor = 0x00FFFFFF;
	Color m_commandBarBorderColor = 0x00FFFFFF;
	std::string m_schemeName;
};
