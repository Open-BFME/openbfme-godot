// OpenBFME. GPL-3.0. See EvaSighting.h.

#include "GameClient/EvaSighting.h"

#include "Common/AsciiString.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/Team.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameClient/Drawable.h"
#include "GameClient/DrawableManager.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/CastleModules.h"
#include "GameLogic/Module/SlavedUpdate.h"
#include "GameLogic/Module/SpawnBehavior.h"
#include "GameLogic/Object/EvaDamageNotice.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/System/ShroudManager.h"

namespace
{
const char kStop[] = "[S-7774] the sighting announcements (RW 0x678C69) do not save which objects were announced: a loaded game may announce them again";
const char kStopBfme1[] = "[S-7774] BFME1's EvaEnemyUnitSightedEvent is not read: how BFME1 announces a sighted enemy unit is unverified";

bool isKind(const Object &o, int bit)
{
	return bit >= 0 && o.isKindOf((unsigned)bit);
}

// every object of `player` (RW 0x6ABABD: its teams' members), until `fn` returns false
template <class Fn>
void forEachObjectOf(GameLogic &logic, const Player &player, Fn fn)
{
	for (const auto &proto : logic.players().teams().prototypes())
	{
		if (proto->getControllingPlayer() != &player)
		{
			continue;
		}
		for (Team *team : proto->teams())
		{
			for (Object *o = team->getLastMember(); o; o = o->friend_teamPrev())
			{
				if (!fn(*o))
				{
					return;
				}
			}
		}
	}
}

template <class T>
T *moduleOf(Object &obj)
{
	for (const std::unique_ptr<BehaviorModule> &m : obj.modules())
	{
		if (T *t = dynamic_cast<T *>(m.get()))
		{
			return t;
		}
	}
	return nullptr;
}

// RW 0x672DFB: the local player's object that speaks
const Object *speakerFor(const EvaSighting::Context &ctx, const Object &sighted)
{
	static const int kOclBit = ObjectTemplateInfoBuilder::kindOfIndex("OCL_BIT");                                        // 0x7A
	static const int kNoSpeech = ObjectTemplateInfoBuilder::kindOfIndex("IGNORE_FOR_EVA_SPEECH_POSITION");               // 0x9E
	ShroudManager *shroud = ctx.logic.shroud();
	if (!shroud || !(ctx.voiceScanRange > 0.0f))
	{
		return nullptr;
	}
	PartitionManager &pm = ctx.logic.partition();
	const Coord3D &at = *sighted.getPosition();
	const float ownCircle = pm.geometryOf(sighted).circle;
	const Object *best = nullptr;
	float bestSqr = ctx.voiceScanRange * ctx.voiceScanRange;
	forEachObjectOf(ctx.logic, *ctx.local, [&](Object &o) {
		if (o.isEffectivelyDead() || !o.isInWorld() || isKind(o, kOclBit) || isKind(o, kNoSpeech))
		{
			return true;
		}
		const float dx = o.getPosition()->x - at.x, dy = o.getPosition()->y - at.y;
		const float sqr = dx * dx + dy * dy;
		if (sqr > bestSqr || (best && sqr == bestSqr))
		{
			return true;
		}
		const float vision = shroud->visionRange(o); // RW 0x68E4E2
		const float reach = ownCircle + vision + pm.geometryOf(o).circle;
		if (vision > 0.0f && reach * reach > sqr) // RW 0x6614E9, RW 0x66152E
		{
			best = &o;
			bestSqr = sqr;
		}
		return true;
	});
	return best;
}

bool report(const EvaSighting::Context &ctx, const std::string &event, const Object &sighted)
{
	const Object *speaker = speakerFor(ctx, sighted);
	return speaker && ctx.report(event, *speaker->getPosition(), *sighted.getPosition());
}

// RW 0x672D90 over the player's objects: is another one with this event in sight? RotWK uncovers one drawable after the other (RW 0x678F54 sets the byte and
// announces), so one whose turn has not come (uncoveredPending) still counts as covered: of several uncovered at once the first is announced
bool anotherInSight(const EvaSighting::Context &ctx, const Drawable &self, const Player &owner, const std::string &event, int ignoredInGui)
{
	bool found = false;
	forEachObjectOf(ctx.logic, owner, [&](Object &o) {
		const Drawable *d = ctx.drawables.findByObject(o.getID());
		if (!d || d == &self || d->shroudLook().fullyObscured || d->uncoveredPending() || !d->getTemplate() || o.isEffectivelyDead() || isKind(o, ignoredInGui) ||
			AsciiStringUtil::compareNoCase(EvaDamage::templateEvent(*d->getTemplate(), "EvaEnemyObjectSightedEvent"), event) != 0 ||
			!EvaDamage::isVisibleTo(ctx.logic, o, ctx.local, true))
		{
			return true;
		}
		found = true;
		return false;
	});
	return found;
}

void unitSighted(const EvaSighting::Context &ctx, Drawable &d, Object &obj, const ThingTemplate &tt)
{
	static const int kIgnoredInGui = ObjectTemplateInfoBuilder::kindOfIndex("IGNORED_IN_GUI"); // 0x2F
	const std::string event = EvaDamage::templateEvent(tt, "EvaEnemyObjectSightedEvent");
	if (event.empty() || isKind(obj, kIgnoredInGui))
	{
		return;
	}
	SlavedUpdateInterface *slaved = SlavedUpdateInterface::of(obj);
	const bool group = slaved && slaved->usesSlaverAsEvaControl();
	Object *slaver = group ? ctx.logic.findObjectByID(slaved->getSlaverID()) : nullptr;
	Drawable *slaverDrawable = slaver ? ctx.drawables.findByObject(slaver->getID()) : nullptr;
	EvaSightingMarks &marks = d.evaSighting();
	if (slaverDrawable) // RW 0x6713A8, read here (S-7774)
	{
		marks.announced = marks.announced || slaverDrawable->evaSighting().announced;
		marks.announcedBefore = marks.announcedBefore || slaverDrawable->evaSighting().announcedBefore;
	}
	if (marks.announced)
	{
		return;
	}
	if (!group)
	{
		const Player *owner = obj.getControllingPlayer();
		if (!owner || anotherInSight(ctx, d, *owner, event, kIgnoredInGui))
		{
			return;
		}
	}
	const std::string again = marks.announcedBefore ? EvaDamage::templateEvent(tt, "EvaEnemyObjectSightedAfterRespawnEvent") : std::string();
	if (!report(ctx, again.empty() ? event : again, obj) || !group)
	{
		return;
	}
	marks.announced = true;
	if (!slaverDrawable)
	{
		return;
	}
	// RW 0x6709A2: the slaver and every slave of its spawn module
	slaverDrawable->evaSighting().announced = true;
	if (const SpawnBehavior *spawn = moduleOf<SpawnBehavior>(*slaver))
	{
		for (ObjectID id : spawn->spawns())
		{
			if (Drawable *s = ctx.drawables.findByObject(id))
			{
				s->evaSighting().announced = true;
			}
		}
	}
}

void castleSighted(const EvaSighting::Context &ctx, Drawable &d, Object &obj)
{
	static const int kStructure = ObjectTemplateInfoBuilder::kindOfIndex("STRUCTURE");
	if (!isKind(obj, kStructure) || d.evaSighting().castleSighted)
	{
		return;
	}
	const CastleMemberBehavior *member = moduleOf<CastleMemberBehavior>(obj);
	Object *castle = member ? ctx.logic.findObjectByID(member->castleId()) : nullptr;
	CastleBehavior *behavior = castle ? moduleOf<CastleBehavior>(*castle) : nullptr;
	Drawable *castleDrawable = castle ? ctx.drawables.findByObject(castle->getID()) : nullptr;
	if (!behavior || !castleDrawable)
	{
		return;
	}
	const std::string &event = behavior->data()->m_evaEnemyCastleSightedEvent;
	if (event.empty() || AsciiStringUtil::compareNoCase(event, "None") == 0)
	{
		return;
	}
	if (!castleDrawable->evaSighting().castleSighted)
	{
		report(ctx, event, obj);
	}
	behavior->forEachPart([&](Object *part) {
		if (Drawable *p = part ? ctx.drawables.findByObject(part->getID()) : nullptr)
		{
			p->evaSighting().castleSighted = true;
		}
	});
}

void firstSighted(const EvaSighting::Context &ctx, Drawable &d, Object &obj, const ThingTemplate &tt, const char *field)
{
	EvaSightingMarks &marks = d.evaSighting();
	if (marks.firstSighted || obj.isEffectivelyDead())
	{
		return;
	}
	marks.firstSighted = true;
	const std::string event = EvaDamage::templateEvent(tt, field);
	if (!event.empty())
	{
		report(ctx, event, obj);
	}
}
} // namespace

void EvaSighting::onUncovered(const Context &ctx, Drawable &d)
{
	const ThingTemplate *tt = d.getTemplate();
	Object *obj = ctx.logic.findObjectByID(d.getObjectID());
	if (!tt || !obj || !ctx.local || ctx.logic.getFrame() <= 5u)
	{
		return;
	}
	ctx.logic.noteStop(kStop);
	if (!EvaDamage::templateEvent(*tt, "EvaEnemyUnitSightedEvent").empty()) // Bfme1ObjectFields.inc: a field of BFME1's templates only
	{
		ctx.logic.noteStop(kStopBfme1);
	}
	if (EvaDamage::isVisibleTo(ctx.logic, *obj, ctx.local, true))
	{
		if (!obj->isEffectivelyDead())
		{
			unitSighted(ctx, d, *obj, *tt);
		}
		castleSighted(ctx, d, *obj);
		firstSighted(ctx, d, *obj, *tt, "EvaOnFirstSightingEventEnemy");
	}
	else if (!d.clientHidden() && !d.presentedLook(ctx.presented, true).hidden) // RW 0x67055A
	{
		firstSighted(ctx, d, *obj, *tt, "EvaOnFirstSightingEventNonEnemy");
	}
}
