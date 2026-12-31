// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
// See CommandAvailability.h.

#include "GameLogic/CommandAvailability.h"

#include "Common/AsciiString.h"
#include "Common/ModEngineFeatures.h"
#include "Common/ModelState.h"
#include "Common/Player.h"
#include "Common/PlayerHeroList.h"
#include "Common/PlayerTemplate.h"
#include "Common/Science.h"
#include "Common/SpecialPower.h"
#include "Common/Team.h"
#include "Common/Thing/ThingFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/Upgrade.h"
#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/CreateAHeroSystem.h"
#include "GameLogic/Economy.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Module/CastleModules.h"
#include "GameLogic/Module/ConstructionModules.h"
#include "GameLogic/Module/GateModules.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/Module/SiegeModules.h"
#include "GameLogic/Module/SpawnBehavior.h"
#include "GameLogic/Module/SpecialPowerModules.h"
#include "GameLogic/Module/StancesBehavior.h"
#include "GameLogic/Object/ExperienceTracker.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/Weapon.h"
#include "GameLogic/WeaponSetToggle.h"
#include "GameLogic/WeaponState.h"

#include <algorithm>
#include <map>

namespace ModelCondition
{
int indexOf(const std::string &name);
}

namespace
{
bool modelConditionsAllow(const CommandButton &b, const Object &obj)
{
	bool needsCondition = false, enabled = false, disabled = false;
	for (size_t i = 0; i < b.m_enableOnModelCondition.size(); ++i)
	{
		const auto bits = obj.getModelConditionBits()[i];
		needsCondition = needsCondition || b.m_enableOnModelCondition[i] != 0;
		enabled = enabled || (bits & b.m_enableOnModelCondition[i]) != 0;
		disabled = disabled || (bits & b.m_disableOnModelCondition[i]) != 0;
	}
	return !disabled && (!needsCondition || enabled);
}
} // namespace

namespace CommandAvailability
{
const SpecialPowerTemplate *specialPowerOf(const CommandButton &b)
{
	return TheSpecialPowerStore && !b.m_specialPowerName.empty() ? TheSpecialPowerStore->findSpecialPowerTemplate(b.m_specialPowerName) : nullptr;
}

ButtonState buildAvailability(CanMakeType make, bool &commandPointsShort)
{
	switch (make)
	{
		case CANMAKE_OK: return ButtonState::Enabled;
		case CANMAKE_NO_MONEY: return ButtonState::CantAfford;
		case CANMAKE_UNKNOWN_7:
			// RW 0x942F42: result 7 is availability 7, drawn as _cantAfford (RW 0x943C51 -> 0x943C46), not hidden by HIDE_WHILE_DISABLED
			// (RW 0x943B39). A left press aborts silently (RW 0x940B87), unlike availability 6's insufficient-money message.
			commandPointsShort = true;
			return ButtonState::CantAfford;
		default: return ButtonState::Restricted;
	}
}

ButtonState evaluate(const CommandButton &b, Object &obj, bool &commandPointsShort, bool ignoreDisabled)
{
	// ZH ControlBar::getCommandAvailability (ControlBarCommand.cpp:1017), the subset whose logic is ported (stop S-290)
	Player *player = obj.getControllingPlayer();
	if (!player)
	{
		return ButtonState::Hidden;
	}
	// RW 0x9427A0..0x9427B7: script disabled / unpowered and DISABLED_UNMANNED hide even the disabled-command exceptions.
	if ((obj.scriptStatus() & 3u) != 0 || obj.isDisabledByType(DISABLED_UNMANNED))
	{
		return ButtonState::Hidden;
	}
	// lane FACT-A: RW 0x942733 (RotWK's getCommandAvailability), before its command switch: a MOUNTED_ONLY button is disabled (0) while the object lacks the
	// model condition MOUNTED (object + 0x124 >> 22 & 1: model condition 214), an UNMOUNTED_ONLY one while it has it (Glorfindel's Wind Rider, the mounted heroes)
	static const int mounted = ModelCondition::indexOf("MOUNTED");
	if ((b.hasOption(COMMAND_OPTION_MOUNTED_ONLY) && !obj.testModelCondition(mounted)) || (b.hasOption(COMMAND_OPTION_UNMOUNTED_ONLY) && obj.testModelCondition(mounted)))
	{
		return ButtonState::Restricted;
	}
	// RW 0x942490: each mask is an ANY intersection. SPECIAL_POWER defers this check until after readiness (RW 0x9435C3 / 0x9435DC).
	if (b.m_command != GUI_COMMAND_SPECIAL_POWER && !modelConditionsAllow(b, obj))
	{
		return ButtonState::Restricted;
	}
	// RW 0x942833..0x94284E: no tracker, or a positive RequireLevel above the current rank, hides the button.
	const ExperienceTracker *xp = obj.getExperienceTracker();
	if (!xp || (b.m_requireLevel > 0 && xp->getRank() < b.m_requireLevel))
	{
		return ButtonState::Hidden;
	}
	// RW 0x942854..0x9428C6: TEMPORARILY_BUSY alone is ignored. Other disabled objects retain hidden results on a recursive pass, otherwise restrict.
	const auto disabled = obj.getDisabledMask();
	if (!ignoreDisabled && disabled != 0 && disabled != (1u << DISABLED_TEMPORARILY_BUSY) &&
		b.m_command != GUI_COMMAND_EVACUATE && b.m_command != GUI_COMMAND_CREW_EVACUATE && b.m_command != GUI_COMMAND_EXIT_CONTAINER &&
		b.m_command != GUI_COMMAND_BEACON_DELETE && b.m_command != GUI_COMMAND_SET_RALLY_POINT && b.m_command != GUI_COMMAND_SWITCH_WEAPON)
	{
		bool ignored = false;
		return evaluate(b, obj, ignored, true) == ButtonState::Hidden ? ButtonState::Hidden : ButtonState::Restricted;
	}
	// lane FACT-B, RW 0x9428A3 .. 0x942993 (before every command's own rule): a NEED_UPGRADE button (Options bit 0x40) needs its NeededUpgrade list (+0x28):
	// every entry, or any one with NeededUpgradeAny (+0x34). A PLAYER entry asks Player::hasUpgradeComplete (RW 0x6AC2AF), an OBJECT entry Object::hasUpgrade
	// (RW 0x691421). A missing entry restricts the button (RW 0x9438C8: 0), except that a missing OBJECT entry hides a build button whose template is
	// Buildable = No, or Only_By_AI for a human (RW 0x942950 .. 0x942972: 3)
	if (b.hasOption(COMMAND_OPTION_NEED_UPGRADE))
	{
		bool restricted = b.m_neededUpgradeAny;
		for (const std::string &name : b.m_neededUpgrade)
		{
			const UpgradeTemplate *u = TheUpgradeCenter ? TheUpgradeCenter->findUpgrade(name) : nullptr;
			if (!u)
			{
				continue; // RW 0x9428E0: a null entry is skipped
			}
			const bool isPlayer = u->getUpgradeType() == UPGRADE_TYPE_PLAYER;
			const bool have = isPlayer ? player->hasUpgradeComplete(u) : obj.hasUpgrade(u);
			if (b.m_neededUpgradeAny)
			{
				if (have)
				{
					restricted = false;
					break;
				}
				continue;
			}
			if (have)
			{
				continue;
			}
			if (isPlayer)
			{
				return ButtonState::Restricted;
			}
			if (const ThingTemplate *tt = b.getThingTemplate())
			{
				const int buildable = BuildAssistant::buildable(*tt, obj.logic());
				if (buildable == 2 || (buildable == 3 && player->getPlayerType() != PLAYER_COMPUTER))
				{
					return ButtonState::Hidden;
				}
			}
			restricted = true;
		}
		if (restricted)
		{
			return ButtonState::Restricted;
		}
	}
	ProductionUpdateInterface *pu = obj.getProductionUpdate();
	if (pu && pu->firstProduction() && b.hasOption(COMMAND_OPTION_NOT_QUEUEABLE))
	{
		return ButtonState::Restricted;
	}
	switch (b.m_command)
	{
		case GUI_COMMAND_REVIVE:
			return ButtonState::Enabled; // record-specific rules follow in reviveButton; these common gates run first
		case GUI_COMMAND_UNIT_BUILD: // RW 0x942733 arm 3: the production path, the only arm that asks canMakeUnit
		{
			const ThingTemplate *tt = b.getThingTemplate();
			if (!tt)
			{
				return ButtonState::Hidden;
			}
			const int buildable = BuildAssistant::buildable(*tt, obj.logic());
			if (buildable == 2 || (buildable == 3 && player->getPlayerType() != PLAYER_COMPUTER))
			{
				return ButtonState::Hidden; // Buildable = No, and Only_By_AI for a human
			}
			if (pu && pu->getProductionCount() >= pu->maxQueueEntries())
			{
				return ButtonState::Restricted;
			}
			if (!BuildAssistant::playerCanBuild(*player, tt, obj.logic()))
			{
				return ButtonState::Restricted;
			}
			// RW 0x942733 arm 3: 7 -> 7, canMakeUnit 6 / 5 -> 0 (disabled), 2 -> 6, anything else -> 1 (enabled). The maximum of the
			// template is arm 3's alone (canMakeUnit RW 0x793ECB, its count at RW 0x794054).
			const CanMakeType make = BuildAssistant::canMakeUnit(obj, tt, -1);
			return buildAvailability(make, commandPointsShort);
		}
		case GUI_COMMAND_FOUNDATION_CONSTRUCT: // PORT-212 (fork issue 502): RW 0x942733 arm 1 — a build plot's construction button
		case GUI_COMMAND_DOZER_CONSTRUCT:      // RW 0x942733 arm 0x35 — a dozer's construction button
		{
			// PORT-212 (fork issue 502): the two construction arms of RW 0x942733 were read for what they do NOT contain (the switch
			// inventory of that function): arm 1 is "Buildable gate; template kind flags; ...; allowedToBuild / canBuild
			// tests, radial hide, prerequisite and money results" and arm 0x35 is "Kind flags, controlling player +0x770 == 0, optional
			// dozer slot 0x78, allowedToBuild/canBuild/money checks". Neither calls BuildAssistant::canMakeUnit, so MaxSimultaneousOfType,
			// the production queue and the command points never restrict a construction button: those are arm 3's (UNIT_BUILD) and, for a
			// builder, the per-click query of the placement translator (RW 0x83E771). This is why a plot structure whose INI sets
			// MaxSimultaneousOfType = 1 may be built any number of times in RotWK; the shared arm the port used before made the second one
			// unavailable through canMakeUnit's maximum (CANMAKE_MAXED_OUT_FOR_PLAYER).
			const ThingTemplate *tt = b.getThingTemplate();
			if (!tt)
			{
				return ButtonState::Hidden;
			}
			const int buildable = BuildAssistant::buildable(*tt, obj.logic());
			if (buildable == 2 || (buildable == 3 && player->getPlayerType() != PLAYER_COMPUTER))
			{
				return ButtonState::Hidden; // Buildable = No, and Only_By_AI for a human
			}
			// Player::canBuild: allowedToBuild + Buildable + every prerequisite (RW 0x6AAA2E; the port's BuildAssistant::playerCanBuild)
			if (!BuildAssistant::playerCanBuild(*player, tt, obj.logic()))
			{
				return ButtonState::Restricted;
			}
			// the money result of the two arms: availability 6, the same state the production arm's CANMAKE_NO_MONEY gives
			if ((std::uint32_t)BuildAssistant::calcCostToBuild(*tt, player, &obj, -1) > player->getMoney()->countMoney())
			{
				return ButtonState::CantAfford;
			}
			return ButtonState::Enabled;
		}
		case GUI_COMMAND_PUSH_VISIBLE_COMMAND_RANGE:
		case GUI_COMMAND_POP_VISIBLE_COMMAND_RANGE:
		case GUI_COMMAND_STOP:
		case GUI_COMMAND_GUARD:
		case GUI_COMMAND_GUARD_WITHOUT_PURSUIT:
		case GUI_COMMAND_GUARD_FLYING_UNITS_ONLY:
		case GUI_COMMAND_ATTACK_MOVE:
		case GUI_COMMAND_SELL:
		case GUI_COMMAND_HORDE_TOGGLE_FORMATION:
		case GUI_COMMAND_BLOODTHIRSTY:
			return ButtonState::Enabled;
		case GUI_COMMAND_SET_RALLY_POINT:
			return obj.getProductionUpdate() ? ButtonState::Enabled : ButtonState::Restricted;
		case GUI_COMMAND_TOGGLE_STANCE:
			// lane PLAY-4: RW 0x942A77: available when the object has a StancesBehavior (RW 0x861E6E / 0x68BDA5), else restricted
			return StancesBehavior::of(obj) ? ButtonState::Enabled : ButtonState::Restricted;
		case GUI_COMMAND_SET_STANCE:
			return ButtonState::Enabled; // RW 0x942733: type 0x3A is in the default (available) arm
		case GUI_COMMAND_START_SELF_REPAIR:
		{
			// RotWK only, RW 0x942D83: eligibility and affordability are the
			// same checks as the logic's MSG_START_SELF_REPAIR handler.
			if (!GettingBuiltBehavior::selfRepairVerified(obj.logic()))
			{
				return ButtonState::Restricted;
			}
			const auto *building = dynamic_cast<const GettingBuiltBehavior *>(obj.findModule("GettingBuiltBehavior"));
			if (!building)
			{
				return ButtonState::Hidden;
			}
			if (building->canRebuild())
			{
				return building->canAffordRebuild(*player) ? ButtonState::Active : ButtonState::CantAfford;
			}
			if (obj.isUnderConstruction())
			{
				return ButtonState::Hidden;
			}
			return building->isConstructing() ? ButtonState::Purchased : ButtonState::Restricted;
		}
		case GUI_COMMAND_TOGGLE_WEAPONSET:
		case GUI_COMMAND_WAKE_AUTO_PICKUP:
			// lane HUD-4: RW 0x942FC6: restricted while a non-horde contain of the object holds someone, else available
			// WAKE_AUTO_PICKUP (the trolls' tree and orc buttons) has the same case (RW 0x943943's entry 49 / BFME2 0x93C5F9)
			return WeaponSetToggle::isRestrictedByContain(obj) ? ButtonState::Restricted : ButtonState::Enabled;
		case GUI_COMMAND_TOGGLE_GATE:
		case GUI_COMMAND_OPEN_GATE:
		case GUI_COMMAND_CLOSE_GATE:
		{
			// lane HUD-5: RW 0x9436E9: restricted (0) under construction, dead, without a gate or while it moves; TOGGLE_GATE active (2), OPEN_GATE when closed,
			// CLOSE_GATE when open
			GateOpenAndCloseBehavior *gate = GateOpenAndCloseBehavior::findGate(obj);
			if (obj.isUnderConstruction() || obj.isEffectivelyDead() || !gate || !gate->isSettled())
			{
				return ButtonState::Restricted;
			}
			if (b.m_command == GUI_COMMAND_TOGGLE_GATE || (b.m_command == GUI_COMMAND_OPEN_GATE && !gate->isOpen()) || (b.m_command == GUI_COMMAND_CLOSE_GATE && gate->isOpen()))
			{
				return ButtonState::Active;
			}
			return ButtonState::Restricted;
		}
		case GUI_COMMAND_EVACUATE:
		{
			// lane UI-1: RW 0x942733 case 0x11: available when the contain holds someone (contain slot 0x114 getContainCount), else restricted
			ContainModuleInterface *c = obj.getContain();
			return c && c->getContainCount() != 0 ? ButtonState::Enabled : ButtonState::Restricted;
		}
		case GUI_COMMAND_EXIT_CONTAINER:
			// lane UI-1: shown disabled; the transport inventory (doTransportInventoryUI, RW 0x94251F) enables the slots of the riders
			return ButtonState::Restricted;
		case GUI_COMMAND_PLAYER_UPGRADE:
		{
			// lane FACT-A: RW 0x942733 case 6 (RW 0x942FF9): no upgrade template (button + 0x24) hides it (3); the player has it or is researching it: 8 (the
			// purchased state, ButtonState::Purchased); it cannot pay (UpgradeCenter::canAffordUpgrade RW 0x66F492) or the object's queue is full (RW 0x942A4F:
			// 20 entries): 6 (cannot afford); else available
			const UpgradeTemplate *u = TheUpgradeCenter && !b.m_upgradeName.empty() ? TheUpgradeCenter->findUpgrade(b.m_upgradeName) : nullptr;
			if (!u)
			{
				return ButtonState::Hidden;
			}
			if (player->hasUpgradeComplete(u) || player->hasUpgradeInProduction(u)) // RW 0x6AC2AF / 0x6AB2E1
			{
				return ButtonState::Purchased; // lane HUD-7: availability 8 (RW 0x9431A6)
			}
			const bool queueFull = pu && pu->getProductionCount() == 20;
			if (!UpgradeCenter::canAffordUpgrade(player, u, &obj) || queueFull)
			{
				return ButtonState::CantAfford;
			}
			return ButtonState::Enabled;
		}
		case GUI_COMMAND_OBJECT_UPGRADE:
		{
			// lane FACT-A: RW 0x942733 case 7 (RW 0x943050): no upgrade template hides it (3); a DEFENSIVE_WALL or CASTLE_KEEP under construction (status 2) or
			// effectively dead (+ 0x458 bit 0) and not UNDERGOING_REPAIR (0x14) hides it (3); no production queue (RW 0x68C327): disabled (0); the object has
			// it (RW 0x691421) or queues it (queue slot 0x18): 8 (Purchased); a full queue (20 entries): 0; an object the upgrade would not affect
			// (Object::affectedByUpgrade RW 0x694914: the RequiredObjectFilter's building, a module the upgrade triggers): 0; then canAffordUpgrade (RW
			// 0x66F492): available (1), else 6 (cannot afford). Not ported: a BRIDGE whose body is RUBBLE (RW 0x94305D .. 0x943074, disabled)
			const UpgradeTemplate *u = TheUpgradeCenter && !b.m_upgradeName.empty() ? TheUpgradeCenter->findUpgrade(b.m_upgradeName) : nullptr;
			if (!u)
			{
				return ButtonState::Hidden;
			}
			static const int underConstruction = ObjectTemplateInfoBuilder::objectStatusIndex("UNDER_CONSTRUCTION"), repair = ObjectTemplateInfoBuilder::objectStatusIndex("UNDERGOING_REPAIR");
			if ((obj.testStatus((unsigned)underConstruction) || obj.isEffectivelyDead()) && (obj.isKindOfName("DEFENSIVE_WALL") || obj.isKindOfName("CASTLE_KEEP"))
				&& !obj.testStatus((unsigned)repair))
			{
				return ButtonState::Hidden;
			}
			if (!pu)
			{
				return ButtonState::Restricted;
			}
			if (obj.hasUpgrade(u) || pu->isUpgradeInQueue(u))
			{
				return ButtonState::Purchased; // lane HUD-7: availability 8 (RW 0x9430C8 / 0x9430DD -> 0x9431A6)
			}
			if (pu->getProductionCount() == 20 || !obj.affectedByUpgrade(u))
			{
				return ButtonState::Restricted;
			}
			return UpgradeCenter::canAffordUpgrade(player, u, &obj) ? ButtonState::Enabled : ButtonState::CantAfford;
		}
		case GUI_COMMAND_CASTLE_UPGRADE:
		{
			// lane FACT-A: RW 0x942733 case 8 (RW 0x943123): the object's queue full (20 entries): 6 (cannot afford); no queue: disabled (0); the upgrade
			// not in the queue (slot 0x18) and the object's castle (CastleMemberBehavior + 0x18) has it: 8 (Purchased); otherwise canAffordUpgrade
			// (RW 0x66F492): available (1), else 6. (An upgrade already queued shows available, as RW 0x94313E has it.) A button without an upgrade template
			// is hidden here (RW passes the null template on)
			const UpgradeTemplate *u = TheUpgradeCenter && !b.m_upgradeName.empty() ? TheUpgradeCenter->findUpgrade(b.m_upgradeName) : nullptr;
			if (!u)
			{
				return ButtonState::Hidden;
			}
			if (pu && pu->getProductionCount() == 20)
			{
				return ButtonState::CantAfford;
			}
			if (!pu)
			{
				return ButtonState::Restricted;
			}
			if (!pu->isUpgradeInQueue(u))
			{
				const CastleMemberBehavior *member = dynamic_cast<const CastleMemberBehavior *>(obj.findModule("CastleMemberBehavior"));
				const Object *castle = member && member->castleId() != INVALID_ID ? obj.logic().findObjectByID(member->castleId()) : nullptr;
				if (castle && castle->hasUpgrade(u))
				{
					return ButtonState::Purchased; // lane HUD-7: availability 8 (RW 0x9431A0 -> 0x9431A6)
				}
			}
			return UpgradeCenter::canAffordUpgrade(player, u, &obj) ? ButtonState::Enabled : ButtonState::CantAfford;
		}
		case GUI_COMMAND_TOGGLE_NO_AUTO_ACQUIRE:
			return ButtonState::Enabled; // lane FACT-A: RW 0x942733 has no case for 0x30: available (1)
		case GUI_COMMAND_FIRE_WEAPON:
		{
			// lane FACT-A: RW 0x942733 case 0x17: an object without an AI (object + 0x260) is disabled; a weapon in the button's slot (RW 0x6C81B0) whose template
			// reloads a clip (+ 0xEC ClipReloadTime max), can fire while charging (+ 0x82) or always shows its readiness (+ 0x155, RW 0x6CA415) is not ready (5)
			// while its status (RW 0x6CD142) is not READY_TO_FIRE or it may fire again this frame or the last (+ 0x18 == frame / frame - 1); otherwise available
			if (!obj.getAIUpdateInterface())
			{
				return ButtonState::Restricted;
			}
			ObjectWeapons *weapons = obj.getWeapons();
			const Weapon *weapon = weapons ? weapons->weaponInSlot(b.m_weaponSlot) : nullptr;
			const WeaponTemplate *wt = weapon ? weapon->getTemplate() : nullptr;
			if (wt && (wt->m_clipReloadMax != 0 || wt->m_canFireWhileCharging || wt->m_forceDisplayPercentReady))
			{
				const std::uint32_t now = obj.logic().getFrame();
				if (weapons->slotStatus(b.m_weaponSlot) != WEAPON_READY_TO_FIRE || weapon->whenWeCanFireAgain() == now || weapon->whenWeCanFireAgain() + 1 == now)
				{
					return ButtonState::NotReady;
				}
			}
			return ButtonState::Enabled;
		}
		case GUI_COMMAND_SPECIAL_POWER:
		{
			// RW 0x943343..0x943606: the special-power availability branch (remaining update-module / BattlePlan gates: S-850).
			const SpecialPowerTemplate *t = specialPowerOf(b);
			// RW 0x943343..0x943433: ShowButton, an active owner, the first owned RequiredScience, then PreventActivationConditions (RW 0x75CDC4).
			if (!b.m_showButton || !t || player->isDefeated())
			{
				return ButtonState::Hidden;
			}
			if (!t->getRequiredSciences().empty())
			{
				const auto &sciences = t->getRequiredSciences();
				auto owned = std::find_if(sciences.begin(), sciences.end(), [&](ScienceType science) { return player->science().hasScience(science); });
				if (owned == sciences.end() || *owned == SCIENCE_INVALID)
				{
					return ButtonState::Hidden;
				}
				if (player->isScienceDisabled(*owned) || player->isScienceHidden(*owned))
				{
					return ButtonState::Restricted;
				}
			}
			for (unsigned i = 0; i < t->m_preventActivationConditions.size() * 32; ++i)
			{
				if ((t->m_preventActivationConditions[i / 32] & (1u << (i % 32))) && obj.testStatus(i))
				{
					return ButtonState::Restricted;
				}
			}
			SpecialPowerModuleInterface *sp = t ? SpecialPowerModules::findModule(obj, t) : nullptr;
			if (!sp)
			{
				return ButtonState::Enabled; // RW 0x9434F7..0x943564: missing module (including the CommandTrigger scan) falls through to availability 1
			}
			const SpecialPowerModule *m = dynamic_cast<const SpecialPowerModule *>(sp);
			if (!sp->requirementsMet())
			{
				return ButtonState::Restricted;
			}
			if (!sp->isReadyForDisplay())
			{
				// RW 0x943585..0x9435D2: paused only disables when progress is nonpositive; positive paused progress still draws a recharge clock.
				if (!(sp->getPercentReadyForDisplay() > 0.0f) && m && m->pauseCount() > 0)
				{
					return ButtonState::Restricted;
				}
				return modelConditionsAllow(b, obj) ? ButtonState::NotReady : ButtonState::Restricted;
			}
			return modelConditionsAllow(b, obj) ? ButtonState::Enabled : ButtonState::Restricted;
		}
		case GUI_COMMAND_CASTLE_UNPACK:
		case GUI_COMMAND_CASTLE_UNPACK_EXPLICIT_OBJECT:
		{
			// lane BACKLOG2: RW 0x942733 cases 33 (RW 0x942CA9) and 50 (RW 0x942D1C): no castle module (or, for the explicit one, no template) hides (3); so do
			// canUnpack(0) (RW 0x7983E3) and isPlayerAllowedToPackOrUnpack(the controller, 0) (RW 0x79A472); the price (RW 0x79969F, the explicit template's
			// RW 0x797B6D) not covered: cannot afford (6); the readiness (RW 0x797EF9: 1 - timer / UnpackDelayTime) below 1: not ready (5); else active (2)
			const CastleBehavior *castle = dynamic_cast<const CastleBehavior *>(obj.findModule("CastleBehavior"));
			const ThingTemplate *tt = b.m_command == GUI_COMMAND_CASTLE_UNPACK_EXPLICIT_OBJECT ? b.getThingTemplate() : nullptr;
			if (!castle || (b.m_command == GUI_COMMAND_CASTLE_UNPACK_EXPLICIT_OBJECT && !tt) || !castle->canUnpack(false) || !castle->isPlayerAllowedToPackOrUnpack(player))
			{
				return ButtonState::Hidden;
			}
			const bool afford = tt ? castle->canAffordUnpackOf(player, tt) : castle->canAffordUnpack(player);
			if (!afford)
			{
				return ButtonState::CantAfford;
			}
			return castle->unpackReadiness() < 1.0f ? ButtonState::NotReady : ButtonState::Active;
		}
		case GUI_COMMAND_CASTLE_PACK:
		{
			// lane BACKLOG2: RW 0x942733 case 34 (RW 0x942C71): unpacked (RW 0x797B63) and allowed (RW 0x79A472): active (2), else hidden (3)
			const CastleBehavior *castle = dynamic_cast<const CastleBehavior *>(obj.findModule("CastleBehavior"));
			return castle && castle->isUnpacked() && castle->isPlayerAllowedToPackOrUnpack(player) ? ButtonState::Active : ButtonState::Hidden;
		}
		default:
			return ButtonState::Restricted;
	}
}

bool isUnderConstructionContext(const Object &obj)
{
	// RW 0x71EE29 .. 0x71EE61: a WALL_UPGRADE whose Object query RW 0x68C82D(3, ...) reads 0.0 is in this context too: that query is not identified (S-3801)
	static const int baseBuild = ModelCondition::indexOf("BASE_BUILD");
	if (baseBuild >= 0 && obj.testModelCondition(baseBuild))
	{
		return true;
	}
	const GettingBuiltBehavior *gb = dynamic_cast<const GettingBuiltBehavior *>(obj.findModule("GettingBuiltBehavior"));
	if (!gb)
	{
		return false;
	}
	if (obj.isUnderConstruction())
	{
		return gb->rebuilding() || gb->forceComplete();
	}
	return gb->forceComplete();
}

SlotRange visibleSlots(const CommandSet &set, int start, int count, bool root)
{
	const int initial = root ? std::min(set.m_initialVisible, (int)CommandSet::MAX_BUTTONS) : count;
	int shown = initial, end = CommandSet::MAX_BUTTONS;
	if (ModEngineFeatures::has(ModEngineFeature::EdainUnchainedCommandSetLimit))
	{
		// lane MODS-3: edain-unchained.commandset-limit's populate hook (its 0xED447D after RW 0x71CF0A): 33 windows over 64 slots, a range
		// past the end shows nothing
		shown = start >= CommandSet::STORAGE ? 0 : std::max(0, std::min({ root ? set.m_initialVisible : count, (int)CommandSet::MAX_BUTTONS, (int)CommandSet::STORAGE - start }));
		end = CommandSet::STORAGE;
	}
	return { start, std::max(start, std::min(start + shown, end)) };
}

int reviveIndexOf(const CommandSet &set, int slot, const Object &producer)
{
	// lane HERO-1 (S-850): RW 0x943D6F's first pass. The jth REVIVE button of the set (counting every REVIVE slot of the set) stands for the jth
	// template of the player template's BuildableRingHeroesMP then BuildableHeroesMP (RW 0x6AB249: + 0x198 then + 0x18C), and shows that template's
	// record, the nth one for the nth button of the same template (RW 0x78131E); no record: no button. A NEED_UPGRADE button (the ring hero and
	// Create-A-Hero slots) hides without its upgrade (HIDE_WHILE_DISABLED). The second pass (leftover records into free slots) is not ported (S-850)
	int j = 0;
	std::map<std::string, int> seen;
	std::string tmpl;
	// lane OWNERFIX-3: the records and the player template are the object's controlling player's (RW 0x943D6F: Object + 0x31C's player,
	// RW 0x68B678, at [ebp - 0x1c]; the local player's for the local player's own buildings)
	const Player *owner = producer.getControllingPlayer();
	const PlayerTemplate *pt = owner ? owner->getPlayerTemplate() : nullptr;
	for (int k = 0; k <= slot; ++k)
	{
		const CommandButton *o = set.getCommandButton(k);
		if (!o || o->m_command != GUI_COMMAND_REVIVE)
		{
			continue;
		}
		tmpl.clear();
		if (pt)
		{
			const size_t ring = pt->m_buildableRingHeroesMP.size();
			if ((size_t)j < ring)
			{
				tmpl = pt->m_buildableRingHeroesMP[(size_t)j];
			}
			else if ((size_t)j - ring < pt->m_buildableHeroesMP.size())
			{
				tmpl = pt->m_buildableHeroesMP[(size_t)j - ring];
			}
		}
		++j;
		if (k < slot && !tmpl.empty())
		{
			++seen[tmpl];
		}
	}
	const ThingTemplate *rt = tmpl.empty() ? nullptr : producer.logic().things().findTemplate(tmpl);
	return (rt && owner) ? owner->heroes().findIndex(*rt, 0xFFFFFFFFu, seen[tmpl]) : -1;
}

// RW 0x942ECF..0x942FC1: common availability, dead producer, allowedToBuild, canMakeUnit, then the distinct hero availability query (RW 0x780D22).
// (RW 0x780C9F) while it is queued
Revive reviveAvailability(const CommandButton &b, int n, Player &player, Object &producer)
{
	Revive out;
	GameLogic &logic = producer.logic();
	PlayerHeroList &list = player.heroes();
	const HeroRecord *r = list.at(n);
	if (!r)
	{
		return out;
	}
	CommandButton availability = b;
	const ThingTemplate *heroTemplate = list.templateAt(logic, n);
	if (r->dead && heroTemplate && logic.economy().templateKindOf(*heroTemplate, "CREATE_A_HERO") && TheCreateAHeroSystem)
	{
		// RW 0x61B28B consumes the custom hero's purchase permission on creation;
		// RW 0x781792 retains a separate dead-hero record for revival. INFERENCE:
		// reuse its fortress slot without that purchase-only prerequisite. Retail's
		// general second REVIVE placement pass remains S-850 (not reproduced here).
		auto &needed = availability.m_neededUpgrade;
		const auto end = std::remove_if(needed.begin(), needed.end(), [](const std::string &name) {
			return AsciiStringUtil::compareNoCase(name, TheCreateAHeroSystem->canBuildUpgradeName) == 0;
		});
		if (end != needed.end())
		{
			needed.erase(end, needed.end());
			if (needed.empty()) availability.m_options &= ~COMMAND_OPTION_NEED_UPGRADE;
		}
	}
	out.state = evaluate(availability, producer, out.commandPointsShort);
	if (out.state != ButtonState::Enabled)
	{
		return out;
	}
	if (producer.isEffectivelyDead() || !BuildAssistant::playerAllowedToBuild(player, heroTemplate, logic))
	{
		out.state = ButtonState::Restricted;
		return out;
	}
	const CanMakeType make = BuildAssistant::canMakeUnit(producer, nullptr, n);
	switch (make)
	{
		case CANMAKE_NO_MONEY:
		case CANMAKE_UNKNOWN_7:
			out.state = buildAvailability(make, out.commandPointsShort);
			return out;
		case CANMAKE_MAXED_OUT_FOR_PLAYER:
		case CANMAKE_PARKING_PLACES_FULL:
			out.state = ButtonState::Restricted;
			return out;
		default:
			break; // RW 0x942F4E..0x942F69: other results still query progress
	}
	unsigned cost = 0;
	const double progress = list.availabilityAt(logic, player, n, &producer, &cost);
	const float stored = (float)progress;
	out.queued = r->startFrame != -1;
	out.progress = stored;
	// Presentation fix: a queued hero has zero progress on its start frame.
	// Keep that slot cooling down instead of hiding it via HIDE_WHILE_DISABLED;
	// otherwise the side bar removes/reinserts it and replays its entrance.
	out.state = out.queued ? ButtonState::NotReady : progress == 0.0 ? ButtonState::Restricted : stored != 1.0f ? ButtonState::NotReady :
		player.getMoney()->countMoney() < cost ? ButtonState::CantAfford : ButtonState::Enabled;
	return out;
}

// Lane FACT-C. TARGET FACTS (caveat S-001): after its attack test, evaluateContextCommand (RW 0x81E60B) asks ActionManager check 0xC (RW 0x69D27E case 0xC: some
// selected object passes canCaptureBuilding RW 0x82D0A1 with its module of power type 0x1D, Object::findSpecialPowerModuleInterface RW 0x691526); then it walks
// the 33 buttons of the first selected object's command set (RW 0x71EFA2 on RW 0x69156B) for a SPECIAL_POWER button whose power's type (template + 0x1C) is
// 0x1A or 0x1D (SPECIAL_BLACKLOTUS_CAPTURE_BUILDING / SPECIAL_INFANTRY_CAPTURE_BUILDING) and issues it at the building (issueSpecialPowerCommand RW 0x81E147); the
// hint is the CaptureBuilding cursor (0xC3) for type 0x1D.
// canCaptureBuilding (RW 0x82D0A1, tier B same-shape with BFME2 0x81C79C, decomp ActionManagerSpecialPowerChecks.cpp:660), the parts ported: the capturer
// has the power module and it is fully ready; the target is a STRUCTURE (template + 0x108 bit 7), not IMMUNE_TO_CAPTURE (+ 0x110 bit 17); the power has no
// ObjectFilter (none in retail data; a filter is S-2002) so the target must be CAPTURABLE (+ 0x10C bit 17) with a LINKED_TO_FLAG object (KindOf 50) within 150
// of it (ThePartitionManager::getClosestObject, 3D distance); not UNDER_CONSTRUCTION or SOLD; not an ally of the capturer; no garrisoned riders.
// NOT PORTED (S-2002): the + 0x438 / + 0x110 status pair, the + 0x80 word, the shroud test (isObjectShroudedForAction), CAPTURE_FORBIDDEN, the per-player
// refusal RW 0x6943B2, the stealth riders and the vision test RW 0x41B80F (BFME2).
bool canCapture(const Object &capturer, const Object &target, bool *unportedFilter)
{
	const SpecialPowerModuleInterface *module = nullptr;
	for (const std::unique_ptr<BehaviorModule> &m : capturer.modules())
	{
		SpecialPowerModuleInterface *sp = m->getSpecialPower();
		if (!module && sp && sp->getSpecialPowerTemplate() && sp->getSpecialPowerTemplate()->getSpecialPowerType() == 0x1D)
		{
			module = sp;
		}
	}
	if (!module || module->getPercentReadyForDisplay() < 1.0f)
	{
		return false;
	}
	if (!target.isKindOfName("STRUCTURE") || target.isKindOfName("IMMUNE_TO_CAPTURE"))
	{
		return false;
	}
	if (module->getSpecialPowerTemplate()->m_objectFilter)
	{
		if (unportedFilter)
		{
			*unportedFilter = true;
		}
		return false;
	}
	if (!target.isKindOfName("CAPTURABLE"))
	{
		return false;
	}
	bool flag = false;
	for (Object *o = capturer.logic().getFirstObject(); o && !flag; o = o->getNextObject())
	{
		if (o->isKindOfName("LINKED_TO_FLAG"))
		{
			const float dx = SimMath::subf32(o->getPosition()->x, target.getPosition()->x), dy = SimMath::subf32(o->getPosition()->y, target.getPosition()->y),
			            dz = SimMath::subf32(o->getPosition()->z, target.getPosition()->z);
			flag = SimMath::addf32(SimMath::addf32(SimMath::mulf32(dx, dx), SimMath::mulf32(dy, dy)), SimMath::mulf32(dz, dz)) <= 22500.0f; // 150^2
		}
	}
	if (!flag)
	{
		return false;
	}
	static const int kSold = ObjectTemplateInfoBuilder::objectStatusIndex("SOLD");
	if (target.isUnderConstruction() || (kSold >= 0 && target.testStatus((unsigned)kSold)))
	{
		return false;
	}
	if (capturer.getControllingPlayer() && target.getTeam() && capturer.getControllingPlayer()->getRelationship(target.getTeam()) == ALLIES)
	{
		return false;
	}
	if (const ContainModuleInterface *contain = target.getContain())
	{
		if (contain->getContainCount() > 0)
		{
			return false;
		}
	}
	return true;
}

// Lane SIEGE-1. TARGET FACTS (RotWK game.dat, caveat S-001): InGameUI's siege test RW 0x69D674 (BFME2 0x69CC19, decomp InGameUISiegeDeployTarget.cpp): a target
// that is WALK_ON_TOP_OF_WALL (template + 0x10F bit 4, KindOf 60) with a selection; for every selected drawable's object that is not contained (+ 0x27C): the
// button Command_SpecialAbilitySiegeLadderDeploy for a SIEGE_LADDER (+ 0x119 bit 3), else Command_SpecialAbilitySiegeDeploy (RW 0x71D6EA); the object must be
// a SIEGE_TOWER (+ 0x113 bit 5) without status DEPLOYED (0x3B, RW 0x44DDEC), able to use the button (RW 0x692A75: its power's module, the button in its
// command set) and the button ready for it (RW 0x75CC3E: the power's module fully ready); then an object without an AI answers yes, and so does one whose
// target has a SiegeDockingBehavior that gives it no approach point (dock interface slot 1, RW 0x85CA8A) or an approach point its AI reaches by a quick path
// (RW 0x66403D -> RW 0x6F5BB0 quickDoesPathExist from the object's position with its locomotor set). evaluateContextCommand (RW 0x81E60B, after the
// GUI command and the force-move tests, before the enter and attack tests): a hint is the attack hint (0xB1, the AttackObj cursor); a command is
// MSG_DO_SPECIAL_POWER_AT_OBJECT (0x412) with Command_SpecialAbilitySiegeDeploy's power { the template id, the target, the button's options, no source, the
// target's position } (the unit voice of the button, RW 0x8DD5FF, is the client's audio: not played).
// INFERENCE (S-4944): the TheInGameUI byte + 0x8B0 the branch requires clear is not identified (taken as clear); the selection is the port's selected object ids.
bool canSiegeDeploy(const std::vector<ObjectID> &units, const Object &target)
{
	if (!target.isKindOfName("WALK_ON_TOP_OF_WALL") || units.empty())
	{
		return false;
	}
	GameLogic &logic = target.logic();
	static const int kDeployed = ObjectTemplateInfoBuilder::objectStatusIndex("DEPLOYED");
	for (ObjectID id : units)
	{
		Object *o = logic.findObjectByID(id);
		if (!o || o->getContainedBy())
		{
			continue;
		}
		const CommandButton *button = TheCommandStore ? TheCommandStore->findCommandButton(o->isKindOfName("SIEGE_LADDER") ? "Command_SpecialAbilitySiegeLadderDeploy"
		                                                                                                                  : "Command_SpecialAbilitySiegeDeploy")
		                                              : nullptr;
		if (!button || !o->isKindOfName("SIEGE_TOWER") || (kDeployed >= 0 && o->testStatus((unsigned)kDeployed)))
		{
			continue;
		}
		const SpecialPowerTemplate *t = TheSpecialPowerStore && !button->m_specialPowerName.empty() ? TheSpecialPowerStore->findSpecialPowerTemplate(button->m_specialPowerName) : nullptr;
		SpecialPowerModuleInterface *sp = t ? SpecialPowerModules::findModule(*o, t) : nullptr;
		const CommandSet *set = TheCommandStore->findCommandSet(o->getCommandSetName());
		bool inSet = false;
		for (int i = 0; set && i < CommandSet::MAX_BUTTONS; ++i)
		{
			inSet = inSet || set->getCommandButton(i) == button;
		}
		if ((t && !sp) || !inSet) // RW 0x692A75
		{
			continue;
		}
		if (!sp || sp->getPercentReadyForDisplay() != 1.0f) // RW 0x75CC3E
		{
			continue;
		}
		AIUpdateInterface *ai = o->getAIUpdateInterface();
		if (!ai)
		{
			return true;
		}
		SiegeDockingBehavior *dock = SiegeDockingBehavior::of(target);
		if (dock)
		{
			Coord3D approach{};
			if (!dock->approachPointFor(o->getID(), approach))
			{
				return true;
			}
			AIWorld *world = logic.aiWorld();
			if (world && world->mapReady())
			{
				const PathfindLocomotorInfo loco = ai->locomotorInfo();
				if (world->pathfinder().quickDoesPathExist(ai->adapter(), o->getPosition(), &approach, &loco)) // RW 0x66403D -> RW 0x6F5BB0 (lane QPATH-1)
				{
					return true;
				}
			}
		}
	}
	return false;
}

bool canAttackAnything(const Object &obj)
{
	const ThingTemplate *tt = obj.getTemplate();
	if (tt && obj.logic().templateInfo(tt->getFinalOverride()).canPossiblyHaveAnyWeapon)
	{
		return true;
	}
	if (ContainModuleInterface *contain = obj.getContain())
	{
		if (const ContainModuleInterface::ContainedItemsList *items = contain->getContainedItemsList())
		{
			for (Object *member : *items)
			{
				if (member && member != &obj && canAttackAnything(*member))
				{
					return true;
				}
			}
		}
	}
	return false;
}

bool canDamage(Object &obj, Object &victim, bool forced)
{
	// RW 0x6C8652 WeaponSet::getAbleToUseWeaponAgainstTarget, its victim loop (RW 0x6C891B .. 0x6C8993): the locked slot only (+ 0x24, + 0x20), else slots 5 .. 0;
	// a weapon that canDamage the victim (RW 0x6CDBF3, its damage estimate after the victim's armour) and whose slot's OnlyAgainst (+ 0xEC, RW 0x6C824C) is empty
	// or names a KindOf of the victim (RW 0x70C548) makes the attack possible. INFERENCE (S-286): ObjectWeapons::canAttackObject stands for the eligibility
	// tests before the loop, and the members of a horde are asked as canAttackAnything asks them
	if (ObjectWeapons *weapons = obj.getWeapons(); weapons && weapons->canAttackObject(victim, CMD_FROM_PLAYER, forced))
	{
		const int first = weapons->isCurWeaponLocked() ? weapons->curSlot() : WEAPONSLOT_COUNT - 1;
		const int last = weapons->isCurWeaponLocked() ? weapons->curSlot() : PRIMARY_WEAPON;
		const WeaponTemplateSet *set = weapons->templateSet();
		for (int slot = first; slot >= last; --slot)
		{
			const Weapon *weapon = weapons->weaponInSlot(slot);
			if (!weapon || !weapons->canDamage(*weapon, victim))
			{
				continue;
			}
			bool onlyAgainst = false, matches = false;
			for (size_t word = 0; set && word < set->m_onlyAgainst[slot].size(); ++word)
			{
				onlyAgainst = onlyAgainst || set->m_onlyAgainst[slot][word] != 0;
				matches = matches || (set->m_onlyAgainst[slot][word] & victim.getKindOf()[word]) != 0;
			}
			if (!onlyAgainst || matches)
			{
				return true;
			}
		}
	}
	if (ContainModuleInterface *contain = obj.getContain())
	{
		if (const ContainModuleInterface::ContainedItemsList *items = contain->getContainedItemsList())
		{
			for (Object *member : *items)
			{
				if (member && member != &obj && canDamage(*member, victim, forced))
				{
					return true;
				}
			}
		}
	}
	// PORT-198: RW 0x6913B7 .. 0x691416 asks the spawner's slaves when the spawner itself has no weapon. RW 0x6C8A01 reads the
	// spawn interface slot 6; RW 0x862A0F passes the attack type on, including the forced relationship exception.
	if (obj.isKindOf((unsigned)CombatNames::kindOf("SPAWNS_ARE_THE_WEAPONS")))
	{
		if (const SpawnBehaviorInterface *spawn = SpawnBehaviorInterface::of(obj))
		{
			const auto attackType = forced ? SPAWN_ATTACK_NEW_TARGET_FORCED : SPAWN_ATTACK_NEW_TARGET;
			const SpawnCanAttackResult result = spawn->canAnySlavesUseWeaponAgainstTarget(attackType, &victim, nullptr, CMD_FROM_PLAYER);
			if (result >= SPAWN_ATTACKRESULT_POSSIBLE_AFTER_MOVING)
			{
				return true;
			}
		}
	}
	return false;
}
} // namespace CommandAvailability
