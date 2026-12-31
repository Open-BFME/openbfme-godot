// OpenBFME. GPL-3.0.
//
// CollisionManager: TheCollisionManager of one game: which objects touch, and in which order they are told so. No Zero Hour donor (its PartitionManager did
// this per grid cell); own implementation from the facts below.
//
// TARGET FACTS (RotWK game.dat, caveat S-001). BFME2 1.06 has the same functions: the BFME2 address after each one holds the same instructions, apart from the
// offsets of the Object fields they read.
//   * TheCollisionManager (RW global 0xDE4360) forwards to the implementation at + 0x10 (ctor RW 0xB6E220). Its vslot 0x28 (RW 0xB6E6B0 / BFME2 0xB5A490)
//     runs in phase 2 (RW 0x62E94E), right after ThePartitionManager's (RW 0x62E943).
//   * An object enters with its world entry (RW 0x68E31F / BFME2 0x68DCC4 -> 0xB6CB80 / BFME2 0xB58940: an object that has a record keeps it) unless its KindOf
//     has INERT (+ 0x110 bit 25) or NO_COLLIDE (+ 0x108 bit 30), or HORDE (+ 0x115 bit 5) while AIData HordesWaitForHordes (+ 0xB9) is off. INFERENCE: the
//     global byte 0xDE4148 that also blocks it is the object-timing benchmark's flag (RW 0x7BA935, a command-line option) and is off in a game. It leaves with
//     its world exit (RW 0x68C18F / BFME2 0x68BAC0 -> 0xB6D560 / BFME2 0xB592E0): during an update the record only loses its object and goes on the dirty list,
//     else its pairs and the record are dropped at once.
//   * A record (0xA4 bytes, RW 0xB6C5F0) starts on the dirty list. It is marked again (RW 0xB6C700 / BFME2 0xB584C0: the HEAD of the list, once) by a transform
//     change (RW 0x68B862), a geometry change (RW 0x68B244 / 0x68B2CB) and an owner change (RW 0x696F0A / 0x69954A). These are all the callers.
//   * The group (window slot 5, RW 0x68EEA5) is 1 for KindOf IMMOBILE (bit 2), else the container (Object + 0x27C) or the object itself: two records of one group
//     never pair (buildings among themselves, a horde and its members).
//   * The bounds (RW 0x68C706 / 0x68C75C, BFME2 0x68C037 / 0x68C08D): x and y are the position -+ the geometry's bounding circle radius (SSE), z goes from the
//     lowest active sphere (RW 0xAD1A00) to the maximum height (RW 0xAD1920). When any upper bound is not above its lower one, all three upper bounds are
//     lower + 1 (RW 0xB6C7D0 / BFME2 0xB58590).
//   * The update:
//       1. (RW 0xB6CF90 / BFME2 0xB58D10) every contact with a dirty record is untested again, or dropped when one of its objects is gone.
//       2. (RW 0xB6D8A0 / BFME2 0xB59600) the dirty records from the head: one whose object is gone is deleted; one that is placed and kept its group waits; any
//          other loses its pairs, and its two ends are put in the x and in the y list by walking them from the front (a pair is counted for every record open
//          in between). The waiting ones then take their new bounds. Each record adds a weight: 1, or for a move of more than 50 on an axis
//          11 + (move - 50) / 100. When the weights exceed the number of records, all pairs and contacts are dropped, both lists are merge sorted (RW 0xB6C930 /
//          BFME2 0xB586F0, not stable) and the pairs are found by one sweep per axis; otherwise an insertion sort per axis adds and removes pairs as ends pass
//          each other. A pair counted on both axes is a contact, linked at the head of bucket ((lower id << 16) + higher id) mod 1171 (RW 0xB6D730 / 0xB6D5E0,
//          BFME2 0xB59490 / 0xB59360).
//       3. (RW 0xB6D060 / BFME2 0xB58DE0) the contacts, bucket by bucket from the head: an untested one is tested with the two geometries, the lower id's side
//          first (RW 0x68C7B2 -> 0xAD2CE0); one that touches calls onCollide of the lower id's object with the higher's, then (both still here) the other way
//          round.
//     GameLogic::init (-> RW 0xB6CB40 / BFME2 0xB58900) sets two axes (the constructor's default is three) and asks for a full sort; the z ends are then never
//     read and are not kept here.
//   * Object::onCollide (window slot 9, RW 0x68EEC3): nothing when the object ignores the other one (Object + 0x4A4 is the other's id) or when the other ignores
//     anything at all (its + 0x4A4 is not 0); else every module's collide interface in module order, stopping when the object has the status NO_COLLISIONS (4).
//     + 0x4A4 is Object::ignoredCollider: a grab's (Object.h). The AI's collide interface (RW 0x66E233) and the projectile's (RW 0x85E52B) are asked in this
//     order like every other (BehaviorModule::getContact).
// The location and the normal of a contact are never filled by the test and never read by a ported handler: null here.
//
// Original (Faithful) only. The Uber profile keeps its own passes (AIWorld::processCollisions ...): the records exist there too, so that a game can change
// its profile, but they are never updated, hashed or saved.

#pragma once

#include "GameLogic/ObjectTypes.h"

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <vector>

class GameLogic;
class Object;
class StateHasher;
class Xfer;

class CollisionManager
{
public:
	static constexpr int kAxes = 2;                    // RW 0xB6CB40
	static constexpr std::uint32_t kBuckets = 0x493;   // RW + 0xAE10
	static constexpr std::uint32_t kImmobileGroup = 0xFFFFFFFFu; ///< RW: 1 (any other group is an object's address there, its id here)

	explicit CollisionManager(GameLogic &logic);
	~CollisionManager();
	CollisionManager(const CollisionManager &) = delete;
	CollisionManager &operator=(const CollisionManager &) = delete;

	// a new game, after every object left
	void reset();
	// RW 0x68E3C7 .. 0x68E411: enters unless its KindOf forbids it
	void registerObject(Object &obj);
	void unRegisterObject(Object &obj); // RW 0xB6C480
	bool isRegistered(const Object &obj) const { return recordOf(obj) != nullptr; }
	void markDirty(Object &obj); // RW 0xB6C700
	void update();               // RW 0xB6E6B0

	size_t recordCount() const { return m_count; }
	size_t pairCount() const { return m_pairCount; }
	size_t contactCount() const { return m_contactCount; }
	size_t touchingLastUpdate() const { return m_touching; } ///< the contacts that called onCollide in the last update (statistics)
	unsigned long long rebuilds() const { return m_rebuilds; } ///< full sorts so far (statistics)
	/// the contacts in the order an update walks them: lower id, higher id, state (0 untested, 1 touching, 2 apart)
	std::vector<std::array<std::uint32_t, 3>> contacts() const;

	// nothing until the first update that has records: up to then they follow from the object list, and a save made before this class keeps its hash
	void crc(StateHasher &h) const;
	// saved: every record (id, group, bounds, whether its object is gone, whether it is placed), the order of the record list, of both axis lists and of the
	// dirty list, the pairs with their counts, the contacts in bucket order with their state, the pending full sort. The order decides who is told first, so
	// nothing is rebuilt on a load
	void xfer(Xfer &x);
	void loadWithoutState(); ///< the snapshot has no such state (an older save, or one of the Uber profile)
	// links what xfer read; without it, every object in the world gets a new record in the object list's order, as the target does after every load
	void loadPostProcess();

private:
	struct Record;
	struct Pair;
	struct Contact;
	struct End
	{
		End *prev = nullptr;
		End *next = nullptr;
		Record *record = nullptr;
		float value = 0.0f;
		bool upper = false;
	};
	struct PairLink
	{
		PairLink *next = nullptr;
		PairLink **prev = nullptr;
		Pair *pair = nullptr;
	};
	// Complete definitions here so libc++ (llvm-mingw / macOS) can instantiate std::deque<T> in members below.
	struct Record
	{
		Object *object = nullptr;    ///< + 4: null once the object left during an update
		ObjectID id = INVALID_ID;    ///< + 0x9C
		std::uint32_t group = 0;     ///< + 0xA0
		Record *next = nullptr;      ///< + 0xC
		Record **prev = nullptr;     ///< + 8
		Record *dirtyNext = nullptr; ///< + 0x14
		Record **dirtyPrev = nullptr; ///< + 0x10: not null while on the dirty list
		Record *openNext = nullptr;  ///< + 0x1C: the records open at the walk's position (not state)
		Record **openPrev = nullptr; ///< + 0x18
		PairLink *pairs = nullptr;   ///< + 0x20
		End upper[kAxes];            ///< + 0x24, + 0x4C
		End lower[kAxes];            ///< + 0x38, + 0x60
		bool placed = false;         ///< its ends are in the axis lists
		std::uint32_t index = 0;     ///< its place in the record list while saving
	};
	struct Pair
	{
		Record *low = nullptr, *high = nullptr;
		std::uint32_t lowId = 0, highId = 0;
		int count = 0; ///< the axes on which the two overlap
		PairLink lowLink, highLink;
		Pair *next = nullptr; ///< in its table bucket
	};
	struct Contact
	{
		Record *low = nullptr, *high = nullptr;
		std::uint32_t lowId = 0, highId = 0;
		int state = 0; ///< 0 untested, 1 touching, 2 apart
		Contact *next = nullptr;
		Contact **prev = nullptr;
	};
	struct Pending;

	Record *recordOf(const Object &obj) const;
	Record *newRecord(Object *obj, ObjectID id);
	void deleteRecord(Record *r); ///< RW 0xB6C740: out of the axis lists, the dirty list and the record list
	void clearAll();
	void pushDirty(Record &r);
	static void popDirty(Record &r); ///< RW 0xB6C6D0
	std::uint32_t groupOf(const Object &obj) const;
	std::uint32_t takeBounds(Record &r, bool onlyIfNew); ///< RW 0xB6C7D0: the weight, 0 when left for later
	void touchContacts();   ///< RW 0xB6CF90
	void sortUpdate();      ///< RW 0xB6D8A0
	void placeRecord(Record &r);
	void insertionSort(int axis);
	void rebuild();
	void mergeSort(int axis); ///< RW 0xB6C930
	void callContacts();    ///< RW 0xB6D060
	void onCollide(Object &self, Object &other); ///< RW 0x68EEC3
	void unlinkEnds(Record &r);
	void addPair(Record *a, Record *b);    ///< RW 0xB6D730
	void removePair(Record *a, Record *b); ///< RW 0xB6D3B0
	void dropPairs(Record &r);             ///< RW 0xB6D4A0
	void releasePair(Pair *p);
	Pair *findPair(std::uint32_t lo, std::uint32_t hi) const;
	void linkPair(Record *lo, Record *hi, std::uint32_t loId, std::uint32_t hiId, int count);
	void growPairTable();
	void addContact(Record *lo, Record *hi, std::uint32_t loId, std::uint32_t hiId, int state);
	void removeContact(std::uint32_t lo, std::uint32_t hi); ///< RW 0xB6D2B0
	void unlinkContact(Contact *c);

	GameLogic &m_logic;
	int m_inert = -1, m_noCollide = -1, m_horde = -1, m_immobile = -1;
	Record *m_records = nullptr; ///< + 0, newest first
	size_t m_count = 0;          ///< + 4
	Record *m_dirty = nullptr;   ///< + 8
	End *m_axis[kAxes] = {};     ///< + 0xC
	bool m_rebuild = true;       ///< + 0xC06C
	bool m_updating = false;     ///< + 0xC06D
	std::vector<Record *> m_byId; ///< Object + 0x4EC, by object id
	std::vector<Pair *> m_pairTable; ///< RW + 0x18: 11131 buckets; only looked up by id pair, so it grows here
	size_t m_pairCount = 0;
	std::array<Contact *, kBuckets> m_contacts{}; ///< RW + 0xAE10
	size_t m_contactCount = 0;
	std::deque<Record> m_recordPool;
	std::vector<Record *> m_freeRecords;
	std::deque<Pair> m_pairPool;
	std::vector<Pair *> m_freePairs;
	std::deque<Contact> m_contactPool;
	std::vector<Contact *> m_freeContacts;
	std::vector<End *> m_sortBuffer[4];
	size_t m_touching = 0;
	unsigned long long m_rebuilds = 0;
	std::unique_ptr<Pending> m_pending;
};
