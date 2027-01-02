// OpenBFME. GPL-3.0.
// See InGameHud.h.

#include "Common/BfmeGame.h"
#include "GameClient/InGameHud.h"
#include "GameClient/MouseoverTooltip.h"
#include "GameClient/BeaconClientUpdate.h"
#include "Common/Audio/AudioEntryPoints.h"
#include "GameLogic/BeaconCommands.h"
#include "GameLogic/Economy.h"
#include "GameLogic/EconomySettings.h"
#include "GameLogic/ScriptEngine/MissionObjectiveTracker.h"
#include "GameClient/GUI/AptScreens/AptImageMode.h"
#include "GameClient/GUI/GameTextSource.h"

#include "GameClient/GUI/GameTextSource.h"
#include "GameClient/GUI/LoadScreenInfo.h"
#include "GameLogic/Economy.h"
#include "GameLogic/System/ShroudManager.h"
#include "GameClient/UnitHelpSource.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/Object/ObjectGeometry.h"
#include "GameLogic/ActionManager.h"

#include "Common/Audio/AudioEntryPoints.h"

#include "GameClient/AptCanvas.h"
#include "GameClient/CursorFile.h"
#include "GameClient/CameraSettings.h"
#include "GameClient/HudObjects.h"
#include "Common/Thing/ThingFactory.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "Common/Player.h"
#include "Common/PlayerTemplate.h"
#include "Common/Science.h"
#include "Common/Upgrade.h"
#include "GameLogic/WeaponSetToggle.h"
#include "GameClient/PalantirCommandUI.h"
#include "GameClient/MapClassification.h"
#include "Common/AsciiString.h"
#include "GameClient/LiveGame.h"
#include "GameClient/Drawable.h"
#include "GameClient/LogicSnapshot.h"
#include "GameClient/StealthLook.h"
#include "GameLogic/Object/Object.h"
#include "GameClient/DrawableManager.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DScriptedModelDraw.h"
#include "GameClient/ControlBarCommands.h"
#include "Common/SpecialPower.h"
#include "GameLogic/GameMessage.h"
#include "Libraries/Source/Apt/AptButtonInst.h"
#include "Libraries/Source/Apt/AptInput.h"
#include "Libraries/Source/Apt/AptRenderList.h"

#include <algorithm>
#include <chrono>
#include <set>

InGameHud::InGameHud(Config config)
	: m_config(config)
	, m_source(config.fs)
{
	m_config.game.setScriptLocalView(this); // lane BFME2CAMP1
	if (m_config.windows && m_config.shell)
	{
		m_wm = m_config.windows;
		m_shellRef = m_config.shell;
	}
	else
	{
		m_ownedWindows = std::make_unique<WindowManager>(m_source, m_config.services);
		m_ownedShell = std::make_unique<Shell>(*m_ownedWindows, m_factories, m_config.services, m_environment);
		m_wm = m_ownedWindows.get();
		m_shellRef = m_ownedShell.get();
	}
	m_environment.gameText = m_config.gameText;
	m_input = std::make_unique<HudInput>(m_config.game.logic(), &m_config.game.ai(), m_config.view, m_config.game.commands(), m_config.mouse, m_config.metaMap);
	m_input->context().commands = &m_config.world.commands();
	m_input->context().schemes = &m_config.world.schemes();
	m_input->context().formations = &m_config.world.formations();
	// lane SPELLRC-1: a right click (not a drag) ends the spell book power waiting for its target, in the GUI command translator as RotWK's does (RW 0x83D7AD);
	// the right press itself is the world's (the camera's RMB scroll, RW 0x83DB83 is reached only by the click)
	m_input->guiCommandTranslator().setHudTargetCancel([this]() {
		// lane OWNERFIX-1: the aim waits while a script has the input off (the right click then cancels nothing; Sol r1 follow-up)
		if (!m_spellBar.targeting() || !m_input->ui().getInputEnabled())
		{
			return false;
		}
		m_spellBar.cancel();
		return true;
	});
	// lane OWNERFIX-1 r2: InGameUI's setRadiusCursorNone (the disable edge, RW 0x69B632): the aiming circle goes in that call, the pointer back to the arrow
	m_input->ui().setRadiusCursorNoneHook([this]() {
		m_radiusPickCache.valid = false;
		m_radiusCursor.clear();
		m_targetingCursor = false;
		m_input->ui().hintCursor(MouseCursorName::Arrow);
	});
	// lane QA-1: the pick tests the ray against the drawn models (GameClient/DrawablePick: ZH W3DView::pickDrawable casts it at the scene's render objects);
	// an object without a drawable has nothing in the scene and cannot be picked. The geometry pick of S-284 selected the castle shell (MenFortress, Model =
	// None) for a click on its citadel and a tower in front of a barracks for a click on the barracks.
	// What the device layer does not draw is not in the scene either (GodotGameWorld's fogHidden rule from the presented snapshot: SHROUDED for the local player,
	// invisible to it, or a drawable a container hid), and a FOGGED building is only a ghost: a click on an enemy building in the shroud or the fog is a click on
	// the ground (the army moves there), not an attack order the logic then refuses (S-565: a human's units do not attack a FOGGED or SHROUDED object).
	m_input->context().pickRay = [this](const Object &o, const Coord3D &origin, const Coord3D &dir, float *t) {
		const Drawable *d = m_config.game.drawables().findByObject(o.getID());
		if (!d)
		{
			return DrawablePick::Result::NotDrawn;
		}
		if (const std::shared_ptr<const LogicSnapshot> snap = m_config.game.presentedSnapshot())
		{
			if (const ObjectSnapshot *rec = snap->find(o.getID()))
			{
				// a FOGGED object is retail's ghost: W3DGhostObject draws a snapshot of the render object without the drawable's user data, so the pick
				// meets no drawable there (ZH W3DGhostObject; here GameClient/DrawableGhost.h).
				if (rec->shroudedForLocal || rec->objectShroud >= (int)OBJECTSHROUD_FOGGED || rec->drawableHidden || d->stealthHidden())
				{
					return DrawablePick::Result::NotDrawn;
				}
			}
		}
		return DrawablePick::rayTest(*d, origin, dir, t);
	};
	m_bar = std::make_unique<ControlBar>(m_input->context());
	m_radar = std::make_unique<Radar>(m_input->context());
	m_input->ui().setSelectionHandler([this](ObjectID id, bool selected) {
		// a deselect also comes from inside LiveGame::present (the deselect-local handler), where logic() waits for the worker: only when there is something to end
		if (!selected && !m_config.game.drawables().resourceClaimUsers().shows(id))
		{
			return;
		}
		TerrainResourceClientBehavior::selectionChanged(m_config.game.drawables(), m_config.game.logic().findObjectByID(id), m_input->context().localPlayer(), selected);
	});
	m_input->commandTranslator().setRadar(m_radar.get()); // lane HUD-4: Space (VIEW_LAST_RADAR_EVENT)
	// lane INPUT-1: a hotkey presses its command button as a click on it would (ControlBar::processCommandUI through pressButton)
	// PORT-426: the hotkey's Shift is the same Keyboard::isShift (RW 0x940BB3) the button's own press reads.
	m_input->hotKeyTranslator().setPress([this](int slot, bool inPalantir) {
		return m_bar->pressButton(slot, inPalantir, (m_keyState & KEY_STATE_SHIFT) != 0);
	});
	// AUDIO-2: ZH CommandXlat / SelectionXlat play the unit voice when a command or a selection leaves the translators (RotWK RW 0x8DEDBB)
	m_voice = std::make_unique<UnitVoiceResponse>(m_config.game.logic(), m_voiceSink);
	// the crowd responses of the voices (S-700): Data\INI\CrowdResponse.ini; a missing or malformed file is an error of the HUD, the voices still work.
	// BFME1 has no crowd responses (no CrowdResponse.ini: the second voice slot is BFME2's; docs/BFME1.md)
	if (!isBfme1Data(m_config.fs))
	{
		std::vector<std::uint8_t> bytes;
		std::string error;
		if (!m_config.fs.readFile("Data\\INI\\CrowdResponse.ini", bytes, &error) ||
			!m_voice->parseCrowdResponses(std::string(bytes.begin(), bytes.end()), &error))
		{
			m_errors.push_back("unit voice: CrowdResponse.ini: " + error);
		}
	}
	// the command buttons' own voices (RW 0x9407AE .. 0x940862): the whole selection is asked. BFME1's processCommandUI was not read: its buttons stay silent (S-703)
	if (!isBfme1Data(m_config.fs))
	{
		m_bar->setButtonVoiceHandler([this](int voiceEvent, const CommandButton &button, int index) {
			if (const Player *local = m_input->context().localPlayer())
			{
				m_voice->setLocalPlayerIndex(local->getPlayerIndex());
			}
			UnitVoiceResponse::Info info;
			info.button = &button;
			info.buttonIndex = index;
			m_voice->pickAndPlay(m_input->ui().selected(), voiceEvent, &info);
		});
	}
	m_input->setLogicMessageObserver([this](const GameMessage &msg) {
		if (const Player *local = m_input->context().localPlayer())
		{
			m_voice->setLocalPlayerIndex(local->getPlayerIndex());
		}
		if (AudioManager *audio = AudioApi::current())
		{
			m_voice->setMinDelayBetweenEnterStateVoiceFrames(audio->ini().settings.minDelayBetweenEnterStateVoiceFrames);
		}
		PlayUnitVoiceForMessage(*m_voice, m_input->ui().selected(), msg);
	});
	// the logic's voice events (ProductionUpdate's VoiceCreated RW 0x8A2A48, ...): the made object alone is the "selection" (RW passes its drawable list)
	AudioApi::installUnitVoiceHandler([this](const AudioApi::UnitVoiceParams &p) {
		if (const Player *local = m_input->context().localPlayer())
		{
			m_voice->setLocalPlayerIndex(local->getPlayerIndex());
		}
		UnitVoiceResponse::Info info;
		info.producer = (ObjectID)p.producerId;
		info.powerTemplate = p.powerTemplate;
		info.target = (ObjectID)p.targetId;
		info.hasPosition = p.hasPosition;
		info.position = Coord3D{ p.posX, p.posY, p.posZ };
		m_voice->pickAndPlay({ (ObjectID)p.objectId }, p.voiceEvent, &info);
	}, this);
}

float InGameHud::cameraScrollDistance() const
{
	const TacticalCamera *cam = m_input ? m_input->camera() : nullptr;
	return cam ? cam->scrollDistance() : 0.0f;
}

InGameHud::~InGameHud()
{
	TerrainResourceClaimUsers &claimUsers = m_config.game.drawables().resourceClaimUsers();
	claimUsers.setHandler(nullptr);
	claimUsers.releaseWhere([](ObjectID) { return true; }); // the drawables outlive the HUD and its selection
	if (m_config.game.scriptLocalView() == this)
	{
		m_config.game.setScriptLocalView(nullptr); // lane BFME2CAMP1
	}
	m_config.game.drawables().destroyClientDrawable(m_rallyPointDrawable);
	// lane HOVER-2 (review #404): the shell's window manager outlives a shell-hosted HUD; its world tool tip must not stay over the score screen and the menus
	if (m_wm)
	{
		m_wm->setWorldTooltip(std::u16string());
	}
	// lane SPELL-2 (review r2): an open spell store is a screen of the window manager below: it goes first, without sending its pending purchases
	m_store.reset();
	if (m_palantirRef)
	{
		m_palantirRef->setHeroSelectHandler(nullptr); // lane UI-4
	}
	m_config.game.drawables().setHeroAttackedHandler(nullptr);
	m_config.game.drawables().setHeroFlashHandler(nullptr);
	m_config.game.drawables().setDeselectLocalHandler(nullptr);
	m_config.game.drawables().setHeroNoticeHandler(nullptr);
	m_config.game.drawables().setDeselectHandler(nullptr);
	m_heroSelect.reset();
	// the screen before the window manager it registered on
	m_ownedPalantir.reset();
	m_palantirRef = nullptr;
	m_radar.reset();
	m_bar.reset();
	AudioApi::uninstallUnitVoiceHandler(this); // only this HUD's registration (another live HUD keeps its own)
	m_input.reset();
	m_voice.reset();
	m_ownedShell.reset();
	m_ownedWindows.reset();
}

bool InGameHud::boot(std::string *error)
{
	CameraSettings gameData;
	std::string settingsError;
	if (CameraSettings::load(m_config.fs, gameData, &settingsError) && gameData.haveDownwindAngle)
	{
		m_downwindAngle = gameData.downwindAngle;
		m_haveDownwindAngle = true;
	}
	else
	{
		m_errors.push_back("rally marker: " + (settingsError.empty() ? std::string("GameData has no DownwindAngle") : settingsError));
	}
	// lane HOVER-2: GameData's DebugAI, which the mouse-over tool tip reads (absent: reported by the tool tip, S-7187)
	m_debugAI = gameData.debugAI;
	m_haveDebugAI = gameData.haveDebugAI;
	// lane CHAT-1: the message lines' InGameUI rows (data\ini\ingameui.ini + language.ini's MessageFont)
	{
		InGameUIMessageSettings ms;
		std::string msError;
		if (InGameUIMessageSettings::load(m_config.fs, ms, &msError))
		{
			m_messageLines.setSettings(ms);
		}
		else
		{
			m_errors.push_back("message lines: " + msError);
		}
	}
	// the control group's number beside a selected unit (S-1950)
	{
		std::string groupError;
		m_haveGroupInfo = DrawGroupInfo::load(m_config.fs, m_groupInfo, &groupError);
		if (!m_haveGroupInfo)
		{
			m_errors.push_back("group numbers: " + groupError);
		}
	}
	if (m_ownedWindows)
	{
		m_ownedWindows->init();
		m_ownedPalantir = std::make_unique<AptPalantir>(*m_ownedWindows, *m_ownedShell);
		m_palantirRef = m_ownedPalantir.get();
	}
	else
	{
		// the shell-hosted form: the game scene pushed Palantir.apt; its screen is the factory's AptPalantir
		m_palantirRef = dynamic_cast<AptPalantir *>(m_shellRef->findScreenByFilename("Palantir.apt"));
	}
	if (!m_palantirRef)
	{
		m_errors.push_back("Palantir.apt is not on the shell's stack as an AptPalantir");
		if (error)
		{
			*error = m_errors.back();
		}
		return false;
	}
	if (m_palantirRef->level() < 0)
	{
		m_errors.push_back("Palantir.apt was refused a window slot");
		return false;
	}
	// lane RENDERWAIT-1: the movie's presses reach the live game (the control bar, the spell book); an engine callback (the movie's input outside the HUD's
	// update) may come while the logic worker runs a frame: the press then waits, in order, for the next update the logic is held in (whenHeld)
	m_palantirRef->setBfme1(isBfme1Data(m_config.fs));
	m_palantirRef->setButtonHandler([this](int slot, bool inPalantir) {
		const bool shift = (m_keyState & KEY_STATE_SHIFT) != 0; // PORT-426: RW 0x940BB3
		whenHeld([this, slot, inPalantir, shift]() {
			const auto worldContext = enterContext(); // the movie's own update and invoke_at reach this outside the scoped entry points (BuildAssistant reads TheCommandStore)
			m_bar->pressButton(slot, inPalantir, shift);
		});
	});
	// lane CAMPUI-1: a stance item of the stance toggle's radial (RW 0x96F53C: MSG_CHANGE_STANCE with the item's stance)
	m_palantirRef->setStanceHandler([this](int stance) {
		whenHeld([this, stance]() {
			const auto worldContext = enterContext();
			m_bar->pressStanceItem(stance);
		});
	});
	m_palantirRef->setRightButtonHandler([this](int slot, bool inPalantir) { // lane AUTOCAST-1
		const bool shift = (m_keyState & KEY_STATE_SHIFT) != 0;
		whenHeld([this, slot, inPalantir, shift]() {
			const auto worldContext = enterContext();
			m_bar->rightPressButton(slot, inPalantir, shift);
		});
	});
	// lane SPELL-2: the spell book's press and the store button of the Palantir
	m_palantirRef->setSpellPressHandler([this](int buttonIndex) { whenHeld([this, buttonIndex]() { pressSpell(buttonIndex); }); });
	m_palantirRef->setSpellStoreHandler([this]() {
		whenHeld([this]() {
			// lane PLAY-1: the reason a press opened nothing is kept and reported (it was dropped)
			++m_storeRequests;
			m_storeError.clear();
			if (!openSpellStore(&m_storeError) && m_storeError.empty())
			{
				m_storeError = "the spell store did not open (no local player or no command store)";
			}
		});
	});
	unsigned builderCycleTimeoutMs = 0;
	std::string cycleTimeoutError;
	// community PR #36: BFME1's InGameUI has no SelectNearestBuilderCycleTimeOut (a BFME2 row): BFME1 data keeps 0 (S-5017)
	if (!isBfme1Data(m_config.fs) && !InGameHeroSelect::loadCycleTimeout(m_config.fs, builderCycleTimeoutMs, &cycleTimeoutError))
	{
		m_errors.push_back("hero select settings: " + cycleTimeoutError);
		if (error)
		{
			*error = m_errors.back();
		}
		return false;
	}
	// lane UI-4: the hero bar (InGameHeroSelect.h): AptPalantir::OnHeroSelectLoaded hands the movie's clip path (InGameHeroSelectInterface ctor RW 0x92DDE7)
	m_heroSelect = std::make_unique<InGameHeroSelect>(m_input->context(), builderCycleTimeoutMs);
	m_config.game.drawables().setHeroAttackedHandler([this](ObjectID id) { m_heroSelect->onHeroAttacked(id); });
	m_config.game.drawables().setHeroFlashHandler([this](const std::string &name, int frames) { m_heroSelect->flashHeroButton(name, frames); });
	m_config.game.drawables().resourceClaimUsers().setHandler([this](bool shown) {
		if (!shown)
		{
			m_resourceFeedback.clearSelection();
			return;
		}
		const Player *local = m_input->context().localPlayer();
		m_resourceFeedback.collectSelection(m_config.game.logic(), local ? local->getPlayerIndex() : -1);
	});
	// lane POSTERNPLOT-1, RW 0x85834C .. 0x858389: the local player's object leaves the selection (the message, then TheInGameUI's deselectDrawable)
	m_config.game.drawables().setDeselectLocalHandler([this](ObjectID id, int ownerIndex, UnsignedInt frame) {
		HudContext &ctx = m_input->context();
		const Player *local = ctx.localPlayer();
		if (!local || ownerIndex < 0 || local->getPlayerIndex() != ownerIndex)
		{
			return;
		}
		ctx.stream.append(MSG_REMOVE_FROM_SELECTED_GROUP).appendObjectID(id);
		ctx.ui.deselectObject(id, frame);
	});
	// RW 0x6A03A9: a hero's arrival, return or death is told to its own player only
	std::string noticeError;
	if (!isBfme1Data(m_config.fs) && !HeroNoticeSettings::load(&m_config.fs, nullptr, m_heroNoticeSettings, &noticeError))
	{
		m_errors.push_back("hero notices: " + noticeError);
	}
	m_config.game.drawables().setHeroNoticeHandler([this](const ClientEvent &ev) {
		const Player *local = m_input->context().localPlayer();
		if (!local || ev.ownerIndex < 0 || local->getPlayerIndex() != ev.ownerIndex)
		{
			return;
		}
		HeroNotice notice;
		if (composeHeroNotice(m_heroNoticeSettings, ev, m_config.gameText, notice))
		{
			m_heroNotices.push_back(std::move(notice));
		}
	});
	// GameLogic::deselectObject's client half (RW 0x6257D3 .. 0x6257E8: TheInGameUI's deselectDrawable); the logic's selection has already lost the object
	m_config.game.drawables().setDeselectHandler([this](ObjectID id, UnsignedInt frame) { m_input->context().ui.deselectObject(id, frame); });
	m_palantirRef->setHeroSelectHandler([this](const std::string &clipPath, bool loaded) {
		if (!loaded)
		{
			m_heroSelect->detach();
			return;
		}
		AptPalantir *pal = m_palantirRef;
		const std::string prefix = "_level" + std::to_string(pal->level()) + ".";
		const std::string relative = clipPath.compare(0, prefix.size(), prefix) == 0 ? clipPath.substr(prefix.size()) : clipPath;
		InGameHeroSelect::Movie movie;
		movie.call = [pal, relative](const std::string &fn, const std::vector<std::string> &args) { return pal->callMovie(relative, fn, args); };
		movie.setImage = [pal](const std::string &key, const std::string &image) { pal->setNativeImage(key, image); }; // RW 0x6236DE / 0x623790
		movie.setText = [this](const std::string &record, const std::string &text) { m_wm->setAptText(record, text); };
		std::string faction;
		if (Player *p = m_config.game.players().getLocalPlayer())
		{
			const PlayerTemplate *pt = p->getPlayerTemplate();
			faction = !p->getSide().empty() ? p->getSide() : (pt && pt->m_playableSide ? pt->m_side : std::string());
		}
		m_heroSelect->attach(pal->level(), clipPath, std::move(movie), faction);
		// the commands "_level%d.<path>_OnBttnHeroSelect" / "_OnBttnSelectAllHeroes" (RW 0xC7EFB0 / 0xC7EF98), registered once per path
		const std::string commands = m_heroSelect->commandPrefix();
		if (m_heroCommands.insert(commands).second)
		{
			pal->registerCommand(commands + "_OnBttnHeroSelect", [this](const std::string &arg) {
				const auto worldContext = enterContext();
				m_heroSelect->onButtonPressed(arg);
			});
			pal->registerCommand(commands + "_OnBttnSelectAllHeroes", [this](const std::string &) {
				const auto worldContext = enterContext();
				m_heroSelect->selectAllHeroes();
			});
		}
	});
	{
		// lane SPELL-4: InGameUI.ini's RadiusCursorTemplate blocks (RW 0x6A4E27), the aiming markers of the commands that name a RadiusCursorType
		std::string cursorError;
		if (!m_radiusTemplates.load(m_config.fs, &cursorError))
		{
			m_errors.push_back("radius cursors: " + cursorError);
		}
	}
	m_playerMessages.settings = m_radiusTemplates.messageUi();
	if (const GlobalLanguage *language = m_shellRef->environment().language)
	{
		if (!language->messageFont.name.empty())
		{
			m_playerMessages.settings.font = language->messageFont.name;
			m_playerMessages.settings.pointSize = language->messageFont.size;
			m_playerMessages.settings.bold = language->messageFont.bold;
		}
	}
	m_input->ui().setMessageHandler([this](const std::string &label) {
		m_playerMessages.add(fetchOrMissing(m_config.gameText, label), m_config.game.logic().getFrame());
	});
	m_input->ui().setPlainMessageHandler([this](const std::string &text) {
		m_playerMessages.add(std::u16string(text.begin(), text.end()), m_config.game.logic().getFrame()); // ASCII
	});
	bootHud6(); // lane HUD-6: the help box's settings and the Palantir's help box movie (InGameHudHud6.cpp)
	m_radar->setupFromTerrain();
	{
		// lane HUD-2: the map's <stem>_art.tga is the radar picture when the archives have it (W3DRadar::buildTerrainTexture RW 0x44F3AB)
		std::string artError;
		const std::string mapFile = MapClassification::mapPath(AsciiStringUtil::lowered(m_config.game.report().map), m_config.game.report().mapsFolder);
		if (!m_radar->loadArt(m_config.fs, mapFile, &artError))
		{
			m_errors.push_back(artError);
		}
	}
	if (Player *local = m_config.game.players().getLocalPlayer())
	{
		m_palantirRef->setEvil(local->getPlayerTemplate() && local->getPlayerTemplate()->m_evil);
	}
	// Keyboard input can arrive before the Palantir movie attaches its hero strip.
	// Seed the builder list and translated command bindings before the first event.
	{
		const auto worldContext = enterContext();
		m_heroSelect->trackObjects();
		registerHotkeys();
	}
	m_booted = true;
	if (m_ownedWindows)
	{
		m_wm->update(33); // the movie loads on the next update
	}
	return true;
}

void InGameHud::setWindowSize(int width, int height)
{
	m_windowW = std::max(1, width);
	m_windowH = std::max(1, height);
	if (m_palantirRef)
	{
		m_palantirRef->setViewportSize(m_windowW, m_windowH);
	}
	if (m_store && !isBfme1Data(m_config.fs))
	{
		m_store->setViewportSize(m_windowW, m_windowH);
	}
}

void InGameHud::whenHeld(std::function<void()> f)
{
	if (m_config.game.logicHeld() && m_deferredPresses.empty())
	{
		f();
		return;
	}
	m_deferredPresses.push_back(std::move(f));
	++m_deferredPressCount;
}

std::unique_ptr<RetailObjectWorld::ContextScope> InGameHud::enterContext(const char *file, int line)
{
	m_config.game.holdLogic(file, line); // RENDERWAIT-1: no wait inside the client window
	return m_config.world.enterContext();
}

void InGameHud::updateRallyPoint()
{
	// RW 0x943D6F / 0x944EFB: the command / construction context asks the exit for its rally point.
	// Multi-selection's representative drawable remains part of S-1202; use this HUD's single-object context.
	const auto &selection = m_input->ui().selected();
	Object *obj = selection.size() == 1 ? m_config.game.logic().findObjectByID(selection.front()) : nullptr;
	const Player *local = m_config.game.players().getLocalPlayer();
	const Coord3D *loc = nullptr;
	if (obj && !obj->isDestroyed() && !obj->isEffectivelyDead() && local &&
		(m_bar->underConstruction() || HudObjects::isLocallyControlled(m_input->context(), *obj) || local->isDefeated()))
	{
		// RW 0x6AAC52's additional player byte +0x35A is not modelled (as in EndGame); no invented observer mapping.
		if (const ExitInterface *exit = obj->getObjectExitInterface())
		{
			loc = exit->getRallyPoint();
		}
	}
	const ObjectID source = loc ? obj->getID() : (ObjectID)INVALID_ID;
	DrawableManager &drawables = m_config.game.drawables();
	// RW 0x71D8BE clears the marker when the ControlBar switches context; RW 0x71D18F also clears a null point.
	if (!loc || source != m_rallyPointSource || m_rallyPointConstruction != m_bar->underConstruction())
	{
		drawables.destroyClientDrawable(m_rallyPointDrawable);
		m_rallyPointDrawable = 0;
		m_rallyPointSource = source;
		m_rallyPointConstruction = m_bar->underConstruction();
	}
	if (!loc || !m_haveDownwindAngle)
	{
		return;
	}
	auto error = [this](const std::string &text) {
		if (std::find(m_errors.begin(), m_errors.end(), text) == m_errors.end())
		{
			m_errors.push_back(text);
		}
	};
	Drawable *marker = drawables.find(m_rallyPointDrawable);
	if (!marker)
	{
		const ThingTemplate *tt = m_config.game.logic().things().findTemplate("RallyPointMarker");
		if (!tt)
		{
			error("rally marker: missing RallyPointMarker template");
			return;
		}
		// RW 0x71D18F: newDrawable(template, 0, -1), status bit 0x10 (ZH DRAWABLE_STATUS_NO_SAVE).
		// A client-only manager slot has no Object or lockstep/save state; the normal world renderer draws and animates it.
		marker = drawables.createClientDrawable(*tt);
		if (!marker)
		{
			error("rally marker: cannot create RallyPointMarker drawable (see drawable report)");
			return;
		}
		m_rallyPointDrawable = marker->getID();
	}
	marker->setPosition(loc);
	marker->setOrientation(m_downwindAngle);
	marker->setHouseColor(m_config.game.logic().settings().night ? local->getPlayerNightColor() : local->getPlayerColor());
}

void InGameHud::flashPalantirButton(int slot, int seconds)
{
	if (m_palantirRef)
	{
		m_palantirRef->flashButton(slot, seconds);
	}
}


bool InGameHud::palantirObjectivesFlashing() const
{
	return m_palantirRef && m_palantirRef->objectivesFlashing();
}

void InGameHud::update(double seconds)
{
	// SMOOTH-1 (S-810): the per-frame update reads the live game (selection, control bar, production, the movie's callbacks); while the logic worker runs
	// a frame it is skipped for this render frame instead of waiting (the next render frame does it), so a long logic frame never stalls the render
	// lane RADAR-1: the client clock runs 30 frames a second of render time whatever the render rate, also while the update is skipped (the radar's
	// update per client frame, RW 0x6D8E2B, touches client state only); HUD-4's event jump reads the same clock (RW 0x5DCB4C)
	if (m_booted && m_radar)
	{
		const unsigned advanced = m_radar->advanceClock(seconds);
		m_clientFrames += advanced;
		// lane DEVPORT-8 (FALSEDEF-1): the control bar's under-attack blink counts client frames (RW 0x71C81A, the first call of ControlBar::update
		// RW 0x71FC08); client state only, so it runs while the logic worker is busy too
		for (unsigned i = 0; i < advanced; ++i)
		{
			m_bar->tickAttackFlash();
			m_messageLines.update(m_messageFrame); // lane CHAT-1: InGameUI::update's message expiry, once per client frame (S-5150: 30 a second)
		}
		if (m_heroSelect)
		{
			m_heroSelect->setClientFrame(m_clientFrames);
		}
	}
	if (!m_config.game.logicHeld()) // RENDERWAIT-1: the client window (or an idle worker)
	{
		++m_skippedUpdates;
		return;
	}
	const auto worldContext = enterContext(); // this world's stores for the whole call (see InGameHud.h)
	if (!m_booted)
	{
		return;
	}
	// lane RENDERWAIT-1: the movie presses that came while the logic was not held, in their order
	std::vector<std::function<void()>> deferred;
	deferred.swap(m_deferredPresses);
	for (std::function<void()> &f : deferred)
	{
		f();
	}
	// lane SELPERF-1: the parts' wall time (UpdateParts)
	using PartClock = std::chrono::steady_clock;
	auto partStart = PartClock::now();
	auto part = [&partStart](double &ms) {
		const auto now = PartClock::now();
		ms = std::chrono::duration<double, std::milli>(now - partStart).count();
		partStart = now;
	};
	m_input->update();
	// lane CHAT-1: the logic frame the message lines stamp and fade by; the GUI labels the translators and the control bar posted (InGameUI::message:
	// TheGameText's text of the label, the alternating colours)
	m_messageFrame = m_config.game.logic().getFrame();
	if (!m_input->ui().networkGame())
	{
		(void)m_input->ui().takeChatRequests(); // RW 0x441B7C: outside a LAN / online game the chat keys open nothing
	}
	// the labels are read, not taken: InGameUI::messages() stays the record the input tests and the radar's notices read
	const std::vector<std::string> &labels = m_input->ui().messages();
	if (m_messageLabelsSeen > labels.size())
	{
		m_messageLabelsSeen = 0; // the queue was taken by someone else (a test): start again at its head
	}
	for (; m_messageLabelsSeen < labels.size(); ++m_messageLabelsSeen)
	{
		const std::string &label = labels[m_messageLabelsSeen];
		std::u16string text;
		if (m_config.gameText && m_config.gameText->fetch(label, text))
		{
			m_messageLines.addMessageText(text, nullptr, m_messageFrame);
			++m_guiMessagesShown;
		}
		else
		{
			m_missingMessageLabels.push_back(label); // reported (the HUD state), never shown as the raw label
		}
	}
	const unsigned messageTicks = m_clientFrames - m_messageClientFrame;
	m_playerMessages.advanceClientTicks(m_config.game.logic().getFrame(), messageTicks);
	m_messageClientFrame = m_clientFrames;
	if (m_config.game.canObserve())
	{
		const auto snapshot = m_config.game.presentedSnapshot();
		if (snapshot)
		{
			m_input->ui().mirrorSelection(snapshot->observedSelection);
		}
	}
	part(m_updateParts.input);
	updateMouseoverTooltip(); // lane HOVER-2: after the translators set this frame's mouse-over hint
	// lane INPUT-1: the SPELL_STORE meta (the ` key): RW 0x71C6AF closes the open store, else opens it (the Palantir's powers button path)
	while (m_spellToggleSeen < m_input->ui().spellStoreToggles())
	{
		++m_spellToggleSeen;
		if (m_store)
		{
			closeSpellStore();
		}
		else
		{
			++m_storeRequests;
			m_storeError.clear();
			if (!openSpellStore(&m_storeError) && m_storeError.empty())
			{
				m_storeError = "the spell store did not open (no local player or no command store)";
			}
		}
	}
	while (m_diplomacySeen < m_input->ui().diplomacyRequests()) // lane INPUT-1: DIPLOMACY (Tab)
	{
		++m_diplomacySeen;
		if (m_palantirRef)
		{
			m_palantirRef->requestObjectives();
		}
	}
	m_bar->update();
	updateRallyPoint();
	if (m_bar->version() != m_hotkeyVersion)
	{
		m_hotkeyVersion = m_bar->version();
		registerHotkeys();
	}
	part(m_updateParts.bar);
	if (m_ownedWindows)
	{
		m_wm->update((int)(seconds * 1000.0));
	}
	part(m_updateParts.windows);
	m_palantirRef->setViewportSize(m_windowW, m_windowH);
	// lane HUD-2: the local side and the control bar's context the Palantir's update reads (AptPalantir::syncLocal, PalantirCommandUI.h). INFERENCE: the context
	// drawable is the selection's only object; a multiple selection hands NULL, as ZH's ControlBar does for its multi-select context (the RotWK context rules,
	// RW 0x944390 .. 0x9450B3, were not read)
	AptPalantir::LocalState local;
	if (Player *p = m_config.game.players().getLocalPlayer())
	{
		const PlayerTemplate *pt = p->getPlayerTemplate();
		local.evil = pt && pt->m_evil;
		local.faction = !p->getSide().empty() ? p->getSide() : (pt && pt->m_playableSide ? pt->m_side : std::string());
		// lane HUD-5: what Palantir::Impl::UpdatePlayerStats reads (RW 0x6D5C0F; AptPalantir::syncPlayerStats)
		const PlayerScience &sc = p->science();
		local.havePlayer = true;
		local.skillPoints = sc.getSkillPoints();
		local.rankLevel = sc.getRankLevel();
		local.purchasePoints = sc.getSciencePurchasePoints();
		local.skillPointsNext = sc.getSkillPointsLevelUp();
		local.skillPointsThis = sc.getSkillPointsLevelDown();
		local.storeOpen = m_store != nullptr;
		// ControlBar RW 0x71FA12 (BFME2 decomp ControlBar.cpp, tier A): button i of the player's purchase set has a science the player does not
		// own, has the prerequisites of and can pay for (RW 0x5FED5B). INFERENCE (S-923): the set is the template's PurchaseScienceCommandSet(MP), as the store's
		const CommandSet *set = (pt && TheCommandStore)
			? TheCommandStore->findCommandSet(sc.mode().skirmishOrMultiplayer ? pt->m_purchaseScienceCommandSetMP : pt->m_purchaseScienceCommandSet)
			: nullptr;
		for (int i = 0; set && TheScienceStore && i < 20; ++i)
		{
			const CommandButton *b = set->getCommandButton(i);
			if (!b || b->m_science.empty())
			{
				continue;
			}
			const ScienceType st = TheScienceStore->getScienceFromInternalName(b->m_science.front());
			local.purchasable[i] = st != SCIENCE_INVALID && !sc.hasScience(st) && TheScienceStore->playerHasRootPrereqsAndCanPurchase(sc, st, sc.mode().skirmishOrMultiplayer);
		}
	}
	const std::vector<ObjectID> &selected = m_input->ui().selected();
	local.context = true;
	local.contextObject = selected.size() == 1 ? selected.front() : (ObjectID)INVALID_ID;
	local.commandSet = m_bar->commandSetName();
	local.portrait = PalantirCommandUI::portraitFor(m_input->context(), local.contextObject, selected);
	{
		// lane HUD-5: the rank interface (RW 0x9305CE) and its game texts
		const PalantirCommandUI::RankInfo rank = PalantirCommandUI::rankInfoFor(m_input->context(), local.contextObject, selected);
		local.rankType = rank.type;
		local.rank = rank.rank;
		local.rankProgress = rank.progress;
		local.rankLabelFormat = loadScreenU16ToUtf8(fetchOrMissing(m_config.gameText, "APT:RankLabel"));
		local.timeRemainingText = loadScreenU16ToUtf8(fetchOrMissing(m_config.gameText, "APT:PalantirTimeRemaining"));
	}
	// RW 0x930970: feed the existing Palantir update the context object's cost section.
	const auto cost = PalantirCommandUI::costModifierInfo(m_input->context(), local.contextObject);
	local.costVisible = cost.visible;
	local.costUpgradeDiscount = cost.upgradeDiscount;
	local.costAmount = cost.amount;
	if (cost.visible) // RW 0x92FCD9
	{
		local.costLabelFormat = loadScreenU16ToUtf8(fetchOrMissing(m_config.gameText, cost.label));
	}
	m_palantirRef->setLocalState(local);
	updateHud6(local.contextObject, local.faction, seconds); // lane HUD-6: the side bar's gate, the radial bubbles, the help box (InGameHudHud6.cpp)
	m_palantirRef->sync(*m_bar);
	{
		// lane CAMPUI-1: the objectives flag (RW 0x6D7647) and the scripts' button flashes (RW 0x6D72DF)
		std::vector<bool> shown;
		for (const MissionObjective &o : m_config.game.logic().missionObjectives().objectives())
		{
			shown.push_back(o.shown);
		}
		const int mode = m_config.game.logic().economy().context().gameMode;
		m_palantirRef->syncObjectiveFlash(shown, mode != EconomyContext::MODE_SKIRMISH && mode != EconomyContext::MODE_LAN && mode != EconomyContext::MODE_INTERNET,
			m_objectivesScreenOpen);
		m_palantirRef->tickFlashTimers(seconds);
	}
	syncSpellBook();
	updateRadiusCursor();
	updateResourceFeedback(); // lane OWNERFIX-2
	part(m_updateParts.palantir);
	// lane UI-4: the hero bar (RW 0x92CF64 in the Palantir's update); its object list follows the logic once per logic frame (INFERENCE, S-2521)
	if (m_heroSelect)
	{
		const unsigned frame = m_config.game.logic().getFrame();
		if (frame != m_heroTrackFrame)
		{
			m_heroTrackFrame = frame;
			const unsigned loads = m_config.game.snapshotLoads();
			m_heroSelect->trackObjects(loads != m_heroTrackLoads);
			m_heroTrackLoads = loads;
		}
		m_heroSelect->update();
		if ((m_heroSelect->attached() && m_heroSelect->selectAllShown()) != m_heroHotkeysSelectAll)
		{
			registerHotkeys();
		}
	}
	part(m_updateParts.heroes);
	// lane HUD-5: the drawable decorations of this frame (RW 0x679129 and the lists it fills), from the live game (the logic is idle here)
	if (!m_iconSettings.text)
	{
		m_iconSettings.text = m_config.gameText;
	}
	const std::set<ObjectID> selectedSet(selected.begin(), selected.end());
	// lane ZOOM-1: the shroud test of the icons reads the presented snapshot (what the device draws)
	const std::shared_ptr<const LogicSnapshot> iconSnap = m_config.game.presentedSnapshot();
	m_iconSettings.snapshot = iconSnap.get();
	m_iconSettings.shroudDrawn = iconSnap && iconSnap->shroud && iconSnap->shroud->displayed;
	presentBeacons(); // lane CHAT-1
	presentUpgradeComplete(); // RW 0x8A2080 .. 0x8A223B: the issuing player's feedback after upgrade completion
	m_iconSettings.groupInfo = m_haveGroupInfo ? &m_groupInfo : nullptr;
	m_iconSettings.metrics = m_hud6Metrics ? m_hud6Metrics : &m_hud6DefaultMetrics;
	m_iconUI.build(m_config.game.logic(), m_config.game.drawables(), m_config.view, m_iconSettings, selectedSet, m_input->ui().mouseoverObject(), m_iconOps);
	updateFloatingText(m_config.view, m_iconSettings.shroudDrawn);
	m_iconSettings.snapshot = nullptr; // the frame's snapshot goes with this frame
	part(m_updateParts.icons);
	// lane UI-4: the selection markers (RW 0x67580E / 0x86F4EE / 0x4B2A9B, GameClient/SelectionDecals.h) on the client clock
	// lane SELPERF-1: the list follows the logic and the selection (members join, die and level up only in a logic frame); a render frame between moves the
	// markers with their drawables and runs the throb (RefreshSelectionDecals: the same list BuildSelectionDecals would give)
	const unsigned logicFrame = m_config.game.logic().getFrame();
	if (logicFrame != m_decalLogicFrame || selected != m_decalSelection || !(m_decalSettings == m_decalBuiltSettings) || m_decalLogic != &m_config.game.logic())
	{
		const int observed = m_config.game.observedPlayer();
		const Player *viewPlayer = observed >= 0 ? m_config.game.players().getNthPlayer(observed) : m_config.game.players().getLocalPlayer();
		BuildSelectionDecals(m_config.game.logic(), &m_config.game.drawables(), viewPlayer, selected, m_decalSettings,
			m_clientFrames, m_selectionDecals);
		m_decalLogicFrame = logicFrame;
		m_decalSelection = selected;
		m_decalBuiltSettings = m_decalSettings;
		m_decalLogic = &m_config.game.logic();
		++m_decalBuilds;
		markRaisedSelectionDecals();
		++m_decalVersion;
	}
	else if (m_clientFrames != m_decalClientFrame && RefreshSelectionDecals(&m_config.game.drawables(), m_decalSettings, m_clientFrames, m_selectionDecals))
	{
		// lane SELPERF-1: once a client frame (30 a second of render time), as RadiusDecal::update runs (BFME2 decomp RadiusDecal.cpp: the throb counts
		// client frames); INFERENCE: the markers follow their drawables at that rate too (retail draws at FramesPerSecondLimit 30, S-456)
		markRaisedSelectionDecals();
		++m_decalVersion;
	}
	m_decalClientFrame = m_clientFrames;
	part(m_updateParts.decals);
	updateRadarEvents();
	// lane DEVPORT-8 (FALSEDEF-1): RW 0x6D9BF3's control bar blink (RW 0x71C7E4), which the radar asked for through InGameUI::requestAttackFlash
	for (unsigned n = m_input->ui().takeAttackFlashes(); n > 0; --n)
	{
		++m_attackFlashRequests;
		m_bar->startAttackFlash();
	}
	part(m_updateParts.radar);
}

// lane PLAY-3 (owner's play session: no box while dragging the left button). TARGET FACTS, W3DInGameUI::drawSelectionRegion RW 0x48ECF4 (W3DInGameUI
// vtable RW 0xBDD9B0 slot +0x1E0, the class W3DGameClient's createInGameUI RW 0x44BD28 builds): without InGameUI + 0x924 it calls the
// display's RW 0x48E83A (beginImageDraw, slot +0xE0 drawOpenRect, endImageDraw) with x = region.lo.x, y = region.lo.y, width = hi.x - lo.x,
// height = hi.y - lo.y (each converted with cvtsi2ss), the line width float RW 0xBD889C = 2.0 and the colour 0xBBFFBB33. The region is InGameUI's
// m_dragSelectRegion (+0x2C, BFME2 decomp InGameUIInputModes.cpp beginAreaSelectHint), which SelectionTranslator RW 0x83C29E feeds through the area
// select hint message (0xB0) once the pointer moved more than Mouse.ini DragTolerance from the press (RW 0x83CB57-0x83CB7A). NOT PORTED (stop
// S-3301): the branch with InGameUI + 0x924 set (Ctrl held at the press, RW 0x83CA72: TheKeyboard's modifiers & 0xC), which collects pointer points
// (RW 0x6A091A) and draws them as a polyline (RW 0x48ED1B-0x48ED90) and selects through RW 0x6A0A5E
bool InGameHud::selectionRegionOp(const InGameUI &ui, IconUIOp &out)
{
	if (!ui.hasAreaSelectHint())
	{
		return false;
	}
	const IRegion2D &r = ui.areaSelectHint();
	out = IconUIOp();
	out.kind = IconUIOp::OPEN_RECT;
	out.x = (float)r.lo.x;
	out.y = (float)r.lo.y;
	out.w = (float)(r.hi.x - r.lo.x);
	out.h = (float)(r.hi.y - r.lo.y);
	out.width = 2.0f;         // RW 0xBD889C
	out.color = 0xBBFFBB33u;  // RW 0x48EDAD
	return true;
}

// lane RADAR-1: the radar's events (Radar.h): the local player's attacked objects (RW 0x67B4B7), the events' end (RW 0x6D8E2B), then
// W3DRadar::drawEvents (RW 0x44DE58) for the picture the device drew last (the events end in the radar's update, Radar::advanceClock) and the Palantir's pings; the window pixels go to the movie's stage units
// (RW 0x6D5AD9: the Apt player's scale)
// lane HOVER-2: RW 0x69F637's tool tip (MouseoverTooltip.h) for the object under the pointer; over the HUD, while scrolling or selecting, while a script
// has the input off (DISABLE_INPUT: no pointer, InGameUI::applyScriptInput) and with no object the request is empty (INFERENCE S-7187: ZH's window manager
// clears it on every mouse event before createMouseoverHint runs).
// The object: ZH's Mouse::createStreamMessages appends MSG_RAW_MOUSE_POSITION in every client frame ("basic position messages are always created"), so
// the selection translator's hover pick (RW 0x83CC13) follows an object that moves under a still pointer. The port posts the position only when the
// pointer moves (S-137), so the tool tip picks again here each frame with the translator's rule (HudObjects::pickForHover; a dead object only when
// ALWAYS_SELECTABLE)
void InGameHud::updateMouseoverTooltip()
{
	InGameUI &ui = m_input->ui();
	UnicodeString text;
	if (m_pointerSeen && !m_modal && ui.getInputEnabled() && !ui.scriptMouseHidden() && !ui.isScrolling() && !ui.isSelecting() &&
		!isOverGui(m_pointerX, m_pointerY))
	{
		GameLogic &logic = m_config.game.logic();
		const Object *obj = HudObjects::pickForHover(m_input->context(), { m_pointerX, m_pointerY });
		if (obj && HudObjects::isEffectivelyDead(*obj) && !obj->isKindOfName("ALWAYS_SELECTABLE"))
		{
			obj = nullptr;
		}
		if (obj)
		{
			MouseoverTooltip::Inputs in;
			in.localPlayer = m_config.game.players().getLocalPlayer();
			in.networkGame = ui.networkGame();
			in.debugAI = m_debugAI;
			in.haveDebugAI = m_haveDebugAI;
			const ICoord2D pixel{ m_pointerX, m_pointerY };
			in.groundUnderPointer = [this, &logic, pixel](Coord3D &out) { return m_config.view.screenToTerrain(pixel, logic, out); };
			MouseoverTooltip::Result r = MouseoverTooltip::compose(*obj, logic, m_config.gameText, in);
			text = r.text;
			m_mouseoverUnported.insert(r.unported.begin(), r.unported.end());
		}
	}
	m_mouseoverTooltip = text;
	m_wm->setWorldTooltip(text);
}

void InGameHud::updateRadarEvents()
{
	m_radar->updateEvaPositions(m_config.game.logic().getFrame(), AudioApi::currentEva()); // S-1674: what Space jumps through
	// What a logic frame writes (an object's radar attack frame, the scripts' event notices) is read once per logic frame.
	// noteAttacks walks every live object; that walk does not change while one logic frame stands. The client-frame ping work below stays every render frame.
	// A write can land after this logic frame was already sampled (a hit or a script notice between the present and the next logic step, which is how
	// the radar tests post them). GameLogic::radarLogicWrites() bumps on those writes, and the sample is read again.
	const unsigned radarLogicFrame = m_config.game.logic().getFrame();
	// noteAttacks keeps only the local player's attacks, so a change of local player (an observer's view, a scenario's set_local_player) reads again.
	const std::uint32_t radarLogicWrites = m_config.game.logic().radarLogicWrites();
	const Player *radarLocalPlayer = m_config.game.logic().players().getLocalPlayer();
	if (radarLogicFrame != m_radarLogicFrame || radarLogicWrites != m_radarLogicWrites || radarLocalPlayer != m_radarLocalPlayer)
	{
		m_radarLogicFrame = radarLogicFrame;
		m_radarLogicWrites = radarLogicWrites;
		m_radarLocalPlayer = radarLocalPlayer;
		m_radar->noteAttacks(m_config.game.logic()); // the logic is idle here (update's gate)
		m_radar->noteLogicEvents(m_config.game.logic()); // lane BACKLOG3 (S-2452): the scripts' and the dozer's events
	}
	m_config.game.drawables().updateRadarMarkers(*m_radar); // RW 0x8CE116: the crates' markers stand where their drawables do
	int pic[4];
	if (!m_palantirRef || !m_radar->picture(pic))
	{
		return;
	}
	std::vector<Radar::PingCall> calls;
	m_radar->drawEvents(pic[0], pic[1], pic[2], pic[3], calls);
	AptStageMapping m;
	m.windowW = (float)m_windowW;
	m.windowH = (float)m_windowH;
	for (const Radar::PingCall &c : calls)
	{
		if (c.kind == Radar::PingCall::Create)
		{
			m_palantirRef->createRadarPing(c.id, c.name);
		}
		else if (c.kind == Radar::PingCall::Move)
		{
			float sx, sy;
			m.windowToStage(c.x, c.y, sx, sy);
			m_palantirRef->moveRadarPing(c.id, sx, sy);
		}
		else
		{
			m_palantirRef->fadeOutRadarPing(c.id);
		}
	}
}



// ---- lane SPELL-2 ------------------------------------------------------------------------------------------------------------------------------
void InGameHud::send(const std::vector<GameMessage> &msgs)
{
	// lane OWNERFIX-1 (review: a spell aimed before DISABLE_INPUT still cast during the cutscene): the HUD's own messages enter the stream like the control bar's
	// (ControlBar::processCommandUI appends to TheMessageStream), so the CommandTranslator's input guard (RW 0x81F8F2 .. 0x81F979) is the one door every command
	// passes; they reach the command list in this call, as before
	if (msgs.empty())
	{
		return;
	}
	for (const GameMessage &m : msgs)
	{
		m_input->submit(m);
	}
	m_input->flush();
}

// lane SPELL-4 (GameClient/RadiusCursor.h). While a spell book power waits for its target, each update is one createCommandHint of RotWK (RW 0x6A3B77 for a
// pending command with a RadiusCursorType): the pointer is hidden (cursor 0, None) and setRadiusCursor (RW 0x6A077A) makes the button's template's decal
// once (the radius is the power's RadiusCursorRadius, the player the spell book's controller) and colours it by the hint: valid (0xAE) when the power may
// be cast at the terrain point under the pointer (InGameSpellBookModel::targetValid, RW 0x6A4260), else invalid (0xAF); then handleRadiusCursor /
// RadiusDecal::update move it there and throb it on the client clock. Over a window no hint comes (the translators do not see the pointer): the decal
// keeps its place and colour. The command's end clears the decal and gives the pointer back (setGUICommand RW 0x69B398: Arrow, then setRadiusCursorNone).
// the money texts (GameClient/FloatingText.h): every income payment logged since the last frame becomes a GUI:AddCash text in its owner's colour (alpha 0xE6),
// the list steps once per client frame, and its visible records join the icon ops (drawn with the drawables' decorations)
void InGameHud::updateFloatingText(const TacticalView &view, bool shroudDrawn)
{
	GameLogic &logic = m_config.game.logic();
	const Economy &economy = logic.economy();
	if (m_incomeLogic != &logic)
	{
		// a new game (or a loaded one): what its log already holds is not shown
		m_incomeLogic = &logic;
		m_incomeSeen = economy.incomePayments();
		m_floatingText.clear();
	}
	const unsigned long long paid = economy.incomePayments();
	if (paid > m_incomeSeen)
	{
		const auto &log = economy.incomeLog();
		const size_t fresh = (size_t)std::min<unsigned long long>(paid - m_incomeSeen, log.size());
		const std::u16string format = fetchOrMissing(m_config.gameText, "GUI:AddCash");
		for (size_t i = log.size() - fresh; i < log.size(); ++i)
		{
			const Economy::IncomeEvent &e = log[i];
			const Player *owner = m_config.game.players().getNthPlayer(e.playerIndex);
			if (!owner || e.amount <= 0)
			{
				continue;
			}
			Coord3D pos = e.textPos;
			// BFME2 AutoDepositUpdate.cpp: "add a little z to make it show up above the unit".
			// Presentation offset: the income log keeps the simulation position unchanged.
			if (e.textAnchor == Economy::IncomeEvent::TEXT_RAISED_10) pos.z += 10.0f;
			if (e.textAnchor == Economy::IncomeEvent::TEXT_GEOMETRY_TOP)
			{
				// TerrainResourceBehavior: the text sits on the geometry's top (getMaxHeightAbovePosition); a template whose geometry does not parse
				// shows no text and is reported (no default height)
				auto it = m_floatingTextHeights.find(e.templateName);
				if (it == m_floatingTextHeights.end())
				{
					const ThingTemplate *tt = logic.things().findTemplate(e.templateName);
					try
					{
						if (!tt)
						{
							throw std::logic_error("the template is not loaded");
						}
						it = m_floatingTextHeights.emplace(e.templateName, ObjectGeometry::maxHeightAbovePosition(ObjectGeometry::shapesOf(*tt))).first;
					}
					catch (const std::exception &ex)
					{
						const std::string error = e.templateName + " geometry: " + ex.what();
						if (std::find(m_floatingTextErrors.begin(), m_floatingTextErrors.end(), error) == m_floatingTextErrors.end())
						{
							m_floatingTextErrors.push_back(error);
						}
						continue;
					}
				}
				pos.z += it->second;
			}
			const std::string n = std::to_string(e.amount);
			const std::string text = loadScreenU16ToUtf8(UnitHelpSource::format(format, { std::u16string(n.begin(), n.end()) }));
			m_floatingText.add(text, pos, (owner->getPlayerColor() & 0xFFFFFFu) | 0xE6000000u, m_clientFrames);
		}
		m_incomeSeen = paid;
	}
	m_floatingText.update(m_clientFrames);
	const int observed = m_config.game.observedPlayer();
	const Player *viewer = observed >= 0 ? m_config.game.players().getNthPlayer(observed) : m_config.game.players().getLocalPlayer();
	const ShroudManager *shroud = logic.shroud();
	m_floatingText.ops(
		[&view](const Coord3D &p, float &x, float &y) {
			ICoord2D s;
			if (!view.worldToScreen(p, s))
			{
				return false;
			}
			x = (float)s.x;
			y = (float)s.y;
			return true;
		},
		[&](const Coord3D &p) {
			// drawn only on a cell CLEAR for the viewing player (InGameUI_drawFloatingText.cpp), while the shroud is drawn
			return !shroudDrawn || !shroud || !viewer || shroud->getStatusAt(viewer->getPlayerIndex(), p.x, p.y) == CELLSHROUD_CLEAR;
		},
		m_iconOps);
}

void InGameHud::updateResourceFeedback()
{
	// lane OWNERFIX-2 (GameClient/TerrainResourceFeedback.h): the placement feedback while a building waits for its site (InGameUI::handleBuildPlacements),
	// the claim outlines and decals while a TerrainResourceClientBehavior shows its feedback (GameClient/TerrainResourceClientBehavior.h)
	GameLogic &logic = m_config.game.logic();
	const Player *local = m_config.game.players().getLocalPlayer();
	const int me = local ? local->getPlayerIndex() : -1;
	const InGameUI &ui = m_input->ui();
	TerrainResourceClaimUsers &users = m_config.game.drawables().resourceClaimUsers();
	users.releaseWhere([&logic](ObjectID id) {
		const Object *o = logic.findObjectByID(id);
		return !o || HudObjects::isEffectivelyDead(*o);
	});
	m_resourceFeedback.updateSelection(logic, me, users.count());
	const ThingTemplate *pending = ui.isPlacing() && ui.placeHasGhost() ? logic.things().findTemplate(ui.placeBuildTemplate()) : nullptr;
	const std::u16string format = pending ? fetchOrMissing(m_config.gameText, "GUI:TerrainResourcePercentageClaimable") : std::u16string();
	m_resourceFeedback.updatePlacement(logic, me, pending, ui.placeLocation(), format, m_pointerX, m_pointerY);
}

void InGameHud::updateRadiusCursor()
{
	GameLogic &logic = m_config.game.logic();
	const InGameSpellBookModel::Button *spell = m_spellBar.targeting() ? m_spellBar.targetButton() : nullptr;
	const CommandButton *command = spell ? spell->button : m_input->ui().getGUICommand();
	// RW 0x6A3B77 handles the pending command's RadiusCursorType for both
	// spell-book and selected-object powers. Hero powers enter GUI command
	// mode through ControlBar::processCommandUI, rather than m_spellBar.
	if (!spell && command && (command->m_command != GUI_COMMAND_SPECIAL_POWER || !command->hasOption(COMMAND_OPTION_NEED_TARGET_POS)))
	{
		command = nullptr;
	}
	const SpecialPowerTemplate *power = spell ? spell->power :
		(command && TheSpecialPowerStore ? TheSpecialPowerStore->findSpecialPowerTemplate(command->m_specialPowerName) : nullptr);
	Object *source = logic.findObjectByID(spell ? m_spellBar.book() : m_input->ui().firstSelected());
	Player *local = m_config.game.players().getLocalPlayer();
	// OWNERFIX-1: disabling input clears the decal immediately; a pending
	// command can show it again when input is enabled.
	if (!command || !power || !source || !local || !m_input->ui().getInputEnabled())
	{
		m_radiusPickCache.valid = false;
		if (m_radiusCursor.active() || m_targetingCursor)
		{
			m_radiusCursor.clear();
			m_targetingCursor = false;
			m_input->ui().hintCursor(MouseCursorName::Arrow);
		}
		return;
	}
	auto verdictAt = [&](const Coord3D &where) {
		if (spell) return m_spellBar.targetVerdict(logic, where);
		return ActionManager::canDoSpecialPowerAtLocation(*source, where, power, command->m_options) ? InGameSpellBookModel::Target::VALID : InGameSpellBookModel::Target::INVALID;
	};
	auto pickAndVerdict = [&](bool &outHit, Coord3D &outAt, InGameSpellBookModel::Target &outVerdict) {
		Coord3D origin{}, dir{};
		const bool hasRay = m_config.view.screenToRay(ICoord2D{ m_pointerX, m_pointerY }, origin, dir);
		const unsigned frame = logic.getFrame();
		const bool spellReady = spell ? spell->ready : false;
		const ObjectID sourceId = source->getID();
		const bool isSpell = spell != nullptr;
		const RadiusPickCache &c = m_radiusPickCache;
		if (hasRay && c.valid && c.logic == &logic && c.spell == isSpell && c.spellReady == spellReady && c.source == sourceId
			&& c.power == power && c.options == command->m_options && c.frame == frame
			&& c.pointerX == m_pointerX && c.pointerY == m_pointerY
			&& c.rayOrigin.x == origin.x && c.rayOrigin.y == origin.y && c.rayOrigin.z == origin.z
			&& c.rayDir.x == dir.x && c.rayDir.y == dir.y && c.rayDir.z == dir.z)
		{
			outHit = c.hit;
			outAt = c.at;
			outVerdict = c.verdict;
			return;
		}
		Coord3D w{};
		outHit = hasRay && TacticalView::rayToTerrain(origin, dir, logic, w);
		outAt = outHit ? w : Coord3D{};
		outVerdict = outHit ? verdictAt(w) : InGameSpellBookModel::Target::INVALID;
		m_radiusPickCache.valid = hasRay;
		m_radiusPickCache.hit = outHit;
		m_radiusPickCache.spell = isSpell;
		m_radiusPickCache.spellReady = spellReady;
		m_radiusPickCache.logic = &logic;
		m_radiusPickCache.source = sourceId;
		m_radiusPickCache.power = power;
		m_radiusPickCache.options = command->m_options;
		m_radiusPickCache.frame = frame;
		m_radiusPickCache.pointerX = m_pointerX;
		m_radiusPickCache.pointerY = m_pointerY;
		m_radiusPickCache.rayOrigin = origin;
		m_radiusPickCache.rayDir = dir;
		m_radiusPickCache.at = outAt;
		m_radiusPickCache.verdict = outVerdict;
	};
	m_targetingCursor = true;
	if (command->m_radiusCursor.empty())
	{
		// RW 0x6A3D2A .. 0x6A3D60: no radius template, use the command's
		// valid/invalid pointer. The existing empty-name inference is S-4640.
		m_radiusCursor.clear();
		if (m_pointerSeen && !isOverGui(m_pointerX, m_pointerY))
		{
			bool hit = false;
			Coord3D w{};
			InGameSpellBookModel::Target verdict = InGameSpellBookModel::Target::INVALID;
			pickAndVerdict(hit, w, verdict);
			if (hit)
			{
				const std::string &name = verdict != InGameSpellBookModel::Target::INVALID ? command->m_cursorName : command->m_invalidCursorName;
				m_input->ui().hintCursor(name.empty() ? std::string(MouseCursorName::Target) : name);
			}
		}
		return;
	}
	Coord3D at = m_radiusCursor.decal().position;
	bool valid = m_radiusCursor.active() ? m_radiusCursor.decal().valid : true;
	bool hinted = false;
	if (m_pointerSeen && !isOverGui(m_pointerX, m_pointerY))
	{
		bool hit = false;
		Coord3D w{};
		InGameSpellBookModel::Target verdict = InGameSpellBookModel::Target::INVALID;
		pickAndVerdict(hit, w, verdict);
		if (hit)
		{
			at = w;
			valid = verdict != InGameSpellBookModel::Target::INVALID;
			hinted = true;
		}
	}
	// RW 0x6A077A: the radius belongs to the command's source object: the
	// spell book or the selected unit, and uses that object's controller.
	Player *controller = source->getControllingPlayer();
	m_radiusCursor.set(command->m_radiusCursor, m_radiusTemplates.find(command->m_radiusCursor), power->getFinalOverride()->getRadiusCursorRadius(), controller != nullptr,
		controller == local, controller ? controller->getPlayerColor() : 0u, valid);
	if (hinted)
	{
		m_input->ui().hintCursor(MouseCursorName::None);
	}
	m_radiusCursor.update(at, m_clientFrames, m_decalSettings.drawIconUI);
}

// RW 0x9312B9's slot pass: the spell book command set's visible buttons in order. INFERENCE (S-923): ControlBar::getCommandAvailability (RW 0x942733) for a
// SPELL_BOOK button is taken as: hidden (3) while none of the power's sciences is owned; disabled (4) when the power cannot be used; not ready (5, with the
// recharge percent) while it recharges; else available (1): _up, or _static for a NONPRESSABLE button
void InGameHud::syncSpellBook()
{
	Player *local = m_config.game.players().getLocalPlayer();
	std::vector<AptPalantir::SpellSlot> slots;
	if (local && TheCommandStore && m_spellBar.refresh(*TheCommandStore, m_config.game.logic(), *local))
	{
		for (const InGameSpellBookModel::Button &b : m_spellBar.buttons())
		{
			if (!b.owned || (int)slots.size() >= AptPalantir::kSpellSlots)
			{
				continue;
			}
			AptPalantir::SpellSlot sl;
			sl.image = b.image;
			sl.buttonIndex = b.index;
			if (!b.usable)
			{
				sl.state = AptPalantir::SPELL_DISABLED;
			}
			else if (!b.ready)
			{
				sl.state = AptPalantir::SPELL_NOT_READY;
				sl.timer = b.percent;
			}
			else
			{
				sl.state = (b.button && (b.button->m_options & 0x10000000u)) ? AptPalantir::SPELL_STATIC : AptPalantir::SPELL_UP;
			}
			slots.push_back(sl);
		}
	}
	m_palantirRef->syncSpellBook(slots);
	if (m_store)
	{
		if (!isBfme1Data(m_config.fs))
		{
			m_store->setViewportSize(m_windowW, m_windowH);
		}
		// lane SPELL-3 (S-923 inference): the store's update (RW 0x822E43) runs only after the movie stepped a frame in this update. Its SetLayout swaps the
		// SpellStore's Buttons clip when the movie next steps; SetSpellButtonState sent before that step reached the Spell<n> clips being replaced, the new
		// ones started their fade-in without a targetState and fell through into _disabled (dead to clicks), and the state cache never sent them again. A
		// render frame shorter than the movie's 33 ms made that happen (test_spell_book_hud.cpp, the uneven render rate case); retail's client frame steps
		// the movie at each of its updates (INFERENCE)
		if (m_wm->lastAptSteps() > 0)
		{
			m_store->update();
		}
		if (m_store->closing())
		{
			closeSpellStore();
		}
	}
}

void InGameHud::registerHotkeys()
{
	// lane INPUT-1: ControlBar::setControlCommand (RW 0x71CF3E, the call RW 0x71D139 -> RW 0x75AE14) registers an action per command window with the character after the '&' of the button's translated
	// TextLabel (RW 0x75A7CB / 0x75A67F); the arc's windows, then the side bar's (INFERENCE: the window order)
	std::vector<HotKeyTranslator::Entry> entries;
	auto add = [&](const std::vector<ControlBarButton> &buttons, bool inPalantir) {
		for (const ControlBarButton &b : buttons)
		{
			if (b.state == ButtonState::Hidden || b.textLabel.empty() || !m_config.gameText)
			{
				continue;
			}
			std::u16string text;
			if (!m_config.gameText->fetch(b.textLabel, text))
			{
				continue;
			}
			const char32_t key = HotKeyTranslator::hotkeyOf(text);
			if (key == 0)
			{
				continue;
			}
			HotKeyTranslator::Entry e;
			e.key = key;
			e.slot = b.slot;
			// Arm on key-down so the targeting cursor and the next click agree.
			e.onPress = b.button && b.button->m_command == GUI_COMMAND_ATTACK_MOVE;
			e.inPalantir = inPalantir;
			e.availability = (b.state == ButtonState::Enabled || b.state == ButtonState::Active) ? HotKeyTranslator::Availability::Enabled
																								  : HotKeyTranslator::Availability::Disabled;
			entries.push_back(e);
		}
	};
	add(m_bar->palantirButtons(), true);
	add(m_bar->sideButtons(), false);
	add(m_bar->offBarButtons(), false); // lane INPUT-1 r2: every command window registers (the horde's Attack Move: "&Attack Move", the A key)
	// lane UI-4: the hero bar's keys (InGameHeroSelectInterface: NonCommand_SelectNearestBuilder from its ctor, NonCommand_SelectAllHeroes while the select-all
	// button shows, RW 0x92C0A2 / 0x92C1F2): the character after '&' of the command button's TextLabel (RW 0x75A7CB)
	if (m_heroSelect && TheCommandStore && m_config.gameText)
	{
		m_heroHotkeysSelectAll = m_heroSelect->attached() && m_heroSelect->selectAllShown();
		auto addAction = [&](const char *button, bool onPress, std::function<bool()> run) {
			const CommandButton *b = TheCommandStore->findCommandButton(button);
			std::u16string text;
			if (!b || b->m_textLabel.empty() || !m_config.gameText->fetch(b->m_textLabel.front(), text))
			{
				return;
			}
			HotKeyTranslator::Entry e;
			e.key = HotKeyTranslator::hotkeyOf(text);
			if (e.key == 0)
			{
				return;
			}
			e.availability = HotKeyTranslator::Availability::Enabled;
			e.run = std::move(run);
			e.onPress = onPress;
			entries.push_back(e);
		};
		addAction("NonCommand_SelectNearestBuilder", true, [this]() {
			m_heroSelect->selectNearestBuilder(false);
			return true;
		});
		if (m_heroHotkeysSelectAll)
		{
			addAction("NonCommand_SelectAllHeroes", false, [this]() {
				m_heroSelect->selectAllHeroes();
				return true;
			});
		}
	}
	m_input->hotKeyTranslator().setEntries(std::move(entries));
}

bool InGameHud::pressSpell(int buttonIndex)
{
	Player *local = m_config.game.players().getLocalPlayer();
	if (!local || !m_input->ui().getInputEnabled()) // lane OWNERFIX-1 (INFERENCE, S-4964): a press starts no aim and casts nothing while a script has the input off
	{
		return false;
	}
	std::vector<GameMessage> out;
	const bool ok = m_spellBar.press(buttonIndex, local->getPlayerIndex(), out);
	send(out);
	return ok;
}

// lane OWNERFIX-1: RW 0x7BC586 (DISABLE_INPUT) / RW 0x7BC5E9 (ENABLE_INPUT); see InGameUI::applyScriptInput
void InGameHud::scriptInput(bool enable)
{
	auto ctx = enterContext();
	// the input flag and its edge, the pointer, the selection; then (disabling) the control bar's help provider (RW 0x8076CD), then the LookAt flags (RW 0x83AB5D)
	m_input->scriptInput(enable, [this]() {
		m_helpBox.dropProvider();
		m_input->noteScriptStep("controlBarHelpProvider");
	});
}

bool InGameHud::openSpellStore(std::string *error)
{
	if (m_store)
	{
		return true;
	}
	Player *local = m_config.game.players().getLocalPlayer();
	if (!local || !TheCommandStore)
	{
		if (error)
		{
			*error = !local ? "the spell store needs a local player" : "the spell store needs a command store";
		}
		return false;
	}
	auto store = std::make_unique<AptSpellStore>(*m_wm, *m_shellRef);
	if (store->level() < 0)
	{
		if (error)
		{
			*error = "SpellStore.apt was refused a window slot";
		}
		return false;
	}
	if (!store->bind(*TheCommandStore, m_config.game.logic(), *local, m_config.gameText, error))
	{
		return false;
	}
	if (!isBfme1Data(m_config.fs))
	{
		store->setViewportSize(m_windowW, m_windowH);
	}
	m_store = std::move(store);
	return true;
}

void InGameHud::cancelSpellStore()
{
	if (m_store)
	{
		// RW 0x8234C8: Escape resets (0x823484) before closing (0x82289A); Enter and grave only close.
		m_store->reset();
		closeSpellStore();
	}
}

void InGameHud::closeSpellStore()
{
	if (!m_store)
	{
		return;
	}
	send(m_store->takePurchases()); // RW 0x8232ED: the pending purchases go to the logic as the store goes
	for (const std::string &e : m_store->model().errors())
	{
		if (std::find(m_errors.begin(), m_errors.end(), e) == m_errors.end())
		{
			m_errors.push_back(e);
		}
	}
	m_store.reset();
}

bool InGameHud::radarDrawn() const
{
	const Player *local = m_config.game.players().getLocalPlayer();
	return m_radar->drawn(local && local->hasRadar());
}

bool InGameHud::radarSquare(float out[4])
{
	if (!m_booted || !m_palantirRef)
	{
		return false;
	}
	const std::uint64_t epoch = m_wm->apt().visualEpoch();
	if (!m_radarClipCached || m_radarClipEpoch != epoch)
	{
		m_radarClipFound = m_wm->apt().findNativePlaceholder("AptPalantir::RenderRadar", m_radarClipMatrix, m_radarClipBounds);
		m_radarClipEpoch = epoch;
		m_radarClipCached = true;
	}
	if (!m_radarClipFound)
	{
		return false;
	}
	AptStageMapping m;
	m.windowW = (float)m_windowW;
	m.windowH = (float)m_windowH;
	float lo[2] = { 1e9f, 1e9f }, hi[2] = { -1e9f, -1e9f };
	const float xs[2] = { m_radarClipBounds[0], m_radarClipBounds[2] }, ys[2] = { m_radarClipBounds[1], m_radarClipBounds[3] };
	for (int i = 0; i < 2; ++i)
	{
		for (int j = 0; j < 2; ++j)
		{
			float sx, sy, wx, wy;
			m_radarClipMatrix.apply(xs[i], ys[j], sx, sy);
			m.stageToWindow(sx, sy, wx, wy);
			lo[0] = std::min(lo[0], wx);
			lo[1] = std::min(lo[1], wy);
			hi[0] = std::max(hi[0], wx);
			hi[1] = std::max(hi[1], wy);
		}
	}
	// lane HUD-2: the picture's rectangle inside the clip (W3DRadar RW 0x6D89F2), where the device draws it
	if (!m_radar->ready())
	{
		return false;
	}
	int ul[2], lr[2];
	m_radar->drawRect((int)lo[0], (int)lo[1], (int)(hi[0] - lo[0]), (int)(hi[1] - lo[1]), ul, lr);
	out[0] = (float)ul[0];
	out[1] = (float)ul[1];
	out[2] = (float)lr[0];
	out[3] = (float)lr[1];
	return lr[0] - ul[0] > 1 && lr[1] - ul[1] > 1;
}

bool InGameHud::radarClick(HudInput::Button button, int x, int y, int timeMs)
{
	(void)timeMs;
	float sq[4];
	if (!radarSquare(sq) || (float)x < sq[0] || (float)x > sq[2] || (float)y < sq[1] || (float)y > sq[3] || !m_radar->ready())
	{
		return false;
	}
	if (!m_input->ui().getInputEnabled())
	{
		return true; // lane OWNERFIX-1 (INFERENCE, S-4964): the radar is the radar window's click, which moves neither the view nor the selection while a script has the input off
	}
	if (!radarDrawn()) // lane RADAR-1: LeftHUDInput's gate (RW 0x803CF2)
	{
		return true; // MSG_HANDLED: the click is the radar window's, nothing happens
	}
	const int size = 128;
	const float kx = (float)size / (sq[2] - sq[0]), ky = (float)size / (sq[3] - sq[1]);
	float wx, wy;
	if (!m_radar->click(((float)x - sq[0]) * kx, ((float)y - sq[1]) * ky, size, wx, wy))
	{
		return true;
	}
	const Coord3D world{ wx, wy, m_config.game.logic().getGroundHeight(wx, wy) };
	if (button == HudInput::Button::Left)
	{
		m_config.view.lookAt(world);
	}
	else if (button == HudInput::Button::Right && m_bar->sourceObject() != INVALID_ID && m_input->commandTranslator().areSelectedObjectsControllable())
	{
		m_input->commandTranslator().issueRadarMove(world);
		m_input->update();
	}
	return true;
}

bool InGameHud::radarPoint(int x, int y, bool &hasPoint, float &wx, float &wy)
{
	hasPoint = false;
	float sq[4];
	if (!radarSquare(sq) || (float)x < sq[0] || (float)x > sq[2] || (float)y < sq[1] || (float)y > sq[3])
	{
		return false;
	}
	if (!m_radar->ready() || !m_radar->drawn(false)) // radarClick's gates: a radar that shows nothing maps no point
	{
		return true;
	}
	const int size = 128;
	const float kx = (float)size / (sq[2] - sq[0]), ky = (float)size / (sq[3] - sq[1]);
	hasPoint = m_radar->click(((float)x - sq[0]) * kx, ((float)y - sq[1]) * ky, size, wx, wy);
	return true;
}

bool InGameHud::commandContentAt(int x, int y)
{
	AptStageMapping m;
	m.windowW = (float)m_windowW;
	m.windowH = (float)m_windowH;
	float sx, sy;
	m.windowToStage((float)x, (float)y, sx, sy);
	AptButtonInst *b = m_wm ? m_wm->apt().input().hitTestButtons(sx, sy) : nullptr;
	bool arc = false;
	int slot = -1;
	return b && m_palantirRef && m_palantirRef->contentSlotAt(b->targetPath(), arc, slot);
}

bool InGameHud::isOverGui(int x, int y)
{
	if (m_broadcastClean)
	{
		return m_booted && m_wm->capturesMouse();
	}
	if (hud6OverGui(x, y)) // lane HUD-6: the radial bubbles
	{
		return true;
	}
	float sq[4];
	if (radarSquare(sq) && (float)x >= sq[0] && (float)x <= sq[2] && (float)y >= sq[1] && (float)y <= sq[3])
	{
		return true;
	}
	AptStageMapping m;
	m.windowW = (float)m_windowW;
	m.windowH = (float)m_windowH;
	float sx, sy;
	m.windowToStage((float)x, (float)y, sx, sy);
	// lane OPTS-5: a shell screen over the whole stage (Options.apt) takes every press (WindowManager::capturesMouse)
	return m_booted && (m_wm->capturesMouse() || m_wm->apt().input().hitTestButtons(sx, sy) != nullptr);
}

void InGameHud::setModal(bool modal)
{
	const auto worldContext = enterContext(); // this world's stores for the whole call (see InGameHud.h)
	if (modal && !m_modal)
	{
		m_input->cancelHeld(); // what began before the menu opened ends with it
	}
	m_modal = modal;
}

void InGameHud::mouseMove(int x, int y, int keyState)
{
	m_keyState = keyState;
	const auto worldContext = enterContext(); // this world's stores for the whole call (see InGameHud.h)
	AptStageMapping m;
	m.windowW = (float)m_windowW;
	m.windowH = (float)m_windowH;
	float sx, sy;
	m.windowToStage((float)x, (float)y, sx, sy);
	if (m_booted && (!m_broadcastClean || m_wm->capturesMouse()))
	{
		m_wm->postMouseMove(sx, sy);
	}
	if (!m_broadcastClean && !m_modal)
	{
		hud6MouseMove(x, y); // lane HUD-6
	}
	m_pointerX = x; // lane SPELL-4: the radius cursor follows the pointer (InGameUI::handleRadiusCursor reads TheMouse + 0x4F0C)
	m_pointerY = y;
	m_pointerSeen = true;
	if (m_modal)
	{
		return; // lane OPTS-6: the menus' movies saw the pointer; the world did not (no edge scroll, no hover pick)
	}
	m_input->mouseMove(x, y, keyState);
}

void InGameHud::mouseButton(HudInput::Button button, bool down, int x, int y, int keyState, int timeMs, bool doubleClick)
{
	m_keyState = keyState;
	const auto worldContext = enterContext(); // this world's stores for the whole call (see InGameHud.h)
	if (m_modal)
	{
		// lane OPTS-6: a press goes to the menus' movies (their buttons, gadgets and the ones the quit menu sits over: nothing of the game); a release too
		if (m_booted && button == HudInput::Button::Left)
		{
			m_wm->setPressButton(0);
			m_wm->postMouseButton(down);
		}
		return;
	}
	const bool over = isOverGui(x, y);
	if (m_broadcastClean && !over)
	{
		m_input->mouseButton(button, down, x, y, keyState, timeMs, doubleClick, false);
		return;
	}
	if (hud6MouseButton(button, down, x, y)) // lane HUD-6: a radial bubble took the press (the world sees neither it nor its release)
	{
		m_input->mouseButton(button, down, x, y, keyState, timeMs, doubleClick, true);
		return;
	}
	// lane SPELL-2: a spell book power waiting for its target takes the next left click on the ground (cast there). lane SPELLRC-1: the right button is not
	// taken here: its press goes to the world like any other (a right drag scrolls the camera with the power still waiting, RotWK's LookAt translator), and a
	// right click (not dragged) cancels the power in the GUI command translator (RW 0x83D7AD, InGameHud's hook) without ordering a move. Before, the right
	// press cancelled the power and was swallowed: no RMB scroll while a spell book power was aimed (the owner, 2026-10-22)
	if (m_spellBar.targeting() && down && !over && !m_store && m_input->ui().getInputEnabled()) // lane OWNERFIX-1: the aim waits while a script has the input off
	{
		if (button == HudInput::Button::Left)
		{
			Coord3D world;
			ICoord2D pixel{ x, y };
			Player *local = m_config.game.players().getLocalPlayer();
			if (local && m_config.view.screenToTerrain(pixel, m_config.game.logic(), world))
			{
				// lane SPELL-4: RW 0x81EAD3 -> 0x81EBE9: an invalid location issues nothing and the targeting goes on
				if (!m_spellBar.targetValid(m_config.game.logic(), world))
				{
					return;
				}
				std::vector<GameMessage> out;
				m_spellBar.clickWorld(world, local->getPlayerIndex(), out);
				send(out);
			}
			return;
		}
	}
	if (down && over && radarClick(button, x, y, timeMs))
	{
		m_input->mouseButton(button, down, x, y, keyState, timeMs, doubleClick, true); // the world sees neither the press nor its release
		return;
	}
	if (m_booted && button == HudInput::Button::Left && (over || !down))
	{
		m_wm->setPressButton(0); // lane AUTOCAST-1: RW 0x83EE14 writes TheAptWindowManager + 0x318 before it posts
		m_wm->postMouseButton(down);
	}
	// lane AUTOCAST-1: RW 0x83EE14 posts a right press into the Apt as well (+ 0x318 = 2); INFERENCE (S-3460): only over a command button content of the
	// Palantir, the one press handler here that tells the buttons apart (retail's other handlers test + 0x318 themselves)
	if (m_booted && button == HudInput::Button::Right && ((down && over && commandContentAt(x, y)) || (!down && m_rightPosted)))
	{
		m_wm->setPressButton(2);
		m_wm->postMouseButton(down);
		m_rightPosted = down;
	}
	m_input->mouseButton(button, down, x, y, keyState, timeMs, doubleClick, over);
}

void InGameHud::mouseWheel(int delta, int x, int y)
{
	const auto worldContext = enterContext(); // this world's stores for the whole call (see InGameHud.h)
	if (m_modal || isOverGui(x, y))
	{
		if (m_booted)
		{
			m_wm->postMouseWheel(delta);
		}
		return;
	}
	m_input->mouseWheel(delta, x, y);
}

void InGameHud::key(int keyCode, int keyState, char32_t character)
{
	m_keyState = keyState;
	const auto worldContext = enterContext(); // this world's stores for the whole call (see InGameHud.h)
	// A key pressed in a modal menu belongs to that menu, not the game's held-key
	// state. setModal cancels the keys already down, but without this gate a key
	// pressed *after* opening the menu remains held when the menu closes.
	if (m_modal)
	{
		return;
	}
	m_input->key(keyCode, keyState, character);
}

std::vector<std::string> InGameHud::stops() const
{
	std::vector<std::string> out = m_input->stops();
	out.push_back("[S-6101] player message log: BFME2 recovered six-entry message, positioning and fade routines ported; independent RotWK display-routine verification remains outstanding");
	out.push_back(DrawablePick::stopLine()); // lane QA-1: the HUD's pick is the drawn-model ray test, not S-284's geometry volumes
	for (const std::string &l : MouseoverTooltip::acceptanceStops()) // lane HOVER-2
	{
		out.push_back(l);
	}
	for (const std::string &u : m_mouseoverUnported)
	{
		out.push_back("[S-7187] met: " + u);
	}
	out.push_back("[S-1201] context commands (lane QA-1): a click with a builder on our rising structure is MSG_RESUME_CONSTRUCTION, on our damaged finished structure "
				  "MSG_DO_REPAIR (CommandTranslator::evaluateContextCommand), by ZH ActionManager::canResumeConstructionOf / canRepairObject (a DOZER of the same player); "
				  "RotWK's ActionManager checks and the order of its context checks are not read");
	out.push_back("[S-1202] hotkeys (lane QA-1): E (SELECT_MATCHING_UNITS) selects the selection's templates on the screen, else across the map (RotWK handler RW 0x69B9C8: "
				  "screen, then map; the donor ZH selectUnitsMatchingCurrentSelection supplies the bodies); H (VIEW_HOME_BASE) looks at the local player's best structure by RW 0x81FD5B -> "
				  "0x6AC722 (a command centre, the lowest id, else the costliest); not identified: the status bits 0 and 3 of + 0x458 the walk skips (bit 0 taken as destroyed) and "
				  "the look-at argument");
	out.push_back("[S-4640] radius cursor (lane SPELL-4): InGameUI's RadiusCursorTemplate decal of a targeted spell-book or selected-unit ground power (RW 0x6A077A / 0x732DE7 / "
				  "0x732926 / 0x73232B); handleRadiusCursor's radar pixel and shroud second pass are not ported (the view's terrain point), the spiral branch and "
				  "the radius > 110 flag are not used; the cursor and resource overlays composite on terrain and upward opaque object faces (S-2522), a presentation extension with retail receiver parity unverified");
	out.push_back(TerrainResourceFeedback::stopLine()); // lane OWNERFIX-2
	out.push_back("[S-5032] placement ghost decal shadows (lane OWNERFIX-2): the ghost draws its model state's SHADOW_ALPHA_DECAL / SHADOW_ADDITIVE_DECAL "
				  "(a well's / statue's area of effect) with the selection decals (lane PLACEDECAL-1) at ShadowOpacityPeak; an additive one is added (lane ECOCIRCLE-2); the "
				  "_DYNAMIC types' opacity fade, addShadow's LOD gate and every other drawable's decal shadow are not ported (S-3304)");
	out.push_back(InGameUI::scriptInputStopLine()); // lane OWNERFIX-1
	out.push_back("[S-3301] drag selection (lane PLAY-3): a left drag with Ctrl held at the press is RotWK's point-list selection (InGameUI + 0x924, RW 0x83CA72; "
				  "points RW 0x6A091A, polyline RW 0x48ED1B, selection RW 0x6A0A5E), not ported: it draws and selects the plain box");
	for (const std::string &l : ControlBar::acceptanceStops())
	{
		out.push_back(l);
	}
	for (const std::string &l : AptPalantir::acceptanceStops())
	{
		out.push_back(l);
	}
	for (const std::string &l : aptImageModeStops()) // community PR #37
	{
		out.push_back(l);
	}
	for (const std::string &l : UnitVoiceResponse::acceptanceStops())
	{
		out.push_back(l);
	}
	for (const std::string &l : Radar::acceptanceStops())
	{
		out.push_back(l);
	}
	for (const std::string &l : PalantirCommandUI::acceptanceStops())
	{
		out.push_back(l);
	}
	for (const std::string &l : CursorAcceptanceStops())
	{
		out.push_back(l);
	}
	for (const std::string &l : WeaponSetToggle::acceptanceStops()) // lane HUD-4
	{
		out.push_back(l);
	}
	hud6Stops(out); // lane HUD-6
	return out;
}

void InGameHud::addPlayerMessageText(const std::u16string &text)
{
	m_playerMessages.add(text, m_config.game.logic().getFrame()); // lane CHEAT-1: the label handler's own call, with the text itself
}
// ---- lane CHAT-1: the multiplayer beacon's presentation ----------------------------------------------------------------------------------------------

void InGameHud::showMessageLabel(const std::string &label, const std::u16string *argument)
{
	std::u16string text;
	if (!m_config.gameText || !m_config.gameText->fetch(label, text))
	{
		m_missingMessageLabels.push_back(label);
		return;
	}
	m_messageLines.addMessageText(argument ? InGameChat::formatLine(text, *argument) : text, nullptr, m_messageFrame);
	++m_guiMessagesShown;
}

void InGameHud::presentUpgradeComplete()
{
	// RW 0x8A2080 .. 0x8A223B: the issuing player's feedback after upgrade completion
	const Player *local = m_config.game.players().getLocalPlayer();
	for (const GameLogic::UpgradeCompleteNotice &n : m_config.game.logic().upgradeCompleteNotices())
	{
		if (n.seq <= m_upgradeCompleteNoticeSeen)
		{
			continue;
		}
		m_upgradeCompleteNoticeSeen = n.seq;
		if (!local || local->getPlayerIndex() != n.playerIndex || !n.upgrade)
		{
			continue;
		}

		// RW 0x8A2094 .. 0x8A211C: format "UPGRADE:UpgradeComplete" with upgrade's DisplayName (+0x28)
		// Missing label yields MISSING: '<label>' (RW 0x6E7AC0 / GameTextSource::fetchOrMissing)
		const std::u16string formatStr = fetchOrMissing(m_config.gameText, "UPGRADE:UpgradeComplete");
		const std::u16string nameStr = fetchOrMissing(m_config.gameText, n.upgrade->m_displayName);
		const std::u16string messageText = InGameChat::formatLine(formatStr, nameStr);
		m_messageLines.addMessageText(messageText, nullptr, m_messageFrame);
		++m_guiMessagesShown;

		// RW 0x8A213F .. 0x8A2212: audio / Eva feedback
		bool feedbackPlayed = false;
		if (n.upgrade->m_researchCompleteEvaEvent != -1)
		{
			AudioApi::reportEva(n.upgrade->m_researchCompleteEvaEvent, &n.position);
			feedbackPlayed = true;
		}
		if (!n.upgrade->m_researchSound.empty())
		{
			AudioApi::playSoundForObject(n.upgrade->m_researchSound, n.producerID, n.playerIndex);
			feedbackPlayed = true;
		}
		if (!feedbackPlayed)
		{
			// RW 0x8A21C9: default Eva event 4 (EVA_UPGRADE_COMPLETE, "UpgradeComplete")
			AudioApi::reportEva(4, &n.position);
		}
		if (!n.upgrade->m_unitSpecificSound.empty())
		{
			AudioApi::playSoundForObject(n.upgrade->m_unitSpecificSound, n.producerID, n.playerIndex);
		}
	}
}

void InGameHud::presentBeacons()
{
	// RW 0x77C634's client half, per notice, by the local player's relationship to the placer (the object itself is the logic's, the same on every peer):
	//   * FAILED (no beacon template, or the placer is defeated): "GUI:BeaconPlacementFailed" and MiscAudio BeaconPlacementFailed on every client;
	//   * TOO_MANY: the same text "GUI:TooManyBeacons" and sound for the placer only;
	//   * PLACED, the local player allied to the placer (getRelationship of the local player's team, ALLIES) or an observer: InGameUI vslot 0x4C of
	//     "GUI:BeaconPlaced" formatted with the placer's display name (+ 0x38), MiscAudio BeaconPlacedSound (a "ui player" event: the placer's own client
	//     plays it, INFERENCE from ZH's shouldPlayLocally), a radar event of type 0 for 4 s at the beacon, the EVA BeaconDetected (RW 0x5DD9EE) when the
	//     local player is an ally and not the placer; otherwise the beacon is hidden on this screen (BeaconClientUpdate::hideBeacon RW 0x8CDC11).
	GameLogic &logic = m_config.game.logic();
	const Player *local = m_config.game.players().getLocalPlayer();
	for (const GameLogic::BeaconNotice &n : logic.beaconNotices())
	{
		if (n.seq <= m_beaconNoticeSeen)
		{
			continue;
		}
		m_beaconNoticeSeen = n.seq;
		const Player *placer = m_config.game.players().getNthPlayer(n.playerIndex);
		if (!placer || !local)
		{
			continue;
		}
		switch (n.kind)
		{
		case GameLogic::BeaconNotice::FAILED:
			++m_beaconStats.failed;
			showMessageLabel("GUI:BeaconPlacementFailed", nullptr);
			m_input->ui().requestMiscSound("BeaconPlacementFailed");
			break;
		case GameLogic::BeaconNotice::TOO_MANY:
			if (placer == local)
			{
				++m_beaconStats.tooMany;
				showMessageLabel("GUI:TooManyBeacons", nullptr);
				m_input->ui().requestMiscSound("BeaconPlacementFailed");
			}
			break;
		case GameLogic::BeaconNotice::PLACED:
		{
			++m_beaconStats.placed;
			m_beaconObjects.insert(n.object);
			if (placer->getRelationship(local->getDefaultTeam()) == ALLIES || local->isObserver())
			{
				const std::string &utf8 = placer->getPlayerDisplayName();
				std::u16string name;
				for (std::size_t i = 0; i < utf8.size();)
				{
					unsigned char c = (unsigned char)utf8[i];
					char32_t cp = c;
					int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
					cp = extra == 3 ? (c & 0x07) : extra == 2 ? (c & 0x0F) : extra == 1 ? (c & 0x1F) : c;
					for (int k = 1; k <= extra && i + (size_t)k < utf8.size(); ++k)
					{
						cp = (cp << 6) | ((unsigned char)utf8[i + (size_t)k] & 0x3F);
					}
					i += (size_t)extra + 1;
					if (cp > 0xFFFF)
					{
						name.push_back((char16_t)(0xD800 + ((cp - 0x10000) >> 10)));
						name.push_back((char16_t)(0xDC00 + ((cp - 0x10000) & 0x3FF)));
					}
					else
					{
						name.push_back((char16_t)cp);
					}
				}
				showMessageLabel("GUI:BeaconPlaced", &name);
				if (placer == local)
				{
					m_input->ui().requestMiscSound("BeaconPlacedSound");
				}
				if (m_radar)
				{
					m_radar->createEvent(n.position, 0, 4.0f); // RW 0x6D98FA: type 0, 4 s
				}
				if (placer != local && local->getRelationship(placer->getDefaultTeam()) == ALLIES)
				{
					AudioApi::reportEva("BeaconDetected", &n.position); // RW 0x5DD9EE (index 1)
				}
			}
			else
			{
				m_input->ui().setClientHidden(n.object, true);
				++m_beaconStats.hidden;
			}
			break;
		}
		}
	}
	// Wave 2 (#642): EvaAnnounceClientCreate announcements for newly created drawables
	m_config.game.drawables().updateEvaAnnouncements(logic, local, m_config.game.presentedSnapshot().get());
	// BeaconClientUpdate (RW 0x8CDCE9) once per logic frame: a shown beacon's minimap pulse, a hidden one stays hidden (the drawable may come later)
	const std::uint32_t frame = logic.getFrame();
	if (frame == m_beaconPulseFrame || m_beaconObjects.empty())
	{
		return;
	}
	m_beaconPulseFrame = frame;
	for (auto it = m_beaconObjects.begin(); it != m_beaconObjects.end();)
	{
		const ObjectID id = *it;
		if (!logic.findObjectByID(id))
		{
			m_input->ui().setClientHidden(id, false);
			it = m_beaconObjects.erase(it);
			continue;
		}
		++it;
		Drawable *d = m_config.game.drawables().findByObject(id);
		if (!d)
		{
			continue;
		}
		for (const std::unique_ptr<DrawableModule> &m : d->clientModules())
		{
			BeaconClientUpdate *b = dynamic_cast<BeaconClientUpdate *>(m.get());
			if (!b)
			{
				continue;
			}
			if (m_input->ui().isClientHidden(id))
			{
				if (!b->hidden())
				{
					b->hideBeacon();
					d->setClientHidden(true);
				}
			}
			else if (b->pulseDue(frame) && m_radar)
			{
				m_radar->createEvent(*d->getPosition(), 6, b->pulseSeconds()); // type 6: PingBeacon
				++m_beaconStats.pulses;
			}
		}
	}
}

// lane SELWALL-1: each selection decal's `raised` (SelectionDecals.h): the floor of its terrain part is the terrain's height at the decal's place (RotWK RW
// 0x50C4DE .. 0x50C569: max(getLayerHeight(x, y, GROUND), the bridge's height + 1 or -100 without one); the port has no terrain bridges (S-161), so the
// terrain alone). The logic is held here (RENDERWAIT-1: the HUD update runs in the held frame), so its terrain is read directly
void InGameHud::markRaisedSelectionDecals()
{
	MarkRaisedSelectionDecals(m_selectionDecals, m_config.game.logic());
}
