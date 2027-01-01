// OpenBFME. COMBAT-1 tests: the attack AI - the attack order (approach, aim, fire, wait), the victim's death, idle acquisition (the mood scan), attack-move, the attack commands of
// the command list and the AI of a dead unit. Synthetic data (combattest::CombatWorld), no retail files.
#include "doctest.h"
#include "CombatTestUtil.h"

using namespace combattest;

TEST_CASE("combat ai: an attack order walks to the victim, swings until it dies, then the unit is idle again and the victim is gone")
{
	CombatWorld w;
	w.combat().setAutoAcquireEnabled(false);
	Object *a = w.unit("Slasher", 'A', 300, 300);
	Object *v = w.unit("Dummy", 'B', 400, 300);
	w.frames(2);
	const ObjectID vid = v->getID();
	AIUpdateInterface *ai = a->getAIUpdateInterface();
	CHECK(ai->isIdle());
	CHECK_FALSE(ai->isAttacking());
	REQUIRE(ai->aiAttackObject(v, CMD_FROM_PLAYER));
	CHECK(ai->isAttacking());
	CHECK(ai->stateMachine().goalObjectID() == vid);
	// the unit walks (55 per second = 11 per frame) the 100 units less its reach, the first hit lands after the pre-attack
	w.frames(3);
	CHECK(ai->currentVictimId() == vid); // AI + 0x40, written by the attack state's update (RW 0x75131F), not by the order (RW 0x66BD33)
	CHECK(a->getPosition()->x > 300.0f);
	CHECK(w.health(v) == 100.0f);
	w.runUntil([&] { return w.byId(vid) == nullptr; }, 400);
	CHECK(w.byId(vid) == nullptr);              // 100 health / (30 SLASH, the victim's PlainArmor 50%) = 7 hits
	CHECK(w.combat().counters().kills == 1);
	CHECK(w.combat().counters().damageApplications == 7);
	w.frames(3);
	CHECK(ai->isIdle());
	CHECK_FALSE(ai->isAttacking());
	CHECK(ai->currentVictimId() == INVALID_ID);
	// it stood next to the victim; lane PHYS-1: the attack path (RW 0x6FC18E's forward probe, half-cell steps with an extra 10 of reach) ends at 377.5 (was > 380 with the
	// move to the victim's centre)
	CHECK(a->getPosition()->x > 370.0f);
	CHECK(a->getPosition()->x < 400.0f);
}

TEST_CASE("combat ai: privateAttackObject (RW 0x66BD33) asks neither the relationship nor the target's life: an ally is attacked, a dead victim or no weapon ends the attack at once")
{
	CombatWorld w;
	w.combat().setAutoAcquireEnabled(false);
	Object *a = w.unit("Swordsman", 'A', 300, 300);
	Object *ally = w.unit("Dummy", 'A', 350, 300);
	Object *enemy = w.unit("Dummy", 'B', 400, 300);
	Object *unarmed = w.unit("Dummy", 'A', 250, 300);
	w.frames(2);
	AIUpdateInterface *ai = a->getAIUpdateInterface();
	// the player's client sends the order for enemies only (CommandXlat); the order itself is taken, by the plain and by the forced command
	CHECK(ai->aiAttackObject(ally, CMD_FROM_PLAYER));
	CHECK(ai->isAttacking());
	ai->aiIdle(CMD_FROM_PLAYER);
	CHECK(ai->aiForceAttackObject(ally, CMD_FROM_PLAYER));
	CHECK(ai->isAttacking());
	ai->aiIdle(CMD_FROM_PLAYER);
	CHECK(unarmed->getAIUpdateInterface()->aiAttackObject(enemy, CMD_FROM_PLAYER)); // no weapon: the attack state fails on entry (RW 0x74CED6)
	CHECK(unarmed->getAIUpdateInterface()->isIdle());
	enemy->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	CHECK(ai->aiAttackObject(enemy, CMD_FROM_PLAYER)); // already dead: the same (RW 0x74D0C3)
	CHECK(ai->isIdle());
	CHECK_FALSE(ai->aiAttackObject(nullptr, CMD_FROM_PLAYER));
}

TEST_CASE("combat ai: the idle scan - an enemy in the vision range is attacked on sight, one outside it and an ally are not, the scan can be switched off")
{
	CombatWorld w;
	Object *a = w.unit("Swordsman", 'A', 300, 300);
	Object *far = w.unit("Dummy", 'B', 300, 600);   // 300 away, vision range 150
	Object *ally = w.unit("Dummy", 'A', 340, 300);
	w.frames(10);
	CHECK(a->getAIUpdateInterface()->isIdle());
	CHECK(w.health(far) == 100.0f);
	CHECK(w.health(ally) == 100.0f);
	Object *near = w.unit("Dummy", 'B', 300, 400);  // 100 away
	// MoodAttackCheckRate 400 ms = 2 frames: the unit finds it within a few frames and walks to it
	w.frames(4);
	CHECK(a->getAIUpdateInterface()->isAttacking());
	CHECK(a->getAIUpdateInterface()->currentVictimId() == near->getID());
	w.runUntil([&] { return w.health(near) < 100.0f; }, 80);
	CHECK(w.health(near) < 100.0f);
	CHECK(w.health(far) == 100.0f);
	CHECK(w.health(ally) == 100.0f);
}

// merge queue q24: since OFFMAP-1 (RotWK's idle state RW 0x745A64 has no ZH frame <= 1 snap) the swordsman starts at exactly (300, 300), so the two dummies tie
// for real; the snap had moved it nearer the eastern one. TARGET-1's AI::findClosestEnemy (RW 0x701443) keeps the first of equal scores (a strict '>')
// in the partition's iteration order, which meets the western dummy (the higher id) first. "The lower id" was ZH's PartitionManager tie rule.
TEST_CASE("combat ai: the nearest enemy is chosen, a tie goes to the first the partition's iteration meets")
{
	CombatWorld w;
	Object *a = w.unit("Swordsman", 'A', 300, 300);
	Object *first = w.unit("Dummy", 'B', 380, 300);   // 80 east
	Object *second = w.unit("Dummy", 'B', 220, 300);  // 80 west: the same distance, the higher id, met first
	Object *nearer = nullptr;
	w.frames(4);
	CHECK(a->getAIUpdateInterface()->currentVictimId() == second->getID());
	nearer = w.unit("Dummy", 'B', 300, 340);          // closer than both, but the current attack goes on
	w.frames(3);
	CHECK(a->getAIUpdateInterface()->currentVictimId() == second->getID());
	CHECK(nearer != nullptr);
	CHECK(second != nullptr);
}

TEST_CASE("combat ai: with the idle scan switched off (the movement sweeps) nothing is attacked")
{
	CombatWorld w;
	w.combat().setAutoAcquireEnabled(false);
	Object *a = w.unit("Swordsman", 'A', 300, 300);
	Object *v = w.unit("Dummy", 'B', 330, 300);
	w.frames(20);
	CHECK(a->getAIUpdateInterface()->isIdle());
	CHECK(w.health(v) == 100.0f);
	w.combat().setAutoAcquireEnabled(true);
	// the unit had gone to its long idle sleep (kIdleCountdownDelay 10 frames + up to 10 frames of random offset): it looks again when that is over
	w.frames(25);
	CHECK(a->getAIUpdateInterface()->isAttacking());
}

TEST_CASE("combat ai: attack-move marches to the goal, attacks the enemy it meets on the way and then resumes the march")
{
	CombatWorld w;
	Object *a = w.unit("Slasher", 'A', 100, 300);
	Object *v = w.unit("Dummy", 'B', 300, 330);
	w.frames(2);
	const ObjectID vid = v->getID();
	w.select(w.playerIndex("Alice"), { a });
	w.moveTo(w.playerIndex("Alice"), 600.0f, 300.0f, MSG_DO_ATTACKMOVETO);
	w.frames(2);
	CHECK(w.aiCommands.stats().attackMoves == 1);
	// the vision range of the Slasher is 150: the enemy 200 units ahead is met after the unit has walked about 50; the unit fights it
	bool attacked = false;
	for (int f = 0; f < 120 && !attacked; ++f)
	{
		w.frames(1);
		attacked = a->getAIUpdateInterface()->isAttacking();
	}
	CHECK(attacked);
	w.runUntil([&] { return w.byId(vid) == nullptr; }, 300);
	CHECK(w.byId(vid) == nullptr);
	// then the march goes on to (600, 300)
	w.runUntil([&] { return std::hypot(a->getPosition()->x - 600.0f, a->getPosition()->y - 300.0f) < 15.0f; }, 300);
	CHECK(std::hypot(a->getPosition()->x - 600.0f, a->getPosition()->y - 300.0f) < 15.0f);
	w.frames(25); // the move completes, the attack-move state ends
	CHECK(a->getAIUpdateInterface()->isIdle());
	CHECK_FALSE(a->getAIUpdateInterface()->attackMoveActive());
}

TEST_CASE("combat ai: a plain move order cancels an attack-move")
{
	CombatWorld w;
	w.combat().setAutoAcquireEnabled(false);
	Object *a = w.unit("Slasher", 'A', 100, 300);
	w.frames(2);
	REQUIRE(a->getAIUpdateInterface()->aiAttackMoveToPosition(Coord3D{ 500.0f, 300.0f, 0.0f }, CMD_FROM_PLAYER));
	CHECK(a->getAIUpdateInterface()->attackMoveActive());
	a->getAIUpdateInterface()->aiMoveToPosition(Coord3D{ 200.0f, 300.0f, 0.0f }, CMD_FROM_PLAYER);
	CHECK_FALSE(a->getAIUpdateInterface()->attackMoveActive());
}

TEST_CASE("combat ai: the attack commands go through the command list (select, MSG_DO_ATTACK_OBJECT) and are counted; the logic takes a plain attack on an ally as it takes a forced one")
{
	CombatWorld w;
	w.combat().setAutoAcquireEnabled(false);
	const int alice = w.playerIndex("Alice");
	Object *a = w.unit("Swordsman", 'A', 300, 300);
	Object *enemy = w.unit("Dummy", 'B', 360, 300);
	Object *ally = w.unit("Dummy", 'A', 240, 300);
	w.frames(2);
	w.select(alice, { a });
	w.attackMessage(alice, enemy);
	w.frames(2); // the order, then the attack state's first update, which names the victim
	CHECK(w.aiCommands.stats().attacks == 1);
	CHECK(w.aiCommands.stats().attackOrdersAccepted == 1);
	CHECK(a->getAIUpdateInterface()->isAttacking());
	CHECK(a->getAIUpdateInterface()->currentVictimId() == enemy->getID());
	w.attackMessage(alice, ally);
	w.frames(2);
	CHECK(w.aiCommands.stats().attacks == 2);
	CHECK(w.aiCommands.stats().attackOrdersAccepted == 2); // RW 0x77208A asks nothing for a unit that is no giant bird; the client sends no such order
	CHECK(a->getAIUpdateInterface()->currentVictimId() == ally->getID());
	w.attackMessage(alice, enemy);
	w.attackMessage(alice, ally, MSG_DO_FORCE_ATTACK_OBJECT);
	w.frames(2);
	CHECK(w.aiCommands.stats().attacks == 3);
	CHECK(w.aiCommands.stats().forceAttacks == 1);
	CHECK(w.aiCommands.stats().attackOrdersAccepted == 4);
	CHECK(a->getAIUpdateInterface()->currentVictimId() == ally->getID());
	// an order for a victim that does not exist is dropped without a trace on the unit
	GameMessage gone(MSG_DO_ATTACK_OBJECT, alice);
	gone.appendObjectIDArgument(99999);
	w.send(gone);
	w.frames(1);
	CHECK(w.aiCommands.stats().attackOrdersAccepted == 4);
	// only the player's own selection obeys: Bob cannot order Alice's unit
	GameMessage bob(MSG_DO_ATTACK_OBJECT, w.playerIndex("Bob"));
	bob.appendObjectIDArgument(enemy->getID());
	w.send(bob);
	w.frames(1);
	CHECK(a->getAIUpdateInterface()->currentVictimId() == ally->getID());
}

TEST_CASE("combat ai: when the victim is killed by somebody else the attacker goes idle")
{
	CombatWorld w;
	w.combat().setAutoAcquireEnabled(false);
	Object *a = w.unit("Swordsman", 'A', 300, 300);
	Object *v = w.unit("Dummy", 'B', 400, 300);
	w.frames(2);
	a->getAIUpdateInterface()->aiAttackObject(v, CMD_FROM_PLAYER);
	w.frames(3);
	v->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	w.frames(3);
	CHECK(a->getAIUpdateInterface()->isIdle());
	CHECK(a->getAIUpdateInterface()->currentVictimId() == INVALID_ID);
}

TEST_CASE("combat ai: a dead unit's AI stops, it takes no orders and its footprint leaves the pathfinder at once")
{
	CombatWorld w;
	w.combat().setAutoAcquireEnabled(false);
	Object *a = w.unit("Swordsman", 'A', 300, 300);
	w.frames(3);
	const ObjectID id = a->getID();
	CHECK(w.inPathfinder(id));
	a->getAIUpdateInterface()->aiMoveToPosition(Coord3D{ 500.0f, 300.0f, 0.0f }, CMD_FROM_PLAYER);
	w.frames(3);
	a->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	REQUIRE(a->isEffectivelyDead());
	CHECK(a->getAIUpdateInterface()->isAiInDeadState());
	CHECK_FALSE(w.inPathfinder(id));
	const float x = a->getPosition()->x;
	w.frames(5);
	CHECK(a->getPosition()->x == doctest::Approx(x)); // it does not walk on
	CHECK_FALSE(a->getAIUpdateInterface()->aiAttackObject(a, CMD_FROM_PLAYER));
}

TEST_CASE("combat ai: two swordsmen ordered onto each other fight to the death of one; the survivor is idle and hurt; every hit is 5 (10 SLASH through 50%)")
{
	CombatWorld w;
	w.combat().setAutoAcquireEnabled(false);
	Object *a = w.unit("Swordsman", 'A', 300, 300);
	Object *b = w.unit("Swordsman", 'B', 330, 300);
	w.frames(2);
	const ObjectID ia = a->getID(), ib = b->getID();
	a->getAIUpdateInterface()->aiAttackObject(b, CMD_FROM_PLAYER);
	b->getAIUpdateInterface()->aiAttackObject(a, CMD_FROM_PLAYER);
	w.runUntil([&] { return w.byId(ia) == nullptr || w.byId(ib) == nullptr || (w.byId(ia)->isEffectivelyDead() || w.byId(ib)->isEffectivelyDead()); }, 600);
	const bool aDead = !w.byId(ia) || w.byId(ia)->isEffectivelyDead();
	const bool bDead = !w.byId(ib) || w.byId(ib)->isEffectivelyDead();
	CHECK(aDead != bDead); // exactly one dies first (the other was in the middle of its swing)
	Object *survivor = aDead ? w.byId(ib) : w.byId(ia);
	REQUIRE(survivor != nullptr);
	CHECK(w.health(survivor) > 0.0f);
	CHECK(w.health(survivor) < 100.0f);
	const float lost = 100.0f - w.health(survivor);
	CHECK(std::fmod(lost, 5.0f) == doctest::Approx(0.0f)); // whole 5s
	w.frames(4);
	CHECK(survivor->getAIUpdateInterface()->isIdle());
}
