// OpenBFME. GPL-3.0.
// See Common/BuildAssistant.h.

#include "Common/BuildAssistant.h"

#include "Common/AsciiString.h"
#include "Common/GameCommon.h"
#include "Common/ModEngineFeatures.h"
#include "Common/NumericState.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/StructureEditionRules.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/PlayerTemplate.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameClient/ControlBarCommands.h"
#include "GameLogic/UpgradeTypes.h"
#include "GameLogic/Economy.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/ConstructionModules.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <variant>

namespace
{
long long integerField(const ThingTemplate &tt, const char *name)
{
	const FieldValue *v = tt.getFinalOverride()->findField(name);
	if (!v)
	{
		return 0;
	}
	if (const long long *i = std::get_if<long long>(v))
	{
		return *i;
	}
	throw std::logic_error(std::string("ThingTemplate field ") + name + " is not an integer");
}

// x87 `fistp` / _ftol2 truncation of a float32 (RW 0xA3CFA4), cvttss2si
int truncToInt(float f)
{
	return SimMath::truncToInt32(f);
}
} // namespace

unsigned BuildAssistant::buildCost(const ThingTemplate &tt) { return (unsigned)(integerField(tt, "BuildCost") & 0xFFFF); }
int BuildAssistant::commandPoints(const ThingTemplate &tt) { return (int)integerField(tt, "CommandPoints"); }
int BuildAssistant::buildable(const ThingTemplate &tt) { return (int)integerField(tt, "Buildable"); }
// RW 0x73BFE8 (lane BFME2CAMP1)
int BuildAssistant::buildable(const ThingTemplate &tt, const GameLogic &logic)
{
	std::int32_t status = 0;
	return logic.findBuildableStatusOverride(&tt, status) ? (int)status : buildable(tt);
}
int BuildAssistant::buildCompletion(const ThingTemplate &tt) { return (int)integerField(tt, "BuildCompletion"); }

float BuildAssistant::buildTime(const ThingTemplate &tt)
{
	const FieldValue *v = tt.getFinalOverride()->findField("BuildTime");
	if (!v)
	{
		return 0.0f;
	}
	if (const float *f = std::get_if<float>(v))
	{
		return *f;
	}
	throw std::logic_error("ThingTemplate field BuildTime is not a real");
}

// RW 0x73C25F
int BuildAssistant::calcCostToBuild(const ThingTemplate &tt, const Player *player, const Object *producer, int costOverride)
{
	int cost = costOverride == -1 ? (int)buildCost(tt) : costOverride;
	if (!player)
	{
		return cost;
	}
	// lane HERO-2, RW 0x73C28F .. 0x73C2DA: a CREATE_A_HERO built at its own cost by a player with a slot hero costs the record's power cost more
	if (costOverride == -1 || costOverride == (int)buildCost(tt))
	{
		static const int kCreateAHero = ObjectTemplateInfoBuilder::kindOfIndex("CREATE_A_HERO");
		if (player->getCreateAHeroSurcharge() >= 0 && kCreateAHero >= 0 && MaskTest(ObjectTemplateInfoBuilder::build(tt).kindOf, (unsigned)kCreateAHero))
		{
			cost += player->getCreateAHeroSurcharge();
		}
	}
	float P = 1.0f;
	if (producer)
	{
		if (ProductionUpdateInterface *pu = producer->getProductionUpdate())
		{
			P = pu->productionCostMultiplier(&tt);
		}
	}
	float pct = 0.0f;
	if (const PlayerTemplate *pt = player->getPlayerTemplate())
	{
		auto it = pt->m_productionCostChanges.find(tt.getName());
		if (it != pt->m_productionCostChanges.end())
		{
			pct = it->second;
		}
	}
	float X = NumericState::pc24Add(1.0f, pct);         // fadd [1.0]; fstp (x87 PC24)
	// RW 0x73C316 .. 0x73C32C: getProductionCostChangeBasedOnKindOf(tt, false) (RW 0x6AD8A7: 1.0 + the CostModifierUpgrade percentage, lane UPGRADE-1 wiring
	// of the ECON-1 entries), then fmul by the stored X and fstp (x87 PC24)
	const float K = player->getProductionCostChangeBasedOnKindOf(tt, false);
	X = NumericState::pc24Mul(K, X);
	const float h = 1.0f;                               // the handicap table RW 0x7B19BF (S-204)
	const float r = NumericState::pc24Mul(NumericState::pc24Mul(NumericState::pc24Mul((float)cost, h), X), P); // fstp [ebp + 0x10]
	// lane BRUTALAI-1, RW 0x73C344 .. 0x73C38C: the Brutal skirmish AI pays (1.0 - m) of the stored float (subss; mulss; cvttss2si)
	if (const std::optional<float> m = player->getBrutalBuildReduction(false))
	{
		return SimMath::cvttss2si(SimMath::sseMul(SimMath::sseSub(1.0f, *m), r));
	}
	return truncToInt(r);                               // RW 0x73C392: cvttss2si
}

// RW 0x73C39E
int BuildAssistant::calcTimeToBuild(const ThingTemplate &tt, const Player *player, const Object *producer, int secondsOverride, const ProductionSettings &settings, GameLogic &logic)
{
	if (!settings.loaded)
	{
		throw std::logic_error("calcTimeToBuild: the GameData build time settings are not loaded (ProductionSettings::load)");
	}
	const float base = secondsOverride == -1 ? buildTime(tt) : (float)secondsOverride;
	const float h = 1.0f; // RW 0x7B19BF handicap (S-204)
	int t = truncToInt(base);
	t = truncToInt(NumericState::pc24Mul(h, (float)t)); // fimul + _ftol
	float pct = 0.0f;
	if (player && player->getPlayerTemplate())
	{
		const PlayerTemplate *pt = player->getPlayerTemplate();
		auto it = pt->m_productionTimeChanges.find(tt.getName());
		if (it != pt->m_productionTimeChanges.end())
		{
			pct = it->second;
		}
	}
	t = truncToInt(NumericState::pc24Mul(NumericState::pc24Add(1.0f, pct), (float)t));
	if (producer)
	{
		if (ProductionUpdateInterface *pu = producer->getProductionUpdate())
		{
			t = truncToInt(NumericState::pc24Mul(pu->productionTimeMultiplier(&tt), (float)t));
		}
	}
	// the energy ratio (RW 0x8E3503): no energy system is ported, the ratio is 1.0 (S-204)
	const float e = 1.0f;
	float rate = SimMath::subf32(1.0f, SimMath::mulf32(SimMath::subf32(1.0f, e), settings.lowEnergyPenaltyModifier));
	rate = rate > settings.minLowEnergyProductionSpeed ? rate : settings.minLowEnergyProductionSpeed;
	if (1.0f > e)
	{
		rate = std::min(rate, settings.maxLowEnergyProductionSpeed);
	}
	if (!(0.0f < rate))
	{
		rate = 0.01f;
	}
	int sec = truncToInt(SimMath::divf32((float)t, rate));
	if (buildCompletion(tt) == 1 && settings.multipleFactory != 1.0f)
	{
		// RW 0x73C1BF / 0x6ABAF7: the player's count of the facility's objects scales sec by MultipleFactory per extra factory (S-204)
		throw std::logic_error("calcTimeToBuild: GameData MultipleFactory is not 1.0 for an APPEARS_AT_RALLY_POINT template; the facility count is not ported (S-204)");
	}
	// RW 0x625456: LAN / internet / skirmish games scale by the number of live players (GameData MultiPlay*SpeedMult MPn)
	{
		int n = 0;
		PlayerList &players = logic.players();
		for (int i = 0; i < players.getPlayerCount() && i < 20; ++i)
		{
			const Player *p = players.getNthPlayer(i);
			if (p && p->getPlayerTemplate() && p->getPlayerTemplate()->m_playableSide && !p->isObserver())
			{
				++n;
			}
		}
		float f = 1.0f;
		// P16 extension: MP9..MP16 use MP8 explicitly (retail 2.01 ships eight entries, all 1.0).
		if (n > 8 && settings.multiPlayEntries != 8)
		{
			throw std::logic_error("calcTimeToBuild: extended games require the complete MP1..MP8 production table");
		}
		const int speedPlayers = std::min(n, 8);
		if (speedPlayers >= 1 && speedPlayers - 1 < settings.multiPlayEntries)
		{
			const int structureBit = ObjectTemplateInfoBuilder::kindOfIndex("STRUCTURE");
			const bool isStructure = structureBit >= 0 && MaskTest(logic.templateInfo(tt.getFinalOverride()).kindOf, (unsigned)structureBit);
			f = isStructure ? settings.multiPlayBuildingSpeedMult[speedPlayers - 1] : settings.multiPlayUnitSpeedMult[speedPlayers - 1];
		}
		sec = truncToInt(NumericState::pc24Mul((float)sec, f));
	}
	const int frames = (int)LOGICFRAMES_PER_SECOND * sec; // RW 0xD9F608: 5
	// lane BRUTALAI-1, RW 0x73C569 .. 0x73C5CB: the Brutal skirmish AI builds in floor(frames * (1.0 - m)) frames, x87 under PC24: fild; fld1; fsub dword m;
	// fmulp; fstp qword; call [0xBD0580] (MSVCR71 floor); fstp dword; fistp. Every other player: RW 0x73C5D0 .. 0x73C5F1 runs fild; floor; fstp dword;
	// fistp on the whole frame count, which leaves it unchanged
	if (player)
	{
		if (const std::optional<float> m = player->getBrutalBuildReduction(true))
		{
			const double x = SimMath::floorD(SimMath::pc24MulW((double)frames, SimMath::pc24SubW(1.0, (double)*m)));
			return SimMath::fistp32(SimMath::fstpDword(x));
		}
	}
	return frames;
}

int BuildAssistant::maxSimultaneousOfType(const ThingTemplate &tt) { return (int)(integerField(tt, "MaxSimultaneousOfType") & 0xFFFF); }

namespace
{
bool kindOfTemplate(GameLogic &logic, const ThingTemplate &tt, const char *name)
{
	const int bit = ObjectTemplateInfoBuilder::kindOfIndex(name);
	return bit >= 0 && MaskTest(logic.templateInfo(tt.getFinalOverride()).kindOf, (unsigned)bit);
}

const std::vector<std::string> *stringList(const ThingTemplate &tt, const char *field)
{
	const FieldValue *v = tt.getFinalOverride()->findField(field);
	return v ? std::get_if<std::vector<std::string>>(v) : nullptr;
}

bool listHas(const std::vector<std::string> *list, const std::string &name)
{
	if (!list)
	{
		return false;
	}
	for (const std::string &n : *list)
	{
		if (AsciiStringUtil::compareNoCase(n, name) == 0)
		{
			return true;
		}
	}
	return false;
}
} // namespace

// RW 0x73D5C2
bool BuildAssistant::isEquivalentTo(const ThingTemplate *a, const ThingTemplate *b)
{
	if (!a || !b)
	{
		return false;
	}
	if (a == b || a->getFinalOverride() == b->getFinalOverride())
	{
		return true;
	}
	if (listHas(stringList(*a, "EquivalentTo"), b->getName()) || listHas(stringList(*b, "EquivalentTo"), a->getName()))
	{
		return true;
	}
	// RW +0x330 is both the BuildVariations field and the reskinned-from list (RW 0x73FA52 appends to it): ThingTemplate keeps the second apart
	const std::vector<std::string> &ra = a->getFinalOverride()->reskinnedFrom(), &rb = b->getFinalOverride()->reskinnedFrom();
	return listHas(stringList(*a, "BuildVariations"), b->getName()) || listHas(stringList(*b, "BuildVariations"), a->getName()) || listHas(&ra, b->getName()) || listHas(&rb, a->getName());
}

// RW 0x6AC856
bool BuildAssistant::playerAllowedToBuild(const Player &player, const ThingTemplate *tt, GameLogic &logic)
{
	if (!tt)
	{
		return false;
	}
	const bool structure = kindOfTemplate(logic, *tt, "STRUCTURE");
	if (!player.canBuildBase() && structure)
	{
		return false;
	}
	if (!player.canBuildUnits() && !structure)
	{
		return false;
	}
	return !player.isTemplateDisabled(tt->getTemplateID());
}

// RW 0x6AC927
bool BuildAssistant::playerCanBuild(const Player &player, const ThingTemplate *tt, GameLogic &logic)
{
	if (!tt || !playerAllowedToBuild(player, tt, logic))
	{
		return false;
	}
	const int b = buildable(*tt, logic);
	if (b == 2)
	{
		return false;
	}
	if (b == 1)
	{
		return true;
	}
	if (b == 3 && player.getPlayerType() != PLAYER_COMPUTER)
	{
		return false;
	}
	bool prerequisitesSatisfied = true;
	for (const ProductionPrerequisite &prerequisite : tt->getFinalOverride()->productionPrerequisites())
	{
		if (!prerequisite.isSatisfied(&player, logic))
		{
			prerequisitesSatisfied = false;
		}
	}
	return prerequisitesSatisfied;
}

// RW 0x6A7F79: the economy's rule (lane ECON-1 owns the command point model; Economy::canAffordCommandPoints)
bool BuildAssistant::commandPointsAvailable(const Player &player, const ThingTemplate &tt, GameLogic &logic)
{
	return logic.economy().canAffordCommandPoints(player, tt);
}

// RW 0x794F38
bool BuildAssistant::isInProducersCommandSet(Object &builder, const ThingTemplate *what, int buildIndex)
{
	if (!what && buildIndex == -1)
	{
		return false;
	}
	GameLogic &logic = builder.logic();
	// RW 0x794F69 .. 0x794FA3: offers precede even the revival path and
	// bypass the command-set/player gates. This is name equality, not equivalence.
	if (what)
	{
		for (const auto &module : builder.modules())
		{
			const auto *offer = module->getSpawnUnitBehaviorInterface();
			if (offer && offer->getUnitName() == what->getName())
			{
				return true;
			}
		}
	}
	if (buildIndex != -1)
	{
		// lane HERO-1: RW 0x795006 .. 0x795036: the producer's set must hold a buildIndex + 1-th REVIVE button (counted over the slots in order; no NeededUpgrade
		// test on this path, RW jumps straight to the answer), and the answer is the owner's hero list record at the index existing and not in production
		// (RW 0x780C46). A non-null template could already have matched a module offer above.
		if (!TheCommandStore)
		{
			throw std::logic_error("canMakeUnit: no CommandStore (TheCommandStore) is set");
		}
		const CommandSet *set = TheCommandStore->findCommandSet(builder.getCommandSetName());
		if (!set)
		{
			return false;
		}
		int revives = 0;
		const int slots = StructureEditionRules::commandSetSlots(logic.edition(), CommandSet::MAX_BUTTONS); // one loop with the scan below in the binaries
		for (int i = 0; i < slots; ++i)
		{
			const CommandButton *button = set->getCommandButton(i);
			if (!button || button->m_command != GUI_COMMAND_REVIVE)
			{
				continue;
			}
			if (revives == buildIndex)
			{
				const Player *player = builder.getControllingPlayer();
				return player && player->heroes().isAvailable(buildIndex);
			}
			++revives;
		}
		return false;
	}
	if (!TheCommandStore)
	{
		throw std::logic_error("canMakeUnit: no CommandStore (TheCommandStore) is set");
	}
	const CommandSet *set = TheCommandStore->findCommandSet(builder.getCommandSetName());
	if (!set)
	{
		return false;
	}
	Player *player = builder.getControllingPlayer();
	// lane MODS-3: the bound at RW 0x7950E5 is 64 under edain-unchained.commandset-limit (the revive count above keeps 33, as that game.dat does); BFME2 1.06: 32
	// (BFME2 0x792C81, StructureEditionRules.h)
	const int slots = StructureEditionRules::commandSetSlots(logic.edition(), CommandSet::slotCapacity());
	for (int i = 0; i < slots; ++i)
	{
		const CommandButton *button = set->getCommandButton(i);
		if (!button)
		{
			continue;
		}
		if (!(button->m_command == GUI_COMMAND_UNIT_BUILD || button->m_command == GUI_COMMAND_DOZER_CONSTRUCT || button->m_command == GUI_COMMAND_FOUNDATION_CONSTRUCT))
		{
			continue;
		}
		const ThingTemplate *offered = button->getThingTemplate();
		if (!offered || !isEquivalentTo(offered, what))
		{
			continue;
		}
		if (button->hasOption(COMMAND_OPTION_NEED_UPGRADE))
		{
			const UpgradeTypeTable *types = logic.upgradeTypes();
			if (!types)
			{
				throw std::logic_error("canMakeUnit: no UpgradeTypeTable is set (GameLogic::setUpgradeTypes)");
			}
			size_t satisfied = 0;
			bool any = false;
			for (const std::string &u : button->m_neededUpgrade)
			{
				const int type = types->typeOf(u);
				bool have = false;
				if (type == UpgradeTypeTable::UPGRADE_TYPE_OBJECT)
				{
					have = builder.hasUpgrade(u);
				}
				else if (type == UpgradeTypeTable::UPGRADE_TYPE_PLAYER)
				{
					have = player && player->hasUpgradeComplete(u);
				}
				if (have)
				{
					++satisfied;
					any = true;
					if (button->m_neededUpgradeAny)
					{
						break;
					}
				}
			}
			const bool ok = button->m_neededUpgradeAny ? any : satisfied == button->m_neededUpgrade.size();
			if (!ok)
			{
				continue;
			}
		}
		if (player && playerCanBuild(*player, offered, logic))
		{
			return true;
		}
	}
	return false;
}

// RW 0x793ECB
bool BuildAssistant::isLineBuildTemplate(GameLogic &logic, const ThingTemplate *what, const Object *builder)
{
	// RW 0x793E33: test [what + 0x118], 0x10000000 and the same bit of the builder's template (object + 4)
	const int bit = ObjectTemplateInfoBuilder::kindOfIndex("WALL_HUB");
	if (!what || !builder || bit < 0)
	{
		return false;
	}
	return MaskTest(logic.templateInfo(what->getFinalOverride()).kindOf, (unsigned)bit) && builder->isKindOf((unsigned)bit);
}

CanMakeType BuildAssistant::canMakeUnit(Object &builder, const ThingTemplate *what, int buildIndex, bool ignoreCommandPoints)
{
	if (!what && buildIndex == -1)
	{
		return CANMAKE_NO_PREREQUISITES;
	}
	GameLogic &logic = builder.logic();
	const ThingTemplate *pointsTemplate = what; // RW 0x794035: the command point test's template (lane HERO-1: the hero record's on the build-index path)
	// RW 0x793EEF: Object + 0x458 bit 0 is the dead flag
	if (builder.isDestroyed())
	{
		return CANMAKE_FACTORY_IS_DISABLED;
	}
	// lane PLAY-4: RW 0x793EF8 .. 0x793F2D (BFME2 decomp BuildAssistant.cpp:canMakeUnit, tier B for RW 0x793ECB): the builder's behavior slot 0x80 interface
	// (RW 0x68C3E6: GettingBuiltBehavior) answers slot 6 (RW 0x857448, isConstructing) true: a structure that is building itself makes nothing, unless both the
	// builder and the template are WALL_HUBs (template + 0x118 & 0x10000000); the earlier reading as a DozerAI wall hub rule was wrong
	if (const GettingBuiltBehavior *gb = dynamic_cast<const GettingBuiltBehavior *>(builder.findModule("GettingBuiltBehavior")))
	{
		if (gb->isConstructing() && !(builder.isKindOfName("WALL_HUB") && what && kindOfTemplate(logic, *what, "WALL_HUB")))
		{
			return CANMAKE_FACTORY_IS_DISABLED;
		}
	}
	// lane BACKLOG2: RW 0x793F39 .. 0x793F45: `test byte [builder + 0x457], 3` -> 3: the script status bits SCRIPT_DISABLED (1) and SCRIPT_UNPOWERED (2) of
	// Object + 0x457 (lane SCRIPT-2's Object::scriptStatus) disable the factory, after the construction test and before the command set (BFME2 decomp
	// BuildAssistant.cpp:canMakeUnit, tier B for RW 0x793ECB: testScriptStatusBit(SCRIPT_DISABLED) || testScriptStatusBit(SCRIPT_UNPOWERED))
	if ((builder.scriptStatus() & 3u) != 0)
	{
		return CANMAKE_FACTORY_IS_DISABLED;
	}
	if (!isInProducersCommandSet(builder, what, buildIndex))
	{
		return CANMAKE_NO_PREREQUISITES;
	}
	if (ProductionUpdateInterface *pu = builder.getProductionUpdate())
	{
		const int r = pu->canQueueCreateUnit();
		if (r != CANMAKE_OK)
		{
			return (CanMakeType)r;
		}
	}
	Player *player = builder.getControllingPlayer();
	if (!player)
	{
		return CANMAKE_NO_PREREQUISITES;
	}
	// RW 0x793F8C: a dozer's reserved cost of its pending foundations (the AI's vslot 0x78) is not ported: 0
	const std::uint32_t reserved = 0;
	if (buildIndex == -1)
	{
		if (what && !kindOfTemplate(logic, *what, "BUILD_FOR_FREE"))
		{
			const int cost = calcCostToBuild(*what, player, &builder, -1);
			if ((std::uint32_t)cost > player->getMoney()->countMoney() + reserved)
			{
				return CANMAKE_NO_MONEY;
			}
		}
	}
	else
	{
		// lane HERO-1: RW 0x794004 .. 0x794030: the record's cost (RW 0x780AD3 with the producer) against the money, then the record's template (RW 0x780C2F)
		const int cost = player->heroes().costAt(logic, *player, buildIndex, &builder);
		if ((std::uint32_t)cost > player->getMoney()->countMoney() + reserved)
		{
			return CANMAKE_NO_MONEY;
		}
		pointsTemplate = player->heroes().templateAt(logic, buildIndex);
		if (!pointsTemplate)
		{
			// RW 0x6A7F79 reads the template unchecked: a record whose template is gone is no retail state
			logic.reportError("canMakeUnit: hero list record " + std::to_string(buildIndex) + " names no template");
			return CANMAKE_UNKNOWN_7;
		}
	}
	// RW 0x794026 (the command point check RW 0x6A7F79 through Player + 0x60); lane MODS-3: Edain Unchained's RW 0x79402B hook lets a QueueIgnoreCP button past it
	if (pointsTemplate && !commandPointsAvailable(*player, *pointsTemplate, logic) && !ignoreCommandPoints)
	{
		return CANMAKE_UNKNOWN_7;
	}
	const int maxOfType = what ? maxSimultaneousOfType(*what) : 0;
	if (what && maxOfType != 0)
	{
		// RW 0x794054 countObjectsByThingTemplate + 0x79406E the player's queued units of the type (callback RW 0x793D12). The count is called with
		// ignoreDead 1 (RW 0x79404A -> RW 0x6ABAF7 -> RW 0x7A1714 -> RW 0x7A0440): an effectively dead object (Object + 0x458 bit 0, RW 0x7A047A) is
		// not counted, so neither is a dozer's phantom structure while its builder walks to the site (RW 0x88D0D8)
		// lane MODS-3: patch-202.building-limit-counts-phantoms: Patch 2.02 9.8.6's .bldcap replaces the callback (RW 0x79406F pushes 0xF21000): after
		// RW 0x793D12 it also counts an effectively dead object with PENDING_CONSTRUCTION and PHANTOM_STRUCTURE (+ 0x9E bit 7, + 0x9F bit 0: status
		// 87 / 88) of the type (RW 0x73D5C2), so a second builder can no longer be sent to build past the limit
		static const int pending = ObjectTemplateInfoBuilder::objectStatusIndex("PENDING_CONSTRUCTION");
		static const int phantom = ObjectTemplateInfoBuilder::objectStatusIndex("PHANTOM_STRUCTURE");
		const bool countPhantoms = ModEngineFeatures::has(ModEngineFeature::Patch202BuildingLimitCountsPhantoms);
		int count = 0, queued = 0;
		for (const Object *o = logic.getFirstObject(); o; o = o->getNextObject())
		{
			if (o->getControllingPlayer() != player || o->isDestroyed())
			{
				continue;
			}
			const bool ofType = isEquivalentTo(what, o->getTemplate());
			if (ofType && !o->isEffectivelyDead())
			{
				++count;
			}
			if (ProductionUpdateInterface *pu = o->getProductionUpdate())
			{
				queued += pu->countUnitTypeInQueue(what);
			}
			if (countPhantoms && ofType && o->isEffectivelyDead() && pending >= 0 && phantom >= 0 && o->testStatus((unsigned)pending) &&
				o->testStatus((unsigned)phantom))
			{
				++queued; // 0xF21042
			}
		}
		if (count >= maxOfType || count + queued >= maxOfType)
		{
			return CANMAKE_MAXED_OUT_FOR_PLAYER;
		}
	}
	return CANMAKE_OK;
}
