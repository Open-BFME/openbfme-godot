// OpenBFME. GPL-3.0.
//
// RadarUpgrade: gives the object's player a radar while the object lives, belongs to that player and is not disabled.
//
// TARGET FACTS (read in both binaries; RotWK 2.01 VA / BFME2 1.06 RVA; the logic is the same in both editions):
//   * registration site RW 0x65A4AA, create RW 0x64FDA0 / BFME2 0x00250006, createData RW 0x6544A7 / BFME2 0x00254741; the mux vtable RW 0xC6E438.
//   * the data: the upgrade table (RW 0xC76AD8), then RW 0xC6E4C0 / BFME2 0x008578D0: DisableProof (parseBool, + 0x138 / + 0x118), false by default.
//   * upgradeImplementation RW 0x8B8A1D / BFME2 0x004B488F: the player's addRadar(DisableProof), then the object's "RadarUpdate" module extends its dish
//     (RW 0x8A43DB / BFME2 0x004A0D0F). It does not ask whether the object is disabled.
//   * the removal RW 0x8B88A8 / BFME2 0x004B471F: not executed, and the player keeps the radar.
//   * onDelete RW 0x8B8969 / BFME2 0x004B47DB: executed and the object not disabled: removeRadar; not executed.
//   * onCapture RW 0x8B89B6 / BFME2 0x004B4828: executed and the object not disabled: the old player's removeRadar and not executed; then the new player's addRadar
//     and executed.
//   * the disabled edge RW 0x68BF75 / BFME2 0x0028B8A6: when an object with an executed RadarUpgrade becomes disabled its player loses the radar, and gets it back
//     when the last disabled type ends.
//   * Player::addRadar / removeRadar (Common/Player.h) play MiscAudio RadarNotifyOnlineSound / RadarNotifyOfflineSound for the player when hasRadar changes
//     (RW 0x6AAA6D: not for a defeated player, only inside a logic update after frame 0, not over the quit menu). Both are NoSound in 2.01 and 1.06.
//   * xfer RW 0x8BC857 / BFME2 0x004B8710: version 1, then UpgradeModule's; no field of its own.
// NOT PORTED (stop S-7783): RadarUpdate's dish and the brown-out that disables a player's radar. The quit menu test is the client's and is left out.

#pragma once

#include "GameLogic/Module/UpgradeModule.h"

class GameLogic;
class ModuleFactory;
class Object;
class Player;

class RadarUpgradeModuleData : public UpgradeModuleData
{
public:
	bool m_isDisableProof = false;

	static void buildFieldParse(MultiIniFieldParse &p);
};

class RadarUpgrade : public UpgradeModule
{
public:
	OBFME_MODULE_XFER(RadarUpgrade)
	RadarUpgrade(Thing *thing, const RadarUpgradeModuleData *data);

	void onDelete() override;                                    // RW 0x8B8969
	void onCapture(Player *oldOwner, Player *newOwner) override; // RW 0x8B89B6

	// RW 0x68BF75's radar half: `obj` just became disabled, or is not disabled any more
	static void onDisabledEdge(Object &obj, bool disabled);
	static void registerClass(ModuleFactory &modules);

protected:
	void upgradeImplementation() override; // RW 0x8B8A1D

private:
	void changeRadar(Player *player, bool add);
	const RadarUpgradeModuleData *m_data;
};
