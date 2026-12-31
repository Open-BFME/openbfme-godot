// OpenBFME. GPL-3.0. See AIArsenal.h (Commander v2; not a port).

#include "GameLogic/SkirmishAI/AIArsenal.h"

#include "Common/BuildAssistant.h"
#include "Common/Thing/ThingFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Armor.h"
#include "GameLogic/ArmorSet.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/AttributeModifiers.h"
#include "GameLogic/Economy.h"
#include "GameLogic/ExperienceLevels.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Module/ExperienceUpgradeModules.h"
#include "GameLogic/Module/ExtraUpgradeModules.h"
#include "GameLogic/Module/MaxHealthUpgrade.h"
#include "GameLogic/Module/SpecialAbilityModules.h"
#include "GameLogic/Module/SquishCollide.h"
#include "GameLogic/Module/UpgradeModuleClasses.h"
#include "GameLogic/Object/Contain/HordeContainBehaviorData.h"
#include "GameLogic/ObjectFilterMatch.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/Weapon.h"
#include "GameLogic/WeaponNugget.h"
#include "GameLogic/WeaponSet.h"

#include <algorithm>
#include <climits>

namespace
{
constexpr std::uint32_t kChosenAlone = 1u << 2; // AutoChooseSources FROM_AI: a unit left to itself uses the weapon
constexpr int kArmsLength = 60;                 // a longer "melee" weapon (a drake's breath) lets everybody strike
constexpr int kWeaponSetMounted = 0x15;         // the conditions the engine sets on a rider (RW 0x8B1690): WeaponSet MOUNTED
constexpr int kArmorSetMounted = 6;             // ArmorSet MOUNTED

bool anyOf(const KindOfMaskType &a, const KindOfMaskType &b)
{
	for (size_t i = 0; i < a.size(); ++i)
	{
		if (a[i] & b[i])
		{
			return true;
		}
	}
	return false;
}

int thousandths(float v)
{
	return SimMath::truncToInt32(SimMath::mulf32(v, 1000.0f));
}

bool holds(const UpgradeMaskType &held, const std::vector<std::string> &names, bool all)
{
	for (const std::string &name : names)
	{
		const UpgradeTemplate *u = TheUpgradeCenter ? TheUpgradeCenter->findUpgrade(name) : nullptr;
		const bool has = u && held.test((unsigned)u->getMaskBit());
		if (has != all)
		{
			return !all;
		}
	}
	return all;
}

void addHurts(const WeaponTemplate &weapon, const UpgradeMaskType &held, int percent, int depth, std::vector<AIArsenal::Hurt> &out)
{
	for (const std::shared_ptr<WeaponNugget> &n : weapon.m_nuggets)
	{
		if ((!n->m_requiredUpgradeNames.empty() && !holds(held, n->m_requiredUpgradeNames, true)) || holds(held, n->m_forbiddenUpgradeNames, false))
		{
			continue;
		}
		const int kind = n->kind();
		if (kind == NUGGET_DAMAGE || kind == NUGGET_DOT)
		{
			const DamageNugget &d = static_cast<const DamageNugget &>(*n);
			long long milli = (long long)thousandths(d.m_damage) * percent / 100;
			if (kind == NUGGET_DOT)
			{
				const DOTNugget &dot = static_cast<const DOTNugget &>(d);
				milli *= std::max(1u, dot.m_damageDuration / std::max(1u, dot.m_damageInterval));
			}
			if (milli > 0 && d.m_damageType != DAMAGE_HEALING)
			{
				out.push_back(AIArsenal::Hurt{ &d, (int)std::min<long long>(milli, INT_MAX), depth > 0 });
			}
		}
		else if (kind == NUGGET_PROJECTILE && depth < 3 && TheWeaponStore)
		{
			if (const WeaponTemplate *warhead = TheWeaponStore->findWeaponTemplate(static_cast<const ProjectileNugget &>(*n).m_warheadTemplateName))
			{
				addHurts(*warhead, held, percent, depth + 1, out);
			}
		}
	}
}

// the attack states' timing when it strikes on and on, in tenths of a frame. They look every other frame after a blow whether the weapon is ready again
// (WAIT, AIM), and the wind-up takes a frame at least (FIRE)
int cycleOf(const WeaponTemplate &w)
{
	auto frames = [](unsigned v) { return (int)std::min(10000u, v); };
	auto seen = [&](unsigned least, unsigned most, unsigned atLeast) {
		const int a = std::max(frames(least), frames(atLeast)), b = std::max(frames(most), frames(atLeast));
		return a == b ? (a + 1) / 2 * 20 : (a + b) * 5 + 5; // a random time is odd half of the time
	};
	const int windUp = std::max(10, frames(w.m_preAttackDelay) * 10 + frames(w.m_preAttackRandomAmount) * 5);
	const int between = seen(w.m_delayBetweenShotsMin, w.m_delayBetweenShotsMax, w.m_firingDuration);
	const int shots = std::max(1, w.m_clipSize), windUps = w.m_preAttackType == PREFIRE_PER_SHOT ? shots : w.m_preAttackType == PREFIRE_PER_CLIP ? 1 : 0;
	int clip = windUps * windUp + (shots - windUps) * 10 + shots * between;
	if (w.m_clipSize > 0)
	{
		clip += std::max(seen(w.m_clipReloadMin, w.m_clipReloadMax, 0) - between, 0);
	}
	return std::max(10, clip / shots);
}

AIArsenal::Weapon readWeapon(const WeaponTemplate &w, const UpgradeMaskType &held)
{
	AIArsenal::Weapon out;
	addHurts(w, held, SimMath::truncToInt32(SimMath::mulf32(std::clamp(w.m_hitPercentage, 0.0f, 1.0f), 100.0f)), 0, out.hurts);
	out.cycle = cycleOf(w);
	out.range = SimMath::truncToInt32(std::min(w.m_attackRange, 100000.0f));
	out.minRange = SimMath::truncToInt32(std::clamp(w.m_minimumAttackRange, 0.0f, 100000.0f));
	out.scatter = SimMath::truncToInt32(std::clamp(w.m_scatterRadius, 0.0f, 1000.0f));
	out.melee = w.m_meleeWeapon && out.range < kArmsLength;
	out.ground = (w.m_antiMask & WEAPON_ANTI_GROUND) != 0;
	out.structures = (w.m_antiMask & (WEAPON_ANTI_GROUND | WEAPON_ANTI_STRUCTURE)) != 0;
	out.airborne = (w.m_antiMask & (WEAPON_ANTI_AIRBORNE_MONSTER | WEAPON_ANTI_AIRBORNE_VEHICLE)) != 0;
	return out;
}

typedef std::vector<const ModifierListTemplate *> Lists;

// `has`: the lists it already has. Each is there once, however many levels name it. One that replaces its category gives way to one that lasts as long, and drives
// out those that do not (AttributeModifierPool::add)
void addList(const std::string &name, Lists &has)
{
	const ModifierListTemplate *list = TheAttributeModifierStore ? TheAttributeModifierStore->find(name) : nullptr;
	if (!list)
	{
		return;
	}
	if (list->m_replaceInCategoryIfLongest)
	{
		auto lasts = [](const ModifierListTemplate &l) { return l.m_duration != 0 ? l.m_duration : UINT_MAX; };
		auto rival = [&](const ModifierListTemplate *l) { return l != list && l->m_category == list->m_category; };
		if (std::any_of(has.begin(), has.end(), [&](const ModifierListTemplate *l) { return rival(l) && lasts(*l) >= lasts(*list); }))
		{
			return;
		}
		has.erase(std::remove_if(has.begin(), has.end(), rival), has.end());
	}
	if (std::find(has.begin(), has.end(), list) == has.end())
	{
		has.push_back(list);
	}
}

void addBonus(const ModifierListTemplate &list, AIArsenal::Bonus &to)
{
	for (const ModifierListTemplate::Modifier &m : list.m_modifiers)
	{
		switch (m.type)
		{
		case ATTRIBUTE_ARMOR:
			for (size_t type = 0; type < to.armor.size(); ++type)
			{
				if (m.names.empty() || std::find(m.names.begin(), m.names.end(), TheDamageNames[type]) != m.names.end())
				{
					to.armor[type] += thousandths(m.value);
				}
			}
			break;
		case ATTRIBUTE_DAMAGE_ADD:
			to.damageAdd += thousandths(m.value);
			break;
		case ATTRIBUTE_DAMAGE_MULT:
			to.damage = (int)((long long)to.damage * thousandths(m.value) / 1000);
			break;
		case ATTRIBUTE_RATE_OF_FIRE:
			to.rate = (int)((long long)to.rate * thousandths(m.value) / 1000);
			break;
		case ATTRIBUTE_HEALTH:
			to.healthAdd += SimMath::truncToInt32(m.value);
			break;
		case ATTRIBUTE_HEALTH_MULT:
			to.health = (int)((long long)to.health * thousandths(m.value) / 1000);
			break;
		default:
			break;
		}
	}
}

// the levels up to `rank` and the modifier upgrades
AIArsenal::Bonus bonusOf(const ThingTemplate &tt, const UpgradeMaskType &held, int rank)
{
	Lists has;
	const auto *levels = TheExperienceLevelSystem ? TheExperienceLevelSystem->levelsFor(tt.getName()) : nullptr;
	for (size_t i = 0; levels && i < levels->size(); ++i)
	{
		const ExperienceLevelTemplate &level = *(*levels)[i];
		for (size_t k = 0; !level.m_singlePlayerOnly && level.m_rank <= rank && k < level.m_attributeModifiers.size(); ++k)
		{
			addList(level.m_attributeModifiers[k], has);
		}
	}
	for (const ThingTemplate::Nugget &n : tt.behaviorModules().nuggets())
	{
		const auto *upgrade = dynamic_cast<const AttributeModifierUpgradeModuleData *>(n.data.get());
		if (upgrade && AIArsenal::switchedOn(*upgrade, held))
		{
			addList(upgrade->m_attributeModifier, has);
		}
	}
	AIArsenal::Bonus bonus;
	for (const ModifierListTemplate *list : has)
	{
		addBonus(*list, bonus);
	}
	return bonus;
}

// a level an upgrade gives (basic training, a banner)
int rankWith(const ThingTemplate &tt, const UpgradeMaskType &held, int rank)
{
	for (const ThingTemplate::Nugget &n : tt.behaviorModules().nuggets())
	{
		const auto *up = dynamic_cast<const LevelUpUpgradeModuleData *>(n.data.get());
		if (up && AIArsenal::switchedOn(*up, held))
		{
			rank += std::max(0, std::min(up->m_levelsToGain, up->m_levelCap - rank));
		}
	}
	return rank;
}

// is he mounted when he is made (ToggleMountedSpecialAbilityUpdate::onBuildComplete)? The others get on their horse with an ability, which is left out. With a
// MountedTemplate another object would take his place; no unit of BFME2 or RotWK has both
bool madeMounted(const ThingTemplate &tt)
{
	for (const ThingTemplate::Nugget &n : tt.behaviorModules().nuggets())
	{
		const auto *horse = dynamic_cast<const ToggleMountedSpecialAbilityUpdateModuleData *>(n.data.get());
		if (horse && horse->m_triggerInstantlyOnCreate && horse->m_mountedTemplate.empty())
		{
			return true;
		}
	}
	return false;
}

AIArsenal::Man readMan(GameLogic &logic, const ThingTemplate &named, int count, const UpgradeMaskType &held, int rank)
{
	const ThingTemplate &tt = *named.getFinalOverride();
	AIArsenal::Man man;
	man.tmpl = &tt;
	man.count = count;
	WeaponSetFlags weaponFlags{};
	ArmorSetFlags armorFlags = 0;
	const bool mounted = madeMounted(tt);
	if (mounted)
	{
		weaponFlags[kWeaponSetMounted / 32] |= 1u << (kWeaponSetMounted % 32);
		armorFlags |= 1u << kArmorSetMounted;
	}
	float health = 0.0f;
	for (const ThingTemplate::Nugget &n : tt.behaviorModules().nuggets())
	{
		const ModuleData *d = n.data.get();
		if (const auto *body = dynamic_cast<const ActiveBodyModuleData *>(d))
		{
			health = SimMath::addf32(health, body->m_maxHealth);
		}
		else if (const auto *more = dynamic_cast<const MaxHealthUpgradeModuleData *>(d))
		{
			health = AIArsenal::switchedOn(*more, held) ? SimMath::addf32(health, more->m_addMaxHealth) : health;
		}
		else if (const auto *weapons = dynamic_cast<const WeaponSetUpgradeModuleData *>(d))
		{
			for (size_t i = 0; AIArsenal::switchedOn(*weapons, held) && i < weapons->m_weaponCondition.size(); ++i)
			{
				weaponFlags[i] |= weapons->m_weaponCondition[i];
			}
		}
		else if (const auto *armor = dynamic_cast<const ArmorUpgradeModuleData *>(d))
		{
			if (!armor->m_ignoreArmorUpgrade && !armor->m_killArmorUpgrade && AIArsenal::switchedOn(*armor, held))
			{
				armorFlags |= 1u << armor->m_armorSetFlag;
			}
		}
	}
	man.bonus = bonusOf(tt, held, rank);
	man.health = (int)((long long)(SimMath::truncToInt32(std::min(health, 1000000.0f)) + man.bonus.healthAdd) * man.bonus.health / 1000);
	if (const ArmorTemplateSet *set = FindArmorTemplateSet(tt.armorTemplateSets(), armorFlags))
	{
		man.armor = TheArmorStore ? TheArmorStore->findArmorTemplate(set->m_armorName) : nullptr;
	}
	if (const WeaponTemplateSet *set = FindWeaponTemplateSet(tt.weaponTemplateSets(), weaponFlags))
	{
		for (int slot = 0; slot < WEAPONSLOT_COUNT; ++slot)
		{
			if (set->m_template[slot] && (set->m_autoChooseMask[slot] & kChosenAlone) != 0) // the others belong to abilities
			{
				AIArsenal::Weapon w = readWeapon(*set->m_template[slot], held);
				w.onlyAgainst = set->m_onlyAgainst[slot];
				w.preferred = set->m_preferredAgainst[slot];
				w.choosy = anyOf(w.onlyAgainst, w.onlyAgainst);
				if (!w.hurts.empty())
				{
					man.weapons.push_back(std::move(w));
				}
			}
		}
	}
	const CrushTemplateInfo crush = CrushTemplateInfo::of(tt);
	man.crusher = mounted && crush.mountedCrusherLevel != 0xFF ? crush.mountedCrusherLevel : crush.crusherLevel; // as ObjectCrush reads them
	man.crushable = mounted && crush.mountedCrushableLevel != 0xFF ? crush.mountedCrushableLevel : crush.crushableLevel;
	man.crushOnlyWhileCharging = crush.crushOnlyWhileCharging;
	man.hasCrushRevenge = !crush.crushRevengeWeapon.empty();
	const WeaponTemplate *trample = TheWeaponStore && !crush.crushWeapon.empty() ? TheWeaponStore->findWeaponTemplate(crush.crushWeapon) : nullptr;
	if (trample && man.crusher > 0)
	{
		addHurts(*trample, held, 100, 0, man.trample);
	}
	const WeaponTemplate *revenge = TheWeaponStore && !crush.crushRevengeWeapon.empty() ? TheWeaponStore->findWeaponTemplate(crush.crushRevengeWeapon) : nullptr;
	if (revenge)
	{
		addHurts(*revenge, held, 100, 0, man.crushRevenge);
	}
	return man;
}

// does a warhead's filter mean this man, an enemy's?
bool meansEnemy(GameLogic &logic, const ObjectFilter &f, const AIArsenal::Man &man, bool evil)
{
	const bool side = f.side == ObjectFilter::SIDE_ANY || (f.side == ObjectFilter::SIDE_EVIL) == evil;
	const bool relationship = f.relationships == 0 || (f.relationships & ObjectFilter::REL_ENEMIES) != 0;
	return side && relationship && ObjectFilterMatch::allowsTemplate(logic, f, *man.tmpl);
}

// what is left of a blow that fades with the way from its middle (DamageTaperOff) when it bursts `away` from a building's middle
long long faded(const AIArsenal::Hurt &h, int away)
{
	const DamageNugget &d = *h.nugget;
	const long long full = thousandths(d.m_damage), rim = thousandths(d.m_damageTaperOff);
	const int least = SimMath::truncToInt32(std::min(d.m_minRadius, 1000.0f)), most = SimMath::truncToInt32(std::min(d.m_radius, 1000.0f));
	if (!h.flies || d.m_damageTaperOff == -1.0f || full <= 0 || most <= least)
	{
		return h.milli;
	}
	return h.milli * (full - (full - rim) * (std::clamp(away, least, most) - least) / (most - least)) / full;
}

// what one man of `by` does to `victim` with these hurts, in thousandths of a hit point; `enemies`: how many stand there
long long hitFor(GameLogic &logic, const std::vector<AIArsenal::Hurt> &hurts, const AIArsenal::Bonus &bonus, const AIArsenal::Man &victim, bool evil, int enemies, const AIArsenal::Tuning &tuning)
{
	long long sum = 0;
	const int apart = std::max(1, tuning.menApart), away = victim.radius * tuning.burstsAt / 1000;
	const int mostArmor = thousandths(logic.settings().attributeModifierArmorMaxBonus); // AdjustDamage's step 7
	for (const AIArsenal::Hurt &h : hurts)
	{
		const DamageNugget &d = *h.nugget;
		if (ObjectFilterMatch::isValid(&d.m_specialObjectFilter) && !meansEnemy(logic, d.m_specialObjectFilter, victim, evil))
		{
			continue;
		}
		long long scalar = 1000;
		for (const DamageScalarEntry &e : d.m_damageScalar)
		{
			if (meansEnemy(logic, e.filter, victim, evil))
			{
				scalar = thousandths(e.scalar);
				break;
			}
		}
		long long armor = 1000;
		if (victim.armor)
		{
			armor = d.m_damageType == DAMAGE_UNRESISTABLE ? thousandths(victim.armor->m_damageScalar)
			                                              : (long long)thousandths(victim.armor->getCoefficient(d.m_damageType)) * thousandths(victim.armor->m_damageScalar) / 1000;
		}
		armor = armor * std::max(0, 1000 - std::min(mostArmor, victim.bonus.armor[(size_t)d.m_damageType])) / 1000;
		const long long radius = SimMath::truncToInt32(std::min(d.m_radius, 1000.0f));
		const long long arc = std::clamp(thousandths(SimMath::divf32(d.m_damageArc, 3.14159274f)), 0, 1000);
		const long long hit = std::clamp(1000 + 3142 * radius * radius / (apart * apart) * arc / 1000, 1000LL, 1000LL * std::max(1, enemies)); // thousandths of a man
		sum += (faded(h, away) + bonus.damageAdd) * bonus.damage / 1000 * scalar / 1000 * std::max(0LL, armor) / 1000 * hit / 1000;
	}
	return sum;
}

int menOf(const AIArsenal::Fighter &f)
{
	int n = 0;
	for (const AIArsenal::Man &m : f.men)
	{
		n += m.count;
	}
	return n;
}

// what the weapon one man of `by` would take does to `victim` of `b` in a frame; `misses`: scattered shots at squads that move count less
long long weaponHarm(GameLogic &logic, const AIArsenal::Man &by, const AIArsenal::Man &victim, const AIArsenal::Fighter &b, int dist, bool misses, const AIArsenal::Tuning &tuning)
{
	const KindOfMaskType &kinds = logic.templateInfo(victim.tmpl).kindOf;
	const int enemies = std::max(1, menOf(b));
	long long best = 0;
	int liked = 0; // a weapon meant for this kind of enemy is taken whatever the others would do (ObjectWeapons::chooseBestWeaponForTarget)
	for (const AIArsenal::Weapon &w : by.weapons)
	{
		if (!(b.structure ? w.structures : w.ground) || (w.choosy && !anyOf(kinds, w.onlyAgainst)) || (dist >= 0 && w.minRange > 0 && dist < w.minRange))
		{
			continue;
		}
		long long each = hitFor(logic, w.hurts, by.bonus, victim, b.evil, enemies, tuning) * 10 * by.bonus.rate / 1000 / w.cycle;
		// Scattered artillery (catapults, trebuchets, slings) misses moving mobile squads frequently
		if (misses && !b.structure && w.scatter > 30)
		{
			each = each * std::clamp(40000LL / (40 + w.scatter), 250LL, 1000LL) / 1000;
		}
		each = w.melee && by.count > 1 ? each * tuning.meleeShare / 1000 : each;
		const int likes = anyOf(kinds, w.preferred) ? 2 : w.choosy ? 1 : 0;
		best = likes > liked ? each : likes == liked ? std::max(best, each) : best;
		liked = std::max(liked, likes);
	}
	return best;
}
} // namespace

int AIArsenal::Fighter::health() const
{
	long long sum = 0;
	for (const Man &m : men)
	{
		sum += (long long)m.count * m.health;
	}
	return (int)std::min<long long>(sum, INT_MAX);
}

bool AIArsenal::switchedOn(const UpgradeModuleData &d, const UpgradeMaskType &held) // UpgradeMux::wouldUpgrade
{
	if (!d.m_activationMask.any() || (d.m_requiresAllConflictingTriggers ? held.testForAll(d.m_conflictingMask) : held.testForAny(d.m_conflictingMask)))
	{
		return false;
	}
	return d.m_requiresAllTriggers ? held.testForAll(d.m_activationMask) : held.testForAny(d.m_activationMask);
}

AIArsenal::Fighter AIArsenal::read(GameLogic &logic, const ThingTemplate &named, const UpgradeMaskType &held, bool evil, int rank)
{
	const FieldValue *variations = named.getFinalOverride()->findField("BuildVariations"); // the template on the button stands for one of these
	const std::vector<std::string> *names = variations ? std::get_if<std::vector<std::string>>(variations) : nullptr;
	const ThingTemplate *variant = names && !names->empty() ? logic.things().findTemplate(names->front()) : nullptr;
	const ThingTemplate &tt = variant ? *variant->getFinalOverride() : *named.getFinalOverride();
	Fighter f;
	f.evil = evil;
	f.structure = logic.economy().templateKindOf(tt, "STRUCTURE");
	f.cost = std::max(1, (int)BuildAssistant::buildCost(*named.getFinalOverride()));
	rank = rankWith(tt, held, rank);
	for (const ThingTemplate::Nugget &n : tt.behaviorModules().nuggets())
	{
		if (const auto *horde = dynamic_cast<const HordeContainBehaviorData *>(n.data.get()))
		{
			for (const InitialPayloadEntry &e : horde->horde.m_transport.m_initialPayload)
			{
				const ThingTemplate *member = logic.things().findTemplate(e.name);
				if (member && e.count > 0)
				{
					f.men.push_back(readMan(logic, *member, e.count, held, rankWith(*member->getFinalOverride(), held, rank)));
				}
			}
		}
	}
	if (f.men.empty())
	{
		f.men.push_back(readMan(logic, tt, 1, held, rank));
	}
	for (const Man &m : f.men)
	{
		for (const Weapon &w : m.weapons)
		{
			f.range = std::max(f.range, w.range);
		}
	}
	if (logic.aiWorld() && f.structure)
	{
		f.men.front().radius = SimMath::truncToInt32(std::min(logic.aiWorld()->movementInfo(tt).geometry.boundingCircleRadius(), 1000.0f));
	}
	if (logic.aiWorld() && !f.structure)
	{
		const LocomotorSetTemplate &sets = logic.aiWorld()->movementInfo(tt).locomotorSets;
		const LocomotorSetTemplate::Slot *ride = madeMounted(tt) ? sets.find(LOCOMOTORSET_MOUNTED) : nullptr;
		const LocomotorSetTemplate::Slot *walk = ride ? ride : sets.slots().empty() ? nullptr : &sets.slots().begin()->second;
		f.speed = walk ? SimMath::truncToInt32(SimMath::mulf32(std::min(walk->speed, 10000.0f), SimMath::divf32(100.0f, (float)LOGICFRAMES_PER_SECOND))) : 0; // a LocomotorSet's Speed is a second's
	}
	return f;
}

long long AIArsenal::weaponDamagePerFrame(GameLogic &logic, const Fighter &a, const Fighter &b, int dist, const Tuning &tuning)
{
	const int enemies = std::max(1, menOf(b));
	long long sum = 0;
	for (const Man &by : a.men)
	{
		for (const Man &victim : b.men)
		{
			sum += weaponHarm(logic, by, victim, b, dist, true, tuning) * by.count * victim.count / enemies;
		}
	}
	return sum;
}

long long AIArsenal::tramplePassDamage(GameLogic &logic, const Fighter &a, const Fighter &b, const Tuning &tuning)
{
	if (b.structure)
	{
		return 0;
	}
	const int enemies = std::max(1, menOf(b));
	long long totalMilli = 0;
	for (const Man &by : a.men)
	{
		if (by.crusher <= 0 || by.crushOnlyWhileCharging)
		{
			continue;
		}
		for (const Man &victim : b.men)
		{
			if (by.crusher <= victim.crushable)
			{
				continue;
			}
			// Note: every basic infantry/archer has a tiny chip CrushRevengeWeapon; only true anti-cav revenge blocks trample (checked by caller via crushRevengeDamage)
			const long long perCollision = !by.trample.empty()
				? hitFor(logic, by.trample, by.bonus, victim, b.evil, enemies, tuning)
				: (long long)victim.health * 1000;
			// A clean cavalry sweep hits ~1.5x riders (up to 75% of a horde); a single giant crusher (BattleWagon/Mumakil) hits ~3 soldiers per pass
			const int contacts = std::min(victim.count, std::max(3, by.count * 3 / 2));
			totalMilli += std::min((long long)victim.count * victim.health * 1000, perCollision * contacts);
		}
	}
	return totalMilli / 1000;
}

long long AIArsenal::crushRevengeDamage(GameLogic &logic, const Fighter &victim, const Fighter &crusher, const Tuning &tuning)
{
	if (victim.structure || crusher.structure)
	{
		return 0;
	}
	const int crushers = std::max(1, menOf(crusher));
	long long totalMilli = 0;
	for (const Man &pike : victim.men)
	{
		if (!pike.hasCrushRevenge || pike.crushRevenge.empty())
		{
			continue;
		}
		for (const Man &rider : crusher.men)
		{
			if (rider.crusher <= pike.crushable || rider.crushOnlyWhileCharging)
			{
				continue;
			}
			const long long perPike = hitFor(logic, pike.crushRevenge, pike.bonus, rider, crusher.evil, crushers, tuning);
			const int hits = std::min(pike.count, std::max(2, rider.count));
			totalMilli += perPike * hits;
		}
	}
	return totalMilli / 1000;
}

long long AIArsenal::damagePerFrame(GameLogic &logic, const Fighter &a, const Fighter &b, const Tuning &tuning)
{
	const int enemies = std::max(1, menOf(b));
	long long sum = 0;
	for (const Man &by : a.men)
	{
		for (const Man &victim : b.men)
		{
			long long best = weaponHarm(logic, by, victim, b, -1, false, tuning);
			if (by.crusher > victim.crushable && !b.structure && !by.crushOnlyWhileCharging)
			{
				// Exclude trample bonus only if victim has lethal anti-cav CrushRevenge (not basic infantry chip revenge)
				const long long rev = victim.hasCrushRevenge && !victim.crushRevenge.empty()
					? hitFor(logic, victim.crushRevenge, victim.bonus, by, a.evil, std::max(1, menOf(a)), tuning)
					: 0;
				if (rev * 4 < (long long)by.health * 1000)
				{
					best += hitFor(logic, by.trample, by.bonus, victim, b.evil, enemies, tuning) / std::max(1, tuning.trampleFrames);
				}
			}
			sum += best * by.count * victim.count / enemies;
		}
	}
	return sum;
}

int AIArsenal::trade(GameLogic &logic, const Fighter &a, const Fighter &b, const Tuning &tuning)
{
	// frames each side's money lasts: its health against what the same money of the other side does
	const long long fromA = damagePerFrame(logic, a, b, tuning), fromB = damagePerFrame(logic, b, a, tuning);
	const long long lastsA = fromB > 0 ? (long long)a.health() * 1000 * b.cost / a.cost / fromB : 100000;
	const long long lastsB = fromA > 0 ? (long long)b.health() * 1000 * a.cost / b.cost / fromA : 100000;
	const long long ahead = a.range - b.range, chaser = ahead > 0 ? b.speed : a.speed;
	const long long unanswered = chaser > 0 ? std::abs(ahead) * 100 / chaser * tuning.freeShots / 1000 : 0;
	const long long left = std::clamp(lastsA, 1LL, 100000LL) + (ahead > 0 ? unanswered : 0), right = std::clamp(lastsB, 1LL, 100000LL) + (ahead < 0 ? unanswered : 0);
	return (int)std::clamp(left * 1000 / std::max(1LL, right), (long long)kLeast, (long long)kMost);
}

int AIArsenal::fromAfar(const Fighter &fighter, int worth)
{
	if (fighter.structure)
	{
		return 1000;
	}
	int blind = 0; // an engine cannot use the ground right before it
	for (const Man &m : fighter.men)
	{
		for (const Weapon &w : m.weapons)
		{
			blind = w.ground ? std::max(blind, w.minRange) : blind;
		}
	}
	return 1000 + worth * std::clamp(fighter.range - blind, 0, kFarthest) / 100;
}
