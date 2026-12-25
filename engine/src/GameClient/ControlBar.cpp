// OpenBFME. GPL-3.0.
// See ControlBar.h.

#include "GameClient/ControlBar.h"
#include "GameLogic/CommandAvailability.h"
#include "GameLogic/CreateAHeroSystem.h"
#include "Common/Upgrade.h"

#include "Common/BuildAssistant.h"
#include "Common/Player.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameClient/GUI/Gadgets.h"
#include "GameClient/GUI/Image.h"
#include "GameClient/HudObjects.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/GameMessage.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "Common/PlayerHeroList.h"
#include "Common/PlayerTemplate.h"
#include "Common/Thing/ThingFactory.h"
#include "Common/Science.h"
#include "Common/SpecialPower.h"
#include "GameLogic/Module/SpecialPowerModules.h"
#include "GameLogic/Object/Contain/OpenContainRuntime.h"
#include "GameLogic/Object/Contain/TransportContainRuntime.h"
#include "Common/Team.h"
#include "GameLogic/Module/CastleModules.h"
#include "GameLogic/Module/HeroAbilityModules.h"
#include "GameLogic/Module/StancesBehavior.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/Module/CastleModules.h"

#include <algorithm>

namespace
{
const char *kPaletteSize = nullptr;

int hotkeyOf(const std::string &)
{
	return 0; // the `&` accelerator of a label needs the game text: the HUD fills it when a text source is given
}
} // namespace

Object *ControlBar::castleOfMember(Object &obj)
{
	for (const std::unique_ptr<BehaviorModule> &m : obj.modules())
	{
		if (const CastleMemberBehavior *member = dynamic_cast<const CastleMemberBehavior *>(m.get())) // RW 0x68BDA5 by the name "CastleMemberBehavior"
		{
			return obj.logic().findObjectByID(member->castleId()); // RW 0x449681
		}
	}
	return nullptr;
}

// lane HERO-1 (S-850): RW 0x7810BC (BFME2 0x77DDAC), the button image of a hero record: a dead record (+ 0xB0, RW 0x7810CA .. 0x7810D5) returns its stored
// deadImage (+ 0x00, from RespawnUpdate::getDeadImage RW 0x8B33E4 / BFME2 0x8AF2DE or the Living World RW 0x6E2F9A; when MappedImageCollection is attached and
// does not have m_buttonImage, RW 0x8B348F .. 0x8B34B1 falls back to the template's ButtonImage); for a purchase record (!dead), Gandalf (GondorGandalf)
// without SCIENCE_GandalftheWhite shows HIGandalTheGrey, a Create-A-Hero (template + 0x11F & 0x40) its chosen subclass's image (custom screenshots remain
// unported), and otherwise the template's ButtonImage (RW 0x73CFEF)
std::string ControlBar::heroRecordImage(const HeroRecord &r, const Player &player)
{
	if (r.dead && !r.deadImage.empty() && (!m_ctx.images || m_ctx.images->findImageByName(r.deadImage)))
	{
		return r.deadImage;
	}
	if (!r.dead && r.templateName == "GondorGandalf" && TheScienceStore)
	{
		const ScienceType st = TheScienceStore->getScienceFromInternalName("SCIENCE_GandalftheWhite");
		if (st != SCIENCE_INVALID && !player.hasScience(st))
		{
			return "HIGandalTheGrey";
		}
	}
	// RW 0x7810BC's custom-hero branch uses the player's chosen record.
	// Until custom screenshots are supported, use its retail subclass button
	// image, consistent with CreateAHeroModels.inc rather than the wizard template.
	const ThingTemplate *tt = m_ctx.logic.things().findTemplate(r.templateName);
	static const int customHeroKind = ObjectTemplateInfoBuilder::kindOfIndex("CREATE_A_HERO");
	if (tt && customHeroKind >= 0 && MaskTest(ObjectTemplateInfoBuilder::build(*tt).kindOf, (unsigned)customHeroKind))
	{
		const CreateAHeroHero *hero = m_ctx.logic.createAHeroes().heroOf(player);
		const CreateAHeroSubClass *sub = hero && TheCreateAHeroSystem
			? TheCreateAHeroSystem->subClass(hero->classIndex, hero->subClassIndex) : nullptr;
		// RW 0x7810BC -> 0x61B2DF / 0x61B379 -> 0x61AF37.
		return sub && !sub->buttonImage.empty() ? sub->buttonImage : "BuildingNoArt";
	}
	if (tt)
	{
		for (const char *field : { "ButtonImage", "SelectPortrait" })
		{
			if (const FieldValue *v = tt->getFinalOverride()->findField(field))
			{
				if (const std::string *s = std::get_if<std::string>(v))
				{
					if (!s->empty())
					{
						return *s;
					}
				}
			}
		}
	}
	return std::string();
}

// lane DEVPORT-8 (FALSEDEF-1): RW 0x71C7E4 (see ControlBar.h)
void ControlBar::startAttackFlash()
{
	if (!m_flash.window)
	{
		return;
	}
	++m_flash.starts;
	m_flash.on = true;
	m_flash.count = 150;
	if (m_flash.windowEnabled)
	{
		setAttackWindowEnabled(false);
	}
}

// RW 0x71C81A (see ControlBar.h)
void ControlBar::tickAttackFlash()
{
	if (!m_flash.on || !m_flash.window)
	{
		return;
	}
	if (--m_flash.count < 1)
	{
		m_flash.on = false;
		setAttackWindowEnabled(true);
	}
	else if (m_flash.count % 15 == 0)
	{
		setAttackWindowEnabled(!m_flash.windowEnabled);
	}
}

void ControlBar::setAttackWindowEnabled(bool enabled)
{
	if (m_flash.windowEnabled != enabled)
	{
		++m_flash.toggles;
	}
	m_flash.windowEnabled = enabled;
}

// RW 0x6AAC52 (Player::isPlayerActive) for the local player: not an observer and not defeated (+ 0x35A / + 0x754 clear)
bool ControlBar::localPlayerActive(const Player *local)
{
	return local && !local->isObserver() && !local->isDefeated();
}

// lane OWNERFIX-3: updateContextCommand (RW 0x94397F .. 0x943B1E; BFME2 decomp ControlBarRappellerCount.cpp getCommandAvailability's caller, tier C) for an
// object that is not locally controlled (RW 0x68B749) while the local player is active (RW 0x6AAC52): every availability other than 0 (disabled), 3 (hidden)
// and 4 becomes 0 and the converted flag (bl, RW 0x943B18) keeps it from HIDE_WHILE_DISABLED; availability 0 disables the window (winEnable(false) and the
// grey-overlay status 0x80000000, RW 0x943C0E / 0x943C15), so the Palantir shows the "_disabled" clip with a grey image and the bubbles a grey image; the
// clock is not set for it ([ebp - 0xf], RW 0x943C7A), and the Palantir clip's update skips its auto-ability glow and its count (RW 0x9D2B49 -> 0x9D2D37).
// (Availability 4 is not distinguished from 0 in this model: both are Restricted, stop S-290's note in acceptanceStops.)
void ControlBar::foreignDisable(ControlBarButton &cb) const
{
	if (!m_foreignView || cb.state == ButtonState::Hidden)
	{
		return;
	}
	cb.state = ButtonState::Restricted;
	cb.timer = -1.0f;
	cb.autoAbility = false;
	cb.productionCount = 0;
}

// lane OWNERFIX-3: the count a command window shows (RW 0x729D9A, the update of a push button whose ShowProductionCount flag RW 0x7297CC set from
// CommandButton + 0x104 in setControlCommand RW 0x71CF3E; BFME2 decomp GadgetButtonSetText.cpp Rva00328354Update, tier B same-shape): 0 unless the button
// shows production counts and the object has a production interface and the button a template (RW 0x75D1DC, the final override's). With BuildUpgrades
// (+ 0x38, the upgrades' mask bits through TheUpgradeCenter RW 0x66F5E5 -> + 0x38, RW 0x75D176; any bit set, RW 0x444DCE) the queue entries whose + 0x30
// index is one of those bits (ProductionUpdate vslot 0x50, RW 0x8A0844); else the entries of type 1 (unit) or 3 (build index) (RW 0x729661) whose template
// the button's is equivalent to (RW 0x73D5C2 with the button's template as this) (vslot 0x48, RW 0x8A05F2). Entries, not units: a batch counts once
int ControlBar::productionCountOf(const CommandButton &b, const ProductionUpdateInterface *pu)
{
	const ThingTemplate *tt = b.getThingTemplate();
	if (!b.m_showProductionCount || !pu || !tt)
	{
		return 0;
	}
	std::vector<int> bits;
	for (const std::string &name : b.m_buildUpgrades)
	{
		if (const UpgradeTemplate *u = TheUpgradeCenter ? TheUpgradeCenter->findUpgrade(name) : nullptr)
		{
			bits.push_back(u->getMaskBit());
		}
	}
	int count = 0;
	for (const ProductionEntry *e = pu->firstProduction(); e; e = pu->nextProduction(e))
	{
		if (!bits.empty())
		{
			count += (e->value30 != -1 && std::find(bits.begin(), bits.end(), e->value30) != bits.end()) ? 1 : 0;
		}
		else if ((e->type == PRODUCTION_UNIT || e->type == PRODUCTION_BUILD_INDEX) && BuildAssistant::isEquivalentTo(tt, e->objectToProduce))
		{
			++count;
		}
	}
	return count;
}

// RW 0x71C62F
void ControlBar::setCommandBarBorderColors(Color build, Color action, Color upgrade, Color system, Color altered)
{
	m_borderBuildColor = build;     // +0x220
	m_borderActionColor = action;   // +0x224
	m_borderUpgradeColor = upgrade; // +0x228
	m_borderSystemColor = system;   // +0x22C
	m_borderAlteredColor = altered; // +0x230
}

// RW 0x7206D5
void ControlBar::setScheme(const ControlBarScheme *scheme)
{
	if (!scheme)
	{
		return;
	}
	m_schemeName = scheme->m_name;
	// RW 0x720712 .. 0x720727: passes border colors to setCommandBarBorderColors (RW 0x71C62F)
	setCommandBarBorderColors(
		scheme->m_buttonBorderBuildColor,
		scheme->m_buttonBorderActionColor,
		scheme->m_buttonBorderUpgradeColor,
		scheme->m_buttonBorderSystemColor,
		scheme->m_buttonBorderAlteredColor
	);
	m_commandBarBorderColor = scheme->m_commandBarBorderColor; // RW 0x720732 (+0x234)
}

// RW 0x71D350 / 0x721613
bool ControlBar::setSchemeByName(const std::string &name)
{
	const ControlBarSchemeStore *store = m_ctx.schemes ? m_ctx.schemes : TheControlBarSchemeStore;
	if (!store)
	{
		return false;
	}
	const ControlBarScheme *scheme = store->findScheme(name);
	if (scheme)
	{
		setScheme(scheme);
		return true;
	}
	return false;
}

// RW 0x7216B6
bool ControlBar::setSchemeBySide(const std::string &side)
{
	const ControlBarSchemeStore *store = m_ctx.schemes ? m_ctx.schemes : TheControlBarSchemeStore;
	if (!store)
	{
		return false;
	}
	const ControlBarScheme *scheme = store->findSchemeBySide(side);
	if (scheme)
	{
		setScheme(scheme);
		return true;
	}
	return false;
}

// RW 0x71C4F4
Color ControlBar::borderColorForType(int borderType, bool *draw) const
{
	switch (borderType)
	{
		case BUTTON_BORDER_BUILD:
			if (draw) *draw = true;
			return m_borderBuildColor;
		case BUTTON_BORDER_UPGRADE:
			if (draw) *draw = true;
			return m_borderUpgradeColor;
		case BUTTON_BORDER_ACTION:
			if (draw) *draw = true;
			return m_borderActionColor;
		case BUTTON_BORDER_SYSTEM:
			if (draw) *draw = true;
			return m_borderSystemColor;
		case BUTTON_BORDER_ALTERED:
			if (draw) *draw = true;
			return m_borderAlteredColor;
		case BUTTON_BORDER_NONE:
		default:
			if (draw) *draw = false;
			return 0x00FFFFFF; // WIN_COLOR_UNDEFINED
	}
}

// RW 0x71C4F4
void ControlBar::setCommandBarBorder(GameWindow *window, int borderType)
{
	if (!window)
	{
		return;
	}
	bool draw = false;
	Color color = borderColorForType(borderType, &draw);
	GadgetButtonSetBorder(window, color, draw);
}

// RW 0x71CF3E
void ControlBar::setControlCommand(GameWindow *window, const CommandButton *button)
{
	if (!window)
	{
		return;
	}
	if (button)
	{
		setCommandBarBorder(window, button->getButtonBorderType());
	}
	else
	{
		setCommandBarBorder(window, BUTTON_BORDER_NONE);
	}
}

// RW 0x944D54 / 0x944D9D
void ControlBar::populateOCLTimerSellButton(GameWindow *sellWindow, bool show)
{
	if (!sellWindow)
	{
		return;
	}
	if (!show)
	{
		BitSet(sellWindow->winGetInstanceData()->m_status, WIN_STATUS_HIDDEN);
		return;
	}
	BitClear(sellWindow->winGetInstanceData()->m_status, WIN_STATUS_HIDDEN);
	const CommandStore *store = m_ctx.commands ? m_ctx.commands : TheCommandStore;
	const CommandButton *sell = store ? store->findCommandButton("Command_Sell") : nullptr;
	setControlCommand(sellWindow, sell);
}

void ControlBar::update()
{
	(void)kPaletteSize;
	Player *local = m_ctx.localPlayer();
	if (local)
	{
		const std::string &side = local->getSide();
		if (!side.empty())
		{
			setSchemeBySide(side);
		}
	}
	m_money = local && local->getMoney() ? local->getMoney()->countMoney() : 0;
	m_cpUsed = local ? local->commandPoints().getUsage() : 0;
	m_cpLimit = local ? m_cpUsed + local->commandPointsAvailable() : 0;
	Object *obj = m_ctx.logic.findObjectByID(m_ctx.ui.firstSelected());
	if (obj && obj->isDestroyed())
	{
		obj = nullptr;
	}
	const ObjectID id = obj ? obj->getID() : (ObjectID)INVALID_ID;
	if (id != m_source)
	{
		m_source = id;
		m_setName.clear();
		resetRanges();
	}
	m_palantir.clear();
	m_side.clear();
	m_offBar.clear();
	m_queue.clear();
	m_portrait.clear();
	m_displayName.clear();
	m_underConstruction = false;
	m_foreignView = false;
	if (obj && isUnderConstructionContext(*obj))
	{
		m_displayName = obj->getTemplate() ? obj->getTemplate()->getName() : std::string();
		m_setName.clear();
		populateUnderConstruction(*obj, HudObjects::isLocallyControlled(m_ctx, *obj));
	}
	else if (obj)
	{
		m_displayName = obj->getTemplate() ? obj->getTemplate()->getName() : std::string();
		const bool mine = HudObjects::isLocallyControlled(m_ctx, *obj);
		// lane OWNERFIX-3: evaluateContextUI (RW 0x71EBDA; BFME2 0x71D230, tier B) gives any object with a command set context 1, populateCommand (RW 0x943D6F),
		// whoever controls it: the bar shows another player's command set too. updateContextCommand (RW 0x94397F) then disables its buttons while the local
		// player is active (foreignView, below); an inactive local player (observer, defeated: RW 0x6AAC52 false) sees their real availability
		m_foreignView = !mine && localPlayerActive(local);
		m_setName = obj->getCommandSetName();
		const CommandStore *store = m_ctx.commands;
		const CommandSet *set = (store && !m_setName.empty()) ? store->findCommandSet(m_setName) : nullptr;
		// the queue and the production count (RW 0x729D9A reads the selected object's production interface whoever owns it; the Palantir skips the count of a
		// foreign object, RW 0x9D2B49, and the ring is cleared for it, RW 0x945938): none for a foreign view
		ProductionUpdateInterface *pu = m_foreignView ? nullptr : obj->getProductionUpdate();
		if (set)
		{
			const int start = m_rangeStack.back().first;
			const CommandAvailability::SlotRange range = CommandAvailability::visibleSlots(*set, start, m_rangeStack.back().second, m_rangeStack.size() == 1);
			for (int slot = start; slot < range.end; ++slot)
			{
				const CommandButton *b = set->getCommandButton(slot);
				if (!b || !b->m_showButton)
				{
					continue;
				}
				ControlBarButton cb;
				cb.slot = slot;
				cb.button = b;
				if (b->m_command == GUI_COMMAND_REVIVE)
				{
					Player *owner = obj->getControllingPlayer(); // lane OWNERFIX-3: the records are the object's controlling player's
					const int n = CommandAvailability::reviveIndexOf(*set, slot, *obj);
					if (n < 0 || !owner || !reviveButton(cb, n, *owner, *obj))
					{
						continue;
					}
					if (cb.state == ButtonState::Hidden || (cb.state == ButtonState::Restricted && b->hasOption(CommandAvailability::OPTION_HIDE_WHILE_DISABLED)))
					{
						continue;
					}
					foreignDisable(cb);
					cb.borderType = b->getButtonBorderType();
					bool draw = false;
					cb.borderColor = borderColorForType(cb.borderType, &draw);
					cb.drawBorder = (!b->m_radial) && draw && (cb.borderColor != 0x00FFFFFFu);
					cb.inPalantir = b->m_inPalantir;
					cb.textLabel = b->m_textLabel.empty() ? std::string() : b->m_textLabel.front();
					cb.descriptLabel = b->m_descriptLabel.empty() ? std::string() : b->m_descriptLabel.front();
					place(cb, start);
					continue;
				}
				cb.state = CommandAvailability::evaluate(*b, *obj, cb.commandPointsShort);
				// lane HUD-6: RW 0x943B39 .. 0x943B4C: a disabled button (availability 0) with the option HIDE_WHILE_DISABLED (CommandButton + 0x1E & 0x40,
				// option bit 22 of RW 0xDA4C88) is hidden (3): the Mordor fortress's spire fireball before its upgrade. Lane OWNERFIX-3: the exception (bl,
				// RW 0x943B18) is only for a button updateContextCommand itself turned to 0 in a foreign view (foreignDisable): one whose own availability was
				// already 0 hides for every viewer
				if (cb.state == ButtonState::Restricted && b->hasOption(CommandAvailability::OPTION_HIDE_WHILE_DISABLED))
				{
					continue;
				}
				if (cb.state == ButtonState::Hidden)
				{
					continue;
				}
				cb.inPalantir = b->m_inPalantir;
				cb.image = b->m_buttonImageName.empty() ? std::string() : b->m_buttonImageName.front();
				cb.textLabel = b->m_textLabel.empty() ? std::string() : b->m_textLabel.front();
				cb.descriptLabel = b->m_descriptLabel.empty() ? std::string() : b->m_descriptLabel.front();
				if (b->hasOption(COMMAND_OPTION_TOGGLE_IMAGE_ON_WEAPONSET) && b->m_buttonImageName.size() > 1)
				{
					// lane HUD-4 (INFERENCE, S-1672): the second image and labels while the object has one of the button's FlagsUsedForToggle
					const WeaponConditionFlags &f = obj->getWeaponSetFlags();
					bool on = false;
					for (size_t w = 0; w < f.size() && w < b->m_flagsUsedForToggle.size(); ++w)
					{
						on = on || (f[w] & b->m_flagsUsedForToggle[w]) != 0;
					}
					if (on)
					{
						cb.image = b->m_buttonImageName[1];
						cb.textLabel = b->m_textLabel.size() > 1 ? b->m_textLabel[1] : cb.textLabel;
						cb.descriptLabel = b->m_descriptLabel.size() > 1 ? b->m_descriptLabel[1] : cb.descriptLabel;
					}
				}
				if (b->m_command == GUI_COMMAND_TOGGLE_STANCE)
				{
					// lane PLAY-4: the toggle shows the image and labels of the current stance (RW onStancesBehaviorStanceChanged / SetStance: the button's
					// image slot StanceToButtonSlot(stance), BFME2 0x567B10)
					const int k = stanceSlotOf(*b, *obj);
					if (k >= 0)
					{
						cb.image = (size_t)k < b->m_buttonImageName.size() ? b->m_buttonImageName[(size_t)k] : cb.image;
						cb.textLabel = (size_t)k < b->m_textLabel.size() ? b->m_textLabel[(size_t)k] : cb.textLabel;
						cb.descriptLabel = (size_t)k < b->m_descriptLabel.size() ? b->m_descriptLabel[(size_t)k] : cb.descriptLabel;
					}
				}
				cb.hotkey = hotkeyOf(cb.textLabel);
				if (cb.state == ButtonState::NotReady && b->m_command == GUI_COMMAND_SPECIAL_POWER)
				{
					if (SpecialPowerModuleInterface *sp = SpecialPowerModules::findModule(*obj, CommandAvailability::specialPowerOf(*b)))
					{
						cb.timer = sp->getPercentReadyForDisplay(); // lane HERO-1: the recharge clock of the ability button
					}
				}
				if (const ThingTemplate *tt = b->m_command == GUI_COMMAND_UNIT_BUILD ? b->getThingTemplate() : nullptr)
				{
					cb.cost = BuildAssistant::calcCostToBuild(*tt, local, obj, -1);
					for (const ProductionEntry *e = pu ? pu->firstProduction() : nullptr; e; e = pu->nextProduction(e))
					{
						if (e->type == PRODUCTION_UNIT && e->objectToProduce && BuildAssistant::isEquivalentTo(e->objectToProduce, tt))
						{
							cb.queued += e->quantityRemaining();
							if (cb.timer < 0.0f)
							{
								cb.timer = e->percentComplete / 100.0f;
							}
						}
					}
				}
				// Upgrade buttons share the production queue's progress with unit buttons. Availability
				// remains Purchased while researching; it does not mean the research is complete.
				if (b->m_command == GUI_COMMAND_OBJECT_UPGRADE || b->m_command == GUI_COMMAND_PLAYER_UPGRADE || b->m_command == GUI_COMMAND_CASTLE_UPGRADE)
				{
					const UpgradeTemplate *upgrade = TheUpgradeCenter ? TheUpgradeCenter->findUpgrade(b->m_upgradeName) : nullptr;
					for (const ProductionEntry *e = pu ? pu->firstProduction() : nullptr; e; e = pu->nextProduction(e))
					{
						if (upgrade && e->type == PRODUCTION_UPGRADE && e->upgradeToResearch == upgrade)
						{
							cb.timer = e->percentComplete / 100.0f;
							break;
						}
					}
				}
				// lane AUTOCAST-1: RW 0x9D2C8C .. 0x9D2D13 (the command button clip's update): the glow shows when the clip's state is not _unused and the
				// object's AutoAbilityBehavior for the button (its power's, else the first) auto casts this button (RW 0x85D741)
				if (const AutoAbilityBehavior *aa = AutoAbilityBehavior::forButton(*obj, *b))
				{
					cb.autoAbility = aa->isAutoButton(*b);
				}
				cb.productionCount = productionCountOf(*b, pu);
				cb.borderType = b->getButtonBorderType();
				bool draw = false;
				cb.borderColor = borderColorForType(cb.borderType, &draw);
				cb.drawBorder = (!b->m_radial) && draw && (cb.borderColor != 0x00FFFFFFu);
				foreignDisable(cb);
				place(cb, start);
			}
			// RW 0x943D6F: a contain that shows its riders on the control bar (contain slot 0xC8) fills the set's EXIT_CONTAINER buttons
			if (ContainModuleInterface *c = obj->getContain(); c && c->isDisplayedOnControlBar())
			{
				doTransportInventoryUI(*obj);
				for (auto *list : { &m_palantir, &m_side, &m_offBar })
				{
					for (ControlBarButton &r : *list)
					{
						foreignDisable(r); // the riders' buttons too (RW 0x94251F runs before updateContextCommand)
					}
				}
			}
		}
		else if (obj->getCommandSetName().empty())
		{
			structureInventory(*obj, local);
		}
		for (const ProductionEntry *e = pu ? pu->firstProduction() : nullptr; e; e = pu->nextProduction(e))
		{
			ControlBarQueueEntry q;
			q.templateName = e->objectToProduce ? e->objectToProduce->getName() : (e->upgradeToResearch ? e->upgradeToResearch->getUpgradeName() : std::string());
			q.percent = e->percentComplete;
			q.quantityTotal = e->quantityTotal;
			q.quantityProduced = e->quantityProduced;
			q.cost = e->cost;
			m_queue.push_back(q);
		}
	}
	emitStateKey();
}

// the availability is CommandAvailability::reviveAvailability's; here the button's picture, price and clock
bool ControlBar::reviveButton(ControlBarButton &cb, int n, Player &player, Object &producer)
{
	PlayerHeroList &list = player.heroes();
	const HeroRecord *r = list.at(n);
	if (!r)
	{
		return false;
	}
	cb.reviveIndex = n;
	cb.image = heroRecordImage(*r, player);
	cb.cost = list.costAt(m_ctx.logic, player, n, &producer);
	const CommandAvailability::Revive revive = CommandAvailability::reviveAvailability(*cb.button, n, player, producer);
	cb.state = revive.state;
	cb.commandPointsShort = revive.commandPointsShort;
	cb.queued = revive.queued ? 1 : 0;
	cb.timer = revive.queued ? revive.progress : -1.0f;
	return true;
}

std::string ControlBar::templateButtonImage(const ThingTemplate *tt)
{
	// RW 0x73CFEF: the template's ButtonImage (template + 0x78); RW 0x73D0BA first takes a Create-A-Hero's own image (template + 0x11F & 0x40: not ported, S-850)
	if (tt)
	{
		if (const FieldValue *v = tt->getFinalOverride()->findField("ButtonImage"))
		{
			if (const std::string *s = std::get_if<std::string>(v))
			{
				return *s;
			}
		}
	}
	return std::string();
}

// lane UI-1: ControlBar::doTransportInventoryUI (RW 0x94251F; ZH ControlBarCommand.cpp doTransportInventoryUI / populateInvDataCallback).  TARGET FACTS: nothing
// happens when the contain is an OpenContain whose Enabled is off (slot 4 asOpenContain, module + 0xDE).  Every EXIT_CONTAINER button of the set is shown
// disabled with its own image (the first and last such slot are remembered; ZH's hiding of the slots beyond getContainMax / getExtraSlotsInUse is gone: RotWK
// calls slots 0x70 / 0xCC and drops the answers).  Then the riders, in list order (contain slot 0x110 with flag 1: the rider list, forward), through RW 0x942395:
// each rider whose turn starts at or before the last EXIT_CONTAINER slot takes TransportSlotCount (RW 0x69029B) consecutive slots with its ButtonImage
// (RW 0x73D0BA), the first enabled and the others disabled, the slot -> rider table (RW 0xDEB888) filled for the press (RW 0x940FEF: MSG_EXIT).
// Not reproduced: a rider whose slots run past the last EXIT_CONTAINER slot overwrites the following buttons in retail (the check is per rider, RW 0x942395);
// here its slots stop at the last one; the hide when the object's field + 0x1C8 has bit 5 (unidentified, S-1260); the window status bits (draw only).
void ControlBar::doTransportInventoryUI(Object &obj)
{
	ContainModuleInterface *contain = obj.getContain();
	const OpenContain *open = dynamic_cast<const OpenContain *>(contain);
	if (!contain || (open && !open->isEnabled()))
	{
		return;
	}
	std::vector<ControlBarButton *> exits;
	for (auto *v : { &m_palantir, &m_side, &m_offBar })
	{
		for (ControlBarButton &b : *v)
		{
			if (b.button && b.button->m_command == GUI_COMMAND_EXIT_CONTAINER)
			{
				b.state = ButtonState::Restricted;
				exits.push_back(&b);
			}
		}
	}
	if (exits.empty())
	{
		return;
	}
	std::sort(exits.begin(), exits.end(), [](const ControlBarButton *a, const ControlBarButton *b) { return a->slot < b->slot; });
	const int first = exits.front()->slot, last = exits.back()->slot;
	int current = first;
	const ContainModuleInterface::ContainedItemsList *riders = contain->getContainedItemsList();
	for (Object *rider : riders ? *riders : ContainModuleInterface::ContainedItemsList())
	{
		if (!rider || current > last)
		{
			continue;
		}
		const std::string image = templateButtonImage(rider->getTemplate());
		const int n = TransportContain::transportSlotCount(*rider);
		for (int k = 0; k < n && current <= last; ++k, ++current)
		{
			for (ControlBarButton *b : exits)
			{
				if (b->slot == current)
				{
					b->rider = rider->getID();
					b->image = image;
					b->state = k == 0 ? ButtonState::Enabled : ButtonState::Restricted;
				}
			}
		}
	}
}

// lane UI-1: evaluateContextUI (RW 0x71EBDA): an object without a command set whose contain is garrisonable (slot 0x10) switches to context 2 when it is locally
// controlled or NEUTRAL to the local player (RW 0x68B749 / 0x6ADBEB); context 2 (RW 0x71D8BE) is RW 0x94518D's inventory: the first getContainMax (slot 0x70)
// buttons are the command button Command_StructureExit (a hard-coded name, RW 0xC22FD8) with the CONTAINER's ButtonImage (RW 0x73CFEF of the container's
// template), disabled; the buttons beyond are hidden; button 11 is Command_Evacuate (RW 0xC8041C), enabled when the contain holds someone (slot 0x114); each
// rider in list order (RW 0x9450F0, one button per rider) gets its ButtonImage, the slot -> rider table and is enabled.  The contested variant (context 3,
// Command_Evacuate_Contested, slots 0x128 / 0x12C) needs MSG_EVACUATE_CONTESTERS (S-1103): not ported.  The buttons take this model's slots 0 .. 32; which
// of them show on the Palantir follows the buttons' InPalantir (S-289).
bool ControlBar::structureInventory(Object &obj, Player *local)
{
	ContainModuleInterface *contain = obj.getContain();
	if (!contain || !contain->isGarrisonable() || !m_ctx.commands || !local)
	{
		return false;
	}
	const bool mine = HudObjects::isLocallyControlled(m_ctx, obj);
	if (!mine && local->getRelationship(obj.getTeam()) != NEUTRAL)
	{
		return false;
	}
	const CommandButton *exitButton = m_ctx.commands->findCommandButton("Command_StructureExit");
	const CommandButton *evacuate = m_ctx.commands->findCommandButton("Command_Evacuate");
	const OpenContain *open = dynamic_cast<const OpenContain *>(contain);
	const int max = std::min(open ? open->getContainMax() : 0, (int)CommandSet::MAX_BUTTONS);
	const std::string containerImage = templateButtonImage(obj.getTemplate());
	std::vector<ControlBarButton> buttons;
	for (int i = 0; i < max && exitButton; ++i)
	{
		ControlBarButton cb;
		cb.slot = i;
		cb.button = exitButton;
		cb.state = ButtonState::Restricted;
		cb.inPalantir = exitButton->m_inPalantir;
		cb.image = !containerImage.empty() ? containerImage : (exitButton->m_buttonImageName.empty() ? std::string() : exitButton->m_buttonImageName.front());
		cb.textLabel = exitButton->m_textLabel.empty() ? std::string() : exitButton->m_textLabel.front();
		cb.descriptLabel = exitButton->m_descriptLabel.empty() ? std::string() : exitButton->m_descriptLabel.front();
		cb.borderType = exitButton->getButtonBorderType();
		bool draw = false;
		cb.borderColor = borderColorForType(cb.borderType, &draw);
		cb.drawBorder = (!exitButton->m_radial) && draw && (cb.borderColor != 0x00FFFFFFu);
		buttons.push_back(cb);
	}
	int index = 0;
	const ContainModuleInterface::ContainedItemsList *riders = contain->getContainedItemsList();
	for (Object *rider : riders ? *riders : ContainModuleInterface::ContainedItemsList())
	{
		if (rider && index < (int)buttons.size())
		{
			buttons[(std::size_t)index].rider = rider->getID();
			buttons[(std::size_t)index].image = templateButtonImage(rider->getTemplate());
			buttons[(std::size_t)index].state = ButtonState::Enabled;
		}
		++index;
	}
	if (evacuate && max <= 11)
	{
		ControlBarButton cb;
		cb.slot = 11; // RW 0x94518D: the window at control bar + 0x108 (0xDC + 11 * 4)
		cb.button = evacuate;
		cb.state = contain->getContainCount() != 0 ? ButtonState::Enabled : ButtonState::Restricted;
		cb.inPalantir = evacuate->m_inPalantir;
		cb.image = evacuate->m_buttonImageName.empty() ? std::string() : evacuate->m_buttonImageName.front();
		cb.textLabel = evacuate->m_textLabel.empty() ? std::string() : evacuate->m_textLabel.front();
		cb.descriptLabel = evacuate->m_descriptLabel.empty() ? std::string() : evacuate->m_descriptLabel.front();
		cb.borderType = evacuate->getButtonBorderType();
		bool draw = false;
		cb.borderColor = borderColorForType(cb.borderType, &draw);
		cb.drawBorder = (!evacuate->m_radial) && draw && (cb.borderColor != 0x00FFFFFFu);
		buttons.push_back(cb);
	}
	else if (max > 11 && contain->getContainCount() != 0)
	{
		buttons[11].state = ButtonState::Enabled; // RW 0x94518D: the loop gave window 11 Command_StructureExit; the evacuate's enable still lands on it
	}
	for (const ControlBarButton &cb : buttons)
	{
		place(cb, 0); // context 2 has no range: window i is slot i
	}
	return true;
}

bool ControlBar::isUnderConstructionContext(const Object &obj)
{
	return CommandAvailability::isUnderConstructionContext(obj);
}

int ControlBar::stanceSlotOf(const CommandButton &b, Object &obj)
{
	const StancesBehavior *sb = StancesBehavior::of(obj);
	if (!sb)
	{
		return -1;
	}
	// RW 0x96FF2F -> 0x861D8E: the toggle looks up the stance's class, not the stance (Uninitialized shows Battle, Porcupine / HoldGroundMoving show
	// HoldGround), in the button's Stances (RW 0x96F2DA); the change listener RW 0x96F5DE gets the class too
	const int stanceClass = StancesBehavior::stanceClass(sb->getStance());
	for (size_t i = 0; i < b.m_stances.size(); ++i)
	{
		if (b.m_stances[i] == stanceClass)
		{
			return (int)i;
		}
	}
	return -1;
}

void ControlBar::populateUnderConstruction(Object &obj, bool mine)
{
	m_underConstruction = true;
	static const int noCancel = ObjectTemplateInfoBuilder::kindOfIndex("DONT_USE_CANCEL_BUILD_BUTTON");
	const CommandButton *b = m_ctx.commands ? m_ctx.commands->findCommandButton("Command_CancelConstruction") : nullptr;
	if (!b || (noCancel >= 0 && obj.isKindOf((unsigned)noCancel)))
	{
		return;
	}
	ControlBarButton cb;
	cb.slot = 0;
	cb.button = b;
	cb.state = mine ? ButtonState::Enabled : ButtonState::Restricted; // RW 0x945024 ff: winEnable(locally controlled)
	cb.image = b->m_buttonImageName.empty() ? std::string() : b->m_buttonImageName.front();
	cb.textLabel = b->m_textLabel.empty() ? std::string() : b->m_textLabel.front();
	cb.descriptLabel = b->m_descriptLabel.empty() ? std::string() : b->m_descriptLabel.front();
	cb.hotkey = hotkeyOf(cb.textLabel);
	cb.borderType = b->getButtonBorderType();
	bool draw = false;
	cb.borderColor = borderColorForType(cb.borderType, &draw);
	cb.drawBorder = (!b->m_radial) && draw && (cb.borderColor != 0x00FFFFFFu);
	place(cb, 0); // command window 0
}

void ControlBar::emitStateKey()
{
	// the version moves when the picture of the bar changes
	std::string key = std::to_string(m_source) + "|" + m_setName + (m_underConstruction ? "|uc" : "") + "|" + std::to_string(m_rangeStack.size()) + "|" + std::to_string(m_rangeStack.back().first) + "|" + std::to_string(m_money) + "|"
		+ std::to_string(m_cpUsed) + "/" + std::to_string(m_cpLimit);
	for (const auto *v : { &m_palantir, &m_side, &m_offBar })
	{
		for (const ControlBarButton &b : *v)
		{
			key += std::string(v == &m_palantir ? "a" : (v == &m_side ? "s" : "o")) + std::to_string(b.position) + "|" + std::to_string(b.slot) + ":" + std::to_string((int)b.state) + ":" + std::to_string(b.queued) + ":" + std::to_string((int)(b.timer * 100.0f)) + ":" +
				std::to_string(b.rider) + ":" + b.image + (b.autoAbility ? ":auto" : "");
		}
	}
	if (key != m_lastKey)
	{
		m_lastKey = key;
		++m_version;
	}
}

ControlBar::Placement ControlBar::placementOf(const CommandButton &b, int slot, int rangeStart)
{
	Placement p;
	p.window = slot - rangeStart;                                                      // RW 0x943D6F: window i shows slot rangeStart + i
	p.arc = b.m_inPalantir && p.window >= 0 && p.window < kPalantirWindows;            // RW 0x92FF5C: CommandButton + 0x102
	p.side = b.m_radial;                                                               // RW 0x92F082: CommandButton + 0x101
	return p;
}

void ControlBar::place(ControlBarButton cb, int rangeStart)
{
	const Placement pl = cb.button ? placementOf(*cb.button, cb.slot, rangeStart) : Placement();
	const int window = pl.window;
	const bool arc = pl.arc, side = pl.side;
	if (arc)
	{
		ControlBarButton a = cb;
		a.inPalantir = true;
		a.position = window;
		m_palantir.push_back(a);
	}
	if (side)
	{
		ControlBarButton r = cb;
		r.inPalantir = false;
		r.position = (int)m_side.size();
		m_side.push_back(r);
	}
	if (!arc && !side)
	{
		cb.inPalantir = false;
		cb.position = -1;
		m_offBar.push_back(cb);
	}
}

const ControlBarButton *ControlBar::find(int slot, bool inPalantir) const
{
	for (const ControlBarButton &b : inPalantir ? m_palantir : m_side)
	{
		if (b.slot == slot)
		{
			return &b;
		}
	}
	// lane INPUT-1 r2: a button off the bar (a horde's Attack Move / Stop) is pressed by its hotkey (RotWK registers every command window: ControlBar::setControlCommand RW 0x71CF3E -> RW 0x71D139)
	for (const ControlBarButton &b : m_offBar)
	{
		if (b.slot == slot && !inPalantir)
		{
			return &b;
		}
	}
	return nullptr;
}

std::vector<std::string> ControlBar::acceptanceStops()
{
	return {
		"[S-289] control bar placement (HUD-4, RW 0x943D6F / 0x92FF5C / 0x92F082): window i shows slot rangeStart + i; the Palantir arc shows windows 0 .. 5 whose "
		"button is InPalantir, the side command bar every Radial button in window order; a button in neither is off the bar as in retail (offBarButtons: Attack-Move / "
		"Stop / the SET_STANCE slots, reached by hotkey); the stance toggle's radial sub-menu is ported on the Palantir arc (lane CAMPUI-1): S-3803",
		"[S-290] command availability RW 0x942733 is partial: common script / disabled / rank / model-condition gates, NeededUpgrade, hero availability and "
		"special-power science / status, deferred model-mask and paused-progress gates are ported; unresolved receiver state, command-center substitution, special-power substitution / trigger chains and "
		"the remaining command-specific branches are documented in docs/re/rotwk/RW_0x942733.md; availability 4/7 still use Restricted",
		"[S-1990] FIRE_WEAPON buttons (lane FACT-B: the archers' and siege engines' Bombard, the explosive mine's Deploy, the Mumakil's Charge): RotWK's "
		"availability (RW 0x942733 case 0x17: the weapon of WeaponSlot and its clip) and press (RW 0x940435 case 0x17: MSG_DO_WEAPON with WeaponSlot and "
		"MaxShotsToFire, a targeted one through the GUI command's issueFireWeaponCommand) are not ported, nor the logic's MSG_DO_WEAPON / _AT_LOCATION / "
		"_AT_OBJECT and the AI's attack-position state (S-325): the buttons show restricted",
		"[S-1992] TOGGLE_NO_AUTO_ACQUIRE buttons (lane FACT-B: the catapult's and ballista's auto-acquire toggle): the press (RW 0x940435 case 0x30: "
		"MSG_TOGGLE_NO_AUTO_ACQUIRE 1115 with the object, then the button image RW 0x75D366) and the logic's flag are not ported: the buttons show restricted",
		"[S-1260] transport inventory (lane UI-1): the riders on a container's EXIT_CONTAINER buttons (RW 0x94251F), the press as MSG_EXIT (RW 0x940FEF), EVACUATE while "
		"someone is inside (RW 0x942733) and the garrison inventory of context 2 (RW 0x94518D) are ported; not reproduced: the hide on Object + 0x1C8 bit 5 (unidentified), "
		"retail's overrun of a rider's slots past the last EXIT_CONTAINER button, context 3 (contested garrisons, MSG_EVACUATE_CONTESTERS), the radial menu, the "
		"Create-A-Hero rider image",
		"[S-3460] ability autocast on the control bar (lane AUTOCAST-1): the right press (RW 0x9D28D4 -> processCommandUI RW 0x940435: MSG_DO_AUTO_ABILITY / "
		"MSG_DO_AUTO_ABILITY_WEAPON) and the glow (RW 0x9D2B49: SetAutoAbilityOverlayState) are ported for the Palantir arc; not ported: the toggle voice "
		"(processCommandUI RW 0x940805: voice 0x7E4 / 0x7E5, the button's Set / UnsetAutoAbilityUnitSound, through RW 0x8DEDBB: S-703), the multi-selection "
		"source (RW 0x94057A: the first selected object without + 0x10D bit 7; here the control bar's source object), the click sounds of the clip "
		"(Gui_PalantirCommandButtonClick / DisabledClick, RW 0x9D2941); INFERENCE: only the command button clips of the Palantir see right presses (retail "
		"posts every right press into the Apt, RW 0x83EE14, and its other handlers test TheAptWindowManager + 0x318 themselves; ours do not); the radial "
		"menu's right press keeps only its build cancel (HUD-6)",
		"[S-5040] another player's command set (lane OWNERFIX-3): evaluateContextUI (RW 0x71EBDA) and updateContextCommand (RW 0x94397F) are ported: the bar "
		"shows the set of a selected object the local player does not control, every availability but hidden turned to disabled while the local player is "
		"active (RW 0x6AAC52), no clock, glow or count; an observer sees the real availability; INFERENCE: presses of such a set (left, right, hotkey) send "
		"nothing (retail's logic refuses a non-owner's command; its disabled windows take no left press); availability 4 is not told apart from 0 (S-290); "
		"a disabled Palantir button's image is drawn in greyscale with the bubbles' luminance weights (RotWK's RenderImage callback not read)",
		"[S-3801] under-construction context (lane PLAY-4, evaluateContextUI RW 0x71EBDA -> populateUnderConstruction RW 0x944EFB): a structure whose GettingBuiltBehavior "
		"rebuilds it or has + 0x36 set while UNDER_CONSTRUCTION (+ 0x36 alone when not), or with the model condition BASE_BUILD, shows only Command_CancelConstruction "
		"(not for DONT_USE_CANCEL_BUILD_BUTTON; enabled for its controller; MSG_DOZER_CANCEL_CONSTRUCT, RW 0x9409A1); not ported: the WALL_UPGRADE whose Object query "
		"RW 0x68C82D(3, ...) reads 0.0 (unidentified), the overlay windows (ControlBar + 0x29C / + 0x2A0), the radar override; the construction text and the rally "
		"point are the HUD's (DrawableIconUI)",
		"[S-3803] stance buttons (lanes PLAY-4, CAMPUI-1): SET_STANCE sends MSG_CHANGE_STANCE with its stance (RW 0x96F53C); TOGGLE_STANCE is available with a "
		"StancesBehavior (RW 0x942A77) and shows the current stance's image and labels (StanceToButtonSlot); on the Palantir its press opens / closes the radial of "
		"its Stances (InGameToggleStanceCommandButton RW 0x92FF5C / 0x96FAC6, the sub-menu RW 0x9D3380 .. 0x9D3550) and an item sends its stance (RW 0x96F85A -> "
		"0x96F53C); a TOGGLE_STANCE press that reaches processCommandUI sends nothing and is counted (unportedPresses \"TOGGLE_STANCE (no sub-menu)\"); not ported: "
		"SetStance's voice (RW 0x8DEDBB event 0x7E3, INFERENCE: the UnitSpecificSound), the items' hotkey registration (RW 0x96F890, S-280: D / F / G still send "
		"through CommandXlat), the sub-menu owner's notifications (vslots 4 / 8), the press's context object checks (RW 0x449681 / 0x6A8803)",
	};
}
