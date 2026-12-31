// OpenBFME. GPL-3.0.
//
// TerrainResourceClientBehavior: the ClientBehavior module of the resource buildings (farm, mill, furnace, slaughter house, mallorn tree, mine shaft). While
// the local player has one selected, the outlines of all own and allied resource claims are drawn on the ground. Client presentation: no simulation state.
//
// TARGET FACTS (RotWK 2.01 game.dat, caveat S-001; BFME2 1.06 has the same code, its addresses after the RotWK ones):
//   * No ini fields. Factory RW 0x6549B1 / BFME2 0x654C56, constructor RW 0x652B8C / 0x652DEB, vtable RW 0xC06278 / 0xBEFF20.
//   * Vslot 17 (RW 0x8D0A58 / 0x8CC5FA): with the byte + 0xC clear, the holder at InGameUI + 0x58C gets one user more and the byte is set.
//     Vslot 18 (RW 0x8D0A78 / 0x8CC61A): with the byte set, one user less, the byte clear. The destructor (RW 0x8D0A08 / 0x8CC5AA) does the same.
//     The xfer (RW 0x8CE37F / 0x8CBF58) does not save the byte.
//   * The holder: the first user (RW 0x8EC271 -> 0x8EC1D6 / 0x8E7B0C -> 0x8E7A85) fills a claim collector once (GameClient/TerrainResourceFeedback.h,
//     collectSelection), further users only count. The last one gone (RW 0x8EC449 -> 0x8EC41B / 0x8E7D1D -> 0x8E7CEF) clears it.
//   * Who calls the slots: the drawable's on-select (RW 0x67580E / 0x6754E3) and on-deselect (RW 0x675870 / 0x675545). A horde takes its own path there;
//     any other object only when its controlling player is the local player (RW 0x68B749), at the select as at the deselect. RW 0x672ED1 / 0x672BAB and
//     RW 0x672F0D / 0x672BE7 then run slot 17 / 18 (byte + 0x44 / + 0x48) of every ClientBehavior; the first also calls byte + 0x6C of the first draw module,
//     the second byte + 0x70 of every draw module (the port has neither).
//     Object::onDie (RW 0x699077 -> 0x67561E / BFME2 0x698688) runs RW 0x672F0D for any object that dies.
//     Further callers, not ported: RW 0x664F93 (an AI update's toggle), RW 0x751C8D (the burning death state), and the horde contain (RW 0x86D04A,
//     0x86F55F .. 0x86F6C9, 0x872EF0).
// WHAT IS INFERENCE (OpenBFME): the logic does not call into the client, so releaseWhere stands in for onDie: once per HUD update it releases the
// shown modules whose object is dead. An object dies in a logic frame, so the outline goes in the next HUD update. The further callers
// above work on units with an AI or in a horde, so no resource building should reach them (not proven).
// BFME1 left out: its module factory has no such class, so BFME1 data cannot name it.
#pragma once

#include "Common/Module.h"
#include "GameLogic/ObjectTypes.h"

#include <functional>
#include <utility>
#include <vector>

class DrawableManager;
class ModuleFactory;
class Object;
class Player;
class TerrainResourceClientBehavior;

// the users of the holder at InGameUI + 0x58C (DrawServices::resourceClaimUsers): the modules that show their feedback
class TerrainResourceClaimUsers
{
public:
	// `changed`: true at the first user (RW 0x8EC1D6), false when the last one went (RW 0x8EC41B); null uninstalls
	void setHandler(std::function<void(bool)> changed) { m_changed = std::move(changed); }
	int count() const { return (int)m_shown.size(); } ///< + 4
	bool shows(ObjectID object) const;
	void releaseWhere(const std::function<bool(ObjectID)> &gone); ///< the HUD's stand-in for Object::onDie's RW 0x67561E

private:
	friend class TerrainResourceClientBehavior;
	void add(TerrainResourceClientBehavior *m);
	void remove(TerrainResourceClientBehavior *m);
	std::vector<TerrainResourceClientBehavior *> m_shown;
	std::function<void(bool)> m_changed;
};

class TerrainResourceClientBehaviorModuleData : public ModuleData
{
public:
	static void buildFieldParse(MultiIniFieldParse &p);
};

class TerrainResourceClientBehavior : public DrawableModule
{
public:
	TerrainResourceClientBehavior(Thing *thing, const TerrainResourceClientBehaviorModuleData *data);
	~TerrainResourceClientBehavior() override; ///< RW 0x8D0A08

	void createSelectionFeedback() override; ///< RW 0x8D0A58
	void removeSelectionFeedback() override; ///< RW 0x8D0A78
	bool feedbackShown() const { return m_shown; }
	static void registerClass(ModuleFactory &modules);

	// RW 0x67580E / 0x675870: `object` entered (or left) the local selection
	static void selectionChanged(const DrawableManager &drawables, const Object *object, const Player *local, bool selected);

private:
	TerrainResourceClaimUsers *m_users;
	bool m_shown = false; ///< + 0xC
};
