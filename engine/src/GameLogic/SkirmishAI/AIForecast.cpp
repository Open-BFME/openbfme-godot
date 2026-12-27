// OpenBFME. GPL-3.0. See AIForecast.h (Commander v2, phase 4; not a port).

#include "GameLogic/SkirmishAI/AIForecast.h"

#include "GameLogic/GameLogic.h"
#include "GameLogic/SkirmishAI/AIPlan.h"

#include <algorithm>

namespace
{
constexpr int kDeploy = 700;          // world units in front of the place at which an army that marches is drawn up
constexpr int kFront = 260;           // half the width of its front
constexpr int kNear = 1000;           // enemies this near to the place are there from the start, all of them
constexpr int kFar = 3000;            // of those farther away than this only AIPlan::foeFar come
constexpr int kReach = 200;           // an armed building shoots at an attacker of the place who comes this much nearer than the place itself
constexpr int kMostRumours = 16;      // squads
constexpr int kLeastMen = 50;         // per mille: a weaker squad is not worth a place in the model
constexpr int kBetweenBuildings = 6;  // seconds
constexpr int kFramesPerSecond = 5;
constexpr int kHorizon = 200;         // steps of the model: who comes from afar arrives, and the fight ends

using Squad = AICombatModel::Squad;

void weaken(Squad &s, int permille)
{
	s.hp = std::max(1, (int)((long long)s.hp * permille / 1000));
	s.value = s.value * permille / 1000;
}

void turnTo(Squad &s, int x, int y)
{
	s.x = x;
	s.y = y;
}

long long left(const Squad &s, int hp)
{
	return s.value * hp / std::max(1, s.hp);
}

// how many of the soldiers who stand `distance` away come to the fight, per mille
int comes(int distance, int farShare)
{
	const int along = std::clamp(distance - kNear, 0, kFar - kNear);
	return 1000 - (1000 - farShare) * along / (kFar - kNear);
}
} // namespace

AIForecast::AIForecast(const GameLogic &logic, const AIBattlefield &field, const AIPlan &plan, std::vector<Unseen> unseen)
	: m_logic(const_cast<GameLogic &>(logic)) // the data's caches are filled on the way; no state of the game changes
	, m_field(field)
	, m_plan(plan)
	, m_unseen(std::move(unseen))
{
}

int AIForecast::weightOf(const AIBattlefield::Foe &foe, const AIPlan &plan)
{
	const int age = (int)std::min<std::uint32_t>(foe.age, 1000000u);
	if (foe.visible || age <= plan.foeMemory)
	{
		return 1000;
	}
	const int fade = std::max(1, plan.foeFade);
	return std::max(0, 1000 - (int)((long long)(age - plan.foeMemory) * 1000 / fade));
}

int AIForecast::worthOf(const Squads &who)
{
	int sum = 0;
	for (const AIBattlefield::Own *u : who)
	{
		sum += u->worth;
	}
	return sum;
}

int AIForecast::slowest(const Squads &who)
{
	int least = 0;
	for (const AIBattlefield::Own *u : who)
	{
		least = least == 0 ? u->squad.speed : std::min(least, u->squad.speed);
	}
	return std::max(10, least * kFramesPerSecond / 100);
}

std::vector<Squad> AIForecast::met(const Question &q) const
{
	std::vector<Squad> out;
	auto farOf = [&](int owner) { return q.owner >= 0 && owner >= 0 && owner != q.owner ? m_plan.foeFar * m_plan.foeHelps / 1000 : m_plan.foeFar; };
	auto add = [&](const AIBattlefield::Foe &f) {
		const int d = AICombatModel::dist2d(f.squad.x, f.squad.y, q.x, q.y);
		if (q.foesWithin > 0 && d > q.foesWithin)
		{
			return;
		}
		const int share = weightOf(f, m_plan) * (q.foesWithin > 0 ? 1000 : comes(d, farOf(f.owner))) / 1000;
		if (share < kLeastMen)
		{
			return;
		}
		out.push_back(f.squad);
		weaken(out.back(), share);
	};
	for (const AIBattlefield::Foe &f : m_field.foes)
	{
		add(f);
	}
	for (const AIBattlefield::Foe &f : m_field.creeps) // they stay where they live
	{
		if (AICombatModel::dist2d(f.squad.x, f.squad.y, q.x, q.y) <= kDeploy)
		{
			add(f);
		}
	}
	if (q.guards > 0 && std::none_of(m_field.creeps.begin(), m_field.creeps.end(), [&](const AIBattlefield::Foe &f) { return AICombatModel::dist2d(f.squad.x, f.squad.y, q.x, q.y) <= kDeploy; }))
	{
		imagine(q.guards * 1000LL, q.x, q.y, -1, out);
	}
	for (const Unseen &u : m_unseen)
	{
		if (q.rumours > 0)
		{
			imagine((long long)u.worth * q.rumours / 1000 * comes(AICombatModel::dist2d(u.x, u.y, q.x, q.y), farOf(u.owner)), u.x, u.y, u.owner, out);
		}
	}
	for (const AIBattlefield::House &h : m_field.houses)
	{
		if (q.stronghold && h.armed && AICombatModel::dist2d(h.x, h.y, m_field.homeX, m_field.homeY) <= kDeploy)
		{
			out.push_back(h.squad);
			turnTo(out.back(), q.x + h.x - m_field.homeX, q.y + h.y - m_field.homeY);
		}
	}
	for (const AIBattlefield::Target &t : m_field.targets)
	{
		if (t.armed && AICombatModel::dist2d(t.x, t.y, q.x, q.y) <= t.squad.range + kReach)
		{
			out.push_back(t.squad);
		}
	}
	return out;
}

// bodies for soldiers nobody has seen: the kinds he has shown, or ours
void AIForecast::imagine(long long rest, int x, int y, int owner, std::vector<Squad> &out) const
{
	std::vector<const Squad *> kinds;
	for (const AIBattlefield::Foe &f : m_field.foes)
	{
		if (owner < 0 || f.owner == owner)
		{
			kinds.push_back(&f.squad);
		}
	}
	const bool shown = !kinds.empty();
	for (const AIBattlefield::Own &u : m_field.own)
	{
		if (!shown)
		{
			kinds.push_back(&u.squad);
		}
	}
	for (int n = 0; !kinds.empty() && n < kMostRumours && rest > 0; ++n)
	{
		Squad s = *kinds[(size_t)n % kinds.size()];
		const long long whole = std::max((long long)AIBattlefield::kLeastWorth * 1000, s.value * s.maxHp / std::max(1, s.hp));
		s.id = INVALID_ID;
		s.hp = s.maxHp;
		s.value = whole;
		s.underFire = false;
		turnTo(s, x, y);
		if (rest < whole)
		{
			weaken(s, std::max(kLeastMen, (int)(rest * 1000 / whole)));
		}
		rest -= whole;
		out.push_back(std::move(s));
	}
}

AIForecast::Result AIForecast::fight(const Question &q) const
{
	Result r;
	std::vector<Squad> own;
	long long cx = 0, cy = 0;
	for (const AIBattlefield::Own *u : q.who)
	{
		own.push_back(u->squad);
		cx += u->squad.x;
		cy += u->squad.y;
	}
	if (own.empty())
	{
		r.ownLeft = 0;
		r.foeLeft = 1000;
		return r;
	}
	const int x0 = (int)(cx / (long long)own.size()), y0 = (int)(cy / (long long)own.size());
	const int way = AICombatModel::dist2d(x0, y0, q.x, q.y);
	if (q.march && way > 0)
	{
		// drawn up in front of the place, those who shoot behind the others
		int n = 0;
		for (Squad &s : own)
		{
			const int side = own.size() > 1 ? (int)(2LL * kFront * n / (long long)(own.size() - 1)) - kFront : 0;
			const int back = std::min(way, q.before) + (s.isRanged ? 120 : 0);
			turnTo(s, q.x + (int)((long long)(x0 - q.x) * back / way - (long long)(y0 - q.y) * side / way),
				q.y + (int)((long long)(y0 - q.y) * back / way + (long long)(x0 - q.x) * side / way));
			++n;
		}
	}
	const size_t squads = own.size();
	if (q.ourHouses)
	{
		for (const AIBattlefield::House &h : m_field.houses)
		{
			if (h.armed && AICombatModel::dist2d(h.x, h.y, q.x, q.y) <= h.squad.range + kReach)
			{
				own.push_back(h.squad);
			}
		}
		for (const AIBattlefield::House &h : m_field.mateHouses)
		{
			if (h.armed && AICombatModel::dist2d(h.x, h.y, q.x, q.y) <= h.squad.range + kReach)
			{
				own.push_back(h.squad);
			}
		}
	}
	for (const AIBattlefield::Own &u : m_field.friends)
	{
		if (AICombatModel::dist2d(u.squad.x, u.squad.y, q.x, q.y) <= kNear)
		{
			own.push_back(u.squad);
			weaken(own.back(), m_plan.friendCounts);
		}
	}
	std::vector<Squad> foes = met(q);
	long long ownBefore = 0, ownAfter = 0, foeBefore = 0, foeAfter = 0;
	for (size_t i = 0; i < squads; ++i)
	{
		ownBefore += own[i].value;
	}
	for (const Squad &s : foes)
	{
		foeBefore += s.isStructure ? 0 : s.value;
	}
	if (foes.empty())
	{
		return r;
	}
	AICombatModel::Engagement field = AICombatModel::prepare(m_logic, std::move(own), std::move(foes), x0, y0);
	AICombatModel::Aftermath after;
	AICombatModel::estimate(field, q.seconds > 0 ? std::clamp(q.seconds * kFramesPerSecond / AICombatModel::kStepFrames, 1, kHorizon) : kHorizon, &after);
	for (size_t i = 0; i < squads; ++i)
	{
		ownAfter += left(field.own[i], after.ownHp[i]);
	}
	for (size_t j = 0; j < field.enemy.size(); ++j)
	{
		foeAfter += field.enemy[j].isStructure ? 0 : left(field.enemy[j], after.enemyHp[j]);
	}
	r.ownLeft = (int)(ownAfter * 1000 / std::max(1LL, ownBefore));
	r.foeLeft = (int)(foeAfter * 1000 / std::max(1LL, foeBefore));
	r.ownLoss = (ownBefore - ownAfter) / 1000;
	r.foeLoss = (foeBefore - foeAfter) / 1000;
	r.met = foeBefore / 1000;
	r.seconds = after.foesDown * AICombatModel::kStepFrames / kFramesPerSecond;
	return r;
}

AIForecast::Bodies AIForecast::bodies(const Squads &who)
{
	Bodies out;
	for (const AIBattlefield::Own *u : who)
	{
		out.push_back(&u->squad);
	}
	return out;
}

int AIForecast::razeSeconds(const Bodies &who, const Bodies &buildings) const
{
	long long wanted = 0, room = 0;
	for (const Squad *s : who)
	{
		wanted += AICombatModel::roomTaken(*s);
	}
	for (const Squad *b : buildings)
	{
		room += b->room;
	}
	const long long busy = wanted > room ? room * 1000 / wanted : 1000; // per mille of the melee squads that find something to hit
	long long seconds = 0;
	for (const Squad *b : buildings)
	{
		long long hurt = 0; // thousandths of a hit point in a frame
		for (const Squad *s : who)
		{
			hurt += AIArsenal::weaponDamagePerFrame(m_logic, s->fighter, b->fighter) * (s->isRanged ? 1000 : busy) / 1000 * (AIArsenal::Tuning::byCount ? AICombatModel::strikesPm(*s, s->hp) : 1000) / 1000;
		}
		seconds += hurt > 0 ? std::min<long long>(kNever, (long long)b->hp * 1000 / (hurt * kFramesPerSecond) + kBetweenBuildings) : kNever;
	}
	return (int)std::min<long long>(seconds, kNever);
}
