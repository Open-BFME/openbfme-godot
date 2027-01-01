// OpenBFME. GPL-3.0.
//
// AptSpellStore. See GameClient/GUI/AptScreens/AptSpellStore.h for the target facts. Lane SPELL-2.

#include "GameClient/GUI/AptScreens/AptSpellStore.h"
#include "GameClient/GUI/AptEditionRules.h"

#include "Common/Player.h"
#include "Common/PlayerScience.h"
#include "Common/PlayerTemplate.h"
#include "GameClient/ControlBarCommands.h"
#include "GameClient/GUI/GameTextSource.h"
#include "GameClient/GUI/LoadScreenInfo.h"
#include "GameLogic/GameLogic.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace
{
// RW 0x822903
int spellIndex(const std::string &arg)
{
	if (std::strncmp(arg.c_str(), "Spell", 5) != 0)
	{
		return -1;
	}
	return std::atoi(arg.c_str() + 5) - 1;
}
} // namespace

const char *AptSpellStore::stateName(int state)
{
	static const char *const kNames[] = { "_unused", "_disabled", "_disabled_level", "_already_purchased", "_purchased", "_active" }; // RW 0xC50BF8
	return state >= 0 && state <= 5 ? kNames[state] : "_unused";
}

AptSpellStore::AptSpellStore(WindowManager &windows, Shell &shell) : AptScreen(windows, shell, "SpellStore.apt", "AptSpellStore")
{
	for (int &s : m_state)
	{
		s = -1;
	}
	registerCommand("AptSpellStore::OnInitialized", [this](const std::string &) { // RW 0x82285B
		m_initialized = true;
		// lane B2SPELL-1: RW 0x82288A writes 0 ("_campaignGood"), as the constructor does (RW 0x82379A: + 0x2A4 = 0): a good campaign player's store
		// keeps the movie's own layout and is never sent SetLayout. The port's -1 sent SetLayout("_campaignGood"), after which the movie stood on the
		// "_campaignEvil" frames with every Spell<n> clip stopped mid fade-in, buttonless: the owner's blank, unclickable powers (10-30)
		m_layout = 0;
		m_points = -1;
		m_help = -1;
		m_helpShown = false;
		m_helpSent = false;
		for (int &s : m_state)
		{
			s = -1;
		}
	});
	registerCommand("AptSpellStore::OnClosed", [this](const std::string &) { m_closing = true; }); // RW 0x822A80
	registerCommand("AptSpellStore::OnBttnClose", [this](const std::string &) { // RW 0x82289A: the movie's Close plays its fade, OnClosed follows
		if (!m_closing)
		{
			std::string error;
			this->windows().invokeASAt(this->level(), "", "Close", {}, nullptr, &error);
			m_closing = true;
			hideInGameBackground(); // lane INGAMEBG-1: RW 0x8228E6 .. 0x8228F6
		}
	});
	registerCommand("AptSpellStore::OnBttnReset", [this](const std::string &) { reset(); }); // RW 0x823484
	registerCommand("AptSpellStore::OnBttnSpell", [this](const std::string &arg) { // RW 0x8235A5
		m_lastSpellArg = arg;
		click(spellIndex(arg));
	});
	registerCommand("AptSpellStore::OnRollOverBttnSpell", [this](const std::string &arg) { rollOver(spellIndex(arg)); }); // RW 0x82292E
	registerCommand("AptSpellStore::OnRollOutBttnSpell", [this](const std::string &arg) { rollOut(spellIndex(arg)); });   // RW 0x822954
	// RW 0x822974: the extern InputEnabled answers true outside a paused campaign (the game kind 6 / shell + 0x16 test: a skirmish answers true)
	registerProvider("AptSpellStore::InputEnabled", [](const std::string &, std::string &value, bool setting) {
		if (!setting)
		{
			value = "1";
		}
		return true;
	});
	// lane INGAMEBG-1: the constructor ends with the in-game background (RW 0x823AFB .. 0x823B09: + 0x2A3, set to 1 above, -> RW 0x6230B6(2),
	// ShowInGameBackground, and + 0x2A3 = 0), as the quit menu's and the objectives'
	windows.setBackground(2);
	m_backgroundHidden = false;
}

AptSpellStore::~AptSpellStore()
{
	hideInGameBackground(); // lane INGAMEBG-1: the destructor RW 0x8232ED (RW 0x823383 .. 0x823394), when the close button did not
}

void AptSpellStore::hideInGameBackground()
{
	// RW 0x82289A / 0x8232ED: once, RW 0x622C88(0) (HideInGameBackground "0", its fade) and + 0x2A3 = 1
	if (!m_backgroundHidden)
	{
		windows().hideBackground(false);
		m_backgroundHidden = true;
	}
}

void AptSpellStore::setViewportSize(int width, int height)
{
	AptSpriteInst *root = windows().apt().level(level());
	if (!root || !root->timelineFile || width < 1 || height < 1)
	{
		return;
	}
	const float stageWidth = (float)root->timelineFile->width;
	const float stageHeight = (float)root->timelineFile->height;
	if (stageWidth <= 0.0f || stageHeight <= 0.0f)
	{
		return;
	}
	const float scale = AptWidescreen::correction(stageWidth, stageHeight, width, height, m_squeeze.of(root->timelineFile));
	const float tx = stageWidth * 0.5f * (1.0f - scale);
	bool changed = false;
	if (root->viewportTransform.a != scale || root->viewportTransform.tx != tx)
	{
		root->viewportTransform.a = scale;
		root->viewportTransform.tx = tx;
		changed = true;
	}
	// Presentation correction: SpellStore.apt's Title.instance1 contains the stage-wide
	// banner and translucent shade. Keep that backdrop at its authored stage width;
	// the title plate, text and the View3D power globe keep the proportional mapping.
	AptCharacterInst *title = root->childByName("Title");
	AptSpriteInst *titleSprite = title ? title->asSprite() : nullptr;
	AptCharacterInst *backdrop = titleSprite ? titleSprite->childByName("instance1") : nullptr;
	if (backdrop)
	{
		const AptMatrix parent = root->matrix.concat(title->matrix);
		const AptMatrix next = parent.inverse(nullptr).concat(root->viewportTransform.inverse(nullptr)).concat(parent);
		const AptMatrix &cur = backdrop->viewportTransform;
		if (cur.a != next.a || cur.b != next.b || cur.c != next.c || cur.d != next.d || cur.tx != next.tx || cur.ty != next.ty)
		{
			backdrop->viewportTransform = next;
			changed = true;
		}
	}
	if (changed)
	{
		windows().apt().markVisualDirty();
	}
}

bool AptSpellStore::bind(const CommandStore &commands, GameLogic &logic, Player &player, const GameTextSource *gameText, std::string *error)
{
	m_logic = &logic;
	m_player = &player;
	m_text = gameText;
	if (!m_model.open(commands, logic, player, error))
	{
		return false;
	}
	// RW 0x822B4B .. 0x822BA9: the cost records of the 20 buttons (the images are read from the model by the HUD's RenderImage clips)
	for (const SpellStoreModel::Button &b : m_model.buttons())
	{
		windows().setAptText("APT:Spell" + std::to_string(b.index + 1) + "Cost", std::to_string(b.cost));
	}
	return true;
}

int AptSpellStore::computeLayout() const
{
	if (!m_player)
	{
		return 0;
	}
	if (m_player->science().mode().skirmishOrMultiplayer)
	{
		return 2; // RW 0x822DDE
	}
	const PlayerTemplate *pt = m_player->getPlayerTemplate();
	if (pt && pt->m_evil)
	{
		const bool angmar = m_logic && AptEditionRules::spellStoreHasAngmarLayout(m_logic->edition()) && pt->getName() == "FactionAngmar";
		return angmar ? 3 : 1; // RW 0x822E1A (a name compare in the binary); BFME2 0x83C933 has no Angmar case
	}
	return 0;
}

void AptSpellStore::rollOver(int index)
{
	if (index >= 0 && index < SpellStoreModel::MAX_BUTTONS)
	{
		m_help = index;
		m_helpSent = false; // RW 0x822949: + 0x359 = 0
	}
}

void AptSpellStore::rollOut(int index)
{
	if (index >= 0 && index < SpellStoreModel::MAX_BUTTONS)
	{
		m_help = -1;
	}
}

bool AptSpellStore::click(int index)
{
	if (m_closing || index < 0 || index >= SpellStoreModel::MAX_BUTTONS)
	{
		return false;
	}
	return m_model.click(index);
}

void AptSpellStore::reset()
{
	if (!m_closing)
	{
		m_model.reset();
	}
}

std::vector<GameMessage> AptSpellStore::takePurchases()
{
	std::vector<GameMessage> out = m_model.close(); // RW 0x8232ED
	m_player = nullptr;
	return out;
}

std::string AptSpellStore::imageForClip(const std::string &clipPath) const
{
	const std::string key = "SpellStore.Buttons.Spell"; // RW 0x822B23: "SpellStore/Buttons/Spell%d"
	const size_t at = clipPath.find(key);
	if (at == std::string::npos || !m_model.isOpen())
	{
		return std::string();
	}
	const int n = std::atoi(clipPath.c_str() + at + key.size()) - 1;
	for (const SpellStoreModel::Button &b : m_model.buttons())
	{
		if (b.index == n)
		{
			return b.image;
		}
	}
	return std::string();
}

void AptSpellStore::update()
{
	if (!m_initialized || !m_player || !m_model.isOpen() || m_closing)
	{
		return;
	}
	const int layout = computeLayout();
	if (layout != m_layout)
	{
		std::string error;
		const char *name = (layout == 2 || layout == 3) ? "_multiplayer" : layout == 0 ? "_campaignGood" : "_campaignEvil";
		windows().invokeASAt(level(), "", "SetLayout", { name }, nullptr, &error); // RW 0x822EB6
		m_layout = layout;
		return;
	}
	m_model.refresh();
	const bool helpOn = m_help >= 0;
	if (helpOn != m_helpShown)
	{
		std::string error;
		windows().invokeASAt(level(), "", "ShowSpellHelpText", { helpOn ? "_on" : "_off" }, nullptr, &error); // RW 0x822F0A
		m_helpShown = helpOn;
	}
	if (helpOn && !m_helpSent)
	{
		for (const SpellStoreModel::Button &b : m_model.buttons())
		{
			if (b.index != m_help || !b.button)
			{
				continue;
			}
			std::u16string label, desc, disabled;
			if (m_text && !b.button->m_textLabel.empty())
			{
				m_text->fetch(b.button->m_textLabel.front(), label);
			}
			if (m_text && !b.button->m_descriptLabel.empty())
			{
				m_text->fetch(b.button->m_descriptLabel.front(), desc);
			}
			if (b.state == SpellStoreModel::STATE_LOCKED && m_text && m_text->fetch("TOOLTIP:ScienceDisabled", disabled)) // RW 0x822FFE .. 0x82307D
			{
				desc += u"\n";
				desc += disabled;
			}
			windows().setAptText("APT:SpellHelpText", loadScreenU16ToUtf8(label));
			windows().setAptText("APT:SpellDescription", loadScreenU16ToUtf8(desc));
		}
		m_helpSent = true;
	}
	const int points = m_model.points();
	if (points != m_points)
	{
		windows().setAptText("APT:SpellStoreSpellPoints", std::to_string(points)); // RW 0x82316B
		m_points = points;
	}
	for (int i = 0; i < SpellStoreModel::MAX_BUTTONS; ++i) // RW 0x8230AF .. 0x823262
	{
		int st = 0;
		for (const SpellStoreModel::Button &b : m_model.buttons())
		{
			if (b.index != i || b.science == SCIENCE_INVALID)
			{
				continue;
			}
			switch (b.state)
			{
				case SpellStoreModel::STATE_PURCHASED:
				case SpellStoreModel::STATE_PENDING:
					st = m_state[i] == 5 ? 4 : 3;
					break;
				case SpellStoreModel::STATE_AVAILABLE:
					st = 5;
					break;
				default:
					st = 1;
					break;
			}
		}
		if (st != m_state[i])
		{
			std::string error;
			windows().invokeASAt(level(), "", "SetSpellButtonState", { std::to_string(i + 1), stateName(st) }, nullptr, &error); // RW 0x8229B5
			m_state[i] = st;
		}
	}
}
