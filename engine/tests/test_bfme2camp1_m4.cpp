// OpenBFME. GPL-3.0.
// Lane BFME2CAMP1, milestone 4 (MAP GOOD High Pass and Ettenmoors to their victories): the script orders the missions need, each against the RotWK body it
// is ported from.

#include "doctest.h"
#include "CombatTestUtil.h"
#include "ScriptTestUtil.h"

#include "Common/Player.h"
#include "Common/StateHash.h"
#include "Common/Team.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameClient/TutorialSettings.h"
#include "GameLogic/AI/AIGuard.h"
#include "GameLogic/BitFlags.h"
#include "GameLogic/ExperienceLevels.h"
#include "GameLogic/ExperienceWorld.h"
#include "GameLogic/Object/ExperienceTracker.h"
#include "GameLogic/AI/AIHunt.h"
#include "GameLogic/AI/AIStateMachine.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/ScriptEngine/ScriptActions.h"
#include "GameLogic/ScriptEngine/ScriptConditions.h"
#include "GameLogic/ScriptEngine/ScriptEngine.h"

#include <string>
#include <vector>

using namespace scripttest;

namespace
{

void startEngine(GameLogic &logic)
{
	logic.partition().setRegion(0.0f, 0.0f, 1000.0f, 1000.0f);
	ScriptEngine::SideScripts side;
	side.sideName = "";
	static ScriptList empty;
	side.lists.push_back(&empty);
	logic.scriptEngine().newGame({ side }, nullptr, nullptr, false);
}

std::string qual(Team *t)
{
	return t->getControllingPlayer()->getPlayerName() + "/" + t->getName();
}

const AIAttackSquadState *squadState(AIUpdateInterface &ai)
{
	return dynamic_cast<const AIAttackSquadState *>(ai.stateMachine().currentState());
}

std::vector<ObjectID> idsOf(const std::vector<Object *> &objects)
{
	std::vector<ObjectID> out;
	for (const Object *o : objects)
	{
		out.push_back(o->getID());
	}
	return out;
}

} // namespace

TEST_CASE("bfme2camp1 TEAM_ATTACK_TEAM (RW 0x7BF7EC -> AI command 0xD, privateAttackTeam RW 0x66C03D): the machine's goal squad is the victim team's "
		  "members in member order (RW 0x751E97 -> RW 0x8DB149), the AI enters AIAttackSquadState (0x17) and chooseVictim (RW 0x75277F) takes the nearest "
		  "live member by squared 2D distance; when it dies the next one; with none left the state ends (STATE_SUCCESS: idle); the machine's clear deletes "
		  "the squad (RW 0x75464E)")
{
	combattest::CombatWorld w;
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	Object *u = w.unit("Swordsman", 'A', 500.0f, 500.0f);
	Object *far = w.unit("Swordsman", 'B', 500.0f, 700.0f);
	Object *near = w.unit("Swordsman", 'B', 500.0f, 600.0f);
	w.frames(2);
	AIUpdateInterface *ai = u->getAIUpdateInterface();
	REQUIRE(ai != nullptr);
	REQUIRE(ai->stateMachine().goalSquad() == nullptr);
	ScriptActions::execute(e, act("TEAM_ATTACK_TEAM", { sp(3, qual(w.teamA())), sp(3, qual(w.teamB())) }));
	REQUIRE(ai->currentStateId() == (unsigned)AI_ATTACK_SQUAD);
	CHECK(ai->lastCommandSource() == CMD_FROM_SCRIPT);
	const AISquad *squad = ai->stateMachine().goalSquad();
	REQUIRE(squad != nullptr);
	CHECK(squad->objectIDs == idsOf(ScriptConditions::members(*w.teamB()))); // the team's member order (RW 0x66362D)
	CHECK(squad->objectIDs.size() == 2);
	const AIAttackSquadState *st = squadState(*ai);
	REQUIRE(st != nullptr);
	REQUIRE(st->attackMachine() != nullptr);
	// onEnter (RW 0x75345E): the nearest (100 against 200 away; neither within the sword's reach, so no 0.25 scaling) is the attack machine's goal, the
	// machine's goal and the AI's current victim
	CHECK(st->attackMachine()->goalObjectID() == near->getID());
	CHECK(ai->stateMachine().goalObjectID() == near->getID());
	CHECK(ai->currentVictimId() == near->getID());
	// the victim dies: the idle attack machine takes the next live member (RW 0x7535FC -> RW 0x75277F; a dead one is not selectable, RW 0x68DE58)
	near->kill(DAMAGE_UNRESISTABLE, 0);
	ObjectID goal = INVALID_ID;
	for (int i = 0; i < 30 && goal != far->getID(); ++i)
	{
		w.frames(1);
		st = squadState(*ai);
		goal = st && st->attackMachine() ? st->attackMachine()->goalObjectID() : INVALID_ID;
	}
	CHECK(goal == far->getID());
	CHECK(ai->stateMachine().goalObjectID() == far->getID());
	// no live member left: STATE_SUCCESS (RW 0x753607), the state's success is idle (RW 0x753DF2); the squad stays (only the clear deletes it)
	far->kill(DAMAGE_UNRESISTABLE, 0);
	for (int i = 0; i < 30 && ai->currentStateId() == (unsigned)AI_ATTACK_SQUAD; ++i)
	{
		w.frames(1);
	}
	CHECK(ai->currentStateId() != (unsigned)AI_ATTACK_SQUAD);
	CHECK(ai->stateMachine().goalSquad() != nullptr);
	ai->aiIdle(CMD_FROM_SCRIPT); // the machine's clear (vslot 0x14)
	CHECK(ai->stateMachine().goalSquad() == nullptr);
	CHECK(e.stats().unportedActions.empty());
}

TEST_CASE("bfme2camp1 NAMED_ATTACK_TEAM (RW 0x7C8EBB): the named unit attacks the team; a missing unit or team does nothing; the goal squad is hashed "
		  "and saved with the machine (version 2, written only with a squad)")
{
	combattest::CombatWorld w;
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	Object *u = w.unit("Swordsman", 'A', 500.0f, 500.0f);
	u->setName("U");
	Object *enemy = w.unit("Swordsman", 'B', 500.0f, 650.0f);
	w.frames(2);
	AIUpdateInterface *ai = u->getAIUpdateInterface();
	REQUIRE(ai != nullptr);
	// a machine without a squad keeps version 1 (the first byte after the version is the current state's id either way)
	{
		XferSave before;
		ai->stateMachine().xfer(before);
		REQUIRE(before.data().size() > 1); // tolerance: a precondition (the save has a version byte and more), its size is not what is tested
		CHECK(before.data()[0] == 1);
	}
	ScriptActions::execute(e, act("NAMED_ATTACK_TEAM", { sp(14, "Nobody"), sp(3, qual(w.teamB())) }));
	ScriptActions::execute(e, act("NAMED_ATTACK_TEAM", { sp(14, "U"), sp(3, "Bob/NoSuchTeam") }));
	CHECK(ai->currentStateId() != (unsigned)AI_ATTACK_SQUAD);
	ScriptActions::execute(e, act("NAMED_ATTACK_TEAM", { sp(14, "U"), sp(3, qual(w.teamB())) }));
	REQUIRE(ai->currentStateId() == (unsigned)AI_ATTACK_SQUAD);
	REQUIRE(ai->stateMachine().goalSquad() != nullptr);
	CHECK(ai->stateMachine().goalSquad()->objectIDs == std::vector<ObjectID>{ enemy->getID() });
	CHECK(ai->currentVictimId() == enemy->getID());
	// the squad is part of the machine's hash
	StateHasher h1;
	ai->stateMachine().crc(h1);
	ai->stateMachine().goalSquad()->objectIDs.push_back(u->getID());
	StateHasher h2;
	ai->stateMachine().crc(h2);
	CHECK(h1.value() != h2.value());
	ai->stateMachine().goalSquad()->objectIDs.pop_back();
	// saved and loaded back: version 2, the squad's ids
	XferSave saved;
	ai->stateMachine().xfer(saved);
	REQUIRE(saved.data().size() > 1); // tolerance: a precondition (the save has a version byte and more), its size is not what is tested
	CHECK(saved.data()[0] == 2);
	ai->stateMachine().goalSquad()->objectIDs.clear();
	{
		AIStateMachine::LoadGuard guard;
		XferLoad load(saved.data());
		ai->stateMachine().xfer(load);
	}
	REQUIRE(ai->stateMachine().goalSquad() != nullptr);
	CHECK(ai->stateMachine().goalSquad()->objectIDs == std::vector<ObjectID>{ enemy->getID() });
	StateHasher h3;
	ai->stateMachine().crc(h3);
	CHECK(h3.value() == h1.value());
	CHECK(e.stats().unportedActions.empty());
}

TEST_CASE("bfme2camp1 chooseVictim's target test RW 0x747AFE: an UNATTACKABLE member, or a STEALTHED one that is not DETECTED, is not a victim")
{
	combattest::CombatWorld w;
	startEngine(*w.logic);
	Object *enemy = w.unit("Swordsman", 'B', 500.0f, 650.0f);
	w.frames(2);
	CHECK(AIAttackSquadState::canTargetSquadMember(*enemy));
	static const int stealthed = ObjectTemplateInfoBuilder::objectStatusIndex("STEALTHED");
	static const int detected = ObjectTemplateInfoBuilder::objectStatusIndex("DETECTED");
	REQUIRE(stealthed == 0xF);
	REQUIRE(detected == 0x11);
	enemy->setStatus((unsigned)stealthed, true);
	CHECK_FALSE(AIAttackSquadState::canTargetSquadMember(*enemy));
	enemy->setStatus((unsigned)detected, true);
	CHECK(AIAttackSquadState::canTargetSquadMember(*enemy));
}

TEST_CASE("bfme2camp1 TEAM_GUARD_TEAM (RW 0x7C34BE -> AI command 0x20, privateGuardTeam RW 0x664B93): a unit that never guarded gets the TEAM target type "
		  "and the team's id (AI + 0x68) and enters the guard state, whose machine guards the team's members' mean position (RW 0x949BD3 -> RW 0x7A0ECD)")
{
	combattest::CombatWorld w;
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	Object *a1 = w.unit("Swordsman", 'A', 300.0f, 300.0f);
	Object *a2 = w.unit("Swordsman", 'A', 500.0f, 340.0f);
	w.frames(2);
	AIUpdateInterface *ai = a1->getAIUpdateInterface();
	REQUIRE(ai != nullptr);
	ScriptActions::execute(e, act("TEAM_GUARD_TEAM", { sp(3, qual(w.teamA())), sp(3, "Bob/NoSuchTeam") }));
	CHECK(ai->guardTeam() == 0);
	ScriptActions::execute(e, act("TEAM_GUARD_TEAM", { sp(3, qual(w.teamA())), sp(3, qual(w.teamA())) }));
	CHECK(ai->guardTargetType() == GUARDTARGET_TEAM);
	CHECK(ai->guardTeam() == w.teamA()->getID());
	CHECK(ai->guardMode() == GUARDMODE_NORMAL);
	CHECK(ai->lastCommandSource() == CMD_FROM_SCRIPT);
	REQUIRE(ai->currentStateId() == (unsigned)AI_GUARD);
	const AIGuardState *gs = dynamic_cast<const AIGuardState *>(ai->stateMachine().currentState());
	REQUIRE(gs != nullptr);
	REQUIRE(gs->guardMachine() != nullptr);
	CHECK(gs->guardMachine()->teamToGuard() == w.teamA()->getID());
	// the mean of every member's position (RW 0x7A0ECD: the sums in member order times 1 / n)
	const Coord3D spot = gs->guardMachine()->guardPosition();
	Coord3D mean;
	REQUIRE(ScriptConditions::teamCentreAllMembers(*w.teamA(), mean));
	CHECK(spot.x == mean.x);
	CHECK(spot.y == mean.y);
	CHECK(spot.x == doctest::Approx(0.5 * (a1->getPosition()->x + a2->getPosition()->x)).epsilon(1e-6)); // tolerance: the float rounding of the SSE mean
	CHECK(e.stats().unportedActions.empty());
}

TEST_CASE("TEAM_GUARD_OBJECT (RW 0x7C023F -> AI command 0x1F, privateGuardObject RW 0x664B19): a unit that never guarded gets the OBJECT target type "
		  "and the object's id (AI + 0x64), the guard machine guards the object's position (RW 0x949BD3); both ids are hashed and saved; a team guard clears + 0x64")
{
	combattest::CombatWorld w;
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	Object *a1 = w.unit("Swordsman", 'A', 300.0f, 300.0f);
	Object *a2 = w.unit("Swordsman", 'A', 340.0f, 300.0f);
	Object *ward = w.unit("Swordsman", 'B', 900.0f, 700.0f);
	ward->setName("Ward");
	w.frames(2);
	AIUpdateInterface *ai = a1->getAIUpdateInterface();
	REQUIRE(ai != nullptr);
	StateHasher before;
	ai->crc(before);
	// a missing unit or team: nothing (RW 0x7C0272 / 0x7C0278)
	ScriptActions::execute(e, act("TEAM_GUARD_OBJECT", { sp(3, qual(w.teamA())), sp(14, "Nobody") }));
	ScriptActions::execute(e, act("TEAM_GUARD_OBJECT", { sp(3, "Bob/NoSuchTeam"), sp(14, "Ward") }));
	CHECK(ai->guardObject() == INVALID_ID);
	CHECK(ai->currentStateId() != (unsigned)AI_GUARD);
	ScriptActions::execute(e, act("TEAM_GUARD_OBJECT", { sp(3, qual(w.teamA())), sp(14, "Ward") }));
	for (Object *o : { a1, a2 })
	{
		AIUpdateInterface *m = o->getAIUpdateInterface();
		CHECK(m->guardTargetType() == GUARDTARGET_OBJECT);
		CHECK(m->guardObject() == ward->getID());
		CHECK(m->guardMode() == GUARDMODE_NORMAL);
		CHECK(m->lastCommandSource() == CMD_FROM_SCRIPT);
		CHECK(m->currentStateId() == (unsigned)AI_GUARD);
	}
	const AIGuardState *gs = dynamic_cast<const AIGuardState *>(ai->stateMachine().currentState());
	REQUIRE(gs != nullptr);
	REQUIRE(gs->guardMachine() != nullptr);
	CHECK(gs->guardMachine()->objectToGuard() == ward->getID());
	CHECK(gs->guardMachine()->teamToGuard() == 0);
	const Coord3D spot = gs->guardMachine()->guardPosition();
	CHECK(spot.x == ward->getPosition()->x);
	CHECK(spot.y == ward->getPosition()->y);
	// RW 0x949C12 reads the current position on each query, including after the ward moves.
	Coord3D movedWard{ 740.0f, 620.0f, 0.0f };
	ward->setPosition(&movedWard);
	const Coord3D updated = gs->guardMachine()->guardPosition();
	CHECK(updated.x == movedWard.x);
	CHECK(updated.y == movedWard.y);
	// the AI's + 0x64 is hashed, and saved (AI snapshot version 10) and loaded back
	StateHasher with;
	ai->crc(with);
	CHECK(with.value() != before.value());
	XferSave saved;
	ai->xferAIState(saved);
	XferLoad load(saved.data());
	ai->xferAIState(load);
	REQUIRE(load.atEnd());
	CHECK(ai->guardObject() == ward->getID());
	StateHasher again;
	ai->crc(again);
	CHECK(again.value() == with.value());
	// the machine's + 0x3C: version 4, written only by an object guard
	AIGuardMachine *gm = const_cast<AIGuardMachine *>(gs->guardMachine());
	XferSave machineSaved;
	gm->xferGuard(machineSaved);
	REQUIRE(machineSaved.data().size() > 1); // tolerance: a precondition (the save has a version byte and more), its size is not what is tested
	CHECK(machineSaved.data()[0] == 4);
	StateHasher m1;
	gm->crcGuard(m1);
	gm->setObjectToGuard(INVALID_ID);
	StateHasher m2;
	gm->crcGuard(m2);
	CHECK(m1.value() != m2.value());
	{
		AIStateMachine::LoadGuard guard;
		XferLoad machineLoad(machineSaved.data());
		gm->xferGuard(machineLoad);
	}
	CHECK(gm->objectToGuard() == ward->getID());
	// privateGuardTeam clears + 0x64 (RW 0x664BE0)
	ScriptActions::execute(e, act("TEAM_GUARD_TEAM", { sp(3, qual(w.teamA())), sp(3, qual(w.teamA())) }));
	CHECK(ai->guardObject() == INVALID_ID);
	CHECK(ai->guardTeam() == w.teamA()->getID());
	CHECK(e.stats().unportedActions.empty());
}

TEST_CASE("TEAM_GUARD_OBJECT save layout: the guarded object is AI snapshot version 10, after the v8 slot (uint32, LOCAL-187's engaged expiry frame, "
		  "#522) and the v9 slot (bool, AIRampageState's script lock, #501), both written as 0; a fresh world loads the ward's id back, a combined "
		  "writer's nonzero v8 slot is read and discarded, its v9 slot sets the script lock, and an older snapshot has neither")
{
	// the AI's snapshot tail of a plain AIUpdateInterface: ... v7's retry tail, [v8 u32][v9 bool][v10 object id]
	auto makeWorld = [](combattest::CombatWorld &w, Object *&guard, Object *&ward) {
		startEngine(*w.logic);
		guard = w.unit("Swordsman", 'A', 300.0f, 300.0f);
		ward = w.unit("Swordsman", 'B', 900.0f, 700.0f);
		ward->setName("Ward");
		w.frames(2);
	};
	combattest::CombatWorld w;
	Object *guard = nullptr;
	Object *ward = nullptr;
	makeWorld(w, guard, ward);
	AIUpdateInterface *ai = guard->getAIUpdateInterface();
	REQUIRE(ai != nullptr);
	// a unit that guards nothing keeps the old layout (version 2 on a fresh AI: no slots, no ward)
	XferSave oldSaved;
	ai->xferAIState(oldSaved);
	REQUIRE(!oldSaved.data().empty());
	CHECK(oldSaved.data()[0] == 2);
	ScriptActions::execute(w.logic->scriptEngine(), act("TEAM_GUARD_OBJECT", { sp(3, qual(w.teamA())), sp(14, "Ward") }));
	REQUIRE(ai->guardObject() == ward->getID());
	REQUIRE(ward->getID() != INVALID_ID);
	XferSave saved;
	ai->xferAIState(saved);
	const std::vector<std::uint8_t> &bytes = saved.data();
	REQUIRE(bytes.size() > 9); // tolerance: a precondition (a version byte and more before the 9-byte tail), the size is not what is tested
	CHECK(bytes[0] == 10);
	const size_t tail = bytes.size() - 9;
	for (size_t i = 0; i < 4; ++i)
	{
		CHECK(bytes[tail + i] == 0); // the v8 slot (#522's engaged expiry frame) written as 0
	}
	CHECK(bytes[tail + 4] == 0); // the v9 slot (#501's script lock) written as false
	const std::uint32_t id = ward->getID();
	CHECK(bytes[tail + 5] == (std::uint8_t)(id & 0xFFu));
	CHECK(bytes[tail + 6] == (std::uint8_t)((id >> 8) & 0xFFu));
	CHECK(bytes[tail + 7] == (std::uint8_t)((id >> 16) & 0xFFu));
	CHECK(bytes[tail + 8] == (std::uint8_t)((id >> 24) & 0xFFu));

	// a fresh world with the same objects (the same ids issued) loads the ward's id back
	combattest::CombatWorld w2;
	Object *guard2 = nullptr;
	Object *ward2 = nullptr;
	makeWorld(w2, guard2, ward2);
	REQUIRE(ward2->getID() == ward->getID());
	AIUpdateInterface *ai2 = guard2->getAIUpdateInterface();
	REQUIRE(ai2 != nullptr);
	REQUIRE(ai2->guardObject() == INVALID_ID);
	{
		XferLoad load(bytes);
		ai2->xferAIState(load);
		REQUIRE(load.atEnd());
	}
	CHECK(ai2->guardObject() == ward->getID());
	StateHasher zeroSlots;
	ai2->crc(zeroSlots);

	// a combined writer (#522 + this) fills the v8 slot: a nonzero expiry frame; this reader skips it, the ward still lands, and the hash is the same (the
	// slot is not this branch's state)
	std::vector<std::uint8_t> combined = bytes;
	combined[tail + 0] = 0x34;
	combined[tail + 1] = 0x12;
	{
		XferLoad load(combined);
		ai2->xferAIState(load);
		REQUIRE(load.atEnd());
	}
	CHECK(ai2->guardObject() == ward->getID());
	StateHasher filledSlots;
	ai2->crc(filledSlots);
	CHECK(filledSlots.value() == zeroSlots.value());
	CHECK_FALSE(ai2->scriptLock());

	// the v9 slot is a rampage's script lock (RW AI + 0x3C6): it lands beside the ward and is hashed
	std::vector<std::uint8_t> locked = bytes;
	locked[tail + 4] = 1;
	{
		XferLoad load(locked);
		ai2->xferAIState(load);
		REQUIRE(load.atEnd());
	}
	CHECK(ai2->guardObject() == ward->getID());
	CHECK(ai2->scriptLock());
	StateHasher lockedSlot;
	ai2->crc(lockedSlot);
	CHECK(lockedSlot.value() != zeroSlots.value());

	// an older snapshot (version 2) has no ward: the load clears it
	{
		XferLoad load(oldSaved.data());
		ai2->xferAIState(load);
		REQUIRE(load.atEnd());
	}
	CHECK(ai2->guardObject() == INVALID_ID);
	CHECK_FALSE(ai2->scriptLock());
}

TEST_CASE("bfme2camp1 TEAM_SET_MODELCONDITION_FOR_DURATION (RW 0x7C649A): every member gets the timed bit (RW 0x68B581 -> RW 0x8E2C0F) for _ftol2(5 * "
		  "seconds) frames; the fraction is not read; an unknown condition name does nothing")
{
	combattest::CombatWorld w;
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	Object *a1 = w.unit("Swordsman", 'A', 300.0f, 300.0f);
	Object *a2 = w.unit("Swordsman", 'A', 400.0f, 300.0f);
	w.frames(2);
	int bit = -1;
	for (int i = 0; i < 591 && bit < 0; ++i)
	{
		if (std::string(TheModelConditionNames[i]) == "USER_1")
		{
			bit = i;
		}
	}
	REQUIRE(bit >= 0); // tolerance: a precondition (the name is one of the 591), its index is not what is tested
	ScriptActions::execute(e, act("TEAM_SET_MODELCONDITION_FOR_DURATION", { sp(3, qual(w.teamA())), sp(58, "user_1"), rp(1.5f), rp(0.0f) }));
	CHECK(!a1->testModelCondition(bit)); // the name's case is kept (RW 0x4065AA)
	ScriptActions::execute(e, act("TEAM_SET_MODELCONDITION_FOR_DURATION", { sp(3, qual(w.teamA())), sp(58, "USER_1"), rp(1.5f), rp(0.0f) }));
	CHECK(a1->testModelCondition(bit)); // a fraction of 0 still sets every member's
	CHECK(a2->testModelCondition(bit));
	w.frames(7); // 1.5 s * 5 = 7.5 -> _ftol2 truncates to 7 frames
	CHECK(!a1->testModelCondition(bit));
	CHECK(!a2->testModelCondition(bit));
	CHECK(e.stats().unportedActions.empty());
}

TEST_CASE("UNIT_ / TEAM_SET_EXPERIENCE_POINTS (RW 0x7BD41D / 0x7C2955) and UNIT_ / TEAM_GIVE_EXPERIENCE_LEVEL (RW 0x7C506A / 0x7C5006): the experience "
		  "set and the level checked, or the named level applied; the team forms reset every member's base rank afterwards; unknown names do nothing")
{
	struct LevelsScope
	{
		ExperienceLevelSystem levels;
		ExperienceLevelSystem *saved = TheExperienceLevelSystem;
		LevelsScope() { TheExperienceLevelSystem = &levels; }
		~LevelsScope() { TheExperienceLevelSystem = saved; }
	} xp;
	combattest::CombatWorld w;
	xp.levels.registerBlocks(w.w.fx.env.blocks);
	const std::string error = w.w.load("ExperienceLevel XpSword1\n TargetNames = Swordsman\n RequiredExperience = 1\n Rank = 1\nEnd\n"
									   "ExperienceLevel XpSword2\n TargetNames = Swordsman\n RequiredExperience = 50\n Rank = 2\nEnd\n"
									   "ExperienceLevel XpSword3\n TargetNames = Swordsman\n RequiredExperience = 100\n Rank = 3\nEnd\n");
	REQUIRE_MESSAGE(error.empty(), error);
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	Object *a1 = w.unit("Swordsman", 'A', 300.0f, 300.0f);
	Object *a2 = w.unit("Swordsman", 'A', 400.0f, 300.0f);
	a1->setName("Hero");
	w.frames(2);
	ExperienceTracker *x1 = a1->getExperienceTracker();
	ExperienceTracker *x2 = a2->getExperienceTracker();
	REQUIRE(x1 != nullptr);
	REQUIRE(x2 != nullptr);
	REQUIRE(x1->getRank() == 1); // initObject: the first level above 0 (RW 0x693F1B, nextLevel takes RequiredExperience > the current)

	ScriptActions::execute(e, act("UNIT_SET_EXPERIENCE_POINTS", { sp(14, "Hero"), ip(0, 60) }));
	CHECK(x1->getExperience() == 60.0f);
	CHECK(x1->getRank() == 2);
	CHECK(x1->getBaseRank() == 2); // setBase 1 (RW 0x7BD440)
	CHECK(x2->getExperience() == 1.0f); // its first level's RequiredExperience

	ScriptActions::execute(e, act("TEAM_SET_EXPERIENCE_POINTS", { sp(3, qual(w.teamA())), ip(0, 120) }));
	CHECK(x1->getExperience() == 120.0f);
	CHECK(x2->getExperience() == 120.0f);
	CHECK(x2->getRank() == 3);
	CHECK(x2->getBaseRank() == 3); // RW 0x688E54 -> RW 0x79D764

	ScriptActions::execute(e, act("UNIT_GIVE_EXPERIENCE_LEVEL", { sp(14, "Hero"), sp(10, "XpSword2") }));
	CHECK(x1->getExperience() == 50.0f); // applyLevel: the level's RequiredExperience (RW 0x79D77F)
	CHECK(x1->getRank() == 2);
	CHECK(x1->getBaseRank() == 2);
	CHECK_FALSE(x1->hasGainedLevel()); // RW 0x7C50B3

	ScriptActions::execute(e, act("TEAM_GIVE_EXPERIENCE_LEVEL", { sp(3, qual(w.teamA())), sp(10, "XpSword3") }));
	CHECK(x1->getExperience() == 100.0f);
	CHECK(x1->getRank() == 3);
	CHECK(x1->getBaseRank() == 3);
	CHECK(x2->getExperience() == 100.0f);

	ScriptActions::execute(e, act("UNIT_GIVE_EXPERIENCE_LEVEL", { sp(14, "Hero"), sp(10, "NoSuchLevel") }));
	ScriptActions::execute(e, act("TEAM_GIVE_EXPERIENCE_LEVEL", { sp(3, "Bob/NoSuchTeam"), sp(10, "XpSword1") }));
	ScriptActions::execute(e, act("UNIT_SET_EXPERIENCE_POINTS", { sp(14, "Nobody"), ip(0, 5) }));
	CHECK(x1->getExperience() == 100.0f);
	CHECK(x1->getRank() == 3);
	CHECK(e.stats().unportedActions.empty());
}

TEST_CASE("UNIT_GAIN_LEVEL / TEAM_GAIN_LEVEL (RW 0x7BDE10, 0x7C4324 -> RW 0x79D7AD): the next level of the unit or of every member, newest first, with the "
		  "script's feedback flag; nothing at the top, and the base rank stays")
{
	struct LevelsScope
	{
		ExperienceLevelSystem levels;
		ExperienceLevelSystem *saved = TheExperienceLevelSystem;
		LevelsScope() { TheExperienceLevelSystem = &levels; }
		~LevelsScope() { TheExperienceLevelSystem = saved; }
	} xp;
	combattest::CombatWorld w;
	xp.levels.registerBlocks(w.w.fx.env.blocks);
	const std::string error = w.w.load("ExperienceLevel XpSword1\n TargetNames = Swordsman\n RequiredExperience = 1\n Rank = 1\nEnd\n"
									   "ExperienceLevel XpSword2\n TargetNames = Swordsman\n RequiredExperience = 50\n Rank = 2\nEnd\n"
									   "ExperienceLevel XpSword3\n TargetNames = Swordsman\n RequiredExperience = 100\n Rank = 3\nEnd\n");
	REQUIRE_MESSAGE(error.empty(), error);
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	Object *a1 = w.unit("Swordsman", 'A', 300.0f, 300.0f);
	Object *a2 = w.unit("Swordsman", 'A', 400.0f, 300.0f);
	a1->setName("Hero");
	w.frames(2);
	ExperienceTracker *x1 = a1->getExperienceTracker();
	ExperienceTracker *x2 = a2->getExperienceTracker();
	REQUIRE(x1 != nullptr);
	REQUIRE(x2 != nullptr);
	REQUIRE(x1->getRank() == 1); // initObject: the first level above 0 (RW 0x693F1B, nextLevel takes RequiredExperience > the current)

	const size_t queued = w.logic->experience().pendingGrants();

	ScriptActions::execute(e, act("UNIT_GAIN_LEVEL", { sp(14, "Hero"), ip(8, 1) }));
	CHECK(x1->getRank() == 2);
	CHECK(x1->getExperience() == 50.0f); // applyLevel: the level's RequiredExperience (RW 0x79D77F)
	CHECK(x1->getBaseRank() == 1);       // setBase 0 (RW 0x79D7D3)
	CHECK(x2->getRank() == 1);

	ScriptActions::execute(e, act("TEAM_GAIN_LEVEL", { sp(3, qual(w.teamA())), ip(8, 0) }));
	CHECK(x1->getRank() == 3);
	CHECK(x1->getBaseRank() == 1);
	CHECK(x2->getRank() == 2);
	const ExperienceWorld &grants = w.logic->experience();
	REQUIRE(grants.pendingGrants() == queued + 3);
	CHECK(grants.pendingObject(queued) == a1->getID());
	CHECK(grants.pendingFeedback(queued));
	CHECK(grants.pendingObject(queued + 1) == a2->getID()); // the newest member first (RW 0x7A0626)
	CHECK_FALSE(grants.pendingFeedback(queued + 1));
	CHECK(grants.pendingObject(queued + 2) == a1->getID());
	CHECK_FALSE(grants.pendingFeedback(queued + 2));

	ScriptActions::execute(e, act("UNIT_GAIN_LEVEL", { sp(14, "Hero"), ip(8, 1) })); // the top (RW 0x79D7D1)
	ScriptActions::execute(e, act("UNIT_GAIN_LEVEL", { sp(14, "Nobody"), ip(8, 1) }));
	ScriptActions::execute(e, act("TEAM_GAIN_LEVEL", { sp(3, "Bob/NoSuchTeam"), ip(8, 1) }));
	CHECK(x1->getRank() == 3);
	CHECK(x1->getExperience() == 100.0f);
	CHECK(grants.pendingGrants() == queued + 3);
	CHECK(e.stats().unportedActions.empty());
}

TEST_CASE("UNIT_SET_MODELCONDITION / TEAM_SET_MODELCONDITION (RW 0x7C17FD / 0x7C1823 -> RW 0x7C1781): 2 / 3 / 4 pick USER_2 / 3 / 4, any other value "
		  "USER_1; the boolean sets or clears; an unknown unit or team does nothing")
{
	combattest::CombatWorld w;
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	Object *a1 = w.unit("Swordsman", 'A', 300.0f, 300.0f);
	Object *a2 = w.unit("Swordsman", 'A', 400.0f, 300.0f);
	a1->setName("Sentries1");
	w.frames(2);
	auto user = [](int n) {
		const std::string want = "USER_" + std::to_string(n);
		for (int i = 0; i < 591; ++i)
		{
			if (want == TheModelConditionNames[i])
			{
				return i;
			}
		}
		return -1;
	};
	REQUIRE(user(1) == 0xB8); // RW 0x7C17A4: the bit index the handler writes
	REQUIRE(user(4) == 0xBB);
	auto unitSet = [&](const char *who, int value, int on) {
		ScriptActions::execute(e, act("UNIT_SET_MODELCONDITION", { sp(14, who), ip(0, value), ip(8, on) }));
	};
	for (int v = 2; v <= 4; ++v)
	{
		unitSet("Sentries1", v, 1);
		CHECK(a1->testModelCondition(user(v)));
	}
	CHECK_FALSE(a1->testModelCondition(user(1)));
	unitSet("Sentries1", 1, 1);
	CHECK(a1->testModelCondition(user(1)));
	unitSet("Sentries1", 3, 0);
	CHECK_FALSE(a1->testModelCondition(user(3)));
	CHECK(a1->testModelCondition(user(2)));
	unitSet("Sentries1", 0, 0); // 0 (and 7 below) mean USER_1 (RW 0x7C17A4)
	CHECK_FALSE(a1->testModelCondition(user(1)));
	unitSet("Sentries1", 7, 1);
	CHECK(a1->testModelCondition(user(1)));
	unitSet("Sentries1", 7, 1); // already set: unchanged
	CHECK(a1->testModelCondition(user(1)));
	CHECK_FALSE(a2->testModelCondition(user(1)));
	unitSet("Nobody", 2, 1);

	ScriptActions::execute(e, act("TEAM_SET_MODELCONDITION", { sp(3, qual(w.teamA())), ip(0, 4), ip(8, 1) }));
	CHECK(a1->testModelCondition(user(4)));
	CHECK(a2->testModelCondition(user(4)));
	ScriptActions::execute(e, act("TEAM_SET_MODELCONDITION", { sp(3, qual(w.teamA())), ip(0, 4), ip(8, 0) }));
	CHECK_FALSE(a1->testModelCondition(user(4)));
	CHECK_FALSE(a2->testModelCondition(user(4)));
	ScriptActions::execute(e, act("TEAM_SET_MODELCONDITION", { sp(3, "Bob/NoSuchTeam"), ip(0, 4), ip(8, 1) }));
	CHECK(e.stats().unportedActions.empty());

	// RW 0x7C1823 -> RW 0x66362D / 0x6632C9: the team is walked newest member first, so the client hears a2 (made later) before a1; an identical
	// repeat changes nothing and tells the client nothing
	struct Heard : ObjectClientHooks
	{
		std::vector<std::pair<ObjectID, bool>> changes;
		int bit = -1;
		void objectCreated(Object &) override {}
		void objectDestroyed(Object &) override {}
		void modelConditionChanged(Object &obj, int b, bool on) override
		{
			if (b == bit)
			{
				changes.emplace_back(obj.getID(), on);
			}
		}
	} heard;
	heard.bit = user(3);
	REQUIRE(w.teamA()->getLastMember() == a2); // a2 joined last: the head of retail's list
	REQUIRE(a2->friend_teamPrev() == a1);
	REQUIRE(a1->friend_teamPrev() == nullptr);
	ObjectClientHooks *const before1 = a1->clientHooks(), *const before2 = a2->clientHooks();
	a1->friend_bindToClient(&heard);
	a2->friend_bindToClient(&heard);
	ScriptActions::execute(e, act("TEAM_SET_MODELCONDITION", { sp(3, qual(w.teamA())), ip(0, 3), ip(8, 1) }));
	REQUIRE(heard.changes.size() == 2);
	CHECK(heard.changes[0] == std::make_pair(a2->getID(), true));
	CHECK(heard.changes[1] == std::make_pair(a1->getID(), true));
	ScriptActions::execute(e, act("TEAM_SET_MODELCONDITION", { sp(3, qual(w.teamA())), ip(0, 3), ip(8, 1) }));
	CHECK(heard.changes.size() == 2);
	a1->friend_bindToClient(before1);
	a2->friend_bindToClient(before2);
}

TEST_CASE("bfme2camp1 TutorialSettings: GameData's Basic / Advanced tutorial records (rows RW 0xC00E00 .. 0xC00ED0): a quoted Map loses its quotes, the "
		  "objective appends, the fade-up is a duration in logic frames; OnTutorial's argument picks the record by exact name (RW 0x91B825)")
{
	const std::string text = "GameData\n"
							 "  BasicTutorialMap = \"Maps\\MAP Beginner Tutorial\\MAP Beginner Tutorial.map\"\n"
							 "  BasicTutorialLoadScreenStillImage = CampaignGoodBasic_Tutorial_LoadScreen\n"
							 "  BasicTutorialLoadScreenMusicTrack = Shell2Music\n"
							 "  BasicTutorialObjective = SCRIPT:A\n"
							 "  BasicTutorialObjective = SCRIPT:B\n"
							 "  BasicTutorialMillisecondsAfterStartToStartFadeUp = 1400\n"
							 "  AdvancedTutorialMap = \"Maps\\MAP Advanced Tutorial\\MAP Advanced Tutorial.map\"\n"
							 "  SomeOtherField = 3\n"
							 "End\n";
	TutorialSettings t;
	std::string error;
	REQUIRE_MESSAGE(TutorialSettings::scan(text, t, &error), error);
	CHECK(t.basic.map == "Maps\\MAP Beginner Tutorial\\MAP Beginner Tutorial.map");
	CHECK(t.basic.loadScreenStillImage == "CampaignGoodBasic_Tutorial_LoadScreen");
	CHECK(t.basic.loadScreenMusicTrack == "Shell2Music");
	CHECK(t.basic.objective == std::vector<std::string>{ "SCRIPT:A", "SCRIPT:B" });
	CHECK(t.basic.fadeUpFrames == 7u); // 1400 ms: ceil(1400 * 0.005) = 7 frames (parseDurationUnsignedInt RW 0x73A429, LOGICFRAMES_PER_SECOND 5)
	CHECK(t.basic.loadMovie.empty());
	CHECK(t.advanced.map == "Maps\\MAP Advanced Tutorial\\MAP Advanced Tutorial.map");
	CHECK(t.record("Basic") == &t.basic);
	CHECK(t.record("Advanced") == &t.advanced);
	CHECK(t.record("basic") == nullptr);     // strcmp: the case is kept
	CHECK(t.record("Strategic") == nullptr); // the War of the Ring tutorial is not a GameData record
}

TEST_CASE("bfme2camp1 ScriptEngine::transferObjectName (RW 0x759467): the receiver takes the name and the cache entry of that name points at it; a named "
		  "receiver's own entry first points at nothing (RW 0x603912); an unknown name adds no entry; an empty name does nothing")
{
	combattest::CombatWorld w;
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	Object *a = w.unit("Swordsman", 'A', 300.0f, 300.0f);
	Object *b = w.unit("Swordsman", 'A', 400.0f, 300.0f);
	Object *c = w.unit("Swordsman", 'A', 500.0f, 300.0f);
	a->setName("Lair");
	c->setName("Other");
	REQUIRE(e.getUnitNamed("Lair") == a);
	e.transferObjectName("Lair", *b);
	CHECK(b->getName() == "Lair");
	CHECK(e.getUnitNamed("Lair") == b);
	CHECK(a->getName() == "Lair"); // the former holder keeps its own name (retail only resets its colour, client)
	e.transferObjectName("Lair", *c); // a named receiver: its "Other" entry points at nothing
	CHECK(c->getName() == "Lair");
	CHECK(e.getUnitNamed("Lair") == c);
	CHECK(e.getUnitNamed("Other") == nullptr);
	CHECK(e.didUnitExist("Other"));
	e.transferObjectName("Fresh", *a); // no entry of that name: the object is named, the cache gets nothing
	CHECK(a->getName() == "Fresh");
	CHECK(e.getUnitNamed("Fresh") == nullptr);
	e.transferObjectName("", *b);
	CHECK(b->getName() == "Lair");
}

TEST_CASE("bfme2camp1 AIUpdateInterface::transferAttack (RW 0x66826E): the current victim and the machine's goal object move from the first object to the "
		  "second; another victim stays")
{
	combattest::CombatWorld w;
	startEngine(*w.logic);
	Object *u = w.unit("Swordsman", 'A', 500.0f, 500.0f);
	Object *v = w.unit("Swordsman", 'B', 500.0f, 620.0f);
	Object *x = w.unit("Swordsman", 'B', 500.0f, 700.0f);
	w.frames(2);
	AIUpdateInterface *ai = u->getAIUpdateInterface();
	REQUIRE(ai != nullptr);
	REQUIRE(ai->aiAttackObject(v, CMD_FROM_SCRIPT, 0x7FFFFFFF));
	REQUIRE(ai->currentVictimId() == v->getID());
	REQUIRE(ai->stateMachine().goalObjectID() == v->getID());
	ai->transferAttack(x->getID(), v->getID()); // not the victim: nothing changes
	CHECK(ai->currentVictimId() == v->getID());
	ai->transferAttack(v->getID(), x->getID());
	CHECK(ai->currentVictimId() == x->getID());
	CHECK(ai->stateMachine().goalObjectID() == x->getID());
}
