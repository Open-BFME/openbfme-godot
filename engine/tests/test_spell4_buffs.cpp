// OpenBFME unit tests. GPL-3.0.
// Lane SPELL-4: the BuffNugget buffs (GameClient/BuffDraw.h). Heal and Rebuild put HealingBuff (EXHealbuff) on the units they heal, Rallying Call's
// modifier puts LeadershipBuff*Lvl1 on the units it lifts; the port noted the nugget and drew nothing (the owner: "it's just a circle"). The retail
// cases SKIP without ROTWK_INSTALL / BFME2_INSTALL.

#include "HudTestUtil.h"
#include "W3dSynth.h"

#include "Common/Player.h"
#include "Common/PlayerScience.h"
#include "Common/Science.h"
#include "Common/SpecialPower.h"
#include "Common/Team.h"
#include "GameClient/BuffDraw.h"
#include "GameClient/FXPlayback.h"
#include "GameClient/LiveFX.h"
#include "GameLogic/GameMessage.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Module/SpecialPowerModules.h"
#include "GameClient/ParticleSys.h"
#include "GameLogic/AttributeModifiers.h"
#include "GameLogic/Object/AttributeModifierPool.h"
#include "GameLogic/Object/Object.h"
#include "Libraries/WWVegas/WW3D2/meshrender.h"

#include <map>
#include <memory>
#include <stdexcept>
#include <set>
#include <string>
#include <vector>

TEST_CASE("SPELL-4: ClientBuffs follows BuffManager::TurnOnBuff / MakeNormalBuff / TurnOff and TBuff::UpdateFade (RW 0x764483, 0x7641A2, 0x4D1417)")
{
	ClientBuffs b;
	// types 1 .. 8 only; a template and a model needed
	CHECK_FALSE(b.turnOn(7, 0, "HealingBuff", "EXHealbuff", 72, 100));
	CHECK_FALSE(b.turnOn(7, 9, "HealingBuff", "EXHealbuff", 72, 100));
	CHECK_FALSE(b.turnOn(7, 2, "", "EXHealbuff", 72, 100));
	CHECK(b.count() == 0u);
	REQUIRE(b.turnOn(7, 2, "HealingBuff", "EXHealbuff", 72, 100));
	REQUIRE(b.count() == 1u);
	const ClientBuffs::Buff &h = b.buffs().begin()->second;
	CHECK(h.object == 7u);
	CHECK(h.active);
	CHECK(h.expireFrame == 172u);
	CHECK(h.state == ClientBuffs::FADE_IN);
	CHECK(h.opacity == 0.0f);
	const std::uint64_t first = h.serial;
	// the fade: 1/12 a drawn frame, ON at the 12th (0.083333336 * 12 rounds to 1 or above in float steps)
	int frames = 0;
	while (b.buffs().begin()->second.state == ClientBuffs::FADE_IN)
	{
		b.update(101);
		++frames;
		REQUIRE(frames < 20); // tolerance: a loop guard only (the exact count is checked after the loop)
	}
	CHECK(frames == 13); // 12 float additions of 0.083333336 stay below 1.0: the 13th step reaches it (clamped to 1)
	CHECK(b.buffs().begin()->second.opacity == 1.0f);
	// the same template again: kept (the same TBuff), the expiry moved
	REQUIRE(b.turnOn(7, 2, "HealingBuff", "EXHealbuff", 72, 150));
	CHECK(b.buffs().begin()->second.serial == first);
	CHECK(b.buffs().begin()->second.expireFrame == 222u);
	// the expiry: kept on its own frame, off one past it (RW 0x76445B: cmp, jbe)
	b.update(222);
	CHECK(b.buffs().begin()->second.state == ClientBuffs::ON);
	CHECK(b.buffs().begin()->second.active);
	b.update(223);
	CHECK(b.buffs().begin()->second.state == ClientBuffs::FADE_OUT);
	CHECK_FALSE(b.buffs().begin()->second.active);
	// a refresh while fading out: back to ON at opacity 1, the same TBuff
	REQUIRE(b.turnOn(7, 2, "HealingBuff", "EXHealbuff", 10, 222));
	CHECK(b.buffs().begin()->second.state == ClientBuffs::ON);
	CHECK(b.buffs().begin()->second.opacity == 1.0f);
	CHECK(b.buffs().begin()->second.serial == first);
	// another template of the type replaces it (a new TBuff)
	REQUIRE(b.turnOn(7, 2, "LeadershipBuffInfantryLvl1", "EXLeadership", 10, 222));
	CHECK(b.count() == 1u);
	CHECK(b.buffs().begin()->second.thing == "LeadershipBuffInfantryLvl1");
	CHECK(b.buffs().begin()->second.serial != first);
	// another type is another instance
	REQUIRE(b.turnOn(7, 3, "HealingBuff", "EXHealbuff", 10, 222));
	CHECK(b.count() == 2u);
	// a turn-off fades out (not immediate); the faded TBuff stays, at opacity 0, until the first client frame of the next logic frame (RW 0x764503)
	b.turnOff(7, 3, false);
	b.update(223); // it was at 0: one step down, gone
	REQUIRE(b.count() == 2u);
	CHECK(b.buffs().rbegin()->second.type == 3);
	CHECK(b.buffs().rbegin()->second.state == ClientBuffs::GONE);
	CHECK(b.buffs().rbegin()->second.opacity == 0.0f);
	b.update(223);
	CHECK(b.count() == 2u);
	b.update(224);
	CHECK(b.count() == 1u);
	b.turnOff(7, 2, true); // immediate
	CHECK(b.count() == 0u);
	// a turn-on of the same template after the fade ended but before the refresh: only state 2 is put back (RW 0x764205), so the TBuff stays gone and the next
	// refresh releases it (RW 0x764470), however long the new life is
	REQUIRE(b.turnOn(7, 3, "HealingBuff", "EXHealbuff", 10, 300));
	b.update(300);
	b.turnOff(7, 3, false);
	b.update(300);
	REQUIRE(b.buffs().begin()->second.state == ClientBuffs::GONE);
	REQUIRE(b.turnOn(7, 3, "HealingBuff", "EXHealbuff", 1000, 300));
	CHECK(b.buffs().begin()->second.state == ClientBuffs::GONE);
	CHECK(b.buffs().begin()->second.shownOpacity() == 0.0f);
	b.update(301);
	CHECK(b.count() == 0u);
	// the object's death releases all its buffs at once
	REQUIRE(b.turnOn(8, 1, "HealingBuff", "EXHealbuff", 10, 0));
	REQUIRE(b.turnOn(8, 4, "HealingBuff", "EXHealbuff", 10, 0));
	REQUIRE(b.turnOn(9, 4, "HealingBuff", "EXHealbuff", 10, 0));
	b.removeObject(8);
	CHECK(b.count() == 1u);
	CHECK(b.buffs().begin()->second.object == 9u);
	// W3DBuffBuffer::addBuff: 1000 TBuffs of a model at most, whatever their templates (RW 0x4D33AE, case ignored)
	ClientBuffs many;
	for (ObjectID id = 1; id <= 1000; ++id)
	{
		REQUIRE(many.turnOn(id, 2, "HealingBuff", "EXHealbuff", 10, 0));
	}
	CHECK_FALSE(many.turnOn(1001, 2, "HealingBuff", "EXHealbuff", 10, 0));
	CHECK_FALSE(many.turnOn(1001, 2, "OtherBuff", "exhealbuff", 10, 0));
	CHECK(many.turnOn(1001, 2, "OtherBuff", "EXOther", 10, 0));
	many.removeObject(1);
	CHECK(many.turnOn(1002, 2, "HealingBuff", "EXHealbuff", 10, 0));
}

TEST_CASE("SPELL-4: a Debuff hides LeaderShip and Buff, LeaderShip hides Buff (RW 0x7643F9, table RW 0xDA5280); the hidden buff keeps fading")
{
	auto of = [](const ClientBuffs &b, int type) -> const ClientBuffs::Buff & { return b.buffs().at(std::make_pair((ObjectID)7, type)); };
	ClientBuffs b;
	REQUIRE(b.turnOn(7, 6, "B", "EXPosBuff", 1000, 100));
	REQUIRE(b.turnOn(8, 6, "B", "EXPosBuff", 1000, 100));
	b.update(100);
	CHECK_FALSE(of(b, 6).suppressed);
	CHECK(of(b, 6).shownOpacity() == 0.083333336f);
	// LeaderShip: Buff hidden from the turn-on on (RW 0x7644E2), still fading in; another object's Buff is not touched
	REQUIRE(b.turnOn(7, 2, "L", "EXLeaderbuff", 1000, 100));
	CHECK(of(b, 6).suppressed);
	CHECK_FALSE(of(b, 2).suppressed);
	CHECK_FALSE(b.buffs().at(std::make_pair((ObjectID)8, 6)).suppressed);
	b.update(100);
	CHECK(of(b, 6).opacity == 0.083333336f + 0.083333336f);
	CHECK(of(b, 6).shownOpacity() == 0.0f);
	CHECK(of(b, 2).shownOpacity() == 0.083333336f);
	// Debuff: both hidden
	REQUIRE(b.turnOn(7, 7, "D", "EXDebuff", 1000, 100));
	CHECK(of(b, 2).suppressed);
	CHECK(of(b, 6).suppressed);
	CHECK_FALSE(of(b, 7).suppressed);
	// the other types hide nothing and are not hidden
	for (int type : { 1, 3, 4, 5, 8 })
	{
		REQUIRE(b.turnOn(7, type, "O", "EXO", 1000, 100));
		CHECK_FALSE(of(b, type).suppressed);
	}
	CHECK_FALSE(of(b, 7).suppressed);
	// the Debuff turned off: nothing changes before the next logic frame's refresh; there both show, for LeaderShip was hidden in the refresh before and its
	// mask does not count (RW 0x76431D reads + 0x45); one logic frame later it hides Buff again
	b.turnOff(7, 7, false);
	b.update(100);
	CHECK(of(b, 2).suppressed);
	CHECK(of(b, 6).suppressed);
	b.update(101);
	CHECK_FALSE(of(b, 2).suppressed);
	CHECK_FALSE(of(b, 6).suppressed);
	b.update(101); // a second client frame of the logic frame refreshes nothing
	CHECK_FALSE(of(b, 6).suppressed);
	b.update(102);
	CHECK_FALSE(of(b, 2).suppressed);
	CHECK(of(b, 6).suppressed);
}

TEST_CASE("SPELL-4: a dead object's buffs fade out (RW 0x68D950), and the fade steps once per mesh of the model (RW 0x4D2088)")
{
	ClientBuffs b;
	REQUIRE(b.turnOn(7, 2, "L", "EXLeaderbuff", 1000, 100));
	REQUIRE(b.turnOn(7, 7, "D", "EXCripple", 1000, 100, 3));
	REQUIRE(b.turnOn(8, 5, "I", "EXIceStun", 1000, 100, 2));
	int ice = 0, cripple = 0, leader = 0;
	for (int frame = 1; frame <= 13; ++frame)
	{
		b.update(100);
		auto done = [&](ObjectID id, int type, int &at) { at = !at && b.buffs().at(std::make_pair(id, type)).state == ClientBuffs::ON ? frame : at; };
		done(7, 2, leader);
		done(7, 7, cripple);
		done(8, 5, ice);
	}
	CHECK(leader == 13); // 13 steps
	CHECK(ice == 7);
	CHECK(cripple == 5);
	b.ownerDead(7);
	CHECK(b.buffs().at(std::make_pair((ObjectID)7, 2)).state == ClientBuffs::FADE_OUT);
	CHECK(b.buffs().at(std::make_pair((ObjectID)7, 7)).state == ClientBuffs::FADE_OUT);
	CHECK_FALSE(b.buffs().at(std::make_pair((ObjectID)7, 2)).active);
	CHECK(b.buffs().at(std::make_pair((ObjectID)8, 5)).state == ClientBuffs::ON);
	b.update(100);
	b.ownerDead(7); // called again while it fades: the fade goes on
	b.update(100);
	CHECK(b.buffs().at(std::make_pair((ObjectID)7, 2)).opacity == (1.0f - 0.083333336f) - 0.083333336f);
}

TEST_CASE("SPELL-4: a buff's model is counted by its meshes; one that does not load, or has no mesh, is named and not guessed (S-4642)")
{
	using namespace w3dsynth;
	MemoryFileSource fs;
	SynthMesh m;
	m.Vertices = { { 0, 0, 0 }, { 1, 0, 0 }, { 1, 1, 0 } };
	m.Triangles = { 0, 1, 2 };
	m.Container = "SBTWO";
	std::vector<std::uint8_t> bytes;
	for (const char *name : { "A", "B" })
	{
		m.Name = name;
		append(bytes, meshChunk(m));
	}
	append(bytes, hlodChunk("SBTWO", "SBTWO", { { "SBTWO.A", 0 }, { "SBTWO.B", 0 } }));
	fs.Add("art\\w3d\\sb\\sbtwo.w3d", bytes);
	fs.Add("art\\w3d\\sb\\sbnone.w3d", hlodChunk("SBNONE", "SBNONE", {}));
	WW3DAssetManager assets(fs);
	std::string error;
	CHECK(LiveFX::buffMeshCount(assets, "SBTWO", &error) == 2u);
	CHECK(error.empty());
	CHECK(LiveFX::buffMeshCount(assets, "SBNONE", &error) == 0u);
	CHECK(error == "its model SBNONE has no mesh");
	error.clear();
	CHECK(LiveFX::buffMeshCount(assets, "SBGONE", &error) == 0u);
	CHECK(error.rfind("its model SBGONE does not load: ", 0) == 0u);
}

namespace
{
// the render side as the device runs it: six drawn frames (30 a second) to a logic frame (5 a second); a drawn frame plays the queued logic effects and steps the
// buffs on the logic frame it sees (GodotGameWorld::syncBuffs)
std::unique_ptr<LiveFX> makeFx(FXPlayback &playback, LiveGame &game)
{
	const std::vector<std::string> errors = playback.loadRetailData();
	if (!errors.empty())
	{
		throw std::runtime_error("FX data: " + errors.front());
	}
	return std::make_unique<LiveFX>(game, playback);
}

struct BuffWorld
{
	hudtest::Rig rig;
	FXPlayback playback;
	std::unique_ptr<LiveFX> fxOwner;
	LiveFX &fx;
	std::unique_ptr<RetailObjectWorld::ContextScope> context;
	Object *book = nullptr;
	Object *anchor = nullptr;

	BuffWorld(hudtest::SharedWorld &s, const char *faction, const char *citadel, std::initializer_list<const char *> sciences)
		: rig(s, "map mp fall back 4p", faction)
		, playback(*s.mount->fs, RandomAlgorithm::RotWK_GameDat_LCG)
		, fxOwner(makeFx(playback, *rig.game))
		, fx(*fxOwner)
		, context(s.world->enterContext())
	{
		std::string err;
		anchor = rig.game->createObject(citadel, rig.index(), Coord3D{ 600.0f, 600.0f, 0.0f }, 0.0f, &err);
		REQUIRE_MESSAGE(anchor, err);
		anchor->friend_onBuildComplete();
		for (const char *sci : sciences)
		{
			rig.local->science().grantScience(TheScienceStore->getScienceFromInternalName(sci));
		}
	}
	unsigned frame() { return rig.logic().getFrame(); }
	void drawn()
	{
		rig.game->advance(0.2 / 6.0);
		fx.flushPending();
		fx.updateBuffOwners();
		fx.buffs().update(frame());
		playback.step();
	}
	void logicFrames(int n)
	{
		const unsigned target = frame() + (unsigned)n;
		int guard = 0;
		while (frame() < target)
		{
			drawn();
			REQUIRE(++guard < 100 * n + 100); // tolerance: a loop guard only
		}
	}
	void findBook()
	{
		book = SpecialPowerModules::findSpellBookObject(rig.logic(), *rig.local);
		REQUIRE(book);
	}
	void cast(const char *power, const Coord3D &at)
	{
		const SpecialPowerTemplate *p = TheSpecialPowerStore->findSpecialPowerTemplate(power);
		REQUIRE(p);
		GameMessage m(MSG_DO_SPECIAL_POWER_AT_LOCATION, rig.index());
		m.appendIntegerArgument((int)p->getID());
		m.appendLocationArgument(at);
		m.appendObjectIDArgument(INVALID_ID);
		m.appendIntegerArgument(0);
		m.appendObjectIDArgument(book->getID());
		rig.game->commands().append(m);
	}
	size_t particles(const std::string &name) const
	{
		size_t n = 0;
		playback.particles().forEachSystem([&](const FXParticleSystem::ParticleSystem &sys) { n += sys.getTemplate().getName() == name ? 1u : 0u; });
		return n;
	}
};

// (template / model) -> how many of `ids` carry that buff
std::map<std::string, int> buffsOn(const ClientBuffs &b, const std::set<ObjectID> &ids)
{
	std::map<std::string, int> out;
	for (const auto &kv : b.buffs())
	{
		if (ids.count(kv.second.object))
		{
			++out[kv.second.thing + "/" + kv.second.model];
		}
	}
	return out;
}

std::set<ObjectID> membersOf(GameLogic &logic, const Object &horde, const std::string &memberTemplate)
{
	std::set<ObjectID> out;
	for (Object *o = logic.getFirstObject(); o; o = o->getNextObject())
	{
		if (o != &horde && o->getTemplate()->getName() == memberTemplate && o->getControllingPlayer() == horde.getControllingPlayer())
		{
			out.insert(o->getID());
		}
	}
	return out;
}

ActiveBody &bodyOf(GameLogic &logic, ObjectID id)
{
	Object *o = logic.findObjectByID(id);
	REQUIRE(o);
	ActiveBody *body = dynamic_cast<ActiveBody *>(o->getBodyModule());
	REQUIRE(body);
	return *body;
}

const AttributeModifierPool *poolOf(GameLogic &logic, ObjectID id)
{
	Object *o = logic.findObjectByID(id);
	REQUIRE(o);
	return static_cast<const AttributeModifierPool *>(o->findModule("AttributeModifierPoolUpdate"));
}

// the product of an attribute over a unit's pool at the current frame: false when no live entry answers it
bool poolProduct(GameLogic &logic, ObjectID id, int type, float &out)
{
	const AttributeModifierPool *pool = poolOf(logic, id);
	return pool && pool->product(type, nullptr, true, out);
}

// every drawn frame until the first buff exists; the logic frame it appeared in
unsigned runUntilBuffs(BuffWorld &w)
{
	for (int i = 0; i < 400 && w.fx.buffs().count() == 0u; ++i) // tolerance: a loop guard (the check below fails when it ran out)
	{
		w.drawn();
	}
	REQUIRE(w.fx.buffs().count() > 0u); // tolerance: the caller pins the exact count right after; this only fails the wait loop that ran out
	return w.frame();
}

// the buffs' expiry as the drawn frames see it: all `expected` buffs active while the logic frame is not past `expire`; at the first drawn frame past it
// every one is fading out (inactive). `fadeSteps`: the drawn frames of the fade, opacity 1 -> 0 at 1/12 a step; the faded buffs are released by the first
// drawn frame of the logic frame after
void checkExpiry(BuffWorld &w, const std::set<ObjectID> &ids, unsigned expire, size_t expected, int &fadeSteps)
{
	bool crossed = false;
	unsigned goneFrame = 0;
	for (int guard = 0; guard < 4000; ++guard) // tolerance: a loop guard only
	{
		w.drawn();
		size_t active = 0, fading = 0, gone = 0;
		for (const auto &kv : w.fx.buffs().buffs())
		{
			if (ids.count(kv.second.object))
			{
				active += kv.second.active ? 1u : 0u;
				fading += kv.second.state == ClientBuffs::FADE_OUT ? 1u : 0u;
				gone += kv.second.state == ClientBuffs::GONE ? 1u : 0u;
			}
		}
		if (goneFrame)
		{
			if (w.frame() == goneFrame)
			{
				REQUIRE(gone == expected);
				continue;
			}
			REQUIRE(w.frame() == goneFrame + 1u);
			REQUIRE(buffsOn(w.fx.buffs(), ids).empty());
			return;
		}
		if (!crossed && w.frame() <= expire)
		{
			REQUIRE(active == expected);
			REQUIRE(fading == 0u);
			continue;
		}
		if (!crossed)
		{
			crossed = true;
			REQUIRE(w.frame() == expire + 1u); // six drawn frames a logic frame: the first one past the expiry
			REQUIRE(active == 0u);
			REQUIRE(fading == expected);
			fadeSteps = 0;
		}
		++fadeSteps;
		if (gone)
		{
			REQUIRE(gone == expected);
			goneFrame = w.frame();
		}
	}
	FAIL("the buffs never went");
}
} // namespace

TEST_CASE("SPELL-4 retail: the 22 buff templates' W3DBuffDraw: the model, its meshes and PreDraw (only the Leadership glows are drawn first)")
{
	if (!hudtest::haveWorld("spell4 buff templates"))
	{
		return;
	}
	hudtest::SharedWorld &s = hudtest::shared();
	BuffWorld w(s, "FactionMen", "MenFortressCitadel", {});
	struct Want
	{
		const char *thing, *model;
		unsigned meshes;
		bool preDraw;
	};
	std::vector<Want> all = { { "HealingBuff", "EXHealbuff", 1u, false }, { "HealingBuffBig", "EXHealbiggest", 1u, false }, { "CripplingStrikeBuff", "EXCripple", 3u, false },
		{ "DominateBuff", "EXDominate", 3u, false }, { "DeBuff", "EXDebuff", 1u, false }, { "PositiveAtkBuff", "EXPosBuff", 1u, false },
		{ "PoisonBuff", "EXPoisonBuff", 1u, false }, { "IceStunBuff", "EXIceStun", 2u, false } };
	for (const char *leader : { "InfantryLvl1", "InfantryLvl2", "InfantryLvl3", "OrcLvl1", "OrcLvl2", "OrcLvl3", "CavalryLvl1", "CavalryLvl2", "CavalryLvl3", "TrollLvl1",
			 "TrollLvl2", "TrollLvl3", "Cavalry", "Troll" })
	{
		all.push_back({ leader, "EXLeaderbuff", 1u, true });
	}
	REQUIRE(all.size() == 22u);
	FXDummyObject unit;
	for (const Want &want : all)
	{
		const std::string thing = want.preDraw ? std::string("LeadershipBuff") + want.thing : want.thing;
		CAPTURE(thing);
		++unit.id;
		REQUIRE(w.fx.turnOnBuff(unit, 1, thing, 10));
		auto it = w.fx.buffs().buffs().find(std::make_pair((ObjectID)unit.id, 1));
		REQUIRE(it != w.fx.buffs().buffs().end());
		CHECK(it->second.model == want.model);
		CHECK(it->second.meshCount == want.meshes);
		CHECK(it->second.preDraw == want.preDraw);
		// plain meshes all: W3D_Apply_Buff_Pass's vertex path (pivot translation only) is the one that draws them
		const RenderObjPrototype *proto = w.rig.game->assets().Create_Render_Obj(want.model, nullptr);
		REQUIRE(proto);
		for (const RenderSubObject &sub : proto->SubObjects)
		{
			if (sub.Mesh)
			{
				CHECK((sub.Mesh->Header.Attributes & W3D_MESH_FLAG_GEOMETRY_TYPE_MASK) == (unsigned)W3D_MESH_FLAG_GEOMETRY_TYPE_NORMAL);
				// and every surface takes the buff pass: an FX shader material would keep its own look (S-4642)
				MeshRenderData render;
				std::string error;
				REQUIRE_MESSAGE(Build_Mesh_Render_Data(*sub.Mesh, render, &error), error);
				CHECK_FALSE(render.Surfaces.empty());
				for (const MeshDrawSurface &surface : render.Surfaces)
				{
					CHECK(surface.Kind == MATERIAL_CLASSIC);
				}
			}
		}
	}
	CHECK(w.fx.buffErrors().empty());
	// the load's list (GameWorld::prewarm_match_models): each model an FXList can put on a unit, once, with its pass
	const std::vector<std::pair<std::string, bool>> listed = w.fx.buffModels();
	std::string names;
	for (const auto &[model, preDraw] : listed)
	{
		names += model + (preDraw ? "+pre " : " ");
	}
	CHECK(names == "EXCripple EXDebuff EXDominate EXHealbiggest EXHealbuff EXIceStun EXLeaderbuff+pre EXPoisonBuff EXPosBuff ");
}

TEST_CASE("SPELL-4 retail: a unit that dies fades its buff out (RW 0x68D950, LiveFX::updateBuffOwners), a living one keeps its own")
{
	if (!hudtest::haveWorld("spell4 buff owner death"))
	{
		return;
	}
	hudtest::SharedWorld &s = hudtest::shared();
	BuffWorld w(s, "FactionMen", "MenFortressCitadel", {});
	FXDummyObject unit;
	std::vector<Object *> soldiers;
	for (float x : { 900.0f, 950.0f })
	{
		std::string err;
		Object *o = w.rig.game->createObject("GondorFighter", w.rig.index(), Coord3D{ x, 700.0f, w.rig.logic().getGroundHeight(x, 700.0f) }, 0.0f, &err);
		REQUIRE_MESSAGE(o, err);
		soldiers.push_back(o);
		unit.id = o->getID();
		REQUIRE(w.fx.turnOnBuff(unit, 1, "HealingBuff", 100));
	}
	auto of = [&w](const Object *o) -> const ClientBuffs::Buff & { return w.fx.buffs().buffs().at(std::make_pair(o->getID(), 1)); };
	w.fx.updateBuffOwners();
	CHECK(of(soldiers[0]).active);
	CHECK(of(soldiers[1]).active);
	soldiers[0]->friend_setEffectivelyDead(true);
	w.fx.updateBuffOwners();
	CHECK_FALSE(of(soldiers[0]).active);
	CHECK(of(soldiers[0]).state == ClientBuffs::FADE_OUT);
	CHECK(of(soldiers[1]).active);
	CHECK(of(soldiers[1]).state == ClientBuffs::FADE_IN);
}

TEST_CASE("SPELL-4 retail: Heal heals exactly 15 soldiers to full and puts HealingBuff (EXHealbuff, 12 logic frames) on each; the no-cast control shows neither")
{
	if (!hudtest::haveWorld("spell4 heal buffs"))
	{
		return;
	}
	hudtest::SharedWorld &s = hudtest::shared();
	BuffWorld w(s, "FactionMen", "MenFortressCitadel", { "SCIENCE_Heal" });
	std::string err;
	const Coord3D at{ 900.0f, 700.0f, w.rig.logic().getGroundHeight(900.0f, 700.0f) };
	Object *horde = w.rig.game->createObject("GondorFighterHorde", w.rig.index(), at, 0.0f, &err);
	REQUIRE_MESSAGE(horde, err);
	w.logicFrames(10);
	w.findBook();
	const std::set<ObjectID> soldiers = membersOf(w.rig.logic(), *horde, "GondorFighter");
	REQUIRE(soldiers.size() == 15u);
	float max = 0.0f;
	for (ObjectID id : soldiers)
	{
		ActiveBody &b = bodyOf(w.rig.logic(), id);
		max = b.getMaxHealth();
		b.internalChangeHealth(-40.0f); // Heal gives 60% of the maximum: 120 of 200
	}
	REQUIRE(max == 200.0f);
	// the no-fix control: the same scene for as long as the cast takes, no cast: no buff, nobody healed, no effect played
	const unsigned long long fxBefore = w.rig.logic().fxEvents().total();
	w.logicFrames(8);
	CHECK(w.fx.buffs().count() == 0u);
	CHECK(w.rig.logic().fxEvents().total() == fxBefore);
	for (ObjectID id : soldiers)
	{
		CHECK(bodyOf(w.rig.logic(), id).getHealth() == 160.0f);
	}
	// the cast
	w.cast("SpellBookHeal", at);
	const unsigned appeared = runUntilBuffs(w);
	CHECK(w.fx.buffErrors().empty());
	CHECK(buffsOn(w.fx.buffs(), soldiers) == std::map<std::string, int>{ { "HealingBuff/EXHealbuff", 15 } });
	CHECK(w.fx.buffs().count() == 15u); // nobody else carries one
	for (const auto &kv : w.fx.buffs().buffs())
	{
		CHECK(kv.second.type == 1); // BuffType = Healing
		CHECK(kv.second.expireFrame == appeared + 12u); // BuffLifeTime 2400 ms = 12 logic frames
	}
	w.logicFrames(1);
	for (ObjectID id : soldiers)
	{
		CHECK(bodyOf(w.rig.logic(), id).getHealth() == 200.0f); // 160 + 120 = 280, capped at the maximum
	}
	{
		const auto &sites = w.rig.logic().fxEvents().perSite();
		auto it = sites.find("PlayerHealSpecialPower HealFX");
		REQUIRE(it != sites.end());
		CHECK(it->second == 16u); // one HealFX per healed object: the 15 soldiers and their horde (BuffNugget gives a HORDE no buff: 15 buffs)
	}
	int fadeSteps = 0;
	checkExpiry(w, soldiers, appeared + 12u, 15u, fadeSteps);
	CHECK(fadeSteps == 13); // the fade out: 12 steps of 1/12 from the full opacity; the 13th reaches 0 (the float sum of 12 stays above it)
	CHECK(w.fx.buffs().count() == 0u);
}

TEST_CASE("SPELL-4 retail: Rallying Call gives exactly 15 soldiers its modifier (damage x1.5, armour x0.5, 300 logic frames) and LeadershipBuffInfantryLvl1 (305 frames); neither without the cast")
{
	if (!hudtest::haveWorld("spell4 rally buffs"))
	{
		return;
	}
	hudtest::SharedWorld &s = hudtest::shared();
	BuffWorld w(s, "FactionMen", "MenFortressCitadel", { "SCIENCE_RallyingCallMP" });
	std::string err;
	const Coord3D at{ 900.0f, 700.0f, w.rig.logic().getGroundHeight(900.0f, 700.0f) };
	Object *horde = w.rig.game->createObject("GondorFighterHorde", w.rig.index(), at, 0.0f, &err);
	REQUIRE_MESSAGE(horde, err);
	w.logicFrames(10);
	w.findBook();
	const std::set<ObjectID> soldiers = membersOf(w.rig.logic(), *horde, "GondorFighter");
	REQUIRE(soldiers.size() == 15u);
	const ModifierListTemplate *list = TheAttributeModifierStore->get(TheAttributeModifierStore->findIndex("SpellBookRallyingCallModifier"));
	REQUIRE(list);
	float wantDamage = 0.0f, wantArmor = 0.0f;
	REQUIRE(list->value(ATTRIBUTE_DAMAGE_MULT, nullptr, wantDamage));
	REQUIRE(list->value(ATTRIBUTE_ARMOR, nullptr, wantArmor));
	CHECK(wantDamage == 1.5f);
	CHECK(wantArmor == 0.5f);
	// the no-fix control: no cast, no modifier and no buff
	w.logicFrames(8);
	CHECK(w.fx.buffs().count() == 0u);
	for (ObjectID id : soldiers)
	{
		float v = 0.0f;
		CHECK_FALSE(poolProduct(w.rig.logic(), id, ATTRIBUTE_DAMAGE_MULT, v));
	}
	// the cast: the logic frame the modifier first answers is the frame it was added in; it ends 300 frames later (Duration 60000 ms)
	w.cast("SpellBookRallyingCall", at);
	unsigned added = 0;
	for (int i = 0; i < 20 && added == 0u; ++i)
	{
		w.drawn();
		float v = 0.0f;
		if (poolProduct(w.rig.logic(), *soldiers.begin(), ATTRIBUTE_DAMAGE_MULT, v))
		{
			added = w.frame();
		}
	}
	REQUIRE(added != 0u);
	for (ObjectID id : soldiers)
	{
		float d = 0.0f, a = 0.0f;
		CHECK(poolProduct(w.rig.logic(), id, ATTRIBUTE_DAMAGE_MULT, d));
		CHECK(poolProduct(w.rig.logic(), id, ATTRIBUTE_ARMOR, a));
		CHECK(d == wantDamage);
		CHECK(a == wantArmor);
	}
	const unsigned appeared = runUntilBuffs(w);
	CHECK(appeared == added);
	CHECK(w.fx.buffErrors().empty());
	CHECK(buffsOn(w.fx.buffs(), soldiers) == std::map<std::string, int>{ { "LeadershipBuffInfantryLvl1/EXLeaderbuff", 15 } });
	CHECK(w.fx.buffs().count() == 15u);
	for (const auto &kv : w.fx.buffs().buffs())
	{
		CHECK(kv.second.type == 2); // BuffType = LeaderShip
		CHECK(kv.second.expireFrame == appeared + 305u); // BuffLifeTime 61000 ms
	}
	CHECK(w.particles("SpellRallyingCallCircles") == 1u); // the power's TriggerFX at the location
	// the modifier's boundary: live at +299, gone at +300 (the pool's own frame < expiry test)
	while (w.frame() < added + 299u)
	{
		w.drawn();
	}
	for (ObjectID id : soldiers)
	{
		float d = 0.0f;
		CHECK(poolProduct(w.rig.logic(), id, ATTRIBUTE_DAMAGE_MULT, d));
	}
	while (w.frame() < added + 300u)
	{
		w.drawn();
	}
	for (ObjectID id : soldiers)
	{
		float d = 0.0f;
		CHECK_FALSE(poolProduct(w.rig.logic(), id, ATTRIBUTE_DAMAGE_MULT, d));
	}
	// the glow outlives it by the 5 frames BuffLifeTime 61000 adds to Duration 60000
	for (const auto &kv : w.fx.buffs().buffs())
	{
		CHECK(kv.second.active);
	}
	int fadeSteps = 0;
	checkExpiry(w, soldiers, appeared + 305u, 15u, fadeSteps);
	CHECK(fadeSteps == 13);
}

TEST_CASE("SPELL-4 retail: Rebuild plays SpellRebuild and SpellRebuildDots on each structure it rebuilds (and heals it to full); no cast, no particles")
{
	if (!hudtest::haveWorld("spell4 rebuild particles"))
	{
		return;
	}
	hudtest::SharedWorld &s = hudtest::shared();
	BuffWorld w(s, "FactionMen", "MenFortressCitadel", { "SCIENCE_Rebuild" });
	std::string err;
	const Coord3D at{ 1700.0f, 1700.0f, w.rig.logic().getGroundHeight(1700.0f, 1700.0f) };
	std::vector<ObjectID> farms;
	for (int i = 0; i < 2; ++i)
	{
		Object *f = w.rig.game->createObject("GondorFarm", w.rig.index(), Coord3D{ at.x + 60.0f * (float)i, at.y, at.z }, 0.0f, &err);
		REQUIRE_MESSAGE(f, err);
		f->friend_onBuildComplete();
		farms.push_back(f->getID());
	}
	w.logicFrames(10);
	w.findBook();
	float max = 0.0f;
	for (ObjectID id : farms)
	{
		ActiveBody &b = bodyOf(w.rig.logic(), id);
		max = b.getMaxHealth();
		b.internalChangeHealth(-1000.0f);
	}
	REQUIRE(max == 2000.0f); // GondorFarm
	// the control
	const unsigned long long fxBefore = w.rig.logic().fxEvents().total();
	w.logicFrames(8);
	CHECK(w.particles("SpellRebuild") == 0u);
	CHECK(w.particles("SpellRebuildDots") == 0u);
	for (ObjectID id : farms)
	{
		CHECK(bodyOf(w.rig.logic(), id).getHealth() == max - 1000.0f);
	}
	CHECK(w.rig.logic().fxEvents().total() == fxBefore);
	w.cast("SpellBookRebuild", at);
	size_t rebuild = 0, dots = 0;
	for (int i = 0; i < 40 && rebuild == 0u; ++i)
	{
		w.drawn();
		rebuild = w.particles("SpellRebuild");
		dots = w.particles("SpellRebuildDots");
	}
	const unsigned long long healedFx = w.rig.logic().fxEvents().total() - fxBefore;
	MESSAGE("rebuild: " << healedFx << " HealFX events, " << rebuild << " SpellRebuild, " << dots << " SpellRebuildDots systems");
	CHECK(healedFx == 2u); // the two farms: the citadel is out of the radius
	CHECK(rebuild == 2u);
	CHECK(dots == 2u);
	for (ObjectID id : farms)
	{
		CHECK(bodyOf(w.rig.logic(), id).getHealth() == max); // + 4000, capped
	}
	CHECK(w.fx.buffErrors().empty());
}

TEST_CASE("SPELL-4 retail: Isengard's War Chant gives its modifier and the PositiveAtkBuff glow (EXPosBuff, 300 frames) to the same soldiers, and plays SpellWarChant; no cast, none")
{
	if (!hudtest::haveWorld("spell4 war chant"))
	{
		return;
	}
	hudtest::SharedWorld &s = hudtest::shared();
	BuffWorld w(s, "FactionIsengard", "IsengardFortressCitadel", { "SCIENCE_WarChant" });
	std::string err;
	const Coord3D at{ 900.0f, 700.0f, w.rig.logic().getGroundHeight(900.0f, 700.0f) };
	Object *horde = w.rig.game->createObject("IsengardFighterHorde", w.rig.index(), at, 0.0f, &err);
	REQUIRE_MESSAGE(horde, err);
	w.logicFrames(10);
	w.findBook();
	const std::set<ObjectID> soldiers = membersOf(w.rig.logic(), *horde, "IsengardFighter");
	MESSAGE("war chant soldiers " << soldiers.size());
	REQUIRE(soldiers.size() == 15u);
	w.logicFrames(8);
	CHECK(w.fx.buffs().count() == 0u);
	CHECK(w.particles("SpellWarChant") == 0u);
	w.cast("SpellBookWarChant", at);
	unsigned added = 0;
	for (int i = 0; i < 20 && added == 0u; ++i)
	{
		w.drawn();
		float v = 0.0f;
		if (poolProduct(w.rig.logic(), *soldiers.begin(), ATTRIBUTE_DAMAGE_MULT, v))
		{
			added = w.frame();
		}
	}
	REQUIRE(added != 0u);
	const unsigned appeared = runUntilBuffs(w);
	CHECK(appeared == added);
	std::set<ObjectID> modified;
	for (ObjectID id : soldiers)
	{
		float d = 0.0f, a = 0.0f;
		if (poolProduct(w.rig.logic(), id, ATTRIBUTE_DAMAGE_MULT, d))
		{
			CHECK(d == 1.5f);
			CHECK(poolProduct(w.rig.logic(), id, ATTRIBUTE_ARMOR, a));
			CHECK(a == 0.5f);
			modified.insert(id);
		}
	}
	CHECK(modified.size() == 15u);
	CHECK(buffsOn(w.fx.buffs(), soldiers) == std::map<std::string, int>{ { "PositiveAtkBuff/EXPosBuff", 15 } });
	CHECK(w.fx.buffs().count() == 15u);
	for (const auto &kv : w.fx.buffs().buffs())
	{
		CHECK(kv.second.expireFrame == appeared + 300u); // BuffLifeTime 60000 ms
	}
	CHECK(w.particles("SpellWarChant") == 1u);
	CHECK(w.fx.buffErrors().empty());
	int fadeSteps = 0;
	checkExpiry(w, soldiers, appeared + 300u, 15u, fadeSteps);
	CHECK(fadeSteps == 13);
}
